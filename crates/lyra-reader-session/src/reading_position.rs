//! One identity rule for a saved reading position, shared by every native shell.
//!
//! This is a port of `apps/macos/Sources/LyraReaderKit/ReadingPositionStore.swift`, which is the
//! behavioural reference: the macOS shell keeps its positions under the engine's `DocumentId`
//! (canonical path plus content SHA-256), falls back to a content-only alias when the same bytes
//! appear at another path, falls back to the canonical path when the engine could not hash the
//! file, migrates one historical raw-path entry per path exactly once, carries a live position
//! across a verified in-app save/replace, and bounds the alias index. The Qt shell used to key
//! positions by a hash of the file URL, so a rename, a copy or a replaced revision behaved
//! differently from macOS and the two shells could disagree about the owner of a saved position.
//!
//! # The rule
//!
//! * **Primary key** — `readingPosition:v2:document:<DocumentId>`. A symlink and its target
//!   resolve to one canonical path and therefore one primary. A replaced revision at the same
//!   path has a different `DocumentId` and does not inherit the old bytes' position.
//! * **Content alias** — `readingPosition:v2:content:<sha256>`. A moved, renamed or copied file
//!   has the same bytes at a different path, so its `DocumentId` changed while the alias did
//!   not. The alias is consulted only when the path has no primary entry; opening a copy adopts
//!   the position of the bytes it shares and writes the copy's own primary, after which the two
//!   files keep independent positions. The alias is an index, never an identity.
//! * **Canonical-path fallback** — `readingPosition:v2:path:<canonical path>`, namespaced so it
//!   can never be mistaken for a `DocumentId`, used when the engine could not hash the file.
//! * **Legacy migration** — historical entries are supplied by the shell as an ordered list of
//!   keys (the macOS raw-path key, or the Qt URL-hash key) with their values. The first lookup
//!   adopts the first present value, records a durable marker binding the canonical path to the
//!   identity that consumed it, writes and verifies the new primary, and only then retires the
//!   legacy keys. A different revision at the same path matches neither the marker nor the new
//!   primary, so it never reuses the old position.
//! * **Carry** — after an explicit in-app save or replace that the engine verified, the live
//!   value is written to the new identity, verified, and only then is the old primary retired.
//!   A failed verification keeps the old entry.
//! * **Pruning** — a document primary whose recorded path no longer exists is dropped unless it
//!   belongs to a live document. An unreferenced content alias is dropped after 30 days and the
//!   total alias count is capped at 64 by age. Legacy markers are never pruned, and unreadable
//!   entries are kept rather than guessed at.
//!
//! The module is policy: it borrows a [`PositionStore`] and performs no PDF, network or UI work.
//! Its only filesystem touch is [`canonical_path_for`], which normalizes the path half of the
//! identity exactly like the engine; the shell supplies the store and the existence predicate.
//! The value is opaque to the rule, so macOS can store its scroll offset as a number while Qt
//! stores its view-state object; both follow the same ownership decisions.

use std::collections::BTreeSet;
use std::path::{Component, Path};

/// The historical raw-path key shape: `readingPosition:<raw path>`.
pub const LEGACY_PREFIX: &str = "readingPosition:";
/// The shape this module reads and writes.
pub const VERSIONED_PREFIX: &str = "readingPosition:v2:";
/// Primary keys, keyed by the engine's `DocumentId`.
pub const DOCUMENT_PREFIX: &str = "readingPosition:v2:document:";
/// Content aliases, keyed by the SHA-256 of the opened bytes.
pub const CONTENT_PREFIX: &str = "readingPosition:v2:content:";
/// The canonical-path fallback used when the engine could not hash the file.
pub const PATH_PREFIX: &str = "readingPosition:v2:path:";
const META_PREFIX: &str = "readingPosition:v2:meta:";
const ALIAS_TIME_PREFIX: &str = "readingPosition:v2:aliasTime:";
const MARKER_PREFIX: &str = "readingPosition:v2:legacy:";

/// How many content aliases may survive pruning.
pub const ALIAS_LIMIT: usize = 64;
/// How long an unreferenced content alias is kept (30 days, matching the macOS store).
pub const ALIAS_LIFETIME_SECONDS: f64 = 30.0 * 24.0 * 60.0 * 60.0;

/// One stored value.
///
/// The position rule never interprets the value it stores; it only needs to write it back and
/// compare a verified write. `Number` is the macOS scroll offset, `Payload` is the Qt view state
/// encoded as JSON text, `Meta` records the path/content a primary belongs to so pruning can
/// check existence without parsing an irreversible hash, and `Text` is the migration marker.
#[derive(Clone, Debug, PartialEq)]
pub enum PositionEntry {
    /// A reading offset or an alias timestamp.
    Number(f64),
    /// A migration marker (the primary key that consumed a legacy entry).
    Text(String),
    /// Ownership metadata for a `DocumentId` primary.
    Meta {
        /// The canonical path recorded when the primary was written.
        path: String,
        /// The content SHA-256 of those bytes, when the engine had one.
        content: Option<String>,
    },
    /// An opaque shell value, such as the Qt view state, encoded as JSON text.
    Payload(String),
}

impl PositionEntry {
    fn number(&self) -> Option<f64> {
        match self {
            Self::Number(value) => Some(*value),
            _ => None,
        }
    }
}

/// The storage a shell provides for the rule.
///
/// `get` returns `None` for an absent key **and** for a value the adapter could not read;
/// [`PositionStore::contains`] distinguishes the two so unreadable data is never deleted by a
/// read or a prune. `synchronize` must persist and verify the pending writes before returning
/// success: the migration and carry paths only retire old data after it succeeds.
pub trait PositionStore {
    /// The decoded value for a key, if it is present and readable.
    fn get(&self, key: &str) -> Option<PositionEntry>;
    /// Whether the key has any value at all, readable or not.
    fn contains(&self, key: &str) -> bool;
    /// Writes one value.
    fn set(&mut self, key: &str, entry: PositionEntry);
    /// Removes one key.
    fn remove(&mut self, key: &str);
    /// Every key currently present, including values this module does not own.
    fn keys(&self) -> Vec<String>;
    /// Persists the pending writes and verifies they landed.
    fn synchronize(&mut self) -> Result<(), String>;
}

/// The identity a position belongs to: the engine id plus the canonical path it came from.
#[derive(Clone, Debug, PartialEq, Eq, Hash)]
pub struct ReadingPositionIdentity {
    /// The canonical (symlink-resolved) path of the file.
    pub canonical_path: String,
    /// The engine's `DocumentId`, or `None` when the engine could not hash the file.
    pub document_id: Option<String>,
    /// The SHA-256 half of the `DocumentId`, or `None` when it is unavailable.
    pub content_sha256: Option<String>,
}

impl ReadingPositionIdentity {
    /// Builds an identity from an already canonical path.
    ///
    /// Empty identifiers are treated as absent, matching the macOS store's trimming.
    pub fn new(
        canonical_path: impl Into<String>,
        document_id: Option<&str>,
        content_sha256: Option<&str>,
    ) -> Self {
        Self {
            canonical_path: canonical_path.into(),
            document_id: non_empty(document_id),
            content_sha256: non_empty(content_sha256),
        }
    }

    /// Resolves `path` and builds its identity without an engine hash.
    ///
    /// This is the documented best-effort path for a missing or unreadable file; opening is never
    /// blocked on it.
    pub fn for_path(path: &Path) -> Result<Self, String> {
        Ok(Self::new(canonical_path_for(path)?, None, None))
    }

    /// The key the identity's position is written under.
    pub fn primary_key(&self) -> String {
        match &self.document_id {
            Some(document_id) => document_key(document_id),
            None => path_key(&self.canonical_path),
        }
    }

    /// The content fallback key, or `None` when the engine could not hash the file.
    pub fn content_alias_key(&self) -> Option<String> {
        self.content_sha256.as_deref().map(content_key)
    }
}

/// The primary key for an engine `DocumentId`.
pub fn document_key(document_id: &str) -> String {
    format!("{DOCUMENT_PREFIX}{document_id}")
}

/// The content alias key for a SHA-256 digest.
pub fn content_key(sha256: &str) -> String {
    format!("{CONTENT_PREFIX}{sha256}")
}

/// The canonical-path fallback key.
pub fn path_key(canonical_path: &str) -> String {
    format!("{PATH_PREFIX}{canonical_path}")
}

/// The metadata key recording which path a primary belongs to.
pub fn meta_key(primary_key: &str) -> String {
    let suffix = primary_key
        .strip_prefix(VERSIONED_PREFIX)
        .unwrap_or(primary_key);
    format!("{META_PREFIX}{suffix}")
}

/// The key recording when an unreferenced alias was last written.
pub fn alias_time_key(sha256: &str) -> String {
    format!("{ALIAS_TIME_PREFIX}{sha256}")
}

/// The durable record that the legacy entry for a canonical path was consumed.
pub fn migration_marker_key(canonical_path: &str) -> String {
    format!("{MARKER_PREFIX}{canonical_path}")
}

/// The canonical form of a document path: symlinks resolved and components standardized.
///
/// Deliberately the same normalization the engine uses for `DocumentId`'s path half, so a symlink
/// and its target name one key. A missing file resolves its parent instead, like the document
/// cache's save-as reservation.
pub fn canonical_path_for(path: &Path) -> Result<String, String> {
    match std::fs::canonicalize(path) {
        Ok(canonical) => Ok(canonical.to_string_lossy().into_owned()),
        Err(error) if error.kind() == std::io::ErrorKind::NotFound => {
            let parent = path
                .parent()
                .filter(|parent| !parent.as_os_str().is_empty())
                .unwrap_or(Path::new("."));
            let parent = std::fs::canonicalize(parent).map_err(|error| error.to_string())?;
            let name = path
                .file_name()
                .ok_or("The document path has no file name.")?;
            Ok(parent.join(name).to_string_lossy().into_owned())
        }
        Err(error) => Err(error.to_string()),
    }
}

/// The historical spellings a shell may have used for one file, in lookup order.
///
/// The path it was opened with comes first, then progressively normalized spellings, then the
/// symlink-resolved canonical path. A different alias that was never opened in this build cannot
/// be discovered from here; its legacy entry stays untouched until that path itself is opened.
pub fn legacy_spellings(opened_path: &str, canonical_path: &str) -> Vec<String> {
    let mut paths: Vec<String> = Vec::new();
    let mut append = |path: String| {
        if !path.is_empty() && !paths.contains(&path) {
            paths.push(path);
        }
    };
    append(opened_path.to_owned());
    append(standardized_path(opened_path));
    append(canonical_path.to_owned());
    paths
}

/// The macOS-shaped legacy keys for a set of spellings.
///
/// The Qt shell keeps its own historical key shape (a hash of the encoded file URL); it supplies
/// those keys as [`LegacyEntry`] values, and the rule treats any key as opaque.
pub fn legacy_keys(spellings: &[String]) -> Vec<String> {
    spellings
        .iter()
        .map(|path| format!("{LEGACY_PREFIX}{path}"))
        .collect()
}

/// A purely textual standardization (`.`/`..` components and duplicate separators removed).
///
/// A relative spelling is standardized textually; the shells only pass absolute document paths,
/// whose `..` components are clamped at the root exactly as `standardizedFileURL` does.
fn standardized_path(path: &str) -> String {
    if path.is_empty() {
        return String::new();
    }
    let input = Path::new(path);
    let absolute = input.is_absolute();
    let mut stack: Vec<std::ffi::OsString> = Vec::new();
    for component in input.components() {
        match component {
            Component::Prefix(_) | Component::RootDir | Component::CurDir => {}
            Component::ParentDir => {
                if stack.last().is_some_and(|last| last != "..") {
                    stack.pop();
                } else if !absolute {
                    stack.push("..".into());
                }
            }
            Component::Normal(part) => stack.push(part.to_owned()),
        }
    }
    let mut result = String::new();
    if absolute {
        result.push('/');
    }
    for (index, part) in stack.iter().enumerate() {
        if index > 0 {
            result.push('/');
        }
        result.push_str(&part.to_string_lossy());
    }
    if result.is_empty() {
        ".".to_owned()
    } else {
        result
    }
}

/// One historical entry offered by the shell, in the order it should be tried.
#[derive(Clone, Debug, PartialEq)]
pub struct LegacyEntry {
    /// The historical key (a raw path or the Qt URL hash).
    pub key: String,
    /// The value found under that key, if any.
    pub value: Option<PositionEntry>,
}

/// Documents a process has opened. Pruning must never remove their entries even if the file was
/// moved or deleted from under a live window.
#[derive(Debug, Default)]
pub struct LivePositions {
    primary_keys: BTreeSet<String>,
    content_shas: BTreeSet<String>,
}

impl LivePositions {
    /// Marks the identity live.
    pub fn mark(&mut self, identity: &ReadingPositionIdentity) {
        self.primary_keys.insert(identity.primary_key());
        if let Some(sha) = &identity.content_sha256 {
            self.content_shas.insert(sha.clone());
        }
    }

    /// Builds the live set for the identities a shell currently has open.
    pub fn from_identities(identities: &[ReadingPositionIdentity]) -> Self {
        let mut live = Self::default();
        for identity in identities {
            live.mark(identity);
        }
        live
    }
}

/// Inputs to one lookup, save or carry.
pub struct PositionAccess<'a> {
    /// The identity of the document being read or written.
    pub identity: &'a ReadingPositionIdentity,
    /// Historical entries the shell could find for this document, in lookup order.
    pub legacy: &'a [LegacyEntry],
    /// Seconds since the Unix epoch, used for alias timestamps.
    pub now: f64,
}

/// What a lookup decided.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Lookup {
    /// The position value, or `None` when no entry applies.
    pub value: Option<PositionEntry>,
    /// Whether a content alias was adopted into this path's primary entry.
    pub adopted_alias: bool,
    /// Whether a historical entry was migrated.
    pub migrated_legacy: bool,
    /// Historical keys the shell must retire from its own store (`value: Some` entries only).
    pub legacy_removals: Vec<String>,
    /// Non-fatal notes, such as a persistence verification failure.
    pub warnings: Vec<String>,
}

/// What a save decided.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct SaveOutcome {
    /// Historical keys the shell must retire from its own store.
    pub legacy_removals: Vec<String>,
    /// Non-fatal persistence notes.
    pub warnings: Vec<String>,
}

/// What a carry decided.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct CarryOutcome {
    /// Whether the new primary was written and verified.
    pub carried: bool,
    /// Historical keys the shell must retire from its own store.
    pub legacy_removals: Vec<String>,
    /// Non-fatal notes; a failed carry keeps the old entry.
    pub warnings: Vec<String>,
}

/// What a prune removed.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct PruneReport {
    /// Document primaries dropped because their recorded path no longer exists.
    pub removed_primaries: usize,
    /// Content aliases dropped by age or by the alias cap.
    pub removed_aliases: usize,
    /// Unreadable entries that were deliberately kept.
    pub kept_unreadable: usize,
}

/// The primary value alone, with no alias adoption or legacy migration.
pub fn primary_entry(
    identity: &ReadingPositionIdentity,
    store: &impl PositionStore,
) -> Option<PositionEntry> {
    store.get(&identity.primary_key())
}

/// The content fallback value alone, with no adoption.
pub fn content_alias_entry(
    identity: &ReadingPositionIdentity,
    store: &impl PositionStore,
) -> Option<PositionEntry> {
    identity.content_alias_key().and_then(|key| store.get(&key))
}

/// The value a document's position belongs to, migrating or adopting when needed.
///
/// A primary entry always wins. Otherwise a content alias is adopted (and this path gets its own
/// primary), and only then is a historical entry considered.
pub fn lookup(
    access: &PositionAccess<'_>,
    store: &mut impl PositionStore,
    live: &mut LivePositions,
) -> Lookup {
    let identity = access.identity;
    live.mark(identity);
    let mut result = Lookup::default();

    if let Some(value) = store.get(&identity.primary_key()) {
        // Self-heal an alias an interrupted carry or save did not write. Never overwrite an
        // existing alias: the content index follows the most recent save, not the most recent
        // open, and another copy may have saved after this one.
        if let Some(alias_key) = identity.content_alias_key()
            && !store.contains(&alias_key)
        {
            remember_content_alias(&value, identity, access.now, store);
            if let Err(error) = store.synchronize() {
                result.warnings.push(format!(
                    "The saved reading position is available, but its content alias could not be persisted: {error}"
                ));
            }
        }
        result.value = Some(value);
        return result;
    }

    if let Some(value) = content_alias_entry(identity, store) {
        let retire_legacy = bind_legacy_entry(identity, access.legacy, store);
        write_primary(&value, identity, access.now, store);
        if let Err(error) = store.synchronize() {
            result.warnings.push(format!(
                "The shared reading position could not be verified, so it was not adopted: {error}"
            ));
            return result;
        }
        if retire_legacy {
            result.legacy_removals = retire_legacy_keys(access.legacy);
        }
        result.value = Some(value);
        result.adopted_alias = true;
        return result;
    }

    let marker_key = migration_marker_key(&identity.canonical_path);
    if let Some(marker) = store.get(&marker_key).and_then(|entry| match entry {
        PositionEntry::Text(marker) => Some(marker),
        _ => None,
    }) && marker != identity.primary_key()
    {
        // The historical entry was consumed by a different content identity.
        return result;
    }
    let Some(value) = legacy_value(access.legacy).cloned() else {
        return result;
    };
    // Bind first: the durable marker is what prevents a later replacement at this path from
    // re-adopting the historical entry if this process stops before the write is verified.
    store.set(&marker_key, PositionEntry::Text(identity.primary_key()));
    write_primary(&value, identity, access.now, store);
    if let Err(error) = store.synchronize() {
        result.warnings.push(format!(
            "The historical reading position was not verified and was kept: {error}"
        ));
        return result;
    }
    if store.get(&identity.primary_key()).as_ref() != Some(&value) {
        result
            .warnings
            .push("The historical reading position was not verified and was kept.".into());
        return result;
    }
    result.legacy_removals = retire_legacy_keys(access.legacy);
    result.value = Some(value);
    result.migrated_legacy = true;
    result
}

/// Writes the position under the identity's primary key and content alias.
pub fn save(
    value: PositionEntry,
    access: &PositionAccess<'_>,
    store: &mut impl PositionStore,
    live: &mut LivePositions,
) -> SaveOutcome {
    let identity = access.identity;
    live.mark(identity);
    let retire_legacy = bind_legacy_entry(identity, access.legacy, store);
    write_primary(&value, identity, access.now, store);
    let mut outcome = SaveOutcome::default();
    if let Err(error) = store.synchronize() {
        outcome.warnings.push(format!(
            "The reading position could not be verified after saving: {error}"
        ));
    }
    if retire_legacy {
        outcome.legacy_removals = retire_legacy_keys(access.legacy);
    }
    outcome
}

/// Carries the reader's live position across an explicit in-app save or replace.
///
/// The new primary (and alias) are written and verified first; the old primary is retired only
/// after that. A failed verification keeps the old entry. Content aliases are never retired:
/// they are a content index, and the old revision's bytes may still exist in a backup or copy.
pub fn carry(
    from: Option<&ReadingPositionIdentity>,
    value: PositionEntry,
    access: &PositionAccess<'_>,
    store: &mut impl PositionStore,
    live: &mut LivePositions,
) -> CarryOutcome {
    let identity = access.identity;
    live.mark(identity);
    let retire_legacy = bind_legacy_entry(identity, access.legacy, store);
    write_primary(&value, identity, access.now, store);
    let mut outcome = CarryOutcome::default();
    if let Err(error) = store.synchronize() {
        outcome.warnings.push(format!(
            "The carried reading position could not be verified; the old entry was kept: {error}"
        ));
        return outcome;
    }
    if store.get(&identity.primary_key()).as_ref() != Some(&value) {
        outcome
            .warnings
            .push("The carried reading position was not verified; the old entry was kept.".into());
        return outcome;
    }
    outcome.carried = true;
    if let Some(from) = from
        && from.primary_key() != identity.primary_key()
        && store.contains(&from.primary_key())
    {
        store.remove(&from.primary_key());
        store.remove(&meta_key(&from.primary_key()));
        if let Err(error) = store.synchronize() {
            outcome.warnings.push(format!(
                "The previous reading-position entry could not be retired: {error}"
            ));
        }
    }
    if retire_legacy {
        outcome.legacy_removals = retire_legacy_keys(access.legacy);
    }
    outcome
}

/// Writes the content alias alone, without touching the primary.
pub fn remember_content_alias(
    value: &PositionEntry,
    identity: &ReadingPositionIdentity,
    now: f64,
    store: &mut impl PositionStore,
) {
    let (Some(sha), Some(alias_key)) = (
        identity.content_sha256.as_ref(),
        identity.content_alias_key(),
    ) else {
        return;
    };
    store.set(&alias_key, value.clone());
    store.set(&alias_time_key(sha), PositionEntry::Number(now));
}

/// Removes every position key this module wrote for `identity` (not legacy keys).
///
/// The content alias is shared by identical bytes, so callers that only want one path forgotten
/// should use [`remove_primary`].
pub fn remove(identity: &ReadingPositionIdentity, store: &mut impl PositionStore) {
    remove_primary(identity, store);
    if let Some(alias_key) = identity.content_alias_key() {
        store.remove(&alias_key);
        if let Some(sha) = &identity.content_sha256 {
            store.remove(&alias_time_key(sha));
        }
    }
    let _ = store.synchronize();
}

/// Removes the identity-keyed entry while leaving the shared content alias in place.
pub fn remove_primary(identity: &ReadingPositionIdentity, store: &mut impl PositionStore) {
    store.remove(&identity.primary_key());
    store.remove(&meta_key(&identity.primary_key()));
    let _ = store.synchronize();
}

/// Drops document primaries whose recorded path no longer exists and bounds content aliases.
///
/// Never removes a live document, a primary without readable path metadata (there is not enough
/// information to judge it), an unreadable alias, a content alias still referenced by a surviving
/// primary, or a legacy migration marker. It never writes a historical key.
pub fn prune(
    store: &mut impl PositionStore,
    live: &LivePositions,
    now: f64,
    exists: impl Fn(&str) -> bool,
) -> PruneReport {
    let all_keys = store.keys();
    let mut report = PruneReport::default();
    let mut surviving_content: BTreeSet<String> = BTreeSet::new();

    for key in &all_keys {
        if !key.starts_with(DOCUMENT_PREFIX) && !key.starts_with(PATH_PREFIX) {
            continue;
        }
        let path = if key.starts_with(DOCUMENT_PREFIX) {
            match store.get(&meta_key(key)) {
                Some(PositionEntry::Meta { path, content }) => {
                    if let Some(content) = content {
                        surviving_content.insert(content);
                    }
                    Some(path)
                }
                // A primary without readable metadata cannot be checked cheaply. Keep it rather
                // than deleting a position for a file that may still exist.
                Some(_) | None => None,
            }
        } else {
            // The canonical path is the key suffix; it is safe to parse.
            Some(key[PATH_PREFIX.len()..].to_owned())
        };
        let Some(path) = path else {
            report.kept_unreadable += 1;
            continue;
        };
        if live.primary_keys.contains(key) || exists(&path) {
            continue;
        }
        store.remove(key);
        store.remove(&meta_key(key));
        report.removed_primaries += 1;
    }
    for key in &all_keys {
        if let Some(sha) = key.strip_prefix(CONTENT_PREFIX)
            && live.content_shas.contains(sha)
        {
            surviving_content.insert(sha.to_owned());
        }
    }

    let mut unreferenced: Vec<(String, String, f64)> = Vec::new();
    for key in &all_keys {
        let Some(sha) = key.strip_prefix(CONTENT_PREFIX) else {
            continue;
        };
        if surviving_content.contains(sha) || live.content_shas.contains(sha) {
            continue;
        }
        if store.get(key).is_none() {
            // An unreadable alias is kept: the rule cannot prove it is an old cache entry.
            report.kept_unreadable += 1;
            continue;
        }
        let time = store
            .get(&alias_time_key(sha))
            .and_then(|entry| entry.number())
            .unwrap_or(0.0);
        if now - time > ALIAS_LIFETIME_SECONDS {
            store.remove(key);
            store.remove(&alias_time_key(sha));
            report.removed_aliases += 1;
        } else {
            unreferenced.push((key.clone(), sha.to_owned(), time));
        }
    }

    // Keep the total alias count bounded by evicting the oldest unreferenced aliases. A
    // referenced alias is never evicted even when that leaves the count above the limit.
    let alias_count = store
        .keys()
        .iter()
        .filter(|key| key.starts_with(CONTENT_PREFIX))
        .count();
    let mut removable = alias_count.saturating_sub(ALIAS_LIMIT);
    if removable > 0 {
        // Ties break on the key so the outcome does not depend on iteration order.
        unreferenced.sort_by(|left, right| {
            left.2
                .total_cmp(&right.2)
                .then_with(|| left.0.cmp(&right.0))
        });
        for (key, sha, _) in unreferenced {
            if removable == 0 {
                break;
            }
            if !store.contains(&key) {
                continue;
            }
            store.remove(&key);
            store.remove(&alias_time_key(&sha));
            removable -= 1;
            report.removed_aliases += 1;
        }
    }
    if let Err(error) = store.synchronize() {
        // The store contract reports failures; prune has no caller-visible error channel, so the
        // shell keeps the entries it still has rather than observing a silent partial delete.
        eprintln!("lyra-reader-position: pruning could not be verified: {error}");
    }
    report
}

fn write_primary(
    value: &PositionEntry,
    identity: &ReadingPositionIdentity,
    now: f64,
    store: &mut impl PositionStore,
) {
    store.set(&identity.primary_key(), value.clone());
    if identity.document_id.is_some() {
        store.set(
            &meta_key(&identity.primary_key()),
            PositionEntry::Meta {
                path: identity.canonical_path.clone(),
                content: identity.content_sha256.clone(),
            },
        );
    }
    remember_content_alias(value, identity, now, store);
}

/// Records that the historical entry for this path now belongs to `identity`. Returns whether the
/// caller may retire the historical keys after its own primary write has landed.
///
/// The marker is written before anything is removed. A marker for another identity is left alone:
/// the leftover historical key is inert, and deleting another document's migration evidence is
/// not this path's business.
fn bind_legacy_entry(
    identity: &ReadingPositionIdentity,
    legacy: &[LegacyEntry],
    store: &mut impl PositionStore,
) -> bool {
    let marker_key = migration_marker_key(&identity.canonical_path);
    let marker = match store.get(&marker_key) {
        Some(PositionEntry::Text(marker)) => Some(marker),
        _ => None,
    };
    let has_value = legacy.iter().any(|entry| entry.value.is_some());
    if marker.is_none() && !has_value {
        return false;
    }
    if let Some(marker) = &marker
        && *marker != identity.primary_key()
    {
        return false;
    }
    store.set(&marker_key, PositionEntry::Text(identity.primary_key()));
    true
}

fn legacy_value(legacy: &[LegacyEntry]) -> Option<&PositionEntry> {
    legacy.iter().find_map(|entry| entry.value.as_ref())
}

fn retire_legacy_keys(legacy: &[LegacyEntry]) -> Vec<String> {
    legacy
        .iter()
        .filter(|entry| entry.value.is_some())
        .map(|entry| entry.key.clone())
        .collect()
}

fn non_empty(value: Option<&str>) -> Option<String> {
    value
        .map(str::trim)
        .filter(|value| !value.is_empty())
        .map(str::to_owned)
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::collections::BTreeMap;

    /// An in-memory store whose writes land only on `synchronize`, like a file-backed adapter.
    #[derive(Default)]
    struct MemoryStore {
        entries: BTreeMap<String, PositionEntry>,
        unreadable: BTreeSet<String>,
        pending: bool,
        fail_sync: bool,
    }

    impl PositionStore for MemoryStore {
        fn get(&self, key: &str) -> Option<PositionEntry> {
            self.entries.get(key).cloned()
        }
        fn contains(&self, key: &str) -> bool {
            self.entries.contains_key(key) || self.unreadable.contains(key)
        }
        fn set(&mut self, key: &str, entry: PositionEntry) {
            self.unreadable.remove(key);
            self.entries.insert(key.to_owned(), entry);
            self.pending = true;
        }
        fn remove(&mut self, key: &str) {
            self.entries.remove(key);
            self.unreadable.remove(key);
            self.pending = true;
        }
        fn keys(&self) -> Vec<String> {
            self.entries
                .keys()
                .chain(self.unreadable.iter())
                .cloned()
                .collect()
        }
        fn synchronize(&mut self) -> Result<(), String> {
            if self.fail_sync {
                return Err("synthetic verification failure".into());
            }
            self.pending = false;
            Ok(())
        }
    }

    fn identity(document_id: &str, sha: &str) -> ReadingPositionIdentity {
        ReadingPositionIdentity::new("/papers/paper.pdf", Some(document_id), Some(sha))
    }

    fn access<'a>(
        identity: &'a ReadingPositionIdentity,
        legacy: &'a [LegacyEntry],
    ) -> PositionAccess<'a> {
        PositionAccess {
            identity,
            legacy,
            now: 1_000_000.0,
        }
    }

    /// Frozen from `ReadingPositionStore.swift`; a key shape change must update the macOS rule too.
    #[test]
    fn key_shapes_match_the_macos_v2_store() {
        let id =
            ReadingPositionIdentity::new("/papers/paper.pdf", Some("24f0c0ffee"), Some("aabbccdd"));
        assert_eq!(id.primary_key(), "readingPosition:v2:document:24f0c0ffee");
        assert_eq!(
            id.content_alias_key().as_deref(),
            Some("readingPosition:v2:content:aabbccdd")
        );
        assert_eq!(
            meta_key(&id.primary_key()),
            "readingPosition:v2:meta:document:24f0c0ffee"
        );
        assert_eq!(
            alias_time_key("aabbccdd"),
            "readingPosition:v2:aliasTime:aabbccdd"
        );
        assert_eq!(
            migration_marker_key("/papers/paper.pdf"),
            "readingPosition:v2:legacy:/papers/paper.pdf"
        );
        assert_eq!(
            path_key("/papers/paper.pdf"),
            "readingPosition:v2:path:/papers/paper.pdf"
        );
        assert_eq!(
            ReadingPositionIdentity::new("/papers/paper.pdf", None, None).primary_key(),
            "readingPosition:v2:path:/papers/paper.pdf"
        );
        assert_eq!(LEGACY_PREFIX, "readingPosition:");
        assert_eq!(ALIAS_LIMIT, 64);
        assert_eq!(ALIAS_LIFETIME_SECONDS, 2_592_000.0);
    }

    #[test]
    fn empty_engine_identifiers_are_absent() {
        let id = ReadingPositionIdentity::new("/papers/paper.pdf", Some("  "), Some(""));
        assert_eq!(
            id.primary_key(),
            "readingPosition:v2:path:/papers/paper.pdf"
        );
        assert_eq!(id.content_alias_key(), None);
    }

    #[test]
    fn legacy_spellings_keep_the_opened_spelling_first_and_deduplicate() {
        let spellings = legacy_spellings("/tmp/a/../papers/paper.pdf", "/papers/paper.pdf");
        assert_eq!(
            spellings,
            vec![
                "/tmp/a/../papers/paper.pdf".to_owned(),
                "/tmp/papers/paper.pdf".to_owned(),
                "/papers/paper.pdf".to_owned(),
            ]
        );
        let keys = legacy_keys(&spellings);
        assert_eq!(keys[0], "readingPosition:/tmp/a/../papers/paper.pdf");
    }

    #[test]
    fn a_primary_wins_over_alias_and_legacy_entries() {
        let id = identity("doc-bytes", "sha-bytes");
        let mut store = MemoryStore::default();
        store
            .entries
            .insert(id.primary_key(), PositionEntry::Number(120.0));
        let alias = id.content_alias_key().unwrap();
        store
            .entries
            .insert(alias.clone(), PositionEntry::Number(999.0));
        let alias_time = alias_time_key("sha-bytes");
        store
            .entries
            .insert(alias_time.clone(), PositionEntry::Number(1.0));
        let legacy = [LegacyEntry {
            key: "readingPosition:/papers/paper.pdf".into(),
            value: Some(PositionEntry::Number(7.0)),
        }];
        let mut live = LivePositions::default();
        let found = lookup(&access(&id, &legacy), &mut store, &mut live);
        assert_eq!(found.value, Some(PositionEntry::Number(120.0)));
        assert!(!found.adopted_alias);
        assert!(!found.migrated_legacy);
        assert!(found.legacy_removals.is_empty());
        // The existing alias is newer and must not be overwritten by the primary's older value.
        assert_eq!(store.get(&alias), Some(PositionEntry::Number(999.0)));
    }

    #[test]
    fn a_missing_alias_is_healed_from_the_primary() {
        let id = identity("doc-bytes", "sha-bytes");
        let mut store = MemoryStore::default();
        store
            .entries
            .insert(id.primary_key(), PositionEntry::Number(120.0));
        let mut live = LivePositions::default();
        let found = lookup(&access(&id, &[]), &mut store, &mut live);
        assert_eq!(found.value, Some(PositionEntry::Number(120.0)));
        assert_eq!(
            store.get(&id.content_alias_key().unwrap()),
            Some(PositionEntry::Number(120.0))
        );
        assert_eq!(
            store.get(&alias_time_key("sha-bytes")),
            Some(PositionEntry::Number(1_000_000.0))
        );
    }

    #[test]
    fn an_alias_is_adopted_once_and_writes_the_paths_own_primary() {
        let id = identity("copy-bytes", "shared-sha");
        let mut store = MemoryStore::default();
        store
            .entries
            .insert(content_key("shared-sha"), PositionEntry::Number(88.0));
        let mut live = LivePositions::default();
        let found = lookup(&access(&id, &[]), &mut store, &mut live);
        assert_eq!(found.value, Some(PositionEntry::Number(88.0)));
        assert!(found.adopted_alias);
        assert_eq!(
            store.get(&id.primary_key()),
            Some(PositionEntry::Number(88.0))
        );
        assert_eq!(
            store.get(&meta_key(&id.primary_key())),
            Some(PositionEntry::Meta {
                path: "/papers/paper.pdf".into(),
                content: Some("shared-sha".into()),
            })
        );
        assert_eq!(
            store.get(&migration_marker_key("/papers/paper.pdf")),
            None,
            "adoption without a historical entry records no migration marker"
        );
    }

    #[test]
    fn legacy_migration_happens_once_and_is_bound_to_the_consuming_identity() {
        let id = identity("old-bytes", "old-sha");
        let legacy = [LegacyEntry {
            key: "readingPosition:/papers/paper.pdf".into(),
            value: Some(PositionEntry::Number(55.0)),
        }];
        let mut store = MemoryStore::default();
        let mut live = LivePositions::default();
        let first = lookup(&access(&id, &legacy), &mut store, &mut live);
        assert_eq!(first.value, Some(PositionEntry::Number(55.0)));
        assert!(first.migrated_legacy);
        assert_eq!(
            first.legacy_removals,
            vec!["readingPosition:/papers/paper.pdf".to_owned()]
        );
        assert_eq!(
            store.get(&migration_marker_key("/papers/paper.pdf")),
            Some(PositionEntry::Text(id.primary_key()))
        );

        // A leftover historical value must not override the identity key.
        let found = lookup(&access(&id, &legacy), &mut store, &mut live);
        assert_eq!(found.value, Some(PositionEntry::Number(55.0)));
        assert!(!found.migrated_legacy);
        assert!(found.legacy_removals.is_empty());

        // A replacement revision at the same path sees a marker naming somebody else.
        let replacement = identity("new-bytes", "new-sha");
        let mut replacement_store = MemoryStore::default();
        replacement_store.entries.insert(
            migration_marker_key("/papers/paper.pdf"),
            PositionEntry::Text(id.primary_key()),
        );
        let mut live = LivePositions::default();
        let refused = lookup(
            &access(&replacement, &legacy),
            &mut replacement_store,
            &mut live,
        );
        assert_eq!(refused.value, None);
        assert!(!refused.migrated_legacy);
        assert!(refused.legacy_removals.is_empty());
        assert_eq!(primary_entry(&replacement, &replacement_store), None);
    }

    #[test]
    fn save_retires_legacy_keys_only_after_the_primary_lands() {
        let id = identity("doc-bytes", "sha-bytes");
        let legacy = [
            LegacyEntry {
                key: "readingPosition:/opened/paper.pdf".into(),
                value: None,
            },
            LegacyEntry {
                key: "readingPosition:/papers/paper.pdf".into(),
                value: Some(PositionEntry::Number(9.0)),
            },
        ];
        let mut store = MemoryStore::default();
        let mut live = LivePositions::default();
        let outcome = save(
            PositionEntry::Number(41.0),
            &access(&id, &legacy),
            &mut store,
            &mut live,
        );
        assert_eq!(
            outcome.legacy_removals,
            vec!["readingPosition:/papers/paper.pdf".to_owned()]
        );
        assert_eq!(
            store.get(&id.primary_key()),
            Some(PositionEntry::Number(41.0))
        );
        assert_eq!(
            store.get(&migration_marker_key("/papers/paper.pdf")),
            Some(PositionEntry::Text(id.primary_key()))
        );
    }

    #[test]
    fn carry_verifies_the_new_primary_before_retiring_the_old_one() {
        let old = identity("old-bytes", "old-sha");
        let new = identity("new-bytes", "new-sha");
        let mut store = MemoryStore::default();
        store
            .entries
            .insert(old.primary_key(), PositionEntry::Number(31.0));
        store.entries.insert(
            meta_key(&old.primary_key()),
            PositionEntry::Meta {
                path: "/papers/paper.pdf".into(),
                content: Some("old-sha".into()),
            },
        );
        let mut live = LivePositions::default();
        let outcome = carry(
            Some(&old),
            PositionEntry::Number(72.0),
            &access(&new, &[]),
            &mut store,
            &mut live,
        );
        assert!(outcome.carried);
        assert_eq!(
            store.get(&new.primary_key()),
            Some(PositionEntry::Number(72.0))
        );
        assert_eq!(
            store.get(&new.content_alias_key().unwrap()),
            Some(PositionEntry::Number(72.0))
        );
        assert!(!store.contains(&old.primary_key()));
        assert!(!store.contains(&meta_key(&old.primary_key())));
        assert_eq!(
            store.get(&old.content_alias_key().unwrap()),
            None,
            "the old content alias is an index and is never retired by a carry"
        );
    }

    #[test]
    fn a_failed_verification_keeps_the_old_entry_and_reports_nothing_carried() {
        let old = identity("old-bytes", "old-sha");
        let new = identity("new-bytes", "new-sha");
        let mut store = MemoryStore::default();
        store
            .entries
            .insert(old.primary_key(), PositionEntry::Number(31.0));
        store.fail_sync = true;
        let mut live = LivePositions::default();
        let outcome = carry(
            Some(&old),
            PositionEntry::Number(72.0),
            &access(&new, &[]),
            &mut store,
            &mut live,
        );
        assert!(!outcome.carried);
        assert!(!outcome.warnings.is_empty());
        assert!(store.contains(&old.primary_key()));
        // The new value may already be staged in memory; what matters is that the carry did not
        // report success and the old entry was never removed.
    }

    #[test]
    fn pruning_drops_missing_paths_and_keeps_live_documents_and_markers() {
        let dead = identity("dead", "dead-sha");
        let live_identity = identity("live", "live-sha");
        let mut store = MemoryStore::default();
        for (id, path, value) in [
            (&dead, "/gone/dead.pdf", 11.0),
            (&live_identity, "/gone/live.pdf", 21.0),
        ] {
            store
                .entries
                .insert(id.primary_key(), PositionEntry::Number(value));
            store.entries.insert(
                meta_key(&id.primary_key()),
                PositionEntry::Meta {
                    path: path.into(),
                    content: id.content_sha256.clone(),
                },
            );
            store.entries.insert(
                id.content_alias_key().unwrap(),
                PositionEntry::Number(value),
            );
            store.entries.insert(
                alias_time_key(id.content_sha256.as_deref().unwrap()),
                PositionEntry::Number(900_000.0),
            );
        }
        store.entries.insert(
            migration_marker_key("/gone/dead.pdf"),
            PositionEntry::Text(dead.primary_key()),
        );
        let legacy_key = "readingPosition:/gone/legacy.pdf".to_owned();
        store
            .entries
            .insert(legacy_key.clone(), PositionEntry::Number(9.0));
        let mut live = LivePositions::default();
        live.mark(&live_identity);
        let report = prune(&mut store, &live, 1_000_000.0, |_| false);
        assert_eq!(report.removed_primaries, 1);
        assert!(!store.contains(&dead.primary_key()));
        assert!(!store.contains(&meta_key(&dead.primary_key())));
        assert!(store.contains(&live_identity.primary_key()));
        assert!(
            store.contains(&live_identity.content_alias_key().unwrap()),
            "an alias a surviving primary references is kept"
        );
        assert!(
            store.contains(&migration_marker_key("/gone/dead.pdf")),
            "migration markers are never pruned"
        );
        assert_eq!(
            store.get(&legacy_key),
            Some(PositionEntry::Number(9.0)),
            "a historical key is never written or deleted by pruning"
        );
    }

    #[test]
    fn unreferenced_aliases_expire_and_the_total_is_capped() {
        let mut store = MemoryStore::default();
        let old = content_key(&format!("{:064x}", 1));
        store
            .entries
            .insert(old.clone(), PositionEntry::Number(1.0));
        store.entries.insert(
            alias_time_key(&format!("{:064x}", 1)),
            PositionEntry::Number(0.0),
        );
        let live = LivePositions::default();
        let report = prune(&mut store, &live, ALIAS_LIFETIME_SECONDS + 60.0, |_| false);
        assert_eq!(report.removed_aliases, 1);
        assert!(!store.contains(&old));

        let mut store = MemoryStore::default();
        for index in 0..(ALIAS_LIMIT + 8) {
            let sha = format!("{:064x}", index + 1);
            store
                .entries
                .insert(content_key(&sha), PositionEntry::Number(index as f64));
            store.entries.insert(
                alias_time_key(&sha),
                PositionEntry::Number(1_000_000.0 - index as f64),
            );
        }
        let report = prune(&mut store, &live, 1_000_000.0, |_| false);
        assert_eq!(report.removed_aliases, 8);
        assert_eq!(
            store
                .keys()
                .iter()
                .filter(|key| key.starts_with(CONTENT_PREFIX))
                .count(),
            ALIAS_LIMIT
        );
    }

    #[test]
    fn unreadable_entries_are_kept_and_counted() {
        let mut store = MemoryStore::default();
        store.unreadable.insert(content_key("unknown-sha"));
        store
            .unreadable
            .insert(meta_key("readingPosition:v2:document:opaque"));
        store.entries.insert(
            "readingPosition:v2:document:opaque".to_owned(),
            PositionEntry::Number(1.0),
        );
        let live = LivePositions::default();
        let report = prune(&mut store, &live, 1_000_000.0, |_| false);
        assert_eq!(report.removed_primaries, 0);
        assert_eq!(report.removed_aliases, 0);
        assert!(report.kept_unreadable >= 2);
        assert!(store.contains(&content_key("unknown-sha")));
        assert!(store.contains("readingPosition:v2:document:opaque"));
    }

    #[test]
    fn a_failed_sync_during_lookup_does_not_adopt_the_alias() {
        let id = identity("copy-bytes", "shared-sha");
        let mut store = MemoryStore::default();
        store
            .entries
            .insert(content_key("shared-sha"), PositionEntry::Number(88.0));
        store.fail_sync = true;
        let mut live = LivePositions::default();
        let found = lookup(&access(&id, &[]), &mut store, &mut live);
        assert_eq!(found.value, None);
        assert!(!found.adopted_alias);
        assert!(!found.warnings.is_empty());
    }
}

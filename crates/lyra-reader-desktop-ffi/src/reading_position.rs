//! Qt adapter for the shared reading-position identity rule.
//!
//! The rule itself lives in [`lyra_reader_session::reading_position`] and is the port of the
//! macOS `ReadingPositionStore`. This module only supplies what Qt needs around it:
//!
//! * a durable, verified JSON file store for the same key shapes the macOS store writes, kept
//!   outside the document cache so a cache sweep cannot forget where the reader was;
//! * translation of the Qt view state (an opaque JSON object) into a [`PositionEntry`];
//! * translation of the Qt shell's historical `reader/positions/<sha256(url)>` entries into
//!   ordered [`LegacyEntry`] keys, with the keys to retire returned to the shell so Qt can remove
//!   them from `QSettings` only after the migration landed;
//! * the synchronous C entry point `lyra_reader_desktop_reading_position`, which does no PDFium,
//!   document-handle or UI work and is safe to call from the Qt main thread on the debounced
//!   position-save path.
//!
//! The file is only rewritten when the rule changed something, and every rewrite goes through
//! the document cache's atomic write (temporary file, fsync, byte verification, rename, parent
//! fsync). A file that cannot be decoded is reported as an error and left byte-identical: the
//! adapter never turns an unreadable store into an empty one.

use crate::document_cache::{atomic_write, private_directory, read_optional_bounded};
use lyra_reader_session::reading_position::{
    self, LegacyEntry, LivePositions, PositionAccess, PositionEntry, PositionStore,
    ReadingPositionIdentity,
};
use serde::Deserialize;
use serde_json::{Map, Value, json};
use std::{
    collections::BTreeMap,
    fs,
    path::{Path, PathBuf},
    sync::atomic::{AtomicBool, Ordering},
};

/// The largest request the synchronous entry point accepts. A Qt view state is a few hundred
/// bytes; the bound only exists so a damaged caller cannot make the boundary allocate blindly.
const MAX_REQUEST_BYTES: usize = 4 * 1024 * 1024;
/// The largest position store file this adapter reads.
const MAX_STORE_BYTES: u64 = 16 * 1024 * 1024;
/// The only store format version this adapter writes and reads.
const STORE_VERSION: u64 = 1;

/// The once-per-process prune switch, mirroring the macOS store's `didPrune`.
static DID_PRUNE: AtomicBool = AtomicBool::new(false);

/// The persistent store for one shell.
///
/// Values are tagged so a payload, a number, a marker and ownership metadata can never be
/// confused. Keys and values this module does not understand are preserved byte-for-byte on the
/// next rewrite; they are never treated as deletable cache entries.
struct FileStore {
    path: PathBuf,
    /// Held for the lifetime of the store; released when the store is dropped.
    _lock: fs::File,
    entries: BTreeMap<String, Value>,
    /// Unknown top-level fields from a newer writer, preserved across rewrites.
    extra: Map<String, Value>,
    dirty: bool,
}

impl FileStore {
    fn open(path: &Path) -> Result<Self, String> {
        if !path.is_absolute() {
            return Err("The reading-position store path must be absolute.".into());
        }
        let parent = path
            .parent()
            .filter(|parent| !parent.as_os_str().is_empty())
            .ok_or("The reading-position store path has no parent directory.")?;
        private_directory(parent)?;
        let lock_path = lock_path(path);
        let mut options = fs::OpenOptions::new();
        options.create(true).truncate(false).read(true).write(true);
        #[cfg(unix)]
        {
            use std::os::unix::fs::OpenOptionsExt;
            options.mode(0o600);
        }
        let lock = options
            .open(&lock_path)
            .map_err(|error| format!("The reading-position store could not be opened: {error}"))?;
        fs2::FileExt::try_lock_exclusive(&lock).map_err(|error| {
            format!("Another window is saving the reading position. The saved position was kept: {error}")
        })?;

        let mut store = Self {
            path: path.to_path_buf(),
            _lock: lock,
            entries: BTreeMap::new(),
            extra: Map::new(),
            dirty: false,
        };
        let Some(bytes) = read_optional_bounded(path, MAX_STORE_BYTES)? else {
            return Ok(store);
        };
        let document: Value = serde_json::from_slice(&bytes).map_err(|error| {
            format!("The saved reading positions could not be read; their data was kept: {error}")
        })?;
        let Value::Object(mut document) = document else {
            return Err(
                "The saved reading positions are not a JSON object; their data was kept.".into(),
            );
        };
        if let Some(version) = document.get("version")
            && version.as_u64() != Some(STORE_VERSION)
        {
            return Err(format!(
                "The saved reading positions use unsupported format version {version}; their data was kept."
            ));
        }
        document.remove("version");
        if let Some(entries) = document.remove("entries") {
            let Value::Object(entries) = entries else {
                return Err(
                    "The saved reading positions have no readable entry table; their data was kept."
                        .into(),
                );
            };
            store.entries = entries.into_iter().collect();
        }
        store.extra = document;
        Ok(store)
    }
}

impl Drop for FileStore {
    fn drop(&mut self) {
        // Closing one descriptor does not release flock while a concurrently spawned child
        // still holds its inherited open-file description. End the transaction explicitly;
        // private aliases must not prolong the store's exclusive write ownership.
        if let Err(error) = fs2::FileExt::unlock(&self._lock) {
            // Drop cannot return an error. Closing our descriptor still runs below, and a
            // subsequent operation fails safely if an inherited descriptor retains the lock.
            eprintln!("lyra-reader-position: could not release the completed store lock: {error}");
        }
    }
}

fn lock_path(path: &Path) -> PathBuf {
    let mut name = path.file_name().unwrap_or_default().to_os_string();
    name.push(".lock");
    path.with_file_name(name)
}

fn encode_entry(entry: &PositionEntry) -> Value {
    match entry {
        PositionEntry::Number(number) => json!({"kind":"number","value":number}),
        PositionEntry::Text(text) => json!({"kind":"text","text":text}),
        PositionEntry::Meta { path, content } => {
            json!({"kind":"meta","path":path,"content":content})
        }
        PositionEntry::Payload(payload) => json!({"kind":"payload","text":payload}),
    }
}

fn decode_entry(value: &Value) -> Option<PositionEntry> {
    let object = value.as_object()?;
    match object.get("kind")?.as_str()? {
        "number" => object.get("value")?.as_f64().map(PositionEntry::Number),
        "text" => object
            .get("text")?
            .as_str()
            .map(|text| PositionEntry::Text(text.to_owned())),
        "meta" => Some(PositionEntry::Meta {
            path: object.get("path")?.as_str()?.to_owned(),
            content: object
                .get("content")
                .and_then(Value::as_str)
                .map(str::to_owned),
        }),
        "payload" => object
            .get("text")?
            .as_str()
            .map(|text| PositionEntry::Payload(text.to_owned())),
        _ => None,
    }
}

impl PositionStore for FileStore {
    fn get(&self, key: &str) -> Option<PositionEntry> {
        self.entries.get(key).and_then(decode_entry)
    }

    fn contains(&self, key: &str) -> bool {
        self.entries.contains_key(key)
    }

    fn set(&mut self, key: &str, entry: PositionEntry) {
        self.entries.insert(key.to_owned(), encode_entry(&entry));
        self.dirty = true;
    }

    fn remove(&mut self, key: &str) {
        if self.entries.remove(key).is_some() {
            self.dirty = true;
        }
    }

    fn keys(&self) -> Vec<String> {
        self.entries.keys().cloned().collect()
    }

    fn synchronize(&mut self) -> Result<(), String> {
        if !self.dirty {
            return Ok(());
        }
        let mut document = Map::new();
        document.insert("version".into(), json!(STORE_VERSION));
        for (key, value) in &self.extra {
            document.insert(key.clone(), value.clone());
        }
        let entries: Map<String, Value> = self
            .entries
            .iter()
            .map(|(key, value)| (key.clone(), value.clone()))
            .collect();
        document.insert("entries".into(), Value::Object(entries));
        let bytes = serde_json::to_vec(&Value::Object(document))
            .map_err(|error| format!("The reading position could not be encoded: {error}"))?;
        atomic_write(&self.path, &bytes)?;
        let written = fs::read(&self.path)
            .map_err(|error| format!("The saved reading position could not be re-read: {error}"))?;
        if written != bytes {
            return Err(
                "The saved reading position could not be verified after writing; the file was kept."
                    .into(),
            );
        }
        self.dirty = false;
        Ok(())
    }
}

/// The shell value as a rule entry.
///
/// The tagged shape is accepted so a caller can hand back an entry it read; every other JSON
/// value is the shell's own payload (the Qt view state) and keeps its exact JSON text.
fn entry_from_value(value: &Value) -> Option<PositionEntry> {
    match value {
        Value::Null => None,
        Value::Number(number) => number.as_f64().map(PositionEntry::Number),
        Value::String(text) => Some(PositionEntry::Text(text.clone())),
        Value::Object(object) if is_tagged_entry(object) => decode_entry(value),
        other => Some(PositionEntry::Payload(
            serde_json::to_string(other).unwrap_or_else(|_| "null".into()),
        )),
    }
}

/// Whether an object is one of this adapter's own tagged entries rather than a shell value.
///
/// A Qt view state is an arbitrary object (page, zoom, viewportAnchor…). Requiring the exact tag
/// and field set keeps a payload that happens to contain a `kind` key from being misread as
/// storage metadata.
fn is_tagged_entry(object: &Map<String, Value>) -> bool {
    matches!(
        object.get("kind").and_then(Value::as_str),
        Some("number" | "text" | "meta" | "payload")
    ) && object
        .keys()
        .all(|key| matches!(key.as_str(), "kind" | "value" | "text" | "path" | "content"))
}

fn entry_to_value(entry: &PositionEntry) -> Value {
    match entry {
        PositionEntry::Number(number) => json!(number),
        PositionEntry::Text(text) => json!(text),
        PositionEntry::Meta { path, content } => json!({"path":path,"content":content}),
        PositionEntry::Payload(payload) => {
            serde_json::from_str(payload).unwrap_or_else(|_| Value::String(payload.clone()))
        }
    }
}

#[derive(Deserialize)]
struct IdentityRequest {
    #[serde(default)]
    canonical_path: Option<String>,
    #[serde(default)]
    document_id: Option<String>,
    #[serde(default)]
    content_sha256: Option<String>,
}

#[derive(Deserialize)]
struct LegacyRequest {
    key: String,
    #[serde(default)]
    entry: Option<Value>,
}

#[derive(Deserialize)]
struct Request {
    op: String,
    #[serde(default)]
    store: Option<String>,
    #[serde(default)]
    opened_path: Option<String>,
    #[serde(default)]
    canonical_path: Option<String>,
    #[serde(default)]
    document_id: Option<String>,
    #[serde(default)]
    content_sha256: Option<String>,
    #[serde(default)]
    entry: Option<Value>,
    #[serde(default)]
    from: Option<IdentityRequest>,
    #[serde(default)]
    legacy: Vec<LegacyRequest>,
    #[serde(default)]
    live: Vec<IdentityRequest>,
    #[serde(default)]
    now: Option<f64>,
}

fn now_seconds(request: &Request) -> f64 {
    request
        .now
        .unwrap_or_else(|| (chrono::Utc::now().timestamp_millis() as f64) / 1000.0)
}

fn identity_from(
    canonical_path: Option<&str>,
    opened_path: Option<&str>,
    document_id: Option<&str>,
    content_sha256: Option<&str>,
) -> Result<ReadingPositionIdentity, String> {
    let canonical = match canonical_path.filter(|path| !path.is_empty()) {
        Some(path) => path.to_owned(),
        None => {
            let opened = opened_path
                .filter(|path| !path.is_empty())
                .ok_or("The reading-position request has no document path.")?;
            reading_position::canonical_path_for(Path::new(opened))?
        }
    };
    Ok(ReadingPositionIdentity::new(
        canonical,
        document_id,
        content_sha256,
    ))
}

fn request_identity(request: &Request) -> Result<ReadingPositionIdentity, String> {
    identity_from(
        request.canonical_path.as_deref(),
        request.opened_path.as_deref(),
        request.document_id.as_deref(),
        request.content_sha256.as_deref(),
    )
}

fn legacy_entries(request: &Request) -> Vec<LegacyEntry> {
    request
        .legacy
        .iter()
        .map(|legacy| LegacyEntry {
            key: legacy.key.clone(),
            value: legacy.entry.as_ref().and_then(entry_from_value),
        })
        .collect()
}

fn open_store(request: &Request) -> Result<FileStore, String> {
    let store = request
        .store
        .as_deref()
        .filter(|store| !store.is_empty())
        .ok_or("The reading-position request has no store path.")?;
    FileStore::open(Path::new(store))
}

fn identity_json(identity: &ReadingPositionIdentity) -> Value {
    json!({
        "document_id": identity.document_id,
        "canonical_path": identity.canonical_path,
        "content_sha256": identity.content_sha256,
        "primary_key": identity.primary_key(),
        "content_alias_key": identity.content_alias_key(),
    })
}

fn command(request: Request) -> Result<Value, String> {
    match request.op.as_str() {
        "load" => {
            let identity = request_identity(&request)?;
            let legacy = legacy_entries(&request);
            let mut store = open_store(&request)?;
            let access = PositionAccess {
                identity: &identity,
                legacy: &legacy,
                now: now_seconds(&request),
            };
            let mut live = LivePositions::default();
            let found = reading_position::lookup(&access, &mut store, &mut live);
            Ok(json!({
                "identity": identity_json(&identity),
                "value": found.value.as_ref().map(entry_to_value),
                "adopted_alias": found.adopted_alias,
                "migrated_legacy": found.migrated_legacy,
                "legacy_removals": found.legacy_removals,
                "warnings": found.warnings,
            }))
        }
        "save" => {
            let identity = request_identity(&request)?;
            let value = request
                .entry
                .as_ref()
                .and_then(entry_from_value)
                .ok_or("The reading-position save has no value.")?;
            let legacy = legacy_entries(&request);
            let mut store = open_store(&request)?;
            let access = PositionAccess {
                identity: &identity,
                legacy: &legacy,
                now: now_seconds(&request),
            };
            let mut live = LivePositions::default();
            let outcome = reading_position::save(value, &access, &mut store, &mut live);
            Ok(json!({
                "identity": identity_json(&identity),
                "legacy_removals": outcome.legacy_removals,
                "warnings": outcome.warnings,
            }))
        }
        "carry" => {
            let identity = request_identity(&request)?;
            let value = request
                .entry
                .as_ref()
                .and_then(entry_from_value)
                .ok_or("The reading-position carry has no value.")?;
            let from = match request.from.as_ref() {
                Some(from) => Some(identity_from(
                    from.canonical_path.as_deref(),
                    request.opened_path.as_deref(),
                    from.document_id.as_deref(),
                    from.content_sha256.as_deref(),
                )?),
                None => None,
            };
            let legacy = legacy_entries(&request);
            let mut store = open_store(&request)?;
            let access = PositionAccess {
                identity: &identity,
                legacy: &legacy,
                now: now_seconds(&request),
            };
            let mut live = LivePositions::default();
            let outcome =
                reading_position::carry(from.as_ref(), value, &access, &mut store, &mut live);
            Ok(json!({
                "identity": identity_json(&identity),
                "carried": outcome.carried,
                "legacy_removals": outcome.legacy_removals,
                "warnings": outcome.warnings,
            }))
        }
        "prune" | "prune_if_needed" => {
            if request.op == "prune_if_needed" && DID_PRUNE.swap(true, Ordering::SeqCst) {
                return Ok(json!({"prune":null,"skipped":true}));
            }
            let mut identities = Vec::new();
            for live in &request.live {
                let Some(canonical_path) = live
                    .canonical_path
                    .as_deref()
                    .filter(|path| !path.is_empty())
                else {
                    // A live document without a usable path cannot be protected by key; the
                    // existence check still keeps any entry whose file is still on disk.
                    continue;
                };
                identities.push(ReadingPositionIdentity::new(
                    canonical_path,
                    live.document_id.as_deref(),
                    live.content_sha256.as_deref(),
                ));
            }
            let live = LivePositions::from_identities(&identities);
            let mut store = open_store(&request)?;
            let report =
                reading_position::prune(&mut store, &live, now_seconds(&request), |path| {
                    Path::new(path).exists()
                });
            Ok(json!({
                "prune": {
                    "removed_primaries": report.removed_primaries,
                    "removed_aliases": report.removed_aliases,
                    "kept_unreadable": report.kept_unreadable,
                },
                "skipped": false,
            }))
        }
        "identity" => {
            let identity = request_identity(&request)?;
            let spellings = reading_position::legacy_spellings(
                request
                    .opened_path
                    .as_deref()
                    .unwrap_or(&identity.canonical_path),
                &identity.canonical_path,
            );
            Ok(json!({
                "identity": identity_json(&identity),
                "legacy_spellings": spellings,
                "legacy_keys": reading_position::legacy_keys(&spellings),
            }))
        }
        other => Err(format!(
            "The reading-position operation {other:?} is not supported."
        )),
    }
}

/// Reads or writes saved reading positions for the Qt shell.
///
/// The request is a bounded UTF-8 JSON object with one of the operations `load`, `save`, `carry`,
/// `prune`, `prune_if_needed` or `identity`. Identity is the engine's document identity:
/// `canonical_path`, `document_id` and `content_sha256`. The shell supplies its historical
/// `reader/positions/<hash>` entries as `legacy` in lookup order; the response lists the keys it
/// may now retire from `QSettings`.
///
/// This call performs only string, filesystem and JSON work. It never touches PDFium, a document
/// handle or UI state, so the Qt host may call it synchronously on its position-save path.
///
/// # Safety
/// `request` spans `request_len` readable bytes (rejected above 4 MiB without access). `output`
/// and `error` are distinct, writable, zero-initialized buffers that the caller frees exactly once
/// with `lyra_reader_desktop_buffer_free`. Output is left untouched on failure.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn lyra_reader_desktop_reading_position(
    request: *const u8,
    request_len: usize,
    output: *mut crate::Buffer,
    error: *mut crate::Buffer,
) -> bool {
    // SAFETY: the caller retains the request bytes and the distinct output/error buffers for this
    // call; the shared helpers check null/UTF-8/bounds before forming any slice.
    unsafe {
        crate::run(error, || {
            if request_len > MAX_REQUEST_BYTES {
                return Err("The reading-position request exceeds its supported size.".into());
            }
            if output.is_null() {
                return Err("The reading-position response buffer is missing.".into());
            }
            let decoded: Request = serde_json::from_slice(crate::bytes(request, request_len)?)
                .map_err(|error| format!("The reading-position request is invalid: {error}"))?;
            let response = command(decoded)?;
            output.write(crate::Buffer::owned(
                serde_json::to_vec(&response).map_err(|error| error.to_string())?,
            ));
            Ok(())
        })
    }
    .is_some()
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;
    use sha2::{Digest, Sha256};
    use std::os::unix::fs::symlink;

    struct Fixture(PathBuf);

    impl Fixture {
        fn new() -> Self {
            let root = std::env::temp_dir().join(format!(
                "lyra-reading-position-{}",
                crate::marks::uuid().unwrap()
            ));
            fs::create_dir(&root).unwrap();
            Self(root)
        }

        fn path(&self, name: &str) -> PathBuf {
            self.0.join(name)
        }

        fn store(&self) -> PathBuf {
            self.0.join("reading-positions.json")
        }

        fn document(&self, name: &str, bytes: &[u8]) -> PathBuf {
            let path = self.path(name);
            fs::write(&path, bytes).unwrap();
            path
        }

        fn identity(&self, path: &Path, bytes: &[u8]) -> Value {
            let canonical = reading_position::canonical_path_for(path).unwrap();
            let sha = sha256_hex(bytes);
            // The engine's DocumentId is the canonical path plus the content digest; the rule
            // only needs a stable identity with those two halves, so the test derives one the
            // same way (the real key recipe is domain-separated in lyra-reader-ffi).
            let document_id = sha256_hex(format!("{canonical}\0{sha}").as_bytes());
            json!({
                "opened_path": path.to_string_lossy(),
                "canonical_path": canonical,
                "document_id": document_id,
                "content_sha256": sha,
            })
        }

        fn call(&self, mut request: Value) -> Value {
            request["store"] = json!(self.store());
            self.call_without_store(request)
        }

        fn call_without_store(&self, request: Value) -> Value {
            command(serde_json::from_value(request).unwrap()).unwrap()
        }

        fn load(&self, identity: &Value, legacy: Value) -> Value {
            let mut request = identity.clone();
            request["op"] = json!("load");
            request["legacy"] = legacy;
            self.call(request)
        }

        fn save(&self, identity: &Value, entry: Value) -> Value {
            let mut request = identity.clone();
            request["op"] = json!("save");
            request["entry"] = entry;
            self.call(request)
        }

        fn carry(&self, identity: &Value, from: Value, entry: Value) -> Value {
            let mut request = identity.clone();
            request["op"] = json!("carry");
            request["from"] = from;
            request["entry"] = entry;
            self.call(request)
        }

        fn prune(&self, live: Value) -> Value {
            self.call(json!({"op":"prune","live":live,"now":1_000_000.0}))
        }

        fn raw_store(&self) -> Value {
            serde_json::from_slice(&fs::read(self.store()).unwrap()).unwrap()
        }
    }

    impl Drop for Fixture {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(&self.0);
        }
    }

    fn sha256_hex(bytes: &[u8]) -> String {
        Sha256::digest(bytes)
            .iter()
            .map(|b| format!("{b:02x}"))
            .collect()
    }

    fn view(page: u32, offset: f64) -> Value {
        json!({
            "page": page,
            "zoom": 1.25,
            "zoomPercent": 125,
            "fitPreset": "width",
            "fitting": false,
            "layout": "Continuous",
            "gap": 12,
            "pageSelection": [0, page],
            "pageSelectionAnchor": 0,
            "pageSelectionDocument": "file:///synthetic.pdf",
            "viewportAnchor": {"page": page, "y": offset},
            "offset": offset,
        })
    }

    #[test]
    fn dropping_a_store_releases_a_lock_retained_by_a_duplicated_descriptor() {
        let fixture = Fixture::new();
        let store = FileStore::open(&fixture.store()).unwrap();
        // A concurrent process spawn can inherit the same open-file description until exec.
        let inherited = store._lock.try_clone().unwrap();
        assert!(FileStore::open(&fixture.store()).is_err());
        drop(store);
        let next = FileStore::open(&fixture.store())
            .expect("a completed transaction must release its lock even while an alias is open");
        drop(inherited);
        assert!(FileStore::open(&fixture.store()).is_err());
        drop(next);
        assert!(FileStore::open(&fixture.store()).is_ok());
    }

    #[test]
    fn a_symlink_and_its_target_share_one_identity() {
        let fixture = Fixture::new();
        let bytes = b"%PDF-1.7 symlink fixture";
        let target = fixture.document("target.pdf", bytes);
        let link = fixture.path("link.pdf");
        symlink(&target, &link).unwrap();

        let target_identity = fixture.identity(&target, bytes);
        let link_identity = fixture.identity(&link, bytes);
        assert_eq!(
            target_identity["canonical_path"], link_identity["canonical_path"],
            "the engine resolves the link to the target's canonical path"
        );
        assert_eq!(target_identity["document_id"], link_identity["document_id"]);

        fixture.save(&target_identity, view(3, 812.5));
        let restored = fixture.load(&link_identity, json!([]));
        assert_eq!(restored["value"], view(3, 812.5));
        assert_eq!(
            restored["identity"]["primary_key"],
            json!(document_key(&target_identity))
        );
    }

    fn document_key(identity: &Value) -> String {
        format!(
            "readingPosition:v2:document:{}",
            identity["document_id"].as_str().unwrap()
        )
    }

    #[test]
    fn a_copy_with_unchanged_bytes_restores_then_keeps_its_own_position() {
        let fixture = Fixture::new();
        let bytes = b"%PDF-1.7 copy fixture";
        let original = fixture.document("original.pdf", bytes);
        let original_identity = fixture.identity(&original, bytes);
        fixture.save(&original_identity, view(2, 410.0));

        let copy = fixture.document("copy.pdf", bytes);
        let copy_identity = fixture.identity(&copy, bytes);
        assert_ne!(
            original_identity["document_id"], copy_identity["document_id"],
            "a copy is a different DocumentId"
        );
        let restored = fixture.load(&copy_identity, json!([]));
        assert_eq!(restored["value"], view(2, 410.0));
        assert_eq!(restored["adopted_alias"], json!(true));
        let copy_primary = restored["identity"]["primary_key"].as_str().unwrap();
        assert!(fixture.raw_store()["entries"].get(copy_primary).is_some());

        // The copy saves its own position; the original keeps its entry and its own value, while
        // the shared content alias now follows the most recent save.
        fixture.save(&copy_identity, view(5, 900.0));
        let original_again = fixture.load(&original_identity, json!([]));
        assert_eq!(original_again["value"], view(2, 410.0));
        let copy_again = fixture.load(&copy_identity, json!([]));
        assert_eq!(copy_again["value"], view(5, 900.0));
        assert_eq!(
            fixture.load(
                &fixture.identity(&fixture.path("unseen.pdf"), bytes),
                json!([])
            )["value"],
            view(5, 900.0),
            "the content alias follows the most recent save of those bytes"
        );
    }

    #[test]
    fn a_rename_restores_the_old_position_and_a_new_revision_does_not() {
        let fixture = Fixture::new();
        let bytes = b"%PDF-1.7 rename fixture";
        let original = fixture.document("before.pdf", bytes);
        let original_identity = fixture.identity(&original, bytes);
        fixture.save(&original_identity, view(4, 333.0));

        let renamed = fixture.path("after.pdf");
        fs::rename(&original, &renamed).unwrap();
        let renamed_identity = fixture.identity(&renamed, bytes);
        assert_eq!(
            fixture.load(&renamed_identity, json!([]))["value"],
            view(4, 333.0)
        );

        // A different revision at the same path must not inherit the old bytes' position.
        let new_bytes = b"%PDF-1.7 rename fixture v2";
        fixture.document("after.pdf", new_bytes);
        let replaced_identity = fixture.identity(&renamed, new_bytes);
        let replaced = fixture.load(&replaced_identity, json!([]));
        assert_eq!(replaced["value"], Value::Null);
        assert_eq!(
            fixture.load(&original_identity, json!([]))["value"],
            view(4, 333.0),
            "the pre-rename entry is kept until pruning, not deleted by opening another file"
        );
        // The old path no longer exists, so the next prune retires that primary. Its content
        // alias stays: the same bytes still exist under the new path, and a document that asks
        // for them again may legitimately adopt the alias.
        let report = fixture.prune(json!([]));
        assert_eq!(report["prune"]["removed_primaries"], json!(1));
        assert!(
            fixture.raw_store()["entries"]
                .get(document_key(&original_identity))
                .is_none(),
            "pruning drops a primary whose recorded path no longer exists"
        );
        assert!(
            fixture.raw_store()["entries"]
                .get(format!(
                    "readingPosition:v2:content:{}",
                    original_identity["content_sha256"].as_str().unwrap()
                ))
                .is_some(),
            "the shared content alias survives while the bytes exist under another path"
        );
    }

    #[test]
    fn the_same_path_with_different_bytes_does_not_inherit_the_position() {
        let fixture = Fixture::new();
        let path = fixture.document("paper.pdf", b"%PDF-1.7 revision one");
        let first = fixture.identity(&path, b"%PDF-1.7 revision one");
        fixture.save(&first, view(1, 120.0));

        fixture.document("paper.pdf", b"%PDF-1.7 revision two");
        let second = fixture.identity(&path, b"%PDF-1.7 revision two");
        assert_eq!(fixture.load(&second, json!([]))["value"], Value::Null);
    }

    #[test]
    fn an_explicit_save_carries_the_position_to_the_new_identity() {
        let fixture = Fixture::new();
        let old_bytes = b"%PDF-1.7 before save";
        let path = fixture.document("paper.pdf", old_bytes);
        let old_identity = fixture.identity(&path, old_bytes);
        fixture.save(&old_identity, view(6, 640.0));

        let new_bytes = b"%PDF-1.7 after save";
        fixture.document("paper.pdf", new_bytes);
        let new_identity = fixture.identity(&path, new_bytes);
        let carried = fixture.carry(
            &new_identity,
            json!({
                "canonical_path": old_identity["canonical_path"],
                "document_id": old_identity["document_id"],
                "content_sha256": old_identity["content_sha256"],
            }),
            view(6, 640.0),
        );
        assert_eq!(carried["carried"], json!(true));
        assert_eq!(
            fixture.load(&new_identity, json!([]))["value"],
            view(6, 640.0)
        );
        let entries = fixture.raw_store()["entries"].clone();
        assert!(
            entries.get(document_key(&old_identity)).is_none(),
            "the old primary is retired only after the new one was verified"
        );
        assert!(
            entries
                .get(format!(
                    "readingPosition:v2:content:{}",
                    old_identity["content_sha256"].as_str().unwrap()
                ))
                .is_some(),
            "an old content alias is never retired by a carry"
        );
    }

    #[test]
    fn a_failed_carry_verification_keeps_the_old_entry() {
        let fixture = Fixture::new();
        let old_bytes = b"%PDF-1.7 before failed carry";
        let path = fixture.document("paper.pdf", old_bytes);
        let old_identity = fixture.identity(&path, old_bytes);
        fixture.save(&old_identity, view(2, 200.0));
        // Make the store directory read-only so the verified write cannot land while the old
        // file stays readable.
        let original_permissions = fs::metadata(&fixture.0).unwrap().permissions();
        let mut permissions = original_permissions.clone();
        {
            use std::os::unix::fs::PermissionsExt;
            permissions.set_mode(0o500);
        }
        fs::set_permissions(&fixture.0, permissions).unwrap();

        let new_identity = json!({
            "canonical_path": old_identity["canonical_path"],
            "document_id": "synthetic-new-id",
            "content_sha256": "synthetic-new-sha",
        });
        let mut request = new_identity.clone();
        request["op"] = json!("carry");
        request["store"] = json!(fixture.store());
        request["from"] = json!({
            "canonical_path": old_identity["canonical_path"],
            "document_id": old_identity["document_id"],
        });
        request["entry"] = view(2, 200.0);
        let outcome = command(serde_json::from_value(request).unwrap()).unwrap();
        fs::set_permissions(&fixture.0, original_permissions).unwrap();
        assert_eq!(outcome["carried"], json!(false));
        assert!(!outcome["warnings"].as_array().unwrap().is_empty());
        let entries = fixture.raw_store()["entries"].clone();
        assert!(
            entries.get(document_key(&old_identity)).is_some(),
            "the old entry is kept when the new write cannot be verified"
        );
    }

    #[test]
    fn legacy_entries_migrate_exactly_once_and_are_returned_for_retirement() {
        let fixture = Fixture::new();
        let bytes = b"%PDF-1.7 legacy fixture";
        let path = fixture.document("legacy.pdf", bytes);
        let identity = fixture.identity(&path, bytes);
        let legacy = json!([
            {"key": "reader/positions/hash-one", "entry": view(7, 700.0)},
            {"key": "reader/positions/hash-two", "entry": view(8, 800.0)},
        ]);
        let first = fixture.load(&identity, legacy.clone());
        assert_eq!(first["value"], view(7, 700.0));
        assert_eq!(first["migrated_legacy"], json!(true));
        assert_eq!(
            first["legacy_removals"],
            json!(["reader/positions/hash-one", "reader/positions/hash-two"]),
            "every historical key that carried a value is retired after the verified write"
        );

        // Exactly once: a leftover historical value must not override the identity key even when
        // the shell could not delete it.
        let second = fixture.load(&identity, legacy);
        assert_eq!(second["value"], view(7, 700.0));
        assert_eq!(second["migrated_legacy"], json!(false));
        assert_eq!(second["legacy_removals"], json!([]));

        // A replacement at the same path matches the marker of the consumed identity, not the new
        // bytes, so it is never migrated from the raw entry.
        let new_bytes = b"%PDF-1.7 legacy fixture replaced";
        fixture.document("legacy.pdf", new_bytes);
        let replacement = fixture.identity(&fixture.path("legacy.pdf"), new_bytes);
        let refused = fixture.load(
            &replacement,
            json!([{"key": "reader/positions/hash-one", "entry": view(9, 900.0)}]),
        );
        assert_eq!(refused["value"], Value::Null);
        assert_eq!(refused["migrated_legacy"], json!(false));
    }

    #[test]
    fn unreadable_entries_and_unknown_fields_are_preserved() {
        let fixture = Fixture::new();
        let bytes = b"%PDF-1.7 unreadable fixture";
        let path = fixture.document("paper.pdf", bytes);
        let identity = fixture.identity(&path, bytes);
        // A store written by a newer/unknown producer: an unknown top-level field and an entry
        // whose tagged shape this build does not understand.
        fs::write(
            fixture.store(),
            serde_json::to_vec(&json!({
                "version": 1,
                "writer": "future-build",
                "entries": {
                    "readingPosition:v2:document:opaque": {"kind": "future", "value": 1},
                    "readingPosition:v2:content:unknownsha": {"kind": "future", "value": 2},
                },
            }))
            .unwrap(),
        )
        .unwrap();

        fixture.save(&identity, view(3, 300.0));
        let stored = fixture.raw_store();
        assert_eq!(stored["writer"], json!("future-build"));
        assert_eq!(
            stored["entries"]["readingPosition:v2:document:opaque"],
            json!({"kind":"future","value":1}),
            "an entry this build cannot read is preserved on rewrite"
        );
        assert_eq!(
            stored["entries"]["readingPosition:v2:content:unknownsha"],
            json!({"kind":"future","value":2})
        );

        let report = fixture.prune(json!([]));
        assert_eq!(report["prune"]["removed_primaries"], json!(0));
        assert_eq!(report["prune"]["removed_aliases"], json!(0));
        let stored = fixture.raw_store();
        assert!(
            stored["entries"]
                .get("readingPosition:v2:document:opaque")
                .is_some()
        );
        assert!(
            stored["entries"]
                .get("readingPosition:v2:content:unknownsha")
                .is_some()
        );
    }

    #[test]
    fn a_corrupt_store_is_an_error_and_is_left_byte_identical() {
        let fixture = Fixture::new();
        let bytes = b"not json at all";
        fs::write(fixture.store(), bytes).unwrap();
        let path = fixture.document("paper.pdf", b"%PDF-1.7 corrupt fixture");
        let identity = fixture.identity(&path, b"%PDF-1.7 corrupt fixture");
        let mut request = identity.clone();
        request["op"] = json!("save");
        request["store"] = json!(fixture.store());
        request["entry"] = view(1, 100.0);
        let error = command(serde_json::from_value(request).unwrap()).unwrap_err();
        assert!(error.contains("could not be read"));
        assert_eq!(fs::read(fixture.store()).unwrap(), bytes);
    }

    #[test]
    fn pruning_drops_dead_paths_keeps_live_documents_and_bounds_aliases() {
        let fixture = Fixture::new();
        let bytes = b"%PDF-1.7 prune fixture";
        let dead = fixture.document("dead.pdf", bytes);
        let dead_identity = fixture.identity(&dead, bytes);
        fixture.save(&dead_identity, view(1, 100.0));
        let live_bytes = b"%PDF-1.7 prune live fixture";
        let live = fixture.document("live.pdf", live_bytes);
        let live_identity = fixture.identity(&live, live_bytes);
        fixture.save(&live_identity, view(2, 200.0));

        fs::remove_file(&dead).unwrap();
        fs::remove_file(&live).unwrap();
        let report = fixture.prune(json!([{
            "canonical_path": live_identity["canonical_path"],
            "document_id": live_identity["document_id"],
            "content_sha256": live_identity["content_sha256"],
        }]));
        assert_eq!(report["prune"]["removed_primaries"], json!(1));
        let entries = fixture.raw_store()["entries"].clone();
        assert!(entries.get(document_key(&dead_identity)).is_none());
        assert!(
            entries.get(document_key(&live_identity)).is_some(),
            "pruning never removes the open document's entry"
        );
        assert!(
            entries
                .get(format!(
                    "readingPosition:v2:content:{}",
                    live_identity["content_sha256"].as_str().unwrap()
                ))
                .is_some(),
            "an alias referenced by a surviving primary is kept"
        );
    }

    #[test]
    fn without_an_engine_digest_the_canonical_path_is_the_identity() {
        let fixture = Fixture::new();
        let bytes = b"%PDF-1.7 fallback fixture";
        let path = fixture.document("fallback.pdf", bytes);
        let canonical = reading_position::canonical_path_for(&path).unwrap();
        let identity = json!({"opened_path": path.to_string_lossy()});
        fixture.save(&identity, view(4, 444.0));
        let primary = format!("readingPosition:v2:path:{canonical}");
        assert!(
            fixture.raw_store()["entries"].get(&primary).is_some(),
            "the fallback primary is namespaced so it can never be mistaken for a DocumentId"
        );
        let alias = format!("readingPosition:v2:content:{}", sha256_hex(bytes));
        assert!(
            fixture.raw_store()["entries"].get(&alias).is_none(),
            "without engine bytes there is no content alias"
        );
        assert_eq!(fixture.load(&identity, json!([]))["value"], view(4, 444.0));
    }

    #[test]
    fn the_frozen_macos_v2_keys_are_the_keys_this_rule_writes() {
        let frozen: Value = serde_json::from_str(include_str!(
            "../../../tests/fixtures/reading-position/macos-v2-keys.json"
        ))
        .unwrap();
        let identity = ReadingPositionIdentity::new(
            frozen["identity"]["canonical_path"].as_str().unwrap(),
            frozen["identity"]["document_id"].as_str(),
            frozen["identity"]["content_sha256"].as_str(),
        );
        let document_id = frozen["identity"]["document_id"].as_str().unwrap();
        let sha = frozen["identity"]["content_sha256"].as_str().unwrap();
        let path = frozen["identity"]["canonical_path"].as_str().unwrap();
        let expected = &frozen["keys"];
        assert_eq!(
            identity.primary_key(),
            expected["document"]
                .as_str()
                .unwrap()
                .replace("{document_id}", document_id)
        );
        assert_eq!(
            identity.content_alias_key().unwrap(),
            expected["content"]
                .as_str()
                .unwrap()
                .replace("{content_sha256}", sha)
        );
        assert_eq!(
            reading_position::path_key(path),
            expected["path"]
                .as_str()
                .unwrap()
                .replace("{canonical_path}", path)
        );
        assert_eq!(
            reading_position::meta_key(&identity.primary_key()),
            expected["meta"]
                .as_str()
                .unwrap()
                .replace("{document_id}", document_id)
        );
        assert_eq!(
            reading_position::alias_time_key(sha),
            expected["alias_time"]
                .as_str()
                .unwrap()
                .replace("{content_sha256}", sha)
        );
        assert_eq!(
            reading_position::migration_marker_key(path),
            expected["migration_marker"]
                .as_str()
                .unwrap()
                .replace("{canonical_path}", path)
        );
        assert_eq!(
            frozen["alias_limit"].as_u64().unwrap(),
            reading_position::ALIAS_LIMIT as u64
        );
        assert_eq!(
            frozen["alias_lifetime_seconds"].as_f64().unwrap(),
            reading_position::ALIAS_LIFETIME_SECONDS
        );
    }

    #[test]
    fn the_frozen_qt_positions_fixture_migrates_without_touching_unopened_entries() {
        let frozen: Value = serde_json::from_str(include_str!(
            "../../../tests/fixtures/reading-position/qt-legacy-positions.json"
        ))
        .unwrap();
        let settings = frozen["settings"].as_object().unwrap();
        // The frozen keys are the real Qt hashes of `QUrl::fromLocalFile(path).toEncoded()`.
        for (name, spelling) in frozen["spellings"].as_object().unwrap() {
            let spelling = spelling.as_str().unwrap();
            let key = format!("reader/positions/{}", sha256_hex(spelling.as_bytes()));
            assert!(
                settings.contains_key(&key),
                "the frozen fixture records the Qt hash for {name}"
            );
        }

        let fixture = Fixture::new();
        let bytes = b"%PDF-1.7 qt legacy fixture";
        let path = fixture.document("legacy.pdf", bytes);
        let identity = fixture.identity(&path, bytes);
        let position_key = |name: &str| {
            format!(
                "reader/positions/{}",
                sha256_hex(frozen["spellings"][name].as_str().unwrap().as_bytes())
            )
        };
        let opened_key = position_key("opened");
        let standardized_key = position_key("standardized");
        let unopened_key = position_key("unopened");
        let opened_view = settings[&opened_key].clone();
        let legacy = json!([
            {"key": opened_key, "entry": opened_view},
            {"key": standardized_key, "entry": settings[&standardized_key]},
        ]);
        let migrated = fixture.load(&identity, legacy);
        assert_eq!(migrated["value"], opened_view);
        assert_eq!(migrated["migrated_legacy"], json!(true));
        assert_eq!(
            migrated["legacy_removals"],
            json!([opened_key, standardized_key]),
            "the shell retires exactly the historical keys it offered for this document"
        );
        // The unopened path's historical entry and the non-position preference are never named:
        // Qt only offers the open document's spellings, and the rule only retires what it was
        // offered.
        for removal in migrated["legacy_removals"].as_array().unwrap() {
            let removal = removal.as_str().unwrap();
            assert!(removal.starts_with("reader/positions/"));
            assert_ne!(removal, unopened_key);
        }
        assert!(settings.contains_key(&unopened_key));
        assert!(settings.contains_key("reader/preferences/aiOutputLanguage"));
    }

    #[test]
    fn the_synchronous_c_boundary_round_trips_and_rejects_oversized_requests() {
        let fixture = Fixture::new();
        let bytes = b"%PDF-1.7 c boundary fixture";
        let path = fixture.document("boundary.pdf", bytes);
        let identity = fixture.identity(&path, bytes);
        let request = json!({
            "op": "save",
            "store": fixture.store(),
            "opened_path": identity["opened_path"],
            "document_id": identity["document_id"],
            "content_sha256": identity["content_sha256"],
            "entry": view(1, 50.0),
        });
        let request = serde_json::to_vec(&request).unwrap();
        let mut output = crate::Buffer {
            data: std::ptr::null_mut(),
            len: 0,
        };
        let mut error = crate::Buffer {
            data: std::ptr::null_mut(),
            len: 0,
        };
        // SAFETY: both outputs are live, distinct and empty; the request outlives the call.
        assert!(unsafe {
            lyra_reader_desktop_reading_position(
                request.as_ptr(),
                request.len(),
                &mut output,
                &mut error,
            )
        });
        assert!(error.data.is_null());
        // SAFETY: output is the readable unique allocation returned above.
        let response: Value =
            serde_json::from_slice(unsafe { std::slice::from_raw_parts(output.data, output.len) })
                .unwrap();
        assert!(response["legacy_removals"].as_array().unwrap().is_empty());
        // SAFETY: retire the unique returned allocation once.
        unsafe { crate::lyra_reader_desktop_buffer_free(output) };

        let mut output = crate::Buffer {
            data: std::ptr::null_mut(),
            len: 0,
        };
        // SAFETY: the null output is rejected before access; the length is over the bound so no
        // bytes are read either.
        assert!(!unsafe {
            lyra_reader_desktop_reading_position(
                std::ptr::null(),
                MAX_REQUEST_BYTES + 1,
                &mut output,
                &mut error,
            )
        });
        assert!(!error.data.is_null());
        // SAFETY: retire the unique error allocation once.
        unsafe { crate::lyra_reader_desktop_buffer_free(error) };
    }
}

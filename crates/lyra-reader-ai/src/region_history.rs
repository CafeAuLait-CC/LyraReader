//! Portable region-conversation records. Unedited and foreign records retain their exact bytes.
//!
//! The legacy shape follows AIRegionHistoryEntry and Foundation's unkeyed CGRect encoding
//! ([[x,y],[width,height]]). Dates are seconds since 2001, not Unix seconds. File I/O and
//! DocumentId ownership stay with the host's existing document cache.
use crate::workspace::ReadingRecord;
use lyra_reader_edit::records::{
    normalize_uuid, parse_array_elements_recovering_bounded, render_string, swift_number,
};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::collections::HashSet;

pub const MAX_HISTORY_BYTES: usize = 64 * 1024 * 1024;
pub const MAX_ENTRIES: usize = 1024;
const MAX_TURNS: usize = 512;
const MAX_TEXT_BYTES: usize = 8 * 1024 * 1024;

#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum AnswerState {
    Finished,
    Cancelled,
    Failed,
    Empty,
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase", deny_unknown_fields)]
pub struct Attachment {
    pub page: u32,
    /// Page-local view points, y down. Foundation CGRect consists of origin and size arrays.
    pub rect: [[f64; 2]; 2],
    pub text: String,
    pub png: String,
    pub pixel_width: u32,
    pub pixel_height: u32,
    pub capture_scale: f64,
    #[serde(default)]
    pub text_truncated: bool,
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase", deny_unknown_fields)]
pub struct Turn {
    pub id: String,
    pub question: String,
    pub answer: String,
    pub state: AnswerState,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub error: Option<String>,
    pub created_at: f64,
    /// None means legacy/unverified. Only the host's actual sent plan can supply these pages.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub source_pages: Option<Vec<u32>>,
}

impl Turn {
    /// Only the host's current request can extend an unfinished snapshot. Final and
    /// orphaned historical exchanges remain immutable, including after reopening.
    pub fn validate_snapshot_replacement(
        &self,
        next: &Self,
        active_request: bool,
    ) -> Result<(), String> {
        if self.id != next.id
            || self.created_at != next.created_at
            || (self.source_pages.is_some() && self.source_pages != next.source_pages)
        {
            return Err("The saved turn identity, date or verified sources changed".into());
        }
        if self.question == next.question
            && self.answer == next.answer
            && self.state == next.state
            && self.error == next.error
        {
            return Ok(());
        }
        if active_request
            && self.state == AnswerState::Empty
            && self.error.is_none()
            && self.question == next.question
            && next.answer.starts_with(&self.answer)
        {
            return Ok(());
        }
        Err(
            "This answer was already saved with different contents; the historical turn was kept"
                .into(),
        )
    }
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase", deny_unknown_fields)]
pub struct Entry {
    pub id: String,
    pub document_key: String,
    pub attachment: Attachment,
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub additional_attachments: Vec<Attachment>,
    pub question: String,
    pub answer: String,
    pub state: AnswerState,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub error: Option<String>,
    /// Swift's synthesized enum payload is retained, never inferred from an English message.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub failure: Option<Value>,
    pub created_at: f64,
    #[serde(default)]
    pub turns: Vec<Turn>,
    #[serde(default)]
    pub knowledge_note: String,
    /// A prefix of display turns, matching the macOS cache. It is not a count
    /// of completed request-context turns; absence means unknown coverage.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub note_turn_count: Option<u32>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub region_number: Option<u32>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub draft_question: Option<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub location_invalidated: Option<bool>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub capture_sha256: Option<String>,
}
pub struct DisplayTurn<'a> {
    pub question: &'a str,
    pub answer: &'a str,
    pub state: AnswerState,
}
impl DisplayTurn<'_> {
    fn is_completed(&self) -> bool {
        self.state == AnswerState::Finished && !self.answer.is_empty()
    }
}
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum KnowledgeCoverage {
    RecordedPrefix,
    /// An explicit keep approves the current snapshot, preserving the existing
    /// native keep command's coverage contract for old captures.
    ReviewedSnapshot,
}
impl Entry {
    /// Coalesce local knowledge imports without treating streaming answers or PNGs as changes.
    fn knowledge_revision(&self) -> Result<String, String> {
        use sha2::{Digest, Sha256};
        let mut digest = Sha256::new();
        for field in [
            &self.id,
            &self.knowledge_note,
            &self.attachment.text,
            self.capture_sha256.as_deref().unwrap_or(""),
        ] {
            let length =
                u64::try_from(field.len()).map_err(|_| "The knowledge snapshot is too large.")?;
            digest.update(length.to_le_bytes());
            digest.update(field.as_bytes());
        }
        digest.update(self.attachment.page.to_le_bytes());
        for additional in &self.additional_attachments {
            digest.update(additional.page.to_le_bytes());
            digest.update(additional.text.as_bytes());
        }
        digest.update([
            u8::from(self.location_invalidated == Some(true)),
            u8::from(self.note_turn_count.is_some()),
        ]);
        digest.update(self.note_turn_count.unwrap_or(0).to_le_bytes());
        Ok(digest
            .finalize()
            .iter()
            .map(|byte| format!("{byte:02x}"))
            .collect())
    }
    /// The legacy producer stored one turn in the top-level fields, without a turns array.
    pub fn display_turns(&self) -> impl Iterator<Item = DisplayTurn<'_>> {
        let legacy = (self.turns.is_empty() && !self.question.is_empty()).then_some(DisplayTurn {
            question: &self.question,
            answer: &self.answer,
            state: self.state,
        });
        legacy
            .into_iter()
            .chain(self.turns.iter().map(|turn| DisplayTurn {
                question: &turn.question,
                answer: &turn.answer,
                state: turn.state,
            }))
    }
    pub fn has_answer(&self) -> bool {
        !self.knowledge_note.is_empty()
            || self
                .display_turns()
                .any(|turn| !turn.answer.trim().is_empty())
    }
    fn answer_preview(&self) -> String {
        const PREVIEW_CHARACTERS: usize = 160;
        let source = if !self.knowledge_note.trim_start().is_empty() {
            self.knowledge_note.as_str()
        } else if !self.answer.trim_start().is_empty() {
            self.answer.as_str()
        } else {
            self.display_turns()
                .map(|turn| turn.answer)
                .filter(|answer| !answer.trim_start().is_empty())
                .last()
                .unwrap_or("")
        };
        // Only visit enough text for the list row. Whitespace is compacted in
        // the presentation DTO; the saved answer and its source remain intact.
        let mut preview = String::new();
        let mut length = 0;
        let mut pending_space = false;
        for ch in source.chars() {
            if ch.is_whitespace() {
                pending_space = length > 0;
                continue;
            }
            if length + usize::from(pending_space) >= PREVIEW_CHARACTERS {
                preview.push('…');
                break;
            }
            if pending_space {
                preview.push(' ');
                length += 1;
                pending_space = false;
            }
            preview.push(ch);
            length += 1;
        }
        preview
    }
    /// Completed exchanges are eligible request context; partial/error records remain readable.
    pub fn completed_turns(&self) -> impl Iterator<Item = DisplayTurn<'_>> {
        self.display_turns().filter(DisplayTurn::is_completed)
    }
    /// Project the saved knowledge and source snapshot without copying the PNG,
    /// rasterizing the PDF, or preparing a provider request.
    pub fn reading_source(
        &self,
        sha: &str,
        page_count: u32,
        modified: u64,
        coverage: KnowledgeCoverage,
    ) -> Result<ReadingRecord, String> {
        self.validate()?;
        self.validate_reopen(page_count, sha)?;
        if self.knowledge_note.is_empty() {
            return Err("This region has no saved knowledge note.".into());
        }
        // validate_reopen checked every zero-based page against the document length.
        let mut pages = Vec::new();
        let mut excerpts = Vec::new();
        for item in std::iter::once(&self.attachment).chain(&self.additional_attachments) {
            if !pages.contains(&(item.page + 1)) {
                pages.push(item.page + 1);
            }
            excerpts.push(item.text.as_str());
        }
        let prefix = match self.note_turn_count {
            Some(count) => usize::try_from(count)
                .map_err(|_| "The saved knowledge coverage is outside the supported range.")?,
            // Missing metadata must not claim that a note covers later discussion.
            None => 0,
        };
        let covered = match coverage {
            KnowledgeCoverage::RecordedPrefix => self
                .display_turns()
                .take(prefix)
                .filter(DisplayTurn::is_completed)
                .count(),
            KnowledgeCoverage::ReviewedSnapshot => self.completed_turns().count(),
        };
        let capacity = self
            .display_turns()
            .try_fold(0usize, |size, turn| {
                size.checked_add(turn.question.len())?
                    .checked_add(turn.answer.len())?
                    .checked_add(7)
            })
            .filter(|size| *size <= MAX_TEXT_BYTES)
            .ok_or("The saved discussion is too large for a reading-note source snapshot.")?;
        let mut question = String::with_capacity(capacity);
        for turn in self.display_turns() {
            if !question.is_empty() {
                question.push_str("\n\n");
            }
            question.push_str("Q: ");
            question.push_str(turn.question);
            question.push_str("\n\n");
            question.push_str(turn.answer);
        }
        Ok(ReadingRecord {
            id: format!("interleaf:{}", self.id),
            kind: "message".into(),
            title: format!(
                "Interleaf · {}",
                crate::chat::page_label(&pages).to_ascii_lowercase()
            ),
            content: self.knowledge_note.clone(),
            conversation_id: self.id.clone(),
            question,
            pages,
            excerpt: excerpts.join("\n\n"),
            detail: format!("Interleaf · {} rounds", self.display_turns().count()),
            source_hash: sha.into(),
            status: "finished".into(),
            modified,
            covered_turns: u32::try_from(covered)
                .map_err(|_| "The saved discussion has too many completed turns.")?,
            ..ReadingRecord::default()
        })
    }
    pub fn validate_reopen(&self, page_count: u32, sha: &str) -> Result<(), String> {
        if self.location_invalidated == Some(true) || self.capture_sha256.as_deref() != Some(sha) {
            return Err("The saved region's document revision is unavailable. Its capture remains in Reading notes; select a new region to continue".into());
        }
        if self.attachment.page >= page_count
            || self
                .additional_attachments
                .iter()
                .any(|a| a.page >= page_count)
        {
            return Err("The saved region's original page is unavailable. Its conversation was kept in Reading notes".into());
        }
        Ok(())
    }
    /// Materialize the old top-level exchange before appending another turn.
    /// Its identity/time and missing provenance survive the explicit migration.
    pub fn materialize_legacy_turn(&mut self) {
        if self.turns.is_empty() && !self.question.is_empty() {
            self.turns.push(Turn {
                id: self.id.clone(),
                question: self.question.clone(),
                answer: self.answer.clone(),
                state: self.state,
                error: self.error.clone(),
                created_at: self.created_at,
                source_pages: None,
            });
        }
    }
    pub fn validate(&self) -> Result<(), String> {
        if normalize_uuid(&self.id).is_none()
            || !self.created_at.is_finite()
            || self.document_key.is_empty()
            || self.document_key.len() > 4096
            || self.region_number == Some(0)
            || self.turns.len() > MAX_TURNS
            || self.note_turn_count.is_some_and(|count| {
                usize::try_from(count).map_or(true, |count| count > self.display_turns().count())
            })
        {
            return Err("Invalid region identity, time or conversation count".into());
        }
        if self
            .capture_sha256
            .as_ref()
            .is_some_and(|s| s.len() != 64 || !s.bytes().all(|b| b.is_ascii_hexdigit()))
        {
            return Err("Invalid region capture revision".into());
        }
        if self.additional_attachments.len() > 7 {
            return Err("Too many selected regions".into());
        }
        for a in std::iter::once(&self.attachment).chain(&self.additional_attachments) {
            let [[x, y], [w, h]] = a.rect;
            if ![x, y, w, h, a.capture_scale].iter().all(|n| n.is_finite())
                || x < 0.0
                || y < 0.0
                || w <= 0.0
                || h <= 0.0
                || !(x + w).is_finite()
                || !(y + h).is_finite()
                || a.capture_scale <= 0.0
                || a.pixel_width == 0
                || a.pixel_height == 0
                || a.pixel_width > 4096
                || a.pixel_height > 4096
                || u64::from(a.pixel_width) * u64::from(a.pixel_height) > 4_000_000
                || a.png.len() > crate::MAX_REGION_IMAGE_BYTES.div_ceil(3) * 4
                || a.text.len() > MAX_TEXT_BYTES
            {
                return Err("Invalid or oversized region attachment".into());
            }
            let png = lyra_reader_edit::records::base64_decode(&a.png)
                .ok_or("Invalid saved region PNG encoding")?;
            if png.len() > crate::MAX_REGION_IMAGE_BYTES
                || png.len() < 24
                || &png[..8] != b"\x89PNG\r\n\x1a\n"
                || &png[12..16] != b"IHDR"
                || png[16..20] != a.pixel_width.to_be_bytes()
                || png[20..24] != a.pixel_height.to_be_bytes()
            {
                return Err("Saved region PNG dimensions do not match its capture".into());
            }
        }
        let mut ids = HashSet::new();
        for t in &self.turns {
            let id = normalize_uuid(&t.id).ok_or("Invalid region turn identity")?;
            if !ids.insert(id)
                || !t.created_at.is_finite()
                || t.source_pages
                    .as_ref()
                    .is_some_and(|p| p.len() > 4096 || p.contains(&0))
            {
                return Err("Invalid region turn time, sources or duplicate identity".into());
            }
            for s in [&t.question, &t.answer] {
                if s.len() > MAX_TEXT_BYTES {
                    return Err("Saved region text exceeds the local storage bound".into());
                }
            }
            if t.error.as_ref().is_some_and(|s| s.len() > MAX_TEXT_BYTES) {
                return Err("Saved region error exceeds the local storage bound".into());
            }
        }
        for s in [&self.question, &self.answer, &self.knowledge_note] {
            if s.len() > MAX_TEXT_BYTES {
                return Err("Saved region text exceeds the local storage bound".into());
            }
        }
        if self
            .draft_question
            .as_ref()
            .is_some_and(|s| s.len() > MAX_TEXT_BYTES)
            || self
                .error
                .as_ref()
                .is_some_and(|s| s.len() > MAX_TEXT_BYTES)
        {
            return Err("Saved region draft exceeds the local storage bound".into());
        }
        Ok(())
    }
    /// Missing provenance is deliberately empty; model-written page labels are not evidence.
    pub fn verified_sources(&self, turn: usize) -> &[u32] {
        self.turns
            .get(turn)
            .and_then(|t| t.source_pages.as_deref())
            .unwrap_or(&[])
    }
    /// One-based pages actually sent for this turn, valid only for the captured revision.
    /// An answer's page markers and an older capture without a fingerprint prove nothing.
    pub fn navigable_sources(&self, turn: usize, page_count: u32, sha: &str) -> Vec<u32> {
        if self.location_invalidated == Some(true)
            || self.capture_sha256.as_deref() != Some(sha)
            || self.attachment.page >= page_count
        {
            return Vec::new();
        }
        let mut pages: Vec<_> = self
            .verified_sources(turn)
            .iter()
            .copied()
            .filter(|page| *page > 0 && *page <= page_count)
            .collect();
        pages.sort_unstable();
        pages.dedup();
        pages
    }
}

#[derive(Clone)]
struct Slot {
    raw: String,
    entry: Option<Entry>,
    changed: bool,
}
#[derive(Clone, Default)]
pub struct History {
    slots: Vec<Slot>,
    decode_error: Option<String>,
    pub warnings: Vec<String>,
    pub writes_blocked: bool,
}

impl History {
    pub fn decode(bytes: &[u8]) -> Result<Self, String> {
        let history = Self::decode_recovering(bytes)?;
        if let Some(error) = &history.decode_error {
            return Err(error.clone());
        }
        Ok(history)
    }
    /// Preserve the strict reader's diagnostic when a host presents a recovered prefix.
    pub fn read_error(&self) -> Option<&str> {
        self.decode_error.as_deref()
    }
    /// Recover complete records for hosts that can present a visible read-only warning.
    /// Strict consumers retain the existing decode error contract via `decode`.
    pub fn decode_recovering(bytes: &[u8]) -> Result<Self, String> {
        if bytes.len() > MAX_HISTORY_BYTES {
            return Err("Region history exceeds 64 MiB; original data was kept".into());
        }
        let (elements, error, limit_exceeded) =
            parse_array_elements_recovering_bounded(bytes, MAX_ENTRIES);
        let mut history = Self::default();
        if std::str::from_utf8(bytes).is_err() {
            history.writes_blocked = true;
            history.decode_error =
                Some("Reading notes contain damaged UTF-8; original bytes were kept".into());
            history.warnings.push("Reading notes contain damaged text; writes are blocked and original bytes were kept".into());
        }
        if let Some(error) = error {
            history.writes_blocked = true;
            history.decode_error = Some(if limit_exceeded {
                "Region history contains too many entries; original data was kept".into()
            } else {
                format!("Reading notes could not be read; original data was kept: {error}")
            });
            history.warnings.push(format!("Reading notes are damaged; readable records are shown, saving is blocked and original data was kept: {error}"));
        }
        let mut ids = HashSet::new();
        for raw in elements {
            let value: Value = match serde_json::from_str(&raw) {
                Ok(value) => value,
                Err(error) => {
                    history.writes_blocked = true;
                    history
                        .decode_error
                        .get_or_insert_with(|| error.to_string());
                    history.warnings.push(format!(
                        "A saved reading note is damaged; writes are blocked: {error}"
                    ));
                    history.slots.push(Slot {
                        raw,
                        entry: None,
                        changed: false,
                    });
                    continue;
                }
            };
            if let Some(id) = value
                .get("id")
                .and_then(Value::as_str)
                .and_then(normalize_uuid)
            {
                if !ids.insert(id) {
                    history.writes_blocked = true;
                    history
                        .warnings
                        .push("Duplicate region identities; writes are blocked".into());
                }
            } else {
                history.writes_blocked = true;
                history
                    .warnings
                    .push("A region identity is damaged; writes are blocked".into());
            }
            let foreign = has_foreign_fields(&value);
            let entry = if foreign {
                history.warnings.push(
                    "A reading note from another version was retained without editing".into(),
                );
                None
            } else {
                match serde_json::from_str::<Entry>(&raw) {
                    Ok(e) => match e.validate() {
                        Ok(()) => Some(e),
                        Err(error) => {
                            history.writes_blocked = true;
                            history.warnings.push(error);
                            None
                        }
                    },
                    Err(_error) => {
                        // Foreign fields/types are retained verbatim. No mutation of that entry is
                        // possible. Structurally incomplete known records block all writes as well.
                        history.writes_blocked = true;
                        history
                            .warnings
                            .push("A saved reading note is incomplete or incompatible. Writes are blocked; original records were kept".into());
                        None
                    }
                }
            };
            history.slots.push(Slot {
                raw,
                entry,
                changed: false,
            });
        }
        Ok(history)
    }
    pub fn entries(&self) -> impl Iterator<Item = &Entry> {
        self.slots.iter().filter_map(|s| s.entry.as_ref())
    }
    pub fn foreign_count(&self) -> usize {
        self.slots.iter().filter(|s| s.entry.is_none()).count()
    }
    pub fn get(&self, id: &str) -> Result<&Entry, String> {
        let id = normalize_uuid(id).ok_or("Invalid region identity")?;
        self.entries()
            .find(|e| normalize_uuid(&e.id).as_ref() == Some(&id))
            .ok_or_else(|| "This region is unavailable or belongs to another version".into())
    }
    /// A host uses this view only; migration is persisted with the next explicit change.
    pub fn migrated_entries(&self, key: &str) -> Result<Vec<Entry>, String> {
        let mut entries: Vec<_> = self.entries().cloned().collect();
        let mut next = self
            .slots
            .iter()
            .filter_map(|s| {
                serde_json::from_str::<Value>(&s.raw)
                    .ok()
                    .and_then(|v| v["regionNumber"].as_u64())
            })
            .try_fold(0u32, |max, n| {
                u32::try_from(n)
                    .map(|n| max.max(n))
                    .map_err(|_| "A saved region number exceeds this version's range")
            })?;
        next = next.max(
            entries
                .iter()
                .filter_map(|e| e.region_number)
                .max()
                .unwrap_or(0),
        );
        let mut order: Vec<_> = (0..entries.len()).collect();
        order.sort_by(|a, b| {
            entries[*a]
                .created_at
                .total_cmp(&entries[*b].created_at)
                .then_with(|| entries[*a].id.cmp(&entries[*b].id))
        });
        for i in order {
            entries[i].document_key = key.into();
            if entries[i].region_number.is_none() {
                next = next.checked_add(1).ok_or("Region numbering overflow")?;
                entries[i].region_number = Some(next);
            }
        }
        Ok(entries)
    }
    pub fn put(&mut self, entry: Entry) -> Result<(), String> {
        if self.writes_blocked {
            return Err("Reading-note writes are blocked; original records were kept".into());
        }
        entry.validate()?;
        let id = normalize_uuid(&entry.id).ok_or("Invalid region identity")?;
        if let Some(s) = self.slots.iter_mut().find(|s| {
            s.entry
                .as_ref()
                .and_then(|e| normalize_uuid(&e.id))
                .as_ref()
                == Some(&id)
        }) {
            s.entry = Some(entry);
            s.changed = true;
        } else {
            if self.slots.len() >= MAX_ENTRIES {
                return Err("The local region history is full; no records were removed".into());
            }
            // A foreign record with the same identity must never be replaced.
            if self.slots.iter().any(|s| {
                serde_json::from_str::<Value>(&s.raw)
                    .ok()
                    .and_then(|v| v["id"].as_str().and_then(normalize_uuid))
                    .as_ref()
                    == Some(&id)
            }) {
                return Err("This region belongs to another version; its data was kept".into());
            }
            self.slots.push(Slot {
                raw: String::new(),
                entry: Some(entry),
                changed: true,
            });
        }
        Ok(())
    }
    /// Reconcile a host's complete editable view without rewriting untouched or foreign slots.
    /// Identity/number migration is a presentation change until an actual edit is saved.
    /// Apply transactionally: an invalid final entry must not leave earlier entries modified.
    pub fn reconcile(&mut self, entries: Vec<Entry>, key: &str) -> Result<bool, String> {
        self.reconcile_entries(entries, key, true)
    }
    fn reconcile_entries(
        &mut self,
        entries: Vec<Entry>,
        key: &str,
        remove_missing: bool,
    ) -> Result<bool, String> {
        if self.writes_blocked {
            return Err("Reading-note writes are blocked; original records were kept".into());
        }
        if entries.len() > MAX_ENTRIES {
            return Err("The local region history is full; no records were removed".into());
        }
        let previous = self.migrated_entries(key)?;
        let mut ids = HashSet::new();
        let mut next = self.clone();
        let mut changed = false;
        for mut entry in entries {
            entry.validate()?;
            if entry.document_key != key {
                return Err("The reading note belongs to another document".into());
            }
            let id = normalize_uuid(&entry.id).ok_or("Invalid region identity")?;
            if !ids.insert(id.clone()) {
                return Err("Duplicate region identities; original records were kept".into());
            }
            let old = previous
                .iter()
                .find(|old| normalize_uuid(&old.id).as_ref() == Some(&id));
            if let Some(old) = old {
                // Foundation renders UUIDs uppercase. Casing alone is not a user edit.
                entry.id.clone_from(&old.id);
                for turn in &mut entry.turns {
                    if let Some(original) = old
                        .turns
                        .iter()
                        .find(|original| normalize_uuid(&original.id) == normalize_uuid(&turn.id))
                    {
                        turn.id.clone_from(&original.id);
                    }
                }
            }
            if old != Some(&entry) {
                next.put(entry)?;
                changed = true;
            }
        }
        for old in previous.iter().filter(|_| remove_missing) {
            let id = normalize_uuid(&old.id).ok_or("Invalid saved region identity")?;
            if !ids.contains(&id) {
                next.remove(&id)?;
                changed = true;
            }
        }
        if changed {
            // A real edit fixes every surviving known legacy number using the pre-edit
            // mapping. Partial migration would move the remaining numbers on the next save.
            // Foreign slots remain opaque; untouched known slots change only this owned token.
            for slot in &mut next.slots {
                if let Some(entry) = &mut slot.entry
                    && entry.region_number.is_none()
                    && let Some(number) = previous
                        .iter()
                        .find(|old| normalize_uuid(&old.id) == normalize_uuid(&entry.id))
                        .and_then(|old| old.region_number)
                {
                    if !slot.changed {
                        slot.raw = migrate_region_number(&slot.raw, number)?;
                    }
                    entry.region_number = Some(number);
                }
            }
            // Validate the aggregate bound before committing the in-memory transaction.
            next.encode()?;
            *self = next;
        }
        Ok(changed)
    }
    /// Decode a bounded host snapshot with the same schema and validation as saved records.
    /// A host cannot turn an unsupported row into an implicit deletion of a known record.
    pub fn reconcile_snapshot(&mut self, bytes: &[u8], key: &str) -> Result<bool, String> {
        let entries = Self::snapshot_entries(bytes)?;
        self.reconcile(entries, key)
    }
    /// Failed deletions never remove a durable local draft. Newer snapshots replace matching
    /// identities, but absent rows remain recoverable until an explicit recovery decision.
    pub fn merge_recovery_snapshot(&mut self, bytes: &[u8], key: &str) -> Result<(), String> {
        if self.entries().any(|entry| entry.document_key != key) {
            return Err(
                "The recovery draft belongs to another document; original records were kept".into(),
            );
        }
        let entries = Self::snapshot_entries(bytes)?;
        self.reconcile_entries(entries, key, false)?;
        Ok(())
    }
    fn snapshot_entries(bytes: &[u8]) -> Result<Vec<Entry>, String> {
        let snapshot = Self::decode(bytes)?;
        if snapshot.writes_blocked || snapshot.foreign_count() != 0 {
            return Err(
                "The edited reading notes could not be verified; original records were kept".into(),
            );
        }
        Ok(snapshot.entries().cloned().collect())
    }
    pub fn remove(&mut self, id: &str) -> Result<(), String> {
        if self.writes_blocked {
            return Err("Reading-note writes are blocked; original records were kept".into());
        }
        self.get(id)?;
        let id = normalize_uuid(id).ok_or("Invalid region identity")?;
        self.slots.retain(|s| {
            s.entry
                .as_ref()
                .and_then(|e| normalize_uuid(&e.id))
                .as_ref()
                != Some(&id)
        });
        Ok(())
    }
    pub fn encode(&self) -> Result<Vec<u8>, String> {
        if self.writes_blocked {
            return Err("Reading-note writes are blocked; original records were kept".into());
        }
        let mut output = String::from("[");
        for (i, s) in self.slots.iter().enumerate() {
            let text = if s.changed {
                foundation_json(
                    &serde_json::to_value(s.entry.as_ref().ok_or("Missing changed region")?)
                        .map_err(|e| e.to_string())?,
                )?
            } else {
                s.raw.clone()
            };
            let needed = output
                .len()
                .checked_add(text.len())
                .and_then(|n| n.checked_add(2))
                .ok_or("Region history size overflow")?;
            if needed > MAX_HISTORY_BYTES {
                return Err("Region history exceeds 64 MiB; no records were removed".into());
            }
            if i > 0 {
                output.push(',');
            }
            output.push_str(&text);
        }
        output.push(']');
        Ok(output.into_bytes())
    }
    pub fn summaries(&self, key: &str, sha: &str) -> Result<Value, String> {
        // Sort the presentation view only. Raw slots keep their original order and bytes.
        // Stable equal-date ordering also treats positive and negative zero alike.
        let mut entries = self.migrated_entries(key)?;
        entries.sort_by(|a, b| {
            if a.created_at == b.created_at {
                std::cmp::Ordering::Equal
            } else {
                b.created_at.total_cmp(&a.created_at)
            }
        });
        let entries = entries.into_iter().map(|e| {
            // Legacy single-turn records have no turns array, matching the producer's allTurns.
            let turns = e.display_turns().count();
            Ok(json!({
                "id": e.id,
                "page": e.attachment.page,
                "number": e.region_number,
                "created_at": e.created_at,
                "question": e.question.chars().take(160).collect::<String>(),
                "draft": e.draft_question.as_deref().unwrap_or("").chars().take(160).collect::<String>(),
                "state": e.state,
                "turns": turns,
                "completed_turn_count": e.completed_turns().count(),
                "has_note": !e.knowledge_note.is_empty(),
                "knowledge_revision": e.knowledge_revision()?,
                "has_answer": e.has_answer(),
                "answer_preview": e.answer_preview(),
                "location_invalidated": e.location_invalidated == Some(true)
                    || e.capture_sha256.as_deref().is_some_and(|s| s != sha)
            }))
        }).collect::<Result<Vec<_>, String>>()?;
        Ok(
            json!({"entries":entries,"foreign_count":self.foreign_count(),"warnings":self.warnings,"writes_blocked":self.writes_blocked}),
        )
    }
}

/// Borrow serde's already-validated value span instead of building a second JSON scanner.
/// Only absent/null regionNumber is owned here; every existing byte outside that token stays.
fn migrate_region_number(raw: &str, number: u32) -> Result<String, String> {
    use serde_json::value::RawValue;
    let fields: std::collections::BTreeMap<String, &RawValue> =
        serde_json::from_str(raw).map_err(|error| error.to_string())?;
    let number = number.to_string();
    let (start, end, insertion) = if let Some(value) = fields.get("regionNumber") {
        if value.get() != "null" {
            return Err("The saved legacy region number changed unexpectedly".into());
        }
        let start = value
            .get()
            .as_ptr()
            .addr()
            .checked_sub(raw.as_ptr().addr())
            .ok_or("Invalid region-number value span")?;
        let end = start
            .checked_add(value.get().len())
            .ok_or("Region-number span overflow")?;
        if raw.get(start..end) != Some("null") {
            return Err("Invalid region-number value span".into());
        }
        (start, end, number)
    } else {
        let end = raw.rfind('}').ok_or("Missing region object boundary")?;
        (end, end, format!(",\"regionNumber\":{number}"))
    };
    let size = raw
        .len()
        .checked_sub(end - start)
        .and_then(|size| size.checked_add(insertion.len()))
        .ok_or("Region-number migration size overflow")?;
    if size > MAX_HISTORY_BYTES {
        return Err("Region history exceeds 64 MiB; original data was kept".into());
    }
    let mut output = String::with_capacity(size);
    output.push_str(raw.get(..start).ok_or("Invalid region-number boundary")?);
    output.push_str(&insertion);
    output.push_str(raw.get(end..).ok_or("Invalid region-number boundary")?);
    Ok(output)
}

/// Deterministic compact encoding; legacy unedited records bypass this writer completely.
/// Foundation's default key order is unspecified, so compatibility assertions compare keys
/// semantically while freezing primitive/rectangle/date bytes and foreign entries exactly.
pub(crate) fn foundation_json(value: &Value) -> Result<String, String> {
    Ok(match value {
        Value::Null => "null".into(),
        Value::Bool(b) => b.to_string(),
        Value::String(s) => render_string(s),
        Value::Number(n) => {
            if n.is_i64() || n.is_u64() {
                n.to_string()
            } else {
                swift_number(n.as_f64().ok_or("Invalid region number")?)
            }
        }
        Value::Array(a) => format!(
            "[{}]",
            a.iter()
                .map(foundation_json)
                .collect::<Result<Vec<_>, _>>()?
                .join(",")
        ),
        Value::Object(o) => format!(
            "{{{}}}",
            o.iter()
                .map(|(k, v)| Ok(format!("{}:{}", render_string(k), foundation_json(v)?)))
                .collect::<Result<Vec<_>, String>>()?
                .join(",")
        ),
    })
}

fn has_foreign_fields(v: &Value) -> bool {
    fn extra(v: &Value, keys: &[&str]) -> bool {
        v.as_object()
            .is_some_and(|o| o.keys().any(|k| !keys.contains(&k.as_str())))
    }
    if extra(
        v,
        &[
            "id",
            "documentKey",
            "attachment",
            "additionalAttachments",
            "question",
            "answer",
            "state",
            "error",
            "failure",
            "createdAt",
            "turns",
            "knowledgeNote",
            "noteTurnCount",
            "regionNumber",
            "draftQuestion",
            "locationInvalidated",
            "captureSha256",
        ],
    ) || extra(
        &v["attachment"],
        &[
            "page",
            "rect",
            "text",
            "png",
            "pixelWidth",
            "pixelHeight",
            "captureScale",
            "textTruncated",
        ],
    ) {
        return true;
    }
    if v["turns"].as_array().is_some_and(|turns| {
        turns.iter().any(|t| {
            extra(
                t,
                &[
                    "id",
                    "question",
                    "answer",
                    "state",
                    "error",
                    "createdAt",
                    "sourcePages",
                ],
            )
        })
    }) {
        return true;
    }
    // Swift synthesized Codable enum payloads are objects with one empty-object case.
    if let Some(f) = v.get("failure").filter(|f| !f.is_null()) {
        return !f.as_object().is_some_and(|o| {
            o.len() == 1
                && o.iter().all(|(k, p)| {
                    ["other", "offline", "localServer"].contains(&k.as_str())
                        && p.as_object().is_some_and(|p| p.is_empty())
                })
        });
    }
    false
}

#[cfg(test)]
mod tests {
    use super::*;
    fn fixture() -> Vec<u8> {
        include_bytes!("../../../tests/fixtures/region-history/legacy-synthetic.json").to_vec()
    }
    fn sample() -> Entry {
        History::decode(&fixture())
            .unwrap()
            .entries()
            .next()
            .unwrap()
            .clone()
    }
    #[test]
    fn host_snapshot_preserves_raw_foreign_slots_and_only_updates_edited_records() {
        let raw = fixture();
        let mut values: Vec<Value> = serde_json::from_slice(&raw).unwrap();
        let mut foreign = values[0].clone();
        foreign["id"] = json!("ffffffff-ffff-4fff-8fff-ffffffffffff");
        foreign["futurePayload"] = json!({"keep": [1, 2, 3]});
        values.insert(1, foreign);
        let raw = serde_json::to_vec(&values).unwrap();
        let mut history = History::decode(&raw).unwrap();
        let original = history.encode().unwrap();
        let mut view = history.migrated_entries("host-key").unwrap();
        assert!(!history.reconcile(view.clone(), "host-key").unwrap());
        assert_eq!(history.encode().unwrap(), original);
        let foreign_raw = history.slots[1].raw.clone();
        let untouched = history.slots.last().unwrap().raw.clone();
        view[0].knowledge_note = "Edited on the native host".into();
        assert!(history.reconcile(view, "host-key").unwrap());
        assert_eq!(history.slots[1].raw, foreign_raw);
        assert_eq!(history.slots.last().unwrap().raw, untouched);
        assert_eq!(history.foreign_count(), 1);
        assert_eq!(
            history.entries().next().unwrap().knowledge_note,
            "Edited on the native host"
        );
        let view = history.migrated_entries("host-key").unwrap();
        let before = history.encode().unwrap();
        assert!(
            history
                .reconcile(vec![view[0].clone(), view[0].clone()], "host-key")
                .is_err()
        );
        assert_eq!(
            history.encode().unwrap(),
            before,
            "failed reconciliation is transactional"
        );
        assert!(history.reconcile(vec![], "host-key").unwrap());
        assert_eq!(
            history.encode().unwrap(),
            format!("[{foreign_raw}]").as_bytes()
        );
    }

    #[test]
    fn host_snapshot_cannot_replace_damaged_image_or_foreign_identity() {
        for field in ["png", "pixelWidth"] {
            let mut values: Vec<Value> = serde_json::from_slice(&fixture()).unwrap();
            values[0]["attachment"][field] = if field == "png" {
                json!("bm90IHBuZw==")
            } else {
                json!(123)
            };
            let mut history = History::decode(&serde_json::to_vec(&values).unwrap()).unwrap();
            assert!(history.writes_blocked);
            assert!(history.reconcile(vec![], "host-key").is_err());
            assert!(history.encode().is_err());
        }
        let mut value = serde_json::to_value(sample()).unwrap();
        value["future"] = json!(true);
        let mut history = History::decode(&serde_json::to_vec(&vec![value]).unwrap()).unwrap();
        let mut entry = sample();
        entry.document_key = "host-key".into();
        assert!(history.reconcile(vec![entry], "host-key").is_err());
        assert_eq!(history.foreign_count(), 1);
    }
    #[test]
    fn truncated_history_retains_the_complete_prefix_as_read_only() {
        let raw = fixture();
        let element = parse_array_elements_recovering_bounded(&raw, MAX_ENTRIES)
            .0
            .remove(0);
        for suffix in [",{\"id\":", ",", "", "] trailing"] {
            let raw = format!("[{element}{suffix}");
            assert!(History::decode(raw.as_bytes()).is_err());
            let mut history = History::decode_recovering(raw.as_bytes()).unwrap();
            assert_eq!(history.entries().count(), 1, "{suffix}");
            assert!(history.writes_blocked, "{suffix}");
            assert!(history.reconcile(vec![], "host-key").is_err());
            assert!(history.encode().is_err());
        }
    }
    #[test]
    fn foundation_uuid_casing_is_not_a_history_edit() {
        let mut entry = sample();
        entry.id = "abcdefab-cdef-4abc-8def-abcdefabcdef".into();
        entry.materialize_legacy_turn();
        let mut history = History::default();
        history.put(entry).unwrap();
        let mut history = History::decode(&history.encode().unwrap()).unwrap();
        let original = history.encode().unwrap();
        let mut view = history.migrated_entries("host-key").unwrap();
        view[0].id = view[0].id.to_uppercase();
        view[0].turns[0].id = view[0].turns[0].id.to_uppercase();
        assert!(!history.reconcile(view, "host-key").unwrap());
        assert_eq!(history.encode().unwrap(), original);
    }
    #[test]
    fn host_snapshot_rejects_unrepresentable_rows_without_deleting_them() {
        let mut history = History::decode(&fixture()).unwrap();
        let original = history.encode().unwrap();
        let mut value =
            serde_json::to_value(history.migrated_entries("host-key").unwrap()).unwrap();
        value[0]["future"] = json!(true);
        assert!(
            history
                .reconcile_snapshot(&serde_json::to_vec(&value).unwrap(), "host-key")
                .is_err()
        );
        assert!(
            history
                .reconcile_snapshot(b"[] broken", "host-key")
                .is_err()
        );
        assert_eq!(history.encode().unwrap(), original);
    }
    #[test]
    fn bounded_recovery_preserves_the_strict_entry_limit_diagnostic() {
        let raw = serde_json::to_vec(&vec![0; MAX_ENTRIES + 1]).unwrap();
        assert_eq!(
            History::decode(&raw).err().unwrap(),
            "Region history contains too many entries; original data was kept"
        );
        let recovered = History::decode_recovering(&raw).unwrap();
        assert_eq!(recovered.foreign_count(), MAX_ENTRIES);
        assert!(recovered.writes_blocked);
    }
    #[test]
    fn recovery_merge_keeps_missing_drafts_across_failed_queued_deletions() {
        let mut history = History::default();
        let mut entry = sample();
        entry.document_key = "host-key".into();
        entry.draft_question = Some("Unpublished A".into());
        history
            .merge_recovery_snapshot(&serde_json::to_vec(&vec![&entry]).unwrap(), "host-key")
            .unwrap();
        for index in 0..4 {
            let mut other = entry.clone();
            other.id = "00000002-1111-4222-8333-000000000002".into();
            other.draft_question = Some(format!("Newer B {index}"));
            history
                .merge_recovery_snapshot(&serde_json::to_vec(&vec![other]).unwrap(), "host-key")
                .unwrap();
            history.merge_recovery_snapshot(b"[]", "host-key").unwrap();
        }
        assert_eq!(
            history.get(&entry.id).unwrap().draft_question,
            entry.draft_question
        );
        assert_eq!(history.entries().count(), 2);
        assert_eq!(
            history
                .get("00000002-1111-4222-8333-000000000002")
                .unwrap()
                .draft_question
                .as_deref(),
            Some("Newer B 3")
        );
        assert!(
            history
                .merge_recovery_snapshot(b"[]", "another-document")
                .is_err()
        );
    }
    #[test]
    fn real_edits_fix_legacy_numbers_without_reencoding_other_fields() {
        let fixture = String::from_utf8(fixture()).unwrap();
        let first = fixture
            .trim()
            .strip_prefix('[')
            .unwrap()
            .strip_suffix(']')
            .unwrap();
        let first = format!(
            "{}, \"regionNumber\" : null}}",
            first.strip_suffix('}').unwrap()
        );
        let mut second = sample();
        second.id = "00000002-1111-4222-8333-000000000002".into();
        second.created_at += 1.0;
        let second = serde_json::to_string(&second).unwrap();
        let foreign =
            r#"{"id":"00000004-1111-4222-8333-000000000004","regionNumber":10,"future":true}"#;
        let input = format!("[{first},{foreign},{second}]");
        let mut history = History::decode(input.as_bytes()).unwrap();
        let mut view = history.migrated_entries("host-key").unwrap();
        assert!(!history.reconcile(view.clone(), "host-key").unwrap());
        assert_eq!(history.encode().unwrap(), input.as_bytes());
        view[1].knowledge_note = "A real edit".into();
        assert!(history.reconcile(view, "host-key").unwrap());
        let bytes = history.encode().unwrap();
        let text = std::str::from_utf8(&bytes).unwrap();
        assert!(text.contains(&first.replace("\"regionNumber\" : null", "\"regionNumber\" : 11")));
        assert!(text.contains(foreign));
        let mut history = History::decode(&bytes).unwrap();
        let mut view = history.migrated_entries("host-key").unwrap();
        assert_eq!(
            view.iter()
                .map(|entry| entry.region_number)
                .collect::<Vec<_>>(),
            vec![Some(11), Some(12)]
        );
        assert!(
            !history.reconcile(view.clone(), "host-key").unwrap(),
            "queued duplicate saves are no-ops"
        );
        let mut earlier = sample();
        earlier.id = "00000003-1111-4222-8333-000000000003".into();
        earlier.document_key = "host-key".into();
        earlier.created_at = 0.0; // A newly captured record after a system-clock rollback.
        earlier.region_number = Some(13);
        view.push(earlier);
        history.reconcile(view, "host-key").unwrap();
        let mut history = History::decode(&history.encode().unwrap()).unwrap();
        let mut view = history.migrated_entries("host-key").unwrap();
        assert_eq!(
            view.iter()
                .map(|entry| entry.region_number)
                .collect::<Vec<_>>(),
            vec![Some(11), Some(12), Some(13)]
        );
        view.remove(0);
        history.reconcile(view, "host-key").unwrap();
        let history = History::decode(&history.encode().unwrap()).unwrap();
        assert_eq!(
            history
                .entries()
                .map(|entry| entry.region_number)
                .collect::<Vec<_>>(),
            vec![Some(12), Some(13)]
        );
    }
    #[test]
    fn owned_null_number_replacement_keeps_escaped_key_and_whitespace() {
        let raw = r#"{"region\u004eumber" : null ,"future":"a\/b"}"#;
        assert_eq!(
            migrate_region_number(raw, 7).unwrap(),
            r#"{"region\u004eumber" : 7 ,"future":"a\/b"}"#
        );
    }
    #[test]
    fn knowledge_source_preserves_text_and_converts_the_recorded_turn_prefix() {
        let mut entry = sample();
        let sha = "a".repeat(64);
        entry.capture_sha256 = Some(sha.clone());
        entry.knowledge_note = "  Ideas\r\n\u{a0}".into();
        entry.attachment.text = "Source\r\n\u{a0}".into();
        entry.turns = [
            AnswerState::Finished,
            AnswerState::Cancelled,
            AnswerState::Finished,
        ]
        .into_iter()
        .enumerate()
        .map(|(i, state)| Turn {
            id: format!("00000000-0000-4000-8000-{i:012}"),
            question: format!("q{i}"),
            answer: format!("a{i}"),
            state,
            error: None,
            created_at: i as f64,
            source_pages: None,
        })
        .collect();
        entry.note_turn_count = Some(2);
        let source = entry
            .reading_source(&sha, 1, 20, KnowledgeCoverage::RecordedPrefix)
            .unwrap();
        assert_eq!(source.content, entry.knowledge_note);
        assert_eq!(source.excerpt, entry.attachment.text);
        assert_eq!(source.question, "Q: q0\n\na0\n\nQ: q1\n\na1\n\nQ: q2\n\na2");
        assert_eq!(source.covered_turns, 1);
        assert_eq!(
            entry
                .reading_source(&sha, 1, 20, KnowledgeCoverage::ReviewedSnapshot)
                .unwrap()
                .covered_turns,
            2
        );
        entry.note_turn_count = None;
        assert_eq!(
            entry
                .reading_source(&sha, 1, 20, KnowledgeCoverage::RecordedPrefix)
                .unwrap()
                .covered_turns,
            0
        );
        assert!(
            entry
                .reading_source(&"b".repeat(64), 1, 20, KnowledgeCoverage::RecordedPrefix)
                .is_err()
        );
        let mut second = entry.attachment.clone();
        second.page = 2;
        second.text = "Continuation".into();
        entry.additional_attachments.push(second);
        let combined = entry
            .reading_source(&sha, 3, 20, KnowledgeCoverage::RecordedPrefix)
            .unwrap();
        assert_eq!(combined.pages, vec![1, 3]);
        assert_eq!(
            combined.excerpt,
            format!("{}\n\nContinuation", entry.attachment.text)
        );
        entry.note_turn_count = Some(4);
        assert!(entry.validate().is_err());
    }
    #[test]
    fn knowledge_coverage_roundtrips_without_rewriting_legacy_slots() {
        let raw = fixture();
        let history = History::decode(&raw).unwrap();
        assert_eq!(history.encode().unwrap(), raw[..raw.len() - 1]);
        let mut entry = sample();
        entry.note_turn_count = Some(1);
        let mut history = History::default();
        history.put(entry).unwrap();
        let bytes = history.encode().unwrap();
        assert_eq!(
            History::decode(&bytes)
                .unwrap()
                .entries()
                .next()
                .unwrap()
                .note_turn_count,
            Some(1)
        );
        let mut value: Value = serde_json::from_slice(&bytes).unwrap();
        for invalid in [json!(-1), json!(4294967296u64), json!(2)] {
            value[0]["noteTurnCount"] = invalid;
            assert!(
                History::decode(&serde_json::to_vec(&value).unwrap())
                    .unwrap()
                    .writes_blocked
            );
        }
    }
    #[test]
    fn source_snapshot_checks_aggregate_size_before_allocating_it() {
        let mut entry = sample();
        entry.capture_sha256 = Some("a".repeat(64));
        entry.knowledge_note = "Idea".into();
        entry.question = "q".repeat(MAX_TEXT_BYTES / 2);
        entry.answer = "a".repeat(MAX_TEXT_BYTES / 2);
        assert!(entry.validate().is_ok());
        assert!(
            entry
                .reading_source(&"a".repeat(64), 1, 1, KnowledgeCoverage::RecordedPrefix)
                .unwrap_err()
                .contains("too large")
        );
    }
    #[test]
    fn region_preview_prefers_the_note_then_the_latest_answer_and_bounds_unicode() {
        let mut entry = sample();
        entry.answer = " Original\n\tanswer ".into();
        entry.knowledge_note.clear();
        assert_eq!(entry.answer_preview(), "Original answer");
        entry.knowledge_note = format!("   New\n note {} ", "界".repeat(170));
        let snippet = entry.answer_preview();
        assert!(snippet.starts_with("New note "));
        assert!(snippet.ends_with('…'));
        assert_eq!(snippet.chars().count(), 161);
        assert!(entry.knowledge_note.ends_with(' '));

        entry.turns.clear();
        entry.question = "Earlier question".into();
        entry.materialize_legacy_turn();
        entry.answer.clear();
        entry.knowledge_note.clear();
        entry.turns.last_mut().unwrap().answer = "Most recent turn".into();
        assert_eq!(entry.answer_preview(), "Most recent turn");
    }
    #[test]
    fn only_the_current_unfinished_turn_can_grow_or_finish() {
        let turn = Turn {
            id: "00000000-0000-4000-8000-000000000001".into(),
            question: "Question".into(),
            answer: "partial".into(),
            state: AnswerState::Empty,
            error: None,
            created_at: 1.0,
            source_pages: None,
        };
        let mut next = turn.clone();
        next.answer.push_str(" answer");
        assert!(turn.validate_snapshot_replacement(&next, true).is_ok());
        assert!(turn.validate_snapshot_replacement(&next, false).is_err());
        next.question = "Changed".into();
        assert!(turn.validate_snapshot_replacement(&next, true).is_err());
        next.question = turn.question.clone();
        next.answer = "replacement".into();
        assert!(turn.validate_snapshot_replacement(&next, true).is_err());
        next.answer = turn.answer.clone();
        for state in [
            AnswerState::Finished,
            AnswerState::Cancelled,
            AnswerState::Failed,
        ] {
            next.state = state;
            assert!(turn.validate_snapshot_replacement(&next, true).is_ok());
            let mut later = next.clone();
            later.answer.push('!');
            assert!(next.validate_snapshot_replacement(&later, true).is_err());
            assert!(next.validate_snapshot_replacement(&next, false).is_ok());
        }
    }
    #[test]
    fn legacy_materialization_keeps_the_original_exchange_date_identity_and_missing_proof() {
        let mut entry = sample();
        entry.question = "LEGACY_QUESTION".into();
        entry.answer = "LEGACY_ANSWER".into();
        entry.state = AnswerState::Finished;
        entry.materialize_legacy_turn();
        assert_eq!(entry.turns.len(), 1);
        assert_eq!(entry.turns[0].id, entry.id);
        assert_eq!(entry.turns[0].created_at, entry.created_at);
        assert_eq!(entry.turns[0].question, "LEGACY_QUESTION");
        assert_eq!(entry.turns[0].answer, "LEGACY_ANSWER");
        assert!(entry.turns[0].source_pages.is_none());
        entry.materialize_legacy_turn();
        assert_eq!(entry.turns.len(), 1);
    }
    #[test]
    fn reopening_requires_a_known_revision_and_context_excludes_unfinished_turns() {
        let mut entry = sample();
        let sha = "a".repeat(64);
        assert!(entry.validate_reopen(1, &sha).is_err());
        entry.capture_sha256 = Some(sha.clone());
        assert!(entry.validate_reopen(1, &sha).is_ok());
        assert!(entry.validate_reopen(0, &sha).is_err());
        entry.location_invalidated = Some(true);
        assert!(entry.validate_reopen(1, &sha).is_err());
        entry.location_invalidated = None;
        entry.turns = [
            AnswerState::Finished,
            AnswerState::Cancelled,
            AnswerState::Failed,
            AnswerState::Empty,
        ]
        .into_iter()
        .enumerate()
        .map(|(i, state)| Turn {
            id: format!("00000000-0000-4000-8000-{:012}", i),
            question: format!("question {i}"),
            answer: format!("answer {i}"),
            state,
            error: None,
            created_at: i as f64,
            source_pages: None,
        })
        .collect();
        let completed: Vec<_> = entry.completed_turns().map(|t| t.answer).collect();
        assert_eq!(completed, ["answer 0"]);
        let mut history = History::decode(b"[]").unwrap();
        history.put(entry).unwrap();
        let summary = history.summaries("fixture", &sha).unwrap();
        assert_eq!(summary["entries"][0]["turns"], 4);
        assert_eq!(summary["entries"][0]["completed_turn_count"], 1);
    }
    #[test]
    fn source_navigation_needs_sent_turn_pages_and_the_same_capture_revision() {
        let mut entry = sample();
        entry.capture_sha256 = Some("a".repeat(64));
        entry.turns = vec![Turn {
            id: entry.id.clone(),
            question: "Synthetic question".into(),
            answer: "Unverified marker [p.99]".into(),
            state: AnswerState::Finished,
            error: None,
            created_at: 0.0,
            source_pages: Some(vec![2, 1, 2, 3, 0, u32::MAX]),
        }];
        let sha = "a".repeat(64);
        assert_eq!(entry.navigable_sources(0, 2, &sha), [1, 2]);
        assert!(entry.navigable_sources(1, 2, &sha).is_empty());
        assert!(entry.navigable_sources(0, 2, &"b".repeat(64)).is_empty());
        assert!(entry.navigable_sources(0, 0, &sha).is_empty());
        entry.location_invalidated = Some(true);
        assert!(entry.navigable_sources(0, 2, &sha).is_empty());
        entry.location_invalidated = None;
        entry.capture_sha256 = None;
        assert!(entry.navigable_sources(0, 2, &sha).is_empty());
        entry.capture_sha256 = Some(sha.clone());
        entry.turns[0].source_pages = None;
        assert!(entry.navigable_sources(0, 2, &sha).is_empty());
    }
    #[test]
    fn legacy_rectangle_date_and_unverified_sources_survive_without_reencoding() {
        let bytes = fixture();
        let history = History::decode(&bytes).unwrap();
        let entry = history.entries().next().unwrap();
        assert_eq!(entry.attachment.rect, [[10.25, 20.5], [4.0, 4.0]]);
        assert_eq!(entry.created_at, 804000000.5);
        assert_eq!(entry.attachment.text, "α/β\r\nA synthetic capture");
        assert_eq!(history.encode().unwrap(), bytes[..bytes.len() - 1]);
        assert!(entry.verified_sources(0).is_empty());
        let mut changed = history.clone();
        let mut entry = entry.clone();
        entry.draft_question = Some("New / draft".into());
        changed.put(entry).unwrap();
        let encoded = String::from_utf8(changed.encode().unwrap()).unwrap();
        assert!(encoded.contains("\"rect\":[[10.25,20.5],[4,4]]"));
        assert!(encoded.contains("\"createdAt\":804000000.5"));
        assert!(encoded.contains("New \\/ draft"));
        assert_eq!(
            History::decode(encoded.as_bytes())
                .unwrap()
                .entries()
                .next()
                .unwrap()
                .draft_question
                .as_deref(),
            Some("New / draft")
        );
    }
    #[test]
    fn foreign_nested_records_keep_exact_bytes_and_damaged_records_block_overwrite() {
        let good = String::from_utf8(fixture()).unwrap();
        let mut other: Value = serde_json::from_str(&good).unwrap();
        other[0]["id"] = json!("00000002-1111-4222-8333-000000000002");
        other[0]["attachment"]["future"] = json!({"number":1.0});
        let foreign = serde_json::to_string(&other[0])
            .unwrap()
            .replace("1.0", "1.000000")
            .replace("/", "\\/");
        let joined = format!("[{},{}]", &good[1..good.trim_end().len() - 1], foreign);
        let mut h = History::decode(joined.as_bytes()).unwrap();
        assert!(!h.writes_blocked);
        assert_eq!(h.foreign_count(), 1);
        let mut e = sample();
        e.knowledge_note = "Edited known record".into();
        h.put(e).unwrap();
        assert!(
            String::from_utf8(h.encode().unwrap())
                .unwrap()
                .contains(&foreign)
        );
        let bad = format!(
            "[{},{{\"id\":\"00000003-1111-4222-8333-000000000003\"}}]",
            &good[1..good.trim_end().len() - 1]
        );
        let mut h = History::decode(bad.as_bytes()).unwrap();
        assert_eq!(h.entries().count(), 1);
        assert!(h.writes_blocked);
        assert!(h.remove(&sample().id).is_err());
        assert!(h.encode().is_err());
        assert!(History::decode(b"[{broken").is_err());
        let damaged = History::decode_recovering(b"[{broken").unwrap();
        assert!(damaged.writes_blocked);
        assert!(damaged.entries().next().is_none());
        assert!(damaged.encode().is_err());
    }
    #[test]
    fn migration_numbers_are_stable_without_regenerating_identity_time_or_sources() {
        let mut h = History::default();
        let mut a = sample();
        a.region_number = Some(7);
        h.put(a.clone()).unwrap();
        let mut b = a.clone();
        b.id = "00000002-1111-4222-8333-000000000002".into();
        b.region_number = None;
        b.created_at -= 1.0;
        h.put(b.clone()).unwrap();
        let migrated = h.migrated_entries("new-document-id").unwrap();
        assert_eq!(migrated[0].region_number, Some(7));
        assert_eq!(migrated[1].region_number, Some(8));
        assert_eq!(migrated[1].id, b.id);
        assert_eq!(migrated[1].created_at, b.created_at);
        assert_eq!(migrated[1].document_key, "new-document-id");
        assert!(migrated[0].verified_sources(0).is_empty());
        let mut duplicate: Value = serde_json::from_slice(&fixture()).unwrap();
        let repeated = duplicate[0].clone();
        duplicate.as_array_mut().unwrap().push(repeated);
        assert!(
            History::decode(&serde_json::to_vec(&duplicate).unwrap())
                .unwrap()
                .writes_blocked
        );
    }
    #[test]
    fn summary_view_is_newest_first_with_stable_ties_and_legacy_turn_counts() {
        let mut history = History::default();
        for (index, time) in [10.0, 30.0, 30.0, -0.0, 0.0].into_iter().enumerate() {
            let mut entry = sample();
            entry.id = format!("00000000-1111-4222-8333-{:012}", index + 1);
            entry.created_at = time;
            entry.turns.clear();
            entry.question = if index == 0 {
                String::new()
            } else {
                "Legacy question".into()
            };
            history.put(entry).unwrap();
        }
        let bytes = history.encode().unwrap();
        let view = history.summaries("current-key", &"a".repeat(64)).unwrap();
        let entries = view["entries"].as_array().unwrap();
        let ids: Vec<_> = entries.iter().map(|v| v["id"].as_str().unwrap()).collect();
        assert_eq!(
            ids,
            [2, 3, 1, 4, 5].map(|i| format!("00000000-1111-4222-8333-{i:012}"))
        );
        assert_eq!(entries[0]["turns"], 1);
        assert_eq!(entries[2]["turns"], 0);
        assert_eq!(history.encode().unwrap(), bytes);
    }
    #[test]
    fn malicious_attachment_geometry_and_lengths_are_rejected_before_decode_or_allocation() {
        for v in [f64::INFINITY, f64::NAN, -1.0, 0.0] {
            let mut e = sample();
            e.attachment.rect[1][0] = v;
            assert!(e.validate().is_err());
        }
        let mut e = sample();
        e.attachment.pixel_width = 4097;
        assert!(e.validate().is_err());
        e = sample();
        e.attachment.pixel_width = 7;
        assert!(e.validate().is_err());
        e = sample();
        e.attachment.png = "invalid".into();
        assert!(e.validate().is_err());
        e = sample();
        e.capture_sha256 = Some("../escape".into());
        assert!(e.validate().is_err());
        e = sample();
        e.turns.push(Turn {
            id: e.id.clone(),
            question: "q".into(),
            answer: "a [p.99]".into(),
            state: AnswerState::Finished,
            error: None,
            created_at: 0.0,
            source_pages: Some(vec![1]),
        });
        assert_eq!(e.verified_sources(0), &[1]);
        e.turns[0].source_pages = Some(vec![0]);
        assert!(e.validate().is_err());
    }
}

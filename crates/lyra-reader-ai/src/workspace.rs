//! Durable reading tasks, conversations and notes. Native shells own presentation and I/O;
//! this module owns identity, versions, note deduplication, search and generation instructions.

use serde::{Deserialize, Serialize};
use std::collections::{BTreeMap, BTreeSet};

const MAX_RECORD_CONTENT_BYTES: usize = 16 * 1024 * 1024;

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct SummaryPartsSnapshot {
    pub content: String,
    pub pages: Vec<u32>,
    pub model: String,
}

#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct ReadingRecord {
    pub id: String,
    /// summary, translation, conversation, message, or note.
    pub kind: String,
    /// The result/message/Interleaf session this record was derived from.
    pub source_id: String,
    pub conversation_id: String,
    pub title: String,
    pub content: String,
    pub thoughts: String,
    pub question: String,
    /// One-based pages actually used, never pages merely mentioned by a model.
    pub pages: Vec<u32>,
    pub excerpt: String,
    pub language: String,
    pub model: String,
    pub detail: String,
    pub status: String,
    pub modified: u64,
    pub revision: u32,
    pub source_revision: u32,
    pub originals: Vec<String>,
    pub original_pages: Vec<u32>,
    pub source_hash: String,
    pub covered_turns: u32,
    /// Older generated and edited content remains recoverable.
    pub versions: Vec<String>,
    #[serde(flatten)]
    pub extra: BTreeMap<String, serde_json::Value>,
}

impl ReadingRecord {
    /// Optional metadata stays in the existing opaque map so older native DTOs preserve it.
    pub fn summary_parts(&self) -> Result<Option<SummaryPartsSnapshot>, String> {
        let Some(value) = self.extra.get("summary_parts") else {
            return Ok(None);
        };
        // Check the borrowed JSON before cloning any file-controlled payload.
        let content = value
            .get("content")
            .and_then(serde_json::Value::as_str)
            .ok_or("The saved summary parts have an invalid format.")?;
        let pages = value
            .get("pages")
            .and_then(serde_json::Value::as_array)
            .ok_or("The saved summary parts have an invalid format.")?;
        if content.len() > MAX_RECORD_CONTENT_BYTES
            || pages.iter().any(|page| {
                page.as_u64()
                    .and_then(|page| u32::try_from(page).ok())
                    .is_none_or(|page| page == 0 || !self.pages.contains(&page))
            })
        {
            return Err("The saved summary parts have invalid content or sources.".into());
        }
        serde_json::from_value(value.clone())
            .map(Some)
            .map_err(|_| "The saved summary parts have an invalid format.".into())
    }
    pub fn retain_summary_parts(&mut self, parts: SummaryPartsSnapshot) -> Result<(), String> {
        if parts.content.len() > MAX_RECORD_CONTENT_BYTES
            || parts
                .pages
                .iter()
                .any(|page| *page == 0 || !self.pages.contains(page))
        {
            return Err("The saved summary parts have invalid content or sources.".into());
        }
        self.extra.insert(
            "summary_parts".into(),
            serde_json::to_value(parts).map_err(|error| error.to_string())?,
        );
        Ok(())
    }
}

/// Build an interrupted summary from nonempty responses and their reviewed part pages.
/// Mentioned page numbers never add provenance. Native adapters own clocks and storage.
pub fn partial_summary_record(
    seed: &ReadingRecord,
    part_pages: &[Vec<u32>],
    answers: &[String],
    model: &str,
    modified: u64,
) -> Result<Option<ReadingRecord>, String> {
    validate_record(seed)?;
    if seed.kind != "summary" || answers.len() > part_pages.len() {
        return Err("The partial summary does not match its reviewed parts.".into());
    }
    if seed.originals.len() != seed.original_pages.len() {
        return Err("The summary source passages do not match their pages.".into());
    }
    let scope: BTreeSet<u32> = seed.pages.iter().copied().collect();
    let mut pages = BTreeSet::new();
    let mut bytes = 0usize;
    let mut count = 0usize;
    for (answer, sources) in answers.iter().zip(part_pages) {
        if answer.trim().is_empty() {
            continue;
        }
        if sources
            .iter()
            .any(|page| *page == 0 || !scope.contains(page))
        {
            return Err("The partial summary sources are outside the reviewed scope.".into());
        }
        bytes = bytes
            .checked_add(if count == 0 { 0 } else { 2 })
            .and_then(|length| length.checked_add(answer.len()))
            .filter(|length| *length <= MAX_RECORD_CONTENT_BYTES)
            .ok_or("The partial summary exceeds the supported size.")?;
        count += 1;
        pages.extend(sources.iter().copied());
    }
    if count == 0 {
        return Ok(None);
    }
    let mut content = String::with_capacity(bytes);
    for answer in answers.iter().filter(|answer| !answer.trim().is_empty()) {
        if !content.is_empty() {
            content.push_str("\n\n");
        }
        content.push_str(answer);
    }
    let mut record = seed.clone();
    record.content = content;
    record.model = model.to_owned();
    record.modified = modified;
    record.status = "partial".into();
    record.pages = pages.iter().copied().collect();
    let sources: Vec<_> = seed
        .originals
        .iter()
        .zip(&seed.original_pages)
        .filter(|(_, page)| pages.contains(*page))
        .collect();
    record.originals = sources.iter().map(|(text, _)| (*text).clone()).collect();
    record.original_pages = sources.iter().map(|(_, page)| **page).collect();
    Ok(Some(record))
}

#[derive(Clone, Debug, Default, Serialize, Deserialize)]
pub struct ReadingWorkspace {
    records: Vec<ReadingRecord>,
    source_hash: String,
    #[serde(flatten)]
    extra: BTreeMap<String, serde_json::Value>,
}

/// A saved note's original context, separate from its manually edited ideas.
#[derive(Clone, Debug, PartialEq, Serialize)]
pub struct ReadingNoteSource {
    pub kind: Option<String>,
    pub scope: Option<String>,
    pub whole_document: bool,
    pub can_locate_document: bool,
    pub excerpt: String,
    pub question: String,
    pub answer: Option<ReadingSourceAnswer>,
    pub region_id: Option<String>,
    pub chat_id: Option<String>,
    pub covered_turns: u32,
}

#[derive(Clone, Debug, PartialEq, Serialize)]
pub struct ReadingSourceAnswer {
    pub content: String,
    /// Only the original answer's actual source pages in the current PDF revision.
    pub source_pages: Vec<u32>,
}

/// A local, already validated Interleaf knowledge snapshot and a candidate note identity.
pub struct InterleafImport {
    pub source: ReadingRecord,
    pub note_id: String,
}

#[derive(Default, Debug, Serialize)]
pub struct InterleafImportReport {
    pub changed: bool,
    pub created: usize,
    pub updated: usize,
    pub skipped: usize,
}

impl ReadingWorkspace {
    /// Merge generated sources while keeping the user's saved note and Thoughts intact.
    /// A failed batch leaves the workspace unchanged. Repeated snapshots are semantic no-ops.
    pub fn import_interleaf(
        &mut self,
        imports: Vec<InterleafImport>,
    ) -> Result<InterleafImportReport, String> {
        if imports.is_empty() {
            return Ok(InterleafImportReport::default());
        }
        let mut next = self.clone();
        let mut ids = BTreeMap::new();
        let mut notes = BTreeMap::new();
        for (index, record) in next.records.iter().enumerate() {
            if ids.insert(record.id.clone(), index).is_some()
                || (record.kind == "note"
                    && notes.insert(record.source_id.clone(), index).is_some())
            {
                return Err(
                    "The reading workspace contains duplicate identities. Its data was kept."
                        .into(),
                );
            }
        }
        let mut seen = std::collections::BTreeSet::new();
        let mut report = InterleafImportReport::default();
        for InterleafImport {
            mut source,
            note_id,
        } in imports
        {
            validate_record(&source)?;
            if source.kind != "message"
                || source.conversation_id.is_empty()
                || source.id != format!("interleaf:{}", source.conversation_id)
                || source.source_hash.is_empty()
                || source.source_hash != self.source_hash
                || source.content.is_empty()
                || note_id.is_empty()
                || !seen.insert(source.id.clone())
            {
                return Err("The Interleaf note snapshot has an invalid source identity.".into());
            }
            let mut changed;
            if let Some(&index) = ids.get(&source.id) {
                let old = &next.records[index];
                if old.kind != "message" || old.conversation_id != source.conversation_id {
                    return Err("An Interleaf identity belongs to another reading record. Its data was kept.".into());
                }
                if old.source_hash != source.source_hash {
                    report.skipped += 1;
                    continue;
                }
                let eligible = old.covered_turns <= source.covered_turns;
                let new_content = eligible && old.content != source.content;
                let new_coverage = eligible && old.covered_turns != source.covered_turns;
                // Preserve source metadata unknown to this producer, including provider fields.
                let mut merged = old.clone();
                if new_content || new_coverage {
                    merged.content = source.content.clone();
                    merged.question = source.question.clone();
                    merged.pages = source.pages.clone();
                    merged.excerpt = source.excerpt.clone();
                    merged.detail = source.detail.clone();
                    merged.covered_turns = source.covered_turns;
                    merged.modified = source.modified.max(
                        old.modified
                            .checked_add(1)
                            .ok_or("The Interleaf timestamp is outside its supported range.")?,
                    );
                    if new_content {
                        merged.versions.push(old.content.clone());
                        merged.revision = old
                            .revision
                            .checked_add(1)
                            .ok_or("The note has too many versions.")?;
                    }
                } else if old.content == source.content {
                    // Backfill only missing provenance. This does not alter an editable version.
                    if merged.excerpt.is_empty() {
                        merged.excerpt = source.excerpt.clone();
                    }
                    if merged.question.is_empty() && old.covered_turns == source.covered_turns {
                        merged.question = source.question.clone();
                    }
                } else {
                    report.skipped += 1;
                }
                changed = merged != *old;
                next.records[index] = merged;
                source = next.records[index].clone();
            } else {
                if ids.contains_key(&note_id) || note_id == source.id {
                    return Err("The new reading note identity is already in use.".into());
                }
                source.revision = 1;
                ids.insert(source.id.clone(), next.records.len());
                next.records.push(source.clone());
                changed = true;
            }
            if let Some(&index) = notes.get(&source.id) {
                let note = &mut next.records[index];
                if note.source_hash == source.source_hash {
                    if note.excerpt.is_empty() && !source.excerpt.is_empty() {
                        note.excerpt = source.excerpt.clone();
                        changed = true;
                    }
                    if note.question.is_empty()
                        && note.covered_turns == source.covered_turns
                        && note.source_revision == source.revision
                        && !source.question.is_empty()
                    {
                        note.question = source.question.clone();
                        changed = true;
                    }
                }
                if changed {
                    report.updated += 1;
                }
            } else {
                if ids.contains_key(&note_id) {
                    return Err("The new reading note identity is already in use.".into());
                }
                let mut note = source.clone();
                note.source_revision = source.revision;
                note.source_id = source.id;
                note.id = note_id;
                note.kind = "note".into();
                note.status = "saved".into();
                note.title = note_title(&note.content, &note.title);
                note.versions.clear();
                note.revision = 1;
                ids.insert(note.id.clone(), next.records.len());
                notes.insert(note.source_id.clone(), next.records.len());
                next.records.push(note);
                report.created += 1;
                changed = true;
            }
            report.changed |= changed;
        }
        if report.changed {
            *self = next;
        }
        Ok(report)
    }
    pub fn decode(bytes: &[u8]) -> Result<Self, String> {
        if bytes.len() > 64 * 1024 * 1024 {
            return Err(
                "The saved AI workspace exceeds the supported size. Its file was kept.".into(),
            );
        }
        let result: Self = serde_json::from_slice(bytes).map_err(|e| {
            format!("The saved AI workspace could not be read. Its file was kept: {e}")
        })?;
        for record in &result.records {
            validate_record(record)?;
        }
        Ok(result)
    }

    pub fn encode(&self) -> Result<Vec<u8>, String> {
        let bytes = serde_json::to_vec(self)
            .map_err(|e| format!("Could not save the AI workspace: {e}"))?;
        if bytes.len() > 64 * 1024 * 1024 {
            return Err("The AI workspace is too large to save. Export your notes before adding more. The previous saved file is preserved.".into());
        }
        Ok(bytes)
    }

    /// A separate copy may opt in to the history for these exact PDF bytes.
    /// Do not transfer notes, region conversations, or results from older revisions.
    /// Keep record metadata (including versions) intact across the native boundary.
    pub fn matching_history(mut self, fingerprint: &str) -> Option<Self> {
        if fingerprint.is_empty() || self.source_hash != fingerprint {
            return None;
        }
        let sessions: BTreeSet<_> = self
            .records
            .iter()
            .filter(|r| r.kind == "conversation" && r.source_hash == fingerprint)
            .map(|r| r.id.clone())
            .collect();
        self.records.retain(|r| {
            r.source_hash == fingerprint
                && match r.kind.as_str() {
                    "summary" | "translation" | "conversation" => true,
                    "message" => {
                        sessions.contains(&r.conversation_id) && !r.id.starts_with("interleaf:")
                    }
                    _ => false,
                }
        });
        self.records
            .iter()
            .any(|r| r.kind != "conversation" || !r.question.trim().is_empty())
            .then_some(self)
    }

    pub fn bind_source(&mut self, fingerprint: String) {
        self.source_hash = fingerprint;
    }

    pub fn records(&self) -> Vec<ReadingRecord> {
        self.records
            .iter()
            .map(|record| self.snapshot(record))
            .collect()
    }

    fn snapshot(&self, record: &ReadingRecord) -> ReadingRecord {
        let mut record = record.clone();
        if !record.source_hash.is_empty() && record.source_hash != self.source_hash {
            record.status = "sourceChanged".into();
        }
        record
    }

    /// Project local provenance without writing records or preparing an AI request.
    /// Native adapters validate region-history revisions separately before reopening.
    pub fn note_source(&self, note: &ReadingRecord, page_count: u32) -> ReadingNoteSource {
        let original = self
            .records
            .iter()
            .find(|record| record.id == note.source_id);
        let current = !note.source_hash.is_empty() && note.source_hash == self.source_hash;
        let interleaf = note.source_id.starts_with("interleaf:");
        let region = current
            && interleaf
            && !note.conversation_id.is_empty()
            && note.source_id == format!("interleaf:{}", note.conversation_id);
        let whole_document = original
            .is_some_and(|record| record.kind == "summary" && record.source_id == "document");
        let chat = current
            && !interleaf
            && !note.conversation_id.is_empty()
            && self.records.iter().any(|record| {
                record.id == note.conversation_id
                    && record.kind == "conversation"
                    && record.source_hash == self.source_hash
            });
        ReadingNoteSource {
            kind: original.map(|record| record.kind.clone()),
            scope: original.map(|record| record.source_id.clone()),
            whole_document,
            can_locate_document: current && whole_document && page_count > 0,
            excerpt: note.excerpt.clone(),
            question: note.question.clone(),
            answer: original
                .filter(|_| !interleaf)
                .map(|record| ReadingSourceAnswer {
                    content: record.content.clone(),
                    source_pages: if current && record.source_hash == self.source_hash {
                        record
                            .pages
                            .iter()
                            .copied()
                            .filter(|page| *page > 0 && *page <= page_count)
                            .collect()
                    } else {
                        Vec::new()
                    },
                }),
            region_id: region.then(|| note.conversation_id.clone()),
            chat_id: chat.then(|| note.conversation_id.clone()),
            covered_turns: note.covered_turns,
        }
    }

    /// Independent task runs remain available across scopes and application launches.
    pub fn task_history(
        &self,
        kind: &str,
        source_id: Option<&str>,
    ) -> Result<Vec<ReadingRecord>, String> {
        if !matches!(kind, "summary" | "translation") {
            return Err("History is only available for summary and translation tasks.".into());
        }
        let mut records: Vec<_> = self
            .records
            .iter()
            .rev()
            .filter(|record| {
                record.kind == kind && source_id.is_none_or(|id| record.source_id == id)
            })
            .map(|record| self.snapshot(record))
            .collect();
        // Stable sorting preserves insertion order for tasks completed in the same millisecond.
        records.sort_by_key(|record| std::cmp::Reverse(record.modified));
        Ok(records)
    }

    /// Whole-document and selected-passage translations have independent timelines.
    /// Non-document scopes remain in the selection timeline even when a saved range is
    /// invalid: replay validation still reports that error instead of hiding the record.
    pub fn translation_history(&self, selection: bool) -> Result<Vec<ReadingRecord>, String> {
        Ok(self
            .task_history("translation", None)?
            .into_iter()
            .filter(|record| (record.source_id != "document") == selection)
            .collect())
    }

    /// Replaying a task uses its original range, never the reader's current selection.
    pub fn task_selection(&self, id: &str) -> Result<Option<crate::SelectionRange>, String> {
        let record = self
            .records
            .iter()
            .find(|record| {
                record.id == id && matches!(record.kind.as_str(), "summary" | "translation")
            })
            .ok_or("The saved task could not be found.")?;
        if !record.source_hash.is_empty() && record.source_hash != self.source_hash {
            return Err(
                "The document has changed. Select the passage again before retranslating.".into(),
            );
        }
        if record.source_id == "document" {
            return Ok(None);
        }
        let invalid = "The saved task has no valid selection. Select the passage again.";
        let mut fields = record.source_id.split(':');
        if fields.next() != Some("selection") {
            return Err(invalid.into());
        }
        let mut number = || fields.next().and_then(|field| field.parse::<u32>().ok());
        let page = number()
            .and_then(|page| page.checked_sub(1))
            .ok_or(invalid)?;
        let start = number().ok_or(invalid)?;
        let end = number().ok_or(invalid)?;
        let selection = crate::SelectionRange { page, start, end };
        if fields.next().is_some()
            || end < start
            || reading_scope_key(Some(selection)) != record.source_id
        {
            return Err(invalid.into());
        }
        Ok(Some(selection))
    }

    pub fn put(&mut self, mut record: ReadingRecord) -> Result<ReadingRecord, String> {
        validate_record(&record)?;
        record.pages.sort_unstable();
        record.pages.dedup();
        if record.source_hash.is_empty() {
            record.source_hash = self.source_hash.clone();
        }
        if let Some(old) = self.records.iter_mut().find(|old| old.id == record.id) {
            record.versions = old.versions.clone();
            if old.content != record.content {
                record.versions.push(old.content.clone());
                record.revision = old
                    .revision
                    .checked_add(1)
                    .ok_or("The note has too many versions.")?;
            } else {
                record.revision = old.revision;
            }
            record.extra = old.extra.clone();
            *old = record.clone();
        } else {
            record.revision = 1;
            self.records.push(record.clone());
        }
        Ok(record)
    }

    /// A native save publishes a whole session atomically, never one file write per message.
    pub fn put_all(&mut self, records: Vec<ReadingRecord>) -> Result<(), String> {
        let mut next = self.clone();
        for record in records {
            next.put(record)?;
        }
        *self = next;
        Ok(())
    }

    /// Saving a result twice resolves to the same note and preserves all manual edits.
    pub fn keep(
        &mut self,
        source: ReadingRecord,
        note_id: String,
    ) -> Result<ReadingRecord, String> {
        if let Some(note) = self
            .records
            .iter()
            .find(|r| r.kind == "note" && r.source_id == source.id)
        {
            return Ok(note.clone());
        }
        let mut note = source;
        note.source_revision = note.revision;
        note.source_id = note.id;
        note.id = note_id;
        note.kind = "note".into();
        note.status = "saved".into();
        note.title = note_title(&note.content, &note.title);
        self.put(note)
    }

    pub fn suggestion(&self, note_id: &str) -> Option<ReadingRecord> {
        let note = self
            .records
            .iter()
            .find(|r| r.id == note_id && r.kind == "note")?;
        self.records
            .iter()
            .find(|r| r.id == note.source_id && r.revision > note.source_revision)
            .cloned()
    }

    pub fn apply_suggestion(
        &mut self,
        note_id: &str,
        apply: bool,
        modified: u64,
    ) -> Result<ReadingRecord, String> {
        let source = self
            .suggestion(note_id)
            .ok_or("There are no new ideas to apply.")?;
        let mut note = self
            .records
            .iter()
            .find(|r| r.id == note_id)
            .cloned()
            .ok_or("The note is unavailable.")?;
        if apply {
            note.content = source.content;
        }
        note.source_revision = source.revision;
        note.covered_turns = source.covered_turns;
        note.question = source.question;
        note.modified = modified;
        self.put(note)
    }

    pub fn notes(&self, query: &str, recent: bool) -> Vec<ReadingRecord> {
        let query = query.to_lowercase();
        let mut notes: Vec<_> = self
            .records()
            .into_iter()
            .filter(|r| {
                r.kind == "note"
                    && format!("{}\n{}\n{}", r.title, r.content, r.thoughts)
                        .to_lowercase()
                        .contains(&query)
            })
            .collect();
        if recent {
            notes.sort_by_key(|r| std::cmp::Reverse(r.modified));
        } else {
            notes.sort_by_key(|r| (r.pages.first().copied().unwrap_or(0), r.modified));
        }
        notes
    }
}

fn note_title(content: &str, fallback: &str) -> String {
    let mut closer = None;
    let mut equation = None;
    let short = |line: &str| line.chars().take(80).collect::<String>();
    for line in content
        .lines()
        .map(str::trim)
        .filter(|line| !line.is_empty())
    {
        if let Some(end) = closer {
            if line.as_bytes() == end {
                closer = None;
            } else {
                equation.get_or_insert(line);
            }
            continue;
        }
        if let Some(end) = crate::math::inline::display_closer(line) {
            closer = Some(end);
            continue;
        }
        if matches!(
            line.trim_start_matches('#').trim(),
            "Overview" | "Key ideas" | "By section"
        ) {
            continue;
        }
        let title = line.trim_start_matches(['#', '-', ' ']);
        if !title.is_empty() {
            return short(title);
        }
    }
    // An equation alone should not turn a meaningful source title into "$$".
    if let Some(body) = equation
        && (fallback.trim().is_empty() || closer.is_some())
    {
        return short(body);
    }
    fallback.to_string()
}

pub fn document_fingerprint(path: &str) -> Result<String, String> {
    use sha2::{Digest, Sha256};
    use std::io::Read;
    let mut file = std::fs::File::open(path)
        .map_err(|e| format!("Could not inspect the source document: {e}"))?;
    let mut digest = Sha256::new();
    let mut buffer = [0u8; 64 * 1024];
    loop {
        let length = file
            .read(&mut buffer)
            .map_err(|e| format!("Could not inspect the source document: {e}"))?;
        if length == 0 {
            break;
        }
        digest.update(&buffer[..length]);
    }
    Ok(digest
        .finalize()
        .iter()
        .map(|byte| format!("{byte:02x}"))
        .collect())
}

fn validate_record(record: &ReadingRecord) -> Result<(), String> {
    if record.id.is_empty()
        || !matches!(
            record.kind.as_str(),
            "summary" | "translation" | "conversation" | "message" | "note"
        )
    {
        return Err("The AI record has an invalid identity or type.".into());
    }
    if record.pages.contains(&0) {
        return Err("AI source pages must be one-based.".into());
    }
    if record.content.len() > MAX_RECORD_CONTENT_BYTES {
        return Err("The AI record exceeds the supported size.".into());
    }
    record.summary_parts()?;
    Ok(())
}

/// Source identity is shared by every shell; request builders validate the actual range.
pub fn reading_scope_key(selection: Option<crate::SelectionRange>) -> String {
    match selection {
        None => "document".into(),
        Some(selection) => format!(
            "selection:{}:{}:{}",
            u64::from(selection.page) + 1,
            selection.start,
            selection.end
        ),
    }
}

/// Source identity for a selection that may span pages.
///
/// One fragment uses the existing `selection:page:start:end` key, so a one-page selection is
/// byte-identical to the old format. Several fragments use
/// `selection-multi:page:start:end,page:start:end,...` in page order. That key is deliberately
/// not replayable by [`Workspace::task_selection`] yet: a saved cross-page task reports that its
/// selection must be made again instead of silently replaying one page's range.
pub fn reading_scope_key_fragments(fragments: &[crate::SelectionRange]) -> String {
    if fragments.is_empty() {
        return "document".into();
    }
    if fragments.len() == 1 {
        return reading_scope_key(Some(fragments[0]));
    }
    let parts: Vec<String> = fragments
        .iter()
        .map(|selection| {
            format!(
                "{}:{}:{}",
                u64::from(selection.page) + 1,
                selection.start,
                selection.end
            )
        })
        .collect();
    format!("selection-multi:{}", parts.join(","))
}

/// A prereading choice gates every AI entry point, including inline conversations.
pub fn reading_gate(policy: &str, state: &str, has_cache: bool) -> Result<String, String> {
    if !matches!(policy, "ask" | "always" | "never") {
        return Err("Unknown document prereading preference.".into());
    }
    Ok(if state == "reading" || state == "preparing" {
        "wait"
    } else if has_cache || state == "skipped" || policy == "never" {
        "ready"
    } else if policy == "always" {
        "read"
    } else {
        "ask"
    }
    .into())
}

/// The actual request is decorated before rendering, so both transports preview these bytes.
pub fn reading_instructions(kind: &str, detail: &str, language: &str) -> Result<String, String> {
    let length = match detail {
        "Brief" => "Be brief: one overview and at most three key ideas.",
        "Standard" => "Give one overview, key ideas and concise section summaries.",
        "Detailed" => "Give an overview, key ideas, section summaries, evidence and limitations.",
        _ => return Err("Unknown summary detail level.".into()),
    };
    let language = if language.trim().is_empty() {
        "the document's language"
    } else {
        language.trim()
    };
    Ok(match kind {
        "summary" => format!(
            "\nReading task: {length} Use Markdown headings: Overview, Key ideas, By section. For a selection, explain its meaning and key ideas without inventing sections. Cite only the supplied pages using [p.N]. Respond in {language}."
        ),
        "translation" => format!(
            "\nReading task: translate the supplied text into {language}. Preserve all paragraphs, equations, variables, units and reference numbers. Use terminology consistently across the document. Return only the translation, with [p.N] source markers at paragraph boundaries. Do not summarise or add commentary."
        ),
        "term" => format!(
            "Explain the requested technical term in {language}. Use the supplied document passages as evidence, cite only their pages, and distinguish a general explanation from claims made by this document. Be concise."
        ),
        "note" => format!(
            "\nDistil the supplied discussion into a reading note in {language}. Start with a short descriptive Markdown heading, then key ideas and unresolved questions. Preserve evidence and valid page citations. Do not repeat the entire conversation."
        ),
        _ => return Err("Unknown reading task.".into()),
    })
}

#[derive(Clone, Debug, PartialEq)]
pub struct TranslationBlock {
    pub original: String,
    pub translation: String,
    pub page: u32,
}

/// Markers bind model output to actual source paragraphs. Missing or malformed markers never
/// cause a guessed pairing; the shell can show the raw partial response with an explanation.
pub fn translation_blocks(
    originals: &[String],
    pages: &[u32],
    response: &str,
) -> Result<Vec<TranslationBlock>, String> {
    translation_blocks_from_parts(originals, pages, std::iter::once(response))
}

/// Each provider response has its own prefix. Keep the boundaries so text preceding
/// the first marker of a later reply cannot be appended to the previous translation.
pub fn translation_blocks_from_parts<'a>(
    originals: &[String],
    pages: &[u32],
    responses: impl IntoIterator<Item = &'a str>,
) -> Result<Vec<TranslationBlock>, String> {
    if originals.len() != pages.len() {
        return Err("The translation source map is incomplete.".into());
    }
    let mut translated = BTreeMap::new();
    for section in responses
        .into_iter()
        .flat_map(|response| response.split("<!--lyra:").skip(1))
    {
        let Some((index, content)) = section.split_once("-->") else {
            continue;
        };
        let Ok(index) = index.parse::<usize>() else {
            return Err("The translation returned an invalid paragraph reference.".into());
        };
        if index >= originals.len()
            || translated
                .insert(index, content.trim().to_string())
                .is_some()
        {
            return Err(
                "The translation returned an unknown or duplicate paragraph reference.".into(),
            );
        }
    }
    Ok(originals
        .iter()
        .zip(pages)
        .enumerate()
        .map(|(i, (original, page))| TranslationBlock {
            original: original.clone(),
            translation: translated.remove(&i).unwrap_or_default(),
            page: *page,
        })
        .collect())
}

/// Compose an update input from typed turns, independently of any native shell.
pub fn note_input(turns: &[crate::ConversationTurn], previous: &str) -> String {
    let mut text = format!(
        "Existing saved knowledge (preserve its useful ideas):\n{previous}\n\nComplete discussion:\n"
    );
    for turn in turns {
        text.push_str(&format!(
            "Reader: {}\nLyra: {}\n\n",
            turn.question, turn.answer
        ));
    }
    text
}

/// Candidate labels are copied from source text; clicking one explicitly requests an explanation.
pub fn translation_terms(originals: &[String]) -> Vec<String> {
    let mut terms = Vec::new();
    for word in originals
        .iter()
        .flat_map(|s| s.split(|c: char| !c.is_alphanumeric() && c != '-'))
    {
        if (2..=40).contains(&word.chars().count())
            && word.chars().any(char::is_uppercase)
            && !matches!(
                word,
                "The"
                    | "This"
                    | "That"
                    | "We"
                    | "Our"
                    | "In"
                    | "For"
                    | "With"
                    | "And"
                    | "These"
                    | "It"
            )
            && !terms.iter().any(|t| t == word)
        {
            terms.push(word.to_string());
            if terms.len() == 8 {
                break;
            }
        }
    }
    terms
}

#[cfg(test)]
mod tests {
    use super::*;

    fn partial_summary_seed() -> ReadingRecord {
        ReadingRecord {
            id: "synthetic-partial".into(),
            kind: "summary".into(),
            source_id: reading_scope_key(None),
            source_hash: "synthetic-source".into(),
            pages: vec![1, 2, 3],
            status: "finished".into(),
            content: "older complete".into(),
            originals: vec![
                "First\r\nsource".into(),
                "Second source".into(),
                "Third source".into(),
            ],
            original_pages: vec![1, 2, 3],
            extra: BTreeMap::from([("future".into(), serde_json::json!({"keep": true}))]),
            ..ReadingRecord::default()
        }
    }

    #[test]
    fn partial_summary_keeps_only_answered_sources_and_preserves_the_seed() {
        let seed = partial_summary_seed();
        let partial = partial_summary_record(
            &seed,
            &[vec![1], vec![2], vec![3]],
            &["  Answer cites an unsent page [p.3]\r\n".into(), "".into()],
            "synthetic-model",
            20,
        )
        .unwrap()
        .unwrap();
        assert_eq!(partial.status, "partial");
        assert_eq!(partial.pages, [1]);
        assert_eq!(partial.content, "  Answer cites an unsent page [p.3]\r\n");
        assert_eq!(partial.originals, ["First\r\nsource"]);
        assert_eq!(partial.original_pages, [1]);
        assert_eq!(partial.model, "synthetic-model");
        assert_eq!(partial.modified, 20);
        assert_eq!(partial.extra, seed.extra);
        assert_eq!(seed.status, "finished");
        assert_eq!(seed.content, "older complete");
    }

    #[test]
    fn partial_summary_rejects_invalid_provenance_and_does_not_save_empty_output() {
        let seed = partial_summary_seed();
        assert!(
            partial_summary_record(&seed, &[vec![1]], &[" \r\n".into()], "model", 1)
                .unwrap()
                .is_none()
        );
        for pages in [vec![0], vec![4]] {
            assert!(
                partial_summary_record(&seed, &[pages], &["reply".into()], "model", 1).is_err()
            );
        }
        assert!(partial_summary_record(&seed, &[], &["reply".into()], "model", 1).is_err());
        let mut broken = seed.clone();
        for metadata in [
            serde_json::json!({"content":"parts","pages":[0],"model":"model"}),
            serde_json::json!(null),
        ] {
            let mut corrupt = seed.clone();
            corrupt.extra.insert("summary_parts".into(), metadata);
            assert!(
                partial_summary_record(&corrupt, &[vec![1]], &["reply".into()], "model", 1)
                    .is_err()
            );
        }
        broken.original_pages.pop();
        assert!(
            partial_summary_record(&broken, &[vec![1]], &["reply".into()], "model", 1).is_err()
        );
    }

    #[test]
    fn partial_summary_checks_the_joined_size_before_allocating_content() {
        let seed = partial_summary_seed();
        let answers = vec!["x".repeat(MAX_RECORD_CONTENT_BYTES), "y".into()];
        assert!(
            partial_summary_record(&seed, &[vec![1], vec![2]], &answers, "model", 1)
                .unwrap_err()
                .contains("size")
        );
    }

    #[test]
    fn partial_summary_history_roundtrips_without_replacing_a_completed_record() {
        let seed = partial_summary_seed();
        let mut workspace = ReadingWorkspace::default();
        workspace.bind_source(seed.source_hash.clone());
        workspace.put(seed.clone()).unwrap();
        let old_bytes = serde_json::to_vec(&seed).unwrap();
        assert!(!String::from_utf8_lossy(&old_bytes).contains("summary_parts"));
        assert!(
            serde_json::from_slice::<ReadingRecord>(&old_bytes)
                .unwrap()
                .summary_parts()
                .unwrap()
                .is_none()
        );
        let mut later = seed.clone();
        later
            .retain_summary_parts(SummaryPartsSnapshot {
                content: "saved parts".into(),
                pages: vec![1],
                model: "model".into(),
            })
            .unwrap();
        later.id = "new-partial-attempt".into();
        let partial =
            partial_summary_record(&later, &[vec![1]], &["new partial".into()], "model", 2)
                .unwrap()
                .unwrap();
        assert!(partial.summary_parts().unwrap().is_some());
        workspace.put(partial).unwrap();
        let roundtrip = ReadingWorkspace::decode(&workspace.encode().unwrap()).unwrap();
        let records = roundtrip.records();
        assert_eq!(
            records
                .iter()
                .find(|r| r.id == "new-partial-attempt")
                .unwrap()
                .summary_parts()
                .unwrap(),
            later.summary_parts().unwrap()
        );
        assert_eq!(records.len(), 2);
        assert_eq!(
            records.iter().find(|r| r.id == seed.id).unwrap().content,
            seed.content
        );
        assert_eq!(
            records
                .iter()
                .find(|r| r.id == "new-partial-attempt")
                .unwrap()
                .status,
            "partial"
        );
    }
    fn interleaf(text: &str, covered: u32) -> InterleafImport {
        InterleafImport {
            note_id: "note".into(),
            source: ReadingRecord {
                id: "interleaf:region".into(),
                kind: "message".into(),
                conversation_id: "region".into(),
                content: text.into(),
                excerpt: "Frozen source".into(),
                question: "Q: source\n\nA".into(),
                pages: vec![1],
                source_hash: "current".into(),
                covered_turns: covered,
                modified: 10,
                ..Default::default()
            },
        }
    }
    #[test]
    fn interleaf_import_is_idempotent_and_new_knowledge_only_suggests_manual_note_changes() {
        let mut workspace = ReadingWorkspace::default();
        workspace.bind_source("current".into());
        assert_eq!(
            workspace
                .import_interleaf(vec![interleaf("Idea", 1)])
                .unwrap()
                .created,
            1
        );
        let mut note = workspace.notes("", true).pop().unwrap();
        note.content = "My ideas".into();
        note.thoughts = "My Thoughts".into();
        note.title = "Manual title".into();
        workspace.put(note.clone()).unwrap();
        workspace
            .records
            .iter_mut()
            .find(|record| record.id == "note")
            .unwrap()
            .extra
            .insert("opaque".into(), serde_json::json!({"future":1}));
        note = workspace.notes("", true).pop().unwrap();
        let baseline = workspace.encode().unwrap();
        let mut repeated = interleaf("Idea", 1);
        repeated.source.modified = 999;
        repeated.source.question = "New discussion without new knowledge".into();
        assert!(!workspace.import_interleaf(vec![repeated]).unwrap().changed);
        assert_eq!(workspace.encode().unwrap(), baseline);
        assert!(
            workspace
                .import_interleaf(vec![interleaf("New idea", 2)])
                .unwrap()
                .changed
        );
        let saved = workspace.notes("", true).pop().unwrap();
        assert_eq!(saved.content, note.content);
        assert_eq!(saved.thoughts, note.thoughts);
        assert_eq!(saved.title, note.title);
        assert_eq!(saved.extra, note.extra);
        assert_eq!(workspace.suggestion("note").unwrap().content, "New idea");
        let baseline = workspace.encode().unwrap();
        assert_eq!(
            workspace
                .import_interleaf(vec![interleaf("Old idea", 0)])
                .unwrap()
                .skipped,
            1
        );
        assert_eq!(workspace.encode().unwrap(), baseline);
    }
    #[test]
    fn interleaf_backfills_missing_context_without_invalidating_an_open_edit_version() {
        let mut workspace = ReadingWorkspace::default();
        workspace.bind_source("current".into());
        let mut old = interleaf("Idea", 0);
        old.source.question.clear();
        old.source.excerpt.clear();
        workspace.import_interleaf(vec![old]).unwrap();
        let before = workspace.notes("", true).pop().unwrap();
        assert!(
            workspace
                .import_interleaf(vec![interleaf("Idea", 0)])
                .unwrap()
                .changed
        );
        let after = workspace.notes("", true).pop().unwrap();
        assert_eq!(after.modified, before.modified);
        assert_eq!(after.revision, before.revision);
        assert_eq!(after.excerpt, "Frozen source");
        assert_eq!(after.question, "Q: source\n\nA");
        assert!(
            !workspace
                .import_interleaf(vec![interleaf("Idea", 0)])
                .unwrap()
                .changed
        );
    }
    #[test]
    fn invalid_interleaf_batches_and_foreign_identity_collisions_leave_all_records_intact() {
        let mut workspace = ReadingWorkspace::default();
        workspace.bind_source("current".into());
        let baseline = workspace.encode().unwrap();
        let mut wrong = interleaf("Bad", 1);
        wrong.source.source_hash = "different".into();
        assert!(
            workspace
                .import_interleaf(vec![interleaf("Idea", 1), wrong])
                .is_err()
        );
        assert_eq!(workspace.encode().unwrap(), baseline);
        let mut occupied = interleaf("Idea", 1).source;
        occupied.kind = "summary".into();
        workspace.put(occupied).unwrap();
        let baseline = workspace.encode().unwrap();
        assert!(
            workspace
                .import_interleaf(vec![interleaf("Idea", 1)])
                .is_err()
        );
        assert_eq!(workspace.encode().unwrap(), baseline);
    }
    #[test]
    fn translation_history_retains_scopes_runs_and_original_ranges_after_relaunch() {
        let mut workspace = ReadingWorkspace::default();
        workspace.bind_source("original".into());
        for (id, scope) in [
            ("first", "selection:1:0:12"),
            ("second", "selection:2:8:28"),
            ("retry", "selection:1:0:12"),
            ("whole", "document"),
        ] {
            workspace
                .put(ReadingRecord {
                    id: id.into(),
                    kind: "translation".into(),
                    source_id: scope.into(),
                    content: format!("Translated {id}"),
                    excerpt: format!("Original {id}"),
                    modified: 10,
                    ..Default::default()
                })
                .unwrap();
        }
        workspace.put(source()).unwrap();
        let mut restored = ReadingWorkspace::decode(&workspace.encode().unwrap()).unwrap();
        let history = restored.task_history("translation", None).unwrap();
        assert_eq!(
            history.iter().map(|r| r.id.as_str()).collect::<Vec<_>>(),
            ["whole", "retry", "second", "first"]
        );
        assert_eq!(history.last().unwrap().excerpt, "Original first");
        assert_eq!(
            restored
                .translation_history(false)
                .unwrap()
                .iter()
                .map(|record| record.id.as_str())
                .collect::<Vec<_>>(),
            ["whole"]
        );
        assert_eq!(
            restored
                .translation_history(true)
                .unwrap()
                .iter()
                .map(|record| record.id.as_str())
                .collect::<Vec<_>>(),
            ["retry", "second", "first"]
        );
        assert_eq!(
            restored
                .task_history("translation", Some("selection:1:0:12"))
                .unwrap()
                .len(),
            2
        );
        let selection = restored.task_selection("second").unwrap().unwrap();
        assert_eq!((selection.page, selection.start, selection.end), (1, 8, 28));
        assert!(restored.task_selection("whole").unwrap().is_none());
        assert!(restored.task_history("note", None).is_err());
        restored.bind_source("changed".into());
        assert!(
            restored
                .task_history("translation", None)
                .unwrap()
                .iter()
                .all(|r| r.status == "sourceChanged")
        );
        assert!(
            restored
                .task_selection("second")
                .unwrap_err()
                .contains("document has changed")
        );
        assert!(restored.task_selection("whole").is_err());
    }

    #[test]
    fn replay_rejects_malformed_scope_instead_of_translating_current_selection() {
        let mut workspace = ReadingWorkspace::default();
        for scope in [
            "selection:0:1:2",
            "selection:1:9:2",
            "selection:1:0:2:3",
            "selection:1:0:4294967296",
            "selection:01:0:2",
            "missing",
        ] {
            workspace
                .put(ReadingRecord {
                    id: "bad".into(),
                    kind: "translation".into(),
                    source_id: scope.into(),
                    ..Default::default()
                })
                .unwrap();
            assert!(workspace.task_selection("bad").is_err(), "{scope}");
        }
        assert!(workspace.task_selection("absent").is_err());
    }
    fn source() -> ReadingRecord {
        ReadingRecord {
            id: "result:1".into(),
            kind: "summary".into(),
            content: "An idea".into(),
            ..Default::default()
        }
    }
    #[test]
    fn note_source_keeps_original_context_and_only_current_navigation() {
        let mut workspace = ReadingWorkspace::default();
        workspace.bind_source("current".into());
        workspace
            .put(ReadingRecord {
                id: "chat".into(),
                kind: "conversation".into(),
                ..Default::default()
            })
            .unwrap();
        let original = workspace
            .put(ReadingRecord {
                id: "answer".into(),
                kind: "message".into(),
                conversation_id: "chat".into(),
                question: "Original question".into(),
                content: "Original answer [p.99]".into(),
                excerpt: "Source\r\nsnapshot".into(),
                pages: vec![1, 9],
                ..Default::default()
            })
            .unwrap();
        let mut note = workspace.keep(original, "note".into()).unwrap();
        note.content = "My edited ideas".into();
        let before = workspace.encode().unwrap();
        let context = workspace.note_source(&note, 2);
        assert_eq!(context.kind.as_deref(), Some("message"));
        assert_eq!(context.question, "Original question");
        assert_eq!(context.excerpt, "Source\r\nsnapshot");
        assert_eq!(
            context.answer.as_ref().unwrap().content,
            "Original answer [p.99]"
        );
        assert_eq!(context.answer.as_ref().unwrap().source_pages, [1]);
        assert_eq!(context.chat_id.as_deref(), Some("chat"));
        assert!(context.region_id.is_none());
        assert!(!context.whole_document);
        assert_eq!(workspace.encode().unwrap(), before);

        workspace.bind_source("changed".into());
        let old = workspace.note_source(&note, 2);
        assert!(old.chat_id.is_none());
        assert!(old.region_id.is_none());
        assert!(old.answer.as_ref().unwrap().source_pages.is_empty());
        assert_eq!(old.answer.unwrap().content, "Original answer [p.99]");
        assert_eq!(old.excerpt, context.excerpt);
    }
    #[test]
    fn note_source_distinguishes_document_regions_and_missing_sessions() {
        let mut workspace = ReadingWorkspace::default();
        workspace.bind_source("current".into());
        let source = workspace
            .put(ReadingRecord {
                source_id: "document".into(),
                ..source()
            })
            .unwrap();
        let mut note = workspace.keep(source, "note".into()).unwrap();
        assert!(workspace.note_source(&note, 1).can_locate_document);
        assert!(!workspace.note_source(&note, 0).can_locate_document);
        workspace.bind_source("changed".into());
        assert!(workspace.note_source(&note, 1).whole_document);
        assert!(!workspace.note_source(&note, 1).can_locate_document);
        workspace.bind_source("current".into());
        note.source_id = "interleaf:region".into();
        note.conversation_id = "region".into();
        note.covered_turns = 2;
        let region = workspace.note_source(&note, 1);
        assert_eq!(region.region_id.as_deref(), Some("region"));
        assert!(region.answer.is_none());
        assert!(region.chat_id.is_none());
        assert_eq!(region.covered_turns, 2);
        note.source_id = "interleaf:other".into();
        assert!(workspace.note_source(&note, 1).region_id.is_none());
        note.source_id = "missing".into();
        let missing = workspace.note_source(&note, 1);
        assert!(missing.answer.is_none());
        assert!(missing.chat_id.is_none());
        assert!(missing.kind.is_none());
        workspace
            .put(ReadingRecord {
                id: "region".into(),
                kind: "summary".into(),
                ..Default::default()
            })
            .unwrap();
        assert!(workspace.note_source(&note, 1).chat_id.is_none());
        note.source_hash.clear();
        assert!(!workspace.note_source(&note, 1).can_locate_document);
    }

    #[test]
    fn equation_first_notes_prefer_prose_without_changing_saved_content() {
        for (content, expected) in [
            (
                "## Overview\r\n\r\n$$\r\nx^2\r\n$$\r\n\r\nA useful result",
                "A useful result",
            ),
            (
                "\\[\n\\frac{a}{b}\n\\]\n## Key ideas\n- 中文标题",
                "中文标题",
            ),
            ("$$\nx_i\n$$\n\\[\ny_i\n\\]", "Source title"),
            ("$12 spent on paper\n$$\nx^2\n$$", "$12 spent on paper"),
            ("The value $x$ is known.", "The value $x$ is known."),
        ] {
            let mut workspace = ReadingWorkspace::default();
            let mut record = source();
            record.content = content.into();
            record.title = "Source title".into();
            let mut saved = workspace.keep(record.clone(), "note:1".into()).unwrap();
            assert_eq!(saved.title, expected);
            assert_eq!(saved.content, content);
            saved.title = "My own title".into();
            let edited = workspace.put(saved).unwrap();
            assert_eq!(workspace.keep(record, "note:2".into()).unwrap(), edited);
        }
    }

    #[test]
    fn imported_equation_title_survives_reopen_and_does_not_replace_manual_edits() {
        let mut workspace = ReadingWorkspace::default();
        workspace.bind_source("current".into());
        let first = "$$\nx^2\n$$\n\n## First result";
        workspace
            .import_interleaf(vec![interleaf(first, 1)])
            .unwrap();
        let mut restored = ReadingWorkspace::decode(&workspace.encode().unwrap()).unwrap();
        let mut note = restored.notes("", true).pop().unwrap();
        assert_eq!(note.title, "First result");
        assert_eq!(note.content, first);
        note.title = "Manual title".into();
        restored.put(note).unwrap();
        restored
            .import_interleaf(vec![interleaf("$$\ny\n$$\nNext result", 2)])
            .unwrap();
        let saved = restored.notes("", true).pop().unwrap();
        assert_eq!(saved.title, "Manual title");
        assert_eq!(saved.content, first);
    }

    #[test]
    fn title_keeps_untitled_or_unfinished_math_useful() {
        assert_eq!(note_title("$$\nx + y\n$$", ""), "x + y");
        assert_eq!(
            note_title("\\[\nAn unfinished line", "Fallback"),
            "An unfinished line"
        );
        assert_eq!(note_title("$$\n$$", "Fallback"), "Fallback");
        assert_eq!(
            note_title("$$\na\n$$\n\\[\nb\n\\]\n# Results", ""),
            "Results"
        );
        let text = "例".repeat(100);
        assert_eq!(
            note_title(&format!("$$\nx\n$$\n{text}"), ""),
            "例".repeat(80)
        );
    }

    #[test]
    fn keeping_twice_preserves_edits_and_thoughts() {
        let mut w = ReadingWorkspace::default();
        let mut note = w.keep(source(), "note:1".into()).unwrap();
        note.content = "My corrected idea".into();
        note.thoughts = "Check the evidence".into();
        note = w.put(note).unwrap();
        assert_eq!(w.keep(source(), "note:2".into()).unwrap(), note);
        assert_eq!(w.notes("evidence", false).len(), 1);
        let restored = ReadingWorkspace::decode(&w.encode().unwrap()).unwrap();
        assert_eq!(restored.records(), w.records());
        assert_eq!(restored.records()[0].versions, vec!["An idea"]);
        w.bind_source("original-source".into());
        let mut fresh = source();
        fresh.id = "result:2".into();
        let fresh = w.put(fresh).unwrap();
        w.keep(fresh, "note:3".into()).unwrap();
        w.bind_source("revised-source".into());
        assert_eq!(w.notes("", false).last().unwrap().status, "sourceChanged");
    }
    #[test]
    fn future_workspace_and_record_fields_survive_edits() {
        let mut workspace = ReadingWorkspace::default();
        workspace.put(source()).unwrap();
        let mut json = serde_json::to_value(&workspace).unwrap();
        json["future_workspace"] = serde_json::json!({"enabled": true});
        json["records"][0]["future_record"] = serde_json::json!(["retained", 42]);
        let mut restored = ReadingWorkspace::decode(&serde_json::to_vec(&json).unwrap()).unwrap();
        let mut edited = restored.records()[0].clone();
        edited.content = "Edited".into();
        restored.put(edited).unwrap();
        let encoded: serde_json::Value =
            serde_json::from_slice(&restored.encode().unwrap()).unwrap();
        assert_eq!(encoded["future_workspace"], json["future_workspace"]);
        assert_eq!(
            encoded["records"][0]["future_record"],
            json["records"][0]["future_record"]
        );
    }
    #[test]
    fn history_import_only_includes_matching_results_and_document_chats() {
        let mut w = ReadingWorkspace::default();
        w.bind_source("current".into());
        let record = |kind: &str, id: &str| ReadingRecord {
            kind: kind.into(),
            id: id.into(),
            conversation_id: "session".into(),
            ..Default::default()
        };
        w.put(record("conversation", "session")).unwrap();
        assert!(w.clone().matching_history("current").is_none());
        w.put_all(vec![
            record("message", "answer"),
            record("message", "interleaf:session"),
            record("note", "private"),
            record("summary", "summary"),
            record("translation", "translation"),
            ReadingRecord {
                source_hash: "older".into(),
                ..record("summary", "old")
            },
        ])
        .unwrap();
        assert!(w.clone().matching_history("different").is_none());
        let imported = w.matching_history("current").unwrap();
        assert_eq!(
            imported
                .records
                .iter()
                .map(|r| r.id.as_str())
                .collect::<Vec<_>>(),
            ["session", "answer", "summary", "translation"]
        );
    }

    #[test]
    fn corrupt_cache_is_not_an_empty_workspace() {
        assert!(
            ReadingWorkspace::decode(b"{bad")
                .unwrap_err()
                .contains("file was kept")
        );
        let mut s = source();
        s.pages = vec![0];
        assert!(ReadingWorkspace::default().put(s).is_err());
    }
    #[test]
    fn updated_ideas_require_an_explicit_application_and_keep_personal_thoughts() {
        let mut workspace = ReadingWorkspace::default();
        let mut initial = source();
        initial.covered_turns = 1;
        initial = workspace.put(initial).unwrap();
        let mut note = workspace.keep(initial.clone(), "note".into()).unwrap();
        note.thoughts = "Personal reasoning".into();
        note.content = "Hand edited knowledge".into();
        workspace.put(note).unwrap();
        let mut update = initial;
        update.content = "New distilled ideas".into();
        update.covered_turns = 3;
        workspace.put(update).unwrap();
        assert_eq!(
            workspace.notes("", false)[0].content,
            "Hand edited knowledge"
        );
        assert!(workspace.suggestion("note").is_some());
        let applied = workspace.apply_suggestion("note", true, 42).unwrap();
        assert_eq!(applied.content, "New distilled ideas");
        assert_eq!(applied.thoughts, "Personal reasoning");
        assert_eq!(applied.covered_turns, 3);
        assert!(applied.versions.contains(&"Hand edited knowledge".into()));
        assert!(workspace.suggestion("note").is_none());
    }
    #[test]
    fn prereading_never_allows_an_overlapping_action() {
        for policy in ["ask", "always", "never"] {
            assert_eq!(reading_gate(policy, "reading", false).unwrap(), "wait");
        }
        assert_eq!(reading_gate("ask", "idle", false).unwrap(), "ask");
        assert_eq!(reading_gate("always", "idle", false).unwrap(), "read");
        assert_eq!(reading_gate("never", "idle", false).unwrap(), "ready");
        assert_eq!(reading_gate("ask", "idle", true).unwrap(), "ready");
    }
}

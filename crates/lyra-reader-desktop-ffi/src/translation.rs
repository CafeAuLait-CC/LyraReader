//! Document-owned in-place translation: canonical previews, bounded audited jobs and atomic cache I/O.
use crate::document::{DesktopDocument, chatgpt_account};
use crate::document_cache::{DocumentCache, atomic_write, read_optional_bounded};
use crate::summary_batch::Scope;
use lyra_reader_ai::translation::{
    Cache, Entry, MAX_ANSWER_BYTES, MAX_BYTES, MAX_CONCURRENT, PROMPT_VERSION, cache_key,
};
use lyra_reader_core::Rect;
use lyra_reader_ffi::api::*;
use serde::Serialize;
use serde_json::{Value, json};
use std::{
    path::PathBuf,
    sync::{Arc, Weak},
};

pub(crate) fn append_warning(report: &mut Value, error: String) {
    if !report.is_object() {
        *report = json!({});
    }
    let message =
        format!("The PDF operation completed, but its translation cache needs attention: {error}");
    report["cache_cleanup_error"] = json!(match report["cache_cleanup_error"].as_str() {
        Some(previous) => format!("{previous}. {message}"),
        None => message,
    });
}

mod revisions;
pub(crate) use revisions::RevisionChange;

const FILE: &str = "translations.json";
const DEFAULT_LANGUAGE: &str = "English";

/// One prepared page's characters for the shared translation block/target functions.
///
/// The Linux desktop bridge used to expose this through Linux-only
/// `LyraReaderDocument::text_translation_*` methods. Master now owns the rules as pure
/// `api::translation_blocks` / `api::translation_targets` functions over a page value, so this
/// adapter keeps the document-specific parts: the typed "not prepared" answer and one page
/// transfer reused by every row of an inspect/retry operation.
struct TranslationPage {
    page: u32,
    chars: Vec<TextChar>,
}

impl TranslationPage {
    /// Resolve the page exactly like the retired document methods: an unknown page is an error,
    /// a page the selection cache has not warmed yet is the typed `None` (never a PDFium read).
    fn load(document: &Arc<LyraReaderDocument>, page: u32) -> Result<Option<Self>, String> {
        if document
            .prepared_selection_text_page(page)
            .map_err(|error| error.to_string())?
            .is_none()
        {
            return Ok(None);
        }
        let text_page = document
            .text_page(page)
            .map_err(|error| error.to_string())?;
        Ok(Some(Self {
            page,
            chars: text_page.chars,
        }))
    }

    fn blocks(&self) -> Vec<TranslationTargetRecord> {
        lyra_reader_ffi::api::translation_blocks(self.page, self.chars.clone())
            .into_iter()
            .map(block_target)
            .collect()
    }

    fn targets(&self, start: u32, end: u32) -> Vec<TranslationTargetRecord> {
        lyra_reader_ffi::api::translation_targets(self.page, self.chars.clone(), start, end)
    }
}

/// The shared block record has no `is_block` flag (a block is always a block); the Qt overlay
/// stores blocks and free targets in one table, so it keeps the historical flag set to `true`.
fn block_target(block: TranslationBlockRecord) -> TranslationTargetRecord {
    TranslationTargetRecord {
        page: block.page,
        start: block.start,
        end: block.end,
        rect: block.rect,
        line_rects: block.line_rects,
        source_text: block.source_text,
        source_font_pt: block.source_font_pt,
        is_block: true,
    }
}

#[derive(Default)]
struct Store {
    override_path: Option<PathBuf>,
    protection: Option<String>,
    path: Option<PathBuf>,
    baseline: Option<Vec<u8>>,
    cache: Cache,
    error: Option<String>,
    source_error: Option<String>,
}
impl Store {
    fn load(&mut self, location: &DocumentCache) -> Result<(), String> {
        let path = self
            .override_path
            .clone()
            .unwrap_or_else(|| location.directory.join(FILE));
        let bytes = read_optional_bounded(&path, MAX_BYTES as u64)?;
        if self.path.as_ref() == Some(&path) {
            if bytes != self.baseline {
                return Err("The translation cache changed outside this window. Reopen before saving translations; both versions were kept.".into());
            }
            return Ok(());
        }
        let (cache, error) = match bytes.as_deref() {
            Some(bytes) => match Cache::decode(bytes) {
                Ok(cache) => (cache, None),
                Err(error) => (Cache::default(), Some(error)),
            },
            None => (Cache::default(), None),
        };
        self.path = Some(path);
        self.baseline = bytes;
        self.cache = cache;
        self.error = error;
        Ok(())
    }
    fn warning(&self) -> Option<String> {
        self.protection
            .as_ref()
            .or(self.source_error.as_ref())
            .or(self.error.as_ref())
            .or(self.cache.warning.as_ref())
            .cloned()
    }
    fn put(&mut self, location: &DocumentCache, entry: Entry) -> Result<(), String> {
        if let Some(error) = self.protection.as_ref().or(self.source_error.as_ref()) {
            return Err(error.clone());
        }
        location.validate_opened_pdf_source()?;
        self.load(location)?;
        if let Some(error) = &self.error {
            return Err(error.clone());
        }
        let mut next = self.cache.clone();
        next.put(entry)?;
        let path = self
            .path
            .as_ref()
            .ok_or("The translation cache is not loaded.")?;
        let _lease = crate::document_cache::lock_translation_cache(
            path.parent()
                .ok_or("The translation cache has no directory.")?,
        )?;
        location.validate_opened_pdf_source()?;
        if read_optional_bounded(path, MAX_BYTES as u64)? != self.baseline {
            return Err(
                "The translation cache changed before publication; the original was kept.".into(),
            );
        }
        if let Some(previous) = &self.baseline {
            atomic_write(&path.with_extension("previous.json"), previous)?;
        }
        atomic_write(path, next.encode())?;
        self.baseline = Some(next.encode().to_vec());
        self.cache = next;
        Ok(())
    }
}

#[derive(Clone, Copy, Serialize, PartialEq)]
#[serde(rename_all = "snake_case")]
enum State {
    Prepared,
    Queued,
    Sending,
    Ready,
    Failed,
    Cancelled,
}
#[derive(Clone, Serialize)]
struct RowView {
    id: String,
    view_key: String,
    language: String,
    model: String,
    target: TranslationTargetRecord,
    state: State,
    translated_text: String,
    error: Option<String>,
    cache_warning: Option<String>,
    cached: bool,
}
struct Row {
    view: RowView,
    entry: Entry,
    plan: Option<AiPlanRecord>,
    job: Option<Arc<LyraReaderAiRequest>>,
    done: bool,
    limited: bool,
}
impl Drop for Row {
    fn drop(&mut self) {
        if let Some(job) = &self.job {
            job.cancel();
        }
    }
}

pub(crate) struct Translations {
    base_path: Option<PathBuf>,
    base_baseline: Option<Vec<u8>>,
    session_lease: Option<Arc<crate::session::SessionDirectory>>,
    scope: Arc<Scope>,
    id: u64,
    token: String,
    account: Option<String>,
    source: Weak<LyraReaderDocument>,
    rows: Vec<Row>,
    store: Store,
    running: bool,
    notice: Option<String>,
    key: Option<String>,
    audit_root: Option<PathBuf>,
}
impl Translations {
    pub(crate) fn new(scope: Arc<Scope>) -> Self {
        Self {
            base_path: None,
            base_baseline: None,
            session_lease: None,
            scope,
            id: 0,
            token: String::new(),
            account: None,
            source: Weak::new(),
            rows: Vec::new(),
            store: Store::default(),
            running: false,
            notice: None,
            key: None,
            audit_root: None,
        }
    }
    pub(crate) fn running(&self) -> bool {
        self.running
    }
    fn display_warning(&self) -> Option<String> {
        self.store.warning().or_else(|| self.notice.clone())
    }
    fn snapshot(&mut self) -> Value {
        let value = json!({"token":self.token,"running":self.running,"rows":self.rows.iter().map(|r|&r.view).collect::<Vec<_>>(),"max_concurrent":MAX_CONCURRENT,"prompt_version":PROMPT_VERSION,"default_language":DEFAULT_LANGUAGE,"cache_warning":self.display_warning()});
        // The native shell retains completed overlays. Deliver full answers once, rather
        // than reserializing every completed 512 KiB answer on every streaming poll.
        for row in &mut self.rows {
            if row.view.state == State::Ready {
                row.view.translated_text.clear();
            }
        }
        value
    }
    fn begin_prepare(&mut self) -> Result<(), String> {
        self.rows.clear();
        self.token.clear();
        self.account = None;
        self.source = Weak::new();
        self.id = self.scope.begin()?;
        Ok(())
    }
    // Retry IDs identify previously validated rows, never caller-supplied geometry.
    // Resolve them again against the active source before retiring the old preview.
    fn retry_targets(
        &self,
        document: &Arc<LyraReaderDocument>,
        request: &AiPlanRequestRecord,
        retry: &Value,
    ) -> Result<Vec<TranslationTargetRecord>, String> {
        if retry["retry_token"].as_str() != Some(self.token.as_str())
            || self.token.is_empty()
            || !self.source.ptr_eq(&Arc::downgrade(document))
        {
            return Err(
                "The failed translation belongs to an earlier preview. Select it again.".into(),
            );
        }
        let values = retry["retry_ids"]
            .as_array()
            .ok_or("Invalid translation retry rows.")?;
        if values.is_empty() || values.len() > self.rows.len() {
            return Err("Select at least one failed translation to retry.".into());
        }
        let mut ids = std::collections::HashSet::with_capacity(values.len());
        for value in values {
            let id = value
                .as_str()
                .filter(|id| !id.is_empty())
                .ok_or("Invalid translation retry row.")?;
            if !ids.insert(id) {
                return Err("Duplicate translation retry row.".into());
            }
        }
        let selection = request
            .selection
            .ok_or("Select the failed text to retry.")?;
        if !document.text_page_prepared(selection.page) {
            document
                .text_page(selection.page)
                .map_err(|e| e.to_string())?;
        }
        let page = TranslationPage::load(document, selection.page)?
            .ok_or("The translation text page is not prepared.")?;
        let first = selection.start.min(selection.end);
        let last = selection.start.max(selection.end);
        let mut targets = Vec::with_capacity(ids.len());
        for row in &self.rows {
            if !ids.contains(row.view.id.as_str()) {
                continue;
            }
            let old = &row.view.target;
            if row.view.state != State::Failed
                || old.page != selection.page
                || old.start > last
                || old.end < first
            {
                return Err(
                    "Only failed passages inside the current selection can be retried.".into(),
                );
            }
            let current = page.targets(old.start, old.end);
            let expected = serde_json::to_value(old).map_err(|e| e.to_string())?;
            let mut found = None;
            for target in current {
                if serde_json::to_value(&target).map_err(|e| e.to_string())? == expected {
                    found = Some(target);
                    break;
                }
            }
            targets.push(
                found.ok_or("The failed passage changed. Select it again before translating.")?,
            );
        }
        if targets.len() != ids.len() {
            return Err("A failed translation row is no longer available.".into());
        }
        Ok(targets)
    }
    fn prepare(
        &mut self,
        document: &Arc<LyraReaderDocument>,
        mut request: AiPlanRequestRecord,
        account: Option<String>,
        location: &DocumentCache,
        retry: Option<&Value>,
    ) -> Result<Value, String> {
        if self.running {
            return Err("Stop the current translation before preparing another.".into());
        }
        let targets = if let Some(retry) = retry {
            let targets = self.retry_targets(document, &request, retry)?;
            self.begin_prepare()?;
            targets
        } else {
            self.begin_prepare()?;
            let selection = request
                .selection
                .ok_or("Select text to translate in place.")?;
            if !document.text_page_prepared(selection.page) {
                document
                    .text_page(selection.page)
                    .map_err(|e| e.to_string())?;
            }
            TranslationPage::load(document, selection.page)?
                .ok_or("The translation text page is not prepared.")?
                .targets(selection.start, selection.end)
        };
        if targets.is_empty() {
            return Err("The selection has no text to translate.".into());
        }
        request.action = AiActionRecord::TranslateSelection;
        request.document_knowledge = false;
        request.document_knowledge_text = None;
        request.document_knowledge_pages.clear();
        if account.is_some() {
            request.base_url = "https://api.openai.com/v1".into();
            request.reasoning_mode = "default".into();
            request.reasoning_encoding = "none".into();
        }
        let language = request
            .language
            .as_deref()
            .map(str::trim)
            .filter(|s| !s.is_empty())
            .unwrap_or(DEFAULT_LANGUAGE)
            .to_owned();
        request.language = Some(language.clone());
        let warning = self
            .capture_base(location)
            .err()
            .or_else(|| self.store.load(location).err())
            .or_else(|| self.store.warning());
        let mut first = None;
        let mut parts = Vec::new();
        let mut previews = Vec::new();
        let mut estimated = 0u64;
        for target in targets {
            request.selection = Some(AiSelectionRecord {
                page: target.page,
                start: target.start,
                end: target.end,
            });
            let plan = document
                .prepare_inplace_translation_plan(request.clone())
                .and_then(|plan| {
                    if account.is_some() {
                        render_chatgpt_plan(plan)
                    } else {
                        render_ai_plan(plan, AiWireTransport::ChatCompletions)
                    }
                })
                .map_err(|e| e.to_string())?;
            if plan.parts.len() != 1 {
                return Err("One translation target must produce exactly one request.".into());
            }
            let rect = Rect::new(
                target.rect.x_pt,
                target.rect.y_pt,
                target.rect.width_pt,
                target.rect.height_pt,
            );
            let key = cache_key(
                &target.source_text,
                target.page,
                rect,
                &language,
                &plan.model,
                PROMPT_VERSION,
            )?;
            let cached = if self.store.protection.is_none()
                && self.store.source_error.is_none()
                && self.store.error.is_none()
            {
                self.store.cache.get(&key).cloned()
            } else {
                None
            };
            let entry = cached.clone().unwrap_or_else(|| Entry {
                key: key.clone(),
                page: target.page,
                x: rect.min_x(),
                y: rect.min_y(),
                width: rect.size.width,
                height: rect.size.height,
                source_text: target.source_text.clone(),
                translated_text: String::new(),
                language: language.clone(),
                model: plan.model.clone(),
                prompt_version: PROMPT_VERSION.into(),
                range_start: Some(target.start),
                range_end: Some(target.end),
                is_block: target.is_block,
                created_at: chrono::Utc::now().to_rfc3339_opts(chrono::SecondsFormat::Secs, true),
            });
            let view = RowView {
                id: key.clone(),
                view_key: cache_key(
                    &entry.source_text,
                    0,
                    entry.rect(),
                    &entry.language,
                    &entry.model,
                    &entry.prompt_version,
                )?,
                language: entry.language.clone(),
                model: entry.model.clone(),
                target,
                state: if cached.is_some() {
                    State::Ready
                } else {
                    State::Prepared
                },
                translated_text: entry.translated_text.clone(),
                error: None,
                cache_warning: warning.clone(),
                cached: cached.is_some(),
            };
            if cached.is_none() {
                estimated = estimated
                    .checked_add(plan.estimated_tokens)
                    .ok_or("The translation token estimate overflowed.")?;
                previews.push(json!({"id":key,"title":format!("Passage {}",previews.len()+1),"page_span":format!("Page {}",entry.page+1),"part_index":parts.len()}));
                parts.extend(plan.parts.clone());
                if first.is_none() {
                    first = Some(plan.clone());
                }
            }
            self.rows.push(Row {
                view,
                entry,
                plan: cached.is_none().then_some(plan),
                job: None,
                done: false,
                limited: false,
            });
        }
        self.token = crate::marks::uuid()?;
        self.source = Arc::downgrade(document);
        let envelope = if let Some(mut plan) = first {
            plan.parts = parts;
            plan.estimated_tokens = estimated;
            let mut value = serde_json::to_value(plan).map_err(|e| e.to_string())?;
            if let Some(account) = &account {
                value["chatgpt_account"] = json!(account);
            }
            value["kind"] = json!("inplace_translation");
            value["token"] = json!(self.token);
            value["translation_rows"] = json!(previews);
            Some(value)
        } else {
            None
        };
        self.account = if envelope.is_some() { account } else { None };
        Ok(json!({"plan":envelope,"translation":self.snapshot()}))
    }
    fn start(
        &mut self,
        document: &Arc<LyraReaderDocument>,
        token: &str,
        account: Option<&str>,
        credential: Option<&str>,
        root: PathBuf,
    ) -> Result<Value, String> {
        if self.running {
            return Err("This translation is already running.".into());
        }
        if token.is_empty()
            || token != self.token
            || self.scope.cancelled(self.id)
            || !self.source.ptr_eq(&Arc::downgrade(document))
        {
            return Err(
                "The translation preview changed or was cancelled. Preview again before sending."
                    .into(),
            );
        }
        if account != self.account.as_deref() {
            return Err("The ChatGPT connection changed. Preview the translation again.".into());
        }
        let key = credential.ok_or(if account.is_some() {
            "Sign in to ChatGPT before starting the translation."
        } else {
            "Missing API key."
        })?;
        for row in &mut self.rows {
            if row.view.state == State::Prepared {
                row.view.state = State::Queued;
            }
        }
        self.key = Some(key.to_owned());
        self.audit_root = Some(root);
        self.running = true;
        self.schedule()?;
        Ok(self.snapshot())
    }
    fn schedule(&mut self) -> Result<(), String> {
        if self.scope.cancelled(self.id) {
            self.stop();
            return Ok(());
        }
        while self.rows.iter().filter(|r| r.job.is_some()).count() < MAX_CONCURRENT {
            if self.scope.cancelled(self.id) {
                self.stop();
                break;
            }
            let Some(row) = self.rows.iter_mut().find(|r| r.view.state == State::Queued) else {
                break;
            };
            let plan = row
                .plan
                .take()
                .ok_or("The prepared translation is unavailable.")?;
            let key = self
                .key
                .as_ref()
                .ok_or("Translation credentials are unavailable.")?;
            let root = self
                .audit_root
                .as_ref()
                .ok_or("The translation audit directory is unavailable.")?;
            let observer = crate::audit::observer(root.clone(), &plan);
            let job = if self.account.is_some() {
                start_chatgpt_request_audited(plan, key.clone(), observer)
            } else {
                start_ai_request_audited(plan, key.clone(), false, Some(observer))
            };
            match job {
                Ok(job) => {
                    row.job = Some(job);
                    row.view.state = State::Sending;
                }
                Err(error) => {
                    row.view.state = State::Failed;
                    row.view.error = Some(error.to_string());
                }
            }
        }
        self.running = self
            .rows
            .iter()
            .any(|r| r.job.is_some() || r.view.state == State::Queued);
        if !self.running {
            self.key = None;
            self.audit_root = None;
        }
        Ok(())
    }
    fn stop(&mut self) {
        for row in &mut self.rows {
            if let Some(job) = &row.job {
                job.cancel();
            }
            if matches!(
                row.view.state,
                State::Queued | State::Sending | State::Prepared
            ) {
                row.view.state = State::Cancelled;
                row.plan = None;
            }
        }
        self.key = None;
        self.audit_root = None;
        self.running = self.rows.iter().any(|row| row.job.is_some());
    }
    fn cancel_row(
        &mut self,
        document: &Arc<LyraReaderDocument>,
        token: &str,
        id: &str,
        location: &DocumentCache,
    ) -> Result<Value, String> {
        let row = self
            .rows
            .iter_mut()
            .find(|row| row.view.id == id)
            .ok_or("The translation row is no longer available.")?;
        if matches!(
            row.view.state,
            State::Prepared | State::Queued | State::Sending
        ) {
            if let Some(job) = &row.job {
                job.cancel();
            }
            // Keep the job until polling drains its audit/completion events. A late
            // Done must not publish a cancelled answer, or cancel the other rows.
            row.view.state = State::Cancelled;
            row.view.translated_text.clear();
            row.plan = None;
        }
        self.poll(document, token, location)
    }
    fn poll(
        &mut self,
        document: &Arc<LyraReaderDocument>,
        token: &str,
        location: &DocumentCache,
    ) -> Result<Value, String> {
        if token != self.token {
            return Err("This translation response belongs to an earlier preview.".into());
        }
        if !self.source.ptr_eq(&Arc::downgrade(document)) {
            self.scope.cancel();
        }
        if self.scope.cancelled(self.id) {
            self.stop();
        }
        for row in &mut self.rows {
            let Some(job) = &row.job else {
                continue;
            };
            let finished = job.is_finished();
            let events = job.poll();
            for event in events {
                match event {
                    AiEventRecord::Delta { text }
                        if !row.limited && row.view.state != State::Cancelled =>
                    {
                        if row
                            .view
                            .translated_text
                            .len()
                            .checked_add(text.len())
                            .is_some_and(|n| n <= MAX_ANSWER_BYTES)
                        {
                            row.view.translated_text.push_str(&text);
                        } else {
                            row.limited = true;
                            row.view.error = Some(
                                "The translation exceeds the 512 KiB limit; it was not cached."
                                    .into(),
                            );
                            job.cancel();
                        }
                    }
                    AiEventRecord::Done => row.done = true,
                    AiEventRecord::Error {
                        message, cancelled, ..
                    } => {
                        row.view.error = Some(message);
                        if row.view.state != State::Cancelled {
                            row.view.state = if cancelled {
                                State::Cancelled
                            } else {
                                State::Failed
                            };
                        }
                    }
                    _ => {}
                }
            }
            if finished {
                row.job = None;
                if row.view.state == State::Sending
                    && row.done
                    && !row.limited
                    && !row.view.translated_text.trim().is_empty()
                {
                    row.view.state = State::Ready;
                    row.entry.translated_text = row.view.translated_text.clone();
                    row.entry.created_at =
                        chrono::Utc::now().to_rfc3339_opts(chrono::SecondsFormat::Secs, true);
                    if self.scope.cancelled(self.id) {
                        row.view.state = State::Cancelled;
                        continue;
                    }
                    match self.store.put(location, row.entry.clone()) {
                        Ok(()) => {
                            row.view.cached = true;
                            if self.store.override_path.is_none() {
                                self.base_path = Some(location.directory.join(FILE));
                                self.base_baseline = self.store.baseline.clone();
                            }
                        }
                        Err(error) => row.view.cache_warning = Some(error),
                    }
                } else if row.view.state == State::Sending {
                    row.view.state = State::Failed;
                    row.view.error.get_or_insert(
                        "The request ended without a complete translation; nothing was cached."
                            .into(),
                    );
                }
            }
        }
        self.schedule()?;
        Ok(self.snapshot())
    }
    fn inspect(
        &mut self,
        document: &Arc<LyraReaderDocument>,
        page: u32,
        location: &DocumentCache,
    ) -> Result<Value, String> {
        lyra_reader_core::checked_page_index(page, document.page_count(), |p| {
            lyra_reader_core::page_out_of_range_message(p, document.page_count())
        })?;
        self.capture_base(location)?;
        self.store.load(location)?;
        if let Some(error) = &self.store.protection {
            return Ok(
                json!({"entries":[],"prompt_version":PROMPT_VERSION,"default_language":DEFAULT_LANGUAGE,"cache_warning":error}),
            );
        }
        if let Some(error) = self
            .store
            .source_error
            .as_ref()
            .or(self.store.error.as_ref())
        {
            return Ok(
                json!({"entries":[],"prompt_version":PROMPT_VERSION,"default_language":DEFAULT_LANGUAGE,"cache_warning":error}),
            );
        }
        let entries = self
            .store
            .cache
            .entries_for_page(page)?
            .into_iter()
            .cloned()
            .collect::<Vec<_>>();
        if entries.is_empty() {
            return Ok(
                json!({"entries":[],"prompt_version":PROMPT_VERSION,"default_language":DEFAULT_LANGUAGE,"cache_warning":self.display_warning()}),
            );
        }
        if !document.text_page_prepared(page) {
            document.text_page(page).map_err(|e| e.to_string())?;
        }
        let translation_page = TranslationPage::load(document, page)?
            .ok_or("The translation page is not prepared.")?;
        let blocks = translation_page.blocks();
        // Same character count the retired cache-handle lookup answered with: a page transfer
        // holds the selection cache's full character vector, including whitespace.
        let characters = translation_page.chars.len();
        let mut valid = Vec::new();
        let mut stale = 0usize;
        for entry in entries {
            let matches = |t: &&TranslationTargetRecord| {
                t.source_text == entry.source_text
                    && (t.rect.x_pt - entry.x).abs() < 1.5
                    && (t.rect.y_pt - entry.y).abs() < 1.5
                    && (t.rect.width_pt - entry.width).abs() < 1.5
                    && (t.rect.height_pt - entry.height).abs() < 1.5
            };
            let target = if entry.is_block {
                blocks.iter().find(matches).cloned()
            } else if let Some((start, end)) = entry.range_start.zip(entry.range_end) {
                if start > end || end as usize >= characters {
                    stale += 1;
                    continue;
                }
                let targets = translation_page.targets(start, end);
                targets.iter().find(matches).cloned()
            } else {
                None
            };
            if let Some(target) = target {
                let view_key = cache_key(
                    &entry.source_text,
                    0,
                    entry.rect(),
                    &entry.language,
                    &entry.model,
                    &entry.prompt_version,
                )?;
                valid.push(json!({"entry":entry,"target":target,"view_key":view_key}));
            } else {
                stale += 1;
            }
        }
        // A working revision may still be undone. Hide invalid overlays without destroying
        // the original cache; its source- and geometry-derived identities cannot be reused.
        Ok(
            json!({"entries":valid,"stale":stale,"prompt_version":PROMPT_VERSION,"default_language":DEFAULT_LANGUAGE,"cache_warning":self.display_warning()}),
        )
    }
}

impl DesktopDocument {
    pub(crate) fn request_translation_cancel(&self) {
        self.translation_scope.cancel();
    }
    pub(crate) fn translations_running(&self) -> Result<bool, String> {
        Ok(self
            .translations
            .lock()
            .map_err(|_| "Translation state is unavailable.")?
            .running())
    }
    pub(crate) fn translation_command(&self, op: &str, r: &Value) -> Result<Value, String> {
        let document = self.active()?;
        if matches!(op, "translation_prepare" | "translation_start")
            && (self.ai_running()? || self.summary_running()?)
        {
            return Err(
                "Stop the current response before preparing or sending an in-place translation."
                    .into(),
            );
        }
        // Match the established edit -> active identity -> marks -> store lock order.
        let _edits = self
            .edits
            .lock()
            .map_err(|_| "Page-edit state is unavailable.")?;
        if !Arc::ptr_eq(&self.active()?, &document) {
            return Err("The document changed before the translation operation.".into());
        }
        let marks = self
            .marks
            .lock()
            .map_err(|_| "Annotation state is unavailable.")?;
        let location = marks.cache_location()?;
        let mut translations = self
            .translations
            .lock()
            .map_err(|_| "Translation state is unavailable.")?;
        if matches!(
            op,
            "translation_prepare" | "translation_inspect" | "translation_start"
        ) {
            translations.store.source_error = marks.validate_opened_source().err();
        }
        match op {
            "translation_prepare" => translations.prepare(
                &document,
                crate::region::request(r["request"].clone())?,
                chatgpt_account(&r["request"])?.map(str::to_owned),
                location,
                (r.get("retry_ids").is_some() || r.get("retry_token").is_some()).then_some(r),
            ),
            "translation_start" => {
                location.validate_opened_pdf_source()?;
                let account = chatgpt_account(r)?;
                let field = if account.is_some() {
                    "chatgpt_access_token"
                } else {
                    "api_key"
                };
                translations.start(
                    &document,
                    r["token"].as_str().ok_or("Missing translation token.")?,
                    account,
                    r[field].as_str(),
                    location.root.clone(),
                )
            }
            "translation_poll" => translations.poll(
                &document,
                r["token"].as_str().ok_or("Missing translation token.")?,
                location,
            ),
            "translation_cancel" => {
                let token = r["token"].as_str().ok_or("Missing translation token.")?;
                // A queued cleanup may arrive after a newer preview. Its token owns
                // only the earlier scope and must not cancel the current admission.
                if token != translations.token {
                    return Ok(json!({"cancelled":false,"obsolete":true}));
                }
                self.translation_scope.cancel();
                translations.poll(&document, token, location)
            }
            "translation_cancel_row" => {
                let token = r["token"].as_str().ok_or("Missing translation token.")?;
                if token != translations.token {
                    return Ok(json!({"cancelled":false,"obsolete":true}));
                }
                let id = r["row_id"]
                    .as_str()
                    .filter(|id| !id.is_empty())
                    .ok_or("Missing translation row.")?;
                translations.cancel_row(&document, token, id, location)
            }
            "translation_inspect" => translations.inspect(
                &document,
                u32::try_from(r["page"].as_u64().ok_or("Missing translation page.")?)
                    .map_err(|_| "Invalid translation page.")?,
                location,
            ),
            _ => Err("Unknown translation operation.".into()),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::{
        fs,
        io::{Read, Write},
        net::TcpListener,
        sync::{
            Mutex,
            atomic::{AtomicBool, AtomicUsize, Ordering},
        },
        thread,
        time::{Duration, Instant},
    };
    struct Fixture {
        root: PathBuf,
        document: DesktopDocument,
        cache: DocumentCache,
    }
    impl Fixture {
        fn new() -> Self {
            let root = std::env::temp_dir().join(format!(
                "lyra-translation-{}",
                crate::marks::uuid().unwrap()
            ));
            fs::create_dir(&root).unwrap();
            let path = root.join("synthetic.pdf");
            let mut stream = "BT /F1 12 Tf 40 720 Td ".to_owned();
            for i in 0..6 {
                stream.push_str(&format!(
                    "(Synthetic paragraph {i} for translation.) Tj 0 -50 Td "
                ));
            }
            stream.push_str("ET");
            let objects=["<< /Type /Catalog /Pages 2 0 R >>".into(),"<< /Type /Pages /Kids [3 0 R] /Count 1 >>".into(),"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 4 0 R >> >> /Contents 5 0 R >>".into(),"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>".into(),format!("<< /Length {} >>\nstream\n{stream}\nendstream",stream.len())];
            let mut pdf = "%PDF-1.7\n".to_owned();
            let mut offsets = Vec::new();
            for (i, object) in objects.iter().enumerate() {
                offsets.push(pdf.len());
                pdf.push_str(&format!("{} 0 obj\n{object}\nendobj\n", i + 1));
            }
            let xref = pdf.len();
            pdf.push_str("xref\n0 6\n0000000000 65535 f \n");
            for offset in offsets {
                pdf.push_str(&format!("{offset:010} 00000 n \n"));
            }
            pdf.push_str(&format!(
                "trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n{xref}\n%%EOF\n"
            ));
            fs::write(&path, pdf).unwrap();
            let document =
                DesktopDocument::open_with_cache_root(&path, None, Some(&root.join("cache")))
                    .unwrap();
            let cache = document
                .marks
                .lock()
                .unwrap()
                .cache_location()
                .unwrap()
                .clone();
            Self {
                root,
                document,
                cache,
            }
        }
        fn copied(name: &str) -> Self {
            let root = std::env::temp_dir().join(format!(
                "lyra-translation-revisions-{}",
                crate::marks::uuid().unwrap()
            ));
            fs::create_dir(&root).unwrap();
            let path = root.join("synthetic.pdf");
            fs::copy(
                PathBuf::from(env!("CARGO_MANIFEST_DIR"))
                    .join("../../tests/fixtures")
                    .join(name),
                &path,
            )
            .unwrap();
            let document =
                DesktopDocument::open_with_cache_root(&path, None, Some(&root.join("cache")))
                    .unwrap();
            let cache = document
                .marks
                .lock()
                .unwrap()
                .cache_location()
                .unwrap()
                .clone();
            Self {
                root,
                document,
                cache,
            }
        }
        fn request(&self, base: &str) -> Value {
            let page = self.document.active().unwrap().text_page(0).unwrap();
            json!({"action":"TranslateSelection","base_url":base,"model":"synthetic","language":"French","current_page":0,"selection":{"page":0,"start":0,"end":page.chars.len()-1},"region":null,"question":null,"history":[],"temperature":null,"max_tokens":null,"reasoning_mode":"default","reasoning_encoding":"none","document_knowledge":false,"document_knowledge_text":null,"document_knowledge_pages":[]})
        }
    }
    impl Drop for Fixture {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(&self.root);
        }
    }
    struct Server {
        url: String,
        bodies: Arc<Mutex<Vec<Vec<u8>>>>,
        peak: Arc<AtomicUsize>,
        stop: Arc<AtomicBool>,
        hold: Arc<AtomicBool>,
        worker: Option<thread::JoinHandle<()>>,
    }
    impl Server {
        fn new(delay: Duration, complete: bool) -> Self {
            let listener = TcpListener::bind("127.0.0.1:0").unwrap();
            listener.set_nonblocking(true).unwrap();
            let url = format!("http://{}/v1", listener.local_addr().unwrap());
            let bodies = Arc::new(Mutex::new(Vec::new()));
            let peak = Arc::new(AtomicUsize::new(0));
            let active = Arc::new(AtomicUsize::new(0));
            let stop = Arc::new(AtomicBool::new(false));
            let hold = Arc::new(AtomicBool::new(false));
            let (b, p, a, s, h) = (
                bodies.clone(),
                peak.clone(),
                active,
                stop.clone(),
                hold.clone(),
            );
            let worker = thread::spawn(move || {
                let mut children = Vec::new();
                while !s.load(Ordering::SeqCst) {
                    match listener.accept() {
                        Ok((mut socket, _)) => {
                            // macOS inherits O_NONBLOCK from the non-blocking listener onto
                            // accepted sockets; the worker reads a blocking, bounded request.
                            socket.set_nonblocking(false).unwrap();
                            let (b, p, a, s, h) =
                                (b.clone(), p.clone(), a.clone(), s.clone(), h.clone());
                            children.push(thread::spawn(move||{
                    socket.set_read_timeout(Some(Duration::from_secs(3))).unwrap();let mut bytes=Vec::new();let mut buffer=[0;4096];let header_end=loop {let n=socket.read(&mut buffer).unwrap();assert!(n>0);bytes.extend_from_slice(&buffer[..n]);if let Some(i)=bytes.windows(4).position(|v|v==b"\r\n\r\n"){break i+4;}assert!(bytes.len()<65536);};
                    let header=std::str::from_utf8(&bytes[..header_end]).unwrap();let count=header.lines().find_map(|l|l.split_once(':').filter(|(name,_)|name.eq_ignore_ascii_case("content-length")).map(|(_,v)|v.trim().parse::<usize>().unwrap())).unwrap();assert!(count<1024*1024);
                    while bytes.len()-header_end<count {let n=socket.read(&mut buffer).unwrap();assert!(n>0);bytes.extend_from_slice(&buffer[..n]);}
                    b.lock().unwrap().push(bytes[header_end..header_end+count].to_vec());let now=a.fetch_add(1,Ordering::SeqCst)+1;p.fetch_max(now,Ordering::SeqCst);
                    let begun=Instant::now();while (begun.elapsed()<delay || h.load(Ordering::SeqCst)) && !s.load(Ordering::SeqCst){thread::sleep(Duration::from_millis(5));}
                    let done=if complete {"data: [DONE]\n\n"}else{""};let body=format!("data: {{\"choices\":[{{\"delta\":{{\"content\":\"Synthetic complete translation\"}}}}]}}\n\n{done}");let response=format!("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{body}",body.len());let _=socket.write_all(response.as_bytes());a.fetch_sub(1,Ordering::SeqCst);
                }));
                        }
                        Err(e) if e.kind() == std::io::ErrorKind::WouldBlock => {
                            thread::sleep(Duration::from_millis(2))
                        }
                        Err(e) => panic!("loopback accept: {e}"),
                    }
                }
                for child in children {
                    child.join().unwrap();
                }
            });
            Self {
                url,
                bodies,
                peak,
                stop,
                hold,
                worker: Some(worker),
            }
        }
    }
    impl Drop for Server {
        fn drop(&mut self) {
            self.stop.store(true, Ordering::SeqCst);
            self.worker.take().unwrap().join().unwrap();
        }
    }
    fn wait(doc: &DesktopDocument, token: &Value) -> Value {
        let deadline = Instant::now() + Duration::from_secs(15);
        loop {
            let state = doc
                .command(json!({"op":"translation_poll","token":token}))
                .unwrap();
            if state["running"] == false {
                return state;
            }
            assert!(
                Instant::now() < deadline,
                "translation did not finish: {state}"
            );
            thread::sleep(Duration::from_millis(10));
        }
    }

    fn seed(fixture: &Fixture) -> Vec<u8> {
        let document = fixture.document.active().unwrap();
        let mut cache = Cache::default();
        for page in 0..document.page_count() {
            let text = document.text_page(page).unwrap();
            let target = TranslationPage::load(&document, page)
                .unwrap()
                .unwrap()
                .targets(0, text.chars.len() as u32 - 1)
                .remove(0);
            let rect = Rect::new(
                target.rect.x_pt,
                target.rect.y_pt,
                target.rect.width_pt,
                target.rect.height_pt,
            );
            cache
                .put(Entry {
                    key: cache_key(
                        &target.source_text,
                        page,
                        rect,
                        "French",
                        "synthetic",
                        PROMPT_VERSION,
                    )
                    .unwrap(),
                    page,
                    x: rect.min_x(),
                    y: rect.min_y(),
                    width: rect.size.width,
                    height: rect.size.height,
                    source_text: target.source_text,
                    translated_text: format!("SAVED_{page}"),
                    language: "French".into(),
                    model: "synthetic".into(),
                    prompt_version: PROMPT_VERSION.into(),
                    range_start: Some(target.start),
                    range_end: Some(target.end),
                    is_block: target.is_block,
                    created_at: "2026-11-18T00:00:00Z".into(),
                })
                .unwrap();
        }
        let bytes = cache.encode().to_vec();
        fs::write(fixture.cache.directory.join(FILE), &bytes).unwrap();
        bytes
    }
    fn saved_text(doc: &DesktopDocument, page: u32) -> Vec<String> {
        doc.command(json!({"op":"translation_inspect","page":page}))
            .unwrap()["entries"]
            .as_array()
            .unwrap()
            .iter()
            .map(|v| v["entry"]["translatedText"].as_str().unwrap().to_owned())
            .collect()
    }
    #[test]
    fn publishing_a_translation_snapshot_preserves_an_external_cache_deletion() {
        let fixture = Fixture::new();
        let original = seed(&fixture);
        let mut translations = fixture.document.translations.lock().unwrap();
        let snapshot = translations.save_snapshot(&fixture.cache).unwrap().unwrap();
        let path = fixture.cache.directory.join(FILE);
        fs::remove_file(&path).unwrap();
        let error = translations
            .publish_snapshot(&fixture.cache, Some(&snapshot))
            .unwrap_err();
        assert!(error.contains("destination translations changed"));
        assert!(
            !path.exists(),
            "An external deletion must not be silently undone"
        );
        let recovery = fs::read_dir(&fixture.cache.directory)
            .unwrap()
            .filter_map(Result::ok)
            .find(|e| {
                e.file_name()
                    .to_string_lossy()
                    .starts_with("translations.recovery-")
            })
            .unwrap();
        assert_eq!(fs::read(recovery.path()).unwrap(), original);
    }
    #[test]
    fn revision_cache_follows_move_delete_undo_redo_and_verified_save_without_touching_the_base() {
        let fixture = Fixture::copied("multipage.pdf");
        let original = seed(&fixture);
        let doc = &fixture.document;
        assert_eq!(saved_text(doc, 0), vec!["SAVED_0"]);
        let before_view = doc
            .command(json!({"op":"translation_inspect","page":0}))
            .unwrap()["entries"][0]["view_key"]
            .as_str()
            .unwrap()
            .to_owned();
        assert_eq!(before_view.len(), 64);
        let moved = doc
            .command(json!({"op":"page_stage","operation":{"Move":{"pages":[0],"destination":2}}}))
            .unwrap();
        assert!(moved["report"]["cache_cleanup_error"].is_null(), "{moved}");
        assert_eq!(saved_text(doc, 2), vec!["SAVED_0"]);
        assert_eq!(
            doc.command(json!({"op":"translation_inspect","page":2}))
                .unwrap()["entries"][0]["view_key"],
            before_view
        );
        let path = doc
            .translations
            .lock()
            .unwrap()
            .store
            .override_path
            .clone()
            .unwrap();
        assert!(path.exists());
        assert_eq!(
            fs::read(fixture.cache.directory.join(FILE)).unwrap(),
            original
        );
        doc.command(json!({"op":"page_undo"})).unwrap();
        assert_eq!(saved_text(doc, 0), vec!["SAVED_0"]);
        doc.command(json!({"op":"page_redo"})).unwrap();
        assert_eq!(saved_text(doc, 2), vec!["SAVED_0"]);
        doc.command(json!({"op":"page_stage","operation":{"Delete":{"pages":[0]}}}))
            .unwrap();
        assert_eq!(saved_text(doc, 1), vec!["SAVED_0"]);
        assert_eq!(saved_text(doc, 0), vec!["SAVED_2"]);
        let saved = doc.command(json!({"op":"document_save"})).unwrap();
        assert!(saved["report"]["cache_cleanup_error"].is_null(), "{saved}");
        assert_eq!(doc.active().unwrap().page_count(), 2);
        assert_eq!(saved_text(doc, 1), vec!["SAVED_0"]);
        assert_eq!(
            fs::read(fixture.cache.directory.join(FILE)).unwrap(),
            original
        );
        let reopened = DesktopDocument::open_with_cache_root(
            &fixture.cache.document,
            None,
            Some(&fixture.root.join("cache")),
        )
        .unwrap();
        assert_eq!(saved_text(&reopened, 1), vec!["SAVED_0"]);
        assert_eq!(saved_text(&reopened, 0), vec!["SAVED_2"]);
    }
    #[test]
    fn rotation_invalidates_only_that_revision_and_new_working_answers_survive_redo_and_save_as() {
        let fixture = Fixture::copied("multipage.pdf");
        let original = seed(&fixture);
        let pdf = fs::read(&fixture.cache.document).unwrap();
        let doc = &fixture.document;
        doc.command(
            json!({"op":"page_stage","operation":{"Rotate":{"pages":[0],"quarter_turns":1}}}),
        )
        .unwrap();
        assert!(saved_text(doc, 0).is_empty());
        assert_eq!(saved_text(doc, 1), vec!["SAVED_1"]);
        {
            let mut translations = doc.translations.lock().unwrap();
            let mut entry = translations
                .store
                .cache
                .entries()
                .find(|e| e.page == 1)
                .unwrap()
                .clone();
            entry.translated_text = "SAVED_WORKING_REVISION".into();
            translations.store.put(&fixture.cache, entry).unwrap();
        }
        doc.command(json!({"op":"page_undo"})).unwrap();
        assert_eq!(saved_text(doc, 0), vec!["SAVED_0"]);
        assert_eq!(saved_text(doc, 1), vec!["SAVED_1"]);
        doc.command(json!({"op":"page_redo"})).unwrap();
        assert_eq!(saved_text(doc, 1), vec!["SAVED_WORKING_REVISION"]);
        let destination = fixture.root.join("derived.pdf");
        let copy = doc
            .command(json!({"op":"save_document_copy","destination":destination}))
            .unwrap();
        assert!(copy["cache_cleanup_error"].is_null(), "{copy}");
        let reopened = DesktopDocument::open_with_cache_root(
            &destination,
            None,
            Some(&fixture.root.join("cache")),
        )
        .unwrap();
        assert_eq!(saved_text(&reopened, 1), vec!["SAVED_WORKING_REVISION"]);
        assert!(saved_text(&reopened, 0).is_empty());
        assert_eq!(fs::read(&fixture.cache.document).unwrap(), pdf);
        assert_eq!(
            fs::read(fixture.cache.directory.join(FILE)).unwrap(),
            original
        );
    }
    #[test]
    fn an_unreadable_working_cache_does_not_turn_a_saved_pdf_into_a_failure_or_get_deleted() {
        let fixture = Fixture::copied("multipage.pdf");
        seed(&fixture);
        let doc = &fixture.document;
        doc.command(
            json!({"op":"page_stage","operation":{"Rotate":{"pages":[0],"quarter_turns":1}}}),
        )
        .unwrap();
        let path = doc
            .translations
            .lock()
            .unwrap()
            .store
            .override_path
            .clone()
            .unwrap();
        fs::write(&path, b"foreign revision cache bytes").unwrap();
        let saved = doc.command(json!({"op":"document_save"})).unwrap();
        assert!(
            saved["report"]["cache_cleanup_error"]
                .as_str()
                .unwrap()
                .contains("recovery files were kept")
        );
        assert_eq!(doc.active().unwrap().page_rotations().unwrap()[0], 1);
        assert_eq!(fs::read(&path).unwrap(), b"foreign revision cache bytes");
        doc.translations.lock().unwrap().session_lease = None;
        assert_eq!(fs::read(&path).unwrap(), b"foreign revision cache bytes");
    }

    #[test]
    #[ignore = "subprocess fixture, executed by translation_cache_survives_process_exit_and_recovery"]
    fn translation_cache_crash_fixture() {
        let root = PathBuf::from(
            std::env::var_os("LYRA_READER_TRANSLATION_CRASH_ROOT")
                .expect("parent supplies an isolated scratch directory"),
        );
        let doc = DesktopDocument::open_with_cache_root(
            &root.join("synthetic.pdf"),
            None,
            Some(&root.join("cache")),
        )
        .unwrap();
        doc.command(json!({"op":"page_stage","operation":{"Move":{"pages":[0],"destination":2}}}))
            .unwrap();
        assert_eq!(saved_text(&doc, 2), vec!["SAVED_0"]);
        let location = doc.marks.lock().unwrap().cache_location().unwrap().clone();
        {
            let mut translations = doc.translations.lock().unwrap();
            let mut entry = translations
                .store
                .cache
                .entries()
                .find(|e| e.page == 2)
                .unwrap()
                .clone();
            entry.translated_text = "SURVIVED_PROCESS_EXIT".into();
            translations.store.put(&location, entry).unwrap();
        }
        // Deliberately bypass Rust destructors; OS locks are released by process exit.
        std::process::exit(0);
    }
    #[test]
    fn translation_cache_survives_process_exit_and_recovery() {
        let fixture = Fixture::copied("multipage.pdf");
        let original = seed(&fixture);
        let output = std::process::Command::new(std::env::current_exe().unwrap())
            .args([
                "--exact",
                "translation::tests::translation_cache_crash_fixture",
                "--ignored",
                "--nocapture",
            ])
            .env("LYRA_READER_TRANSLATION_CRASH_ROOT", &fixture.root)
            .output()
            .unwrap();
        assert!(
            output.status.success(),
            "{}",
            String::from_utf8_lossy(&output.stderr)
        );
        let restored = DesktopDocument::open_with_cache_root(
            &fixture.cache.document,
            None,
            Some(&fixture.root.join("cache")),
        )
        .unwrap();
        assert_ne!(
            restored.active().unwrap().path(),
            fixture.cache.document.to_string_lossy()
        );
        assert_eq!(saved_text(&restored, 2), vec!["SURVIVED_PROCESS_EXIT"]);
        assert_eq!(saved_text(&restored, 0), vec!["SAVED_1"]);
        assert_eq!(
            fs::read(fixture.cache.directory.join(FILE)).unwrap(),
            original
        );
        restored.command(json!({"op":"document_discard"})).unwrap();
        assert_eq!(saved_text(&restored, 0), vec!["SAVED_0"]);
    }
    #[test]
    fn revision_cache_garbage_collection_follows_retained_pdf_history() {
        let fixture = Fixture::copied("multipage.pdf");
        seed(&fixture);
        let doc = &fixture.document;
        for _ in 0..38 {
            doc.command(
                json!({"op":"page_stage","operation":{"Move":{"pages":[0],"destination":2}}}),
            )
            .unwrap();
        }
        let translations = doc.translations.lock().unwrap();
        let directory = &translations.session_lease.as_ref().unwrap().path;
        let files = fs::read_dir(directory)
            .unwrap()
            .map(|e| e.unwrap().path())
            .filter(|p| {
                p.file_name()
                    .unwrap()
                    .to_string_lossy()
                    .starts_with("lyra-translations-")
                    && p.extension().is_some_and(|s| s == "json")
            })
            .collect::<Vec<_>>();
        assert!(!files.is_empty());
        assert!(
            files.len() <= 33,
            "unreachable revision cache files were retained: {}",
            files.len()
        );
    }

    #[test]
    fn chatgpt_inplace_translation_freezes_each_payload_and_rejects_other_credentials() {
        let f = Fixture::new();
        let mut request = f.request("http://127.0.0.1:1/v1");
        request["chatgpt_account"] = json!("synthetic-translation-account");
        let preview = f
            .document
            .command(json!({"op":"translation_prepare","request":request}))
            .unwrap();
        let plan = &preview["plan"];
        assert_eq!(plan["chatgpt_account"], "synthetic-translation-account");
        assert_eq!(
            plan["endpoint"],
            lyra_reader_ai::openai::CHATGPT_RESPONSES_ENDPOINT
        );
        let parts = plan["parts"].as_array().unwrap();
        assert!(parts.len() > 1);
        for part in parts {
            let wire: Value = serde_json::from_str(part["wire_body"].as_str().unwrap()).unwrap();
            assert_eq!(wire["store"], false);
            assert!(wire["input"].is_array());
        }
        let mut start = json!({"op":"translation_start","token":plan["token"],
            "chatgpt_account":"other-account","api_key":"synthetic-api-key"});
        assert!(
            f.document
                .command(start.clone())
                .unwrap_err()
                .contains("connection changed")
        );
        start["chatgpt_account"] = json!("synthetic-translation-account");
        assert!(
            f.document
                .command(start)
                .unwrap_err()
                .contains("Sign in to ChatGPT")
        );
        let stopped = f
            .document
            .command(json!({"op":"translation_cancel","token":plan["token"]}))
            .unwrap();
        assert_eq!(stopped["running"], false);
        assert!(!f.cache.directory.join(FILE).exists());
    }
    #[test]
    fn translation_control_metadata_identifies_the_current_cache_contract() {
        let fixture = Fixture::new();
        let inspect = fixture
            .document
            .command(json!({"op":"translation_inspect","page":0}))
            .unwrap();
        assert_eq!(inspect["prompt_version"], PROMPT_VERSION);
        assert_eq!(inspect["default_language"], "English");
        let preview = fixture.document.command(json!({"op":"translation_prepare","request":fixture.request("http://127.0.0.1:9/v1")})).unwrap();
        assert_eq!(preview["translation"]["prompt_version"], PROMPT_VERSION);
        assert_eq!(
            preview["translation"]["default_language"],
            inspect["default_language"]
        );
    }

    #[test]
    fn translation_retry_selection_only_prepares_validated_failed_passages() {
        let fixture = Fixture::new();
        let failed = Server::new(Duration::ZERO, false);
        let request = fixture.request(&failed.url);
        let first = fixture
            .document
            .command(json!({"op":"translation_prepare","request":request}))
            .unwrap();
        let token = &first["plan"]["token"];
        fixture
            .document
            .command(json!({"op":"translation_start","token":token,"api_key":"synthetic"}))
            .unwrap();
        let state = wait(&fixture.document, token);
        assert!(
            state["rows"]
                .as_array()
                .unwrap()
                .iter()
                .all(|row| row["state"] == "failed")
        );
        let rows = state["rows"].as_array().unwrap();
        let ids = json!([rows[1]["id"], rows[4]["id"]]);
        let fresh = Server::new(Duration::ZERO, true);
        let mut retry = fixture.request(&fresh.url);
        retry["model"] = json!("synthetic-current-model");
        for invalid in [
            json!([]),
            json!([rows[1]["id"], rows[1]["id"]]),
            json!(["unknown-row"]),
            json!([42]),
            json!([""]),
        ] {
            assert!(fixture.document.command(json!({"op":"translation_prepare","request":retry,"retry_ids":invalid,"retry_token":token})).is_err());
            let old = fixture
                .document
                .command(json!({"op":"translation_poll","token":token}))
                .unwrap();
            assert_eq!(old["token"], *token);
            assert_eq!(old["rows"].as_array().unwrap().len(), 6);
        }
        assert!(fixture.document.command(json!({"op":"translation_prepare","request":retry,"retry_ids":ids,"retry_token":"obsolete"})).is_err());
        let mut outside = retry.clone();
        outside["selection"] =
            json!({"page":0,"start":rows[0]["target"]["start"],"end":rows[0]["target"]["end"]});
        assert!(fixture.document.command(json!({"op":"translation_prepare","request":outside,"retry_ids":ids,"retry_token":token})).is_err());
        let preview = fixture.document.command(json!({"op":"translation_prepare","request":retry,"retry_ids":ids,"retry_token":token})).unwrap();
        assert!(fresh.bodies.lock().unwrap().is_empty());
        assert_eq!(preview["plan"]["parts"].as_array().unwrap().len(), 2);
        let targets = preview["translation"]["rows"].as_array().unwrap();
        assert_eq!(targets.len(), 2);
        for (actual, original) in targets.iter().zip([&rows[1], &rows[4]]) {
            assert_eq!(actual["target"], original["target"]);
            assert_eq!(actual["state"], "prepared");
            assert_eq!(actual["model"], "synthetic-current-model");
        }
        let fresh_token = &preview["plan"]["token"];
        fixture
            .document
            .command(json!({"op":"translation_start","token":fresh_token,"api_key":"synthetic"}))
            .unwrap();
        let done = wait(&fixture.document, fresh_token);
        assert!(
            done["rows"]
                .as_array()
                .unwrap()
                .iter()
                .all(|row| row["state"] == "ready")
        );
        let bodies = fresh.bodies.lock().unwrap();
        assert_eq!(bodies.len(), 2);
        for part in preview["plan"]["parts"].as_array().unwrap() {
            assert!(
                bodies
                    .iter()
                    .any(|body| body == part["wire_body"].as_str().unwrap().as_bytes())
            );
        }
        assert_eq!(failed.bodies.lock().unwrap().len(), 6);
        assert_eq!(
            Cache::decode(&fs::read(fixture.cache.directory.join(FILE)).unwrap())
                .unwrap()
                .entries()
                .count(),
            2
        );
        assert!(fixture.document.command(json!({"op":"translation_prepare","request":retry,"retry_ids":[targets[0]["id"]],"retry_token":fresh_token})).is_err());
    }

    #[test]
    fn translation_preview_and_cancel_admission_do_not_send_or_create_a_cache() {
        let fixture = Fixture::new();
        let request = fixture.request("http://127.0.0.1:9/v1");
        let original = fs::read(&fixture.cache.document).unwrap();
        let preview = fixture
            .document
            .command(json!({"op":"translation_prepare","request":request}))
            .unwrap();
        assert_eq!(preview["plan"]["parts"].as_array().unwrap().len(), 6);
        assert_eq!(preview["translation"]["rows"].as_array().unwrap().len(), 6);
        assert!(!fixture.cache.directory.join(FILE).exists());
        fixture.document.request_translation_cancel();
        assert!(fixture.document.command(json!({"op":"translation_start","token":preview["plan"]["token"],"api_key":"synthetic"})).is_err());
        assert_eq!(fs::read(&fixture.cache.document).unwrap(), original);
    }
    #[test]
    fn obsolete_translation_cleanup_does_not_cancel_a_new_preview() {
        let fixture = Fixture::new();
        let server = Server::new(Duration::from_millis(20), true);
        let request = fixture.request(&server.url);
        let old = fixture
            .document
            .command(json!({"op":"translation_prepare","request":request}))
            .unwrap();
        let next = fixture
            .document
            .command(json!({"op":"translation_prepare","request":request}))
            .unwrap();
        assert_ne!(old["plan"]["token"], next["plan"]["token"]);
        let cleanup = fixture
            .document
            .command(json!({"op":"translation_cancel","token":old["plan"]["token"]}))
            .unwrap();
        assert_eq!(cleanup["obsolete"], true);
        assert!(server.bodies.lock().unwrap().is_empty());
        let token = &next["plan"]["token"];
        fixture
            .document
            .command(json!({"op":"translation_start","token":token,"api_key":"synthetic"}))
            .unwrap();
        let state = wait(&fixture.document, token);
        assert!(
            state["rows"]
                .as_array()
                .unwrap()
                .iter()
                .all(|row| row["state"] == "ready")
        );
        assert_eq!(server.bodies.lock().unwrap().len(), 6);
    }
    #[test]
    fn translation_bodies_match_previews_three_jobs_complete_and_reopen_without_http() {
        let fixture = Fixture::new();
        let server = Server::new(Duration::from_millis(160), true);
        let request = fixture.request(&server.url);
        let preview = fixture
            .document
            .command(json!({"op":"translation_prepare","request":request}))
            .unwrap();
        assert!(server.bodies.lock().unwrap().is_empty());
        let token = &preview["plan"]["token"];
        // Hold every response until all three admitted jobs are in flight. A 160 ms delay
        // window is too small to distinguish the concurrency contract from test scheduling
        // on a loaded machine; the hold makes the peak assertion deterministic.
        server.hold.store(true, Ordering::SeqCst);
        fixture
            .document
            .command(json!({"op":"translation_start","token":token,"api_key":"synthetic"}))
            .unwrap();
        let deadline = Instant::now() + Duration::from_secs(15);
        while server.peak.load(Ordering::SeqCst) < 3 {
            assert!(
                Instant::now() < deadline,
                "three translation requests did not arrive: peak={} bodies={}",
                server.peak.load(Ordering::SeqCst),
                server.bodies.lock().unwrap().len()
            );
            thread::sleep(Duration::from_millis(5));
        }
        server.hold.store(false, Ordering::SeqCst);
        let state = wait(&fixture.document, token);
        assert!(
            state["rows"]
                .as_array()
                .unwrap()
                .iter()
                .all(|r| r["state"] == "ready" && r["cached"] == true),
            "{state}"
        );
        assert_eq!(server.peak.load(Ordering::SeqCst), 3);
        let actual = server.bodies.lock().unwrap().clone();
        assert_eq!(actual.len(), 6);
        for part in preview["plan"]["parts"].as_array().unwrap() {
            let expected = part["wire_body"].as_str().unwrap().as_bytes();
            assert!(actual.iter().any(|body| body == expected));
        }
        let cache = Cache::decode(&fs::read(fixture.cache.directory.join(FILE)).unwrap()).unwrap();
        assert_eq!(cache.entries().count(), 6);
        let reopened = DesktopDocument::open_with_cache_root(
            &fixture.cache.document,
            None,
            Some(&fixture.root.join("cache")),
        )
        .unwrap();
        let inspect = reopened
            .command(json!({"op":"translation_inspect","page":0}))
            .unwrap();
        assert_eq!(inspect["entries"].as_array().unwrap().len(), 6);
        let hit = reopened
            .command(json!({"op":"translation_prepare","request":fixture.request(&server.url)}))
            .unwrap();
        assert!(hit["plan"].is_null());
        assert_eq!(server.bodies.lock().unwrap().len(), 6);
        let audit = fs::read_to_string(fixture.cache.root.join("Audit/ai-requests.jsonl")).unwrap();
        assert_eq!(audit.lines().count(), 6);
        assert!(!audit.contains("Synthetic paragraph"));
    }
    #[test]
    fn single_row_cancellation_keeps_other_jobs_and_audits_each_outbound_request() {
        let fixture = Fixture::new();
        let server = Server::new(Duration::ZERO, true);
        server.hold.store(true, Ordering::SeqCst);
        let preview = fixture
            .document
            .command(json!({"op":"translation_prepare","request":fixture.request(&server.url)}))
            .unwrap();
        let token = &preview["plan"]["token"];
        let rows = preview["translation"]["rows"].as_array().unwrap();
        assert_eq!(rows.len(), 6);
        let active_id = rows[0]["id"].clone();
        let queued_id = rows[5]["id"].clone();
        fixture
            .document
            .command(json!({"op":"translation_start","token":token,"api_key":"synthetic"}))
            .unwrap();
        let deadline = Instant::now() + Duration::from_secs(3);
        while server.bodies.lock().unwrap().len() < 3 {
            assert!(Instant::now() < deadline);
            thread::sleep(Duration::from_millis(2));
        }
        let queued = fixture
            .document
            .command(json!({"op":"translation_cancel_row","token":token,"row_id":queued_id}))
            .unwrap();
        assert_eq!(queued["rows"][5]["state"], "cancelled");
        assert_eq!(queued["rows"][0]["state"], "sending");
        let cancelled = fixture
            .document
            .command(json!({"op":"translation_cancel_row","token":token,"row_id":active_id}))
            .unwrap();
        assert_eq!(cancelled["rows"][0]["state"], "cancelled");
        assert_eq!(cancelled["rows"][5]["state"], "cancelled");
        server.hold.store(false, Ordering::SeqCst);
        let complete = wait(&fixture.document, token);
        let rows = complete["rows"].as_array().unwrap();
        assert_eq!(rows.iter().filter(|row| row["state"] == "ready").count(), 4);
        assert_eq!(
            rows.iter()
                .filter(|row| row["state"] == "cancelled")
                .count(),
            2
        );
        let entries = fixture
            .document
            .command(json!({"op":"translation_inspect","page":0}))
            .unwrap();
        assert_eq!(entries["entries"].as_array().unwrap().len(), 4);
        assert!(
            entries["entries"]
                .as_array()
                .unwrap()
                .iter()
                .all(|row| row["entry"]["key"] != active_id && row["entry"]["key"] != queued_id)
        );
        let expected = preview["plan"]["parts"]
            .as_array()
            .unwrap()
            .iter()
            .take(5)
            .map(|part| part["wire_body"].as_str().unwrap().as_bytes().to_vec())
            .collect::<Vec<_>>();
        let mut actual = server.bodies.lock().unwrap().clone();
        let mut expected = expected;
        actual.sort();
        expected.sort();
        assert_eq!(actual, expected);
        let audit = fs::read_to_string(fixture.cache.root.join("Audit/ai-requests.jsonl")).unwrap();
        assert_eq!(audit.lines().count(), 5);
        assert!(!audit.contains("Synthetic paragraph"));
    }

    #[test]
    fn single_row_cancellation_rejects_stale_owners_and_does_not_remove_ready_cache() {
        let fixture = Fixture::new();
        let server = Server::new(Duration::ZERO, true);
        let request = fixture.request(&server.url);
        let old = fixture
            .document
            .command(json!({"op":"translation_prepare","request":request}))
            .unwrap();
        let next = fixture
            .document
            .command(json!({"op":"translation_prepare","request":request}))
            .unwrap();
        let token = &next["plan"]["token"];
        let id = &next["translation"]["rows"][0]["id"];
        let obsolete = fixture
            .document
            .command(
                json!({"op":"translation_cancel_row","token":old["plan"]["token"],"row_id":id}),
            )
            .unwrap();
        assert_eq!(obsolete["obsolete"], true);
        assert!(fixture.document.command(json!({"op":"translation_cancel_row","token":token,"row_id":"unknown-synthetic-row"})).is_err());
        assert!(server.bodies.lock().unwrap().is_empty());
        fixture
            .document
            .command(json!({"op":"translation_start","token":token,"api_key":"synthetic"}))
            .unwrap();
        let complete = wait(&fixture.document, token);
        assert!(
            complete["rows"]
                .as_array()
                .unwrap()
                .iter()
                .all(|row| row["state"] == "ready")
        );
        let before = fs::read(fixture.cache.directory.join(FILE)).unwrap();
        let unchanged = fixture
            .document
            .command(json!({"op":"translation_cancel_row","token":token,"row_id":id}))
            .unwrap();
        assert_eq!(unchanged["rows"][0]["state"], "ready");
        assert_eq!(
            fs::read(fixture.cache.directory.join(FILE)).unwrap(),
            before
        );
        assert_eq!(server.bodies.lock().unwrap().len(), 6);
    }

    #[test]
    fn single_row_cancellation_wins_over_a_finished_but_unpublished_answer() {
        for complete_response in [true, false] {
            let fixture = Fixture::new();
            let server = Server::new(Duration::ZERO, complete_response);
            let preview = fixture
                .document
                .command(json!({"op":"translation_prepare","request":fixture.request(&server.url)}))
                .unwrap();
            let token = &preview["plan"]["token"];
            let id = &preview["translation"]["rows"][0]["id"];
            fixture
                .document
                .command(json!({"op":"translation_start","token":token,"api_key":"synthetic"}))
                .unwrap();
            let job = fixture.document.translations.lock().unwrap().rows[0]
                .job
                .as_ref()
                .unwrap()
                .clone();
            let deadline = Instant::now() + Duration::from_secs(3);
            while !job.is_finished() {
                assert!(Instant::now() < deadline);
                thread::sleep(Duration::from_millis(2));
            }
            assert!(!fixture.cache.directory.join(FILE).exists());
            fixture
                .document
                .command(json!({"op":"translation_cancel_row","token":token,"row_id":id}))
                .unwrap();
            let complete = wait(&fixture.document, token);
            assert_eq!(complete["rows"][0]["state"], "cancelled");
            let entries = fixture
                .document
                .command(json!({"op":"translation_inspect","page":0}))
                .unwrap();
            assert_eq!(complete["rows"][0]["translated_text"], "");
            assert_eq!(
                entries["entries"].as_array().unwrap().len(),
                if complete_response { 5 } else { 0 }
            );
            assert!(
                entries["entries"]
                    .as_array()
                    .unwrap()
                    .iter()
                    .all(|row| row["entry"]["key"] != *id)
            );
        }
    }

    #[test]
    fn cancellation_drains_active_jobs_without_starting_queued_or_caching_partial_answers() {
        let fixture = Fixture::new();
        let server = Server::new(Duration::from_secs(2), true);
        let preview = fixture
            .document
            .command(json!({"op":"translation_prepare","request":fixture.request(&server.url)}))
            .unwrap();
        let token = &preview["plan"]["token"];
        fixture
            .document
            .command(json!({"op":"translation_start","token":token,"api_key":"synthetic"}))
            .unwrap();
        let deadline = Instant::now() + Duration::from_secs(3);
        while server.bodies.lock().unwrap().len() < 3 {
            assert!(Instant::now() < deadline);
            thread::sleep(Duration::from_millis(5));
        }
        fixture.document.request_translation_cancel();
        let state = wait(&fixture.document, token);
        assert!(
            state["rows"]
                .as_array()
                .unwrap()
                .iter()
                .all(|r| r["state"] == "cancelled")
        );
        assert_eq!(server.bodies.lock().unwrap().len(), 3);
        assert!(!fixture.cache.directory.join(FILE).exists());
    }
    #[test]
    fn cache_external_changes_corruption_and_writer_lease_preserve_original_data() {
        let fixture = Fixture::new();
        fixture.document.command(json!({"op":"translation_prepare","request":fixture.request("http://127.0.0.1:9/v1")})).unwrap();
        let mut store = fixture.document.translations.lock().unwrap();
        let mut entry = store.rows[0].entry.clone();
        entry.translated_text = "complete".into();
        let lock = crate::document_cache::lock_translation_cache(&fixture.cache.directory).unwrap();
        assert!(store.store.put(&fixture.cache, entry.clone()).is_err());
        assert!(!fixture.cache.directory.join(FILE).exists());
        fs2::FileExt::unlock(&lock).unwrap();
        store.store.put(&fixture.cache, entry.clone()).unwrap();
        let bytes = fs::read(fixture.cache.directory.join(FILE)).unwrap();
        fs::write(fixture.cache.directory.join(FILE), b"foreign bytes").unwrap();
        assert!(store.store.put(&fixture.cache, entry).is_err());
        assert_eq!(
            fs::read(fixture.cache.directory.join(FILE)).unwrap(),
            b"foreign bytes"
        );
        assert!(!bytes.is_empty());
        drop(store);
        let reopened = DesktopDocument::open_with_cache_root(
            &fixture.cache.document,
            None,
            Some(&fixture.root.join("cache")),
        )
        .unwrap();
        let inspection = reopened
            .command(json!({"op":"translation_inspect","page":0}))
            .unwrap();
        assert!(inspection["cache_warning"].is_string());
        assert!(inspection["entries"].as_array().unwrap().is_empty());
        assert_eq!(
            fs::read(fixture.cache.directory.join(FILE)).unwrap(),
            b"foreign bytes"
        );
    }
    fn adapter_document(name: &str) -> Arc<LyraReaderDocument> {
        let path = std::path::PathBuf::from(env!("CARGO_MANIFEST_DIR"))
            .join("../../tests/fixtures")
            .join(name);
        LyraReaderEngine::new()
            .open_document(path.to_string_lossy().into_owned(), None)
            .unwrap()
    }

    /// The Qt overlay consumed these records before the Linux-only document methods were
    /// removed. The golden is the old adapter's serialized output; the shared master records
    /// plus the local block conversion must keep reproducing it field for field.
    #[test]
    fn shared_translation_records_match_the_pre_unification_qt_adapter() {
        let golden: Value = serde_json::from_str(include_str!(
            "../../../tests/fixtures/desktop-text-adapter-golden.json"
        ))
        .unwrap();
        // Exact adapter geometry is defined by the already frozen Swift text-domain input,
        // not by whichever substitute renders the fixture's unembedded Helvetica on this host.
        // Keep the historical output golden unchanged and still exercise the live document path.
        let oracle: Value = serde_json::from_str(include_str!(
            "../../../tests/fixtures/text-domain-oracle.json"
        ))
        .unwrap();
        let semantic = |records: Value| {
            let mut records = records;
            for record in records.as_array_mut().unwrap() {
                let object = record.as_object_mut().unwrap();
                for key in ["rect", "line_rects", "source_font_pt"] {
                    object.remove(key);
                }
            }
            records
        };
        let mut blocks = 0usize;
        let mut targets = 0usize;
        for case in golden.as_array().unwrap() {
            let fixture = case["fixture"].as_str().unwrap();
            let page = u32::try_from(case["page"].as_u64().unwrap()).unwrap();
            let expected = &case["translation"];
            let document = adapter_document(fixture);
            let _ = document.text_page(page).unwrap();
            let live = TranslationPage::load(&document, page).unwrap().unwrap();
            let name = format!("{}-p{page}", fixture.trim_end_matches(".pdf"));
            let input = oracle["translation"]["pages"]
                .as_array()
                .unwrap()
                .iter()
                .find(|input| input["name"] == name)
                .unwrap_or_else(|| panic!("missing frozen character input for {fixture}"));
            let chars = input["chars"]
                .as_array()
                .unwrap()
                .iter()
                .map(|value| {
                    let row = value.as_array().unwrap();
                    TextChar {
                        unicode: u32::try_from(row[0].as_u64().unwrap()).unwrap(),
                        x_pt: row[1].as_f64().unwrap(),
                        y_pt: row[2].as_f64().unwrap(),
                        width_pt: row[3].as_f64().unwrap(),
                        height_pt: row[4].as_f64().unwrap(),
                    }
                })
                .collect::<Vec<_>>();
            assert_eq!(
                live.chars.iter().map(|c| c.unicode).collect::<Vec<_>>(),
                chars.iter().map(|c| c.unicode).collect::<Vec<_>>(),
                "{fixture}.live character order"
            );
            assert_eq!(
                semantic(serde_json::to_value(live.blocks()).unwrap()),
                semantic(expected["blocks"].clone()),
                "{fixture}.live block text and ranges"
            );
            let adapter = TranslationPage { page, chars };
            let actual_blocks = adapter.blocks();
            assert_eq!(
                serde_json::to_value(&actual_blocks).unwrap(),
                expected["blocks"],
                "{fixture}.blocks"
            );
            blocks += actual_blocks.len();
            assert_eq!(
                serde_json::to_value(adapter.targets(0, adapter.chars.len() as u32 - 1)).unwrap(),
                expected["targets_all"],
                "{fixture}.targets_all"
            );
            for (index, expected_targets) in expected["targets_per_block"]
                .as_array()
                .unwrap()
                .iter()
                .enumerate()
            {
                let block = &actual_blocks[index];
                assert_eq!(
                    serde_json::to_value(adapter.targets(block.start, block.end)).unwrap(),
                    *expected_targets,
                    "{fixture}.targets_per_block[{index}]"
                );
            }
            for target_case in expected["target_cases"].as_array().unwrap() {
                let selection = target_case["selection"].as_array().unwrap();
                let start = u32::try_from(selection[0].as_u64().unwrap()).unwrap();
                let end = u32::try_from(selection[1].as_u64().unwrap()).unwrap();
                let actual = adapter.targets(start, end);
                assert_eq!(
                    serde_json::to_value(&actual).unwrap(),
                    target_case["targets"],
                    "{fixture}.target_cases[{}]",
                    target_case["label"].as_str().unwrap()
                );
                targets += actual.len();
            }
        }
        assert_eq!(blocks, 6, "golden block count");
        assert_eq!(targets, 14, "golden free/block target count");
    }
}

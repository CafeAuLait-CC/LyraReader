//! Cache-only native selection adapters. Recognition and copy normalization live in text.
use crate::{Buffer, bytes, document::DesktopDocument, run, tile_plan::Rect};

pub(super) fn text_with_runs(
    document: &lyra_reader_ffi::api::LyraReaderDocument,
    page: u32,
) -> Result<serde_json::Value, String> {
    let (record, selection) = document
        .text_with_selection(page)
        .map_err(|e| e.to_string())?;
    let mut value = serde_json::to_value(record).map_err(|e| e.to_string())?;
    value["cursor_runs"] = serde_json::Value::Array(
        selection
            .pointer_runs()
            .into_iter()
            .map(|(_, _, r)| serde_json::json!([r.min_x(), r.min_y(), r.max_x(), r.max_y()]))
            .collect(),
    );
    Ok(value)
}

use lyra_reader_core::PageIndex;
use lyra_reader_text::{ExcludedRange, SelectionFragment};

fn annotation_fragment(
    fragment: &lyra_reader_ffi::api::SelectionFragmentRecord,
) -> SelectionFragment {
    SelectionFragment {
        page: PageIndex(fragment.page),
        start: fragment.start,
        end: fragment.end,
        excluded: fragment
            .excluded
            .iter()
            .map(|range| ExcludedRange {
                start: range.start,
                end: range.end,
            })
            .collect(),
    }
}

const MAX_COPY_BYTES: usize = 16 * 1024 * 1024;

#[derive(serde::Deserialize)]
struct DocumentRange {
    anchor_page: u32,
    anchor_index: u32,
    end_page: u32,
    end_index: u32,
    #[serde(default)]
    include_text: bool,
}

/// Extraction-free control query shared by live readers and frozen preview sources.
/// Missing pages remain explicit; the host prepares them on its worker and retries.
pub(super) fn document_query(
    document: &lyra_reader_ffi::api::LyraReaderDocument,
    request: &serde_json::Value,
) -> Result<serde_json::Value, String> {
    let range: DocumentRange = serde_json::from_value(request.clone())
        .map_err(|error| format!("Invalid document selection: {error}"))?;
    let selection = document
        .document_selection(
            range.anchor_page,
            range.anchor_index,
            range.end_page,
            range.end_index,
            range.include_text,
        )
        .map_err(|error| error.to_string())?;
    let mut geometry = Vec::with_capacity(selection.fragments.len());
    for fragment in &selection.fragments {
        let Some(rects) = document
            .text_selection_rects(
                fragment.page,
                fragment.start,
                fragment.end,
                fragment.excluded.clone(),
            )
            .map_err(|error| error.to_string())?
        else {
            // Another reader may evict a prepared page between the two cache queries.
            // Never publish geometry or text for only part of the selected span.
            return Ok(serde_json::json!({"selection":{
                "anchor_page":range.anchor_page,"anchor_index":range.anchor_index,
                "end_page":range.end_page,"end_index":range.end_index,
                "fragments":[],"text":"","text_complete":false,
                "missing_pages":[fragment.page],"margin_evidence":selection.margin_evidence
            },"geometry":[]}));
        };
        let runs = annotation_fragment(fragment).text_runs();
        geometry.push(serde_json::json!({"page":fragment.page,"rects":rects,"runs":runs}));
    }
    Ok(serde_json::json!({"selection":selection,"geometry":geometry}))
}

/// Freeze each shared text run as a normal annotation record. The native cache owns
/// persistence and groups these entries in one change; no selection rules live in Qt.
pub(super) fn markup_entries(
    document: &lyra_reader_ffi::api::LyraReaderDocument,
    request: &serde_json::Value,
) -> Result<Vec<serde_json::Value>, String> {
    let range: DocumentRange = serde_json::from_value(request.clone())
        .map_err(|error| format!("Invalid document selection: {error}"))?;
    let selection = document
        .document_selection(
            range.anchor_page,
            range.anchor_index,
            range.end_page,
            range.end_index,
            false,
        )
        .map_err(|error| error.to_string())?;
    if !selection.missing_pages.is_empty() {
        return Err(
            "The selected pages are still loading. Try marking the selection again.".into(),
        );
    }
    if let Some(value) = request.get("fragments") {
        if value
            .as_array()
            .is_none_or(|rows| rows.len() > lyra_reader_text::MAX_SELECTION_PAGES as usize)
        {
            return Err("The displayed selection exceeds its supported page count".into());
        }
        let displayed: Vec<lyra_reader_ffi::api::SelectionFragmentRecord> =
            serde_json::from_value(value.clone()).map_err(|error| error.to_string())?;
        if displayed != selection.fragments {
            return Err("The selection changed. Review the passage and try again.".into());
        }
    }
    let kind = request["kind"]
        .as_str()
        .filter(|kind| ["highlight", "underline", "strikeout"].contains(kind))
        .ok_or("Invalid selection annotation kind")?;
    let color = request["color"]
        .as_str()
        .ok_or("Missing selection annotation color")?;
    let mut entries = Vec::new();
    for fragment in selection.fragments {
        let fragment = annotation_fragment(&fragment);
        for (start, end) in fragment.text_runs() {
            let quads = document
                .text_selection_rects(fragment.page.0, start, end, Vec::new())
                .map_err(|error| error.to_string())?
                .ok_or("The selected page text is no longer prepared")?;
            if quads.is_empty() {
                continue;
            }
            entries.push(
                serde_json::json!({"kind":kind,"page":fragment.page.0,"start":start,"end":end,
                "color":color,"note":"","quads":quads.into_iter().map(|r|serde_json::json!({
                    "x":r.x_pt,"y":r.y_pt,"width":r.width_pt,"height":r.height_pt
                })).collect::<Vec<_>>() }),
            );
        }
    }
    if entries.is_empty() {
        return Err("The selection contains no selectable text.".into());
    }
    Ok(entries)
}

pub(super) fn hit_query(
    document: &lyra_reader_ffi::api::LyraReaderDocument,
    request: &serde_json::Value,
) -> Result<serde_json::Value, String> {
    #[derive(serde::Deserialize)]
    struct Hit {
        page: u32,
        x: f64,
        y: f64,
        extending: bool,
        #[serde(default)]
        word: bool,
    }
    let hit: Hit = serde_json::from_value(request.clone())
        .map_err(|error| format!("Invalid selection point: {error}"))?;
    if !hit.x.is_finite() || !hit.y.is_finite() {
        return Err("The selection point is not finite".into());
    }
    if hit.word {
        let prepared = document
            .prepared_selection_text_page(hit.page)
            .map_err(|e| e.to_string())?;
        let range = prepared
            .as_ref()
            .and_then(|p| p.word_at(lyra_reader_core::Point::new(hit.x, hit.y)));
        return Ok(serde_json::json!({"ready":prepared.is_some(),"range":range}));
    }
    let ready = document
        .prepared_selection_text_page(hit.page)
        .map_err(|error| error.to_string())?
        .is_some();
    let mut index = document
        .text_character_index(hit.page, hit.x, hit.y, hit.extending)
        .map_err(|error| error.to_string())?;
    if index.is_none() && hit.extending {
        index = document
            .text_character_index_clamped(hit.page, hit.x, hit.y)
            .map_err(|error| error.to_string())?;
    }
    Ok(serde_json::json!({"ready":ready,"index":index}))
}

#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CacheStatus {
    Error = 0,
    NotPrepared = 1,
    Ready = 2,
}

fn output_slot<T>(output: *mut T) -> Result<(), String> {
    if output.is_null() || !(output as usize).is_multiple_of(std::mem::align_of::<T>()) {
        return Err("Selection output is null or misaligned".into());
    }
    Ok(())
}

/// Maximum UTF-8 bytes accepted by the explicit clipboard normalization adapter.
#[unsafe(no_mangle)]
pub extern "C" fn lyra_reader_desktop_selection_copy_limit() -> usize {
    MAX_COPY_BYTES
}

/// # Safety
/// Document is live and aligned throughout the call. Output/error are distinct aligned,
/// writable empty Buffers; free owned buffers once. Null/misaligned output is rejected
/// before access; a miss leaves output untouched. Native drag endpoints may be reversed.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn lyra_reader_desktop_selection_text(
    document: *const DesktopDocument,
    page: u32,
    start: u32,
    end: u32,
    output: *mut Buffer,
    error: *mut Buffer,
) -> CacheStatus {
    // SAFETY: caller owns the documented live handle and distinct slots. The output
    // guard precedes any write; the shared cache lookup never loads a PDFium page.
    unsafe {
        run(error, || {
            output_slot(output)?;
            let current = document
                .as_ref()
                .ok_or("Selection document is null")?
                .active()?;
            if page >= current.page_count() {
                return Err("The selection page is unavailable".into());
            }
            let text = current
                .text_range_string(page, start.min(end), start.max(end))
                .map_err(|e| e.to_string())?;
            match text {
                Some(text) => {
                    output.write(Buffer::owned(text.into_bytes()));
                    Ok(CacheStatus::Ready)
                }
                None => Ok(CacheStatus::NotPrepared),
            }
        })
    }
    .unwrap_or(CacheStatus::Error) // An explicit failed-call status, never an empty success.
}

#[repr(C)]
pub struct SelectionRects {
    pub rects: *mut Rect,
    pub len: usize,
}

/// # Safety
/// The document stays live and aligned. Output and error are distinct aligned writable
/// empty slots. Only Ready writes output. Free its owned rectangle array once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn lyra_reader_desktop_selection_rects(
    document: *const DesktopDocument,
    page: u32,
    start: u32,
    end: u32,
    output: *mut SelectionRects,
    error: *mut Buffer,
) -> CacheStatus {
    // SAFETY: the caller owns the live handle and both slots. Validate the layout
    // slot before writing and transfer one boxed allocation to the matching free.
    unsafe {
        run(error, || {
            output_slot(output)?;
            let current = document
                .as_ref()
                .ok_or("Selection document is null")?
                .active()?;
            let Some(prepared) = current
                .prepared_selection_text_page(page)
                .map_err(|error| error.to_string())?
            else {
                return Ok(CacheStatus::NotPrepared);
            };
            // Native drag endpoints may be reversed; normalize at the adapter boundary
            // because the shared layout treats a reversed range as empty.
            let (start, end) = (start.min(end), start.max(end));
            let rects: Box<[Rect]> = prepared
                .layout()
                .selection_rects(start, end)
                .into_iter()
                .map(|r| Rect {
                    x: r.min_x(),
                    y: r.min_y(),
                    width: r.size.width,
                    height: r.size.height,
                })
                .collect();
            let len = rects.len();
            let rects = if len == 0 {
                std::ptr::null_mut()
            } else {
                Box::into_raw(rects).cast()
            };
            output.write(SelectionRects { rects, len });
            Ok(CacheStatus::Ready)
        })
    }
    .unwrap_or(CacheStatus::Error)
}

/// # Safety
/// Batch must be the unchanged output of one successful selection_rects call, freed once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn lyra_reader_desktop_selection_rects_free(batch: SelectionRects) {
    if !batch.rects.is_null() {
        // SAFETY: a nonempty batch originated from Box<[Rect]> with this exact length.
        unsafe {
            drop(Box::from_raw(std::ptr::slice_from_raw_parts_mut(
                batch.rects,
                batch.len,
            )));
        }
    }
}

/// # Safety
/// Text addresses text_len readable UTF-8 bytes for this call; empty input permits null.
/// Output/error are distinct aligned writable empty Buffers, freed once by the caller.
/// Over-limit input is rejected before text is accessed; null/misaligned output is rejected.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn lyra_reader_desktop_selection_copy_text(
    text: *const u8,
    text_len: usize,
    output: *mut Buffer,
    error: *mut Buffer,
) -> bool {
    // SAFETY: caller-owned slots and borrowed text. The byte bound precedes both
    // slice construction and allocation; normalization cannot grow the input.
    unsafe {
        run(error, || {
            output_slot(output)?;
            if text_len > MAX_COPY_BYTES {
                return Err("The copied selection exceeds the native clipboard size limit".into());
            }
            let text = std::str::from_utf8(bytes(text, text_len)?)
                .map_err(|e| format!("Invalid copied selection UTF-8: {e}"))?;
            let copied = lyra_reader_ffi::api::selection_copy_text(text.to_owned());
            output.write(Buffer::owned(copied.into_bytes()));
            Ok(())
        })
    }
    .is_some()
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::{fs, path::Path, ptr};

    fn empty() -> Buffer {
        Buffer {
            data: ptr::null_mut(),
            len: 0,
        }
    }
    unsafe fn take(buffer: Buffer) -> String {
        // SAFETY: test buffers came from this ABI and are consumed/freed once here.
        unsafe {
            let value =
                String::from_utf8(bytes(buffer.data, buffer.len).unwrap().to_vec()).unwrap();
            crate::lyra_reader_desktop_buffer_free(buffer);
            value
        }
    }

    #[test]
    fn document_query_preserves_shared_fragments_missing_pages_and_frozen_sources() {
        let directory = std::env::temp_dir().join(format!(
            "lyra-multipage-selection-{}",
            crate::marks::uuid().unwrap()
        ));
        fs::create_dir(&directory).unwrap();
        let source = directory.join("selection.pdf");
        fs::copy(
            Path::new(env!("CARGO_MANIFEST_DIR")).join("../../tests/fixtures/multipage.pdf"),
            &source,
        )
        .unwrap();
        let original = fs::read(&source).unwrap();
        let doc =
            DesktopDocument::open_with_cache_root(&source, None, Some(&directory.join("cache")))
                .unwrap();
        let frozen = crate::render_source::RenderSource::new(&doc, false).unwrap();
        let engine = doc.active().unwrap();
        let forward = serde_json::json!({"op":"document_selection","anchor_page":0,"anchor_index":0,"end_page":2,"end_index":10u32,"include_text":true});
        let missing = doc.command(forward.clone()).unwrap();
        assert_eq!(
            missing["selection"]["missing_pages"],
            serde_json::json!([0, 1, 2])
        );
        assert_eq!(missing["selection"]["text_complete"], false);
        assert_eq!(missing["selection"]["fragments"], serde_json::json!([]));
        assert_eq!(missing["geometry"], serde_json::json!([]));
        assert_eq!(engine.text_page_cache_stats().loads, 0);
        doc.command(serde_json::json!({"op":"text","page":0}))
            .unwrap();
        assert_eq!(
            frozen.query(forward.clone()).unwrap()["selection"]["missing_pages"],
            serde_json::json!([1, 2])
        );
        for page in [1, 2] {
            doc.command(serde_json::json!({"op":"text","page":page}))
                .unwrap();
        }
        let complete = doc.command(forward.clone()).unwrap();
        let expected = engine.document_selection(0, 0, 2, 10u32, true).unwrap();
        assert_eq!(
            complete["selection"],
            serde_json::to_value(&expected).unwrap()
        );
        assert!(expected.text_complete && !expected.text.is_empty());
        assert_eq!(complete["geometry"].as_array().unwrap().len(), 3);
        for (fragment, geometry) in expected
            .fragments
            .iter()
            .zip(complete["geometry"].as_array().unwrap())
        {
            let rects = engine
                .text_selection_rects(
                    fragment.page,
                    fragment.start,
                    fragment.end,
                    fragment.excluded.clone(),
                )
                .unwrap()
                .unwrap();
            assert_eq!(
                geometry["runs"],
                serde_json::json!(annotation_fragment(fragment).text_runs())
            );
            assert_eq!(geometry["rects"], serde_json::to_value(rects).unwrap());
        }
        assert_eq!(frozen.query(forward.clone()).unwrap(), complete);
        let mut reverse = forward.clone();
        reverse["anchor_page"] = serde_json::json!(2);
        reverse["anchor_index"] = serde_json::json!(10u32);
        reverse["end_page"] = serde_json::json!(0);
        reverse["end_index"] = serde_json::json!(0);
        let backward = doc.command(reverse).unwrap();
        assert_eq!(
            backward["selection"]["fragments"],
            complete["selection"]["fragments"]
        );
        assert_eq!(backward["selection"]["text"], complete["selection"]["text"]);
        assert_eq!(backward["geometry"], complete["geometry"]);
        for (key, value) in [
            ("end_page", serde_json::json!(3)),
            ("anchor_index", serde_json::json!(-1)),
            ("end_index", serde_json::json!(u64::MAX)),
            ("include_text", serde_json::json!("yes")),
        ] {
            let mut invalid = forward.clone();
            invalid[key] = value;
            assert!(doc.command(invalid.clone()).is_err());
            assert!(frozen.query(invalid).is_err());
        }
        assert_eq!(engine.text_page_cache_stats().loads, 3);
        let mut mark = forward.clone();
        mark["op"] = serde_json::json!("mark_selection");
        mark["kind"] = serde_json::json!("highlight");
        mark["color"] = serde_json::json!("#E8BC5552");
        mark["expected_revision"] = serde_json::json!(engine.path());
        let created = doc.command(mark.clone()).unwrap();
        let entries = created["annotations"].as_array().unwrap();
        assert!(entries.len() >= 3);
        assert!(
            entries
                .iter()
                .all(|entry| !entry["quads"].as_array().unwrap().is_empty())
        );
        let count = entries.len();
        assert_eq!(
            doc.command(serde_json::json!({"op":"marks_undo"})).unwrap()["annotations"],
            serde_json::json!([])
        );
        assert_eq!(
            doc.command(serde_json::json!({"op":"marks_redo"})).unwrap()["annotations"]
                .as_array()
                .unwrap()
                .len(),
            count
        );
        mark["expected_revision"] = serde_json::json!("stale-revision");
        assert!(doc.command(mark).is_err());
        assert_eq!(
            doc.command(serde_json::json!({"op":"marks"})).unwrap()["annotations"]
                .as_array()
                .unwrap()
                .len(),
            count
        );
        let fragments = complete["selection"]["fragments"].clone();
        let first = &fragments[0];
        let input = serde_json::json!({"action":"SummarizeSelection","document_knowledge":false,"current_page":0,
            "selection":{"page":first["page"],"start":first["start"],"end":first["end"]},
            "selection_fragments":fragments,"question":null,"language":null,"history":[],"region":null,
            "base_url":"http://127.0.0.1:9/v1","model":"synthetic-selection","temperature":null,"max_tokens":null,
            "reasoning_mode":"default","reasoning_encoding":"none","document_knowledge_text":null,"document_knowledge_pages":[]});
        let request: lyra_reader_ffi::api::AiPlanRequestRecord =
            serde_json::from_value(input.clone()).unwrap();
        let native=doc.command(serde_json::json!({"op":"ai_preview","request":input,"reading":{"kind":"summary","detail":"Standard"}})).unwrap();
        let normalized: lyra_reader_ffi::api::AiPlanRecord =
            serde_json::from_value(native.clone()).unwrap();
        let expected_plan = engine
            .prepare_ai_reading_task(
                request.clone(),
                lyra_reader_ffi::api::AiReadingOptionsRecord {
                    kind: "summary".into(),
                    window: None,
                    detail: "Standard".into(),
                },
            )
            .unwrap();
        let expected_plan = lyra_reader_ffi::api::render_ai_plan(
            expected_plan,
            lyra_reader_ffi::api::AiWireTransport::ChatCompletions,
        )
        .unwrap();
        assert_eq!(
            serde_json::to_string(&normalized).unwrap(),
            serde_json::to_string(&expected_plan).unwrap()
        );
        assert_eq!(normalized.source_pages, vec![1, 2, 3]);
        assert_eq!(native["reading_scope"]["selection_fragments"], fragments);
        let scope = lyra_reader_ffi::ai_workspace::ai_reading_scope_key_fragments(
            request.selection_fragments.clone(),
        );
        let summary = crate::analysis_cache::SummaryCapture::new(
            &normalized,
            engine.document_identity().sha256,
            String::new(),
            "Standard".into(),
            None,
        )
        .unwrap()
        .with_selection_fragments(request.selection_fragments)
        .ready(
            "synthetic-selection".into(),
            "A synthetic local result.".into(),
        )
        .unwrap();
        assert_eq!(summary.source_id, scope);
        let id = doc.archive_summary_task(&engine, summary).unwrap();
        let history = doc
            .command(
                serde_json::json!({"op":"ai_reading_tasks","kind":"summary","source_id":scope}),
            )
            .unwrap();
        assert_eq!(history.as_array().unwrap().len(), 1);
        assert_eq!(history[0]["id"], id);
        assert!(
            doc.read_workspace(&engine, false, |workspace| workspace.task_selection(&id))
                .is_err()
        );
        let saved = directory.join("saved-selection.pdf");
        doc.command(serde_json::json!({"op":"save_document_copy","destination":saved}))
            .unwrap();
        let reopened = DesktopDocument::open_with_cache_root(
            &saved,
            None,
            Some(&directory.join("saved-cache")),
        )
        .unwrap();
        assert_eq!(
            reopened.active().unwrap().annotations().unwrap().len(),
            count
        );
        assert_eq!(reopened.active().unwrap().page_count(), 3);
        drop(reopened);
        assert_eq!(fs::read(&source).unwrap(), original);
        drop(frozen);
        drop(engine);
        drop(doc);
        fs::remove_dir_all(directory).unwrap();
    }

    #[test]
    fn native_range_reads_distinguish_misses_errors_and_empty_prepared_ranges() {
        let directory = std::env::temp_dir().join(format!(
            "lyra-selection-{}-{}",
            std::process::id(),
            crate::marks::uuid().unwrap()
        ));
        fs::create_dir(&directory).unwrap();
        let source = directory.join("selection.pdf");
        fs::copy(
            Path::new(env!("CARGO_MANIFEST_DIR"))
                .join("../../tests/fixtures/two-column-line-numbers.pdf"),
            &source,
        )
        .unwrap();
        let original = fs::read(&source).unwrap();
        let doc =
            DesktopDocument::open_with_cache_root(&source, None, Some(&directory.join("cache")))
                .unwrap();
        let current = doc.active().unwrap();
        let mut out = empty();
        let mut error = empty();
        let mut geometry = SelectionRects {
            rects: ptr::null_mut(),
            len: 0,
        };
        // SAFETY: the document and distinct empty slots stay live throughout. The final
        // deliberately null output follows the documented rejection path before access.
        unsafe {
            assert_eq!(
                lyra_reader_desktop_selection_text(&doc, 0, 0, u32::MAX, &mut out, &mut error),
                CacheStatus::NotPrepared
            );
            assert!(out.data.is_null() && out.len == 0 && error.data.is_null());
            assert_eq!(
                lyra_reader_desktop_selection_rects(
                    &doc,
                    0,
                    0,
                    u32::MAX,
                    &mut geometry,
                    &mut error
                ),
                CacheStatus::NotPrepared
            );
            assert!(geometry.rects.is_null() && geometry.len == 0 && error.data.is_null());
            assert_eq!(current.text_page_cache_stats().loads, 0);
            let page = current.text_page(0).unwrap();
            assert_eq!(page.selection_excluded_indices.len(), 60);
            assert!(page.text.contains("001") && page.text.contains("020"));
            assert_eq!(
                lyra_reader_desktop_selection_rects(
                    &doc,
                    0,
                    u32::MAX,
                    0,
                    &mut geometry,
                    &mut error
                ),
                CacheStatus::Ready
            );
            // The result is live until the matching ABI free below.
            assert!(geometry.len > 0);
            let runs = std::slice::from_raw_parts(geometry.rects, geometry.len);
            assert!(
                runs.iter()
                    .all(|rect| rect.x >= 60.0 && rect.x + rect.width < 550.0)
            );
            assert!(runs.iter().any(|rect| rect.width > 100.0));
            lyra_reader_desktop_selection_rects_free(geometry);
            for (start, end) in [(0, u32::MAX), (u32::MAX, 0)] {
                assert_eq!(
                    lyra_reader_desktop_selection_text(&doc, 0, start, end, &mut out, &mut error),
                    CacheStatus::Ready
                );
                let text = take(out);
                out = empty();
                assert!(!text.contains("001") && !text.contains("020"));
                assert!(text.contains("42") && text.contains("[12]"));
                assert_eq!(
                    text,
                    current.text_range_string(0, 0, u32::MAX).unwrap().unwrap()
                );
            }
            assert_eq!(
                lyra_reader_desktop_selection_text(
                    &doc,
                    0,
                    u32::MAX,
                    u32::MAX,
                    &mut out,
                    &mut error
                ),
                CacheStatus::Ready
            );
            assert_eq!(take(out), "");
            out = empty();
            assert_eq!(
                lyra_reader_desktop_selection_text(&doc, 999, 0, 1, &mut out, &mut error),
                CacheStatus::Error
            );
            assert!(out.data.is_null() && out.len == 0);
            assert!(take(error).contains("unavailable"));
            error = empty();
            assert_eq!(
                lyra_reader_desktop_selection_text(&doc, 0, 0, 1, ptr::null_mut(), &mut error),
                CacheStatus::Error
            );
            assert!(take(error).contains("output"));
        }
        assert_eq!(current.text_page_cache_stats().loads, 1);
        assert_eq!(fs::read(&source).unwrap(), original);
        drop(current);
        drop(doc);
        fs::remove_dir_all(directory).unwrap();
    }

    #[test]
    fn native_clipboard_normalization_is_explicit_bounded_and_does_not_mutate_raw_text() {
        let raw = "con\u{2}\r\n   ditioning ordi\u{ad}\n nary\n\nfine-grained Time-Aware αβ\0";
        let before = raw.to_owned();
        let mut out = empty();
        let mut error = empty();
        // SAFETY: each input slice and the distinct output/error slots remain valid;
        // the deliberately oversized pointer is rejected by length before it is borrowed.
        unsafe {
            assert!(lyra_reader_desktop_selection_copy_text(
                raw.as_ptr(),
                raw.len(),
                &mut out,
                &mut error
            ));
            assert_eq!(
                take(out),
                "conditioning ordinary\n\nfine-grained Time-Aware αβ\0"
            );
            out = empty();
            assert_eq!(raw, before);
            assert!(!lyra_reader_desktop_selection_copy_text(
                [0xff].as_ptr(),
                1,
                &mut out,
                &mut error
            ));
            assert!(out.data.is_null() && out.len == 0);
            assert!(take(error).contains("UTF-8"));
            error = empty();
            assert!(!lyra_reader_desktop_selection_copy_text(
                ptr::without_provenance(1),
                MAX_COPY_BYTES + 1,
                &mut out,
                &mut error
            ));
            assert!(out.data.is_null() && out.len == 0);
            assert!(take(error).contains("size limit"));
            error = empty();
            assert!(lyra_reader_desktop_selection_copy_text(
                ptr::null(),
                0,
                &mut out,
                &mut error
            ));
            assert_eq!(take(out), "");
            assert!(error.data.is_null());
        }
    }
}

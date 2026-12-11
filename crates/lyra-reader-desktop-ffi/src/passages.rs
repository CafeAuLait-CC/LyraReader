//! Bounded, read-only annotation context on an immutable render revision.
use lyra_reader_ffi::api::{
    AiSourceRectRecord, AnnotationSpanRequestRecord, AnnotationTextMapRecord, LyraReaderDocument,
    TextRange, TextRectRecord,
};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::collections::HashSet;
use unicode_segmentation::UnicodeSegmentation;
const MAX_ENTRIES: usize = 512;
const MAX_REGIONS: usize = 8192;
const MAX_OUTPUT: usize = 1 << 20;
/// The retired Linux-only map object refused an over-large page before building it.
const MAX_CONTEXT_GLYPHS: usize = 65_536;
const MAX_REGION_QUADS: usize = 512;
const MAX_REGION_WORK: usize = 4 << 20;
const MAX_SENTENCES: usize = 8192;
const MAX_CLUSTER_RANGES: usize = 4096;
#[derive(Deserialize)]
struct Entry {
    id: String,
    start: Option<u32>,
    end: Option<u32>,
    #[serde(default)]
    regions: Vec<AiSourceRectRecord>,
}
#[derive(Serialize)]
struct ResolvedEntry {
    id: String,
    page: u32,
    quote: String,
    context: String,
    start: u32,
    end: u32,
    span: AnnotationContextSpanRecord,
}

/// Half-open UTF-16 offsets in readable passage text. This local record keeps the Qt JSON
/// contract (`span`/`indices`) while the geometry itself comes from master's typed functions.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
struct AnnotationContextSpanRecord {
    start: u32,
    end: u32,
}

#[derive(Clone, Debug, Serialize, Deserialize)]
struct AnnotationContextClusterRecord {
    span: AnnotationContextSpanRecord,
    indices: Vec<u32>,
}

fn invalid(message: &str) -> String {
    message.to_string()
}

/// The native sentence ranges the shared context expander needs: sentences per paragraph,
/// with the collapsed `\n\n` paragraph separators excluded. This is the Qt shell's tokenizer,
/// not page geometry, so it stays in the Linux desktop adapter. UAX #29 supplies
/// candidates; the shared citation-title continuation rule joins abbreviations
/// and initials without crossing hard line/paragraph separators.
fn sentence_spans(text: &str) -> Vec<TextRange> {
    let mut spans: Vec<TextRange> = Vec::new();
    let mut base = 0u32;
    for paragraph in text.split("\n\n") {
        let mut units = 0u32;
        let mut continues = false;
        for (_, sentence) in paragraph.split_sentence_bound_indices() {
            let count = sentence.encode_utf16().count() as u32;
            if !sentence.trim().is_empty() {
                if continues && let Some(previous) = spans.last_mut() {
                    previous.end = base + units + count;
                } else {
                    spans.push(TextRange {
                        start: base + units,
                        end: base + units + count,
                    });
                }
            }
            continues = sentence_continues(sentence);
            units += count;
        }
        base += units + 2;
    }
    if spans.is_empty() && !text.is_empty() {
        spans.push(TextRange {
            start: 0,
            end: text.encode_utf16().count() as u32,
        });
    }
    spans
}

fn sentence_continues(sentence: &str) -> bool {
    use lyra_reader_text::{is_swift_whitespace, is_swift_whitespace_or_newline};
    let content = sentence.trim_end_matches(|ch: char| is_swift_whitespace_or_newline(ch as u32));
    // A hard separator is authoritative even after an abbreviation. Trimming
    // only classifies the last token; the original ranges retain every unit.
    if sentence[content.len()..]
        .chars()
        .any(|ch| !is_swift_whitespace(ch as u32))
    {
        return false;
    }
    let Some(prefix) = content.strip_suffix('.') else {
        return false;
    };
    let token = prefix
        .rsplit(|ch: char| is_swift_whitespace_or_newline(ch as u32))
        .next()
        .unwrap_or("");
    lyra_reader_text::is_sentence_continuation_token(token)
}

/// The shared span helper clamps; the Linux desktop bridge historically refused a range that
/// splits a surrogate pair or exceeds the text. Keep that typed refusal at this boundary.
fn validate_span(text: &str, range: TextRange) -> Result<(), String> {
    let message = "The annotation context range splits a Unicode scalar or exceeds the text.";
    let mut position = 0u32;
    for character in text.chars() {
        let next = position + character.len_utf16() as u32;
        if (range.start > position && range.start < next)
            || (range.end > position && range.end < next)
        {
            return Err(invalid(message));
        }
        position = next;
    }
    if range.start > position || range.end > position || range.start > range.end {
        return Err(invalid(message));
    }
    Ok(())
}

fn text_in_span(text: &str, span: AnnotationContextSpanRecord) -> Result<String, String> {
    let range = TextRange {
        start: span.start,
        end: span.end,
    };
    validate_span(text, range)?;
    Ok(lyra_reader_text::annotation_text_slice(
        text,
        lyra_reader_text::Utf16Range::new(range.start, range.end),
    ))
}

fn context_span(
    text: &str,
    sentences: &[TextRange],
    mark: AnnotationContextSpanRecord,
) -> Result<AnnotationContextSpanRecord, String> {
    if sentences.len() > MAX_SENTENCES {
        return Err(invalid("The annotation has too many sentence boundaries."));
    }
    let mut previous = 0;
    for sentence in sentences {
        if sentence.start < previous || sentence.start >= sentence.end {
            return Err(invalid(
                "The annotation sentence boundaries are not ordered.",
            ));
        }
        previous = sentence.end;
    }
    let range = TextRange {
        start: mark.start,
        end: mark.end,
    };
    validate_span(text, range)?;
    let expanded = lyra_reader_ffi::api::annotation_sentence_containing(
        sentences.to_vec(),
        range.start,
        range.end,
    );
    Ok(AnnotationContextSpanRecord {
        start: expanded.start,
        end: expanded.end,
    })
}

fn context_clusters(
    text: &str,
    rows: &[ResolvedEntry],
) -> Result<Vec<AnnotationContextClusterRecord>, String> {
    if rows.len() > MAX_CLUSTER_RANGES || rows.iter().any(|row| row.span.start >= row.span.end) {
        return Err(invalid(
            "The annotation context ranges are invalid or too numerous.",
        ));
    }
    let spans = rows
        .iter()
        .map(|row| lyra_reader_ffi::api::AnnotationSpanRecord {
            id: row.id.clone(),
            range: Some(TextRange {
                start: row.span.start,
                end: row.span.end,
            }),
        })
        .collect();
    Ok(
        lyra_reader_ffi::api::annotation_clusters(text.to_owned(), spans, Vec::new())
            .into_iter()
            .map(|cluster| AnnotationContextClusterRecord {
                span: AnnotationContextSpanRecord {
                    start: cluster.start,
                    end: cluster.end,
                },
                indices: cluster.mark_indices,
            })
            .collect(),
    )
}

fn context_row(
    entry: &Entry,
    page: u32,
    span: AnnotationContextSpanRecord,
    text: &str,
    sentences: &[TextRange],
) -> Result<Option<(ResolvedEntry, usize)>, String> {
    let context = context_span(text, sentences, span)?;
    let quote = text_in_span(text, span)?;
    let context_text = text_in_span(text, context)?;
    let bytes = quote
        .len()
        .checked_add(context_text.len())
        .ok_or("The annotation context size overflowed.")?;
    Ok(Some((
        ResolvedEntry {
            id: entry.id.clone(),
            page,
            quote,
            context: context_text,
            start: span
                .start
                .checked_sub(context.start)
                .ok_or("The annotation context starts after its mark.")?,
            end: span
                .end
                .checked_sub(context.start)
                .ok_or("The annotation context ends before its mark.")?,
            span: context,
        },
        bytes,
    )))
}

/// One entry's shared span request, or the reason the old bridge refused it.
///
/// Quads take precedence over the inclusive character range, exactly like
/// `annotation_span_overlapping` / `annotation_span_indices` did inside the retired map object.
fn span_request(
    entry: &Entry,
    source_count: u32,
) -> Result<Option<AnnotationSpanRequestRecord>, String> {
    if !entry.regions.is_empty() {
        if entry.regions.len() > MAX_REGION_QUADS {
            return Err(invalid(
                "Annotation regions exceed the context work budget.",
            ));
        }
        let quads = entry
            .regions
            .iter()
            .map(|region| TextRectRecord {
                x_pt: region.x_pt,
                y_pt: region.y_pt,
                width_pt: region.width_pt,
                height_pt: region.height_pt,
            })
            .collect();
        return Ok(Some(AnnotationSpanRequestRecord {
            id: entry.id.clone(),
            quads,
            start: 0,
            end: 0,
        }));
    }
    let Some((start, end)) = entry.start.zip(entry.end) else {
        return Ok(None);
    };
    let end_exclusive = end
        .checked_add(1)
        .ok_or("The annotation source end is invalid.")?;
    if start > end_exclusive || end_exclusive > source_count {
        return Err(invalid("The annotation source range is invalid."));
    }
    if start == end_exclusive {
        return Ok(None);
    }
    Ok(Some(AnnotationSpanRequestRecord {
        id: entry.id.clone(),
        quads: Vec::new(),
        start,
        end,
    }))
}

/// Resolve one page transfer into the shared map text and every entry's span.
fn resolve_page(
    engine: &LyraReaderDocument,
    page: u32,
    entries: &[Entry],
    total_regions: usize,
) -> Result<(AnnotationTextMapRecord, Vec<SpanResolution>), String> {
    let page_value = engine.text_page(page).map_err(|error| error.to_string())?;
    if page_value.chars.len() > MAX_CONTEXT_GLYPHS {
        return Err(invalid(
            "This page has too much text for annotation context.",
        ));
    }
    let source_count = u32::try_from(page_value.chars.len())
        .map_err(|_| invalid("This page has too many characters."))?;
    if (source_count as usize)
        .checked_mul(total_regions)
        .is_none_or(|work| work > 16 << 20)
    {
        return Err(invalid(
            "Annotation context exceeds the page geometry work budget.",
        ));
    }
    let mut requests = Vec::new();
    let mut resolutions = Vec::with_capacity(entries.len());
    for entry in entries {
        match span_request(entry, source_count) {
            Ok(Some(request)) => {
                resolutions.push(SpanResolution::Pending(requests.len()));
                requests.push(request);
            }
            Ok(None) => resolutions.push(SpanResolution::Ready(None)),
            Err(message) => resolutions.push(SpanResolution::Failed(message)),
        }
    }
    let resolved = lyra_reader_ffi::api::annotation_page(page_value.chars, requests);
    for (index, resolution) in resolutions.iter_mut().enumerate() {
        let SpanResolution::Pending(request_index) = *resolution else {
            continue;
        };
        // The old map object's per-entry work budget used the number of characters that
        // produced map text (not all page characters); applying it here preserves that answer
        // without blocking the shared page call.
        if !entries[index].regions.is_empty() {
            // The old map object checked the region work budget before validating each quad;
            // keep that order so a pathological request gets the same typed warning.
            if resolved
                .text_map
                .offsets
                .len()
                .checked_mul(entries[index].regions.len())
                .is_none_or(|work| work > MAX_REGION_WORK)
            {
                *resolution = SpanResolution::Failed(invalid(
                    "Annotation regions exceed the context work budget.",
                ));
                continue;
            }
            if entries[index].regions.iter().any(|region| {
                ![region.x_pt, region.y_pt, region.width_pt, region.height_pt]
                    .iter()
                    .all(|value| value.is_finite())
                    || region.width_pt <= 0.0
                    || region.height_pt <= 0.0
            }) {
                *resolution = SpanResolution::Failed(invalid(
                    "Annotation context contains an invalid region.",
                ));
                continue;
            }
        }
        *resolution = SpanResolution::Ready(resolved.spans[request_index].range.map(|range| {
            AnnotationContextSpanRecord {
                start: range.start,
                end: range.end,
            }
        }));
    }
    Ok((resolved.text_map, resolutions))
}

#[derive(Debug)]
enum SpanResolution {
    Pending(usize),
    Ready(Option<AnnotationContextSpanRecord>),
    Failed(String),
}

pub(super) fn query(
    engine: &LyraReaderDocument,
    page: u32,
    values: &Value,
) -> Result<Value, String> {
    let items = values
        .as_array()
        .ok_or("Missing annotation context entries.")?;
    let total_regions = items.iter().try_fold(0usize, |n, item| {
        n.checked_add(item["regions"].as_array()?.len())
    });
    if items.len() > MAX_ENTRIES
        || items.iter().any(|v| {
            v["id"]
                .as_str()
                .is_none_or(|id| id.is_empty() || id.len() > 256)
        })
        || total_regions.is_none_or(|n| n > MAX_REGIONS)
    {
        return Err("The annotation context entries exceed their safe limits.".into());
    }
    let total_regions = total_regions.ok_or("Missing annotation context regions.")?;
    let entries: Vec<Entry> = serde_json::from_value(values.clone()).map_err(|e| e.to_string())?;
    let mut ids = HashSet::new();
    if entries.iter().any(|e| !ids.insert(e.id.as_str())) {
        return Err("Duplicate annotation context identities are not valid.".into());
    }
    if entries.is_empty() {
        return Ok(json!({"entries":[],"groups":[],"warnings":[]}));
    }
    let (map, resolutions) = resolve_page(engine, page, &entries, total_regions)?;
    let sentences = sentence_spans(&map.text);
    let mut rows = Vec::new();
    let mut warnings = Vec::new();
    let mut used = 0usize;
    for (entry, resolution) in entries.into_iter().zip(resolutions) {
        let span = match resolution {
            SpanResolution::Failed(message) => {
                warnings.push(json!({"id":entry.id,"message":message}));
                continue;
            }
            SpanResolution::Ready(None) => continue,
            SpanResolution::Ready(Some(span)) => span,
            SpanResolution::Pending(_) => {
                return Err(invalid("The annotation span resolution is incomplete."));
            }
        };
        match context_row(&entry, page, span, &map.text, &sentences) {
            Ok(Some((row, bytes))) => {
                if used.checked_add(bytes).is_none_or(|n| n > MAX_OUTPUT) {
                    warnings.push(json!({"id":entry.id,"message":"This page exceeds the annotation context display budget."}));
                    continue;
                }
                used += bytes;
                rows.push(row);
            }
            Ok(None) => {}
            Err(message) => warnings.push(json!({"id":entry.id,"message":message})),
        }
    }
    let clusters = context_clusters(&map.text, &rows)?;
    let mut groups = Vec::new();
    for cluster in &clusters {
        let text = text_in_span(&map.text, cluster.span)?;
        if used.checked_add(text.len()).is_none_or(|n| n > MAX_OUTPUT) {
            for index in &cluster.indices {
                let row = rows
                    .get(
                        usize::try_from(*index)
                            .map_err(|_| "The annotation cluster index exceeds this platform.")?,
                    )
                    .ok_or("The annotation cluster index is invalid.")?;
                warnings.push(json!({"id":row.id,"message":"The merged annotation context exceeds this page's display budget. Individual contexts were kept."}));
            }
            continue;
        }
        let mut members = Vec::with_capacity(cluster.indices.len());
        for index in &cluster.indices {
            let row = rows
                .get(
                    usize::try_from(*index)
                        .map_err(|_| "The annotation cluster index exceeds this platform.")?,
                )
                .ok_or("The annotation cluster index is invalid.")?;
            let relative = |offset: u32| {
                row.span
                    .start
                    .checked_add(offset)
                    .and_then(|n| n.checked_sub(cluster.span.start))
                    .ok_or("The annotation mark is outside its context cluster.")
            };
            members
                .push(json!({"id":row.id,"start":relative(row.start)?,"end":relative(row.end)?}));
        }
        used += text.len();
        groups.push(json!({"id":format!("{page}:{}:{}",cluster.span.start,cluster.span.end),"page":page,"span":cluster.span,"text":text,"members":members}));
    }
    Ok(
        json!({"entries":rows,"clusters":clusters,"groups":groups,"warnings":warnings,"sentence_boundary_provider":"unicode-uax29"}),
    )
}

#[cfg(test)]
pub(super) fn mac_acceptance_sentences(text: &str) -> Vec<TextRange> {
    sentence_spans(text)
}

#[cfg(test)]
mod tests {
    use super::*;
    use lyra_reader_ffi::api::LyraReaderEngine;
    fn engine() -> std::sync::Arc<LyraReaderDocument> {
        let path = std::path::Path::new(env!("CARGO_MANIFEST_DIR"))
            .join("../../tests/fixtures/text-page.pdf");
        LyraReaderEngine::new()
            .open_document(path.to_string_lossy().into_owned(), None)
            .unwrap()
    }
    #[test]
    fn sentence_tailoring_preserves_hard_breaks_and_unicode_offsets() {
        let sentences = |text: &str| {
            sentence_spans(text)
                .into_iter()
                .map(|range| {
                    lyra_reader_text::annotation_text_slice(
                        text,
                        lyra_reader_text::Utf16Range::new(range.start, range.end),
                    )
                })
                .collect::<Vec<_>>()
        };
        assert_eq!(
            sentences("Dr. A. B. Example agrees. Next sentence!"),
            ["Dr. A. B. Example agrees. ", "Next sentence!"]
        );
        assert_eq!(
            sentences("Value 3.14 mg. Next result? Done!"),
            ["Value 3.14 mg. ", "Next result? ", "Done!"]
        );
        for separator in ["\n", "\r\n", "\u{85}", "\u{2028}", "\u{2029}"] {
            assert_eq!(
                sentences(&format!("Dr.{separator}Example agrees.")),
                [format!("Dr.{separator}"), "Example agrees.".into()]
            );
        }
        assert_eq!(
            sentences("Dr.\n\nA. Next paragraph."),
            ["Dr.", "A. Next paragraph."]
        );
        assert_eq!(
            sentences("🙂 é Dr. Example agrees. End!"),
            ["🙂 é Dr. Example agrees. ", "End!"]
        );
        assert_eq!(
            sentences("“Ready.” Next. End!"),
            ["“Ready.” ", "Next. ", "End!"]
        );
        for token in ["Dr", "Prof", "Jr", "Sr", "vs", "e.g", "i.e", "A", "A.B"] {
            assert!(sentence_continues(&format!("{token}. ")));
        }
        for sentence in ["Fig. ", "Word. ", "1. ", "a. ", "AB. ", "Dr! ", "Dr.\n"] {
            assert!(!sentence_continues(sentence), "{sentence:?}");
        }
    }

    #[test]
    fn tailored_context_rows_keep_input_order_when_expanded_starts_are_equal() {
        let text = "Dr. A. B. Example measured 3.14 mg, e.g. at noon [12]. Next result follows. Fig. 2 is useful.";
        let sentences = sentence_spans(text);
        let mut rows = Vec::new();
        for (id, start, end) in [
            ("first", 0, 4),
            ("initials", 5, 10),
            ("whole", 0, 93),
            ("quad", 6, 11),
        ] {
            let entry = Entry {
                id: id.into(),
                start: Some(start),
                end: Some(end),
                regions: Vec::new(),
            };
            let (row, _) = context_row(
                &entry,
                0,
                AnnotationContextSpanRecord { start, end },
                text,
                &sentences,
            )
            .unwrap()
            .unwrap();
            assert_eq!(row.span.start, 0);
            assert_eq!(row.context, if id == "whole" { text } else { &text[..55] });
            rows.push(row);
        }
        let clusters = context_clusters(text, &rows).unwrap();
        assert_eq!(clusters.len(), 1);
        assert_eq!(
            clusters[0].span,
            AnnotationContextSpanRecord { start: 0, end: 93 }
        );
        // Sentence expansion gives all four marks the same start. The shared
        // stable ordering must keep input order rather than sort the raw marks.
        assert_eq!(clusters[0].indices, [0, 1, 2, 3]);
    }

    #[test]
    fn own_ranges_and_pdf_quads_identify_the_same_words_without_a_placeholder_range() {
        let engine = engine();
        let page = engine.text_page(0).unwrap();
        let scalars = page.chars.iter().map(|c| c.unicode).collect::<Vec<_>>();
        let target = "quick".chars().map(|c| c as u32).collect::<Vec<_>>();
        let start = scalars
            .windows(target.len())
            .position(|w| w == target)
            .unwrap();
        let regions=page.chars[start..start+target.len()].iter().map(|c|json!({"x_pt":c.x_pt,"y_pt":c.y_pt,"width_pt":c.width_pt,"height_pt":c.height_pt})).collect::<Vec<_>>();
        let result=query(&engine,0,&json!([{"id":"own","start":start,"end":start+4,"regions":[]},{"id":"file","start":0,"end":0,"regions":regions}])).unwrap();
        let rows = result["entries"].as_array().unwrap();
        assert_eq!(rows.len(), 2);
        assert_eq!(rows[0]["quote"], "quick");
        assert_eq!(rows[1]["quote"], "quick");
        assert_eq!(rows[0]["context"], rows[1]["context"]);
        assert!(rows[0]["context"].as_str().unwrap().contains("brown fox"));
        assert_eq!(result["clusters"].as_array().unwrap().len(), 1);
        let prefix = rows[0]["start"].as_u64().unwrap() as usize;
        let suffix = rows[0]["end"].as_u64().unwrap() as usize;
        let utf16 = rows[0]["context"]
            .as_str()
            .unwrap()
            .encode_utf16()
            .collect::<Vec<_>>();
        assert_eq!(String::from_utf16(&utf16[prefix..suffix]).unwrap(), "quick");
    }
    #[test]
    fn grouped_passages_keep_shared_cluster_text_and_each_mark_utf16_range() {
        let engine = engine();
        let page = engine.text_page(0).unwrap();
        let source = page.chars.iter().map(|c| c.unicode).collect::<Vec<_>>();
        let find = |word: &str| {
            let word = word.chars().map(|c| c as u32).collect::<Vec<_>>();
            source.windows(word.len()).position(|v| v == word).unwrap()
        };
        let quick = find("quick");
        let brown = find("brown");
        let value=query(&engine,0,&json!([{"id":"highlight","start":quick,"end":quick+4,"regions":[]},{"id":"underline","start":brown,"end":brown+4,"regions":[]},{"id":"invalid","start":0,"end":u32::MAX,"regions":[]}])).unwrap();
        let groups = value["groups"].as_array().unwrap();
        assert_eq!(groups.len(), 1);
        let group = &groups[0];
        let members = group["members"].as_array().unwrap();
        assert_eq!(members.len(), 2);
        assert_eq!(members[0]["id"], "highlight");
        assert_eq!(members[1]["id"], "underline");
        let span: AnnotationContextSpanRecord =
            serde_json::from_value(group["span"].clone()).unwrap();
        let map = lyra_reader_ffi::api::annotation_text_map(engine.text_page(0).unwrap().chars);
        assert_eq!(
            group["text"],
            lyra_reader_text::annotation_text_slice(
                &map.text,
                lyra_reader_text::Utf16Range::new(span.start, span.end)
            )
        );
        let text = group["text"]
            .as_str()
            .unwrap()
            .encode_utf16()
            .collect::<Vec<_>>();
        for (member, expected) in members.iter().zip(["quick", "brown"]) {
            assert_eq!(
                String::from_utf16(
                    &text[member["start"].as_u64().unwrap() as usize
                        ..member["end"].as_u64().unwrap() as usize]
                )
                .unwrap(),
                expected
            );
        }
        assert_eq!(value["entries"].as_array().unwrap().len(), 2);
        assert_eq!(value["warnings"].as_array().unwrap().len(), 1);
        assert_eq!(query(&engine, 0, &json!([])).unwrap()["groups"], json!([]));
    }

    #[test]
    fn invalid_entries_are_isolated_and_request_budgets_are_checked_before_copying() {
        let engine = engine();
        let result=query(&engine,0,&json!([{"id":"invalid","start":0,"end":u32::MAX,"regions":[]},{"id":"valid","start":0,"end":3,"regions":[]}])).unwrap();
        assert_eq!(result["warnings"].as_array().unwrap().len(), 1);
        assert_eq!(result["entries"].as_array().unwrap().len(), 1);
        assert!(query(&engine,0,&json!([{"id":"duplicate","start":0,"end":1,"regions":[]},{"id":"duplicate","start":2,"end":3,"regions":[]}])).is_err());
        assert!(
            query(
                &engine,
                0,
                &json!(vec![json!({"id":"too-many","regions":[]}); MAX_ENTRIES + 1])
            )
            .is_err()
        );
        assert_eq!(query(&engine, 0, &json!([])).unwrap()["entries"], json!([]));
        assert!(
            query(
                &engine,
                engine.page_count(),
                &json!([{"id":"outside","start":0,"end":1,"regions":[]}])
            )
            .is_err()
        );
    }

    fn fixture_engine(name: &str) -> std::sync::Arc<LyraReaderDocument> {
        let path = std::path::Path::new(env!("CARGO_MANIFEST_DIR"))
            .join("../../tests/fixtures")
            .join(name);
        LyraReaderEngine::new()
            .open_document(path.to_string_lossy().into_owned(), None)
            .unwrap()
    }

    /// The Qt sidebar consumed this exact JSON before the Linux-only map object was removed.
    /// The golden was captured from the old adapter on both fixture pages; the shared records
    /// and this adapter must keep producing it field for field.
    #[test]
    fn shared_annotation_records_match_the_pre_unification_qt_query() {
        let golden: Value = serde_json::from_str(include_str!(
            "../../../tests/fixtures/desktop-text-adapter-golden.json"
        ))
        .unwrap();
        let mut checked = 0;
        for case in golden.as_array().unwrap() {
            if case["annotations"].is_null() {
                continue;
            }
            let fixture = case["fixture"].as_str().unwrap();
            let page = u32::try_from(case["page"].as_u64().unwrap()).unwrap();
            let expected = &case["annotations"];
            let engine = fixture_engine(fixture);
            let text = engine.text_page(page).unwrap();
            let scalars = text.chars.iter().map(|c| c.unicode).collect::<Vec<_>>();
            let find = |word: &str| {
                let word = word.chars().map(|c| c as u32).collect::<Vec<_>>();
                u32::try_from(scalars.windows(word.len()).position(|v| v == word).unwrap()).unwrap()
            };
            let quick = find("quick");
            let brown = find("brown");
            let regions = text.chars[quick as usize..quick as usize + 5]
                .iter()
                .map(|c| AiSourceRectRecord {
                    x_pt: c.x_pt,
                    y_pt: c.y_pt,
                    width_pt: c.width_pt,
                    height_pt: c.height_pt,
                })
                .collect::<Vec<_>>();
            let entries = json!([
                {"id":"own-quick","start":quick,"end":quick+4,"regions":[]},
                {"id":"own-brown","start":brown,"end":brown+4,"regions":[]},
                {"id":"file-quick","start":0,"end":0,"regions":regions},
                {"id":"invalid","start":0,"end":u32::MAX,"regions":[]}
            ]);
            assert_eq!(
                query(&engine, page, &entries).unwrap(),
                expected["query"],
                "{fixture}.query"
            );
            let map = lyra_reader_ffi::api::annotation_text_map(text.chars.clone());
            assert_eq!(map.text, expected["map_text"], "{fixture}.map_text");
            assert_eq!(
                u32::try_from(text.chars.len()).unwrap(),
                expected["source_character_count"],
                "{fixture}.source_character_count"
            );
            let quick_range =
                lyra_reader_ffi::api::annotation_span_indices(text.chars.clone(), quick, quick + 4)
                    .unwrap();
            let expected_quick = &expected["quick_span"];
            assert_eq!(
                u64::from(quick_range.start),
                expected_quick["start"].as_u64().unwrap(),
                "{fixture}.quick_span.start"
            );
            assert_eq!(
                u64::from(quick_range.end),
                expected_quick["end"].as_u64().unwrap(),
                "{fixture}.quick_span.end"
            );
            assert_eq!(
                lyra_reader_text::annotation_text_slice(
                    &map.text,
                    lyra_reader_text::Utf16Range::new(quick_range.start, quick_range.end)
                ),
                expected["quick_quote"],
                "{fixture}.quick_quote"
            );
            let region_range = lyra_reader_ffi::api::annotation_span_overlapping(
                text.chars.clone(),
                regions
                    .iter()
                    .map(|region| TextRectRecord {
                        x_pt: region.x_pt,
                        y_pt: region.y_pt,
                        width_pt: region.width_pt,
                        height_pt: region.height_pt,
                    })
                    .collect(),
            )
            .unwrap();
            let expected_region = &expected["quick_region_span"];
            assert_eq!(
                u64::from(region_range.start),
                expected_region["start"].as_u64().unwrap(),
                "{fixture}.region.start"
            );
            assert_eq!(
                u64::from(region_range.end),
                expected_region["end"].as_u64().unwrap(),
                "{fixture}.region.end"
            );
            checked += 1;
        }
        assert_eq!(checked, 1, "the golden must cover the annotation fixture");
    }
}

//! Synthetic Mac sentence parity runs in default CI; optional Foundation cache
//! probes require their separately delivered packages and never substitute data.
use crate::{document::DesktopDocument, document_cache::DocumentCache, summary_store::Store};
use lyra_reader_ai::summary_cache::{Cache, Entry};
use lyra_reader_core::{Point, Rect};
use lyra_reader_text::{AnnotationSpanRequest, CharBox, Utf16Range};
use serde_json::{Value, json};
use std::{
    fs,
    path::{Path, PathBuf},
};

fn directory(key: &str) -> PathBuf {
    PathBuf::from(
        std::env::var_os(key).unwrap_or_else(|| panic!("Required acceptance directory: {key}")),
    )
}
fn input(path: &str) -> PathBuf {
    directory("LYRA_READER_MAC_ACCEPTANCE_INPUT").join(path)
}
fn supplement(path: &str) -> PathBuf {
    directory("LYRA_READER_MAC_ACCEPTANCE_SUPPLEMENT").join(path)
}
fn output(path: &str) -> PathBuf {
    let path = directory("LYRA_READER_MAC_ACCEPTANCE_OUTPUT").join(path);
    fs::create_dir_all(path.parent().unwrap()).unwrap();
    path
}
fn read(path: &Path) -> Value {
    serde_json::from_slice(&fs::read(path).unwrap()).unwrap()
}
fn report(path: &str, value: Value) {
    fs::write(output(path), serde_json::to_vec_pretty(&value).unwrap()).unwrap();
}
struct Fixture {
    root: PathBuf,
    document: DesktopDocument,
    cache: DocumentCache,
}
impl Fixture {
    fn new(pdf: &Path) -> Self {
        let root = std::env::temp_dir().join(format!(
            "lyra-mac-interop-{}",
            crate::marks::uuid().unwrap()
        ));
        fs::create_dir(&root).unwrap();
        let path = root.join("synthetic.pdf");
        fs::copy(pdf, &path).unwrap();
        let document =
            DesktopDocument::open_with_cache_root(&path, None, Some(&root.join("cache"))).unwrap();
        let cache = document
            .marks
            .lock()
            .unwrap()
            .cache_location()
            .unwrap()
            .clone();
        fs::create_dir_all(&cache.directory).unwrap();
        Self {
            root,
            document,
            cache,
        }
    }
}
impl Drop for Fixture {
    fn drop(&mut self) {
        // This unique synthetic fixture owns its entire scratch directory.
        let _ = fs::remove_dir_all(&self.root);
    }
}

#[test]
fn export_mac_acceptance_sentence_comparison() {
    let reference = match std::env::var_os("LYRA_READER_MAC_ACCEPTANCE_INPUT") {
        Some(path) => read(&PathBuf::from(path).join("MAC-01/mac-results.json")),
        None => serde_json::from_str(include_str!(
            "../../../tests/fixtures/annotation-sentence-parity.json"
        ))
        .unwrap(),
    };
    let mut results = Vec::new();
    for case in reference["cases"].as_array().unwrap() {
        let chars = case["chars"]
            .as_array()
            .unwrap()
            .iter()
            .enumerate()
            .map(|(i, c)| CharBox {
                unicode: u32::try_from(c[0].as_u64().unwrap()).unwrap(),
                rect: Rect::new(
                    c[1].as_f64().unwrap(),
                    c[2].as_f64().unwrap(),
                    c[3].as_f64().unwrap(),
                    c[4].as_f64().unwrap(),
                ),
                origin: Point::new(c[1].as_f64().unwrap(), c[2].as_f64().unwrap()),
                font_size: 12.0,
                logical_order: u32::try_from(i).unwrap(),
            })
            .collect::<Vec<_>>();
        let map = lyra_reader_text::annotation_text_map(&chars);
        let offsets = map
            .chars
            .iter()
            .map(|c| json!([c.char_index, c.start, c.end]))
            .collect::<Vec<_>>();
        let requests = case["requests"]
            .as_array()
            .unwrap()
            .iter()
            .map(|r| AnnotationSpanRequest {
                id: r["id"].as_str().unwrap().into(),
                range: (
                    u32::try_from(r["start"].as_u64().unwrap()).unwrap(),
                    u32::try_from(r["end"].as_u64().unwrap()).unwrap(),
                ),
                quads: r["quads"]
                    .as_array()
                    .unwrap()
                    .iter()
                    .map(|q| {
                        Rect::new(
                            q[0].as_f64().unwrap(),
                            q[1].as_f64().unwrap(),
                            q[2].as_f64().unwrap(),
                            q[3].as_f64().unwrap(),
                        )
                    })
                    .collect(),
            })
            .collect::<Vec<_>>();
        let spans = lyra_reader_text::annotation_spans(&map, &requests);
        let span_values = spans
            .iter()
            .map(|s| json!({"id":s.id,"range":s.range.map(|r|[r.start,r.end])}))
            .collect::<Vec<_>>();
        let sentences = crate::passages::mac_acceptance_sentences(&map.text);
        let ranges = sentences
            .iter()
            .map(|r| Utf16Range::new(r.start, r.end))
            .collect::<Vec<_>>();
        let ready = spans
            .iter()
            .filter_map(|s| s.range.map(|r| (s.id.clone(), r)))
            .collect::<Vec<_>>();
        let clusters=lyra_reader_text::annotation_clusters(&ready.iter().map(|(_,r)|*r).collect::<Vec<_>>(),&ranges).iter().map(|c|json!({
            "start":c.range.start,"text":lyra_reader_text::annotation_text_slice(&map.text,c.range),
            "ids":c.marks.iter().map(|i|ready[*i].0.clone()).collect::<Vec<_>>()
        })).collect::<Vec<_>>();
        let sentences = sentences
            .iter()
            .map(|r| json!([r.start, r.end]))
            .collect::<Vec<_>>();
        let comparisons = json!({"map_equal":case["mapText"]==map.text,"offsets_equal":case["offsets"]==json!(offsets),
            "spans_equal":case["spans"]==json!(span_values),"sentences_equal":case["sentences"]==json!(sentences),"clusters_equal":case["clusters"]==json!(clusters)});
        results.push(json!({"id":case["id"],"mapText":map.text,"offsets":offsets,"spans":span_values,"sentences":sentences,"clusters":clusters,"mac_sentences":case["sentences"],"mac_clusters":case["clusters"],"comparison":comparisons}));
    }
    if std::env::var_os("LYRA_READER_MAC_ACCEPTANCE_OUTPUT").is_some() {
        report(
            "MAC-01/linux-results.json",
            json!({"sentence_boundary_provider":"production desktop-ffi unicode-uax29 with shared abbreviation/initial continuation; no Mac sentence ranges used as inputs","cases":results}),
        );
    }
    assert_eq!(results.len(), 7);
    for case in &results {
        for field in [
            "map_equal",
            "offsets_equal",
            "spans_equal",
            "sentences_equal",
            "clusters_equal",
        ] {
            assert_eq!(case["comparison"][field], true, "{}.{field}", case["id"]);
        }
    }
}

#[test]
#[ignore = "Requires the separately delivered Mac acceptance package and output directory"]
fn mac_summary_production_host_roundtrip() {
    let path = supplement("MAC-02/mac-production-valid.json");
    let bytes = fs::read(&path).unwrap();
    let contract = read(&supplement("MAC-02/target-edit-contract.json"));
    let selector = &contract["selector"];
    let entry: Entry = serde_json::from_value(
        read(&path)["entries"][contract["record_index_before"].as_u64().unwrap() as usize].clone(),
    )
    .unwrap();
    entry.validate().unwrap();
    let f = Fixture::new(&supplement("inputs/synthetic-outlined.pdf"));
    let pdf = fs::read(&f.cache.document).unwrap();
    let file = f.cache.directory.join("summaries.json");
    fs::write(&file, &bytes).unwrap();
    let mut store = Store::default();
    store.load(&f.cache).unwrap();
    assert!(store.warning().is_none());
    let (found, exact) = store
        .cached_entry(
            selector["layer"].as_str().unwrap(),
            selector["unit"].as_str().unwrap(),
            selector["model"].as_str().unwrap(),
            selector["language"].as_str().unwrap(),
            selector["textHash"].as_str().unwrap(),
        )
        .unwrap();
    assert!(exact);
    assert_eq!(found, entry);
    assert_eq!(fs::read(&file).unwrap(), bytes);
    assert_eq!(Cache::decode(&bytes).unwrap().encode(), bytes);
    let adapter=f.document.command(json!({"op":"ai_summary_cached","request":{"layer":"Page","index":2,"model":"mock-model","language":""}})).unwrap();
    assert_eq!(adapter["entry"]["summary"], entry.summary);
    assert_eq!(adapter["exact"], true);
    fs::write(output("MAC-02/linux-noop.json"), &bytes).unwrap();
    let mut changed = entry.clone();
    changed.summary = contract["summary_after"].as_str().unwrap().into();
    store.save(&f.cache, changed.clone()).unwrap();
    let after = fs::read(&file).unwrap();
    assert_eq!(
        fs::read(f.cache.directory.join("summaries.previous.json")).unwrap(),
        bytes
    );
    let root_before: std::collections::BTreeMap<String, Box<serde_json::value::RawValue>> =
        serde_json::from_slice(&bytes).unwrap();
    let root_after: std::collections::BTreeMap<String, Box<serde_json::value::RawValue>> =
        serde_json::from_slice(&after).unwrap();
    let raw_before = lyra_reader_edit::records::parse_array_elements_bounded(
        root_before["entries"].get().as_bytes(),
        1024,
    )
    .unwrap();
    let raw_after = lyra_reader_edit::records::parse_array_elements_bounded(
        root_after["entries"].get().as_bytes(),
        1024,
    )
    .unwrap();
    assert_eq!(raw_before.len(), raw_after.len());
    assert_eq!(&raw_before[..11], &raw_after[..11]);
    let mut expected = read(&path);
    expected["entries"][11]["summary"] = contract["summary_after"].clone();
    assert_eq!(serde_json::from_slice::<Value>(&after).unwrap(), expected);
    fs::write(output("MAC-02/linux-roundtrip.json"), &after).unwrap();
    let reopened =
        DesktopDocument::open_with_cache_root(&f.cache.document, None, Some(&f.cache.root))
            .unwrap();
    let reopened=reopened.command(json!({"op":"ai_summary_cached","request":{"layer":"Page","index":2,"model":"mock-model","language":""}})).unwrap();
    assert_eq!(reopened["entry"]["summary"], changed.summary);
    assert_eq!(fs::read(&f.cache.document).unwrap(), pdf);
    let mut protection = Vec::new();
    let mut probes = vec![(
        "production-unknown".to_string(),
        supplement("MAC-02/mac-production-valid.with-unknown.json"),
    )];
    for name in [
        "valid",
        "unknown-top",
        "unknown-entry",
        "one-corrupt",
        "truncated",
        "duplicate-top-key",
        "over-limit",
    ] {
        probes.push((
            name.into(),
            input(&format!("MAC-02/anomalies/{name}/input.json")),
        ));
    }
    for (name, path) in probes {
        let f = Fixture::new(&supplement("inputs/synthetic-outlined.pdf"));
        let file = f.cache.directory.join("summaries.json");
        let raw = fs::read(path).unwrap();
        fs::write(&file, &raw).unwrap();
        let mut store = Store::default();
        let load = store.load(&f.cache);
        let warning = store.warning();
        let result = store.save(&f.cache, changed.clone());
        let kept = fs::read(&file).unwrap() == raw;
        assert!(
            !file
                .with_file_name("summaries.previous.json")
                .try_exists()
                .unwrap(),
            "{name}"
        );
        protection.push(json!({"id":name,"load_error":load.err(),"warning":warning,"edit_error":result.as_ref().err(),"writes_blocked":result.is_err(),"original_bytes_equal":kept}));
        assert!(
            result.is_err() && kept,
            "A protected summary input was overwritten"
        );
    }
    report(
        "MAC-02/linux-host-results.json",
        json!({"status":"PASS","scope":"Production summary Store load/save, command adapter lookup/reopen, lock/backup/atomic publication","noop_bytes_equal":true,"only_summary_changed":true,"other_entries_raw_equal":true,"pdf_unchanged":true,"protection":protection}),
    );
}

#[test]
fn mixed_region_history_edits_only_the_known_slot_and_leaves_damage_read_only() {
    let pdf = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../tests/fixtures/text-page.pdf");
    let f = Fixture::new(&pdf);
    let file = f.cache.directory.join("region-conversations-v1.json");
    let previous = file.with_file_name("region-conversations-v1.previous.json");
    let mut legacy = read(&pdf.with_file_name("region-history/legacy-synthetic.json"))[0].clone();
    legacy.as_object_mut().unwrap().remove("turns");
    legacy.as_object_mut().unwrap().remove("knowledgeNote");
    let mut foreign = legacy.clone();
    foreign["id"] = json!("00000002-1111-4222-8333-000000000002");
    foreign["futureEntry"] = json!({"version": 2});
    let mut nested = legacy.clone();
    nested["id"] = json!("00000003-1111-4222-8333-000000000003");
    nested["turns"] = json!([{
        "id":"00000004-1111-4222-8333-000000000004",
        "question":"question", "answer":"answer", "state":"finished",
        "createdAt":804000000.5, "futureTurn":[1, 2, 3]
    }]);
    // Indentation and key order must survive an edit of the neighboring legacy record.
    let raw = serde_json::to_vec_pretty(&[&foreign, &legacy, &nested]).unwrap();
    fs::write(&file, &raw).unwrap();
    let list = f.document.command(json!({"op":"region_list"})).unwrap();
    assert_eq!(list["writes_blocked"], false);
    assert_eq!(list["foreign_count"], 2);
    assert_eq!(list["entries"].as_array().unwrap().len(), 1);
    assert_eq!(list["entries"][0]["turns"], 1);
    let edit = |id: &Value| {
        f.document
            .command(json!({"op":"region_note","id":id,"text":"Updated"}))
    };
    for entry in [&foreign, &nested] {
        assert!(edit(&entry["id"]).is_err());
        assert_eq!(fs::read(&file).unwrap(), raw);
        assert!(!previous.try_exists().unwrap());
    }
    edit(&legacy["id"]).unwrap();
    assert_eq!(fs::read(&previous).unwrap(), raw);
    let slots = lyra_reader_edit::records::parse_array_elements;
    let before = slots(&raw).unwrap();
    let after = slots(&fs::read(&file).unwrap()).unwrap();
    assert_eq!(after.len(), 3);
    for i in [0, 2] {
        assert_eq!(before[i], after[i]);
    }
    let reopened =
        DesktopDocument::open_with_cache_root(&f.cache.document, None, Some(&f.cache.root))
            .unwrap();
    let saved = reopened
        .command(json!({"op":"region_get","id":legacy["id"]}))
        .unwrap();
    assert_eq!(saved["knowledgeNote"], "Updated");
    assert_eq!(saved["answer"], legacy["answer"]);

    // A malformed known image blocks the entire file, unlike a newer schema.
    let mut damaged = legacy.clone();
    damaged["id"] = foreign["id"].clone();
    damaged["attachment"]["pixelWidth"] = json!(9);
    let broken = serde_json::to_vec(&[&damaged, &legacy, &nested]).unwrap();
    fs::write(&file, &broken).unwrap();
    let list = f.document.command(json!({"op":"region_list"})).unwrap();
    assert_eq!(list["writes_blocked"], true);
    assert_eq!(list["entries"][0]["id"], legacy["id"]);
    assert!(edit(&legacy["id"]).is_err());
    assert_eq!(fs::read(&file).unwrap(), broken);
    assert_eq!(fs::read(&previous).unwrap(), raw);
}

#[test]
#[ignore = "Requires the separately delivered Mac acceptance package and output directory"]
fn mac_region_production_host_roundtrip() {
    let bytes = fs::read(input("MAC-03/mac-original.json")).unwrap();
    let original: Value = serde_json::from_slice(&bytes).unwrap();
    let pdf = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../tests/fixtures/text-page.pdf");
    let f = Fixture::new(&pdf);
    let file = f.cache.directory.join("region-conversations-v1.json");
    fs::write(&file, &bytes).unwrap();
    let source_pdf = fs::read(&f.cache.document).unwrap();
    let list = f.document.command(json!({"op":"region_list"})).unwrap();
    assert_eq!(fs::read(&file).unwrap(), bytes);
    fs::write(output("MAC-03/linux-noop.json"), &bytes).unwrap();
    let history = lyra_reader_ai::region_history::History::decode(&bytes).unwrap();
    let target = history.entries().nth(1).unwrap().id.clone();
    let text = "Linux acceptance note edit — 中文🙂 / \"quoted\" \\ path\r\nSecond line.";
    let mutation = f
        .document
        .command(json!({"op":"region_note","id":target,"text":text}));
    mutation
        .as_ref()
        .expect("The normal Mac history must allow a note edit");
    let mut outcomes = Vec::new();
    if mutation.is_ok() {
        let after = fs::read(&file).unwrap();
        fs::write(output("MAC-03/linux-roundtrip.json"), &after).unwrap();
        assert_eq!(
            fs::read(
                f.cache
                    .directory
                    .join("region-conversations-v1.previous.json")
            )
            .unwrap(),
            bytes
        );
        let a = lyra_reader_edit::records::parse_array_elements(&bytes).unwrap();
        let b = lyra_reader_edit::records::parse_array_elements(&after).unwrap();
        assert_eq!(a.len(), b.len());
        for i in 0..a.len() {
            if original[i]["id"] != target {
                assert_eq!(a[i], b[i]);
            }
        }
        let updated = read(&file);
        let changed = updated
            .as_array()
            .unwrap()
            .iter()
            .find(|e| e["id"] == target)
            .unwrap();
        assert_eq!(changed["knowledgeNote"], text);
        assert_ne!(changed["documentKey"], "synthetic-document-key");
        let reopened =
            DesktopDocument::open_with_cache_root(&f.cache.document, None, Some(&f.cache.root))
                .unwrap();
        let value = reopened
            .command(json!({"op":"region_get","id":target}))
            .unwrap();
        assert_eq!(value["knowledgeNote"], text);
    }
    for name in [
        "unknown-fields",
        "legacy-missing-fields",
        "one-corrupt",
        "truncated",
        "wrong-image-size",
        "invalid-base64",
        "non-png-data",
    ] {
        let f = Fixture::new(&pdf);
        let raw = fs::read(input(&format!("MAC-03/anomalies/{name}/input.json"))).unwrap();
        let file = f.cache.directory.join("region-conversations-v1.json");
        fs::write(&file, &raw).unwrap();
        let list = f.document.command(json!({"op":"region_list"}));
        assert_eq!(fs::read(&file).unwrap(), raw);
        let edit = f
            .document
            .command(json!({"op":"region_note","id":original[1]["id"],"text":text}));
        let after = fs::read(&file).unwrap();
        let unchanged = after == raw;
        fs::write(
            output(&format!(
                "MAC-03/anomalies/{name}/linux-after-requested-target.json"
            )),
            &after,
        )
        .unwrap();
        let known_target = original[3]["id"].clone();
        let known_edit = if edit.is_err() {
            Some(
                f.document
                    .command(json!({"op":"region_note","id":known_target,"text":text})),
            )
        } else {
            None
        };
        let after_known = fs::read(&file).unwrap();
        fs::write(
            output(&format!(
                "MAC-03/anomalies/{name}/linux-after-known-target.json"
            )),
            &after_known,
        )
        .unwrap();
        if known_edit.as_ref().is_some_and(Result::is_ok) {
            let a = lyra_reader_edit::records::parse_array_elements(&raw).unwrap();
            let b = lyra_reader_edit::records::parse_array_elements(&after_known).unwrap();
            assert_eq!(a.len(), b.len());
            for i in 0..a.len() {
                let value: Value = serde_json::from_str(&a[i]).unwrap();
                if value["id"] != known_target {
                    assert_eq!(a[i], b[i]);
                }
            }
        } else if edit.is_err() {
            assert_eq!(after_known, raw);
        }

        // Recording probe outcomes alone would also pass if all edits started failing.
        let state = list
            .as_ref()
            .expect("The host must expose the readable entries");
        let rows = state["entries"].as_array().unwrap();
        let previous = file.with_file_name("region-conversations-v1.previous.json");
        match name {
            "unknown-fields" => {
                assert_eq!(rows.len(), 2);
                assert_eq!(state["foreign_count"], 2);
                assert_eq!(state["writes_blocked"], false);
                assert!(edit.is_err() && unchanged);
                assert!(known_edit.as_ref().is_some_and(Result::is_ok));
                assert_ne!(after_known, raw);
                assert_eq!(fs::read(previous).unwrap(), raw);
            }
            "legacy-missing-fields" => {
                assert_eq!(rows.len(), 4);
                assert_eq!(state["writes_blocked"], false);
                assert!(
                    rows.iter()
                        .any(|e| e["id"] == original[0]["id"] && e["turns"] == 1)
                );
                assert!(edit.is_ok() && !unchanged);
                assert_eq!(fs::read(previous).unwrap(), raw);
            }
            _ => {
                assert_eq!(rows.len(), 3, "{name}");
                assert_eq!(state["writes_blocked"], true, "{name}");
                assert!(!state["warnings"].as_array().unwrap().is_empty(), "{name}");
                assert!(edit.is_err() && unchanged, "{name}");
                assert!(known_edit.as_ref().is_some_and(Result::is_err), "{name}");
                assert!(!previous.try_exists().unwrap(), "{name}");
            }
        }
        outcomes.push(json!({"id":name,"list":list.as_ref().ok(),"list_error":list.as_ref().err(),"edit_error":edit.as_ref().err(),"file_unchanged":unchanged,"known_target_edit_error":known_edit.as_ref().and_then(|r|r.as_ref().err()),"known_target_edit_attempted":known_edit.is_some(),"known_target_file_unchanged":after_known==raw}));
        if edit.is_err() {
            assert!(unchanged);
        }
    }
    assert_eq!(fs::read(&f.cache.document).unwrap(), source_pdf);
    report(
        "MAC-03/linux-host-results.json",
        json!({"scope":"Production region_list/region_note/region_get host commands","list":list,"readable_entries":history.entries().count(),"foreign_entries":history.foreign_count(),"mutation_error":mutation.as_ref().err(),"target_id":target,"knowledge_note_after":text,"pdf_unchanged":true,"anomalies":outcomes}),
    );
}

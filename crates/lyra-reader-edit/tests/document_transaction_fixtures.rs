//! Contract tests for the page-edit transaction equivalence fixtures.
//!
//! `tests/fixtures/document-transaction/` was frozen from the pre-move Swift `AppState` state
//! machine before the revision chain, page map, undo/redo snapshots and recovery manifest moved
//! to [`lyra_reader_edit::DocumentTransaction`]. The native suite
//! (`DocumentTransactionChecks`) still replays a real PDFium session and compares the same
//! assets byte for byte. That suite only runs on macOS; these tests consume the committed
//! recovery JSON on every platform and assert the Rust layer restores and re-encodes it
//! unchanged.
//!
//! # What this pins
//!
//! Every recovery file is materialized in a temporary directory (the `$SCRATCH`, `$IDENTITY`
//! and `$SESSION` tokens are the only machine-specific parts of the freeze), decoded by the
//! production restore path, and compared field by field with the fixture. The decoded state is
//! then written back through [`DocumentTransaction::persist`] and compared with the frozen
//! canonical bytes exactly as the native check does: object keys sorted, compact separators,
//! Foundation's `\/` URL escapes. The manifest entries that name a recovery file are
//! cross-checked against that same decoded state (revision, page map, page count, operations,
//! undo/redo flags, current page, marks and bookmarks).
//!
//! # Shell/PDFium split
//!
//! The manifest also freezes `exports`, `signed` and `xfa`: those are PDFium/shell outcomes, not
//! transaction state, and stay covered only by the native suite. The `crash` entry's
//! `selection` is shell state too: the check calls `selectPage(0)` immediately after restoring,
//! which rewrites the thumbnail selection while the recovery snapshot keeps the transaction's
//! selection. That one field is asserted from the recovery and documented here instead of
//! compared to the manifest. Everything else in the manifest entries maps directly.

use lyra_reader_edit::{DocumentTransaction, StartRequest};
use serde_json::Value;
use std::fs;
use std::path::{Path, PathBuf};
use std::time::{SystemTime, UNIX_EPOCH};

const SCRATCH_TOKEN: &str = "$SCRATCH";
const IDENTITY_TOKEN: &str = "$IDENTITY";
const SESSION_TOKEN: &str = "$SESSION";
const IDENTITY_HEX: &str = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
const SESSION_NAME: &str = "session-fixture";

fn fixture_directory() -> PathBuf {
    Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("../..")
        .join("tests/fixtures/document-transaction")
}

/// A unique scratch directory removed when the test ends.
struct Scratch {
    path: PathBuf,
}

impl Scratch {
    fn new(name: &str) -> Self {
        let nanos = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .expect("system clock after the epoch")
            .as_nanos();
        let path = std::env::temp_dir().join(format!(
            "lyra-doctx-contract-{name}-{}-{nanos}",
            std::process::id()
        ));
        fs::create_dir_all(&path).expect("create scratch directory");
        Self { path }
    }
}

impl Drop for Scratch {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.path);
    }
}

fn read_json(path: &Path) -> Value {
    let data = fs::read(path).unwrap_or_else(|e| panic!("read {}: {e}", path.display()));
    serde_json::from_slice(&data).unwrap_or_else(|e| panic!("parse {}: {e}", path.display()))
}

fn read_bytes(path: &Path) -> Vec<u8> {
    fs::read(path).unwrap_or_else(|e| panic!("read {}: {e}", path.display()))
}

fn recovery_files() -> Vec<PathBuf> {
    let mut files: Vec<PathBuf> = fs::read_dir(fixture_directory())
        .expect("read document-transaction fixtures")
        .filter_map(|entry| {
            let path = entry.expect("fixture entry").path();
            (path.extension().and_then(|extension| extension.to_str()) == Some("json")
                && path.file_name().and_then(|name| name.to_str()) != Some("manifest.json"))
            .then_some(path)
        })
        .collect();
    files.sort();
    assert!(
        !files.is_empty(),
        "the document-transaction recovery fixtures are missing"
    );
    files
}

/// Replace the three machine-specific tokens in every string value. The fixture stores a URL
/// shape (`file://$SCRATCH/...`); after the replacement it is a real `file:///...` URL.
fn rewrite_tokens(value: &mut Value, scratch: &Path) {
    match value {
        Value::String(text) => {
            let path = scratch.to_string_lossy();
            *text = text
                .replace(SCRATCH_TOKEN, &path)
                .replace(IDENTITY_TOKEN, IDENTITY_HEX)
                .replace(SESSION_TOKEN, SESSION_NAME);
        }
        Value::Array(values) => {
            for value in values {
                rewrite_tokens(value, scratch);
            }
        }
        Value::Object(values) => {
            for value in values.values_mut() {
                rewrite_tokens(value, scratch);
            }
        }
        _ => {}
    }
}

/// Decode a Foundation `file://` URL the same way the transaction does for its temp tree.
fn url_path(url: &str) -> PathBuf {
    let rest = url
        .strip_prefix("file://")
        .unwrap_or_else(|| panic!("not a local file URL: {url}"));
    PathBuf::from(rest)
}

fn string_array(value: &Value) -> Vec<String> {
    value
        .as_array()
        .unwrap_or_else(|| panic!("not an array: {value}"))
        .iter()
        .map(|item| item.as_str().expect("string array item").to_string())
        .collect()
}

fn i32_array(value: &Value) -> Vec<i32> {
    value
        .as_array()
        .unwrap_or_else(|| panic!("not an array: {value}"))
        .iter()
        .map(|item| item.as_i64().expect("integer array item") as i32)
        .collect()
}

fn u32_array(value: &Value) -> Vec<u32> {
    value
        .as_array()
        .unwrap_or_else(|| panic!("not an array: {value}"))
        .iter()
        .map(|item| item.as_u64().expect("integer array item") as u32)
        .collect()
}

/// Rewrite the temporary absolute path back to the fixture's tokens. The native check does the
/// same before comparing recovery bytes, because the scratch directory changes per run.
fn tokenize_text(text: &str, scratch: &Path) -> String {
    let raw = scratch.to_string_lossy();
    // Canonical recovery JSON escapes `/` as `\/` inside strings, so the scratch path must be
    // recognized in both spellings.
    let escaped = raw.replace('/', "\\/");
    text.replace(&escaped, SCRATCH_TOKEN)
        .replace(raw.as_ref(), SCRATCH_TOKEN)
        .replace(IDENTITY_HEX, IDENTITY_TOKEN)
        .replace(SESSION_NAME, SESSION_TOKEN)
}

fn tokenize_path(path: &Path, scratch: &Path) -> String {
    tokenize_text(&path.to_string_lossy(), scratch)
}

/// Compare recovery bytes without dumping two multi-kilobyte arrays on failure.
fn assert_recovery_bytes(name: &str, actual: &[u8], expected: &[u8]) {
    if actual == expected {
        return;
    }
    let offset = actual
        .iter()
        .zip(expected)
        .position(|(left, right)| left != right)
        .unwrap_or(actual.len().min(expected.len()));
    let start = offset.saturating_sub(60);
    let actual_slice = &actual[start..(offset + 60).min(actual.len())];
    let expected_slice = &expected[start..(offset + 60).min(expected.len())];
    panic!(
        "{name}: the re-encoded recovery differs at byte {offset} \
         (actual {} bytes, frozen {} bytes)\nactual:   {}\nexpected: {}",
        actual.len(),
        expected.len(),
        String::from_utf8_lossy(actual_slice),
        String::from_utf8_lossy(expected_slice)
    );
}

struct PreparedRecovery {
    input: PathBuf,
    original_url: String,
    directory_url: String,
    original_records_url: String,
    title: String,
    page_count: u32,
    original_rotations: Vec<u32>,
    original_signature_json: String,
    source_size: u64,
    source_modified: Option<f64>,
    source_sha256: String,
}

/// Materialize one recovery fixture: the original PDF, the session directory and the rewritten
/// manifest. `DocumentTransaction::restore` validates that the original is the same file and
/// that the session directory is inside the cache prefix; the PDF bytes themselves are not read
/// by the transaction, so an empty placeholder is enough for a contract test.
fn prepare_recovery(golden: &Value, scratch: &Path) -> PreparedRecovery {
    let mut value = golden.clone();
    rewrite_tokens(&mut value, scratch);
    let session = value["session"].as_object().expect("session object");
    let source = session["sourceStamp"].as_object().expect("source stamp");

    let original_url = session["originalURL"].as_str().expect("original URL");
    let original_path = url_path(original_url);
    if let Some(parent) = original_path.parent() {
        fs::create_dir_all(parent).expect("create original directory");
    }
    fs::write(&original_path, b"fixture placeholder").expect("write original placeholder");

    let directory_url = session["directory"].as_str().expect("directory URL");
    fs::create_dir_all(url_path(directory_url)).expect("create session directory");
    let annotation_records_url = session["annotationRecordsURL"]
        .as_str()
        .expect("annotation records URL");
    fs::create_dir_all(
        url_path(annotation_records_url)
            .parent()
            .expect("records parent"),
    )
    .expect("create records directory");

    let input = scratch.join("restore.json");
    fs::write(
        &input,
        serde_json::to_vec(&value).expect("serialize rewritten recovery"),
    )
    .expect("write rewritten recovery");

    PreparedRecovery {
        input,
        original_url: original_url.to_string(),
        directory_url: directory_url.to_string(),
        original_records_url: session["originalRecordsURL"]
            .as_str()
            .expect("original records URL")
            .to_string(),
        title: session["title"].as_str().expect("title").to_string(),
        // The transaction's page count is the original document's page count. A fixture
        // whose current map is shorter (a deleted page) still has every original rotation,
        // and the restored old snapshots refer to original indices.
        page_count: session["originalRotations"]
            .as_array()
            .expect("originalRotations")
            .len() as u32,
        original_rotations: u32_array(&session["originalRotations"]),
        original_signature_json: serde_json::to_string(&session["originalSignature"])
            .expect("serialize original signature"),
        source_size: source["size"].as_u64().expect("source size"),
        source_modified: source["modified"].as_f64(),
        source_sha256: source["sha256"].as_str().expect("source hash").to_string(),
    }
}

fn restore(prepared: &PreparedRecovery, scratch: &Path) -> DocumentTransaction {
    DocumentTransaction::start(StartRequest {
        original_url: prepared.original_url.clone(),
        directory_url: prepared.directory_url.clone(),
        recovery_path: prepared.input.clone(),
        original_records_url: prepared.original_records_url.clone(),
        title: prepared.title.clone(),
        page_count: prepared.page_count,
        original_rotations: prepared.original_rotations.clone(),
        original_signature_json: prepared.original_signature_json.clone(),
        source_size: prepared.source_size,
        source_modified: prepared.source_modified,
        source_sha256: prepared.source_sha256.clone(),
        annotations_json: "[]".to_string(),
        bookmarks_json: "[]".to_string(),
        slots_json: "[]".to_string(),
        deletions_json: "[]".to_string(),
        erased_ink_json: "[]".to_string(),
        annotation_dirty: false,
        current_page: 1,
        selection: Vec::new(),
        cache_directory_prefix: format!("{}/", scratch.join("cache").display()),
        restore: true,
    })
    .unwrap_or_else(|e| panic!("restore {}: {e}", prepared.input.display()))
}

fn assert_recovery_state(
    state: &lyra_reader_edit::TransactionState,
    golden: &Value,
    scratch: &Path,
) {
    let session = &golden["session"];
    let snapshot = &golden["snapshot"];

    assert!(state.active, "a restored transaction is active");
    assert_eq!(
        tokenize_text(&state.revision_url, scratch),
        session["revisionURL"].as_str().expect("revision URL")
    );
    assert_eq!(
        state.revision_number,
        session["revisionNumber"].as_u64().expect("revision number") as u32
    );
    assert_eq!(
        state.current_to_original,
        i32_array(&session["currentToOriginal"])
    );
    assert_eq!(state.operations, string_array(&session["operations"]));
    assert_eq!(
        state.can_undo,
        !session["undo"].as_array().expect("undo array").is_empty()
    );
    assert_eq!(
        state.can_redo,
        !session["redo"].as_array().expect("redo array").is_empty()
    );

    assert_eq!(
        state.state.annotations.as_slice(),
        snapshot["annotations"]
            .as_array()
            .expect("annotations")
            .as_slice()
    );
    assert_eq!(
        state.state.bookmarks.as_slice(),
        snapshot["bookmarks"]
            .as_array()
            .expect("bookmarks")
            .as_slice()
    );
    assert_eq!(
        state.state.slots.as_slice(),
        snapshot["slots"].as_array().expect("slots").as_slice()
    );
    assert_eq!(
        state.state.deletions.as_slice(),
        snapshot["deletions"]
            .as_array()
            .expect("deletions")
            .as_slice()
    );
    assert_eq!(
        state.state.erased_ink.as_slice(),
        snapshot["erasedInk"]
            .as_array()
            .expect("erased ink")
            .as_slice()
    );
    assert_eq!(
        state.state.annotation_dirty,
        snapshot["annotationDirty"]
            .as_bool()
            .expect("annotationDirty")
    );
    assert_eq!(
        state.state.current_page,
        snapshot["currentPage"].as_u64().expect("currentPage") as u32
    );
    assert_eq!(state.state.selection, u32_array(&snapshot["selection"]));

    assert_eq!(
        tokenize_text(&state.session.original_url, scratch),
        session["originalURL"].as_str().expect("original URL")
    );
    assert_eq!(
        state.session.original_signature,
        session["originalSignature"]
    );
    assert_eq!(
        state.session.source_size,
        session["sourceStamp"]["size"]
            .as_u64()
            .expect("source size")
    );
    assert_eq!(
        state.session.source_modified,
        session["sourceStamp"]["modified"].as_f64()
    );
    assert_eq!(
        state.session.source_sha256,
        session["sourceStamp"]["sha256"]
            .as_str()
            .expect("source hash")
    );
    assert_eq!(
        tokenize_text(&state.session.original_records_url, scratch),
        session["originalRecordsURL"]
            .as_str()
            .expect("original records URL")
    );
    assert_eq!(
        state.session.title,
        session["title"].as_str().expect("title")
    );
    assert_eq!(
        tokenize_text(&state.session.directory_url, scratch),
        session["directory"].as_str().expect("directory")
    );
    assert_eq!(
        tokenize_text(&state.session.annotation_records_url, scratch),
        session["annotationRecordsURL"]
            .as_str()
            .expect("annotation records URL")
    );
    assert_eq!(
        state.session.original_rotations,
        u32_array(&session["originalRotations"])
    );
    assert!(state.recovery_error.is_none(), "restore writes no recovery");
}

/// Collect every manifest object that names a recovery file. The `crash` entry and the sequence
/// steps use the same shape (`recovery` plus the state fields frozen with it).
fn recovery_entries(manifest: &Value, out: &mut Vec<(String, Value)>) {
    match manifest {
        Value::Object(object) => {
            if let Some(name) = object.get("recovery").and_then(Value::as_str) {
                assert!(
                    object.contains_key("pageCount"),
                    "recovery entry {name} has no frozen state"
                );
                out.push((name.to_string(), manifest.clone()));
            }
            for value in object.values() {
                recovery_entries(value, out);
            }
        }
        Value::Array(values) => {
            for value in values {
                recovery_entries(value, out);
            }
        }
        _ => {}
    }
}

fn assert_manifest_entry(entry: &Value, name: &str, state: &lyra_reader_edit::TransactionState) {
    assert_eq!(
        entry["revisionNumber"].as_u64().expect("revisionNumber") as u32,
        state.revision_number,
        "{name}: manifest revision number"
    );
    assert_eq!(
        entry["currentToOriginal"],
        serde_json::to_value(&state.current_to_original).expect("page map")
    );
    assert_eq!(
        entry["operations"],
        serde_json::to_value(&state.operations).expect("operations")
    );
    assert_eq!(
        entry["pending"].as_u64().expect("pending") as usize,
        state.operations.len(),
        "{name}: pending operations"
    );
    assert_eq!(
        entry["pageCount"].as_u64().expect("pageCount") as usize,
        state.current_to_original.len(),
        "{name}: page count is the page map length"
    );
    assert_eq!(
        entry["canUndo"].as_bool().expect("canUndo"),
        state.can_undo,
        "{name}: undo flag"
    );
    assert_eq!(
        entry["canRedo"].as_bool().expect("canRedo"),
        state.can_redo,
        "{name}: redo flag"
    );
    assert_eq!(
        entry["sessionActive"].as_bool().expect("sessionActive"),
        state.active,
        "{name}: session active"
    );
    assert_eq!(
        entry["currentPage"].as_u64().expect("currentPage") as u32,
        state.state.current_page,
        "{name}: current page"
    );
    if name != "crash-restored.json" {
        assert_eq!(
            entry["selection"],
            serde_json::to_value(&state.state.selection).expect("selection"),
            "{name}: thumbnail selection"
        );
    }

    let annotations = entry["annotations"].as_array().expect("annotations");
    assert_eq!(
        annotations.len(),
        state.state.annotations.len(),
        "{name}: annotation count"
    );
    for annotation in annotations {
        let id = annotation["id"].as_str().expect("annotation id");
        let recovered = state
            .state
            .annotations
            .iter()
            .find(|candidate| candidate["id"] == id)
            .unwrap_or_else(|| panic!("{name}: annotation {id} missing from the recovery"));
        for field in ["kind", "page", "note", "start", "end"] {
            assert_eq!(
                annotation[field], recovered[field],
                "{name}: annotation {id} field {field}"
            );
        }
    }

    let bookmarks = entry["bookmarks"].as_array().expect("bookmarks");
    assert_eq!(
        bookmarks.len(),
        state.state.bookmarks.len(),
        "{name}: bookmark count"
    );
    for bookmark in bookmarks {
        let id = bookmark["id"].as_str().expect("bookmark id");
        let recovered = state
            .state
            .bookmarks
            .iter()
            .find(|candidate| candidate["id"] == id)
            .unwrap_or_else(|| panic!("{name}: bookmark {id} missing from the recovery"));
        for field in ["page", "title", "yPt"] {
            assert_eq!(
                bookmark[field], recovered[field],
                "{name}: bookmark {id} field {field}"
            );
        }
    }
}

#[test]
fn recovery_fixtures_restore_and_reencode_byte_for_byte() {
    let manifest = read_json(&fixture_directory().join("manifest.json"));
    let mut entries = Vec::new();
    recovery_entries(&manifest, &mut entries);
    let mut entries_by_name = std::collections::BTreeMap::new();
    for (name, entry) in entries {
        entries_by_name.insert(name, entry);
    }
    // The freeze also names a recovery file for every *before* state and for sequence step 0,
    // but no such file was written (there was no session yet). Those entries are manifest-only;
    // the native check compares them without a recovery file and so does this test.
    let existing: Vec<&String> = entries_by_name
        .keys()
        .filter(|name| fixture_directory().join(name).is_file())
        .collect();
    assert_eq!(
        existing.len(),
        14,
        "every written recovery fixture has a manifest entry"
    );
    for name in entries_by_name.keys() {
        if !fixture_directory().join(name).is_file() {
            assert!(
                name.contains("-before") || name == "sequence-step-0-clean.json",
                "only pre-session states may reference an unwritten recovery file: {name}"
            );
        }
    }

    let crash_recovery = read_bytes(&fixture_directory().join("crash-recovery.json"));
    let crash_restored = read_bytes(&fixture_directory().join("crash-restored.json"));
    assert_eq!(
        crash_recovery, crash_restored,
        "the crash window freeze and the restored freeze are the same transaction state"
    );

    for path in recovery_files() {
        let name = path
            .file_name()
            .and_then(|name| name.to_str())
            .expect("fixture file name");
        let golden = read_json(&path);
        assert_eq!(
            golden["version"].as_u64(),
            Some(1),
            "{name}: recovery version"
        );
        let scratch = Scratch::new(&name.replace('.', "-"));
        let prepared = prepare_recovery(&golden, &scratch.path);
        let mut transaction = restore(&prepared, &scratch.path);
        let state = transaction.state();

        assert_recovery_state(&state, &golden, &scratch.path);

        if let Some(entry) = entries_by_name.get(name) {
            assert_manifest_entry(entry, name, &state);
            assert_eq!(
                tokenize_path(&url_path(&state.revision_url), &scratch.path),
                entry["revision"].as_str().expect("manifest revision"),
                "{name}: manifest revision path"
            );
        } else {
            assert_eq!(
                name, "crash-recovery.json",
                "every recovery fixture except the crash-window copy has a manifest entry"
            );
        }

        let reencoded = scratch.path.join("reencoded.json");
        let persisted = transaction
            .persist(
                state.state.clone(),
                state.revision_url.clone(),
                state.revision_number,
                reencoded.clone(),
            )
            .unwrap_or_else(|e| panic!("{name}: persist the restored state: {e}"));
        assert!(
            persisted.recovery_error.is_none(),
            "{name}: the recovery write succeeds"
        );

        let golden_bytes = read_bytes(&path);
        let actual = tokenize_text(
            &String::from_utf8(read_bytes(&reencoded)).expect("recovery is UTF-8"),
            &scratch.path,
        );
        assert_recovery_bytes(name, actual.as_bytes(), &golden_bytes);
    }
}

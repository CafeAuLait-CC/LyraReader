//! Compatibility, bounds, accounting and privacy tests for the shared AI audit trail.
//!
//! The fixtures under `tests/fixtures/audit/` were produced by the pre-refactor Swift encoder
//! (`JSONEncoder`, `.sortedKeys` + `.withoutEscapingSlashes` + `.iso8601`). `swift-append.jsonl`
//! is the normal append order; `swift-rotated.jsonl` is the newest-first order the old rotation
//! wrote; `unknown-fields.jsonl` is a record a newer writer may add.

use std::fs;
use std::path::{Path, PathBuf};
use std::sync::Arc;
use std::time::{Duration, SystemTime, UNIX_EPOCH};

use lyra_reader_ai::audit::{
    AttemptPart, AttemptPlan, AuditAction, AuditCode, AuditImage, AuditOutcome, AuditRecord,
    AuditTrail, FILE_NAME, MAX_BYTES, MAX_RECORDS, encode_line, path_in,
};

fn fixture(name: &str) -> &'static [u8] {
    match name {
        "swift-append.jsonl" => include_bytes!("fixtures/audit/swift-append.jsonl"),
        "swift-rotated.jsonl" => include_bytes!("fixtures/audit/swift-rotated.jsonl"),
        "unknown-fields.jsonl" => include_bytes!("fixtures/audit/unknown-fields.jsonl"),
        "swift-line.jsonl" => include_bytes!("fixtures/audit/swift-line.jsonl"),
        _ => panic!("unknown fixture {name}"),
    }
}

fn trail_with(
    label: &str,
    max_records: usize,
    max_bytes: usize,
) -> (tempfile::TempDir, PathBuf, AuditTrail) {
    let directory = tempfile::Builder::new()
        .prefix(&format!("lyra-audit-{label}-"))
        .tempdir()
        .expect("temporary audit directory");
    let path = path_in(directory.path());
    let trail = AuditTrail::new(path.clone(), max_records, max_bytes);
    (directory, path, trail)
}

fn temp_trail(label: &str) -> (tempfile::TempDir, PathBuf, AuditTrail) {
    trail_with(label, MAX_RECORDS, MAX_BYTES)
}

fn at(seconds: u64) -> SystemTime {
    UNIX_EPOCH + Duration::from_secs(seconds)
}

fn record(characters: i64) -> AuditRecord {
    AuditRecord {
        at: at(1_767_323_045 + characters.max(0) as u64),
        action: AuditAction::Summarise,
        host: "audit.example".to_string(),
        model: "mock-model".to_string(),
        characters,
        pages: vec![characters.max(1)],
        image: None,
        outcome: AuditOutcome::Sent,
        code: None,
        duration_ms: 1,
    }
}

fn lines(bytes: &[u8]) -> Vec<&[u8]> {
    bytes.split_inclusive(|byte| *byte == b'\n').collect()
}

fn write_fixture(path: &Path, parts: &[&[u8]]) {
    if let Some(parent) = path.parent() {
        fs::create_dir_all(parent).expect("fixture directory");
    }
    let mut bytes = Vec::new();
    for part in parts {
        bytes.extend_from_slice(part);
    }
    fs::write(path, bytes).expect("write fixture");
}

#[test]
fn a_swift_file_reads_newest_first_and_keeps_every_record() {
    let (_directory, path, trail) = temp_trail("golden-read");
    write_fixture(&path, &[fixture("swift-append.jsonl")]);

    assert_eq!(
        trail.load(),
        None,
        "the golden file loads without a warning"
    );
    let records = trail.records().expect("records");
    assert_eq!(records.len(), 3);
    assert_eq!(records[0].action, AuditAction::SummaryLayer);
    assert_eq!(records[0].characters, 9000);
    assert_eq!(records[1].action, AuditAction::RegionQuestion);
    assert_eq!(records[1].code, Some(AuditCode::HttpError));
    assert_eq!(records[2].action, AuditAction::Summarise);
    assert_eq!(
        records[2].image,
        Some(AuditImage {
            width_px: 640,
            height_px: 480
        })
    );

    let appended = record(7);
    let outcome = trail.append(appended.clone()).expect("append");
    assert_eq!(outcome.records.len(), 4);
    assert_eq!(outcome.records[0].characters, 7);
    assert_eq!(
        fs::read(&path).expect("file"),
        [
            fixture("swift-append.jsonl"),
            encode_line(&appended).unwrap().as_slice()
        ]
        .concat(),
        "append-only writing keeps the existing lines byte for byte"
    );
}

#[test]
fn rotation_drops_the_oldest_lines_and_keeps_the_newest_bytes_verbatim() {
    let (_directory, path, trail) = trail_with("golden-rotate", 2, MAX_BYTES);
    write_fixture(
        &path,
        &[
            fixture("swift-append.jsonl"),
            fixture("unknown-fields.jsonl"),
        ],
    );
    assert_eq!(trail.load(), None);
    let appended = record(11);
    let encoded = encode_line(&appended).expect("encode");

    let outcome = trail.append(appended).expect("append");
    assert_eq!(outcome.records.len(), 2);
    assert_eq!(outcome.records[0].characters, 11);
    assert_eq!(
        outcome.records[1].characters, 7,
        "the unknown-field line is the second newest"
    );

    let bytes = fs::read(&path).expect("file");
    let expected = [fixture("unknown-fields.jsonl"), encoded.as_slice()].concat();
    assert_eq!(
        bytes, expected,
        "retained lines are copied, not re-serialized"
    );
    assert!(bytes.ends_with(b"\n"), "rotation leaves no partial line");
}

#[test]
fn rotation_keeps_unknown_fields_exactly() {
    let (_directory, path, trail) = trail_with("unknown-fields", 2, MAX_BYTES);
    write_fixture(
        &path,
        &[
            fixture("swift-append.jsonl"),
            fixture("unknown-fields.jsonl"),
        ],
    );
    assert_eq!(trail.load(), None);
    let records = trail.records().expect("records");
    assert_eq!(records.len(), 2);
    assert_eq!(records[0].characters, 7);
    assert_eq!(records[0].model, "future-model");
    assert_eq!(records[1].characters, 9000);

    let bytes = fs::read(&path).expect("file");
    let unknown = fixture("unknown-fields.jsonl");
    assert!(
        bytes.windows(unknown.len()).any(|window| window == unknown),
        "the unknown-field line survives verbatim"
    );
}

#[test]
fn the_count_bound_is_500_newest_records() {
    let (_directory, path, trail) = temp_trail("count-bound");
    assert_eq!(MAX_RECORDS, 500);
    for index in 0..(MAX_RECORDS + 5) {
        trail.append(record(index as i64)).expect("append");
    }
    let records = trail.records().expect("records");
    assert_eq!(records.len(), MAX_RECORDS);
    assert_eq!(records.first().map(|record| record.characters), Some(504));
    assert_eq!(
        records.last().map(|record| record.characters),
        Some(5),
        "the oldest five records were dropped first"
    );
    let bytes = fs::read(&path).expect("file");
    assert_eq!(
        lines(&bytes).len(),
        MAX_RECORDS,
        "the file holds exactly the kept record count"
    );
    assert!(bytes.ends_with(b"\n"));
}

#[test]
fn the_byte_bound_is_256_kib_of_raw_lines() {
    let (_directory, path, trail) = temp_trail("byte-bound");
    let padded_model = "m".repeat(700);
    let total = 400usize;
    for index in 0..total {
        let mut next = record(index as i64);
        next.model = padded_model.clone();
        trail.append(next).expect("append");
    }
    let bytes = fs::read(&path).expect("file");
    assert!(
        bytes.len() <= MAX_BYTES,
        "the byte bound holds: {} <= {MAX_BYTES}",
        bytes.len()
    );
    let records = trail.records().expect("records");
    assert!(records.len() < total);
    assert_eq!(
        records.first().map(|record| record.characters),
        Some((total - 1) as i64),
        "the newest record is kept"
    );
    assert!(bytes.ends_with(b"\n"));
}

#[test]
fn a_single_record_larger_than_the_bound_is_never_dropped() {
    let (_directory, path, trail) = trail_with("tiny-bound", 10, 1);
    let outcome = trail.append(record(7)).expect("append");
    assert_eq!(outcome.records.len(), 1);
    let bytes = fs::read(&path).expect("file");
    assert_eq!(lines(&bytes).len(), 1);
    assert!(bytes.ends_with(b"\n"));
}

#[test]
fn a_corrupt_tail_and_blank_lines_do_not_hide_or_corrupt_records() {
    let (_directory, path, trail) = temp_trail("corrupt-tail");
    write_fixture(
        &path,
        &[
            fixture("swift-append.jsonl"),
            b"\n",
            b"{not json\n",
            b"{\"action\":\"translation\",\"at\":\"truncated",
        ],
    );
    assert_eq!(trail.load(), None);
    assert_eq!(trail.records().expect("records").len(), 3);

    // The file does not end with a newline. The next append must not be glued to the partial
    // line; a reload has to find it as its own record.
    let outcome = trail.append(record(77)).expect("append");
    assert_eq!(outcome.records.len(), 4);
    assert_eq!(outcome.records[0].characters, 77);
    let bytes = fs::read(&path).expect("file");
    assert!(bytes.ends_with(b"\n"));
    assert_eq!(
        trail.records().expect("reload").len(),
        4,
        "the in-memory mirror is current"
    );

    // Rotating removes the unreadable lines and keeps the valid ones raw.
    let (_, _, small) = trail_with("corrupt-rotate", 1, MAX_BYTES);
    write_fixture(
        &path,
        &[
            fixture("swift-line.jsonl"),
            b"\n",
            b"{not json\n",
            fixture("unknown-fields.jsonl"),
        ],
    );
    let copied = fs::read(&path).expect("file");
    write_fixture(small.path(), &[&copied]);
    assert_eq!(small.load(), None);
    let kept = small.records().expect("records");
    assert_eq!(kept.len(), 1, "the count bound drops the older valid line");
    assert_eq!(kept[0].model, "future-model");
    let rotated = fs::read(small.path()).expect("file");
    assert!(!rotated.windows(6).any(|window| window == b"{not j"));
    assert!(
        rotated
            .windows(fixture("unknown-fields.jsonl").len())
            .any(|window| window == fixture("unknown-fields.jsonl"))
    );
}

#[test]
fn a_legacy_rotated_file_is_migrated_without_losing_its_lines() {
    let (_directory, path, trail) = temp_trail("legacy-rotated");
    write_fixture(&path, &[fixture("swift-rotated.jsonl")]);
    assert_eq!(trail.load(), None);
    assert_eq!(
        trail.records().expect("records").len(),
        3,
        "the pre-refactor display order is preserved on read"
    );

    let appended = record(5);
    let encoded = encode_line(&appended).expect("encode");
    trail.append(appended).expect("append");
    let bytes = fs::read(&path).expect("file");
    assert_eq!(
        bytes,
        [fixture("swift-append.jsonl"), encoded.as_slice()].concat(),
        "the first write after loading a legacy rotation rewrites append order verbatim"
    );
    assert_eq!(
        trail.records().expect("records")[0].characters,
        5,
        "the new record is newest after migration"
    );
}

#[test]
fn a_legacy_rotated_file_over_the_bound_keeps_the_true_newest_records() {
    let (_directory, path, trail) = trail_with("legacy-bound", 2, MAX_BYTES);
    write_fixture(&path, &[fixture("swift-rotated.jsonl")]);
    assert_eq!(
        trail.load(),
        None,
        "load rotates a file over the count bound"
    );
    let bytes = fs::read(&path).expect("file");
    let golden_lines = lines(fixture("swift-append.jsonl"));
    assert_eq!(
        bytes,
        [golden_lines[1], golden_lines[2]].concat(),
        "the two newest lines survive in append order"
    );
}

fn attempt_plan(parts: Vec<AttemptPart>) -> AttemptPlan {
    AttemptPlan {
        endpoint: "https://api.openai.com/v1/chat/completions".to_string(),
        host: "api.openai.com".to_string(),
        model: "mock-model".to_string(),
        parts,
    }
}

fn part(index: u32, characters: i64, pages: &[i64]) -> AttemptPart {
    AttemptPart {
        index,
        characters,
        pages: pages.to_vec(),
        image: None,
    }
}

#[test]
fn a_multi_part_plan_writes_one_record_per_started_part() {
    let (_directory, path, trail) = temp_trail("multi-part");
    let trail = Arc::new(trail);
    let attempt = trail.clone().begin(
        attempt_plan(vec![part(0, 200, &[1, 2]), part(1, 50, &[3])]),
        AuditAction::Summarise,
    );
    assert_eq!(attempt.part_started(0).records, None);
    let first = attempt.part_started(1);
    let first_records = first.records.expect("the previous part is closed as sent");
    assert_eq!(first_records.len(), 1);
    assert_eq!(first_records[0].pages, vec![1, 2]);
    assert_eq!(first_records[0].characters, 200);
    assert_eq!(first_records[0].outcome, AuditOutcome::Sent);
    assert_eq!(first_records[0].code, None);

    let finished = attempt.finish(AuditOutcome::Sent, None);
    let records = finished.records.expect("the current part is closed");
    assert_eq!(records.len(), 2);
    assert_eq!(records[0].pages, vec![3]);
    assert_eq!(records[0].characters, 50);
    assert_eq!(records[1].pages, vec![1, 2]);

    assert_eq!(
        attempt.finish(AuditOutcome::Sent, None).records,
        None,
        "finishing twice writes nothing"
    );
    assert_eq!(
        attempt.part_started(1).records,
        None,
        "a part event after finish is ignored"
    );
    assert_eq!(fs::read(&path).expect("file"), read_records(&trail));
}

fn read_records(trail: &AuditTrail) -> Vec<u8> {
    let mut bytes = Vec::new();
    for record in trail.records().expect("records").iter().rev() {
        bytes.extend_from_slice(&encode_line(record).expect("encode"));
    }
    bytes
}

#[test]
fn cancellation_accounts_for_the_part_that_had_started() {
    let (_directory, _path, trail) = temp_trail("cancel");
    let trail = Arc::new(trail);

    let before = trail.clone().begin(
        attempt_plan(vec![part(0, 200, &[1])]),
        AuditAction::Summarise,
    );
    let update = before.finish(AuditOutcome::Cancelled, None);
    let records = update
        .records
        .expect("a cancelled attempt without a part writes one line");
    assert_eq!(records.len(), 1);
    assert_eq!(records[0].characters, 0);
    assert_eq!(records[0].pages, Vec::<i64>::new());
    assert_eq!(records[0].outcome, AuditOutcome::Cancelled);
    assert_eq!(records[0].code, None);

    let after = trail.clone().begin(
        attempt_plan(vec![part(0, 200, &[1])]),
        AuditAction::Summarise,
    );
    after.part_started(0);
    let update = after.finish(AuditOutcome::Cancelled, None);
    let records = update
        .records
        .expect("the started part keeps its characters");
    assert_eq!(
        records.len(),
        2,
        "the refusal and the cancelled part are both kept"
    );
    assert_eq!(records[0].characters, 200);
    assert_eq!(records[0].outcome, AuditOutcome::Cancelled);
}

#[test]
fn a_failed_start_is_a_zero_count_refusal() {
    let (_directory, _path, trail) = temp_trail("refused");
    let trail = Arc::new(trail);
    let attempt = trail.clone().begin(
        attempt_plan(vec![part(0, 200, &[1])]),
        AuditAction::RegionQuestion,
    );
    let records = attempt
        .finish(AuditOutcome::Refused, Some(AuditCode::NoApiKey))
        .records
        .expect("one refusal record");
    assert_eq!(records.len(), 1);
    assert_eq!(records[0].outcome, AuditOutcome::Refused);
    assert_eq!(records[0].code, Some(AuditCode::NoApiKey));
    assert_eq!(records[0].characters, 0);
    assert_eq!(records[0].pages, Vec::<i64>::new());
    assert_eq!(records[0].action, AuditAction::RegionQuestion);

    let direct = trail.refuse(
        AuditAction::SummaryLayer,
        String::new(),
        String::new(),
        AuditCode::NoEndpoint,
        SystemTime::now() - Duration::from_millis(30),
    );
    let records = direct.records.expect("a preparation refusal record");
    assert_eq!(records[0].action, AuditAction::SummaryLayer);
    assert_eq!(records[0].code, Some(AuditCode::NoEndpoint));
    assert_eq!(records[0].characters, 0);
    assert!(records[0].duration_ms >= 20);
}

#[test]
fn the_duration_anchor_is_the_attempt_start() {
    let (_directory, _path, trail) = temp_trail("duration");
    let trail = Arc::new(trail);
    let attempt = trail.begin(
        attempt_plan(vec![part(0, 10, &[1])]),
        AuditAction::Summarise,
    );
    std::thread::sleep(Duration::from_millis(60));
    attempt.part_started(0);
    let records = attempt
        .finish(AuditOutcome::Sent, None)
        .records
        .expect("one record");
    assert!(
        records[0].duration_ms >= 50,
        "the record covers the queue wait before the part started: {} ms",
        records[0].duration_ms
    );
}

#[test]
fn the_record_and_attempt_boundary_carry_no_document_content() {
    let document_text = "The internal control group received the experimental treatment.";
    let question = "What did the internal control group receive?";
    let answer = "The experimental treatment, according to page 3.";
    let path_text = "private/archive/paper-with-a-secret-title.pdf";
    let api_key = "sk-live-do-not-store-this-secret";
    let (_directory, path, trail) = temp_trail("privacy");

    let mut metadata = record(document_text.chars().count() as i64);
    metadata.pages = vec![3];
    metadata.image = Some(AuditImage {
        width_px: 1,
        height_px: 1,
    });
    trail.append(metadata).expect("append");

    let trail = Arc::new(trail);
    let attempt = trail.begin(
        attempt_plan(vec![AttemptPart {
            index: 0,
            characters: question.chars().count() as i64,
            pages: vec![3],
            image: Some(AuditImage {
                width_px: 1,
                height_px: 1,
            }),
        }]),
        AuditAction::RegionQuestion,
    );
    attempt.part_started(0);
    attempt.finish(AuditOutcome::Sent, None);
    trail.refuse(
        AuditAction::DocumentChat,
        "api.openai.com".to_string(),
        "mock-model".to_string(),
        AuditCode::NoApiKey,
        SystemTime::now(),
    );

    let bytes = fs::read(&path).expect("file");
    let text = String::from_utf8(bytes.clone()).expect("utf-8");
    for forbidden in [document_text, question, answer, path_text, api_key] {
        assert!(
            !text.contains(forbidden),
            "the audit file must not contain {forbidden:?}"
        );
    }
    let allowed = [
        "action",
        "at",
        "characters",
        "code",
        "duration_ms",
        "host",
        "image",
        "model",
        "outcome",
        "pages",
    ];
    for line in lines(&bytes) {
        let value: serde_json::Value = serde_json::from_slice(line).expect("json object");
        let object = value.as_object().expect("object");
        for key in object.keys() {
            assert!(
                allowed.contains(&key.as_str()),
                "unexpected audit field {key}"
            );
        }
        assert!(object.len() <= allowed.len());
    }
}

#[test]
fn the_file_name_and_limits_match_the_documented_contract() {
    assert_eq!(FILE_NAME, "ai-requests.jsonl");
    assert_eq!(MAX_RECORDS, 500);
    assert_eq!(MAX_BYTES, 256 * 1024);
}

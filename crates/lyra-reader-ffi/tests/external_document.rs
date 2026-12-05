//! An external replacement cannot change the bytes behind an already opened document.
use lyra_reader_ffi::api::AnnotationDeleteRecord;
use lyra_reader_ffi::{LyraReaderEngine, LyraReaderFfiError};
use std::fs;
use std::path::{Path, PathBuf};

fn fixture(name: &str) -> PathBuf {
    Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("../../tests/fixtures")
        .join(name)
}

#[test]
fn opened_version_survives_in_place_replacement_and_worker_reopen() {
    let scratch = tempfile::tempdir().unwrap();
    let source = scratch.path().join("sample.pdf");
    let original = fs::read(fixture("annotated.pdf")).unwrap();
    let replacement = fs::read(fixture("text-page.pdf")).unwrap();
    fs::write(&source, &original).unwrap();
    let engine = LyraReaderEngine::new();
    let opened = engine
        .open_document(source.display().to_string(), None)
        .unwrap();
    let old_id = opened.document_id();
    // Do not prime annotation caches: the late read must use the opened source too.
    fs::write(&source, &replacement).unwrap();
    let worker = opened.reopen().unwrap();
    assert_eq!(worker.document_id(), old_id);
    let annotations = worker.annotations().unwrap();
    assert!(
        !annotations.is_empty(),
        "a worker still reads the old annotations"
    );
    let copy = scratch.path().join("old-version.pdf");
    opened.save_source_copy(copy.display().to_string()).unwrap();
    assert_eq!(fs::read(&copy).unwrap(), original);

    // Editing an old embedded annotation used to fail when the writer reopened today's path.
    let deleted = &annotations[0];
    let edited_copy = scratch.path().join("old-edited-version.pdf");
    opened
        .save_annotation_changes_copy(
            edited_copy.display().to_string(),
            vec![],
            vec![],
            vec![],
            vec![AnnotationDeleteRecord {
                target: deleted.id.clone(),
                page: deleted.page,
            }],
        )
        .unwrap();
    let saved = engine
        .open_document(edited_copy.display().to_string(), None)
        .unwrap();
    assert!(
        !saved
            .annotations()
            .unwrap()
            .iter()
            .any(|item| item.id == deleted.id)
    );
    assert_eq!(saved.page_count(), opened.page_count());
    assert_eq!(fs::read(&source).unwrap(), replacement);
    assert!(
        opened
            .replace_with_annotation_changes(
                vec![],
                vec![],
                vec![],
                vec![AnnotationDeleteRecord {
                    target: deleted.id.clone(),
                    page: deleted.page
                }],
            )
            .is_err(),
        "the old handle cannot overwrite the external version"
    );
    assert!(
        opened
            .save_source_copy(source.display().to_string())
            .is_err()
    );
    let fresh = engine
        .open_document(source.display().to_string(), None)
        .unwrap();
    assert_ne!(fresh.document_id(), old_id);
    assert!(fresh.annotations().unwrap().is_empty());
}

#[test]
fn external_signing_preserves_the_shared_read_only_refusal() {
    let scratch = tempfile::tempdir().unwrap();
    let source = scratch.path().join("signed-after-open.pdf");
    let original = fs::read(fixture("text-page.pdf")).unwrap();
    let engine = LyraReaderEngine::new();
    for signed_fixture in ["signed-signature.pdf", "signed-docmdp.pdf"] {
        fs::write(&source, &original).unwrap();
        let opened = engine
            .open_document(source.display().to_string(), None)
            .unwrap();
        let signed = fs::read(fixture(signed_fixture)).unwrap();
        fs::write(&source, &signed).unwrap();
        let current = engine
            .open_document(source.display().to_string(), None)
            .unwrap();
        let reason = current.signature_status().read_only_reason.unwrap();
        let refusals = [
            opened
                .replace_with_annotations(vec![], vec![])
                .expect_err("annotations refused"),
            opened
                .replace_with_annotation_changes(vec![], vec![], vec![], vec![])
                .expect_err("annotation changes refused"),
            opened
                .replace_with_filled_form(vec![])
                .expect_err("form refused"),
            opened
                .replace_with_document_properties(
                    "must not write".into(),
                    String::new(),
                    String::new(),
                    String::new(),
                )
                .expect_err("properties refused"),
        ];
        for refusal in refusals {
            match refusal {
                LyraReaderFfiError::Document { message, .. } => assert_eq!(message, reason),
                other => panic!("expected the shared read-only refusal, got {other:?}"),
            }
        }
        assert_eq!(
            fs::read(&source).unwrap(),
            signed,
            "the externally signed PDF is untouched"
        );
        let copy = scratch.path().join("opened-unsigned-version.pdf");
        opened.save_source_copy(copy.display().to_string()).unwrap();
        assert_eq!(
            fs::read(&copy).unwrap(),
            original,
            "Save As still exports the opened version"
        );
    }
}

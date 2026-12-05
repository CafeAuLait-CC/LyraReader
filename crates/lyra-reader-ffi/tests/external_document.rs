//! An external replacement cannot change the bytes behind an already opened document.
use lyra_reader_ffi::LyraReaderEngine;
use lyra_reader_ffi::api::AnnotationDeleteRecord;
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

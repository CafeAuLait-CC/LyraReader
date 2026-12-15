//! The reporting change (`is_encrypted` means "carries /Encrypt") must not change how an
//! ordinary, non-XFA PDF encrypted with an empty user password opens or refuses a write.
//!
//! `form-fields-encrypted.pdf` is RC4-encrypted with an empty user password and no owner prompt:
//! it opens with no password, reports encrypted, and a write must still reach the old
//! encrypted-document refusal rather than a generic or new one.

use lyra_reader_ffi::api::{ErrorSeverity, PasswordFailure};
use lyra_reader_ffi::{LyraReaderEngine, LyraReaderFfiError};
use std::fs;
use std::path::{Path, PathBuf};

fn fixture() -> PathBuf {
    Path::new(env!("CARGO_MANIFEST_DIR")).join("../../tests/fixtures/form-fields-encrypted.pdf")
}

fn password_fixture() -> PathBuf {
    Path::new(env!("CARGO_MANIFEST_DIR")).join("../../tests/fixtures/password-protected.pdf")
}

/// The public password of `password-protected.pdf`; the fixture generator prints it too.
const FIXTURE_PASSWORD: &str = "lyra-reader-test-password";

fn scratch() -> PathBuf {
    let path = std::env::temp_dir().join(format!(
        "lyra-reader-encrypted-{}-{}",
        std::process::id(),
        std::time::SystemTime::now()
            .duration_since(std::time::UNIX_EPOCH)
            .map(|duration| duration.as_nanos())
            .unwrap_or(0)
    ));
    fs::create_dir_all(&path).expect("scratch");
    path
}

fn assert_encrypted_refusal(label: &str, error: LyraReaderFfiError) {
    let message = match error {
        LyraReaderFfiError::Document { message, .. } => message,
        other => panic!("{label} gave a non-document error: {other:?}"),
    };
    let lower = message.to_ascii_lowercase();
    assert!(
        lower.contains("encrypted") || lower.contains("password"),
        "{label} must name the encryption, got: {message}"
    );
    assert!(
        !lower.contains("corrupt") && !lower.contains("not an xfa"),
        "{label} must not look like a parse/XFA error, got: {message}"
    );
    println!("{label} refused with: {message}");
}

#[test]
fn empty_password_encrypted_pdf_opens_without_a_prompt_and_keeps_its_write_refusal() {
    let file = fixture();
    assert!(file.is_file(), "the committed encrypted fixture is missing");
    let before = fs::read(&file).expect("read fixture");
    let scratch = scratch();
    let engine = LyraReaderEngine::new();

    // 1. It opens with no password prompt.
    let document = engine
        .open_document(file.to_string_lossy().into_owned(), None)
        .expect("an empty-user-password encrypted PDF opens without a prompt");
    assert_eq!(document.page_count(), 2);
    assert!(
        !document.xfa_status().is_xfa,
        "the fixture is an ordinary AcroForm PDF"
    );
    let info = document.document_info().expect("document info");
    assert!(info.is_encrypted, "the encrypted dictionary is reported");
    let summary = engine
        .probe_document(file.to_string_lossy().into_owned(), None)
        .expect("probe opens without a prompt");
    assert!(summary.is_encrypted, "probe reports the encryption");
    assert!(!summary.is_xfa);

    // 2. A write still reaches the encrypted-document refusal it had before the reporting
    //    change (the gate uses "a password was supplied", not "the file has /Encrypt").
    let destination = scratch.join("out.pdf");
    match document.save_document_properties_copy(
        destination.to_string_lossy().into_owned(),
        "Encrypted fixture".to_string(),
        String::new(),
        String::new(),
        String::new(),
    ) {
        Ok(_) => panic!("saving properties into an encrypted PDF was allowed"),
        Err(error) => assert_encrypted_refusal("save_document_properties_copy", error),
    }
    match document.extract_pages(destination.to_string_lossy().into_owned(), vec![0]) {
        Ok(_) => panic!("extracting pages from an encrypted PDF was allowed"),
        Err(error) => assert_encrypted_refusal("extract_pages", error),
    }

    // 3. The refusal did not touch the file.
    assert_eq!(
        before,
        fs::read(&file).expect("read fixture after refusals")
    );
    let _ = fs::remove_dir_all(&scratch);
}

#[test]
fn a_password_protected_pdf_reports_required_wrong_then_opens() {
    check_password_open(password_fixture());
}

/// Synthetic text-page.pdf encrypted with lopdf's test-only R5 handler and the public
/// fixture password. The /Encrypt dictionary was moved directly into the trailer before
/// saving. PDFium accepts this form even though lopdf expects an indirect reference.
#[test]
fn inline_aes256_dictionary_uses_pdfium_for_password_validation() {
    check_password_open(password_fixture().with_file_name("password-inline-aes256.pdf"));
}

fn check_password_open(file: PathBuf) {
    let before = fs::read(&file).expect("read the committed password fixture");
    let engine = LyraReaderEngine::new();
    let path = file.to_string_lossy().into_owned();

    let required = match engine.open_document(path.clone(), None) {
        Ok(_) => panic!("a password-protected PDF must not open without a password"),
        Err(error) => error,
    };
    match required {
        LyraReaderFfiError::Password {
            kind: PasswordFailure::Required,
            message,
            severity,
        } => {
            assert!(!message.is_empty());
            assert_eq!(severity, ErrorSeverity::Document);
            assert!(!message.to_ascii_lowercase().contains("incorrect"));
        }
        other => panic!("expected Password/Required, got {other:?}"),
    }
    let wrong = match engine.open_document(path.clone(), Some("wrong-password".to_string())) {
        Ok(_) => panic!("a wrong password must not open the document"),
        Err(error) => error,
    };
    match wrong {
        LyraReaderFfiError::Password {
            kind: PasswordFailure::Wrong,
            message,
            severity,
        } => {
            assert!(!message.is_empty());
            assert_eq!(severity, ErrorSeverity::Document);
        }
        other => panic!("expected Password/Wrong, got {other:?}"),
    }

    let document = engine
        .open_document(path.clone(), Some(FIXTURE_PASSWORD.to_string()))
        .expect("the correct fixture password opens the document");
    assert_eq!(document.page_count(), 1);
    assert!(
        document
            .document_info()
            .expect("document info")
            .is_encrypted
    );

    let summary = engine
        .probe_document(path, Some(FIXTURE_PASSWORD.to_string()))
        .expect("probe opens with the correct password");
    assert_eq!(summary.page_count, 1);
    assert!(summary.is_encrypted);
    let worker = document
        .reopen()
        .expect("reopen the authenticated document");
    let page = worker
        .rasterize_page(0, 1.0)
        .expect("render the first page");
    assert!(!page.pixels.is_empty());
    assert_eq!(before, fs::read(file).unwrap());
}

#[test]
fn a_missing_or_non_pdf_file_stays_a_generic_document_error() {
    let engine = LyraReaderEngine::new();
    let scratch = scratch();
    let broken = scratch.join("broken.pdf");
    fs::write(&broken, b"this is not a PDF").expect("write broken fixture");
    for (label, path) in [
        ("missing", scratch.join("missing.pdf")),
        ("non-PDF", broken.clone()),
    ] {
        let error = match engine.open_document(path.to_string_lossy().into_owned(), None) {
            Ok(_) => panic!("{label} must not open"),
            Err(error) => error,
        };
        match error {
            LyraReaderFfiError::Document { .. } | LyraReaderFfiError::Backend { .. } => {}
            other => panic!("{label} must stay a generic open failure, got {other:?}"),
        }
    }
    let _ = fs::remove_dir_all(&scratch);
}

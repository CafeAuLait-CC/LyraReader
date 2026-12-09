//! Platform file I/O for recoverable reader state; identity comes from the shared engine.
use lyra_reader_ffi::api::{DocumentIdentityRecord, document_identity_for_path};
use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};
use std::{
    fs,
    io::{Read, Write},
    path::{Path, PathBuf},
};

const CARRIED_FILES: &[&str] = &[
    "annotations.json",
    "changes.json",
    "source.json",
    "translations.json",
    "summaries.json",
    "document-knowledge-v1.json",
    "region-conversations-v1.json",
    crate::reading_history::WORKSPACE_FILE,
    crate::analysis_cache::FILE,
];

#[derive(Clone)]
pub(super) struct DocumentCache {
    pub root: PathBuf,
    pub document: PathBuf,
    pub directory: PathBuf,
    identity: Option<DocumentIdentityRecord>,
    recovery_error: Option<String>,
    pub preserved_version: Option<PathBuf>,
}

// Compatible with DocumentEditCache.SourceStamp. Modification dates are intentionally
// ignored: touching unchanged bytes does not invalidate an editing session.
#[derive(Serialize, Deserialize)]
struct SourceStamp {
    size: u64,
    sha256: String,
}

pub(super) fn default_root() -> Result<PathBuf, String> {
    if let Some(value) =
        std::env::var_os("LYRA_READER_DOCUMENT_CACHE_DIR").filter(|s| !s.is_empty())
    {
        let root = PathBuf::from(value);
        return root
            .is_absolute()
            .then_some(root)
            .ok_or_else(|| "The document cache override must be an absolute path".into());
    }
    #[cfg(target_os = "windows")]
    let base = std::env::var_os("LOCALAPPDATA").map(PathBuf::from);
    #[cfg(target_os = "macos")]
    let base = std::env::var_os("HOME").map(|p| PathBuf::from(p).join("Library/Caches"));
    #[cfg(not(any(target_os = "windows", target_os = "macos")))]
    let base = std::env::var_os("XDG_CACHE_HOME")
        .map(PathBuf::from)
        .filter(|p| p.is_absolute())
        .or_else(|| std::env::var_os("HOME").map(|p| PathBuf::from(p).join(".cache")));
    base.filter(|p| p.is_absolute())
        .map(|p| p.join("LyraReader/Documents"))
        .ok_or_else(|| "The platform document cache location is unavailable".into())
}

fn canonical_path(path: &Path) -> Result<PathBuf, String> {
    match path.canonicalize() {
        Ok(path) => Ok(path),
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => {
            // Save As may reserve a destination before its PDF exists.
            let parent = path
                .parent()
                .filter(|p| !p.as_os_str().is_empty())
                .unwrap_or(Path::new("."));
            Ok(parent
                .canonicalize()
                .map_err(|e| e.to_string())?
                .join(path.file_name().ok_or("Missing document filename")?))
        }
        Err(e) => Err(e.to_string()),
    }
}

pub(super) fn legacy_key(path: &Path) -> String {
    Sha256::digest(path.to_string_lossy().as_bytes())
        .iter()
        .map(|b| format!("{b:02x}"))
        .collect()
}

pub(super) fn private_directory(path: &Path) -> Result<(), String> {
    let mut options = fs::DirBuilder::new();
    options.recursive(true);
    #[cfg(unix)]
    {
        use std::os::unix::fs::DirBuilderExt;
        options.mode(0o700);
    }
    options.create(path).map_err(|e| e.to_string())
}

pub(super) fn read_optional(path: &Path) -> Result<Option<Vec<u8>>, String> {
    read_optional_bounded(path, 64 * 1024 * 1024)
}
pub(super) fn read_optional_bounded(path: &Path, limit: u64) -> Result<Option<Vec<u8>>, String> {
    let file = match fs::File::open(path) {
        Ok(file) => file,
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => return Ok(None),
        Err(e) => return Err(e.to_string()),
    };
    let maximum = limit.checked_add(1).ok_or("Invalid cache read limit")?;
    let oversized = || {
        format!(
            "A document cache file exceeds the {} MiB read limit; its data was kept",
            limit / (1024 * 1024)
        )
    };
    if file.metadata().map_err(|e| e.to_string())?.len() > limit {
        return Err(oversized());
    }
    // The actual read is bounded too, in case another process grows the file after metadata.
    let mut bytes = Vec::new();
    file.take(maximum)
        .read_to_end(&mut bytes)
        .map_err(|e| e.to_string())?;
    if bytes.len() as u64 > limit {
        return Err(oversized());
    }
    Ok(Some(bytes))
}

pub(super) fn atomic_write(path: &Path, bytes: &[u8]) -> Result<(), String> {
    let parent = path.parent().ok_or("Cache file has no parent directory")?;
    private_directory(parent)?;
    let temporary = parent.join(format!(".lyra-cache-{}.tmp", crate::marks::uuid()?));
    let result = (|| {
        let mut options = fs::OpenOptions::new();
        options.write(true).create_new(true);
        #[cfg(unix)]
        {
            use std::os::unix::fs::OpenOptionsExt;
            options.mode(0o600);
        }
        let mut file = options.open(&temporary).map_err(|e| e.to_string())?;
        file.write_all(bytes)
            .and_then(|_| file.sync_all())
            .map_err(|e| e.to_string())?;
        if fs::read(&temporary).map_err(|e| e.to_string())? != bytes {
            return Err("Document cache verification failed".to_string());
        }
        fs::rename(&temporary, path).map_err(|e| e.to_string())?;
        #[cfg(unix)]
        fs::File::open(parent)
            .and_then(|f| f.sync_all())
            .map_err(|e| e.to_string())?;
        Ok(())
    })();
    if result.is_err() {
        // Only this operation's randomly named temporary file is disposable.
        let _ = fs::remove_file(&temporary);
    }
    result
}

pub(super) fn lock_translation_cache(directory: &Path) -> Result<fs::File, String> {
    lock_ai_cache(
        directory,
        ".translations.lock",
        "Another window is saving translations",
    )
}

/// Summary generation and identity migration share the same short advisory write lease.
pub(super) fn lock_summary_cache(directory: &Path) -> Result<fs::File, String> {
    lock_ai_cache(
        directory,
        ".summaries.lock",
        "Another window is saving summaries",
    )
}

fn lock_ai_cache(directory: &Path, name: &str, busy: &str) -> Result<fs::File, String> {
    let mut options = fs::OpenOptions::new();
    options.create(true).truncate(false).read(true).write(true);
    #[cfg(unix)]
    {
        use std::os::unix::fs::OpenOptionsExt;
        options.mode(0o600);
    }
    let lock = options
        .open(directory.join(name))
        .map_err(|e| e.to_string())?;
    fs2::FileExt::try_lock_exclusive(&lock)
        .map_err(|e| format!("{busy}. The original cache was kept: {e}"))?;
    Ok(lock)
}

pub(super) fn lock_reading_workspace(directory: &Path) -> Result<fs::File, String> {
    lock_ai_cache(
        directory,
        ".ai-reading-workspace.lock",
        "Another window is saving the AI reading workspace",
    )
}

pub(super) fn lock_understanding_cache(directory: &Path) -> Result<fs::File, String> {
    lock_ai_cache(
        directory,
        ".document-understanding.lock",
        "Another window is saving document understanding",
    )
}

pub(super) fn lock_analysis_run(directory: &Path) -> Result<fs::File, String> {
    // Long network requests coordinate with one another without taking the short
    // cache-publication lock that a PDF save or identity migration may need.
    lock_ai_cache(
        directory,
        ".document-analysis.inflight.lock",
        "Another task is already reading this PDF",
    )
}

fn lock_carried_cache(directory: &Path, name: &str) -> Result<Option<fs::File>, String> {
    match name {
        "summaries.json" => lock_summary_cache(directory).map(Some),
        "translations.json" => lock_translation_cache(directory).map(Some),
        crate::reading_history::WORKSPACE_FILE => lock_reading_workspace(directory).map(Some),
        crate::analysis_cache::FILE => lock_understanding_cache(directory).map(Some),
        _ => Ok(None),
    }
}

impl DocumentCache {
    /// The source identity retained across private editing revisions, without reopening it.
    pub fn document_id(&self) -> Option<&str> {
        self.identity
            .as_ref()
            .map(|identity| identity.document_id.as_str())
    }
    /// The source's full engine identity (canonical path, digests), for identity-keyed
    /// shell state such as the saved reading position.
    pub fn document_identity(&self) -> Option<&DocumentIdentityRecord> {
        self.identity.as_ref()
    }
    pub fn open(document: &Path, root: &Path) -> Result<Self, String> {
        Self::open_with_identity(document, root, None)
    }

    pub fn open_with_identity(
        document: &Path,
        root: &Path,
        identity: Option<DocumentIdentityRecord>,
    ) -> Result<Self, String> {
        let document = canonical_path(document)?;
        let identity = if identity.is_some() {
            identity
        } else {
            match fs::metadata(&document) {
                Ok(_) => Some(
                    document_identity_for_path(document.to_string_lossy().into_owned())
                        .map_err(|e| e.to_string())?,
                ),
                Err(e) if e.kind() == std::io::ErrorKind::NotFound => None,
                Err(e) => return Err(e.to_string()),
            }
        };
        let legacy = legacy_key(&document);
        let key = identity
            .as_ref()
            .map(|i| i.document_id.clone())
            .unwrap_or_else(|| legacy.clone());
        let mut result = Self {
            root: root.to_path_buf(),
            document,
            directory: root.join(&key),
            identity,
            recovery_error: None,
            preserved_version: None,
        };
        private_directory(&result.directory)?;
        if let Some(identity) = &result.identity {
            // A historical per-path pointer is not evidence that two PDFs own the
            // same drafts. Keep it intact for recovery, but never follow it on open.
            // Older builds also copied stale records into today's identity directory.
            // A decoded, different digest proves those bytes belong to another version.
            if let Some(bytes) = read_optional(&result.directory.join("source.json"))? {
                // An unreadable stamp cannot prove a different owner. Keep readable
                // records in place; opened_source_status reports the damage and blocks writes.
                if serde_json::from_slice::<SourceStamp>(&bytes).is_ok_and(|stamp| {
                    stamp.sha256.len() == 64
                        && stamp.sha256.as_bytes().iter().all(u8::is_ascii_hexdigit)
                        && stamp.sha256 != identity.sha256
                }) {
                    let _lease = lock_ai_cache(
                        root,
                        &format!(".{key}.isolate.lock"),
                        "Another window is isolating the previous PDF cache",
                    )?;
                    let current = read_optional(&result.directory.join("source.json"))?;
                    if current.as_deref() == Some(bytes.as_slice()) {
                        let _writers = CARRIED_FILES
                            .iter()
                            .map(|name| lock_carried_cache(&result.directory, name))
                            .collect::<Result<Vec<_>, _>>()?;
                        let backup =
                            root.join(format!("previous-version-{}-{key}", crate::marks::uuid()?));
                        fs::rename(&result.directory, &backup).map_err(|e| {
                            format!("Could not preserve the previous PDF cache: {e}")
                        })?;
                        result.preserved_version = Some(backup);
                        #[cfg(unix)]
                        fs::File::open(root).and_then(|file|file.sync_all()).map_err(|e|format!("Previous PDF recovery data was preserved, but its directory could not be synchronized: {e}"))?;
                        private_directory(&result.directory)?;
                    }
                }
            }
            result.recovery_error = result.import_legacy(&legacy, &key)?;
            if read_optional(&result.directory.join("source.json"))?.is_none() {
                result.record_source()?;
            }
        }
        Ok(result)
    }

    fn import_legacy(&self, legacy: &str, key: &str) -> Result<Option<String>, String> {
        let directory = self.root.join(legacy);
        if directory == self.directory || !directory.exists() {
            return Ok(None);
        }
        let _lease = lock_ai_cache(
            &self.root,
            &format!(".{legacy}.legacy.lock"),
            "Another window is migrating the legacy PDF cache",
        )?;
        let owner = self.root.join(format!("{legacy}.legacy-owner"));
        if let Some(bytes) = read_optional(&owner)? {
            if bytes.len() != 64 || !bytes.iter().all(u8::is_ascii_hexdigit) {
                return Err("The legacy PDF cache owner is damaged; its files were kept".into());
            }
            if bytes != key.as_bytes() {
                return Ok(None);
            }
        } else {
            if let Some(bytes) = read_optional(&directory.join("source.json"))? {
                let stamp: SourceStamp = serde_json::from_slice(&bytes).map_err(|e| {
                    format!(
                        "The legacy PDF source stamp could not be read; its files were kept: {e}"
                    )
                })?;
                if !self
                    .identity
                    .as_ref()
                    .is_some_and(|i| i.sha256 == stamp.sha256)
                {
                    return Ok(None);
                }
            }
            // Claim before copying. An interrupted import can resume for this identity,
            // while another PDF at the same path cannot inherit an unbound legacy cache.
            atomic_write(&owner, key.as_bytes())?;
        }
        self.copy_missing(&directory)
    }

    fn copy_missing(&self, previous: &Path) -> Result<Option<String>, String> {
        if previous == self.directory || !previous.exists() {
            return Ok(None);
        }
        for name in CARRIED_FILES {
            let destination = self.directory.join(name);
            if !destination.exists()
                && let Some(bytes) = read_optional(&previous.join(name))?
            {
                let _cache_lease = lock_carried_cache(&self.directory, name)?;
                // A cooperating writer may have published while this migration acquired its lease.
                if !destination.exists() {
                    atomic_write(&destination, &bytes)?;
                }
            }
        }
        Ok(previous.join("session.json").exists().then(||
            "A previous cached page-editing session needs recovery before PDF writes can continue. Its files and identity pointer were kept.".to_string()))
    }

    pub fn annotations(&self) -> PathBuf {
        self.directory.join("annotations.json")
    }

    pub fn validate_source(&self) -> Result<(), String> {
        self.validate_recovery()?;
        self.validate_pdf_source()
    }
    pub fn validate_pdf_source(&self) -> Result<(), String> {
        if read_optional(&self.directory.join("source.json"))?.is_none() {
            return Ok(());
        }
        let current = document_identity_for_path(self.document.to_string_lossy().into_owned())
            .map_err(|e| e.to_string())?;
        self.compare_source(&current)
    }

    pub fn opened_source_status(&self) -> Result<(), String> {
        self.validate_recovery()?;
        self.validate_opened_pdf_source()
    }
    /// Cache-only writes belong to opened bytes, even after the public PDF changes.
    /// Actual PDF replacement must continue to use validate_pdf_source instead.
    pub fn validate_opened_pdf_source(&self) -> Result<(), String> {
        match &self.identity {
            Some(identity) => self.compare_source(identity),
            None => Ok(()),
        }
    }

    pub(super) fn validate_recovery(&self) -> Result<(), String> {
        if let Some(error) = &self.recovery_error {
            return Err(error.clone());
        }
        if self.directory.join("session.json").exists() {
            return Err("A cached page-editing session needs recovery before PDF writes can continue. Its files were kept.".into());
        }
        Ok(())
    }

    fn compare_source(&self, current: &DocumentIdentityRecord) -> Result<(), String> {
        let Some(bytes) = read_optional(&self.directory.join("source.json"))? else {
            return Ok(());
        };
        let expected: SourceStamp = serde_json::from_slice(&bytes)
            .map_err(|e| format!("The PDF's saved source stamp could not be read: {e}"))?;
        // Historical URL metadata sometimes retained a pre-save size; the digest
        // describes the bytes and is authoritative for old and current stamps.
        if expected.sha256 != current.sha256 {
            return Err("The PDF changed outside LyraReader. Its cached annotations were kept; restore the recorded PDF or back up recovery data before starting fresh.".into());
        }
        Ok(())
    }

    fn record_source(&self) -> Result<(), String> {
        if let Some(identity) = &self.identity {
            let bytes = serde_json::to_vec(&SourceStamp {
                size: identity.size,
                sha256: identity.sha256.clone(),
            })
            .map_err(|e| e.to_string())?;
            atomic_write(&self.directory.join("source.json"), &bytes)?;
        }
        Ok(())
    }

    /// A successful in-place write changes DocumentId. Carry the cleaned state while
    /// preserving the previous directory, and stamp the verified new PDF last.
    pub fn after_save(&self) -> Result<Self, String> {
        let next = Self::open(&self.document, &self.root)?;
        if next.directory != self.directory {
            for name in CARRIED_FILES.iter().filter(|n| **n != "source.json") {
                if let Some(bytes) = read_optional(&self.directory.join(name))? {
                    let destination = next.directory.join(name);
                    let _cache_lease = lock_carried_cache(&next.directory, name)?;
                    let conflict = match *name {
                        "summaries.json" => Some(
                            "The PDF was saved, but destination summaries differ. Both cache versions were kept",
                        ),
                        "translations.json" => Some(
                            "The PDF was saved, but destination translations differ. Both cache versions were kept",
                        ),
                        "region-conversations-v1.json" => Some(
                            "The PDF was saved, but destination reading notes differ. Both cache versions were kept",
                        ),
                        "document-knowledge-v1.json" => Some(
                            "The PDF was saved, but destination document reading differs. Both cache versions were kept",
                        ),
                        crate::reading_history::WORKSPACE_FILE => Some(
                            "The PDF was saved, but destination AI reading history differs. Both cache versions were kept",
                        ),
                        crate::analysis_cache::FILE => Some(
                            "The PDF was saved, but destination document understanding differs. Both cache versions were kept",
                        ),
                        _ => None,
                    };
                    if let Some(message) = conflict
                        && read_optional(&destination)?
                            .as_ref()
                            .is_some_and(|existing| existing != &bytes)
                    {
                        return Err(message.into());
                    }
                    atomic_write(&destination, &bytes)?;
                }
            }
        }
        next.record_source()?;
        Ok(next)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    struct Fixture(PathBuf);
    impl Fixture {
        fn new() -> Self {
            let root = std::env::temp_dir().join(format!(
                "lyra-cache-carry-{}",
                crate::marks::uuid().unwrap()
            ));
            fs::create_dir(&root).unwrap();
            fs::copy(
                Path::new(env!("CARGO_MANIFEST_DIR")).join("../../tests/fixtures/text-page.pdf"),
                root.join("synthetic.pdf"),
            )
            .unwrap();
            Self(root)
        }
        fn caches(&self, name: &str) -> (DocumentCache, DocumentCache, Vec<u8>) {
            let path = self.0.join("synthetic.pdf");
            let cache = DocumentCache::open(&path, &self.0.join("cache")).unwrap();
            fs::write(
                cache.directory.join(name),
                b"original exact opaque cache bytes",
            )
            .unwrap();
            let mut saved = fs::read(&path).unwrap();
            saved.extend_from_slice(b"\n% synthetic saved revision\n");
            fs::write(&path, &saved).unwrap();
            let destination = DocumentCache::open(&path, &cache.root).unwrap();
            assert_ne!(cache.directory, destination.directory);
            // Model a separately populated destination, rather than relying on the
            // retired automatic cross-version adoption to create this test conflict.
            fs::write(
                destination.directory.join(name),
                b"original exact opaque cache bytes",
            )
            .unwrap();
            (cache, destination, saved)
        }
    }
    impl Drop for Fixture {
        fn drop(&mut self) {
            // Only this test's newly created, uniquely named temporary directory is removed.
            let _ = fs::remove_dir_all(&self.0);
        }
    }

    fn assert_conflict_is_preserved(name: &str, message: &str) {
        let fixture = Fixture::new();
        let (cache, next, saved) = fixture.caches(name);
        let original = fs::read(cache.directory.join(name)).unwrap();
        let destination = next.directory.join(name);
        let foreign = br#"{ "entries": [{"unknown":1e-07,"text":"destination / unchanged"}] }"#;
        fs::write(&destination, foreign).unwrap();
        let result = cache.after_save();
        assert_eq!(fs::read(&destination).unwrap(), foreign);
        assert_eq!(fs::read(cache.directory.join(name)).unwrap(), original);
        assert_eq!(fs::read(&cache.document).unwrap(), saved);
        assert!(
            result
                .err()
                .expect("A differing destination must be reported after the PDF save")
                .contains(message)
        );
    }

    #[test]
    fn replacement_never_adopts_the_previous_identity_or_its_recovery_files() {
        let f = Fixture::new();
        let path = f.0.join("synthetic.pdf");
        let root = f.0.join("cache");
        let old = DocumentCache::open(&path, &root).unwrap();
        for name in CARRIED_FILES.iter().filter(|n| **n != "source.json") {
            fs::write(old.directory.join(name), b"old version bytes").unwrap();
        }
        fs::write(old.directory.join("session.json"), b"old recovery").unwrap();
        let pointer = root.join(format!(
            "{}.identity",
            legacy_key(&path.canonicalize().unwrap())
        ));
        fs::write(&pointer, old.document_id().unwrap()).unwrap();
        fs::write(
            &path,
            fs::read(
                Path::new(env!("CARGO_MANIFEST_DIR"))
                    .join("../../tests/fixtures/form-text-pages.pdf"),
            )
            .unwrap(),
        )
        .unwrap();
        let next = DocumentCache::open(&path, &root).unwrap();
        assert_ne!(next.directory, old.directory);
        assert!(next.recovery_error.is_none());
        for name in CARRIED_FILES.iter().filter(|n| **n != "source.json") {
            assert!(!next.directory.join(name).exists());
            assert_eq!(
                fs::read(old.directory.join(name)).unwrap(),
                b"old version bytes"
            );
        }
        assert_eq!(
            fs::read(old.directory.join("session.json")).unwrap(),
            b"old recovery"
        );
        assert_eq!(
            fs::read(&pointer).unwrap(),
            old.document_id().unwrap().as_bytes()
        );
        next.validate_source().unwrap();
    }
    #[test]
    fn contaminated_identity_is_preserved_whole_before_a_fresh_cache_is_opened() {
        let f = Fixture::new();
        let path = f.0.join("synthetic.pdf");
        let root = f.0.join("cache");
        let old = DocumentCache::open(&path, &root).unwrap();
        fs::write(
            old.directory.join("source.json"),
            serde_json::to_vec(&SourceStamp {
                size: 9,
                sha256: Sha256::digest(b"other synthetic version")
                    .iter()
                    .map(|byte| format!("{byte:02x}"))
                    .collect(),
            })
            .unwrap(),
        )
        .unwrap();
        let opaque = br#"[{"unknown":1e-07,"opaque":"exact bytes"}]"#;
        fs::write(old.directory.join("annotations.json"), opaque).unwrap();
        fs::write(
            old.directory.join("future-cache.bin"),
            b"future unknown bytes",
        )
        .unwrap();
        let next = DocumentCache::open(&path, &root).unwrap();
        next.validate_source().unwrap();
        assert!(!next.annotations().exists());
        let saved = fs::read_dir(&root)
            .unwrap()
            .map(|e| e.unwrap().path())
            .find(|p| {
                p.file_name()
                    .unwrap()
                    .to_string_lossy()
                    .starts_with("previous-version-")
            })
            .unwrap();
        assert_eq!(fs::read(saved.join("annotations.json")).unwrap(), opaque);
        assert_eq!(
            fs::read(saved.join("future-cache.bin")).unwrap(),
            b"future unknown bytes"
        );
    }
    #[test]
    fn legacy_cache_has_one_content_owner_and_never_crosses_a_replacement() {
        let f = Fixture::new();
        let path = f.0.join("synthetic.pdf");
        let root = f.0.join("cache");
        fs::create_dir(&root).unwrap();
        let legacy = root.join(legacy_key(&path.canonicalize().unwrap()));
        fs::create_dir(&legacy).unwrap();
        fs::write(legacy.join("annotations.json"), b"legacy bytes").unwrap();
        let first = DocumentCache::open(&path, &root).unwrap();
        assert_eq!(fs::read(first.annotations()).unwrap(), b"legacy bytes");
        let mut replacement = fs::read(&path).unwrap();
        replacement.extend_from_slice(b"\n% new version\n");
        fs::write(&path, replacement).unwrap();
        let second = DocumentCache::open(&path, &root).unwrap();
        assert!(!second.annotations().exists());
        assert_eq!(
            fs::read(legacy.join("annotations.json")).unwrap(),
            b"legacy bytes"
        );
    }
    #[test]
    fn digest_wins_over_a_historical_cached_size_without_hiding_corruption() {
        let f = Fixture::new();
        let path = f.0.join("synthetic.pdf");
        let root = f.0.join("cache");
        let old = DocumentCache::open(&path, &root).unwrap();
        let p = old.directory.join("source.json");
        let mut stamp: SourceStamp = serde_json::from_slice(&fs::read(&p).unwrap()).unwrap();
        stamp.size += 999;
        fs::write(&p, serde_json::to_vec(&stamp).unwrap()).unwrap();
        DocumentCache::open(&path, &root)
            .unwrap()
            .validate_source()
            .unwrap();
        fs::write(old.annotations(), b"readable recovery rows").unwrap();
        for corrupt in [
            b"damaged stamp".as_slice(),
            br#"{"size":1,"sha256":"not-a-digest"}"#,
        ] {
            fs::write(&p, corrupt).unwrap();
            let kept = DocumentCache::open(&path, &root).unwrap();
            assert!(kept.opened_source_status().is_err());
            assert!(kept.preserved_version.is_none());
            assert_eq!(fs::read(&p).unwrap(), corrupt);
            assert_eq!(
                fs::read(kept.annotations()).unwrap(),
                b"readable recovery rows"
            );
        }
    }
    #[test]
    fn save_migration_retains_existing_destination_summaries() {
        assert_conflict_is_preserved("summaries.json", "destination summaries differ");
    }
    #[test]
    fn save_migration_retains_existing_destination_translations() {
        assert_conflict_is_preserved("translations.json", "destination translations differ");
    }
    #[test]
    fn save_migration_respects_an_active_summary_writer_lease() {
        let fixture = Fixture::new();
        let (cache, next, saved) = fixture.caches("summaries.json");
        let before = fs::read(next.directory.join("summaries.json")).unwrap();
        let _lease = lock_summary_cache(&next.directory).unwrap();
        assert!(
            cache
                .after_save()
                .err()
                .expect("Migration must respect the active writer")
                .contains("Another window")
        );
        assert_eq!(
            fs::read(next.directory.join("summaries.json")).unwrap(),
            before
        );
        assert_eq!(
            fs::read(cache.directory.join("summaries.json")).unwrap(),
            before
        );
        assert_eq!(fs::read(&cache.document).unwrap(), saved);
    }
    #[test]
    fn save_migration_accepts_identical_or_missing_derived_ai_caches() {
        for name in [
            "summaries.json",
            "translations.json",
            "document-knowledge-v1.json",
            "region-conversations-v1.json",
        ] {
            for missing in [false, true] {
                let fixture = Fixture::new();
                let (cache, destination, saved) = fixture.caches(name);
                let original = fs::read(cache.directory.join(name)).unwrap();
                if missing {
                    fs::remove_file(destination.directory.join(name)).unwrap();
                }
                let next = cache.after_save().unwrap();
                assert_eq!(next.directory, destination.directory);
                assert_eq!(fs::read(next.directory.join(name)).unwrap(), original);
                assert_eq!(fs::read(cache.directory.join(name)).unwrap(), original);
                assert_eq!(fs::read(&cache.document).unwrap(), saved);
                next.validate_pdf_source().unwrap();
            }
        }
    }
}

//! An opened PDF owns immutable source bytes, even if another application overwrites its path.

use std::io;
use std::path::{Path, PathBuf};

pub(crate) struct DocumentSource {
    path: PathBuf,
    _directory: tempfile::TempDir,
}

impl DocumentSource {
    pub(crate) fn capture(source: &Path) -> io::Result<Self> {
        let directory = tempfile::Builder::new()
            .prefix("lyra-reader-source-")
            .tempdir()?;
        let path = directory.path().join("document.pdf");
        std::fs::copy(source, &path)?;
        Ok(Self {
            path,
            _directory: directory,
        })
    }

    pub(crate) fn path(&self) -> &Path {
        &self.path
    }
}

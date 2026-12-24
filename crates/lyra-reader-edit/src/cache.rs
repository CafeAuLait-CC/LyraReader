//! Shared location and directory permissions for cached document edits and recovery copies.
use std::fs;
use std::path::{Path, PathBuf};

pub fn default_root() -> Result<PathBuf, String> {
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

pub fn private_directory(path: &Path) -> Result<(), String> {
    let mut options = fs::DirBuilder::new();
    options.recursive(true);
    #[cfg(unix)]
    {
        use std::os::unix::fs::DirBuilderExt;
        options.mode(0o700);
    }
    options.create(path).map_err(|e| e.to_string())
}

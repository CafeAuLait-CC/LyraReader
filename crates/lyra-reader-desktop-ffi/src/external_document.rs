//! Platform file observation; content identity and opened bytes come from the shared engine.
use lyra_reader_ffi::api::document_identity_for_path;
use serde_json::{Value, json};
use std::{fs, path::Path, time::SystemTime};

#[derive(PartialEq, Eq)]
struct Stamp {
    size: u64,
    modified: Option<SystemTime>,
    created: Option<SystemTime>,
    #[cfg(unix)]
    inode: u64,
}
fn stamp(path: &Path) -> Result<Option<Stamp>, String> {
    let metadata = match fs::metadata(path) {
        Ok(value) => value,
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => return Ok(None),
        Err(e) => return Err(format!("Could not check the updated PDF: {e}")),
    };
    #[cfg(unix)]
    use std::os::unix::fs::MetadataExt;
    Ok(Some(Stamp {
        size: metadata.len(),
        modified: metadata.modified().ok(),
        created: metadata.created().ok(),
        #[cfg(unix)]
        inode: metadata.ino(),
    }))
}
#[derive(Default)]
pub(super) struct Monitor {
    opened: String,
    candidate: Option<Stamp>,
    checked: Option<Stamp>,
    identity: Option<String>,
    notified: Option<String>,
}
impl Monitor {
    pub fn acknowledge(&mut self, identity: &str) -> Result<Value, String> {
        if self.identity.as_deref() != Some(identity) {
            return Err("The observed PDF version changed before notification".into());
        }
        self.notified = Some(identity.into());
        Ok(json!({"acknowledged":true}))
    }
    fn response(&self, force: bool) -> Value {
        json!({"changed":self.identity.as_deref().is_some_and(|i| i!=self.opened && (force || self.notified.as_deref()!=Some(i))),"identity":self.identity})
    }
    pub fn check(&mut self, path: &Path, opened: &str, force: bool) -> Result<Value, String> {
        if self.opened != opened {
            *self = Self {
                opened: opened.into(),
                ..Self::default()
            };
        }
        let Some(current) = stamp(path)? else {
            self.candidate = None;
            return Ok(json!({"changed":false,"missing":true}));
        };
        if !force && self.candidate.as_ref() != Some(&current) {
            self.candidate = Some(current);
            return Ok(json!({"changed":false}));
        }
        if !force && self.checked.as_ref() == Some(&current) {
            return Ok(self.response(false));
        }
        let identity = document_identity_for_path(path.to_string_lossy().into_owned())
            .map_err(|e| e.to_string())?;
        if stamp(path)?.as_ref() != Some(&current) {
            self.candidate = None;
            return Ok(json!({"changed":false}));
        }
        self.checked = Some(current);
        self.identity = Some(identity.document_id);
        // Only the UI that actually presents the result acknowledges it. A late
        // result discarded during a tab switch must remain observable next time.
        Ok(self.response(force))
    }
}

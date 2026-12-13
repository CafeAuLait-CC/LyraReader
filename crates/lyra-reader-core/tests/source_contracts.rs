//! Repository-wide greps that are part of the error/lock policy.
//!
//! These are deliberately source checks, not runtime checks: the decision is "this spelling no
//! longer exists outside the one helper", and a compile-time-shaped assertion is the honest way
//! to keep a future call site from reintroducing it. Paths are resolved from this crate, so the
//! test works from any checkout.

use std::collections::BTreeMap;
use std::path::{Path, PathBuf};

fn workspace_root() -> PathBuf {
    Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("../..")
        .canonicalize()
        .expect("workspace root")
}

fn rust_sources() -> Vec<PathBuf> {
    fn walk(directory: &Path, out: &mut Vec<PathBuf>) {
        let Ok(entries) = std::fs::read_dir(directory) else {
            return;
        };
        for entry in entries.flatten() {
            let path = entry.path();
            if path.is_dir() {
                walk(&path, out);
            } else if path.extension().is_some_and(|extension| extension == "rs") {
                out.push(path);
            }
        }
    }
    let mut sources = Vec::new();
    walk(&workspace_root().join("crates"), &mut sources);
    sources
}

/// The one place `unwrap_or(u32::MAX)` may appear: the saturation helper itself.
#[test]
fn saturation_has_one_spelling() {
    let allowed = workspace_root().join("crates/lyra-reader-core/src/validation.rs");
    let mut offenders = Vec::new();
    for path in rust_sources() {
        if path == allowed || path.ends_with("source_contracts.rs") {
            continue;
        }
        let source = std::fs::read_to_string(&path).expect("read source");
        if source.contains("unwrap_or(u32::MAX)") {
            offenders.push(path);
        }
    }
    assert!(
        offenders.is_empty(),
        "use lyra_reader_core::saturating_u32 instead of a local unwrap_or(u32::MAX): {offenders:#?}"
    );
}

/// `localization_key`, `ErrorCode::Cancelled` and `ErrorCode::NotReady` are gone.
#[test]
fn deleted_error_items_stay_deleted() {
    let localization_key = concat!("localization", "_key");
    let cancelled = concat!("ErrorCode", "::Cancelled");
    let not_ready = concat!("ErrorCode", "::NotReady");
    let mut offenders = Vec::new();
    for path in rust_sources() {
        if path.ends_with("source_contracts.rs") {
            continue;
        }
        let source = std::fs::read_to_string(&path).expect("read source");
        for (needle, allow_ai_prefix) in [
            (localization_key, false),
            (cancelled, true),
            (not_ready, true),
        ] {
            for (index, _) in source.match_indices(needle) {
                // `AiErrorCode::Cancelled` is a different enum and stays.
                if allow_ai_prefix && source[..index].ends_with("Ai") {
                    continue;
                }
                offenders.push(format!("{}: {needle}", path.display()));
            }
        }
    }
    assert!(
        offenders.is_empty(),
        "deleted error items must not return without a caller: {offenders:#?}"
    );
}

// ---------------------------------------------------------------------------
// Lock poisoning: line-anchored exemptions
// ---------------------------------------------------------------------------
//
// `docs/24` A7/P1-25: the old contract allowlisted three whole files and matched only the
// `poisoned.into_inner` spelling, so a new site anywhere in those files passed, and
// `PoisonError::into_inner` (including the `std::sync::` form) was invisible.
//
// The contract is now per acquisition: every call that ignores a poisoned lock must carry
// `// poison-exempt: <reason>` on the line immediately before the `into_inner` expression, and
// the exact number of acquisitions per file is pinned. Adding an unmarked site, or copying a
// marker to a new site without updating the pinned counts, fails.
//
// Not every policy-consistent acquisition has a spelling this scan can see:
//
// * `lock().map_err(...)` is the fail-fast policy (poison becomes a typed error), so it needs
//   no exemption; its direct call sites are counted anyway, so a new one is visible.
// * `if let Ok(guard) = cache.lock()`, `.lock().ok()` and a `match` whose `Err(_)` arm returns
//   are cache-miss sites: they ignore poison by falling through to the empty/rebuildable
//   state, which is the same policy as the caches above. Their spelling is shared with every
//   unrelated `if let Ok(...)` in the workspace, so a line marker is not meaningful. Instead
//   `CACHE_MISS_SITES` lists the exact per-file/kind counts: a new one changes a count and
//   fails this contract. If that list grows, the next step is to route them through one
//   `try_lock` helper and keep this spelling confined to that helper.

/// The marker that says, on the preceding line, why ignoring a poisoned lock is safe here.
const POISON_EXEMPT_MARKER: &str = "// poison-exempt:";

/// The reviewed code sites that deliberately ignore a poisoned lock, with the exact number of
/// ignoring acquisitions in each file.
///
/// `docs/24` A7 counted 13 production sites; the Linux branch's bounded AI event queue then
/// consolidated its two append/drain exemptions into one `events()` helper, and the document-wide
/// running-margin cache added three more (pure cache; a poisoned guard only costs the documented
/// fallback), so the reviewed total is 15.
const POISON_EXEMPT_SITES: &[(&str, usize)] = &[
    // Page-text/selection and AI-text caches, the document-wide running-margin model and the
    // append-only AI event queue: immutable entries or independent records, so a poisoned guard
    // can only cost a miss, a rebuild or a retry.
    ("crates/lyra-reader-ffi/src/api.rs", 10),
    // The "this endpoint rejected stream_options" cache: retrying without the field is safe.
    ("crates/lyra-reader-ai/src/openai.rs", 2),
    // Back/Forward stacks: disposable value records; an empty history is a defined state.
    ("crates/lyra-reader-ffi/src/navigation.rs", 1),
    // `lock_for_cleanup`: destructor-only release of a PDFium handle; no data is trusted.
    ("crates/lyra-reader-core/src/sync.rs", 1),
    // Debug-only test hook that deliberately poisons the PDFium lock.
    ("crates/lyra-reader-pdfium/src/backend.rs", 1),
];

/// Cache-miss acquisitions that ignore poison without an `into_inner` spelling.
///
/// Listed instead of marker-exempt because the spelling is not distinguishable from unrelated
/// `if let Ok(...)` calls; see the section comment above.
const CACHE_MISS_SITES: &[(&str, &str, usize)] = &[
    (
        "crates/lyra-reader-ffi/src/api.rs",
        "if let Ok(...lock())",
        28,
    ),
    ("crates/lyra-reader-ffi/src/api.rs", ".lock().ok()", 5),
    ("crates/lyra-reader-ffi/src/api.rs", "match ... Err(_)", 2),
    // Linux desktop transport (workspace member added after the original audit): cache-miss
    // fallbacks are listed here so a new one still changes a reviewed count.
    (
        "crates/lyra-reader-desktop-ffi/src/chatgpt_auth.rs",
        "if let Ok(...lock())",
        1,
    ),
    (
        "crates/lyra-reader-desktop-ffi/src/document.rs",
        "if let Ok(...lock())",
        2,
    ),
    (
        "crates/lyra-reader-desktop-ffi/src/knowledge.rs",
        "if let Ok(...lock())",
        1,
    ),
    (
        "crates/lyra-reader-desktop-ffi/src/pages.rs",
        "if let Ok(...lock())",
        1,
    ),
];

/// Direct `lock().map_err(...)` acquisitions are the fail-fast policy itself. Counted so the
/// contract also notices a new direct lock that handles poison some third way.
const FAIL_FAST_SITES: &[(&str, usize)] = &[
    ("crates/lyra-reader-core/src/sync.rs", 1),
    ("crates/lyra-reader-ffi/src/api.rs", 3),
    // Linux desktop transport: every mutex acquisition fails fast with a typed message, so
    // these are policy-consistent direct locks listed for visibility, not exemptions.
    ("crates/lyra-reader-desktop-ffi/src/chatgpt_auth.rs", 1),
    ("crates/lyra-reader-desktop-ffi/src/connection_test.rs", 1),
    ("crates/lyra-reader-desktop-ffi/src/document.rs", 42),
    ("crates/lyra-reader-desktop-ffi/src/exports.rs", 2),
    ("crates/lyra-reader-desktop-ffi/src/knowledge.rs", 13),
    ("crates/lyra-reader-desktop-ffi/src/marks.rs", 6),
    ("crates/lyra-reader-desktop-ffi/src/pages.rs", 10),
    ("crates/lyra-reader-desktop-ffi/src/reading_history.rs", 2),
    ("crates/lyra-reader-desktop-ffi/src/reading_notes.rs", 1),
    ("crates/lyra-reader-desktop-ffi/src/region_store.rs", 7),
    ("crates/lyra-reader-desktop-ffi/src/render_source.rs", 2),
    ("crates/lyra-reader-desktop-ffi/src/summary_review.rs", 11),
    ("crates/lyra-reader-desktop-ffi/src/summary_store.rs", 3),
    ("crates/lyra-reader-desktop-ffi/src/term.rs", 2),
    ("crates/lyra-reader-desktop-ffi/src/translation.rs", 4),
];

/// One acquisition that calls `into_inner` on a poisoned lock.
#[derive(Debug, PartialEq, Eq)]
struct PoisonIgnore {
    /// 1-based line of the `into_inner` expression (the line a marker must precede).
    line: usize,
    /// The reason from the immediately preceding `// poison-exempt:` marker, if present.
    reason: Option<String>,
}

/// How a cache-miss acquisition ignores poison.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum CacheMissKind {
    IfLetOk,
    DotOk,
    MatchIgnored,
}

impl CacheMissKind {
    fn label(self) -> &'static str {
        match self {
            Self::IfLetOk => "if let Ok(...lock())",
            Self::DotOk => ".lock().ok()",
            Self::MatchIgnored => "match ... Err(_)",
        }
    }
}

fn is_comment(line: &str) -> bool {
    line.trim_start().starts_with("//")
}

/// Finds every poison-ignoring `into_inner` acquisition in `source`.
///
/// `poisoned.into_inner` and `PoisonError::into_inner` (including the `std::sync::` form) are
/// named spellings and always count. Any other `.into_inner` counts only when the acquisition it
/// belongs to calls `.lock()` within the preceding three lines: that keeps an unrelated
/// `Cursor::into_inner()` from becoming a false site.
fn poison_ignores(source: &str) -> Vec<PoisonIgnore> {
    let lines: Vec<&str> = source.lines().collect();
    let mut sites = Vec::new();
    for (index, line) in lines.iter().enumerate() {
        if is_comment(line) || !line.contains("into_inner") {
            continue;
        }
        let named_spelling =
            line.contains("PoisonError::into_inner") || line.contains("poisoned.into_inner");
        let locked_here =
            (index.saturating_sub(3)..=index).any(|candidate| lines[candidate].contains(".lock()"));
        if !named_spelling && !locked_here {
            continue;
        }
        sites.push(PoisonIgnore {
            line: index + 1,
            reason: exempt_reason(&lines, index),
        });
    }
    sites
}

/// The reason on the marker line immediately before `index`, when it is a non-empty marker.
fn exempt_reason(lines: &[&str], index: usize) -> Option<String> {
    let previous = lines.get(index.checked_sub(1)?)?;
    let reason = previous.trim().strip_prefix(POISON_EXEMPT_MARKER)?.trim();
    (!reason.is_empty()).then(|| reason.to_string())
}

/// Finds acquisitions that ignore poison by treating it as a cache miss.
fn cache_misses(source: &str) -> Vec<(usize, CacheMissKind)> {
    let lines: Vec<&str> = source.lines().collect();
    let mut sites = Vec::new();
    for (index, line) in lines.iter().enumerate() {
        if is_comment(line) || !line.contains(".lock()") {
            continue;
        }
        let window = &lines[index..(index + 3).min(lines.len())];
        let kind = if line.contains("if let Ok(") {
            Some(CacheMissKind::IfLetOk)
        } else if window.iter().any(|candidate| candidate.contains(".ok()")) {
            Some(CacheMissKind::DotOk)
        } else if line.contains("match ")
            && window
                .iter()
                .skip(1)
                .any(|candidate| candidate.contains("Err(_) =>"))
        {
            Some(CacheMissKind::MatchIgnored)
        } else {
            None
        };
        if let Some(kind) = kind {
            sites.push((index + 1, kind));
        }
    }
    sites
}

/// Finds direct `lock().map_err(...)` acquisitions: the fail-fast policy.
fn fail_fast_locks(source: &str) -> Vec<usize> {
    let lines: Vec<&str> = source.lines().collect();
    (0..lines.len())
        .filter(|index| {
            let line = lines[*index];
            !is_comment(line)
                && line.contains(".lock()")
                && (index.saturating_sub(2)..=(index + 2).min(lines.len() - 1))
                    .any(|candidate| lines[candidate].contains(".map_err("))
        })
        .map(|index| index + 1)
        .collect()
}

/// Per-file counts from `scan`, with the workspace root stripped from each path.
fn workspace_counts(scan: impl Fn(&str) -> usize) -> BTreeMap<String, usize> {
    let mut counts = BTreeMap::new();
    for path in rust_sources() {
        if path.ends_with("source_contracts.rs") {
            continue;
        }
        let source = std::fs::read_to_string(&path).expect("read source");
        let count = scan(&source);
        if count > 0 {
            let relative = path
                .strip_prefix(workspace_root())
                .expect("inside workspace")
                .to_string_lossy()
                .into_owned();
            counts.insert(relative, count);
        }
    }
    counts
}

fn expected_counts<S: ToString>(
    pairs: impl IntoIterator<Item = (S, usize)>,
) -> BTreeMap<String, usize> {
    pairs
        .into_iter()
        .map(|(path, count)| (path.to_string(), count))
        .collect()
}

#[test]
fn every_poison_ignoring_acquisition_has_a_line_marker() {
    let mut offenders = Vec::new();
    for path in rust_sources() {
        if path.ends_with("source_contracts.rs") {
            continue;
        }
        let source = std::fs::read_to_string(&path).expect("read source");
        for site in poison_ignores(&source) {
            if site.reason.is_none() {
                offenders.push(format!("{}:{}", path.display(), site.line));
            }
        }
    }
    assert!(
        offenders.is_empty(),
        "a deliberate poison exemption needs `// poison-exempt: <reason>` on the preceding line: {offenders:#?}"
    );
}

#[test]
fn the_poison_exempt_allowlist_matches_each_file_exactly() {
    let counts = workspace_counts(|source| poison_ignores(source).len());
    assert_eq!(
        counts,
        expected_counts(POISON_EXEMPT_SITES.iter().copied()),
        "the poison-exempt sites moved; update the reviewed list deliberately"
    );
    assert_eq!(
        counts.values().sum::<usize>(),
        15,
        "the 15 reviewed production sites are exactly the exempted acquisitions"
    );
}

#[test]
fn cache_miss_poison_handling_is_listed_by_kind_and_file() {
    let mut counts: BTreeMap<(String, &'static str), usize> = BTreeMap::new();
    for path in rust_sources() {
        if path.ends_with("source_contracts.rs") {
            continue;
        }
        let source = std::fs::read_to_string(&path).expect("read source");
        let relative = path
            .strip_prefix(workspace_root())
            .expect("inside workspace")
            .to_string_lossy()
            .into_owned();
        for (_, kind) in cache_misses(&source) {
            *counts.entry((relative.clone(), kind.label())).or_default() += 1;
        }
    }
    let expected: BTreeMap<(String, &'static str), usize> = CACHE_MISS_SITES
        .iter()
        .map(|(path, kind, count)| ((path.to_string(), *kind), *count))
        .collect();
    assert_eq!(
        counts, expected,
        "a new cache-miss poison acquisition must be reviewed and listed in CACHE_MISS_SITES"
    );
}

#[test]
fn direct_fail_fast_locks_are_counted() {
    let counts = workspace_counts(|source| fail_fast_locks(source).len());
    assert_eq!(
        counts,
        expected_counts(FAIL_FAST_SITES.iter().copied()),
        "a new direct lock must be reviewed (fail fast, cache miss, or a justified exemption)"
    );
}

// ---------------------------------------------------------------------------
// The scanner itself: synthetic snippets, so a broken test cannot pass the workspace
// ---------------------------------------------------------------------------

#[test]
fn the_scan_catches_every_poison_ignoring_spelling() {
    let cases = [
        (
            "the poisoned binding",
            "let guard = cache.lock().unwrap_or_else(|poisoned| poisoned.into_inner());",
        ),
        (
            "PoisonError::into_inner",
            "let guard = cache.lock().unwrap_or_else(PoisonError::into_inner);",
        ),
        (
            "std::sync::PoisonError::into_inner",
            "let guard = cache.lock().unwrap_or_else(std::sync::PoisonError::into_inner);",
        ),
        (
            "a multiline chain",
            "let guard = cache\n    .lock()\n    .unwrap_or_else(|poisoned| poisoned.into_inner());",
        ),
        (
            "a named binding without a nearby lock",
            "fn unwrap(poisoned: std::sync::PoisonError<Guard>) -> Guard { poisoned.into_inner() }",
        ),
        (
            // The qualified spelling must be visible even when the acquisition is not on the
            // same statement; this is what a `.lock()`-proximity-only scan would miss.
            "PoisonError::into_inner without a nearby lock",
            "fn unwrap(poisoned: std::sync::PoisonError<Guard>) -> Guard { std::sync::PoisonError::into_inner(poisoned) }",
        ),
    ];
    for (label, source) in cases {
        let sites = poison_ignores(source);
        assert_eq!(sites.len(), 1, "{label} was not recognized: {sites:?}");
        assert_eq!(sites[0].reason, None, "{label}: this snippet has no marker");
    }
}

#[test]
fn the_marker_must_be_a_non_empty_line_immediately_before_the_site() {
    let site = "let guard = cache.lock().unwrap_or_else(|poisoned| poisoned.into_inner());";
    let marked = format!("// poison-exempt: pure cache\n{site}");
    assert_eq!(
        poison_ignores(&marked)[0].reason.as_deref(),
        Some("pure cache")
    );

    for (label, source) in [
        ("an empty reason", format!("// poison-exempt:\n{site}")),
        ("a blank reason", format!("// poison-exempt:   \n{site}")),
        (
            "a blank line in between",
            format!("// poison-exempt: pure cache\n\n{site}"),
        ),
        (
            "a doc comment spelling the marker",
            format!("/// poison-exempt: documentation only\n{site}"),
        ),
    ] {
        assert_eq!(
            poison_ignores(&source)[0].reason,
            None,
            "{label} must not satisfy the marker rule"
        );
    }
}

#[test]
fn unrelated_into_inner_calls_are_not_poison_sites() {
    for source in [
        "let bytes = cursor.into_inner();",
        "/// Do not use `into_inner()` here.",
        "//! Poison is never ignored with into_inner().",
        "let value = once_lock.into_inner().unwrap();",
    ] {
        assert!(
            poison_ignores(source).is_empty(),
            "unrelated into_inner was flagged: {source:?}"
        );
    }
}

#[test]
fn the_scan_sees_cache_miss_and_fail_fast_spellings() {
    let source = "\
if let Ok(cache) = self.cache.lock() {
    use_cache(cache);
}
let cached = self.other.lock().ok().and_then(|cache| cache.clone());
let mut runtime = match self.index.lock() {
    Ok(runtime) => runtime,
    Err(_) => return,
};
let guard = self.state.lock().map_err(|_| error())?;
";
    let kinds: Vec<CacheMissKind> = cache_misses(source)
        .into_iter()
        .map(|(_, kind)| kind)
        .collect();
    assert_eq!(
        kinds,
        vec![
            CacheMissKind::IfLetOk,
            CacheMissKind::DotOk,
            CacheMissKind::MatchIgnored
        ],
        "each cache-miss spelling must be visible to the contract"
    );
    assert_eq!(
        fail_fast_locks(source),
        vec![9],
        "the map_err lock is fail fast"
    );
}

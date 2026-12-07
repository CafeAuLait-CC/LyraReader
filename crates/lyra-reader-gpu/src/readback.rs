//! Completion checks for mapped GPU readbacks.
//!
//! A `get_mapped_range` call is only valid once **both** `Device::poll` and the `map_async`
//! callback have reported success. Those results used to be discarded, so a device loss, an
//! out-of-memory failure or a poll timeout reached the mapping call and panicked on its
//! `expect`. [`require_mapped`] classifies both results into the crate's typed render error,
//! and [`mapping_failed`] does the same for the mapping call itself.
//!
//! Both checks are pure functions of values, not of the device. That is deliberate: the failure
//! path is unit-tested by injecting a poll/map result, which a real device loss cannot
//! reproduce on demand.

use lyra_reader_core::{ErrorCode, LyraReaderError, Result};

/// Requires that `map_async` and `Device::poll` both completed successfully.
///
/// `readback` names the operation ("the page probe result") so the error says what did not
/// complete. `map` is `None` when the callback had not run by the time `poll` returned, which is
/// also a failed readback rather than an invitation to assume the mapping succeeded.
pub(crate) fn require_mapped(
    readback: &str,
    poll: std::result::Result<wgpu::PollStatus, wgpu::PollError>,
    map: Option<std::result::Result<(), wgpu::BufferAsyncError>>,
) -> Result<()> {
    let mut failures = Vec::new();
    if let Err(error) = poll {
        failures.push(format!("device poll failed: {error}"));
    }
    match map {
        Some(Ok(())) => {}
        Some(Err(error)) => failures.push(format!("buffer map failed: {error}")),
        None => failures.push("the buffer map callback never ran".to_string()),
    }
    if failures.is_empty() {
        return Ok(());
    }
    Err(readback_error(readback).with_detail(failures.join("; ")))
}

/// Classifies a `get_mapped_range` failure instead of assuming the buffer is mapped.
pub(crate) fn mapping_failed(readback: &str, error: impl std::fmt::Display) -> LyraReaderError {
    readback_error(readback).with_detail(error.to_string())
}

/// The typed error for a readback whose pixels cannot be used.
///
/// One frame's readback failed; the document itself and its other pages remain readable, which
/// is the code's default [`lyra_reader_core::Severity::Recoverable`] severity.
fn readback_error(readback: &str) -> LyraReaderError {
    LyraReaderError::new(
        ErrorCode::RenderFailed,
        format!("{readback} could not be read back from the GPU"),
    )
}

#[cfg(test)]
mod tests {
    use super::*;

    fn assert_render_failure(result: Result<()>, readback: &str) -> LyraReaderError {
        let error = result.expect_err("a failed readback must be an error, not a panic");
        assert_eq!(
            error.code,
            ErrorCode::RenderFailed,
            "a failed readback is a render failure: {error:?}"
        );
        assert_eq!(
            error.severity,
            lyra_reader_core::Severity::Recoverable,
            "one failed readback must not be reported as a fatal device loss: {error:?}"
        );
        assert!(
            error.message.contains(readback),
            "the error must name the readback ({readback:?}): {error:?}"
        );
        error
    }

    #[test]
    fn a_completed_poll_and_map_is_the_valid_path() {
        require_mapped(
            "the page probe result",
            Ok(wgpu::PollStatus::WaitSucceeded),
            Some(Ok(())),
        )
        .expect("a completed readback succeeds");
        require_mapped(
            "the page probe result",
            Ok(wgpu::PollStatus::QueueEmpty),
            Some(Ok(())),
        )
        .expect("an empty queue after the wait is also complete");
    }

    #[test]
    fn a_poll_timeout_is_a_typed_render_error() {
        let error = assert_render_failure(
            require_mapped(
                "the offscreen probe result",
                Err(wgpu::PollError::Timeout),
                Some(Ok(())),
            ),
            "the offscreen probe result",
        );
        assert!(
            error
                .detail
                .as_deref()
                .is_some_and(|detail| detail.contains("timed out")),
            "a timeout must stay visible in the detail: {error:?}"
        );
    }

    #[test]
    fn a_wrong_poll_submission_is_a_typed_render_error() {
        let error = assert_render_failure(
            require_mapped(
                "the page probe result",
                Err(wgpu::PollError::WrongSubmissionIndex(7, 3)),
                Some(Ok(())),
            ),
            "the page probe result",
        );
        assert!(
            error
                .detail
                .as_deref()
                .is_some_and(|detail| detail.contains("submission index")),
            "the poll failure must stay visible in the detail: {error:?}"
        );
    }

    #[test]
    fn a_map_callback_failure_is_a_typed_render_error() {
        let error = assert_render_failure(
            require_mapped(
                "the surface centre pixel",
                Ok(wgpu::PollStatus::WaitSucceeded),
                Some(Err(wgpu::BufferAsyncError)),
            ),
            "the surface centre pixel",
        );
        assert!(
            error
                .detail
                .as_deref()
                .is_some_and(|detail| detail.contains("buffer map failed")),
            "the map failure must stay visible in the detail: {error:?}"
        );
    }

    #[test]
    fn a_map_callback_that_never_ran_is_a_typed_render_error() {
        // This is the state the old `expect` mistook for "mapped after poll".
        let error = assert_render_failure(
            require_mapped(
                "the page probe result",
                Ok(wgpu::PollStatus::WaitSucceeded),
                None,
            ),
            "the page probe result",
        );
        assert!(
            error
                .detail
                .as_deref()
                .is_some_and(|detail| detail.contains("never ran")),
            "an unrun callback must be named: {error:?}"
        );
    }

    #[test]
    fn both_failure_sources_are_reported_together() {
        let error = assert_render_failure(
            require_mapped(
                "the surface centre pixel",
                Err(wgpu::PollError::Timeout),
                Some(Err(wgpu::BufferAsyncError)),
            ),
            "the surface centre pixel",
        );
        let detail = error.detail.as_deref().expect("detail");
        assert!(detail.contains("timed out"), "poll detail: {detail}");
        assert!(detail.contains("buffer map failed"), "map detail: {detail}");
    }

    #[test]
    fn a_mapping_failure_names_the_readback_and_keeps_the_detail() {
        // `wgpu::MapRangeError` has no public constructor; the helper takes any `Display` so the
        // mapping branch is testable with the same formatting a real error uses.
        let error = mapping_failed("the page probe result", "buffer is not mapped");
        assert_eq!(error.code, ErrorCode::RenderFailed);
        assert!(error.message.contains("the page probe result"));
        assert_eq!(error.detail.as_deref(), Some("buffer is not mapped"));
    }

    /// Keeps future readbacks on the checked path.
    ///
    /// The failure this guards cannot be reproduced with a healthy test device, so the shape of
    /// the source is the regression check: every mapping call goes through the shared classifier
    /// and none of them is followed by an `expect`/`unwrap` again.
    #[test]
    fn every_mapped_readback_checks_poll_and_map() {
        for (file, source) in [
            ("context.rs", include_str!("context.rs")),
            ("page.rs", include_str!("page.rs")),
        ] {
            let mappings = source.matches(".get_mapped_range()").count();
            assert!(
                mappings > 0,
                "{file} should still contain the readbacks this test guards"
            );
            assert_eq!(
                mappings,
                source.matches("readback::require_mapped(").count(),
                "{file}: every mapped readback must check poll and the map callback"
            );
            for (index, _) in source.match_indices(".get_mapped_range()") {
                let end = (index + 300).min(source.len());
                let following = &source[index..end];
                assert!(
                    following.contains("crate::readback::mapping_failed("),
                    "{file}: a mapped readback must map its own error: {following:?}"
                );
                assert!(
                    !following.contains(".expect(") && !following.contains(".unwrap("),
                    "{file}: a mapped readback must not assume the buffer is mapped: {following:?}"
                );
            }
        }
    }
}

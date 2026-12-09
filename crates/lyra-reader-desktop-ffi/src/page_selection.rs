//! Typed native input for the shared, document-independent selection transition.
use crate::{Buffer, run};
use lyra_reader_ffi::page_selection::{PageSelectionRecord, update_page_selection};
use lyra_reader_session::page_selection::post_page_edit_anchor;

#[repr(C)]
pub struct SelectionRequest {
    pub page_count: u32,
    pub page: u32,
    pub intent: u32,
    /// -1 means no anchor; other values are the caller's page index. A stale index is
    /// sanitized by the shared policy, not refused.
    pub anchor: i64,
    pub selected: *const u32,
    pub selected_len: usize,
}

/// Validates the C array view without copying it. The shared policy allocates only the
/// de-duplicated result, which is bounded by `page_count`, so no page-count cap is needed here.
///
/// # Safety
/// `selected` is null with `len == 0`, or readable for `len` aligned `u32` values.
unsafe fn selected_slice<'a>(selected: *const u32, len: usize) -> Result<&'a [u32], String> {
    if len
        .checked_mul(std::mem::size_of::<u32>())
        .is_none_or(|bytes| bytes > isize::MAX as usize)
    {
        return Err("Select a smaller range of pages.".into());
    }
    if len == 0 {
        return Ok(&[]);
    }
    if selected.is_null() || !(selected as usize).is_multiple_of(std::mem::align_of::<u32>()) {
        return Err("Page selection input is null or misaligned.".into());
    }
    // SAFETY: the caller guarantees the pointer is readable for `len` aligned u32 values
    // and retains the storage for the duration of the call.
    Ok(unsafe { std::slice::from_raw_parts(selected, len) })
}

/// # Safety
/// Request is aligned and readable for this call, including its borrowed selected
/// array of selected_len u32 values. Empty input permits null. Output/error are
/// distinct aligned writable empty buffers, separate from request/input storage;
/// free successful output or error once with buffer_free. No document is borrowed.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn lyra_reader_desktop_page_selection_update(
    request: *const SelectionRequest,
    output: *mut Buffer,
    error: *mut Buffer,
) -> bool {
    if output == error
        || (!error.is_null() && !(error as usize).is_multiple_of(std::mem::align_of::<Buffer>()))
    {
        return false;
    }
    // SAFETY: validate slot/request alignment before access, then validate array
    // count/byte size/alignment before constructing a slice. The caller retains all
    // borrowed storage and distinct output slots until return.
    unsafe {
        run(error, || {
            if output.is_null() || !(output as usize).is_multiple_of(std::mem::align_of::<Buffer>())
            {
                return Err("Page selection output is null or misaligned.".into());
            }
            if request.is_null()
                || !(request as usize).is_multiple_of(std::mem::align_of::<SelectionRequest>())
            {
                return Err("Page selection request is null or misaligned.".into());
            }
            let request = &*request;
            let anchor = match request.anchor {
                -1 => None,
                value => Some(
                    u32::try_from(value).map_err(|_| "The page selection anchor is invalid.")?,
                ),
            };
            let (extend, toggle) = match request.intent {
                0 => (false, false),
                1 => (false, true),
                2 => (true, false),
                _ => return Err("The page selection action is invalid.".into()),
            };
            let selected = selected_slice(request.selected, request.selected_len)?;
            // The shared policy owns every bound: an out-of-document click changes no
            // membership, a stale selection entry or anchor is dropped, and a zero-page
            // document is an empty state. Re-validating here would restore the Qt branch's
            // stale refusal, which is what this adapter exists to remove.
            let state = update_page_selection(
                request.page_count,
                request.page,
                PageSelectionRecord {
                    pages: selected.to_vec(),
                    anchor,
                },
                extend,
                toggle,
            );
            let bytes = serde_json::to_vec(&serde_json::json!({
                "pages": state.pages,
                "anchor": state.anchor,
            }))
            .map_err(|e| e.to_string())?;
            output.write(Buffer::owned(bytes));
            Ok(())
        })
    }
    .is_some()
}

/// The anchor after a page-edit remap: the lowest selected page, or `-1` for none.
///
/// This is [`lyra_reader_session::page_selection::post_page_edit_anchor`] at the C boundary. The
/// Qt shell used to take `selectedPages[0]`, which is only the same rule while the list stays
/// sorted; the policy states it once. Invalid storage yields `-1` (no anchor) rather than
/// guessing at a page.
///
/// # Safety
/// `selected` is null with `selected_len == 0`, or readable for `selected_len` aligned u32
/// values that stay valid for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn lyra_reader_desktop_page_selection_edit_anchor(
    selected: *const u32,
    selected_len: usize,
) -> i64 {
    // SAFETY: the declared contract is the same slice contract as the update entry point.
    let Ok(selected) = (unsafe { selected_slice(selected, selected_len) }) else {
        return -1;
    };
    post_page_edit_anchor(selected).map_or(-1, i64::from)
}

#[cfg(test)]
mod tests {
    use super::*;
    use lyra_reader_session::page_selection as policy;
    use std::ptr;

    fn empty() -> Buffer {
        Buffer {
            data: ptr::null_mut(),
            len: 0,
        }
    }

    fn update(request: &SelectionRequest) -> Result<serde_json::Value, String> {
        let mut output = empty();
        let mut error = empty();
        // SAFETY: admitted inputs use live stack storage and distinct aligned slots.
        unsafe {
            if !lyra_reader_desktop_page_selection_update(request, &mut output, &mut error) {
                let message =
                    String::from_utf8_lossy(std::slice::from_raw_parts(error.data, error.len))
                        .into_owned();
                crate::lyra_reader_desktop_buffer_free(error);
                return Err(message);
            }
            let value = serde_json::from_slice(std::slice::from_raw_parts(output.data, output.len))
                .expect("JSON result");
            crate::lyra_reader_desktop_buffer_free(output);
            Ok(value)
        }
    }

    #[test]
    fn typed_packet_uses_the_same_union_and_preserves_failed_output() {
        let selected = [1, 6];
        let mut request = SelectionRequest {
            page_count: 10,
            page: 4,
            intent: 2,
            anchor: 6,
            selected: selected.as_ptr(),
            selected_len: selected.len(),
        };
        let mut output = empty();
        let mut error = empty();
        // SAFETY: admitted inputs use live stack storage and distinct aligned slots.
        // Intentionally invalid input/alias cases hit a guard before any access.
        unsafe {
            assert!(lyra_reader_desktop_page_selection_update(
                &request,
                &mut output,
                &mut error
            ));
            let result: serde_json::Value =
                serde_json::from_slice(std::slice::from_raw_parts(output.data, output.len))
                    .unwrap();
            assert_eq!(result, serde_json::json!({"pages":[1,4,5,6],"anchor":6}));
            crate::lyra_reader_desktop_buffer_free(output);
            output = empty();
            request.selected = ptr::dangling();
            request.selected_len = usize::MAX;
            assert!(!lyra_reader_desktop_page_selection_update(
                &request,
                &mut output,
                &mut error
            ));
            assert!(output.data.is_null());
            assert_eq!(output.len, 0);
            crate::lyra_reader_desktop_buffer_free(error);
            error = empty();
            request.selected = ptr::null();
            request.selected_len = 1;
            assert!(!lyra_reader_desktop_page_selection_update(
                &request,
                &mut output,
                &mut error
            ));
            assert!(output.data.is_null());
            crate::lyra_reader_desktop_buffer_free(error);
            error = empty();
            request.selected_len = 0;
            request.anchor = -2;
            assert!(!lyra_reader_desktop_page_selection_update(
                &request,
                &mut output,
                &mut error
            ));
            crate::lyra_reader_desktop_buffer_free(error);
            error = empty();
            request.anchor = -1;
            request.intent = 99;
            request.selected = ptr::dangling();
            request.selected_len = 1;
            assert!(!lyra_reader_desktop_page_selection_update(
                &request,
                &mut output,
                &mut error
            ));
            crate::lyra_reader_desktop_buffer_free(error);
            let alias = ptr::addr_of_mut!(output);
            assert!(!lyra_reader_desktop_page_selection_update(
                &request, alias, alias
            ));
            assert!(output.data.is_null());
        }
    }

    #[test]
    fn qt_intent_and_anchor_map_onto_the_shared_transition() {
        // Plain replace, command toggle and shift extend, with the anchor the frozen Qt
        // adapter carried. Each result is also compared with the session policy directly.
        for (page_count, page, intent, anchor, selection, extend, toggle) in [
            (10u32, 4u32, 0u32, 1i64, vec![1u32, 2], false, false),
            (10, 6, 1, 2, vec![2], false, true),
            (10, 6, 2, 2, vec![1, 2], true, false),
            (10, 0, 2, 5, vec![5], true, false),
            (10, 5, 2, -1, vec![1, 2], true, false),
            (10, 9, 0, 9, vec![0, 9], false, false),
        ] {
            let request = SelectionRequest {
                page_count,
                page,
                intent,
                anchor,
                selected: selection.as_ptr(),
                selected_len: selection.len(),
            };
            let expected = policy::update_page_selection(
                page_count,
                page,
                &selection,
                (anchor >= 0).then_some(anchor as u32),
                extend,
                toggle,
            );
            assert_eq!(
                update(&request).unwrap(),
                serde_json::json!({"pages":expected.pages,"anchor":expected.anchor})
            );
        }
    }

    #[test]
    fn stale_pages_are_sanitized_instead_of_refused() {
        // The shared rule drops a page past the current revision and a stale anchor, and an
        // out-of-document click changes no membership. The former Qt branch refused all three.
        let stale = [0u32, 2, 9];
        let request = SelectionRequest {
            page_count: 3,
            page: 9,
            intent: 0,
            anchor: 9,
            selected: stale.as_ptr(),
            selected_len: stale.len(),
        };
        assert_eq!(
            update(&request).unwrap(),
            serde_json::json!({"pages":[0,2],"anchor":null})
        );

        let request = SelectionRequest {
            page_count: 3,
            page: 2,
            intent: 2,
            anchor: 9,
            selected: stale.as_ptr(),
            selected_len: stale.len(),
        };
        assert_eq!(
            update(&request).unwrap(),
            serde_json::json!({"pages":[2],"anchor":2})
        );

        let request = SelectionRequest {
            page_count: 0,
            page: 0,
            intent: 2,
            anchor: 0,
            selected: stale.as_ptr(),
            selected_len: stale.len(),
        };
        assert_eq!(
            update(&request).unwrap(),
            serde_json::json!({"pages":[],"anchor":null})
        );
    }

    #[test]
    fn post_edit_anchor_is_the_lowest_selected_page_at_the_boundary() {
        for (selection, expected) in [
            (&[][..], -1i64),
            (&[4][..], 4),
            (&[4, 0, 2][..], 0),
            (&[3, 1, 1][..], 1),
        ] {
            // SAFETY: the slice is live for the call and null is permitted only for empty.
            assert_eq!(
                unsafe {
                    lyra_reader_desktop_page_selection_edit_anchor(
                        if selection.is_empty() {
                            ptr::null()
                        } else {
                            selection.as_ptr()
                        },
                        selection.len(),
                    )
                },
                expected
            );
        }
        // Invalid storage never invents an anchor.
        // SAFETY: this call must reject the null/len mismatch before reading.
        assert_eq!(
            unsafe { lyra_reader_desktop_page_selection_edit_anchor(ptr::null(), 1) },
            -1
        );
        // SAFETY: an overflowing byte count is rejected without touching the pointer.
        assert_eq!(
            unsafe { lyra_reader_desktop_page_selection_edit_anchor(ptr::dangling(), usize::MAX) },
            -1
        );
    }
}

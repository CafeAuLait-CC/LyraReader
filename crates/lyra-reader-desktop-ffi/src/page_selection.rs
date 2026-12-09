//! Typed native input for the shared, document-independent selection transition.
use crate::{Buffer, run};
use lyra_reader_ffi::page_selection::{PageSelectionRecord, update_page_selection};

#[repr(C)]
pub struct SelectionRequest {
    pub page_count: u32,
    pub page: u32,
    pub intent: u32,
    /// -1 means no anchor; other values must be an in-document u32 index.
    pub anchor: i64,
    pub selected: *const u32,
    pub selected_len: usize,
}

/// Every `u32` page index is representable; the shared policy has no page-count cap. The
/// exported value only bounds the C array length (which cannot exceed the document's pages).
const MAX_PAGE_SELECTION: usize = u32::MAX as usize;

#[unsafe(no_mangle)]
pub extern "C" fn lyra_reader_desktop_page_selection_limit() -> usize {
    MAX_PAGE_SELECTION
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
    // count/byte size/alignment before constructing a slice or allocating a copy.
    // The caller retains all borrowed storage and distinct output slots until return.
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
            if request.selected_len > lyra_reader_desktop_page_selection_limit()
                || request
                    .selected_len
                    .checked_mul(std::mem::size_of::<u32>())
                    .is_none_or(|n| n > isize::MAX as usize)
            {
                return Err("Select a smaller range of pages.".into());
            }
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
            if request.page_count == 0 || request.page >= request.page_count {
                return Err("The page selection target is outside the document.".into());
            }
            if anchor.is_some_and(|page| page >= request.page_count) {
                return Err("The page selection belongs to a different document revision.".into());
            }
            let selected = if request.selected_len == 0 {
                &[]
            } else {
                if request.selected.is_null()
                    || !(request.selected as usize).is_multiple_of(std::mem::align_of::<u32>())
                {
                    return Err("Page selection input is null or misaligned.".into());
                }
                std::slice::from_raw_parts(request.selected, request.selected_len)
            };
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

#[cfg(test)]
mod tests {
    use super::*;
    use std::ptr;
    fn empty() -> Buffer {
        Buffer {
            data: ptr::null_mut(),
            len: 0,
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
            request.selected_len = lyra_reader_desktop_page_selection_limit() + 1;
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
}

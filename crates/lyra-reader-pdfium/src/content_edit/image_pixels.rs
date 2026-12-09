//! Checked original image pixels for crop/export, before either PDFium or Rust allocates pixels.
// Raw PDFium calls and bounded buffer borrowing are confined to this module.
// Each unsafe boundary below states the ownership, lock and size invariants.
#![allow(unsafe_code)]

use super::{failure, pdf_error};
use lyra_reader_core::Result;

// Keep the existing PNG editing limit for images already embedded in a PDF as well.
const MAX_PIXELS: usize = 40_000_000;
const MAX_BYTES: usize = MAX_PIXELS * 4;

pub(super) fn rgba_length(width: u32, height: u32) -> Result<usize> {
    let pixels = usize::try_from(width)
        .ok()
        .and_then(|w| usize::try_from(height).ok().and_then(|h| w.checked_mul(h)))
        .filter(|&pixels| width > 0 && height > 0 && pixels <= MAX_PIXELS)
        .ok_or_else(|| failure("The image exceeds the 40 megapixel editing limit."))?;
    pixels
        .checked_mul(4)
        .ok_or_else(|| failure("The image is too large."))
}

fn buffer_length(width: u32, height: u32, stride: i32, channels: usize) -> Result<usize> {
    rgba_length(width, height)?;
    let row = usize::try_from(width)
        .ok()
        .and_then(|w| w.checked_mul(channels))
        .ok_or_else(|| failure("The image row is too large."))?;
    let stride = usize::try_from(stride)
        .ok()
        .filter(|&s| s >= row)
        .ok_or_else(|| failure("The image has an invalid bitmap stride."))?;
    stride
        .checked_mul(usize::try_from(height).map_err(pdf_error)?)
        .filter(|&n| n <= MAX_BYTES)
        .ok_or_else(|| failure("The image bitmap exceeds the editing byte limit."))
}

// PDFium's rendered bitmap also decodes masks, whose dimensions are independent of the
// selected colour image. Preflight every image-mask resource before entering that decoder.
// Refusing a document with an unrelated oversized mask is conservative; reading is unaffected.
fn bounded_masks(bytes: &[u8]) -> Result<bool> {
    use lopdf::{Document, Object};
    fn check(document: &Document, value: &Object, depth: usize) -> Result<bool> {
        if depth > 16 {
            return Err(failure("The image mask hierarchy is too deep."));
        }
        let (_, value) = document.dereference(value).map_err(pdf_error)?;
        match value {
            Object::Name(name) if name == b"None" => Ok(false),
            Object::Array(_) => Ok(true), // A colour-key mask has no separate pixel buffer.
            Object::Stream(stream) => {
                let dimension = |name| -> Result<u32> {
                    let (_, value) = document
                        .dereference(stream.dict.get(name).map_err(pdf_error)?)
                        .map_err(pdf_error)?;
                    u32::try_from(value.as_i64().map_err(pdf_error)?).map_err(pdf_error)
                };
                rgba_length(dimension(b"Width")?, dimension(b"Height")?)?;
                for name in [b"SMask".as_slice(), b"Mask".as_slice()] {
                    if let Ok(child) = stream.dict.get(name) {
                        check(document, child, depth + 1)?;
                    }
                }
                Ok(true)
            }
            _ => Err(failure("The image mask is unsupported.")),
        }
    }
    let document = Document::load_mem(bytes).map_err(pdf_error)?;
    let mut present = false;
    for object in document.objects.values() {
        let Object::Stream(stream) = object else {
            continue;
        };
        if stream.dict.get(b"Subtype").and_then(Object::as_name).ok() != Some(b"Image") {
            continue;
        }
        for name in [b"SMask".as_slice(), b"Mask".as_slice()] {
            if let Ok(mask) = stream.dict.get(name) {
                present |= check(&document, mask, 0)?;
            }
        }
    }
    Ok(present)
}

struct OnDrop<F: FnOnce()>(Option<F>);
impl<F: FnOnce()> Drop for OnDrop<F> {
    fn drop(&mut self) {
        if let Some(close) = self.0.take() {
            close();
        }
    }
}

pub(super) struct Pixels {
    pub width: u32,
    pub height: u32,
    pub rgba: Vec<u8>,
}

pub(super) fn read(bytes: &[u8], page_index: u32, path: &[usize]) -> Result<Pixels> {
    let (&first, nested) = path
        .split_first()
        .ok_or_else(|| failure("The image path is empty."))?;
    let index = i32::try_from(page_index).map_err(pdf_error)?;
    let first = i32::try_from(first).map_err(pdf_error)?;
    let has_masks = bounded_masks(bytes)?;
    let api = crate::backend::raw_pdfium_bindings()?;
    let _guard = crate::backend::lock_pdfium()?;
    // SAFETY: bytes stays borrowed until the loaded document is closed; the global facade
    // owns this same PDFium library. All calls and RAII cleanup below hold PDFIUM_LOCK.
    let document = unsafe { api.FPDF_LoadMemDocument64(bytes, None) };
    if document.is_null() {
        return Err(failure("The image source could not be opened."));
    }
    // SAFETY: this non-null owned document is closed exactly once, after its page/bitmap.
    let _document = OnDrop(Some(|| unsafe { api.FPDF_CloseDocument(document) }));
    // SAFETY: the document is live and the signed page index is representable.
    let page = unsafe { api.FPDF_LoadPage(document, index) };
    if page.is_null() {
        return Err(failure("The image page is unavailable."));
    }
    // SAFETY: this non-null owned page is closed once before its document.
    let _page = OnDrop(Some(|| unsafe { api.FPDF_ClosePage(page) }));
    // SAFETY: page is live; PDFium returns null for an out-of-range object index.
    let mut object = unsafe { api.FPDFPage_GetObject(page, first) };
    if object.is_null() {
        return Err(failure("The image hierarchy changed."));
    }
    for &index in nested {
        let index = index.try_into().map_err(pdf_error)?;
        // SAFETY: object is a borrowed live page/form child. Type 5 is FPDF_PAGEOBJ_FORM
        // from fpdf_edit.h; only form objects are passed to FPDFFormObj_GetObject.
        if unsafe { api.FPDFPageObj_GetType(object) } != 5 {
            return Err(failure("The image hierarchy changed."));
        }
        // SAFETY: the live form owns its children; an invalid index returns null.
        object = unsafe { api.FPDFFormObj_GetObject(object, index) };
        if object.is_null() {
            return Err(failure("The image hierarchy changed."));
        }
    }
    // SAFETY: object remains owned by the live page. Type 3 is FPDF_PAGEOBJ_IMAGE.
    if unsafe { api.FPDFPageObj_GetType(object) } != 3 {
        return Err(failure("The object is not a bitmap image."));
    }
    let (mut width, mut height) = (0, 0);
    // SAFETY: live image and two aligned writable u32 outputs. This metadata query precedes
    // GetBitmap, which would decode and allocate the file-controlled image dimensions.
    if unsafe { api.FPDFImageObj_GetImagePixelSize(object, &mut width, &mut height) } == 0 {
        return Err(failure("The image dimensions are unavailable."));
    }
    let length = rgba_length(width, height)?;
    // SAFETY: the image is live and its decoded dimensions passed the pixel/byte limit.
    let bitmap = unsafe { api.FPDFImageObj_GetBitmap(object) };
    if bitmap.is_null() {
        return Err(failure("The image bitmap is unavailable."));
    }
    // SAFETY: GetBitmap returns an independently owned bitmap; destroy it before its page.
    let _bitmap = OnDrop(Some(|| unsafe { api.FPDFBitmap_Destroy(bitmap) }));
    // SAFETY: each metadata call reads this live bitmap; it does not copy its buffer.
    let (actual_width, actual_height, format, stride) = unsafe {
        (
            api.FPDFBitmap_GetWidth(bitmap),
            api.FPDFBitmap_GetHeight(bitmap),
            api.FPDFBitmap_GetFormat(bitmap),
            api.FPDFBitmap_GetStride(bitmap),
        )
    };
    if u32::try_from(actual_width).ok() != Some(width)
        || u32::try_from(actual_height).ok() != Some(height)
    {
        return Err(failure(
            "The image bitmap dimensions disagree with its metadata.",
        ));
    }
    // FPDFBitmap_Gray=1, BGR=2, BGRx=3, BGRA=4 (fpdfview.h). Unknown is an error,
    // never a default format. Validate stride/total before borrowing or copying raw bytes.
    let channels = match format {
        1 => 1,
        2 => 3,
        3 | 4 => 4,
        _ => return Err(failure("The image bitmap format is unsupported.")),
    };
    let raw_length = buffer_length(width, height, stride, channels)?;
    // SAFETY: bitmap is live. The API owns at least stride * height bytes until Destroy;
    // checked positive dimensions/stride/total above bound the slice and all row accesses.
    let pointer = unsafe { api.FPDFBitmap_GetBuffer(bitmap) };
    if pointer.is_null() {
        return Err(failure("The image bitmap buffer is unavailable."));
    }
    // SAFETY: non-null, byte-aligned native buffer with validated length, borrowed only while
    // its bitmap and PDFIUM_LOCK remain live. No native call mutates it during conversion.
    let raw = unsafe { std::slice::from_raw_parts(pointer.cast::<u8>(), raw_length) };
    let mut rgba = Vec::new();
    rgba.try_reserve_exact(length)
        .map_err(|_| failure("There is not enough memory to read this image."))?;
    let row_length = usize::try_from(width).map_err(pdf_error)? * channels;
    let stride = usize::try_from(stride).map_err(pdf_error)?;
    for row in raw.chunks_exact(stride) {
        for p in row[..row_length].chunks_exact(channels) {
            match format {
                1 => rgba.extend_from_slice(&[p[0], p[0], p[0], 255]),
                2 | 3 => rgba.extend_from_slice(&[p[2], p[1], p[0], 255]),
                4 => rgba.extend_from_slice(&[p[2], p[1], p[0], p[3]]),
                _ => return Err(failure("The image bitmap format is unsupported.")),
            }
        }
    }
    if has_masks {
        // GetBitmap deliberately omits the PDF image mask. Keep its original colour samples,
        // then obtain only coverage from a bounded, source-resolution rendering. This avoids
        // treating the object's page placement as its pixel dimensions or baking in white paper.
        drop(_bitmap);
        if width as f32 as u32 != width || height as f32 as u32 != height {
            return Err(failure(
                "The image dimensions cannot be represented exactly for its alpha mask.",
            ));
        }
        let matrix = api.get_fs_matrix_from_matrix(&pdfium_render::prelude::PdfMatrix::new(
            width as f32,
            0.0,
            0.0,
            height as f32,
            0.0,
            0.0,
        ));
        // SAFETY: this isolated document is never published. The live image's matrix is replaced
        // by checked exact pixel dimensions before GetRenderedBitmap can allocate its destination.
        if unsafe { api.FPDFPageObj_SetMatrix(object, &matrix) } == 0 {
            return Err(failure("The image alpha transform is unavailable."));
        }
        // SAFETY: document/page/image are live under PDFIUM_LOCK. The positive, axis-aligned
        // matrix bounds the allocation to the validated source width × height, at most 40 MP.
        let coverage = unsafe { api.FPDFImageObj_GetRenderedBitmap(document, page, object) };
        if coverage.is_null() {
            return Err(failure("The image alpha mask could not be decoded."));
        }
        // SAFETY: the owned coverage bitmap is destroyed once, before its page/document.
        let _coverage = OnDrop(Some(|| unsafe { api.FPDFBitmap_Destroy(coverage) }));
        // SAFETY: all metadata is read from this live bitmap, before any buffer is borrowed.
        let (cw, ch, cf, cs) = unsafe {
            (
                api.FPDFBitmap_GetWidth(coverage),
                api.FPDFBitmap_GetHeight(coverage),
                api.FPDFBitmap_GetFormat(coverage),
                api.FPDFBitmap_GetStride(coverage),
            )
        };
        if u32::try_from(cw).ok() != Some(width) || u32::try_from(ch).ok() != Some(height) {
            return Err(failure(
                "The image alpha dimensions disagree with its metadata.",
            ));
        }
        let channels = match cf {
            1 => 1,
            2 => 3,
            3 | 4 => 4,
            _ => return Err(failure("The image alpha bitmap format is unsupported.")),
        };
        let count = buffer_length(width, height, cs, channels)?;
        // SAFETY: coverage is live with validated positive dimensions/stride/length; it owns the
        // returned buffer until the RAII destroy, with no concurrent PDFium calls under the lock.
        let data = unsafe { api.FPDFBitmap_GetBuffer(coverage) };
        if data.is_null() {
            return Err(failure("The image alpha buffer is unavailable."));
        }
        // SAFETY: the non-null buffer has exactly the validated native extent above.
        let coverage = unsafe { std::slice::from_raw_parts(data.cast::<u8>(), count) };
        if cf == 4 {
            for (row, output) in coverage
                .chunks_exact(usize::try_from(cs).map_err(pdf_error)?)
                .zip(rgba.chunks_exact_mut(usize::try_from(width).map_err(pdf_error)? * 4))
            {
                for (input, output) in row[..output.len()]
                    .as_chunks::<4>()
                    .0
                    .iter()
                    .zip(output.as_chunks_mut::<4>().0.iter_mut())
                {
                    output[3] = input[3];
                }
            }
        }
    }
    Ok(Pixels {
        width,
        height,
        rgba,
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn dimensions_and_native_stride_are_checked_without_pixel_allocation() {
        for (w, h) in [(0, 1), (1, 0), (u32::MAX, 2), (1, u32::MAX), (8192, 8192)] {
            assert!(rgba_length(w, h).is_err());
        }
        assert_eq!(rgba_length(8000, 5000).unwrap(), 160_000_000);
        assert!(buffer_length(4, 2, -16, 4).is_err());
        assert!(buffer_length(4, 2, 15, 4).is_err());
        assert!(buffer_length(4, 2, i32::MAX, 4).is_err());
        assert_eq!(buffer_length(3, 2, 12, 3).unwrap(), 24);
    }
}

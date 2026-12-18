//! Reduce an immutable source snapshot. Only ordinary RGB image XObjects participate in
//! lossy encoding. Page commands, text, forms, and annotation appearances stay editable.
use crate::forms::{document_is_encrypted, load_document, resolve};
use crate::redaction::{compose, matrix_operands, page_resources};
use crate::rewrite::{TextComparison, verify_document_equivalence};
use crate::writeback::{OutputMode, write_rewritten_pdf};
use lopdf::{Dictionary, Document, Object, ObjectId, Stream, content::Content};
use lyra_reader_core::{ErrorCode, LyraReaderError, Result};
use sha2::{Digest, Sha256};
use std::{collections::HashMap, io::Write, path::Path};

pub struct ReducedPdf {
    pub original_size: u64,
    bytes: Vec<u8>,
}

impl ReducedPdf {
    pub fn size(&self) -> u64 {
        if self.bytes.is_empty() {
            self.original_size
        } else {
            self.bytes.len() as u64
        }
    }

    pub fn save(&self, source: &Path, destination: &Path) -> Result<()> {
        if self.bytes.is_empty() {
            return Err(LyraReaderError::new(
                ErrorCode::InvalidArgument,
                "This PDF is already as small as this setting allows.",
            ));
        }
        write_rewritten_pdf(
            source,
            destination,
            OutputMode::Copy,
            |file| file.write_all(&self.bytes).map_err(io_error),
            |path| verify_document_equivalence(source, path, None, TextComparison::Exact),
        )?;
        Ok(())
    }
}

fn io_error(error: std::io::Error) -> LyraReaderError {
    LyraReaderError::new(ErrorCode::Io, "Could not prepare the reduced PDF")
        .with_detail(error.to_string())
}

pub struct ImageInput {
    pub data: Vec<u8>,
    pub jpeg: bool,
    pub width: u32,
    pub height: u32,
    pub target_width: u32,
    pub target_height: u32,
}

/// The caller provides the platform JPEG encoder. None as the resolution selects lossless.
pub fn prepare(
    source: &Path,
    ppi: Option<u32>,
    encode: impl Fn(ImageInput) -> Option<Vec<u8>>,
    cancelled: impl Fn() -> bool,
) -> Result<ReducedPdf> {
    let check = || {
        if cancelled() {
            Err(LyraReaderError::new(
                ErrorCode::InvalidArgument,
                "Compression cancelled",
            ))
        } else {
            Ok(())
        }
    };
    check()?;
    let original_size = source.metadata().map_err(io_error)?.len();
    let mut doc = load_document(source, None)?;
    if document_is_encrypted(&doc) {
        return Err(LyraReaderError::new(
            ErrorCode::Encrypted,
            "Cannot reduce an encrypted PDF.",
        ));
    }
    if crate::rewrite::has_signature_material(&doc)? {
        return Err(LyraReaderError::new(
            ErrorCode::ReadOnly,
            "Compression would invalidate the digital signature.",
        ));
    }
    if let Some(ppi) = ppi {
        let mut uses = Placements::default();
        for page in doc.page_iter() {
            check()?;
            let Some(resources) = page_resources(&doc, page) else {
                continue;
            };
            let unit = doc
                .get_dictionary(page)
                .and_then(|d| d.get(b"UserUnit"))
                .and_then(Object::as_float)
                .unwrap_or(1.) as f64;
            let Ok(content) = doc.get_page_content_with_limit(page, CONTENT_LIMIT) else {
                continue;
            };
            uses.visit(&doc, resources, &content, [unit, 0., 0., unit, 0., 0.], 0);
        }
        for (id, size) in uses.images {
            check()?;
            if let Some(Object::Stream(stream)) = doc.objects.get(&id)
                && let Some(input) = image_input(&doc, stream, size, ppi)
            {
                let (w, h) = (input.target_width, input.target_height);
                if let Some(data) = encode(input)
                    && data.starts_with(&[0xff, 0xd8])
                    && data.len() < stream.content.len()
                    && let Some(Object::Stream(stream)) = doc.objects.get_mut(&id)
                {
                    stream.set_content(data);
                    stream.dict.set("Width", w);
                    stream.dict.set("Height", h);
                    stream
                        .dict
                        .set("Filter", Object::Name(b"DCTDecode".to_vec()));
                    stream.dict.remove(b"DecodeParms");
                    // Only opaque soft masks pass image_input. Other images may share
                    // the mask, so unlink it here and let prune_objects handle it.
                    stream.dict.remove(b"SMask");
                }
            }
        }
    }
    check()?;
    deduplicate(&mut doc);
    doc.prune_objects();
    // Avoid introducing filters on metadata packets or external streams.
    for object in doc.objects.values_mut() {
        if let Object::Stream(stream) = object
            && stream.allows_compression
            && !stream.dict.has_type(b"Metadata")
            && !stream.dict.has(b"F")
            && !stream.dict.has(b"Filter")
        {
            check()?;
            let _ = stream.compress();
        }
    }
    check()?;
    let mut bytes = Vec::new();
    // Keep compact PDFs compact. The default writer expands every packed object
    // (often thousands of links and destinations in a paper) into a standalone one.
    if doc
        .reference_table
        .entries
        .values()
        .any(|e| e.is_compressed())
    {
        doc.save_modern(&mut bytes).map_err(io_error)?;
    } else {
        doc.save_to(&mut bytes).map_err(io_error)?;
    }
    if bytes.len() as u64 >= original_size {
        bytes = Vec::new();
    }
    Ok(ReducedPdf {
        original_size,
        bytes,
    })
}

// Compare the complete image dictionary as well as the stream. Equal samples with different
// masks, colour spaces or decode arrays are not equivalent. Avoid identity-bearing images.
fn deduplicate(doc: &mut Document) {
    let mut seen = HashMap::new();
    let mut aliases = HashMap::new();
    for (&id, obj) in &doc.objects {
        let Object::Stream(s) = obj else { continue };
        if !s.dict.has_type(b"XObject")
            || s.dict.get(b"Subtype").and_then(Object::as_name).ok() != Some(b"Image")
            || s.dict.has(b"StructParent")
            || s.dict.has(b"ID")
            || s.dict.has(b"Metadata")
        {
            continue;
        }
        let first = *seen.entry(Sha256::digest(&s.content)).or_insert(id);
        if first != id
            && let Object::Stream(other) = &doc.objects[&first]
            && other.dict == s.dict
            && other.content == s.content
        {
            aliases.insert(id, first);
        }
    }
    if !aliases.is_empty() {
        doc.traverse_objects(|object| {
            if let Object::Reference(id) = object
                && let Some(&canonical) = aliases.get(id)
            {
                *id = canonical;
            }
        });
    }
}

// Some PDF producers attach an all-white alpha plane to every exported figure.
// Only accept plain 8-bit grayscale alpha with a known sample layout and range.
fn opaque_soft_mask(
    doc: &Document,
    mask: &Object,
    width: u32,
    height: u32,
    pixels: usize,
) -> Option<()> {
    let mask = resolve(doc, mask)?.as_stream().ok()?;
    let d = &mask.dict;
    if d.get(b"Subtype").ok()?.as_name().ok()? != b"Image"
        || d.get(b"ColorSpace").ok()?.as_name().ok()? != b"DeviceGray"
        || d.get(b"BitsPerComponent").ok()?.as_i64().ok()? != 8
        || d.get(b"Width").ok()?.as_i64().ok()? != i64::from(width)
        || d.get(b"Height").ok()?.as_i64().ok()? != i64::from(height)
        || [
            b"Decode".as_slice(),
            b"DecodeParms",
            b"Matte",
            b"Mask",
            b"SMask",
            b"ImageMask",
            b"SMaskInData",
            b"F",
        ]
        .iter()
        .any(|key| d.has(key))
        || (d.has(b"Filter") && !matches!(mask.filters().ok()?.as_slice(), [b"FlateDecode"]))
    {
        return None;
    }
    let alpha = mask.get_plain_content_with_limit(pixels).ok()?;
    (alpha.len() == pixels && alpha.iter().all(|&v| v == 255)).then_some(())
}

fn image_input(
    doc: &Document,
    s: &Stream,
    (width_pt, height_pt): (f64, f64),
    ppi: u32,
) -> Option<ImageInput> {
    let d = &s.dict;
    if d.get(b"ColorSpace").ok()?.as_name().ok()? != b"DeviceRGB"
        || d.get(b"BitsPerComponent").ok()?.as_i64().ok()? != 8
        || [
            b"Mask".as_slice(),
            b"ImageMask",
            b"Decode",
            b"SMaskInData",
            b"F",
        ]
        .iter()
        .any(|key| d.has(key))
        || width_pt <= 0.
        || height_pt <= 0.
    {
        return None;
    }
    let width = u32::try_from(d.get(b"Width").ok()?.as_i64().ok()?).ok()?;
    let height = u32::try_from(d.get(b"Height").ok()?.as_i64().ok()?).ok()?;
    // Bound the decoded bitmap and the buffer lifted through UniFFI.
    let pixels = width.checked_mul(height)? as usize;
    if pixels == 0 || pixels > 40_000_000 || s.content.len() > 128 * 1024 * 1024 {
        return None;
    }
    if let Ok(mask) = d.get(b"SMask") {
        opaque_soft_mask(doc, mask, width, height, pixels)?;
    }
    let jpeg = if d.has(b"Filter") {
        match s.filters().ok()?.as_slice() {
            [b"DCTDecode"] => true,
            [b"FlateDecode"] => false,
            _ => return None,
        }
    } else {
        false
    };
    // PNG/TIFF predictors appear frequently on PDF images. Validate their row geometry
    // before asking lopdf to reverse them. Other decode parameters may change colours.
    if let Ok(params) = d.get(b"DecodeParms") {
        let params = params.as_dict().ok()?;
        if jpeg {
            if params.get(b"ColorTransform").ok()?.as_i64().ok()? != 1 {
                return None;
            }
        } else {
            let predictor = params
                .get(b"Predictor")
                .and_then(Object::as_i64)
                .unwrap_or(1);
            if !matches!(predictor, 1 | 2 | 10..=15)
                || (predictor != 1
                    && (params.get(b"Colors").ok()?.as_i64().ok()? != 3
                        || params.get(b"Columns").ok()?.as_i64().ok()? != i64::from(width)
                        || params
                            .get(b"BitsPerComponent")
                            .and_then(Object::as_i64)
                            .unwrap_or(8)
                            != 8))
            {
                return None;
            }
        }
    }
    let data = if jpeg {
        s.content.clone()
    } else {
        s.get_plain_content_with_limit(pixels * 3 + height as usize)
            .ok()?
    };
    if !jpeg && data.len() != pixels * 3 {
        return None;
    }
    let limit = |pt: f64, max: u32| ((pt * ppi as f64 / 72.).ceil() as u32).clamp(1, max);
    Some(ImageInput {
        data,
        jpeg,
        width,
        height,
        target_width: limit(width_pt, width),
        target_height: limit(height_pt, height),
    })
}

const CONTENT_LIMIT: usize = 16 * 1024 * 1024;

#[derive(Default)]
struct Placements {
    images: HashMap<ObjectId, (f64, f64)>,
    forms: usize,
}

impl Placements {
    // Image space is the unit square. Use the longest transformed axis across *all*
    // placements, including rotations, form matrices and graphics-state restores.
    fn visit(
        &mut self,
        doc: &Document,
        resources: &Dictionary,
        bytes: &[u8],
        mut matrix: [f64; 6],
        depth: usize,
    ) {
        let Some(objects) = resources
            .get(b"XObject")
            .ok()
            .and_then(|v| resolve(doc, v))
            .and_then(|v| v.as_dict().ok())
        else {
            return;
        };
        let Ok(content) = Content::decode(bytes) else {
            return;
        };
        let mut stack = Vec::new();
        for op in content.operations {
            match op.operator.as_str() {
                "q" => stack.push(matrix),
                "Q" => {
                    if let Some(saved) = stack.pop() {
                        matrix = saved
                    } else {
                        return;
                    }
                }
                "cm" => {
                    if let Some(m) = matrix_operands(&op.operands) {
                        matrix = compose(matrix, m)
                    }
                }
                "Do" => {
                    let Some(name) = op.operands.first().and_then(|o| o.as_name().ok()) else {
                        continue;
                    };
                    let Ok(id) = objects.get(name).and_then(Object::as_reference) else {
                        continue;
                    };
                    let Ok(stream) = doc.get_object(id).and_then(Object::as_stream) else {
                        continue;
                    };
                    match stream.dict.get(b"Subtype").and_then(Object::as_name) {
                        Ok(b"Image") => {
                            let size = self.images.entry(id).or_default();
                            size.0 = size.0.max(matrix[0].hypot(matrix[1]));
                            size.1 = size.1.max(matrix[2].hypot(matrix[3]));
                        }
                        Ok(b"Form") if depth < 16 && self.forms < 10000 => {
                            self.forms += 1;
                            let nested = stream
                                .dict
                                .get(b"Resources")
                                .ok()
                                .and_then(|v| resolve(doc, v))
                                .and_then(|v| v.as_dict().ok())
                                .unwrap_or(resources);
                            let m = stream
                                .dict
                                .get(b"Matrix")
                                .and_then(Object::as_array)
                                .ok()
                                .and_then(|a| matrix_operands(a))
                                .map_or(matrix, |m| compose(matrix, m));
                            if let Ok(bytes) = stream.get_plain_content_with_limit(CONTENT_LIMIT) {
                                self.visit(doc, nested, &bytes, m, depth + 1);
                            }
                        }
                        _ => {}
                    }
                }
                _ => {}
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use lopdf::dictionary;

    fn image() -> Stream {
        Stream::new(
            dictionary! {
                "Type" => "XObject", "Subtype" => "Image", "Width" => 800,
                "Height" => 600, "BitsPerComponent" => 8, "ColorSpace" => "DeviceRGB",
                "Filter" => "DCTDecode",
            },
            vec![0xff, 0xd8, 0xff, 0xd9],
        )
    }

    #[test]
    fn largest_use_includes_rotated_forms_and_restores_graphics_state() {
        let mut doc = Document::new();
        let id = doc.add_object(image());
        let form = doc.add_object(Stream::new(dictionary! {
            "Subtype" => "Form", "Matrix" => vec![0.into(), 2.into(), (-2).into(), 0.into(), 0.into(), 0.into()],
            "Resources" => dictionary! { "XObject" => dictionary! {"Photo" => id} },
        }, b"/Photo Do".to_vec()));
        let resources = dictionary! { "XObject" => dictionary! { "A" => id, "B" => form }};
        let mut uses = Placements::default();
        uses.visit(
            &doc,
            &resources,
            b"q 12 0 0 8 0 0 cm /A Do Q q 54 0 0 72 0 0 cm /B Do Q /A Do",
            [1., 0., 0., 1., 0., 0.],
            0,
        );
        assert_eq!(uses.images[&id], (144., 108.));
        let req = image_input(&doc, &image(), uses.images[&id], 300).unwrap();
        assert_eq!((req.target_width, req.target_height), (600, 450));
    }

    #[test]
    fn rounds_up_without_upscaling_and_skips_unresolved_masks() {
        let doc = Document::new();
        let mut s = image();
        let req = image_input(&doc, &s, (114., 400.), 150).unwrap();
        assert_eq!((req.target_width, req.target_height), (238, 600));
        s.dict.set("SMask", (1, 0));
        assert!(image_input(&doc, &s, (114., 400.), 150).is_none());
    }

    #[test]
    fn soft_mask_must_be_complete_and_fully_opaque() {
        let mut mask = Stream::new(
            dictionary! {
                "Subtype" => "Image", "Width" => 800, "Height" => 600,
                "BitsPerComponent" => 8, "ColorSpace" => "DeviceGray",
            },
            vec![255; 800 * 600],
        );
        let eligible = |mut mask: Stream| {
            let mut doc = Document::new();
            mask.compress().unwrap();
            let mut s = image();
            s.dict.set("SMask", doc.add_object(mask));
            image_input(&doc, &s, (144., 108.), 300).is_some()
        };
        assert!(eligible(mask.clone()));
        mask.content[123] = 254;
        assert!(!eligible(mask.clone()));
        mask.content[123] = 255;
        mask.dict.set("Decode", vec![1.into(), 0.into()]);
        assert!(!eligible(mask.clone()));
        mask.dict.remove(b"Decode");
        mask.content.pop();
        assert!(!eligible(mask));
    }

    #[test]
    fn packed_page_objects_stay_compressed_after_reduction() {
        use crate::test_support::{fixture, scratch};
        let directory = scratch("packed-reduction");
        let input = directory.join("packed.pdf");
        let mut doc = Document::load(fixture("link-borders.pdf")).unwrap();
        // Unreferenced data guarantees a saving without re-encoding any image.
        doc.add_object(Stream::new(dictionary! {}, vec![42; 100_000]));
        doc.save_modern(&mut std::fs::File::create(&input).unwrap())
            .unwrap();
        let result = prepare(&input, None, |_| panic!("unexpected encode"), || false).unwrap();
        let saved = Document::load_mem(&result.bytes).unwrap();
        assert_eq!(doc.get_pages(), saved.get_pages());
        assert!(
            saved
                .reference_table
                .entries
                .values()
                .any(|e| e.is_compressed())
        );
    }

    #[test]
    fn different_decode_arrays_are_never_merged() {
        let mut doc = Document::new();
        let a = doc.add_object(image());
        let mut inverted = image();
        inverted.dict.set(
            "Decode",
            vec![1.into(), 0.into(), 1.into(), 0.into(), 1.into(), 0.into()],
        );
        let b = doc.add_object(inverted);
        doc.trailer.set("Root", dictionary! {"A"=>a,"B"=>b});
        deduplicate(&mut doc);
        assert_eq!(
            doc.trailer
                .get(b"Root")
                .unwrap()
                .as_dict()
                .unwrap()
                .get(b"B")
                .unwrap()
                .as_reference()
                .unwrap(),
            b
        );
    }

    #[test]
    fn signed_and_password_protected_inputs_are_refused() {
        for name in [
            "signed-signature.pdf",
            "signed-docmdp.pdf",
            "form-fields-encrypted.pdf",
        ] {
            let path = Path::new(env!("CARGO_MANIFEST_DIR"))
                .join("../../tests/fixtures")
                .join(name);
            let result = prepare(&path, None, |_| panic!("unexpected encode"), || false);
            assert!(
                matches!(result,Err(err) if matches!(err.code, ErrorCode::ReadOnly | ErrorCode::Encrypted)),
                "{name}"
            );
        }
    }
}

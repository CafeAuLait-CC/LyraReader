//! Editing the page's actual objects, rather than painting an annotation over its content.
//!
//! Coordinates and object identities belong to one immutable source revision. A command is
//! applied to a separate working PDF, verified after reopening, then atomically published.
//! The caller keeps these working revisions for undo; final publication uses the existing
//! signature-aware page-edit transaction. Paragraphs are spatial groups, not single Tj strings.

use crate::backend::pdfium_instance;
use crate::rewrite::{TextComparison, verify_document_equivalence};
use crate::writeback::{OutputMode, write_rewritten_pdf};
use lyra_reader_core::{
    DocumentBackend, ErrorCode, LyraReaderError, PageIndex, RasterRequest, Rect, Result,
    Transform2D,
};
use pdfium_render::prelude::*;
use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};
use std::fs;
use std::path::Path;
mod drag_preview;
pub use drag_preview::{ContentDragPreview, content_drag_preview};
mod flat;
mod image_pixels;
mod layout;
mod links;
mod nested;

#[derive(Clone, Copy, Debug, Serialize, Deserialize, PartialEq)]
pub struct ContentBox {
    pub x: f64,
    pub y: f64,
    pub width: f64,
    pub height: f64,
}
impl ContentBox {
    fn rect(self) -> Rect {
        Rect::new(self.x, self.y, self.width, self.height)
    }
    fn union(self, other: Self) -> Self {
        Self::from(self.rect().union(other.rect()))
    }
    fn valid(self) -> bool {
        [self.x, self.y, self.width, self.height]
            .iter()
            .all(|v| v.is_finite())
            && self.width > 0.0
            && self.height > 0.0
            && self.width <= 1_000_000.0
            && self.height <= 1_000_000.0
            && self.x.abs() <= 10_000_000.0
            && self.y.abs() <= 10_000_000.0
    }
    fn top(self) -> f64 {
        self.y + self.height
    }
    fn right(self) -> f64 {
        self.x + self.width
    }
}
impl From<Rect> for ContentBox {
    fn from(r: Rect) -> Self {
        Self {
            x: r.origin.x,
            y: r.origin.y,
            width: r.size.width,
            height: r.size.height,
        }
    }
}

/// Pixel bounds of `crop` inside a bitmap of `width`×`height`.
///
/// The crop validator accepts `right`/`top` up to `1.000001` for producer rounding. Multiplying
/// that by a wide bitmap and rounding can put `x` at `width + 1`; the old `width - x` arithmetic
/// then underflowed (a debug panic, and a wrapped slice range in release). The starting pixel is
/// therefore checked against the bitmap, and the far edge is clamped to the pixels that remain.
fn crop_pixels(crop: &ContentBox, width: u32, height: u32) -> Result<(u32, u32, u32, u32)> {
    if width == 0 || height == 0 {
        return Err(failure("The crop target has no pixels."));
    }
    if !crop.valid() {
        return Err(failure("The crop must lie inside the image."));
    }

    let width_f = f64::from(width);
    let height_f = f64::from(height);
    let x = (crop.x * width_f).round();
    let y = (crop.y * height_f).round();
    if x < 0.0 || y < 0.0 || x >= width_f || y >= height_f {
        return Err(failure("The crop starts outside the image."));
    }
    let x = x as u32;
    let y = y as u32;
    let w = (crop.width * width_f).round().max(1.0);
    let h = (crop.height * height_f).round().max(1.0);
    // `as u32` saturates above `u32::MAX`; the `min` with the remaining pixels is what keeps
    // the far edge inside the bitmap when the crop overhangs it by the rounding allowance.
    let w = w.min(f64::from(width - x)) as u32;
    let h = h.min(f64::from(height - y)) as u32;
    if w == 0 || h == 0 {
        return Err(failure("The crop has no image pixels."));
    }
    Ok((x, y, w, h))
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct ContentItem {
    pub id: String,
    pub kind: String,
    pub bounds: ContentBox,
    pub text: String,
    pub font: String,
    pub size: f64,
    pub colour: [u8; 4],
    pub can_edit_text: bool,
    pub reason: Option<String>,
    pub paths: Vec<Vec<usize>>,
    pub baseline: f64,
    /// In display points, measured from the left edge of the body lines.
    #[serde(default)]
    pub first_line_indent: f64,
    pub link_page: Option<u32>,
    pub link_uri: Option<String>,
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct ContentPage {
    pub revision: String,
    pub page: u32,
    pub items: Vec<ContentItem>,
}

/// A content edit, in the engine's own terms. All rectangles are PDF user space.
///
/// The FFI's `ContentCommandRecord` is a field-for-field mirror of this enum; this type is not
/// serialized. Keeping the conversion at the boundary means the engine never sees a command that
/// was assembled from a JSON string.
#[derive(Clone, Debug, PartialEq)]
pub enum ContentCommand {
    Transform {
        revision: String,
        target: String,
        bounds: ContentBox,
        rotation: f64,
    },
    ReplaceText {
        revision: String,
        target: String,
        text: String,
        bounds: ContentBox,
        font: String,
        size: f64,
        colour: [u8; 4],
        alignment: u8,
    },
    InsertText {
        revision: String,
        text: String,
        bounds: ContentBox,
        font: String,
        size: f64,
        colour: [u8; 4],
        alignment: u8,
    },
    Delete {
        revision: String,
        target: String,
    },
    Redact {
        revision: String,
        bounds: ContentBox,
        blackout: bool,
    },
    InsertImage {
        revision: String,
        bounds: ContentBox,
        image_path: String,
    },
    ReplaceImage {
        revision: String,
        target: String,
        image_path: String,
    },
    CropImage {
        revision: String,
        target: String,
        crop: ContentBox,
    },
    SetLink {
        revision: String,
        target: Option<String>,
        bounds: ContentBox,
        page: Option<u32>,
        uri: Option<String>,
    },
}

fn failure(message: impl Into<String>) -> LyraReaderError {
    LyraReaderError::new(ErrorCode::InvalidArgument, message)
}
fn pdf_error(error: impl std::fmt::Display) -> LyraReaderError {
    LyraReaderError::new(ErrorCode::Internal, "PDF content operation failed")
        .with_detail(error.to_string())
}
fn fingerprint(bytes: &[u8]) -> String {
    Sha256::digest(bytes)
        .iter()
        .map(|b| format!("{b:02x}"))
        .collect()
}

pub fn inspect_content(source: &Path, page_index: u32) -> Result<ContentPage> {
    let bytes = fs::read(source).map_err(pdf_error)?;
    let pdfium = pdfium_instance()?;
    let frames = layout::frames(&bytes, page_index)?;
    let mut snapshot = {
        let _guard = crate::backend::lock_pdfium()?;
        let doc = pdfium
            .load_pdf_from_byte_slice(&bytes, None)
            .map_err(pdf_error)?;
        inspect_open(&doc, page_index, fingerprint(&bytes), &frames)?
    };
    links::append(source, page_index, &mut snapshot)?;
    layout::apply(&bytes, &mut snapshot)?;
    flat::append(&bytes, &mut snapshot)?;
    nested::apply_clips(&bytes, &mut snapshot)?;
    Ok(snapshot)
}

fn inspect_open(
    doc: &PdfDocument<'_>,
    index: u32,
    revision: String,
    frames: &[layout::Frame],
) -> Result<ContentPage> {
    let page = doc
        .pages()
        .get(index.try_into().map_err(pdf_error)?)
        .map_err(pdf_error)?;
    let text = page.text().map_err(pdf_error)?;
    // Group and lay out text in the reader's orientation, with an upward Y axis.
    // The public snapshot and every command still use unrotated PDF user space.
    let sheet = crate::backend::page_geometry(&page)
        .page_to_view(1.0)
        .then(Transform2D::scale(1.0, -1.0));
    let mut items = Vec::new();
    for (index, object) in page.objects().iter().enumerate() {
        collect(
            object,
            vec![index],
            PdfMatrix::IDENTITY,
            sheet,
            &text,
            &mut items,
            0,
        )?;
    }
    for item in &mut items {
        item.bounds = sheet.apply_rect(item.bounds.rect()).into();
    }
    // Edited frames retain their own line identities, even when their new height touches a
    // neighbouring paragraph. Otherwise spatial grouping merges the two on the next click.
    let framed = layout::take_frames(&mut items, frames, sheet);
    group_paragraphs(&mut items);
    items.extend(framed);
    let inverse = sheet
        .inverse()
        .ok_or_else(|| failure("The page transform is singular."))?;
    for item in &mut items {
        item.bounds = inverse.apply_rect(item.bounds.rect()).into();
    }
    Ok(ContentPage {
        revision,
        page: index,
        items,
    })
}

fn object_box(object: &PdfPageObject<'_>, parent: PdfMatrix) -> Result<ContentBox> {
    let r = object.bounds().map_err(pdf_error)?.to_rect();
    let corners = [
        (r.left(), r.bottom()),
        (r.left(), r.top()),
        (r.right(), r.bottom()),
        (r.right(), r.top()),
    ];
    let points: Vec<_> = corners
        .into_iter()
        .map(|(x, y)| parent.apply_to_points(x, y))
        .collect();
    let min_x = points
        .iter()
        .map(|(x, _)| f64::from(x.value))
        .fold(f64::INFINITY, f64::min);
    let max_x = points
        .iter()
        .map(|(x, _)| f64::from(x.value))
        .fold(f64::NEG_INFINITY, f64::max);
    let min_y = points
        .iter()
        .map(|(_, y)| f64::from(y.value))
        .fold(f64::INFINITY, f64::min);
    let max_y = points
        .iter()
        .map(|(_, y)| f64::from(y.value))
        .fold(f64::NEG_INFINITY, f64::max);
    Ok(ContentBox {
        x: min_x,
        y: min_y,
        width: max_x - min_x,
        height: max_y - min_y,
    })
}

fn collect(
    object: PdfPageObject<'_>,
    path: Vec<usize>,
    parent: PdfMatrix,
    sheet: Transform2D,
    text: &PdfPageText<'_>,
    out: &mut Vec<ContentItem>,
    depth: u8,
) -> Result<()> {
    if depth > 12 {
        return Err(failure("The page's graphics nesting is too deep to edit."));
    }
    let bounds = object_box(&object, parent)?;
    if !bounds.valid() {
        return Ok(());
    }
    let mut item = ContentItem {
        id: path
            .iter()
            .map(usize::to_string)
            .collect::<Vec<_>>()
            .join("."),
        kind: String::new(),
        bounds,
        text: String::new(),
        font: String::new(),
        size: 12.0,
        colour: [0, 0, 0, 255],
        can_edit_text: false,
        reason: None,
        first_line_indent: 0.0,
        baseline: 0.0,
        link_page: None,
        link_uri: None,
        paths: vec![path.clone()],
    };
    match &object {
        PdfPageObject::Text(o) => {
            item.text = text.for_object(o).trim().replace('\u{2}', "-");
            if item.text.trim().is_empty() || !o.is_visible() {
                return Ok(());
            }
            item.kind = "text".into();
            item.font = o.font().name();
            item.size = f64::from(o.unscaled_font_size().value);
            if let Ok(c) = o.fill_color() {
                item.colour = [c.red(), c.green(), c.blue(), c.alpha()];
            }
            let matrix = o.matrix().map_err(pdf_error)?;
            let combined = matrix.multiply(parent);
            let oriented = combined.multiply(pdf_matrix(sheet));
            item.baseline = f64::from(oriented.f());
            item.size *=
                f64::from((oriented.c() * oriented.c() + oriented.d() * oriented.d()).sqrt());
            item.can_edit_text = path.len() == 1
                && oriented.b().abs() < 0.001
                && oriented.c().abs() < 0.001
                && oriented.a() > 0.0
                && oriented.d() > 0.0
                && !item.font.contains("Type3");
            if !item.can_edit_text {
                item.reason =
                    Some("This graphic label can be moved; its text layout is preserved.".into());
            }
            out.push(item);
        }
        PdfPageObject::Image(_) => {
            item.kind = "image".into();
            out.push(item);
        }
        PdfPageObject::XObjectForm(form) => {
            item.kind = "graphic".into();
            out.push(item);
            let parent = form.matrix().map_err(pdf_error)?.multiply(parent);
            for (index, child) in form.iter().enumerate() {
                let mut child_path = path.clone();
                child_path.push(index);
                collect(child, child_path, parent, sheet, text, out, depth + 1)?;
            }
        }
        _ => {}
    }
    Ok(())
}

/// Join glyph fragments into visual lines, then adjacent lines in the same column. Large
/// horizontal holes (including erased content) remain boundaries instead of joining a paragraph.
fn group_paragraphs(items: &mut Vec<ContentItem>) {
    let mut text: Vec<_> = items.iter().filter(|i| i.kind == "text").cloned().collect();
    items.retain(|i| i.kind != "text");
    text.sort_by(|a, b| b.baseline.total_cmp(&a.baseline));
    let mut rows: Vec<Vec<ContentItem>> = Vec::new();
    for item in text {
        let row = rows.iter_mut().find(|row| {
            let first = &row[0];
            first.paths[0][..first.paths[0].len() - 1] == item.paths[0][..item.paths[0].len() - 1]
                && (first.baseline - item.baseline).abs() < first.size.max(item.size) * 0.18
        });
        if let Some(row) = row {
            row.push(item)
        } else {
            rows.push(vec![item])
        }
    }
    let mut lines: Vec<ContentItem> = Vec::new();
    for mut row in rows {
        row.sort_by(|a, b| a.bounds.x.total_cmp(&b.bounds.x));
        let mut line: Option<ContentItem> = None;
        for item in row {
            if let Some(current) = line.as_mut()
                && item.bounds.x - current.bounds.right() < item.size * 1.6
            {
                if item.bounds.x - current.bounds.right() > item.size * 0.18 {
                    current.text.push(' ')
                }
                merge_item(current, item, "");
            } else {
                if let Some(previous) = line.replace(item) {
                    lines.push(previous)
                }
            }
        }
        if let Some(line) = line {
            lines.push(line)
        }
    }
    let mut paragraphs: Vec<ContentItem> = Vec::new();
    for line in lines {
        let matching = paragraphs.iter_mut().rev().find(|p| {
            let overlap = p.bounds.right().min(line.bounds.right()) - p.bounds.x.max(line.bounds.x);
            // Only the first continuation may move left to establish the body margin.
            // Moving right by an indent starts a new paragraph, even at normal leading.
            let indent = p.bounds.x - line.bounds.x;
            let first_line = !p.text.contains('\n')
                && indent > 0.0
                && indent <= line.size * 3.0
                && p.bounds.width >= line.size * 4.0
                && p.bounds.right() >= line.bounds.right() - line.size * 2.0;
            p.paths[0][..p.paths[0].len() - 1] == line.paths[0][..line.paths[0].len() - 1]
                && (p.size - line.size).abs() < p.size * 0.15
                && p.font == line.font
                && (indent.abs() < line.size * 0.6 || first_line)
                && p.bounds.y - line.bounds.top() >= -line.size * 0.25
                && p.bounds.y - line.bounds.top() < line.size * 0.8
                && overlap > p.bounds.width.min(line.bounds.width) * 0.6
        });
        if let Some(p) = matching {
            let indent = p.bounds.x - line.bounds.x;
            if indent >= line.size * 0.6 {
                p.first_line_indent = indent;
            }
            merge_item(p, line, "\n");
        } else {
            paragraphs.push(line);
        }
    }
    items.extend(paragraphs);
}

fn merge_item(a: &mut ContentItem, b: ContentItem, separator: &str) {
    a.can_edit_text &= b.can_edit_text && a.font == b.font && (a.size - b.size).abs() < 0.5;
    if !a.can_edit_text && a.reason.is_none() {
        a.reason=Some("Mixed typography is preserved when moving this block. Select a simpler text block to edit its words.".into());
    }
    a.id.push(';');
    a.id.push_str(&b.id);
    a.bounds = a.bounds.union(b.bounds);
    a.text.push_str(separator);
    a.text.push_str(&b.text);
    a.paths.extend(b.paths);
}

/// Build and verify a working revision. Never writes to the source or silently rebases stale
/// object indices onto a newer file. Final save/replace is the page-edit publisher's job.
///
/// A redaction that would have to replace a page with an image is refused: the confirmation
/// belongs to the caller, which can ask and then call [`edit_content_allowing_raster`]. The
/// returned report is `Some` for a redaction and `None` for every other command.
pub fn edit_content(
    source: &Path,
    destination: &Path,
    page_index: u32,
    command: &ContentCommand,
) -> Result<Option<crate::RedactionReport>> {
    edit_content_with_redaction(source, destination, page_index, command, false)
}

/// Stages a content edit, allowing a redaction to rasterise the pages that need it.
///
/// This is [`edit_content`] after the reader has explicitly accepted that the affected pages
/// lose their text layer. The returned report is the engine's own record of which pages were
/// actually rasterised, not a prediction.
pub fn edit_content_allowing_raster(
    source: &Path,
    destination: &Path,
    page_index: u32,
    command: &ContentCommand,
) -> Result<Option<crate::RedactionReport>> {
    edit_content_with_redaction(source, destination, page_index, command, true)
}

/// The pages `command` would have to rasterise, without writing anything.
pub fn content_redaction_raster_pages(
    source: &Path,
    page_index: u32,
    command: &ContentCommand,
) -> Result<Vec<u32>> {
    let (bounds, revision) = match command {
        ContentCommand::Redact {
            bounds, revision, ..
        } => (bounds, revision),
        _ => return Err(failure("Only a redaction can rasterise a page.")),
    };
    let snapshot = inspect_content(source, page_index)?;
    if revision != &snapshot.revision {
        return Err(failure(
            "The document changed; reload its edit objects before trying again.",
        ));
    }
    if !bounds.valid() {
        return Err(failure(
            "The edited region must have finite coordinates and a positive size.",
        ));
    }
    crate::redaction::raster_pages_for_redaction(
        source,
        &[crate::RedactionArea::new(page_index, bounds.rect())],
    )
}

fn edit_content_with_redaction(
    source: &Path,
    destination: &Path,
    page_index: u32,
    command: &ContentCommand,
    allow_raster: bool,
) -> Result<Option<crate::RedactionReport>> {
    let snapshot = inspect_content(source, page_index)?;
    let (revision, target) = match command {
        ContentCommand::Transform {
            revision, target, ..
        }
        | ContentCommand::ReplaceText {
            revision, target, ..
        }
        | ContentCommand::Delete { revision, target }
        | ContentCommand::ReplaceImage {
            revision, target, ..
        }
        | ContentCommand::CropImage {
            revision, target, ..
        } => (revision, Some(target)),
        ContentCommand::InsertText { revision, .. }
        | ContentCommand::Redact { revision, .. }
        | ContentCommand::InsertImage { revision, .. } => (revision, None),
        ContentCommand::SetLink {
            revision, target, ..
        } => (revision, target.as_ref()),
    };
    if revision != &snapshot.revision {
        return Err(failure(
            "The document changed; reload its edit objects before trying again.",
        ));
    }
    let item = target
        .map(|id| {
            snapshot
                .items
                .iter()
                .find(|i| &i.id == id)
                .ok_or_else(|| failure("The selected page object no longer exists."))
        })
        .transpose()?;
    let old = item.map(|i| i.bounds);
    let new = match command {
        ContentCommand::Transform { bounds, .. }
        | ContentCommand::ReplaceText { bounds, .. }
        | ContentCommand::InsertText { bounds, .. }
        | ContentCommand::Redact { bounds, .. }
        | ContentCommand::InsertImage { bounds, .. } => Some(*bounds),
        ContentCommand::SetLink { bounds, .. } => Some(*bounds),
        _ => None,
    };
    if new.is_some_and(|r| !r.valid()) {
        return Err(failure(
            "The edited region must have finite coordinates and a positive size.",
        ));
    }
    let rotated = if let ContentCommand::Transform {
        bounds, rotation, ..
    } = command
    {
        if !rotation.is_finite() {
            return Err(failure("Rotation must be finite."));
        }
        let (sin, cos) = rotation.to_radians().sin_cos();
        let width = bounds.width * cos.abs() + bounds.height * sin.abs();
        let height = bounds.width * sin.abs() + bounds.height * cos.abs();
        Some(ContentBox {
            x: bounds.x + (bounds.width - width) / 2.0,
            y: bounds.y + (bounds.height - height) / 2.0,
            width,
            height,
        })
    } else {
        None
    };
    let allowed = old
        .into_iter()
        .chain(new)
        .chain(rotated)
        .reduce(ContentBox::union)
        .ok_or_else(|| failure("No editable area was selected."))?;
    let bytes = fs::read(source).map_err(pdf_error)?;
    if fingerprint(&bytes) != snapshot.revision {
        return Err(failure("The source changed while preparing this edit."));
    }
    if let ContentCommand::Redact {
        bounds, blackout, ..
    } = command
    {
        let fill = if *blackout {
            crate::redaction::RedactionFill::Blackout
        } else {
            crate::redaction::RedactionFill::Erase
        };
        let report = crate::redaction::stage_content_redaction(
            source,
            destination,
            &[crate::RedactionArea::new(page_index, bounds.rect())],
            fill,
            &bytes,
            allow_raster,
        )?;
        return Ok(Some(report));
    }
    // The writer can grow a text frame while keeping its top and wrapping width stable.
    // Persist and verify that actual frame, rather than the original ink-sized rectangle.
    let mut fitted_command = command.clone();
    let mut written_lines = Vec::new();
    let built = build_revision(
        &bytes,
        page_index,
        &mut fitted_command,
        item,
        &mut written_lines,
    )?;
    let command = &fitted_command;
    let new = match command {
        ContentCommand::ReplaceText { bounds, .. } | ContentCommand::InsertText { bounds, .. } => {
            Some(*bounds)
        }
        _ => new,
    };
    let allowed = new.map_or(allowed, |bounds| allowed.union(bounds));
    let mut parsed = lopdf::Document::load_mem(&built).map_err(pdf_error)?;
    layout::update(&mut parsed, page_index, command, item, &written_lines)?;
    parsed.prune_objects();
    let mut output = Vec::new();
    parsed.save_to(&mut output).map_err(pdf_error)?;
    write_rewritten_pdf(
        source,
        destination,
        OutputMode::WorkingRevision,
        |file| std::io::Write::write_all(file, &output).map_err(pdf_error),
        |saved| {
            if fingerprint(&fs::read(source).map_err(pdf_error)?) != snapshot.revision {
                return Err(failure("The source changed during this edit."));
            }
            verify_document_equivalence(source, saved, None, TextComparison::CallerVerified)?;
            verify_pixels(source, saved, page_index, allowed)?;
            if let ContentCommand::ReplaceText { text, .. }
            | ContentCommand::InsertText { text, .. } = command
            {
                let compact = |s: &str| {
                    s.chars()
                        .filter(|c| !c.is_whitespace())
                        .map(|c| if c == '\u{2}' { '-' } else { c })
                        .collect::<String>()
                };
                // Verify the independently extracted frame, not every glyph inside its
                // rectangle: a growing frame can overlap a neighbour, whose glyphs otherwise
                // interleave with the requested words and falsely look like font corruption.
                let reopened = inspect_content(saved, page_index)?;
                let requested = compact(text);
                if !requested.is_empty()
                    && !reopened.items.iter().any(|item| {
                        item.kind == "text"
                            && compact(&item.text) == requested
                            && new.is_some_and(|r| {
                                (item.bounds.x - r.x).abs() < 4.0
                                    && (item.bounds.top() - r.top()).abs() < 4.0
                            })
                    })
                {
                    return Err(failure(
                        "The original font cannot encode this text. Choose an installed editor font and try again.",
                    ));
                }
            }
            Ok(())
        },
    )?;
    Ok(None)
}

fn build_revision(
    bytes: &[u8],
    index: u32,
    command: &mut ContentCommand,
    item: Option<&ContentItem>,
    written_lines: &mut Vec<String>,
) -> Result<Vec<u8>> {
    if let Some(group) = item.filter(|i| i.id.starts_with("group:")) {
        let (bytes, item) = flat::materialize(bytes, index, group)?;
        return build_revision(&bytes, index, command, Some(&item), written_lines);
    }
    if let ContentCommand::CropImage { crop, .. } = command
        && let Some(item) = item.filter(|i| i.kind == "graphic")
    {
        return nested::crop_graphic(bytes, index, item, *crop);
    }
    if matches!(command, ContentCommand::SetLink { .. }) || item.is_some_and(|i| i.kind == "link") {
        return links::rewrite(bytes, index, command, item);
    }
    if let ContentCommand::Transform {
        bounds, rotation, ..
    } = command
    {
        let item = item.ok_or_else(|| failure("No object selected."))?;
        if item.paths.iter().any(|p| p.len() > 1) {
            if !rotation.is_finite() {
                return Err(failure("Rotation must be finite."));
            }
            let old = item.bounds;
            let sx = bounds.width / old.width;
            let sy = bounds.height / old.height;
            let (sin, cos) = rotation.to_radians().sin_cos();
            let cx = bounds.x + bounds.width / 2.0;
            let cy = bounds.y + bounds.height / 2.0;
            let scale = PdfMatrix::new(
                sx as f32,
                0.0,
                0.0,
                sy as f32,
                (bounds.x - old.x * sx) as f32,
                (bounds.y - old.y * sy) as f32,
            );
            let rotate = PdfMatrix::new(
                cos as f32,
                sin as f32,
                -sin as f32,
                cos as f32,
                (cx - cos * cx + sin * cy) as f32,
                (cy - sin * cx - cos * cy) as f32,
            );
            let mut output = bytes.to_vec();
            for path in &item.paths {
                output = nested::rewrite_path(&output, index, path, scale.multiply(rotate))?;
            }
            return Ok(output);
        }
    }
    let mut crop_source_pixels = if let ContentCommand::CropImage { crop, .. } = command {
        if !crop.valid()
            || crop.x < 0.0
            || crop.y < 0.0
            || crop.right() > 1.000001
            || crop.top() > 1.000001
        {
            return Err(failure("The crop must lie inside the image."));
        }
        let item = item.ok_or_else(|| failure("No image selected."))?;
        if item.paths.len() != 1 || item.paths[0].len() != 1 {
            return Err(failure("Select a top-level bitmap image to crop it."));
        }
        // Decode before the writer takes PDFIUM_LOCK; the pixel reader takes the same lock.
        Some(image_pixels::read(bytes, index, &item.paths[0])?)
    } else {
        None
    };
    // PDF contents arrays are one continuous program. PDFium regenerates dirty streams
    // independently, which can discard text/graphics state inherited by an untouched stream.
    // Give the edited page one stream before loading it; object order and operators stay intact.
    let bytes = joined_page_contents(bytes, index)?;
    let pdfium = pdfium_instance()?;
    let _guard = crate::backend::lock_pdfium()?;
    let mut doc = pdfium
        .load_pdf_from_byte_slice(&bytes, None)
        .map_err(pdf_error)?;
    let mut page = doc
        .pages()
        .get(index.try_into().map_err(pdf_error)?)
        .map_err(pdf_error)?;
    let sheet = crate::backend::page_geometry(&page)
        .page_to_view(1.0)
        .then(Transform2D::scale(1.0, -1.0));
    let sheet_inverse = sheet
        .inverse()
        .ok_or_else(|| failure("The page transform is singular."))?;
    let from_sheet = pdf_matrix(sheet_inverse);
    page.set_content_regeneration_strategy(PdfPageContentRegenerationStrategy::Manual);
    match command {
        ContentCommand::Transform {
            bounds, rotation, ..
        } => {
            let item = item.ok_or_else(|| failure("No object selected."))?;
            if !rotation.is_finite() {
                return Err(failure("Rotation must be finite."));
            }
            let old = item.bounds;
            let sx = bounds.width / old.width;
            let sy = bounds.height / old.height;
            let radians = rotation.to_radians();
            let (sin, cos) = radians.sin_cos();
            let cx = bounds.x + bounds.width / 2.0;
            let cy = bounds.y + bounds.height / 2.0;
            let scale = PdfMatrix::new(
                sx as f32,
                0.0,
                0.0,
                sy as f32,
                (bounds.x - old.x * sx) as f32,
                (bounds.y - old.y * sy) as f32,
            );
            let rotate = PdfMatrix::new(
                cos as f32,
                sin as f32,
                -sin as f32,
                cos as f32,
                (cx - cos * cx + sin * cy) as f32,
                (cy - sin * cx - cos * cy) as f32,
            );
            let transform = scale.multiply(rotate);
            for path in &item.paths {
                transform_path(&page, path, transform)?;
            }
        }
        ContentCommand::ReplaceText {
            text,
            bounds,
            font,
            size,
            colour,
            alignment,
            ..
        }
        | ContentCommand::InsertText {
            text,
            bounds,
            font,
            size,
            colour,
            alignment,
            ..
        } => {
            if item.is_some_and(|i| !i.can_edit_text) {
                return Err(failure(
                    "This block can be moved, but its mixed or graphic text cannot be replaced.",
                ));
            }
            let token = if font == "Original" {
                let item = item.ok_or_else(|| failure("Choose a font for new text."))?;
                let object = page.objects().get(item.paths[0][0]).map_err(pdf_error)?;
                object
                    .as_text_object()
                    .ok_or_else(|| failure("The object is no longer text."))?
                    .font()
                    .token()
            } else {
                choose_font(&mut doc, font)?
            };
            if font == "LyraReader Sans SC"
                && !crate::appearance_font::missing_glyphs(text)?.is_empty()
            {
                return Err(failure(
                    "The editor font does not contain every character. Choose another font or simplify this text.",
                ));
            }
            let mut text_bounds: ContentBox = sheet.apply_rect(bounds.rect()).into();
            let (objects, lines) = layout_text(
                &doc,
                text,
                &mut text_bounds,
                token,
                *size,
                *colour,
                *alignment,
                item.map_or(0.0, |i| i.first_line_indent),
            )?;
            *written_lines = lines;
            // Sheet Y points upwards; the page's visible bottom is -height. Text stays
            // editable in the native draft when it reaches that edge instead of disappearing
            // into an off-page PDF object.
            let page_height = crate::backend::page_geometry(&page).view_size(1.0).height;
            if text_bounds.y < -page_height - 1.0 {
                return Err(failure(
                    "This text reaches the page edge. Widen the frame or reduce the font size; your draft is preserved.",
                ));
            }
            *bounds = sheet_inverse.apply_rect(text_bounds.rect()).into();
            if let Some(item) = item {
                remove_top_level(&mut page, &item.paths)?;
            }
            for mut object in objects {
                object
                    .transform(
                        from_sheet.a(),
                        from_sheet.b(),
                        from_sheet.c(),
                        from_sheet.d(),
                        from_sheet.e(),
                        from_sheet.f(),
                    )
                    .map_err(pdf_error)?;
                page.objects_mut()
                    .add_text_object(object)
                    .map_err(pdf_error)?;
            }
        }
        ContentCommand::Delete { .. } => remove_top_level(
            &mut page,
            &item.ok_or_else(|| failure("No object selected."))?.paths,
        )?,
        ContentCommand::Redact { .. } => unreachable!("redactions use the glyph-removal writer"),
        ContentCommand::SetLink { .. } => unreachable!("links use the annotation writer"),
        ContentCommand::InsertImage {
            bounds, image_path, ..
        } => {
            let (width, height, rgba) = decode_png(Path::new(image_path))?;
            let bounds: ContentBox = sheet.apply_rect(bounds.rect()).into();
            let matrix = PdfMatrix::new(
                bounds.width as f32,
                0.0,
                0.0,
                bounds.height as f32,
                bounds.x as f32,
                bounds.y as f32,
            )
            .multiply(from_sheet);
            let image = new_image(&doc, width, height, rgba, matrix)?;
            page.objects_mut()
                .add_image_object(image)
                .map_err(pdf_error)?;
        }
        ContentCommand::ReplaceImage { image_path, .. } => {
            let item = item.ok_or_else(|| failure("No image selected."))?;
            if item.paths.len() != 1 || item.paths[0].len() != 1 {
                return Err(failure(
                    "Select a top-level image or its complete graphic to replace it.",
                ));
            }
            let matrix = {
                let object = page.objects().get(item.paths[0][0]).map_err(pdf_error)?;
                if let Some(image) = object.as_image_object() {
                    image.matrix().map_err(pdf_error)?
                } else if item.kind == "graphic" {
                    PdfMatrix::new(
                        item.bounds.width as f32,
                        0.0,
                        0.0,
                        item.bounds.height as f32,
                        item.bounds.x as f32,
                        item.bounds.y as f32,
                    )
                } else {
                    return Err(failure("The selection is not an image."));
                }
            };
            let (width, height, rgba) = decode_png(Path::new(image_path))?;
            let image = new_image(&doc, width, height, rgba, matrix)?;
            remove_top_level(&mut page, &item.paths)?;
            page.objects_mut()
                .add_image_object(image)
                .map_err(pdf_error)?;
        }
        ContentCommand::CropImage { crop, .. } => {
            let item = item.ok_or_else(|| failure("No image selected."))?;
            let matrix = {
                let object = page.objects().get(item.paths[0][0]).map_err(pdf_error)?;
                let image = object
                    .as_image_object()
                    .ok_or_else(|| failure("Cropping requires a bitmap image."))?;
                image.matrix().map_err(pdf_error)?
            };
            let image_pixels::Pixels {
                width,
                height,
                rgba,
            } = crop_source_pixels
                .take()
                .ok_or_else(|| failure("The checked image pixels are unavailable."))?;
            let (x, y, w, h) = crop_pixels(crop, width, height)?;
            let mut pixels = Vec::new();
            pixels
                .try_reserve_exact(image_pixels::rgba_length(w, h)?)
                .map_err(|_| failure("There is not enough memory to crop this image."))?;
            for row in y..y + h {
                let start = ((row * width + x) * 4) as usize;
                pixels.extend_from_slice(&rgba[start..start + w as usize * 4]);
            }
            let crop_matrix = PdfMatrix::new(
                w as f32 / width as f32,
                0.0,
                0.0,
                h as f32 / height as f32,
                x as f32 / width as f32,
                1.0 - (y + h) as f32 / height as f32,
            )
            .multiply(matrix);
            let image = new_image(&doc, w, h, pixels, crop_matrix)?;
            remove_top_level(&mut page, &item.paths)?;
            page.objects_mut()
                .add_image_object(image)
                .map_err(pdf_error)?;
        }
    }
    page.regenerate_content().map_err(pdf_error)?;
    drop(page);
    doc.save_to_bytes().map_err(pdf_error)
}

fn joined_page_contents(bytes: &[u8], index: u32) -> Result<std::borrow::Cow<'_, [u8]>> {
    let mut document = lopdf::Document::load_mem(bytes).map_err(pdf_error)?;
    let page = document
        .get_pages()
        .get(&(index + 1))
        .copied()
        .ok_or_else(|| failure("The requested page does not exist."))?;
    if document.get_page_contents(page).len() <= 1 {
        return Ok(std::borrow::Cow::Borrowed(bytes));
    }
    let contents = document.get_page_content(page);
    let stream = document.add_object(lopdf::Stream::new(lopdf::Dictionary::new(), contents));
    document
        .get_dictionary_mut(page)
        .map_err(pdf_error)?
        .set("Contents", stream);
    let mut output = Vec::new();
    document.save_to(&mut output).map_err(pdf_error)?;
    Ok(std::borrow::Cow::Owned(output))
}

fn pdf_matrix(t: Transform2D) -> PdfMatrix {
    PdfMatrix::new(
        t.a as f32,
        t.b as f32,
        t.c as f32,
        t.d as f32,
        t.tx as f32,
        t.ty as f32,
    )
}

fn decode_png(path: &Path) -> Result<(u32, u32, Vec<u8>)> {
    let mut decoder = png::Decoder::new(std::io::BufReader::new(
        fs::File::open(path).map_err(pdf_error)?,
    ));
    decoder.set_transformations(png::Transformations::EXPAND | png::Transformations::STRIP_16);
    let mut reader = decoder.read_info().map_err(pdf_error)?;
    let info = reader.info();
    let rgba_length = image_pixels::rgba_length(info.width, info.height)?;
    let output_length = reader
        .output_buffer_size()
        .filter(|&length| length <= rgba_length)
        .ok_or_else(|| failure("The image is too large."))?;
    let mut buffer = Vec::new();
    buffer
        .try_reserve_exact(output_length)
        .map_err(|_| failure("There is not enough memory to decode this image."))?;
    buffer.resize(output_length, 0);
    let info = reader.next_frame(&mut buffer).map_err(pdf_error)?;
    let samples = &buffer[..info.buffer_size()];
    let mut rgba = Vec::new();
    rgba.try_reserve_exact(rgba_length)
        .map_err(|_| failure("There is not enough memory to decode this image."))?;
    match info.color_type {
        png::ColorType::Rgba => rgba.extend_from_slice(samples),
        png::ColorType::Rgb => {
            for p in samples.as_chunks::<3>().0 {
                rgba.extend_from_slice(&[p[0], p[1], p[2], 255])
            }
        }
        png::ColorType::Grayscale => {
            for p in samples {
                rgba.extend_from_slice(&[*p, *p, *p, 255])
            }
        }
        png::ColorType::GrayscaleAlpha => {
            for p in samples.as_chunks::<2>().0 {
                rgba.extend_from_slice(&[p[0], p[0], p[0], p[1]])
            }
        }
        _ => {
            return Err(failure(
                "Convert this image to RGB PNG before inserting it.",
            ));
        }
    }
    Ok((info.width, info.height, rgba))
}
fn new_image<'a>(
    doc: &PdfDocument<'a>,
    width: u32,
    height: u32,
    mut rgba: Vec<u8>,
    matrix: PdfMatrix,
) -> Result<PdfPageImageObject<'a>> {
    if rgba.len() != image_pixels::rgba_length(width, height)? {
        return Err(failure("The image pixel buffer has an invalid length."));
    }
    for pixel in rgba.as_chunks_mut::<4>().0 {
        pixel.swap(0, 2)
    }
    let bitmap = PdfBitmap::from_bytes(
        width.try_into().map_err(pdf_error)?,
        height.try_into().map_err(pdf_error)?,
        PdfBitmapFormat::BGRA,
        &mut rgba,
    )
    .map_err(pdf_error)?;
    let mut image = PdfPageImageObject::new(doc).map_err(pdf_error)?;
    image.set_bitmap(&bitmap).map_err(pdf_error)?;
    image.reset_matrix(matrix).map_err(pdf_error)?;
    Ok(image)
}

pub fn content_image(source: &Path, index: u32, target: &str, revision: &str) -> Result<Vec<u8>> {
    content_image_from_bytes(
        &fs::read(source).map_err(pdf_error)?,
        index,
        target,
        revision,
    )
}

/// Reads the selected original bitmap from exactly these revision bytes. Image identity comes
/// from the same object walk as the editor; link/text layout postprocessing cannot change it.
pub fn content_image_from_bytes(
    bytes: &[u8],
    index: u32,
    target: &str,
    revision: &str,
) -> Result<Vec<u8>> {
    let actual_revision = fingerprint(bytes);
    if actual_revision != revision {
        return Err(failure("The image belongs to an older document revision."));
    }
    let frames = layout::frames(bytes, index)?;
    let snapshot = {
        let pdfium = pdfium_instance()?;
        let _guard = crate::backend::lock_pdfium()?;
        let document = pdfium
            .load_pdf_from_byte_slice(bytes, None)
            .map_err(pdf_error)?;
        inspect_open(&document, index, actual_revision, &frames)?
    };
    let item = snapshot
        .items
        .iter()
        .find(|i| i.id == target && i.kind == "image")
        .ok_or_else(|| failure("Select a bitmap image to export."))?;
    let path = item
        .paths
        .first()
        .ok_or_else(|| failure("The image path is empty."))?;
    let pixels = image_pixels::read(bytes, index, path)?;
    let mut output = Vec::new();
    {
        let mut encoder = png::Encoder::new(&mut output, pixels.width, pixels.height);
        encoder.set_color(png::ColorType::Rgba);
        encoder.set_depth(png::BitDepth::Eight);
        let mut writer = encoder.write_header().map_err(pdf_error)?;
        writer.write_image_data(&pixels.rgba).map_err(pdf_error)?;
    }
    Ok(output)
}

fn remove_top_level(page: &mut PdfPage<'_>, paths: &[Vec<usize>]) -> Result<()> {
    if paths.iter().any(|p| p.len() != 1) {
        return Err(failure(
            "Deleting nested graphic content is not supported; move the label or select its whole graphic.",
        ));
    }
    let mut indices: Vec<_> = paths.iter().map(|p| p[0]).collect();
    indices.sort_unstable();
    indices.dedup();
    for index in indices.into_iter().rev() {
        page.objects_mut()
            .remove_object_at_index(index)
            .map_err(pdf_error)?;
    }
    Ok(())
}

fn transform_path(page: &PdfPage<'_>, path: &[usize], matrix: PdfMatrix) -> Result<()> {
    let object = page.objects().get(path[0]).map_err(pdf_error)?;
    transform_nested(object, &path[1..], matrix)
}
fn transform_nested(
    mut object: PdfPageObject<'_>,
    path: &[usize],
    matrix: PdfMatrix,
) -> Result<()> {
    if path.is_empty() {
        match &mut object {
            PdfPageObject::Text(o) => o.transform(
                matrix.a(),
                matrix.b(),
                matrix.c(),
                matrix.d(),
                matrix.e(),
                matrix.f(),
            ),
            PdfPageObject::Image(o) => o.transform(
                matrix.a(),
                matrix.b(),
                matrix.c(),
                matrix.d(),
                matrix.e(),
                matrix.f(),
            ),
            PdfPageObject::XObjectForm(o) => o.transform(
                matrix.a(),
                matrix.b(),
                matrix.c(),
                matrix.d(),
                matrix.e(),
                matrix.f(),
            ),
            PdfPageObject::Path(o) => o.transform(
                matrix.a(),
                matrix.b(),
                matrix.c(),
                matrix.d(),
                matrix.e(),
                matrix.f(),
            ),
            _ => return Err(failure("This object cannot be transformed.")),
        }
        .map_err(pdf_error)?;
    } else {
        let form = object
            .as_x_object_form_object_mut()
            .ok_or_else(|| failure("The graphic object hierarchy changed."))?;
        let parent = form.matrix().map_err(pdf_error)?;
        let inverse = parent.invert();
        let local = parent.multiply(matrix).multiply(inverse);
        transform_nested(form.get(path[0]).map_err(pdf_error)?, &path[1..], local)?;
        form.reset_matrix(parent).map_err(pdf_error)?;
    }
    Ok(())
}

fn choose_font(doc: &mut PdfDocument<'_>, name: &str) -> Result<PdfFontToken> {
    let fonts = doc.fonts_mut();
    Ok(match name {
        "Helvetica" => fonts.helvetica(),
        "Helvetica-Bold" => fonts.helvetica_bold(),
        "Helvetica-Oblique" => fonts.helvetica_oblique(),
        "Helvetica-BoldOblique" => fonts.helvetica_bold_oblique(),
        "Times-Roman" => fonts.times_roman(),
        "Times-Bold" => fonts.times_bold(),
        "Times-Italic" => fonts.times_italic(),
        "Times-BoldItalic" => fonts.times_bold_italic(),
        "Courier" => fonts.courier(),
        "Courier-Bold" => fonts.courier_bold(),
        "LyraReader Sans SC" => fonts
            .load_true_type_from_bytes(crate::appearance_font::font_bytes()?, true)
            .map_err(pdf_error)?,
        _ => return Err(failure("Choose a supported editor font.")),
    })
}

#[allow(clippy::too_many_arguments)]
fn layout_text<'a>(
    doc: &PdfDocument<'a>,
    text: &str,
    bounds: &mut ContentBox,
    font: PdfFontToken,
    size: f64,
    colour: [u8; 4],
    alignment: u8,
    first_line_indent: f64,
) -> Result<(Vec<PdfPageTextObject<'a>>, Vec<String>)> {
    if !size.is_finite()
        || !(1.0..=512.0).contains(&size)
        || text.chars().count() > 100_000
        || alignment > 2
    {
        return Err(failure("The text style or text length is invalid."));
    }
    if text.trim().is_empty() {
        return Ok((Vec::new(), Vec::new()));
    }
    if text
        .chars()
        .any(|c| c.is_control() && c != '\n' && c != '\t')
    {
        return Err(failure(
            "Remove unsupported control characters from the edited text.",
        ));
    }
    let mut probe =
        PdfPageTextObject::new(doc, "M", font, PdfPoints::new(size as f32)).map_err(pdf_error)?;
    let mut width = |s: &str| -> Result<f64> {
        if s.is_empty() {
            return Ok(0.0);
        }
        probe.set_text(s).map_err(pdf_error)?;
        Ok(f64::from(
            probe.bounds().map_err(pdf_error)?.to_rect().width().value,
        ))
    };
    let indent = |index: usize| {
        if index == 0 && alignment == 0 {
            first_line_indent.min((bounds.width - size).max(0.0))
        } else {
            0.0
        }
    };
    let mut lines = Vec::new();
    for paragraph in text.split('\n') {
        let mut line = String::new();
        for word in paragraph.split_whitespace() {
            let candidate = if line.is_empty() {
                word.to_string()
            } else {
                format!("{line} {word}")
            };
            if width(&candidate)? <= bounds.width - indent(lines.len()) {
                line = candidate;
                continue;
            }
            if !line.is_empty() {
                lines.push(std::mem::take(&mut line));
            }
            for character in word.chars() {
                let candidate = format!("{line}{character}");
                if !line.is_empty() && width(&candidate)? > bounds.width - indent(lines.len()) {
                    lines.push(std::mem::take(&mut line));
                }
                line.push(character);
            }
        }
        lines.push(line);
    }
    let leading = size * 1.2;
    let required = size + (lines.len().saturating_sub(1) as f64) * leading;
    if required > bounds.height {
        let top = bounds.top();
        bounds.height = required;
        bounds.y = top - required;
    }
    let mut objects = Vec::new();
    for (index, line) in lines.iter().enumerate() {
        if line.is_empty() {
            continue;
        }
        let w = width(line)?;
        let x = bounds.x
            + match alignment {
                1 => (bounds.width - w) / 2.0,
                2 => bounds.width - w,
                _ => indent(index),
            };
        let mut object = PdfPageTextObject::new(doc, line, font, PdfPoints::new(size as f32))
            .map_err(pdf_error)?;
        object
            .set_fill_color(PdfColor::new(colour[0], colour[1], colour[2], colour[3]))
            .map_err(pdf_error)?;
        object
            .translate(
                PdfPoints::new(x as f32),
                PdfPoints::new((bounds.top() - size * 0.8 - index as f64 * leading) as f32),
            )
            .map_err(pdf_error)?;
        objects.push(object);
    }
    Ok((
        objects,
        lines.into_iter().filter(|line| !line.is_empty()).collect(),
    ))
}

/// A changed shared form, leaked graphics state or moved neighbour is a failed transaction,
/// even when the edited text itself extracts correctly.
fn verify_pixels(source: &Path, saved: &Path, index: u32, allowed: ContentBox) -> Result<()> {
    let before = crate::PdfiumBackend::open(source, None)?;
    let after = crate::PdfiumBackend::open(saved, None)?;
    for page in 0..before.page_count() {
        let a = before.raw_text_page(PageIndex(page))?;
        let b = after.raw_text_page(PageIndex(page))?;
        if page != index && a.text != b.text {
            return Err(failure(
                "An unrelated page's text changed; the edit was not saved.",
            ));
        }
        if page != index {
            let request = RasterRequest::full_page(PageIndex(page), 1.0);
            let a = before.rasterize(&request)?;
            let b = after.rasterize(&request)?;
            if a.pixels != b.pixels {
                return Err(failure(
                    "An unrelated page's appearance changed; the edit was not saved.",
                ));
            }
        }
    }
    let page = PageIndex(index);
    let info = before.page_info(page)?;
    let tile_a = before.rasterize(&RasterRequest::full_page(page, 1.0))?;
    let tile_b = after.rasterize(&RasterRequest::full_page(page, 1.0))?;
    if tile_a.pixels.len() != tile_b.pixels.len() {
        return Err(failure("The page geometry changed unexpectedly."));
    }
    let rect = allowed.rect();
    let mut changed = 0;
    for (index, (a, b)) in tile_a
        .pixels
        .as_chunks::<4>()
        .0
        .iter()
        .zip(tile_b.pixels.as_chunks::<4>().0)
        .enumerate()
    {
        let width = tile_a.size.width as usize;
        let x = (index % width) as f64 + 0.5;
        let y = (index / width) as f64 + 0.5;
        let point = info
            .geometry
            .view_to_page(1.0)
            .ok_or_else(|| failure("The page transform is singular."))?
            .apply(lyra_reader_core::Point::new(x, y));
        let in_region = point.x >= rect.origin.x - 4.0
            && point.x <= rect.max_x() + 4.0
            && point.y >= rect.origin.y - 4.0
            && point.y <= rect.max_y() + 4.0;
        if !in_region && a.iter().zip(b).any(|(x, y)| x.abs_diff(*y) > 16) {
            changed += 1;
        }
    }
    if changed > 8 {
        return Err(failure(format!(
            "The edit changed {changed} pixels outside the selected area; it was not saved."
        )));
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    /// `right` is inside the validator's `1.000001` allowance, but on a bitmap this wide the
    /// rounded start pixel lands one past the last column. The old code computed `width - x`
    /// and underflowed; the crop must be refused instead.
    #[test]
    fn a_crop_rounding_past_the_last_pixel_is_refused() {
        let crop = ContentBox {
            x: 1.000_000_5,
            y: 0.0,
            width: 0.000_000_1,
            height: 1.0,
        };
        assert!(
            crop.right() <= 1.000001,
            "the crafted crop must pass the command's validator: right={}",
            crop.right()
        );
        let error = crop_pixels(&crop, 1_000_000, 100)
            .expect_err("a start pixel past the bitmap must not underflow");
        assert_eq!(error.code, ErrorCode::InvalidArgument);
        assert!(
            error.message.contains("outside the image"),
            "the error must name the cause: {error}"
        );
    }

    /// The far edge may round past the last pixel by the validator's allowance; it is clamped
    /// to the pixels that remain rather than wrapping the slice range.
    #[test]
    fn a_crop_that_overhangs_the_last_pixel_is_clamped() {
        let crop = ContentBox {
            x: 0.999999,
            y: 0.0,
            width: 0.000002,
            height: 1.0,
        };
        assert_eq!(crop_pixels(&crop, 1_000_000, 100), Ok((999_999, 0, 1, 100)));
    }
}

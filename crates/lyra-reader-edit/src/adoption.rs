//! Turning an annotation the PDF carries into the reader's editable cached mark.
//!
//! This is the rule set the macOS shell used to keep in `AppState.adoptedAnnotation`: which
//! reported kind becomes which cache kind, how the file's `/Rect` and `/QuadPoints` map to the
//! cache's geometry, the stroke-width and font-size clamps, the colour and opacity the file
//! states (or the defaults when it states none), and where a `/Stamp` is words versus a picture.
//! The shell still owns the UUID, the creation date and the AppKit drawing; none of the rules
//! below depend on a platform type.
//!
//! The oracle is the pre-refactor Swift implementation, frozen in
//! `tests/fixtures/annotation-adoption-matrix.json` and replayed byte-for-byte by the test at
//! the bottom of this file. Two quirks are deliberately preserved rather than "fixed" here,
//! because this change is a move and not a product change:
//!
//! * a sticky note or text box is adopted from a box the cache's own reload rule would reject
//!   (a 0.5 pt sticky note, a 1 pt text box); the shell has always accepted those from a file;
//! * a picture-only `/Stamp` becomes the `signature` kind and then takes the neutral grey
//!   fallback colour, not the stamp style's colour, because the colour branch names only
//!   `stamp`;
//! * a text mark with no `/QuadPoints` stores its raw `/Rect` (negative size included), while a
//!   boxed kind goes through `CGRect`'s normalisation. The two paths are kept distinct because
//!   that is what the shell did.
//!
//! A refusal carries the sentence the shell already showed. The editability decision (reply,
//! hidden, unmodelled kind, empty `/InkList`, missing endpoints, an undecodable stamp picture,
//! not drawn) is made when the file is read; [`crate::adoption::AdoptionInput::unsupported_edit_reason`]
//! carries that decision in, so this module never re-derives it and cannot disagree with the
//! sidebar and canvas.

use crate::kind::AnnotationKind;
use crate::records::{PaletteColor, RecordAnnotation, StoredPoint, StoredRect};
use crate::rules::{
    DEFAULT_TEXT_BOX_FONT_SIZE_PT, MAX_BORDER_WIDTH_PT, MAX_FONT_SIZE_PT, MIN_FONT_SIZE_PT,
    clamp_opacity,
};

/// The sentence the shell shows when the kind is representable but its geometry is not.
pub const NO_EDITABLE_GEOMETRY: &str = "This annotation has no geometry the reader can edit.";

/// The smallest adopted stroke width, in points.
///
/// Deliberately not [`crate::rules::clamp_border_width`], which allows zero: an adopted shape
/// insets its box by half the stroke, so a zero-width stroke would be its own edge. The
/// pre-refactor shell used `min(max(width, 0.1), 200)` and that is the oracle here.
pub const MIN_ADOPTED_BORDER_WIDTH_PT: f64 = 0.1;

/// The neutral colour the shell uses when a file annotation states neither a colour nor a
/// kind-specific default (sticky-note yellow, a stamp style's colour).
const NEUTRAL_GREY: PaletteColor = PaletteColor::new(0x80, 0x80, 0x80, 0xFF);
/// A sticky note with no `/C` is drawn in this note yellow, not the neutral grey.
const DEFAULT_NOTE: PaletteColor = PaletteColor::new(0xFF, 0xCC, 0x33, 0xFF);

/// One file annotation's facts that adoption needs.
///
/// Geometry is page-local view space at 100%, the same convention the annotation cache and the
/// PDF reader report. The fields mirror the shell's `DocumentAnnotation`; a platform shell maps
/// its display model to this type and nothing else.
pub struct AdoptionInput<'a> {
    pub file_identity: &'a str,
    pub page: i64,
    /// The kind string the reader reported: `highlight`, `text`, `freeText`, `stamp`, `arrow`,
    /// or an unmodelled subtype such as `Polygon`.
    pub kind: &'a str,
    /// `/Rect` in view space, unstandardised: a markup fallback keeps the raw values, while the
    /// boxed kinds normalise negative sizes the way `CGRect` does.
    pub rect: StoredRect,
    /// `/QuadPoints` in view space, one box per quadrilateral; empty when the file states none.
    pub quads: &'a [StoredRect],
    pub ink_paths: &'a [Vec<StoredPoint>],
    pub line_start: Option<StoredPoint>,
    pub line_end: Option<StoredPoint>,
    /// Whether the file's `/LE` (or `/Subj`) names an arrowhead. A line with one is reported as
    /// `arrow`, which the editability policy refuses; the flag is still part of the rule for the
    /// record this function produces from a raw input.
    pub line_arrow: bool,
    /// `/BS /W`, when the file states one.
    pub border_width_pt: Option<f64>,
    /// `/C`, when the file states one. Alpha is the adopted opacity, not the file channel.
    pub color: Option<PaletteColor>,
    /// `/CA`; `None` reads as opaque, exactly as the file reader documents.
    pub opacity: Option<f64>,
    pub contents: Option<&'a str>,
    /// `/DA` font size for a free-text annotation, when the file states one.
    pub font_size_pt: Option<f64>,
    /// `/Q`: `left`, `center` or `right`. Copied as reported.
    pub alignment: &'a str,
    /// `/Stamp` words; `None` when the file carries none.
    pub stamp_text: Option<&'a str>,
    /// `/Stamp` style name as reported (`approved`, `custom`, …).
    pub stamp_style: &'a str,
    /// A `/Stamp`'s encoded picture, when the file carries one. Only its presence and emptiness
    /// matter to adoption; the bytes are copied into a `signature` record if the stamp has no
    /// words.
    pub stamp_image_data: Option<&'a [u8]>,
    /// The editability decision the read path already made. Adoption returns the same sentence
    /// instead of re-deriving the policy.
    pub unsupported_edit_reason: Option<&'a str>,
}

/// A file annotation adoption either produces a cache record or the sentence the shell shows.
#[derive(Clone, Debug, PartialEq)]
pub enum Adoption {
    Adopted(Box<RecordAnnotation>),
    Refused(AdoptionRefusal),
}

/// Why a file annotation is not adoptable, in the reader's words.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct AdoptionRefusal {
    pub reason: String,
}

impl AdoptionRefusal {
    fn new(reason: impl Into<String>) -> Self {
        Self {
            reason: reason.into(),
        }
    }
}

/// The style name the annotation cache stores for a `/Stamp` style, canonicalised to the
/// lower-case name the shell's `StampStyle` enum uses. Unknown styles are `custom`.
pub fn stamp_style_name(style: &str) -> Option<&'static str> {
    match style.to_lowercase().as_str() {
        "approved" => Some("approved"),
        "reviewed" => Some("reviewed"),
        "draft" => Some("draft"),
        "confidential" => Some("confidential"),
        "date" => Some("date"),
        _ => None,
    }
}

/// A stamp style's ink colour, as the reader draws placed and adopted stamps. The alpha is
/// opaque; adoption replaces it with the annotation's `/CA`.
pub fn stamp_style_color(style: &str) -> Option<PaletteColor> {
    let (red, green, blue) = match stamp_style_name(style)? {
        "approved" => (0x1B, 0x7F, 0x3B),
        "reviewed" => (0x1F, 0x5F, 0xA8),
        "draft" => (0x6B, 0x72, 0x80),
        "confidential" => (0xB3, 0x26, 0x1E),
        "date" => (0x33, 0x41, 0x55),
        _ => return None,
    };
    Some(PaletteColor::new(red, green, blue, 255))
}

/// Adopt one file annotation as a cached record.
///
/// `id` is the shell's new cache identity (a UUID string) and `created_at` is Foundation's
/// seconds-since-2001 interval; both are inputs rather than rules, so the record this returns is
/// the exact entry the shell appends and writes.
pub fn adopt(input: &AdoptionInput<'_>, id: &str, created_at: f64) -> Adoption {
    if let Some(reason) = input.unsupported_edit_reason {
        return Adoption::Refused(AdoptionRefusal::new(reason));
    }
    let kind = match adopted_kind(input) {
        Some(kind) => kind,
        None => return Adoption::Refused(AdoptionRefusal::new(NO_EDITABLE_GEOMETRY)),
    };
    let opacity = clamp_opacity(input.opacity.unwrap_or(1.0));
    let alpha = (opacity * 255.0).round().clamp(0.0, 255.0) as u8;
    let color = adopted_color(input, &kind, alpha);
    let width = adopted_border_width(input.border_width_pt);
    let box_rect = standardized_box(input.rect);

    let mut record = RecordAnnotation {
        id: id.to_string(),
        kind: kind.clone(),
        page: input.page,
        start: 0,
        end: 0,
        color,
        note: String::new(),
        created_at,
        ink_paths: Vec::new(),
        shape_rect: None,
        line_start: None,
        line_end: None,
        stroke_width: 0.0,
        font_size: 0.0,
        file_identity: Some(input.file_identity.to_string()),
        file_quads: None,
        text_alignment: None,
        stamp_style: None,
        image_data: None,
    };

    match kind {
        AnnotationKind::Highlight | AnnotationKind::Underline | AnnotationKind::Strikeout => {
            // The cache stores the file's fixed quads; a file with none falls back to its raw
            // `/Rect`, exactly as the reader draws it.
            let quads: Vec<StoredRect> = if input.quads.is_empty() {
                vec![input.rect]
            } else {
                input.quads.to_vec()
            };
            if quads.is_empty() {
                return Adoption::Refused(AdoptionRefusal::new(NO_EDITABLE_GEOMETRY));
            }
            record.note = input.contents.unwrap_or("").to_string();
            record.file_quads = Some(quads);
        }
        AnnotationKind::StickyNote => {
            // Deliberately not `RecordAnnotation::has_valid_geometry`: its reload thresholds are
            // stricter (>= 1 pt for a sticky note, 24 pt for a text box) than the adoption rule
            // the shell shipped, which accepted any positive box. Calling it here would change
            // which file annotations are adoptable, not just share a check.
            if !(box_rect.width > 0.0 && box_rect.height > 0.0) {
                return Adoption::Refused(AdoptionRefusal::new(NO_EDITABLE_GEOMETRY));
            }
            record.note = input.contents.unwrap_or("").to_string();
            record.shape_rect = Some(box_rect);
        }
        AnnotationKind::TextBox => {
            if !(box_rect.width >= 1.0 && box_rect.height >= 1.0) {
                return Adoption::Refused(AdoptionRefusal::new(NO_EDITABLE_GEOMETRY));
            }
            record.note = input.contents.unwrap_or("").to_string();
            record.shape_rect = Some(box_rect);
            record.font_size = clamp_adopted_font_size(input.font_size_pt);
            record.text_alignment = Some(input.alignment.to_string());
        }
        AnnotationKind::Ink => {
            if input.ink_paths.is_empty() {
                return Adoption::Refused(AdoptionRefusal::new(NO_EDITABLE_GEOMETRY));
            }
            record.note = input.contents.unwrap_or("").to_string();
            record.ink_paths = input.ink_paths.to_vec();
            record.stroke_width = width;
        }
        AnnotationKind::Square | AnnotationKind::Circle => {
            if !(box_rect.width > 0.0 && box_rect.height > 0.0) {
                return Adoption::Refused(AdoptionRefusal::new(NO_EDITABLE_GEOMETRY));
            }
            // The cache stores the stroke's centre line; a PDF `/Rect` is its outer edge.
            let half = width / 2.0;
            let inset = StoredRect::new(
                box_rect.x + half,
                box_rect.y + half,
                box_rect.width - 2.0 * half,
                box_rect.height - 2.0 * half,
            );
            if !(inset.width > 0.0 && inset.height > 0.0) {
                return Adoption::Refused(AdoptionRefusal::new(NO_EDITABLE_GEOMETRY));
            }
            record.note = input.contents.unwrap_or("").to_string();
            record.shape_rect = Some(inset);
            record.stroke_width = width;
        }
        AnnotationKind::Line | AnnotationKind::Arrow => {
            let (Some(start), Some(end)) = (input.line_start, input.line_end) else {
                return Adoption::Refused(AdoptionRefusal::new(NO_EDITABLE_GEOMETRY));
            };
            record.note = input.contents.unwrap_or("").to_string();
            record.line_start = Some(start);
            record.line_end = Some(end);
            record.stroke_width = width;
        }
        AnnotationKind::Stamp => {
            let text = input.stamp_text.or(input.contents).unwrap_or("");
            if !(box_rect.width >= 12.0 && box_rect.height >= 8.0 && !text.trim().is_empty()) {
                return Adoption::Refused(AdoptionRefusal::new(NO_EDITABLE_GEOMETRY));
            }
            record.note = text.to_string();
            record.shape_rect = Some(box_rect);
            record.stamp_style = Some(
                stamp_style_name(input.stamp_style)
                    .unwrap_or("custom")
                    .to_string(),
            );
        }
        AnnotationKind::Signature => {
            let Some(image) = input.stamp_image_data else {
                return Adoption::Refused(AdoptionRefusal::new(NO_EDITABLE_GEOMETRY));
            };
            if !(box_rect.width >= 6.0 && box_rect.height >= 6.0) || image.is_empty() {
                return Adoption::Refused(AdoptionRefusal::new(NO_EDITABLE_GEOMETRY));
            }
            record.shape_rect = Some(box_rect);
            record.stamp_style = Some("signature".to_string());
            record.image_data = Some(image.to_vec());
        }
        // The cache cannot store this kind; the pre-refactor switch also had no arm for it.
        AnnotationKind::Squiggly | AnnotationKind::Other(_) => {
            return Adoption::Refused(AdoptionRefusal::new(NO_EDITABLE_GEOMETRY));
        }
    }

    Adoption::Adopted(Box::new(record))
}

/// The cache kind a reported file kind becomes, or `None` when the switch has no arm.
fn adopted_kind(input: &AdoptionInput<'_>) -> Option<AnnotationKind> {
    Some(match input.kind {
        "highlight" => AnnotationKind::Highlight,
        "underline" => AnnotationKind::Underline,
        "strikeout" => AnnotationKind::Strikeout,
        "text" => AnnotationKind::StickyNote,
        "freeText" => AnnotationKind::TextBox,
        "ink" => AnnotationKind::Ink,
        "square" => AnnotationKind::Square,
        "circle" => AnnotationKind::Circle,
        "line" => {
            if input.line_arrow {
                AnnotationKind::Arrow
            } else {
                AnnotationKind::Line
            }
        }
        "stamp" => {
            let has_words = !input.stamp_text.unwrap_or("").trim().is_empty();
            if has_words {
                AnnotationKind::Stamp
            } else if input.stamp_image_data.is_some() {
                AnnotationKind::Signature
            } else {
                return None;
            }
        }
        _ => return None,
    })
}

fn adopted_color(input: &AdoptionInput<'_>, kind: &AnnotationKind, alpha: u8) -> PaletteColor {
    if let Some(file_color) = input.color {
        return PaletteColor::new(file_color.red, file_color.green, file_color.blue, alpha);
    }
    let base = if *kind == AnnotationKind::StickyNote {
        DEFAULT_NOTE
    } else if *kind == AnnotationKind::Stamp {
        stamp_style_color(input.stamp_style).unwrap_or(NEUTRAL_GREY)
    } else {
        NEUTRAL_GREY
    };
    PaletteColor::new(base.red, base.green, base.blue, alpha)
}

/// `min(max(width, 0.1), 200)`, with Swift's `min`/`max` NaN behaviour kept intact.
fn adopted_border_width(width: Option<f64>) -> f64 {
    swift_min(
        swift_max(width.unwrap_or(1.0), MIN_ADOPTED_BORDER_WIDTH_PT),
        MAX_BORDER_WIDTH_PT,
    )
}

/// `min(max(size, 1), 400)`, with the cache's documented default when the file states none.
fn clamp_adopted_font_size(size: Option<f64>) -> f64 {
    swift_min(
        swift_max(
            size.unwrap_or(DEFAULT_TEXT_BOX_FONT_SIZE_PT),
            MIN_FONT_SIZE_PT,
        ),
        MAX_FONT_SIZE_PT,
    )
}

/// `max(x, y)` as Swift's `Comparable` implementation computes it. Rust's `f64::max` prefers
/// the non-NaN operand; Swift returns `x` when the comparison is false, which matters only for a
/// malformed value the file reader normally rejects. Keeping the oracle exact is cheaper than
/// arguing that the difference cannot reach a saved record.
fn swift_max(x: f64, y: f64) -> f64 {
    if y >= x { y } else { x }
}

/// `min(x, y)` with the same Swift comparison order.
fn swift_min(x: f64, y: f64) -> f64 {
    if y < x { y } else { x }
}

/// A `/Rect` as the boxed kinds see it through `CGRect`: a negative size flips the origin and
/// makes the size positive. Markup fallback geometry deliberately does not go through this.
fn standardized_box(rect: StoredRect) -> StoredRect {
    let (x, width) = if rect.width < 0.0 {
        (rect.x + rect.width, -rect.width)
    } else {
        (rect.x, rect.width)
    };
    let (y, height) = if rect.height < 0.0 {
        (rect.y + rect.height, -rect.height)
    } else {
        (rect.y, rect.height)
    };
    StoredRect::new(x, y, width, height)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::records::{Slot, encode};

    fn value_f64(value: &serde_json::Value, key: &str) -> Option<f64> {
        value.get(key).and_then(serde_json::Value::as_f64)
    }

    fn required_f64(value: &serde_json::Value, key: &str) -> f64 {
        value_f64(value, key).unwrap_or_else(|| panic!("fixture field {key} is missing"))
    }

    fn point(value: &serde_json::Value) -> StoredPoint {
        StoredPoint::new(required_f64(value, "x"), required_f64(value, "y"))
    }

    fn rect(value: &serde_json::Value) -> StoredRect {
        StoredRect::new(
            required_f64(value, "x"),
            required_f64(value, "y"),
            required_f64(value, "width"),
            required_f64(value, "height"),
        )
    }

    fn palette(value: &serde_json::Value) -> PaletteColor {
        PaletteColor::new(
            value["red"].as_u64().unwrap() as u8,
            value["green"].as_u64().unwrap() as u8,
            value["blue"].as_u64().unwrap() as u8,
            value["alpha"].as_u64().unwrap() as u8,
        )
    }

    #[test]
    fn golden_matrix_matches_the_frozen_swift_oracle() {
        let path = std::path::Path::new(env!("CARGO_MANIFEST_DIR"))
            .join("../../tests/fixtures/annotation-adoption-matrix.json");
        let bytes =
            std::fs::read(&path).unwrap_or_else(|error| panic!("read {}: {error}", path.display()));
        let fixture: serde_json::Value = serde_json::from_slice(&bytes)
            .unwrap_or_else(|error| panic!("parse {}: {error}", path.display()));
        let id = fixture["id"].as_str().expect("fixture id");
        let created_at = fixture["created_at"].as_f64().expect("fixture created_at");
        let palette: Vec<PaletteColor> = fixture["palette"]
            .as_array()
            .expect("fixture palette")
            .iter()
            .map(palette)
            .collect();
        let cases = fixture["cases"].as_array().expect("fixture cases");
        assert!(
            cases.len() >= 50,
            "the matrix shrank to {} cases",
            cases.len()
        );
        for case in cases {
            let name = case["name"].as_str().expect("case name");
            let input = &case["input"];
            let mut ink_paths: Vec<Vec<StoredPoint>> = Vec::new();
            for path in input["ink_paths"].as_array().expect("ink_paths") {
                ink_paths.push(path.as_array().expect("stroke").iter().map(point).collect());
            }
            let quads: Vec<StoredRect> = input["quads"]
                .as_array()
                .expect("quads")
                .iter()
                .map(rect)
                .collect();
            let color = if input["color"].is_null() {
                None
            } else {
                Some(PaletteColor::new(
                    input["color"]["red"].as_u64().unwrap() as u8,
                    input["color"]["green"].as_u64().unwrap() as u8,
                    input["color"]["blue"].as_u64().unwrap() as u8,
                    0xFF,
                ))
            };
            let stamp_image = input["stamp_image_data"].as_str().map(|encoded| {
                crate::records::base64_decode(encoded).expect("fixture stamp image base64")
            });
            let adoption = adopt(
                &AdoptionInput {
                    file_identity: input["file_identity"].as_str().unwrap(),
                    page: input["page"].as_i64().unwrap(),
                    kind: input["kind"].as_str().unwrap(),
                    rect: rect(&input["rect"]),
                    quads: &quads,
                    ink_paths: &ink_paths,
                    line_start: if input["line_start"].is_null() {
                        None
                    } else {
                        Some(point(&input["line_start"]))
                    },
                    line_end: if input["line_end"].is_null() {
                        None
                    } else {
                        Some(point(&input["line_end"]))
                    },
                    line_arrow: input["line_arrow"].as_bool().unwrap(),
                    border_width_pt: value_f64(input, "border_width_pt"),
                    color,
                    opacity: value_f64(input, "opacity"),
                    contents: input["contents"].as_str(),
                    font_size_pt: value_f64(input, "font_size_pt"),
                    alignment: input["alignment"].as_str().unwrap(),
                    stamp_text: input["stamp_text"].as_str(),
                    stamp_style: input["stamp_style"].as_str().unwrap(),
                    stamp_image_data: stamp_image.as_deref(),
                    unsupported_edit_reason: input["unsupported_edit_reason"].as_str(),
                },
                id,
                created_at,
            );
            let expected = &case["expected"];
            match adoption {
                Adoption::Refused(refusal) => {
                    assert_eq!(
                        expected["status"].as_str(),
                        Some("refused"),
                        "{name}: the oracle adopted this case but the rule refused it"
                    );
                    assert_eq!(
                        expected["reason"].as_str(),
                        Some(refusal.reason.as_str()),
                        "{name}: refusal text changed"
                    );
                }
                Adoption::Adopted(record) => {
                    assert_eq!(
                        expected["status"].as_str(),
                        Some("adopted"),
                        "{name}: the oracle refused this case but the rule adopted it"
                    );
                    let encoded = encode(
                        std::slice::from_ref(&record),
                        &[],
                        &[Slot::Annotation(id.to_string())],
                        &palette,
                    )
                    .unwrap_or_else(|error| panic!("{name}: encode: {error}"));
                    let encoded = String::from_utf8(encoded).expect("cache encoding is UTF-8");
                    assert_eq!(
                        expected["cache"].as_str(),
                        Some(encoded.as_str()),
                        "{name}: cached record bytes differ from the frozen Swift oracle"
                    );
                }
            }
        }
    }

    #[test]
    fn stamp_style_names_are_case_insensitive_and_unknown_styles_are_custom() {
        assert_eq!(stamp_style_name("APPROVED"), Some("approved"));
        assert_eq!(stamp_style_name("Reviewed"), Some("reviewed"));
        assert_eq!(stamp_style_name("custom"), None);
        assert_eq!(
            stamp_style_color("confidential"),
            Some(PaletteColor::new(0xB3, 0x26, 0x1E, 255))
        );
        assert_eq!(stamp_style_color("sparkle"), None);
    }

    #[test]
    fn negative_box_geometry_standardises_like_cgrect() {
        let adopted = adopt(
            &AdoptionInput {
                file_identity: "nm:negative",
                page: 0,
                kind: "square",
                rect: StoredRect::new(10.0, 20.0, -5.0, -4.0),
                quads: &[],
                ink_paths: &[],
                line_start: None,
                line_end: None,
                line_arrow: false,
                border_width_pt: Some(1.0),
                color: None,
                opacity: None,
                contents: None,
                font_size_pt: None,
                alignment: "left",
                stamp_text: None,
                stamp_style: "",
                stamp_image_data: None,
                unsupported_edit_reason: None,
            },
            "00000000-0000-0000-0000-000000000001",
            0.0,
        );
        let Adoption::Adopted(record) = adopted else {
            panic!("a negative rect standardises to a positive box");
        };
        assert_eq!(
            record.shape_rect,
            Some(StoredRect::new(5.5, 16.5, 4.0, 3.0))
        );
    }
}

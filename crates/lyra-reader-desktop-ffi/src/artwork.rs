//! Bounded PNG/JPEG artwork shared by sidecar adoption, PDF writing and native display.
use base64::{Engine as _, engine::general_purpose::STANDARD};
use image::{ImageFormat, ImageReader, Limits, imageops::FilterType};
use lyra_reader_ffi::api::AnnotationRecord;
use serde_json::{Value, json};
use std::io::Cursor;

pub const MAX_ENCODED_BYTES: usize = 8 * 1024 * 1024;
const MAX_SOURCE_PIXELS: u64 = 16 * 1024 * 1024;

pub fn encode(bytes: &[u8]) -> String {
    STANDARD.encode(bytes)
}

pub fn bytes(encoded: &str) -> Result<Vec<u8>, String> {
    if encoded.len() > MAX_ENCODED_BYTES.div_ceil(3) * 4 {
        return Err("Signature image exceeds the 8 MiB encoded-image limit".into());
    }
    let data = STANDARD
        .decode(encoded)
        .map_err(|_| "Invalid base64 signature image")?;
    if data.is_empty() || data.len() > MAX_ENCODED_BYTES {
        return Err("Signature image is empty or exceeds 8 MiB".into());
    }
    Ok(data)
}

/// Straight RGBA, top row first. Like macOS, the saved image is capped at 2048 px.
/// Reject unreasonable source dimensions before an image decoder allocates its bitmap.
fn information(data: &[u8]) -> Result<(ImageFormat, u32, u32), String> {
    let format = image::guess_format(data).map_err(|e| e.to_string())?;
    if !matches!(format, ImageFormat::Png | ImageFormat::Jpeg) {
        return Err("Choose a PNG or JPEG signature image".into());
    }
    let (width, height) = ImageReader::with_format(Cursor::new(data), format)
        .into_dimensions()
        .map_err(|e| e.to_string())?;
    if width == 0
        || height == 0
        || width > 8192
        || height > 8192
        || u64::from(width) * u64::from(height) > MAX_SOURCE_PIXELS
    {
        return Err("Signature image exceeds 8192 px on a side or 16 megapixels".into());
    }
    Ok((format, width, height))
}

pub fn dimensions(encoded: &str) -> Result<(u32, u32), String> {
    let (_, width, height) = information(&bytes(encoded)?)?;
    Ok((width, height))
}

pub fn pixels(encoded: &str) -> Result<(u32, u32, Vec<u8>), String> {
    let data = bytes(encoded)?;
    let (format, width, height) = information(&data)?;
    let mut reader = ImageReader::with_format(Cursor::new(data), format);
    let mut limits = Limits::default();
    limits.max_image_width = Some(8192);
    limits.max_image_height = Some(8192);
    limits.max_alloc = Some(128 * 1024 * 1024);
    reader.limits(limits);
    let decoded = reader.decode().map_err(|e| e.to_string())?;
    let decoded = if width.max(height) > 2048 {
        decoded.resize(2048, 2048, FilterType::Triangle)
    } else {
        decoded
    };
    let rgba = decoded.into_rgba8();
    Ok((rgba.width(), rgba.height(), rgba.into_raw()))
}

/// Images cross the thin JSON boundary as base64, matching the macOS sidecar Data
/// encoding. Never turn megabytes of image bytes into arrays of boxed JSON numbers.
pub fn annotations(records: Vec<AnnotationRecord>) -> Result<Value, String> {
    let mut budget = 32 * 1024 * 1024usize;
    let mut result = Vec::with_capacity(records.len());
    for mut record in records {
        let mut image = Vec::new();
        if let Some(stamp) = &mut record.stamp {
            image = std::mem::take(&mut stamp.image);
            if image.len() > MAX_ENCODED_BYTES || image.len() > budget {
                image.clear();
                stamp.image_error = Some("Stamp image exceeds the native preview budget".into());
                if stamp.text.as_deref().is_none_or(|s| s.trim().is_empty()) {
                    record.drawing = "skipped".into();
                    record.skip_reason = Some("stamp-image-unreadable".into());
                }
            } else {
                budget -= image.len();
            }
        }
        let mut value = serde_json::to_value(record).map_err(|e| e.to_string())?;
        if !value["stamp"].is_null() {
            value["stamp"]["image"] = json!(encode(&image));
        }
        result.push(value);
    }
    Ok(Value::Array(result))
}

fn json_number(value: f64) -> Value {
    if value.is_finite()
        && value.fract() == 0.0
        && value >= i64::MIN as f64
        && value <= i64::MAX as f64
    {
        json!(value as i64)
    } else {
        json!(value)
    }
}

fn field(value: &Value, key: &str) -> Value {
    value[key].as_f64().map(json_number).unwrap_or(Value::Null)
}

fn point(value: &Value) -> Value {
    json!({"x": field(value, "x_pt"), "y": field(value, "y_pt")})
}

fn rect(value: &Value) -> Value {
    json!({
        "x": field(value, "x_pt"),
        "y": field(value, "y_pt"),
        "width": field(value, "width_pt"),
        "height": field(value, "height_pt"),
    })
}

fn quad(value: &Value) -> Value {
    rect(value)
}

fn display_color(value: &Value) -> String {
    let color = value["color"].as_object();
    let channel = |name: &str, fallback: u8| {
        color
            .and_then(|color| color.get(name))
            .and_then(Value::as_u64)
            .and_then(|value| u8::try_from(value).ok())
            .unwrap_or(fallback)
    };
    let alpha = (value["opacity"].as_f64().unwrap_or(1.0) * 255.0)
        .round()
        .clamp(0.0, 255.0) as u8;
    format!(
        "#{:02x}{:02x}{:02x}{:02x}",
        channel("red", 232),
        channel("green", 188),
        channel("blue", 85),
        alpha
    )
}

/// The Qt view model for one annotation the PDF carries, before adoption.
///
/// This is the projection `ReaderLogic.normalized` used to compute in JavaScript: the display
/// kind, the raw-or-computed box, the field names the canvas and sidebar read, and the fallback
/// colour, stroke and font the Linux adapter has always shown for a file annotation. It is a
/// presentation projection, not the adoption rule: `file_adopt` runs the shared
/// `lyra-reader-edit::adoption` rules through the FFI and stores the record it returns.
fn display_annotation(mut value: Value) -> Value {
    let kind = match value["kind"].as_str().unwrap_or("") {
        "text" => "stickyNote",
        "freeText" => "textBox",
        "line" if value["line_arrow"].as_bool() == Some(true) => "arrow",
        "stamp" if value["stamp"].is_object() => {
            if value["stamp"]["text"]
                .as_str()
                .is_some_and(|text| !text.trim().is_empty())
            {
                "stamp"
            } else {
                "signature"
            }
        }
        other => other,
    };
    let stamp = value["stamp"].as_object();
    let has_stamp = stamp.is_some();
    let note = if has_stamp {
        if kind == "stamp" {
            value["stamp"]["text"].as_str().unwrap_or("").to_string()
        } else {
            String::new()
        }
    } else {
        value["contents"].as_str().unwrap_or("").to_string()
    };
    let stamp_style = stamp
        .and_then(|stamp| stamp.get("style"))
        .and_then(Value::as_str)
        .filter(|style| !style.is_empty())
        .unwrap_or("custom")
        .to_string();
    let image = stamp
        .and_then(|stamp| stamp.get("image"))
        .and_then(Value::as_str)
        .unwrap_or("")
        .to_string();
    let image_error = stamp
        .and_then(|stamp| stamp.get("image_error"))
        .and_then(Value::as_str)
        .unwrap_or("")
        .to_string();
    let paths: Vec<Value> = value["ink_paths"]
        .as_array()
        .map(|paths| {
            paths
                .iter()
                .map(|path| {
                    Value::Array(
                        path.as_array()
                            .map(|points| points.iter().map(point).collect())
                            .unwrap_or_default(),
                    )
                })
                .collect()
        })
        .unwrap_or_default();
    let line_start = value["line_start"]
        .is_object()
        .then(|| point(&value["line_start"]));
    let line_end = value["line_end"]
        .is_object()
        .then(|| point(&value["line_end"]));
    // The Linux view model has always shown a file annotation with these display fallbacks.
    // They are not the adoption rule: `file_adopt` takes the shared rule's defaults and clamps.
    let stroke_width = value["border_width_pt"]
        .as_f64()
        .filter(|width| *width != 0.0)
        .unwrap_or(2.0);
    let font_size = value["font_size_pt"]
        .as_f64()
        .filter(|size| *size != 0.0)
        .unwrap_or(14.0);
    let mut bounds = rect(&value);
    if !(bounds["width"].as_f64().unwrap_or(0.0) > 0.0
        && bounds["height"].as_f64().unwrap_or(0.0) > 0.0)
    {
        let mut points: Vec<(f64, f64)> = Vec::new();
        if let Some(quads) = value["quads"].as_array() {
            for quad in quads {
                if let (Some(x), Some(y), Some(width), Some(height)) = (
                    quad["x_pt"].as_f64(),
                    quad["y_pt"].as_f64(),
                    quad["width_pt"].as_f64(),
                    quad["height_pt"].as_f64(),
                ) {
                    points.push((x, y));
                    points.push((x + width, y + height));
                }
            }
        }
        for path in &paths {
            for point in path.as_array().into_iter().flatten() {
                if let (Some(x), Some(y)) = (point["x"].as_f64(), point["y"].as_f64()) {
                    points.push((x, y));
                }
            }
        }
        if let (Some(start), Some(end)) = (&line_start, &line_end)
            && let (Some(x1), Some(y1), Some(x2), Some(y2)) = (
                start["x"].as_f64(),
                start["y"].as_f64(),
                end["x"].as_f64(),
                end["y"].as_f64(),
            )
        {
            points.push((x1, y1));
            points.push((x2, y2));
        }
        if let Some((left, top)) = points
            .iter()
            .copied()
            .reduce(|a, b| (a.0.min(b.0), a.1.min(b.1)))
        {
            let right = points.iter().map(|p| p.0).fold(f64::NEG_INFINITY, f64::max);
            let bottom = points.iter().map(|p| p.1).fold(f64::NEG_INFINITY, f64::max);
            bounds = json!({
                "x": json_number(left),
                "y": json_number(top),
                "width": json_number((right - left).max(0.1)),
                "height": json_number((bottom - top).max(0.1)),
            });
        }
    }
    let visible =
        value["visible"].as_bool().unwrap_or(false) && value["drawing"].as_str() != Some("skipped");
    let quads: Vec<Value> = value["quads"]
        .as_array()
        .map(|quads| quads.iter().map(quad).collect())
        .unwrap_or_default();
    value["kind"] = json!(kind);
    value["rect"] = bounds;
    value["paths"] = Value::Array(paths);
    value["lineStart"] = line_start.unwrap_or(Value::Null);
    value["lineEnd"] = line_end.unwrap_or(Value::Null);
    value["strokeWidth"] = json_number(stroke_width);
    value["fontSize"] = json_number(font_size);
    value["note"] = json!(note);
    if has_stamp {
        value["stampStyle"] = json!(stamp_style);
        value["image"] = json!(image);
        value["imageError"] = json!(image_error);
    }
    value["color"] = json!(display_color(&value));
    value["visible"] = json!(visible);
    value["quads"] = Value::Array(quads);
    value
}

/// The `file_annotations` list in the shape `ReaderLogic.normalized` used to assemble.
pub fn file_annotations(records: Vec<AnnotationRecord>) -> Result<Value, String> {
    let Value::Array(records) = annotations(records)? else {
        return Err("The annotation list is not an array".into());
    };
    Ok(Value::Array(
        records.into_iter().map(display_annotation).collect(),
    ))
}

#[cfg(test)]
mod tests {
    use super::*;
    use image::{ExtendedColorType, ImageEncoder};

    #[test]
    fn transparent_png_keeps_straight_alpha_and_jpeg_is_accepted() {
        let source = [220, 40, 10, 128, 0, 0, 0, 0];
        let mut png = Vec::new();
        image::codecs::png::PngEncoder::new(&mut png)
            .write_image(&source, 2, 1, ExtendedColorType::Rgba8)
            .unwrap();
        assert_eq!(pixels(&encode(&png)).unwrap(), (2, 1, source.to_vec()));
        let mut jpeg = Vec::new();
        image::codecs::jpeg::JpegEncoder::new(&mut jpeg)
            .encode(&[20, 40, 60], 1, 1, ExtendedColorType::Rgb8)
            .unwrap();
        let (w, h, rgba) = pixels(&encode(&jpeg)).unwrap();
        assert_eq!((w, h, rgba.len(), rgba[3]), (1, 1, 4, 255));
        assert!(pixels("aW52YWxpZA==").is_err());
        assert!(pixels("%%").is_err());
    }

    #[test]
    fn large_input_is_reduced_to_the_same_writer_edge_as_macos() {
        let mut png = Vec::new();
        image::codecs::png::PngEncoder::new(&mut png)
            .write_image(&vec![80; 4096 * 4], 4096, 1, ExtendedColorType::Rgba8)
            .unwrap();
        let (width, height, rgba) = pixels(&encode(&png)).unwrap();
        assert_eq!((width, height, rgba.len()), (2048, 1, 2048 * 4));
    }
}

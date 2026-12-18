//! A document keeps just the selected PDF. Qt retains the other measured sizes only.
use image::{
    ColorType, ImageDecoder, RgbImage,
    codecs::jpeg::{JpegDecoder, JpegEncoder},
    imageops,
};
use lyra_reader_ffi::api::{
    LyraReaderDocument, ReductionEncoder, ReductionImage, ReductionPreview, ReductionQuality,
};
use serde_json::{Value, json};
use std::{
    io::Cursor,
    sync::{
        Arc, Mutex,
        atomic::{AtomicU64, Ordering},
    },
};

#[derive(Default)]
pub(super) struct Reduction {
    latest: Arc<AtomicU64>,
    preview: Mutex<Option<(u64, Arc<ReductionPreview>)>>,
}

struct Encoder {
    latest: Arc<AtomicU64>,
    ticket: u64,
}

impl ReductionEncoder for Encoder {
    fn cancelled(&self) -> bool {
        self.latest.load(Ordering::Acquire) != self.ticket
    }

    fn encode(&self, input: ReductionImage) -> Option<Vec<u8>> {
        let ReductionImage {
            width,
            height,
            target_width: w,
            target_height: h,
            data,
            jpeg,
        } = input;
        // The shared planner caps RGB samples. Also check the JPEG header before decoding:
        // its dimensions and colour components need not match the PDF dictionary.
        if self.cancelled()
            || w == 0
            || h == 0
            || w > width
            || h > height
            || width > u16::MAX.into()
            || height > u16::MAX.into()
            || width.checked_mul(height)? > 40_000_000
        {
            return None;
        }
        let bytes = usize::try_from(width.checked_mul(height)?.checked_mul(3)?).ok()?;
        let rgb = if jpeg {
            let decoder = JpegDecoder::new(Cursor::new(data)).ok()?;
            if decoder.dimensions() != (width, height) || decoder.color_type() != ColorType::Rgb8 {
                return None;
            }
            let mut pixels = vec![0; bytes];
            decoder.read_image(&mut pixels).ok()?;
            pixels
        } else {
            if data.len() != bytes {
                return None;
            }
            data
        };
        if self.cancelled() {
            return None;
        }
        let source = RgbImage::from_raw(width, height, rgb)?;
        let image = if (width, height) == (w, h) {
            source
        } else {
            imageops::resize(&source, w, h, imageops::FilterType::Triangle)
        };
        if self.cancelled() {
            return None;
        }
        let mut output = Vec::new();
        JpegEncoder::new_with_quality(&mut output, 50)
            .encode_image(&image)
            .ok()?;
        Some(output)
    }
}

const STALE: &str = "The compression preview changed. Preview the reduced size again.";

impl Reduction {
    // Commands can start out of submission order. Advance before waiting for the
    // one encoder slot, so a later choice can interrupt the job holding it.
    fn advance(&self, r: &Value) -> Result<u64, String> {
        let ticket = r["ticket"].as_u64().ok_or(STALE)?;
        if self.latest.fetch_max(ticket, Ordering::AcqRel) >= ticket {
            return Err(STALE.into());
        }
        Ok(ticket)
    }

    pub fn cancel(&self, r: &Value) -> Result<Value, String> {
        let ticket = self.advance(r)?;
        let mut slot = lyra_reader_core::sync::lock(&self.preview).map_err(|e| e.to_string())?;
        if self.latest.load(Ordering::Acquire) == ticket {
            *slot = None;
        }
        Ok(Value::Null)
    }

    pub fn prepare(&self, document: &LyraReaderDocument, r: &Value) -> Result<Value, String> {
        let quality = match r["quality"].as_str() {
            Some("lossless") => ReductionQuality::Lossless,
            Some("high") => ReductionQuality::High,
            Some("medium") => ReductionQuality::Medium,
            Some("low") => ReductionQuality::Low,
            _ => return Err("Unknown PDF compression quality.".into()),
        };
        let ticket = self.advance(r)?;
        let mut slot = lyra_reader_core::sync::lock(&self.preview).map_err(|e| e.to_string())?;
        if self.latest.load(Ordering::Acquire) != ticket {
            return Err(STALE.into());
        }
        *slot = None;
        let encoder = Encoder {
            latest: self.latest.clone(),
            ticket,
        };
        let pdf = document
            .prepare_reduction(quality, Box::new(encoder))
            .map_err(|e| e.to_string())?;
        if self.latest.load(Ordering::Acquire) != ticket {
            return Err(STALE.into());
        }
        let result =
            json!({"ticket":ticket,"original":pdf.original_size(),"reduced":pdf.reduced_size()});
        *slot = Some((ticket, pdf));
        Ok(result)
    }

    pub fn save(
        &self,
        document: &LyraReaderDocument,
        r: &Value,
        destination: String,
    ) -> Result<Value, String> {
        let ticket = r["ticket"].as_u64().ok_or(STALE)?;
        let mut slot = lyra_reader_core::sync::lock(&self.preview).map_err(|e| e.to_string())?;
        let (id, pdf) = slot.as_ref().ok_or(STALE)?;
        if *id != ticket || self.latest.load(Ordering::Acquire) != ticket {
            return Err(STALE.into());
        }
        document
            .save_reduced_copy(pdf.clone(), destination.clone())
            .map_err(|e| e.to_string())?;
        *slot = None;
        Ok(json!({"destination":destination}))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reduction_codec_checks_geometry_and_cancellation_for_both_sources() {
        let latest = Arc::new(AtomicU64::new(1));
        let encoder = Encoder {
            ticket: 1,
            latest: latest.clone(),
        };
        let source = || ReductionImage {
            width: 40,
            height: 20,
            target_width: 20,
            target_height: 10,
            jpeg: false,
            data: vec![127; 40 * 20 * 3],
        };
        let encoded = encoder.encode(source()).unwrap();
        let jpeg = || ReductionImage {
            width: 20,
            height: 10,
            target_width: 12,
            target_height: 6,
            jpeg: true,
            data: encoded.clone(),
        };
        let second = encoder.encode(jpeg()).unwrap();
        assert_eq!(
            JpegDecoder::new(Cursor::new(second)).unwrap().dimensions(),
            (12, 6)
        );
        assert!(
            encoder
                .encode(ReductionImage {
                    width: 21,
                    ..jpeg()
                })
                .is_none()
        );
        assert!(
            encoder
                .encode(ReductionImage {
                    data: vec![1; 20],
                    ..source()
                })
                .is_none()
        );
        assert!(
            encoder
                .encode(ReductionImage {
                    target_width: 0,
                    ..source()
                })
                .is_none()
        );
        latest.store(2, Ordering::Release);
        assert!(encoder.cancelled());
        assert!(encoder.encode(source()).is_none());
    }
}

use crate::document::DesktopDocument;
use lyra_reader_core::{Rect, Size};
use lyra_reader_ffi::api::*;
use lyra_reader_runtime::{MAX_PAGE_BYTES, bounded_raster_scale};
use lyra_reader_session::DocumentLayout;
use serde_json::{Value, json};
use std::{fs, path::PathBuf, sync::Arc};

// Bound geometry before serializing a native display response, independently of
// the shared matcher's text budget. No source text or geometry is truncated.
const MAX_READING_SOURCE_RECTS: usize = 16_384;

/// An immutable revision, independent of the active tab and its later page edits.
pub struct RenderSource {
    engine: Arc<LyraReaderDocument>,
    layout: DocumentLayout,
    _temporary: Option<OwnedDirectory>,
    _session_directory: Option<crate::session::RevisionLease>,
}
struct OwnedDirectory(PathBuf);
impl Drop for OwnedDirectory {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}
impl RenderSource {
    pub(super) fn prepare_term(
        &self,
        request: AiPlanRequestRecord,
    ) -> Result<AiPlanRecord, LyraReaderFfiError> {
        self.engine.prepare_ai_reading_task(
            request,
            AiReadingOptionsRecord {
                kind: "term".into(),
                window: None,
                detail: "Standard".into(),
            },
        )
    }
    pub(super) fn source_sha256(&self) -> String {
        self.engine.document_identity().sha256
    }
    pub fn new(document: &DesktopDocument, include_edits: bool) -> Result<Self, String> {
        let edits = document
            .edits
            .lock()
            .map_err(|_| "Page-edit state is unavailable")?;
        let engine = document.active()?;
        let layout = document
            .layout
            .read()
            .map_err(|_| "Layout state is unavailable")?
            .clone();
        let session_directory = edits
            .directory
            .as_ref()
            .map(|d| d.lease(std::path::Path::new(&engine.path())))
            .transpose()?;
        if !include_edits {
            return Ok(Self {
                engine,
                layout,
                _temporary: None,
                _session_directory: session_directory,
            });
        }
        let marks = document
            .marks
            .lock()
            .map_err(|_| "Annotation state is unavailable")?;
        let payload = marks.payload(&engine)?;
        if payload.annotations.is_empty()
            && payload.updates.is_empty()
            && payload.deletions.is_empty()
        {
            return Ok(Self {
                engine,
                layout,
                _temporary: None,
                _session_directory: session_directory,
            });
        }
        let directory =
            std::env::temp_dir().join(format!("LyraReaderPrint-{}", crate::marks::uuid()?));
        fs::create_dir(&directory).map_err(|e| e.to_string())?;
        #[cfg(unix)]
        {
            use std::os::unix::fs::PermissionsExt;
            fs::set_permissions(&directory, fs::Permissions::from_mode(0o700))
                .map_err(|e| e.to_string())?;
        }
        let path = directory.join("print.pdf");
        let prepared = (|| -> Result<Arc<LyraReaderDocument>, String> {
            engine
                .save_annotation_changes_copy(
                    path.to_string_lossy().into_owned(),
                    payload.annotations,
                    payload.bookmarks,
                    payload.updates,
                    payload.deletions,
                )
                .map_err(|e| e.to_string())?;
            LyraReaderEngine::new()
                .open_document(
                    path.to_string_lossy().into_owned(),
                    document.password.clone(),
                )
                .map_err(|e| e.to_string())
        })();
        match prepared {
            Ok(engine) => Ok(Self {
                engine,
                layout,
                _temporary: Some(OwnedDirectory(directory)),
                _session_directory: session_directory,
            }),
            Err(error) => {
                let _ = fs::remove_dir_all(directory);
                Err(error)
            }
        }
    }
    pub fn image_png(&self, page: u32, target: &str, revision: &str) -> Result<Vec<u8>, String> {
        self.engine
            .content_image_png(page, target.into(), revision.into())
            .map_err(|e| e.to_string())
    }
    pub fn drag_preview(
        &self,
        page: u32,
        target: &str,
        revision: &str,
        bounds: ContentBoxRecord,
        scale: f64,
    ) -> Result<ContentDragPreviewRecord, String> {
        // The shared handle owns immutable opened bytes, including across in-place
        // external writes. Do not reopen the public pathname or retain its mutable inode.
        self.engine
            .content_drag_preview(page, target.into(), revision.into(), bounds, scale)
            .map_err(|e| e.to_string())
    }
    pub fn query(&self, request: Value) -> Result<Value, String> {
        let page = || {
            request["page"]
                .as_u64()
                .and_then(|p| u32::try_from(p).ok())
                .ok_or("Missing page".to_string())
        };
        fn value<T: serde::Serialize>(
            result: Result<T, LyraReaderFfiError>,
        ) -> Result<Value, String> {
            serde_json::to_value(result.map_err(|e| e.to_string())?).map_err(|e| e.to_string())
        }
        let batch = |name: &str, maximum: u32| -> Result<u32, String> {
            match request.get(name) {
                None => Ok(maximum),
                Some(value) => value
                    .as_u64()
                    .and_then(|n| u32::try_from(n).ok())
                    .filter(|n| (1..=maximum).contains(n))
                    .ok_or_else(|| format!("Invalid index {name} batch")),
            }
        };
        match request["op"].as_str().unwrap_or("") {
            "annotation_passages" => {
                crate::passages::query(&self.engine, page()?, &request["entries"])
            }
            "note_markers" => {
                crate::note_markers::query(&self.engine, page()?, &request["entries"])
            }
            "references_scan_step" => {
                let progress = self
                    .engine
                    .references_scan_step(batch("pages", 4)?, batch("entries", 12)?)
                    .map_err(|e| e.to_string())?;
                // Partial records are working state, never a published sidebar index.
                Ok(
                    json!({"done":progress.done,"phase":progress.phase,"total_pages":progress.total_pages,
                    "records":if progress.done {serde_json::to_value(progress.records).map_err(|e|e.to_string())?} else {json!([])}}),
                )
            }
            "figures_scan_step" => {
                let progress = self
                    .engine
                    .figures_scan_step(batch("pages", 4)?)
                    .map_err(|e| e.to_string())?;
                Ok(
                    json!({"done":progress.done,"scanned_pages":progress.scanned_pages,"total_pages":progress.total_pages,
                    "records":if progress.done {serde_json::to_value(progress.records).map_err(|e|e.to_string())?} else {json!([])}}),
                )
            }
            "capture_region" => {
                let geometry = crate::region::paper_geometry(&request)?;
                let page = page()?;
                let number = |key: &str| {
                    request["rect"][key]
                        .as_f64()
                        .ok_or_else(|| format!("Missing region {key}"))
                };
                crate::region::capture(
                    &self.engine,
                    page,
                    self.layout.placement(page).map(|page| page.height_pt),
                    Rect::new(
                        number("x")?,
                        number("y")?,
                        number("width")?,
                        number("height")?,
                    ),
                    request["zoom"].as_f64().ok_or("Missing region zoom")?,
                    &geometry.indexed_regions,
                    geometry.glyphs.as_deref(),
                )
            }
            "info" => value(
                (0..self.engine.page_count())
                    .map(|p| self.engine.page_size_pt(p))
                    .collect::<Result<Vec<_>, _>>(),
            ),
            "layout" => crate::document::layout_value(&self.layout, &request),
            "outline" => value(self.engine.outline()),
            "text" => crate::selection::text_with_runs(&self.engine, page()?),
            "document_selection" => crate::selection::document_query(&self.engine, &request),
            "selection_hit" => crate::selection::hit_query(&self.engine, &request),
            "selection_margins" => value(self.engine.prepare_selection_margins()),
            "selection_margin_summary" => value(Ok(self.engine.selection_margin_summary())),
            "ai_reading_source" => {
                let text = request["text"].as_str().ok_or("Missing source text")?;
                if text.len() > lyra_reader_ai::chat::MAX_READING_SOURCE_BYTES {
                    return Err("The saved source exceeds the supported size.".into());
                }
                if text.lines().take(MAX_READING_SOURCE_RECTS + 1).count()
                    > MAX_READING_SOURCE_RECTS
                {
                    return Err("The source geometry exceeds the display budget.".into());
                }
                let rects = self
                    .engine
                    .locate_ai_reading_source(page()?, text.to_owned())
                    .map_err(|e| e.to_string())?;
                if rects.len() > MAX_READING_SOURCE_RECTS {
                    return Err("The source geometry exceeds the display budget.".into());
                }
                serde_json::to_value(rects).map_err(|e| e.to_string())
            }
            "citations" => value(self.engine.citations(page()?)),
            "page_targets" => Ok(
                json!({"links":self.engine.links(page()?).map_err(|e|e.to_string())?,"citations":self.engine.citations(page()?).map_err(|e|e.to_string())?,"mentions":self.engine.caption_mentions(page()?).map_err(|e|e.to_string())?}),
            ),
            "resolve_citations" => crate::document::reference_preview_value(
                self.engine
                    .resolve_citations_on(
                        page()?,
                        serde_json::from_value(request["labels"].clone())
                            .map_err(|e| e.to_string())?,
                    )
                    .map_err(|error| error.to_string())?,
            ),
            "references" => value(self.engine.references()),
            "figures" => value(self.engine.figures()),
            _ => Err("Unknown render snapshot query".into()),
        }
    }
    pub fn render_screen(
        &self,
        page: u32,
        scale: f64,
        region: Rect,
        annotated: bool,
    ) -> Result<PageBitmap, String> {
        let requested_scale = scale;
        let scale = bounded_raster_scale(region.size, scale).map_err(|e| e.to_string())?;
        if scale != requested_scale {
            // A budget-reduced source will be resampled by its consumer, so it cannot
            // retain physical RGB subpixels. Reuse the grayscale crop contract.
            return self.render(page, scale, region, annotated, false);
        }
        let image = self
            .engine
            .rasterize_screen_region(
                page,
                scale,
                ContentBoxRecord {
                    x: region.origin.x,
                    y: region.origin.y,
                    width: region.size.width,
                    height: region.size.height,
                },
                annotated,
            )
            .map_err(|e| e.to_string())?;
        if image.pixels.len() > MAX_PAGE_BYTES {
            return Err("Crop exceeded its byte budget".into());
        }
        Ok(image)
    }

    pub fn render(
        &self,
        page: u32,
        scale: f64,
        region: Rect,
        annotated: bool,
        transparent: bool,
    ) -> Result<PageBitmap, String> {
        let scale = bounded_raster_scale(Size::new(region.size.width, region.size.height), scale)
            .map_err(|e| e.to_string())?;
        let image = if annotated {
            self.engine.rasterize_region_with_annotations(
                page,
                scale,
                region.origin.x,
                region.origin.y,
                region.size.width,
                region.size.height,
            )
        } else {
            self.engine.rasterize_region(
                page,
                scale,
                region.origin.x,
                region.origin.y,
                region.size.width,
                region.size.height,
                transparent,
            )
        }
        .map_err(|e| e.to_string())?;
        if image.pixels.len() > MAX_PAGE_BYTES {
            return Err("Crop exceeded its byte budget".into());
        }
        Ok(image)
    }
}

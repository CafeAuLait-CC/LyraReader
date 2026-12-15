#pragma once
#include <cstddef>
#include <cstdint>

inline constexpr std::uint32_t LYRA_READER_DESKTOP_ABI_VERSION = 31;

// Owned Rust allocations: free each Buffer exactly once using buffer_free.
// Output buffers must be zero initialized; calls do not free previous contents.
// Document operations run on a worker, except the explicitly cache-only selection calls.
extern "C" {
std::uint32_t lyra_reader_desktop_abi_version();
double lyra_reader_desktop_zoom_preset_inset_pt();
std::size_t lyra_reader_desktop_paper_geometry_limit();
// The shared display-anchor gap map: remove/re-insert an inserted card's space in a global
// scroll offset. Invalid input returns NaN; a scroll inside conversation space stores the cut.
double lyra_reader_desktop_paper_unshifted_scroll(double display_y,double gap_top,double gap);
double lyra_reader_desktop_paper_shifted_scroll(double source_y,double gap_top,double gap);
// Shared wheel policy. One Qt axis -> the top-origin scroll offset delta; the Qt view adds it.
double lyra_reader_desktop_wheel_points_per_line();
double lyra_reader_desktop_wheel_scroll_delta(double pixel_delta,double angle_delta,
    bool precise,double wheel_scroll_lines);
struct LyraReaderDesktopDocument;
struct LyraReaderRenderSource;
struct LyraReaderDesktopHistory;
struct LyraReaderDesktopTerm;
struct LyraReaderBuffer { std::uint8_t *data; std::size_t len; };
struct LyraReaderDesktopChatGptAuth;
// Bind only a local browser callback. Poll 0 while pending, 1 for the one vault
// result, or 2 for error. Results are never displayed or logged. Free cancels.
LyraReaderDesktopChatGptAuth *lyra_reader_desktop_chatgpt_auth_begin(
    const std::uint8_t *data,std::size_t len,LyraReaderBuffer *browserUrl,LyraReaderBuffer *error);
LyraReaderDesktopChatGptAuth *lyra_reader_desktop_chatgpt_session_begin(
    const std::uint8_t *data,std::size_t len,LyraReaderBuffer *error);
// 0: pending, 1: result may contain vault material, 2: failure may include a retry registration ID.
std::uint32_t lyra_reader_desktop_chatgpt_auth_poll(
    const LyraReaderDesktopChatGptAuth *auth,LyraReaderBuffer *result,LyraReaderBuffer *error);
void lyra_reader_desktop_chatgpt_auth_free(LyraReaderDesktopChatGptAuth *auth);
// Bounded in-memory conversion. Offsets in the returned JSON are UTF-16.
bool lyra_reader_desktop_math_markup(const std::uint8_t *text,std::size_t len,
    LyraReaderBuffer *output,LyraReaderBuffer *error);
// Pure inspection of bounded wire identifiers; no document, credential or I/O.
bool lyra_reader_desktop_inspect_reasoning(const std::uint8_t *mode,std::size_t mode_len,
    const std::uint8_t *encoding,std::size_t encoding_len,LyraReaderBuffer *output,LyraReaderBuffer *error);
bool lyra_reader_desktop_generation_defaults(LyraReaderBuffer *output,LyraReaderBuffer *error);
// Synchronous saved-reading-position policy (identity keys, legacy migration, carry, prune).
// JSON in/out over owned buffers; no document handle, PDFium, cache directory or UI work. The
// request bytes are borrowed only for the call and bounded by the implementation.
bool lyra_reader_desktop_reading_position(const std::uint8_t *request,std::size_t request_len,
    LyraReaderBuffer *output,LyraReaderBuffer *error);
bool lyra_reader_desktop_prereading_gate(
    const std::uint8_t *policy,std::size_t policy_len,
    const std::uint8_t *phase,std::size_t phase_len,bool ready,
    const std::uint8_t *kind,std::size_t kind_len,LyraReaderBuffer *output,LyraReaderBuffer *error);
struct LyraReaderConnectionTest;
inline constexpr std::size_t LYRA_READER_CONNECTION_TEST_MAX_COMMAND_BYTES = 128u * 1024u;
LyraReaderConnectionTest *lyra_reader_desktop_connection_test_new(LyraReaderBuffer *error);
void lyra_reader_desktop_connection_test_cancel(const LyraReaderConnectionTest *service);
void lyra_reader_desktop_connection_test_free(LyraReaderConnectionTest *service);
bool lyra_reader_desktop_connection_test_command(const LyraReaderConnectionTest *service,
    const std::uint8_t *input,std::size_t length,LyraReaderBuffer *output,LyraReaderBuffer *error);
struct LyraReaderBitmap {
    std::uint32_t width, height, stride;
    double scale;
    LyraReaderBuffer pixels;
};
// Returned page-local point geometry is immutable until its one batch owner is freed.
struct LyraReaderTileRect {double x,y,width,height;};
struct LyraReaderPaperLayout {double height,split,gap;std::uint32_t has_split,reserved;};
struct LyraReaderPaperQuad {LyraReaderTileRect target,source;};
struct LyraReaderPaperQuadPair {std::uint32_t count,reserved;LyraReaderPaperQuad pieces[2];};
struct LyraReaderPaperPoint {double x,y;};
struct LyraReaderPaperHit {std::uint32_t present,reserved;LyraReaderPaperPoint point;};
struct LyraReaderPaperAxis {std::uint32_t present,reserved;double y;};
struct LyraReaderPaperBand {std::uint32_t present,reserved;double top,bottom;};
bool lyra_reader_desktop_paper_band(LyraReaderPaperLayout layout,double top,double bottom,
    LyraReaderPaperBand *output,LyraReaderBuffer *error);
// Pure unclamped anchor map: direction 0=source to display, 1=inverse (absent in gap).
bool lyra_reader_desktop_paper_axis(LyraReaderPaperLayout layout,double y,std::uint32_t direction,
    LyraReaderPaperAxis *output,LyraReaderBuffer *error);
struct LyraReaderPaperRegion {std::uint32_t count,reserved;LyraReaderTileRect bounds,pieces[2];};
// Clips source to original paper; native single-owner controls use bounds, static paint uses
// pieces. Successful count=0 is absent, not an error. Failures leave the output intact.
bool lyra_reader_desktop_paper_region(LyraReaderPaperLayout layout,double width,
    LyraReaderTileRect source,LyraReaderPaperRegion *output,LyraReaderBuffer *error);
// Half-open original paper hit. present=0 denotes a gap/outside; errors leave output intact.
bool lyra_reader_desktop_paper_hit(LyraReaderPaperLayout layout,double width,
    LyraReaderPaperPoint point,LyraReaderPaperHit *output,LyraReaderBuffer *error);
struct LyraReaderPaperSegment {LyraReaderPaperPoint from,to;};
struct LyraReaderPaperSegments {std::uint32_t count,reserved;LyraReaderPaperSegment pieces[2];};
// Clip the raw display sweep to each actual piece of paper, then map back to original points.
// Output is caller-owned/aligned and untouched on failure; it contains at most two segments.
bool lyra_reader_desktop_paper_segments(LyraReaderPaperLayout layout,double width,
    LyraReaderPaperPoint from,LyraReaderPaperPoint to,LyraReaderPaperSegments *output,LyraReaderBuffer *error);
// Pure display geometry. Caller-owned, non-overlapping arrays, at most 256 quads. Geometry
// is page-local 100% view points; no PDF, texture or I/O. Successful mapping allocates nothing. Zero count validates
// layout only and permits null arrays. All outputs stay untouched on invalid input.
bool lyra_reader_desktop_paper_quads(LyraReaderPaperLayout layout,const LyraReaderPaperQuad *input,
    std::size_t count,LyraReaderPaperQuadPair *output,LyraReaderBuffer *error);
struct LyraReaderPlannedTile {std::uint32_t column,row;LyraReaderTileRect target,render;};
struct LyraReaderPagePlan {
    std::uint32_t page;std::int32_t tier;double scale;std::size_t tile_count;
    LyraReaderPlannedTile tiles[96];
};
struct LyraReaderTilePlanBatch {LyraReaderPagePlan *plans;std::size_t len;};
// Density kind 0=tier,1=surface scale/budget; reserved must be zero.
// Density kind: 0 explicit tier, 1 legacy surface bucket, 2 budgeted exact surface.
struct LyraReaderTilePlanRequest {
    std::uint32_t page,density_kind;std::int32_t tier;std::uint32_t reserved;
    double width,height;LyraReaderTileRect visible;double required_scale;
    std::uint64_t resident_bytes;
};
// Pure bounded density-grid batch. At most 128 pages/96 tiles per page; no PDFium or I/O.
bool lyra_reader_desktop_plan_tiles(const LyraReaderTilePlanRequest *requests,std::size_t count,
    LyraReaderTilePlanBatch *output,LyraReaderBuffer *error);
void lyra_reader_desktop_tile_plan_free(LyraReaderTilePlanBatch batch);
// Pure bounded history control. The owner must outlive each synchronous borrow;
// retire it once after all commands finish. No PDFium, disk or network operation.
LyraReaderDesktopHistory *lyra_reader_desktop_history_new(LyraReaderBuffer *error);
void lyra_reader_desktop_history_free(LyraReaderDesktopHistory *history);
bool lyra_reader_desktop_history_command(const LyraReaderDesktopHistory *history,
    const std::uint8_t *request,std::size_t request_len,LyraReaderBuffer *output,LyraReaderBuffer *error);
// Typed password states are mapped from the shared Rust FFI error, never from text.
// Inputs/output buffers follow open's ownership contract; outcome may be null.
enum class LyraReaderOpenOutcome : std::uint32_t { Opened=0, PasswordRequired=1, WrongPassword=2, Unreadable=3 };
LyraReaderDesktopDocument *lyra_reader_desktop_open_checked(
    const std::uint8_t *path,std::size_t path_len,const std::uint8_t *password,std::size_t password_len,
    LyraReaderOpenOutcome *outcome,LyraReaderBuffer *error);
LyraReaderDesktopDocument *lyra_reader_desktop_open(const std::uint8_t *path, std::size_t path_len,
    const std::uint8_t *password, std::size_t password_len, LyraReaderBuffer *error);
void lyra_reader_desktop_close(LyraReaderDesktopDocument *document);
// Worker-only ephemeral popover: owns a frozen working revision and a separate audited request.
// Keep the document alive through new; free once, on a worker, after all command borrows end.
LyraReaderDesktopTerm *lyra_reader_desktop_term_new(const LyraReaderDesktopDocument *,LyraReaderBuffer *error);
bool lyra_reader_desktop_term_command(const LyraReaderDesktopTerm *,const std::uint8_t *request,
    std::size_t request_len,LyraReaderBuffer *output,LyraReaderBuffer *error);
void lyra_reader_desktop_term_free(LyraReaderDesktopTerm *);
// Worker-only batch decision; all handles stay alive through the call. Resolution
// 0=save, 1=discard. No draft is deleted. The owned JSON receipt can cancel this
// exact decision if the UI epoch changes; error/output start empty and are freed once.
bool lyra_reader_desktop_resolve_quit(const LyraReaderDesktopDocument *const *documents,
    std::size_t count,std::uint32_t resolution,LyraReaderBuffer *output,LyraReaderBuffer *error);
// Final bounded in-memory UI acknowledgement, with no I/O or PDFium operation.
bool lyra_reader_desktop_activate_quit(const std::uint8_t *receipt,std::size_t length,LyraReaderBuffer *error);
bool lyra_reader_desktop_cancel_quit(const LyraReaderDesktopDocument *document,
    const std::uint8_t *receipt,std::size_t length,LyraReaderBuffer *error);

bool lyra_reader_desktop_info(const LyraReaderDesktopDocument *document, LyraReaderBuffer *output, LyraReaderBuffer *error);
bool lyra_reader_desktop_render(const LyraReaderDesktopDocument *document, std::uint32_t page, double scale,
    LyraReaderBitmap *output, LyraReaderBuffer *error);
bool lyra_reader_desktop_render_annotated(const LyraReaderDesktopDocument *document, std::uint32_t page, double scale,
    LyraReaderBitmap *output, LyraReaderBuffer *error);
// Immutable revision. include_edits prepares a verified temporary PDF for printing;
// it never modifies the source PDF or sidecar. Preparation is a worker operation.
LyraReaderRenderSource *lyra_reader_desktop_render_source(const LyraReaderDesktopDocument *, bool include_edits, LyraReaderBuffer *error);
bool lyra_reader_desktop_source_command(const LyraReaderRenderSource *, const std::uint8_t *request,
    std::size_t request_len, LyraReaderBuffer *output, LyraReaderBuffer *error);
// Original bitmap PNG bytes from the pinned immutable source. The UTF-8 identities are
// borrowed during the call; free output/error buffers exactly once with buffer_free.
bool lyra_reader_desktop_source_image_png(const LyraReaderRenderSource *, std::uint32_t page,
    const std::uint8_t *target, std::size_t target_len, const std::uint8_t *revision,
    std::size_t revision_len, LyraReaderBuffer *output, LyraReaderBuffer *error);
void lyra_reader_desktop_render_source_free(LyraReaderRenderSource *);
// screen_text opts into opaque, native-pixel LCD coverage; false preserves crop/print pixels.
bool lyra_reader_desktop_render_region(const LyraReaderRenderSource *, std::uint32_t page, double scale,
    double x, double y, double width, double height, bool annotated, bool transparent, bool screen_text,
    LyraReaderBitmap *output, LyraReaderBuffer *error);
void lyra_reader_desktop_buffer_free(LyraReaderBuffer buffer);
// Document may be null only for the global audit_records and audit_clear operations.
bool lyra_reader_desktop_command(const LyraReaderDesktopDocument *document,
    const std::uint8_t *request, std::size_t request_len, LyraReaderBuffer *output, LyraReaderBuffer *error);
// Atomic-only admission stop; no locks, PDFium or I/O. The live handle is retained by the caller.
void lyra_reader_desktop_cancel_summary_batch(const LyraReaderDesktopDocument *document);
void lyra_reader_desktop_cancel_translation(const LyraReaderDesktopDocument *document);
// These synchronous calls only query prepared text; NotPrepared is distinct from Error.
// Ready owns a UTF-8 buffer; a miss/error leaves output untouched. Endpoints may be reversed.
enum class LyraReaderSelectionStatus : std::uint32_t { Error=0, NotPrepared=1, Ready=2 };
LyraReaderSelectionStatus lyra_reader_desktop_selection_text(const LyraReaderDesktopDocument *,
    std::uint32_t page,std::uint32_t start,std::uint32_t end,LyraReaderBuffer *output,LyraReaderBuffer *error);
struct LyraReaderSelectionRects { LyraReaderTileRect *rects; std::size_t len; };
LyraReaderSelectionStatus lyra_reader_desktop_selection_rects(const LyraReaderDesktopDocument *,
    std::uint32_t page,std::uint32_t start,std::uint32_t end,LyraReaderSelectionRects *output,LyraReaderBuffer *error);
void lyra_reader_desktop_selection_rects_free(LyraReaderSelectionRects batch);
std::size_t lyra_reader_desktop_selection_copy_limit();
bool lyra_reader_desktop_selection_copy_text(const std::uint8_t *text,std::size_t text_len,
    LyraReaderBuffer *output,LyraReaderBuffer *error);
// Pure control input, no document/PDFium work. Intent: 0 replace, 1 toggle, 2 extend.
// Output is the shared typed state's JSON (pages, nullable anchor), freed with buffer_free.
// Request/array remain live; output/error are distinct aligned writable empty buffers.
// An out-of-document target, a stale selected page or a stale anchor is sanitized by the
// shared policy rather than refused; the policy has no page-count cap.
struct LyraReaderPageSelectionRequest {
    std::uint32_t page_count, page, intent;
    std::int64_t anchor;
    const std::uint32_t *selected;
    std::size_t selected_len;
};
bool lyra_reader_desktop_page_selection_update(const LyraReaderPageSelectionRequest *,
    LyraReaderBuffer *output,LyraReaderBuffer *error);
// The anchor after a page-edit remap: the lowest selected page, or -1 for none.
std::int64_t lyra_reader_desktop_page_selection_edit_anchor(const std::uint32_t *selected,
    std::size_t selected_len);
// One detached, immutable crop pair; all dimensions are checked before allocating.
// Each output owns pixels freed once with buffer_free. Null/aliased/misaligned outputs fail.
std::size_t lyra_reader_desktop_drag_pair_limit();
bool lyra_reader_desktop_drag_preview(const LyraReaderRenderSource *,std::uint32_t page,
    const std::uint8_t *target,std::size_t target_len,const std::uint8_t *revision,std::size_t revision_len,
    double x,double y,double width,double height,double scale,
    LyraReaderBitmap *background,LyraReaderBitmap *foreground,LyraReaderBuffer *error);
double lyra_reader_desktop_zoom_offset(double offset, double anchor, double old_zoom, double new_zoom);
// Pure shared policy: zero means no fit/no change, never a valid percentage.
std::uint32_t lyra_reader_desktop_fit_percent(bool fit_page, double page_width, double page_height,
    double viewport_width, double viewport_height, double calibration);
std::uint32_t lyra_reader_desktop_viewport_fit(std::uint32_t page_count, std::uint32_t current_percent,
    double page_width, double page_height, double viewport_width, double viewport_height, double calibration);
// NaN means no usable transient layout range; retain the previous offset.
struct LyraReaderFitPageSpacing { double inset_pt; double gap_pt; };
LyraReaderFitPageSpacing lyra_reader_desktop_fit_page_spacing(double page_height, double viewport_height,
    double zoom, double preferred_gap);
double lyra_reader_desktop_clamp_scroll(double offset, double content_height, double viewport_height);
}

//! Session layer: a **platform-independent reading state machine**.
//!
//! This is the second anti-corruption layer for "port later without rewriting" (`docs/adr/0001`): scroll anchoring, zoom math,
//! layout, page turning, and navigation history all live here; the Swift/GTK/WinUI shells do only two things —
//! **translate UI events into [`Command`]s** and **render [`Event`]s into widgets**.
//!
//! Task mapping: T1.8 (viewport/layout/anchoring), T2.8 (history), T1.4 (scroll approach decision).
//!
//! The navigation-history state machine is in [`navigation`]; the shell drives it through the
//! FFI object `LyraReaderNavigationHistory` and keeps only published mirrors of the stacks.
//!
//! The thumbnail page-selection policy is in [`page_selection`]: plain/shift/command clicks
//! resolve to one sorted selection plus an extend anchor, and page commands ask the same module
//! which pages to act on. The mouse-wheel/trackpad normalization policy is in [`wheel`].
//!
//! The display-only anchor/gap rule is in [`anchor`]: display page tops and heights, the page
//! under a viewport, the anchor to restore and the reading offset to persist once conversation
//! gaps and Fit Page spacing are removed.
//!
//! The saved-reading-position identity rule is in [`reading_position`]: one primary key per
//! engine `DocumentId`, a content-SHA alias for a moved/renamed/copied file, a canonical-path
//! fallback, one-time legacy migration, a verified carry across an explicit save, and bounded
//! pruning. The macOS and Qt shells share that rule instead of each keeping a path-keyed format.

pub mod anchor;
pub mod command;
pub mod ink;
pub mod layout;
pub mod navigation;
pub mod page_selection;
pub mod paper;
pub mod reading_position;
pub mod viewport;
pub mod wheel;

pub use anchor::{
    DisplayLayout, LayoutAnchor, PaperGap, Presentation, shifted_scroll_y_pt, unshifted_scroll_y_pt,
};
pub use command::{Anchor, Command, Event, Layout, Zoom};
pub use layout::{DocumentLayout, LayoutMode, PagePlacement, PageRow};
pub use navigation::{
    NAVIGATION_HISTORY_LIMIT, NavigationHistory, ReaderLocation, ReaderSelection,
};
pub use page_selection::{
    PageSelection, post_page_edit_anchor, selected_page_indices, update_page_selection,
};
pub use viewport::{
    MAX_ZOOM_PERCENT, MIN_ZOOM_PERCENT, Viewport, ZOOM_PRESET_INSET_PT, ZoomRequest, clamp_scroll,
    fit_page_on_viewport_change, fit_page_spacing, resolve_zoom_percent, zoom_anchored_offset,
};
pub use wheel::{POINTS_PER_LINE, WheelMotion};

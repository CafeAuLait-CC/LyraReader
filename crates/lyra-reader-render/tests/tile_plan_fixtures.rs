//! Contract tests for the tile-plan equivalence fixtures.
//!
//! `tests/fixtures/tile-plan/plans.json` is the original zero-inset freeze and
//! `plans-with-edge-padding.json` is the same script after the reader started reserving the
//! document's paper-edge inset. The native suite (`TilePlanFixtureChecks`) replays them through
//! a real `AppState` and a deterministic in-memory engine; that suite only runs on macOS.
//!
//! The fixtures freeze the planner's *output* (LOD, ring, page bands, pinned keys and the tiles
//! actually submitted), not the planner input record. This test reconstructs the recorded
//! scenario inputs from the native driver's constants — ten 600×1200 pt pages, a 512 px tile,
//! the scenario viewport and zoom, and the labelled scroll/goto/fraction steps — and calls
//! [`lyra_reader_render::plan_tiles`] for every frozen step. It then compares the LOD, page
//! bands, pinned key set and the recorded submission order.
//!
//! # The ring input
//!
//! The band budget decision reads the *cropped bitmap sizes* of the cached tiles, which the
//! fixture does not record (it records only which tiles were submitted). The frozen `ringVh` is
//! replayed through the planner's documented measurement override
//! (`PlanRequest::ring_override_vh`, the same knob as `LYRA_READER_PREFETCH_RING_VH`), so this
//! test pins the band geometry, LOD, pinned set and order for the frozen ring. The ring ladder
//! itself is covered by the unit tests in `plan.rs`; re-deriving it would require inventing
//! cache inputs the asset does not contain.

use lyra_reader_render::{
    PREFETCH_RING_LADDER, PlanPage, PlanRect, PlanRequest, PlannedKey, plan_tiles,
};
use serde_json::Value;
use std::path::{Path, PathBuf};

const PAGE_WIDTH_PT: f64 = 600.0;
const PAGE_HEIGHT_PT: f64 = 1200.0;
const PAGE_COUNT: u32 = 10;
const TILE_SIZE_PX: u32 = 512;
const CACHE_BUDGET_BYTES: u64 = 256 * 1024 * 1024;
const BAND_BUDGET_OVERRIDE_BYTES: u64 = 24 * 1024 * 1024;
const MAX_LOD: i32 = 4;

fn fixture_directory() -> PathBuf {
    Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("../..")
        .join("tests/fixtures/tile-plan")
}

fn read_json(path: &Path) -> Value {
    let data = std::fs::read(path).unwrap_or_else(|e| panic!("read {}: {e}", path.display()));
    serde_json::from_slice(&data).unwrap_or_else(|e| panic!("parse {}: {e}", path.display()))
}

#[derive(Clone, Copy, Debug, PartialEq)]
enum Action {
    Reload,
    Scroll(f64),
    Zoom(i32),
    Goto(usize),
    Fraction(f64),
}

#[derive(Clone, Copy)]
struct Scenario {
    facing: bool,
    viewport_width_pt: f64,
    viewport_height_pt: f64,
    steps: &'static [(&'static str, Action)],
}

fn scenario(name: &str) -> Scenario {
    match name {
        "normal-scroll" => Scenario {
            facing: false,
            viewport_width_pt: 900.0,
            viewport_height_pt: 640.0,
            steps: &[
                ("start", Action::Reload),
                ("scroll-down-374", Action::Scroll(374.0)),
                ("scroll-down-375", Action::Scroll(375.0)),
                ("scroll-down-600", Action::Scroll(600.0)),
                ("scroll-up-374", Action::Scroll(-374.0)),
                ("jump-fraction-0.4", Action::Fraction(0.4)),
            ],
        },
        "deep-zoom-400" => Scenario {
            facing: false,
            viewport_width_pt: 900.0,
            viewport_height_pt: 640.0,
            steps: &[
                ("zoom-400", Action::Zoom(400)),
                ("scroll-down-374", Action::Scroll(374.0)),
                ("scroll-down-374-again", Action::Scroll(374.0)),
                ("scroll-up-374", Action::Scroll(-374.0)),
            ],
        },
        "zoom-round-trip" => Scenario {
            facing: false,
            viewport_width_pt: 900.0,
            viewport_height_pt: 640.0,
            steps: &[
                ("page-3", Action::Goto(2)),
                ("zoom-400", Action::Zoom(400)),
                ("zoom-100", Action::Zoom(100)),
                ("zoom-200", Action::Zoom(200)),
                ("zoom-400-again", Action::Zoom(400)),
            ],
        },
        "floating-preview" => Scenario {
            facing: false,
            viewport_width_pt: 900.0,
            viewport_height_pt: 640.0,
            steps: &[
                ("open-reference-preview", Action::Reload),
                ("scroll-down-374", Action::Scroll(374.0)),
                ("scroll-down-374-again", Action::Scroll(374.0)),
                ("scroll-up-748", Action::Scroll(-748.0)),
            ],
        },
        "facing-spread" => Scenario {
            facing: true,
            viewport_width_pt: 1100.0,
            viewport_height_pt: 700.0,
            steps: &[
                ("start", Action::Reload),
                ("scroll-down-374", Action::Scroll(374.0)),
                ("scroll-down-600", Action::Scroll(600.0)),
                ("scroll-up-374", Action::Scroll(-374.0)),
                ("zoom-70-centred", Action::Zoom(70)),
                ("zoom-140", Action::Zoom(140)),
            ],
        },
        other => panic!("fixture names an unknown scenario: {other}"),
    }
}

/// A minimal replay of the shell state the native fixture driver feeds to the planner.
struct Driver {
    facing: bool,
    edge_padding: bool,
    viewport_width_pt: f64,
    viewport_height_pt: f64,
    zoom_percent: i32,
    scroll_pt: f64,
    scroll_direction: f64,
}

impl Driver {
    fn new(scenario: Scenario, edge_padding: bool) -> Self {
        Self {
            facing: scenario.facing,
            edge_padding,
            viewport_width_pt: scenario.viewport_width_pt,
            viewport_height_pt: scenario.viewport_height_pt,
            zoom_percent: 100,
            scroll_pt: 0.0,
            scroll_direction: 1.0,
        }
    }

    fn zoom_factor(&self) -> f64 {
        f64::from(self.zoom_percent) / 100.0
    }

    /// The shell's paper-edge inset: the zoom preset's 8 pt of screen space converted to
    /// content points. `plans.json` predates the inset and freezes the zero-inset layout.
    fn document_inset_pt(&self) -> f64 {
        if self.edge_padding {
            8.0 / self.zoom_factor()
        } else {
            0.0
        }
    }

    fn viewport_height_content_pt(&self) -> f64 {
        (self.viewport_height_pt / self.zoom_factor()).max(1.0)
    }

    fn content_height_pt(&self) -> f64 {
        let rows = if self.facing {
            f64::from(PAGE_COUNT.div_ceil(2))
        } else {
            f64::from(PAGE_COUNT)
        };
        rows * PAGE_HEIGHT_PT + 2.0 * self.document_inset_pt()
    }

    fn content_width_pt(&self) -> f64 {
        if self.facing {
            2.0 * PAGE_WIDTH_PT
        } else {
            PAGE_WIDTH_PT
        }
    }

    fn engine_page_top_pt(&self, page: u32) -> f64 {
        if self.facing {
            f64::from(page / 2) * PAGE_HEIGHT_PT
        } else {
            f64::from(page) * PAGE_HEIGHT_PT
        }
    }

    /// The native fixture engine's `visiblePages`: pages whose row touches the query window
    /// plus the prefetch margin, before the shell shifts them by the paper inset.
    fn engine_visible_pages(
        &self,
        scroll_pt: f64,
        height_pt: f64,
        margin_pt: f64,
    ) -> Vec<(u32, f64)> {
        let mut pages = Vec::new();
        if self.facing {
            for row in 0..PAGE_COUNT.div_ceil(2) {
                let top = f64::from(row) * PAGE_HEIGHT_PT;
                if top + PAGE_HEIGHT_PT < scroll_pt - margin_pt
                    || top > scroll_pt + height_pt + margin_pt
                {
                    continue;
                }
                pages.push((row * 2, top));
                pages.push((row * 2 + 1, top));
            }
        } else {
            for page in 0..PAGE_COUNT {
                let top = f64::from(page) * PAGE_HEIGHT_PT;
                if top + PAGE_HEIGHT_PT < scroll_pt - margin_pt
                    || top > scroll_pt + height_pt + margin_pt
                {
                    continue;
                }
                pages.push((page, top));
            }
        }
        pages
    }

    /// `AIRegionState.regionVisiblePages` for the fixture's uniform paper inset: the engine is
    /// asked for a window widened by the inset, placements shift down by the inset, and the
    /// viewport-plus-margin filter runs in the shifted space.
    fn visible_pages(&self) -> Vec<PlanPage> {
        let height = self.viewport_height_content_pt();
        let margin = 2.0 * height;
        let inset = self.document_inset_pt();
        let raw =
            self.engine_visible_pages((self.scroll_pt - inset).max(0.0), height + inset, margin);
        let top = self.scroll_pt - margin;
        let bottom = self.scroll_pt + height + margin;
        raw.into_iter()
            .filter_map(|(page, engine_top)| {
                let display_top = engine_top + inset;
                (display_top < bottom && display_top + PAGE_HEIGHT_PT > top).then_some(PlanPage {
                    page,
                    top_pt: display_top,
                    left_pt: if self.facing && page % 2 == 1 {
                        PAGE_WIDTH_PT
                    } else {
                        0.0
                    },
                    width_pt: PAGE_WIDTH_PT,
                    height_pt: PAGE_HEIGHT_PT,
                    display_top_pt: display_top,
                    tear_split_pt: None,
                    tear_gap_pt: 0.0,
                })
            })
            .collect()
    }

    /// `AppState.visibleContentRect`: content points, with the page centred when it is narrower
    /// than the canvas. The fixture driver never sets a non-zero horizontal scroll origin.
    fn viewport_rect(&self) -> PlanRect {
        let zoom = self.zoom_factor();
        let centre_offset_pt =
            ((self.viewport_width_pt - self.content_width_pt() * zoom) / 2.0).max(0.0);
        PlanRect::new(
            -centre_offset_pt / zoom,
            self.scroll_pt,
            self.viewport_width_pt.max(1.0) / zoom,
            self.viewport_height_content_pt(),
        )
    }

    fn raster_lod(&self) -> u8 {
        let scale = (self.zoom_factor() * 2.0).max(0.05);
        (scale.log2().ceil() as i32).clamp(0, MAX_LOD) as u8
    }

    fn apply(&mut self, action: Action) {
        match action {
            Action::Reload => {}
            Action::Scroll(delta) => {
                if delta != 0.0 {
                    self.scroll_direction = delta.signum();
                }
                let content_delta = delta / self.zoom_factor().max(0.01);
                let maximum =
                    (self.content_height_pt() - self.viewport_height_content_pt()).max(0.0);
                self.scroll_pt = (self.scroll_pt + content_delta).clamp(0.0, maximum);
            }
            Action::Zoom(percent) => self.zoom_percent = percent,
            Action::Goto(page) => {
                self.scroll_pt = if page == 0 {
                    0.0
                } else {
                    self.engine_page_top_pt(page as u32) + self.document_inset_pt()
                };
            }
            Action::Fraction(fraction) => {
                let maximum =
                    (self.content_height_pt() - self.viewport_height_content_pt()).max(0.0);
                self.scroll_pt = fraction.clamp(0.0, 1.0) * maximum;
            }
        }
    }

    fn plan(&self, ring_vh: f64) -> PlanRequest {
        PlanRequest {
            viewport: self.viewport_rect(),
            scroll_direction: self.scroll_direction,
            zoom: self.zoom_factor(),
            tile_size_px: TILE_SIZE_PX,
            lod: self.raster_lod(),
            raster_scale: None,
            cache_budget_bytes: CACHE_BUDGET_BYTES,
            band_budget_override_bytes: Some(BAND_BUDGET_OVERRIDE_BYTES),
            ring_override_vh: Some(ring_vh),
            prefetch_columns: 0,
            want_all_columns: false,
            drawer_width_pt: 0.0,
            right_panel_layout_moving: false,
            pages: self.visible_pages(),
            cached_tiles: Vec::new(),
            prior_tiles: Vec::new(),
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
struct ExpectedPage {
    page: u32,
    first_column: u32,
    last_column: u32,
    first_row: u32,
    last_row: u32,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
struct ExpectedKey {
    page: u32,
    lod: u8,
    x: u32,
    y: u32,
}

fn expected_key(value: &Value) -> ExpectedKey {
    ExpectedKey {
        page: value["page"].as_u64().expect("key page") as u32,
        lod: value["lod"].as_u64().expect("key lod") as u8,
        x: value["x"].as_u64().expect("key x") as u32,
        y: value["y"].as_u64().expect("key y") as u32,
    }
}

fn expected_pages(step: &Value, scenario_name: &str, label: &str) -> Vec<ExpectedPage> {
    step["pages"]
        .as_array()
        .unwrap_or_else(|| panic!("{scenario_name}/{label}: pages array"))
        .iter()
        .map(|page| ExpectedPage {
            page: page["page"].as_u64().expect("page") as u32,
            first_column: page["firstColumn"].as_u64().expect("firstColumn") as u32,
            last_column: page["lastColumn"].as_u64().expect("lastColumn") as u32,
            first_row: page["firstRow"].as_u64().expect("firstRow") as u32,
            last_row: page["lastRow"].as_u64().expect("lastRow") as u32,
        })
        .collect()
}

fn key_of(key: &PlannedKey) -> ExpectedKey {
    ExpectedKey {
        page: key.page,
        lod: key.lod,
        x: key.x,
        y: key.y,
    }
}

fn sorted(mut keys: Vec<ExpectedKey>) -> Vec<ExpectedKey> {
    keys.sort_by_key(|key| (key.page, key.lod, key.y, key.x));
    keys
}

fn check_fixture(file_name: &str, edge_padding: bool) {
    let path = fixture_directory().join(file_name);
    let fixture = read_json(&path);
    assert_eq!(
        fixture["schema"].as_u64(),
        Some(1),
        "{file_name}: fixture schema"
    );
    let scenarios = fixture["scenarios"]
        .as_array()
        .unwrap_or_else(|| panic!("{file_name}: scenarios array"));
    assert_eq!(scenarios.len(), 5, "{file_name}: scenario count");

    for raw_scenario in scenarios {
        let name = raw_scenario["name"].as_str().expect("scenario name");
        let scenario = scenario(name);
        let steps = raw_scenario["steps"].as_array().expect("scenario steps");
        assert_eq!(
            steps.len(),
            scenario.steps.len(),
            "{name}: frozen step count"
        );

        let mut driver = Driver::new(scenario, edge_padding);
        for (raw_step, (label, action)) in steps.iter().zip(scenario.steps) {
            assert_eq!(
                raw_step["label"].as_str(),
                Some(*label),
                "{name}: step label"
            );
            driver.apply(*action);

            let ring_vh = raw_step["ringVh"].as_f64().expect("ringVh");
            assert!(
                PREFETCH_RING_LADDER.contains(&ring_vh),
                "{name}/{label}: the frozen ring {ring_vh} is a planner ladder rung"
            );
            let request = driver.plan(ring_vh);
            let plan = plan_tiles(&request)
                .unwrap_or_else(|| panic!("{name}/{label}: planner rejected valid fixture input"));

            assert_eq!(plan.lod, request.lod, "{name}/{label}: LOD");
            assert_eq!(
                plan.lod,
                raw_step["lod"].as_u64().expect("lod") as u8,
                "{name}/{label}: frozen LOD"
            );
            assert_eq!(plan.ring_vh, ring_vh, "{name}/{label}: replay ring");
            assert!(
                plan.retained.is_empty(),
                "{name}/{label}: no fixture step has a drawer"
            );

            let expected_pages = expected_pages(raw_step, name, label);
            assert_eq!(
                plan.pages
                    .iter()
                    .map(|page| {
                        (
                            page.page,
                            page.first_column,
                            page.last_column,
                            page.first_row,
                            page.last_row,
                        )
                    })
                    .collect::<Vec<_>>(),
                expected_pages
                    .iter()
                    .map(|page| {
                        (
                            page.page,
                            page.first_column,
                            page.last_column,
                            page.first_row,
                            page.last_row,
                        )
                    })
                    .collect::<Vec<_>>(),
                "{name}/{label}: page bands"
            );

            let plan_pinned = sorted(plan.pinned.iter().map(key_of).collect());
            let frozen_pinned = sorted(
                raw_step["pinned"]
                    .as_array()
                    .expect("pinned")
                    .iter()
                    .map(expected_key)
                    .collect(),
            );
            assert_eq!(
                plan_pinned, frozen_pinned,
                "{name}/{label}: pinned tile set"
            );
            assert!(
                plan.pinned.iter().all(|key| key.lod == request.lod),
                "{name}/{label}: every pinned tile is at the plan LOD"
            );

            let plan_tiles: Vec<(ExpectedKey, bool)> = plan
                .tiles
                .iter()
                .map(|tile| {
                    (
                        ExpectedKey {
                            page: tile.page,
                            lod: tile.lod,
                            x: tile.x,
                            y: tile.y,
                        },
                        tile.prefetch,
                    )
                })
                .collect();
            let frozen_scheduled: Vec<(ExpectedKey, bool)> = raw_step["scheduled"]
                .as_array()
                .expect("scheduled")
                .iter()
                .map(|tile| {
                    (
                        expected_key(tile),
                        tile["prefetch"].as_bool().expect("prefetch"),
                    )
                })
                .collect();
            for (key, _) in &frozen_scheduled {
                assert!(
                    plan.pinned.iter().any(|pinned| key_of(pinned) == *key),
                    "{name}/{label}: scheduled tile {key:?} is not pinned"
                );
            }
            let submitted: Vec<(ExpectedKey, bool)> = plan_tiles
                .iter()
                .filter(|(key, _)| frozen_scheduled.iter().any(|(frozen, _)| frozen == key))
                .copied()
                .collect();
            assert_eq!(
                submitted, frozen_scheduled,
                "{name}/{label}: submission order and prefetch flags"
            );
        }
    }
}

#[test]
fn zero_inset_tile_plan_fixture_replays() {
    check_fixture("plans.json", false);
}

#[test]
fn paper_edge_padding_tile_plan_fixture_replays() {
    check_fixture("plans-with-edge-padding.json", true);
}

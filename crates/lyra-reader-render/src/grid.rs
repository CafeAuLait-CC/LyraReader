//! Shared bounded grid enumeration, with explicit legacy and half-open boundaries.
//! Cache residency, job ownership and GPU uploads remain in the platform shell.
use crate::plan::PlanRect;
use std::fmt;

pub const MIN_DENSITY_TIER: i32 = -24;
pub const MAX_DENSITY_TIER: i32 = 28;
pub const MAX_PAGE_TILES: usize = 96;
pub const MAX_BATCH_PAGES: usize = 128;
pub(crate) const MAX_GRID_COORDINATE: f64 = 2_147_483_645.0;
pub(crate) const MAX_LEGACY_TILES: usize = 1 << 18;

#[derive(Clone, Copy)]
pub(crate) enum UpperEdge {
    HalfOpen,
    Inclusive,
    Inset(f64),
}
#[derive(Clone, Copy)]
pub(crate) struct AxisSpan {
    pub first: u32,
    pub last: u32,
}

/// `clamp_outside` preserves the legacy drawer's nearest-column behaviour. A
/// half-open viewport instead rejects a band that never intersects the paper.
pub(crate) fn axis_span(
    start: f64,
    end: f64,
    extent: f64,
    edge: f64,
    upper: UpperEdge,
    clamp_outside: bool,
    extra: u32,
) -> Option<AxisSpan> {
    if ![start, end, extent, edge].iter().all(|v| v.is_finite())
        || extent <= 0.0
        || edge <= 0.0
        || end <= start
    {
        return None;
    }
    let cells = (extent / edge).ceil();
    if !cells.is_finite() || !(1.0..=MAX_GRID_COORDINATE).contains(&cells) {
        return None;
    }
    if !clamp_outside && (start >= extent || end <= 0.0) {
        return None;
    }
    let mut first = (start / edge).floor().max(0.0);
    if clamp_outside {
        first = first.min(cells - 1.0);
    }
    let mut last = match upper {
        UpperEdge::HalfOpen => (end / edge).ceil() - 1.0,
        UpperEdge::Inclusive => (end / edge).floor() + f64::from(extra),
        UpperEdge::Inset(inset) => ((end - inset) / edge).floor(),
    };
    if clamp_outside {
        last = last.max(first);
    }
    last = last.min(cells - 1.0);
    if !first.is_finite()
        || !last.is_finite()
        || first > last
        || first > MAX_GRID_COORDINATE
        || last < 0.0
    {
        return None;
    }
    // Both values are finite, integral, non-negative and within the coordinate cap.
    Some(AxisSpan {
        first: first as u32,
        last: last as u32,
    })
}
pub(crate) fn coordinates(x: AxisSpan, y: AxisSpan) -> impl Iterator<Item = (u32, u32)> {
    (y.first..=y.last).flat_map(move |row| (x.first..=x.last).map(move |column| (column, row)))
}
pub(crate) fn count(x: AxisSpan, y: AxisSpan) -> Option<usize> {
    let columns = u64::from(x.last)
        .checked_sub(u64::from(x.first))?
        .checked_add(1)?;
    let rows = u64::from(y.last)
        .checked_sub(u64::from(y.first))?
        .checked_add(1)?;
    usize::try_from(columns.checked_mul(rows)?).ok()
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum GridError {
    InvalidGeometry,
    InvalidBudget,
    TooManyPages,
    TooManyTiles,
}
impl fmt::Display for GridError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(match self {
            Self::InvalidGeometry => "Tile planning requires finite bounded geometry",
            Self::InvalidBudget => "Tile planning requires a valid resident pixel budget",
            Self::TooManyPages => "Tile planning exceeds its page batch limit",
            Self::TooManyTiles => "Tile planning exceeds its bounded tile capacity",
        })
    }
}
impl std::error::Error for GridError {}
#[derive(Clone, Copy, Debug)]
pub enum Density {
    /// Explicit tier used by cache consumers and deterministic fixtures.
    Tier(i32),
    /// Actual zoom × backing scale and this surface's resident-pixel allocation.
    Surface {
        required_scale: f64,
        resident_bytes: u64,
    },
    /// Preserve actual device density while the visible tiles fit this surface.
    /// Budget pressure falls back through existing tiers; old Surface is unchanged.
    SurfaceExact {
        required_scale: f64,
        resident_bytes: u64,
    },
}
/// Page-local top-left geometry in PDF points; density is relative to 72 dpi.
#[derive(Clone, Copy, Debug)]
pub struct GridPageRequest {
    pub page: u32,
    pub width: f64,
    pub height: f64,
    pub visible: PlanRect,
    pub density: Density,
}
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct GridTile {
    pub column: u32,
    pub row: u32,
    pub target: PlanRect,
    pub render: PlanRect,
}
#[derive(Clone, Debug, PartialEq)]
pub struct GridPagePlan {
    pub page: u32,
    pub tier: i32,
    pub scale: f64,
    pub tiles: Vec<GridTile>,
}

fn density_scale(tier: i32) -> f64 {
    (f64::from(tier) / 4.0).exp2()
}
fn visible_count(view: PlanRect, edge: f64) -> f64 {
    ((view.max_x() / edge).ceil() - (view.x / edge).floor())
        * ((view.max_y() / edge).ceil() - (view.y / edge).floor())
}
fn clipped(rect: PlanRect, width: f64, height: f64) -> PlanRect {
    let x = rect.x.max(0.0);
    let y = rect.y.max(0.0);
    PlanRect::new(
        x,
        y,
        rect.max_x().min(width) - x,
        rect.max_y().min(height) - y,
    )
}
fn plan_page(request: &GridPageRequest) -> Result<GridPagePlan, GridError> {
    let r = request.visible;
    if ![
        request.width,
        request.height,
        r.x,
        r.y,
        r.width,
        r.height,
        r.max_x(),
        r.max_y(),
    ]
    .iter()
    .all(|v| v.is_finite())
        || request.width <= 0.0
        || request.height <= 0.0
    {
        return Err(GridError::InvalidGeometry);
    }
    let (mut tier, budget, exact_scale) = match request.density {
        Density::Tier(tier) => (tier.clamp(MIN_DENSITY_TIER, MAX_DENSITY_TIER), None, None),
        Density::Surface {
            required_scale,
            resident_bytes,
        }
        | Density::SurfaceExact {
            required_scale,
            resident_bytes,
        } => {
            if !required_scale.is_finite() || required_scale <= 0.0 {
                return Err(GridError::InvalidGeometry);
            }
            if resident_bytes < 2 * 1024 * 1024 {
                return Err(GridError::InvalidBudget);
            }
            let tier = (required_scale.log2() * 4.0)
                .ceil()
                .clamp(f64::from(MIN_DENSITY_TIER), f64::from(MAX_DENSITY_TIER))
                as i32;
            (
                tier,
                Some(resident_bytes - resident_bytes.min(4 * 1024 * 1024).min(resident_bytes / 4)),
                matches!(request.density, Density::SurfaceExact { .. }).then_some(
                    required_scale.clamp(
                        density_scale(MIN_DENSITY_TIER),
                        density_scale(MAX_DENSITY_TIER),
                    ),
                ),
            )
        }
    };
    let scale_at = |tier| {
        exact_scale.map_or_else(
            || density_scale(tier),
            |scale| scale.min(density_scale(tier)),
        )
    };
    let view = clipped(r, request.width, request.height);
    if r.width <= 0.0 || r.height <= 0.0 || view.width <= 0.0 || view.height <= 0.0 {
        return Ok(GridPagePlan {
            page: request.page,
            tier,
            scale: scale_at(tier),
            tiles: vec![],
        });
    }
    if exact_scale.is_some() {
        // A different density changes grid phase, so a coarser grid need not have
        // fewer visible cells. Recheck both caps on every candidate, before allocation.
        loop {
            let count = visible_count(view, 512.0 / scale_at(tier));
            let over_budget =
                budget.is_some_and(|bytes| count * 515.0 * 515.0 * 4.0 > bytes as f64);
            if count <= MAX_PAGE_TILES as f64 && !over_budget {
                break;
            }
            if tier == MIN_DENSITY_TIER {
                return Err(if over_budget {
                    GridError::InvalidBudget
                } else {
                    GridError::TooManyTiles
                });
            }
            tier -= 1;
        }
    } else {
        // Keep the existing per-surface pixel reserve before applying the page's tile cap.
        if let Some(bytes) = budget {
            while tier > MIN_DENSITY_TIER
                && visible_count(view, 512.0 / density_scale(tier)) * 515.0 * 515.0 * 4.0
                    > bytes as f64
            {
                tier -= 1;
            }
        }
        while tier > MIN_DENSITY_TIER
            && visible_count(view, 512.0 / density_scale(tier)) > MAX_PAGE_TILES as f64
        {
            tier -= 1;
        }
    }
    let scale = scale_at(tier);
    let edge = 512.0 / scale;
    let x = axis_span(
        view.x,
        view.max_x(),
        request.width,
        edge,
        UpperEdge::HalfOpen,
        false,
        0,
    )
    .ok_or(GridError::InvalidGeometry)?;
    let y = axis_span(
        view.y,
        view.max_y(),
        request.height,
        edge,
        UpperEdge::HalfOpen,
        false,
        0,
    )
    .ok_or(GridError::InvalidGeometry)?;
    let count = count(x, y).ok_or(GridError::TooManyTiles)?;
    if count > MAX_PAGE_TILES {
        return Err(GridError::TooManyTiles);
    }
    let mut tiles = Vec::with_capacity(count);
    for (column, row) in coordinates(x, y) {
        let target = clipped(
            PlanRect::new(f64::from(column) * edge, f64::from(row) * edge, edge, edge),
            request.width,
            request.height,
        );
        let bleed = 1.0 / scale;
        let render = clipped(
            PlanRect::new(
                target.x - bleed,
                target.y - bleed,
                target.width + 2.0 * bleed,
                target.height + 2.0 * bleed,
            ),
            request.width,
            request.height,
        );
        tiles.push(GridTile {
            column,
            row,
            target,
            render,
        });
    }
    // Equal-distance submissions now have an explicit row/column tie order. The
    // previous shell std::sort left those ties unspecified; density/coverage is unchanged.
    let distance = |tile: &GridTile| {
        let rect = tile.target;
        (rect.x + rect.width / 2.0 - view.x - view.width / 2.0)
            .hypot(rect.y + rect.height / 2.0 - view.y - view.height / 2.0)
    };
    tiles.sort_by(|a, b| distance(a).total_cmp(&distance(b)));
    Ok(GridPagePlan {
        page: request.page,
        tier,
        scale,
        tiles,
    })
}

/// One bounded control-plane call returns complete page-local plans. No cache or
/// raster work occurs here; any error rejects the batch rather than returning partial work.
pub fn plan_density_batch(requests: &[GridPageRequest]) -> Result<Vec<GridPagePlan>, GridError> {
    if requests.len() > MAX_BATCH_PAGES {
        return Err(GridError::TooManyPages);
    }
    requests.iter().map(plan_page).collect()
}

#[cfg(test)]
mod tests {
    use super::*;
    fn request() -> GridPageRequest {
        GridPageRequest {
            page: 0,
            width: 595.0,
            height: 842.0,
            visible: PlanRect::new(0.0, 0.0, 256.0, 256.0),
            density: Density::Tier(4),
        }
    }
    #[test]
    fn exact_surface_keeps_actual_density_and_preserves_legacy_buckets() {
        let mut r = request();
        r.visible = PlanRect::new(80.0, 100.0, 220.0, 180.0);
        for required in [0.01, 0.7, 1.49, 3.61, 3.6576, 3.69, 127.99, 256.0] {
            r.visible = PlanRect::new(
                0.0,
                0.0,
                (220.0_f64 / required).min(r.width),
                (180.0_f64 / required).min(r.height),
            );
            r.density = Density::SurfaceExact {
                required_scale: required,
                resident_bytes: 192 * 1024 * 1024,
            };
            let p = plan_density_batch(&[r]).unwrap().remove(0);
            assert_eq!(
                p.scale,
                required.clamp(
                    density_scale(MIN_DENSITY_TIER),
                    density_scale(MAX_DENSITY_TIER)
                )
            );
            assert!(!p.tiles.is_empty() && p.tiles.len() <= MAX_PAGE_TILES);
            for t in p.tiles {
                assert!(
                    t.render.width * p.scale <= 514.000001
                        && t.render.height * p.scale <= 514.000001
                );
                assert!(t.render.x <= t.target.x && t.render.y <= t.target.y);
                assert!(
                    t.render.max_x() + 1e-9 >= t.target.max_x()
                        && t.render.max_y() + 1e-9 >= t.target.max_y()
                );
            }
        }
        r.density = Density::Surface {
            required_scale: 3.61,
            resident_bytes: 192 * 1024 * 1024,
        };
        assert_eq!(plan_density_batch(&[r]).unwrap()[0].scale, 4.0);
    }
    #[test]
    fn exact_surface_rechecks_budget_and_grid_phase_before_enumeration() {
        let mut r = request();
        for scale in [0.7, 1.01, 1.49, 3.61, 4.378351700468261, 8.1, 127.0] {
            for bytes in [2, 4, 16, 64] {
                for (x, y, w, h) in [
                    (0.0, 0.0, 595.0, 842.0),
                    (127.9, 191.8, 267.0, 316.0),
                    (511.0, 791.0, 83.0, 50.0),
                ] {
                    r.visible = PlanRect::new(x, y, w, h);
                    let resident = bytes * 1024 * 1024;
                    r.density = Density::SurfaceExact {
                        required_scale: scale,
                        resident_bytes: resident,
                    };
                    let p = plan_density_batch(&[r]).unwrap().remove(0);
                    let reserve = resident.min(4 * 1024 * 1024).min(resident / 4);
                    assert!(p.scale <= scale && p.tiles.len() <= MAX_PAGE_TILES);
                    assert!(p.tiles.len() as u64 * 515 * 515 * 4 <= resident - reserve);
                    let mut covered = 0.0;
                    for t in &p.tiles {
                        let a = clipped(
                            PlanRect::new(
                                t.target.x.max(x),
                                t.target.y.max(y),
                                (t.target.max_x().min(x + w) - t.target.x.max(x)).max(0.0),
                                (t.target.max_y().min(y + h) - t.target.y.max(y)).max(0.0),
                            ),
                            r.width,
                            r.height,
                        );
                        if a.width > 0.0 && a.height > 0.0 {
                            covered += a.width * a.height;
                        }
                    }
                    assert!(
                        (covered - w * h).abs() < 1e-6 * w * h,
                        "scale={scale} budget={bytes} coverage={covered}"
                    );
                }
            }
        }
        for bad in [f64::NAN, f64::INFINITY, 0.0, -1.0] {
            r.density = Density::SurfaceExact {
                required_scale: bad,
                resident_bytes: 16 * 1024 * 1024,
            };
            assert_eq!(plan_density_batch(&[r]), Err(GridError::InvalidGeometry));
        }
        r.density = Density::SurfaceExact {
            required_scale: 1.0,
            resident_bytes: 0,
        };
        assert_eq!(plan_density_batch(&[r]), Err(GridError::InvalidBudget));
        r.density = Density::SurfaceExact {
            required_scale: 1.0,
            resident_bytes: 2 * 1024 * 1024,
        };
        r.visible = PlanRect::new(1000.0, 0.0, 10.0, 10.0);
        assert!(plan_density_batch(&[r]).unwrap()[0].tiles.is_empty());
    }
    #[test]
    fn half_open_boundaries_and_legacy_edges_are_explicit() {
        let a = axis_span(0.0, 256.0, 595.0, 256.0, UpperEdge::HalfOpen, false, 0).unwrap();
        assert_eq!((a.first, a.last), (0, 0));
        let b = axis_span(0.0, 256.0, 595.0, 256.0, UpperEdge::Inclusive, true, 0).unwrap();
        assert_eq!((b.first, b.last), (0, 1));
        let plan = plan_density_batch(&[request()]).unwrap();
        assert_eq!(plan[0].tiles.len(), 1);
        let mut crossing = request();
        crossing.visible = PlanRect::new(255.9999, 255.9999, 0.0002, 0.0002);
        assert_eq!(plan_density_batch(&[crossing]).unwrap()[0].tiles.len(), 4);
    }
    #[test]
    fn quarters_negative_tiers_caps_and_surface_budget_are_preserved() {
        let mut r = request();
        r.visible = PlanRect::new(0.0, 0.0, 595.0, 842.0);
        r.density = Density::Tier(28);
        let p = plan_density_batch(&[r]).unwrap();
        assert!(p[0].tier < 28 && p[0].tiles.len() <= 96);
        r.density = Density::Tier(-3);
        let p = plan_density_batch(&[r]).unwrap();
        assert_eq!(p[0].scale, (-0.75_f64).exp2());
        r.density = Density::Surface {
            required_scale: 4.0,
            resident_bytes: 2 * 1024 * 1024,
        };
        let p = plan_density_batch(&[r]).unwrap();
        assert!(p[0].tier < 8);
        for t in &p[0].tiles {
            assert!(
                t.render.x >= 0.0
                    && t.render.y >= 0.0
                    && t.render.max_x() <= r.width
                    && t.render.max_y() <= r.height
            );
        }
    }
    #[test]
    fn resident_policy_matches_frozen_surface_examples() {
        for (scale, bytes, expected) in [
            (0.25, 2 * 1024 * 1024, -8),
            (1.0, 2 * 1024 * 1024, -3),
            (4.0, 2 * 1024 * 1024, -3),
            (4.0, 16 * 1024 * 1024, 3),
            (4.0, 64 * 1024 * 1024, 8),
            (1.4, 64 * 1024 * 1024, 2),
        ] {
            let mut r = request();
            r.visible = PlanRect::new(0.0, 0.0, 595.0, 842.0);
            r.density = Density::Surface {
                required_scale: scale,
                resident_bytes: bytes,
            };
            assert_eq!(plan_density_batch(&[r]).unwrap()[0].tier, expected);
        }
    }

    #[test]
    fn equal_distance_submissions_keep_row_major_ties() {
        let mut r = request();
        r.visible = PlanRect::new(0.0, 0.0, 512.0, 512.0);
        let p = plan_density_batch(&[r]).unwrap();
        assert_eq!(
            p[0].tiles
                .iter()
                .map(|t| (t.column, t.row))
                .collect::<Vec<_>>(),
            vec![(0, 0), (1, 0), (0, 1), (1, 1)]
        );
    }

    #[test]
    fn invalid_or_huge_work_is_rejected_before_enumeration() {
        let mut r = request();
        r.width = f64::NAN;
        assert_eq!(plan_density_batch(&[r]), Err(GridError::InvalidGeometry));
        r = request();
        r.width = 1e300;
        r.height = 1e300;
        r.visible = PlanRect::new(0.0, 0.0, 1e300, 1e300);
        assert!(plan_density_batch(&[r]).is_err());
        assert_eq!(
            plan_density_batch(&vec![request(); MAX_BATCH_PAGES + 1]),
            Err(GridError::TooManyPages)
        );
        r = request();
        r.density = Density::Surface {
            required_scale: 1.0,
            resident_bytes: 0,
        };
        assert_eq!(plan_density_batch(&[r]), Err(GridError::InvalidBudget));
        r = request();
        r.visible = PlanRect::new(1000.0, 0.0, 10.0, 10.0);
        assert!(plan_density_batch(&[r]).unwrap()[0].tiles.is_empty());
    }
}

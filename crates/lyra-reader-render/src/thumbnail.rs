//! Projection of already rasterized thumbnails across verified document revisions.
//! This is a bounded optimization, never an undo stack or a source of edit state.

use std::collections::VecDeque;

const MAX_EDGES: usize = 32;
const MAX_SLOTS: usize = 262_144;

/// Old page to surviving page. Missing entries require a fresh raster.
/// A rotation may show the old pixels temporarily, never as a cache hit.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct ThumbnailMap {
    pub destinations: Vec<Option<u32>>,
    pub preview_only: Vec<u32>,
}

struct Edge {
    from: String,
    to: String,
    forward: ThumbnailMap,
    reverse: ThumbnailMap,
}

/// Per open document. Endpoints are the hashes of the immutable PDFs, not
/// revision numbers or paths, both of which can be recycled after undo.
#[derive(Default)]
pub struct ThumbnailHistory {
    edges: VecDeque<Edge>,
}

impl ThumbnailHistory {
    /// Record only proven correspondences. Validate the entire permutation,
    /// even for pages that are later invalidated by annotation materialization.
    pub fn remember(
        &mut self,
        from: &str,
        to: &str,
        page_map: &[Option<u32>],
        next_count: u32,
        rotations: &[u32],
        changed: &[u32],
    ) -> Option<&ThumbnailMap> {
        let n = usize::try_from(next_count).ok()?;
        let slots = page_map.len().checked_add(n)?;
        if from.is_empty() || to.is_empty() || from == to || slots > MAX_SLOTS {
            return None;
        }
        let mut reverse = ThumbnailMap {
            destinations: vec![None; n],
            preview_only: Vec::new(),
        };
        for (old, &destination) in page_map.iter().enumerate() {
            if let Some(new) = destination {
                let slot = reverse.destinations.get_mut(new as usize)?;
                if slot.replace(u32::try_from(old).ok()?).is_some() {
                    return None;
                }
            }
        }
        let mut forward = ThumbnailMap {
            destinations: page_map.to_vec(),
            preview_only: Vec::new(),
        };
        for &old in changed {
            if let Some(new) = forward.destinations.get_mut(old as usize)?.take() {
                reverse.destinations[new as usize] = None;
            }
        }
        let mut rotated = vec![false; page_map.len()];
        for &old in rotations {
            *rotated.get_mut(old as usize)? = true;
        }
        for (old, &new) in forward.destinations.iter().enumerate() {
            if rotated[old]
                && let Some(new) = new
            {
                forward.preview_only.push(u32::try_from(old).ok()?);
                reverse.preview_only.push(new);
            }
        }
        let mut total = self.edges.iter().map(Edge::slots).sum::<usize>() + slots;
        while self.edges.len() >= MAX_EDGES || total > MAX_SLOTS {
            total -= self.edges.pop_front()?.slots();
        }
        self.edges.push_back(Edge {
            from: from.into(),
            to: to.into(),
            forward,
            reverse,
        });
        self.edges.back().map(|edge| &edge.forward)
    }

    /// A missing edge (including after recovery) means drop all cached pixels.
    pub fn between(&self, from: &str, to: &str) -> Option<&ThumbnailMap> {
        self.edges.iter().rev().find_map(|edge| {
            if edge.from == from && edge.to == to {
                Some(&edge.forward)
            } else if edge.to == from && edge.from == to {
                Some(&edge.reverse)
            } else {
                None
            }
        })
    }
}

impl Edge {
    fn slots(&self) -> usize {
        self.forward.destinations.len() + self.reverse.destinations.len()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn symmetric_reuse_distinguishes_rotation_deletion_and_edited_pixels() {
        let mut history = ThumbnailHistory::default();
        let map = [Some(2), None, Some(0), Some(3)];
        let forward = history
            .remember("a", "b", &map, 4, &[0, 2, 0], &[2])
            .unwrap();
        assert_eq!(forward.destinations, [Some(2), None, None, Some(3)]);
        assert_eq!(forward.preview_only, [0]);
        let reverse = history.between("b", "a").unwrap();
        assert_eq!(reverse.destinations, [None, None, Some(0), Some(3)]);
        assert_eq!(reverse.preview_only, [2]);
        assert!(history.between("a", "c").is_none());
    }

    #[test]
    fn malformed_or_over_budget_maps_never_publish_partial_edges() {
        let mut h = ThumbnailHistory::default();
        assert!(
            h.remember("a", "b", &[Some(0), Some(0)], 2, &[], &[0])
                .is_none()
        );
        assert!(h.remember("a", "b", &[Some(2)], 2, &[], &[]).is_none());
        assert!(
            h.remember("a", "b", &[Some(0)], u32::MAX, &[], &[])
                .is_none()
        );
        assert!(h.remember("a", "b", &[Some(0)], 1, &[1], &[]).is_none());
        assert!(h.remember("a", "b", &[Some(0)], 1, &[], &[1]).is_none());
        assert!(h.between("a", "b").is_none());
        for i in 0..=MAX_EDGES {
            h.remember("a", &i.to_string(), &[Some(0)], 1, &[], &[])
                .unwrap();
        }
        assert!(h.between("a", "0").is_none());
        assert!(h.between("a", "1").is_some());
    }
}

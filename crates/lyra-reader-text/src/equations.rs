//! Numbered display equations and their local preview rectangles.

use crate::{Caption, union_boxes};
use lyra_reader_core::{RawTextPage, Rect};

/// The printed right-margin number anchors a display equation. Prose and adjacent equation
/// numbers bound its vertical band, so a preview cannot adopt the entire surrounding derivation.
pub fn find_numbered_equations(page: &RawTextPage, bounds: Rect) -> Vec<Caption> {
    let reading = crate::line_numbers::ReadingPage::new(page);
    let page = reading.text.as_ref();
    let chars: Vec<char> = page
        .chars
        .iter()
        .map(|c| char::from_u32(c.unicode).unwrap_or(char::REPLACEMENT_CHARACTER))
        .collect();
    let gutter = std::cell::OnceCell::new();
    let mut anchors = Vec::new();
    for start in 0..chars.len() {
        if chars[start] != '(' {
            continue;
        }
        let Some(length) = crate::numbered::label_len(&chars[start + 1..]) else {
            continue;
        };
        let end = start + length + 2;
        if chars.get(end - 1) != Some(&')') {
            continue;
        }
        let number = union_boxes(&page.chars[start..end]);
        // A display label is near the right edge of its own column. Compute the
        // gutter only on pages that actually contain a possible equation label.
        let split =
            *gutter.get_or_init(|| crate::tables::column_gutter(&crate::lines_from(page), None));
        let column = match split {
            Some(x) if number.max_x() <= x => Rect::new(
                bounds.origin.x,
                bounds.origin.y,
                x - bounds.origin.x,
                bounds.size.height,
            ),
            Some(x) if number.origin.x >= x => {
                Rect::new(x, bounds.origin.y, bounds.max_x() - x, bounds.size.height)
            }
            Some(_) => continue,
            None => bounds,
        };
        if number.origin.x < column.origin.x + column.size.width * 0.65 {
            continue;
        }
        let center = number.origin.y + number.size.height / 2.0;
        let height = number.size.height.max(8.0);
        let row: Vec<_> = page
            .chars
            .iter()
            .filter(|c| {
                let y = c.rect.origin.y + c.rect.size.height / 2.0;
                (y - center).abs() < height * 1.5
                    && c.rect.origin.x >= column.origin.x
                    && c.rect.max_x() < number.origin.x
                    && char::from_u32(c.unicode).is_some_and(|c| !c.is_whitespace())
            })
            .collect();
        let right = row.iter().map(|c| c.rect.max_x()).max_by(f64::total_cmp);
        let math = row.iter().any(|c| {
            crate::superscript::is_math_font(&c.font_name)
                || char::from_u32(c.unicode).is_some_and(|c| "=≤≥∑∫±".contains(c))
        });
        if !math
            || row.len() < 2
            || right.is_none_or(|right| number.origin.x - right < height * 1.5)
        {
            continue;
        }
        anchors.push((start, end, number, center, column));
    }
    let lines = crate::caption_lines(page, &chars);
    anchors
        .iter()
        .filter_map(|&(mut start, mut end, number, center, column)| {
            let mut bottom = (center - 64.0).max(bounds.origin.y);
            let mut top = (center + 64.0).min(bounds.max_y());
            for &(_, _, _, other, other_column) in &anchors {
                if column != other_column {
                    continue;
                }
                if other > center {
                    top = top.min((other + center) / 2.0);
                }
                if other < center {
                    bottom = bottom.max((other + center) / 2.0);
                }
            }
            for line in &lines {
                if line.rect.max_x() <= column.origin.x || line.rect.origin.x >= column.max_x() {
                    continue;
                }
                let prose_letters = page.chars[line.start..line.end]
                    .iter()
                    .filter(|c| {
                        !crate::superscript::is_math_font(&c.font_name)
                            && char::from_u32(c.unicode).is_some_and(char::is_alphabetic)
                    })
                    .count();
                let prose_words = line
                    .raw
                    .split_whitespace()
                    .filter(|word| word.chars().filter(|c| c.is_alphabetic()).count() >= 3)
                    .count();
                if prose_letters < 14 || prose_words < 3 {
                    continue;
                }
                if line.rect.origin.y > number.max_y() {
                    top = top.min(line.rect.origin.y - 2.0);
                }
                if line.rect.max_y() < number.origin.y {
                    bottom = bottom.max(line.rect.max_y() + 2.0);
                }
            }
            let glyphs: Vec<_> = page
                .chars
                .iter()
                .filter(|c| {
                    let y = c.rect.origin.y + c.rect.size.height / 2.0;
                    y >= bottom
                        && y <= top
                        && c.rect.origin.x >= column.origin.x
                        && c.rect.max_x() <= number.max_x() + 1.0
                        && char::from_u32(c.unicode).is_some_and(|c| !c.is_whitespace())
                })
                .cloned()
                .collect();
            let rect = union_boxes(&glyphs);
            let margin = 4.0;
            let rect = Rect::new(
                rect.origin.x - margin,
                rect.origin.y - margin,
                rect.size.width + margin * 2.0,
                rect.size.height + margin * 2.0,
            )
            .intersection(column)?;
            let label = chars[start + 1..end - 1].iter().collect();
            let text = chars[start..end].iter().collect();
            reading.restore(&mut start, &mut end);
            Some(Caption {
                kind: "Equation".into(),
                label,
                text,
                start,
                end,
                rect,
            })
        })
        .collect()
}

#[cfg(test)]
mod tests {
    use super::*;
    use lyra_reader_core::{Point, RawCharBox};

    fn page() -> RawTextPage {
        positioned(&[
            (
                72.0,
                710.0,
                "Assuming a linear transformation, we obtain:\n",
            ),
            (170.0, 660.0, "x = alpha a + (1 - alpha) b\n"),
            (170.0, 642.0, "  = alpha x + (1 - alpha) y,\n"),
            (510.0, 642.0, "(A.38)\n"),
            (180.0, 600.0, "y = x + z,\n"),
            (510.0, 600.0, "(A.39)\n"),
            (
                72.0,
                555.0,
                "Since x = y, this explanation stays outside the crop.\n",
            ),
        ])
    }

    fn positioned(lines: &[(f64, f64, &str)]) -> RawTextPage {
        let mut raw = RawTextPage::default();
        for &(x, y, text) in lines {
            raw.text.push_str(text);
            raw.chars
                .extend(text.chars().enumerate().map(|(i, c)| RawCharBox {
                    rect: Rect::new(x + i as f64 * 5.0, y, 5.0, 10.0),
                    origin: Point::new(x + i as f64 * 5.0, y),
                    unicode: c as u32,
                    font_size: 10.0,
                    angle: 0.0,
                    font_name: "Body".into(),
                }));
        }
        raw
    }

    #[test]
    fn a_two_line_equation_excludes_prose_and_the_next_equation() {
        let found = find_numbered_equations(&page(), Rect::new(0.0, 0.0, 595.0, 842.0));
        assert_eq!(found.len(), 2);
        assert_eq!(found[0].label, "A.38");
        assert!(found[0].rect.origin.y > 630.0);
        assert!(found[0].rect.max_y() >= 670.0 && found[0].rect.max_y() < 680.0);
        assert!(found[0].rect.origin.x > 160.0);
        assert!(found[1].rect.origin.y > 590.0 && found[1].rect.max_y() < 620.0);
    }

    #[test]
    fn display_bands_and_math_evidence_are_local_to_each_column() {
        let body = "Several words of prose fill this column here.\n";
        let raw = positioned(&[
            (50., 730., body),
            (50., 716., body),
            (100., 680., "a = b + c\n"),
            (272., 680., "(1)\n"),
            (50., 643., body),
            (50., 631., body),
            (50., 600., "some words\n"),
            (272., 600., "(3)\n"),
            (320., 730., body),
            (320., 716., body),
            (320., 680., body),
            (320., 668., body),
            (380., 648., "x = y + z\n"),
            (380., 633., "= u + v\n"),
            (542., 633., "(2)\n"),
            (320., 610., body),
            (380., 600., "x = y\n"),
        ]);
        let found = find_numbered_equations(&raw, Rect::new(0., 0., 600., 800.));
        assert_eq!(found.len(), 2, "{found:?}");
        assert_eq!(found[0].label, "1");
        assert!(found[0].rect.max_x() < 300.);
        assert_eq!(found[1].label, "2");
        assert!(found[1].rect.min_x() > 370.);
        assert!(found[1].rect.max_y() >= 658.);
    }

    #[test]
    fn an_inline_equation_reference_is_not_a_display_equation() {
        let mut raw = page();
        let mut reference = crate::test_page("We use x = y in Equation (A.38).\n");
        for c in &mut reference.chars {
            c.rect.origin.x += 400.0;
            c.origin.x += 400.0;
        }
        raw.chars.extend(reference.chars);
        assert_eq!(
            find_numbered_equations(&raw, Rect::new(0.0, 0.0, 700.0, 842.0)).len(),
            2
        );
    }
}

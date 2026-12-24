//! Citation title extraction and display-title case for the reference preview card.
//!
//! Ported from the Swift reference (`ReferencePreviewLayout.citationTitle` and `displayTitle`)
//! because the Linux shell needs the same heading and the same full-citation text. Both use a
//! single paragraph independent of the source column width:
//!
//! * the leading `[12]`/`12.` label is stripped;
//! * a sentence boundary is `.`, `!` or `?` followed by whitespace and a non-space character, or
//!   by the end of the entry; initials, `Jr`/`Sr`/`Dr`/`Prof`/`vs`/`e.g`/`i.e` never end a
//!   sentence;
//! * an explicitly quoted title after a comma or a full stop wins over sentence boundaries, even
//!   when the quote is not closed by a sentence boundary; an **unclosed** quote does not match,
//!   and the entry falls through to the sentence rule or keeps the neutral heading;
//! * entries without two clear sentence boundaries, with fewer than three title words, longer
//!   than 400 extended grapheme clusters, or starting `in ` / `proceedings ` return `None`.
//!
//! The display-title case keeps existing acronyms and mixed-case words (`NeRF`, `iPhone`, `3D`),
//! lowercases common English minor words except at the start and after a colon, and leaves the
//! text between words byte-for-byte untouched.
//!
//! # Decimal labels
//!
//! The label prefix uses the Unicode `Nd` (DecimalNumber) general category, matching
//! `NSRegularExpression`'s `\d` for `[7]`, `12.`, `[١٢]` and `[１２]`. The category comes from the
//! generated `unicode-properties` tables, not a hand-maintained digit range.

use std::collections::HashSet;
use unicode_properties::{GeneralCategory, UnicodeGeneralCategory};
use unicode_segmentation::UnicodeSegmentation;

/// Characters `CharacterSet.whitespacesAndNewlines` contains on macOS.
fn is_swift_whitespace_or_newline(character: char) -> bool {
    crate::selection::is_swift_whitespace_or_newline(character as u32)
}

/// ICU `\s` is the regex whitespace class; `char::is_whitespace` is the Unicode White_Space
/// property, which is the same set for every character a bibliography entry uses.
fn is_regex_whitespace(character: char) -> bool {
    character.is_whitespace()
}

fn grapheme_count(text: &str) -> usize {
    text.graphemes(true).count()
}

fn trim_title_edges(text: &str) -> &str {
    text.trim_matches(|character: char| {
        is_swift_whitespace_or_newline(character) || character == ','
    })
}

/// Strip the leading citation label. Returns the original string when there is no label.
fn strip_label(text: &str) -> &str {
    let mut rest = text;
    let mut offset = 0;
    while let Some(character) = rest.chars().next() {
        if !is_regex_whitespace(character) {
            break;
        }
        offset += character.len_utf8();
        rest = &text[offset..];
    }
    if let Some(stripped) = rest.strip_prefix('[') {
        rest = stripped;
    }
    let mut digits_len = 0;
    for character in rest.chars() {
        if character.general_category() != GeneralCategory::DecimalNumber {
            break;
        }
        digits_len += character.len_utf8();
    }
    if digits_len == 0 {
        return text;
    }
    rest = &rest[digits_len..];
    if let Some(stripped) = rest.strip_prefix(']') {
        rest = stripped;
    }
    if let Some(stripped) = rest.strip_prefix('.') {
        rest = stripped;
    }
    let mut whitespace_len = 0;
    for character in rest.chars() {
        if !is_regex_whitespace(character) {
            break;
        }
        whitespace_len += character.len_utf8();
    }
    if whitespace_len == 0 {
        return text;
    }
    &rest[whitespace_len..]
}

/// Byte offsets of sentence-ending punctuation that pass the Swift filter.
fn sentence_boundaries(text: &str) -> Vec<usize> {
    let mut boundaries = Vec::new();
    for (offset, character) in text.char_indices() {
        if !matches!(character, '.' | '!' | '?') {
            continue;
        }
        let after = offset + character.len_utf8();
        let rest = &text[after..];
        let matched = if rest.is_empty() {
            true
        } else {
            let mut saw_whitespace = false;
            let mut found = false;
            for next in rest.chars() {
                if is_regex_whitespace(next) {
                    saw_whitespace = true;
                    continue;
                }
                found = saw_whitespace;
                break;
            }
            found
        };
        if !matched {
            continue;
        }
        let prefix = &text[..offset];
        let token = prefix
            .split(|character: char| is_swift_whitespace_or_newline(character))
            .next_back()
            .unwrap_or("");
        // IEEE given names can have hyphenated initials (S.-E. Wei). Keep this
        // citation-specific rule out of the general sentence segmentation API.
        if is_sentence_continuation_token(token)
            || (token.contains(".-") && token.split(".-").all(is_initials))
        {
            continue;
        }
        boundaries.push(offset);
    }
    boundaries
}

/// Whether the token immediately before a full stop continues a sentence.
///
/// The token excludes that final full stop. This is the existing citation-title
/// filter, shared with native sentence adapters without changing their Unicode
/// segmentation, source text, or UTF-16 offsets. It recognizes the established
/// case-sensitive abbreviations and ASCII initials, not arbitrary short words.
pub fn is_sentence_continuation_token(token: &str) -> bool {
    ["Jr", "Sr", "Dr", "Prof", "vs", "e.g", "i.e"].contains(&token) || is_initials(token)
}

/// `^(?:[A-Z]\.)*[A-Z]$` for the token before a candidate sentence boundary.
fn is_initials(token: &str) -> bool {
    if token.is_empty() {
        return false;
    }
    let bytes = token.as_bytes();
    let mut index = 0;
    while index + 1 < bytes.len() && bytes[index].is_ascii_uppercase() && bytes[index + 1] == b'.' {
        index += 2;
    }
    index + 1 == bytes.len() && bytes[index].is_ascii_uppercase()
}

/// One quoted-title match: byte range and the quote characters involved.
struct QuotedTitle {
    /// Byte offset of the comma or full stop that introduced the quote.
    match_start: usize,
    /// Byte offset of the opening quote character.
    quote_start: usize,
    /// Byte offset just past the closing quote.
    end: usize,
}

/// Leftmost match of `(?:,\s*|\.\s+)(?:“[^”]+”|"[^"]+")`.
///
/// Both prefixes accept both quote styles, because the regex alternation is outside the prefix
/// group. A comma may be followed by zero whitespace; a full stop needs at least one.
fn quoted_title(text: &str) -> Option<QuotedTitle> {
    for (offset, character) in text.char_indices() {
        if !matches!(character, ',' | '.') {
            continue;
        }
        let mut rest = &text[offset + character.len_utf8()..];
        let mut consumed = offset + character.len_utf8();
        let mut saw_whitespace = false;
        for next in rest.chars() {
            if !is_regex_whitespace(next) {
                break;
            }
            saw_whitespace = true;
            consumed += next.len_utf8();
            rest = &text[consumed..];
        }
        if character == '.' && !saw_whitespace {
            continue;
        }
        if let Some(found) =
            quoted_from(rest, consumed, '“', '”').or_else(|| quoted_from(rest, consumed, '"', '"'))
        {
            return Some(QuotedTitle {
                match_start: offset,
                quote_start: found.quote_start,
                end: found.end,
            });
        }
    }
    None
}

fn quoted_from(rest: &str, quote_start: usize, open: char, close: char) -> Option<QuotedTitle> {
    let body = rest.strip_prefix(open)?;
    let close_len = close.len_utf8();
    let mut index = 0;
    while index < body.len() {
        let character = body[index..].chars().next()?;
        if character == close {
            return Some(QuotedTitle {
                match_start: quote_start,
                quote_start,
                end: quote_start + open.len_utf8() + index + close_len,
            });
        }
        index += character.len_utf8();
    }
    None
}

const LINE_BREAKS: [char; 4] = ['\n', '\r', '\u{2028}', '\u{2029}'];

/// Spellings observed on a single line in this document's bibliography. An ordinary
/// hyphen in the PDF has no flag distinguishing a word break from a compound.
#[derive(Clone)]
pub struct CitationSpellings {
    words: HashSet<String>,
}

fn word_boundary(c: char) -> bool {
    !c.is_alphanumeric() && !matches!(c, '-' | '‐')
}

impl CitationSpellings {
    pub fn from_entries<'a>(entries: impl Iterator<Item = &'a str>) -> Self {
        let words = entries
            .flat_map(|entry| entry.split(word_boundary))
            .filter(|word| (2..=128).contains(&word.len()) && !word.ends_with(['-', '‐']))
            .map(|word| word.replace('‐', "-").to_lowercase())
            .collect();
        Self { words }
    }

    /// Only remove a printed hyphen and its wrap when the joined word occurs intact
    /// and the hyphenated form does not. Leave all other text for the normal reflow.
    pub fn repair_wraps(&self, raw: &str) -> String {
        let mut result = String::with_capacity(raw.len());
        let mut start = 0;
        for (offset, hyphen) in raw.match_indices(['-', '‐']) {
            let rest = &raw[offset + hyphen.len()..];
            let after = rest.trim_start();
            if !rest[..rest.len() - after.len()].contains(LINE_BREAKS)
                || !after.starts_with(char::is_lowercase)
            {
                continue;
            }
            let left = raw[..offset].rsplit(word_boundary).next().unwrap_or("");
            let right = after.split(word_boundary).next().unwrap_or("");
            if left.is_empty()
                || left.len() + right.len() > 128
                || !left.chars().chain(right.chars()).all(char::is_alphabetic)
            {
                continue;
            }
            if self
                .words
                .contains(&format!("{left}{right}").to_lowercase())
                && !self
                    .words
                    .contains(&format!("{left}-{right}").to_lowercase())
            {
                result.push_str(&raw[start..offset]);
                start = raw.len() - after.len();
            }
        }
        result.push_str(&raw[start..]);
        result
    }
}

/// Reflow just the preview, keeping the original indexed text and character offsets intact.
pub fn citation_paragraph(raw: &str) -> String {
    let text = crate::normalize_copied_text(raw);
    let mut paragraph = String::with_capacity(text.len());
    let mut space = false;
    let mut line_break = false;
    for c in text.chars() {
        if c.is_whitespace() {
            space = true;
            line_break |= LINE_BREAKS.contains(&c);
            continue;
        }
        // Keep a printed compound or page range together across a column wrap.
        if space && !paragraph.is_empty() && !(line_break && paragraph.ends_with(['-', '‐', '–']))
        {
            paragraph.push(' ');
        }
        paragraph.push(c);
        space = false;
        line_break = false;
    }
    paragraph
}

/// Extract the paper title from a complete bibliography entry, or `None` when the entry has no
/// clear title. The returned string is the title as printed, with whitespace collapsed but case
/// preserved.
pub fn citation_title(raw: &str) -> Option<String> {
    let paragraph = citation_paragraph(raw);
    let text = strip_label(&paragraph);
    if text.is_empty() {
        return None;
    }
    let boundaries = sentence_boundaries(text);
    if let Some(quoted) = quoted_title(text) {
        let first_boundary = boundaries.first().copied().unwrap_or(text.len());
        if quoted.match_start <= first_boundary {
            let inner = &text[quoted.quote_start..quoted.end];
            let quoted_part =
                inner.trim_start_matches(|character: char| character != '“' && character != '"');
            let quoted_part = quoted_part
                .strip_prefix('“')
                .or_else(|| quoted_part.strip_prefix('"'))
                .unwrap_or(quoted_part);
            let quoted_part = quoted_part
                .strip_suffix('”')
                .or_else(|| quoted_part.strip_suffix('"'))
                .unwrap_or(quoted_part);
            let title = trim_title_edges(quoted_part);
            if !title.is_empty() && grapheme_count(title) <= 400 {
                return Some(title.to_string());
            }
            return None;
        }
    }
    if boundaries.len() < 2 {
        return None;
    }
    let start = boundaries[0] + 1;
    let end = boundaries[1] + 1;
    let title =
        text[start..end].trim_matches(|character: char| is_swift_whitespace_or_newline(character));
    let words = title
        .split(|character: char| character.is_whitespace())
        .filter(|word| !word.is_empty())
        .count();
    let lowered = title.to_lowercase();
    if words >= 3
        && grapheme_count(title) <= 400
        && !lowered.starts_with("in ")
        && !lowered.starts_with("proceedings ")
    {
        Some(title.to_string())
    } else {
        None
    }
}

/// The minor words the card keeps lowercase except at the start or after a colon.
const MINOR_WORDS: &[&str] = &[
    "a", "an", "the", "and", "but", "or", "nor", "as", "at", "by", "for", "from", "in", "into",
    "of", "on", "onto", "per", "to", "via", "with", "without", "over", "under", "between", "among",
    "about", "against", "before", "after", "during", "through", "within", "upon",
];

/// Port of `ReferencePreviewLayout.displayTitle`.
pub fn display_title(title: &str) -> String {
    let mut heading = String::with_capacity(title.len());
    let mut previous_end = 0;
    for (start, word) in title.split_word_bound_indices() {
        if !word.chars().any(|character| character.is_alphanumeric()) {
            continue;
        }
        let separator = &title[previous_end..start];
        heading.push_str(separator);
        let begins_title = previous_end == 0 || separator.contains(':');
        let has_inner_uppercase = word
            .chars()
            .skip(1)
            .any(|character| character.is_uppercase());
        if has_inner_uppercase {
            heading.push_str(word);
        } else if !begins_title && MINOR_WORDS.contains(&word.to_lowercase().as_str()) {
            heading.push_str(&word.to_lowercase());
        } else {
            let mut characters = word.chars();
            if let Some(first) = characters.next() {
                heading.extend(first.to_uppercase());
                heading.push_str(characters.as_str());
            }
        }
        previous_end = start + word.len();
    }
    heading.push_str(&title[previous_end..]);
    heading
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn printed_hyphens_need_unambiguous_whole_word_evidence() {
        let spellings = CitationSpellings::from_entries(
            [
                "A. Martin. Mapping the open-set problem. International Journal.",
                "Re-use and reuse. Supercomputing with 3D models.",
            ]
            .into_iter(),
        );
        let raw = "B. Mar-\r\ntin. Dense map-\n  ping for open-\nset tasks. Inter‐\u{2028}national Journal.";
        let repaired = spellings.repair_wraps(raw);
        assert_eq!(
            citation_paragraph(&repaired),
            "B. Martin. Dense mapping for open-set tasks. International Journal."
        );
        assert_eq!(
            citation_title(&repaired).as_deref(),
            Some("Dense mapping for open-set tasks.")
        );
        // Conflicting usage, substring matches, unknown words, inline forms and numbers.
        for unchanged in [
            "re-\nuse",
            "com-\nputing",
            "zero-\nshot",
            "map-ping",
            "map- ping",
            "3-\nD",
            "125–\n130",
            "map-\nPing",
        ] {
            assert_eq!(spellings.repair_wraps(unchanged), unchanged);
        }
    }

    #[test]
    fn preview_reflows_the_whole_entry_before_extracting_either_title_style() {
        let raw = "[8] A. Author and\r\nB. Writer. Multi-\nview 3D\r\n   modeling with\u{2028}de\u{2}\n pth. In Example, 12–\n15.";
        let title = "Multi-view 3D modeling with depth.";
        assert_eq!(
            citation_paragraph(raw),
            format!("[8] A. Author and B. Writer. {title} In Example, 12–15.")
        );
        assert_eq!(citation_title(raw).as_deref(), Some(title));
        assert_eq!(
            citation_title("A. Author, “Multi-view 3D\nmodeling with de\u{ad}\npth.,” Journal.")
                .as_deref(),
            Some(title)
        );
        assert_eq!(
            citation_title("A. Author. In\nExample Conference. 2024."),
            None
        );
    }

    #[test]
    fn an_unclosed_curly_quote_does_not_hide_a_later_straight_quote() {
        // The prior audit's counterexample: the first curly quote never closes, but the later
        // comma + straight-quoted phrase is still a valid title match and must be returned.
        assert_eq!(
            citation_title("A. Author, “Unclosed, \"Later proper title,\" Journal.").as_deref(),
            Some("Later proper title")
        );
        assert_eq!(
            citation_title("A. Author, “Unclosed. \"Straight title,\" Journal, 2024.").as_deref(),
            Some("Straight title")
        );
        // With no later quoted phrase the entry falls back to sentence boundaries and yields no
        // title, exactly like the Swift oracle.
        assert_eq!(
            citation_title("A. Author, “Unclosed title, Journal, 2024."),
            None
        );
    }

    #[test]
    fn unicode_decimal_labels_are_stripped_like_swift() {
        assert_eq!(
            citation_title("[١٢] A. Author, “Unicode label title,” Journal, 2024.").as_deref(),
            Some("Unicode label title")
        );
        assert_eq!(
            citation_title("[１２] A. Author, \"Fullwidth label title,\" Journal, 2024.")
                .as_deref(),
            Some("Fullwidth label title")
        );
    }

    #[test]
    fn an_unclosed_quote_is_not_a_title() {
        assert_eq!(
            citation_title("[1] A. Author, “Unclosed title, Journal, 2024."),
            None
        );
    }

    #[test]
    fn an_empty_quote_is_not_a_title() {
        assert_eq!(citation_title("[1] A. Author, “ , ” Journal, 2024."), None);
        assert_eq!(citation_title("[1] A. Author, \"\" Journal, 2024."), None);
    }

    #[test]
    fn ieee_hyphenated_initials_do_not_hide_the_quoted_title() {
        let entry = "[2] Z. Cao, G. Hidalgo, T. Simon, S.-E. Wei, and Y. Sheikh, “OpenPose: Realtime Multi-Person 2D Pose Estimation Using Part Affinity Fields,” IEEE Transactions on Pattern Analysis & Machine Intelligence, vol. 43, no. 01, pp. 172–186, 2021.";
        let expected =
            "OpenPose: Realtime Multi-Person 2D Pose Estimation Using Part Affinity Fields";
        assert_eq!(citation_title(entry).as_deref(), Some(expected));
        let straight = entry.replace(['“', '”'], "\"");
        assert_eq!(citation_title(&straight).as_deref(), Some(expected));
    }

    #[test]
    fn initials_do_not_split_a_sentence() {
        let title = citation_title(
            "[3] J. Smith, Jr. and K. L. Jones. “Flow matching for generative modeling.” ICLR, 2023.",
        );
        assert_eq!(
            title.as_deref(),
            Some("Flow matching for generative modeling.")
        );
    }

    #[test]
    fn an_in_prefix_is_not_a_title() {
        assert_eq!(
            citation_title("[1] A. Author. In Proceedings of a Conference. 2024."),
            None
        );
    }

    #[test]
    fn display_title_keeps_acronyms_and_minor_words() {
        assert_eq!(
            display_title("Learning with NeRF and iPhone: a study of 3D motion"),
            "Learning with NeRF and iPhone: A Study of 3D Motion"
        );
        assert_eq!(
            display_title("Motion-driven learning from 3D shapes"),
            "Motion-Driven Learning from 3D Shapes"
        );
        assert_eq!(
            display_title("AMASS: Archive of motion capture as surface shapes"),
            "AMASS: Archive of Motion Capture as Surface Shapes"
        );
    }
}

use super::*;
use std::collections::BTreeMap;

fn references(text: &str) -> Vec<ReferenceEntry> {
    find_references([(0, &test_page(text))], 100)
}

#[test]
fn numeric_noise_does_not_mask_a_mid_page_author_year_list() {
    let body = test_page("[1] First instruction.\n[2] Second instruction.\n");
    let list = test_page(
        "[3] A body citation.\nReferences\nHe, T.; Guo, J.;\nTan, X.; Wang, C. 2024. GAIA.\nMa, Y.; Wang, S. 2023a. TalkCLIP.\nMa, Y.; Wang, S. 2023b. Styletalk.\n",
    );
    let entries = find_references([(0, &body), (1, &body), (2, &list)], 100);
    assert_eq!(
        entries.iter().map(|e| e.label.as_str()).collect::<Vec<_>>(),
        ["He 2024", "Ma 2023a", "Ma 2023b"]
    );
    assert!(entries.iter().all(|e| e.page == 2));
    assert!(entries[0].text.contains("Tan, X."));
    assert!(entries[0].text.ends_with("GAIA."));
}

#[test]
fn styles_and_missing_pages_do_not_join_into_one_candidate_run() {
    let numeric = test_page("References\n[1] One 2020.\n[2] Two 2021.\n");
    let authors = test_page("References\nHe, T. 2024. A.\nMa, Y. 2023. B.\nWu, X. 2022. C.\n");
    let entries = find_references([(0, &numeric), (1, &authors)], 100);
    assert_eq!(entries.len(), 3);
    assert!(entries.iter().all(|e| e.page == 1));
    let continuation = test_page("[3] Three 2022.\n[4] Four 2023.\n");
    let entries = find_references([(0, &numeric), (2, &continuation)], 100);
    assert_eq!(entries.len(), 2);
    assert!(entries.iter().all(|e| e.page == 0));
}

#[test]
fn numbered_prose_and_bracketed_years_are_not_a_bibliography() {
    assert!(references("[1978] We describe muscles here.\n").is_empty());
    assert!(
        references("1. First instruction.\n2. Second instruction.\n3. Third instruction.\n")
            .is_empty()
    );
}

#[test]
fn repeated_bibliography_headers_preserve_the_whole_numbered_list() {
    let first = test_page("Bibliography\n[1] One 2020.\n[2] Two 2021.\n");
    let next = test_page("Bibliography\n[3] Three 2022.\n[4] Four 2023.\n");
    let entries = find_references([(0, &first), (1, &next)], 100);
    assert_eq!(entries.len(), 4);
    let noise = test_page("[8] A body mention.\nReferences\n[1] One 2020.\n[2] Two 2021.\n");
    assert_eq!(find_references([(0, &noise)], 100).len(), 2);
}

#[test]
fn numeric_boundaries_handle_indentation_heading_and_wrapped_years() {
    let entries = references(
        "References [12] First author.\n2024. More title.\n  [13] Second author. 2020.\n  [14] Third author. 2021.\n",
    );
    assert_eq!(
        entries.iter().map(|e| e.label.as_str()).collect::<Vec<_>>(),
        ["12", "13", "14"]
    );
    assert!(entries[0].text.contains("More title."));
    assert!(!entries[0].text.contains("Second author"));
}

#[test]
fn a_doi_at_the_top_of_a_continuation_page_cannot_hide_its_entries() {
    let entries = references(
        "Bibliography\n10.18653/v1/2024.naacl-long.274.\n[103] Author. 2025. Title.\n[104] Author. 2026. Title.\n",
    );
    assert_eq!(
        entries.iter().map(|e| e.label.as_str()).collect::<Vec<_>>(),
        ["103", "104"]
    );
}

#[test]
fn full_names_work_without_promoting_title_lines_to_authors() {
    let entries = references(
        "References\nYunfei Bai, Danny M Kaufman,\nKaren Liu. 2016. Artist-directed dynamics.\nAccessible Animation and Customizable Graphics.\nRonen Barzel and Alan Barr. 1988. A modeling system.\nErin Catto. 2007. Box2d.\n",
    );
    assert_eq!(
        entries.iter().map(|e| e.label.as_str()).collect::<Vec<_>>(),
        ["Bai 2016", "Barzel 1988", "Catto 2007"]
    );
    assert!(entries[0].text.contains("Accessible Animation"));
    assert_eq!(
        entry_label("Yunfei Bai, Danny Kaufman. 2016. Title."),
        "Bai 2016"
    );
}

#[test]
fn names_before_titles_resolve_single_and_two_author_citations() {
    let entries = references(
        "References\n\
         Avery E Hart. Prediction with a synthetic model. Example Journal, 1951.\n\
         Blair A. Reed. An autonomous synthetic system.\nExample Conference, 1988.\n\
         Casey Quinn. Do synthetic models need observations.\nExample Workshop, 2023.\n\
         Devon Lane and Ellis Stone. The limits of prediction. Example Archive, 2024.\n\
         Finley Vale and Gray West. An imitation baseline.\nExample Conference, 2010.\n",
    );
    assert_eq!(
        entries
            .iter()
            .map(|entry| entry.label.as_str())
            .collect::<Vec<_>>(),
        [
            "Hart 1951",
            "Reed 1988",
            "Quinn 2023",
            "Lane 2024",
            "Vale 2010"
        ]
    );
    for (written, labels, titles) in [
        ("(Hart, 1951)", vec!["Hart 1951"], vec!["Prediction with"]),
        ("(Reed, 1988)", vec!["Reed 1988"], vec!["An autonomous"]),
        (
            "(Quinn, 2023; Lane and Stone, 2024)",
            vec!["Quinn 2023", "Lane 2024"],
            vec!["Do synthetic models", "The limits of prediction"],
        ),
        (
            "Vale and West (2010)",
            vec!["Vale 2010"],
            vec!["An imitation baseline"],
        ),
    ] {
        let body = test_page(written);
        let citations = find_citations(&body);
        assert_eq!(citations.len(), 1, "{written}");
        assert_eq!(citations[0].labels, labels, "{written}");
        let resolved = resolve_references(&citations[0].labels, &entries);
        assert_eq!(resolved.len(), titles.len(), "{written}");
        for (entry, title) in resolved.iter().zip(titles) {
            assert!(entry.text.contains(title), "{written}: {entry:?}");
            assert_eq!(entry_label(&entry.text), entry.label);
        }
    }
}

#[test]
fn title_sentences_before_venues_do_not_become_author_lists() {
    for continuation in [
        "Real-time Synthetic Deformation. In Proceedings of an Example Conference, 2012.",
        "Among Multiple Images. IEEE Computer Graphics 18, 1 (1998), 58-71.",
        "Synthetic Elastic Materials. ACM Transactions on Graphics 30, 4 (2011), 72.",
        "Cartoon Animation Filter. ACM Transactions on Graphics 25, 3 (2006), 1169.",
        "Video Generation. arXiv:2406.02511.",
        "Photorealistic Avatar Agents. arXiv:2311.17465.",
    ] {
        assert!(
            !looks_like_author_year_start(continuation),
            "{continuation}"
        );
        let entries = references(&format!(
            "References\nHart, A. 2020. Synthetic model.\n{continuation}\n\
             Reed, B. 2021. Another model.\nQuinn, C. 2022. Final model.\n"
        ));
        assert_eq!(entries.len(), 3, "{continuation}: {entries:?}");
        assert!(entries[0].text.contains(continuation), "{continuation}");
    }
}

#[test]
fn capitalized_titles_do_not_swallow_the_following_entry() {
    let entries = references(
        "References\nFeng, G. 2024. Emotion control.\nFine-grained Emotion-Controlled Talking Face Generation.\nGan, Y. 2023. Emotional adaptation.\nHe, T.; Guo, J.;\nTan, X. 2024. Zero-shot\nTalking Avatar Generation. ICLR.\nHeusel, M. 2017. Training.\n",
    );
    assert_eq!(entries.len(), 4);
    assert_eq!(entries[1].label, "Gan 2023");
    assert!(
        entries[2]
            .text
            .ends_with("Talking Avatar Generation. ICLR.")
    );
    assert!(entries[3].text.starts_with("Heusel,"));
}

#[test]
fn publication_year_is_not_an_arxiv_identifier_or_a_long_number() {
    assert_eq!(first_year("arXiv:2006.10204, 2020."), Some("2020".into()));
    assert_eq!(first_year("120231 / 2023b."), Some("2023b".into()));
    assert_eq!(first_year("2023a"), Some("2023a".into()));
}

#[test]
fn year_suffixes_resolve_to_distinct_works_and_ambiguity_abstains() {
    let entries = references(
        "References\nMa, Y. 2023a. TalkCLIP.\nMa, Y. 2023b. Styletalk.\nMa, Y. 2023c. Dreamtalk.\n",
    );
    for (suffix, title) in [('a', "TalkCLIP"), ('b', "Styletalk"), ('c', "Dreamtalk")] {
        let citations = find_citations(&test_page(&format!("(Ma et al. 2023{suffix})")));
        assert!(
            resolve_reference(&citations[0].labels, &entries)
                .unwrap()
                .text
                .contains(title)
        );
    }
    assert!(resolve_reference(&["Ma 2023".into()], &entries).is_none());
    let duplicated = references("References\nTan, S. 2024. EDTalk.\nTan, S. 2024. Style2Talker.\n");
    assert!(resolve_reference(&["Tan 2024".into()], &duplicated).is_none());
}

/// Labels of a resolved slice, in the order they came back.
fn resolved_labels<'a>(resolved: &[&'a ReferenceEntry]) -> Vec<&'a str> {
    resolved.iter().map(|entry| entry.label.as_str()).collect()
}

#[test]
fn a_grouped_numeric_citation_resolves_every_label_in_order() {
    let entries = references("References\n[1] One 2020.\n[2] Two 2021.\n[3] Three 2022.\n");
    // The detector hands over the whole group, and the citation reads `[3,1]`, so the
    // preview must follow the reader's order, not the list's.
    let citations = find_citations(&test_page("See [3,1] for details."));
    assert_eq!(citations[0].labels, ["3", "1"]);

    let resolved = resolve_references(&citations[0].labels, &entries);
    assert_eq!(resolved_labels(&resolved), ["3", "1"]);
    assert!(resolved[0].text.contains("Three"));
    assert!(resolved[1].text.contains("One"));
}

#[test]
fn every_label_of_an_unnumbered_list_resolves_by_position() {
    // ACM-style lists carry no numbers while the body cites them, so `[1,2]` must take the
    // first two entries -- each label separately, not just the first one.
    let entries = references(
        "References\nBai, X. 2016. Artist-directed dynamics.\nBarzel, R. 1988. A modeling system.\n",
    );
    assert_eq!(entries.len(), 2, "{entries:?}");

    let resolved = resolve_references(&["1".into(), "2".into()], &entries);
    assert_eq!(resolved_labels(&resolved), ["Bai 2016", "Barzel 1988"]);
}

#[test]
fn a_grouped_author_year_citation_resolves_every_label() {
    let entries =
        references("References\nHe, T.; Guo, J. 2024. GAIA.\nMa, Y.; Wang, S. 2023a. TalkCLIP.\n");
    // The detector keys each `;`-separated part of the group separately, and the resolver
    // follows the order the group was written in.
    let citations = find_citations(&test_page("(He et al. 2024; Ma et al. 2023a)"));
    assert_eq!(citations[0].labels, ["He 2024", "Ma 2023a"]);

    let resolved = resolve_references(&citations[0].labels, &entries);
    assert_eq!(resolved_labels(&resolved), ["He 2024", "Ma 2023a"]);
    assert!(resolved[0].text.contains("GAIA"));
    assert!(resolved[1].text.contains("TalkCLIP"));
}

#[test]
fn a_parenthesised_date_is_still_not_a_citation() {
    // Splitting a group on `;` must not turn a year-only span into a work.
    assert!(find_citations(&test_page("Publication date (July 2017).")).is_empty());
    assert!(find_citations(&test_page("Accepted (2020; 2021).")).is_empty());
}

#[test]
fn an_unknown_label_is_skipped_and_does_not_hide_its_neighbours() {
    // A grouped citation often names a work the parser could not recover; the rest of the
    // group must still resolve, and an entirely unknown group is empty rather than fatal.
    let entries = references("References\n[1] One 2020.\n[2] Two 2021.\n");

    let resolved = resolve_references(&["1".into(), "99".into(), "2".into()], &entries);
    assert_eq!(resolved_labels(&resolved), ["1", "2"]);
    assert!(resolve_references(&["99".into()], &entries).is_empty());
    assert!(resolve_references(&[], &entries).is_empty());
}

#[test]
fn duplicate_labels_collapse_to_one_entry() {
    let entries = references("References\n[1] One 2020.\n[2] Two 2021.\n");
    // `[1,1]` and `[1, 1]` mean one work; the panel must not list it twice.
    let resolved = resolve_references(&["1".into(), "1".into()], &entries);
    assert_eq!(resolved.len(), 1);
    assert_eq!(resolved_labels(&resolved), ["1"]);

    let authors = references("References\nHe, T. 2024. GAIA.\nMa, Y. 2023a. TalkCLIP.\n");
    let resolved = resolve_references(&["He 2024".into(), "He 2024".into()], &authors);
    assert_eq!(resolved_labels(&resolved), ["He 2024"]);
}

#[test]
fn surname_mentions_in_a_title_do_not_resolve() {
    let entries =
        references("References\nBrown, A. 2020. He won in 2024.\nChen, B. 2024. Another title.\n");
    assert!(resolve_reference(&["He 2024".into()], &entries).is_none());
}

#[test]
fn compound_surnames_only_match_the_first_author_uniquely() {
    let entries = references(
        "References\nManolo Canales Cuba, James Smith. 2025. Flowmotion.\nJane Brown, Manolo Canales Cuba. 2025. Different work.\n",
    );
    let citation = find_citations(&test_page("(Canales Cuba et al., 2025)"));
    assert_eq!(citation[0].labels, ["Canales Cuba 2025"]);
    assert!(
        resolve_reference(&citation[0].labels, &entries)
            .unwrap()
            .text
            .contains("Flowmotion")
    );
}

#[test]
fn narrative_year_citations_include_the_author_in_the_hit_box() {
    for (text, label) in [
        ("See Lasseter [1987].", "Lasseter 1987"),
        ("Wang et al. [2006]", "Wang 2006"),
        ("Noble and Tang [2006]", "Noble 2006"),
    ] {
        let raw = test_page(text);
        let citations = find_citations(&raw);
        assert_eq!(citations[0].labels, [label]);
        assert_eq!(
            raw.chars[citations[0].start..citations[0].end]
                .iter()
                .map(|c| char::from_u32(c.unicode).unwrap())
                .collect::<String>(),
            citations[0].text
        );
    }
    assert!(find_citations(&test_page("Publication date (July 2017).")).is_empty());
}

#[test]
fn unicode_ranges_and_invalid_codepoints_preserve_character_indices() {
    let mut raw = test_page("é? see [7–9] and (Ope\u{2}nAI 2023)");
    raw.chars[1].unicode = 0x110000;
    let citations = find_citations(&raw);
    assert_eq!(citations[0].labels, ["7", "8", "9"]);
    assert_eq!(raw.chars[citations[0].start].unicode, '[' as u32);
    assert_eq!(citations[1].labels, ["OpenAI 2023"]);
}

fn geometric_page(lines: &[(f64, f64, &str)]) -> RawTextPage {
    let mut raw = test_page("");
    for (x, y, line) in lines {
        let mut run = test_page(&format!("{line}\n"));
        for c in &mut run.chars {
            c.rect.origin.x += x;
            c.rect.origin.y = *y;
        }
        raw.chars.extend(run.chars);
    }
    raw
}

#[test]
fn y_only_link_bands_cannot_mix_columns() {
    let raw = geometric_page(&[
        (10., 700., "[1] Left 2020."),
        (10., 650., "[2] Left 2021."),
        (310., 700., "[3] Right 2022."),
        (310., 650., "[4] Right 2023."),
    ]);
    let pages = vec![(0, raw)];
    let parsed = find_references([(0, &pages[0].1)], 100);
    assert_eq!(parsed.len(), 4);
    assert_eq!(
        find_references_with_landings(&pages, &BTreeMap::from([(0, vec![710., 660.])]), 100),
        parsed
    );
}

#[test]
fn sparse_links_cannot_drop_entries_or_add_an_appendix() {
    let raw = geometric_page(&[
        (10., 700., "[1] One 2020."),
        (10., 670., "[2] Two 2021."),
        (10., 640., "[3] Three 2022."),
    ]);
    let appendix = geometric_page(&[(10., 700., "[1] Step one."), (10., 640., "[2] Step two.")]);
    let pages = vec![(0, raw), (1, appendix)];
    let parsed = find_references(pages.iter().map(|(p, t)| (*p, t)), 100);
    assert_eq!(parsed.len(), 3);
    let landings = BTreeMap::from([(0, vec![710., 650.]), (1, vec![710., 650.])]);
    assert_eq!(
        find_references_with_landings(&pages, &landings, 100),
        parsed
    );
    assert!(find_references_with_landings(&pages, &landings, 0).is_empty());
}

/// A page built line by line: `(top, font size, text)`, each line starting at x = 60.
///
/// Unlike [`test_page`], which puts every character on one baseline, these lines carry the
/// geometry a section boundary is read from: a top, a size, and a line break between them.
fn page_of(lines: &[(f64, f64, &str)]) -> RawTextPage {
    use lyra_reader_core::{PageIndex, RawCharBox, RawTextPage, Rect};
    let mut chars = Vec::new();
    let mut text = String::new();
    for (top, size, line) in lines {
        let mut x = 60.0;
        for character in line.chars().chain(std::iter::once('\n')) {
            chars.push(RawCharBox {
                rect: Rect::new(x, top - size, size * 0.5, *size),
                origin: lyra_reader_core::Point::new(x, top - size),
                unicode: character as u32,
                font_size: *size,
                angle: 0.0,
                font_name: "Body".to_string(),
            });
            x += size * 0.5;
            text.push(character);
        }
    }
    RawTextPage {
        page: PageIndex(0),
        chars,
        text,
        is_generated: false,
        has_unicode_map_error: false,
    }
}

#[test]
fn the_last_entry_stops_where_a_larger_section_begins() {
    // The shape T4.29 measured on four real papers: the list ends, and an appendix set in a
    // larger type follows it on the same page, after a paragraph break.
    let page = page_of(&[
        (760.0, 10.0, "References"),
        (748.0, 10.0, "[1] Alpha, A. 2019. First reference."),
        (736.0, 10.0, "[2] Beta, B. 2020. Second reference that"),
        (724.0, 10.0, "wraps onto a second line."),
        (700.0, 12.0, "Appendix A: More results"),
        (
            688.0,
            12.0,
            "The appendix body is set larger than the list.",
        ),
        (676.0, 12.0, "It is not part of the reference above it."),
    ]);
    let entries = find_references([(0, &page)], 100);
    assert_eq!(
        entries.iter().map(|e| e.label.as_str()).collect::<Vec<_>>(),
        ["1", "2"]
    );
    let last = entries.last().unwrap();
    assert!(last.text.contains("wraps onto a second line."), "{last:?}");
    assert!(!last.text.contains("Appendix A"), "{last:?}");
    assert!(!last.text.contains("appendix body"), "{last:?}");
    // The range and the box follow the text: the entry ends at the appendix heading's first
    // character, not at the end of the page.
    let heading = page
        .text
        .find("Appendix A")
        .expect("the appendix heading is in the page");
    assert_eq!(last.end, heading);
}

#[test]
fn a_paragraph_gap_inside_an_entry_does_not_end_it() {
    // The rejected fix — cut at the largest paragraph gap — truncated real references. This one
    // resumes at the same size after twice the line spacing, and in an italic face below it.
    let page = page_of(&[
        (760.0, 10.0, "References"),
        (748.0, 10.0, "[1] Alpha, A. 2019. First reference."),
        (
            736.0,
            10.0,
            "[2] Beta, B. 2020. A reference whose title runs",
        ),
        (712.0, 10.0, "on after a gap of two line spacings."),
        (700.0, 9.0, "In Proceedings of the Conference, pages 1-9."),
        (688.0, 10.0, "[3] Gamma, C. 2021. Third reference."),
    ]);
    let entries = find_references([(0, &page)], 100);
    let entry = entries
        .iter()
        .find(|entry| entry.label == "2")
        .expect("entry 2");
    assert!(entry.text.contains("on after a gap"), "{entry:?}");
    assert!(entry.text.contains("In Proceedings"), "{entry:?}");
    assert!(!entry.text.contains("Gamma"), "{entry:?}");
}

#[test]
fn one_tall_glyph_on_a_wrapped_reference_line_does_not_end_it() {
    // A reference line can carry a single glyph larger than its body — a delimiter, a math
    // symbol. It is a full-width line, not a heading, so it does not end the entry.
    let page = page_of(&[
        (760.0, 10.0, "References"),
        (748.0, 10.0, "[1] Alpha, A. 2019. First reference."),
        (736.0, 10.0, "[2] Beta, B. 2020. A reference with a large"),
        (
            712.0,
            12.0,
            "delimiter spanning a wrapped line of its own here.",
        ),
        (700.0, 10.0, "In Proceedings of the Conference, pages 1-9."),
        (688.0, 10.0, "[3] Gamma, C. 2021. Third reference."),
    ]);
    let entries = find_references([(0, &page)], 100);
    let entry = entries
        .iter()
        .find(|entry| entry.label == "2")
        .expect("entry 2");
    assert!(entry.text.contains("delimiter spanning"), "{entry:?}");
    assert!(entry.text.contains("In Proceedings"), "{entry:?}");
}

// ---------------------------------------------------------------------------
// T4.20 — one numbering printed in two runs
// ---------------------------------------------------------------------------

/// The labels of a resolved entry list, in order.
fn labels(entries: &[ReferenceEntry]) -> Vec<&str> {
    entries.iter().map(|entry| entry.label.as_str()).collect()
}

/// Three pages: a body that cites what `body` says, a first list, and a later second list.
///
/// The second list continues the first's numbering, which is the shape `1710.05463` prints: the
/// main text's references 1–33 on pages 7–10, the methods' 34–68 on pages 24–27. Page 2 is left
/// empty so the two lists cannot join into one run by page continuity, and the second list is the
/// longer one, so it is the run the score picks and the first list is the one that has to be
/// justified — the same way round as the paper.
fn two_run_pages(body: &str) -> [RawTextPage; 3] {
    [
        test_page(body),
        test_page("[1] One 2020.\n[2] Two 2021.\n[3] Three 2022.\n"),
        test_page(
            "[4] Four 2023.\n[5] Five 2024.\n[6] Six 2025.\n[7] Seven 2026.\n[8] Eight 2027.\n",
        ),
    ]
}

#[test]
fn a_second_run_of_the_same_numbering_joins_when_the_body_cites_it() {
    // The body cites the *first* list — the main text's references in `1710.05463` — while the
    // later, longer list is the run the score picks. Before T4.20 the first list was discarded
    // and every one of its labels was then refused by the label guard, because the selected run
    // did not carry it. Both runs' labels must come back.
    let pages = two_run_pages("See [1] and [2] for the background.\n");
    let entries = find_references([(0, &pages[0]), (1, &pages[1]), (3, &pages[2])], 100);
    assert_eq!(labels(&entries), ["1", "2", "3", "4", "5", "6", "7", "8"]);
    assert_eq!(entries.first().unwrap().page, 1, "{entries:?}");
}

#[test]
fn a_numbered_list_the_body_never_cites_is_not_a_bibliography() {
    // The same pages, with the body citing the later list only. Two conditions must hold for a
    // run to join — the numbering continues, and the body cites it — and the first list here
    // meets the first and fails the second. This is what refuses an appendix, a figure list or a
    // table of contents numbered where the bibliography stopped.
    let pages = two_run_pages("See [4] and [5] for the background.\n");
    let entries = find_references([(0, &pages[0]), (1, &pages[1]), (3, &pages[2])], 100);
    assert_eq!(
        labels(&entries),
        ["4", "5", "6", "7", "8"],
        "an uncited second list joined the bibliography: {entries:?}"
    );
}

#[test]
fn a_numbered_list_that_restarts_its_own_numbering_is_not_a_bibliography() {
    // The other half of the rule: this list *is* cited by the body — twice — but its numbering
    // restarts at 1 instead of continuing, so it cannot be adjacent to the bibliography's range
    // and is a different list (an appendix's steps, a questionnaire), not the bibliography's
    // tail. The corpus's live case is `2303.08774`, whose report carries seventeen short numbered
    // lists of its own; the two lists in that paper that *are* bibliographies are the pair T4.41's
    // tests below cover.
    let body = test_page("See [1] and [2] for the background.\n");
    let list = test_page("[1] One 2020.\n[2] Two 2021.\n[3] Three 2022.\n");
    let appendix = test_page("[1] First step.\n[2] Second step.\n");
    let entries = find_references([(0, &body), (1, &list), (3, &appendix)], 100);
    assert_eq!(labels(&entries), ["1", "2", "3"]);
}

#[test]
fn the_first_runs_last_entry_stops_where_a_smaller_section_begins() {
    // `1710.05463` sets its references larger than the Acknowledgements that follow the list, so
    // the size test T4.29 uses for the selection's last entry has to recognise a *smaller* block
    // too — otherwise the joined list's first run carries the section, which is exactly what the
    // evaluation's entry-length ceiling caught (473 characters for a 245-character reference).
    let body = test_page("See [1] and [2].\n");
    let first = page_of(&[
        (760.0, 13.0, "1. Alpha, A. 2019. First reference."),
        (740.0, 13.0, "2. Beta, B. 2020. Second reference whose"),
        (720.0, 13.0, "title wraps onto a third line here."),
        (660.0, 10.0, "Acknowledgements We thank the referee."),
        (644.0, 10.0, "This section is not part of the reference"),
        (628.0, 10.0, "above it, and is set smaller than it."),
    ]);
    let second = test_page("3. Gamma, C. 2021. Third reference.\n4. Delta, D. 2022. Fourth one.\n");
    let entries = find_references([(0, &body), (1, &first), (3, &second)], 100);
    let entry = entries
        .iter()
        .find(|entry| entry.label == "2")
        .expect("entry 2");
    assert!(entry.text.contains("wraps onto a third line"), "{entry:?}");
    assert!(!entry.text.contains("Acknowledgements"), "{entry:?}");
    assert!(
        !entry.text.contains("not part of the reference"),
        "{entry:?}"
    );
}

// ---------------------------------------------------------------------------
// T4.41 — two bibliographies under independent numberings
// ---------------------------------------------------------------------------

/// The document's own list, an appendix, and the appendix's own list — both numbered from 1.
///
/// This is the shape `2303.08774` prints: the report's references on pages 18–23 (85 entries,
/// `[1]` Tom Brown, `[13]` Kojima), then the system card appendix, whose own references start
/// again at `[1]` on page 71 (105 entries, `[1]` Tamkin, `[13]` Christiano). The later list is
/// longer *and* headed, so it is the run the layout score picks; the earlier one is shorter and
/// unheaded. Entries are worded apart on purpose, so a test that pins the wrong list fails on the
/// text and not only on the page number.
fn two_bibliography_pages(body: &str) -> [RawTextPage; 4] {
    [
        test_page(body),
        test_page(
            "[1] One 2019. Report work one.\n[2] Two 2020. Report work two.\n\
             [3] Three 2021. Report work three.\n[4] Four 2022. Report work four.\n\
             [5] Five 2023. Report work five.\n[6] Six 2024. Report work six.\n",
        ),
        test_page("Appendix A\nThe system card follows.\n"),
        test_page(
            "References\n[1] Alpha 2017. Card work one.\n[2] Beta 2017. Card work two.\n\
             [3] Gamma 2017. Card work three.\n[4] Delta 2017. Card work four.\n\
             [5] Epsilon 2017. Card work five.\n[6] Zeta 2017. Card work six.\n\
             [7] Eta 2017. Card work seven.\n[8] Theta 2017. Card work eight.\n\
             [9] Iota 2017. Card work nine.\n[10] Kappa 2017. Card work ten.\n\
             [11] Lambda 2017. Card work eleven.\n[12] Mu 2017. Card work twelve.\n",
        ),
    ]
}

/// The four pages, in reading order, with the body's citations as page 0.
fn two_bibliography_references(body: &str) -> Vec<ReferenceEntry> {
    let pages = two_bibliography_pages(body);
    find_references(
        [
            (0, &pages[0]),
            (1, &pages[1]),
            (3, &pages[2]),
            (4, &pages[3]),
        ],
        100,
    )
}

#[test]
fn the_bibliography_the_main_text_cites_wins_over_a_later_one() {
    // Both lists are real reference lists. What makes one of them *this document's* bibliography
    // is that the report's own text cites it: the body cites [1]–[6], which is the earlier list's
    // label range, while the later list merely scores higher. Before T4.41 the score alone
    // decided, and every citation in the main text resolved into the appendix's list.
    let entries =
        two_bibliography_references("Related work is surveyed in [1], [2], [3], [4], [5], [6].\n");
    assert_eq!(
        labels(&entries),
        ["1", "2", "3", "4", "5", "6"],
        "the appendix's list won: {entries:?}"
    );
    assert!(entries.iter().all(|entry| entry.page == 1), "{entries:?}");
}

#[test]
fn a_citation_resolves_into_the_list_its_own_text_cites() {
    // The label-level half of the test above, kept separate because page numbers alone cannot
    // see this defect: a wrong-but-internally-consistent list resolves every label happily. Both
    // lists here number from 1, so `[3]` has two candidate entries and the one it must reach is
    // the third reference of the list the citing text belongs to.
    let entries =
        two_bibliography_references("Related work is surveyed in [1], [2], [3], [4], [5], [6].\n");
    let entry = resolve_reference(&["3".to_string()], &entries).expect("[3]");
    assert!(entry.text.contains("Report work three"), "{entry:?}");
    assert!(
        !entry.text.contains("Card work three"),
        "[3] resolved into the appendix's list: {entry:?}"
    );
    // And the grouped span itself: every label it carries must land on the report's list, not on
    // the card's — the shape the resolver is asked for on every page of the main text.
    for label in ["1", "2", "4", "5", "6"] {
        let entry = resolve_reference(&[label.to_string()], &entries).expect(label);
        assert_eq!(entry.page, 1, "[{label}] resolved off the report's list");
    }
}

#[test]
fn a_couple_of_matching_numerals_do_not_move_the_bibliography() {
    // The guard on the rule above, and the reason it is a floor and not "any cited label": a
    // numbered paragraph inside the body shares a numeral or two with any list. Measured on the
    // two corpora, the most any list that is not a bibliography of its own reaches is two cited
    // labels, while every genuine competing bibliography reaches 33 or more.
    let entries = two_bibliography_references("Related work is surveyed in [2] and [3].\n");
    assert_eq!(
        labels(&entries),
        [
            "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12"
        ],
        "two matching numerals moved the selection: {entries:?}"
    );
    assert!(entries.iter().all(|entry| entry.page == 4), "{entries:?}");
}

#[test]
fn two_pieces_of_one_numbering_are_joined_whichever_the_score_picks() {
    // `1710.05463`'s shape: one numbering printed in two runs, 1–6 after the main text and 7–14
    // after the methods. The later run wins the score, the earlier one is the run the body cites,
    // and the rule above must *not* re-pick between them: they are one bibliography, the join in
    // `extra_corroborated_runs` returns both, and re-picking would move the page the body window
    // starts at and drop the second run's labels with it.
    let body = test_page("The main text cites [1], [2], [3], [4], [5] and [6].\n");
    let first = test_page(
        "[1] One 2019.\n[2] Two 2020.\n[3] Three 2021.\n[4] Four 2022.\n[5] Five 2023.\n[6] Six 2024.\n",
    );
    let second = test_page(
        "[7] Seven 2025.\n[8] Eight 2026.\n[9] Nine 2027.\n[10] Ten 2028.\n\
         [11] Eleven 2029.\n[12] Twelve 2030.\n[13] Thirteen 2031.\n[14] Fourteen 2032.\n",
    );
    let entries = find_references([(0, &body), (1, &first), (3, &second)], 100);
    assert_eq!(
        labels(&entries),
        [
            "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14"
        ],
        "the two runs of one numbering were not joined: {entries:?}"
    );
}

// ---------------------------------------------------------------------------
// T4.42 — one document, several reference lists
// ---------------------------------------------------------------------------

/// A document with a main list and an appendix list under independent numberings.
///
/// Page 0 is the main text: it cites the works the main list's numbering names, and `[7]`, which
/// only the appendix list prints. Page 1 is the main list (6 entries). Page 2 is the appendix,
/// which begins with its own heading and cites `[3]` — the number both lists carry, for different
/// works. Page 3 is the appendix list (8 entries, so it is not a second run of the main
/// numbering). Page 4 is a closing note after both lists, where nothing separates the two lists.
fn two_list_pages() -> Vec<RawTextPage> {
    vec![
        test_page("The main text cites [1], [2], [3], [4], [5], [6] and also [7].\n"),
        test_page(
            "References\n[1] One 2019. Report work one.\n[2] Two 2020. Report work two.\n\
             [3] Three 2021. Report work three.\n[4] Four 2022. Report work four.\n\
             [5] Five 2023. Report work five.\n[6] Six 2024. Report work six.\n",
        ),
        page_of(&[
            (760.0, 14.0, "Appendix A — Extra results"),
            (738.0, 10.0, "The appendix relies on [3] and on [7]."),
        ]),
        test_page(
            "References\n[1] Alpha 2017. Card work one.\n[2] Beta 2017. Card work two.\n\
             [3] Gamma 2017. Card work three.\n[4] Delta 2017. Card work four.\n\
             [5] Epsilon 2017. Card work five.\n[6] Zeta 2017. Card work six.\n\
             [7] Eta 2017. Card work seven.\n[8] Theta 2017. Card work eight.\n",
        ),
        test_page("A closing note cites [3] once more.\n"),
    ]
}

fn attributed(bibliography: &Bibliography, page: u32, label: &str) -> CitationAttribution {
    attribute_citation(bibliography, page, &[label.to_string()]).expect("a bibliography")
}

#[test]
fn two_reference_lists_are_found_with_their_sections_and_regions() {
    let pages = two_list_pages();
    let bibliography = find_reference_lists(
        pages
            .iter()
            .enumerate()
            .map(|(index, page)| (index as u32, page)),
        100,
    );
    assert_eq!(
        bibliography.lists.len(),
        2,
        "expected a main and an appendix list: {bibliography:?}"
    );
    // The score would pick the 8-entry appendix list; the main text's citations are what make the
    // 6-entry main list the document-wide one (T4.41), and the attribution must not move it.
    assert_eq!(bibliography.document_wide, 0);
    assert_eq!(bibliography.lists[0].entries.len(), 6);
    assert_eq!(bibliography.lists[0].heading.as_deref(), Some("References"));
    assert_eq!(bibliography.lists[0].first_page(), Some(1));
    assert_eq!(bibliography.lists[1].entries.len(), 8);
    assert_eq!(bibliography.lists[1].first_page(), Some(3));
    assert_eq!(
        bibliography.lists[1]
            .section
            .as_ref()
            .map(|section| section.kind),
        Some(SectionKind::Appendix),
        "the appendix heading was not read: {:?}",
        bibliography.lists[1].section
    );
    assert_eq!(bibliography.lists[1].region_start, Some(2));
}

#[test]
fn a_body_citation_resolves_into_the_main_list_and_an_appendix_citation_into_the_appendix_list() {
    let pages = two_list_pages();
    let bibliography = find_reference_lists(
        pages
            .iter()
            .enumerate()
            .map(|(index, page)| (index as u32, page)),
        100,
    );

    // The main text's `[3]`: both lists print a 3, the main text is before both, and the
    // document-wide list is the one it belongs to.
    let body = attributed(&bibliography, 0, "3");
    assert_eq!(body.list, 0, "{body:?}");
    assert_eq!(body.reason, AttributionReason::DocumentWide);
    let entry = resolve_reference(&["3".to_string()], &bibliography.lists[body.list].entries)
        .expect("[3] in the main list");
    assert!(entry.text.contains("Report work three"), "{entry:?}");

    // The appendix's `[3]`: the citation lies in the pages the appendix list closes, so it
    // belongs to that list — the same label, a different work. Resolving it against the
    // document-wide list is exactly the silent wrong answer this test exists to refuse.
    let appendix = attributed(&bibliography, 2, "3");
    assert_eq!(appendix.list, 1, "{appendix:?}");
    assert_eq!(appendix.reason, AttributionReason::SectionList);
    let entry = resolve_reference(
        &["3".to_string()],
        &bibliography.lists[appendix.list].entries,
    )
    .expect("[3] in the appendix list");
    assert!(entry.text.contains("Card work three"), "{entry:?}");
    let wrong =
        resolve_reference(&["3".to_string()], &bibliography.lists[0].entries).expect("[3] main");
    assert!(
        !wrong.text.contains("Card work"),
        "the two lists must name different works: {wrong:?}"
    );
}

#[test]
fn a_number_only_an_appendix_list_prints_is_attributed_to_it() {
    // `[7]` is printed only by the appendix list. A main-text citation of it is not a main-list
    // citation; it resolves there, and the CLI is required to say so (the attribution reason).
    let pages = two_list_pages();
    let bibliography = find_reference_lists(
        pages
            .iter()
            .enumerate()
            .map(|(index, page)| (index as u32, page)),
        100,
    );
    let attribution = attributed(&bibliography, 0, "7");
    assert_eq!(attribution.list, 1, "{attribution:?}");
    assert_eq!(attribution.reason, AttributionReason::LabelOnly);
    assert!(!attribution.ambiguous);
    let entry = resolve_reference(
        &["7".to_string()],
        &bibliography.lists[attribution.list].entries,
    )
    .expect("[7]");
    assert!(entry.text.contains("Card work seven"), "{entry:?}");
}

#[test]
fn a_citation_after_both_lists_prefers_the_document_wide_list_and_records_the_ambiguity() {
    // The closing note is after both lists. Both carry a 3, and the appendix list is nearer, but
    // proximity alone is not evidence; the document-wide list wins and the choice is recorded.
    let pages = two_list_pages();
    let bibliography = find_reference_lists(
        pages
            .iter()
            .enumerate()
            .map(|(index, page)| (index as u32, page)),
        100,
    );
    let attribution = attributed(&bibliography, 4, "3");
    assert_eq!(attribution.list, 0, "{attribution:?}");
    assert_eq!(attribution.reason, AttributionReason::DocumentWide);
    assert!(attribution.ambiguous, "{attribution:?}");
    assert_eq!(attribution.alternatives, [1]);
}

#[test]
fn the_document_wide_list_is_byte_identical_to_find_references() {
    // The single-list API is the app's contract; the new one must not change it, including for a
    // document that prints a second list. This is the T4.41 shape, where the report's own list is
    // the document-wide one and the card's list at the end is a separate bibliography.
    let pages =
        two_bibliography_pages("Related work is surveyed in [1], [2], [3], [4], [5], [6].\n");
    let single = find_references(
        [
            (0, &pages[0]),
            (1, &pages[1]),
            (2, &pages[2]),
            (3, &pages[3]),
        ],
        100,
    );
    let bibliography = find_reference_lists(
        [
            (0, &pages[0]),
            (1, &pages[1]),
            (2, &pages[2]),
            (3, &pages[3]),
        ],
        100,
    );
    assert_eq!(bibliography.lists.len(), 2);
    assert_eq!(
        bibliography.lists[bibliography.document_wide].entries, single,
        "the document-wide list diverged from find_references"
    );
}

#[test]
fn a_single_list_document_reports_one_list_and_never_chooses() {
    let pages = [
        test_page("Prior work [1] is the baseline.\n"),
        test_page("References\n[1] One 2020. First.\n[2] Two 2021. Second.\n"),
    ];
    let bibliography = find_reference_lists(
        pages
            .iter()
            .enumerate()
            .map(|(index, page)| (index as u32, page)),
        100,
    );
    assert_eq!(bibliography.lists.len(), 1);
    let attribution = attributed(&bibliography, 0, "1");
    assert_eq!(attribution.list, 0);
    assert_eq!(attribution.reason, AttributionReason::OnlyList);
    assert!(!attribution.ambiguous);
}

/// PDFium can interleave a left gutter before each entry and a right gutter after
/// the last word of each line, even inside a bracket group.
fn review_page(columns: [Vec<String>; 2], first: usize) -> RawTextPage {
    let mut page = RawTextPage::default();
    let mut number = first;
    for (column, lines) in columns.into_iter().enumerate() {
        for (row, line) in lines.iter().enumerate() {
            let y = 740.0 - row as f64 * 12.0;
            let counter = format!("{number:03}");
            number += 1;
            let mut append = |s: &str, x: f64, height: f64| {
                page.text.push_str(s);
                for (i, mut c) in test_page(s).chars.into_iter().enumerate() {
                    c.rect = Rect::new(x + i as f64 * 4.0, y, 4.0, height);
                    c.origin = c.rect.origin;
                    c.font_size = height;
                    page.chars.push(c);
                }
            };
            if column == 0 {
                append(&counter, 18., 8.);
                append(" ", 30., 8.);
            }
            append(line, 50. + 265. * column as f64, 9.);
            if column == 1 {
                append(" ", 560., 8.);
                append(&counter, 570., 8.);
            }
            append("\r\n", 50. + 265. * column as f64, 9.);
        }
    }
    page
}

#[test]
fn review_gutters_do_not_hide_entries_or_split_wrapped_groups() {
    let prose = vec!["Some ordinary manuscript text.".to_string(); 8];
    let mut right = prose.clone();
    right[3] = "Several related models [4,".into();
    right[4] = "7, 10, 17, 25, 31, 32] work well.".into();
    right[5] = "See also [036, 637] in the text.".into();
    let body = review_page([prose, right], 25);
    assert!(body.text.contains("[4, 036\r\n7,"));
    let citations = find_citations(&body);
    let group = &citations[0];
    let labels = ["4", "7", "10", "17", "25", "31", "32"];
    assert_eq!(group.labels, labels);
    assert_eq!(
        group.text.split_whitespace().collect::<Vec<_>>().join(" "),
        "[4, 7, 10, 17, 25, 31, 32]"
    );
    assert_eq!(body.chars[group.start].unicode, '[' as u32);
    assert_eq!(body.chars[group.end - 1].unicode, ']' as u32);
    assert!(group.rect.max_x() < 570.);
    assert_eq!(citations[1].labels, ["036", "637"]);

    let entries = |first| {
        (first..first + 16)
            .map(|n| format!("[{n}] A. Author. A study in 3D. Pages 636–637, 2024."))
            .collect()
    };
    let refs = review_page([entries(1), entries(17)], 605);
    let pages = [(0, body), (1, refs)];
    let bibliography = find_reference_lists_with_landings(&pages, &Default::default(), 100);
    let list = bibliography.document_wide_list().unwrap();
    assert_eq!(list.entries.len(), 32);
    let resolved = resolve_references(&group.labels, &list.entries);
    assert_eq!(
        resolved
            .iter()
            .map(|e| e.label.as_str())
            .collect::<Vec<_>>(),
        labels
    );
    for entry in resolved {
        assert_eq!(entry.text, "A. Author. A study in 3D. Pages 636–637, 2024.");
        assert_eq!(pages[1].1.chars[entry.start].unicode, '[' as u32);
        assert!(
            entry
                .fragments
                .iter()
                .all(|f| f.rect.min_x() > 30. && f.rect.max_x() < 570.)
        );
    }
}

#[test]
fn wrapped_citation_targets_leave_prose_and_the_next_group_clickable() {
    let mut left = vec!["Some more ordinary manuscript text.".to_string(); 8];
    left[0] = "Methods to represent objects at scale [15,".into();
    left[1] = "26] or alternative methods [7, 18, 23] work.".into();
    let page = review_page([left, vec![]], 35);
    assert!(page.text.contains("[15,\r\n036 26]"));
    let targets = citation_targets(&page, &CitationStyle::numeric_only());
    assert_eq!(targets.len(), 3);
    let at = |x, y| {
        targets
            .iter()
            .find(|c| c.rect.contains(Point::new(x, y)))
            .map(|c| c.labels.iter().map(String::as_str).collect::<Vec<_>>())
    };
    assert_eq!(at(210., 744.), Some(vec!["15", "26"]));
    assert_eq!(at(54., 732.), Some(vec!["15", "26"]));
    assert_eq!(at(165., 732.), Some(vec!["7", "18", "23"]));
    assert_eq!(at(112., 744.), None);
    assert_eq!(at(112., 732.), None);
    assert_eq!(at(22., 732.), None);
    assert_eq!(targets[0].text, targets[1].text);
    assert_eq!(targets[0].text, "[15,\r\n26]");
}

#[test]
fn review_entries_keep_numeric_last_lines_but_not_folios_or_running_heads() {
    let entries = |first| {
        (first..first + 7)
            .map(|n| format!("[{n}] A. Author. An example study. Journal, 2024."))
            .collect::<Vec<_>>()
    };
    let mut right = entries(1);
    right.push("123–456, 2025. 1, 2".into());
    let mut first = review_page([vec![], right], 630);
    let mut second = review_page([entries(8), vec![]], 638);
    for page in [&mut first, &mut second] {
        for c in &mut page.chars {
            if c.rect.min_x() >= 570. || c.rect.min_x() < 30. {
                c.rect.size.height = 8.45; // only 6% smaller than the references
            }
        }
        let mut header = test_page("Review copy\r\nRunning head\r\n");
        for c in &mut header.chars {
            c.rect.origin.y = 780.;
            c.origin.y = 780.;
        }
        page.text.insert_str(0, &header.text);
        page.chars.splice(0..0, header.chars);
    }
    first.text.push('1');
    let mut folio = test_page("1").chars.remove(0);
    folio.rect = Rect::new(300., 40., 4., 9.);
    first.chars.push(folio);
    let pages = [(0, first), (1, second)];
    let refs = find_references_with_landings(&pages, &BTreeMap::from([(0, vec![749.])]), 100);
    assert_eq!(refs.len(), 14);
    assert_eq!(
        refs[6].text,
        "A. Author. An example study. Journal, 2024.\r\n123–456, 2025. 1, 2"
    );
    assert_eq!(refs[6].fragments.len(), 1);
    assert_eq!(refs[7].label, "8");
}

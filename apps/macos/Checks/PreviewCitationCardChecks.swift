import AppKit
import LyraReaderKit

extension ReaderChecks {
    @MainActor static func previewCitationCardChecks(root: URL) async throws {
        previewCitationTypographyChecks()
        previewCitationTitleChecks()
        try await previewCitationHeaderActionChecks(root: root)
        print("PASS: citation card titles, typography and reduced header")
    }

    // MARK: - Paper titles

    @MainActor static func previewCitationTitleChecks() {
        let amass = "[7] N. Mahmood, N. Ghorbani, N. F. Troje, G. Pons-Moll, and M. J. Black, "
            + "“AMASS: Archive of motion capture as surface shapes,” in Proceedings of the "
            + "IEEE/CVF International Conference on Computer Vision (ICCV), 2019, pp. 5442–5451. → pages 2 48"
        let title = "AMASS: Archive of motion capture as surface shapes"
        let cases: [(String, String)] = [
            (amass, title),
            ("[2] Z. Cao, G. Hidalgo, T. Simon, S.-E. Wei, and Y. Sheikh, "
             + "“OpenPose: Realtime Multi-Person 2D Pose Estimation Using Part Affinity Fields,” "
             + "IEEE Transactions on Pattern Analysis & Machine Intelligence, vol. 43, no. 01, pp. 172–186, 2021.",
             "OpenPose: Realtime Multi-Person 2D Pose Estimation Using Part Affinity Fields"),
            (amass.replacingOccurrences(of: "“", with: "\"")
                .replacingOccurrences(of: "”", with: "\""), title),
            (amass.replacingOccurrences(of: "motion capture", with: "motion\n capture"), title),
            ("[7] N. Mahmood et al. “AMASS: Archive of motion capture as surface shapes.” ICCV, 2019.",
             title + "."),
            ("[1] A. Author, “AMASS,” Journal, 2019.", "AMASS"),
            ("[1] A. Author, \"What moves? Learning in 3D,\" in Proceedings, 2024.",
             "What moves? Learning in 3D"),
            ("[1] A. Author, “Learning \"Motion\" with NeRF,” Journal, 2024.",
             "Learning \"Motion\" with NeRF"),
            ("[12] A. Author and B. Writer. A useful research title. Journal, 2024.",
             "A useful research title."),
            ("A. Author. Learning from motion, \"a study\" in 3D. Journal, 2024.",
             "Learning from motion, \"a study\" in 3D."),
            ("[5] E. Dumas and X. Wang, “Unicode and acronyms: CNN, LSTM and 3D,” Journal, 2022.",
             "Unicode and acronyms: CNN, LSTM and 3D")
        ]
        for (citation, expected) in cases {
            require(ReferencePreviewLayout.citationTitle(from: citation) == expected,
                    "citation heading extracts the paper title: \(expected)")
        }
        for citation in ["Unstructured citation", "[1] A. Author, “Unclosed title, Journal, 2024.",
                         "[1] A. Author, “ , ” Journal, 2024.",
                         "[1] A. Author, “" + String(repeating: "A long title. ", count: 40) + "” Journal, 2024.",
                         "[1] A. Author. In Proceedings of a Conference. 2024."] {
            require(ReferencePreviewLayout.citationTitle(from: citation) == nil,
                    "an entry without a clear title keeps the neutral heading")
        }
        let headings = [
            (title, "AMASS: Archive of Motion Capture as Surface Shapes"),
            ("Flow matching for generative modeling.", "Flow Matching for Generative Modeling."),
            ("Learning with NeRF and iPhone: a study of 3D motion",
             "Learning with NeRF and iPhone: A Study of 3D Motion"),
            ("Motion-driven learning from 3D shapes", "Motion-Driven Learning from 3D Shapes"),
            ("Unicode and acronyms: CNN, LSTM and 3D",
             "Unicode and Acronyms: CNN, LSTM and 3D")
        ]
        for (source, expected) in headings {
            require(ReferencePreviewLayout.displayTitle(source) == expected,
                    "title case preserves prepositions, acronyms and mixed-case names: \(expected)")
        }
        let model = ReferencePreviewModel()
        model.update(entries: [.init(label: "7", text: amass)])
        require(model.entries.first?.heading == "AMASS: Archive of Motion Capture as Surface Shapes",
                "the citation card uses the extracted AMASS title instead of Reference")
        require(model.entries.first?.text == amass,
                "extracting a heading preserves the complete bibliography entry")

        let wrapped = "A. Author and\r\nB. Writer. Learning from 3D\r\nshapes with depth. In\nJournal, 2024."
        model.update(entries: [.init(label: "8", text: wrapped, page: 2)])
        require(model.entries.first?.heading == "Learning from 3D Shapes with Depth.",
                "an unquoted title wraps independently of the PDF column")
        require(model.entries.first?.citationEntry.text ==
                "A. Author and B. Writer. Learning from 3D shapes with depth. In Journal, 2024.",
                "measurement, display and copy use one complete reflowed entry")
        let narrow = model.fullContentHeight(panelWidthPt: 240)
        require(narrow > model.fullContentHeight(panelWidthPt: 520),
                "a wider card can fit the same entry on fewer lines")
    }

    // MARK: - Typography

    /// The title is the body's largest, heaviest line; the citation paragraph uses the palette's
    /// secondary text token and stays readable on the card's raised-bg in both appearances.
    @MainActor static func previewCitationTypographyChecks() {
        let titleSize = ReferencePreviewTypography.titleFontSize
        let bodySize = ReferencePreviewTypography.bodyFontSize
        require(titleSize > bodySize,
                "the paper title (\(titleSize) pt) is larger than the citation body (\(bodySize) pt)")
        require(titleSize - bodySize >= 1 && titleSize - bodySize <= 2,
                "the title grows by 1-2 pt, not by a display-heading jump")
        require(ReferencePreviewTypography.titleWeight >= .semibold,
                "the paper title is semibold or heavier (\(ReferencePreviewTypography.titleWeight))")

        typealias Components = (r: Double, g: Double, b: Double)
        func resolved(_ color: NSColor, under name: NSAppearance.Name) -> Components {
            var result: Components = (0, 0, 0)
            NSAppearance(named: name)!.performAsCurrentDrawingAppearance {
                let rgb = color.usingColorSpace(.sRGB)!
                result = (Double(rgb.redComponent), Double(rgb.greenComponent),
                          Double(rgb.blueComponent))
            }
            return result
        }
        func luminance(_ c: Components) -> Double {
            func linear(_ value: Double) -> Double {
                value <= 0.04045 ? value / 12.92 : pow((value + 0.055) / 1.055, 2.4)
            }
            return 0.2126 * linear(c.r) + 0.7152 * linear(c.g) + 0.0722 * linear(c.b)
        }
        func contrast(_ a: Components, _ b: Components) -> Double {
            let high = max(luminance(a), luminance(b))
            let low = min(luminance(a), luminance(b))
            return (high + 0.05) / (low + 0.05)
        }
        func hex(_ c: Components) -> String {
            String(format: "#%02X%02X%02X",
                   Int((c.r * 255).rounded()), Int((c.g * 255).rounded()),
                   Int((c.b * 255).rounded()))
        }

        for appearance in [NSAppearance.Name.aqua, .darkAqua] {
            let label = appearance == .aqua ? "light" : "dark"
            let body = resolved(ReferencePreviewTypography.bodyColor, under: appearance)
            let primary = resolved(ReferencePreviewTypography.plainTitleColor, under: appearance)
            let accent = resolved(ReferencePreviewTypography.linkedTitleColor, under: appearance)
            let raised = resolved(LyraReaderTheme.raisedBgColor, under: appearance)
            require(body != primary,
                    "\(label): the citation body differs from the primary/title colour "
                        + "(\(hex(body)) vs \(hex(primary)))")
            require(body != accent,
                    "\(label): the citation body differs from the link title's accent "
                        + "(\(hex(body)) vs \(hex(accent)))")
            let bodyContrast = contrast(body, raised)
            require(bodyContrast >= 4.5,
                    "\(label): the citation body keeps 4.5:1 on the card "
                        + "(\(String(format: "%.2f", bodyContrast)):1)")
            print("PASS: \(label) citation body \(hex(body)) on raised "
                  + "\(hex(raised)) = \(String(format: "%.2f", bodyContrast)):1; "
                  + "primary \(hex(primary)); accent \(hex(accent))")
        }
    }

    @MainActor static func previewCitationHeaderActionChecks(root: URL) async throws {
        let state = AppState(engine: try RustEngine())
        state.setViewportSize(CGSize(width: 700, height: 500))
        require(state.open(url: root.appendingPathComponent("tests/fixtures/multipage.pdf")),
                "the jump fixture opens")
        state.gotoPage(0)
        state.scroll(byScreenPoints: 80)
        let start = state.scrollYPt
        let entry = AppState.CitationEntry(label: "[1]", text: "A. Author, “A title,” 2024.", page: 2)
        func openCard() {
            state.openReferencePreview(page: 2, title: "[1]", from: 0,
                                       kind: .reference, entries: [entry])
        }
        openCard()
        state.navigatePreview(to: 2)
        require(state.currentPage == 3 && state.previewCanReturn, "the destination page link jumps")
        state.navigatePreview(to: 2)
        require(state.currentPage == 3 && state.backHistory.count == 1,
                "clicking the current page again leaves the jump intact")
        openCard()
        require(state.previewCanReturn, "re-fitting the same card keeps the return destination")
        state.navigatePreview(to: 0)
        state.navigatePreview(to: 0)
        require(state.scrollYPt == start && !state.canGoBack && !state.previewCanReturn,
                "the source page restores the exact reading position only once")
        state.navigatePreview(to: 2)
        require(state.goBack() && !state.previewCanReturn && state.goForward() && state.previewCanReturn,
                "keyboard Back and Forward update the current card")
        state.closeReferencePreview()
        openCard()
        require(state.canGoBack && !state.previewCanReturn, "a reopened card ignores older history")
        state.navigatePreview(to: 0)
        require(state.currentPage == 1 && state.backHistory.count == 1,
                "a new card never consumes an unrelated Back entry")
        state.clearNavigationHistory()
        for kind in [AppState.ReferencePreviewKind.reference, .figure, .section, .page] {
            state.openReferencePreview(page: 2, title: "Preview", from: 0, kind: kind)
            state.navigatePreview(to: 1)
            require(state.currentPage == 1 && !state.canGoBack, "ignore unrelated page numbers")
            state.navigatePreview(to: 2)
            state.gotoPage(1)
            state.navigatePreview(to: 2)
            require(state.currentPage == 3 && state.backHistory.count == 1,
                    "revisiting the destination after scrolling keeps one return step")
            state.navigatePreview(to: 0)
            require(state.currentPage == 1 && !state.canGoBack, "source restores the reading page")
        }
        state.openReferencePreview(page: 0, title: "Same page", from: 0, kind: .figure)
        state.navigatePreview(to: 0)
        require(!state.canGoBack, "a same-page reference does not record a navigation step")
        state.closeReferencePreview()
        require(state.referencePreview == nil, "Close dismisses the preview")
    }
}

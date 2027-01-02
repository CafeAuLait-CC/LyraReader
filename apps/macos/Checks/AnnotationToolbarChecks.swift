import AppKit
import LyraReaderKit
import Foundation

/// The annotation row's three-group structure and the implicit pointer state.
///
/// The layout checks measure the real SwiftUI row through `ReaderToolbarProbe`, not a mirror of
/// the numbers: they assert the group frames, the one-button-width gaps, the order inside each
/// group, and that the row ends flush with its trailing colour picker at the minimum window
/// width. They also assert that no row carries its own close control: the main toolbar's button
/// is the only way to close a row. The state checks drive the same `AppState` transitions the
/// buttons and the canvas call.
extension ReaderChecks {
    @MainActor static func annotationToolbarChecks(root: URL) async throws {
        let state = AppState(engine: try RustEngine())
        state.setViewportSize(CGSize(width: 1200, height: 800))
        state.newTab(url: root.appendingPathComponent("tests/fixtures/form-fields.pdf"))
        try await eventually("the toolbar fixture opens", { state.document != nil })

        // ── The declared row: three groups, no Select, no annotation Redact ───────────
        require(AnnotationToolbarLayout.groupOrder == [.markup, .pointer, .placement],
                "the annotation row declares exactly three groups, in order")
        require(AnnotationToolbarLayout.Group.markup.itemIDs
                    == ["Highlight", "Underline", "Strikethrough"],
                "group 1 is Highlight, Underline, Strikethrough")
        require(AnnotationToolbarLayout.Group.pointer.itemIDs
                    == ["Pen", "Eraser", "Text box", "Shapes"],
                "group 2 is Pen, Eraser, Text box, Shapes")
        require(AnnotationToolbarLayout.Group.placement.itemIDs
                    == ["Note", "Stamp", "Signature"],
                "group 3 is Note, Stamp, Signature")
        let toolIDs = AnnotationToolbarLayout.annotationToolIDs
        require(!toolIDs.contains(where: { $0.caseInsensitiveCompare("Select") == .orderedSame }),
                "the annotation row has no Select tool: no tool is the pointer state")
        require(!toolIDs.contains("Redact"),
                "the duplicate annotation-row Redact control is gone; redaction lives in Edit")
        require(AnnotationToolbarLayout.contentEditItemIDs == ["Text", "Image", "Link", "Redact"],
                "the Edit row has no Select tool either")

        // ── The Fill & Sign icon and label are not the Signature tool's ──────────────
        require(AnnotationToolbarLayout.fillAndSignIcon != "signature",
                "Fill & Sign does not use the signature symbol")
        require(NSImage(systemSymbolName: AnnotationToolbarLayout.fillAndSignIcon,
                        accessibilityDescription: nil) != nil,
                "the Fill & Sign form glyph exists on this macOS")
        require(AnnotationToolbarLayout.fillAndSignLabel
                    .caseInsensitiveCompare("Signature") != .orderedSame,
                "the Fill & Sign accessible name is not 'Signature'")
        require(state.fillAndSignHelp.contains("signature")
                    && state.fillAndSignHelp.contains("annotation until you save"),
                "the Fill & Sign tooltip names its placement menu and that the result is an annotation")
        require(AnnotationToolbarLayout.fillAndSignLabel == "Fill & Sign",
                "the Fill & Sign accessible name is the menu's own name")
        require(state.canOpenFillAndSign,
                "Fill & Sign is available on a document")

        // ── Frames at the 1200 pt window and at the 900 pt minimum ──────────────────
        let wideRowWidth = 1200 - ReaderChrome.sidebarTotalWidthPt
        let minimumRowWidth = 900 - ReaderChrome.sidebarTotalWidthPt

        func frame(_ id: String, _ frames: [String: CGRect], _ label: String) -> CGRect {
            guard let frame = frames[id] else {
                fatalError("FAIL: \(label) reports no frame for \(id)")
            }
            return frame
        }

        func assertGroups(width: CGFloat, label: String) -> [String: CGRect] {
            let frames = ReaderToolbarProbe.annotationRowFrames(state: state, width: width)
            require(!frames.isEmpty, "the hosted annotation row reports frames at \(label)")
            for id in toolIDs {
                _ = frame(id, frames, label)
            }
            let markup = frame("group.markup", frames, label)
            let pointer = frame("group.pointer", frames, label)
            let placement = frame("group.placement", frames, label)
            print("TOOLBAR FRAMES \(label): markup \(markup) pointer \(pointer) placement \(placement)")
            require(markup.minX < pointer.minX && pointer.maxX < placement.minX,
                    "at \(label) the three group frames run left to right")
            let firstGap = pointer.minX - markup.maxX
            let secondGap = placement.minX - pointer.maxX
            require(abs(firstGap - AnnotationToolbarLayout.buttonWidth) < 0.01,
                    "at \(label) the gap before group 2 is one button width (\(firstGap) pt)")
            require(abs(secondGap - AnnotationToolbarLayout.buttonWidth) < 0.01,
                    "at \(label) the gap before group 3 is one button width (\(secondGap) pt)")
            require(abs(markup.width - (3 * 34 + 2 * 2)) < 0.01
                        && abs(pointer.width - (4 * 34 + 3 * 2)) < 0.01
                        && abs(placement.width - (3 * 34 + 2 * 2)) < 0.01,
                    "at \(label) each group is exactly its buttons plus the 2 pt inner spacing")
            require(markup.minX >= AnnotationToolbarLayout.horizontalPadding,
                    "at \(label) group 1 keeps the minimum edge padding")
            for id in AnnotationToolbarLayout.Group.markup.itemIDs {
                require(markup.insetBy(dx: -0.5, dy: -0.5)
                            .contains(frame(id, frames, label)),
                        "at \(label) \(id) is inside group 1")
            }
            for id in AnnotationToolbarLayout.Group.pointer.itemIDs {
                require(pointer.insetBy(dx: -0.5, dy: -0.5)
                            .contains(frame(id, frames, label)),
                        "at \(label) \(id) is inside group 2")
            }
            for id in AnnotationToolbarLayout.Group.placement.itemIDs {
                require(placement.insetBy(dx: -0.5, dy: -0.5)
                            .contains(frame(id, frames, label)),
                        "at \(label) \(id) is inside group 3")
            }
            let ordered = AnnotationToolbarLayout.annotationToolIDs.map {
                frame($0, frames, label).minX
            }
            require(ordered == ordered.sorted(),
                    "at \(label) the tools are laid out in their declared group order")
            require(frames.keys.allSatisfy {
                $0.caseInsensitiveCompare("Select") != .orderedSame && $0 != "Redact"
            }, "at \(label) the built row contains no Select or annotation Redact control")
            let color = frame("Annotation color", frames, label)
            require(!frames.keys.contains("Hide annotation tools"),
                    "at \(label) the row no longer hosts a close button")
            require(frames.keys.allSatisfy {
                !$0.localizedCaseInsensitiveContains("close")
                    && !$0.localizedCaseInsensitiveContains("xmark")
            }, "at \(label) no close control is reported anywhere in the row")
            require(placement.maxX < color.minX,
                    "at \(label) the colour picker is the trailing chrome")
            require(color.maxX <= width - AnnotationToolbarLayout.horizontalPadding + 0.01,
                    "at \(label) the trailing colour picker fits inside the row "
                        + "(\(color.maxX) of \(width) pt)")
            require(abs((markup.minX + color.maxX) / 2 - width / 2) < 0.5,
                    "at \(label) the complete row is centred")
            require(abs(markup.minX - (width - color.maxX)) < 0.5,
                    "at \(label) the row's trailing edge is flush: the colour picker is the "
                        + "last control and the leading/trailing gaps match "
                        + "(\(markup.minX) vs \(width - color.maxX))")
            return frames
        }

        let wide = assertGroups(width: wideRowWidth, label: "1200 pt window")
        let minimum = assertGroups(width: minimumRowWidth, label: "900 pt minimum window")
        for id in ["group.markup", "group.pointer", "group.placement"]
            + AnnotationToolbarLayout.annotationToolIDs {
            require(abs((wide[id]!.minX - minimum[id]!.minX) - (wideRowWidth - minimumRowWidth) / 2) < 0.5,
                    "\(id) stays centred when the window narrows from 1200 to 900 pt")
        }

        func checkFirstColour(_ frames: [String: CGRect]) {
            let first = frame("color.\(AppState.annotationPalette[0].name)", frames, "first swatch")
            require(first.midX == wide["color.menu"]?.midX,
                    "\(state.annotationTool) keeps the first swatch centred on the collapsed button")
        }

        func checkPalette(width: CGFloat, expanded: Bool) {
            let frames = ReaderToolbarProbe.annotationRowFrames(state: state, width: width)
            let label = "\(state.annotationTool) at \(width) pt"
            let picker = frame("Annotation color", frames, label)
            let lineWidth = frames["Line width"]
            require((lineWidth != nil) == state.annotationTool.draws && frames["Font size"] == nil,
                    "\(label) shows the line width only for pen and shape tools")
            if let lineWidth {
                require(lineWidth.width >= 68 && lineWidth.minX >= picker.maxX
                            && lineWidth.maxX <= width - AnnotationToolbarLayout.horizontalPadding,
                        "\(label) fits the line width after the colour palette")
            }
            guard expanded else {
                require(picker.width == 32 && frames["color.menu"] == picker
                            && !frames.keys.contains { $0.hasPrefix("ring.") },
                        "\(label) has one compact menu without a ring")
                return
            }
            require(frames["color.menu"] == nil && picker.minX > frame("Signature", frames, label).maxX,
                    "\(label) replaces the menu with inline colours after Signature")
            require(frame("Highlight", frames, label).minX >= AnnotationToolbarLayout.horizontalPadding
                        && picker.maxX <= width - AnnotationToolbarLayout.horizontalPadding,
                    "\(label) fits the whole expanded row between the margins")
            if width == wideRowWidth {
                checkFirstColour(frames)
                require(frame("Highlight", frames, label) == wide["Highlight"]
                            && picker.minX == wide["Annotation color"]?.minX,
                        "\(label) expands rightwards without moving the tools")
            }
            var edge = picker.minX
            for item in AppState.annotationPalette {
                let cell = frame("color.\(item.name)", frames, label)
                require(cell.minX == edge && cell.width >= 28 && cell.height == 32,
                        "\(label) has adjacent, ordered colour targets")
                let ring = frames["ring.\(item.name)"]
                if item.color == state.annotationColor {
                    require(ring?.midX == cell.midX && ring?.midY == cell.midY,
                            "\(label) centres the ring on \(item.name)")
                } else {
                    require(ring == nil, "\(label) leaves \(item.name) unringed")
                }
                edge = cell.maxX
            }
            require(edge == picker.maxX, "\(label) ends with the final colour")
        }

        state.toggleAnnotationTool(.highlight)
        checkPalette(width: wideRowWidth, expanded: true)
        state.chooseAnnotationColor(AppState.annotationPalette[4].color)
        checkPalette(width: minimumRowWidth, expanded: true)
        state.toggleAnnotationTool(.pen)
        checkPalette(width: wideRowWidth, expanded: true)
        state.chooseAnnotationColor(AppState.annotationPalette[1].color)
        checkPalette(width: minimumRowWidth, expanded: true)
        state.toggleAnnotationTool(.pen)
        checkPalette(width: wideRowWidth, expanded: false)
        require(state.toolbarAnnotationColor == AppState.annotationPalette[1].color,
                "closing Pen retains the chosen colour")
        for tool in [AnnotationTool.underline, .strikeout, .line, .arrow, .rectangle, .ellipse] {
            state.toggleAnnotationTool(tool)
            checkPalette(width: minimumRowWidth, expanded: true)
            state.toggleAnnotationTool(tool)
            checkPalette(width: minimumRowWidth, expanded: false)
        }
        for tool in [AnnotationTool.note, .textBox] {
            state.toggleAnnotationTool(tool)
            let frames = ReaderToolbarProbe.annotationRowFrames(state: state, width: minimumRowWidth)
            let picker = frame("Annotation color", frames, tool.rawValue)
            checkFirstColour(ReaderToolbarProbe.annotationRowFrames(state: state, width: wideRowWidth))
            let ring = frames.filter { $0.key.hasPrefix("ring.") }
            require(ring.count == 1 && picker.contains(ring.first!.value) && frames["color.menu"] == nil,
                    "\(tool) expands with its own default colour ring")
            let size = frames["Font size"]
            require(frames["Line width"] == nil && (tool == .textBox) == (size != nil)
                        && (size.map { $0.width >= 68 } ?? true)
                        && (size?.minX ?? picker.maxX) >= picker.maxX
                        && (size?.maxX ?? picker.maxX) <= minimumRowWidth - AnnotationToolbarLayout.horizontalPadding
                        && frame("Highlight", frames, tool.rawValue).minX >= AnnotationToolbarLayout.horizontalPadding,
                    "the font menu fits after the palette for Text box only")
            state.toggleAnnotationTool(tool)
            checkPalette(width: minimumRowWidth, expanded: false)
        }

        // ── The Edit row has no Select button ───────────────────────────────────────
        let contentFrames = ReaderToolbarProbe.contentEditRowFrames(
            state: state, width: minimumRowWidth)
        // ReaderToolbarLabel reports each item's text and icon sub-frames too; the item cells
        // themselves are the unprefixed ids.
        let contentIDs = Set(contentFrames.keys.filter { !$0.contains(".") })
        require(contentIDs == Set(AnnotationToolbarLayout.contentEditItemIDs),
                "the Edit row contains exactly Text, Image, Link and Redact "
                    + "(\(contentIDs.sorted()))")
        let contentOrder = AnnotationToolbarLayout.contentEditItemIDs.map {
            frame($0, contentFrames, "Edit row").minX
        }
        require(contentOrder == contentOrder.sorted(),
                "the Edit row lays its tools out left to right")

        // ── No row has its own close control ────────────────────────────────────────
        // Closing a row is the main toolbar button's toggle and nothing else. The two rows that
        // used to carry an xmark (Annotate and Fill & Sign) must not keep its action, icon or
        // tooltip either: those would be dead code behind a control that no longer exists.
        for name in ["AnnotationToolbarLayout.swift", "SecondaryToolbarRows.swift"] {
            let source = try String(
                contentsOf: root.appendingPathComponent(
                    "apps/macos/Sources/LyraReaderKit/\(name)"),
                encoding: .utf8)
            require(!source.contains("xmark"),
                    "\(name) no longer draws a close glyph")
            require(!source.contains("Hide annotation tools")
                        && !source.contains("Clear Fill & Sign tool"),
                    "\(name) keeps no help or accessibility text for a removed close control")
        }

        // ── Clicking the active tool again returns to selection ─────────────────────
        require(state.annotationTool == .select, "the row starts in the implicit pointer state")
        state.toggleAnnotationTool(.pen)
        require(state.annotationTool == .pen, "the Pen button arms the pen")
        state.toggleAnnotationTool(.pen)
        require(state.annotationTool == .select,
                "clicking the active Pen again returns to the implicit pointer state")
        state.toggleAnnotationTool(.pen)
        state.toggleAnnotationTool(.note)
        require(state.annotationTool == .note,
                "choosing another tool switches directly, without passing through a Select tool")
        state.toggleAnnotationTool(.note)
        require(state.annotationTool == .select, "clicking the active Note again returns to selection")

        // ── Escape returns every armed tool to selection ────────────────────────────
        let canvas = MetalCanvasView(frame: NSRect(x: 0, y: 0, width: 700, height: 500))
        canvas.onCancelTool = { state.cancelActiveAnnotationTool() }
        guard let escape = NSEvent.keyEvent(
            with: .keyDown, location: .zero, modifierFlags: [], timestamp: 0,
            windowNumber: 0, context: nil, characters: "\u{1b}",
            charactersIgnoringModifiers: "\u{1b}", isARepeat: false, keyCode: 53
        ) else {
            require(false, "an Escape key event can be built")
            return
        }
        func pressEscape() { canvas.keyDown(with: escape) }

        for tool in [AnnotationTool.pen, .rectangle, .note, .textBox] {
            state.toggleAnnotationTool(tool)
            require(state.annotationTool == tool, "\(tool.rawValue) can be armed")
            pressEscape()
            require(state.annotationTool == .select,
                    "Escape leaves the \(tool.rawValue) tool and returns to selection")
        }
        state.toggleTextMarkupTool(.highlight)
        require(state.annotationTool == .highlight, "the highlight tool arms")
        pressEscape()
        require(state.annotationTool == .select, "Escape leaves the highlight tool")
        checkPalette(width: minimumRowWidth, expanded: false)
        state.toggleEraserTool()
        require(state.annotationTool == .eraser, "the eraser arms")
        pressEscape()
        require(state.annotationTool == .select, "Escape leaves the eraser")
        state.armStampTool(.approved)
        require(state.annotationTool == .stamp, "a stamp style arms the stamp tool")
        pressEscape()
        require(state.annotationTool == .select, "Escape leaves stamp placement")
        state.armSignatureTool(imageData: Data([0x89, 0x50, 0x4E, 0x47]))
        require(state.annotationTool == .signature, "a signature image arms the signature tool")
        pressEscape()
        require(state.annotationTool == .select, "Escape leaves signature placement")

        // ── The Edit row's tools use the same toggle rule ───────────────────────────
        state.contentEditEnabled = true
        require(!state.formFieldsAcceptPointer,
                "Edit PDF takes the pointer from form fields")
        state.selectContentTool("text")
        require(state.contentEditTool == "text", "the Text content tool arms")
        state.selectContentTool("text")
        require(state.contentEditTool == "select",
                "clicking the active content tool again returns to the pointer state")
        state.selectContentTool("image")
        state.selectContentTool("link")
        require(state.contentEditTool == "link",
                "choosing another content tool switches directly")
        state.selectContentTool("link")
        require(state.contentEditTool == "select",
                "clicking the active content tool again clears it")
        state.selectContentTool("image")
        require(state.cancelContentTool(),
                "Escape first leaves the armed content tool")
        require(state.contentEditTool == "select",
                "the content tool's Escape lands on the implicit pointer state")
        require(!state.cancelContentTool(),
                "with no content tool armed, Escape falls through to leaving Edit")
        state.contentEditEnabled = false
        require(state.formFieldsAcceptPointer,
                "leaving Edit restores the implicit pointer state for form fields")

        // ── There is no annotation-row redaction mode at all ────────────────────────
        require(!AnnotationTool.allCases.contains(where: { $0.rawValue == "redact" }),
                "the canvas has no redaction tool: redaction is an Edit-workspace content command")
        state.openRedactionWorkspace()
        require(state.contentEditEnabled && state.contentEditTool == "blackout",
                "the menu's Redact… entry opens Edit with Blackout armed")
        print("Annotation toolbar checks passed")
    }
}

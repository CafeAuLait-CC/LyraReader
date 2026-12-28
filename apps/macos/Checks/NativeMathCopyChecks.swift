import AppKit
import SwiftUI
@testable import LyraReaderKit

extension ReaderChecks {
    /// The fixture is synthetic. These checks exercise the real component, TextKit attachment,
    /// pasteboard writer, scroll responder and rasterizer rather than an alternate renderer.
    @MainActor
    static func nativeMathCopyChecks() async throws {
        let evidence = ProcessInfo.processInfo.environment["LYRA_READER_MATH_EVIDENCE_DIR"].map { URL(fileURLWithPath: $0) }
        if let evidence { try FileManager.default.createDirectory(at: evidence, withIntermediateDirectories: true) }
        func save(_ data: Data, _ name: String) throws {
            if let evidence { try data.write(to: evidence.appendingPathComponent(name)) }
        }
        func descendants<T: NSView>(_ root: NSView, as type: T.Type) -> [T] {
            (root as? T).map { [$0] } ?? root.subviews.flatMap { descendants($0, as: type) }
        }
        func png(_ view: NSView, _ name: String) throws {
            guard let bitmap = view.bitmapImageRepForCachingDisplay(in: view.bounds) else { fail("Native math capture allocation failed") }
            view.cacheDisplay(in: view.bounds, to: bitmap)
            guard let data = bitmap.representation(using: .png, properties: [:]) else { fail("Native math PNG encoding failed") }
            try save(data, name)
        }
        func capture(_ view: NSView, _ name: String, appearance: NSAppearance) throws {
            var result: Result<Void, Error> = .success(())
            appearance.performAsCurrentDrawingAppearance { result = Result { try png(view, name) } }
            try result.get()
        }
        func colorSamples(_ image: CGImage, expected: NSColor) -> (matches: Int, minimum: CGFloat) {
            // Match the existing mathInkIsolationChecks measurement: convert through a
            // concrete sRGB bitmap, rather than treating a display-profile pixel as sRGB.
            guard let space = CGColorSpace(name: CGColorSpace.sRGB),
                  let context = CGContext(data: nil, width: image.width, height: image.height,
                    bitsPerComponent: 8, bytesPerRow: 0, space: space,
                    bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { fail("The formula color measurement could not be allocated") }
            context.draw(image, in: CGRect(x: 0, y: 0, width: image.width, height: image.height))
            guard let data = context.data else { fail("The formula color measurement has no pixels") }
            let bytes = data.assumingMemoryBound(to: UInt8.self)
            var count = 0, minimum = CGFloat.infinity
            for y in 0..<image.height { for x in 0..<image.width {
                let offset = y * context.bytesPerRow + x * 4
                let alpha = CGFloat(bytes[offset + 3]) / 255
                guard alpha > 0.1 else { continue }
                let difference = abs(CGFloat(bytes[offset]) / 255 / alpha - expected.redComponent)
                    + abs(CGFloat(bytes[offset + 1]) / 255 / alpha - expected.greenComponent)
                    + abs(CGFloat(bytes[offset + 2]) / 255 / alpha - expected.blueComponent)
                minimum = min(minimum, difference)
                if difference < 0.1 { count += 1 }
            } }
            return (count, minimum)
        }

        let application = NSApplication.shared
        let previousPolicy = application.activationPolicy()
        _ = application.setActivationPolicy(.regular)
        defer {
            _ = application.setActivationPolicy(previousPolicy)
            require(application.activationPolicy() == previousPolicy, "the math fixture restores the application's activation policy")
        }
        let terminationObserver = NotificationCenter.default.addObserver(
            forName: NSApplication.willTerminateNotification, object: application, queue: nil
        ) { _ in print("OBSERVED: native check application will terminate") }
        defer { NotificationCenter.default.removeObserver(terminationObserver) }
        func pumpNativeEvents() {
            let deadline = Date(timeIntervalSinceNow: 0.05)
            while let event = application.nextEvent(matching: .any, until: deadline, inMode: .default, dequeue: true) {
                application.sendEvent(event)
                if Date() >= deadline { break }
            }
        }
        let oldAppearance = application.appearance
        defer { application.appearance = oldAppearance }
        var clipboard: [[String: String]] = []
        let source = " \\frac{x_i^2}{y} "
        let other = "\\alpha + \\beta"
        let inline = ReaderMarkdownInlineText(
            inlines: [.text("中文🙂 before "), .math(source), .text(" between "), .math(other), .text(" after\u{fffc}")],
            pageCount: 3, fontSize: 13, onJump: { _ in })
        let inlineHost = NSHostingView(rootView: inline.frame(width: 620))
        inlineHost.frame = CGRect(x: 0, y: 0, width: 620, height: 160)
        let inlineWindow = NSWindow(contentRect: inlineHost.frame, styleMask: [.titled], backing: .buffered, defer: false)
        inlineWindow.isReleasedWhenClosed = false
        inlineWindow.contentView = inlineHost
        inlineWindow.makeKeyAndOrderFront(nil)
        defer { inlineWindow.close() }
        try await Task.sleep(for: .milliseconds(80))
        inlineHost.layoutSubtreeIfNeeded()
        guard let text = descendants(inlineHost, as: NSTextView.self).first else { fail("The production inline component has no TextKit view") }
        let board = NSPasteboard.withUniqueName()
        defer { board.releaseGlobally() }
        let full = NSRange(location: 0, length: (text.string as NSString).length)
        text.setSelectedRange(full)
        guard let plainType = text.writablePasteboardTypes.first(where: {
            $0 == .string || $0.rawValue == "NSStringPboardType"
        }) else { fail("AppKit's normal copy types have no plain string representation") }
        func copy(_ range: NSRange, expected: String, name: String) throws {
            text.setSelectedRange(range)
            board.declareTypes([plainType], owner: nil)
            require(text.writeSelection(to: board, type: plainType), "the native string pasteboard writer succeeds")
            let actual = board.string(forType: .string)
            clipboard.append(["case": name, "expected": expected, "actual": actual ?? "nil"])
            try save(JSONSerialization.data(withJSONObject: clipboard, options: [.prettyPrinted, .sortedKeys]), "clipboard-attempts.json")
            require(actual == expected, "\(name) copies exact text and original LaTeX: \(actual ?? "nil")")
        }
        let firstMath = (text.string as NSString).range(of: "\u{fffc}")
        try copy(full, expected: "中文🙂 before $\(source)$ between $\(other)$ after\u{fffc}", name: "unicode-multiple-and-literal")
        board.clearContents()
        require(text.writeSelection(to: board, types: text.writablePasteboardTypes),
                "AppKit's complete copy pipeline writes its normal representations")
        let completeCopy = board.string(forType: .string)
        try save(JSONSerialization.data(withJSONObject: ["types": text.writablePasteboardTypes.map(\.rawValue), "string": completeCopy ?? "nil"], options: [.prettyPrinted, .sortedKeys]), "complete-copy.json")
        require(completeCopy == "中文🙂 before $\(source)$ between $\(other)$ after\u{fffc}",
                "the standard multi-format copy pipeline preserves the formula source: \(completeCopy ?? "nil")")
        guard let richType = text.writablePasteboardTypes.first(where: {
            $0 == .rtfd || $0.rawValue == "NeXT RTFD pasteboard type"
        }) else { fail("The normal AppKit copy types have no rich attachment representation") }
        guard let rich = board.data(forType: richType),
              let decoded = NSAttributedString(rtfd: rich, documentAttributes: nil) else { fail("The native rich representation is not RTFD") }
        var attachments: [NSTextAttachment] = []
        decoded.enumerateAttribute(.attachment, in: NSRange(location: 0, length: decoded.length)) { value, _, _ in
            if let attachment = value as? NSTextAttachment { attachments.append(attachment) }
        }
        require(attachments.count == 2, "RTFD retains both rendered formula attachments")
        for (index, attachment) in attachments.enumerated() {
            guard let image = attachment.image ?? (attachment.attachmentCell as? NSTextAttachmentCell)?.image,
                  let cg = image.cgImage(forProposedRect: nil, context: nil, hints: nil),
                  cg.width > 0, cg.height > 0 else { fail("The decoded rich formula has no actual image") }
            let bitmap = NSBitmapImageRep(cgImage: cg)
            guard let bytes = bitmap.representation(using: .png, properties: [:]) else { fail("The decoded rich formula image cannot be encoded") }
            try save(bytes, "rich-formula-\(index).png")
        }
        try save(rich, "inline-copy.rtfd")
        try copy(firstMath, expected: "$\(source)$", name: "single-formula-original-whitespace")
        try copy(NSRange(location: 0, length: firstMath.location), expected: "中文🙂 before ", name: "selection-ending-before-formula")
        try copy(NSRange(location: firstMath.location + 1, length: 9), expected: " between ", name: "selection-starting-after-formula")
        let plainAttachment = NSTextAttachment()
        let appended = NSAttributedString(attachment: plainAttachment)
        text.textStorage?.append(appended)
        try copy(NSRange(location: full.length, length: 1), expected: "\u{fffc}", name: "unrelated-attachment")
        require(!text.isEditable && text.isSelectable, "copy leaves the answer read-only and selectable")
        guard case .success(let exact) = ReaderMathRenderer.render(source),
              case .success(let cached) = ReaderMathRenderer.render(source) else { fail("The copy fixture must render") }
        require(exact.source == source && cached.source == source, "fresh and cached images report exact untrimmed source")
        inlineWindow.orderOut(nil)

        func render(_ expression: String) throws -> ReaderMathImage {
            let result = try ReaderMathRenderer.render(expression, fontSize: 17, display: true, ink: .black).get()
            require(result.source == expression, "styled mathematics preserves the original LaTeX")
            return result
        }
        let sigma = try render(#"\boldsymbol{\Sigma}_i"#)
        let literal = try render(#"\mathbf{Σ}_i"#)
        require(sigma.image.tiffRepresentation == literal.image.tiffRepresentation,
                "a bold Greek command draws the same glyph as its Unicode form")
        let value = try render(#"25\%"#)
        let boxed = try render(#"\boxed{25\%}"#)
        require(boxed.size.width > value.size.width && boxed.size.height > value.size.height,
                "a boxed percentage has room for its border")
        let term = try render(#"\bar{\mathbf{v}}_i\bar{\mathbf{v}}_i^\top"#)
        let annotated = try render(#"\underbrace{\bar{\mathbf{v}}_i\bar{\mathbf{v}}_i^{\top}}_{\text{方向分量}}"#)
        require(annotated.descent > term.descent + 12 && annotated.ascent == term.ascent,
                "the brace and its caption extend below the term")
        for (name, expression) in [
            ("boxed", #"\text{Test score}=\frac{1+2}{12}\times100\%=\boxed{25\%}"#),
            ("underbrace", #"\boldsymbol{\Sigma}_i=\underbrace{\sigma_i^2\bar{\mathbf{v}}_i\bar{\mathbf{v}}_i^\top}_{\text{方向分量}}+\underbrace{\sigma_0^2\mathbf{I}}_{\text{基础分量}}"#),
            ("bold-matrix", #"\boldsymbol{\Sigma}_i=\begin{bmatrix}\sigma_0^2&0\\0&\sigma_1^2\end{bmatrix}"#)
        ] {
            let result = try render(expression)
            if let data = result.image.tiffRepresentation, let bitmap = NSBitmapImageRep(data: data),
               let png = bitmap.representation(using: .png, properties: [:]) { try save(png, "raster-\(name).png") }
        }

        // Inspect actual glyph ink, independent of MathBox metrics: the first and last
        // disconnected column groups are delimiters, the middle groups are matrix cells.
        let matrices = [
            ("bmatrix", #"\begin{bmatrix}I&I\\I&I\end{bmatrix}"#),
            ("parentheses", #"\left(\begin{matrix}I&I\\I&I\\I&I\end{matrix}\right)"#),
            ("asymmetric-fraction", #"\left[\frac{I}{\frac{I}{I}}\right]"#)
        ]
        var rasterResults: [[String: Any]] = []
        for (name, expression) in matrices {
            guard case .success(let rendered) = ReaderMathRenderer.render(expression, fontSize: 17, display: true, ink: .black),
                  let cg = rendered.image.cgImage(forProposedRect: nil, context: nil, hints: nil) else { fail("The delimiter fixture must rasterize") }
            let bitmap = NSBitmapImageRep(cgImage: cg)
            try save(Data(expression.utf8), "raster-\(name)-source.tex")
            if let data = bitmap.representation(using: .png, properties: [:]) { try save(data, "raster-\(name).png") }
            var groups: [(left: Int, right: Int, top: Int, bottom: Int)] = []
            var active = false
            for x in 0..<bitmap.pixelsWide {
                let ys = (0..<bitmap.pixelsHigh).filter { (bitmap.colorAt(x: x, y: $0)?.alphaComponent ?? 0) > 0.4 }
                if let top = ys.first, let bottom = ys.last {
                    if active {
                        let i = groups.count - 1
                        groups[i].right = x; groups[i].top = min(groups[i].top, top); groups[i].bottom = max(groups[i].bottom, bottom)
                    } else { groups.append((x, x, top, bottom)); active = true }
                } else { active = false }
            }
            require(groups.count >= 3, "delimiter raster has separate ink columns")
            let body = groups.dropFirst().dropLast()
            let top = body.map(\.top).min()!, bottom = body.map(\.bottom).max()!
            for delimiter in [groups.first!, groups.last!] {
                require(delimiter.top <= top + 1 && delimiter.bottom >= bottom - 1,
                        "\(name) delimiter ink encloses every row and fraction: \(delimiter.top)...\(delimiter.bottom) vs \(top)...\(bottom)")
            }
            rasterResults.append(["case": name, "body_top": top, "body_bottom": bottom,
                "left_top": groups.first!.top, "left_bottom": groups.first!.bottom,
                "right_top": groups.last!.top, "right_bottom": groups.last!.bottom])
        }

        // The outer bar is the only stroke spanning half this fixture. In its right
        // half the next ink must be the cube-root index, separated by clear pixels.
        let nestedRoot = #"\sqrt{x^2+\sqrt[3]{y}}"#
        for (mode, size, display) in [("display", 17.0, true), ("inline", 13.0 * 0.96, false)] {
            guard case .success(let rendered) = ReaderMathRenderer.render(nestedRoot, fontSize: size, display: display, ink: .black),
                  let cg = rendered.image.cgImage(forProposedRect: nil, context: nil, hints: nil) else {
                fail("The nested radical fixture must rasterize")
            }
            let bitmap = NSBitmapImageRep(cgImage: cg)
            if let data = bitmap.representation(using: .png, properties: [:]) {
                try save(data, "raster-nested-root-\(mode).png")
            }
            var barBottom: Int?
            var indexTop: Int?
            for y in 0..<bitmap.pixelsHigh {
                var run = 0, longest = 0, rightmost = -1
                for x in 0..<bitmap.pixelsWide {
                    if (bitmap.colorAt(x: x, y: y)?.alphaComponent ?? 0) > 0.35 {
                        run += 1
                        longest = max(longest, run)
                        rightmost = x
                    } else { run = 0 }
                }
                if longest > bitmap.pixelsWide / 2 { barBottom = y }
                else if indexTop == nil, rightmost >= bitmap.pixelsWide / 2 { indexTop = y }
            }
            guard let barBottom, let indexTop else {
                fail("The nested radical needs both a bar and a radicand")
            }
            require(indexTop > barBottom + 1,
                    "\(mode) outer radical bar clears the root index (bar bottom \(barBottom), index top \(indexTop))")
        }

        // A multi-digit index extends left of the radical. Its first digit needs
        // visible ink and a clear margin even with a tall fraction under the bar.
        guard case .success(let wide) = ReaderMathRenderer.render(#"\sqrt[12345]{\frac{a}{b}}"#, fontSize: 17, display: true, ink: .black),
              let wideImage = wide.image.cgImage(forProposedRect: nil, context: nil, hints: nil) else {
            fail("The wide root index must rasterize")
        }
        let wideBitmap = NSBitmapImageRep(cgImage: wideImage)
        if let data = wideBitmap.representation(using: .png, properties: [:]) {
            try save(data, "raster-wide-root.png")
        }
        let leadingInk = (0..<wideBitmap.pixelsHigh / 2).flatMap { y in
            (0..<wideBitmap.pixelsWide / 4).compactMap { x -> (Int, Int)? in
                (wideBitmap.colorAt(x: x, y: y)?.alphaComponent ?? 0) > 0.35 ? (x, y) : nil
            }
        }
        require(!leadingInk.isEmpty && leadingInk.allSatisfy { $0.0 > 0 && $0.1 > 0 },
                "the wide root index is visible inside the top and leading edges")

        // Both native scrollbar preferences keep the full image above the bar. Non-finite
        // SwiftUI proposals mean "unspecified", while zero remains a valid collapsed width.
        let longSource = (0..<24).map { "x_{\($0)}^2" }.joined(separator: "+")
        guard case .success(let longImage) = ReaderMathRenderer.render(longSource, fontSize: 17, display: true, ink: .black) else {
            fail("The horizontal viewport fixture must render")
        }
        let viewport = ReaderMathScrollView()
        viewport.update(image: longImage.image, source: longSource)
        for width: CGFloat? in [nil, .infinity, -.infinity, .nan, 0, -10, 320] {
            let size = viewport.fittingSize(for: width)
            require(size.width.isFinite && size.height.isFinite && size.width >= 0 && size.height >= 0,
                    "unbounded and collapsed proposals produce finite nonnegative layout")
        }
        let viewportWindow = NSWindow(contentRect: CGRect(x: 0, y: 0, width: 320, height: 200), styleMask: [.titled], backing: .buffered, defer: false)
        viewportWindow.isReleasedWhenClosed = false
        viewportWindow.contentView = viewport
        viewportWindow.makeKeyAndOrderFront(nil)
        for style: NSScroller.Style in [.overlay, .legacy] {
            viewport.scrollerStyle = style
            viewportWindow.setContentSize(viewport.fittingSize(for: 320))
            viewport.tile()
            require(viewport.contentView.bounds.height >= longImage.size.height + 3,
                    "both scrollbar styles leave every image row visible")
            require(viewport.documentView!.bounds.height <= viewport.contentView.bounds.height + 0.5,
                    "legacy scrollbar thickness cannot create hidden vertical overflow")
            require(viewport.contentView.bounds.minY == 0, "scrollbar layout keeps the vertical origin stable")
            try png(viewport, style == .legacy ? "viewport-legacy.png" : "viewport-overlay.png")
        }
        viewportWindow.close()

        let cases: [(String, String)] = [
            ("inline-scripts", "Before $x_i^2 + E=mc^2$ after, with baseline text."),
            ("nested-fraction", "$$\n\\frac{1+\\frac{a}{b}}{1+\\frac{c}{d}}\n$$"),
            ("roots", "$$\n\\sqrt{x^2+\\sqrt[3]{y}}\n$$"),
            ("sum-integral", "$$\n\\sum_{i=1}^{n} i^2 + \\int_0^1 x^2 \\, dx\n$$"),
            ("cases-aligned", "$$\nf(x)=\\begin{cases}x^2 & x>0 \\\\ -x & x\\leq 0\\end{cases}\n$$\n\n$$\n\\begin{aligned}a&=b+c\\\\d&=e-f\\end{aligned}\n$$"),
            ("matrix-delimiters", "$$\n\\left(\\begin{matrix}a&b\\\\c&d\\end{matrix}\\right) + \\begin{bmatrix}1&0\\\\0&1\\end{bmatrix}\n$$"),
            ("greek-unicode-cjk", "中文前文 $\\alpha + \\beta = \\gamma$ 中文后文。Greek α β γ, café 🙂.\n\n$$\n\\Omega + \\pi + \\theta\n$$"),
            ("long-line", "$$\n" + (0..<24).map { "x_{\($0)}^2" }.joined(separator: "+") + "\n$$"),
            ("malformed-fallback", "Malformed source must stay visible.\n\n$$\n\\frac{a}{\n$$\n\nUnsupported command: $\\unknown{x}$.")
        ]
        try save(JSONSerialization.data(withJSONObject: cases.map { ["id": $0.0, "markdown": $0.1] }, options: [.prettyPrinted, .sortedKeys]), "cases.json")
        var captures: [[String: Any]] = []
        for (id, markdown) in cases {
            for width in [320, 720] { for dark in [false, true] { for notes in [false, true] {
                let appearance = NSAppearance(named: dark ? .darkAqua : .aqua)!
                NSApp.appearance = appearance
                let content: AnyView = notes
                    ? AnyView(AIReadingSummaryContent(text: markdown, pageCount: 3, pages: [1, 2, 3], onJump: { _ in }))
                    : AnyView(AIAnswerView(text: markdown, pageCount: 3, onJump: { _ in }))
                let host = NSHostingView(rootView: content.padding(16)
                    .frame(width: CGFloat(width), alignment: .topLeading)
                    .background(LyraReaderTheme.panelBg).environment(\.colorScheme, dark ? .dark : .light))
                host.appearance = appearance
                host.frame = CGRect(x: 0, y: 0, width: width, height: 240)
                let window = NSWindow(contentRect: host.frame, styleMask: [.titled, .closable, .resizable], backing: .buffered, defer: false)
                window.isReleasedWhenClosed = false
                window.appearance = appearance
                window.contentView = host
                window.makeKeyAndOrderFront(nil)
                try await Task.sleep(for: .milliseconds(60))
                host.layoutSubtreeIfNeeded()
                let height = max(160, min(700, ceil(host.fittingSize.height)))
                window.setContentSize(CGSize(width: CGFloat(width), height: height))
                host.layoutSubtreeIfNeeded()
                let name = "\(id)-\(width)-\(dark ? "dark" : "light")-\(notes ? "notes" : "answer")"
                try capture(host, name + ".png", appearance: appearance)
                require(abs(host.frame.width - CGFloat(width)) < 1, "the native host keeps the requested narrow width")
                let scrolls = descendants(host, as: ReaderMathScrollView.self)
                if id == "malformed-fallback" {
                    for paragraph in descendants(host, as: NSTextView.self) where paragraph.string.contains("\\unknown") || paragraph.string.contains("\\frac") {
                        paragraph.setSelectedRange(NSRange(location: 0, length: (paragraph.string as NSString).length))
                        board.clearContents()
                        require(paragraph.writeSelection(to: board, types: paragraph.writablePasteboardTypes), "fallback uses the normal native copy pipeline")
                        require(board.string(forType: .string) == paragraph.string, "unsupported or malformed formulas retain the exact visible source when copied")
                    }
                }
                if id == "long-line" {
                    guard let scroll = scrolls.first else { fail("The display formula has no native horizontal viewport") }
                    require(scroll.contentView.bounds.width <= CGFloat(width), "the formula viewport fits the host")
                    if scroll.overflows {
                        require(window.makeFirstResponder(scroll), "the overflowing expression accepts keyboard focus")
                        func key(_ code: UInt16, shift: Bool = false) {
                            let event = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: shift ? [.shift] : [], timestamp: 0,
                                windowNumber: window.windowNumber, context: nil, characters: "", charactersIgnoringModifiers: "", isARepeat: false, keyCode: code)!
                            scroll.keyDown(with: event)
                        }
                        key(119)
                        let end = scroll.contentView.bounds.minX
                        require(end > 1 && abs(scroll.documentVisibleRect.maxX - scroll.documentView!.bounds.maxX) < 1,
                                "End exposes the final formula pixels")
                        try capture(host, name + "-end.png", appearance: appearance)
                        key(123)
                        require(scroll.contentView.bounds.minX < end, "Left moves back through the expression")
                        key(115)
                        require(scroll.contentView.bounds.minX == 0, "Home restores the expression's beginning")
                        key(124)
                        require(scroll.contentView.bounds.minX > 0, "Right moves into the overflowing expression")
                    }
                }
                captures.append(["case": id, "width_pt": width, "theme": dark ? "dark" : "light", "component": notes ? "notes" : "answer",
                    "host_width_pt": host.frame.width, "backing_scale": window.backingScaleFactor, "png": name + ".png",
                    "horizontal_viewports": scrolls.count, "overflowing_viewports": scrolls.filter(\.overflows).count])
                window.close()
            } } }
        }
        try save(JSONSerialization.data(withJSONObject: captures, options: [.prettyPrinted, .sortedKeys]), "component-captures.json")

        // Natural native focus order: no nextKeyView assignments and no global keyboard
        // preference changes. Real window key events traverse controls around the component.
        let transcript = NSScrollView(frame: CGRect(x: 0, y: 50, width: 360, height: 300))
        transcript.hasVerticalScroller = true
        let transcriptDocument = NSView(frame: CGRect(x: 0, y: 0, width: 345, height: 1200))
        transcript.documentView = transcriptDocument
        let viewportFixture = NativeMathViewportFixture()
        let keyboardHost = NSHostingView(rootView: NativeMathViewportView(fixture: viewportFixture, source: longSource))
        keyboardHost.frame = CGRect(x: 0, y: 600, width: 320, height: 160)
        transcriptDocument.addSubview(keyboardHost)
        let before = NSTextField(frame: CGRect(x: 0, y: 380, width: 320, height: 24))
        let after = NSTextField(frame: CGRect(x: 0, y: 10, width: 320, height: 24))
        before.stringValue = "Before formula"; after.stringValue = "After formula"
        let keyboardRoot = NSView(frame: CGRect(x: 0, y: 0, width: 380, height: 430))
        keyboardRoot.addSubview(before); keyboardRoot.addSubview(transcript); keyboardRoot.addSubview(after)
        let keyboardWindow = NSWindow(contentRect: keyboardRoot.frame, styleMask: [.titled], backing: .buffered, defer: false)
        keyboardWindow.isReleasedWhenClosed = false
        keyboardWindow.contentView = keyboardRoot
        keyboardWindow.makeKeyAndOrderFront(nil)
        application.activate(ignoringOtherApps: true)
        transcript.contentView.scroll(to: CGPoint(x: 0, y: 530))
        transcript.reflectScrolledClipView(transcript.contentView)
        try await Task.sleep(for: .milliseconds(80))
        pumpNativeEvents()
        keyboardWindow.makeKey()
        keyboardHost.layoutSubtreeIfNeeded()
        guard let keyboardMath = descendants(keyboardHost, as: ReaderMathScrollView.self).first else { fail("The transcript has no math viewport") }
        keyboardWindow.recalculateKeyViewLoop()
        require(keyboardWindow.makeFirstResponder(before), "the preceding native control accepts focus")
        func tab(_ shift: Bool = false) {
            let event = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: shift ? [.shift] : [], timestamp: 0,
                windowNumber: keyboardWindow.windowNumber, context: nil, characters: shift ? "\u{19}" : "\t",
                charactersIgnoringModifiers: shift ? "\u{19}" : "\t", isARepeat: false, keyCode: 48)!
            keyboardWindow.sendEvent(event)
        }
        tab()
        try save(JSONSerialization.data(withJSONObject: ["window_is_key": keyboardWindow.isKeyWindow,
            "math_accepts_focus": keyboardMath.acceptsFirstResponder, "math_can_become_key": keyboardMath.canBecomeKeyView,
            "actual_responder": keyboardWindow.firstResponder.map { String(describing: type(of: $0)) } ?? "nil",
            "before_next_key": before.nextValidKeyView.map { String(describing: type(of: $0)) } ?? "nil",
            "math_next_key": keyboardMath.nextValidKeyView.map { String(describing: type(of: $0)) } ?? "nil"], options: [.prettyPrinted, .sortedKeys]), "natural-focus-attempt.json")
        require(keyboardWindow.firstResponder === keyboardMath, "natural Tab enters the overflowing formula")
        tab()
        require(after.currentEditor() === keyboardWindow.firstResponder, "natural Tab leaves the formula for the following control")
        tab(true)
        try save(JSONSerialization.data(withJSONObject: ["actual_responder": keyboardWindow.firstResponder.map { String(describing: type(of: $0)) } ?? "nil",
            "after_previous_key": after.previousValidKeyView.map { String(describing: type(of: $0)) } ?? "nil",
            "after_editor": after.currentEditor() != nil,
            "before_editor": before.currentEditor() != nil, "math_overflows": keyboardMath.overflows,
            "math_can_become_key": keyboardMath.canBecomeKeyView], options: [.prettyPrinted, .sortedKeys]), "natural-reverse-focus-attempt.json")
        require(keyboardWindow.firstResponder === keyboardMath, "natural Shift-Tab returns to the formula")
        tab(true)
        require(before.currentEditor() === keyboardWindow.firstResponder, "natural Shift-Tab leaves the formula for the preceding control")
        tab()
        require(keyboardWindow.firstResponder === keyboardMath, "natural Tab can reenter before a resize")
        func resizeTranscript(to width: CGFloat) {
            viewportFixture.width = width
            keyboardHost.setFrameSize(CGSize(width: width, height: 160))
            transcriptDocument.setFrameSize(CGSize(width: width + 25, height: 1200))
            transcript.setFrameSize(CGSize(width: width + 40, height: 300))
            keyboardWindow.setContentSize(CGSize(width: width + 60, height: 430))
        }
        resizeTranscript(to: longImage.size.width + 20)
        try await Task.sleep(for: .milliseconds(80))
        keyboardHost.layoutSubtreeIfNeeded()
        require(!keyboardMath.overflows && keyboardWindow.firstResponder === keyboardMath,
                "widening the same host makes the focused formula fit")
        tab()
        require(after.currentEditor() === keyboardWindow.firstResponder, "Tab exits existing focus after the formula stops overflowing")
        resizeTranscript(to: 320)
        try await Task.sleep(for: .milliseconds(80))
        keyboardHost.layoutSubtreeIfNeeded()
        transcript.contentView.scroll(to: CGPoint(x: 0, y: 530))
        transcript.reflectScrolledClipView(transcript.contentView)
        let oldVerticalOrigin = transcript.contentView.bounds.minY
        guard let wheel = CGEvent(scrollWheelEvent2Source: nil, units: .pixel, wheelCount: 2, wheel1: -120, wheel2: 0, wheel3: 0),
              let wheelEvent = NSEvent(cgEvent: wheel) else { fail("The native vertical wheel fixture could not be created") }
        keyboardMath.scrollWheel(with: wheelEvent)
        try await Task.sleep(for: .milliseconds(100))
        try save(JSONSerialization.data(withJSONObject: ["outer_before": oldVerticalOrigin,
            "outer_after": transcript.contentView.bounds.minY, "wheel_delta_y": wheelEvent.scrollingDeltaY,
            "inner_x": keyboardMath.contentView.bounds.minX, "inner_y": keyboardMath.contentView.bounds.minY], options: [.prettyPrinted, .sortedKeys]), "wheel-attempt.json")
        require(abs(transcript.contentView.bounds.minY - oldVerticalOrigin) > 1,
                "a vertical wheel event over the formula scrolls its outer transcript: \(oldVerticalOrigin) -> \(transcript.contentView.bounds.minY)")
        require(keyboardMath.contentView.bounds.minY == 0, "vertical wheel chaining does not drift the formula vertically")
        try save(JSONSerialization.data(withJSONObject: ["tab_chain": "before -> formula -> after -> formula -> before",
            "outer_origin_before": oldVerticalOrigin, "outer_origin_after": transcript.contentView.bounds.minY,
            "wheel_delta_y": wheelEvent.scrollingDeltaY], options: [.prettyPrinted, .sortedKeys]), "native-interactions.json")
        keyboardWindow.close()

        // Reuse the very same host while the application appearance stays light. This catches
        // stale raster cache keys and baked ink that independent light/dark hosts would miss.
        print("BEGIN: live inline and display appearance checks")
        NSApp.appearance = NSAppearance(named: .aqua)
        for themed in [false, true] {
            print("BEGIN: build live theme host \(themed)")
            let fixture = NativeMathAppearanceFixture()
            let host = NSHostingView(rootView: NativeMathAppearanceView(fixture: fixture, themed: themed))
            print("BEGIN: show live theme host \(themed)")
            host.frame = CGRect(x: 0, y: 0, width: 320, height: 160)
            let window = NSWindow(contentRect: host.frame, styleMask: [.titled], backing: .buffered, defer: false)
            window.isReleasedWhenClosed = false
            window.contentView = host
            window.makeKeyAndOrderFront(nil)
            for (index, dark) in [false, true, false].enumerated() {
                print("BEGIN: live theme \(themed) \(index) \(dark)")
                let appearance = NSAppearance(named: dark ? .darkAqua : .aqua)!
                fixture.dark = dark
                host.appearance = appearance
                try await Task.sleep(for: .milliseconds(80))
                host.layoutSubtreeIfNeeded()
                guard let scroll = descendants(host, as: ReaderMathScrollView.self).first,
                      let canvas = scroll.documentView,
                      let bitmap = canvas.bitmapImageRepForCachingDisplay(in: canvas.bounds) else {
                    fail("The live appearance fixture has no native formula canvas")
                }
                var expected = NSColor.black
                appearance.performAsCurrentDrawingAppearance {
                    canvas.cacheDisplay(in: canvas.bounds, to: bitmap)
                    expected = (themed ? LyraReaderTheme.textPrimaryColor : .labelColor).usingColorSpace(.sRGB)!
                }
                guard let canvasCG = bitmap.cgImage else { fail("The live formula canvas has no image") }
                let samples = colorSamples(canvasCG, expected: expected)
                let matchingPixels = samples.matches, minimumDifference = samples.minimum
                if let data = bitmap.representation(using: .png, properties: [:]) {
                    try save(data, "live-canvas-\(themed ? "lyra" : "system")-\(index)-\(dark ? "dark" : "light").png")
                }
                try save(JSONSerialization.data(withJSONObject: ["matching_pixels": matchingPixels,
                    "minimum_rgb_difference": minimumDifference.isFinite ? minimumDifference : -1,
                    "expected_rgba": [expected.redComponent, expected.greenComponent, expected.blueComponent, expected.alphaComponent]], options: [.prettyPrinted, .sortedKeys]),
                    "live-color-\(themed ? "lyra" : "system")-\(index).json")
                require(matchingPixels > 10, "the same host rerasterizes correct formula ink for light-dark-light")
                guard let paragraph = descendants(host, as: NSTextView.self).first,
                      let storage = paragraph.textStorage else { fail("The live appearance fixture has no inline paragraph") }
                let inlineRange = (paragraph.string as NSString).range(of: "\u{fffc}")
                guard inlineRange.location != NSNotFound,
                      let attachment = storage.attribute(.attachment, at: inlineRange.location, effectiveRange: nil) as? NSTextAttachment,
                      let inlineCG = attachment.image?.cgImage(forProposedRect: nil, context: nil, hints: nil) else {
                    fail("The live inline formula has no native image")
                }
                let inlineBitmap = NSBitmapImageRep(cgImage: inlineCG)
                let inlineSamples = colorSamples(inlineCG, expected: expected)
                if let bytes = inlineBitmap.representation(using: .png, properties: [:]) {
                    try save(bytes, "live-inline-\(themed ? "lyra" : "system")-\(index)-\(dark ? "dark" : "light").png")
                }
                try save(JSONSerialization.data(withJSONObject: ["matching_pixels": inlineSamples.matches,
                    "minimum_rgb_difference": inlineSamples.minimum.isFinite ? inlineSamples.minimum : -1], options: [.prettyPrinted, .sortedKeys]),
                    "live-inline-color-\(themed ? "lyra" : "system")-\(index).json")
                require(inlineSamples.matches > 5, "the same host updates inline formula cache ink for light-dark-light")
                try capture(host, "live-theme-\(themed ? "lyra" : "system")-\(index)-\(dark ? "dark" : "light").png", appearance: appearance)
            }
            window.close()
        }

        try save(JSONSerialization.data(withJSONObject: ["clipboard": clipboard, "rasters": rasterResults, "captures": captures], options: [.prettyPrinted, .sortedKeys]), "results.json")
        print("Native math and copy checks passed: 72 component captures, exact source copy, RTFD, raster bounds and horizontal keyboard navigation")
    }
}

@MainActor
private final class NativeMathAppearanceFixture: ObservableObject {
    @Published var dark = false
}

private struct NativeMathAppearanceView: View {
    @ObservedObject var fixture: NativeMathAppearanceFixture
    let themed: Bool
    var body: some View {
        AIAnswerView(text: "Inline $x_i^2$.\n\n$$\n\\frac{a}{b} + x_i^2\n$$", pageCount: 3, onJump: { _ in })
            .environment(\.readerMarkdownTypography, themed ? .assistant : .standard)
            .padding(12)
            .background(LyraReaderTheme.panelBg)
            .environment(\.colorScheme, fixture.dark ? .dark : .light)
    }
}

@MainActor
private final class NativeMathViewportFixture: ObservableObject {
    @Published var width: CGFloat = 320
}

private struct NativeMathViewportView: View {
    @ObservedObject var fixture: NativeMathViewportFixture
    let source: String
    var body: some View {
        AIAnswerView(text: "$$\n" + source + "\n$$", pageCount: 3, onJump: { _ in })
            .frame(width: fixture.width)
    }
}

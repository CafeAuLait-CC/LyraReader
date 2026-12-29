import AppKit
import Combine
import CoreGraphics
import Foundation
import UniformTypeIdentifiers

/// Region conversations live in the document cache, never in the source PDF.
extension AppState {
    // MARK: - Identity and availability

    public var regionDocumentKey: String? {
        guard let document else { return nil }
        let url = translationDocumentURL ?? document.url
        if let url {
            return externalDocumentWatch?.identity.nonEmpty
                ?? DocumentEditCache.documentIdentity(for: url)
                ?? document.documentId.nonEmpty
                ?? url.standardizedFileURL.path
        }
        return document.documentId.nonEmpty ?? document.id.uuidString
    }

    public var currentRegionHistory: [AIRegionHistoryEntry] {
        guard let key = regionDocumentKey else { return [] }
        var entries = regionHistory[key] ?? []
        for card in regionCards where card.documentKey == key {
            if let entry = card.historyEntry {
                entries.removeAll { $0.id == entry.id }; entries.append(entry)
            }
        }
        return entries
    }

    /// Why the toolbar's region button is unavailable, or nil when it can arm.
    public var regionSelectionUnavailableReason: String? {
        guard document != nil else { return "Open a PDF first." }
        if pageOverviewVisible { return "Close page overview first." }
        if contentEditEnabled { return "Region questions are unavailable while Edit PDF is on. Leave page editing first." }
        if annotationTool != .select {
            return "Region questions need the pointer. Leave the annotation or drawing tool first."
        }
        if pageEditBusy || contentCommandInFlight {
            return "A document change is in progress. Try again when it finishes."
        }
        if isRestoringDocument { return "The document is still opening." }
        if editingAnnotationID != nil {
            return "Finish editing the note or text box first."
        }
        if contentTextEditing {
            return "Finish editing the page text first."
        }
        if regionCaptureInFlight { return "A region is already being captured." }
        return nil
    }

    public var canArmRegionSelection: Bool {
        regionSelectionUnavailableReason == nil
    }

    public var canAskAboutRegion: Bool {
        document != nil && !contentEditEnabled && !pageOverviewVisible
    }

    // MARK: - Arming

    public func toggleRegionSelection() {
        if regionSelectionArmed {
            cancelRegionSelection()
        } else {
            armRegionSelection()
        }
    }

    /// Entry point from the panel: arm the same one-shot tool the toolbar button arms.
    public func bringRegionSelectionForward() {
        armRegionSelection()
    }

    public func armRegionSelection(addingTo card: AIRegionCard? = nil) {
        if let card {
            guard regionCards.contains(where: { $0 === card }), !card.isBusy, !card.notesBusy,
                  card.additionalAttachments.count < 7 else { return }
        }
        if let reason = regionSelectionUnavailableReason {
            regionRefusalMessage = reason
            statusMessage = reason
            return
        }
        regionRefusalMessage = nil
        regionAppendTarget = card
        regionSelectionArmed = true
        installRegionEscapeMonitor()
        statusMessage = "Drag a rectangle over the page to ask about it · Esc cancels"
    }

    /// Escape must cancel the armed tool even when the toolbar button, not the canvas, holds
    /// first responder. The local monitor is removed the moment the tool disarms.
    private func installRegionEscapeMonitor() {
        guard regionEscapeMonitor == nil else { return }
        regionEscapeMonitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) {
            [weak self] event in
            guard let self, event.keyCode == 53 else { return event }
            var consumed = false
            MainActor.assumeIsolated {
                if let session = self.readerSession, session.commandState !== self { return }
                if self.regionSelectionArmed {
                    self.cancelRegionSelection(
                        reason: "Region selection cancelled. Nothing was created."
                    )
                    consumed = true
                }
            }
            return consumed ? nil : event
        }
    }

    private func removeRegionEscapeMonitor() {
        if let regionEscapeMonitor {
            NSEvent.removeMonitor(regionEscapeMonitor)
            self.regionEscapeMonitor = nil
        }
    }

    public func cancelRegionSelection(reason: String? = nil) {
        removeRegionEscapeMonitor()
        regionAppendTarget = nil
        guard regionSelectionArmed else { return }
        regionSelectionArmed = false
        regionStatusMessage = reason
        statusMessage = reason ?? "Region selection cancelled. Nothing was created."
    }

    /// The canvas finished a drag. The selection disarms immediately; capture runs off the main
    /// thread and opens the card only if it produced a real attachment.
    public func handleRegionSelection(page: Int, rect: CGRect) {
        guard regionSelectionArmed else { return }
        removeRegionEscapeMonitor()
        regionSelectionArmed = false
        regionRefusalMessage = nil
        let target = regionAppendTarget
        regionAppendTarget = nil
        let instance = document?.id
        Task { @MainActor [weak self] in
            guard self?.document?.id == instance else { return }
            await self?.createRegionCard(page: page, rect: rect, addingTo: target)
        }
    }

    // MARK: - Capture

    /// Capture and open a card. Public so the native checks can drive the same code path the
    /// canvas does, without synthesising an AppKit mouse event.
    public func createRegionCard(page: Int, rect: CGRect, addingTo target: AIRegionCard? = nil) async {
        guard document != nil, let key = regionDocumentKey else {
            regionRefusalMessage = "Open a PDF first."
            return
        }
        await waitForRegionHistoryWrites()
        guard regionDocumentKey == key, regionHistoryEditable else { return }
        let pageCount = document?.pageCount ?? 0
        guard page >= 0, page < pageCount else {
            regionRefusalMessage = "The selected page is outside this document; nothing was created."
            return
        }
        guard rect.width >= 3, rect.height >= 3 else {
            regionRefusalMessage = "The selected area is empty. Drag a rectangle over the page to ask about it."
            return
        }
        if let refusal = AIRegionLimits.refusal(for: rect, scale: 1, zoom: zoomFactor) {
            regionRefusalMessage = refusal
            statusMessage = refusal
            return
        }
        if let placement = visiblePagePlacements.first(where: { $0.index == page }) {
            let pageRect = CGRect(x: placement.leftPt, y: placement.topPt,
                                  width: placement.widthPt, height: placement.heightPt)
            let clipped = rect.intersection(CGRect(x: 0, y: 0,
                                                   width: placement.widthPt,
                                                   height: placement.heightPt))
            if clipped.isNull || clipped.width < 3 || clipped.height < 3 {
                regionRefusalMessage = "The selection is outside page \(page + 1); nothing was created."
                return
            }
            _ = pageRect
        }
        let captureScale = max(AIRegionLimits.minimumCaptureScale, zoomFactor)
        regionCaptureInFlight = true
        defer { regionCaptureInFlight = false }

        let image: PageImage
        do {
            image = try await engine.rasterizeRegion(
                page: page,
                scale: captureScale,
                xPt: rect.minX,
                yPt: rect.minY,
                widthPt: rect.width,
                heightPt: rect.height,
                transparentBackground: false
            )
        } catch {
            guard regionDocumentKey == key else { return }
            let message = "The region could not be captured: \(error.localizedDescription)"
            regionRefusalMessage = message
            statusMessage = message
            return
        }
        guard regionDocumentKey == key, (document?.pageCount ?? 0) > page else { return }

        let extracted: (text: String, truncated: Bool)
        var textPage: TextPage?
        do {
            textPage = try await engine.textPage(page)
            extracted = try await engine.regionText(
                page: page, rect: rect, limit: AIRegionLimits.maximumTextCharacters)
        } catch {
            // A page with no text layer still has a picture. The request builder refuses only
            // if both are empty or the model is text-only.
            extracted = ("", false)
        }
        guard regionDocumentKey == key else { return }

        if extracted.text.isEmpty, AIRegionText.isBlank(image) {
            let message = "That area is blank: it contains no text, picture or rule. Select a region with content."
            regionRefusalMessage = message
            statusMessage = message
            return
        }
        guard let png = image.contentPNGData() else {
            let message = "The region was captured but could not be encoded as PNG."
            regionRefusalMessage = message
            statusMessage = message
            return
        }
        guard png.count <= AIRegionLimits.maximumPNGBytes else {
            let message = "The region picture is larger than the 8 MiB attachment bound. Select a smaller region."
            regionRefusalMessage = message
            statusMessage = message
            return
        }

        // The tear must not cut a figure or table. Wait for the caption index if it is still on
        // its way, then re-check the document in case the wait spanned a tab switch.
        await awaitFiguresForPlacement()
        guard regionDocumentKey == key else { return }

        let attachment = AIRegionAttachment(
            page: page,
            rect: rect,
            text: extracted.text,
            png: png,
            pixelWidth: image.pixelWidth,
            pixelHeight: image.pixelHeight,
            captureScale: captureScale,
            textTruncated: extracted.truncated
        )
        // Decide where the tear goes while the text layer is in hand. The card starts at its
        // estimate height; if the measured card is taller than the space below the selection,
        // `updateRegionCardHeight` falls back to the page foot explicitly.
        regionRefusalMessage = nil
        if let target {
            guard regionCards.contains(where: { $0 === target }), !target.isBusy, !target.notesBusy,
                  !closingRegionPapers.contains(target.id), target.additionalAttachments.count < 7 else { return }
            target.additionalAttachments.append(attachment)
            persistRegionHistory()
            refreshRegionLayout(preservingScroll: true)
            scrollToRegionCard(target)
            statusMessage = aiReadingLabel("Region added to Interleaf")
            return
        }
        addRegionCard(attachment: attachment, tearPlan: tearPlan(for: attachment, textPage: textPage))
    }

    /// The placement rule's answer for one attachment, with the card's starting gap.
    private func tearPlan(for attachment: AIRegionAttachment, textPage: TextPage?) -> PageTearPlan {
        let size = pageSizePt(forPage: attachment.page)
        guard size.height > 1 else { return PageTearPlan(anchor: .pageFoot) }
        let pageBox = CGRect(x: 0, y: 0, width: size.width, height: size.height)
        let selection = attachment.rect.intersection(pageBox)
        let clipped = selection.isNull ? attachment.rect : selection
        let figuresOnPage = figures.filter { $0.page == attachment.page }
        return PageTearPlacement.plan(
            pageHeightPt: size.height,
            selection: clipped,
            gapPt: AIRegionCard.initialHeightViewPt / max(zoomFactor, 0.01),
            textPage: textPage,
            figures: figuresOnPage,
            selectionHasText: !attachment.text
                .trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
        )
    }

    /// Add a card for an attachment that already exists (the capture, or "ask again here").
    @discardableResult
    private func addRegionCard(
        attachment: AIRegionAttachment,
        tearPlan: PageTearPlan = PageTearPlan(anchor: .pageFoot),
        restoring entry: AIRegionHistoryEntry? = nil
    ) -> AIRegionCard? {
        guard regionHistoryEditable, let key = regionDocumentKey, let context = aiReaderContext else { return nil }
        // One card at a time: starting a new region question closes the previous gap and keeps
        // that conversation in history, exactly like the card's own Done button.
        if !regionCards.isEmpty {
            closeAllRegionCards(
                reason: "A new region question started. The previous conversation moved to Region questions.",
                keepHistory: true
            )
        }
        let assistant = regionAssistantFactory?() ?? AIAssistantModel()
        assistant.attach(
            service: regionChatServiceOverride?() ?? aiChatService,
            context: context
        )
        let card = AIRegionCard(
            id: entry?.id ?? UUID(),
            documentKey: key,
            attachment: attachment,
            assistant: assistant,
            createdAt: entry?.createdAt ?? Date(),
            tearSplitPt: tearPlan.splitPt,
            tearFallbackReason: tearPlan.fallbackReason
        )
        card.regionNumber = entry?.regionNumber ?? ((currentRegionHistory.compactMap(\.regionNumber).max() ?? 0) + 1)
        if let entry { card.restore(entry); card.focusesComposerOnOpen = false }
        card.updateHeight(card.heightViewPt)
        let revealsPaper = beginRegionPaperReveal(card.id)
        regionCards.append(card)
        regionContentObservers[card.id] = card.objectWillChange
            .throttle(for: .milliseconds(750), scheduler: RunLoop.main, latest: true)
            .sink { [weak self] in
                Task { @MainActor in self?.persistRegionHistory() }
            }
        refreshRegionLayout(preservingScroll: true)
        scrollToRegionCard(card)
        if revealsPaper {
            animateRegionPaper(card.id, to: 1) { [weak self, weak card] in
                guard let self, let card else { return }
                self.regionPaperProgress[card.id] = nil
                self.scrollToRegionCard(card)
                self.reloadVisiblePages()
            }
        }
        let fallback = card.tearFallbackReason.map { " · \($0)" } ?? ""
        if attachment.textTruncated {
            regionStatusMessage = "Region question opened · page \(attachment.page + 1) · text truncated to \(attachment.text.count) characters.\(fallback)"
        } else {
            regionStatusMessage = "Region question opened · page \(attachment.page + 1) · \(attachment.pixelLabel) · \(attachment.characterCount) characters.\(fallback)"
        }
        statusMessage = regionStatusMessage ?? "Region question opened"
        return card
    }

    /// Ask again at a stored region without re-capturing it. The previous question is prefilled
    /// so it can be edited and re-sent.
    @discardableResult
    public func reopenRegionCard(from entry: AIRegionHistoryEntry) -> AIRegionCard? {
        guard regionDocumentKey == entry.documentKey else {
            regionRefusalMessage = "That region belongs to another document; open it first."
            return nil
        }
        guard entry.locationInvalidated != true else {
            regionRefusalMessage = "The page layout has changed. This conversation is preserved in Reading notes; select a new region to continue on the edited page."
            return nil
        }
        guard entry.selections.allSatisfy({ $0.page >= 0 && $0.page < (document?.pageCount ?? 0) }) else {
            regionRefusalMessage = "That saved region refers to a page that is no longer in this PDF. Its conversation is still available in Reading notes."
            return nil
        }
        if let existing = regionCards.first(where: { $0.id == entry.id }) {
            scrollToRegionCard(existing); return existing
        }
        let plan = tearPlan(for: entry.attachment, textPage: cachedTextPage(entry.attachment.page))
        guard let card = addRegionCard(attachment: entry.attachment, tearPlan: plan, restoring: entry) else { return nil }
        return card
    }

    /// Layout edits invalidate captured coordinates, not the saved conversation or draft.
    func invalidateRegionLocationsAfterPageEdit() {
        closeAllRegionCards(reason: "Page layout changed. Conversations are preserved in Reading notes.")
        guard let key = regionDocumentKey else { return }
        for index in (regionHistory[key] ?? []).indices {
            regionHistory[key]?[index].locationInvalidated = true
        }
        persistRegionHistory()
    }

    // MARK: - Card lifecycle

    /// Close one card. `keepHistory` is what separates Done/Collapse from Delete: Done keeps the
    /// question and answer in Region questions, Delete does not.
    public func closeRegionCard(id: UUID, keepHistory: Bool, reason: String? = nil) {
        if regionAppendTarget?.id == id { cancelRegionSelection() }
        guard keepHistory || regionHistoryEditable else { return }
        guard let card = regionCards.first(where: { $0.id == id }), !closingRegionPapers.contains(id) else { return }
        regionHeightMotionTasks.removeValue(forKey: id)?.cancel()
        regionHeightTargets[id] = nil
        card.assistant.cancelRegionWork(); card.notesAssistant.cancelRegionWork()
        if canAnimateRegionPaper {
            closingRegionPapers.insert(id)
            animateRegionPaper(id, to: 0) { [weak self] in
                self?.finishClosingRegionCard(id: id, keepHistory: keepHistory, reason: reason)
            }
        } else { finishClosingRegionCard(id: id, keepHistory: keepHistory, reason: reason) }
    }

    private func finishClosingRegionCard(id: UUID, keepHistory: Bool, reason: String?) {
        regionHeightMotionTasks.removeValue(forKey: id)?.cancel()
        regionHeightTargets[id] = nil
        guard let index = regionCards.firstIndex(where: { $0.id == id }) else { return }
        let card = regionCards[index]
        card.assistant.cancelRegionWork()
        card.notesAssistant.cancelRegionWork()
        card.keepGeneratedNote()
        let recoverableEntry = card.historyEntry
        let recoverySnapshot = currentRegionHistory
        let gapTop = regionGapTop(for: card) ?? 0
        let gapHeight = regionGapHeightPt(card)
        if let entry = card.historyEntry, keepHistory {
            appendRegionHistory(entry)
        }
        if scrollYPt > gapTop {
            scrollYPt = max(gapTop, scrollYPt - gapHeight)
        }
        regionCards.remove(at: index)
        regionPaperProgress[id] = nil
        closingRegionPapers.remove(id)
        regionContentObservers[id] = nil
        if !keepHistory, let key = regionDocumentKey {
            regionHistory[key]?.removeAll { $0.id == id }
        }
        if keepHistory {
            persistRegionHistory()
        } else {
            persistRegionHistory(recoveryEntries: recoverySnapshot, completion: { [weak self] in
                self?.regionStatusMessage = reason ?? "Region conversation deleted. The page layout returned to normal."
                self?.statusMessage = self?.regionStatusMessage ?? ""
            }, onFailure: { [weak self] in
                if let recoverableEntry { self?.appendRegionHistory(recoverableEntry) }
                if self?.regionDocumentKey == card.documentKey {
                    self?.regionStatusMessage = String(localized: "The conversation could not be deleted. Its local draft was kept in Reading notes.")
                }
            })
        }
        refreshRegionLayout(preservingScroll: false)
        if keepHistory, card.historyEntry != nil {
            regionStatusMessage = reason ?? "Region conversation moved to Region questions. The page layout returned to normal."
        } else if keepHistory {
            regionStatusMessage = "Empty region draft closed. Nothing was kept."
        } else {
            regionStatusMessage = nil
        }
        statusMessage = regionStatusMessage ?? "Region conversation closed"
    }

    /// Close every open card, optionally keeping them in this document's history.
    public func closeAllRegionCards(reason: String? = nil, keepHistory: Bool = true) {
        if regionAppendTarget != nil { cancelRegionSelection() }
        guard !regionCards.isEmpty else {
            if let reason { regionStatusMessage = reason }
            return
        }
        let cards = regionCards
        for card in cards {
            card.assistant.cancelRegionWork(); card.notesAssistant.cancelRegionWork(); card.keepGeneratedNote()
        }
        if keepHistory {
            for card in cards {
                if let entry = card.historyEntry { appendRegionHistory(entry) }
            }
        }
        let removedShift = cards.reduce(CGFloat(0)) { total, card in
            guard let top = regionGapTop(for: card), scrollYPt > top else { return total }
            return total + min(regionGapHeightPt(card), scrollYPt - top)
        }
        if removedShift > 0 { scrollYPt = max(0, scrollYPt - removedShift) }
        regionCards.removeAll()
        cancelRegionPaperMotions()
        regionContentObservers.removeAll()
        persistRegionHistory()
        refreshRegionLayout(preservingScroll: false)
        regionStatusMessage = reason ?? (keepHistory
            ? "Region conversations moved to Region questions."
            : "Region conversations deleted.")
        statusMessage = regionStatusMessage ?? ""
    }

    /// Called before switching tabs or replacing the document. The conversation is not lost:
    /// it becomes a history entry for the document that owned it.
    public func finishRegionCardsForDocumentSwitch(reason: String? = nil) {
        if regionSelectionArmed {
            cancelRegionSelection(reason: "The document changed; the region tool was disarmed.")
        }
        guard !regionCards.isEmpty else { return }
        closeAllRegionCards(
            reason: reason ?? "Document switched. The region conversation was moved to Region questions.",
            keepHistory: true
        )
    }

    public func updateRegionCardHeight(cardID: UUID, viewHeight: CGFloat) {
        setRegionCardHeightTarget(cardID, height: viewHeight)
    }

    func applyRegionCardHeight(cardID: UUID, viewHeight: CGFloat) {
        guard let card = regionCards.first(where: { $0.id == cardID }) else { return }
        let previousGap = regionGapTotalPt
        let previousTop = regionGapTop(for: card) ?? 0
        card.updateHeight(viewHeight)

        // Growing a conversation opens more space at the same paper cut. The remaining
        // paper need not be taller than the inserted gap; it must never jump to the page foot.
        let nextGap = regionGapTotalPt
        let nextTop = regionGapTop(for: card) ?? 0
        let delta = nextGap - previousGap
        let anchorMove = nextTop - previousTop
        guard abs(delta) > 0.01 || abs(anchorMove) > 0.01 else { return }
        if scrollYPt >= previousTop + previousGap {
            scrollYPt = max(0, scrollYPt + delta + max(0, anchorMove))
        }
        // Reuse the reveal's synchronous geometry commit. Reloading the page band here left
        // the paper at its new height while the split-page quads still described the old gap.
        refreshRegionPaperGeometry()
    }

    // MARK: - History

    private func appendRegionHistory(_ entry: AIRegionHistoryEntry) {
        var list = regionHistory[entry.documentKey] ?? []
        list.removeAll { $0.id == entry.id }
        list.append(entry)
        regionHistory[entry.documentKey] = list
    }

    private func regionHistoryFile(for url: URL) -> URL {
        (externalDocumentCacheDirectory ?? DocumentEditCache.directory(for: url))
            .appendingPathComponent("region-conversations-v1.json")
    }

    private func restoreRegionHistoryEntries(_ original: [AIRegionHistoryEntry], key: String) {
        var current = regionHistory[key] ?? []
        // Recover failed deletions without replacing any newer version of the same record.
        for entry in original where !current.contains(where: { $0.id == entry.id }) { current.append(entry) }
        regionHistory[key] = current
    }

    /// Capture on the main actor; encoding, validation and publication run on the serial worker.
    func persistRegionHistory(recoveryEntries: [AIRegionHistoryEntry]? = nil, completion: (@MainActor @Sendable () -> Void)? = nil,
                              onFailure: (@MainActor @Sendable () -> Void)? = nil) {
        guard let key = regionDocumentKey, !regionHistoryLoading.contains(key), regionHistory[key] != nil,
              let url = translationDocumentURL ?? document?.url else {
            // A close animation can finish after another queued save failed. Recover its
            // captured draft even when that earlier failure has already blocked publication.
            onFailure?()
            return
        }
        let token = regionHistoryLoadTokens[key]
        regionHistoryPendingWrites += 1
        let entries = currentRegionHistory
        let historyFile = regionHistoryFile(for: url)
        if !entries.isEmpty { LocalLyraHistory.remember(url, in: historyFile.deletingLastPathComponent()) }
        regionHistoryStore.save(entries: entries, recoveryEntries: recoveryEntries ?? entries, url: historyFile, key: key) { [weak self] result in
            guard let self else { return }
            self.regionHistoryPendingWrites -= 1
            defer { self.resumeRegionHistoryWaitersIfIdle() }
            guard self.regionHistoryLoadTokens[key] == token else { return }
            switch result {
            case .success(let warning):
                if self.regionDocumentKey == key {
                    if let warning { self.regionRefusalMessage = warning }
                    completion?()
                }
            case .failure(let error):
                self.regionHistoryLoadFailures.insert(key)
                onFailure?()
                if self.regionDocumentKey == key {
                    self.regionRefusalMessage = "Could not save reading notes locally: \(error.localizedDescription)"
                }
            }
        }
    }

    func loadRegionHistory(for url: URL) {
        let key = DocumentEditCache.documentIdentity(for: url) ?? url.standardizedFileURL.path
        guard !regionHistoryLoading.contains(key),
              regionHistory[key] == nil || regionHistoryLoadFailures.contains(key) else { return }
        let token = UUID()
        regionHistoryLoadTokens[key] = token
        regionHistoryLoading.insert(key)
        regionHistoryStore.load(url: regionHistoryFile(for: url), key: key) { [weak self] result in
            guard let self, self.regionHistoryLoadTokens[key] == token else { return }
            self.regionHistoryLoading.remove(key)
            defer { self.resumeRegionHistoryWaitersIfIdle() }
            switch result {
            case .success(let loaded):
                self.regionHistory[key] = loaded.entries
                if loaded.writesBlocked { self.regionHistoryLoadFailures.insert(key) }
                else { self.regionHistoryLoadFailures.remove(key) }
                if self.regionDocumentKey == key, !loaded.warnings.isEmpty {
                    self.regionRefusalMessage = loaded.warnings.joined(separator: "\n")
                }
            case .failure(let error):
                self.regionHistoryLoadFailures.insert(key)
                if self.regionDocumentKey == key {
                    self.regionRefusalMessage = "Saved reading notes could not be opened. The original records were kept: \(error.localizedDescription)"
                }
            }
        }
    }

    /// Await the real I/O barrier, including initial loading. Used before capture and by hosts
    /// that need a durable handoff; it never treats an unfinished/failed load as empty history.
    public func waitForRegionHistoryWrites() async {
        await withCheckedContinuation { continuation in
            if regionHistoryLoading.isEmpty && regionHistoryPendingWrites == 0 { continuation.resume() }
            else { regionHistoryWaiters.append(continuation) }
        }
    }

    func resumeRegionHistoryWaitersIfIdle() {
        guard regionHistoryLoading.isEmpty, regionHistoryPendingWrites == 0 else { return }
        let waiters = regionHistoryWaiters
        regionHistoryWaiters.removeAll()
        for waiter in waiters { waiter.resume() }
    }

    private var regionHistoryEditable: Bool {
        guard let key = regionDocumentKey else { return false }
        guard !regionHistoryLoading.contains(key), !regionHistoryLoadFailures.contains(key),
              regionHistory[key] != nil else {
            regionRefusalMessage = AIRegionHistoryStore.StoreFailure.protected.localizedDescription
            return false
        }
        return true
    }

    public func deleteRegionHistoryEntry(id: UUID) {
        guard regionHistoryEditable else { return }
        if regionCards.contains(where: { $0.id == id }) {
            closeRegionCard(id: id, keepHistory: false)
            return
        }
        guard let key = regionDocumentKey, var list = regionHistory[key] else { return }
        let original = list
        let recoverySnapshot = currentRegionHistory
        list.removeAll { $0.id == id }
        let pending = list
        regionHistory[key] = pending
        persistRegionHistory(recoveryEntries: recoverySnapshot, completion: { [weak self] in
            self?.regionStatusMessage = "Region conversation deleted from history."
            self?.statusMessage = self?.regionStatusMessage ?? ""
        }, onFailure: { [weak self] in
            // Do not undo a newer edit queued while this publication was in flight.
            self?.restoreRegionHistoryEntries(original, key: key)
        })
    }

    public func clearRegionHistory() {
        guard regionHistoryEditable, let key = regionDocumentKey else { return }
        let original = regionHistory[key]
        let recoverySnapshot = currentRegionHistory
        regionHistory[key] = []
        persistRegionHistory(recoveryEntries: recoverySnapshot, completion: { [weak self] in
            self?.regionStatusMessage = "Region history cleared for this document."
        }, onFailure: { [weak self] in
            self?.restoreRegionHistoryEntries(original ?? [], key: key)
        })
    }

    public var hasExportableRegionHistory: Bool {
        currentRegionHistory.contains(where: \.hasAnswer)
    }

    /// The one markdown knowledge-document command. It asks for a destination, writes the `.md`
    /// and a sibling image folder, and reports where both went. With no answered conversation it
    /// refuses before opening a panel, so it can never produce an empty file.
    public func presentRegionHistoryExportPanel() {
        let entries = currentRegionHistory
        if let reason = AIRegionMarkdownExport.refusalReason(for: entries) {
            regionRefusalMessage = reason
            statusMessage = reason
            return
        }
        let panel = NSSavePanel()
        panel.title = "Export Reading Notes"
        panel.message = "One Markdown document plus a folder of region pictures beside it."
        panel.nameFieldStringValue = "\(document?.title ?? "Document") — Reading Notes.md"
        if let markdown = UTType(filenameExtension: "md") {
            panel.allowedContentTypes = [markdown]
        }
        panel.canCreateDirectories = true
        guard panel.runModal() == .OK, let url = panel.url else { return }
        let title = document?.title ?? "Document"
        let fileName = document?.url?.lastPathComponent ?? "\(title).pdf"
        do {
            let outcome = try AIRegionMarkdownExport.write(
                entries: entries,
                documentTitle: title,
                documentFileName: fileName,
                to: url
            )
            let omitted = outcome.omittedCount
            let suffix = omitted > 0
                ? " \(omitted) conversation\(omitted == 1 ? "" : "s") with no answer were omitted."
                : ""
            regionStatusMessage = "Exported \(outcome.imageCount) region picture\(outcome.imageCount == 1 ? "" : "s") to \(outcome.imageFolderURL.lastPathComponent) beside \(url.lastPathComponent).\(suffix)"
            statusMessage = regionStatusMessage ?? "Region questions exported"
        } catch {
            lastError = "The region questions could not be exported: \(error.localizedDescription)"
        }
    }

    // MARK: - The gap geometry

    /// Height of the gap this card opens, in content points. The card is laid out in view points
    /// (so its typography does not scale with the document), which is why the measured height is
    /// divided by the reader's current zoom.
    package func regionGapHeightPt(_ card: AIRegionCard) -> CGFloat {
        max(44, card.heightViewPt) / max(zoomFactor, 0.01) * regionPaperRevealProgress(for: card.id)
    }

    var regionGapTotalPt: CGFloat {
        regionCards.reduce(0) { $0 + regionGapHeightPt($1) }
    }

    /// The display-only geometry inputs the engine needs for anchor/normalization queries.
    ///
    /// The open cards are passed in their array order: a row-foot gap's earlier same-row cards
    /// contribute to its top, exactly as the card list is drawn.
    var displayLayoutState: DisplayLayoutState {
        DisplayLayoutState(
            pageCount: document?.pageCount ?? 0,
            layoutMode: layoutMode,
            gapPt: pageGapPt,
            insetPt: documentInsetPt,
            extraRowGapPt: fittedPageExtraGapPt,
            paperGaps: regionCards.map { card in
                PaperGap(
                    page: card.attachment.page,
                    splitPt: card.tearSplitPt,
                    gapPt: regionGapHeightPt(card)
                )
            }
        )
    }

    /// Page top with region-card gaps and the document's content-space edge padding.
    ///
    /// The paper inset is a real offset in content space: the first row starts below it, and
    /// the last row ends above the bottom inset. `scrollYPt` therefore keeps the ordinary
    /// `0…(content − viewport)` range and can never become negative to show that padding.
    ///
    /// The arithmetic lives in `lyra-reader-session`; an unknown page keeps the engine's
    /// historical zero placement rather than trapping a pointer path.
    func displayPageTop(_ page: Int) -> CGFloat {
        engine.displayPageTopPt(page: page, state: displayLayoutState) ?? 0
    }

    /// Content Y where a card's gap starts.
    public func regionGapTop(for cardID: UUID) -> CGFloat? {
        guard let card = regionCards.first(where: { $0.id == cardID }) else { return nil }
        return regionGapTop(for: card)
    }

    func regionGapTop(for card: AIRegionCard) -> CGFloat? {
        guard document != nil,
              let index = regionCards.firstIndex(where: { $0.id == card.id })
        else { return nil }
        return engine.paperGapTopPt(index: index, state: displayLayoutState)
    }

    /// The visible pages with the gap shifts applied.
    ///
    /// The engine widens its band query for the display-only space and returns the shifted
    /// placements; the shell no longer re-derives row tops or re-filters them.
    func regionVisiblePages(
        scrollYPt scroll: CGFloat,
        viewportHeightPt height: CGFloat,
        marginPt margin: CGFloat
    ) -> [PagePlacement] {
        let band = engine.displayVisiblePages(
            scrollYPt: scroll,
            viewportHeightPt: height,
            marginPt: margin,
            state: displayLayoutState
        )
        guard !continuousScrolling, document != nil else { return band }
        let rowTop = displayPageTop(regionCurrentPage(at: scroll + documentInsetPt))
        return band.filter { abs($0.topPt - rowTop) < 0.5 }
    }

    var regionViewportHeightContentPt: CGFloat {
        max(viewportSizePt.height / max(zoomFactor, 0.01), 1)
    }

    /// The page the viewport top names, with gaps treated as part of the card's page.
    func regionCurrentPage(at scroll: CGFloat) -> Int {
        // A viewport inside an inter-page gap has no page of its own; the page the reader was
        // already on is the historical answer.
        // A paged turn subtracts and then adds the inset. Roundoff at the row boundary
        // must not leave the anchor a fraction of a point inside the preceding gap.
        let y = continuousScrolling ? scroll : scroll + 0.001
        return engine.displayPage(atDisplayYPt: y, state: displayLayoutState)
            ?? max(0, currentPage - 1)
    }

    /// The scroll offset a document would have if no card gap existed below it. Persisted reading
    /// positions use this, so quitting with a card open does not make the next launch jump down
    /// by the card's height (history is session-only and the gap will not be there).
    func regionUnshiftedScrollYPt(_ y: CGFloat) -> CGFloat {
        guard document != nil else { return y }
        // With no display-only space the engine returns `y` unchanged, including a negative or
        // out-of-range value; that identity is part of the frozen contract.
        return currentUnshiftedReadingOffset(displayYPt: y) ?? y
    }

    /// The display→paper reading offset from the live engine layout, or nil when the engine has
    /// closed its document (the verified-write window before a reopen).
    func currentUnshiftedReadingOffset(displayYPt: CGFloat) -> CGFloat? {
        guard document != nil else { return nil }
        return engine.unshiftedPaperScrollY(
            displayYPt: displayYPt,
            fallbackPage: max(0, currentPage - 1),
            state: displayLayoutState
        )
    }

    private func regionClampScroll(_ value: CGFloat) -> CGFloat {
        min(max(0, value), max(0, contentHeightPt - regionViewportHeightContentPt))
    }

    /// Recompute content height, scroll clamp and visible pages after cards or their heights
    /// changed. Keeping this in one place is what makes "remove the card and the layout returns
    /// exactly" true: the engine's layout never changed at all.
    func refreshRegionLayout(preservingScroll: Bool) {
        guard document != nil else {
            contentHeightPt = 0
            reloadVisiblePages()
            return
        }
        contentHeightPt = displayContentHeight()
        if !preservingScroll {
            scrollYPt = regionClampScroll(scrollYPt)
        }
        reloadVisiblePages()
    }

    private func scrollToRegionCard(_ card: AIRegionCard) {
        guard let top = regionGapTop(for: card) else { return }
        let height = regionGapHeightPt(card)
        let viewport = regionViewportHeightContentPt
        if top < scrollYPt || top + height > scrollYPt + viewport {
            scrollYPt = regionClampScroll(max(0, top - min(100 / max(zoomFactor, 0.01), viewport * 0.18)))
            reloadVisiblePages()
        }
    }
}

import AppKit
import LyraReaderBindings
import Combine
import CoreGraphics
import Foundation

/// One marquee-selected page region, captured exactly once.
///
/// The rectangle is page-local view space (`rasterize_region`'s space) in points. The PNG is the
/// capture the model receives, `text` is what the text layer reported inside the same rectangle,
/// and the pixel size is the capture's own, never re-derived from the rectangle after the fact.
public struct AIRegionAttachment: Codable, Equatable, Sendable {
    /// 0-based, as the engine's page indices are.
    public let page: Int
    public let rect: CGRect
    public let text: String
    public let png: Data
    public let pixelWidth: Int
    public let pixelHeight: Int
    /// The scale the capture used: `max(2, zoom)` at the moment of selection.
    public let captureScale: CGFloat
    /// Whether the text layer had more than `AIRegionLimits.maximumTextCharacters` in the region.
    public let textTruncated: Bool

    public init(
        page: Int,
        rect: CGRect,
        text: String,
        png: Data,
        pixelWidth: Int,
        pixelHeight: Int,
        captureScale: CGFloat,
        textTruncated: Bool = false
    ) {
        self.page = page
        self.rect = rect
        self.text = text
        self.png = png
        self.pixelWidth = pixelWidth
        self.pixelHeight = pixelHeight
        self.captureScale = captureScale
        self.textTruncated = textTruncated
    }

    public var characterCount: Int { text.count }
    public var pageLabel: String {
        LyraReaderBindings.pageLabel(pages: [UInt32(max(0, page + 1))])
    }
    public var sizeLabel: String {
        String(format: "%.0f × %.0f pt", Double(rect.width), Double(rect.height))
    }
    public var pixelLabel: String { "\(pixelWidth) × \(pixelHeight) px" }
    public var hasText: Bool { !text.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty }
    public var thumbnail: NSImage? { NSImage(data: png) }
}

extension AIRegionAttachment {
    /// The two transports accept one image. Stack only the explicitly selected pixels,
    /// in selection order, without including the area between them or rescaling.
    func joined(with others: [Self], vision: Bool) throws -> Self {
        guard !others.isEmpty else { return self }
        let all = [self] + others
        let limit = AISettingsError.invalid(aiReadingLabel("These selections are too large together. Remove a region or select a smaller area."))
        guard all.count <= 8 else { throw limit }
        if !vision && all.contains(where: { !$0.hasText }) {
            throw AISettingsError.invalid(aiReadingLabel("A selected region has no text. Enable image input or remove that region."))
        }
        let combined = all.enumerated().map { index, item in
            "[Selection \(index + 1), Page \(item.page + 1)]\n\(item.text)"
        }.joined(separator: "\n\n")
        guard combined.count <= AIRegionLimits.maximumTextCharacters else { throw limit }
        let width = vision ? all.map(\.pixelWidth).max() ?? 0 : pixelWidth
        let height = vision ? all.reduce(0) { $0 + $1.pixelHeight } + 8 * others.count : pixelHeight
        var bytes = png
        if vision {
            guard height <= AIRegionLimits.maximumEdgePixels, width <= AIRegionLimits.maximumEdgePixels,
                  width * height <= AIRegionLimits.maximumPixels,
                  let canvas = CGContext(data: nil, width: width, height: height, bitsPerComponent: 8,
                      bytesPerRow: width * 4, space: CGColorSpaceCreateDeviceRGB(),
                      bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue) else { throw limit }
            canvas.setFillColor(gray: 1, alpha: 1)
            canvas.fill(CGRect(x: 0, y: 0, width: width, height: height))
            var y = height
            for item in all {
                guard let provider = CGDataProvider(data: item.png as CFData),
                      let image = CGImage(pngDataProviderSource: provider,
                                          decode: nil, shouldInterpolate: false, intent: .defaultIntent),
                      image.width == item.pixelWidth, image.height == item.pixelHeight else { throw limit }
                y -= image.height
                canvas.draw(image, in: CGRect(x: 0, y: y, width: image.width, height: image.height))
                y -= 8
            }
            guard let image = canvas.makeImage(),
                  let data = NSBitmapImageRep(cgImage: image).representation(using: .png, properties: [:]),
                  data.count <= AIRegionLimits.maximumPNGBytes else { throw limit }
            bytes = data
        }
        return Self(page: page, rect: rect, text: combined, png: bytes, pixelWidth: width,
                    pixelHeight: height, captureScale: captureScale, textTruncated: all.contains(where: \.textTruncated))
    }

    var paperSource: AiRegionRecord {
        AiRegionRecord(page: UInt32(clamping: page), xPt: rect.minX, yPt: rect.minY,
            widthPt: rect.width, heightPt: rect.height, text: text, imagePng: nil, imageWidthPx: nil,
            imageHeightPx: nil, sendImage: false, includeDocumentContext: false)
    }
}

/// The bounds the attachment path enforces. Stated in the card, in the refusal, and checked
/// again by the Rust builder so a stale caller cannot send more than the preview described.
public enum AIRegionLimits {
    /// The smallest scale a capture may use, whatever the reader's zoom is.
    public static let minimumCaptureScale: CGFloat = 2
    /// A capture larger than this is refused, not silently downsampled: the promise is "the
    /// reader's zoom, at least 2×", and downsampling would break it.
    public static let maximumPixels = 4_000_000
    public static let maximumEdgePixels = 4_096
    /// Text extracted from the region is capped here. The Rust builder applies the same cap.
    public static let maximumTextCharacters = 12_000
    /// The encoded PNG bound the request builder checks.
    public static let maximumPNGBytes = 8 * 1024 * 1024

    public static var boundDescription: String {
        "Regions up to 4 megapixels at 2× (for example 1,000 × 1,000 pt) and 12,000 text characters are accepted."
    }

    /// Why this rectangle cannot be captured at `scale`, or nil when it can.
    public static func refusal(
        for rect: CGRect,
        scale: CGFloat,
        zoom: CGFloat
    ) -> String? {
        guard rect.width.isFinite, rect.height.isFinite,
              rect.origin.x.isFinite, rect.origin.y.isFinite,
              rect.width > 0, rect.height > 0 else {
            return "The selected area is empty. Drag a rectangle over the page to ask about it."
        }
        let captureScale = max(minimumCaptureScale, zoom)
        let width = Int((rect.width * captureScale).rounded(.up))
        let height = Int((rect.height * captureScale).rounded(.up))
        guard width > 0, height > 0 else {
            return "The selected area is too small to capture. Drag a larger rectangle."
        }
        if width > maximumEdgePixels || height > maximumEdgePixels
            || width * height > maximumPixels {
            return "This selection is larger than the attachment bound. \(boundDescription)"
        }
        guard scale > 0 else { return "The region could not be captured at this zoom." }
        return nil
    }
}

/// Describe the region text path to the reader. Extraction itself lives in
/// `lyra-reader-text::selection` and the real engine, beside copied text and annotation quotes.
public enum AIRegionText {
    /// Whether a captured page rectangle is only paper: no glyph, rule, picture edge or tint.
    ///
    /// Sampling keeps this cheap for a 4-megapixel capture. The threshold is deliberately below
    /// an anti-aliased white page's noise and above the lightest printed rule, so a selected
    /// blank margin refuses while a page number or a fitted curve does not.
    public static func isBlank(_ image: PageImage) -> Bool {
        guard image.pixelWidth > 0, image.pixelHeight > 0 else { return true }
        let pixelCount = image.pixelWidth * image.pixelHeight
        let totalBytes = pixelCount * 4
        guard image.bgra.count >= totalBytes else { return true }
        let targetSamples = 24_000
        let stride = max(1, pixelCount / targetSamples)
        var dark = 0
        var samples = 0
        image.bgra.withUnsafeBytes { raw in
            let bytes = raw.bindMemory(to: UInt8.self)
            var index = 0
            while index < pixelCount {
                let offset = index * 4
                let b = bytes[offset]
                let g = bytes[offset + 1]
                let r = bytes[offset + 2]
                let a = bytes[offset + 3]
                if a > 0, min(r, min(g, b)) < 232 || max(r, max(g, b)) - min(r, min(g, b)) > 12 {
                    dark += 1
                }
                samples += 1
                index += stride
            }
        }
        return dark < max(3, samples / 1_000)
    }
}

/// The state of a finished region conversation. Cancelled and failed turns are kept in history
/// (the question is knowledge too) but are omitted from the Markdown export.
public enum AIRegionAnswerState: String, Codable, Equatable, Sendable {
    case finished
    case cancelled
    case failed
    case empty
}

/// A durable conversation in the document's private cache, never beside the PDF.
public struct AIRegionHistoryEntry: Codable, Identifiable, Equatable, Sendable {
    public let id: UUID
    public var documentKey: String
    public let attachment: AIRegionAttachment
    public var additionalAttachments: [AIRegionAttachment]?
    var selections: [AIRegionAttachment] { [attachment] + (additionalAttachments ?? []) }
    public let question: String
    public let answer: String
    public let state: AIRegionAnswerState
    public let error: String?
    /// The fixed transport category of a failed answer. Nil for a cancelled or successful turn.
    public let failure: AIRequestFailure?
    public let createdAt: Date
    public let turns: [AIRegionTurn]
    public let knowledgeNote: String
    public let noteTurnCount: Int?
    public var regionNumber: Int?
    public var draftQuestion: String?
    /// Captured content remains readable after edits, but its old location must not be reopened.
    public var locationInvalidated: Bool?
    public var captureSha256: String?

    public init(
        id: UUID = UUID(),
        documentKey: String,
        attachment: AIRegionAttachment,
        question: String,
        answer: String,
        state: AIRegionAnswerState,
        error: String? = nil,
        failure: AIRequestFailure? = nil,
        createdAt: Date = Date(),
        turns: [AIRegionTurn] = [],
        knowledgeNote: String = "",
        noteTurnCount: Int? = nil,
        regionNumber: Int? = nil, draftQuestion: String? = nil,
        captureSha256: String? = nil
    ) {
        self.id = id
        self.documentKey = documentKey
        self.attachment = attachment
        self.question = question
        self.answer = answer
        self.state = state
        self.error = error
        self.failure = failure
        self.createdAt = createdAt
        self.turns = turns
        self.knowledgeNote = knowledgeNote
        self.noteTurnCount = noteTurnCount
        self.regionNumber = regionNumber; self.draftQuestion = draftQuestion
        self.captureSha256 = captureSha256
    }

    public var allTurns: [AIRegionTurn] {
        turns.isEmpty && question.isEmpty ? [] : turns.isEmpty ? [AIRegionTurn(id: id, question: question, answer: answer, state: state,
                                     error: error, createdAt: createdAt)] : turns
    }

    public var hasAnswer: Bool {
        !knowledgeNote.isEmpty || allTurns.contains { !$0.answer.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty }
    }

    /// `[p.N]` citations the answer made, in the order the answer first mentions them.
    public var citedPages: [Int] { AIAnswerMarkdown.allCitedPages(in: allTurns.map(\.answer).joined(separator: "\n") + "\n" + knowledgeNote) }

    public var answerPreview: String {
        ReaderMarkdown.parse(knowledgeNote.isEmpty ? answer : knowledgeNote, pageCount: Int.max)
            .plainTextPreview(maxCharacters: 160)
    }

    public var timeLabel: String {
        AIRegionDates.display.string(from: createdAt)
    }
}

enum AIRegionDates {
    nonisolated(unsafe) static let display: DateFormatter = {
        let formatter = DateFormatter()
        formatter.dateStyle = .medium
        formatter.timeStyle = .short
        formatter.locale = Locale(identifier: "en_US_POSIX")
        return formatter
    }()

    nonisolated(unsafe) static let iso: ISO8601DateFormatter = {
        let formatter = ISO8601DateFormatter()
        formatter.formatOptions = [.withInternetDateTime]
        return formatter
    }()
}

/// A complete turn, retained independently of the next request's streaming state.
public struct AIRegionTurn: Codable, Identifiable, Equatable, Sendable {
    public let id: UUID
    public let question: String
    public let answer: String
    public let state: AIRegionAnswerState
    public let error: String?
    public let createdAt: Date
    public let sourcePages: [UInt32]?

    public init(id: UUID = UUID(), question: String, answer: String,
                state: AIRegionAnswerState = .finished, error: String? = nil,
                createdAt: Date = Date(), sourcePages: [UInt32]? = nil) {
        self.id = id; self.question = question; self.answer = answer
        self.state = state; self.error = error; self.createdAt = createdAt
        self.sourcePages = sourcePages
    }
}

/// One bounded conversation anchored to a fixed tear in the paper.
@MainActor
public final class AIRegionCard: ObservableObject, Identifiable {
    public static let initialHeightViewPt: CGFloat = 180
    public static func maximumHeight(in viewport: CGFloat) -> CGFloat {
        min(420, max(150, viewport * 0.55))
    }
    public let id: UUID
    public var documentKey: String
    public let attachment: AIRegionAttachment
    @Published var additionalAttachments: [AIRegionAttachment] = []
    var selections: [AIRegionAttachment] { [attachment] + additionalAttachments }
    public let assistant: AIAssistantModel
    public let notesAssistant: AIAssistantModel
    public let createdAt: Date
    public var regionNumber: Int = 1
    @Published public var question = ""
    @Published public var knowledgeNote = ""
    @Published public private(set) var noteTurnCount = 0
    @Published public private(set) var noteError: String?
    @Published public private(set) var turns: [AIRegionTurn] = []
    @Published public private(set) var heightViewPt: CGFloat = initialHeightViewPt
    public internal(set) var tearSplitPt: CGFloat?
    public internal(set) var tearFallbackReason: String?
    var focusesComposerOnOpen = true
    private var pendingNoteApplication = false
    private var liveTurnID = UUID()
    private var liveTurnDate = Date()
    private var observations = Set<AnyCancellable>()
    private var restoredEntry: AIRegionHistoryEntry?

    public init(id: UUID = UUID(), documentKey: String, attachment: AIRegionAttachment,
                assistant: AIAssistantModel, createdAt: Date = Date(),
                tearSplitPt: CGFloat? = nil, tearFallbackReason: String? = nil) {
        self.id = id; self.documentKey = documentKey; self.attachment = attachment
        self.assistant = assistant; self.notesAssistant = assistant.makeRegionSibling()
        self.createdAt = createdAt; self.tearSplitPt = tearSplitPt
        self.tearFallbackReason = tearFallbackReason
        assistant.objectWillChange.sink { [weak self] in self?.objectWillChange.send() }
            .store(in: &observations)
        notesAssistant.objectWillChange.sink { [weak self] in
            self?.objectWillChange.send()
        }.store(in: &observations)
    }
    public var askedQuestion: String? { assistant.regionAskedQuestion }
    public var answer: String { assistant.answer }
    public var isStreaming: Bool { assistant.phase == .streaming }
    public var hasPreview: Bool { assistant.plan != nil }
    public var isBusy: Bool { assistant.phase == .preparing || isStreaming }
    public var notesBusy: Bool { notesAssistant.phase == .preparing || notesAssistant.phase == .streaming }
    public var answerState: AIRegionAnswerState {
        switch assistant.phase {
        case .failed: .failed
        case .cancelled: .cancelled
        default: answer.isEmpty ? .empty : .finished
        }
    }
    public var allTurns: [AIRegionTurn] {
        guard let askedQuestion, !askedQuestion.isEmpty else { return turns }
        return turns + [AIRegionTurn(id: liveTurnID, question: askedQuestion, answer: answer,
                                    state: answerState, error: assistant.errorMessage,
                                    createdAt: liveTurnDate, sourcePages: assistant.regionSentPages)]
    }
    public var conversationContext: [AIConversationTurn] {
        allTurns.filter { $0.state == .finished && !$0.answer.isEmpty }
            .map { AIConversationTurn(question: $0.question, answer: $0.answer) }
    }
    public func restore(_ entry: AIRegionHistoryEntry) {
        restoredEntry = entry
        additionalAttachments = entry.additionalAttachments ?? []
        turns = entry.allTurns
        knowledgeNote = entry.knowledgeNote
        noteTurnCount = entry.noteTurnCount ?? 0
        question = entry.draftQuestion ?? ""
        regionNumber = entry.regionNumber ?? regionNumber
    }
    public func send(context: AIReaderContext) async {
        let next = question.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !next.isEmpty, !isBusy, !notesBusy else { return }
        let history = conversationContext
        turns = allTurns
        liveTurnID = UUID(); liveTurnDate = Date()
        await assistant.prepareRegion(question: next, attachment: attachment, additional: additionalAttachments,
                                      context: context, history: history)
        if assistant.phase == .preview, let plan = assistant.plan {
            if assistant.settings.reviewBeforeSending {
                guard await AIReadingReviewWindow.review(plan) else { return }
            }
            guard assistant.phase == .preview, assistant.plan?.parts.map(\.wireBody) == plan.parts.map(\.wireBody) else { return }
            question = ""
            assistant.send()
        }
    }
    /// Distillation is an explicit request. Its output never replaces the conversation.
    public func distill(context: AIReaderContext) async {
        guard !isBusy, !notesBusy, !conversationContext.isEmpty else { return }
        let prompt: String
        do { prompt = try aiReadingNotePrompt(language: notesAssistant.settings.outputLanguage) }
        catch { noteError = AIReadableError.message(error); return }
        noteError = nil
        pendingNoteApplication = true
        await notesAssistant.prepareRegion(
            question: prompt,
            attachment: attachment, additional: additionalAttachments, context: context, history: conversationContext, expand: false)
        if notesAssistant.phase == .preview, let plan = notesAssistant.plan {
            if notesAssistant.settings.reviewBeforeSending {
                guard await AIReadingReviewWindow.review(plan) else { return }
            }
            guard notesAssistant.phase == .preview, notesAssistant.plan?.parts.map(\.wireBody) == plan.parts.map(\.wireBody) else { return }
            notesAssistant.send()
        }
    }
    public func keepGeneratedNote() {
        guard pendingNoteApplication, notesAssistant.phase == .finished, !notesAssistant.answer.isEmpty else { return }
        pendingNoteApplication = false
        knowledgeNote = notesAssistant.answer
        noteTurnCount = allTurns.count
    }
    public var historyEntry: AIRegionHistoryEntry? {
        let first = allTurns.first
        let unchangedConversation = askedQuestion == nil && restoredEntry?.allTurns == allTurns
        let original = unchangedConversation ? restoredEntry : nil
        var entry = AIRegionHistoryEntry(id: id, documentKey: documentKey, attachment: attachment,
            question: original?.question ?? first?.question ?? "",
            answer: original?.answer ?? allTurns.last?.answer ?? "", state: original?.state ?? answerState,
            error: original == nil ? assistant.errorMessage : original?.error,
            failure: original == nil ? assistant.requestFailure : original?.failure,
            createdAt: createdAt, turns: original?.turns ?? allTurns, knowledgeNote: knowledgeNote,
            noteTurnCount: original?.knowledgeNote == knowledgeNote ? original?.noteTurnCount : noteTurnCount,
            regionNumber: regionNumber, draftQuestion: question.isEmpty && original?.draftQuestion == nil ? nil : question,
            captureSha256: restoredEntry?.captureSha256)
        entry.additionalAttachments = additionalAttachments.isEmpty ? nil : additionalAttachments
        entry.locationInvalidated = restoredEntry?.locationInvalidated
        return entry
    }
    public func updateHeight(_ height: CGFloat) {
        guard height.isFinite, height > 0, abs(height - heightViewPt) > 0.01 else { return }
        heightViewPt = height
    }
}

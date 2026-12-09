import Combine
import Foundation
import LyraReaderBindings

// MARK: - What a record contains

/// The action kinds the local audit trail distinguishes. These are the six reader-facing
/// categories, not the internal Rust action names: three summary actions share `summarise`, and
/// the separately previewed consolidation is `summaryLayer`.
public enum AIAuditAction: String, Codable, CaseIterable, Sendable {
    case summarise
    case selectionQuestion = "selection_question"
    case translation
    case documentChat = "document_chat"
    case regionQuestion = "region_question"
    case summaryLayer = "summary_layer"

    /// Short label for the audit list.
    public var label: String {
        switch self {
        case .summarise: return "Summarise"
        case .selectionQuestion: return "Selection question"
        case .translation: return "Translation"
        case .documentChat: return "Document chat"
        case .regionQuestion: return "Region question"
        case .summaryLayer: return "Summary layer"
        }
    }

    public init(_ action: AiActionRecord) {
        switch action {
        case .summarizePage, .summarizeDocument, .summarizeSelection:
            self = .summarise
        case .askSelection:
            self = .selectionQuestion
        case .translateSelection:
            self = .translation
        case .documentChat:
            self = .documentChat
        case .regionQuestion:
            self = .regionQuestion
        case .summarizeAbstract, .summarizeSection, .summarizePageLine:
            self = .summaryLayer
        }
    }

    /// Used for a refusal that happens before a plan exists.
    public init(_ action: AIAssistantAction) {
        switch action {
        case .summarizePage, .summarizeDocument, .summarizeSelection:
            self = .summarise
        case .askSelection:
            self = .selectionQuestion
        case .translateSelection:
            self = .translation
        case .documentChat:
            self = .documentChat
        case .regionQuestion:
            self = .regionQuestion
        }
    }
}

/// How one attempt ended. `sent` means the transport accepted and completed the request.
public enum AIAuditOutcome: String, Codable, CaseIterable, Sendable {
    case sent
    case refused
    case failed
    case cancelled

    public var label: String {
        switch self {
        case .sent: return "Sent"
        case .refused: return "Refused before sending"
        case .failed: return "Failed"
        case .cancelled: return "Cancelled"
        }
    }
}

/// Stable, non-text failure and refusal categories. The trail never stores an error message:
/// provider messages can quote document text, and a message field would be a content leak by
/// construction.
public enum AIAuditCode: String, Codable, CaseIterable, Sendable {
    case noEndpoint = "no_endpoint"
    case noApiKey = "no_api_key"
    case signedOut = "signed_out"
    case connectionChanged = "connection_changed"
    case keychainUnavailable = "keychain_unavailable"
    case visionUnsupported = "vision_unsupported"
    case emptyContext = "empty_context"
    case nothingRelevant = "nothing_relevant"
    case invalidSettings = "invalid_settings"
    case notConfigured = "not_configured"
    case unauthorized
    case rateLimited = "rate_limited"
    case httpError = "http_error"
    case unreachable
    case offline
    case localServer = "local_server"
    case timeout
    case protocolError = "protocol_error"
    case unsupportedCapability = "unsupported_capability"
    case providerError = "provider_error"
    case other

    /// Short label for the audit list. Deliberately a fixed vocabulary, not a message.
    public var label: String {
        switch self {
        case .noEndpoint: return "no endpoint configured"
        case .noApiKey: return "no API key"
        case .signedOut: return "not signed in"
        case .connectionChanged: return "connection changed"
        case .keychainUnavailable: return "keychain unavailable"
        case .visionUnsupported: return "image input is off"
        case .emptyContext: return "nothing to send"
        case .nothingRelevant: return "nothing relevant"
        case .invalidSettings: return "settings not usable"
        case .notConfigured: return "not configured"
        case .unauthorized: return "unauthorized"
        case .rateLimited: return "rate limited"
        case .httpError: return "HTTP error"
        case .unreachable: return "unreachable"
        case .offline: return "offline"
        case .localServer: return "local server not running"
        case .timeout: return "timed out"
        case .protocolError: return "protocol error"
        case .unsupportedCapability: return "unsupported by the model"
        case .providerError: return "provider error"
        case .other: return "other"
        }
    }

    /// Classify an error thrown while starting a previewed request. Only the category is
    /// recorded; the message stays out of the trail.
    static func classifyStartFailure(_ error: Error) -> AIAuditCode {
        guard let settingsError = error as? AISettingsError else { return .other }
        switch settingsError {
        case .invalid: return .invalidSettings
        case .refused(_, let code): return code
        }
    }

    /// Classify an error thrown while building a plan locally. Nothing was sent; the code says
    /// which local guard refused.
    ///
    /// The stable categories come from Rust's [`AiErrorCode`]; the two contexts map it
    /// differently because the audit vocabulary predates the structured code (a preparation
    /// failure is a refusal category, while a stream failure is a transport category). The
    /// mapping is table-driven, never a message substring.
    static func classifyPreparationFailure(_ error: Error, baseURL: String) -> AIAuditCode {
        let engineCode: AiErrorCode? = {
            guard let engineError = error as? LyraReaderFfiError,
                  case .Ai(_, let code, _) = engineError else { return nil }
            return code
        }()
        // The refusal categories the engine can name exactly. These were checked before the
        // endpoint guard historically and must stay ahead of it.
        switch engineCode {
        case .nothingRelevant: return .nothingRelevant
        case .visionUnsupported: return .visionUnsupported
        case .emptyContext: return .emptyContext
        default: break
        }
        // Historical order: an empty endpoint was reported as "no endpoint" before the message
        // keyword checks, whatever the message said.
        if baseURL.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty {
            return .noEndpoint
        }
        switch engineCode {
        case .invalidSettings, .unsupportedCapability: return .invalidSettings
        default: break
        }
        if let settingsError = error as? AISettingsError, let code = settingsError.auditCode {
            return code
        }
        return .other
    }

    /// Classify a stream error event from the stable AI code Rust assigned to it.
    ///
    /// The transport category (`offline`/`localServer`) still crosses separately for the offline
    /// hint, but the audit category is now the code's job. The mapping mirrors the old categories
    /// exactly: codes the audit vocabulary has no stream category for stay `providerError`.
    static func classifyStreamFailure(code: AiErrorCode) -> AIAuditCode {
        switch code {
        case .offline: return .offline
        case .localServer: return .localServer
        case .unauthorized: return .unauthorized
        case .rateLimited: return .rateLimited
        case .timeout: return .timeout
        case .httpStatus: return .httpError
        case .protocol: return .protocolError
        case .unreachable: return .unreachable
        // Rust's unsupported-capability message is "model lacks capability: …", which the old
        // stream classifier classified as providerError (it looked for "unsupported"). Keeping
        // that category is the behaviour-preserving mapping; the separate preparation path still
        // reports it as invalidSettings, as before.
        case .unsupportedCapability, .notConfigured, .invalidSettings, .emptyContext,
             .nothingRelevant, .visionUnsupported, .cancelled, .other:
            return .providerError
        }
    }
}

/// Pixel size of the picture the request carried. The image bytes themselves are never kept.
public struct AIAuditImage: Codable, Equatable, Sendable {
    public let widthPixels: Int
    public let heightPixels: Int

    public init(widthPixels: Int, heightPixels: Int) {
        self.widthPixels = widthPixels
        self.heightPixels = heightPixels
    }

    enum CodingKeys: String, CodingKey {
        case widthPixels = "width_px"
        case heightPixels = "height_px"
    }

    public var label: String { "\(widthPixels) × \(heightPixels) px" }
}

/// One append-only audit record.
///
/// The shape is the content guard: there is no field for document text, prompt text, question
/// or answer text, a file path, a document title, a provider message, or image bytes. A caller
/// cannot add content to a record without changing this type, which is a visible, reviewed act.
public struct AIAuditRecord: Codable, Equatable, Sendable {
    /// When the request attempt started.
    public let at: Date
    public let action: AIAuditAction
    /// Host only: never the full URL (a URL can contain a path the reader typed).
    public let host: String
    public let model: String
    /// Characters in the request body's system and user messages. Counts only.
    public let characters: Int
    /// 1-based page numbers whose text the request carried, sorted and de-duplicated.
    public let pages: [Int]
    public let image: AIAuditImage?
    public let outcome: AIAuditOutcome
    /// A fixed category, never free text. Nil for `sent` and `cancelled`.
    public let code: AIAuditCode?
    public let durationMilliseconds: Int

    public init(
        at: Date,
        action: AIAuditAction,
        host: String,
        model: String,
        characters: Int,
        pages: [Int],
        image: AIAuditImage?,
        outcome: AIAuditOutcome,
        code: AIAuditCode?,
        durationMilliseconds: Int
    ) {
        self.at = at
        self.action = action
        self.host = host
        self.model = model
        self.characters = characters
        self.pages = pages
        self.image = image
        self.outcome = outcome
        self.code = code
        self.durationMilliseconds = durationMilliseconds
    }

    enum CodingKeys: String, CodingKey {
        case at, action, host, model, characters, pages, image, outcome, code
        case durationMilliseconds = "duration_ms"
    }
}

// MARK: - Rust bridge

// The record schema, validation, attempt accounting, append/rotation and corrupt-line policy
// live in Rust (`lyra-reader-ai::audit`). The Swift layer only chooses the file location and
// presents the typed records; these conversions are the whole bridge.

extension AIAuditAction {
    init(_ action: AiAuditActionRecord) {
        switch action {
        case .summarise: self = .summarise
        case .selectionQuestion: self = .selectionQuestion
        case .translation: self = .translation
        case .documentChat: self = .documentChat
        case .regionQuestion: self = .regionQuestion
        case .summaryLayer: self = .summaryLayer
        }
    }

    var record: AiAuditActionRecord {
        switch self {
        case .summarise: return .summarise
        case .selectionQuestion: return .selectionQuestion
        case .translation: return .translation
        case .documentChat: return .documentChat
        case .regionQuestion: return .regionQuestion
        case .summaryLayer: return .summaryLayer
        }
    }
}

extension AIAuditOutcome {
    init(_ outcome: AiAuditOutcomeRecord) {
        switch outcome {
        case .sent: self = .sent
        case .refused: self = .refused
        case .failed: self = .failed
        case .cancelled: self = .cancelled
        }
    }

    var record: AiAuditOutcomeRecord {
        switch self {
        case .sent: return .sent
        case .refused: return .refused
        case .failed: return .failed
        case .cancelled: return .cancelled
        }
    }
}

extension AIAuditCode {
    init(_ code: AiAuditCodeRecord) {
        switch code {
        case .noEndpoint: self = .noEndpoint
        case .noApiKey: self = .noApiKey
        case .signedOut: self = .signedOut
        case .connectionChanged: self = .connectionChanged
        case .keychainUnavailable: self = .keychainUnavailable
        case .visionUnsupported: self = .visionUnsupported
        case .emptyContext: self = .emptyContext
        case .nothingRelevant: self = .nothingRelevant
        case .invalidSettings: self = .invalidSettings
        case .notConfigured: self = .notConfigured
        case .unauthorized: self = .unauthorized
        case .rateLimited: self = .rateLimited
        case .httpError: self = .httpError
        case .unreachable: self = .unreachable
        case .offline: self = .offline
        case .localServer: self = .localServer
        case .timeout: self = .timeout
        case .protocolError: self = .protocolError
        case .unsupportedCapability: self = .unsupportedCapability
        case .providerError: self = .providerError
        case .other: self = .other
        }
    }

    var record: AiAuditCodeRecord {
        switch self {
        case .noEndpoint: return .noEndpoint
        case .noApiKey: return .noApiKey
        case .signedOut: return .signedOut
        case .connectionChanged: return .connectionChanged
        case .keychainUnavailable: return .keychainUnavailable
        case .visionUnsupported: return .visionUnsupported
        case .emptyContext: return .emptyContext
        case .nothingRelevant: return .nothingRelevant
        case .invalidSettings: return .invalidSettings
        case .notConfigured: return .notConfigured
        case .unauthorized: return .unauthorized
        case .rateLimited: return .rateLimited
        case .httpError: return .httpError
        case .unreachable: return .unreachable
        case .offline: return .offline
        case .localServer: return .localServer
        case .timeout: return .timeout
        case .protocolError: return .protocolError
        case .unsupportedCapability: return .unsupportedCapability
        case .providerError: return .providerError
        case .other: return .other
        }
    }
}

extension AIAuditImage {
    init(_ image: AiAuditImageRecord) {
        self.init(
            widthPixels: Int(clamping: image.widthPx),
            heightPixels: Int(clamping: image.heightPx)
        )
    }

    var record: AiAuditImageRecord {
        AiAuditImageRecord(
            widthPx: Int64(clamping: widthPixels),
            heightPx: Int64(clamping: heightPixels)
        )
    }
}

extension AIAuditRecord {
    init(_ entry: AiAuditEntryRecord) {
        self.init(
            at: entry.at,
            action: AIAuditAction(entry.action),
            host: entry.host,
            model: entry.model,
            characters: Int(clamping: entry.characters),
            pages: entry.pages.map { Int(clamping: $0) },
            image: entry.image.map { AIAuditImage($0) },
            outcome: AIAuditOutcome(entry.outcome),
            code: entry.code.map { AIAuditCode($0) },
            durationMilliseconds: Int(clamping: entry.durationMs)
        )
    }

    var entry: AiAuditEntryRecord {
        AiAuditEntryRecord(
            at: at,
            action: action.record,
            host: host,
            model: model,
            characters: Int64(clamping: characters),
            pages: pages.map { Int64(clamping: $0) },
            image: image?.record,
            outcome: outcome.record,
            code: code?.record,
            durationMs: Int64(clamping: durationMilliseconds)
        )
    }
}

// MARK: - Storage

/// The local, bounded audit trail.
///
/// The file is `<application cache>/LyraReader/Audit/ai-requests.jsonl`, so it is per macOS
/// user and never beside a PDF. Each attempt appends one JSON line. At the bound the file is
/// rewritten with the newest records only; that rotation is the one non-append operation.
/// Clears truncate the file to zero bytes. The schema, bounds, rotation and corrupt-line policy
/// live in Rust; this class chooses the directory, keeps the observable list and shows errors.
@MainActor
public final class AIAuditTrail: ObservableObject {
    /// Newest records kept. The count bound and the byte bound are applied together.
    nonisolated public static let maximumRecords = 500
    /// Byte bound for the JSONL file (256 KiB).
    nonisolated public static let maximumBytes = 256 * 1024
    nonisolated public static var maximumKilobytes: Int { maximumBytes / 1024 }

    /// The app's cache directory, or the checks' explicit override.
    public static var defaultDirectory: URL {
        if let path = ProcessInfo.processInfo.environment["LYRA_READER_AI_AUDIT_DIR"],
           !path.isEmpty {
            return URL(fileURLWithPath: path, isDirectory: true)
        }
        return FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("LyraReader/Audit", isDirectory: true)
    }

    public static let shared = AIAuditTrail()

    /// Newest first, so the panel lists recent requests without reversing anything.
    @Published public private(set) var records: [AIAuditRecord] = []
    /// The last local read/write problem. The trail is best-effort: a failure to write must
    /// never fail the AI request itself.
    @Published public private(set) var lastError: String?

    public let fileURL: URL
    private let trail: LyraReaderAuditTrail

    public init(directory: URL? = nil, maxRecords: Int = AIAuditTrail.maximumRecords,
                maxBytes: Int = AIAuditTrail.maximumBytes) {
        let root = directory ?? Self.defaultDirectory
        self.fileURL = root.appendingPathComponent("ai-requests.jsonl", isDirectory: false)
        self.trail = LyraReaderAuditTrail(
            directory: root.path,
            maxRecords: UInt32(clamping: max(1, maxRecords)),
            maxBytes: UInt64(clamping: max(1, maxBytes))
        )
        reload()
    }

    public var isEmpty: Bool { records.isEmpty }

    /// Append one record, rotating first if this record would cross the bound.
    public func append(_ record: AIAuditRecord) {
        do {
            let outcome = try trail.append(entry: record.entry)
            records = outcome.records.map { AIAuditRecord($0) }
            lastError = outcome.rotationError.map {
                "The local audit trail could not be rotated: \($0)"
            }
        } catch {
            lastError = "The local audit record could not be written: \(Self.message(error))"
        }
    }

    /// Delete every record and truncate the file. The file stays in place (empty), so a reader
    /// can verify that clearing removed the bytes rather than moving them.
    public func clear() {
        records = []
        do {
            try trail.clear()
            lastError = nil
        } catch {
            lastError = "The local audit trail could not be cleared: \(Self.message(error))"
        }
    }

    /// Re-read the file. Used after an external truncation and by checks.
    public func reload() {
        let warning = trail.reload()
        // `reload` has already replaced the in-memory mirror from the file; only an earlier
        // panic can make `records` unreadable, and the warning above reports that state. The
        // file stays the source of truth for the next reload.
        records = (try? trail.records())?.map { AIAuditRecord($0) } ?? []
        if let warning {
            lastError = "The local audit trail could not be rotated: \(warning)"
        }
    }

    /// Start timing one request attempt. The attempt is only written when `finish` is called,
    /// so an abandoned preview never leaves a record.
    func begin(plan: AiPlanRecord, kind: AIAuditAction) -> AIAuditAttempt {
        let parts = plan.parts.map { part in
            AiAuditPlanPartRecord(
                index: part.index,
                characters: Int64(clamping: part.requestCharacters),
                pages: part.pages.map { Int64(clamping: $0) },
                imageWidthPx: part.image.map { Int64(clamping: $0.widthPx) },
                imageHeightPx: part.image.map { Int64(clamping: $0.heightPx) }
            )
        }
        let planRecord = AiAuditPlanRecord(
            endpoint: plan.endpoint,
            host: plan.host,
            model: plan.model,
            parts: parts
        )
        return AIAuditAttempt(
            trail: self,
            attempt: trail.begin(plan: planRecord, action: kind.record)
        )
    }

    /// Record an attempt refused before a plan could be built. A refusal always has zero
    /// characters and no pages: nothing left this Mac.
    func refuse(kind: AIAuditAction, host: String, model: String,
                code: AIAuditCode, startedAt: Date) {
        apply(trail.refuse(
            action: kind.record,
            host: host,
            model: model,
            code: code.record,
            startedAt: startedAt
        ))
    }

    /// Apply one attempt event: publish the records Rust returned and surface its errors.
    func apply(_ update: AiAuditAttemptUpdateRecord) {
        if let updated = update.records {
            records = updated.map { AIAuditRecord($0) }
        }
        if let error = update.writeError {
            lastError = "The local audit record could not be written: \(error)"
        } else if let error = update.rotationError {
            lastError = "The local audit trail could not be rotated: \(error)"
        } else if update.records != nil {
            lastError = nil
        }
    }

    private static func message(_ error: Error) -> String {
        switch error {
        case let AiAuditError.Write(message), let AiAuditError.Clear(message):
            return message
        default:
            return error.localizedDescription
        }
    }
}

/// The in-flight half of one attempt. One record is written per part that actually starts:
/// a plan with several parts is several outgoing requests, and the audit must not turn them into
/// one line. `markPartStarted` closes the previous part as sent (the transport only moves on
/// after it succeeded); the terminal event closes the current part with its real outcome.
///
/// **The duration anchor is the attempt's start, not the part's.** `AIAuditedRequestStart` is
/// entered when the reader's action is approved and the request is about to leave; the first
/// `partStarted` can arrive much later on a loaded machine (the worker queues, the poll loop is
/// scheduled late, or the provider is slow to respond). Timing from the part's own first event
/// reported 25 ms for a request that was actually open for 120 ms. Every record for one attempt
/// therefore carries the whole interval from approval to its terminal event, including the wait
/// before the transport produced its first part. Rust holds that anchor and the per-part
/// accounting; this wrapper only observes the transport events.
@MainActor
final class AIAuditAttempt {
    private let trail: AIAuditTrail
    private let attempt: LyraReaderAuditAttempt

    init(trail: AIAuditTrail, attempt: LyraReaderAuditAttempt) {
        self.trail = trail
        self.attempt = attempt
    }

    func markPartStarted(_ index: Int) {
        trail.apply(attempt.partStarted(index: UInt32(clamping: index)))
    }

    func finish(_ outcome: AIAuditOutcome, code: AIAuditCode?) {
        trail.apply(attempt.finish(outcome: outcome.record, code: code?.record))
    }
}

/// The one start site for audited AI transports.
///
/// Both the assistant panel and the in-place translator build their transport inside the
/// closure; this function appends the attempt before the transport exists, wraps the handle, and
/// turns a start failure into a `refused` record. There is deliberately no second audit path.
@MainActor
enum AIAuditedRequestStart {
    static func start(
        plan: AiPlanRecord,
        kind: AIAuditAction,
        audit: AIAuditTrail,
        makeHandle: () throws -> any AIChatHandle
    ) throws -> any AIChatHandle {
        let attempt = audit.begin(plan: plan, kind: kind)
        do {
            return AIAuditedChatHandle(base: try makeHandle(), attempt: attempt)
        } catch {
            attempt.finish(.refused, code: AIAuditCode.classifyStartFailure(error))
            throw error
        }
    }
}

/// Wraps the transport handle so every AI request — API-key, ChatGPT plan, or one unit of a
/// layered-summary batch — inherits the same audit hook. A handle is created only after a
/// previewed plan is approved; it observes the same terminal events the panel does.
@MainActor
final class AIAuditedChatHandle: AIChatHandle {
    private let base: any AIChatHandle
    private let attempt: AIAuditAttempt
    private var recorded = false
    /// Events drained during cancel for the audit. They are handed back to the panel's poll loop
    /// on its next poll, so auditing a queued part does not steal it from the UI.
    private var replayed: [AIStreamEvent] = []

    init(base: any AIChatHandle, attempt: AIAuditAttempt) {
        self.base = base
        self.attempt = attempt
    }

    func poll() -> [AIStreamEvent] {
        var events = replayed
        replayed = []
        let fresh = base.poll()
        observe(fresh)
        events.append(contentsOf: fresh)
        // A finished base may still deliver its last events in a final poll (the handle contract
        // says so). Asking once more before calling it a failure is what keeps this wrapper from
        // recording `failed` for a request whose `.done` arrives on that poll.
        if base.isFinished && !recorded {
            let remaining = base.poll()
            if !remaining.isEmpty {
                events.append(contentsOf: remaining)
                observe(remaining)
            }
        }
        // A transport that stops without a terminal event is a failure, not a silent success.
        if base.isFinished && !recorded {
            record(.failed, code: .providerError)
        }
        return events
    }

    private func observe(_ events: [AIStreamEvent]) {
        for event in events {
            switch event {
            case .partStarted(let index, _, _):
                attempt.markPartStarted(Int(index))
            case .done:
                record(.sent, code: nil)
            case .error(_, let cancelled, _, let code):
                if cancelled {
                    record(.cancelled, code: nil)
                } else {
                    record(.failed, code: AIAuditCode.classifyStreamFailure(code: code))
                }
            default:
                break
            }
        }
    }

    func cancel() {
        base.cancel()
        // The transport may have queued `partStarted` (and even a delta or a terminal event)
        // before cancel closed it. Draining those events is what keeps a cancelled request from
        // being recorded as a zero-character refusal: it did start, and the audit must say so.
        // `poll()` is deliberately not used here — its "finished without a terminal event is a
        // failure" fallback would mislabel the cancellation.
        drainPendingEvents()
        record(.cancelled, code: nil)
    }

    /// Observe the events the transport produced before cancel closed it.
    ///
    /// Bounded: a transport that never stops yielding events must not spin the main actor, and a
    /// terminal event stops the drain early because it already recorded the attempt.
    private func drainPendingEvents() {
        for _ in 0..<64 where !recorded {
            let events = base.poll()
            if events.isEmpty { return }
            observe(events)
            replayed.append(contentsOf: events)
        }
    }

    var isFinished: Bool { base.isFinished }

    private func record(_ outcome: AIAuditOutcome, code: AIAuditCode?) {
        guard !recorded else { return }
        recorded = true
        attempt.finish(outcome, code: code)
    }
}

// MARK: - Panel copy

/// The reader-facing audit section and what-is-sent inventory. Kept as constants so the checks
/// can assert the inventory against the prompts the builders actually produce.
public enum AIAuditPanelCopy {
    public static let sectionTitle = "Local audit trail"
    public static let note = """
    Stored only on this Mac, in the application cache. Each entry records one outgoing request: \
    when, the action, endpoint host, model, characters sent, pages, image size, outcome and \
    duration. It never records document text, questions, answers, file paths, document names, \
    or image bytes. Nothing in this trail is uploaded or reported anywhere.
    """
    public static let bounds = "Newest \(AIAuditTrail.maximumRecords) entries or \(AIAuditTrail.maximumKilobytes) KiB are kept; older entries are dropped."
    public static let empty = "No requests recorded yet."
    public static let clearButton = "Clear Audit Trail…"
    public static let clearConfirmationTitle = "Clear the local audit trail?"
    public static let clearConfirmationMessage = "This permanently deletes every audit entry on this Mac. It cannot be undone, and nothing is sent anywhere."
    public static let whatIsSentTitle = "What AI requests send"
    /// Derived from `chat.rs` prompt builders and the two transports (see the checks). Every line
    /// here is asserted against a real preview, not aspirational copy.
    public static let whatIsSent: [String] = [
        "Selected text. A selection question also carries the current page's text and related passages; a selection summary or translation carries only the selection.",
        "Page text: the current page for a page summary (plus related passages), every page for a whole-document summary, up to six retrieved passages for document chat, and the selected region's text for a region question.",
        "The layered summary's abstract sample, section text and page text, one bounded request per entry.",
        "The part summaries you already saw, when you send the consolidation request.",
        "The selected region's picture, when image input is on (both connections carry the same capture).",
        "Your question, and for document chat the last six question/answer turns.",
        "The document's display name (the file name without its path) in the prompts that name the document.",
        "The instruction prompts, the model name and the generation settings.",
    ]
    public static let neverSentTitle = "What AI requests never send"
    public static let neverSent: [String] = [
        "The PDF file itself, its embedded files or its attachments.",
        "The file path or folder name.",
        "Annotations, notes, highlights, bookmarks or ink.",
        "Reading history, recent documents, or any document you did not ask about.",
        "A region picture when image input is off.",
        "Any further bytes after you cancel.",
    ]
    public static let wholeDocumentNote = "A whole-document summary does send the extracted text of every page, split across requests. The PDF file is never uploaded."
}

import AppKit
import Foundation
import LyraReaderBindings

/// The stable classification of an open failure the reader can act on.
///
/// It is read from the typed FFI error variant, never from an English message: the engine
/// distinguishes "a password is required" from "the supplied password was rejected" at the
/// boundary, and every other open failure is reported as unreadable/not-a-PDF.
public enum PDFOpenFailure: Equatable, Sendable {
    /// The document is encrypted and the open was attempted without a password.
    case passwordRequired
    /// The document rejected the non-empty password that was submitted.
    case wrongPassword
    /// A missing, corrupt, unsupported or otherwise unreadable file.
    case unreadable
}

public extension LyraReaderFfiError {
    /// The open-failure state carried by this error.
    var pdfOpenFailure: PDFOpenFailure {
        switch self {
        case .Password(_, let kind, _):
            return kind == .wrong ? .wrongPassword : .passwordRequired
        case .Document, .Backend, .InvalidArgument, .Ai:
            return .unreadable
        }
    }
}

/// One secure prompt, kept open across wrong-password attempts.
///
/// `requestPassword(reportingWrongPassword:)` blocks until the reader submits or cancels. The
/// caller owns the retry loop: after a rejected password it calls the same session again with
/// `reportingWrongPassword: true`, so a wrong password updates one dialog instead of opening a
/// second system alert. `dismiss()` must be called exactly once when the attempt ends.
@MainActor
public protocol PDFPasswordPromptSession: AnyObject {
    /// Shows the prompt and returns the submitted password, or nil when cancelled.
    ///
    /// The first call presents the dialog; later calls re-run the same dialog, showing the inline
    /// wrong-password message when `reportingWrongPassword` is true.
    func requestPassword(reportingWrongPassword: Bool) -> String?
    /// Orders the prompt out and discards the field contents.
    func dismiss()
}

/// Creates a secure prompt for one open attempt.
@MainActor
public protocol PDFPasswordPrompting: AnyObject {
    func makeSession(for url: URL) -> PDFPasswordPromptSession
}

/// The production prompt: a native modal panel owned by this process.
@MainActor
public final class AppKitPDFPasswordPrompter: PDFPasswordPrompting {
    public init() {}

    public func makeSession(for url: URL) -> PDFPasswordPromptSession {
        AppKitPDFPasswordPromptSession(documentURL: url)
    }
}

/// The native secure password dialog.
///
/// It is a custom `NSPanel` rather than an `NSAlert` with an accessory view: the panel stays on
/// screen and is re-run for a wrong password, so the reader sees one dialog with inline feedback,
/// not a sequence of system alerts. Enter submits (the field's action and the Open button's
/// return key equivalent), Escape cancels, and the text field is always an `NSSecureTextField`.
@MainActor
public final class PDFPasswordPanel: NSPanel, NSWindowDelegate {
    public let secureField = NSSecureTextField()
    public let openButton = NSButton()
    public let cancelButton = NSButton()
    public let errorLabel = NSTextField(labelWithString: "")
    public let documentName: String

    /// Called with a non-empty password when the reader submits.
    public var onSubmit: ((String) -> Void)?
    /// Called when the reader cancels (button, Escape or the window's close request).
    public var onCancel: (() -> Void)?

    public init(documentName: String) {
        self.documentName = documentName
        super.init(
            contentRect: NSRect(x: 0, y: 0, width: 420, height: 214),
            styleMask: [.titled],
            backing: .buffered,
            defer: false
        )
        title = String(localized: "Password required")
        isReleasedWhenClosed = false
        isMovableByWindowBackground = true
        level = .modalPanel
        animationBehavior = .none
        buildContent()
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { return nil }

    public convenience init(documentURL: URL) {
        self.init(documentName: documentURL.lastPathComponent)
    }

    /// Visible state of the inline error. Exposed for the native checks.
    public var isShowingInlineError: Bool { !errorLabel.isHidden }

    /// The value the reader typed. `NSSecureTextField` is the only field; there is no plain-text
    /// fallback and no second copy of the value in the panel.
    public var submittedPassword: String { secureField.stringValue }

    public func showWrongPassword() {
        showInlineError(String(localized: "That password didn’t open the document. Try again."))
        secureField.currentEditor()?.selectAll(nil)
    }

    public func showMissingPassword() {
        showInlineError(String(localized: "Enter the password to open this document."))
    }

    public func clearInlineError() {
        errorLabel.stringValue = ""
        errorLabel.isHidden = true
        errorLabel.setAccessibilityLabel(nil)
    }

    /// Submit action shared by the Open button and the secure field's Return handling.
    ///
    /// Exposed (and `@objc`) so the checks can exercise exactly the action AppKit invokes; it
    /// never stops the modal session itself — the session owns that boundary.
    @objc public func submitPassword() {
        let password = secureField.stringValue
        guard !password.isEmpty else {
            showMissingPassword()
            return
        }
        onSubmit?(password)
    }

    @objc public func cancelPassword() {
        onCancel?()
    }

    public override func cancelOperation(_ sender: Any?) {
        cancelPassword()
    }

    public func windowShouldClose(_ sender: NSWindow) -> Bool {
        cancelPassword()
        return false
    }

    private func showInlineError(_ message: String) {
        errorLabel.stringValue = message
        errorLabel.isHidden = false
        errorLabel.setAccessibilityLabel(message)
    }

    private func buildContent() {
        let content = NSView(frame: NSRect(x: 0, y: 0, width: 420, height: 214))

        let titleLabel = NSTextField(labelWithString: String(localized: "Password required"))
        titleLabel.font = .systemFont(ofSize: 15, weight: .semibold)
        titleLabel.translatesAutoresizingMaskIntoConstraints = false

        let informationLabel = NSTextField(
            labelWithString: String(localized: "Enter the password for “\(documentName)”.")
        )
        informationLabel.font = .systemFont(ofSize: 12)
        informationLabel.textColor = .secondaryLabelColor
        informationLabel.lineBreakMode = .byWordWrapping
        informationLabel.maximumNumberOfLines = 2
        informationLabel.translatesAutoresizingMaskIntoConstraints = false

        secureField.placeholderString = String(localized: "Password")
        secureField.font = .systemFont(ofSize: 13)
        secureField.translatesAutoresizingMaskIntoConstraints = false
        secureField.setAccessibilityLabel(String(localized: "Document password"))
        secureField.target = self
        secureField.action = #selector(submitPassword)

        errorLabel.font = .systemFont(ofSize: 11)
        errorLabel.textColor = .systemRed
        errorLabel.lineBreakMode = .byWordWrapping
        errorLabel.maximumNumberOfLines = 2
        errorLabel.isHidden = true
        errorLabel.translatesAutoresizingMaskIntoConstraints = false

        cancelButton.title = String(localized: "Cancel")
        cancelButton.bezelStyle = .rounded
        cancelButton.target = self
        cancelButton.action = #selector(cancelPassword)
        cancelButton.keyEquivalent = "\u{1b}"
        cancelButton.translatesAutoresizingMaskIntoConstraints = false

        openButton.title = String(localized: "Open")
        openButton.bezelStyle = .rounded
        openButton.target = self
        openButton.action = #selector(submitPassword)
        openButton.keyEquivalent = "\r"
        openButton.translatesAutoresizingMaskIntoConstraints = false

        content.addSubview(titleLabel)
        content.addSubview(informationLabel)
        content.addSubview(secureField)
        content.addSubview(errorLabel)
        content.addSubview(cancelButton)
        content.addSubview(openButton)

        NSLayoutConstraint.activate([
            titleLabel.topAnchor.constraint(equalTo: content.topAnchor, constant: 20),
            titleLabel.leadingAnchor.constraint(equalTo: content.leadingAnchor, constant: 20),
            titleLabel.trailingAnchor.constraint(equalTo: content.trailingAnchor, constant: -20),

            informationLabel.topAnchor.constraint(equalTo: titleLabel.bottomAnchor, constant: 6),
            informationLabel.leadingAnchor.constraint(equalTo: titleLabel.leadingAnchor),
            informationLabel.trailingAnchor.constraint(equalTo: titleLabel.trailingAnchor),

            secureField.topAnchor.constraint(equalTo: informationLabel.bottomAnchor, constant: 12),
            secureField.leadingAnchor.constraint(equalTo: titleLabel.leadingAnchor),
            secureField.trailingAnchor.constraint(equalTo: titleLabel.trailingAnchor),
            secureField.heightAnchor.constraint(equalToConstant: 24),

            errorLabel.topAnchor.constraint(equalTo: secureField.bottomAnchor, constant: 6),
            errorLabel.leadingAnchor.constraint(equalTo: titleLabel.leadingAnchor),
            errorLabel.trailingAnchor.constraint(equalTo: titleLabel.trailingAnchor),
            errorLabel.heightAnchor.constraint(equalToConstant: 30),

            openButton.trailingAnchor.constraint(equalTo: titleLabel.trailingAnchor),
            openButton.bottomAnchor.constraint(equalTo: content.bottomAnchor, constant: -18),
            openButton.widthAnchor.constraint(equalToConstant: 90),

            cancelButton.trailingAnchor.constraint(equalTo: openButton.leadingAnchor, constant: -8),
            cancelButton.centerYAnchor.constraint(equalTo: openButton.centerYAnchor),
            cancelButton.widthAnchor.constraint(equalToConstant: 90),
        ])

        contentView = content
        initialFirstResponder = secureField
        self.delegate = self
    }
}

/// A modal session around one `PDFPasswordPanel`.
@MainActor
public final class AppKitPDFPasswordPromptSession: PDFPasswordPromptSession {
    private let panel: PDFPasswordPanel
    private var hasPresented = false
    private var submittedPassword: String?
    private var finished = false

    init(documentURL: URL) {
        panel = PDFPasswordPanel(documentURL: documentURL)
        panel.onSubmit = { [weak self] password in
            guard let self else { return }
            submittedPassword = password
            finish(.OK)
        }
        panel.onCancel = { [weak self] in
            self?.finish(.cancel)
        }
    }

    public func requestPassword(reportingWrongPassword: Bool) -> String? {
        if reportingWrongPassword {
            panel.showWrongPassword()
        } else if hasPresented {
            panel.clearInlineError()
        }
        submittedPassword = nil
        finished = false
        if !hasPresented {
            panel.center()
            hasPresented = true
        }
        panel.makeKeyAndOrderFront(nil)
        panel.makeFirstResponder(panel.secureField)
        let response = NSApp.runModal(for: panel)
        return response == .OK ? submittedPassword : nil
    }

    public func dismiss() {
        panel.onSubmit = nil
        panel.onCancel = nil
        panel.orderOut(nil)
        panel.secureField.stringValue = ""
        submittedPassword = nil
        hasPresented = false
    }

    private func finish(_ response: NSApplication.ModalResponse) {
        guard !finished else { return }
        finished = true
        NSApp.stopModal(withCode: response)
    }
}

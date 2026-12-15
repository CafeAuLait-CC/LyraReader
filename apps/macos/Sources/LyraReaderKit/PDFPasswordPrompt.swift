import AppKit
import Foundation
import SwiftUI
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

/// The caller owns the retry loop and dismisses the same prompt once on exit.
@MainActor
public protocol PDFPasswordPromptSession: AnyObject {
    func requestPassword(reportingWrongPassword: Bool) -> String?
    func dismiss()
}

@MainActor
public protocol PDFPasswordPrompting: AnyObject {
    func makeSession(for url: URL) -> PDFPasswordPromptSession
}

@MainActor
public final class AppKitPDFPasswordPrompter: PDFPasswordPrompting {
    private weak var window: NSWindow?

    public init(window: NSWindow?) {
        self.window = window
    }

    public func makeSession(for url: URL) -> PDFPasswordPromptSession {
        AppKitPDFPasswordPromptSession(window: window, documentURL: url)
    }
}

/// Keep the secure editor out of SwiftUI state. The hosting view covers the entire content
/// area, including both panes and the titlebar, without unmounting the reader underneath.
@MainActor
final class AppKitPDFPasswordPromptSession: NSObject, PDFPasswordPromptSession, ObservableObject,
    NSTextFieldDelegate {
    let documentName: String
    let field = NSSecureTextField()
    @Published private(set) var error: String?
    @Published private(set) var focused = false
    private weak var window: NSWindow?
    private weak var priorResponder: NSResponder?
    private weak var overlay: NSView?
    private var submittedPassword: String?

    init(window: NSWindow?, documentURL: URL) {
        self.window = window
        documentName = documentURL.lastPathComponent
        super.init()
        field.isBordered = false
        field.drawsBackground = false
        field.focusRingType = .none
        field.font = .systemFont(ofSize: 15)
        field.textColor = LyraReaderTheme.textPrimaryColor
        let label = String(localized: "Password", bundle: readerResources)
        field.placeholderAttributedString = NSAttributedString(
            string: label, attributes: [.foregroundColor: NSColor(LyraReaderTheme.textPlaceholder)])
        field.setAccessibilityLabel(label)
        field.delegate = self
        field.target = self
        field.action = #selector(submit)
    }

    func requestPassword(reportingWrongPassword: Bool) -> String? {
        guard let window, let content = window.contentView, NSApp.modalWindow !== window else {
            return nil
        }
        if overlay == nil {
            priorResponder = window.firstResponder
            let host = NSHostingView(rootView: PDFPasswordScreen(session: self))
            host.sizingOptions = []
            host.safeAreaRegions = []
            host.frame = content.bounds
            host.autoresizingMask = [.width, .height]
            content.addSubview(host, positioned: .above, relativeTo: nil)
            overlay = host
            NotificationCenter.default.addObserver(self, selector: #selector(cancel),
                name: NSWindow.willCloseNotification, object: window)
            window.makeKeyAndOrderFront(nil)
            host.layoutSubtreeIfNeeded()
        }
        window.makeFirstResponder(field)
        focused = field.currentEditor() != nil
        if reportingWrongPassword {
            showError(String(localized: "Invalid password", bundle: readerResources))
            field.currentEditor()?.selectAll(nil)
        }
        // Keep the synchronous open transaction intact. Only the existing reader window
        // participates in the modal loop. No panel or sheet is created.
        defer { submittedPassword = nil }
        return NSApp.runModal(for: window) == .OK ? submittedPassword : nil
    }

    func dismiss() {
        NotificationCenter.default.removeObserver(self)
        field.abortEditing()
        field.stringValue = ""
        overlay?.removeFromSuperview()
        window?.makeFirstResponder(priorResponder)
    }

    @objc func submit() {
        let password = field.currentEditor()?.string ?? field.stringValue
        guard !password.isEmpty else {
            window?.makeFirstResponder(field)
            showError(String(localized: "Enter the password to open this document.", bundle: readerResources))
            return
        }
        submittedPassword = password
        NSApp.stopModal(withCode: .OK)
    }

    @objc func cancel() {
        NSApp.stopModal(withCode: .cancel)
    }

    func control(_ control: NSControl, textView: NSTextView, doCommandBy command: Selector) -> Bool {
        guard command == #selector(NSResponder.cancelOperation(_:)) else { return false }
        cancel()
        return true
    }

    func controlTextDidBeginEditing(_ notification: Notification) { focused = true }
    func controlTextDidEndEditing(_ notification: Notification) { focused = false }
    func controlTextDidChange(_ notification: Notification) { error = nil }

    private func showError(_ message: String) {
        error = message
        NSAccessibility.post(element: field, notification: .announcementRequested, userInfo: [
            .announcement: message, .priority: NSAccessibilityPriorityLevel.high.rawValue
        ])
    }
}

private struct PasswordEditor: NSViewRepresentable {
    let field: NSSecureTextField
    func makeNSView(context: Context) -> NSSecureTextField { field }
    func updateNSView(_ view: NSSecureTextField, context: Context) {}
}

private struct PDFPasswordScreen: View {
    @ObservedObject var session: AppKitPDFPasswordPromptSession
    @ObservedObject private var appearance = ReadingAppearanceStore.shared

    var body: some View {
        VStack(spacing: 0) {
            Image(systemName: "lock.fill")
                .font(.system(size: 28, weight: .medium))
                .foregroundStyle(LyraReaderTheme.accent)
                .accessibilityHidden(true)
                .padding(.bottom, 16)
            Text("Password required", bundle: readerResources)
                .font(.system(size: 22, weight: .semibold))
                .foregroundStyle(LyraReaderTheme.textPrimary)
            Text("Enter the password for “\(session.documentName)”.", bundle: readerResources)
                .font(.system(size: 14))
                .foregroundStyle(LyraReaderTheme.textSecondary)
                .multilineTextAlignment(.center)
                .lineLimit(2)
                .truncationMode(.middle)
                .padding(.top, 7)
                .padding(.bottom, 24)
            PasswordEditor(field: session.field)
                .frame(height: 22)
                .padding(.horizontal, 13)
                .frame(height: 42)
                .background(LyraReaderTheme.fieldBg, in: RoundedRectangle(cornerRadius: 9))
                .overlay(RoundedRectangle(cornerRadius: 9).strokeBorder(
                    session.focused ? LyraReaderTheme.focusRing : LyraReaderTheme.controlBorder,
                    lineWidth: session.focused ? 2 : 1))
            Text(verbatim: session.error ?? "")
                .font(.system(size: 12))
                .foregroundStyle(LyraReaderTheme.errorFg)
                .multilineTextAlignment(.center)
                .frame(height: 30)
            Button(action: session.submit) { Text("Unlock", bundle: readerResources) }
                .buttonStyle(ReaderPanelButtonStyle(prominent: true))
                .frame(width: 124)
                .keyboardShortcut(.defaultAction)
        }
        .frame(width: 352)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .background(LyraReaderTheme.emptyBg)
        .onExitCommand(perform: session.cancel)
        .environment(\.colorScheme, appearance.mode.colorScheme)
    }
}

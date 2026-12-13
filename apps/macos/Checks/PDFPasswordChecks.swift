import AppKit
import Foundation
import LyraReaderBindings
import LyraReaderKit

/// Deterministic prompt double: each session returns the scripted responses in order, records
/// whether the shell asked it to show the wrong-password message, and records dismissal.
@MainActor
private final class ScriptedPasswordSession: PDFPasswordPromptSession {
    private var responses: [String?]
    private(set) var wrongPasswordReports: [Bool] = []
    private(set) var dismissCount = 0

    init(_ responses: [String?]) {
        self.responses = responses
    }

    func requestPassword(reportingWrongPassword: Bool) -> String? {
        wrongPasswordReports.append(reportingWrongPassword)
        guard !responses.isEmpty else { return nil }
        return responses.removeFirst()
    }

    func dismiss() {
        dismissCount += 1
    }
}

@MainActor
private final class ScriptedPasswordPrompter: PDFPasswordPrompting {
    private var pendingSessions: [ScriptedPasswordSession]
    private(set) var createdSessions: [ScriptedPasswordSession] = []
    private(set) var requestedURLs: [URL] = []

    init(_ sessions: [ScriptedPasswordSession]) {
        pendingSessions = sessions
    }

    func makeSession(for url: URL) -> PDFPasswordPromptSession {
        requestedURLs.append(url)
        guard !pendingSessions.isEmpty else {
            // A prompt nobody expected. The check that asserts "no prompt" fails on the count;
            // returning an empty session keeps the test deterministic instead of trapping.
            let unexpected = ScriptedPasswordSession([nil])
            createdSessions.append(unexpected)
            return unexpected
        }
        let session = pendingSessions.removeFirst()
        createdSessions.append(session)
        return session
    }
}

extension ReaderChecks {
    // MARK: - Encrypted PDF password opening

    /// A password-protected PDF opens only through the secure prompt, a wrong password keeps
    /// the reader in that prompt, cancelling leaves no tab or dirty state, and the ordinary
    /// (unencrypted/empty-password) flow never prompts.
    @MainActor static func pdfPasswordChecks(root: URL) async throws {
        let fixture = root.appendingPathComponent("tests/fixtures/password-protected.pdf")
        let ordinary = root.appendingPathComponent("tests/fixtures/text-page.pdf")
        let correct = "lyra-reader-test-password"
        let wrong = "definitely-not-the-password"
        let fixtureBeforeWrongPasswords = try Data(contentsOf: fixture)

        // ── The native dialog: secure field, Cancel/Open, Enter submits, inline error ──────
        let panel = PDFPasswordPanel(documentURL: fixture)
        require(panel.secureField is NSSecureTextField,
                "the password prompt uses NSSecureTextField")
        require(panel.openButton.title == "Open" && panel.cancelButton.title == "Cancel",
                "the prompt offers Cancel and Open")
        require(panel.openButton.keyEquivalent == "\r",
                "Return submits the password prompt")
        require(panel.cancelButton.keyEquivalent == "\u{1b}",
                "Escape cancels the password prompt")
        require(panel.secureField.target === panel
                    && panel.secureField.action == #selector(PDFPasswordPanel.submitPassword),
                "Return in the secure field reaches the same submit action as Open")
        require(!panel.isShowingInlineError,
                "the prompt starts without an error message")
        require(panel.documentName == fixture.lastPathComponent,
                "the prompt names the document it will open")

        var submitted: [String] = []
        var cancelled = false
        panel.onSubmit = { submitted.append($0) }
        panel.onCancel = { cancelled = true }

        panel.secureField.stringValue = ""
        panel.submitPassword()
        require(submitted.isEmpty && panel.isShowingInlineError,
                "an empty password is refused inline instead of being sent to the engine")

        panel.secureField.stringValue = "typed-secret"
        _ = NSApp.sendAction(
            panel.secureField.action!, to: panel.secureField.target, from: panel.secureField)
        require(submitted == ["typed-secret"],
                "the Enter action submits the typed password")

        panel.showWrongPassword()
        require(panel.isShowingInlineError
                    && panel.errorLabel.stringValue.localizedCaseInsensitiveContains("try again"),
                "a wrong password shows an inline retry message")
        require(!panel.errorLabel.stringValue.contains("typed-secret")
                    && !panel.errorLabel.stringValue.contains(correct),
                "the inline error never contains a password")
        require(panel.secureField.stringValue == "typed-secret",
                "the same prompt keeps its field for the retry")

        panel.cancelOperation(nil)
        require(cancelled, "Cancel/Escape is reported as a cancellation")
        panel.cancelPassword()
        require(cancelled, "the Cancel action is reported as a cancellation")
        panel.onSubmit = nil
        panel.onCancel = nil

        // ── Rust classification: required vs wrong vs unreadable, no message-prefix guessing ──
        do {
            let engine = try RustEngine()
            do {
                _ = try engine.openDocument(at: fixture)
                require(false, "the password-protected fixture must not open without a password")
            } catch {
                let failure = (error as? LyraReaderFfiError)?.pdfOpenFailure
                require(failure == .passwordRequired,
                        "the engine reports a required password as a typed failure, got \(String(describing: failure))")
                require(!error.localizedDescription.contains(correct),
                        "the required-password error never contains the password")
            }
        }
        do {
            let engine = try RustEngine()
            do {
                _ = try engine.openDocument(at: fixture, password: wrong)
                require(false, "a wrong password must not open the fixture")
            } catch {
                let failure = (error as? LyraReaderFfiError)?.pdfOpenFailure
                require(failure == .wrongPassword,
                        "a rejected password is classified as wrong, got \(String(describing: failure))")
                require(!error.localizedDescription.contains(wrong),
                        "the wrong-password error never contains the submitted password")
            }
        }
        do {
            let engine = try RustEngine()
            let loaded = try engine.openDocument(at: fixture, password: correct)
            require(loaded.pageCount == 1,
                    "the correct password opens the encrypted fixture")
            let bytes = try Data(contentsOf: fixture)
            require(bytes.starts(with: Data("%PDF-".utf8)),
                    "the password-protected fixture is a real PDF")
        }
        do {
            let engine = try RustEngine()
            let loaded = try engine.openDocument(at: ordinary)
            require(loaded.pageCount == 1,
                    "an unencrypted PDF still opens through the password-less convenience")
        }
        let fixtureAfterWrongPasswords = try Data(contentsOf: fixture)
        require(fixtureAfterWrongPasswords == fixtureBeforeWrongPasswords,
                "a failed password open never writes the source document")
        do {
            let broken = FileManager.default.temporaryDirectory
                .appendingPathComponent("lyra-password-not-a-pdf-\(UUID()).pdf")
            try Data("not a PDF".utf8).write(to: broken)
            defer { try? FileManager.default.removeItem(at: broken) }
            let engine = try RustEngine()
            do {
                _ = try engine.openDocument(at: broken)
                require(false, "a non-PDF must not open")
            } catch {
                require((error as? LyraReaderFfiError)?.pdfOpenFailure == .unreadable,
                        "a non-PDF stays a generic unreadable failure")
            }
        }

        // ── The real shell path: one secure prompt, wrong password retries inline ───────────
        do {
            let session = ScriptedPasswordSession([wrong, correct])
            let prompter = ScriptedPasswordPrompter([session])
            let state = AppState(engine: try RustEngine(), passwordPrompter: prompter)
            state.setViewportSize(CGSize(width: 900, height: 650))
            let opened = state.newTab(url: fixture)
            require(opened, "the shell opens the encrypted fixture after the correct password")
            require(state.document?.pageCount == 1 && state.tabs.count == 1,
                    "the correct password creates exactly one document tab")
            require(state.lastError == nil, "a successful password open leaves no alert")
            require(session.wrongPasswordReports == [false, true],
                    "the second prompt attempt is the wrong-password state of the same session")
            require(session.dismissCount == 1,
                    "the prompt is dismissed exactly once after the successful open")
            require(!state.statusMessage.contains(correct)
                        && !(state.lastError ?? "").contains(correct),
                    "the opened state does not expose the submitted password")
        }

        // ── Cancel: no tab, no document, no dirty state, no error alert ─────────────────────
        do {
            let session = ScriptedPasswordSession([nil])
            let prompter = ScriptedPasswordPrompter([session])
            let state = AppState(engine: try RustEngine(), passwordPrompter: prompter)
            state.setViewportSize(CGSize(width: 900, height: 650))
            require(!state.newTab(url: fixture),
                    "cancelling the password prompt does not open the document")
            require(state.document == nil && state.tabs.isEmpty && state.activeTabIndex == nil,
                    "cancelling leaves no tab or document behind")
            require(state.lastError == nil && !state.isErrorAlertPresented,
                    "cancelling is not reported as an error")
            require(!state.hasUnsavedDocumentChanges,
                    "cancelling leaves no dirty state")
            require(state.lastOpenWasCancelled,
                    "the coordinator can tell cancellation from a failed open")
            require(session.wrongPasswordReports == [false] && session.dismissCount == 1,
                    "a first-attempt cancel shows one clean prompt and dismisses it")
            require(state.statusMessage.localizedCaseInsensitiveContains("cancelled"),
                    "the status line says the open was cancelled, not that it failed")
        }

        // ── Wrong then cancel: the same prompt, then no tab and no error ────────────────────
        do {
            let session = ScriptedPasswordSession([wrong, nil])
            let prompter = ScriptedPasswordPrompter([session])
            let state = AppState(engine: try RustEngine(), passwordPrompter: prompter)
            state.setViewportSize(CGSize(width: 900, height: 650))
            require(!state.newTab(url: fixture),
                    "cancelling after a wrong password leaves the document closed")
            require(state.tabs.isEmpty && state.document == nil && state.lastError == nil,
                    "wrong-then-cancel leaves no tab, document or alert")
            require(!state.hasUnsavedDocumentChanges,
                    "wrong-then-cancel leaves no dirty state")
            require(session.wrongPasswordReports == [false, true] && session.dismissCount == 1,
                    "wrong-then-cancel reuses one session with the inline error")
        }

        // ── Cancelling must not disturb the document already on screen ─────────────────────
        do {
            let session = ScriptedPasswordSession([nil])
            let prompter = ScriptedPasswordPrompter([session])
            let state = AppState(engine: try RustEngine(), passwordPrompter: prompter)
            state.setViewportSize(CGSize(width: 900, height: 650))
            require(state.newTab(url: ordinary), "the ordinary PDF opens before the cancelled one")
            let beforeID = state.document?.id
            let beforeTabs = state.tabs.count
            require(!state.newTab(url: fixture),
                    "cancelling the encrypted open fails without replacing the document")
            require(state.document?.id == beforeID && state.tabs.count == beforeTabs,
                    "the existing document and tab survive a cancelled password prompt")
            require(state.lastError == nil, "the surviving document shows no new error alert")
        }

        // ── Ordinary and empty-user-password files never prompt ─────────────────────────────
        do {
            let prompter = ScriptedPasswordPrompter([])
            let state = AppState(engine: try RustEngine(), passwordPrompter: prompter)
            state.setViewportSize(CGSize(width: 900, height: 650))
            require(state.newTab(url: ordinary), "an ordinary PDF opens with no prompt")
            let emptyPasswordEncrypted = root.appendingPathComponent(
                "tests/fixtures/form-fields-encrypted.pdf")
            require(state.newTab(url: emptyPasswordEncrypted),
                    "an empty-user-password encrypted PDF opens with no prompt")
            require(prompter.createdSessions.isEmpty && prompter.requestedURLs.isEmpty,
                    "neither ordinary nor empty-password files create a password session")
        }

        // ── MockEngine: drag/drop, recent, launch delivery and generic failure paths ────────
        do {
            let engine = MockEngine()
            engine.requirePassword(correct, for: fixture)
            let session = ScriptedPasswordSession([correct])
            let prompter = ScriptedPasswordPrompter([session])
            let state = AppState(engine: engine, passwordPrompter: prompter)
            state.setViewportSize(CGSize(width: 900, height: 650))
            let opener = DocumentOpenCoordinator(state: state)
            require(opener.acceptDrop([fixture]), "a dropped encrypted PDF prompts and opens")
            require(state.document?.url?.standardizedFileURL == fixture.standardizedFileURL,
                    "the drop path uses the same shell open flow")
            require(session.wrongPasswordReports == [false],
                    "the drop path asked once with a clean prompt")
        }
        do {
            let engine = MockEngine()
            engine.requirePassword(correct, for: fixture)
            let session = ScriptedPasswordSession([nil])
            let prompter = ScriptedPasswordPrompter([session])
            let state = AppState(engine: engine, passwordPrompter: prompter)
            state.setViewportSize(CGSize(width: 900, height: 650))
            let opener = DocumentOpenCoordinator(state: state)
            require(!opener.acceptDrop([fixture]),
                    "a cancelled drop reports that nothing opened")
            require(state.lastError == nil,
                    "a cancelled drop does not become a failed-open alert")
            require(state.tabs.isEmpty && state.document == nil,
                    "a cancelled drop leaves no tab or empty document")
            require(state.statusMessage.localizedCaseInsensitiveContains("cancelled"),
                    "the drop status line says the open was cancelled")
        }
        do {
            let engine = MockEngine()
            engine.requirePassword(correct, for: fixture)
            let session = ScriptedPasswordSession([correct])
            let prompter = ScriptedPasswordPrompter([session])
            let state = AppState(engine: engine, passwordPrompter: prompter)
            state.setViewportSize(CGSize(width: 900, height: 650))
            let opener = DocumentOpenCoordinator(state: state)
            require(opener.openDocuments([fixture]) == 1,
                    "the recent-document funnel prompts and opens the encrypted PDF")
            require(state.document != nil && prompter.createdSessions.count == 1,
                    "the recent path shares the password prompt")
        }
        do {
            let engine = MockEngine()
            engine.requirePassword(correct, for: fixture)
            let session = ScriptedPasswordSession([correct])
            let prompter = ScriptedPasswordPrompter([session])
            let state = AppState(engine: engine, passwordPrompter: prompter)
            state.setViewportSize(CGSize(width: 900, height: 650))
            let registry = ReaderWindowRegistry()
            let readerSession = ReaderSession(state: state, registry: registry)
            let delegate = LyraReaderAppDelegate(registry: registry)
            registry.register(readerSession)
            delegate.applicationDidFinishLaunching(
                Notification(name: NSApplication.didFinishLaunchingNotification,
                             object: NSApplication.shared)
            )
            delegate.application(NSApplication.shared, open: [fixture])
            require(state.document?.url?.standardizedFileURL == fixture.standardizedFileURL,
                    "the Finder/open -a delivery path prompts and opens the encrypted PDF")
            require(prompter.createdSessions.count == 1,
                    "the launch delivery path uses the secure password session")
        }
        do {
            let engine = MockEngine()
            engine.refuseAsUnreadable(fixture)
            let prompter = ScriptedPasswordPrompter([])
            let state = AppState(engine: engine, passwordPrompter: prompter)
            state.setViewportSize(CGSize(width: 900, height: 650))
            require(!state.newTab(url: fixture),
                    "an unreadable file fails instead of opening an empty document")
            require(state.tabs.isEmpty && state.document == nil,
                    "an unreadable file creates no tab or empty document")
            require(state.lastError != nil && !state.lastOpenWasCancelled,
                    "an unreadable file is reported as a real error, not a cancellation")
            require(prompter.createdSessions.isEmpty,
                    "an unreadable file does not ask for a password")
        }

        print("PASS: encrypted PDF password checks completed for \(fixture.lastPathComponent)")
    }
}

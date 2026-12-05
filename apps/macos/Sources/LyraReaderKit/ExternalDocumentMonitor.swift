import AppKit
import Foundation
import LyraReaderBindings

package struct ExternalDocumentWatch: Equatable, Sendable {
    package let url: URL
    package let identity: String
}

package enum ExternalDocumentResolution: Equatable {
    case cancel
    case discard
    case saveCopy(URL)
}

/// Poll the pathname rather than an inode: editors often save by renaming a replacement over
/// the PDF. Two identical observations debounce a writer's partial/truncated intermediate file.
@MainActor package final class ExternalDocumentMonitor {
    private weak var state: AppState?
    private var timer: Timer?
    private var watched: ExternalDocumentWatch?
    private var candidate: Stamp?
    private var checked: Stamp?
    private var notifiedIdentity: String?
    private var checking = false

    private struct Stamp: Equatable {
        let size: UInt64
        let modified: Date
        let created: Date?
        let inode: UInt64

        init?(_ url: URL) {
            guard let attrs = try? FileManager.default.attributesOfItem(atPath: url.resolvingSymlinksInPath().path),
                  let size = attrs[.size] as? NSNumber,
                  let modified = attrs[.modificationDate] as? Date,
                  let inode = attrs[.systemFileNumber] as? NSNumber else { return nil }
            self.size = size.uint64Value
            self.modified = modified
            created = attrs[.creationDate] as? Date
            self.inode = inode.uint64Value
        }
    }

    package init(state: AppState) { self.state = state }

    package func start() {
        guard timer == nil else { return }
        let timer = Timer(timeInterval: 0.5, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated { self?.poll() }
        }
        self.timer = timer
        RunLoop.main.add(timer, forMode: .common)
    }

    package func stop() { timer?.invalidate(); timer = nil }

    package func poll() {
        guard !checking, NSApp?.modalWindow == nil, let state, !state.externalDocumentCheckIsBlocked,
              let current = state.externalDocumentWatch else { return }
        if current != watched {
            watched = current
            candidate = nil
            checked = nil
            notifiedIdentity = nil
        }
        // A temporary absence during an atomic save is retried; never close the opened version.
        guard let stamp = Stamp(current.url) else { return }
        guard stamp == candidate else { candidate = stamp; return }
        guard stamp != checked else { return }
        checking = true
        Task { [weak self, weak state] in
            let identity = await Task.detached(priority: .utility) {
                try? documentIdForPath(path: current.url.path)
            }.value
            guard let self else { return }
            defer { self.checking = false }
            guard let state, state.externalDocumentWatch == current,
                  !state.externalDocumentCheckIsBlocked, Stamp(current.url) == stamp,
                  let identity else { return }
            self.checked = stamp
            guard identity != current.identity, identity != self.notifiedIdentity else { return }
            self.notifiedIdentity = identity
            _ = await state.presentExternalDocumentChange()
        }
    }
}

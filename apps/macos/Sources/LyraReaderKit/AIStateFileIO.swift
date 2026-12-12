import Darwin
import Foundation

/// Platform file operations for bounded, recoverable AI reader state.
///
/// These synchronous primitives belong on a host-owned serial utility queue. The codec owns
/// whether a candidate is writable; publication owns the lease, the exact baseline check and
/// the verified previous revision. No operation here decodes or repairs a user's data.
enum AIStateFileIO {
    struct Publication: Sendable {
        /// A post-rename durability warning means the new bytes were published. The host must
        /// commit that snapshot instead of claiming the save failed and replaying an old one.
        let warning: String?
    }

    enum Failure: LocalizedError {
        case invalidLimit
        case oversized
        case notRegular
        case changed
        case busy
        case verification
        case invalidName

        var errorDescription: String? {
            switch self {
            case .invalidLimit, .invalidName:
                return String(localized: "The local reader-state location or limit is invalid. Existing data was kept.")
            case .oversized:
                return String(localized: "The saved reader state exceeds its read limit. Existing data was kept.")
            case .notRegular:
                return String(localized: "The saved reader state is not a regular file. Existing data was kept.")
            case .changed:
                return String(localized: "Saved reader state changed outside this window. Reopen the document before saving; both versions were kept.")
            case .busy:
                return String(localized: "Another window is saving this reader state. Try again after it finishes.")
            case .verification:
                return String(localized: "The local reader-state write could not be verified. Existing data was kept.")
            }
        }
    }

    static func read(url: URL, maximumBytes: Int) throws -> Data? {
        guard maximumBytes > 0, maximumBytes < Int.max else { throw Failure.invalidLimit }
        // Opening a FIFO must not wait for a writer before fstat can reject it. O_NONBLOCK
        // has no effect on regular-file reads.
        let descriptor = try withFilePath(url) { path in
            Darwin.open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW)
        }
        if descriptor < 0 {
            let code = errno
            if code == ENOENT { return nil }
            throw posix(code)
        }
        // Closing a read descriptor cannot invalidate the bytes already returned. Do not let
        // cleanup hide a read/validation failure.
        defer { _ = Darwin.close(descriptor) }
        var metadata = stat()
        guard fstat(descriptor, &metadata) == 0 else { throw posix(errno) }
        guard metadata.st_mode & S_IFMT == S_IFREG else { throw Failure.notRegular }
        guard metadata.st_size >= 0, metadata.st_size <= maximumBytes else { throw Failure.oversized }
        let handle = FileHandle(fileDescriptor: descriptor, closeOnDealloc: false)
        var bytes = Data()
        while bytes.count <= maximumBytes {
            let count = min(64 * 1024, maximumBytes + 1 - bytes.count)
            guard let chunk = try handle.read(upToCount: count), !chunk.isEmpty else { return bytes }
            bytes.append(chunk)
            if bytes.count > maximumBytes { throw Failure.oversized }
        }
        throw Failure.oversized
    }

    static func publish(
        bytes: Data, to url: URL, expectedOriginal: Data?, maximumBytes: Int,
        lockName: String, previousName: String
    ) throws -> Publication {
        guard maximumBytes > 0, bytes.count <= maximumBytes else { throw Failure.oversized }
        guard simpleName(lockName), simpleName(previousName) else { throw Failure.invalidName }
        let directory = url.deletingLastPathComponent()
        try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true,
                                                attributes: [.posixPermissions: 0o700])
        let lockURL = directory.appendingPathComponent(lockName)
        let lease = try withFilePath(lockURL) { path in
            Darwin.open(path, O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0o600)
        }
        guard lease >= 0 else { throw posix(errno) }
        // Closing releases the advisory lease even when a candidate/backup operation throws.
        defer { _ = Darwin.close(lease) }
        guard flock(lease, LOCK_EX | LOCK_NB) == 0 else {
            if errno == EWOULDBLOCK || errno == EAGAIN { throw Failure.busy }
            throw posix(errno)
        }
        guard try read(url: url, maximumBytes: maximumBytes) == expectedOriginal else { throw Failure.changed }
        let temporary = directory.appendingPathComponent(".lyra-state-\(UUID().uuidString).tmp")
        // Only this operation's unique temporary file is disposable. After a successful
        // rename it no longer exists; cleanup failure must not undo a published revision.
        defer { try? FileManager.default.removeItem(at: temporary) }
        try writeVerified(bytes, to: temporary, maximumBytes: maximumBytes)
        if let expectedOriginal {
            let previous = directory.appendingPathComponent(previousName)
            let backup = directory.appendingPathComponent(".lyra-state-previous-\(UUID().uuidString).tmp")
            defer { try? FileManager.default.removeItem(at: backup) }
            try writeVerified(expectedOriginal, to: backup, maximumBytes: maximumBytes)
            try rename(backup, to: previous)
            guard try read(url: previous, maximumBytes: maximumBytes) == expectedOriginal else {
                throw Failure.verification
            }
        }
        // Cooperating writers use the same lease. Check again after preparing the backup so
        // an external, non-cooperating writer observed during that work is also protected.
        guard try read(url: url, maximumBytes: maximumBytes) == expectedOriginal else { throw Failure.changed }
        try rename(temporary, to: url)
        let descriptor = directory.withUnsafeFileSystemRepresentation { path in
            guard let path else { return Int32(-1) }
            return Darwin.open(path, O_RDONLY | O_CLOEXEC)
        }
        let syncError: Int32?
        if descriptor < 0 { syncError = errno }
        else {
            syncError = fsync(descriptor) == 0 ? nil : errno
            // The directory sync result is already captured; close is cleanup after publish.
            _ = Darwin.close(descriptor)
        }
        return Publication(warning: syncError.map { code in
            String(localized: "Reader state was saved, but its directory could not be synchronized: \(posix(code).localizedDescription)")
        })
    }

    private static func writeVerified(_ bytes: Data, to url: URL, maximumBytes: Int) throws {
        let descriptor = try withFilePath(url) { path in
            Darwin.open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0o600)
        }
        guard descriptor >= 0 else { throw posix(errno) }
        let file = FileHandle(fileDescriptor: descriptor, closeOnDealloc: true)
        try file.write(contentsOf: bytes)
        try file.synchronize()
        try file.close()
        guard try read(url: url, maximumBytes: maximumBytes) == bytes else { throw Failure.verification }
    }

    private static func rename(_ source: URL, to destination: URL) throws {
        let result = try withFilePath(source) { from in
            try withFilePath(destination) { to in Darwin.rename(from, to) }
        }
        guard result == 0 else { throw posix(errno) }
    }

    private static func withFilePath<T>(_ url: URL, _ body: (UnsafePointer<CChar>) throws -> T) throws -> T {
        guard url.isFileURL else { throw Failure.invalidName }
        return try url.withUnsafeFileSystemRepresentation { path in
            guard let path else { throw Failure.invalidName }
            return try body(path)
        }
    }

    private static func simpleName(_ name: String) -> Bool {
        !name.isEmpty && name != "." && name != ".." && !name.contains("/") && !name.utf8.contains(0)
    }

    private static func posix(_ code: Int32) -> NSError {
        NSError(domain: NSPOSIXErrorDomain, code: Int(code))
    }
}

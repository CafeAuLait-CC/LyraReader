import AppKit

/// Keep the object snapshot local to the reader, including any signature pixels. The
/// pasteboard carries a token so an ordinary Copy in another app supersedes this object.
@MainActor
enum AnnotationClipboard {
    private static let type = NSPasteboard.PasteboardType("app.lyrareader.annotation")
    private static var snapshot: (token: String, annotation: AppState.Annotation)?

    static func write(_ annotation: AppState.Annotation, to board: NSPasteboard) -> Bool {
        guard annotation.kind.isPlacement, annotation.hasValidGeometry else { return false }
        let token = UUID().uuidString
        board.prepareForNewContents(with: .currentHostOnly)
        guard board.setString(token, forType: type) else { return false }
        if annotation.kind.isPlacedText, !annotation.note.isEmpty {
            board.setString(annotation.note, forType: .string)
        }
        snapshot = (token, annotation)
        return true
    }

    static func read(from board: NSPasteboard) -> AppState.Annotation? {
        guard let snapshot, board.string(forType: type) == snapshot.token else { return nil }
        return snapshot.annotation
    }
}

extension AppState {
    /// Conversion of a file annotation for Copy must not adopt it into the source document.
    private func movableCopy(of source: DocumentAnnotation?) -> Annotation? {
        guard let source, case .adopted(let annotation) = Self.adoptedAnnotation(from: source),
              annotation.kind.isPlacement else { return nil }
        return annotation
    }

    func movableAnnotation(at point: CGPoint) -> Annotation? {
        if let id = placedTextHit(atContentPoint: point)?.id ?? geometryAnnotationHit(atContentPoint: point)?.id {
            return annotations.first { $0.id == id }
        }
        return movableCopy(of: documentNoteHit(at: point)
            ?? documentStampHit(atContentPoint: point)?.annotation
            ?? documentGeometryHit(atContentPoint: point)?.annotation)
    }

    func copyAnnotation(at point: CGPoint? = nil, to board: NSPasteboard = .general) -> Bool {
        let object: Annotation?
        if let point {
            object = movableAnnotation(at: point)
        } else if let selectedAnnotationID {
            object = annotations.first { $0.id == selectedAnnotationID }
        } else {
            object = movableCopy(of: openDocumentNote)
        }
        guard let object, AnnotationClipboard.write(object, to: board) else { return false }
        statusMessage = "Copied annotation"
        return true
    }

    var canPasteAnnotation: Bool {
        canPlaceFillSignAnnotation && !contentEditEnabled && !pageEditBusy && !annotationSaveInProgress
    }

    func pasteAnnotationFromKeyboard(pointer: CGPoint?, from board: NSPasteboard) -> Bool {
        guard let source = AnnotationClipboard.read(from: board), canPasteAnnotation else { return false }
        let onPage = pointer.flatMap { pagePoint(atContentPoint: $0) }
        guard let hit = onPage ?? visiblePastePoint.flatMap({ pagePoint(atContentPoint: $0) }) else { return false }
        // Repeated Command-V at the same point should leave each copy visible and draggable.
        var center = hit.point
        let occupied = annotations.compactMap { mark -> CGRect? in
            guard mark.page == hit.page, mark.kind == source.kind else { return nil }
            return mark.shapeRect ?? mark.geometryBounds
        }
        while occupied.contains(where: { abs($0.midX - center.x) < 1 && abs($0.midY - center.y) < 1 }) {
            center.x += 12
            center.y += 12
        }
        return placeCopy(of: source, page: hit.page, at: center)
    }

    func pasteAnnotation(at point: CGPoint, from board: NSPasteboard = .general) -> Bool {
        guard canPasteAnnotation, let hit = pagePoint(atContentPoint: point),
              let source = AnnotationClipboard.read(from: board) else { return false }
        return placeCopy(of: source, page: hit.page, at: hit.point)
    }
}

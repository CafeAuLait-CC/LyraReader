import Foundation
import LyraReaderBindings

/// Hierarchy and reading-position matching for the PDF's own outline titles.
public enum OutlineNavigation {
    public struct Row: Identifiable {
        public let id: Int
        public let entry: OutlineEntry
        public let parentID: Int?
        public let hasChildren: Bool
        public let depth: Int
        public var indentPt: CGFloat { CGFloat(depth) * 12 }
    }

    public static func rows(for entries: [OutlineEntry]) -> [Row] {
        var parents: [(id: Int, depth: Int)] = []
        return entries.enumerated().map { index, entry in
            let depth = max(0, entry.depth)
            while let last = parents.last, last.depth >= depth { parents.removeLast() }
            let row = Row(id: index, entry: entry, parentID: parents.last?.id,
                          hasChildren: index + 1 < entries.count && entries[index + 1].depth > depth,
                          depth: parents.count)
            parents.append((index, depth))
            return row
        }
    }

    public static func ancestors(of id: Int, in rows: [Row]) -> [Int] {
        var result: [Int] = []
        var parent = rows.indices.contains(id) ? rows[id].parentID : nil
        while let id = parent {
            result.append(id)
            parent = rows[id].parentID
        }
        return result.reversed()
    }

    /// Only immediate children of expanded rows appear. Empty expansion shows roots only.
    public static func visibleRows(_ rows: [Row], expanded: Set<Int>) -> [Row] {
        var visible: Set<Int> = []
        return rows.filter { row in
            let shown = row.parentID.map { visible.contains($0) && expanded.contains($0) } ?? true
            if shown { visible.insert(row.id) }
            return shown
        }
    }

    /// The latest heading at or above the reading position. Equal destinations keep the
    /// first heading, since the PDF supplies no position to distinguish its descendants.
    public static func activeRow(in rows: [Row], page: Int, yPt: CGFloat) -> Int? {
        var best: (id: Int, page: Int, y: CGFloat)?
        var firstOnPage: (id: Int, y: CGFloat)?
        for row in rows {
            guard !row.entry.isBookmarkSubtree, row.entry.bookmarkID == nil,
                  let targetPage = row.entry.page, targetPage >= 0 else { continue }
            let targetY = row.entry.yPt.flatMap { $0.isFinite ? CGFloat(max(0, $0)) : nil } ?? 0
            if targetPage == page, firstOnPage == nil || targetY < firstOnPage!.y {
                firstOnPage = (row.id, targetY)
            }
            guard targetPage < page || (targetPage == page && targetY <= yPt + 2) else { continue }
            if best == nil || targetPage > best!.page || (targetPage == best!.page && targetY > best!.y) {
                best = (row.id, targetPage, targetY)
            }
        }
        // The first heading already describes the page when its destination sits just below
        // the initial viewport edge. Do not select a future page or displace an earlier section.
        return best?.id ?? firstOnPage?.id
    }

    public static func visibleActiveRow(_ activeID: Int?, rows: [Row], visible: [Row]) -> Int? {
        guard let activeID else { return nil }
        let visibleIDs = Set(visible.map(\.id))
        return ([activeID] + ancestors(of: activeID, in: rows).reversed())
            .first { visibleIDs.contains($0) }
    }
}

/// Why a reply found in the file cannot be nested under a shown parent.
public enum AnnotationOrphanReason: Equatable {
    /// The parent exists but the reader does not show it (its `/F` hides it).
    case parentHidden(page: Int)
    /// The parent identity is not among the reader's content annotations (for example `/Link`).
    case parentMissing
    /// `/IRT` is present but PDFium could not follow it.
    case parentUnreadable
    /// Following `/IRT` leads back to an annotation already in the chain.
    case cycle

    /// The line the sidebar shows under an orphaned reply. Short, and specific enough to act on.
    public var message: String {
        switch self {
        case .parentHidden(let page):
            return "Parent is hidden on page \(page + 1); shown here instead."
        case .parentMissing:
            return "Parent is not in the reader's annotation list (skipped or not content)."
        case .parentUnreadable:
            return "The /IRT reply link could not be read."
        case .cycle:
            return "Reply chain loops back on itself; nesting stops here."
        }
    }
}

/// One annotation row in the panel, including replies indented under their parent.
public struct AnnotationPanelRow: Identifiable {
    public let id: String
    public let annotation: DocumentAnnotation
    /// 0 for a root annotation, 1 for its reply, 2 for a reply to that reply.
    public let depth: Int
    /// Page of the thread's root. A cross-page reply keeps its own page in `annotation.page`.
    public let sectionPage: Int
    public let orphanReason: AnnotationOrphanReason?

    public var showsPage: Bool { annotation.page != sectionPage }

    /// Display identity repeated by a reply: author, date and text, each when the file has one.
    public var replyAuthor: String? {
        guard annotation.isReply else { return nil }
        let author = annotation.author?.trimmingCharacters(in: .whitespacesAndNewlines)
        return author?.isEmpty == false ? author : "Reply"
    }

    public var replyDate: String? {
        guard annotation.isReply else { return nil }
        return annotation.displayDate
    }
}

/// One disclosure group: the roots on a page and every reply nested under them.
public struct AnnotationPanelSection: Identifiable {
    public let page: Int
    public let rows: [AnnotationPanelRow]

    public var id: Int { page }
    public var annotationCount: Int { rows.count }
    public var title: String {
        "\(LyraReaderBindings.pageLabel(pages: [UInt32(page + 1)])) · "
            + (annotationCount == 1 ? "1 annotation" : "\(annotationCount) annotations")
    }
}

/// The annotation panel's content and the reply accounting the checks and the CLI share.
///
/// **Which annotations are roots.** A root is an annotation the reader shows on the page
/// (`visible`) or one that is itself a reply. Hidden parents are not roots, matching the panel's
/// existing rule; a hidden reply *is* listed, because `/F` says what to paint, not whether a
/// review conversation may be read. That is why `review_tang_0923.pdf`'s 21 hidden replies are
/// visible in the panel and why a hidden parent becomes an orphan rather than a silent drop.
/// A reply with no `/Contents` is listed too, as "No text": dropping it would silently break the
/// link between its parent and any reply that answers it.
///
/// **Cross-page replies.** A reply stays in its parent's page group even when its own page is
/// different: a conversation split across a page boundary should not be read in two places. The
/// row says which page it is on.
public struct AnnotationPanelModel {
    public let sections: [AnnotationPanelSection]
    public let replyCount: Int
    /// Replies attached to a shown chain (any depth).
    public let nestedReplyCount: Int
    public let orphanedReplyCount: Int

    /// Replies keep their PDF identity after their parent moves into the editable model.
    public let adoptedReplies: [String: [AnnotationPanelRow]]
    private let replyRoots: [String: String]

    public func rootID(forReply id: String) -> String? { replyRoots[id] }

    public static func build(from annotations: [DocumentAnnotation], adoptedParents: [String: Int] = [:]) -> Self {
        var byID: [String: DocumentAnnotation] = [:]
        var order: [String] = []
        for annotation in annotations where byID[annotation.id] == nil {
            byID[annotation.id] = annotation
            order.append(annotation.id)
        }

        let included = Set(order.filter {
            guard let annotation = byID[$0] else { return false }
            return annotation.visible || annotation.isReply
        })

        var parentFor: [String: String] = [:]
        var replyRoots: [String: String] = [:]
        var orphanFor: [String: AnnotationOrphanReason] = [:]
        for id in order where included.contains(id) {
            guard let annotation = byID[id], annotation.isReply else { continue }

            var current = annotation
            var seen: Set<String> = [annotation.id]
            var immediateParent: String?
            var failure: AnnotationOrphanReason?

            while true {
                guard let parentID = current.parentID else {
                    failure = .parentUnreadable
                    break
                }
                if seen.contains(parentID) {
                    failure = .cycle
                    break
                }
                if adoptedParents[parentID] != nil {
                    if immediateParent == nil { immediateParent = parentID }
                    replyRoots[id] = parentID
                    break
                }
                guard let parent = byID[parentID] else {
                    failure = .parentMissing
                    break
                }
                if immediateParent == nil {
                    immediateParent = parentID
                }
                if !included.contains(parentID) {
                    failure = .parentHidden(page: parent.page)
                    break
                }
                if !parent.isReply {
                    replyRoots[id] = parentID
                    break
                }
                seen.insert(parentID)
                current = parent
            }

            if let failure {
                orphanFor[id] = failure
            } else if let immediateParent {
                parentFor[id] = immediateParent
            } else {
                orphanFor[id] = .parentUnreadable
            }
        }

        var children: [String: [String]] = [:]
        for id in order {
            if let parent = parentFor[id] {
                children[parent, default: []].append(id)
            }
        }

        var rowsByPage: [Int: [AnnotationPanelRow]] = [:]
        var rendered: Set<String> = []

        func append(_ id: String, depth: Int, sectionPage: Int, to rows: inout [AnnotationPanelRow]) {
            guard !rendered.contains(id), let annotation = byID[id] else { return }
            rendered.insert(id)
            rows.append(
                AnnotationPanelRow(
                    id: id,
                    annotation: annotation,
                    depth: depth,
                    sectionPage: sectionPage,
                    orphanReason: depth == 0 ? orphanFor[id] : nil
                )
            )
            for child in children[id] ?? [] {
                append(child, depth: depth + 1, sectionPage: sectionPage, to: &rows)
            }
        }

        for id in order where included.contains(id) {
            guard let annotation = byID[id] else { continue }
            guard !annotation.isReply || orphanFor[id] != nil else { continue }
            var rows: [AnnotationPanelRow] = []
            append(id, depth: 0, sectionPage: annotation.page, to: &rows)
            rowsByPage[annotation.page, default: []].append(contentsOf: rows)
        }

        var adoptedReplies: [String: [AnnotationPanelRow]] = [:]
        for (id, page) in adoptedParents {
            var rows: [AnnotationPanelRow] = []
            for child in children[id] ?? [] { append(child, depth: 1, sectionPage: page, to: &rows) }
            if !rows.isEmpty { adoptedReplies[id] = rows }
        }

        let sections = rowsByPage.keys.sorted().map {
            AnnotationPanelSection(page: $0, rows: rowsByPage[$0] ?? [])
        }

        return Self(
            sections: sections,
            replyCount: order.reduce(0) { $0 + ((byID[$1]?.isReply ?? false) ? 1 : 0) },
            nestedReplyCount: parentFor.count,
            orphanedReplyCount: orphanFor.count,
            adoptedReplies: adoptedReplies, replyRoots: replyRoots
        )
    }
}

public extension DocumentAnnotation {
    /// `/M` as a readable date, or the file's own string when it is not the PDF `D:…` shape.
    var displayDate: String? {
        if let pdfDisplayDate { return pdfDisplayDate }
        // A locally constructed annotation (a check, a new mark) has no engine record yet; the
        // same Rust parser fills the gap rather than a second Swift copy.
        guard let modified, !modified.isEmpty else { return nil }
        return pdfDateDisplay(value: modified)
    }
}

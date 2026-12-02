# LyraReader

A **native macOS PDF reader** for papers and technical documents: Rust engine, GPU-composited rendering,
SwiftUI/AppKit interface. Read, annotate and edit PDFs without a web view, and reach the tools a reader of
papers actually needs — clickable citations and figures, a searchable outline, metadata and BibTeX, and an
optional AI assistant.

The repository, the Rust crates (`lyra-reader-*`), the Swift modules (`LyraReaderKit`, `LyraReaderFFI`) and the
developer environment variables (`LYRA_READER_*`) share the `lyra` prefix; the application, its bundle
(`LyraReader.app`), its window titles and its icon all say **LyraReader**.

Design notes, measurement records and the task list are kept outside this repository on purpose (see the note
under *Directory layout*). What ships here is the code, the scripts, the fixtures and this overview.

## Status

Working today: reading with sharp GPU page rendering and deep-zoom tiles, selection and search, tabs and
independent windows, a collapsible outline with live section tracking, annotated thumbnails and reply threads, highlight /
underline / strikethrough / ink / shapes / sticky notes / text boxes / stamps and image signatures, all of
them written back into the PDF, staged page editing with undo, merge and split, forms, redaction that removes
content, printing, bookmarks, citation / figure / table previews, paper metadata with BibTeX, annotation
export, an index cache, and the AI assistant.

A measured performance pass now covers the cold first frame, sharp-on-scroll-stop, deep-zoom tile batching,
on-demand sidebar thumbnails and a memory-lifecycle audit; the numbers, conditions and remaining limits live
in the design notes (document 26), not in this overview. A native Linux port is in progress on a separate,
unmerged branch.

Deliberately not done: a Windows shell, localisation, automatic updates, and a handful
of editing niceties documented in the task list. In-place body-text editing and full content editing exist as
separate features with their own documented limits.

The `codex/linux-native` integration branch contains an experimental native Qt Quick shell for Linux,
using Qt's rendering hardware interface and the shared Rust engine. It is being brought up to date
with the macOS saving and interaction model. Annotation drafts use the platform application cache,
keyed by the engine's document identity; old JSON companions beside PDFs are ignored. Set
`LYRA_READER_DOCUMENT_CACHE_DIR` to an absolute directory to isolate recoverable reader state.
Page edits use the shared Rust transaction, with revision/annotation recovery and undo history in
the application cache. Rotating a marked page embeds the cached marks into a working revision first;
undo restores the preceding PDF and its cached marks together. Save combines the active revision,
annotations, bookmarks and pending form values, verifies a backup, then reopens the saved original.
Save As writes a combined copy and keeps the original session open. Closing a dirty tab offers
Save, Discard or Cancel, with pending form edits reviewed first. Failed writes keep the tab open;
Discard clears known drafts while preserving foreign cache records. Pending ink deletions and
their replacement strokes recover together after an interrupted process. Quit collects unsaved
tabs across every reader window, with Save All, Discard All Changes and Cancel. Copy destinations
are collected before writing. Discard All records one batch decision without deleting any draft;
the next open verifies the source and recovery fingerprints before retiring resolved work. Failed
preparations keep every window and draft. Save All reports earlier PDF writes if a later save fails.
Reading positions survive an aborted Save All attempt. Several newer macOS
features are still being ported. XFA documents keep local reading bookmarks; PDF editing and
derivative exports are refused, including forms selected as merge inputs.
A real viewport-height change can enlarge the current page or facing spread below Fit Page;
it never shrinks a chosen zoom. Width-only panel movement leaves the percentage unchanged.
Fit Page uses shared two-axis sizing and balanced temporary spacing, without adjacent-row slivers.
Ordinary zoom keeps the shared eight-point document-edge inset; saved anchors exclude that blank.
Saved reading positions keep canonical page coordinates; temporary spacing stays out of the PDF
and persisted view state, while retained tabs and Back/Forward keep their fitted presentation.
Back/Forward uses the shared twenty-entry history in each direction and restores the selection,
page anchor, horizontal position and fractional calibrated percentage. Only preview jumps record
an entry; document/revision or tab changes clear the ephemeral history. Alt+Left/Alt+Right belong
to the focused reader, including when another transient reader window is active.
Toolbar menus stay attached to their buttons and take arrow, Return and Escape input;
direct document navigation waits until the menu closes.
Canvas selections omit conservatively recognized manuscript line counters without changing raw page
text or original character indices. Explicit Copy joins discretionary word breaks while preserving
ordinary hyphens and paragraph boundaries. New markup freezes its selected geometry; historical
annotations keep their existing geometry.
The five exclusive secondary rows are Annotate, Edit, Fill & Sign, Export and Lyra. Annotate
uses three groups for markup, drawing and placement, with menus for shapes, stamps and signatures.
Ordinary text boxes edit directly on the page, including adopted PDF FreeText. Control+Return
commits one undoable edit; Escape restores the existing mark or removes a cancelled new box.
Existing sticky notes and markup comments open in one anchored reading paper without adoption or writes.
Folded-paper badges sit beside the full text line and retain their anchor after adoption. The
280 by 220 logical-pixel reading paper moves left when there is insufficient room on its right.
Reply rows navigate to their thread root, including adopted roots, while keeping the reply selected.
The reading paper has a corner Close and no title bar. A body click, Return or F2 explicitly starts
a note edit; a PDF-owned note is adopted at that point. Cancel and Done sit below the editing body
and return focus after the edit is acknowledged.
New sticky notes start editing immediately. Note edits use the same grouped undo/cancel mechanism as text
boxes, preserve the icon/quads, and keep their own text when switching between notes. The paper's text
and scrollbar colours stay independent of PDF zoom. Right-click an annotation for its properties. Export
exposes eight direct actions, including flattened copies and form values with a verified
original-file backup. Flattening uses the saved PDF revision; save pending annotation/form drafts
first to include them. Links and sticky notes are kept, and the result remains editable.
With no Edit tool armed, selecting or moving text keeps the inspector closed until the caret opens;
failed or retained drafts still expose recovery controls. Only this selection state offers hover
outlines. Leaving Lyra closes its drawer while retaining the selected workspace and question draft.
View → Paper Appearance offers four named presets across open reader windows: light Original Colours
and Warm Paper, or Night Reading with dark or source-white paper. Appearance can still adjust the
interface independently. Settings keeps these choices as a draft until Save.
Region conversations also offer Window and Parchment styles in Settings. Both stay within the
page and retain the current conversation and request preview when their appearance changes.
Saving unrelated settings preserves the current layout and unedited AI fields. Explicit AI
connection or credential changes still retire prepared requests before another Send.
The region card keeps its composer, primary actions and status visible in smaller windows;
captured-area previews fit their viewport and keyboard focus reveals auxiliary actions.
The Edit row stages actual text/object/link edits through the shared typed commands and recoverable transaction;
failed or superseded text drafts remain available to copy or retry. Long drafts use a bounded
scrolling editor, and position/size fields keep their labels and page-point units visible.
Dragging an already selected object previews its real pixels over a separately masked page region.
One bounded bitmap pair is prepared from the pinned working revision; pointer motion only moves
scene geometry. Escape, navigation and document changes cancel the preview. Successful moves retain
it until the updated page is ready, with undo and Save using the existing transaction. Same-layout
content revisions retain each complete visible page until its replacement scene is ready. New partial
tiles do not mix with that page; render failures and admission pressure release the fallback. Nearby edges
snap within four logical pixels, with guides from the current object snapshot; hold Shift at drag
start for free placement. Text, bitmap, graphic and link objects have four native corner handles;
Escape cancels a resize, and undo and Save use the same shared transaction. Editable text keeps its original size and reflows within a resized frame. Thin objects choose the
nearest displayed corner when hit areas overlap; link corners work in the Link tool as well.
Redact → Blackout/Erase removes
PDF content and asks explicitly before a fallback replaces an entire page with an image. Fill & Sign
places text, dates, vector checkmarks/crosses, stamps, drawn vector signatures and typed or imported
signature images. Drawing multiple strokes produces one ink annotation with a single undo step.
Pictures have Small, Medium and Large placement sizes, with the default read from the shared engine.
The Date inspector offers native-locale Medium, Long and Short styles plus Gregorian ISO dates,
using ICU's locale and calendar data. At 0° the date opens an inline text editor with the date selected;
Control+Return or a page click finishes, and Escape cancels the whole placement. Background cache
flushes form one editing undo step, and failed writes preserve the draft. At 90°, 180° and 270° it uses
transparent native-font pictures whose orientation survives PDF saving. Each picture is one undo step.
Building the Qt shell also requires ICU's i18n and uc development libraries.
Image and typed-signature confirmations are bound to the document generation that opened them.
The Edit inspector crops
selected top-level images or graphics by retained edge percentages through the shared undo/save
transaction. Selected bitmap images export their original pixels as PNG; graphics export their page region.
Both preserve the PDF and its working revision.
Bitmap and graphic previews retain their working revision and load only while the inspector needs
them. Unlocked provider keys are reused only in memory for the current endpoint session;
changing endpoints or updating/removing a key invalidates that session. Persistent keys stay
in the system vault. Document chat keeps bounded exchanges per open document, including cancelled
partial answers; failures remain visible and are excluded from later requests. Historical citations
use the passages actually sent for that exchange. Summary, translation and chat have separate
drafts and results; switching views or reopening the drawer sends nothing. Read-only answers and
provider reasoning support keyboard selection and keep the caret visible during navigation. Chat has a bottom
composer and collapsed source passages. Layers and coverage lists abstract, section and page units,
checks text locally and shows the sampled source pages. Preview summary prepares one selected unit
through the shared planner; Send, Stop and Retry use the assistant's normal preview and local audit
trail. Unit language drafts take effect only after Apply and a new preview; blank uses the document
language. Earlier answers retain their requested-language label. Preview these rows prepares a bounded
batch with an individual wire-body preview for each request. Send uses the shared concurrency limit;
Stop preserves completed and partial rows without starting the queued remainder. A failed row can be
previewed and sent again independently. Completed unit and batch summaries are saved in the
document's application cache, keyed by model, applied language and the shared text fingerprint.
Open saved summary reads locally; exact batch hits need no new request. Older-text answers are
labelled for regeneration, and cancelled or failed partial answers never replace a completed cache.
Cache limits or protected files leave the answer available and show a separate warning. Partial
results remain temporary. Select & Ask captures a bounded area in its original colours
and requires a request preview before sending. Save to Reading notes keeps its frozen image, text,
question draft and completed or partial answer in the application cache; the Notes view reads these
snapshots, shows bounded capture thumbnails and edits local knowledge notes without sending a request.
Historical source buttons use only pages actually sent for that turn and the same PDF revision;
answer-written page markers remain plain text. Saved notes export to a new Markdown file with
their original PNG captures, preserving existing exports and the PDF. Continue conversation reopens
the frozen capture in the single active card and uses completed turns as bounded request context.
Preparing a follow-up saves the previous turn before previewing; new requests still require Send.
The active conversation is autosaved with a 750 ms throttle during ongoing edits, including unfinished
streamed answers. Closing the card, changing tabs or closing a document flushes its latest draft;
a running area response is cancelled and its partial answer is kept. Saved completed exchanges stay
immutable. Save to Reading notes remains available for an explicit retry after a write failure.
Unfinished knowledge-note drafts and failed snapshot saves keep the document open until resolved. Failed conversation snapshots
can be retried or explicitly discarded after confirmation; discarding leaves saved notes and the PDF intact.
Legacy answer page markers stay plain text. Actual HTTP attempts have a bounded local metadata audit
trail, including retries. Settings and the AI panel open a metadata-only viewer, available without a
PDF. Clearing it requires confirmation of the displayed snapshot; concurrent changes require a refresh.
Document prereading follows the Ask, Always or Never policy in Settings; Ask is the default.
An eligible explicit question offers reading or Skip. Starting prereading pauses other AI tasks,
while ordinary PDF reading remains available. An explicit whole-document Summary owns its analysis
from local preparation through request review and multipart synthesis; cancelling releases only that
task. An approved whole-document Summary automatically consolidates its completed parts using the
same provider and source scope. Stop, closing the reader, or changing its connection retires that
continuation; editing an unsent chat draft does not change the approved summary. Interrupted summaries
with received text remain labelled as partial in task history, including completed parts when synthesis
is cancelled. They never replace completed document understanding; empty responses create no history.
Closing or reopening the reader finishes this history save in the background, with a diagnostic if it fails.
The shared native AI event bridge bounds unread events to an 8 MiB payload ledger and 4,096 records.
Overflow preserves already queued partial output, reports a terminal failure and cancels transport;
polling releases the backlog budget without changing event order or text. These are queue budgets,
not a process memory limit.
Skip resumes only the unchanged explicit task;
completion does not send the original question. Summaries, translations and note updates do not
request an additional prereading pass, but still wait for an active one. Document Reading
(Ctrl+Shift+K) can inspect the extracted text, including the disclosed extra consolidation for
multipart readings. Sending follows the global Review before sending choice. Stop, explicit retry
and document changes cannot publish partial or stale understanding. A completed reading enriches
new previews and is cached by PDF fingerprint; selected text translation keeps its original context.
Corrupt, foreign or concurrently changed cache files are retained, with an in-memory result and a
warning when a completed reading cannot be cached.
In-place translation previews each complete selected paragraph, or one partial selection, before
explicit Send. Up to three audited requests run together. Completed passages appear over the paper;
their menus show the original or the full translation when fitted text does not fit. Saved translations
reopen locally without another request and follow working page revisions, undo and verified Save.
The PDF bytes and exports retain their original text. Corrupt or externally changed translation caches
are preserved with a warning. Newer AI workflows remain work in progress.
Reference and figure indices use bounded shared-engine steps, yielding between steps to admitted
raster work. Page-local citation lookups use the same cooperative gate. Previews share the pinned
revision and completed indices; closing or switching a reader cancels its pending scan without
publishing a partial collection or cancelling a different frozen reader's query.
Page surfaces request bounded batches of tile geometry, density and submission order from the shared
Rust grid planner. Qt retains its caches, resident-pixel and texture leases, cancellation and GPU
uploads. Quarter-octave density tiers and visible-only demand remain unchanged; equal-distance
submissions have a stable row/column tie order. The macOS planner retains its existing boundary,
prefetch and drawer-retention defaults over the same grid primitives.
A byte-bounded revisit cache retains reduced page images after sharp sources leave the working
set. Unloaded pages already use the selected reading-mode paper colour.
Tabs reorder after half a tab width of travel, retain their reader state, and support
Alt+Shift+Left/Right. File → Move Tab to New Window or Move Tab to Window hands a clean active tab
to a new ordinary reader window or an existing reader, preserving its document, undo history and
reading position. Existing destinations retain their other tabs and view states; a duplicate physical
PDF or pending work in the active destination blocks the move. Pending edits, dialogs,
vault operations, printing and running AI requests block the move without saving or discarding anything.
Prepared AI requests also require matching window settings, and moving never sends a request.
The empty source window closes after a successful handoff. Cross-window drag and tear-off remain
work in progress.
Inline citation previews size to their measured text and preserve a manual resize until the content
changes. Section headings and printed references remain selectable, read-only text; missing outline
headings use an explicit explanation. Read-only displays also expose noneditable accessibility state,
including citation text and AI answers, while retaining text selection. Image previews fit their crop's
aspect ratio without repeating captions already inside the PDF, and fit fractional viewport widths
without rerasterising subpoint changes.
Scientific crops use the interface theme: dark neutral ink becomes soft warm gray-gold while chart
colours stay original. Full-page previews keep the selected paper profile. These display conversions,
including moderated night-reading edges, leave raw rasters and exported content unchanged.
Ctrl+, and File → Settings open Settings even without a document; the shortcut yields to another
window's keyboard focus. Settings and detached PDF previews open as resizable native dialogs,
with a transient owner and a bounded initial size. Both were observed floating on their first map
on niri while the main reader remained tiled; other compositors still need acceptance. Detached previews hold an immutable working
revision, retain page navigation, tiled zoom and selectable page text after the source tab changes or
closes, and release that revision when closed. Uncommitted annotation drafts are not added to this
snapshot; PDF annotations already present in its working revision remain visible.
The Linux branch is not yet a release or a claim of full feature parity.

## Capabilities

- **Read**: GPU-composited pages at the display's true resolution, tile pyramid for deep zoom, facing pages,
  page gap, calibrated zoom (Actual Size / Fit Width / Fit Page), independent windows. View → Paper Appearance
  offers four fixed presets: light Original Colours, light Warm Paper, and dark Night Reading with dark or white paper.
- **Navigate**: collapsible outline with the PDF's original titles and live section highlighting, thumbnails that show the file's own annotations,
  document-wide search, per-window Back/Forward across preview jumps.
- **Annotate**: four sliding tool rows — Annotate (markup / pen / placement), Edit (content tools), Fill & Sign
  (text, signature, date, checkmark, cross, stamp, image) and Export — with a right-hand inspector that appears only
  while a tool or a selected object needs it; text markup, ink, shapes, sticky notes, text boxes, stamps and image
  signatures, all with undo,
  recovery in the application cache and verified saving into the original PDF. Signed originals use Save As.
- **Quit safely**: quitting with unsaved changes asks Save All / Discard All / Cancel across every window; a
  resolved quit does not restore those drafts on the next launch, while a crash or SIGTERM still offers them as
  recovery. Closing a dirty tab uses the same decision model.
- **Edit pages**: rotate, delete, reorder, insert, extract, merge and split, redaction consolidated in the Edit
  workspace (Blackout / Erase), flattened copies that bake annotations and form values into the page, all staged with
  undo and verified
  on write; forms; document properties (Info and XMP); redaction that removes the covered content; printing
  (a page torn open by a region card still prints as the original page).
- **Papers**: clickable citations (author–year, bracketed, superscript and bare parenthetical numerals),
  figure/table/algorithm previews with transparent crops (light previews match the original page's edge
  compositing; dark previews use soft warm gray-gold neutral ink while retaining chart colours),
  metadata recognition with BibTeX export. Night reading moderates neutral edge brightness while keeping
  its existing paper and solid-ink colours.
- **Assist**: Summary, Translate, Chat and Reading notes share a native right-hand sidebar.
  Summaries cover a document or a fixed selection, with detail levels and expandable sections;
  translations pair paragraphs with their sources and retain local history across selections and
  restarts. Long selected passages expand on demand; earlier translations can be reopened or
  retranslated using their saved source range. A long document remains one
  reader task while Rust plans any required batches and summary synthesis. Chat retains complete
  local sessions and drafts while Rust bounds the context sent with each question. Summaries and
  answers can be kept as editable reading notes with separate personal thoughts; updates require
  reviewing a suggestion. Interleaf keeps its existing inline conversation and page tear, with
  Finish & Make Note in its existing actions menu.
  Prereading and whole-document Summary share a source-matched analysis; a matching completed
  result is reused without another request. Chat uses a stable original-text prefix for short
  analyzed documents and bounded original passages for longer ones, including explicit chapter
  requests and follow-ups. Provider-reported cached input is shown as a subset of input usage;
  cache availability and savings depend on the configured service.
  AI uses an OpenAI-compatible endpoint or a ChatGPT plan. Tasks send directly by default;
  optional request review takes place in a separate native window. Document prereading can be
  requested, always enabled or disabled; while it runs, other AI requests wait, and completion
  shows a nonmodal ready status. Credentials stay in Keychain, and the local request log records
  metadata without document text. The AI and Edit inspectors preserve the document's vertical
  position and share the resizable right edge. Wide pages can scroll horizontally.
- **Translate in place**: select a paragraph and choose Translate from the context menu, the toolbar or
  ⇧⌘L; the translation is drawn over that block with a Show original / Translate chip and a fitted font size,
  never a side-by-side panel. Per-block results are cached in the document cache, so flipping, switching tabs,
  scrolling away and relaunching send nothing again. On a region-card tear the cover follows the page's two paper
  pieces, and opening or closing the tear sends nothing. The overlay writes nothing into the PDF.

## Tech stack (decided)

| Dimension | Choice | Rationale / ADR |
| --- | --- | --- |
| Rendering & compositing | **wgpu 30** (macOS → Metal; future Windows → DX12, Linux → Vulkan) | One GPU layer reused across all three platforms · [ADR-0003](docs/adr/0003-gpu-wgpu-shared-device.md) |
| PDF engine | **Backend trait abstraction + PDFium as the first implementation** (BSD-3), with a slot reserved for a pure-Rust backend | The only engine that supports rendering, per-glyph text boxes, links, forms and incremental save at once · [ADR-0002](docs/adr/0002-pdf-engine-backend.md) |
| UI | **SwiftUI + AppKit** (native macOS), with the portable layout, zoom, viewport and navigation-history rules in the platform-independent `lyra-reader-session` | Native look and feel, input methods and accessibility; a future shell swap reuses those rules instead of rewriting them · [ADR-0001](docs/adr/0001-native-ui-stack.md) |
| Bridging | **UniFFI** (control plane) + hand-written C ABI (GPU surface/device handoff) | Generates Swift bindings automatically, supports async and callback streams · [ADR-0004](docs/adr/0004-rust-swift-ffi.md) |
| License | This project is **MIT**; the Qt frontend dynamically links LGPL-3.0 Qt (see [third-party notices](THIRD-PARTY-NOTICES.md)) | [ADR-0005](docs/adr/0005-licensing.md) |
| Build | Cargo workspace + SwiftPM (**Command Line Tools only**, CLT 26.3 on this machine) | Develop without a full Xcode install · [ADR-0006](docs/adr/0006-build-without-xcode.md) |

## Directory layout

```
LyraReader/
├── Cargo.toml                  # Rust workspace (12 crates)
├── rust-toolchain.toml         # Pinned toolchain
├── crates/
│   ├── lyra-reader-core/              # Document model, geometry/coordinates, errors, backend traits (zero platform deps)
│   ├── lyra-reader-pdfium/            # PDFium implementation of DocumentBackend (feature-gated)
│   ├── lyra-reader-text/              # Text pages, per-glyph boxes, selection, search, reading order
│   ├── lyra-reader-edit/              # Annotation model, page operations, forms, incremental save, page-edit transaction
│   ├── lyra-reader-render/            # Tile pyramid, LOD, batch tile planning (cache stays in Swift, ADR-0007)
│   ├── lyra-reader-gpu/               # wgpu device/surface/compositor, shares MTLDevice with the native layer
│   ├── lyra-reader-session/           # Layout, zoom, viewport and navigation-history rules (platform-independent)
│   ├── lyra-reader-ai/                # LLM provider abstraction, context building, citation index
│   ├── lyra-reader-metadata/          # Info/XMP/first-page metadata recognition and BibTeX generation
│   ├── lyra-reader-xfa/               # Read-only XFA rendering and form-data display
│   ├── lyra-reader-ffi/               # UniFFI interface definitions + C ABI exports
│   └── lyra-reader-cli/               # Headless CLI: render/text/metadata/benchmarks (also the golden test entry point)
├── apps/macos/                 # SwiftPM package: LyraReaderKit (UI library) + LyraReader (app) + LyraReaderChecks (native regression runner)
├── scripts/                    # Build, packaging, PDFium fetch and check scripts
├── docs/                       # Design and planning documents (see below)
└── vendor/                     # Third-party binaries (pdfium, git-ignored)
```

> **Note**: `docs/` and `.gitignore` are intentionally **local-only** — they are not committed (both are listed in
> `.gitignore` itself). A fresh clone therefore contains code, scripts and this README, but no design documents and no
> default ignore rules, so build output (`target/`, `build/`, `apps/macos/.build/`, `vendor/`) shows up as untracked
> until you recreate a `.gitignore`.

## Quick start

```bash
./scripts/fetch-pdfium.sh          # PDFium dynamic library (needed for rendering; not committed)
./scripts/build-rust.sh            # Rust static library + generated UniFFI Swift bindings
cd apps/macos && swift build       # add --disable-sandbox in a sandboxed shell
swift run LyraReader               # LYRA_READER_OPEN=/path/to.pdf opens a document at launch
./scripts/make-app-bundle.sh       # output: build/LyraReader.app
./scripts/check.sh                 # full gate: Rust tests, Swift build, native regression suite
```

The developer commands that are not needed to build and run — headless test hooks, fixture generation,
reference-raster comparisons, the CLI inspection commands and the measurement recipes — are documented in the
design notes rather than here.

## Documentation index

The design documents live in `docs/` in the working copy and are **not committed** (see the note under
*Directory layout*), so the links below resolve locally. Everything explanatory lives there: the README
carries the overview, and the only documents that ship with the code are this file, the licence and
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

| Document | Contents |
| --- | --- |
| [01 Product definition](docs/01-product.md) | Positioning, scenarios, feature tiers, non-goals, success criteria |
| [02 Architecture overview](docs/02-architecture.md) | Layers, crate responsibilities, threading, data flow, portability |
| [03 Rendering pipeline](docs/03-rendering.md) | Coordinates, tile pyramid, cache, PDFium parallelism, GPU compositing |
| [04 UI/UX design](docs/04-ui-ux.md) | Window layout, sidebar, toolbar, shortcuts, gestures, accessibility |
| [05 FFI contract](docs/05-ffi.md) | Object model, threading rules, GPU device/layer handoff |
| [06 AI and advanced reading](docs/06-ai.md) | Previews, region discussion, summarisation, translation, document chat, privacy |
| [07 Roadmap](docs/07-roadmap.md) | Milestones, deliverables, exit criteria, risks |
| [08 Task list](docs/08-tasks.md) | Checkable task breakdown with decisions taken and why |
| [09 Development setup](docs/09-dev-setup.md) | Environment facts, build commands, packaging, workarounds without Xcode |
| [10 Text and citations](docs/10-text-and-citations.md) | Text layer, citation detection, bibliography attribution, caption indexing |
| [11 Content editing](docs/11-content-editing.md) | The content editor in Chinese: interaction, the three hard decisions, limits, verification |
| [12](docs/12-readme-feature-notes.md) / [13](docs/13-readme-measurements.md) / [14](docs/14-readme-intro-archive.md) | Material moved out of this README: feature implementation notes, measurement recipes, the former overview |
| [15](docs/15-document-saving.md) | The save model: working copies, the annotation cache, backups and what a failed save leaves behind |
| [16](docs/16-renaming.md) | The ArisReader to LyraReader rename: scope, compatibility kept, and what migrates on first open |
| [17](docs/17-review-notes.md) / [18](docs/18-eval-latest.md) / [19](docs/19-eval-audit.md) / [20](docs/20-m4-previews-notes.md) / [21](docs/21-review-pr9-notes.md) | Historical reviews and evaluation audits, kept for context — not the current state |
| [22](docs/22-architecture-and-rust-audit.md) | Architecture and Rust-robustness audit: the counterexample catalogue behind the refactor |
| [23](docs/23-audit-todo.md) | The audit's remediation list: what was moved, with PR numbers and the evidence each entry requires |
| [24](docs/24-drift-checklist.md) | Periodic drift checklist and the measured baselines (line counts, unsafe/unwrap, goldens, corpora) |
| [25](docs/25-post-refactor-independent-audit.md) | Independent post-refactor audit: the three regressions it found, their fixes, and what remains |
| [26](docs/26-performance-baseline-and-plan.md) | Performance baseline and plan: measurement definitions, first-frame attribution, the fixes merged so far, the memory audit, and what is deliberately not done |
| [ADR](docs/adr/) | Architecture decision records |

## Milestones at a glance

| Milestone | Theme | Status |
| --- | --- | --- |
| M0 | Skeleton, FFI path, GPU interop | Complete |
| M1 | Minimum readable loop | Complete for reading; performance budgets are now visible in the in-app performance panel |
| M2 | Reading experience | Complete: tabs, independent windows, outline, search, bookmarks, page-corner flags, facing pages |
| M3 | Annotation and editing | Complete: annotations (incl. stamps, image signatures, typed/drawn/Continuity signatures), page operations, forms filling without a tool, redaction (Edit workspace), flattened copies, printing |
| M4 | Advanced reading | Complete: citation/figure/table previews, citation attribution, captions, metadata and BibTeX |
| M5 | AI assistant | Broadly complete: document chat, region questions with an inline card, document/selection summaries, sidebar and in-place translation, reading notes, vision on both connections, local request log; cross-document Q&A not done |
| M6 | Cross-platform | In progress: native Linux port on a separate, unmerged branch; Windows shell not started |
| M7 | Polish: accessibility, i18n, updates | In progress: performance pass delivered (startup, sharp-on-stop, memory audit); accessibility, i18n and updates not started |

Per-milestone detail, measurements and the remaining work live in the design notes, not here.

## License

This project is released under the MIT licence ([LICENSE](LICENSE)). The components it ships or links are
listed in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md), including the Qt frontend's dynamically linked
dependencies and distribution requirements. No AGPL component is included (MuPDF is excluded on purpose).
The decision record is [ADR-0005](docs/adr/0005-licensing.md).

Notable components: PDFium (BSD-3-Clause), wgpu (Apache-2.0), pdfium-render (MIT OR Apache-2.0), UniFFI
(MPL-2.0, build-time only), ureq (MIT OR Apache-2.0), rustls (Apache-2.0 OR ISC OR MIT), unicode-segmentation
(MIT OR Apache-2.0, pinned to the Unicode 16 tables that match the Swift runtime), Noto Sans SC (SIL Open
Font License 1.1, shipped subsetted as `LyraReader Sans SC`), rcgen (tests only). Interface icons are SF Symbols,
used under Apple's licence for in-app use on Apple platforms only: they may not become an application icon or
mark, may not be redistributed as an icon set, and a Linux or Windows shell must bring its own icons. The
application icon is original artwork made for this project.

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
| License | This project is **MIT**; all dependencies use permissive licenses | [ADR-0005](docs/adr/0005-licensing.md) |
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
listed in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md); all of them are permissive, and no AGPL component is
included (MuPDF is excluded on purpose). The decision record is [ADR-0005](docs/adr/0005-licensing.md).

Notable components: PDFium (BSD-3-Clause), wgpu (Apache-2.0), pdfium-render (MIT OR Apache-2.0), UniFFI
(MPL-2.0, build-time only), ureq (MIT OR Apache-2.0), rustls (Apache-2.0 OR ISC OR MIT), unicode-segmentation
(MIT OR Apache-2.0, pinned to the Unicode 16 tables that match the Swift runtime), Noto Sans SC (SIL Open
Font License 1.1, shipped subsetted as `LyraReader Sans SC`), rcgen (tests only). Interface icons are SF Symbols,
used under Apple's licence for in-app use on Apple platforms only: they may not become an application icon or
mark, may not be redistributed as an icon set, and a Linux or Windows shell must bring its own icons. The
application icon is original artwork made for this project.

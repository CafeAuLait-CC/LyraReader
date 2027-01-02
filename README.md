# LyraReader

A fast, native PDF reader for papers and technical documents. A shared Rust engine does document,
text, rendering, annotation and AI work; platform shells provide the native interface:

- **macOS** — SwiftUI/AppKit (`apps/macos`), the primary platform.
- **Linux** — Qt Quick 6 (`apps/desktop-qt`), currently in **beta**.
- **Windows** — not started; the Qt shell is intended to be reusable there.

Read, annotate and edit PDFs without a web view, with clickable citations and figures, a searchable
outline, metadata and BibTeX, and an optional AI assistant. The repository, Rust crates
(`lyra-reader-*`), Swift modules (`LyraReaderKit`, `LyraReaderFFI`) and environment variables
(`LYRA_READER_*`) share the `lyra` prefix; the application, bundle and icon say **LyraReader**.

## Status

| Platform | Status | Notes |
| --- | --- | --- |
| macOS | Working | Native shell; Rust engine; full regression gate |
| Linux (Qt) | **Beta / preview** | Qt 6.8/6.10 CI covers offscreen checks and disposable installation; desktop integration and some device/accessibility acceptance remain |
| Windows | Not started | Qt shell planned to be reused; platform glue/packaging TBD |

The Linux Qt shell shares the engine, session policy and reading-position identity with macOS;
it is beta because packaging, portal/printer/multi-monitor, screen-reader speech and physical
trackpad/FPS acceptance are not complete. See *Known limitations* below.

Working today on macOS and the Qt shell's beta scope: GPU-composited reading with sharp deep zoom,
selection and search (including cross-page/cross-column selection that skips repeated running
headers/footers), encrypted PDF password prompts, tabs, independent windows and same-window split
views (second document or a full-height Lyra pane), focus reading mode, outline and live section
tracking, annotated thumbnails and replies, highlight/underline/strikethrough/ink/shapes/sticky notes/text boxes/stamps
and image signatures written back to the PDF, staged page editing with undo, merge/split, forms,
redaction that removes content, printing, bookmarks, citation/figure/table previews, paper metadata
with BibTeX, annotation export, an index cache, and the AI assistant (summary, chat, translation,
reading notes). Signed originals remain read-only; Save As is used for derived copies.

Deliberately not done: Windows shell, automatic updates, and some editing niceties documented in the
development notes. In-place body-text editing and full content editing have separate documented limits.

## Capabilities

- **Read** — GPU-composited pages at display resolution, tile pyramid for deep zoom, facing pages,
  page gap, Actual Size / Fit Width / Fit Page, independent windows, four paper-appearance presets
  (Original, Warm Paper, Night Reading with dark or white paper).
- **Open and split** — encrypted PDFs open with a secure password field in the reader window; cross-page and
  cross-column selection skips repeated running headers/footers; split the same window into a second
  document or a full-height Lyra pane (chat, summary, translation, notes). The window requests room
  beside the primary document. If a Qt tiling compositor declines the resize, an explicit choice
  offers splitting inside the current window at the same zoom. Document panes retain independent
  tabs, positions, selections and frozen previews; swap only changes placement. Closing the second pane uses
  its Save/Discard/Cancel flow. Lyra reuses its existing model, and an owned Summary/review stays
  reachable in the drawer when only the split layout closes. Focus Reading (⇧⌘F on macOS, Ctrl+Shift+F on Qt) hides the chrome
  without moving the page or changing zoom. On macOS it fills the reader with an optional 6 pt frame.
  A brief reminder shows how to exit with Esc. Hover at the top left to reveal the exit button beside
  the window controls. On macOS, you can also choose View > Exit Focus Mode.
- **Navigate** — original-title outline with live highlighting, annotated thumbnails, document search,
  per-window Back/Forward across preview jumps.
  On Qt, Ctrl+1 now selects Continuous Pages and Ctrl+3 selects Facing Pages. Fit Width
  moves from Ctrl+1 to Ctrl+9. Ctrl+Shift+9 fits the page. Ctrl+G and Ctrl+Shift+G
  cycle through search results. On Qt, the glasses button (F10) opens the application menu
  for files, recents, settings, app information and quitting. Right-click a tab to save,
  move or split its document. External changes are detected automatically. If you cancel
  an update or it fails, use **Review External Change…** on the affected tab to try again.
  The book button controls layout and paper appearance.
  Use `Ctrl+\` to open a second document, `Ctrl+Alt+\` for Lyra, `Ctrl+Alt+Shift+\` to swap
  document panes and `Ctrl+Shift+\` to end the split.
- **Annotate** — four sliding tool rows (Annotate, Edit, Fill & Sign, Export) with a contextual
  inspector; markup, ink, shapes, sticky notes, text boxes, stamps and image signatures, undo,
  crash recovery and verified writes into the original PDF. Saving in place keeps one verified
  previous version per PDF path in the application cache. On macOS, choose **Reading → Reveal
  Latest Backup in Finder** after saving to locate it. On Qt, choose **More commands → Reveal
  Latest Backup in File Manager**. Clearing the cache removes it.
  On macOS, right-click selected text to highlight it and add a note, or right-click an existing
  highlight to attach a note in its colour. Click the highlight and choose a toolbar swatch to
  recolour both. Elsewhere on the page, **Add Sticky Note** places a standalone note. The
  **Sticky Notes** filter in the Annotations sidebar shows both kinds.
- **Reduce file size on macOS** — choose File → Reduce File Size… to preview a smaller copy.
  Lossless preserves image samples and merges identical images. High, Medium and Low target
  300, 150 and 72 ppi for eligible RGB images. Save As writes the previewed copy.
- **Quit safely** — Save All / Discard All / Cancel across every window; resolved drafts are not
  restored, while a crash or SIGTERM still offers recovery.
- **Edit pages** — rotate, delete, reorder, insert, extract, merge, split; redaction via
  Edit → Redact → Blackout/Erase; flattened copies; forms; document properties (Info/XMP); printing.
- **Papers** — author–year, bracketed, superscript and parenthetical citations; figure/table/algorithm
  previews with transparent crops; metadata recognition and BibTeX. Each figure or table preview
  remembers its position and size after you move or resize it. New previews open beside the
  clicked mention.
- **AI** — Summary, Translate, Chat and Reading notes in a native sidebar; local request preview and
  history; OpenAI-compatible endpoints or ChatGPT; credentials in the system vault; metadata-only
  request log. In-place translation draws over the source block and writes nothing to the PDF.
  In **Settings → Lyra AI → Connection → ChatGPT plan**, choose a model and its reasoning
  effort. **Model default** leaves the effort unspecified. On Qt, use **Reload models** to
  refresh a catalog saved by an older version.

## Tech stack

| Dimension | Choice |
| --- | --- |
| Rendering | wgpu 30 (macOS Metal; Linux Vulkan/OpenGL; future Windows DX12) |
| PDF engine | Backend trait with PDFium as the first implementation (BSD-3) |
| UI | SwiftUI/AppKit on macOS; Qt Quick 6 on Linux (Qt 6.7+; CI pins 6.8.3 and 6.10.2) |
| Shared behaviour | Rust crates for document, text, edit, render plans, session/layout/zoom, AI and metadata |
| Bridging | UniFFI control plane + narrow C ABI for the Qt shell and GPU surface/device handoff |
| Build | Cargo workspace; SwiftPM (Command Line Tools only) for macOS; CMake + Qt for Linux |
| License | MIT project; dynamically linked Qt is LGPL-3.0; see [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) |

## Directory layout

```
LyraReader/
├── crates/
│   ├── lyra-reader-core        # document model, geometry, errors, backend traits
│   ├── lyra-reader-pdfium      # PDFium backend (rendering, text, edit, save)
│   ├── lyra-reader-text        # text pages, selection, citations, passages
│   ├── lyra-reader-edit        # annotations, adoption, page edits, transactions, recovery
│   ├── lyra-reader-render      # tile/LOD/batch planning (cache stays in the shell, ADR-0007)
│   ├── lyra-reader-gpu         # wgpu device/surface/compositor
│   ├── lyra-reader-session      # layout, zoom, viewport, anchor, wheel, navigation history
│   ├── lyra-reader-ai          # providers, context, prompts, transport, audit
│   ├── lyra-reader-metadata    # Info/XMP metadata and BibTeX
│   ├── lyra-reader-xfa         # read-only XFA rendering and form data
│   ├── lyra-reader-ffi         # UniFFI API + C ABI
│   ├── lyra-reader-runtime     # Qt shell runtime support
│   ├── lyra-reader-desktop-ffi # narrow C ABI for the Qt shell
│   └── lyra-reader-cli         # headless render/text/metadata/benchmarks; golden entry point
├── apps/macos/                 # SwiftPM: LyraReaderKit, LyraReader, LyraReaderChecks
├── apps/desktop-qt/            # Qt Quick shell: QML, C++, CMake, Linux platform files, tests
├── scripts/                    # build, PDFium fetch, checks, packaging helpers
├── tests/fixtures/             # committed synthetic fixtures and goldens
├── vendor/                     # PDFium binaries (git-ignored)
└── docs/                       # design notes (local-only; see below)
```

`docs/` and `.gitignore` are intentionally local-only and not committed; a fresh clone contains the
code, scripts, fixtures and this README. The README is the overview; the only other shipped documents
are the licence, [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) and platform resources.

## Quick start

### macOS

```bash
./scripts/fetch-pdfium.sh          # PDFium dylib, not committed
./scripts/build-rust.sh            # Rust static library + generated UniFFI bindings
cd apps/macos && swift build       # add --disable-sandbox in a sandboxed shell
swift run LyraReader               # LYRA_READER_OPEN=/path/to.pdf opens a document
./scripts/make-app-bundle.sh       # build/LyraReader.app
./scripts/check.sh                 # Rust tests + Swift build + native regression suite
```

### Linux (Qt beta)

Requirements: Qt 6.7+ (Core/Gui/Qml/Quick/QuickControls2/Concurrent/ShaderTools/Widgets/PrintSupport,
plus Qt Test/Network for checks), QtKeychain 0.14+, ICU i18n/uc, CMake 3.22+, Python 3.10+, Rust, and
Linux PDFium.

```bash
./scripts/fetch-pdfium-linux.sh    # pinned Linux PDFium
./scripts/build-qt.sh              # CMake configure/build -> build/desktop-qt-debug/LyraReader
./build/desktop-qt-debug/LyraReader /path/to/paper.pdf
./scripts/check-qt.sh              # offscreen ctest + Rust desktop tests
./scripts/check-qt.sh --native     # existing Wayland/X11 session, when available
```

Opening several local PDFs in one desktop launch opens them as tabs in one window.
The command line accepts multiple paths too. Use `--` before a path starting with a dash.
**Show in File Manager** on tabs and recent documents requests selection of the PDF
over the optional Qt D-Bus FileManager1 interface. When that interface is unavailable,
or the PDF has moved, the reader opens its containing folder if it still exists.

Choose **More commands → Show Performance Panel** (Ctrl+Alt+P) in a reader to see frame queue
intervals for its window, raster activity and shared cache budgets. The last 120
intervals include idle gaps and panel updates. They do not measure display refresh
or GPU time. The overlapping cache budgets do not represent total memory use.

CI builds Qt 6.8.3 and 6.10.2 once each, then runs focused checks, six QtTest function
shards (including every data row), and disposable-install/icon/parser checks in parallel.
Checksummed runtime artifacts avoid rebuilding in test jobs; compiler and CMake caches
accelerate subsequent builds. Both Qt versions share downloaded Ubuntu packages verified
against fresh signed indexes. Slow or failed downloads retry on a second Ubuntu mirror
before installation. `LYRA_READER_QT_BUILD_JOBS` controls local build parallelism
(default: 2; CI: 4).

PR path selection skips unrelated platform builds; shared Rust, fixtures, CI/scripts,
Qt-consumed macOS assets, and unknown paths run both platforms. Documentation-only PRs
skip builds. Master pushes and manual runs always run the full graph. The established
`macos-shell` and both `linux-qt` check names remain present, accepting intentional skips
and rejecting failures or incomplete shard coverage. XML, coverage, and build diagnostics
are retained as versioned artifacts. These offscreen/loader gates do not prove native
GPU presentation or desktop integration.

Focused Qt checks also validate native-density texel coverage on isolated Mesa OpenGL
and Vulkan surfaces at DPR 1 and simulated DPR 1.25. These software-driver checks
catch sampling regressions without claiming physical GPU/display or desktop-input
coverage.

Cold Qt builds compile Rust and independent C++ objects concurrently; final links wait
for the matching Rust library. CI uses Ninja with two C++ compile slots alongside two
Cargo workers. Qt checks keep one ordered `ReaderChecks` registry, with declarations in
`tests/ReaderChecks.h` and implementations grouped by feature. Add each new test/data
slot to that header so discovery and all data rows remain covered. Manual CI's
`cold_qt_compile` option bypasses CMake and ccache reuse for a controlled Qt compilation
benchmark; it retains the usual Rust dependency and Qt SDK caches.

### Tests and data

```bash
cargo fmt --all -- --check
cargo clippy --workspace --all-targets -- -D warnings
cargo test --workspace
```

Text/citation/geometry changes also require the five corpora described in the development notes
(`LYRA_READER_PDF_SAMPLES` and `LYRA_READER_EVAL_PAPERS`); the current contract is
**239/240 · 125 · 58/43 · 853/874/52/13/0 · 583/426/519/0/0/427**. Private samples are reported as
not run, never as passed. A full native run is the authority on real rendering, not the headless
unit tests alone.

## Known limitations (Qt beta)

- Screen-reader speech (AT-SPI/Orca) has not been accepted on Linux; the Qt shell exposes native
  controls and keyboard operation, but this is not a VoiceOver-equivalent claim.
- Physical precision-trackpad gesture feel, rapid-flick behaviour and physical FPS have not been
  measured; event-injection and shared scroll/layout math are covered.
- Installed application-menu launch, real portal file pickers, physical printers, fractional
  multi-monitor scaling and distribution packages (Flatpak/AppImage/deb) remain to be completed.
- Some newer macOS features are still being ported. `session::ink` is still a Qt-side sibling of the
  macOS `InkSplitter`; a single shared ink implementation is deferred (see the development notes).
- With two documents, Qt render traces track each pane independently on one shared window
  timeline. The top-level content is the primary pane even after swapping sides. The second
  pane is in `secondary_pane`. Pointer position indicates arrival, not consumption. Scene
  callbacks do not measure compositor presentation or physical FPS.
- Windows shell and packaging are not started.

## Documentation

Design notes, task lists, audit records and measurement recipes live in `docs/` in the working copy
and are **not committed** (see *Directory layout*). Start with `docs/01-product.md`,
`docs/02-architecture.md`, `docs/09-dev-setup.md`, `docs/07-roadmap.md` and `docs/24-drift-checklist.md`;
the ADRs under `docs/adr/` record the UI stack, PDF backend, GPU, FFI, licensing, CLT/SwiftPM build and
cache/scheduling decisions. The Linux-specific integration record lives in
`docs/linux-merge-readiness-2026-12-09.md` and the receipt review beside it.

## Milestones

| Milestone | Theme | Status |
| --- | --- | --- |
| M0–M2 | Skeleton/FFI/GPU, readable loop, reading experience | Complete |
| M3 | Annotations, page operations, forms, redaction, printing | Complete |
| M4 | Citation/figure/table previews, captions, metadata/BibTeX | Complete |
| M5 | AI assistant, summaries/chat/translation/notes | Broadly complete; cross-document Q&A not done |
| M6 | Cross-platform | macOS complete; Linux Qt beta; Windows not started |
| M7 | Polish: accessibility, i18n, updates | In progress; packaging/accessibility/update work remains |

Detailed exit criteria, measurements and remaining work live in the development notes, not here.

## License

MIT ([LICENSE](LICENSE)). Third-party components and their licences are listed in
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md); all are permissive. The Qt shell dynamically links
Qt under LGPL-3.0 (or a commercial Qt licence) and uses QtKeychain (BSD-2-Clause) and ICU
(Unicode-3.0), with notices bundled by the CMake install rules. PDFium is BSD-3-Clause. Interface
icons are SF Symbols on Apple platforms, used under Apple's in-app licence; they are not an
application icon or redistributable icon set, and the Qt/Windows shells bring their own icons. The
application icon is original artwork.

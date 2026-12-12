#!/usr/bin/env bash
# Build only the Qt desktop frontend and its narrow Rust static library.
# No Swift, Qt Rust bindings, or Qt system dependencies are added to other crates.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PROFILE=debug
if [ "${1:-}" = --release ]; then PROFILE=release; shift; fi
if [ $# -ne 0 ]; then echo "Usage: $0 [--release]" >&2; exit 2; fi
BUILD_JOBS="${LYRA_READER_QT_BUILD_JOBS:-2}"
if ! [[ "$BUILD_JOBS" =~ ^[1-9][0-9]*$ ]]; then
    echo "LYRA_READER_QT_BUILD_JOBS must be a positive integer" >&2
    exit 2
fi
cd "$ROOT"
cmake -S apps/desktop-qt -B "build/desktop-qt-$PROFILE" \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo -DLYRA_READER_RUST_PROFILE="$PROFILE"
cmake --build "build/desktop-qt-$PROFILE" --parallel "$BUILD_JOBS"
echo "Run: $ROOT/build/desktop-qt-$PROFILE/LyraReader /path/to/paper.pdf"

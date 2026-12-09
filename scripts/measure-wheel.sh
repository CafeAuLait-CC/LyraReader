#!/usr/bin/env bash
# Capture real mouse-wheel gestures in a local AppKit window. No global input permissions.
#
# The probe compiles the production `WheelMotion` adapter against the generated UniFFI
# bindings and the Rust static library, so a recorded gesture measures the same policy the
# reader ships. Run `./scripts/build-rust.sh --debug` first; the Swift bindings object is
# built on demand below.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PROBE_DIR="${TMPDIR:-/tmp}/lyra-wheel-probe"
BUILD_DIR="$ROOT/apps/macos/.build/debug"
LIB="$ROOT/apps/macos/.rust/lib/liblyra_reader_ffi.a"
BINDINGS_OBJECT="$BUILD_DIR/LyraReaderBindings.build/LyraReaderBindings.swift.o"
MODULE_MAP="$BUILD_DIR/LyraReaderFFI.build/module.modulemap"
mkdir -p "$PROBE_DIR/modulecache"

if [ ! -f "$LIB" ]; then
  echo "missing $LIB: run ./scripts/build-rust.sh --debug first" >&2
  exit 1
fi
if [ ! -f "$BINDINGS_OBJECT" ] || [ ! -f "$MODULE_MAP" ]; then
  echo "==> Building the generated Swift bindings (SwiftPM)"
  (cd "$ROOT/apps/macos" && swift build --target LyraReaderBindings --disable-sandbox)
fi

swiftc -parse-as-library -module-cache-path "$PROBE_DIR/modulecache" \
  -I "$BUILD_DIR/Modules" \
  -Xcc -fmodule-map-file="$MODULE_MAP" \
  "$ROOT/apps/macos/Sources/LyraReaderKit/WheelMotion.swift" \
  "$ROOT/scripts/wheel-probe.swift" \
  "$BINDINGS_OBJECT" "$LIB" \
  -framework Metal -framework QuartzCore \
  -o "$PROBE_DIR/wheel-probe"
exec "$PROBE_DIR/wheel-probe" "${1:-$PROBE_DIR/events.jsonl}"

#!/usr/bin/env bash
#
# Builds the Cenda native kernels (libcenda_kernels.so) from the CURRENT sources.
#
# Wired into the "Stonebreak" IntelliJ run configuration as a before-launch step
# (exec:exec@cenda-kernels on openmason-engine/cenda/pom.xml, which picks a bash per OS), so launching
# the game always runs against a lib built from the checked-out tree. Also safe to
# run by hand:
#
#     openmason-engine/cenda/build-kernels.sh [debug|release|asan]
#
# A missing toolchain or a compile error prints a warning and exits 0: the library of the last build may still do.
# Whether it fits is checked when it is loaded: the Java side is generated from the same headers
# (openmason-engine/bindgen), with their versions, and says which API has another one.

set -uo pipefail

PRESET="${1:-release}"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="$HERE/build/$PRESET"
case "$(uname -s)" in
  Darwin) LIB_NAME=libcenda_kernels.dylib ;;
  MINGW*|MSYS*|CYGWIN*) LIB_NAME=cenda_kernels.dll ;;
  *) LIB_NAME=libcenda_kernels.so ;;
esac
LIB="$BUILD_DIR/native/kernels/$LIB_NAME"


warn() { echo "[cenda] WARNING: $*" >&2; }

# `cmake --preset` resolves CMakePresets.json against the CWD, so anchor to the
# cenda dir regardless of where the caller (IntelliJ, shell) invoked us from.
cd "$HERE" || { warn "cannot enter $HERE — skipping native kernels."; exit 0; }

# $CMAKE_BIN, then PATH, then the installers' default locations: an IDE launched before CMake was
# installed keeps its old PATH.
CMAKE="${CMAKE_BIN:-}"
if [[ -z "$CMAKE" ]]; then
  for c in "$(command -v cmake 2>/dev/null || true)" \
           "/c/Program Files/CMake/bin/cmake.exe" \
           "/opt/homebrew/bin/cmake" "/usr/local/bin/cmake" "/snap/bin/cmake"; do
    [[ -n "$c" && -x "$c" ]] && CMAKE="$c" && break
  done
fi
if [[ -z "$CMAKE" ]]; then
  warn "cmake not found - skipping the native libraries; the ones of the last build are used, if there are any."
  warn "run '$HERE/setup-cenda.sh' to install the toolchain and build."
  exit 0
fi

# Configure only when the cache is absent; cmake re-configures itself on preset changes.
if [[ ! -f "$BUILD_DIR/CMakeCache.txt" ]]; then
  echo "[cenda] configuring '$PRESET' preset..."
  if ! "$CMAKE" --preset "$PRESET" >/dev/null; then
    warn "cmake configure failed - skipping the native libraries; the ones of the last build are used, if there are any."
    warn "run '$HERE/setup-cenda.sh --check' to see whether the toolchain is complete."
    exit 0
  fi
fi

# Incremental: a no-op in well under a second when nothing changed.
if ! "$CMAKE" --build --preset "$PRESET" --parallel "$("$BASH" "$HERE/build-jobs.sh" || echo 4)" >/dev/null; then
  warn "the native libraries failed to build - the ones of the last build are used, if there are any."
  warn "re-run '$0 $PRESET' without redirection, or 'cmake --build --preset $PRESET', to see the errors."
  exit 0
fi

# Multi-config generators (Visual Studio, Xcode) put the library in a config sub-directory.
if [[ ! -f "$LIB" ]]; then
  for CONFIG in Release Debug; do
    [[ -f "$BUILD_DIR/native/kernels/$CONFIG/$LIB_NAME" ]] && LIB="$BUILD_DIR/native/kernels/$CONFIG/$LIB_NAME" && break
  done
fi

if [[ ! -f "$LIB" ]]; then
  warn "build reported success but $LIB is missing."
  exit 0
fi

echo "[cenda] kernels ready: $LIB"

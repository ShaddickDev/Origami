#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PREFIX="${ORIGAMI_PREFIX:-$HOME/.local}"
MODE="${1:-both}"

build_one() {
  local preset="$1"
  echo "==> Configuring Origami ($preset)..."
  cmake --preset "$preset" "$ROOT"
  echo "==> Building Origami ($preset)..."
  cmake --build --preset "$preset" -j"$(nproc)"
  echo "==> Testing Origami ($preset)..."
  QT_QPA_PLATFORM=offscreen ctest --preset "$preset"
  echo "==> Installing Origami ($preset) to $PREFIX..."
  cmake --install "$ROOT/$([ "$preset" = "dev" ] && echo build-dev || echo build)" --prefix "$PREFIX"
}

case "$MODE" in
  release)
    build_one release
    ;;
  dev)
    build_one dev
    ;;
  both)
    # Install Release first, then Dev so origamid keeps dev-ai enabled while both
    # `origami` (Release) and `origami-dev` (Dev) sit side-by-side in $PREFIX/bin.
    build_one release
    build_one dev
    ;;
  *)
    echo "Usage: $0 [release|dev|both]" >&2
    exit 2
    ;;
esac

echo "==> Done! Launch 'origami' (Release) or 'origami-dev' (Dev)."

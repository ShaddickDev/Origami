#!/usr/bin/env bash
# Run from the stripped release worktree. Never capture desktop windows.
set -euo pipefail
build=${1:-build}
cmake -S . -B "$build" -DORIGAMI_BUILD_ORIGAMID=OFF
cmake --build "$build" -j4 --target origami origami-bar origami-flyout origami-spotlight origami-snap
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
capture() {
  local name=$1 size=$2
  shift 2
  env -i ORIGAMID="${ORIGAMID:-$(command -v origamid)}" PATH=/usr/bin:/bin HOME="$tmp" USER=Alex LANG=C.UTF-8 TZ=UTC \
    QT_QPA_PLATFORM=offscreen ORIGAMI_DEMO=1 ORIGAMI_SPOTLIGHT_ACTIONS=1 \
    OMARCHY_LOOK_SCREENSHOT="$tmp/$name.png" OMARCHY_LOOK_SIZE="$size" \
    timeout 15 "$@"
  test -s "$tmp/$name.png"
}
for page in home themes wallpapers frames glass bar shortcuts; do
  name=$page
  if [[ $page == bar ]]; then name=bar-page; fi
  capture "$name" 1280x860 "$build/app/origami" --page "$page"
done
capture bar 1400x60 "$build/shell/origami-bar"
capture spotlight 760x480 "$build/shell/origami-spotlight"
capture flyout 872x307 "$build/shell/origami-flyout"
capture snap 926x168 "$build/shell/origami-snap"
cp "$tmp"/*.png docs/images/

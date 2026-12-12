# Origami

A modular desktop app and shell for Linux. It is Omarchy first, where it ships
as the **Omagami** plugin, and runs standalone on Hyprland, niri and Mango.

> Early days: phase 1 of [the plan](docs/plan.md). The change log, the module
> system, the no-trace test and the compositor service are in; see
> [modules/README.md](modules/README.md) and [docs/dbus.md](docs/dbus.md).

## Layout

| Path | What |
|---|---|
| `app/` | The Origami app (C++ only: Qt Widgets, every control drawn by hand) |
| `crates/origamid/` | The background service (Rust) |
| `shell/` | Origami's own surfaces: `origami-bar`, the native bar (C++, layer-shell) |
| `plugin/omagami/` | The Omagami plugin for Omarchy |
| `modules/` | How modules are described, installed and removed |
| `data/` | Files installed with Origami (D-Bus activation) |
| `docs/` | The plan, design notes and the D-Bus API |

## Building

The app:

```sh
bin/build          # cmake into build/
bin/test           # the app's tests, offscreen
./build/app/origami
ORIGAMI_DEMO=1 ./build/app/origami   # a made-up desktop instead of yours
```

The bar: turn on "Origami's bar" on the app's Bar page, or
`origamid module add origami.bar`. `./build/shell/origami-bar --preview`
shows it in a window (`1` `2` `3` shape, arrows edge, `A` tuck away, `G` glass).

The app reads your desktop from `origamid serve` over D-Bus, and offers to
start it when it isn't running. Its settings live in
`~/.config/origami/settings.json`, which `origamid uninstall` removes.

| Key | Does |
|---|---|
| `1`–`9`, `0` | Go to a page |
| `Ctrl+PgUp` / `Ctrl+PgDn` | Previous or next page |
| `Tab`, arrows, `Space` | Move between, turn, pick and fold controls |
| `Ctrl+Z` / `Ctrl+Shift+Z` | Undo, redo |
| `?` | Every shortcut |
| `Q` | Quit |

The service (needs Rust):

```sh
cargo build
./target/debug/origamid --detect
```

## Licence

GPL-3.0-or-later. See [LICENSE](LICENSE). Copyright (C) 2026 ShaddickDev.

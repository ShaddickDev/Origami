# Origami

A modular desktop app and shell for Linux. It is Omarchy first, where it ships
as the **Omagami** plugin, and runs standalone on Hyprland, niri and Mango.

> Early days: phase 1 of [the plan](docs/plan.md). The change log, the module
> system, the no-trace test and the compositor service are in; see
> [modules/README.md](modules/README.md) and [docs/dbus.md](docs/dbus.md).

## Layout

| Path | What |
|---|---|
| `app/` | The Origami app (C++, Qt Quick) |
| `crates/origamid/` | The background service (Rust) |
| `shell/` | Origami's own surfaces, starting with the native bar (C++, layer-shell) |
| `plugin/omagami/` | The Omagami plugin for Omarchy |
| `modules/` | How modules are described, installed and removed |
| `data/` | Files installed with Origami (D-Bus activation) |
| `docs/` | The plan, design notes and the D-Bus API |

## Building

The app:

```sh
cmake -S . -B build
cmake --build build
./build/app/origami
```

The service (needs Rust):

```sh
cargo build
./target/debug/origamid --detect
```

## Licence

GPL-3.0-or-later. See [LICENSE](LICENSE). Copyright (C) 2026 ShaddickDev.

# Building Origami from source

It needs Qt 6 (base, SVG), layer-shell-qt, CMake and Rust. On Omarchy:

```sh
omarchy-pkg-add base-devel cmake rust qt6-base qt6-svg layer-shell-qt
cargo build        # origamid
bin/build          # the app, the bar and Spotlight into build/, and Origami Liquid in liquid/ when Hyprland's headers are there
bin/test           # the app's and the bar's tests, offscreen
cargo test         # origamid's tests, including the no-trace test
```

Try it:

```sh
./target/debug/origamid serve &              # the service
./build/app/origami                          # the app
ORIGAMI_DEMO=1 ./build/app/origami           # a made-up desktop instead of yours
./build/shell/origami-bar --preview          # the bar on its own: 1 2 3 shape, arrows edge, A tuck away, G glass
./build/shell/origami-spotlight --preview    # Spotlight on its own
```

Turn on the bar or Spotlight at the top of their pages, or:

```sh
./target/debug/origamid module add origami.bar          # Omarchy hosts the styled bar with its configured widgets
./target/debug/origamid module add origami.spotlight    # Super + Period
./target/debug/origamid module remove origami.bar       # everything it changed is back
./target/debug/origamid uninstall --dry-run             # what removing Origami would undo
```

From a source build, the bar and Spotlight start when turned on, but not at
login. Settings are in `~/.config/origami/settings.json`, and Origami's state
in `~/.local/state/origami` and `~/.local/share/origami`.

## `origamid` commands

```sh
origamid --detect                      # the compositor and whether this is Omarchy
origamid compositor state | watch      # the desktop as JSON, or its changes
origamid desktop uptime | themes       # uptime, Omarchy's themes
origamid desktop displays              # the displays, as JSON
origamid desktop set-display <name> mode|scale|rotation <value>
origamid desktop arrange <name>=<x>x<y> ...
origamid module available | list       # shipped modules, installed modules
origamid module add <id> | remove <id> [--dry-run]
origamid module sync                   # follow changed settings
origamid log                           # every recorded change and how it will be undone
origamid uninstall [--dry-run]         # remove Origami and everything it changed
```

## How it fits together

| Path | What |
|---|---|
| `app/` | `origami`, the app. C++ only: Qt Widgets, every control drawn by hand |
| `shell/` | `origami-bar`, the bar (one per screen), and `origami-spotlight` |
| `crates/origamid/` | `origamid`, the service (Rust): compositor, change log, modules |
| `modules/` | The shipped modules, and how to write one ([modules/README.md](../modules/README.md)) |
| `plugin/omagami/` | The Omagami plugin for Omarchy (to come) |
| `data/` | Files installed with Origami (D-Bus activation) |
| `docs/` | [The plan](plan.md) and [the D-Bus API](dbus.md) |

The app, the bar and Spotlight never talk to the compositor themselves. They
go through `origamid serve` on D-Bus (`io.github.shaddickdev.Origami`):
`Compositor1` (monitors, workspaces, frames), `Desktop1` (uptime, themes) and
`Modules1` (add, remove, sync).

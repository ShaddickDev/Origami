# Origami

Fold your desktop into shape. Origami is a modular desktop app and shell for
Linux. It is Omarchy first, where it will ship as the **Omagami** plugin, and
it is built to run standalone on Hyprland, niri and Mango.

![Origami's Home page: uptime, the theme being worn, the theme shelf and a live map of the desktop](docs/images/home.png)

> **Early days.** Five waves and Spotlight of [the plan](docs/plan.md) are in. Origami runs
> on Hyprland today; niri and Mango come later. Nothing is packaged yet, so
> build it from source (below).

## What it does

- **Every feature is a module.** You can turn a module on, turn it off or remove
  it. Each one records every change it makes, and removing it puts back exactly
  what was there before: files, JSON settings, even their formatting.
  `origamid uninstall` leaves no trace of Origami, and CI checks that on every
  push.
- **Home, a quick landing page:**
  - how long the machine has been up, as flip tiles;
  - the theme you're wearing, with *Surprise me*;
  - a tile for each part of Origami (the bar, Spotlight, frames, glass and
    themes) showing how it's set; click one to go there;
  - a live map of your monitors, workspaces and frames. Click to focus,
    and drag a frame onto a workspace to move it.
- **Themes:** every Omarchy theme, put on with a click. Undo, or Ctrl+Z,
  puts the last one back.
- **The Prism:** Origami's iridescent mark turns in the corner. It flaps
  when you point at it, click it or turn the page.
- **Settings you handle, not toggles:** fold switches you peel or flick, dials
  with momentum, picture cards that tilt, a bar you drag to any edge, and gaps
  and corners dragged right on the frames themselves. Previews show just the
  thing you're shaping, never a pretend desktop. Every change offers an undo,
  and motion can be Full, Reduced or Off.
- **Origami's own bar:** the Prism, this screen's workspaces, the focused frame
  and the clock. It can be a strip, an island or a floating bar, on any edge,
  and can hide itself until you reach for it. It follows the app live. On
  Omarchy, Omarchy's bar steps aside while it's on and comes back when it's
  off.
- **Spotlight:** one search for the whole desktop, on Super + Period, or
  Ctrl + K inside the app. Type to find apps, open frames, themes and
  Origami's pages, and a sum is answered as you type it. Start with a prefix
  to search just one kind: `>` Omarchy's commands, `@` files, `=` sums, `#`
  themes, `!` frames. You choose the prefixes on the Spotlight page. What
  you pick often rises to the top. On an island bar Spotlight drops out of
  the island. Its key is added to Hyprland only while it runs, and never
  takes one Omarchy uses.
- **Follows Omarchy:** the theme, the language (right-to-left included) and
  the frame rounding, all live.

![Origami's bar as an island](docs/images/bar-island.png)

![Spotlight: apps, Origami's pages, themes and frames in one list](docs/images/spotlight.png)

![The Frames page: gaps and corners dragged on the frames, and dials](docs/images/frames.png)

Coming in later waves are glass and real liquid glass, wallpapers (Wallhaven
by default), more theme sources, a shell manager for custom shells, a frame
organiser, lock screen and login themes, and the Omagami plugin. See
[docs/plan.md](docs/plan.md).

## How it fits together

| Path | What |
|---|---|
| `app/` | `origami`, the app. C++ only: Qt Widgets, every control drawn by hand, no QML |
| `shell/` | `origami-bar`, Origami's own bar (C++, layer-shell, one per screen), and `origami-spotlight`, the search on Super + Period |
| `crates/origamid/` | `origamid`, the service (Rust). It talks to the compositor, keeps the change log and runs the modules |
| `modules/` | The modules Origami ships, and how a module is written ([modules/README.md](modules/README.md)) |
| `plugin/omagami/` | The Omagami plugin for Omarchy (to come) |
| `data/` | Files installed with Origami (D-Bus activation) |
| `docs/` | [The plan](docs/plan.md) and [the D-Bus API](docs/dbus.md) |

The app and the bar never talk to the compositor themselves. They go through
`origamid serve` on D-Bus (`io.github.shaddickdev.Origami`), which offers:

- `Compositor1`: monitors, workspaces and frames, plus focus and move;
- `Desktop1`: uptime and Omarchy's themes;
- `Modules1`: add, remove and sync modules.

## Building

It needs Qt 6 (base, SVG), layer-shell-qt, CMake and Rust. On Omarchy:

```sh
omarchy-pkg-add base-devel cmake rust qt6-base qt6-svg layer-shell-qt
```

```sh
cargo build                 # origamid
bin/build                   # the app and the bar, into build/
bin/test                    # the app's and the bar's tests, offscreen
cargo test                  # origamid's tests, including the no-trace test
```

## Trying it

```sh
./target/debug/origamid serve &          # the service
./build/app/origami                      # the app (it offers to start origamid)
ORIGAMI_DEMO=1 ./build/app/origami       # a made-up desktop instead of yours
./build/shell/origami-bar --preview      # the bar on its own, to try: 1 2 3 shape, arrows edge, A tuck away, G glass
./build/shell/origami-spotlight --preview  # Spotlight on its own, to try
```

The bar is the `origami.bar` module. Turn on **Origami's bar** at the top of
the app's Bar page, or:

```sh
./target/debug/origamid module add origami.bar      # on, and Omarchy's bar steps aside
./target/debug/origamid module remove origami.bar   # off, and everything it changed is back
./target/debug/origamid uninstall --dry-run         # what removing Origami would undo
```

Spotlight is the `origami.spotlight` module, turned on at the top of the
Spotlight page or with `origamid module add origami.spotlight`.

Until Origami is installed, the bar and Spotlight start when their modules
are turned on, but not at login.

Settings live in `~/.config/origami/settings.json`, and Origami's own state in
`~/.local/state/origami` and `~/.local/share/origami`. `origamid uninstall`
removes all of it.

### Keys

| Key | Does |
|---|---|
| `1`–`9`, `0` | Go to a page |
| `Ctrl+PgUp` / `Ctrl+PgDn` | Previous or next page |
| `Tab`, arrows, `Space` | Move between, turn, pick and fold controls |
| `Ctrl+Z` / `Ctrl+Shift+Z` | Undo, redo |
| `Ctrl+K` or `/` | Spotlight |
| `?` | Every shortcut |
| `Q` | Quit |

In Spotlight: type to search, `Up`/`Down` to pick, `Enter` to run,
`Ctrl+1`–`9` to run that row, `Tab` to step through the prefixes, and `Esc` to
clear and then close.

### `origamid`

```sh
origamid --detect                      # the compositor and whether this is Omarchy
origamid compositor state | watch      # the desktop as JSON, or its changes
origamid desktop uptime | themes       # uptime, Omarchy's themes
origamid module available | list       # shipped modules, installed modules
origamid module add <id> | remove <id> [--dry-run]
origamid module sync                   # follow changed settings
origamid log                           # every recorded change and how it will be undone
origamid uninstall [--dry-run]         # remove Origami and everything it changed
```

## Licence

GPL-3.0-or-later. See [LICENSE](LICENSE). Copyright (C) 2026 ShaddickDev.

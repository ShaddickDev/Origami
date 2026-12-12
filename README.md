# Origami

Fold your desktop into shape. A modular desktop app and shell for Linux:
Omarchy first (as the **Omagami** plugin), and standalone on Hyprland, niri
and Mango.

> [!NOTE]
> **Not released yet.** Origami runs on Hyprland today, from source. The
> install below is how it will work at the first release.

**[Install](#install) · [Keys](#keys) · [What it does](#what-it-does) · [From source](#from-source)**

<details>
<summary>📸 Screenshot: Home</summary>

![Origami's Home page: a greeting by name, uptime as flip tiles, the theme being worn, and a tile for each part of Origami](docs/images/home.png)

</details>

## Install

**On Omarchy:** one command, then open Origami from the app launcher
(Super + Space). It installs as the **omagami** plugin.

```sh
omarchy plugin add https://github.com/ShaddickDev/Origami --enable
```

**On Arch without Omarchy:** build the package in `packaging/arch`
(`makepkg -si` there). Other distros: build from source, below.

**Remove it**, along with everything it ever changed:

```sh
origamid uninstall
omarchy plugin remove omagami    # on Omarchy, then the plugin itself
```

No setup is needed after installing: turn things on from inside the app.

## Keys

### Anywhere on your desktop

| Key | Does |
|---|---|
| `Super` + `.` | Spotlight (once it's on, on the Spotlight page) |
| `Super` + `Alt` + `.` | Flyout picker for themes and wallpapers (once it's on, on the Themes page) |
| `Super` + `Ctrl` + `Alt` + arrows | Snap the focused frame to halves, quarters or the whole display (frame organiser) |
| `Super` + `Ctrl` + `Alt` + `S` | Snap layouts, then fill the rest with your other frames (frame organiser) |
| `Super` + `Ctrl` + `Alt` + `G` | Put the last snap group back together (frame organiser) |

### In the app

| Key | Does |
|---|---|
| `Ctrl` + `K` or `/` | Spotlight |
| `1` … `9`, `0` | Go to a page |
| `Ctrl` + `PgUp` / `PgDn` | Previous or next page |
| `Tab`, arrows, `Space` | Move between controls, turn, pick and fold them |
| `Ctrl` + `Z` | Undo (a setting, or the last theme put on) |
| `Ctrl` + `Shift` + `Z` | Redo |
| `?` | Show every shortcut |
| `Q` | Quit |

### In the flyout picker

| Key | Does |
|---|---|
| `←` `→`, `Home`, `End` | Look along the strip |
| `Enter` or `Space` | Put it on |
| `Tab` | Themes or wallpapers |
| `Esc` | Close |

### In Spotlight

| Key | Does |
|---|---|
| type | Search apps, frames, themes and Origami's pages; sums are answered |
| `Up` / `Down` | Pick a result |
| `Enter` | Run it |
| `Ctrl` + `K` | The selected result's actions (type to narrow them) |
| `Ctrl` + `Enter` | Its second action, such as copying it |
| `Ctrl` + `1` … `9` | Run that row |
| `Tab` / `Shift` + `Tab` | Step through the kinds |
| `Esc` | Close the actions, clear, then close |

**Spotlight prefixes** (change them on the Spotlight page):

| Type first | To search |
|---|---|
| `>` | Omarchy's commands |
| `@` | Files |
| `=` | Sums |
| `#` | Themes |
| `!` | Frames |

## What it does

- **Modules:** every feature turns on, off or away, and removing one puts
  back exactly what was there.
- **Home:** a quick landing page. It greets you by name for the time of day
  ("Up late, Sam?", "Good morning, Sam!") and shows how long your machine has been awake,
  the theme you're wearing (*Every theme*, *Surprise me*), and a tile for
  each part of Origami saying how it's set, one click away.
- **Themes:** every Omarchy theme, one click to put on, plus the community
  catalog from omarchytheme.com (and, under Advanced, base16 and Noctalia
  palettes). Day and night themes, Omarchy's font and icons, and profiles
  that save a whole setup.
- **Origami's bar:** strip, island or floating, on any edge.
- **Spotlight:** one search for the whole desktop.
- **Frames:** gaps, corners and borders, dragged by hand and put on your
  desktop with one switch, with a drop-down
  display manager: arrange monitors, and set resolution, refresh, scale and
  rotation, each kept only if you say so.
- **Glass:** frosted, clear, or real liquid glass from Origami Liquid, its
  own Hyprland plugin: what's behind bends at the edges, splits into colour
  and catches the light, on frames, the bar and Spotlight.
- **Wallpapers:** Wallhaven's safe-for-work pictures, searched and set in one
  click, your own collections with a key, and a slideshow. Under Advanced:
  Openverse and Pexels Photos, and moving wallpapers that rest when covered
  or on battery.
- **Flyout picker:** themes and wallpapers from Super + Alt + Period, without
  opening the app.
- **Frame organiser:** snap a frame to halves, quarters or the whole display,
  or pick a layout (built in or your own) and fill it; snap groups come back
  together on one key, and on niri the keys set column widths.
- **Lock screen styles** for Omarchy's own lock screen, and a login theme
  where there's a separate login screen.
- **Colours from the wallpaper:** Matugen palettes for Origami alone or the
  whole desktop, following the wallpaper.
- **Shells:** install custom shells from GitHub (Tide Island first), pinned
  to a commit, and remove them without a trace.
- **Follows Omarchy:** theme, language and rounding, live.

More about each in [docs/features.md](docs/features.md); what's new in
[CHANGELOG.md](CHANGELOG.md).

<details>
<summary>📸 Screenshots: the bar, Spotlight and Frames</summary>

![Origami's bar as an island](docs/images/bar-island.png)

![Spotlight: apps, Origami's pages, themes and frames in one list](docs/images/spotlight.png)

![The Frames page: the displays dropped down, then gaps and corners dragged on the frames](docs/images/frames.png)

</details>

## From source

Building, trying it and how it fits together:
[docs/development.md](docs/development.md).

## Licence

GPL-3.0-or-later. See [LICENSE](LICENSE). Copyright (C) 2026 ShaddickDev.

Origami Liquid (`liquid/`) is based on [HyprGlass](https://github.com/hyprnux/hyprglass)
by Jeremy Trufier and its contributors, under the BSD 3-Clause License in
[liquid/LICENSE](liquid/LICENSE).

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

![Origami's Home page: uptime, the theme being worn and quick tiles](docs/images/home.png)

</details>

## Install

**On Omarchy:** one command, then open Origami from the app launcher
(Super + Space).

```sh
omarchy plugin add https://github.com/ShaddickDev/Origami --enable
```

**Anywhere else:** a package for your distro, coming with the first release.

**Remove it**, along with everything it ever changed:

```sh
origamid uninstall
```

No setup is needed after installing: turn things on from inside the app.

## Keys

### Anywhere on your desktop

| Key | Does |
|---|---|
| `Super` + `.` | Spotlight (once it's on, on the Spotlight page) |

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

### In Spotlight

| Key | Does |
|---|---|
| type | Search apps, frames, themes and Origami's pages; sums are answered |
| `Up` / `Down` | Pick a result |
| `Enter` | Run it |
| `Ctrl` + `1` … `9` | Run that row |
| `Tab` / `Shift` + `Tab` | Step through the prefixes |
| `Esc` | Clear, then close |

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
- **Home:** uptime, the theme you're wearing, and a tile for each part of
  Origami.
- **Themes:** every Omarchy theme, one click to put on.
- **Origami's bar:** strip, island or floating, on any edge.
- **Spotlight:** one search for the whole desktop.
- **Frames:** gaps, corners and borders, dragged by hand, with a drop-down
  display manager: arrange monitors, and set resolution, refresh, scale and
  rotation, each kept only if you say so.
- **Follows Omarchy:** theme, language and rounding, live.

More about each in [docs/features.md](docs/features.md).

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

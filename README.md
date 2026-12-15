# Origami

Fold your desktop into shape. A modular desktop app and shell for Linux:
Omarchy first (as the **Omagami** plugin), and standalone on Hyprland, niri
and Mango.

**[Install](#install) · [Keys](#keys) · [What it does](#what-it-does) · [From source](#from-source)**

![Origami's Home page: a greeting by name, uptime as flip tiles, the theme being worn, and a tile for each part of Origami](docs/images/home.png)

## Install

**Any supported distro** (detects Omarchy, Arch, Fedora, Debian/Ubuntu,
openSUSE or NixOS and only installs what that distro is missing):

```sh
curl -fsSL https://raw.githubusercontent.com/ShaddickDev/Origami/main/install.sh | bash
```

Pass `--dry-run` (from a checkout: `./install.sh --dry-run`) to preview the
detected distro, missing packages and install method without changing anything,
`--package` to build a native Arch/Fedora package, or `--from-source` to force
a source build.

**On Omarchy** directly:

```sh
omarchy plugin add https://github.com/ShaddickDev/Origami --enable
```

**On Arch without Omarchy:** build the package in `packaging/arch`
(`makepkg -si` there), or run `./install.sh`. Other distros: run `./install.sh`
or build from source, below.

**Updates:** while `origamid` runs, it checks GitHub `main` periodically (using
ETag caching) and posts a desktop notification with an **Update now** button
when a new commit is pushed. You can also check or update from a terminal:

```sh
origamid update check --notify
origamid update apply
```

**Remove it**, along with everything it ever changed:

```sh
origamid uninstall
omarchy plugin remove omagami    # on Omarchy, then the plugin itself
```

No setup is needed after installing: turn things on from inside the app.

## Finding settings

On Home, select the background, bar or either window to customise it.
Press **Ctrl + F** to search settings or **Ctrl + K** for Spotlight.
Use **Alt + Left** and **Alt + Right** to retrace your steps.

| Section | Pages |
|---|---|
| Appearance | Themes, Wallpapers, Glass, Colours & Fonts, Lock & Login |
| Desktop | Bar & Island, Windows, Displays, Spotlight, Shortcuts |
| System | Apps, Profiles, Shells, Preferences |

Open **Themes → Installed** to search and apply themes. Use **…** on a card
to edit or duplicate it in **Create**. Hiding a built-in theme only changes
this gallery. Deleting a personal theme moves its folder out of Omarchy’s
theme list. Use **Restore** to bring either kind back. Switch away from the
active theme before deleting it.

**Discover** installs community themes from the catalog or a GitHub URL.
Only install themes from sources you trust because they can run scripts.
**Schedule** controls day and night themes and the flyout, **Colours & fonts**
adjusts app colours, icons and fonts, and **Glass** controls transparency.
Wallpapers, Windows, Bar and Spotlight each have a sidebar entry.

Drag a dial up or right to increase its value, or down or left to decrease it.
Hold Shift for fine adjustments. Release to stop, or use the arrow keys.

## Managing wallpapers

**Library** opens without an online search. Drop JPEG, PNG or WebP pictures
onto it or use **Import pictures**. Each file can be up to 64 MB. Imports
are copies and identical files share a copy. Select a tile to preview it,
rename it, mark it as a favourite, apply it or remove it. The current
background is protected until you select another one.

In **Discover**, choose a Wallhaven picture and select **Save to library**
to keep it without changing the desktop, or **Apply** to use it immediately.
**Motion** rotates still pictures from the current theme, library
or favourites. **Palette** controls the palette generated from the wallpaper.

## Turning Origami off

Choose **Preferences → Advanced → Kill Origami** and confirm. Origami saves which modules were
enabled, restores the previous desktop settings managed by those modules,
stops its helpers and background service, and stays off across logins.
Launch Origami and choose **Enable Origami** to restore that selection.
Cancelling leaves it disabled.

### Removing a per-user Omarchy installation

With Origami disabled, reopen it and select **Advanced → Remove Origami**.
Review the confirmation and choose whether to keep created themes and downloaded
wallpapers. By default, themes stay in place and saved pictures move to
`~/Pictures/Wallpapers`. Removal restores changes recorded by Origami, deletes
app settings and profiles, removes the recorded installation files and sends
the plugin checkout to Trash. You can preview the plan without making changes
by running `python3 -I plugin/omagami/remove.py --dry-run` from the checkout.

## Keys

### Anywhere on your desktop

| Key | Does |
|---|---|
| `Super` (tap it on its own) or `Super` + `.` | Spotlight (once it's on, on the Spotlight page) |
| `Super` + `P` | Flyout picker for themes and wallpapers (once it's on, under Themes → Switching) |
| `Super` + `Ctrl` + `Alt` + arrows | Snap the focused frame to halves, quarters or the whole display (frame organiser) |
| `Super` + `Z` | Snap layouts, then fill the rest with your other frames; `G` there puts the last snap group back together (frame organiser) |

### In the app

| Key | Does |
|---|---|
| `Ctrl` + `K` or `/` | Spotlight |
| `1` … `9` | Go to a category |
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

**Local chat** works in Omagami desktop search and inside Origami. Type
`ai ` followed by a question and press Enter. Esc returns to search.
Use **New chat** to clear the conversation. Spotlight remembers the model
you select and keeps the conversation in memory, sending up to ten previous
exchanges to Ollama on `127.0.0.1:11434`.

On first use, Spotlight checks for local models. On Omarchy it can install
Ollama through pacman with administrator approval. Reopen chat after
authorising the install. Choosing **Start Ollama** also starts it on future
visits if needed. If no local model is available, **Download model** fetches
`qwen2.5:1.5b` (about 1 GB). Chat replies are displayed as text and cannot
run desktop commands.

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
- **Wallpapers:** A searchable local library, favourites, Wallhaven previews,
  personal collections and slideshows. Additional sources include
  Openverse and Pexels Photos, and moving wallpapers that rest when covered
  or on battery.
- **Flyout picker:** themes and wallpapers from Super + P, without
  opening the app.
- **Frame organiser:** snap a frame to halves, quarters or the whole display,
  or pick a layout (built in or your own) and fill it; snap groups come back
  together on one key, and on niri the keys set column widths.
- **Lock screen styles** for Omarchy's own lock screen, and a login theme
  where there's a separate login screen.
- **Shortcuts (keybind picker):** browse and remap Origami's and your
  desktop's shortcuts by pressing the new keys, with conflict detection
  (Swap / Replace), unbinding, and one-click reset.
- **Colours from the wallpaper:** Matugen palettes for Origami alone or the
  whole desktop, following the wallpaper.
- **Shells:** paste GitHub commands, review the commit and install a shell.
  Remove its managed files and login entry together.
- **Follows Omarchy:** theme, language and rounding, live.

More about each in [docs/features.md](docs/features.md); what's new in
[CHANGELOG.md](CHANGELOG.md).

## Screenshots

**Spotlight**: tap Super, then type. Apps, frames, themes and Origami's
pages in one list, with each result's actions on Ctrl + K.

![Spotlight: Origami's pages in one list, with Open in Origami and Actions along the bottom](docs/images/spotlight.png)

**Snap layouts** on Super + Z: arrows and Enter, then your other frames fill
the rest; G puts your last snap group back together.

![The snap layouts: halves, thirds, a wide left, a wide middle, quarters and one side stacked](docs/images/snap.png)

**The flyout picker** on Super + P: themes and wallpapers without opening
the app.

![The flyout picker: a strip of themes, the one in use outlined](docs/images/flyout.png)

**Origami's bar** uses the installed Omarchy bar and your existing widget layout
on Omarchy. Island shows a compact clock, widens for track and volume changes,
and opens a compact switcher on hover. The prism opens Home. The three
buttons show workspaces, clock and status, or system controls. Each uses
the corresponding group of native widgets. With auto-hide on, move to the
centre of the chosen edge to reveal it. Turning the module off restores the
previous bar. After a major
Omarchy shell update, turn the module off and back on to refresh the local copy.
Older shells without the bar plugin files keep their existing bar.

On standalone desktops the bar shows the Prism, workspaces, focused frame and clock.

![Origami's bar as a strip along the top](docs/images/bar.png)

<table>
<tr>
<td width="50%"><a href="docs/images/themes.png"><img src="docs/images/themes.png" alt="Themes: Omarchy's themes as cards, then the community catalog searched by words and colour"></a><br><b>Themes</b>: Omarchy's own and the community's.</td>
<td width="50%"><a href="docs/images/wallpapers.png"><img src="docs/images/wallpapers.png" alt="Wallpapers: Wallhaven's pictures in a grid, with colours from the wallpaper above"></a><br><b>Wallpapers</b>: Wallhaven, your collections, and colours from the picture.</td>
</tr>
<tr>
<td><a href="docs/images/frames.png"><img src="docs/images/frames.png" alt="Frames: the organiser, the displays, and gaps and corners dragged on a picture of the frames or turned on dials"></a><br><b>Frames</b>: gaps, corners and borders by hand, the organiser, and your displays.</td>
<td><a href="docs/images/glass.png"><img src="docs/images/glass.png" alt="Glass: Frosted, Liquid or Clear, each shown as a prism, then frost and clarity"></a><br><b>Glass</b>: frosted, clear, or real liquid glass.</td>
</tr>
<tr>
<td><a href="docs/images/bar-page.png"><img src="docs/images/bar-page.png" alt="Bar: Strip, Island or Floating, and the bar dragged to any edge"></a><br><b>Bar</b>: strip, island or floating, on any edge.</td>
<td><a href="docs/images/shortcuts.png"><img src="docs/images/shortcuts.png" alt="Shortcuts: Origami's and your desktop's shortcuts in groups, remapped by pressing the new keys"></a><br><b>Shortcuts</b>: browse and remap Origami's and desktop shortcuts.</td>
</tr>
</table>

## From source

Building, trying it and how it fits together:
[docs/development.md](docs/development.md).

## Licence

GPL-3.0-or-later. See [LICENSE](LICENSE). Copyright (C) 2026 ShaddickDev.

Origami Liquid (`liquid/`) is based on [HyprGlass](https://github.com/hyprnux/hyprglass)
by Jeremy Trufier and its contributors, under the BSD 3-Clause License in
[liquid/LICENSE](liquid/LICENSE).

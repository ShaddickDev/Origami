# origamid on D-Bus

`origamid serve` runs Origami's service on the session bus. The app, the
native bar and the Omagami plugin all go through it; none of them talk to a
compositor directly, so they work the same on Hyprland, niri and Mango.

- Bus name: `io.github.shaddickdev.Origami` (only one origamid runs per
  session; a second one exits with "another origamid is already running")
- Object: `/io/github/shaddickdev/Origami`
- Started on demand by D-Bus through `data/dbus-1/services/`, once packaged.

## io.github.shaddickdev.Origami.Compositor1

| Member | Kind | What |
|---|---|---|
| `Name` | property `s` | `hyprland`, `niri` or `mango` |
| `Version` | property `s` | origamid's version |
| `State()` → `s` | method | Monitors, workspaces and windows as JSON (below) |
| `FocusWindow(s id)` | method | Focus a window |
| `FocusWorkspace(s id)` | method | Show a workspace |
| `MoveWindowToWorkspace(s window, s workspace)` | method | Move a window without following it |
| `Changed(as topics)` | signal | Which of `monitors`, `workspaces`, `windows`, `focus` changed. Bursts of events (a window opening also retitles and takes focus) arrive as one signal. Clients call `State()` again. |

Ids are strings: Hyprland window addresses (`0x5616cc31b980`) and workspace
numbers (`3`, special workspaces are negative). Anything else is refused
before it reaches the compositor.

## io.github.shaddickdev.Origami.Desktop1

| Member | Kind | What |
|---|---|---|
| `Uptime()` → `t` | method | Seconds since the machine started |
| `Themes()` → `s` | method | Omarchy's themes as JSON (below) |
| `SetTheme(s id)` | method | Put a theme on through `omarchy theme set`. Returns at once; only a theme `Themes()` lists is accepted |
| `ThemeApplied(s id, b ok, s error)` | signal | How `SetTheme` went, a few seconds later |
| `Displays()` → `s` | method | The displays as JSON, as `omarchy monitor state` lists them (name, make, model, focused, width, height, refreshRate, scale, x, y, transform, availableModes) |
| `SetDisplay(s name, s what, s value)` | method | Changes a display's `mode` (`2560x1440@143.99`), `scale` or `rotation` (0, 90, 180, 270) through `omarchy hyprland monitor`, which applies it and saves it for that monitor. Only a listed display and one of its own modes is accepted. Returns at once |
| `ArrangeDisplays(s layout)` | method | Places displays: `"DP-1=0x0 HDMI-A-1=2560x180"`, in layout pixels |
| `DisplaysApplied(b ok, s error)` | signal | How `SetDisplay` or `ArrangeDisplays` went |

```json
{
  "omarchy": true,
  "current": "tokyo-night",
  "themes": [
    { "id": "tokyo-night", "name": "Tokyo Night", "current": true, "light": false, "user": false,
      "colors": { "accent": "#7aa2f7", "background": "#1a1b26", "foreground": "#a9b1d6" },
      "preview": "/usr/share/omarchy/themes/tokyo-night/preview.png" }
  ]
}
```

`omarchy` is false (and `themes` empty) when there is no Omarchy. Themes come
in the order `omarchy theme list` gives, without one made for other hardware.

## io.github.shaddickdev.Origami.Modules1

| Member | Kind | What |
|---|---|---|
| `List()` → `s` | method | Modules Origami ships and has installed, as JSON: `id`, `name`, `description`, `version`, `advanced`, `fits` (runs here), `installed`, `enabled` |
| `Add(s id)` → `as` | method | Install a shipped module and turn it on; lines say what changed |
| `Remove(s id)` → `as` | method | Remove a module and undo everything it changed |
| `Sync()` → `as` | method | Follow changed settings (the app calls it after saving) |
| `ModulesChanged()` | signal | After any of those changed something |

## io.github.shaddickdev.Origami.Wallpapers1

Network calls return a token at once; `Done` carries the answer.

| Member | Kind | What |
|---|---|---|
| `Search(s query, s sort, u page, s seed)` → `u` | method | Wallhaven's SFW pictures; `sort` is top, latest, random, views or favourites. Done's JSON: `page`, `last_page`, `total`, `seed`, `wallpapers` (`id`, `page`, `width`, `height`, `colors`, `size`, `thumb`, `saved`) |
| `Collections()` → `u`, `Collection(t id, u page)` → `u` | method | The user's collections, and one of them (needs the account) |
| `Set(s id)` → `u` | method | Download it (once) and make it the background |
| `UseSaved(s file)` → `u` | method | Make a downloaded one the background |
| `MakeTheme(s source, b put_on)` → `u` | method | Fold `collection:<id>:<name>` or `downloaded` into an Omarchy theme; Done's JSON is its id |
| `ThemeCatalog(s query, s hue, u page, b refresh)` → `u` | method | A page of omarchytheme.com's catalog; Done's JSON is the page |
| `InstallTheme(s slug, b accepted)` → `u` | method | Install with Omarchy (which puts it on); one with warnings needs `accepted` |
| `RemoveTheme(s slug)` → `u` | method | Remove a theme Origami installed from the catalog |
| `ConvertBase16(s file)` → `s` | method | A base16 scheme into an Omarchy theme; returns its id |
| `MadeThemes()` → `s` | method | The themes Origami made: `id`, `before` |
| `Saved()` → `s` | method | Downloaded pictures: `id`, `file`, `page`, `current` |
| `Forget(s id)` | method | Delete a downloaded one (not the background in use) |
| `Account()` → `s` | method | `username`, and `key` true when one is kept (never the key) |
| `SetAccount(s username, s key)` | method | Keep both; both empty forgets them |
| `Done(u token, b ok, s error, s json)` | signal | A token's answer |

## io.github.shaddickdev.Origami.Colors1

| Member | Kind | What |
|---|---|---|
| `Status()` → `s` | method | `mode` (off, origami, everything), `matugen` (installed), `source` (the picture), `palette` (Omarchy keys) |
| `SetMode(s mode, as got)` | method | Turn it off or on; `got` names packages just installed for it. Returns at once |
| `Leftovers()` → `as` | method | Matugen, when Origami installed it, it's off and nothing needs it |
| `ColorsChanged(b ok, s error)` | signal | A mode change finished, or the palette followed a new wallpaper |

## io.github.shaddickdev.Origami.Liquid1

| Member | Kind | What |
|---|---|---|
| `Status()` → `s` | method | `state` (ready, missing, stale, restart, unknown), `plugin`, `built_for`, `running`, `installed`, `can_rebuild`, `missing`, `rebuilding` |
| `Rebuild()` | method | Build Liquid for the installed Hyprland in the background, then write glass again with it. Returns at once |
| `LiquidChanged(b ok, s error)` | signal | A rebuild finished (also the one origamid starts by itself after a Hyprland update) |

## io.github.shaddickdev.Origami.Shells1

| Member | Kind | What |
|---|---|---|
| `List()` → `s` | method | Shells Origami offers, as JSON: `id`, `name`, `description`, `repo`, `commit`, `licence`, `needs`, `missing` (packages not installed), `fits`, `installed`, `update`, `running`, `at_login` |
| `Install(s id, as got)` | method | Fetch the pinned commit and build it; `got` are packages just installed for it. Returns at once |
| `Start(s id)`, `Stop(s id)` | method | Run it as `origami-shell-<id>`, or stop it |
| `SetAtLogin(s id, b on)` | method | Start it when you log in, or not |
| `Remove(s id)` | method | Stop it and take away everything it left |
| `Leftovers(s id)` → `as` | method | Packages installed for it that nothing else needs |
| `ShellChanged(s id, b ok, s error, as report)` | signal | One of those finished |

## io.github.shaddickdev.Origami.Updates1

| Member | Kind | What |
|---|---|---|
| `Status()` → `s` | method | Cached GitHub update state as JSON (`installed_commit`, `latest_commit`, `latest_subject`, `available`, `busy`, `notified`, `repo`, `branch`) |
| `Check(b notify)` → `s` | method | Poll GitHub (using ETag caching) and optionally post an interactive desktop notification with an **Update now** action |
| `Apply()` → `s` | method | Launch the detached updater (`setsid`) to pull, rebuild, install, and restart `origamid` |
| `UpdatesChanged(s status_json)` | signal | Emitted after an update check finishes |

## Origami's bar

While it runs, `origami-bar` owns `io.github.shaddickdev.Origami.Bar` with
`/io/github/shaddickdev/Origami/Bar`, interface
`io.github.shaddickdev.Origami.Bar1`: `Quit()`. A second bar exits at once.

## Spotlight

While it runs, `origami-spotlight` owns `io.github.shaddickdev.Origami.Spotlight`
with `/io/github/shaddickdev/Origami/Spotlight`, interface
`io.github.shaddickdev.Origami.Spotlight1`:

| Member | Kind | |
|---|---|---|
| `Toggle()` | method | Opens Spotlight, or closes it (what a tap of Super and Super + Period call) |
| `Show(s query)` | method | Opens it with `query` typed |
| `Hide()` | method | Closes it |
| `KeyStatus() → s` | method | `bound`, `taken:<what has it>`, `none` (no Hyprland), or empty while it's still looking |
| `Quit()` | method | Takes its key out of Hyprland and quits |

Starting a second copy opens the first.

## The app

While it runs, `origami` owns `io.github.shaddickdev.Origami.App` with
`/io/github/shaddickdev/Origami/App`, interface
`io.github.shaddickdev.Origami.App1`: `ShowPage(s id)` turns to a page
(`home`, `bar`, `spotlight`…) and brings the window forward. `origami --page
<id>` does the same, starting the app if it isn't running.

## State

```json
{
  "compositor": "hyprland",
  "monitors": [
    { "name": "DP-1", "description": "…", "x": 0, "y": 0, "width": 2560, "height": 1440,
      "scale": 1.5, "focused": true, "workspace": "2" }
  ],
  "workspaces": [
    { "id": "2", "name": "2", "monitor": "DP-1", "windows": 2,
      "active": true, "focused": true, "special": false }
  ],
  "windows": [
    { "id": "0xaa01", "title": "Notes", "app_id": "editor", "workspace": "2", "monitor": "DP-1",
      "x": 10, "y": 20, "width": 1200, "height": 800,
      "floating": false, "fullscreen": false, "focused": true, "pid": 101 }
  ]
}
```

Monitor sizes are logical pixels (after scaling and rotation). `active` means
the workspace is shown on its monitor; `focused` means it is shown on the
focused monitor. Numbered workspaces come in order, then special ones.

## Trying it

```sh
origamid compositor state          # the same JSON, without D-Bus
origamid compositor watch          # print changes as they happen
origamid desktop themes            # Desktop1's Themes(), without D-Bus
origamid serve &
busctl --user call io.github.shaddickdev.Origami /io/github/shaddickdev/Origami \
  io.github.shaddickdev.Origami.Compositor1 State
```

## Hyprland notes

Hyprland 0.55+ uses a Lua config, where `dispatch X` runs `hl.dispatch(X)`.
origamid sends the Lua form (`hl.dsp.focus({ window = "address:0x…" })`) and
falls back to the classic dispatchers on older versions.

### Saving a wallpaper without applying it

The Wallpapers1 method `Save(s id) → u` accepts a Wallhaven ID and returns a request token. The existing `Done` signal reports the saved path or error. Use `Saved` to refresh the library.

# Origami plan

Origami is a standalone, fully modular desktop app and shell. It is Omarchy
first: on Omarchy it ships as **Omagami**, a plugin on the Omarchy plugin site.
It also runs on any distro, on Hyprland, niri and Mango. It replaces the old
Omagami app.

## Principles

- **Omarchy first, never Omarchy only.** On Omarchy it fits in natively. Anywhere
  else it stands on its own.
- **Everything is a module.** Any feature can be turned off or removed
  completely. Every module records what it changes, and removing it puts all of
  it back.
- **No trace.** Removing Origami restores Omarchy's original state, browser
  theming included. See below.
- **Safe defaults, opt-in extras.** Third-party sources stay off until you
  enable them under Advanced settings.
- **Never take an Omarchy key.** Default shortcuts are checked against Omarchy's
  bindings on install and after every Omarchy update. On a clash Origami steps
  aside and suggests a free key.
- **Quickshell is not a dependency.** It arrives only with a custom shell you
  install that needs it, and leaves with it.
- **The diamond Prism stays** as the icon. Everything else is redesigned.
- **Seamless with other Omarchy plugins.** See below.

## Removal leaves no trace

Removing Origami (or Omagami, or the app alone) puts Omarchy back exactly as it
was before Origami arrived, with nothing left behind:

- **Everything it touches is restored:** Omarchy's `shell.json` (every key it
  added is removed, every value it changed goes back), Hyprland config and
  bindings, hooks, the dock, the bar, plugins it enabled or disabled, browser
  theming (Chrome/Chromium policies and preferences, Firefox), Spotify/Spicetify,
  GTK/Qt and terminal theming, lock screen and login themes, Plymouth, cursors,
  icons and fonts, and packages it installed (only when nothing else needs them).
- **Everything it added is deleted:** its app, service, plugins, Hyprland
  plugin, desktop entries, icons, themes and wallpapers it installed, caches,
  state, logs and its own backups, once they have been restored from.
- **How:** every change goes through `origamid`'s change log (see
  `modules/README.md`). The first copy of every file Origami touches is kept
  until removal and never overwritten. The uninstaller replays the log
  backwards, then removes the log itself. It is the same code path whether you
  remove one module or everything.
- **Your own things are your choice:** themes you created and wallpapers you
  downloaded are listed at removal with a "keep" option. By default, nothing is
  kept.
- **Proof:** an automated test installs Origami on a fresh Omarchy setup, uses
  every module, removes it, and compares the system file by file with the
  snapshot taken before install. Any difference fails the build. Removal also
  prints a short report of what it restored and deleted.

## Working with other Omarchy plugins

On Omarchy, Origami is a good citizen of the plugin ecosystem:

- **The bar is an Omarchy bar.** On Omarchy, the Origami bar is drawn by the
  Omagami plugin as an Omarchy `bar` plugin. Every bar-widget plugin
  (VPN, Superwhisper, agents, the tray and so on) can be placed on it, and their
  panels, menus and IPC work exactly as on Omarchy's bar. The C++ layer-shell bar
  is for systems without Omarchy, and it shares the same design.
- **Same contract as everyone else.** Omagami uses only the public plugin API and
  `manifest.json` schema, and it passes `omarchy plugin validate`. It never
  patches another plugin's files.
- **No forced takeovers.** Where Omagami brings its own copy of a built-in (menu,
  notifications, OSD, dock, image picker), it is offered, not forced. If you
  already run another copy of that built-in (your own or another plugin's),
  Omagami leaves it on and stays off. Only one copy per built-in is ever
  enabled.
- **Themes and glass reach every plugin** through Omarchy's theme tokens and
  shell settings, not by editing plugin code.
- **Shortcuts:** Origami checks plugin-registered bindings as well as Omarchy's
  before binding anything.
- **The island and other Origami surfaces** host third-party panels and menus
  (as the old Island did) without plugins needing to know about Origami.
- **Testing:** every release is tested against a set of popular plugins, plus
  whatever is installed on the test machine.

## Pieces

| Piece | Language | Role |
|---|---|---|
| `origami` app | C++ only (Qt Widgets, hand-drawn) | Home, settings, themes, displays, shortcuts, shell manager, modules |
| `origamid` | Rust | Compositor layer (Hyprland, niri, Mango), system services, config, themes, and the record of everything installed |
| `origami-shell` | C++ (Qt Quick + layer-shell) | Origami's own surfaces, starting with one native bar |
| Omagami plugin | QML (Omarchy) | The Omarchy plugin site entry. It installs and integrates Origami on Omarchy |
| Hyprland plugin | C++ | Hyprland-only extras (window glass, real liquid glass), loaded only on Hyprland |

The app, shell and plugin all talk to `origamid` over D-Bus and the `origami`
command. None of them talk to a compositor directly.

## Install options

1. **Origami:** the full standalone app and shell, on any distro.
2. **Omagami:** the Omarchy-first plugin from the Omarchy plugin site.
3. **App only:** just the app. The Omagami plugin, modules and custom shells can
   be added from inside it later.

## Home

The app opens on Home, a quick landing page:

- **Uptime:** how long the machine has been up, as flip tiles (days, hours,
  minutes) and when it started. It counts on by itself and wakes once a minute
  only while it's on screen.
- **Wearing:** the theme being worn (picture, name, palette), "Every theme"
  (to the Themes page) and "Surprise me".
- **Quick tiles:** the bar, Spotlight, frames, glass and themes, each saying
  how it's set, one click from its page.

Home stays a landing page: the live map of frames left it, and displays live
on the Frames page, in a drop-down display manager (arrange, resolution and
refresh, scale, rotation, keep or go back in 12 s), applied and saved per
monitor by Omarchy's own `omarchy hyprland monitor` commands.

The theme manager is the Themes page: a shelf of every Omarchy theme to put
on with a click or the keyboard. Omarchy applies the theme (`omarchy theme
set`), exactly as its own switcher does, and the toast's Undo or Ctrl+Z puts
the last one back. A theme picked here is the user's own choice and stays when
Origami is removed. The page later adds the other sources and installing.

## Modules

| Module | Notes |
|---|---|
| Origami bar | One native bar first, to test. Omarchy's bar is hidden by default while it is drawn. |
| Spotlight | Origami's own search on Super + Period, and Ctrl + K in the app: apps, open frames, themes, Origami's pages and sums together; Omarchy's commands, files, sums, themes and windows on their own behind prefixes you choose. Drops out of an island bar, or opens in the middle. |
| Shell manager | Installs custom shells from GitHub, pinned to a commit, and shows what each one needs and asks before installing. Runs, updates and fully removes them, including Quickshell if Origami installed it and nothing else uses it. The first test is Tide Island (enhaoswen/Tide-island). |
| Themes | Omarchy themes (official Extra themes plus omarchytheme.com) are on by default. Installing a wallpaper collection can create a new theme. Other sources are under Advanced: Noctalia colour schemes, HyDE gallery, Tinted Theming (base16), Pling/OpenDesktop, Linux-Theme-Palette. A converter turns them into Omarchy or Origami themes and keeps each author and licence. |
| Wallpapers | Wallhaven is the safe default: SFW only, works without a key, and an optional API key unlocks your collections. Other providers are under Advanced. |
| Animated wallpapers | Off until an animated provider is enabled under Advanced: MotionBGs, MoeWalls (read from their pages, so they can break), Pexels Videos (API key), Wallpaper Engine (for owners, via linux-wallpaperengine). |
| Flyout picker | A quick pop-out for choosing a theme or wallpaper without opening the app. |
| Matugen | Colours from the wallpaper, on or off. |
| Glass | Per-frame glass, glassy bars, opacity and blur. |
| Real liquid glass | Refraction and lit edges, on Origami's own surfaces and, through the Hyprland plugin, on app frames. A separate option because it uses more GPU. |
| Frame organiser | A Windows-style snap-layout drop-down: shortcut or drag to the top edge, fill the remaining zones, snap groups, custom layouts per display. **Super+Ctrl+Alt+arrows** move a window through the zones; that is free in Omarchy. On tiling desktops it uses tiling arrangements, and on niri column widths. |
| Lock screen picker | hyprlock or swaylock styles, or Origami's own. |
| Login theme | SDDM or greetd, offered only when the user has a display manager installed and enabled, and never when the drive is encrypted (the disk password is then the login, with no greeter). Asks for admin rights. |

Extras still to decide: cursor, icon and font themes; app theming
(GTK/Qt, terminals, browser, Spotify); boot screen (Plymouth); wallpaper
slideshow and time-of-day; profiles (export and import a whole setup); sound
theme.

## Phases

1. **Foundation:** this repo, the redesigned app shell (window, navigation,
   Prism), the module system, `origamid` with the Hyprland backend, and the
   three install options with clean removal.
2. **Native Origami bar**, as a module.
3. **Shell manager**, tested by installing and fully removing Tide Island.
4. **Themes and wallpapers:** Wallhaven, themes from collections, Matugen,
   flyout picker.
5. **Glass and real liquid glass.**
6. **Animated wallpapers.**
7. **Frame organiser, lock screen and login themes**, plus the chosen extras.
8. **Publish:** Omagami on the Omarchy plugin site, standalone Origami (niri and
   Mango backends, packages for Arch, Fedora and Nix), and migration from the
   old Omagami. The old Omagami is retired after that.

## Roadmap

The rest of the plan, as waves, each a milestone on GitHub with an issue per
piece of work ([milestones](https://github.com/ShaddickDev/Origami/milestones)):

| Wave | Phase | Issues |
|---|---|---|
| 6 · Frames and Glass on the desktop (Hyprland and Omarchy done; niri and Mango left) | 5 | #1–#5 |
| 7 · Shell manager (live Tide Island test left) | 3 | #6–#8 |
| 8 · Themes and wallpapers (done; more theme sources left) | 4 | #9–#13 |
| 9 · Animated wallpapers (done; Wallpaper Engine left) | 6 | #14–#15 |
| 10 · Frame organiser, lock and login (done; hyprlock, swaylock and snap groups left) | 7 | #16–#19 |
| 11 · Publish (Arch package and the Omagami plugin done; going public left) | 8 | #20–#26 |

What 0.1.0 has and leaves out is in [CHANGELOG.md](../CHANGELOG.md).

Choices still open are issues labelled `decision`: #19, #21, #22 and #26.

## Progress

- **Wave 1 (done):** the change log with exact restore, the module system
  (install, enable, disable, remove, dry runs, safe removal order, rollback of
  failed installs), `origamid uninstall`, and the no-trace test, run on every
  push by CI.
- **Wave 2 (done):** the compositor layer: one model of monitors, workspaces
  and windows, a `Backend` trait, and the Hyprland backend (Lua dispatch with a
  classic fallback, strict id checks, event bursts merged into one change).
  `origamid serve` publishes it on D-Bus (see `docs/dbus.md`). Tested against a
  fake Hyprland and a private bus.
- **Wave 3 (done):** the app, rebuilt in C++ only (Qt Widgets, no QML), on
  a paper-and-prism design where every setting is something to handle:
  fold switches you peel and flick, dials with momentum, specimen cards that
  tilt, a bar you drag to any edge, gaps and corners dragged on a miniature
  desktop, a glass pane to slide over a glowing backdrop, and a live map of
  your monitors and windows from `origamid` (click to focus, drag a window
  onto a workspace to move it). Springs drive all motion (Full, Reduced or
  Off), every change has a toast with Undo, and the theme and language
  follow Omarchy live. Settings are saved to `~/.config/origami`, which
  `origamid uninstall` now removes too; modules apply them as they land.
- **Wave 4 (done):** Home gains the theme manager and uptime. `origamid`
  adds `Desktop1` on D-Bus: `Uptime`, `Themes` (listed by Omarchy, with each
  palette and picture) and `SetTheme`, which only passes on a theme Omarchy
  lists and reports back with `ThemeApplied`. Theme pictures load off the UI
  thread at card size.
- **Wave 5 (done):** Origami's own bar, `origami-bar` (C++, layer-shell, one
  per screen): the Prism (opens the app), this screen's workspaces with a
  sliding accent tab (click, or scroll to walk them), the focused frame and
  the clock. Strip, island or floating, on any edge, tucked away until
  reached for, glass from the Glass page, all following the settings live.
  It is the first real module, `origami.bar`: modules gain parts that apply
  only on some hosts or while a setting is on, and safe follow-ups
  (`reload`), and `origamid module sync` follows the settings the app saves.
  On Omarchy, Omarchy's bar steps aside through its own `bar-off` flag, which
  removal puts back exactly. The Bar page's first switch adds or removes the
  module through `Modules1` on D-Bus.
- **Displays (done):** the Frames page's drop-down display manager.
  `Desktop1` gains `Displays`, `SetDisplay` and `ArrangeDisplays` (and
  `origamid desktop displays | set-display | arrange`), which read `omarchy
  monitor state` and call `omarchy hyprland monitor resolution | scaling |
  rotate | layout`; only listed displays and their own modes get through.
  Omarchy saves each change for that monitor, never in the user's
  `monitors.lua`. Every change waits 12 s to be kept, then goes back.
  Hyprland on Omarchy and on its own, niri and Mango.
- **Spotlight (done):** `origami-spotlight`, waiting in the background on
  Super + Period (added to Hyprland while it runs, never written to a file,
  and left alone if Omarchy ever takes the key), and the same search inside
  the app on Ctrl + K or /. It finds apps, open frames, themes, Origami's
  pages and sums as you type; Omarchy's commands (from their own
  `# omarchy:summary` lines, the ones that need no arguments), files under
  home, sums, themes and frames have their own prefixes (`>` `@` `=` `#`
  `!`), set on the Spotlight page as keycaps. What you pick often rises.
  It is the module `origami.spotlight`.
- **Home, Frames and the Prism (done):** windows are called frames everywhere
  in Origami (the Windows page is now Frames, and its settings are
  `frames.*`). Home is a quick landing page: uptime, the theme being worn,
  a tile per part of Origami saying how it's set; the
  theme shelf moved to the Themes page. Previews show just the thing being
  shaped, with no pretend desktop: glass shows over the Prism's light. The
  Prism turns again as Omagami's did (colour drift, sheen, sparkles, and a
  flap on hover, click and page turns), only while showing and with motion
  Full.
- **Wave 6, Frames and Glass on the desktop (in progress):** modules gain
  `[[hyprland]]` parts: a Lua file built by `origamid` from the settings
  (numbers clamped, fixed words only) into Omarchy's
  `toggles/hypr` folder, loaded after the user's own config and deleted on
  removal, then `hyprctl reload`. A changed gap or blur re-applies on the
  next sync. `origami.frames` puts the Frames page's gaps, borders and
  corners on the desktop; `origami.glass` the Glass page's blur, see-through
  frames and blur behind Origami's bar and Spotlight. Both pages have the
  module's switch at the top. Checked against Hyprland's own
  `--verify-config` with the user's real config.
- **Origami Liquid (wave 6):** real liquid glass, as Origami's own Hyprland
  plugin in `liquid/`, based on HyprGlass v1.2.0 (BSD 3-Clause, credited),
  renamed throughout (`origami-liquid.so`, `hl.plugin.origami_liquid`,
  `origami_liquid_item_v1`). Built by CMake when Hyprland's headers are
  installed, installed to `lib/origami`, and found by `origamid` beside its
  programs. Picking Liquid writes `hl.plugin.load` and its settings into
  `origami-glass.lua` (Frost sets its blur; the bar and Spotlight get
  contour glass, one edge per shape); picking anything else, or turning
  glass off, lets Hyprland drop it and `origamid` unloads it to be sure.
- **Waves 6 to 11, for 0.1.0:** Liquid rebuilds itself after a Hyprland
  update, apps can stay solid, and Frames and Glass work on plain Hyprland.
  niri has a backend. Wallhaven, Openverse, Pexels and MotionBGs give
  pictures and moving wallpapers, and Origami sets the rules for when moving
  ones rest. The theme catalog gains palettes from Tinted Theming and Noctalia,
  plus fonts, icons, day and night themes, a slideshow and profiles. The
  organiser gets snap zones and layouts, Omarchy's lock screen gets styles,
  and the login screen is themed where there is one. Also: the Arch package,
  the Omagami plugin that installs Origami, and bringing an Omagami setup over.
- **After 0.1.0:** live Liquid tuning; niri and Mango Glass and Frames, and
  a Mango backend; hyprlock and swaylock styles; snap groups; more theme
  sources; Fedora and Nix packages; going public with prebuilt binaries.

## Open decisions

Each is also an issue labelled `decision` on GitHub.

- Where the Omagami plugin lives: `plugin/omagami` here, or a small separate
  repo that the plugin site points to.
- Install method for the plugin: ready-built binaries from releases
  (recommended), or building on the user's machine.
- Which extras to include.

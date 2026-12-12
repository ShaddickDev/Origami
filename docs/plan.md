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
- **Safe defaults, opt-in extras.** Third-party sources stay off until you
  enable them under Advanced settings.
- **Never take an Omarchy key.** Default shortcuts are checked against Omarchy's
  bindings on install and after every Omarchy update. On a clash Origami steps
  aside and suggests a free key.
- **Quickshell is not a dependency.** It arrives only with a custom shell you
  install that needs it, and leaves with it.
- **The diamond Prism stays** as the icon. Everything else is redesigned.
- **Seamless with other Omarchy plugins.** See below.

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
| `origami` app | C++ (Qt Quick) | Settings, themes, displays, shortcuts, shell manager, modules |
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

## Modules

| Module | Notes |
|---|---|
| Origami bar | One native bar first, to test. Omarchy's bar is hidden by default while it is drawn. |
| Shell manager | Installs custom shells from GitHub, pinned to a commit, and shows what each one needs and asks before installing. Runs, updates and fully removes them, including Quickshell if Origami installed it and nothing else uses it. The first test is Tide Island (enhaoswen/Tide-island). |
| Themes | Omarchy themes (official Extra themes plus omarchytheme.com) are on by default. Installing a wallpaper collection can create a new theme. Other sources are under Advanced: Noctalia colour schemes, HyDE gallery, Tinted Theming (base16), Pling/OpenDesktop, Linux-Theme-Palette. A converter turns them into Omarchy or Origami themes and keeps each author and licence. |
| Wallpapers | Wallhaven is the safe default: SFW only, works without a key, and an optional API key unlocks your collections. Other providers are under Advanced. |
| Animated wallpapers | Off until an animated provider is enabled under Advanced: MotionBGs, MoeWalls (read from their pages, so they can break), Pexels Videos (API key), Wallpaper Engine (for owners, via linux-wallpaperengine). |
| Flyout picker | A quick pop-out for choosing a theme or wallpaper without opening the app. |
| Matugen | Colours from the wallpaper, on or off. |
| Glass | Per-window glass, glassy bars, opacity and blur. |
| Real liquid glass | Refraction and lit edges, on Origami's own surfaces and, through the Hyprland plugin, on app windows. A separate option because it uses more GPU. |
| Frame organiser | A Windows-style snap-layout drop-down: shortcut or drag to the top edge, fill the remaining zones, snap groups, custom layouts per display. **Super+Ctrl+Alt+arrows** move a window through the zones; that is free in Omarchy. On tiling desktops it uses tiling arrangements, and on niri column widths. |
| Lock screen picker | hyprlock or swaylock styles, or Origami's own. |
| Login theme | SDDM or greetd, offered only when Omarchy's own login and lock are not in use. Asks for admin rights. |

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

## Open decisions

- Where the Omagami plugin lives: `plugin/omagami` here, or a small separate
  repo that the plugin site points to.
- Install method for the plugin: ready-built binaries from releases
  (recommended), or building on the user's machine.
- Which extras to include.

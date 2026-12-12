# Changelog

## Unreleased

- **App colours:** GTK and Qt apps can follow the theme (System), stay
  Light or Dark with the theme's accent, or take your own background, text
  and accent (Custom). Module `origami.apps`, on the Themes page.
- **Spotlight** is laid out like a launcher: sections, a sum as a card, the
  kind being searched at the end of the bar, and an action bar whose Ctrl + K
  lists each result's other actions.
- Day and night themes and their times are saved again: the app refused
  them before.

## 0.1.0 — first release

Origami is a desktop app and service for Omarchy first, also on plain
Hyprland and niri. Every feature is a module you can turn off, and removing
Origami puts everything back as it was. Details of each feature are in
[docs/features.md](docs/features.md).

### The app

- **Home:** a greeting, your uptime, and the way in to everything else.
  Brings an old Omagami setup over in one step.
- **Themes:** every Omarchy theme with one click, plus omarchytheme.com's
  community catalog (by words and colour, with each theme's warnings shown
  before it installs). Under Advanced: Tinted Theming's base16 schemes and
  Noctalia's palettes, each turned into a credited Omarchy theme.
- **Around the theme:** Omarchy's font and icons, day and night themes, a
  background slideshow, and profiles that save the whole setup under a name.
- **Wallpapers:** Wallhaven's safe-for-work pictures and your collections;
  themes and Matugen colours from a wallpaper. Under Advanced: Openverse and
  Pexels Photos, and moving wallpapers from MotionBGs and Pexels Videos,
  played by Omarchy with Origami's rules for when they rest.
- **Frames and Glass:** gaps, borders, rounding and per-window glass on the
  desktop, with Origami Liquid, a Hyprland plugin for real liquid glass that
  rebuilds itself when Hyprland updates.
- **Frame organiser:** Super + Ctrl + Alt + arrows snap the focused frame to
  halves and quarters; Super + Ctrl + Alt + S opens snap layouts, then fills
  the other zones with the workspace's other frames.
- **Lock screen:** five styles for Omarchy's lock screen. Where there is a
  separate login screen (SDDM, no encrypted drive), Origami's own login
  theme, in your theme's colours.
- **Shells:** custom shells from GitHub, each pinned to an exact commit,
  with Tide Island first.
- **Spotlight, bar and flyout:** Origami's own search (Super + Period), bar,
  and a strip for themes and wallpapers (Super + Alt + Period).
- **Follows Omarchy:** its theme, language (right to left included) and
  window rounding, live.

### Under the hood

- `origamid`, a Rust service on D-Bus with a command line for every feature.
  Every change goes through its change log, so one module or all of Origami
  comes off cleanly, with a report of what was restored.
- Compositor backends for Hyprland (Lua and classic config) and niri.
- An Arch package (`packaging/arch`), and the Omagami plugin, which installs
  Origami from Omarchy's plugin site and takes it away again.
- Third-party sources stay off until turned on under Advanced. API keys are
  kept readable by you alone and never passed on a command line.

### Not in this release

- Making the repository public, prebuilt binaries, and Fedora and Nix
  packages (#26, #21, #24).
- Mango, and Glass and Frames on niri and Mango (#4, #23).
- hyprlock and swaylock styles; snap groups and per-display layouts (#17, #16).
- HyDE, Pling and Linux-Theme-Palette as theme sources (#10).

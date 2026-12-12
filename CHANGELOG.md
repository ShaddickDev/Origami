# Changelog

## 0.1.0 — first release

Origami is a desktop app and service for Omarchy first, also on plain
Hyprland, niri and Mango. Every feature is a module you can turn off, and
removing Origami puts everything back as it was. Details of each feature are
in [docs/features.md](docs/features.md).

### The app

- **Home:** a greeting, your uptime, and the way in to everything else.
  Brings an old Omagami setup over in one step.
- **Themes:** every Omarchy theme with one click, plus omarchytheme.com's
  community catalog (by words and colour, with each theme's warnings shown
  before it installs). Under Advanced: Tinted Theming's base16 schemes and
  Noctalia's palettes, each turned into a credited Omarchy theme.
- **Around the theme:** Omarchy's font and icons, day and night themes, a
  background slideshow, and profiles that save the whole setup under a name.
- **App colours:** GTK and Qt apps follow the theme (System), stay Light or
  Dark with the theme's accent, or take your own background, text and accent
  (Custom).
- **Wallpapers:** Wallhaven's safe-for-work pictures and your collections;
  themes and Matugen colours from a wallpaper. Under Advanced: Openverse and
  Pexels Photos, and moving wallpapers from MotionBGs and Pexels Videos,
  played by Omarchy with Origami's rules for when they rest.
- **Frames and Glass:** gaps, borders, rounding and per-window glass on the
  desktop, on Omarchy, plain Hyprland, niri and Mango, with Origami Liquid, a
  Hyprland plugin for real liquid glass that rebuilds itself when Hyprland
  updates.
- **Frame organiser:** Super + Ctrl + Alt + arrows snap the focused frame to
  halves and quarters; Super + Ctrl + Alt + S opens snap layouts (built in,
  or your own for every display or one), then fills the other zones with the
  workspace's other frames. Frames snapped together are a snap group, and
  Super + Ctrl + Alt + G puts it back together. On niri the same keys set
  column widths.
- **Lock screen:** five styles for Omarchy's lock screen, and for hyprlock
  and swaylock without Omarchy. Where there is a separate login screen
  (SDDM, no encrypted drive), Origami's own login theme, in your theme's
  colours.
- **Shells:** custom shells from GitHub, each pinned to an exact commit,
  with Tide Island first.
- **Spotlight, bar and flyout:** Origami's own search (Super + Period), laid
  out like a launcher with sections and an action bar (Ctrl + K for a
  result's other actions); its own bar; and a strip for themes and
  wallpapers (Super + Alt + Period).
- **Follows Omarchy:** its theme, language (right to left included) and
  window rounding, live.

### Under the hood

- `origamid`, a Rust service on D-Bus with a command line for every feature.
  Every change goes through its change log, so one module or all of Origami
  comes off cleanly, with a report of what was restored.
- Compositor backends for Hyprland (Lua and classic config), niri and Mango.
- Prebuilt releases for x86_64, with building from source as the fallback;
  packages for Arch, Fedora and Nix, built and tested in CI; and the Omagami
  plugin, which installs Origami from Omarchy's plugin site and takes it
  away again.
- Third-party sources stay off until turned on under Advanced. API keys are
  kept readable by you alone and never passed on a command line.

### Not in this release

- HyDE, Pling and Linux-Theme-Palette as theme sources (#10).
- Wallpaper Engine scenes (#14).
- Keeping Omarchy's menus and OSD in step from the Omagami plugin (#20).

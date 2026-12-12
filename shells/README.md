# Shells

Custom shells Origami can install, one folder each with a `shell.toml`
recipe. A recipe pins a shell to one exact commit, so what's installed is
always what was read here, never whatever the project pushed since.

```toml
id = "tide-island"            # lowercase, digits and dashes
name = "Tide Island"
description = "What it is, in a sentence."
repo = "https://github.com/enhaoswen/Tide-island"   # https://github.com/ only
commit = "b8932f4a45ef1ab9b3d4b4807e37c010d457a334"  # the full 40-character hash
licence = "GPL-3.0-only"
compositors = ["hyprland", "niri"]
build = "cmake"               # or "qml": a Quickshell config with shell.qml
run = "bin/tide-island"       # cmake: inside its prefix; qml: run with quickshell -p
needs = ["quickshell", "qt6-base"]   # Arch packages it needs to build and run
own = ["~/.config/tide-island"]      # folders that are only the shell's own

# Lines it may add to your files, taken out again on removal: lines holding
# a marker, or a block from a begin line to an end line.
[[unhook]]
file = "~/.config/hypr/hyprland.conf"
marker = "tide-island/hyprland-shortcuts.conf"

[[unhook]]
file = "~/.config/hypr/hyprland.lua"
begin = "-- Tide Island shortcuts: begin"
end = "-- Tide Island shortcuts: end."
```

## What Origami does with one

- **Install:** asks first. Packages it needs that aren't installed are
  installed with pacman in a terminal, as dependencies, and remembered with
  the shell. Then the pinned commit is fetched (only that commit, checked by
  its hash), built into `~/.local/share/origami/shells/<id>/` and nowhere
  else, and its source's `.git` dropped.
- **Start and stop:** as the user service `origami-shell-<id>`, so it never
  outlives being stopped. **At login** adds an autostart entry.
- **Update:** when a new Origami ships a recipe with a newer commit. Built
  beside the old one and swapped in only once it built.
- **Remove:** stops it, takes away its build, its `own` folders, its
  autostart entry and its `unhook` lines, then offers to remove the packages
  that were installed for it and nothing else needs (`pacman -Qdtq`).
  Uninstalling Origami removes every shell the same way.

From the command line: `origamid shell list | install <id> [--got <pkg>…] |
start <id> | stop <id> | at-login <id> on|off | leftovers <id> | remove <id>`.

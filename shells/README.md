# Shells

Paste a GitHub URL, `gh repo clone owner/repo`, or GitHub download commands
into Shells. Review the source and pinned commit before installing. OrigamiD
reads the repository from the text and never executes the pasted script.
Origami finds a root or unique nested `shell.qml`. For CMake projects it
looks for `bin/<lowercase-repository-name>`, then a single executable in
the installation's `bin` directory. Imported CMake builds use Bubblewrap.

Use `owner/repo#ui/shell.qml` to select a specific Quickshell configuration
or `owner/repo#scripts/start` to run an executable from the checkout.
An explicit launcher skips the CMake build and runs from the repository
root when you press Start. Its runtime dependencies must be available.
Use Remove on the installed card to stop it and delete its managed files.

Only install trusted projects. Shells can access desktop services and
removal covers files managed by Origami.

The default list contains installed shells. Set `ORIGAMI_SHELLS` to load
additional local recipes. Each directory contains a `shell.toml` file.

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
- **Update:** review the repository again to check for a new commit. Built
  beside the old one and swapped in only once it built.
- **Remove:** stops it, takes away its build, its `own` folders, its
  autostart entry and its `unhook` lines, then offers to remove the packages
  that were installed for it and nothing else needs (`pacman -Qdtq`).
  Uninstalling Origami removes every shell the same way.

From the command line: `origamid shell list | install <id> [--got <pkg>…] |
start <id> | stop <id> | at-login <id> on|off | leftovers <id> | remove <id>`.

# Modules

Every Origami feature is a module: the bar, themes, wallpapers, glass, the
frame organiser, the shell manager and the rest. A module can be turned on, off,
or removed entirely, and removing it puts back everything it changed.

## module.toml

A module is a folder with a `module.toml`. It declares what the module changes;
it never changes files itself.

```toml
id = "origami.example"        # lowercase words joined by dots
name = "Example"
version = "0.1.0"
description = "What it does, in one line."
hosts = ["any"]               # "any", "omarchy", "hyprland", "niri", "mango"
advanced = false              # advanced modules stay off until enabled in Advanced settings

# Put a file from the module folder somewhere in the home folder.
[[file]]
source = "files/example.conf"
target = "~/.config/example/example.conf"
mode = 0o644                  # optional, 0o644 by default

# Set one setting in a JSON file, such as Omarchy's shell.json.
[[json]]
file = "~/.config/omarchy/shell.json"
pointer = "/bar/position"     # a JSON pointer
value = "bottom"
```

Set Hyprland settings, built by Origami from its own settings (on Omarchy):

```toml
[[hyprland]]
generator = "frames"          # "frames" or "glass"; never text of the module's own
```

The file lands in `~/.local/state/omarchy/toggles/hypr/origami-<generator>.lua`,
which Omarchy loads after your own Hyprland config, so `~/.config/hypr` is
never edited. Every value in it is a number clamped to its range or one of a
few fixed words. When a setting it's built from changes, `origamid module
sync` writes it again.

A part can apply only sometimes:

```toml
[[file]]
source = "files/bar-off"
target = "~/.local/state/omarchy/toggles/bar-off"
hosts = ["omarchy"]           # only on these hosts
when = "bar.hideOmarchyBar"   # only while this setting is on

# What a `when` setting is before it was ever changed in the app.
[defaults]
"bar.hideOmarchyBar" = true
```

`when` can also test a word: `when = "apps.scheme=light"` applies while the
setting is that word, `when = "apps.scheme!=system"` while it isn't. Give
such a setting a default (`"apps.scheme" = "system"`).

`when` names a setting in `~/.config/origami/settings.json`. When the app
saves a change, `origamid module sync` undoes the module's changes and applies
them again with the new settings; a module whose settings didn't change is
left alone.

`reload` (a top-level key, so before any table) asks for follow-ups after the
module's changes land or are undone. Only known names, never a command:

| Name | Does |
|---|---|
| `omarchy-bar` | Omarchy's bar re-reads its `bar-off` flag |
| `origami-bar` | Origami's bar starts when the module is on, and quits when it's off |
| `origami-spotlight` | Spotlight starts when the module is on, and quits when it's off |
| `hyprland` | Hyprland reads its config again (`hyprctl reload`), when it's running |
| `mango` | Mango reads its config again (`mmsg dispatch reload_config`), when it's running |
| `gnome-scheme` | GNOME's light or dark preference matches Origami's app colours while they're on, and the theme's when off |

Targets must be inside the home folder, outside Origami's own folders, and
never through a link. System files (login and boot themes) come in a later
wave, with admin rights. Packages, keybindings and commands are later waves too.

## Shipped modules

| Module | What |
|---|---|
| `origami.bar` (`bar/`) | Origami's own bar (`origami-bar`), started at login and when turned on. On Omarchy it hides Omarchy's bar with Omarchy's own `bar-off` flag while "Hide Omarchy's bar" is on; a flag you had set yourself is kept. |
| `origami.frames` (`frames/`) | The Frames page's gaps, borders and corners: on Omarchy and Hyprland, and on niri and Mango through a file of Origami's included from the end of their config. Off puts their own back. |
| `origami.glass` (`glass/`) | The Glass page on Omarchy: frosted blur, or real liquid glass through Origami Liquid (`liquid/`, loaded with `hl.plugin.load` only while Liquid is picked, and unloaded when it isn't), see-through frames at the page's clarity, and glass behind Origami's bar and Spotlight. Liquid without Origami Liquid built is a bright frost. Only while *See-through* is on; skips blur when the session draws on the CPU, as Omarchy's own glass does. |
| `origami.apps` (`apps/`) | App colours for GTK and Qt apps: a marked block in each `gtk.css` (CSS comments mark it), a colour scheme qtengine is pointed at, GNOME's light or dark preference, and a theme-set hook that puts them back after a theme change. Nothing at all while apps follow the theme. |
| `origami.spotlight` (`spotlight/`) | Spotlight (`origami-spotlight`), started at login and when turned on. Its keys, a tap of Super and Super + Period, are added to Hyprland at run time and never written to a file; it's skipped if anything else has the key. |

## The change log

Every change goes through `origamid`'s change log (`crates/origamid/src/ledger.rs`):

- The first time a path is touched, its original bytes and permissions are
  saved, or the fact that it did not exist and which folders were missing.
- Each change is recorded before it is made, so a crash can't leave an
  unrecorded change.
- JSON settings are undone key by key, so your own later changes to other keys
  are kept. Once nothing of Origami's is left in a file, its original bytes are
  written back, so even the formatting is exact.
- If turning a module on fails halfway, what it already changed is undone.
- A module can't be removed while a module installed after it changed the same
  setting; Origami says which one to remove first, and changes nothing.

## Commands

```sh
origamid module available          # the modules Origami ships
origamid module add <id>           # install a shipped module and turn it on
origamid module sync [<id>]        # follow changed settings
origamid module install <folder>
origamid module list
origamid module enable <id>
origamid module disable <id> [--dry-run]
origamid module remove <id> [--dry-run]
origamid log                       # every recorded change and how it will be undone
origamid uninstall [--dry-run]     # remove Origami and everything it changed
```

## The no-trace test

`crates/origamid/tests/no_trace.rs` builds a fake Omarchy home, installs test
modules (`crates/origamid/tests/fixtures`), uses them, uninstalls Origami, and
compares every file, folder and permission with the snapshot taken before. Any
difference fails the build. Run it with `cargo test`.

## Default shortcuts (coming)

A module that brings shortcuts will declare them here. They are checked against
the compositor's bindings, and on Omarchy against Omarchy's and other plugins',
before they are bound. A module never takes a key that is already in use.

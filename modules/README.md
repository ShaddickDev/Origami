# Modules

Every Origami feature is a module: the bar, themes, wallpapers, glass, the
frame organiser, the shell manager and the rest. A module can be turned on, off,
or removed entirely.

## The contract (draft)

Each module has a `module.toml`:

```toml
id = "origami.wallpapers"
name = "Wallpapers"
version = "0.1.0"
# Where it runs: "any", or a list such as ["omarchy"], ["hyprland", "niri", "mango"].
hosts = ["any"]
# Advanced modules and sources stay off until enabled under Advanced settings.
advanced = false
```

When a module changes anything outside Origami's own folders (a config file, a
package, a keybinding, another bar's visibility), it goes through `origamid`,
which records it in that module's change log:

- **Files** are backed up before they are first touched. New files are listed.
- **Packages** are recorded with who asked for them. A package is removed only
  when no installed module or shell still needs it.
- **Settings** keep their previous value.

`origami module remove <id>` replays the log backwards. When it finishes, the
system is as it was before the module was installed.

## Default shortcuts

A module that brings shortcuts declares them here. They are checked against the
compositor's bindings, and on Omarchy against Omarchy's, before they are bound.
A module never takes a key that is already in use.

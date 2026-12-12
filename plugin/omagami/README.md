# Omagami (Omarchy plugin)

The Omarchy-first way to get Origami, listed on the Omarchy plugin site as
**Omagami**. It installs the Origami app and service, keeps Omarchy's menus, OSD
and theme in step with Origami, and removing it leaves Omarchy as it was.

`omarchy plugin add https://github.com/ShaddickDev/Origami` installs it as
`omagami`: the repo's root `manifest.json` names it, and its service is
`Omagami.qml` here. Check it with `omarchy plugin validate .` from the repo root.

Still to decide: whether the plugin site points here or at a small separate
repo, and whether it installs ready-built binaries from releases (recommended).

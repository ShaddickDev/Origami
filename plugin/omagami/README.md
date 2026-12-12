# Omagami (Omarchy plugin)

The Omarchy-first way to get Origami, listed on the Omarchy plugin site as
**Omagami**. `omarchy plugin add https://github.com/ShaddickDev/Origami`
installs it as `omagami`: the repo's root `manifest.json` names it, and its
service is `Omagami.qml` here. Check it with `omarchy plugin validate .` from
the repo root.

## What it does

- **Enabled, with no Origami installed** (no package, nothing in
  `~/.local/bin`): it opens a terminal and runs [`install`](install), which
  builds Origami from the plugin's own copy of the repo and installs it into
  `~/.local` (the app, origamid and its D-Bus service, the bar, Spotlight,
  the flyout and Origami Liquid). It keeps the list of every file it wrote.
- **Disabled, or the shell restarting:** nothing changes.
- **Removed:** the service starts [`leave`](leave) as it goes. Once the
  plugin's folder is gone, `leave` runs `origamid uninstall` (which puts back
  everything Origami changed in this account), then deletes exactly the
  files the install wrote, and the folders it made while they're empty.

Building on install is the default for now, while the repo is private (see
issue #21). Prebuilt binaries from releases come once it's public.

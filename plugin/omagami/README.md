# Omagami (Omarchy plugin)

The Omarchy-first way to get Origami, listed on the Omarchy plugin site as
**Omagami**. `omarchy plugin add https://github.com/ShaddickDev/Origami`
installs it as `omagami`: the repo's root `manifest.json` names it, and its
service is `Omagami.qml` here. Check it with `omarchy plugin validate .` from
the repo root.

## What it does

- **Enabled, with no Origami installed** (no package, nothing in
  `~/.local/bin`): it opens a terminal and runs [`install`](install). That
  fetches the latest release's prebuilt Origami (`origami-x86_64.tar.zst`,
  checked against its `.sha256`) and installs it into `~/.local`: the app,
  origamid and its D-Bus service, the bar, Spotlight, the flyout and the snap
  picker. When there's no release to fetch, or the download doesn't check
  out, it builds the same from the plugin's own copy of the repo instead
  (`ORIGAMI_BUILD=1` always builds). Origami Liquid is built on the machine
  either way, against its own Hyprland. It keeps the list of every file it
  wrote.
- **Disabled, or the shell restarting:** nothing changes.
- **Removed:** the service starts [`leave`](leave) as it goes. Once the
  plugin's folder is gone, `leave` runs `origamid uninstall` (which puts back
  everything Origami changed in this account), then deletes exactly the
  files the install wrote, and the folders it made while they're empty.

Releases get their tarball from `.github/workflows/release.yml` when they're
published (issue #21). While the repo is private, the download needs a login
and fails, so the plugin builds instead.

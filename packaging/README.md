# Packages

| Distro | Where | Status |
|---|---|---|
| Arch | [`arch/PKGBUILD`](arch/PKGBUILD) | Builds and passes its tests with `makepkg` |
| Fedora | not yet | Needs `layer-shell-qt` and Hyprland's headers from COPR |
| Nix | not yet | |

Each package installs only into the system. Everything Origami changes in
an account is undone by `origamid uninstall` in that account, which the
Arch package reminds you of on removal.

To try the Arch package from a checkout instead of a release:

```sh
cd packaging/arch
ORIGAMI_SOURCE="file://$(git rev-parse --show-toplevel)" ORIGAMI_REF=branch=main makepkg -f
```

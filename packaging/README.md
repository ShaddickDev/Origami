# Packages

| Distro | Where | Status |
|---|---|---|
| Arch | [`arch/PKGBUILD`](arch/PKGBUILD) | Builds and passes its tests with `makepkg` |
| Fedora | [`fedora/origami.spec`](fedora/origami.spec) | Builds and passes its tests with `rpmbuild` (CI, Fedora latest). Hyprland isn't in Fedora's repositories, so Origami Liquid ships as source and origamid builds it where Hyprland's headers are (COPR). cargo fetches crates while building: use `rpmbuild`, or `mock --enable-network`. |
| Nix | [`../flake.nix`](../flake.nix), [`nix/origami.nix`](nix/origami.nix) | `nix build github:ShaddickDev/Origami` builds and passes its tests (CI), Origami Liquid included, against nixpkgs' Hyprland |
| Prebuilt | each release's `origami-x86_64.tar.zst` | Arch-based (Omarchy); the Omagami plugin installs it into `~/.local` |

Each package installs only into the system. Everything Origami changes in
an account is undone by `origamid uninstall` in that account, which the
Arch package reminds you of on removal.

To try the Fedora package from a checkout:

```sh
rpmdev-setuptree
tar --exclude=.git --transform "s|^\.|Origami-0.1.0|" -czf ~/rpmbuild/SOURCES/origami-0.1.0.tar.gz .
sudo dnf builddep packaging/fedora/origami.spec
rpmbuild -ba packaging/fedora/origami.spec
```

To try the Arch package from a checkout instead of a release:

```sh
cd packaging/arch
ORIGAMI_SOURCE="file://$(git rev-parse --show-toplevel)" ORIGAMI_REF=branch=main makepkg -f
```

{
  # Origami for Nix: `nix build github:ShaddickDev/Origami`, or add
  # `packages.${system}.default` to environment.systemPackages. The package
  # installs only into the store; what Origami changes in an account is undone
  # by `origamid uninstall` in that account.
  description = "Origami: a paper-folded desktop for Hyprland and niri";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" ];
      each = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});
    in
    {
      packages = each (pkgs: rec {
        origami = pkgs.callPackage ./packaging/nix/origami.nix { src = self; };
        default = origami;
      });
      checks = each (pkgs: { origami = self.packages.${pkgs.system}.origami; });
    };
}

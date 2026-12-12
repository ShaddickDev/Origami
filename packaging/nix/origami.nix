# Origami: the app, origamid, the bar, Spotlight, the flyout and the snap
# picker. Origami Liquid, the Hyprland plugin, is built with Hyprland's
# headers from nixpkgs, so it matches nixpkgs' Hyprland; a Hyprland from
# elsewhere gets it rebuilt by origamid from the shipped source.
{ lib
, stdenv
, src
, cmake
, pkg-config
, cargo
, rustc
, rustPlatform
, qt6
, kdePackages
, wayland
, dbus
, hyprland
, dejavu_fonts
, makeFontsConf
}:

stdenv.mkDerivation {
  pname = "origami";
  version = "0.1.2";
  inherit src;

  # origamid's crates, from Cargo.lock, so cargo builds offline.
  cargoDeps = rustPlatform.importCargoLock { lockFile = "${src}/Cargo.lock"; };

  nativeBuildInputs = [
    cmake
    pkg-config
    cargo
    rustc
    rustPlatform.cargoSetupHook
    qt6.wrapQtAppsHook
  ];

  buildInputs = [
    qt6.qtbase
    qt6.qtsvg
    qt6.qtwayland
    kdePackages.layer-shell-qt
    wayland
    dbus
  ] ++ hyprland.buildInputs ++ [ hyprland.dev or hyprland ];

  cmakeFlags = [ "-DORIGAMI_SHIP_LIQUID_SOURCE=ON" ];

  doCheck = true;
  nativeCheckInputs = [ dejavu_fonts ];
  preCheck = ''
    export QT_QPA_PLATFORM=offscreen
    export HOME=$(mktemp -d)
    export FONTCONFIG_FILE=${makeFontsConf { fontDirectories = [ dejavu_fonts ]; }}
  '';

  meta = {
    description = "A paper-folded desktop for Hyprland and niri: themes, wallpapers, glass, frames, bar and Spotlight";
    homepage = "https://github.com/ShaddickDev/Origami";
    license = with lib.licenses; [ gpl3Plus bsd3 ];
    platforms = lib.platforms.linux;
    mainProgram = "origami";
  };
}

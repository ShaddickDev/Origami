# Origami for Fedora: the app, origamid, the bar, Spotlight, the flyout and
# the snap picker. Hyprland isn't in Fedora's own repositories, so Origami
# Liquid (the Hyprland plugin behind liquid glass) ships as source, and
# origamid builds it on machines with Hyprland's headers (from COPR).
#
# cargo fetches origamid's crates while building, so build with network
# (rpmbuild, or mock with --enable-network).
Name:           origami
Version:        0.1.2
Release:        1%{?dist}
Summary:        A paper-folded desktop for Hyprland and niri: themes, wallpapers, glass, frames, bar and Spotlight

License:        GPL-3.0-or-later AND BSD-3-Clause
URL:            https://github.com/ShaddickDev/Origami
Source0:        %{url}/archive/v%{version}/origami-%{version}.tar.gz

BuildRequires:  cmake
BuildRequires:  gcc-c++
BuildRequires:  cargo
BuildRequires:  rust
BuildRequires:  qt6-qtbase-devel
BuildRequires:  qt6-qtbase-private-devel
BuildRequires:  qt6-qtsvg-devel
BuildRequires:  layer-shell-qt-devel
BuildRequires:  wayland-devel
BuildRequires:  dbus-daemon
BuildRequires:  dejavu-sans-fonts
BuildRequires:  desktop-file-utils

Requires:       qt6-qtbase-gui
Requires:       qt6-qtsvg
Requires:       qt6-qtwayland
Requires:       layer-shell-qt
Requires:       curl
Requires:       dbus
Recommends:     make
Recommends:     gcc-c++
Suggests:       matugen
Suggests:       sddm
Suggests:       polkit

%description
Origami is a desktop app and service for Hyprland (Omarchy first) and niri:
themes, wallpapers, glass, frames, a bar and Spotlight. Every feature is a
module that can be turned off, and `origamid uninstall` puts back everything
Origami changed in an account.

%prep
%autosetup -n Origami-%{version}

%build
%cmake -DCMAKE_BUILD_TYPE=Release -DORIGAMI_SHIP_LIQUID_SOURCE=ON
%cmake_build

%install
%cmake_install

%check
desktop-file-validate %{buildroot}%{_datadir}/applications/origami.desktop
QT_QPA_PLATFORM=offscreen %ctest

%files
%doc README.md CHANGELOG.md
%{_bindir}/origami
%{_bindir}/origami-bar
%{_bindir}/origami-flyout
%{_bindir}/origami-prism
%{_bindir}/origami-snap
%{_bindir}/origami-spotlight
%{_bindir}/origamid
%{_prefix}/lib/origami/
%{_datadir}/applications/origami.desktop
%{_datadir}/dbus-1/services/io.github.shaddickdev.Origami.service
%{_datadir}/icons/hicolor/*/apps/origami.*
%{_datadir}/licenses/origami/
%{_datadir}/origami/
%{_datadir}/sddm/themes/origami/

%changelog
* Sat Dec 12 2026 Origami <origami@users.noreply.github.com> - 0.1.1-1
- Shortcuts keybind picker and bug fixes.

* Sat Dec 12 2026 Origami <origami@users.noreply.github.com> - 0.1.0-1
- First release.

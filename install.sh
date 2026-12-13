#!/usr/bin/env bash
# Distro-detecting installer for Origami.
# Detects the host distro and installs only the packages and build steps
# needed for that distro (and skips anything already installed).
#
# Run from a checkout:
#   ./install.sh [--dry-run] [--from-source] [--package] [--prefix DIR] [-y]
# Or directly from GitHub:
#   curl -fsSL https://raw.githubusercontent.com/ShaddickDev/Origami/main/install.sh | bash
set -euo pipefail

REPO_URL="${ORIGAMI_REPO_URL:-https://github.com/ShaddickDev/Origami}"
RELEASES_URL="${ORIGAMI_RELEASES:-$REPO_URL/releases/latest/download}"
OS_RELEASE="${ORIGAMI_OS_RELEASE:-/etc/os-release}"
PREFIX="$HOME/.local"
DRY_RUN=0
FROM_SOURCE=0
USE_PACKAGE=0
ASSUME_YES=0

usage() {
  cat <<'EOF'
Usage: install.sh [OPTIONS]

Detects your Linux distribution and installs Origami using only what that
distro needs, skipping packages and tools that are already installed.

Options:
  --dry-run       Show detected distro, missing packages and planned steps without changing anything
  --from-source   Build from source instead of using a prebuilt release or Omarchy plugin
  --package       Build and install the distro's native package (Arch PKGBUILD, Fedora RPM, Nix profile)
  --prefix DIR    Install prefix for user/source installs (default: ~/.local)
  -y, --yes       Pass non-interactive confirmation flags to the package manager
  -h, --help      Show this help
EOF
}

while (($# > 0)); do
  case "$1" in
    --dry-run) DRY_RUN=1 ;;
    --from-source) FROM_SOURCE=1 ;;
    --package) USE_PACKAGE=1 ;;
    --prefix)
      shift
      (($# > 0)) || { echo "install.sh: --prefix requires a directory" >&2; exit 2; }
      PREFIX="$1"
      ;;
    --prefix=*) PREFIX="${1#*=}" ;;
    -y|--yes) ASSUME_YES=1 ;;
    -h|--help) usage; exit 0 ;;
    *)
      echo "install.sh: unknown option: $1" >&2
      usage >&2
      exit 2
      ;;
  esac
  shift
done

say() { printf '%s\n' "$*"; }
warn() { printf 'warning: %s\n' "$*" >&2; }
die() { printf 'error: %s\n' "$*" >&2; exit 1; }

run_cmd() {
  if ((DRY_RUN)); then
    printf '[dry-run] '
    printf '%q ' "$@"
    printf '\n'
  else
    "$@"
  fi
}

# Detect if we are running from an existing Origami source checkout.
SCRIPT_DIR=""
if [[ -n ${BASH_SOURCE[0]:-} && -f ${BASH_SOURCE[0]} ]]; then
  SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
fi
CHECKOUT=""
if [[ -n $SCRIPT_DIR && -f "$SCRIPT_DIR/CMakeLists.txt" && -f "$SCRIPT_DIR/Cargo.toml" && -d "$SCRIPT_DIR/crates/origamid" ]]; then
  CHECKOUT="$SCRIPT_DIR"
elif [[ -f "$PWD/CMakeLists.txt" && -f "$PWD/Cargo.toml" && -d "$PWD/crates/origamid" ]]; then
  CHECKOUT="$PWD"
fi

ARCH="${ORIGAMI_ARCH:-$(uname -m)}"

has_hyprland() {
  if [[ -n ${ORIGAMI_HAS_HYPRLAND:-} ]]; then
    [[ $ORIGAMI_HAS_HYPRLAND == 1 ]]
    return $?
  fi
  command -v hyprland >/dev/null 2>&1 || pkg-config --exists hyprland 2>/dev/null
}

has_cargo() {
  if [[ -n ${ORIGAMI_HAS_CARGO:-} ]]; then
    [[ $ORIGAMI_HAS_CARGO == 1 ]]
    return $?
  fi
  command -v cargo >/dev/null 2>&1
}

unquote() {
  local v="$1"
  v="${v#\"}"
  v="${v%\"}"
  v="${v#\'}"
  v="${v%\'}"
  printf '%s' "$v"
}

detect_distro() {
  if [[ -n ${ORIGAMI_DISTRO:-} ]]; then
    printf '%s' "${ORIGAMI_DISTRO,,}"
    return
  fi

  # Detect Omarchy before generic Arch unless testing with a custom os-release file.
  if [[ $OS_RELEASE == "/etc/os-release" ]]; then
    if command -v omarchy >/dev/null 2>&1 || [[ -d "$HOME/.local/share/omarchy" ]]; then
      printf 'omarchy'
      return
    fi
  fi

  local id="" id_like="" line tok
  if [[ -r $OS_RELEASE ]]; then
    while IFS= read -r line || [[ -n $line ]]; do
      case "$line" in
        ID=*) id="$(unquote "${line#ID=}")" ;;
        ID_LIKE=*) id_like="$(unquote "${line#ID_LIKE=}")" ;;
      esac
    done <"$OS_RELEASE"
  fi

  for tok in "${id,,}" ${id_like,,}; do
    case "$tok" in
      omarchy) printf 'omarchy'; return ;;
      nixos) printf 'nixos'; return ;;
      arch|archlinux|cachyos|endeavouros|manjaro|garuda|artix|steamos) printf 'arch'; return ;;
      fedora|nobara|ultramarine|rhel|centos|rocky|almalinux) printf 'fedora'; return ;;
      debian|ubuntu|pop|linuxmint|elementary|zorin|kali|raspbian) printf 'debian'; return ;;
      opensuse|opensuse-tumbleweed|opensuse-leap|suse|sles) printf 'opensuse'; return ;;
    esac
  done

  # Fallback to probing installed package managers.
  if [[ $OS_RELEASE == "/etc/os-release" ]]; then
    if command -v pacman >/dev/null 2>&1; then printf 'arch'; return; fi
    if command -v dnf >/dev/null 2>&1 || command -v dnf5 >/dev/null 2>&1; then printf 'fedora'; return; fi
    if command -v apt-get >/dev/null 2>&1; then printf 'debian'; return; fi
    if command -v zypper >/dev/null 2>&1; then printf 'opensuse'; return; fi
    if command -v nixos-rebuild >/dev/null 2>&1; then printf 'nixos'; return; fi
  fi

  printf 'unknown'
}

pkg_installed() {
  local distro="$1" pkg="$2"
  if [[ -n ${ORIGAMI_INSTALLED_PKGS+x} ]]; then
    local p
    for p in $ORIGAMI_INSTALLED_PKGS; do
      [[ $p == "$pkg" ]] && return 0
    done
    return 1
  fi
  case "$distro" in
    omarchy|arch)
      pacman -Q -- "$pkg" >/dev/null 2>&1
      ;;
    fedora|opensuse)
      rpm -q -- "$pkg" >/dev/null 2>&1
      ;;
    debian)
      local status
      status="$(dpkg-query -W -f='${Status}' -- "$pkg" 2>/dev/null || true)"
      [[ $status == *"install ok installed"* ]]
      ;;
    *)
      return 1
      ;;
  esac
}

filter_missing_pkgs() {
  local distro="$1"
  shift
  local pkg
  MISSING_PKGS=()
  for pkg in "$@"; do
    if ! pkg_installed "$distro" "$pkg"; then
      MISSING_PKGS+=("$pkg")
    fi
  done
}

sudo_prefix() {
  if ((EUID == 0)); then
    SUDO=()
  else
    SUDO=(sudo)
  fi
}

install_missing_pkgs() {
  local distro="$1"
  shift
  filter_missing_pkgs "$distro" "$@"
  if ((${#MISSING_PKGS[@]} == 0)); then
    say "All required packages for $distro are already installed."
    return 0
  fi

  say "Missing packages for $distro: ${MISSING_PKGS[*]}"
  sudo_prefix

  case "$distro" in
    omarchy)
      if command -v omarchy-pkg-add >/dev/null 2>&1 && ((ASSUME_YES == 0)); then
        run_cmd omarchy-pkg-add "${MISSING_PKGS[@]}"
      else
        local flags=(-S --needed)
        if ((ASSUME_YES)); then flags+=(--noconfirm); fi
        run_cmd "${SUDO[@]}" pacman "${flags[@]}" -- "${MISSING_PKGS[@]}"
      fi
      ;;
    arch)
      local flags=(-S --needed)
      if ((ASSUME_YES)); then flags+=(--noconfirm); fi
      run_cmd "${SUDO[@]}" pacman "${flags[@]}" -- "${MISSING_PKGS[@]}"
      ;;
    fedora)
      local dnf_bin="dnf"
      if ! command -v dnf >/dev/null 2>&1 && command -v dnf5 >/dev/null 2>&1; then
        dnf_bin="dnf5"
      fi
      local flags=(install)
      if ((ASSUME_YES)); then flags+=(-y); fi
      run_cmd "${SUDO[@]}" "$dnf_bin" "${flags[@]}" -- "${MISSING_PKGS[@]}"
      ;;
    debian)
      local flags=(install)
      if ((ASSUME_YES)); then flags+=(-y); fi
      run_cmd "${SUDO[@]}" apt-get update
      run_cmd "${SUDO[@]}" apt-get "${flags[@]}" -- "${MISSING_PKGS[@]}"
      ;;
    opensuse)
      local flags=()
      if ((ASSUME_YES)); then flags+=(--non-interactive); fi
      run_cmd "${SUDO[@]}" zypper "${flags[@]}" install -- "${MISSING_PKGS[@]}"
      ;;
    *)
      die "Unsupported distro for automatic package installation: $distro"
      ;;
  esac
}

WORK_DIR=""
cleanup() {
  if [[ -n $WORK_DIR && -d $WORK_DIR ]]; then
    rm -rf "$WORK_DIR"
  fi
}
trap cleanup EXIT

ensure_source_dir() {
  if [[ -n $CHECKOUT ]]; then
    SOURCE_DIR="$CHECKOUT"
    return 0
  fi
  if ((DRY_RUN)); then
    SOURCE_DIR="<temp-dir>/Origami"
    run_cmd git clone --depth 1 "$REPO_URL.git" "$SOURCE_DIR"
    return 0
  fi
  WORK_DIR="$(mktemp -d "${TMPDIR:-/tmp}/origami-install.XXXXXX")"
  SOURCE_DIR="$WORK_DIR/Origami"
  say "Cloning Origami into $SOURCE_DIR..."
  git clone --depth 1 "$REPO_URL.git" "$SOURCE_DIR"
}

build_and_install_cmake() {
  local src="$1"
  local build_dir
  if ((DRY_RUN)); then
    build_dir="<temp-dir>/build"
  else
    [[ -n $WORK_DIR ]] || WORK_DIR="$(mktemp -d "${TMPDIR:-/tmp}/origami-install.XXXXXX")"
    build_dir="$WORK_DIR/build"
  fi

  local cmake_args=(
    -S "$src"
    -B "$build_dir"
    -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_INSTALL_PREFIX="$PREFIX"
    -DORIGAMI_SHIP_LIQUID_SOURCE=ON
  )
  run_cmd cmake "${cmake_args[@]}"
  run_cmd cmake --build "$build_dir" -j"$(nproc 2>/dev/null || echo 4)"
  if [[ -w $PREFIX ]] || [[ ! -e $PREFIX && -w "$(dirname "$PREFIX")" ]]; then
    run_cmd cmake --install "$build_dir"
  else
    sudo_prefix
    run_cmd "${SUDO[@]}" cmake --install "$build_dir"
  fi
  if ((DRY_RUN == 0)) && [[ -d "$src/.git" ]]; then
    local sha state_dir
    sha="$(git -C "$src" rev-parse HEAD 2>/dev/null || true)"
    state_dir="${XDG_STATE_HOME:-$HOME/.local/state}/origami"
    if [[ -n $sha ]]; then
      mkdir -p "$state_dir"
      printf '%s\n' "$sha" >"$state_dir/installed.commit"
    fi
  fi
}

install_arch_prebuilt() {
  local pkgs=(qt6-base qt6-svg qt6-wayland layer-shell-qt curl dbus zstd)
  if has_hyprland; then
    pkgs+=(gcc make)
  fi
  install_missing_pkgs arch "${pkgs[@]}"

  if ((DRY_RUN)); then
    say "Method: prebuilt x86_64 release tarball -> $PREFIX"
    run_cmd curl -fsSL "$RELEASES_URL/origami-x86_64.tar.zst" -o "<temp-dir>/origami.tar.zst"
    run_cmd curl -fsSL "$RELEASES_URL/origami-x86_64.tar.zst.sha256" -o "<temp-dir>/origami.sha256"
    say "[dry-run] Verify SHA-256 and install files into $PREFIX"
    if has_hyprland; then
      run_cmd "$PREFIX/bin/origamid" liquid rebuild
    fi
    return 0
  fi

  WORK_DIR="$(mktemp -d "${TMPDIR:-/tmp}/origami-install.XXXXXX")"
  say "Fetching Origami's latest prebuilt release for Arch (x86_64)..."
  if ! curl -fsSL --retry 2 -o "$WORK_DIR/origami.tar.zst" "$RELEASES_URL/origami-x86_64.tar.zst" ||
     ! curl -fsSL --retry 2 -o "$WORK_DIR/origami.sha256" "$RELEASES_URL/origami-x86_64.tar.zst.sha256"; then
    warn "Could not fetch the prebuilt release; falling back to building from source."
    return 1
  fi

  local want got
  want="$(cut -d' ' -f1 "$WORK_DIR/origami.sha256")"
  got="$(sha256sum "$WORK_DIR/origami.tar.zst" | cut -d' ' -f1)"
  if [[ -z $want || $want != "$got" ]]; then
    warn "Release checksum did not match; falling back to building from source."
    return 1
  fi

  mkdir "$WORK_DIR/root"
  if ! tar -C "$WORK_DIR/root" -I zstd -xf "$WORK_DIR/origami.tar.zst"; then
    warn "Could not unpack the prebuilt release; falling back to building from source."
    return 1
  fi

  if (cd "$WORK_DIR/root" && find . -mindepth 1 ! -path './usr' ! -path './usr/*' | grep -q .) ||
     find "$WORK_DIR/root" -type l | grep -q . ||
     [[ ! -s "$WORK_DIR/root/usr/bin/origami" || ! -s "$WORK_DIR/root/usr/bin/origamid" ]]; then
    warn "Prebuilt archive layout was unexpected; falling back to building from source."
    return 1
  fi

  local service="$WORK_DIR/root/usr/share/dbus-1/services/io.github.shaddickdev.Origami.service"
  if [[ -f $service ]]; then
    sed -i "s|^Exec=/usr/bin/|Exec=$PREFIX/bin/|" "$service"
  fi

  local f
  while IFS= read -r f; do
    f="${f#./}"
    install -Dm "$(stat -c %a "$WORK_DIR/root/usr/$f")" "$WORK_DIR/root/usr/$f" "$PREFIX/$f"
  done < <(cd "$WORK_DIR/root/usr" && find . -type f)

  if has_hyprland && pkg-config --exists hyprland 2>/dev/null; then
    say "Building Origami Liquid for this Hyprland..."
    "$PREFIX/bin/origamid" liquid rebuild >/dev/null || warn "Origami Liquid could not be built; liquid glass falls back to frost."
  fi
  return 0
}

install_omarchy() {
  if ((USE_PACKAGE)); then
    install_arch_package
    return
  fi
  if ((FROM_SOURCE)); then
    install_arch_source omarchy
    return
  fi
  say "Method: Omarchy plugin (Omagami) — no build dependencies needed"
  run_cmd omarchy plugin add "$REPO_URL" --enable
}

install_arch_package() {
  local pkgs=(base-devel)
  [[ -z $CHECKOUT ]] && pkgs+=(git)
  install_missing_pkgs arch "${pkgs[@]}"
  ensure_source_dir
  local flags=(-si)
  ((ASSUME_YES)) && flags+=(--noconfirm)
  if [[ -n $CHECKOUT ]]; then
    say "Method: Arch PKGBUILD from local checkout"
    if ((DRY_RUN)); then
      say "[dry-run] (cd $SOURCE_DIR/packaging/arch && ORIGAMI_SOURCE=file://$SOURCE_DIR ORIGAMI_REF=branch=main makepkg ${flags[*]})"
    else
      (cd "$SOURCE_DIR/packaging/arch" && ORIGAMI_SOURCE="file://$SOURCE_DIR" ORIGAMI_REF="branch=$(git -C "$SOURCE_DIR" rev-parse --abbrev-ref HEAD)" makepkg "${flags[@]}")
    fi
  else
    say "Method: Arch PKGBUILD"
    if ((DRY_RUN)); then
      say "[dry-run] (cd $SOURCE_DIR/packaging/arch && makepkg ${flags[*]})"
    else
      (cd "$SOURCE_DIR/packaging/arch" && makepkg "${flags[@]}")
    fi
  fi
}

install_arch_source() {
  local distro="$1"
  local pkgs=(base-devel cmake pkgconf qt6-base qt6-svg qt6-wayland layer-shell-qt curl dbus)
  [[ -z $CHECKOUT ]] && pkgs+=(git)
  has_cargo || pkgs+=(rust)
  install_missing_pkgs "$distro" "${pkgs[@]}"
  say "Method: source build (CMake) -> $PREFIX"
  ensure_source_dir
  build_and_install_cmake "$SOURCE_DIR"
}

install_arch() {
  if ((USE_PACKAGE)); then
    install_arch_package
    return
  fi
  if ((FROM_SOURCE == 0)) && [[ $ARCH == "x86_64" ]]; then
    if install_arch_prebuilt; then
      return
    fi
  fi
  install_arch_source arch
}

install_fedora() {
  if ((USE_PACKAGE)); then
    local pkgs=(
      rpm-build rpmdevtools dnf-plugins-core tar gzip
      cmake gcc-c++ cargo rust
      qt6-qtbase-devel qt6-qtbase-private-devel qt6-qtsvg-devel
      layer-shell-qt-devel wayland-devel dbus-daemon
      dejavu-sans-fonts desktop-file-utils
    )
    [[ -z $CHECKOUT ]] && pkgs+=(git)
    install_missing_pkgs fedora "${pkgs[@]}"
    say "Method: Fedora RPM (packaging/fedora/origami.spec)"
    ensure_source_dir
    if ((DRY_RUN)); then
      say "[dry-run] rpmdev-setuptree && tar ... && rpmbuild -ba packaging/fedora/origami.spec && sudo dnf install ~/rpmbuild/RPMS/$ARCH/origami-*.rpm"
      return
    fi
    local version
    version="$(sed -n 's/^Version: *//p' "$SOURCE_DIR/packaging/fedora/origami.spec")"
    rpmdev-setuptree
    tar -C "$SOURCE_DIR" --exclude=.git --transform "s|^\.|Origami-$version|" -czf "$HOME/rpmbuild/SOURCES/origami-$version.tar.gz" .
    rpmbuild -ba "$SOURCE_DIR/packaging/fedora/origami.spec"
    sudo_prefix
    local dnf_bin="dnf"
    if ! command -v dnf >/dev/null 2>&1 && command -v dnf5 >/dev/null 2>&1; then
      dnf_bin="dnf5"
    fi
    local flags=(install)
    ((ASSUME_YES)) && flags+=(-y)
    local rpm_file
    rpm_file="$(find "$HOME/rpmbuild/RPMS" -name "origami-${version}-*.rpm" ! -name '*-debug*' | head -n 1)"
    [[ -n $rpm_file ]] || die "Built RPM was not found under $HOME/rpmbuild/RPMS"
    run_cmd "${SUDO[@]}" "$dnf_bin" "${flags[@]}" "$rpm_file"
    return
  fi

  local pkgs=(
    cmake gcc-c++
    qt6-qtbase-devel qt6-qtbase-private-devel qt6-qtsvg-devel qt6-qtwayland
    layer-shell-qt-devel wayland-devel curl dbus-daemon
  )
  [[ -z $CHECKOUT ]] && pkgs+=(git)
  has_cargo || pkgs+=(cargo rust)
  install_missing_pkgs fedora "${pkgs[@]}"
  say "Method: source build (CMake) -> $PREFIX"
  ensure_source_dir
  build_and_install_cmake "$SOURCE_DIR"
}

install_debian() {
  local pkgs=(
    build-essential cmake pkg-config curl dbus
    qt6-base-dev qt6-svg-dev qt6-wayland
    liblayershellqtinterface-dev libwayland-dev
  )
  [[ -z $CHECKOUT ]] && pkgs+=(git)
  has_cargo || pkgs+=(cargo rustc)
  install_missing_pkgs debian "${pkgs[@]}"
  say "Method: source build (CMake) -> $PREFIX"
  ensure_source_dir
  build_and_install_cmake "$SOURCE_DIR"
}

install_opensuse() {
  local pkgs=(
    gcc-c++ make cmake pkg-config curl dbus-1
    qt6-base-devel qt6-svg-devel qt6-wayland
    layer-shell-qt6-devel wayland-devel
  )
  [[ -z $CHECKOUT ]] && pkgs+=(git)
  has_cargo || pkgs+=(cargo rust)
  install_missing_pkgs opensuse "${pkgs[@]}"
  say "Method: source build (CMake) -> $PREFIX"
  ensure_source_dir
  build_and_install_cmake "$SOURCE_DIR"
}

install_nixos() {
  local target="github:ShaddickDev/Origami#origami"
  [[ -n $CHECKOUT ]] && target="$CHECKOUT#origami"
  say "Method: Nix flake ($target) — no imperative system packages needed"
  run_cmd nix --extra-experimental-features "nix-command flakes" profile install "$target"
}

main() {
  local distro
  distro="$(detect_distro)"
  say "Detected distro: $distro ($ARCH)"

  case "$distro" in
    omarchy) install_omarchy ;;
    arch) install_arch ;;
    fedora) install_fedora ;;
    debian) install_debian ;;
    opensuse) install_opensuse ;;
    nixos) install_nixos ;;
    *)
      cat >&2 <<EOF
error: could not detect a supported distribution from $OS_RELEASE.

Install the build dependencies for your distro (CMake, C++20 compiler, Rust/Cargo,
Qt 6 Core/Gui/Widgets/Network/Svg/DBus/OpenGL/Wayland, layer-shell-qt, curl, dbus)
and build from source following docs/development.md.
EOF
      exit 1
      ;;
  esac

  if ((DRY_RUN == 0)) && [[ $distro != "omarchy" && $distro != "nixos" && $USE_PACKAGE == 0 ]]; then
    say ""
    say "Origami is installed in $PREFIX."
    case ":$PATH:" in
      *":$PREFIX/bin:"*) ;;
      *) say "Note: add $PREFIX/bin to your PATH to run origami and origamid from a shell." ;;
    esac
  fi
}

main

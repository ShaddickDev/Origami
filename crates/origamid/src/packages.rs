//! Distro and package manager detection for in-app dependency queries and
//! installs (Matugen for wallpaper colours, and custom shell dependencies).
//!
//! Instead of assuming Arch (`pacman`), Origami reads `/etc/os-release` and
//! checks which native package manager is present so each distro only queries
//! and installs packages through its own tooling with its own package names.

use std::collections::{BTreeSet, HashSet};
use std::env;
use std::fs;
use std::path::PathBuf;
use std::process::{Command, Stdio};

use crate::desktop::find_in_path;
use crate::error::{fail, Error, Result};

/// The host's native package manager.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum PackageManager {
    Pacman,
    Dnf,
    Apt,
    Zypper,
    Nix,
}

impl PackageManager {
    /// Short distro-family key used in recipes (`needs_by_distro`).
    pub fn distro_key(self) -> &'static str {
        match self {
            PackageManager::Pacman => "arch",
            PackageManager::Dnf => "fedora",
            PackageManager::Apt => "debian",
            PackageManager::Zypper => "opensuse",
            PackageManager::Nix => "nix",
        }
    }

    /// Human-readable command name.
    pub fn name(self) -> &'static str {
        match self {
            PackageManager::Pacman => "pacman",
            PackageManager::Dnf => "dnf",
            PackageManager::Apt => "apt-get",
            PackageManager::Zypper => "zypper",
            PackageManager::Nix => "nix",
        }
    }

    /// Parses `/etc/os-release` text to identify the distro's native package
    /// manager family.
    pub fn from_os_release(text: &str) -> Option<PackageManager> {
        let mut id = String::new();
        let mut id_like = String::new();
        for line in text.lines() {
            let line = line.trim();
            if let Some(rest) = line.strip_prefix("ID=") {
                id = unquote(rest).to_ascii_lowercase();
            } else if let Some(rest) = line.strip_prefix("ID_LIKE=") {
                id_like = unquote(rest).to_ascii_lowercase();
            }
        }
        let tokens = std::iter::once(id.as_str()).chain(id_like.split_whitespace());
        for tok in tokens {
            match tok {
                "nixos" => return Some(PackageManager::Nix),
                "omarchy" | "arch" | "archlinux" | "cachyos" | "endeavouros" | "manjaro"
                | "garuda" | "artix" | "steamos" => return Some(PackageManager::Pacman),
                "fedora" | "nobara" | "ultramarine" | "rhel" | "centos" | "rocky"
                | "almalinux" => return Some(PackageManager::Dnf),
                "debian" | "ubuntu" | "pop" | "linuxmint" | "elementary" | "zorin" | "kali"
                | "raspbian" => return Some(PackageManager::Apt),
                "opensuse" | "opensuse-tumbleweed" | "opensuse-leap" | "suse" | "sles" => {
                    return Some(PackageManager::Zypper)
                }
                _ => {}
            }
        }
        None
    }

    fn from_override(val: &str) -> Option<PackageManager> {
        match val.trim().to_ascii_lowercase().as_str() {
            "pacman" | "arch" | "omarchy" => Some(PackageManager::Pacman),
            "dnf" | "dnf5" | "fedora" => Some(PackageManager::Dnf),
            "apt" | "apt-get" | "debian" | "ubuntu" => Some(PackageManager::Apt),
            "zypper" | "opensuse" | "suse" => Some(PackageManager::Zypper),
            "nix" | "nixos" => Some(PackageManager::Nix),
            _ => None,
        }
    }

    /// Detects the host's native package manager using `ORIGAMI_PKG_MANAGER`
    /// (for tests), `/etc/os-release` (or `ORIGAMI_OS_RELEASE`), and PATH
    /// probing as a fallback.
    pub fn detect() -> Option<PackageManager> {
        if let Ok(v) = env::var("ORIGAMI_PKG_MANAGER") {
            if !v.trim().is_empty() {
                return Self::from_override(&v);
            }
        }
        let os_release_path = env::var_os("ORIGAMI_OS_RELEASE")
            .map(PathBuf::from)
            .unwrap_or_else(|| PathBuf::from("/etc/os-release"));
        if let Ok(text) = fs::read_to_string(&os_release_path) {
            if let Some(pm) = Self::from_os_release(&text) {
                // NixOS has no imperative binary required; for others confirm
                // the manager exists, otherwise fall through to PATH probing.
                if pm == PackageManager::Nix || pm.binary().is_some() {
                    return Some(pm);
                }
            }
        }
        // Fallback: probe PATH in order of common Wayland desktop distros.
        if find_in_path("pacman").is_some() {
            Some(PackageManager::Pacman)
        } else if find_in_path("dnf").is_some() || find_in_path("dnf5").is_some() {
            Some(PackageManager::Dnf)
        } else if find_in_path("apt-get").is_some() {
            Some(PackageManager::Apt)
        } else if find_in_path("zypper").is_some() {
            Some(PackageManager::Zypper)
        } else if find_in_path("nixos-rebuild").is_some() {
            Some(PackageManager::Nix)
        } else {
            None
        }
    }

    /// Finds the executable path for this package manager.
    pub fn binary(self) -> Option<PathBuf> {
        match self {
            PackageManager::Pacman => find_in_path("pacman"),
            PackageManager::Dnf => find_in_path("dnf").or_else(|| find_in_path("dnf5")),
            PackageManager::Apt => find_in_path("apt-get"),
            PackageManager::Zypper => find_in_path("zypper"),
            PackageManager::Nix => find_in_path("nix"),
        }
    }
}

fn unquote(s: &str) -> &str {
    s.trim()
        .strip_prefix('"')
        .and_then(|x| x.strip_suffix('"'))
        .or_else(|| {
            s.trim()
                .strip_prefix('\'')
                .and_then(|x| x.strip_suffix('\''))
        })
        .unwrap_or_else(|| s.trim())
}

/// Maps a canonical (Arch-style) package name from a recipe to the native
/// package name on the target package manager.
pub fn map_package(pm: PackageManager, name: &str) -> String {
    let mapped = match pm {
        PackageManager::Pacman | PackageManager::Nix => name,
        PackageManager::Dnf => match name {
            "qt6-base" => "qt6-qtbase-devel",
            "qt6-svg" => "qt6-qtsvg-devel",
            "qt6-declarative" => "qt6-qtdeclarative-devel",
            "qt6-websockets" => "qt6-qtwebsockets-devel",
            "qt6-5compat" => "qt6-qt5compat-devel",
            "qt6-wayland" => "qt6-qtwayland",
            "qt6-connectivity" => "qt6-qtconnectivity-devel",
            "layer-shell-qt" => "layer-shell-qt-devel",
            "libpulse" => "pulseaudio-libs-devel",
            "bluez-utils" => "bluez",
            "dbus" => "dbus-daemon",
            "python" => "python3",
            other => other,
        },
        PackageManager::Apt => match name {
            "qt6-base" => "qt6-base-dev",
            "qt6-svg" => "qt6-svg-dev",
            "qt6-declarative" => "qt6-declarative-dev",
            "qt6-websockets" => "libqt6websockets6-dev",
            "qt6-5compat" => "libqt6core5compat6-dev",
            "qt6-wayland" => "qt6-wayland",
            "qt6-connectivity" => "qt6-connectivity-dev",
            "layer-shell-qt" => "liblayershellqtinterface-dev",
            "libpulse" => "libpulse-dev",
            "bluez-utils" => "bluez",
            "python" => "python3",
            other => other,
        },
        PackageManager::Zypper => match name {
            "qt6-base" => "qt6-base-devel",
            "qt6-svg" => "qt6-svg-devel",
            "qt6-declarative" => "qt6-declarative-devel",
            "qt6-websockets" => "qt6-websockets-devel",
            "qt6-5compat" => "qt6-qt5compat-devel",
            "qt6-wayland" => "qt6-wayland",
            "qt6-connectivity" => "qt6-connectivity-devel",
            "layer-shell-qt" => "layer-shell-qt6-devel",
            "libpulse" => "libpulse-devel",
            "bluez-utils" => "bluez",
            "dbus" => "dbus-1",
            "python" => "python3",
            other => other,
        },
    };
    mapped.to_string()
}

/// Maps a list of canonical package names for `pm`, deduplicating while
/// preserving order.
pub fn map_packages(pm: PackageManager, names: &[String]) -> Vec<String> {
    let mut seen = HashSet::new();
    let mut out = Vec::with_capacity(names.len());
    for n in names {
        let mapped = map_package(pm, n);
        if seen.insert(mapped.clone()) {
            out.push(mapped);
        }
    }
    out
}

/// Installed packages from `names`, using the host's package manager (or
/// `ORIGAMI_FAKE_PACKAGES` in tests).
pub fn installed_packages(names: &[String]) -> BTreeSet<String> {
    if let Some(fake) = env::var_os("ORIGAMI_FAKE_PACKAGES") {
        let fake = fake.to_string_lossy().into_owned();
        return fake.split_whitespace().map(String::from).collect();
    }
    let Some(pm) = PackageManager::detect() else {
        return BTreeSet::new();
    };
    match pm {
        PackageManager::Pacman => {
            let Some(pacman) = pm.binary() else {
                return BTreeSet::new();
            };
            names
                .iter()
                .filter(|n| {
                    Command::new(&pacman)
                        .args(["-Q", "--", n])
                        .stdout(Stdio::null())
                        .stderr(Stdio::null())
                        .status()
                        .is_ok_and(|s| s.success())
                })
                .cloned()
                .collect()
        }
        PackageManager::Dnf | PackageManager::Zypper => {
            let Some(rpm) = find_in_path("rpm") else {
                return BTreeSet::new();
            };
            names
                .iter()
                .filter(|n| {
                    Command::new(&rpm)
                        .args(["-q", "--", n])
                        .stdout(Stdio::null())
                        .stderr(Stdio::null())
                        .status()
                        .is_ok_and(|s| s.success())
                })
                .cloned()
                .collect()
        }
        PackageManager::Apt => {
            let Some(dpkg) = find_in_path("dpkg-query") else {
                return BTreeSet::new();
            };
            names
                .iter()
                .filter(|n| {
                    Command::new(&dpkg)
                        .args(["-W", "-f=${Status}", "--", n])
                        .stderr(Stdio::null())
                        .output()
                        .is_ok_and(|o| {
                            o.status.success()
                                && String::from_utf8_lossy(&o.stdout)
                                    .contains("install ok installed")
                        })
                })
                .cloned()
                .collect()
        }
        PackageManager::Nix => names
            .iter()
            .filter(|n| find_in_path(n).is_some())
            .cloned()
            .collect(),
    }
}

/// Packages installed only as dependencies that nothing needs any more.
/// Returns `None` when the package manager cannot report orphans (or in tests).
pub fn unneeded_packages() -> Option<BTreeSet<String>> {
    if env::var_os("ORIGAMI_FAKE_PACKAGES").is_some() {
        return None;
    }
    let pm = PackageManager::detect()?;
    match pm {
        PackageManager::Pacman => {
            let pacman = pm.binary()?;
            let out = Command::new(pacman)
                .args(["-Qdtq"])
                .stderr(Stdio::null())
                .output()
                .ok()?;
            // pacman -Qdtq exits 1 when there are none.
            Some(
                String::from_utf8_lossy(&out.stdout)
                    .lines()
                    .filter(|l| !l.is_empty())
                    .map(String::from)
                    .collect(),
            )
        }
        PackageManager::Dnf => {
            let dnf = pm.binary()?;
            let out = Command::new(dnf)
                .args(["repoquery", "--unneeded", "--qf", "%{name}"])
                .stderr(Stdio::null())
                .output()
                .ok()?;
            if !out.status.success() {
                return None;
            }
            Some(
                String::from_utf8_lossy(&out.stdout)
                    .lines()
                    .filter(|l| !l.is_empty())
                    .map(String::from)
                    .collect(),
            )
        }
        PackageManager::Apt | PackageManager::Zypper | PackageManager::Nix => None,
    }
}

/// Builds the non-interactive install argument list for `pm`.
pub fn install_args(pm: PackageManager, packages: &[&str]) -> Option<Vec<String>> {
    let mut args: Vec<String> = match pm {
        PackageManager::Pacman => vec![
            "-S".into(),
            "--needed".into(),
            "--noconfirm".into(),
            "--".into(),
        ],
        PackageManager::Dnf => vec!["install".into(), "-y".into(), "--".into()],
        PackageManager::Apt => vec!["install".into(), "-y".into(), "--".into()],
        PackageManager::Zypper => vec![
            "--non-interactive".into(),
            "install".into(),
            "--".into(),
        ],
        PackageManager::Nix => return None,
    };
    args.extend(packages.iter().map(|p| map_package(pm, p)));
    Some(args)
}

/// Builds the non-interactive remove argument list for `pm`.
pub fn remove_args(pm: PackageManager, packages: &[&str]) -> Option<Vec<String>> {
    let mut args: Vec<String> = match pm {
        PackageManager::Pacman => vec!["-Rs".into(), "--noconfirm".into(), "--".into()],
        PackageManager::Dnf => vec!["remove".into(), "-y".into(), "--".into()],
        PackageManager::Apt => vec!["remove".into(), "-y".into(), "--".into()],
        PackageManager::Zypper => vec![
            "--non-interactive".into(),
            "remove".into(),
            "--".into(),
        ],
        PackageManager::Nix => return None,
    };
    args.extend(packages.iter().map(|p| map_package(pm, p)));
    Some(args)
}

/// Installs packages non-interactively via `pkexec` using the detected package
/// manager.
pub fn install_with_pkexec(packages: &[&str], label: &str) -> Result<()> {
    let pm = PackageManager::detect()
        .ok_or_else(|| Error(format!("installing {label} needs a supported package manager")))?;
    if pm == PackageManager::Nix {
        return fail(format!(
            "on NixOS, add {} to your system configuration to install {label}",
            packages.join(", ")
        ));
    }
    let pkexec = find_in_path("pkexec")
        .ok_or_else(|| Error(format!("installing {label} needs pkexec")))?;
    let bin = pm
        .binary()
        .ok_or_else(|| Error(format!("installing {label} needs {}", pm.name())))?;
    let args = install_args(pm, packages)
        .ok_or_else(|| Error(format!("cannot install {label} with {}", pm.name())))?;
    let out = Command::new(pkexec)
        .arg(&bin)
        .args(&args)
        .stdin(Stdio::null())
        .output()
        .map_err(|e| Error(format!("could not run pkexec {} for {label}: {e}", pm.name())))?;
    if !out.status.success() {
        let err = String::from_utf8_lossy(&out.stderr).trim().to_string();
        return fail(if err.is_empty() {
            format!("could not install {label} automatically")
        } else {
            format!("could not install {label}: {err}")
        });
    }
    Ok(())
}

/// Removes packages non-interactively via `pkexec` using the detected package
/// manager.
pub fn remove_with_pkexec(packages: &[&str], label: &str) -> Result<()> {
    let pm = PackageManager::detect()
        .ok_or_else(|| Error(format!("removing {label} needs a supported package manager")))?;
    if pm == PackageManager::Nix {
        return fail(format!(
            "on NixOS, remove {} from your system configuration",
            packages.join(", ")
        ));
    }
    let pkexec =
        find_in_path("pkexec").ok_or_else(|| Error(format!("removing {label} needs pkexec")))?;
    let bin = pm
        .binary()
        .ok_or_else(|| Error(format!("removing {label} needs {}", pm.name())))?;
    let args = remove_args(pm, packages)
        .ok_or_else(|| Error(format!("cannot remove {label} with {}", pm.name())))?;
    let out = Command::new(pkexec)
        .arg(&bin)
        .args(&args)
        .stdin(Stdio::null())
        .output()
        .map_err(|e| Error(format!("could not run pkexec {} to remove {label}: {e}", pm.name())))?;
    if !out.status.success() {
        let err = String::from_utf8_lossy(&out.stderr).trim().to_string();
        return fail(if err.is_empty() {
            format!("could not remove {label}")
        } else {
            format!("could not remove {label}: {err}")
        });
    }
    Ok(())
}

/// Human-readable command hint for removing a package on the current distro.
pub fn remove_hint(pkg: &str) -> String {
    match PackageManager::detect() {
        Some(PackageManager::Pacman) => format!("`sudo pacman -Rns {pkg}` removes it"),
        Some(PackageManager::Dnf) => {
            format!("`sudo dnf remove {}` removes it", map_package(PackageManager::Dnf, pkg))
        }
        Some(PackageManager::Apt) => {
            format!("`sudo apt remove {}` removes it", map_package(PackageManager::Apt, pkg))
        }
        Some(PackageManager::Zypper) => {
            format!(
                "`sudo zypper remove {}` removes it",
                map_package(PackageManager::Zypper, pkg)
            )
        }
        Some(PackageManager::Nix) => {
            format!("remove `{pkg}` from your Nix configuration")
        }
        None => format!("remove `{pkg}` with your package manager"),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_os_release_for_supported_distros() {
        assert_eq!(
            PackageManager::from_os_release("ID=omarchy\nID_LIKE=arch\n"),
            Some(PackageManager::Pacman)
        );
        assert_eq!(
            PackageManager::from_os_release("NAME=\"Arch Linux\"\nID=arch\n"),
            Some(PackageManager::Pacman)
        );
        assert_eq!(
            PackageManager::from_os_release("ID=cachyos\nID_LIKE=arch\n"),
            Some(PackageManager::Pacman)
        );
        assert_eq!(
            PackageManager::from_os_release("NAME=\"Fedora Linux\"\nID=fedora\n"),
            Some(PackageManager::Dnf)
        );
        assert_eq!(
            PackageManager::from_os_release("ID=ubuntu\nID_LIKE=debian\n"),
            Some(PackageManager::Apt)
        );
        assert_eq!(
            PackageManager::from_os_release("ID=\"opensuse-tumbleweed\"\nID_LIKE=\"opensuse suse\"\n"),
            Some(PackageManager::Zypper)
        );
        assert_eq!(
            PackageManager::from_os_release("ID=nixos\n"),
            Some(PackageManager::Nix)
        );
        assert_eq!(PackageManager::from_os_release("ID=mysteryos\n"), None);
    }

    #[test]
    fn maps_and_deduplicates_packages_per_distro() {
        let arch = vec![
            "qt6-base".into(),
            "bluez".into(),
            "bluez-utils".into(),
            "python".into(),
        ];
        assert_eq!(
            map_packages(PackageManager::Pacman, &arch),
            vec!["qt6-base", "bluez", "bluez-utils", "python"]
        );
        assert_eq!(
            map_packages(PackageManager::Dnf, &arch),
            vec!["qt6-qtbase-devel", "bluez", "python3"]
        );
        assert_eq!(
            map_packages(PackageManager::Apt, &arch),
            vec!["qt6-base-dev", "bluez", "python3"]
        );
        assert_eq!(
            map_packages(PackageManager::Zypper, &arch),
            vec!["qt6-base-devel", "bluez", "python3"]
        );
    }

    #[test]
    fn builds_install_and_remove_args() {
        assert_eq!(
            install_args(PackageManager::Pacman, &["matugen"]).unwrap(),
            vec!["-S", "--needed", "--noconfirm", "--", "matugen"]
        );
        assert_eq!(
            install_args(PackageManager::Dnf, &["matugen"]).unwrap(),
            vec!["install", "-y", "--", "matugen"]
        );
        assert_eq!(
            install_args(PackageManager::Apt, &["matugen"]).unwrap(),
            vec!["install", "-y", "--", "matugen"]
        );
        assert_eq!(
            install_args(PackageManager::Zypper, &["matugen"]).unwrap(),
            vec!["--non-interactive", "install", "--", "matugen"]
        );
        assert!(install_args(PackageManager::Nix, &["matugen"]).is_none());

        assert_eq!(
            remove_args(PackageManager::Dnf, &["matugen"]).unwrap(),
            vec!["remove", "-y", "--", "matugen"]
        );
        assert!(remove_args(PackageManager::Nix, &["matugen"]).is_none());
    }
}

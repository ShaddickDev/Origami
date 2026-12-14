//! Distro-aware installer (`install.sh`) and shell package mapping tests.

use std::fs;
use std::path::PathBuf;
use std::process::Command;

fn repo_root() -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR"))
        .parent()
        .unwrap()
        .parent()
        .unwrap()
        .to_path_buf()
}

fn run_installer(os_release: &str, extra_env: &[(&str, &str)], args: &[&str]) -> (bool, String, String) {
    let dir = tempfile::tempdir().unwrap();
    let osr = dir.path().join("os-release");
    fs::write(&osr, os_release).unwrap();

    let mut cmd = Command::new("bash");
    cmd.arg(repo_root().join("install.sh"))
        .arg("--dry-run")
        .args(args)
        .current_dir(repo_root())
        .env("ORIGAMI_OS_RELEASE", &osr)
        .env_remove("ORIGAMI_DISTRO");
    for (k, v) in extra_env {
        cmd.env(k, v);
    }
    let out = cmd.output().unwrap();
    (
        out.status.success(),
        String::from_utf8_lossy(&out.stdout).into_owned(),
        String::from_utf8_lossy(&out.stderr).into_owned(),
    )
}

#[test]
fn installer_detects_omarchy_and_skips_build_deps() {
    let (ok, stdout, stderr) = run_installer("ID=omarchy\nID_LIKE=arch\n", &[], &[]);
    assert!(ok, "stderr: {stderr}");
    assert!(stdout.contains("Detected distro: omarchy"));
    assert!(stdout.contains("omarchy plugin add"));
    assert!(!stdout.contains("pacman"));
    assert!(!stdout.contains("cmake"));
}

#[test]
fn installer_detects_arch_and_only_installs_missing_runtime_pkgs() {
    let (ok, stdout, stderr) = run_installer(
        "NAME=\"Arch Linux\"\nID=arch\n",
        &[
            ("ORIGAMI_ARCH", "x86_64"),
            ("ORIGAMI_HAS_HYPRLAND", "0"),
            ("ORIGAMI_INSTALLED_PKGS", "qt6-base qt6-svg curl dbus"),
        ],
        &[],
    );
    assert!(ok, "stderr: {stderr}");
    assert!(stdout.contains("Detected distro: arch (x86_64)"));
    assert!(stdout.contains("Missing packages for arch: qt6-wayland layer-shell-qt zstd"));
    assert!(!stdout.contains("qt6-base"));
    assert!(!stdout.contains("cmake"));
    assert!(!stdout.contains("rust"));
    assert!(!stdout.contains("liquid rebuild"));
}

#[test]
fn installer_arch_adds_liquid_build_tools_only_when_hyprland_present() {
    let (ok, stdout, stderr) = run_installer(
        "ID=cachyos\nID_LIKE=arch\n",
        &[
            ("ORIGAMI_ARCH", "x86_64"),
            ("ORIGAMI_HAS_HYPRLAND", "1"),
            (
                "ORIGAMI_INSTALLED_PKGS",
                "qt6-base qt6-svg qt6-wayland layer-shell-qt curl dbus zstd",
            ),
        ],
        &[],
    );
    assert!(ok, "stderr: {stderr}");
    assert!(stdout.contains("Missing packages for arch: gcc make"));
    assert!(stdout.contains("liquid rebuild"));
}

#[test]
fn installer_detects_fedora_and_skips_installed_and_cargo() {
    let (ok, stdout, stderr) = run_installer(
        "NAME=\"Fedora Linux\"\nID=fedora\n",
        &[
            ("ORIGAMI_HAS_CARGO", "1"),
            ("ORIGAMI_INSTALLED_PKGS", "cmake gcc-c++ curl dbus-daemon"),
        ],
        &[],
    );
    assert!(ok, "stderr: {stderr}");
    assert!(stdout.contains("Detected distro: fedora"));
    assert!(stdout.contains("qt6-qtbase-devel"));
    assert!(!stdout.contains(" cargo "));
    assert!(!stdout.contains(" rust"));
    assert!(!stdout.contains("pacman"));
    assert!(!stdout.contains("rpm-build"));
}

#[test]
fn installer_detects_debian_and_skips_apt_when_all_present() {
    let (ok, stdout, stderr) = run_installer(
        "ID=ubuntu\nID_LIKE=debian\n",
        &[
            ("ORIGAMI_HAS_CARGO", "1"),
            (
                "ORIGAMI_INSTALLED_PKGS",
                "build-essential cmake pkg-config curl dbus qt6-base-dev qt6-svg-dev qt6-wayland liblayershellqtinterface-dev libwayland-dev",
            ),
        ],
        &[],
    );
    assert!(ok, "stderr: {stderr}");
    assert!(stdout.contains("Detected distro: debian"));
    assert!(stdout.contains("All required packages for debian are already installed."));
    assert!(!stdout.contains("apt-get"));
}

#[test]
fn installer_detects_opensuse() {
    let (ok, stdout, stderr) = run_installer(
        "ID=\"opensuse-tumbleweed\"\nID_LIKE=\"opensuse suse\"\n",
        &[("ORIGAMI_HAS_CARGO", "0"), ("ORIGAMI_INSTALLED_PKGS", "")],
        &[],
    );
    assert!(ok, "stderr: {stderr}");
    assert!(stdout.contains("Detected distro: opensuse"));
    assert!(stdout.contains("zypper"));
    assert!(stdout.contains("layer-shell-qt6-devel"));
}

#[test]
fn installer_detects_nixos_and_uses_flake() {
    let (ok, stdout, stderr) = run_installer("ID=nixos\n", &[], &[]);
    assert!(ok, "stderr: {stderr}");
    assert!(stdout.contains("Detected distro: nixos"));
    assert!(stdout.contains("nix "));
    assert!(stdout.contains("profile install"));
    assert!(!stdout.contains("pacman"));
    assert!(!stdout.contains("cmake"));
}

#[test]
fn installer_rejects_unknown_distro_cleanly() {
    let (ok, _stdout, stderr) = run_installer("ID=unknown-os\n", &[], &[]);
    assert!(!ok);
    assert!(stderr.contains("could not detect a supported distribution"));
}

#[test]
fn shell_recipe_resolves_distro_specific_packages() {
    let dir = tempfile::tempdir().unwrap();
    let recipe_dir = dir.path().join("recipes/sample");
    fs::create_dir_all(&recipe_dir).unwrap();
    fs::write(
        recipe_dir.join("shell.toml"),
        r#"
id = "sample"
name = "Sample"
repo = "https://github.com/example/sample"
commit = "0123456789abcdef0123456789abcdef01234567"
build = "qml"
run = "."
needs = ["qt6-base", "bluez", "bluez-utils", "python"]
"#,
    )
    .unwrap();

    let out = Command::new(env!("CARGO_BIN_EXE_origamid"))
        .args(["shell", "list"])
        .env("HOME", dir.path())
        .env_remove("XDG_CONFIG_HOME")
        .env_remove("XDG_DATA_HOME")
        .env_remove("XDG_STATE_HOME")
        .env_remove("XDG_CACHE_HOME")
        .env("ORIGAMI_SHELLS", dir.path().join("recipes"))
        .env("ORIGAMI_MODULES", dir.path().join("no-modules"))
        .env("ORIGAMI_PKG_MANAGER", "fedora")
        .env("ORIGAMI_FAKE_PACKAGES", "bluez")
        .output()
        .unwrap();
    assert!(
        out.status.success(),
        "{}",
        String::from_utf8_lossy(&out.stderr)
    );
    let json: serde_json::Value = serde_json::from_slice(&out.stdout).unwrap();
    let sample = &json[0];
    let needs: Vec<&str> = sample["needs"]
        .as_array()
        .unwrap()
        .iter()
        .map(|v| v.as_str().unwrap())
        .collect();
    assert_eq!(needs, vec!["qt6-qtbase-devel", "bluez", "python3"]);
    let missing: Vec<&str> = sample["missing"]
        .as_array()
        .unwrap()
        .iter()
        .map(|v| v.as_str().unwrap())
        .collect();
    assert_eq!(missing, vec!["qt6-qtbase-devel", "python3"]);
}

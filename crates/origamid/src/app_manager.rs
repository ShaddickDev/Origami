//! Installed apps and webapps discovery and safe bulk removal processor.
//!
//! Scans user webapps (`~/.local/share/applications/*.desktop` launching via
//! `omarchy-launch-webapp`, `omarchy-webapp-handler`, or browser `--app=`),
//! desktop applications backed by system packages, and Flatpak apps, then
//! executes validated bulk removals in batches.
use crate::error::{fail, Result};
use serde::{Deserialize, Serialize};
use std::{
    collections::{BTreeMap, BTreeSet, HashMap},
    fs,
    path::{Path, PathBuf},
    process::{Command, Stdio},
};

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, Eq)]
pub struct ManagedApp {
    pub id: String,
    pub name: String,
    /// `"webapp"`, `"app"`, or `"flatpak"`.
    pub kind: String,
    /// Webapp stem / system package name / flatpak application id / local stem.
    pub target: String,
    /// URL for webapps, package name for apps, or Flatpak ID.
    pub detail: String,
    pub icon: String,
    pub desktop_path: String,
    pub protected: bool,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct RemoveRequest {
    pub id: String,
    pub kind: String,
    pub target: String,
    #[serde(default)]
    pub desktop_path: String,
}

#[derive(Debug, Clone, Serialize, Deserialize, Default)]
pub struct RemoveReport {
    pub ok: bool,
    pub removed: Vec<String>,
    pub failed: Vec<String>,
    pub summary: String,
}

#[derive(Debug, Default)]
struct DesktopEntry {
    name: String,
    exec: String,
    icon: String,
    comment: String,
    entry_type: String,
    no_display: bool,
    hidden: bool,
}

fn parse_desktop(text: &str) -> DesktopEntry {
    let mut out = DesktopEntry::default();
    let mut in_entry = false;
    for raw in text.lines() {
        let line = raw.trim();
        if line.is_empty() || line.starts_with('#') {
            continue;
        }
        if line.starts_with('[') && line.ends_with(']') {
            in_entry = line == "[Desktop Entry]";
            continue;
        }
        if !in_entry {
            continue;
        }
        let Some((k, v)) = line.split_once('=') else {
            continue;
        };
        let k = k.trim();
        let v = v.trim();
        match k {
            "Name" if out.name.is_empty() => out.name = v.to_string(),
            "Exec" if out.exec.is_empty() => out.exec = v.to_string(),
            "Icon" if out.icon.is_empty() => out.icon = v.to_string(),
            "Comment" if out.comment.is_empty() => out.comment = v.to_string(),
            "Type" => out.entry_type = v.to_string(),
            "NoDisplay" => out.no_display = v.eq_ignore_ascii_case("true"),
            "Hidden" => out.hidden = v.eq_ignore_ascii_case("true"),
            _ => {}
        }
    }
    out
}

fn is_webapp_exec(exec: &str) -> bool {
    exec.contains("omarchy-launch-webapp")
        || exec.contains("omarchy-webapp-handler")
        || exec.contains("--app=")
}

fn extract_url(exec: &str) -> Option<String> {
    for tok in exec.split_whitespace() {
        let cleaned = tok.trim_matches(|c| c == '"' || c == '\'');
        if let Some(rest) = cleaned.strip_prefix("--app=") {
            let u = rest.trim_matches(|c| c == '"' || c == '\'');
            if u.starts_with("http://") || u.starts_with("https://") {
                return Some(u.to_string());
            }
        }
        if cleaned.starts_with("http://") || cleaned.starts_with("https://") {
            return Some(cleaned.to_string());
        }
    }
    None
}

pub fn is_protected_package(pkg: &str) -> bool {
    let p = pkg.trim().to_ascii_lowercase();
    if p.is_empty() {
        return true;
    }
    if p.starts_with("omarchy")
        || p.starts_with("linux")
        || p.starts_with("systemd")
        || p.starts_with("hypr")
        || p.starts_with("qt6-")
    {
        return true;
    }
    matches!(
        p.as_str(),
        "origami"
            | "pacman"
            | "base"
            | "base-devel"
            | "bash"
            | "glibc"
            | "coreutils"
            | "dbus"
            | "dbus-broker"
            | "polkit"
            | "sudo"
            | "uwsm"
            | "wayland"
            | "xorg-xwayland"
            | "quickshell"
            | "quickshell-git"
            | "pipewire"
            | "wireplumber"
            | "networkmanager"
            | "iwd"
            | "bluez"
            | "mesa"
            | "vulkan-icd-loader"
            | "sddm"
    )
}

fn valid_pkg_name(name: &str) -> bool {
    !name.is_empty()
        && name.len() <= 128
        && !name.starts_with('-')
        && name
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || matches!(b, b'@' | b'.' | b'_' | b'+' | b'-'))
}

fn valid_flatpak_id(id: &str) -> bool {
    !id.is_empty()
        && id.len() <= 160
        && !id.starts_with('-')
        && id.matches('.').count() >= 2
        && id
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || matches!(b, b'.' | b'_' | b'-'))
}

fn collect_desktop_files(dir: &Path, out: &mut Vec<PathBuf>) {
    let Ok(rd) = fs::read_dir(dir) else {
        return;
    };
    for entry in rd.flatten() {
        let p = entry.path();
        if p.is_dir() {
            collect_desktop_files(&p, out);
        } else if p.extension().and_then(|e| e.to_str()) == Some("desktop") {
            out.push(p);
        }
    }
}

fn icon_slug(name: &str) -> String {
    let mut slug = String::new();
    let mut prev_dash = false;
    for ch in name.chars() {
        if ch.is_ascii_alphanumeric() {
            slug.push(ch.to_ascii_lowercase());
            prev_dash = false;
        } else if !prev_dash && !slug.is_empty() {
            slug.push('-');
            prev_dash = true;
        }
    }
    slug.trim_end_matches('-').to_string()
}

/// Maps `/usr/share/applications/*.desktop` files to their owning system package
/// in a single fast command invocation.
fn resolve_packages(paths: &[PathBuf]) -> HashMap<PathBuf, String> {
    let mut map = HashMap::new();
    if paths.is_empty() {
        return map;
    }
    if Path::new("/usr/bin/pacman").is_file() {
        let mut cmd = Command::new("pacman");
        cmd.arg("-Qo")
            .stdin(Stdio::null())
            .stderr(Stdio::null());
        for p in paths {
            cmd.arg(p);
        }
        if let Ok(out) = cmd.output() {
            let stdout = String::from_utf8_lossy(&out.stdout);
            for line in stdout.lines() {
                // Format: "/usr/share/applications/foo.desktop is owned by pkgname 1.2.3-1"
                if let Some((path_part, owner_part)) = line.split_once(" is owned by ") {
                    if let Some(pkg) = owner_part.split_whitespace().next() {
                        map.insert(PathBuf::from(path_part.trim()), pkg.to_string());
                    }
                }
            }
        }
    } else if Path::new("/usr/bin/rpm").is_file() {
        let mut cmd = Command::new("rpm");
        cmd.args(["-qf", "--qf", "%{NAME}\n"])
            .stdin(Stdio::null())
            .stderr(Stdio::null());
        for p in paths {
            cmd.arg(p);
        }
        if let Ok(out) = cmd.output() {
            let lines: Vec<&str> = std::str::from_utf8(&out.stdout)
                .unwrap_or("")
                .lines()
                .collect();
            for (p, pkg) in paths.iter().zip(lines.iter()) {
                let pkg = pkg.trim();
                if valid_pkg_name(pkg) && !pkg.contains("not owned") {
                    map.insert(p.clone(), pkg.to_string());
                }
            }
        }
    }
    map
}

fn list_flatpaks() -> Vec<ManagedApp> {
    let Ok(out) = Command::new("flatpak")
        .args(["list", "--app", "--columns=application,name"])
        .stdin(Stdio::null())
        .stderr(Stdio::null())
        .output()
    else {
        return Vec::new();
    };
    if !out.status.success() {
        return Vec::new();
    }
    let mut items = Vec::new();
    for line in String::from_utf8_lossy(&out.stdout).lines() {
        let mut cols = line.split('\t');
        let Some(app_id) = cols.next().map(str::trim).filter(|s| valid_flatpak_id(s)) else {
            continue;
        };
        let name = cols
            .next()
            .map(str::trim)
            .filter(|s| !s.is_empty())
            .unwrap_or(app_id);
        items.push(ManagedApp {
            id: format!("flatpak:{app_id}"),
            name: name.to_string(),
            kind: "flatpak".to_string(),
            target: app_id.to_string(),
            detail: app_id.to_string(),
            icon: app_id.to_string(),
            desktop_path: String::new(),
            protected: false,
        });
    }
    items
}

/// Scans all installed desktop applications, Flatpaks, and Omarchy webapps.
pub fn list_apps(home: &Path) -> Vec<ManagedApp> {
    list_apps_from(
        &home.join(".local/share/applications"),
        Path::new("/usr/share/applications"),
        true,
    )
}

fn list_apps_from(user_dir: &Path, sys_dir: &Path, include_system_tools: bool) -> Vec<ManagedApp> {
    let mut result = Vec::new();
    let mut seen_ids = BTreeSet::new();

    // 1. User webapps and custom local launchers in ~/.local/share/applications
    let mut user_files = Vec::new();
    collect_desktop_files(user_dir, &mut user_files);
    user_files.sort();
    for path in user_files {
        let Ok(text) = fs::read_to_string(&path) else {
            continue;
        };
        let entry = parse_desktop(&text);
        if entry.name.is_empty() || entry.hidden {
            continue;
        }
        let stem = path
            .file_stem()
            .and_then(|s| s.to_str())
            .unwrap_or("")
            .to_string();
        if stem.is_empty() {
            continue;
        }
        if is_webapp_exec(&entry.exec) {
            let id = format!("webapp:{stem}");
            if seen_ids.insert(id.clone()) {
                let detail = extract_url(&entry.exec)
                    .or_else(|| (!entry.comment.is_empty()).then(|| entry.comment.clone()))
                    .unwrap_or_else(|| "Web app".to_string());
                result.push(ManagedApp {
                    id,
                    name: entry.name,
                    kind: "webapp".to_string(),
                    target: stem,
                    detail,
                    icon: entry.icon,
                    desktop_path: path.to_string_lossy().into_owned(),
                    protected: false,
                });
            }
        } else if !entry.no_display && entry.entry_type == "Application" {
            // Skip Origami's own desktop launcher from casual removal
            let is_origami = stem == "origami" || entry.exec.contains("origami");
            let id = format!("local:{stem}");
            if seen_ids.insert(id.clone()) {
                result.push(ManagedApp {
                    id,
                    name: entry.name,
                    kind: "app".to_string(),
                    target: stem,
                    detail: if entry.comment.is_empty() {
                        "Local launcher".to_string()
                    } else {
                        entry.comment
                    },
                    icon: entry.icon,
                    desktop_path: path.to_string_lossy().into_owned(),
                    protected: is_origami,
                });
            }
        }
    }

    // 2. System desktop apps in /usr/share/applications mapped to packages
    if include_system_tools && sys_dir.is_dir() {
        let mut sys_files = Vec::new();
        collect_desktop_files(sys_dir, &mut sys_files);
        sys_files.sort();

        let mut visible_entries: Vec<(PathBuf, DesktopEntry)> = Vec::new();
        for path in sys_files {
            let Ok(text) = fs::read_to_string(&path) else {
                continue;
            };
            let entry = parse_desktop(&text);
            if entry.entry_type != "Application"
                || entry.name.is_empty()
                || entry.no_display
                || entry.hidden
            {
                continue;
            }
            visible_entries.push((path, entry));
        }

        let paths_only: Vec<PathBuf> = visible_entries.iter().map(|(p, _)| p.clone()).collect();
        let owners = resolve_packages(&paths_only);

        // One row per owning package (prefer the entry whose stem matches the package name)
        let mut by_pkg: BTreeMap<String, (PathBuf, DesktopEntry)> = BTreeMap::new();
        for (path, entry) in visible_entries {
            let Some(pkg) = owners.get(&path) else {
                continue;
            };
            let replace = match by_pkg.get(pkg) {
                None => true,
                Some((existing_path, _)) => {
                    let stem = path.file_stem().and_then(|s| s.to_str()).unwrap_or("");
                    let existing_stem = existing_path
                        .file_stem()
                        .and_then(|s| s.to_str())
                        .unwrap_or("");
                    stem == pkg && existing_stem != pkg
                }
            };
            if replace {
                by_pkg.insert(pkg.clone(), (path, entry));
            }
        }

        for (pkg, (path, entry)) in by_pkg {
            let id = format!("pkg:{pkg}");
            if seen_ids.insert(id.clone()) {
                result.push(ManagedApp {
                    id,
                    name: entry.name,
                    kind: "app".to_string(),
                    target: pkg.clone(),
                    detail: pkg.clone(),
                    icon: entry.icon,
                    desktop_path: path.to_string_lossy().into_owned(),
                    protected: is_protected_package(&pkg),
                });
            }
        }

        // 3. Flatpak apps (if flatpak is installed)
        for fp in list_flatpaks() {
            if seen_ids.insert(fp.id.clone()) {
                result.push(fp);
            }
        }
    }

    result.sort_by(|a, b| {
        a.name
            .to_ascii_lowercase()
            .cmp(&b.name.to_ascii_lowercase())
            .then_with(|| a.kind.cmp(&b.kind))
    });
    result
}

fn remove_local_desktop(home: &Path, req: &RemoveRequest) -> Result<()> {
    let apps_dir = home.join(".local/share/applications");
    let canonical_base = fs::canonicalize(&apps_dir).unwrap_or_else(|_| apps_dir.clone());
    let candidate = if !req.desktop_path.is_empty() {
        PathBuf::from(&req.desktop_path)
    } else {
        if req.target.is_empty()
            || req.target.contains('/')
            || req.target.contains('\\')
            || req.target == "."
            || req.target == ".."
        {
            return fail(format!("invalid launcher name: {}", req.target));
        }
        apps_dir.join(format!("{}.desktop", req.target))
    };
    let canonical_target = fs::canonicalize(&candidate)
        .map_err(|e| crate::error::Error(format!("{}: {e}", candidate.display())))?;
    if !canonical_target.starts_with(&canonical_base)
        || canonical_target.extension().and_then(|e| e.to_str()) != Some("desktop")
    {
        return fail("refusing to remove file outside ~/.local/share/applications");
    }
    fs::remove_file(&canonical_target)
        .map_err(|e| crate::error::Error(format!("removing {}: {e}", canonical_target.display())))?;

    if req.kind == "webapp" {
        let icon_dir = home.join(".local/share/icons/hicolor/256x256/apps");
        let old_icon_dir = home.join(".local/share/applications/icons");
        let slug = icon_slug(&req.target);
        if !slug.is_empty() {
            let _ = fs::remove_file(icon_dir.join(format!("{slug}.png")));
        }
        if !req.target.is_empty()
            && !req.target.contains('/')
            && req.target != "."
            && req.target != ".."
        {
            let _ = fs::remove_file(icon_dir.join(format!("{}.png", req.target)));
            let _ = fs::remove_file(old_icon_dir.join(format!("{}.png", req.target)));
        }
    }
    Ok(())
}

fn run_privileged_pkg_remove(pkgs: &[String]) -> Result<()> {
    if pkgs.is_empty() {
        return Ok(());
    }
    let (pm, base_args): (&str, &[&str]) = if Path::new("/usr/bin/pacman").is_file() {
        ("pacman", &["-Rns", "--noconfirm"])
    } else if Path::new("/usr/bin/dnf").is_file() {
        ("dnf", &["remove", "-y"])
    } else if Path::new("/usr/bin/apt-get").is_file() {
        ("apt-get", &["remove", "-y"])
    } else if Path::new("/usr/bin/zypper").is_file() {
        ("zypper", &["--non-interactive", "remove"])
    } else {
        return fail("no supported package manager found");
    };

    // Filter to packages currently installed on Arch so already-absent entries don't fail the batch.
    let to_remove: Vec<String> = if pm == "pacman" {
        let installed: BTreeSet<String> = Command::new("pacman")
            .arg("-Qq")
            .stdin(Stdio::null())
            .output()
            .ok()
            .filter(|o| o.status.success())
            .map(|o| {
                String::from_utf8_lossy(&o.stdout)
                    .lines()
                    .map(|l| l.trim().to_string())
                    .collect()
            })
            .unwrap_or_default();
        if installed.is_empty() {
            pkgs.to_vec()
        } else {
            pkgs.iter()
                .filter(|p| installed.contains(*p))
                .cloned()
                .collect()
        }
    } else {
        pkgs.to_vec()
    };

    if to_remove.is_empty() {
        return Ok(());
    }

    let mut cmd = if Path::new("/usr/bin/pkexec").is_file() {
        let mut c = Command::new("pkexec");
        c.arg(pm);
        c
    } else {
        let mut c = Command::new("sudo");
        c.arg("-n").arg(pm);
        c
    };
    cmd.args(base_args)
        .args(&to_remove)
        .stdin(Stdio::null());
    let output = cmd
        .output()
        .map_err(|e| crate::error::Error(format!("could not run package removal: {e}")))?;
    if !output.status.success() {
        let stderr = String::from_utf8_lossy(&output.stderr).trim().to_string();
        let msg = if stderr.is_empty() {
            format!("{pm} exited with status {}", output.status)
        } else {
            stderr
        };
        return fail(msg);
    }
    Ok(())
}

/// Executes bulk removal of selected webapps, local launchers, Flatpaks, and system packages.
pub fn bulk_remove(home: &Path, items: &[RemoveRequest]) -> RemoveReport {
    let mut removed = Vec::new();
    let mut failed = Vec::new();
    let mut pkg_batch: Vec<(String, String)> = Vec::new();
    let mut flatpak_batch: Vec<(String, String)> = Vec::new();
    let mut removed_desktop_files = false;

    for req in items {
        if req.kind == "webapp" || req.id.starts_with("local:") {
            match remove_local_desktop(home, req) {
                Ok(()) => {
                    removed.push(req.id.clone());
                    removed_desktop_files = true;
                }
                Err(e) => failed.push(format!("{}: {}", req.target, e.0)),
            }
        } else if req.kind == "flatpak" {
            if !valid_flatpak_id(&req.target) {
                failed.push(format!("{}: invalid Flatpak id", req.target));
            } else {
                flatpak_batch.push((req.id.clone(), req.target.clone()));
            }
        } else if req.kind == "app" {
            if !valid_pkg_name(&req.target) {
                failed.push(format!("{}: invalid package name", req.target));
            } else if is_protected_package(&req.target) {
                failed.push(format!("{}: core system package is protected", req.target));
            } else {
                pkg_batch.push((req.id.clone(), req.target.clone()));
            }
        } else {
            failed.push(format!("{}: unsupported app kind", req.id));
        }
    }

    if removed_desktop_files {
        let _ = Command::new("update-desktop-database")
            .arg(home.join(".local/share/applications"))
            .stdin(Stdio::null())
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .status();
    }

    if !flatpak_batch.is_empty() {
        let ids: Vec<String> = flatpak_batch.iter().map(|(_, t)| t.clone()).collect();
        match Command::new("flatpak")
            .args(["uninstall", "-y", "--noninteractive"])
            .args(&ids)
            .stdin(Stdio::null())
            .output()
        {
            Ok(out) if out.status.success() => {
                for (id, _) in &flatpak_batch {
                    removed.push(id.clone());
                }
            }
            Ok(out) => {
                let err = String::from_utf8_lossy(&out.stderr).trim().to_string();
                failed.push(if err.is_empty() {
                    "Flatpak uninstall failed".to_string()
                } else {
                    err
                });
            }
            Err(e) => failed.push(format!("flatpak: {e}")),
        }
    }

    if !pkg_batch.is_empty() {
        let mut unique_pkgs = Vec::new();
        let mut seen = BTreeSet::new();
        for (_, pkg) in &pkg_batch {
            if seen.insert(pkg.clone()) {
                unique_pkgs.push(pkg.clone());
            }
        }
        match run_privileged_pkg_remove(&unique_pkgs) {
            Ok(()) => {
                for (id, _) in &pkg_batch {
                    removed.push(id.clone());
                }
            }
            Err(e) => failed.push(e.0),
        }
    }

    let ok = failed.is_empty();
    let summary = if removed.is_empty() && failed.is_empty() {
        "Nothing selected to remove.".to_string()
    } else if failed.is_empty() {
        format!("Removed {} item(s).", removed.len())
    } else if removed.is_empty() {
        format!("Couldn't remove selected items: {}", failed.join("; "))
    } else {
        format!(
            "Removed {} item(s), {} failed: {}",
            removed.len(),
            failed.len(),
            failed.join("; ")
        )
    };

    RemoveReport {
        ok,
        removed,
        failed,
        summary,
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use tempfile::tempdir;

    #[test]
    fn discovers_and_bulk_removes_webapps_safely() {
        let tmp = tempdir().unwrap();
        let home = tmp.path();
        let apps = home.join(".local/share/applications");
        let icons = home.join(".local/share/icons/hicolor/256x256/apps");
        fs::create_dir_all(&apps).unwrap();
        fs::create_dir_all(&icons).unwrap();

        let wa = apps.join("YouTube Music.desktop");
        fs::write(
            &wa,
            "[Desktop Entry]\nType=Application\nName=YouTube Music\nExec=omarchy-launch-webapp \"https://music.youtube.com\"\nIcon=youtube-music\n",
        )
        .unwrap();
        fs::write(icons.join("youtube-music.png"), b"png").unwrap();

        let listed = list_apps_from(&apps, Path::new("/nonexistent"), false);
        assert_eq!(listed.len(), 1);
        assert_eq!(listed[0].kind, "webapp");
        assert_eq!(listed[0].name, "YouTube Music");
        assert_eq!(listed[0].detail, "https://music.youtube.com");
        assert!(!listed[0].protected);

        let report = bulk_remove(
            home,
            &[RemoveRequest {
                id: listed[0].id.clone(),
                kind: "webapp".into(),
                target: listed[0].target.clone(),
                desktop_path: listed[0].desktop_path.clone(),
            }],
        );
        assert!(report.ok, "{report:?}");
        assert_eq!(report.removed.len(), 1);
        assert!(!wa.exists());
        assert!(!icons.join("youtube-music.png").exists());
    }

    #[test]
    fn refuses_path_traversal_and_protected_packages() {
        let tmp = tempdir().unwrap();
        let home = tmp.path();
        fs::create_dir_all(home.join(".local/share/applications")).unwrap();
        let outside = home.join("important.desktop");
        fs::write(&outside, "keep me").unwrap();

        let report = bulk_remove(
            home,
            &[
                RemoveRequest {
                    id: "webapp:escape".into(),
                    kind: "webapp".into(),
                    target: "../important".into(),
                    desktop_path: outside.to_string_lossy().into_owned(),
                },
                RemoveRequest {
                    id: "pkg:hyprland".into(),
                    kind: "app".into(),
                    target: "hyprland".into(),
                    desktop_path: String::new(),
                },
            ],
        );
        assert!(!report.ok);
        assert!(report.removed.is_empty());
        assert_eq!(report.failed.len(), 2);
        assert!(outside.exists());
    }
}

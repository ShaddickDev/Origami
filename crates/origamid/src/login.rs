//! The login screen's theme, for setups that have one to theme.
//!
//! Offered only when the login manager in use is SDDM and the drive isn't
//! encrypted: with an encrypted drive (Omarchy's default) the disk password
//! is the login and no greeter is shown, and Omarchy themes that boot screen
//! itself. Origami's SDDM theme comes with the system package; picking it and
//! giving it the theme's colours are the only things done as root, by the
//! narrow `origami-login` helper through pkexec, and removal deletes exactly
//! what it wrote.

use std::path::{Path, PathBuf};
use std::process::Command;

use serde::Serialize;

use crate::ctx::Ctx;
use crate::error::{fail, Error, Result};

#[derive(Clone, Debug, Default, Serialize, PartialEq)]
pub struct Status {
    /// The login manager in use: "sddm", "greetd", another, or "" for none.
    pub manager: String,
    /// greetd running Omarchy's own login.
    pub omarchy_login: bool,
    pub encrypted: bool,
    /// Origami's SDDM theme is installed system-wide.
    pub theme_installed: bool,
    /// Origami's theme is the one SDDM shows.
    pub active: bool,
    /// Whether the Lock screen page offers it at all.
    pub offered: bool,
    /// Why not, when it isn't.
    pub why_not: String,
}

/// Where the system's files are: `/` normally, a made-up root in tests.
fn root() -> PathBuf {
    std::env::var_os("ORIGAMI_SYSTEM_ROOT")
        .map(PathBuf::from)
        .unwrap_or_else(|| PathBuf::from("/"))
}

fn at(rel: &str) -> PathBuf {
    root().join(rel.trim_start_matches('/'))
}

fn manager() -> String {
    std::fs::read_link(at("/etc/systemd/system/display-manager.service"))
        .ok()
        .and_then(|p| p.file_stem().map(|s| s.to_string_lossy().into_owned()))
        .unwrap_or_default()
}

fn encrypted() -> bool {
    if let Ok(v) = std::env::var("ORIGAMI_ENCRYPTED") {
        return v == "1";
    }
    let lsblk = Command::new("lsblk")
        .args(["-nro", "TYPE"])
        .output()
        .map(|o| {
            String::from_utf8_lossy(&o.stdout)
                .lines()
                .any(|l| l.trim() == "crypt")
        })
        .unwrap_or(false);
    let crypttab = std::fs::read_to_string(at("/etc/crypttab"))
        .map(|t| {
            t.lines()
                .any(|l| !l.trim().is_empty() && !l.trim_start().starts_with('#'))
        })
        .unwrap_or(false);
    lsblk || crypttab
}

pub fn status() -> Status {
    let manager = manager();
    let omarchy_login = manager == "greetd"
        && std::fs::read_to_string(at("/etc/greetd/config.toml"))
            .is_ok_and(|t| t.contains("/omarchy/"));
    let encrypted = encrypted();
    let theme_installed = at("/usr/share/sddm/themes/origami/Main.qml").is_file();
    let active = at("/etc/sddm.conf.d/50-origami.conf").is_file();
    let why_not = if encrypted {
        "the drive is encrypted, so its password at boot is the login".to_string()
    } else if omarchy_login {
        "Omarchy's own login is in use".to_string()
    } else if manager.is_empty() {
        "there's no login screen: you sign in some other way".to_string()
    } else if manager != "sddm" {
        format!("{manager} isn't a login screen Origami can theme yet")
    } else if !theme_installed {
        "Origami's login theme comes with its system package, which isn't installed".to_string()
    } else {
        String::new()
    };
    Status {
        offered: why_not.is_empty(),
        manager,
        omarchy_login,
        encrypted,
        theme_installed,
        active,
        why_not,
    }
}

fn helper() -> Result<PathBuf> {
    let candidates = [
        std::env::var_os("ORIGAMI_LOGIN_HELPER").map(PathBuf::from),
        Some(at("/usr/lib/origami/origami-login")),
    ];
    candidates
        .into_iter()
        .flatten()
        .find(|p| p.is_file())
        .ok_or_else(|| Error("Origami's login helper isn't installed".into()))
}

fn run(args: &[&str]) -> Result<()> {
    let helper = helper()?;
    if crate::desktop::logged(&format!("pkexec {} {}", helper.display(), args.join(" "))) {
        return Ok(());
    }
    let out = Command::new("pkexec")
        .arg(&helper)
        .args(args)
        .output()
        .map_err(|e| Error(format!("could not ask for admin rights: {e}")))?;
    match out.status.code() {
        Some(0) => Ok(()),
        Some(126) | Some(127) => fail("admin rights weren't given"),
        _ => fail(format!(
            "the login screen couldn't be changed: {}",
            String::from_utf8_lossy(&out.stderr).trim()
        )),
    }
}

/// A colour from the theme in use, as #rrggbb: double-quoted, single-quoted, or
/// bare, with or without an inline comment.
fn colour(colors: &str, key: &str, fallback: &str) -> String {
    colors
        .lines()
        .find_map(|l| {
            let line = l.trim();
            if line.starts_with('#') {
                return None;
            }
            let (k, v) = line.split_once('=')?;
            if k.trim() != key {
                return None;
            }
            let v = v.trim();
            let raw = if let Some(rest) = v.strip_prefix('"') {
                rest.split('"').next()?
            } else if let Some(rest) = v.strip_prefix('\'') {
                rest.split('\'').next()?
            } else {
                v.split_whitespace().next()?
            };
            let raw = raw.trim();
            (raw.len() == 7
                && raw.starts_with('#')
                && raw[1..].bytes().all(|b| b.is_ascii_hexdigit()))
            .then(|| raw.to_string())
        })
        .unwrap_or_else(|| fallback.to_string())
}

/// Puts Origami's theme on the login screen, in the colours of the theme in
/// use now (asking for admin rights).
pub fn apply(ctx: &Ctx) -> Result<()> {
    let s = status();
    if !s.offered {
        return fail(format!(
            "the login screen isn't Origami's to theme: {}",
            s.why_not
        ));
    }
    let colors = std::fs::read_to_string(
        ctx.home
            .join(".local/state/omarchy/current/theme/colors.toml"),
    )
    .unwrap_or_default();
    let bg = colour(&colors, "background", "#1a1b26");
    let fg = colour(&colors, "foreground", "#c0caf5");
    let accent = colour(&colors, "accent", "#7aa2f7");
    run(&["apply", &bg, &fg, &accent])
}

/// Puts SDDM's own choice back (asking for admin rights).
pub fn remove() -> Result<()> {
    if !status().active && std::env::var_os("ORIGAMI_RELOAD_LOG").is_none() {
        return Ok(());
    }
    run(&["remove"])
}

pub fn is_active() -> bool {
    Path::new(&at("/etc/sddm.conf.d/50-origami.conf")).is_file()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn colours_come_from_the_theme_and_are_checked() {
        let c = "accent = \"#7AA2F7\" # blue\nbackground = '#1a1b26'\nforeground = \"red\"\nbare = #223344 # comment\n";
        assert_eq!(colour(c, "accent", "#000000"), "#7AA2F7");
        assert_eq!(colour(c, "background", "#000000"), "#1a1b26");
        assert_eq!(colour(c, "bare", "#000000"), "#223344");
        assert_eq!(colour(c, "foreground", "#c0caf5"), "#c0caf5");
    }
}

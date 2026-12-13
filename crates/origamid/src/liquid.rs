//! Origami Liquid against the Hyprland it loads into.
//!
//! A Hyprland plugin must be built for the exact Hyprland running it; built
//! for another, Liquid pauses itself and glass falls back to a bright frost.
//! Every build leaves a stamp beside the plugin (`<plugin>.hyprland`, the
//! Hyprland version its headers were), so a mismatch is seen without
//! loading anything. When Hyprland updates, origamid rebuilds a private copy
//! from Liquid's source into its own data folder, named for that Hyprland,
//! and puts glass back on with it; when it can't (no source, no headers, no
//! compiler) the Glass page says so plainly.

use std::fs;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

use serde::Serialize;

use crate::ctx::Ctx;
use crate::desktop::find_in_path;
use crate::error::{fail, At, Error, Result};

const NAME: &str = "origami-liquid.so";

/// Where Liquid stands, for the Glass page.
#[derive(Debug, Serialize, PartialEq)]
pub struct Status {
    /// "ready", "missing" (not built), "stale" (built for another Hyprland:
    /// a rebuild fixes it), "restart" (Hyprland was updated but this session
    /// still runs the old one), or "unknown" (no stamp, or Hyprland isn't
    /// running).
    pub state: String,
    pub plugin: Option<PathBuf>,
    pub built_for: Option<String>,
    pub running: Option<String>,
    pub installed: Option<String>,
    /// A rebuild is possible here: the source, Hyprland's headers and make.
    pub can_rebuild: bool,
    /// What's missing for a rebuild, when one isn't possible.
    pub missing: Vec<String>,
}

/// The stamp beside a plugin: the Hyprland it was built for.
pub fn stamp(plugin: &Path) -> PathBuf {
    let mut s = plugin.as_os_str().to_owned();
    s.push(".hyprland");
    PathBuf::from(s)
}

fn built_for(plugin: &Path) -> Option<String> {
    fs::read_to_string(stamp(plugin))
        .ok()
        .map(|s| s.trim().to_string())
        .filter(|s| !s.is_empty())
}

fn plain_version(v: &str) -> bool {
    !v.is_empty()
        && v.len() < 40
        && v.bytes()
            .all(|b| b.is_ascii_alphanumeric() || b"._+-".contains(&b))
}

/// The running Hyprland's version, from `hyprctl version -j`.
pub fn running_hyprland() -> Option<String> {
    std::env::var_os("HYPRLAND_INSTANCE_SIGNATURE")?;
    let out = Command::new("hyprctl")
        .args(["version", "-j"])
        .stderr(Stdio::null())
        .output()
        .ok()?;
    let v: serde_json::Value = serde_json::from_slice(&out.stdout).ok()?;
    let version = v.get("version")?.as_str()?.trim().to_string();
    plain_version(&version).then_some(version)
}

/// The installed Hyprland's headers' version: what a build would be for.
pub fn installed_hyprland() -> Option<String> {
    let out = Command::new("pkg-config")
        .args(["--modversion", "hyprland"])
        .stderr(Stdio::null())
        .output()
        .ok()?;
    let version = String::from_utf8_lossy(&out.stdout).trim().to_string();
    (out.status.success() && plain_version(&version)).then_some(version)
}

/// Liquid's source: the variable, installed beside Origami, or this checkout.
pub fn source() -> Option<PathBuf> {
    let looks_right = |p: &Path| p.join("Makefile").is_file() && p.join("src/main.cpp").is_file();
    if let Some(p) = std::env::var_os("ORIGAMI_LIQUID_SRC") {
        return Some(PathBuf::from(p)).filter(|p| looks_right(p));
    }
    let here = std::env::current_exe().ok()?;
    let dir = here.parent()?;
    [
        "../share/origami/liquid-src",
        "../../liquid",
        "../../../liquid",
        "../../../../liquid",
    ]
    .iter()
    .map(|rel| dir.join(rel))
    .chain([PathBuf::from("/usr/share/origami/liquid-src")])
    .find(|p| looks_right(p))
    .and_then(|p| p.canonicalize().ok())
}

/// Copies origamid built itself, newest Hyprland first.
fn own_copies(ctx: &Ctx) -> Vec<PathBuf> {
    let mut copies: Vec<PathBuf> = fs::read_dir(ctx.data.join("liquid"))
        .map(|d| {
            d.flatten()
                .map(|e| e.path())
                .filter(|p| p.extension().is_some_and(|x| x == "so"))
                .collect()
        })
        .unwrap_or_default();
    copies.sort();
    copies.reverse();
    copies
}

/// Which plugin to load: of the copies found, the one built for the running
/// Hyprland; with no match (or Hyprland not running), the shipped one first.
pub fn choose(shipped: Vec<PathBuf>, own: Vec<PathBuf>, running: Option<&str>) -> Option<PathBuf> {
    if let Some(r) = running {
        if let Some(p) = own
            .iter()
            .chain(shipped.iter())
            .find(|p| built_for(p).as_deref() == Some(r))
        {
            return Some(p.clone());
        }
    }
    shipped.into_iter().chain(own).find(|p| p.is_file())
}

/// The shipped plugins, where Origami's own programs would find them.
pub fn shipped() -> Vec<PathBuf> {
    if let Some(p) = std::env::var_os("ORIGAMI_LIQUID") {
        return vec![PathBuf::from(p)];
    }
    let Some(dir) = std::env::current_exe()
        .ok()
        .and_then(|h| h.parent().map(Path::to_path_buf))
    else {
        return Vec::new();
    };
    [
        format!("../lib/origami/{NAME}"),
        format!("../../liquid/{NAME}"),
        format!("../../../liquid/{NAME}"),
    ]
    .iter()
    .map(|rel| dir.join(rel))
    .chain([PathBuf::from("/usr/lib/origami").join(NAME)])
    .filter(|p| p.is_file())
    .collect()
}

pub struct Liquid {
    ctx: Ctx,
}

impl Liquid {
    pub fn new(ctx: Ctx) -> Liquid {
        Liquid { ctx }
    }

    pub fn from_env() -> Result<Liquid> {
        Ok(Liquid::new(Ctx::from_env()?))
    }

    pub fn plugin_for(&self, running: Option<&str>) -> Option<PathBuf> {
        let own = if std::env::var_os("ORIGAMI_LIQUID").is_some() {
            Vec::new()
        } else {
            own_copies(&self.ctx)
        };
        choose(shipped(), own, running)
    }

    pub fn plugin(&self) -> Option<PathBuf> {
        self.plugin_for(running_hyprland().as_deref())
    }

    pub fn status(&self) -> Status {
        let running = running_hyprland();
        let plugin = self.plugin_for(running.as_deref());
        let installed = installed_hyprland();
        let built = plugin.as_deref().and_then(built_for);
        let mut missing = Vec::new();
        if source().is_none() {
            missing.push("Liquid's source".to_string());
        }
        if installed.is_none() {
            missing.push("Hyprland's headers (pkg-config hyprland)".to_string());
        }
        if find_in_path("make").is_none() {
            missing.push("make".to_string());
        }
        let state = match (&plugin, &built, &running) {
            (None, _, _) => "missing",
            (_, _, Some(r)) if installed.as_ref().is_some_and(|i| i != r) => "restart",
            (_, Some(b), Some(r)) if b == r => "ready",
            (_, Some(_), Some(_)) => "stale",
            _ => "unknown",
        };
        Status {
            state: state.into(),
            plugin,
            built_for: built,
            running,
            installed,
            can_rebuild: missing.is_empty(),
            missing,
        }
    }

    /// Builds a copy for the installed Hyprland into Origami's data folder
    /// and returns it. Older copies of origamid's own are removed.
    pub fn rebuild(&self) -> Result<PathBuf> {
        let src =
            source().ok_or_else(|| Error("Liquid's source isn't here to rebuild from".into()))?;
        let version = installed_hyprland().ok_or_else(|| {
            Error("Hyprland's headers aren't installed (pkg-config hyprland)".into())
        })?;
        let make =
            find_in_path("make").ok_or_else(|| Error("rebuilding Liquid needs make".into()))?;
        let work = self.ctx.cache.join("liquid-build");
        let _ = fs::remove_dir_all(&work);
        copy_tree(&src, &work)?;
        let jobs = std::thread::available_parallelism()
            .map(|n| n.get())
            .unwrap_or(2)
            .to_string();
        let out = Command::new(make)
            .arg("-C")
            .arg(&work)
            .args(["-j", &jobs, "--no-print-directory", NAME])
            .env_remove("MAKEFLAGS")
            .stdin(Stdio::null())
            .output()
            .map_err(|e| Error(format!("could not run make: {e}")))?;
        if !out.status.success() {
            let log = self.ctx.cache.join("liquid-build.log");
            let _ = fs::write(
                &log,
                [out.stdout.as_slice(), out.stderr.as_slice()].concat(),
            );
            return fail(format!(
                "Liquid didn't build for Hyprland {version}: see {}",
                log.display()
            ));
        }
        let dir = self.ctx.data.join("liquid");
        fs::create_dir_all(&dir).at(&dir)?;
        let built_bytes = fs::read(work.join(NAME)).at(&work)?;
        let tag = &crate::fsx::fingerprint(&built_bytes)[..8];
        let to = dir.join(format!("origami-liquid-{version}-{tag}.so"));
        // A new name each time the binary changes: Hyprland won't reload a path it already has.
        crate::fsx::write_atomic(&to, &built_bytes, 0o755)?;
        crate::fsx::write_atomic(&stamp(&to), format!("{version}\n").as_bytes(), 0o644)?;
        for old in own_copies(&self.ctx).into_iter().filter(|p| p != &to) {
            let _ = fs::remove_file(stamp(&old));
            let _ = fs::remove_file(&old);
        }
        let _ = fs::remove_dir_all(&work);
        Ok(to)
    }
}

/// Whether Origami's glass asks for Liquid now (glass is on, as Liquid).
pub fn glass_wants_liquid(ctx: &Ctx) -> bool {
    if crate::hypr::Generator::Glass
        .written(ctx)
        .is_some_and(|t| crate::hypr::asks_for_liquid(&t))
    {
        return true;
    }
    // Also true when glass is enabled with style "liquid" but fell back to
    // frosted because Liquid wasn't built yet.
    let style_liquid = fs::read(ctx.config.join("settings.json"))
        .ok()
        .and_then(|b| serde_json::from_slice::<serde_json::Value>(&b).ok())
        .and_then(|v| v.get("glass.style").and_then(|s| s.as_str()).map(str::to_string))
        .is_some_and(|s| s == "liquid");
    style_liquid && crate::hypr::Generator::Glass.written(ctx).is_some()
}

/// Rebuilds Liquid, and when glass is using it, writes glass again so
/// Hyprland loads the new copy (and lets go of the paused one).
pub fn rebuild_and_reapply() -> Result<Vec<String>> {
    let ctx = Ctx::from_env()?;
    let built = Liquid::new(ctx.clone()).rebuild()?;
    let mut report = vec![format!("built {}", built.display())];
    if glass_wants_liquid(&ctx) {
        let mut o = crate::module::Origami::open(ctx, crate::module::Session::detect())?;
        report.extend(o.reapply("origami.glass")?);
    }
    Ok(report)
}

/// At origamid's start: Liquid built for another Hyprland, while glass
/// wants it, is rebuilt at once. Says whether it did.
pub fn heal() -> Option<Result<Vec<String>>> {
    let ctx = Ctx::from_env().ok()?;
    if !glass_wants_liquid(&ctx) {
        return None;
    }
    let s = Liquid::new(ctx).status();
    (s.state == "stale" && s.can_rebuild).then(rebuild_and_reapply)
}

/// The parts of the source a build needs: never objects or earlier builds.
fn copy_tree(from: &Path, to: &Path) -> Result<()> {
    fs::create_dir_all(to).at(to)?;
    for entry in fs::read_dir(from).at(from)?.flatten() {
        let name = entry.file_name();
        let name_s = name.to_string_lossy();
        let path = entry.path();
        let kind = entry.file_type().at(&path)?;
        if name_s.starts_with('.') || name_s == "tests" || name_s == "build" {
            continue;
        }
        if kind.is_dir() {
            copy_tree(&path, &to.join(&name))?;
        } else if kind.is_file()
            && !name_s.ends_with(".o")
            && !name_s.ends_with(".so")
            && !name_s.ends_with(".hyprland")
            && !name_s.ends_with("-protocol.c")
            && !name_s.ends_with("-server-protocol.h")
        {
            fs::copy(&path, to.join(&name)).at(&path)?;
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_copy_built_for_the_running_hyprland_wins() {
        let dir = tempfile::tempdir().unwrap();
        let shipped = dir.path().join("shipped.so");
        let own = dir.path().join("origami-liquid-0.58.0.so");
        for (p, v) in [(&shipped, "0.57.2"), (&own, "0.58.0")] {
            fs::write(p, "").unwrap();
            fs::write(stamp(p), format!("{v}\n")).unwrap();
        }
        let pick = |r: Option<&str>| choose(vec![shipped.clone()], vec![own.clone()], r);
        assert_eq!(pick(Some("0.58.0")), Some(own.clone()));
        assert_eq!(pick(Some("0.57.2")), Some(shipped.clone()));
        // No match, or not running: the shipped one, which pauses itself.
        assert_eq!(pick(Some("0.59.0")), Some(shipped.clone()));
        assert_eq!(pick(None), Some(shipped.clone()));
        assert_eq!(choose(vec![], vec![own.clone()], None), Some(own));
    }
}

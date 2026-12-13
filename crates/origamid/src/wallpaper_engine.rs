//! Native Steam Wallpaper Engine (AppID 431960) integration.
//!
//! Verifies that the user is signed into a Steam account in the desktop client
//! and owns Wallpaper Engine (`431960`) in their Steam library, indexes all
//! Workshop and local Wallpaper Engine projects across every Steam library
//! folder, and plays them natively:
//! - Video wallpapers (`type = "video"`) play natively through Omarchy's `owe`
//!   hardware-accelerated video wallpaper engine.
//! - Scene and Web wallpapers (`type = "scene" | "web"`) play natively through
//!   `linux-wallpaperengine` when installed, pausing `owe` while active and
//!   cleaning up cleanly whenever another wallpaper is selected.

use std::collections::BTreeSet;
use std::env;
use std::fs;
use std::path::{Component, Path, PathBuf};
use std::process::{Command, Stdio};

use serde::{Deserialize, Serialize};
use serde_json::Value;

use crate::ctx::Ctx;
use crate::desktop::{find_in_path, process_running, Desktop};
use crate::error::{fail, Result};

pub const APP_ID: u32 = 431960;
const STEAM_ID64_BASE: u64 = 76561197960265728;

#[derive(Clone, Debug, Default, Serialize, Deserialize, PartialEq)]
#[serde(rename_all = "camelCase")]
pub struct Status {
    pub steam_installed: bool,
    pub steam_signed_in: bool,
    pub steam_running: bool,
    pub persona_name: String,
    pub owned: bool,
    pub installed: bool,
    pub has_scene_runner: bool,
    pub runner: String,
    pub workshop_count: usize,
    pub video_count: usize,
    pub scene_count: usize,
    pub active_id: String,
    pub summary: String,
}

#[derive(Clone, Debug, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Project {
    pub id: String,
    pub title: String,
    pub kind: String, // "video" | "scene" | "web" | "application"
    pub dir: PathBuf,
    pub entry_file: PathBuf,
    pub preview: Option<PathBuf>,
    pub tags: Vec<String>,
    pub playable: bool,
    pub needs_scene_runner: bool,
}

#[derive(Clone, Debug, Default, Serialize, Deserialize)]
struct ActiveState {
    #[serde(default)]
    active_id: String,
    #[serde(default)]
    pids: Vec<u32>,
}

pub struct WallpaperEngine {
    ctx: Ctx,
    desktop: Desktop,
    steam_root: Option<PathBuf>,
}

impl WallpaperEngine {
    pub fn from_env() -> Result<Self> {
        let ctx = Ctx::from_env()?;
        let desktop = Desktop::from_env().with_home(ctx.home.clone());
        let steam_root = find_steam_root(&ctx.home);
        Ok(Self {
            ctx,
            desktop,
            steam_root,
        })
    }

    pub fn with_root(ctx: Ctx, desktop: Desktop, steam_root: Option<PathBuf>) -> Self {
        Self {
            ctx,
            desktop,
            steam_root,
        }
    }

    fn state_path(&self) -> PathBuf {
        self.ctx.state.join("wallpaper-engine.json")
    }

    fn load_active(&self) -> ActiveState {
        fs::read(self.state_path())
            .ok()
            .and_then(|b| serde_json::from_slice(&b).ok())
            .unwrap_or_default()
    }

    fn save_active(&self, state: &ActiveState) {
        if let Ok(bytes) = serde_json::to_vec_pretty(state) {
            let _ = fs::create_dir_all(&self.ctx.state);
            let _ = crate::fsx::write_atomic(&self.state_path(), &bytes, 0o600);
        }
    }

    /// Inspects Steam sign-in, AppID 431960 ownership/installation, available
    /// renderers (`owe`, `linux-wallpaperengine`), and Workshop project counts.
    pub fn status(&self) -> Status {
        let steam_installed = self.steam_root.is_some() || find_in_path("steam").is_some();
        let has_scene_runner = find_in_path("linux-wallpaperengine").is_some();
        let has_owe = find_in_path("owe").is_some();
        let runner = match (has_owe, has_scene_runner) {
            (true, true) => "owe + linux-wallpaperengine",
            (true, false) => "owe (video native)",
            (false, true) => "linux-wallpaperengine",
            (false, false) => "none",
        }
        .to_string();

        let Some(root) = self.steam_root.as_deref() else {
            return Status {
                steam_installed,
                has_scene_runner,
                runner,
                summary: "Install Steam and sign in to your account with Wallpaper Engine in your library.".into(),
                ..Default::default()
            };
        };

        let user = parse_signed_in_user(root);
        let steam_signed_in = user.is_some();
        let persona_name = user
            .as_ref()
            .map(|u| {
                if u.persona_name.is_empty() {
                    u.account_name.clone()
                } else {
                    u.persona_name.clone()
                }
            })
            .unwrap_or_default();
        let steam_running = is_steam_running(&self.ctx.home);

        let libraries = parse_library_folders(root);
        let installed = is_installed_in_libraries(&libraries);
        let owned = installed
            || user
                .as_ref()
                .is_some_and(|u| is_owned_in_steam(root, u.account_id32));

        let projects = if steam_signed_in && owned {
            self.list_projects_inner(&libraries, has_scene_runner)
        } else {
            Vec::new()
        };
        let video_count = projects.iter().filter(|p| p.kind == "video").count();
        let scene_count = projects
            .iter()
            .filter(|p| matches!(p.kind.as_str(), "scene" | "web"))
            .count();
        let workshop_count = projects.len();

        let active = self.load_active();
        let active_id = if active.pids.iter().any(|p| pid_is_wallpaper_engine(*p)) {
            active.active_id
        } else {
            String::new()
        };

        let summary = if !steam_signed_in {
            "Sign into your Steam account in the Steam desktop app to use Wallpaper Engine.".into()
        } else if !owned {
            format!(
                "Signed in as {persona_name}, but Wallpaper Engine (AppID {APP_ID}) was not found in your Steam library."
            )
        } else if !installed && workshop_count == 0 {
            format!(
                "Signed in as {persona_name} · Wallpaper Engine owned! Install it in Steam and subscribe to Workshop wallpapers."
            )
        } else if workshop_count == 0 {
            format!(
                "Signed in as {persona_name} · Wallpaper Engine ready. Subscribe to Workshop wallpapers in Steam to see them here."
            )
        } else if has_scene_runner {
            format!(
                "Signed in as {persona_name} · {workshop_count} wallpapers ({video_count} video, {scene_count} scene/web) ready."
            )
        } else if scene_count > 0 {
            format!(
                "Signed in as {persona_name} · {video_count} video ready natively via owe ({scene_count} scene/web need linux-wallpaperengine)."
            )
        } else {
            format!(
                "Signed in as {persona_name} · {workshop_count} Wallpaper Engine video wallpaper(s) ready natively."
            )
        };

        Status {
            steam_installed,
            steam_signed_in,
            steam_running,
            persona_name,
            owned,
            installed,
            has_scene_runner,
            runner,
            workshop_count,
            video_count,
            scene_count,
            active_id,
            summary,
        }
    }

    /// Lists indexed Wallpaper Engine projects, optionally filtered by query.
    pub fn list(&self, query: &str) -> Result<Vec<Project>> {
        let st = self.status();
        if !st.steam_signed_in {
            return fail(
                "Sign into your Steam account in the Steam desktop app to browse Wallpaper Engine.",
            );
        }
        if !st.owned {
            return fail(
                "Wallpaper Engine (AppID 431960) was not found in your signed-in Steam library.",
            );
        }
        let Some(root) = self.steam_root.as_deref() else {
            return Ok(Vec::new());
        };
        let libraries = parse_library_folders(root);
        let mut projects = self.list_projects_inner(&libraries, st.has_scene_runner);
        let q = query.trim().to_ascii_lowercase();
        if !q.is_empty() {
            projects.retain(|p| {
                p.title.to_ascii_lowercase().contains(&q)
                    || p.id.to_ascii_lowercase().contains(&q)
                    || p.kind.contains(&q)
                    || p.tags.iter().any(|t| t.to_ascii_lowercase().contains(&q))
            });
        }
        Ok(projects)
    }

    /// Applies a Steam Wallpaper Engine project by workshop/project ID.
    pub fn apply(&self, id: &str) -> Result<String> {
        let st = self.status();
        if !st.steam_signed_in {
            return fail("Sign into Steam in the desktop app before using Wallpaper Engine.");
        }
        if !st.owned {
            return fail("Wallpaper Engine is not in your signed-in Steam library.");
        }
        let projects = self.list("")?;
        let Some(proj) = projects.into_iter().find(|p| p.id == id) else {
            return fail(format!("Wallpaper Engine item {id:?} was not found"));
        };

        if proj.kind == "video" {
            // Native hardware-accelerated playback via Omarchy's owe daemon.
            stop_active(&self.ctx);
            self.desktop.set_background(&proj.entry_file)?;
            return Ok(format!(
                "Playing Wallpaper Engine video \"{}\" natively via owe.",
                proj.title
            ));
        }

        if matches!(proj.kind.as_str(), "scene" | "web") {
            let Some(runner) = find_in_path("linux-wallpaperengine") else {
                return fail(format!(
                    "\"{}\" is a {} wallpaper, which needs linux-wallpaperengine (AUR). Video Workshop wallpapers work natively via owe.",
                    proj.title, proj.kind
                ));
            };
            stop_active(&self.ctx);
            let _ = crate::desktop::run_quiet("owe", &["pause"]);
            let outputs = connected_outputs();
            let mut pids = Vec::new();
            for out in outputs {
                let mut cmd = Command::new(&runner);
                cmd.args(["--silent", "--fps", "60", "--scaling", "fill"]);
                if !out.is_empty() {
                    cmd.args(["--screen-root", &out]);
                }
                cmd.arg(&proj.dir)
                    .stdin(Stdio::null())
                    .stdout(Stdio::null())
                    .stderr(Stdio::null());
                if let Ok(child) = cmd.spawn() {
                    let pid = child.id();
                    pids.push(pid);
                    // Reap cleanly in a detached thread so origamid leaves zero zombies.
                    std::thread::spawn(move || {
                        let mut c = child;
                        let _ = c.wait();
                    });
                }
            }
            if pids.is_empty() {
                let _ = crate::desktop::run_quiet("owe", &["resume"]);
                return fail("could not start linux-wallpaperengine");
            }
            self.save_active(&ActiveState {
                active_id: proj.id.clone(),
                pids,
            });
            return Ok(format!(
                "Playing Wallpaper Engine {} \"{}\".",
                proj.kind, proj.title
            ));
        }

        fail(format!(
            "Wallpaper Engine type {:?} is not supported on Linux.",
            proj.kind
        ))
    }

    fn list_projects_inner(&self, libraries: &[PathBuf], has_scene_runner: bool) -> Vec<Project> {
        let mut seen = BTreeSet::new();
        let mut out = Vec::new();
        for lib in libraries {
            let roots = [
                lib.join("steamapps/workshop/content/431960"),
                lib.join("steamapps/common/wallpaper_engine/projects/myprojects"),
                lib.join("steamapps/common/wallpaper_engine/projects/defaultprojects"),
            ];
            for dir in roots {
                let Ok(entries) = fs::read_dir(&dir) else {
                    continue;
                };
                for entry in entries.flatten() {
                    let path = entry.path();
                    if !path.is_dir() {
                        continue;
                    }
                    let Some(proj) = read_project(&path, has_scene_runner) else {
                        continue;
                    };
                    if seen.insert(proj.id.clone()) {
                        out.push(proj);
                    }
                }
            }
        }
        // Sort playable video items first, then scenes, alphabetically by title.
        out.sort_by(|a, b| {
            b.playable
                .cmp(&a.playable)
                .then_with(|| (a.kind != "video").cmp(&(b.kind != "video")))
                .then_with(|| a.title.to_lowercase().cmp(&b.title.to_lowercase()))
        });
        out
    }
}

/// Stops any active `linux-wallpaperengine` processes spawned by Origami and
/// resumes Omarchy's `owe` daemon. Safe to call whenever another wallpaper is applied.
pub fn stop_active(ctx: &Ctx) {
    let path = ctx.state.join("wallpaper-engine.json");
    let Ok(bytes) = fs::read(&path) else {
        return;
    };
    let Ok(state) = serde_json::from_slice::<ActiveState>(&bytes) else {
        let _ = fs::remove_file(&path);
        return;
    };
    let mut stopped_any = false;
    for pid in state.pids {
        if pid_is_wallpaper_engine(pid) {
            let _ = Command::new("kill")
                .args(["-TERM", &pid.to_string()])
                .stdin(Stdio::null())
                .stdout(Stdio::null())
                .stderr(Stdio::null())
                .status();
            stopped_any = true;
        }
    }
    let _ = fs::remove_file(&path);
    if stopped_any {
        let _ = crate::desktop::run_quiet("owe", &["resume"]);
    }
}

fn pid_is_wallpaper_engine(pid: u32) -> bool {
    fs::read_to_string(format!("/proc/{pid}/comm"))
        .is_ok_and(|c| c.trim().contains("linux-wallpaper"))
}

fn connected_outputs() -> Vec<String> {
    if let Ok(out) = Command::new("hyprctl")
        .args(["monitors", "-j"])
        .stdin(Stdio::null())
        .output()
    {
        if out.status.success() {
            if let Ok(Value::Array(arr)) = serde_json::from_slice(&out.stdout) {
                let names: Vec<String> = arr
                    .iter()
                    .filter_map(|m| m.get("name").and_then(Value::as_str).map(String::from))
                    .collect();
                if !names.is_empty() {
                    return names;
                }
            }
        }
    }
    vec![String::new()]
}

fn find_steam_root(home: &Path) -> Option<PathBuf> {
    if let Some(over) = env::var_os("ORIGAMI_STEAM_ROOT") {
        let p = PathBuf::from(over);
        return p.is_dir().then_some(p);
    }
    let candidates = [
        home.join(".local/share/Steam"),
        home.join(".steam/steam"),
        home.join(".steam/root"),
        home.join(".var/app/com.valvesoftware.Steam/.local/share/Steam"),
    ];
    for c in candidates {
        if c.join("config").is_dir() || c.join("steamapps").is_dir() {
            return Some(fs::canonicalize(&c).unwrap_or(c));
        }
    }
    None
}

fn is_steam_running(home: &Path) -> bool {
    if let Ok(pid_str) = fs::read_to_string(home.join(".steam/steam.pid")) {
        if let Ok(pid) = pid_str.trim().parse::<u32>() {
            if Path::new(&format!("/proc/{pid}")).is_dir() {
                return true;
            }
        }
    }
    process_running("steam") || process_running("steamwebhelper")
}

#[derive(Clone, Debug)]
struct SteamUser {
    account_id32: u64,
    account_name: String,
    persona_name: String,
    preferred: bool,
    remember: bool,
    timestamp: u64,
}

fn parse_signed_in_user(steam_root: &Path) -> Option<SteamUser> {
    let text = fs::read_to_string(steam_root.join("config/loginusers.vdf")).ok()?;
    let mut users = Vec::new();
    let mut depth: i32 = 0;
    let mut current_id: Option<u64> = None;
    let mut acc = String::new();
    let mut persona = String::new();
    let mut preferred = false;
    let mut remember = false;
    let mut timestamp = 0u64;

    let flush = |users: &mut Vec<SteamUser>,
                 id: &mut Option<u64>,
                 acc: &mut String,
                 persona: &mut String,
                 preferred: &mut bool,
                 remember: &mut bool,
                 timestamp: &mut u64| {
        if let Some(sid64) = id.take() {
            if sid64 > STEAM_ID64_BASE && (!acc.is_empty() || !persona.is_empty()) {
                users.push(SteamUser {
                    account_id32: sid64 - STEAM_ID64_BASE,
                    account_name: std::mem::take(acc),
                    persona_name: std::mem::take(persona),
                    preferred: *preferred,
                    remember: *remember,
                    timestamp: *timestamp,
                });
            }
        }
        acc.clear();
        persona.clear();
        *preferred = false;
        *remember = false;
        *timestamp = 0;
    };

    for raw in text.lines() {
        let line = raw.trim();
        if line == "{" {
            depth += 1;
            continue;
        }
        if line == "}" {
            if depth == 2 {
                flush(
                    &mut users,
                    &mut current_id,
                    &mut acc,
                    &mut persona,
                    &mut preferred,
                    &mut remember,
                    &mut timestamp,
                );
            }
            depth = (depth - 1).max(0);
            continue;
        }
        let tokens = vdf_quoted_tokens(line);
        if depth == 1 && tokens.len() == 1 {
            if let Ok(id) = tokens[0].parse::<u64>() {
                current_id = Some(id);
            }
        } else if depth == 2 && tokens.len() >= 2 && current_id.is_some() {
            match tokens[0].to_ascii_lowercase().as_str() {
                "accountname" => acc = tokens[1].clone(),
                "personaname" => persona = tokens[1].clone(),
                "mostrecent" | "autologin" if tokens[1] == "1" => preferred = true,
                "rememberpassword" if tokens[1] == "1" => remember = true,
                "timestamp" => timestamp = tokens[1].parse().unwrap_or(0),
                _ => {}
            }
        }
    }

    // Prefer an account with AutoLogin/MostRecent, falling back to RememberPassword + latest timestamp.
    users.retain(|u| u.preferred || u.remember);
    users.sort_by(|a, b| {
        b.preferred
            .cmp(&a.preferred)
            .then_with(|| b.timestamp.cmp(&a.timestamp))
    });
    users.into_iter().next()
}

fn vdf_quoted_tokens(line: &str) -> Vec<String> {
    let mut out = Vec::new();
    let mut chars = line.chars().peekable();
    while let Some(c) = chars.next() {
        if c == '"' {
            let mut s = String::new();
            while let Some(ch) = chars.next() {
                if ch == '\\' {
                    if let Some(esc) = chars.next() {
                        s.push(esc);
                    }
                } else if ch == '"' {
                    break;
                } else {
                    s.push(ch);
                }
            }
            out.push(s);
        } else if c == '/' && chars.peek() == Some(&'/') {
            break;
        }
    }
    out
}

fn parse_library_folders(steam_root: &Path) -> Vec<PathBuf> {
    let mut out = vec![steam_root.to_path_buf()];
    for rel in ["steamapps/libraryfolders.vdf", "config/libraryfolders.vdf"] {
        let Ok(text) = fs::read_to_string(steam_root.join(rel)) else {
            continue;
        };
        for line in text.lines() {
            let tokens = vdf_quoted_tokens(line.trim());
            if tokens.len() >= 2 && tokens[0].eq_ignore_ascii_case("path") {
                let p = PathBuf::from(&tokens[1]);
                if p.is_dir() && !out.contains(&p) {
                    out.push(p);
                }
            }
        }
    }
    out
}

fn is_installed_in_libraries(libraries: &[PathBuf]) -> bool {
    for lib in libraries {
        let manifest = lib.join(format!("steamapps/appmanifest_{APP_ID}.acf"));
        if manifest.is_file() {
            return true;
        }
        if lib.join("steamapps/common/wallpaper_engine").is_dir() {
            return true;
        }
    }
    false
}

/// Checks local Steam account caches for AppID 431960 ownership without needing
/// network access or reading any auth tokens.
fn is_owned_in_steam(steam_root: &Path, account_id32: u64) -> bool {
    // 1. Binary VDF `appcache/packageinfo.vdf`: Steam caches only packages owned by
    //    the signed-in account. In binary VDF, an `appids` map entry for 431960 has
    //    type byte `0x02` (Int32), key `"0\0"`..`"N\0"`, followed by `431960u32.to_le_bytes()`.
    if packageinfo_contains_appid(&steam_root.join("appcache/packageinfo.vdf"), APP_ID) {
        return true;
    }
    // 2. `appcache/librarycache/431960` is populated by Steam for apps in the user's library.
    if steam_root
        .join(format!("appcache/librarycache/{APP_ID}"))
        .is_dir()
    {
        return true;
    }
    // 3. `userdata/<account_id32>/config/localconfig.vdf` records apps in the account's config.
    if let Ok(cfg) = fs::read_to_string(
        steam_root.join(format!("userdata/{account_id32}/config/localconfig.vdf")),
    ) {
        if cfg.contains(&format!("\"{APP_ID}\"")) {
            return true;
        }
    }
    false
}

/// Scans Steam's unencrypted binary `packageinfo.vdf` for an `appids` subsection
/// containing `target_appid` (`uint32` little-endian).
fn packageinfo_contains_appid(path: &Path, target_appid: u32) -> bool {
    let Ok(bytes) = fs::read(path) else {
        return false;
    };
    let needle = b"\x00appids\x00";
    let target = target_appid.to_le_bytes();
    let mut pos = 0;
    while let Some(rel) = find_subslice(&bytes[pos..], needle) {
        let mut i = pos + rel + needle.len();
        // Walk binary VDF key-value entries inside `appids { ... }` until end-of-map `0x08`.
        while i < bytes.len() {
            let ty = bytes[i];
            i += 1;
            if ty == 0x08 {
                break;
            }
            // Read null-terminated key name.
            let Some(nul) = bytes[i..].iter().position(|&b| b == 0) else {
                return false;
            };
            i += nul + 1;
            match ty {
                0x02 => {
                    // Int32 / UInt32 little-endian
                    if i + 4 > bytes.len() {
                        return false;
                    }
                    if bytes[i..i + 4] == target {
                        return true;
                    }
                    i += 4;
                }
                0x01 => {
                    // Null-terminated string
                    let Some(end) = bytes[i..].iter().position(|&b| b == 0) else {
                        return false;
                    };
                    i += end + 1;
                }
                0x07 => {
                    // UInt64
                    if i + 8 > bytes.len() {
                        return false;
                    }
                    i += 8;
                }
                _ => break,
            }
        }
        pos = i;
    }
    false
}

fn find_subslice(haystack: &[u8], needle: &[u8]) -> Option<usize> {
    haystack.windows(needle.len()).position(|w| w == needle)
}

fn safe_relative(dir: &Path, rel: &str) -> Option<PathBuf> {
    let p = Path::new(rel);
    if p.is_absolute() {
        return None;
    }
    let mut clean = PathBuf::new();
    for c in p.components() {
        match c {
            Component::Normal(seg) => clean.push(seg),
            Component::CurDir => {}
            _ => return None,
        }
    }
    if clean.as_os_str().is_empty() {
        return None;
    }
    let full = dir.join(clean);
    if !full.is_file() {
        return None;
    }
    let canon_dir = fs::canonicalize(dir).ok()?;
    let canon_full = fs::canonicalize(&full).ok()?;
    canon_full.starts_with(&canon_dir).then_some(canon_full)
}

fn read_project(dir: &Path, has_scene_runner: bool) -> Option<Project> {
    let meta: Value = serde_json::from_slice(&fs::read(dir.join("project.json")).ok()?).ok()?;
    // Respect SFW filtering consistent with Origami's other aggregators.
    if meta
        .get("contentrating")
        .and_then(Value::as_str)
        .is_some_and(|r| r.eq_ignore_ascii_case("mature"))
    {
        return None;
    }
    let kind = meta
        .get("type")
        .and_then(Value::as_str)
        .unwrap_or("")
        .to_ascii_lowercase();
    if !matches!(kind.as_str(), "video" | "scene" | "web") {
        return None;
    }
    let file_rel = meta.get("file").and_then(Value::as_str)?;
    let entry_file = safe_relative(dir, file_rel)?;
    if kind == "video" {
        let ext = entry_file
            .extension()
            .and_then(|e| e.to_str())
            .unwrap_or("")
            .to_ascii_lowercase();
        if !matches!(ext.as_str(), "mp4" | "m4v" | "mov" | "webm" | "mkv" | "avi") {
            return None;
        }
    }
    let folder_id = dir.file_name()?.to_string_lossy().into_owned();
    let id = meta
        .get("workshopid")
        .and_then(|v| {
            v.as_str()
                .map(String::from)
                .or_else(|| v.as_u64().map(|n| n.to_string()))
        })
        .filter(|s| !s.is_empty())
        .unwrap_or(folder_id);
    let title = meta
        .get("title")
        .and_then(Value::as_str)
        .map(str::trim)
        .filter(|s| !s.is_empty())
        .unwrap_or(&id)
        .to_string();
    let preview = meta
        .get("preview")
        .and_then(Value::as_str)
        .and_then(|p| safe_relative(dir, p))
        .or_else(|| {
            ["preview.jpg", "preview.png", "preview.gif", "preview.webp"]
                .iter()
                .find_map(|p| safe_relative(dir, p))
        });
    let tags = meta
        .get("tags")
        .and_then(Value::as_array)
        .map(|arr| {
            arr.iter()
                .filter_map(|v| v.as_str().map(String::from))
                .collect()
        })
        .unwrap_or_default();
    let needs_scene_runner = kind != "video";
    let playable = kind == "video" || has_scene_runner;
    Some(Project {
        id,
        title,
        kind,
        dir: dir.to_path_buf(),
        entry_file,
        preview,
        tags,
        playable,
        needs_scene_runner,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_steam_login_ownership_and_workshop_projects() {
        let tmp = tempfile::tempdir().unwrap();
        let steam = tmp.path().join("Steam");
        fs::create_dir_all(steam.join("config")).unwrap();
        fs::create_dir_all(steam.join("appcache/librarycache/431960")).unwrap();
        fs::create_dir_all(steam.join("steamapps/workshop/content/431960/123456")).unwrap();

        fs::write(
            steam.join("config/loginusers.vdf"),
            "\"users\"\n{\n  \"76561198000000001\"\n  {\n    \"AccountName\" \"alice\"\n    \"PersonaName\" \"Alice\"\n    \"RememberPassword\" \"1\"\n    \"AutoLogin\" \"1\"\n    \"timestamp\" \"1700000000\"\n  }\n}\n",
        )
        .unwrap();
        fs::write(
            steam.join("steamapps/workshop/content/431960/123456/project.json"),
            r#"{"title":"Neon Rain","type":"video","file":"rain.mp4","preview":"preview.jpg","tags":["Cyberpunk"]}"#,
        )
        .unwrap();
        fs::write(
            steam.join("steamapps/workshop/content/431960/123456/rain.mp4"),
            b"fake-mp4",
        )
        .unwrap();
        fs::write(
            steam.join("steamapps/workshop/content/431960/123456/preview.jpg"),
            b"fake-jpg",
        )
        .unwrap();

        let ctx = Ctx::for_home(tmp.path().to_path_buf());
        let desktop = Desktop::from_env().with_home(tmp.path().to_path_buf());
        let we = WallpaperEngine::with_root(ctx, desktop, Some(steam));
        let st = we.status();
        assert!(st.steam_signed_in);
        assert_eq!(st.persona_name, "Alice");
        assert!(st.owned);
        assert_eq!(st.workshop_count, 1);
        assert_eq!(st.video_count, 1);

        let items = we.list("neon").unwrap();
        assert_eq!(items.len(), 1);
        assert_eq!(items[0].title, "Neon Rain");
        assert_eq!(items[0].kind, "video");
        assert!(items[0].preview.is_some());
    }

    #[test]
    fn binary_packageinfo_detects_appid() {
        let tmp = tempfile::tempdir().unwrap();
        let pkg = tmp.path().join("packageinfo.vdf");
        let mut data = Vec::new();
        data.extend_from_slice(b"\x28\x55\x56\x06header");
        data.extend_from_slice(b"\x00appids\x00");
        data.push(0x02);
        data.extend_from_slice(b"0\0");
        data.extend_from_slice(&APP_ID.to_le_bytes());
        data.push(0x08);
        fs::write(&pkg, data).unwrap();
        assert!(packageinfo_contains_appid(&pkg, APP_ID));
        assert!(!packageinfo_contains_appid(&pkg, 999999));
    }
}

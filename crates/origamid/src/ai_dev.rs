//! Personal dev-only context-aware AI prompter engine.
//!
//! Compiled strictly when the `dev-ai` Cargo feature is enabled
//! (`-DORIGAMI_DEV_BUILD=ON`). Discovers models from installed Omarchy CLI
//! agents (`agy`, `claude`, `codex`, `opencode`) and local `ollama`, builds a
//! live snapshot of Origami settings, modules, Hyprland/compositor windows,
//! monitors, theme, installed apps, and the Origami git repo, runs prompts
//! non-interactively, and can apply structured Origami actions live.

use std::collections::HashMap;
use std::env;
use std::fs;
use std::io::{BufRead, BufReader, Write};
use std::os::unix::fs::PermissionsExt;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::{Arc, Mutex};
use std::time::{Instant, SystemTime, UNIX_EPOCH};

use serde::{Deserialize, Serialize};
use serde_json::{json, Value};

use crate::compositor;
use crate::desktop::{Desktop, DisplayPart};
use crate::error::{Error, Result};
use crate::module::{Origami, Session};
use crate::Ctx;

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, Eq)]
pub struct AiModel {
    /// Unique identifier: `"<provider>:<model>"`.
    pub id: String,
    /// `"agy"`, `"claude"`, `"codex"`, `"opencode"`, or `"ollama"`.
    pub provider: String,
    /// Raw model flag passed to the provider.
    pub model: String,
    /// Human-readable label shown in the picker.
    pub label: String,
    /// Short provider/source hint.
    pub detail: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ContextSnapshot {
    pub summary: String,
    pub theme: String,
    pub displays: usize,
    pub windows: usize,
    pub apps: usize,
    pub branch: String,
    pub repo_path: String,
    pub prompt_context: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ChatTurn {
    pub role: String,
    pub content: String,
    #[serde(default)]
    pub images: Vec<String>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct PromptRequest {
    pub request_id: String,
    pub provider: String,
    pub model: String,
    pub prompt: String,
    #[serde(default)]
    pub history: Vec<ChatTurn>,
    #[serde(default = "default_true")]
    pub include_desktop: bool,
    #[serde(default = "default_true")]
    pub include_codebase: bool,
    #[serde(default)]
    pub images: Vec<String>,
}

fn default_true() -> bool {
    true
}

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq)]
pub struct AiAction {
    /// `"set_setting"`, `"set_theme"`, `"set_module"`, `"focus_workspace"`,
    /// `"focus_window"`, `"move_window"`, `"set_display"`, `"push_main"`, `"shell"`.
    #[serde(rename = "type")]
    pub kind: String,
    #[serde(default)]
    pub label: String,
    #[serde(default)]
    pub key: String,
    #[serde(default)]
    pub value: Value,
    #[serde(default)]
    pub theme: String,
    #[serde(default)]
    pub id: String,
    #[serde(default)]
    pub enabled: Option<bool>,
    #[serde(default)]
    pub workspace: String,
    #[serde(default)]
    pub window: String,
    #[serde(default)]
    pub name: String,
    #[serde(default)]
    pub what: String,
    #[serde(default)]
    pub command: String,
    #[serde(default)]
    pub message: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct PromptReply {
    pub request_id: String,
    pub ok: bool,
    pub provider: String,
    pub model: String,
    pub reply: String,
    pub error: String,
    pub elapsed_ms: u64,
    pub context_summary: String,
    pub actions: Vec<AiAction>,
    #[serde(default)]
    pub dev_rebuild_ready: bool,
    #[serde(default)]
    pub dev_rebuild_note: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ActionReport {
    pub ok: bool,
    pub summary: String,
    pub applied: Vec<String>,
    pub failed: Vec<String>,
    pub reload_settings: bool,
}

/// Tracks active child processes keyed by `request_id` so the UI can cancel a
/// running prompt cleanly.
pub type ActiveRuns = Arc<Mutex<HashMap<String, u32>>>;

/// Searches `$PATH` plus Omarchy's agent-accounts shim directory and `~/.local/bin`
/// so D-Bus-activated `origamid` always finds installed CLIs.
pub fn find_cli(name: &str) -> Option<PathBuf> {
    let home = env::var_os("HOME").map(PathBuf::from).unwrap_or_default();
    let mut dirs: Vec<PathBuf> = vec![
        home.join(".local/state/omarchy/agent-accounts/bin"),
        home.join(".local/bin"),
    ];
    if let Some(path) = env::var_os("PATH") {
        dirs.extend(env::split_paths(&path));
    }
    dirs.push(PathBuf::from("/usr/local/bin"));
    dirs.push(PathBuf::from("/usr/bin"));
    for dir in dirs {
        let candidate = dir.join(name);
        if candidate.is_file() {
            return Some(candidate);
        }
    }
    None
}

fn augmented_path() -> String {
    let home = env::var_os("HOME").map(PathBuf::from).unwrap_or_default();
    let mut parts = vec![
        home.join(".local/state/omarchy/agent-accounts/bin")
            .to_string_lossy()
            .into_owned(),
        home.join(".local/bin").to_string_lossy().into_owned(),
    ];
    if let Ok(cur) = env::var("PATH") {
        if !cur.is_empty() {
            parts.push(cur);
        }
    }
    parts.join(":")
}

fn parse_agy_models(text: &str) -> Vec<AiModel> {
    let mut out = Vec::new();
    for line in text.lines() {
        let trimmed = line.trim();
        if trimmed.is_empty() || trimmed.starts_with("Fetching") || trimmed.starts_with("Error") {
            continue;
        }
        let Some((id_part, label_part)) = trimmed.split_once('\t') else {
            continue;
        };
        let model = id_part.trim();
        let label = label_part.trim();
        if model.is_empty() || model.contains(' ') {
            continue;
        }
        out.push(AiModel {
            id: format!("agy:{model}"),
            provider: "agy".to_string(),
            model: model.to_string(),
            label: if label.is_empty() {
                model.to_string()
            } else {
                label.to_string()
            },
            detail: "Antigravity CLI".to_string(),
        });
    }
    out
}

fn parse_opencode_models(text: &str) -> Vec<AiModel> {
    let mut out = Vec::new();
    for line in text.lines() {
        let model = line.trim();
        if model.is_empty() || !model.contains('/') || model.contains(' ') {
            continue;
        }
        let label = model.split_once('/').map(|(_, m)| m).unwrap_or(model);
        out.push(AiModel {
            id: format!("opencode:{model}"),
            provider: "opencode".to_string(),
            model: model.to_string(),
            label: format!("{label} ({})", model.split('/').next().unwrap_or("opencode")),
            detail: "OpenCode CLI".to_string(),
        });
    }
    out
}

fn parse_ollama_tags(json_str: &str) -> Vec<AiModel> {
    let Ok(v) = serde_json::from_str::<Value>(json_str) else {
        return Vec::new();
    };
    let Some(models) = v.get("models").and_then(Value::as_array) else {
        return Vec::new();
    };
    let mut out = Vec::new();
    for m in models {
        let Some(name) = m.get("name").and_then(Value::as_str).filter(|s| !s.is_empty()) else {
            continue;
        };
        let param = m
            .get("details")
            .and_then(|d| d.get("parameter_size"))
            .and_then(Value::as_str)
            .unwrap_or("");
        let detail = if param.is_empty() {
            "Local Ollama".to_string()
        } else {
            format!("Local Ollama · {param}")
        };
        out.push(AiModel {
            id: format!("ollama:{name}"),
            provider: "ollama".to_string(),
            model: name.to_string(),
            label: name.to_string(),
            detail,
        });
    }
    out
}

/// Discovers available models from installed Omarchy CLI agents and local Ollama.
pub fn list_models() -> Vec<AiModel> {
    let agy_bin = find_cli("agy");
    let has_claude = find_cli("claude").is_some();
    let has_codex = find_cli("codex").is_some();
    let opencode_bin = find_cli("opencode");

    let (agy_models, opencode_models, ollama_models) = std::thread::scope(|s| {
        let agy_handle = s.spawn(|| {
            let Some(agy) = agy_bin else {
                return Vec::new();
            };
            let out = Command::new(&agy)
                .arg("models")
                .env("PATH", augmented_path())
                .stdin(Stdio::null())
                .stderr(Stdio::null())
                .output();
            let parsed = out
                .ok()
                .filter(|o| o.status.success())
                .map(|o| parse_agy_models(&String::from_utf8_lossy(&o.stdout)))
                .unwrap_or_default();
            if parsed.is_empty() {
                [
                    ("gemini-4-neon-medium", "Gemini 4 Neon (Medium)"),
                    ("gemini-4-neon-high", "Gemini 4 Neon (High)"),
                    ("claude-sonnet-5-5-medium", "Claude Sonnet 5.5 (Medium)"),
                    ("claude-opus-5-5-medium", "Claude Opus 5.5 (Medium)"),
                ]
                .into_iter()
                .map(|(m, label)| AiModel {
                    id: format!("agy:{m}"),
                    provider: "agy".to_string(),
                    model: m.to_string(),
                    label: label.to_string(),
                    detail: "Antigravity CLI".to_string(),
                })
                .collect()
            } else {
                parsed
            }
        });

        let oc_handle = s.spawn(|| {
            let Some(oc) = opencode_bin else {
                return Vec::new();
            };
            Command::new(&oc)
                .arg("models")
                .env("PATH", augmented_path())
                .stdin(Stdio::null())
                .stderr(Stdio::null())
                .output()
                .ok()
                .filter(|o| o.status.success())
                .map(|o| parse_opencode_models(&String::from_utf8_lossy(&o.stdout)))
                .unwrap_or_default()
        });

        let ol_handle = s.spawn(|| {
            Command::new("curl")
                .args(["-fsS", "--max-time", "2", "http://127.0.0.1:11434/api/tags"])
                .stdin(Stdio::null())
                .stderr(Stdio::null())
                .output()
                .ok()
                .filter(|o| o.status.success())
                .map(|o| parse_ollama_tags(&String::from_utf8_lossy(&o.stdout)))
                .unwrap_or_default()
        });

        (
            agy_handle.join().unwrap_or_default(),
            oc_handle.join().unwrap_or_default(),
            ol_handle.join().unwrap_or_default(),
        )
    });

    let mut models = Vec::new();
    models.extend(agy_models);

    // 2. Claude Code CLI
    if has_claude {
        for (m, label) in [
            ("sonnet", "Claude Sonnet (latest)"),
            ("opus", "Claude Opus (latest)"),
            ("haiku", "Claude Haiku (fast)"),
        ] {
            models.push(AiModel {
                id: format!("claude:{m}"),
                provider: "claude".to_string(),
                model: m.to_string(),
                label: label.to_string(),
                detail: "Claude Code CLI".to_string(),
            });
        }
    }

    // 3. Codex CLI
    if has_codex {
        for (m, label) in [
            ("default", "Codex (default)"),
            ("gpt-5.3-codex", "GPT-5.3 Codex"),
            ("gpt-5.4", "GPT-5.4"),
            ("o3", "OpenAI o3"),
            ("o4-mini", "OpenAI o4-mini"),
        ] {
            models.push(AiModel {
                id: format!("codex:{m}"),
                provider: "codex".to_string(),
                model: m.to_string(),
                label: label.to_string(),
                detail: "Codex CLI".to_string(),
            });
        }
    }

    models.extend(opencode_models);
    models.extend(ollama_models);

    models
}

pub fn find_origami_repo(home: &Path) -> Option<PathBuf> {
    if let Ok(p) = env::var("ORIGAMI_REPO") {
        let path = PathBuf::from(p);
        if path.join("CMakeLists.txt").is_file() {
            return Some(path);
        }
    }
    for rel in ["Work/Origami", "Origami", "src/Origami", "Projects/Origami"] {
        let p = home.join(rel);
        if p.join("CMakeLists.txt").is_file() && p.join("crates/origamid").is_dir() {
            return Some(p);
        }
    }
    None
}

fn git_cmd(repo: &Path, args: &[&str]) -> String {
    Command::new("git")
        .args(args)
        .current_dir(repo)
        .stdin(Stdio::null())
        .stderr(Stdio::null())
        .output()
        .ok()
        .filter(|o| o.status.success())
        .map(|o| String::from_utf8_lossy(&o.stdout).trim().to_string())
        .unwrap_or_default()
}

/// Captures a live snapshot of the desktop, Origami settings/modules, and
/// optionally the Origami source repo.
pub fn build_context(ctx: &Ctx, include_desktop: bool, include_codebase: bool) -> ContextSnapshot {
    let mut sections = Vec::new();
    let mut theme_name = String::new();
    let mut displays_count = 0usize;
    let mut windows_count = 0usize;
    let mut apps_count = 0usize;

    if include_desktop {
        // Theme & available themes
        let desktop = Desktop::from_env();
        if let Ok(themes) = desktop.themes() {
            theme_name = themes.current.clone().unwrap_or_else(|| "unknown".into());
            let theme_ids: Vec<&str> = themes.themes.iter().map(|t| t.id.as_str()).take(30).collect();
            sections.push(format!(
                "## Desktop Theme\n- Active theme: `{theme_name}`\n- Installed themes (sample): {}",
                theme_ids.join(", ")
            ));
        }

        // Origami settings.json
        let settings_path = ctx.config.join("settings.json");
        if let Ok(raw) = fs::read_to_string(&settings_path) {
            let trimmed = if raw.len() > 4500 {
                format!("{}...(truncated)", &raw[..4500])
            } else {
                raw
            };
            sections.push(format!("## Active Origami Settings (`~/.config/origami/settings.json`)\n```json\n{trimmed}\n```"));
        }

        // Enabled/available Origami modules
        if let Ok(origami) = Origami::open(ctx.clone(), Session::detect()) {
            let lines: Vec<String> = origami
                .modules()
                .iter()
                .map(|m| {
                    format!(
                        "- `{}` ({}): {}",
                        m.id,
                        m.name,
                        if m.enabled { "ENABLED" } else { "disabled" }
                    )
                })
                .collect();
            if !lines.is_empty() {
                sections.push(format!("## Origami Modules\n{}", lines.join("\n")));
            }
        }

        // Live Compositor state (monitors, workspaces, open windows)
        if let Ok(backend) = compositor::backend() {
            if let Ok(st) = backend.state() {
                displays_count = st.monitors.len();
                windows_count = st.windows.len();
                let mons: Vec<String> = st
                    .monitors
                    .iter()
                    .map(|m| {
                        format!(
                            "- `{}` {}x{} at ({},{}) active_ws=`{}`{}",
                            m.name,
                            m.width,
                            m.height,
                            m.x,
                            m.y,
                            m.workspace.as_deref().unwrap_or("-"),
                            if m.focused { " [focused]" } else { "" }
                        )
                    })
                    .collect();
                let wins: Vec<String> = st
                    .windows
                    .iter()
                    .take(25)
                    .map(|w| {
                        format!(
                            "- id=`{}` app=`{}` ws=`{}` {}x{} title={:?}{}",
                            w.id,
                            w.app_id,
                            w.workspace.as_deref().unwrap_or("-"),
                            w.width,
                            w.height,
                            w.title,
                            if w.focused { " [focused]" } else { "" }
                        )
                    })
                    .collect();
                sections.push(format!(
                    "## Compositor ({})\n### Monitors\n{}\n### Open Windows ({})\n{}",
                    st.compositor,
                    mons.join("\n"),
                    st.windows.len(),
                    wins.join("\n")
                ));
            }
        }

        // Installed apps & webapps summary
        let apps = crate::app_manager::list_apps(&ctx.home);
        apps_count = apps.len();
        let webapps: Vec<String> = apps
            .iter()
            .filter(|a| a.kind == "webapp")
            .map(|a| format!("{} ({})", a.name, a.detail))
            .collect();
        let removable_apps: Vec<&str> = apps
            .iter()
            .filter(|a| !a.protected && a.kind == "app")
            .map(|a| a.name.as_str())
            .take(40)
            .collect();
        sections.push(format!(
            "## Installed Apps & Webapps\n- Total discovered: {apps_count}\n- Webapps ({}): {}\n- Removable apps sample: {}",
            webapps.len(),
            if webapps.is_empty() {
                "none".to_string()
            } else {
                webapps.join(", ")
            },
            removable_apps.join(", ")
        ));
    }

    let mut branch = String::new();
    let mut repo_path = String::new();
    if include_codebase {
        if let Some(repo) = find_origami_repo(&ctx.home) {
            repo_path = repo.to_string_lossy().into_owned();
            branch = git_cmd(&repo, &["rev-parse", "--abbrev-ref", "HEAD"]);
            let log = git_cmd(&repo, &["log", "-5", "--oneline"]);
            let status = git_cmd(&repo, &["status", "-s"]);
            sections.push(format!(
                "## Origami Codebase\n- Repo path: `{repo_path}`\n- Branch: `{branch}`\n- Recent commits:\n```\n{log}\n```\n- Working tree:\n```\n{}\n```\n- Layout: `app/src/` (Qt6 C++ GUI), `app/dev/` (Dev-only AI Prompter), `shell/src/` (origami-bar / island / spotlight / flyout / snap), `crates/origamid/src/` (Rust D-Bus daemon & generators), `liquid/` (Hyprland Liquid Glass plugin).",
                if status.is_empty() { "(clean)" } else { &status }
            ));
        }
    }

    let mut summary_parts = Vec::new();
    if include_desktop {
        if !theme_name.is_empty() {
            summary_parts.push(format!("Theme: {theme_name}"));
        }
        summary_parts.push(format!("{displays_count} displays"));
        summary_parts.push(format!("{windows_count} windows"));
        summary_parts.push(format!("{apps_count} apps"));
    }
    if include_codebase && !branch.is_empty() {
        summary_parts.push(format!("branch: {branch}"));
    }
    let summary = if summary_parts.is_empty() {
        "No context attached".to_string()
    } else {
        summary_parts.join(" · ")
    };

    ContextSnapshot {
        summary,
        theme: theme_name,
        displays: displays_count,
        windows: windows_count,
        apps: apps_count,
        branch,
        repo_path,
        prompt_context: sections.join("\n\n"),
    }
}

/// Extracts any ```origami-actions ... ``` JSON blocks from a model response and
/// returns `(cleaned_reply, actions)`.
pub fn extract_actions(raw: &str) -> (String, Vec<AiAction>) {
    let mut actions = Vec::new();
    let mut cleaned = String::new();
    let mut rest = raw;

    while let Some(start) = rest.find("```origami-actions") {
        cleaned.push_str(&rest[..start]);
        let after_marker = &rest[start + "```origami-actions".len()..];
        let body_start = after_marker.find('\n').map(|i| i + 1).unwrap_or(0);
        let body_and_tail = &after_marker[body_start..];
        if let Some(end) = body_and_tail.find("```") {
            let json_block = body_and_tail[..end].trim();
            if let Ok(parsed) = serde_json::from_str::<Vec<AiAction>>(json_block) {
                actions.extend(parsed);
            } else if let Ok(single) = serde_json::from_str::<AiAction>(json_block) {
                actions.push(single);
            }
            rest = &body_and_tail[end + 3..];
        } else {
            cleaned.push_str(&rest[start..]);
            rest = "";
            break;
        }
    }
    cleaned.push_str(rest);
    (cleaned.trim().to_string(), actions)
}

fn identity_context(login: &str, author: &str) -> String {
    let mut details = Vec::new();
    if !login.is_empty() {
        details.push(format!("Signed-in GitHub user: @{login}"));
    }
    if !author.is_empty() {
        details.push(format!("Repository Git author name: {}", json!(author)));
    }
    details.join("\n")
}

fn build_system_instructions(snapshot: &ContextSnapshot, identity: &str) -> String {
    format!(
        "You are Origami Dev AI — a personal assistant embedded inside Origami Dev on Arch/Omarchy Linux.\n{identity}\n\
         Be concise, direct, and genuinely helpful. Use the live desktop, Origami settings, compositor, and repository context below.\n\n\
         For GitHub device authentication in chat, run `gh auth login --web --clipboard` or `gh auth refresh --clipboard` with the requested host and scopes unless the user opts out. Preserve explicit clipboard options. Never repeat the code in chat. If copying fails, tell the user.\n\
         When the user asks you to change Origami settings, switch themes, toggle Origami modules, manage windows/workspaces, adjust displays, or run a system command, \
         you MAY include a fenced `origami-actions` JSON array block at the end of your reply so Origami Dev can execute those actions directly:\n\
         ```origami-actions\n\
         [\n\
           {{\"type\": \"set_setting\", \"label\": \"Switch Frames to Floating first\", \"key\": \"frames.mode\", \"value\": \"floating\"}},\n\
           {{\"type\": \"set_theme\", \"label\": \"Apply Tokyo Night theme\", \"theme\": \"tokyo-night\"}},\n\
           {{\"type\": \"set_module\", \"label\": \"Enable Frames module\", \"id\": \"origami.frames\", \"enabled\": true}},\n\
           {{\"type\": \"focus_workspace\", \"label\": \"Switch to workspace 2\", \"workspace\": \"2\"}},\n\
           {{\"type\": \"focus_window\", \"label\": \"Focus window\", \"window\": \"0x...\"}},\n\
           {{\"type\": \"move_window\", \"label\": \"Move window to workspace 3\", \"window\": \"0x...\", \"workspace\": \"3\"}},\n\
           {{\"type\": \"set_display\", \"label\": \"Set DP-1 scale\", \"name\": \"DP-1\", \"what\": \"scale\", \"value\": \"1.25\"}},\n\
           {{\"type\": \"push_main\", \"label\": \"Push clean release to main & update Origami app\", \"message\": \"Short release commit summary\"}},\n\
           {{\"type\": \"shell\", \"label\": \"Run command\", \"command\": \"...\"}}\n\
         ]\n\
         ```\n\
         Only include `origami-actions` when the user wants an action performed or clearly asks to apply/change something. Always include a short human-readable `label` on every action.\n\
         When the user asks to push changes to `main` or update the main/Release Origami app, emit a `push_main` action instead of running `git push` or merging `dev` into `main` manually — `origamid` will commit `dev`, strip all Dev AI Prompter code, push cleanly to `origin/main`, and rebuild/install the Release `origami` app.\n\
         Keep all Origami Dev / AI Prompter code strictly inside `app/dev/`, `crates/origamid/src/ai_dev.rs`, or guarded by `ORIGAMI_DEV_BUILD` / `#[cfg(feature = \"dev-ai\")]` — Dev AI Prompter code must never ship to `main`.\n\
         When you edit files in the Origami codebase, Origami Dev will automatically build, install, and relaunch itself as soon as your response finishes — do NOT tell the user to run cmake/install/relaunch manually, and do NOT kill `origamid` or `origami-dev` yourself.\n\n\
         # Live Context\n{}",
        snapshot.prompt_context
    )
}

fn valid_image_paths(paths: &[String]) -> Vec<PathBuf> {
    let mut out = Vec::new();
    for raw in paths {
        let trimmed = raw.trim();
        if trimmed.is_empty() {
            continue;
        }
        let path = PathBuf::from(trimmed);
        if path.is_file() && !out.contains(&path) {
            out.push(path);
        }
    }
    out
}

fn unique_parent_dirs(paths: &[PathBuf]) -> Vec<PathBuf> {
    let mut dirs = Vec::new();
    for path in paths {
        if let Some(parent) = path.parent() {
            let dir = parent.to_path_buf();
            if !dir.as_os_str().is_empty() && !dirs.contains(&dir) {
                dirs.push(dir);
            }
        }
    }
    dirs
}

fn encode_base64(bytes: &[u8]) -> String {
    const TABLE: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    let mut out = String::with_capacity(bytes.len().div_ceil(3) * 4);
    for chunk in bytes.chunks(3) {
        let b0 = chunk[0] as u32;
        let b1 = if chunk.len() > 1 { chunk[1] as u32 } else { 0 };
        let b2 = if chunk.len() > 2 { chunk[2] as u32 } else { 0 };
        let n = (b0 << 16) | (b1 << 8) | b2;
        out.push(TABLE[((n >> 18) & 0x3f) as usize] as char);
        out.push(TABLE[((n >> 12) & 0x3f) as usize] as char);
        out.push(if chunk.len() > 1 {
            TABLE[((n >> 6) & 0x3f) as usize] as char
        } else {
            '='
        });
        out.push(if chunk.len() > 2 {
            TABLE[(n & 0x3f) as usize] as char
        } else {
            '='
        });
    }
    out
}

fn read_images_base64(paths: &[PathBuf]) -> Vec<String> {
    paths
        .iter()
        .filter_map(|p| fs::read(p).ok().map(|bytes| encode_base64(&bytes)))
        .collect()
}

// Only augment standalone commands. Leave prose, shell expressions and token input alone.
fn github_chat_prompt(prompt: &str) -> String {
    let args: Vec<_> = prompt.split_whitespace().collect();
    if let ["gh", "auth", action @ ("login" | "refresh"), flags @ ..] = args.as_slice() {
        let mut web = false;
        let mut options = flags.iter().copied();
        while let Some(flag) = options.next() {
            match flag {
                "-w" | "--web" if *action == "login" => web = true,
                "-h" | "--hostname" | "-s" | "--scopes" => {
                    if !options.next().is_some_and(|value| {
                        !value.starts_with('-') && value.bytes().all(|b| {
                            b.is_ascii_alphanumeric() || b".-_:,".contains(&b)
                        })
                    }) {
                        return prompt.to_owned();
                    }
                }
                _ => return prompt.to_owned(),
            }
        }
        if !prompt.contains(['\n', '\r']) {
            let extra = if *action == "login" && !web { " --web" } else { "" };
            return format!("{}{extra} --clipboard", prompt.trim());
        }
    }
    prompt.to_owned()
}

fn build_cli_prompt(
    system: &str,
    history: &[ChatTurn],
    user_prompt: &str,
    images: &[PathBuf],
) -> String {
    let mut out = String::new();
    out.push_str("<system_context>\n");
    out.push_str(system);
    out.push_str("\n</system_context>\n\n");
    if !history.is_empty() {
        out.push_str("<conversation_history>\n");
        for turn in history.iter().rev().take(12).rev() {
            let who = if turn.role == "assistant" {
                "Assistant"
            } else {
                "User"
            };
            out.push_str(&format!("{who}: {}", turn.content));
            if !turn.images.is_empty() {
                out.push_str(&format!("\n[Attached screenshot(s): {}]", turn.images.join(", ")));
            }
            out.push_str("\n\n");
        }
        out.push_str("</conversation_history>\n\n");
    }
    out.push_str("User: ");
    out.push_str(user_prompt);
    if !images.is_empty() {
        out.push_str("\n\n<attached_screenshots>\n");
        out.push_str("The user pasted the following screenshot image file(s):\n");
        for img in images {
            out.push_str(&format!("- {}\n", img.display()));
        }
        out.push_str("Inspect these image file(s) with your image/file reading tool before answering if they are not already inline.\n");
        out.push_str("</attached_screenshots>");
    }
    out
}

fn strip_ansi(input: &str) -> String {
    let mut out = String::with_capacity(input.len());
    let mut chars = input.chars().peekable();
    while let Some(c) = chars.next() {
        if c == '\x1b' {
            if matches!(chars.peek(), Some('[')) {
                chars.next();
                for ch in chars.by_ref() {
                    if ('@'..='~').contains(&ch) {
                        break;
                    }
                }
            } else if matches!(chars.peek(), Some(']')) {
                chars.next();
                for ch in chars.by_ref() {
                    if ch == '\x07' {
                        break;
                    }
                }
            }
            continue;
        }
        if !c.is_control() || c == ' ' || c == '\t' {
            out.push(c);
        }
    }
    out
}

fn sanitize_progress_line(raw: &str) -> Option<String> {
    let clean = strip_ansi(raw);
    let collapsed = clean.split_whitespace().collect::<Vec<_>>().join(" ");
    let trimmed = collapsed.trim();
    if trimmed.is_empty() {
        return None;
    }
    const MAX_CHARS: usize = 180;
    if trimmed.chars().count() <= MAX_CHARS {
        Some(trimmed.to_string())
    } else {
        let mut s: String = trimmed.chars().take(MAX_CHARS - 1).collect();
        s.push('…');
        Some(s)
    }
}

fn latest_progress_line(text: &str) -> Option<String> {
    for raw in text.lines().rev() {
        let trimmed = raw.trim();
        if trimmed.is_empty()
            || trimmed.starts_with("```")
            || trimmed.chars().all(|c| c == '-' || c == '=' || c == '*')
        {
            continue;
        }
        let cleaned = trimmed.trim_start_matches('#').trim();
        if let Some(line) = sanitize_progress_line(cleaned) {
            return Some(line);
        }
    }
    None
}

fn short_path(path: &str) -> &str {
    Path::new(path)
        .file_name()
        .and_then(|s| s.to_str())
        .filter(|s| !s.is_empty())
        .unwrap_or(path)
}

fn format_tool_progress(tool_name: &str, params: Option<&Value>) -> String {
    let get_str = |keys: &[&str]| -> Option<&str> {
        let p = params?;
        for key in keys {
            if let Some(s) = p.get(*key).and_then(Value::as_str).map(str::trim) {
                if !s.is_empty() {
                    return Some(s);
                }
            }
        }
        None
    };

    match tool_name {
        "run_command" | "Bash" | "bash" | "shell" => {
            if let Some(summary) = get_str(&["toolSummary", "description"]) {
                format!("{summary}…")
            } else if let Some(cmd) = get_str(&["CommandLine", "command"]) {
                format!("Running: {cmd}")
            } else {
                "Running command…".to_string()
            }
        }
        "view_file" | "read_file" | "Read" => match get_str(&["AbsolutePath", "Path", "file_path", "path"]) {
            Some(p) => format!("Reading {}", short_path(p)),
            None => "Reading file…".to_string(),
        },
        "replace_file_content"
        | "multi_replace_file_content"
        | "edit_file"
        | "Edit"
        | "write_to_file"
        | "write_file"
        | "Write" => match get_str(&["TargetFile", "Path", "file_path", "path"]) {
            Some(p) => format!("Editing {}", short_path(p)),
            None => "Editing file…".to_string(),
        },
        "grep_search" | "Grep" => match get_str(&["Query", "pattern"]) {
            Some(q) => format!("Searching: {q}"),
            None => "Searching codebase…".to_string(),
        },
        "find_by_name" | "Glob" => match get_str(&["Pattern", "pattern"]) {
            Some(p) => format!("Finding: {p}"),
            None => "Finding files…".to_string(),
        },
        "list_dir" | "LS" => match get_str(&["DirectoryPath", "path"]) {
            Some(p) => format!("Listing {}", short_path(p)),
            None => "Listing files…".to_string(),
        },
        "search_web" | "WebSearch" => match get_str(&["query", "Query"]) {
            Some(q) => format!("Searching web: {q}"),
            None => "Searching web…".to_string(),
        },
        other => format!("Running {other}…"),
    }
}

struct ProgressSink<'a> {
    cb: &'a (dyn Fn(&str) + Send + Sync),
    last: Mutex<String>,
}

impl<'a> ProgressSink<'a> {
    fn new(cb: &'a (dyn Fn(&str) + Send + Sync)) -> Self {
        Self {
            cb,
            last: Mutex::new(String::new()),
        }
    }

    fn emit(&self, raw: &str) {
        let Some(line) = sanitize_progress_line(raw) else {
            return;
        };
        if let Ok(mut last) = self.last.lock() {
            if *last == line {
                return;
            }
            *last = line.clone();
        }
        (self.cb)(&line);
    }
}

#[derive(Default)]
struct AgyStreamParser {
    accumulated: String,
    result_response: Option<String>,
    result_error: Option<String>,
    plain_fallback: Vec<String>,
}

impl AgyStreamParser {
    fn feed(&mut self, line: &str, progress: &ProgressSink<'_>) {
        let trimmed = line.trim();
        if trimmed.is_empty() {
            return;
        }
        let Ok(v) = serde_json::from_str::<Value>(trimmed) else {
            self.plain_fallback.push(line.to_string());
            progress.emit(trimmed);
            return;
        };
        match v.get("event").and_then(Value::as_str) {
            Some("init") => {
                let model = v
                    .get("init")
                    .and_then(|i| i.get("model"))
                    .and_then(Value::as_str)
                    .unwrap_or("agent");
                progress.emit(&format!("Connected to {model}…"));
            }
            Some("step_update") => {
                if let Some(su) = v.get("step_update") {
                    let step_type = su.get("step_type").and_then(Value::as_str).unwrap_or("");
                    let state = su.get("state").and_then(Value::as_str).unwrap_or("");
                    if step_type == "tool" && state == "ACTIVE" {
                        let name = su
                            .get("tool_name")
                            .and_then(Value::as_str)
                            .or_else(|| {
                                su.get("tool_info")
                                    .and_then(|t| t.get("name"))
                                    .and_then(Value::as_str)
                            })
                            .unwrap_or("tool");
                        let params = su.get("tool_info").and_then(|t| t.get("parameters"));
                        progress.emit(&format_tool_progress(name, params));
                    } else if let Some(delta) = su.get("text_delta").and_then(Value::as_str) {
                        if !delta.is_empty() {
                            self.accumulated.push_str(delta);
                            if let Some(latest) = latest_progress_line(&self.accumulated) {
                                progress.emit(&latest);
                            }
                        }
                    } else if let Some(think) = su.get("thinking_delta").and_then(Value::as_str) {
                        if let Some(latest) = latest_progress_line(think) {
                            progress.emit(&latest);
                        } else if !think.trim().is_empty() {
                            progress.emit("Thinking…");
                        }
                    }
                }
            }
            Some("result") => {
                if let Some(res) = v.get("result") {
                    if let Some(resp) = res.get("response").and_then(Value::as_str) {
                        self.result_response = Some(resp.trim().to_string());
                    }
                    let status = res.get("status").and_then(Value::as_str).unwrap_or("SUCCESS");
                    if status != "SUCCESS" {
                        if let Some(err) = res.get("error").and_then(Value::as_str) {
                            self.result_error = Some(err.to_string());
                        }
                    }
                }
            }
            _ => {}
        }
    }

    fn finish(self) -> Result<String> {
        if let Some(err) = self.result_error {
            if !err.trim().is_empty() {
                return Err(Error(err));
            }
        }
        if let Some(resp) = self.result_response {
            if !resp.is_empty() {
                return Ok(resp);
            }
        }
        let acc = self.accumulated.trim().to_string();
        if !acc.is_empty() {
            return Ok(acc);
        }
        Ok(self.plain_fallback.join("\n").trim().to_string())
    }
}

#[derive(Default)]
struct ClaudeStreamParser {
    accumulated: String,
    last_assistant_text: String,
    result_text: Option<String>,
    result_error: Option<String>,
    plain_fallback: Vec<String>,
}

impl ClaudeStreamParser {
    fn feed(&mut self, line: &str, progress: &ProgressSink<'_>) {
        let trimmed = line.trim();
        if trimmed.is_empty() {
            return;
        }
        let Ok(v) = serde_json::from_str::<Value>(trimmed) else {
            self.plain_fallback.push(line.to_string());
            progress.emit(trimmed);
            return;
        };
        match v.get("type").and_then(Value::as_str) {
            Some("system") => {
                progress.emit("Starting Claude…");
            }
            Some("stream_event") => {
                if let Some(ev) = v.get("event") {
                    if let Some(delta) = ev.get("delta") {
                        if let Some(text) = delta.get("text").and_then(Value::as_str) {
                            self.accumulated.push_str(text);
                            if let Some(latest) = latest_progress_line(&self.accumulated) {
                                progress.emit(&latest);
                            }
                        } else if delta.get("thinking").and_then(Value::as_str).is_some() {
                            progress.emit("Thinking…");
                        }
                    } else if let Some(cb) = ev.get("content_block") {
                        if cb.get("type").and_then(Value::as_str) == Some("tool_use") {
                            if let Some(name) = cb.get("name").and_then(Value::as_str) {
                                progress.emit(&format_tool_progress(name, cb.get("input")));
                            }
                        }
                    }
                }
            }
            Some("assistant") => {
                if let Some(content) = v
                    .get("message")
                    .and_then(|m| m.get("content"))
                    .and_then(Value::as_array)
                {
                    let mut text_parts = Vec::new();
                    for item in content {
                        match item.get("type").and_then(Value::as_str) {
                            Some("tool_use") => {
                                if let Some(name) = item.get("name").and_then(Value::as_str) {
                                    progress.emit(&format_tool_progress(name, item.get("input")));
                                }
                            }
                            Some("text") => {
                                if let Some(t) = item.get("text").and_then(Value::as_str) {
                                    text_parts.push(t);
                                }
                            }
                            _ => {}
                        }
                    }
                    if !text_parts.is_empty() {
                        let joined = text_parts.join("\n");
                        if let Some(latest) = latest_progress_line(&joined) {
                            progress.emit(&latest);
                        }
                        self.last_assistant_text = joined;
                    }
                }
            }
            Some("result") => {
                let is_error = v.get("is_error").and_then(Value::as_bool).unwrap_or(false);
                if let Some(res) = v.get("result").and_then(Value::as_str) {
                    if is_error {
                        self.result_error = Some(res.trim().to_string());
                    } else {
                        self.result_text = Some(res.trim().to_string());
                    }
                }
            }
            _ => {}
        }
    }

    fn finish(self) -> Result<String> {
        if let Some(err) = self.result_error {
            if !err.is_empty() {
                return Err(Error(err));
            }
        }
        if let Some(res) = self.result_text {
            if !res.is_empty() {
                return Ok(res);
            }
        }
        if !self.last_assistant_text.trim().is_empty() {
            return Ok(self.last_assistant_text.trim().to_string());
        }
        if !self.accumulated.trim().is_empty() {
            return Ok(self.accumulated.trim().to_string());
        }
        Ok(self.plain_fallback.join("\n").trim().to_string())
    }
}

#[derive(Default)]
struct CodexStreamParser {
    last_message: String,
    error_message: Option<String>,
    plain_fallback: Vec<String>,
}

impl CodexStreamParser {
    fn feed(&mut self, line: &str, progress: &ProgressSink<'_>) {
        let trimmed = line.trim();
        if trimmed.is_empty() {
            return;
        }
        let Ok(v) = serde_json::from_str::<Value>(trimmed) else {
            self.plain_fallback.push(line.to_string());
            progress.emit(trimmed);
            return;
        };
        match v.get("type").and_then(Value::as_str) {
            Some("thread.started") | Some("turn.started") => {
                progress.emit("Starting Codex…");
            }
            Some("item.started") | Some("item.updated") | Some("item.completed") => {
                if let Some(item) = v.get("item") {
                    match item.get("type").and_then(Value::as_str) {
                        Some("command_execution") => {
                            if let Some(cmd) = item.get("command").and_then(Value::as_str) {
                                progress.emit(&format!("Running: {cmd}"));
                            }
                        }
                        Some("agent_message") => {
                            if let Some(text) = item.get("text").and_then(Value::as_str) {
                                self.last_message = text.trim().to_string();
                                if let Some(latest) = latest_progress_line(text) {
                                    progress.emit(&latest);
                                }
                            }
                        }
                        Some("reasoning") => {
                            if let Some(text) = item.get("text").and_then(Value::as_str) {
                                if let Some(latest) = latest_progress_line(text) {
                                    progress.emit(&latest);
                                }
                            }
                        }
                        Some("file_change") => {
                            let path = item
                                .get("changes")
                                .and_then(Value::as_array)
                                .and_then(|a| a.first())
                                .and_then(|c| c.get("path"))
                                .and_then(Value::as_str);
                            match path {
                                Some(p) => progress.emit(&format!("Editing {}", short_path(p))),
                                None => progress.emit("Updating files…"),
                            }
                        }
                        Some("mcp_tool_call") => {
                            let tool = item.get("tool").and_then(Value::as_str).unwrap_or("tool");
                            progress.emit(&format!("Running {tool}…"));
                        }
                        _ => {}
                    }
                }
            }
            Some("error") => {
                if let Some(msg) = v.get("message").and_then(Value::as_str) {
                    self.error_message = Some(msg.to_string());
                }
            }
            Some("turn.failed") => {
                if let Some(msg) = v
                    .get("error")
                    .and_then(|e| e.get("message"))
                    .and_then(Value::as_str)
                {
                    self.error_message = Some(msg.to_string());
                }
            }
            _ => {}
        }
    }

    fn finish(self) -> Result<String> {
        if let Some(err) = self.error_message {
            if !err.trim().is_empty() {
                return Err(Error(err));
            }
        }
        if !self.last_message.is_empty() {
            return Ok(self.last_message);
        }
        Ok(self.plain_fallback.join("\n").trim().to_string())
    }
}

#[derive(Default)]
struct OllamaStreamParser {
    accumulated: String,
    error_message: Option<String>,
}

impl OllamaStreamParser {
    fn feed(&mut self, line: &str, progress: &ProgressSink<'_>) {
        let trimmed = line.trim();
        if trimmed.is_empty() {
            return;
        }
        let Ok(v) = serde_json::from_str::<Value>(trimmed) else {
            return;
        };
        if let Some(err) = v.get("error").and_then(Value::as_str) {
            self.error_message = Some(err.to_string());
            return;
        }
        if let Some(msg) = v.get("message") {
            if let Some(content) = msg.get("content").and_then(Value::as_str) {
                if !content.is_empty() {
                    self.accumulated.push_str(content);
                    if let Some(latest) = latest_progress_line(&self.accumulated) {
                        progress.emit(&latest);
                    }
                }
            }
            if let Some(thinking) = msg.get("thinking").and_then(Value::as_str) {
                if !thinking.trim().is_empty() && self.accumulated.is_empty() {
                    progress.emit("Thinking…");
                }
            }
        }
    }

    fn finish(self) -> Result<String> {
        if let Some(err) = self.error_message {
            return Err(Error(err));
        }
        let text = self.accumulated.trim().to_string();
        if text.is_empty() {
            return Err(Error("Ollama returned no message content".into()));
        }
        Ok(text)
    }
}

fn run_child_streaming<F>(
    mut cmd: Command,
    stdin_payload: Option<&str>,
    request_id: &str,
    active: &ActiveRuns,
    progress: &ProgressSink<'_>,
    mut on_stdout_line: F,
) -> Result<(bool, String)>
where
    F: FnMut(&str),
{
    cmd.env("PATH", augmented_path())
        .stdin(if stdin_payload.is_some() {
            Stdio::piped()
        } else {
            Stdio::null()
        })
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());

    let mut child = cmd
        .spawn()
        .map_err(|e| Error(format!("failed to start process: {e}")))?;
    let pid = child.id();
    if let Ok(mut map) = active.lock() {
        map.insert(request_id.to_string(), pid);
    }

    let stdout_pipe = child.stdout.take();
    let stderr_pipe = child.stderr.take();
    let stdin_pipe = child.stdin.take();

    let stderr_buf = Mutex::new(Vec::<String>::new());
    std::thread::scope(|s| {
        if let (Some(payload), Some(mut stdin)) = (stdin_payload, stdin_pipe) {
            s.spawn(move || {
                let _ = stdin.write_all(payload.as_bytes());
            });
        }
        let err_handle = stderr_pipe.map(|err| {
            let err_ref = &stderr_buf;
            s.spawn(move || {
                let mut reader = BufReader::new(err);
                let mut line = String::new();
                while reader.read_line(&mut line).unwrap_or(0) > 0 {
                    let trimmed = line.trim_end_matches(&['\r', '\n'][..]);
                    if !trimmed.is_empty() {
                        progress.emit(trimmed);
                        if let Ok(mut buf) = err_ref.lock() {
                            buf.push(trimmed.to_string());
                        }
                    }
                    line.clear();
                }
            })
        });

        if let Some(out) = stdout_pipe {
            let mut reader = BufReader::new(out);
            let mut line = String::new();
            while reader.read_line(&mut line).unwrap_or(0) > 0 {
                let trimmed = line.trim_end_matches(&['\r', '\n'][..]);
                on_stdout_line(trimmed);
                line.clear();
            }
        }

        if let Some(h) = err_handle {
            let _ = h.join();
        }
    });

    let status = child
        .wait()
        .map_err(|e| Error(format!("process error: {e}")))?;

    if let Ok(mut map) = active.lock() {
        map.remove(request_id);
    }

    let stderr_joined = stderr_buf
        .into_inner()
        .unwrap_or_default()
        .join("\n")
        .trim()
        .to_string();
    Ok((status.success(), stderr_joined))
}

fn clamp_arg_prompt(prompt: &str, max_bytes: usize) -> String {
    if prompt.len() <= max_bytes {
        return prompt.to_string();
    }
    // Preserve the tail (the active user prompt and recent turns) while capping
    // the total argv string comfortably under Linux's 128 KiB MAX_ARG_STRLEN.
    let marker = "\n...(context truncated)...\n";
    let keep = max_bytes.saturating_sub(marker.len());
    let mut start = prompt.len().saturating_sub(keep);
    while start < prompt.len() && !prompt.is_char_boundary(start) {
        start += 1;
    }
    format!("{marker}{}", &prompt[start..])
}

fn agy_args(model: &str, combined: &str, image_dirs: &[PathBuf]) -> Vec<String> {
    let prompt = clamp_arg_prompt(combined, 96 * 1024);
    let mut args = vec![
        "--model".to_string(),
        model.to_string(),
        "--output-format".to_string(),
        "stream-json".to_string(),
        "--disable-slash-commands".to_string(),
        "--dangerously-skip-permissions".to_string(),
    ];
    for dir in image_dirs {
        args.push("--add-dir".to_string());
        args.push(dir.to_string_lossy().into_owned());
    }
    args.push(format!("--print={prompt}"));
    args
}

fn claude_args(model: &str, image_dirs: &[PathBuf]) -> Vec<String> {
    let mut args = vec![
        "-p".to_string(),
        "--model".to_string(),
        model.to_string(),
        "--dangerously-skip-permissions".to_string(),
    ];
    for dir in image_dirs {
        args.push("--add-dir".to_string());
        args.push(dir.to_string_lossy().into_owned());
    }
    args.extend([
        "--output-format".to_string(),
        "stream-json".to_string(),
        "--verbose".to_string(),
        "--include-partial-messages".to_string(),
    ]);
    args
}

fn codex_args(model: &str, images: &[PathBuf], image_dirs: &[PathBuf]) -> Vec<String> {
    let mut args = vec!["exec".to_string()];
    for img in images {
        args.push("--image".to_string());
        args.push(img.to_string_lossy().into_owned());
    }
    for dir in image_dirs {
        args.push("--add-dir".to_string());
        args.push(dir.to_string_lossy().into_owned());
    }
    args.push("--dangerously-bypass-approvals-and-sandbox".to_string());
    args.push("--skip-git-repo-check".to_string());
    args.push("--json".to_string());
    if !model.is_empty() && model != "default" {
        args.push("-m".to_string());
        args.push(model.to_string());
    }
    args.push("-".to_string());
    args
}

fn opencode_args(model: &str, combined: &str, images: &[PathBuf]) -> Vec<String> {
    let prompt = clamp_arg_prompt(combined, 96 * 1024);
    let mut args = vec![
        "run".to_string(),
        "-m".to_string(),
        model.to_string(),
    ];
    for img in images {
        args.push("-f".to_string());
        args.push(img.to_string_lossy().into_owned());
    }
    args.push("--".to_string());
    args.push(prompt);
    args
}

fn shell_quote(s: &str) -> String {
    format!("'{}'", s.replace('\'', "'\\''"))
}

/// Resolves the writable install prefix for Origami Dev (`~/.local` by default,
/// or the prefix of the running `origamid` binary when installed under `$HOME`).
pub fn detect_install_prefix(ctx: &Ctx) -> PathBuf {
    if let Ok(p) = env::var("ORIGAMI_PREFIX") {
        if !p.trim().is_empty() {
            return PathBuf::from(p);
        }
    }
    if let Ok(exe) = env::current_exe() {
        if let Some(bin_dir) = exe.parent() {
            if bin_dir.file_name().and_then(|s| s.to_str()) == Some("bin") {
                if let Some(prefix) = bin_dir.parent() {
                    if prefix.starts_with(&ctx.home) {
                        return prefix.to_path_buf();
                    }
                }
            }
        }
    }
    ctx.home.join(".local")
}

/// Captures a fast fingerprint of the Origami repo (`HEAD` + dirty/untracked
/// file paths with size and mtime) so we know whether an AI prompt edited code.
pub fn repo_fingerprint(repo: &Path) -> String {
    let head = git_cmd(repo, &["rev-parse", "HEAD"]);
    let status = git_cmd(repo, &["status", "--porcelain", "--untracked-files=all"]);
    let mut lines = Vec::new();
    lines.push(format!("HEAD:{head}"));
    for entry in status.lines() {
        if entry.len() < 4 {
            continue;
        }
        let code = &entry[..2];
        let raw_path = entry[3..].trim();
        let path_str = raw_path
            .rsplit_once(" -> ")
            .map(|(_, p)| p)
            .unwrap_or(raw_path)
            .trim_matches('"');
        if path_str.starts_with("build/")
            || path_str.starts_with("build-dev/")
            || path_str.starts_with("target/")
        {
            continue;
        }
        let full = repo.join(path_str);
        let meta_sig = fs::metadata(&full)
            .map(|m| {
                let mtime = m
                    .modified()
                    .ok()
                    .and_then(|t| t.duration_since(UNIX_EPOCH).ok())
                    .map(|d| d.as_nanos())
                    .unwrap_or(0);
                format!("{}:{mtime}", m.len())
            })
            .unwrap_or_else(|_| "missing".to_string());
        lines.push(format!("{code}:{path_str}:{meta_sig}"));
    }
    lines.join("\n")
}

fn cache_has_prefix(build_dir: &Path, prefix: &Path) -> bool {
    let Ok(raw) = fs::read_to_string(build_dir.join("CMakeCache.txt")) else {
        return false;
    };
    let expected = format!("CMAKE_INSTALL_PREFIX:PATH={}", prefix.to_string_lossy());
    raw.lines().any(|l| l.trim() == expected)
}

fn auto_build_dev(
    repo: &Path,
    ctx: &Ctx,
    request_id: &str,
    active: &ActiveRuns,
    progress: &ProgressSink<'_>,
) -> Result<()> {
    let prefix = detect_install_prefix(ctx);
    let build_dir = repo.join("build-dev");
    if !cache_has_prefix(&build_dir, &prefix) {
        progress.emit("Configuring Origami Dev…");
        let mut cfg = Command::new("cmake");
        cfg.current_dir(repo).args([
            "--preset",
            "dev",
            &format!("-DCMAKE_INSTALL_PREFIX={}", prefix.to_string_lossy()),
            &repo.to_string_lossy(),
        ]);
        let mut last_out = String::new();
        let (ok, stderr) = run_child_streaming(cfg, None, request_id, active, progress, |line| {
            if !line.trim().is_empty() {
                last_out = line.trim().to_string();
                progress.emit(line);
            }
        })?;
        if !ok {
            let msg = if !stderr.is_empty() { stderr } else { last_out };
            return Err(Error(format!("CMake configure failed: {msg}")));
        }
    }

    progress.emit("Building Origami Dev…");
    let jobs = std::thread::available_parallelism()
        .map(|n| n.get())
        .unwrap_or(4)
        .to_string();
    let mut build = Command::new("cmake");
    build
        .current_dir(repo)
        .args(["--build", "--preset", "dev", "-j", &jobs]);
    let mut last_lines: Vec<String> = Vec::new();
    let (ok, stderr) = run_child_streaming(build, None, request_id, active, progress, |line| {
        let t = line.trim();
        if !t.is_empty() {
            progress.emit(t);
            last_lines.push(t.to_string());
            if last_lines.len() > 6 {
                last_lines.remove(0);
            }
        }
    })?;
    if !ok {
        let detail = if !stderr.is_empty() {
            stderr
                .lines()
                .rev()
                .find(|l| !l.trim().is_empty())
                .unwrap_or(&stderr)
                .to_string()
        } else {
            last_lines.last().cloned().unwrap_or_else(|| "build failed".into())
        };
        return Err(Error(detail));
    }
    Ok(())
}

/// Spawns a detached shell script that waits for the current `origami-dev`
/// window to exit, installs `build-dev` into the user prefix, restarts
/// `origamid`, and relaunches `origami-dev` on the requested page.
pub fn spawn_dev_relaunch(ctx: &Ctx, app_pid: i64, page: &str) -> Result<String> {
    let repo = find_origami_repo(&ctx.home)
        .ok_or_else(|| Error("Origami repository not found".into()))?;
    let build_dir = repo.join("build-dev");
    if !build_dir.is_dir() {
        return Err(Error("Origami Dev build directory not found".into()));
    }
    let prefix = detect_install_prefix(ctx);
    let safe_page: String = page
        .chars()
        .filter(|c| c.is_ascii_alphanumeric() || *c == '-' || *c == '_')
        .collect();
    let target_page = if safe_page.is_empty() {
        "ai".to_string()
    } else {
        safe_page
    };

    fs::create_dir_all(&ctx.state).map_err(|e| Error(e.to_string()))?;
    let script_path = ctx.state.join("dev-relaunch.sh");
    let log_path = ctx.state.join("dev-relaunch.log");
    let lock_path = ctx.state.join("dev-relaunch.lock");
    let app_pid_str = if app_pid > 1 {
        app_pid.to_string()
    } else {
        String::new()
    };

    let script = format!(
        r#"#!/usr/bin/env bash
set -euo pipefail
LOG={log}
LOCK={lock}
BUILD_DIR={build_dir}
PREFIX={prefix}
APP_PID={app_pid}
PAGE={page}

exec >"$LOG" 2>&1
if command -v flock >/dev/null 2>&1; then
  exec 9>"$LOCK"
  flock -x 9
fi
echo "=== Origami Dev auto-relaunch $(date -Is) ==="

stop_all_dev() {{
  if [[ -n $APP_PID ]]; then
    kill -TERM "$APP_PID" 2>/dev/null || true
  fi
  pkill -TERM -x origami-dev 2>/dev/null || true
  pkill -TERM -f '/origami-dev([[:space:]]|$)' 2>/dev/null || true
  for _ in $(seq 1 25); do
    if ! pgrep -x origami-dev >/dev/null 2>&1 && ! pgrep -f '/origami-dev([[:space:]]|$)' >/dev/null 2>&1; then
      return 0
    fi
    sleep 0.1
  done
  pkill -KILL -x origami-dev 2>/dev/null || true
  pkill -KILL -f '/origami-dev([[:space:]]|$)' 2>/dev/null || true
  sleep 0.2
}}

stop_all_dev

stop_daemons() {{
  pkill -TERM -x origamid 2>/dev/null || true
  pkill -TERM -x origami-bar 2>/dev/null || true
  pkill -TERM -x origami-flyout 2>/dev/null || true
  pkill -TERM -x origami-spotlight 2>/dev/null || true
  pkill -TERM -x origami-snap 2>/dev/null || true
  pkill -TERM -x origami-prism 2>/dev/null || true
  for _ in $(seq 1 15); do
    pgrep -x origamid >/dev/null 2>&1 || break
    sleep 0.1
  done
  pkill -KILL -x origamid 2>/dev/null || true
  sleep 0.2
}}

stop_daemons

cmake --install "$BUILD_DIR" --prefix "$PREFIX"

# Stop again after install in case D-Bus reactivated the old origamid during install.
stop_daemons

if command -v busctl >/dev/null 2>&1; then
  busctl --user call org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus StartServiceByName su io.github.shaddickdev.Origami 0 >/dev/null 2>&1 || true
fi
if ! pgrep -x origamid >/dev/null 2>&1 && [[ -x "$PREFIX/bin/origamid" ]]; then
  nohup "$PREFIX/bin/origamid" serve >/dev/null 2>&1 </dev/null &
  sleep 0.3
fi
if [[ -x "$PREFIX/bin/origamid" ]]; then
  "$PREFIX/bin/origamid" module sync || true
fi

if [[ -x "$PREFIX/bin/origami-dev" ]]; then
  if command -v systemd-run >/dev/null 2>&1; then
    systemd-run --user --collect --quiet --slice=app-graphical.slice --description="Origami Dev" -- "$PREFIX/bin/origami-dev" --page "$PAGE"
  else
    nohup "$PREFIX/bin/origami-dev" --page "$PAGE" >/dev/null 2>&1 </dev/null &
  fi
fi
echo "=== Origami Dev relaunched $(date -Is) ==="
"#,
        log = shell_quote(&log_path.to_string_lossy()),
        lock = shell_quote(&lock_path.to_string_lossy()),
        build_dir = shell_quote(&build_dir.to_string_lossy()),
        prefix = shell_quote(&prefix.to_string_lossy()),
        app_pid = shell_quote(&app_pid_str),
        page = shell_quote(&target_page),
    );

    fs::write(&script_path, script.as_bytes()).map_err(|e| Error(e.to_string()))?;
    let _ = fs::set_permissions(&script_path, fs::Permissions::from_mode(0o700));

    let script_str = script_path.to_string_lossy().into_owned();
    let spawned = if let Some(sr) = find_cli("systemd-run") {
        Command::new(sr)
            .args([
                "--user",
                "--collect",
                "--quiet",
                "--description=Origami Dev Relaunch",
                "--",
                "bash",
                &script_str,
            ])
            .env("PATH", augmented_path())
            .stdin(Stdio::null())
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .spawn()
    } else if let Some(setsid) = find_cli("setsid") {
        Command::new(setsid)
            .args(["-f", "bash", &script_str])
            .env("PATH", augmented_path())
            .stdin(Stdio::null())
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .spawn()
    } else {
        Command::new("bash")
            .arg(&script_str)
            .env("PATH", augmented_path())
            .stdin(Stdio::null())
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .spawn()
    };
    spawned.map_err(|e| Error(format!("failed to start dev relauncher: {e}")))?;
    Ok("relaunching".to_string())
}

/// Runs a prompt through the requested provider & model with live context,
/// streaming single-line progress updates as the agent works, and automatically
/// building Origami Dev when the prompt edits the repository.
pub fn run_prompt(
    ctx: &Ctx,
    req: &PromptRequest,
    active: &ActiveRuns,
    on_progress: &(dyn Fn(&str) + Send + Sync),
) -> PromptReply {
    let started = Instant::now();
    let progress = ProgressSink::new(on_progress);
    progress.emit("Gathering desktop & codebase context…");

    let snapshot = build_context(ctx, req.include_desktop, req.include_codebase);
    let repo_dir = req
        .include_codebase
        .then(|| find_origami_repo(&ctx.home))
        .flatten();
    let (_, _, login) = github_identity();
    let author = repo_dir.as_deref()
        .map(|repo| git_cmd(repo, &["config", "--get", "user.name"]))
        .unwrap_or_default();
    let system = build_system_instructions(&snapshot, &identity_context(&login, &author));
    let chat_prompt = github_chat_prompt(&req.prompt);
    let fp_before = repo_dir.as_deref().map(repo_fingerprint);

    let attached_images = valid_image_paths(&req.images);
    let mut all_image_paths = attached_images.clone();
    for turn in req.history.iter().rev().take(12) {
        for p in valid_image_paths(&turn.images) {
            if !all_image_paths.contains(&p) {
                all_image_paths.push(p);
            }
        }
    }
    let image_dirs = unique_parent_dirs(&all_image_paths);

    progress.emit(&format!("Starting {} ({})…", req.provider, req.model));

    let result: Result<String> = match req.provider.as_str() {
        "agy" => {
            if let Some(bin) = find_cli("agy") {
                let mut cmd = Command::new(bin);
                let combined = build_cli_prompt(&system, &req.history, &chat_prompt, &attached_images);
                cmd.args(agy_args(&req.model, &combined, &image_dirs));
                if let Some(dir) = &repo_dir {
                    cmd.current_dir(dir);
                }
                let mut parser = AgyStreamParser::default();
                run_child_streaming(cmd, None, &req.request_id, active, &progress, |line| {
                    parser.feed(line, &progress);
                })
                .and_then(|(ok, stderr)| {
                    let parsed = parser.finish();
                    if !ok {
                        match parsed {
                            Err(e) => Err(e),
                            Ok(out) => Err(Error(if !stderr.is_empty() {
                                stderr
                            } else if !out.is_empty() {
                                out
                            } else {
                                "agy exited with an error".into()
                            })),
                        }
                    } else {
                        parsed.map(|out| if out.is_empty() && !stderr.is_empty() { stderr } else { out })
                    }
                })
            } else {
                Err(Error("`agy` CLI not found".into()))
            }
        }
        "claude" => {
            if let Some(bin) = find_cli("claude") {
                let mut cmd = Command::new(bin);
                cmd.args(claude_args(&req.model, &image_dirs));
                if let Some(dir) = &repo_dir {
                    cmd.current_dir(dir);
                }
                let combined = build_cli_prompt(&system, &req.history, &chat_prompt, &attached_images);
                let mut parser = ClaudeStreamParser::default();
                run_child_streaming(
                    cmd,
                    Some(&combined),
                    &req.request_id,
                    active,
                    &progress,
                    |line| parser.feed(line, &progress),
                )
                .and_then(|(ok, stderr)| {
                    let parsed = parser.finish();
                    if !ok {
                        match parsed {
                            Err(e) => Err(e),
                            Ok(out) => Err(Error(if !stderr.is_empty() {
                                stderr
                            } else if !out.is_empty() {
                                out
                            } else {
                                "claude exited with an error".into()
                            })),
                        }
                    } else {
                        parsed.map(|out| if out.is_empty() && !stderr.is_empty() { stderr } else { out })
                    }
                })
            } else {
                Err(Error("`claude` CLI not found".into()))
            }
        }
        "codex" => {
            if let Some(bin) = find_cli("codex") {
                let mut cmd = Command::new(bin);
                cmd.args(codex_args(&req.model, &attached_images, &image_dirs));
                if let Some(dir) = &repo_dir {
                    cmd.current_dir(dir);
                }
                let combined = build_cli_prompt(&system, &req.history, &chat_prompt, &attached_images);
                let mut parser = CodexStreamParser::default();
                run_child_streaming(
                    cmd,
                    Some(&combined),
                    &req.request_id,
                    active,
                    &progress,
                    |line| parser.feed(line, &progress),
                )
                .and_then(|(ok, stderr)| {
                    let parsed = parser.finish();
                    if !ok {
                        match parsed {
                            Err(e) => Err(e),
                            Ok(out) => Err(Error(if !stderr.is_empty() {
                                stderr
                            } else if !out.is_empty() {
                                out
                            } else {
                                "codex exited with an error".into()
                            })),
                        }
                    } else {
                        parsed.map(|out| if out.is_empty() && !stderr.is_empty() { stderr } else { out })
                    }
                })
            } else {
                Err(Error("`codex` CLI not found".into()))
            }
        }
        "opencode" => {
            if let Some(bin) = find_cli("opencode") {
                let mut cmd = Command::new(bin);
                let combined = build_cli_prompt(&system, &req.history, &chat_prompt, &attached_images);
                cmd.args(opencode_args(&req.model, &combined, &attached_images));
                if let Some(dir) = &repo_dir {
                    cmd.current_dir(dir);
                }
                let mut lines = Vec::new();
                run_child_streaming(cmd, None, &req.request_id, active, &progress, |line| {
                    lines.push(line.to_string());
                    progress.emit(line);
                })
                .and_then(|(ok, stderr)| {
                    let stdout = lines.join("\n").trim().to_string();
                    if !ok {
                        Err(Error(if !stderr.is_empty() {
                            stderr
                        } else if !stdout.is_empty() {
                            stdout
                        } else {
                            "opencode exited with an error".into()
                        }))
                    } else if stdout.is_empty() && !stderr.is_empty() {
                        Ok(stderr)
                    } else {
                        Ok(stdout)
                    }
                })
            } else {
                Err(Error("`opencode` CLI not found".into()))
            }
        }
        "ollama" => {
            // An earlier screenshot should not break later text prompts on a text-only model.
            let omit_history_images = attached_images.is_empty() && !all_image_paths.is_empty()
                && Command::new("curl")
                    .args(["-fsS", "--max-time", "3", "--json"])
                    .arg(json!({"model": req.model}).to_string())
                    .arg("http://127.0.0.1:11434/api/show")
                    .output().ok()
                    .and_then(|out| serde_json::from_slice::<Value>(&out.stdout).ok())
                    .is_some_and(|info| info["capabilities"].as_array()
                        .is_some_and(|caps| !caps.iter().any(|cap| cap == "vision")));
            let system = format!("{system}\nAlways answer the user's question in plain text first. Never return an empty actions block. You can propose actions for approval but cannot directly execute commands or edit files.");
            let mut messages = vec![json!({ "role": "system", "content": system })];
            for turn in req.history.iter().rev().take(12).rev() {
                let mut msg = json!({ "role": turn.role, "content": turn.content });
                if omit_history_images && !turn.images.is_empty() {
                    msg["content"] = json!(format!("{}\n[Earlier image omitted]", turn.content));
                } else {
                    let images = read_images_base64(&valid_image_paths(&turn.images));
                    if !images.is_empty() {
                        msg["images"] = json!(images);
                    }
                }
                messages.push(msg);
            }
            let mut user_msg = json!({ "role": "user", "content": chat_prompt });
            let cur_imgs = read_images_base64(&attached_images);
            if !cur_imgs.is_empty() {
                user_msg["images"] = json!(cur_imgs);
            }
            messages.push(user_msg);
            let body = json!({
                "model": req.model,
                "messages": messages,
                "stream": true,
            })
            .to_string();
            let mut cmd = Command::new("curl");
            cmd.args([
                "-N",
                "-sS", "--fail-with-body",
                "--max-time",
                "180",
                "-H",
                "Content-Type: application/json",
                "-d",
                "@-",
                "http://127.0.0.1:11434/api/chat",
            ]);
            let mut parser = OllamaStreamParser::default();
            run_child_streaming(
                cmd,
                Some(&body),
                &req.request_id,
                active,
                &progress,
                |line| parser.feed(line, &progress),
            )
            .and_then(|(ok, stderr)| {
                if let Some(err) = parser.error_message.take() {
                    if err.contains("does not support multimodal") {
                        return Err(Error(format!("{} cannot read images. Choose a vision model or send text without screenshots.", req.model)));
                    }
                    return Err(Error(err));
                }
                if !ok {
                    Err(Error(if !stderr.is_empty() {
                        stderr
                    } else {
                        "Ollama request failed".into()
                    }))
                } else {
                    parser.finish()
                }
            })
        }
        other => Err(Error(format!("unknown AI provider: {other}"))),
    };

    let mut dev_rebuild_ready = false;
    let mut dev_rebuild_note = String::new();

    if result.is_ok() {
        if let (Some(dir), Some(before)) = (repo_dir.as_deref(), fp_before.as_deref()) {
            let after = repo_fingerprint(dir);
            if before != after {
                match auto_build_dev(dir, ctx, &req.request_id, active, &progress) {
                    Ok(()) => {
                        dev_rebuild_ready = true;
                        dev_rebuild_note = "Installing & relaunching Origami Dev…".to_string();
                        progress.emit(&dev_rebuild_note);
                    }
                    Err(e) => {
                        dev_rebuild_note = format!("Auto-update build failed: {}", e.0);
                    }
                }
            }
        }
    }

    let elapsed_ms = started.elapsed().as_millis() as u64;
    let parsed = result.and_then(|raw| {
        let (reply, actions) = extract_actions(&raw);
        if req.provider == "ollama" && reply.is_empty() && actions.is_empty() {
            return Err(Error("Ollama returned an empty action block. Try rephrasing the prompt.".into()));
        }
        Ok((reply, actions))
    });
    match parsed {
        Ok((reply, actions)) => {
            PromptReply {
                request_id: req.request_id.clone(),
                ok: true,
                provider: req.provider.clone(),
                model: req.model.clone(),
                reply,
                error: String::new(),
                elapsed_ms,
                context_summary: snapshot.summary,
                actions,
                dev_rebuild_ready,
                dev_rebuild_note,
            }
        }
        Err(e) => PromptReply {
            request_id: req.request_id.clone(),
            ok: false,
            provider: req.provider.clone(),
            model: req.model.clone(),
            reply: String::new(),
            error: e.0,
            elapsed_ms,
            context_summary: snapshot.summary,
            actions: Vec::new(),
            dev_rebuild_ready: false,
            dev_rebuild_note: String::new(),
        },
    }
}

/// Cancels an in-flight prompt process by sending SIGTERM.
pub fn cancel_prompt(request_id: &str, active: &ActiveRuns) -> bool {
    let pid = active
        .lock()
        .ok()
        .and_then(|mut map| map.remove(request_id));
    if let Some(pid) = pid {
        let _ = Command::new("kill")
            .args(["-TERM", &pid.to_string()])
            .stdin(Stdio::null())
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .status();
        return true;
    }
    false
}

fn write_setting_to_file(path: &Path, key: &str, value: &Value) -> Result<()> {
    if key.is_empty() || key.len() > 120 || !key.chars().all(|c| c.is_ascii_alphanumeric() || c == '.' || c == '_' || c == '-') {
        return Err(Error(format!("invalid setting key: {key}")));
    }
    if let Some(parent) = path.parent() {
        fs::create_dir_all(parent).map_err(|e| Error(e.to_string()))?;
    }
    let mut doc: serde_json::Map<String, Value> = fs::read(path)
        .ok()
        .and_then(|b| serde_json::from_slice(&b).ok())
        .unwrap_or_default();
    doc.insert(key.to_string(), value.clone());
    let pretty = serde_json::to_string_pretty(&Value::Object(doc)).map_err(|e| Error(e.to_string()))?;
    fs::write(path, pretty + "\n").map_err(|e| Error(e.to_string()))?;
    Ok(())
}

/// Applies a list of AI-proposed Origami/desktop actions and syncs modules.
pub fn apply_actions(ctx: &Ctx, actions: &[AiAction]) -> ActionReport {
    let mut applied = Vec::new();
    let mut failed = Vec::new();
    let mut needs_sync = false;
    let mut reload_settings = false;
    let mut push_summary: Option<String> = None;
    let settings_path = ctx.config.join("settings.json");

    for a in actions {
        let mut desc = if a.label.is_empty() {
            a.kind.clone()
        } else {
            a.label.clone()
        };
        let res: Result<()> = match a.kind.as_str() {
            "set_setting" => {
                write_setting_to_file(&settings_path, &a.key, &a.value).map(|()| {
                    needs_sync = true;
                    reload_settings = true;
                })
            }
            "set_theme" => Desktop::from_env().set_theme(&a.theme),
            "set_module" => {
                let on = a.enabled.unwrap_or(true);
                Origami::open(ctx.clone(), Session::detect()).and_then(|mut o| {
                    if on {
                        o.add(&a.id).map(|_| ())
                    } else {
                        o.remove(&a.id, false).map(|_| ())
                    }
                })
            }
            "focus_workspace" => compositor::backend()
                .and_then(|b| b.focus_workspace(&a.workspace)),
            "focus_window" => compositor::backend()
                .and_then(|b| b.focus_window(&a.window)),
            "move_window" => compositor::backend()
                .and_then(|b| b.move_window_to_workspace(&a.window, &a.workspace)),
            "set_display" => {
                let part = match a.what.as_str() {
                    "mode" | "resolution" => Ok(DisplayPart::Mode),
                    "scale" | "scaling" => Ok(DisplayPart::Scale),
                    "rotation" | "rotate" => Ok(DisplayPart::Rotation),
                    other => Err(Error(format!("unknown display field: {other}"))),
                };
                part.and_then(|p| {
                    Desktop::from_env().set_display(&a.name, p, a.value.as_str().unwrap_or(""))
                })
            }
            "push_main" => {
                let hint = if !a.message.trim().is_empty() {
                    a.message.as_str()
                } else {
                    a.label.as_str()
                };
                let report = push_origami_main(ctx, hint, &|_| {});
                if report.ok {
                    if !report.summary.is_empty() {
                        desc = report.summary.clone();
                        push_summary = Some(report.summary);
                    }
                    Ok(())
                } else {
                    Err(Error(if report.error.is_empty() {
                        "Push to main failed".into()
                    } else {
                        report.error
                    }))
                }
            }
            "shell" => {
                if a.command.trim().is_empty() {
                    Err(Error("empty shell command".into()))
                } else {
                    Command::new("bash")
                        .args(["-lc", &a.command])
                        .env("PATH", augmented_path())
                        .stdin(Stdio::null())
                        .output()
                        .map_err(|e| Error(e.to_string()))
                        .and_then(|out| {
                            if out.status.success() {
                                Ok(())
                            } else {
                                let err = String::from_utf8_lossy(&out.stderr).trim().to_string();
                                Err(Error(if err.is_empty() {
                                    format!("command exited with {}", out.status)
                                } else {
                                    err
                                }))
                            }
                        })
                }
            }
            other => Err(Error(format!("unsupported action type: {other}"))),
        };
        match res {
            Ok(()) => applied.push(desc),
            Err(e) => failed.push(format!("{desc}: {}", e.0)),
        }
    }

    if needs_sync {
        if let Ok(mut o) = Origami::open(ctx.clone(), Session::detect()) {
            let _ = o.sync(None);
        }
    }

    let ok = failed.is_empty();
    let summary = if ok {
        if applied.len() == 1 {
            push_summary.unwrap_or_else(|| format!("Applied {} action(s).", applied.len()))
        } else {
            format!("Applied {} action(s).", applied.len())
        }
    } else if applied.is_empty() {
        format!("Failed: {}", failed.join("; "))
    } else {
        format!(
            "Applied {}, failed {}: {}",
            applied.len(),
            failed.len(),
            failed.join("; ")
        )
    };
    ActionReport {
        ok,
        summary,
        applied,
        failed,
        reload_settings,
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct GithubStatus {
    pub cli_available: bool,
    pub logged_in: bool,
    pub account: String,
    pub repo_found: bool,
    pub branch: String,
    pub dirty: bool,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct PushReport {
    pub ok: bool,
    pub commit: String,
    pub summary: String,
    pub error: String,
}

fn parse_gh_auth_account(text: &str) -> Option<String> {
    for line in text.lines() {
        let trimmed = line.trim();
        for marker in ["Logged in to github.com account ", "Logged in to github.com as "] {
            if let Some(rest) = trimmed.split_once(marker).map(|(_, r)| r) {
                let acct = rest
                    .split_whitespace()
                    .next()
                    .unwrap_or("")
                    .trim_matches(|c: char| !c.is_ascii_alphanumeric() && c != '-' && c != '_');
                if !acct.is_empty() {
                    return Some(acct.to_string());
                }
            }
        }
    }
    None
}

fn parse_gh_device_code(text: &str) -> Option<String> {
    for token in text.split(|c: char| !c.is_ascii_alphanumeric() && c != '-') {
        let bytes = token.as_bytes();
        if bytes.len() == 9
            && bytes[4] == b'-'
            && bytes[..4].iter().all(|b| b.is_ascii_uppercase() || b.is_ascii_digit())
            && bytes[5..].iter().all(|b| b.is_ascii_uppercase() || b.is_ascii_digit())
            && bytes.iter().any(|b| b.is_ascii_digit())
        {
            return Some(token.to_string());
        }
    }
    None
}

fn parse_gh_device_url(text: &str) -> Option<String> {
    for token in text.split_whitespace() {
        let cleaned = token.trim_matches(|c: char| c == ',' || c == '.' || c == ')' || c == '(');
        if cleaned.starts_with("https://") {
            return Some(cleaned.to_string());
        }
    }
    None
}

fn github_identity() -> (bool, bool, String) {
    let gh = find_cli("gh");
    let cli_available = gh.is_some();
    let mut logged_in = false;
    let mut account = String::new();

    if let Some(bin) = gh {
        if let Ok(out) = Command::new(bin)
            .args(["auth", "status", "--active", "--hostname", "github.com"])
            .env("PATH", augmented_path())
            .stdin(Stdio::null())
            .output()
        {
            let combined = format!(
                "{}\n{}",
                String::from_utf8_lossy(&out.stdout),
                String::from_utf8_lossy(&out.stderr)
            );
            if out.status.success() {
                logged_in = true;
                account = parse_gh_auth_account(&combined).unwrap_or_default();
            }
        }
    }

    (cli_available, logged_in, account)
}

/// Checks whether the `gh` CLI is signed in to github.com and inspects the
/// Origami repository branch/dirty state.
pub fn github_status(ctx: &Ctx) -> GithubStatus {
    let (cli_available, logged_in, mut account) = github_identity();
    if logged_in && account.is_empty() {
        account = "github".to_string();
    }
    let mut repo_found = false;
    let mut branch = String::new();
    let mut dirty = false;
    if let Some(repo) = find_origami_repo(&ctx.home) {
        repo_found = true;
        branch = git_cmd(&repo, &["rev-parse", "--abbrev-ref", "HEAD"]);
        dirty = !git_cmd(&repo, &["status", "--porcelain"]).is_empty();
    }

    GithubStatus {
        cli_available,
        logged_in,
        account,
        repo_found,
        branch,
        dirty,
    }
}

/// Runs GitHub browser OAuth device login via `gh auth login --web`, invoking
/// `on_code(one_time_code, url)` as soon as GitHub issues the device code so
/// the GUI can copy it and open the browser.
pub fn github_login(
    ctx: &Ctx,
    on_code: &(dyn Fn(&str, &str) + Send + Sync),
) -> Result<String> {
    let bin = find_cli("gh").ok_or_else(|| Error("GitHub CLI (`gh`) is not installed".into()))?;
    let mut cmd = Command::new(&bin);
    cmd.args([
        "auth",
        "login",
        "--hostname",
        "github.com",
        "--git-protocol",
        "https",
        "--web",
        "--skip-ssh-key",
    ])
    .env("PATH", augmented_path())
    .env("GH_BROWSER", "true")
    .env("BROWSER", "true")
    .stdin(Stdio::piped())
    .stdout(Stdio::piped())
    .stderr(Stdio::piped());

    let mut child = cmd
        .spawn()
        .map_err(|e| Error(format!("failed to start `gh auth login`: {e}")))?;

    let stdout_pipe = child.stdout.take();
    let stderr_pipe = child.stderr.take();
    let stdin_pipe = child.stdin.take();

    let state = Mutex::new((None::<String>, None::<String>, false));
    let log_lines = Mutex::new(Vec::<String>::new());

    let handle_line = |raw: &str| {
        let clean = strip_ansi(raw);
        let trimmed = clean.trim();
        if trimmed.is_empty() {
            return;
        }
        if let Ok(mut logs) = log_lines.lock() {
            logs.push(trimmed.to_string());
        }
        let mut emit_pair: Option<(String, String)> = None;
        if let Ok(mut st) = state.lock() {
            if st.0.is_none() {
                if let Some(c) = parse_gh_device_code(trimmed) {
                    st.0 = Some(c);
                }
            }
            if st.1.is_none() {
                if let Some(u) = parse_gh_device_url(trimmed) {
                    st.1 = Some(u);
                }
            }
            if !st.2 {
                if let (Some(code), Some(url)) = (st.0.clone(), st.1.clone()) {
                    st.2 = true;
                    emit_pair = Some((code, url));
                }
            }
        }
        if let Some((code, url)) = emit_pair {
            on_code(&code, &url);
        }
    };

    std::thread::scope(|s| {
        if let Some(mut stdin) = stdin_pipe {
            s.spawn(move || {
                let _ = stdin.write_all(b"y\n\n");
            });
        }
        let err_h = stderr_pipe.map(|err| {
            s.spawn(move || {
                let mut reader = BufReader::new(err);
                let mut line = String::new();
                while reader.read_line(&mut line).unwrap_or(0) > 0 {
                    handle_line(&line);
                    line.clear();
                }
            })
        });
        if let Some(out) = stdout_pipe {
            let mut reader = BufReader::new(out);
            let mut line = String::new();
            while reader.read_line(&mut line).unwrap_or(0) > 0 {
                handle_line(&line);
                line.clear();
            }
        }
        if let Some(h) = err_h {
            let _ = h.join();
        }
    });

    // If a code was seen without an explicit URL line, still notify with the default GitHub device URL.
    if let Ok(mut st) = state.lock() {
        if !st.2 {
            if let Some(code) = st.0.clone() {
                st.2 = true;
                on_code(&code, "https://github.com/login/device");
            }
        }
    }

    let status = child
        .wait()
        .map_err(|e| Error(format!("`gh auth login` failed: {e}")))?;

    if !status.success() {
        let msg = log_lines
            .into_inner()
            .unwrap_or_default()
            .into_iter()
            .rev()
            .find(|l| !l.trim().is_empty())
            .unwrap_or_else(|| format!("GitHub sign-in exited with {status}"));
        return Err(Error(msg));
    }

    let _ = Command::new(&bin)
        .args(["auth", "setup-git", "--hostname", "github.com"])
        .env("PATH", augmented_path())
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .status();

    let st = github_status(ctx);
    Ok(if st.account.is_empty() {
        "github".to_string()
    } else {
        st.account
    })
}

/// Logs out the active `github.com` account in `gh`.
pub fn github_logout(ctx: &Ctx) -> Result<()> {
    let bin = find_cli("gh").ok_or_else(|| Error("GitHub CLI (`gh`) is not installed".into()))?;
    let st = github_status(ctx);
    if !st.logged_in {
        return Ok(());
    }
    let mut cmd = Command::new(bin);
    cmd.args(["auth", "logout", "--hostname", "github.com"]);
    if !st.account.is_empty() && st.account != "github" {
        cmd.args(["--user", &st.account]);
    }
    cmd.env("PATH", augmented_path())
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());
    let mut child = cmd.spawn().map_err(|e| Error(e.to_string()))?;
    if let Some(mut stdin) = child.stdin.take() {
        let _ = stdin.write_all(b"y\n");
    }
    let out = child.wait_with_output().map_err(|e| Error(e.to_string()))?;
    if !out.status.success() {
        let err = String::from_utf8_lossy(&out.stderr).trim().to_string();
        return Err(Error(if err.is_empty() {
            "GitHub sign-out failed".into()
        } else {
            err
        }));
    }
    Ok(())
}

fn push_error(message: String) -> Error {
    if message.contains("workflow") && message.contains("without") &&
        (message.contains("scope") || message.contains("permission"))
    {
        return Error(format!(
            "GitHub requires workflow access. Run gh auth refresh -h github.com -s workflow, approve in the browser, then retry Push to main.\n{message}"
        ));
    }
    Error(message)
}

fn git_run(repo: &Path, args: &[&str]) -> Result<String> {
    let out = Command::new("git")
        .args(args)
        .current_dir(repo)
        .env("PATH", augmented_path())
        .env("GIT_TERMINAL_PROMPT", "0")
        .stdin(Stdio::null())
        .output()
        .map_err(|e| Error(format!("git failed: {e}")))?;
    let stdout = String::from_utf8_lossy(&out.stdout).trim().to_string();
    let stderr = String::from_utf8_lossy(&out.stderr).trim().to_string();
    if !out.status.success() {
        let msg = if !stderr.is_empty() {
            stderr
        } else if !stdout.is_empty() {
            stdout
        } else {
            format!("git {} failed ({})", args.join(" "), out.status)
        };
        return Err(Error(msg));
    }
    Ok(stdout)
}

fn build_commit_message(hint: &str, staged_files: &[&str]) -> String {
    let cleaned = hint.split_whitespace().collect::<Vec<_>>().join(" ");
    if !cleaned.is_empty() {
        let mut msg: String = cleaned.chars().take(68).collect();
        if cleaned.chars().count() > 68 {
            msg.push('…');
        }
        return msg;
    }
    let names: Vec<&str> = staged_files
        .iter()
        .take(3)
        .map(|p| short_path(p))
        .collect();
    if names.is_empty() {
        "Update Origami".to_string()
    } else if staged_files.len() > 3 {
        format!("Update Origami ({}, +{} more)", names.join(", "), staged_files.len() - 3)
    } else {
        format!("Update Origami ({})", names.join(", "))
    }
}

fn is_dev_ai_commit_hint(hint: &str) -> bool {
    let lower = hint.to_ascii_lowercase();
    [
        "ai prompter",
        "prompter",
        "origami dev",
        "origami-dev",
        "dev ai",
        "dev-ai",
        "auto apply",
        "auto-apply",
        "push to main",
        "never ship to main",
    ]
    .iter()
    .any(|needle| lower.contains(needle))
}

fn build_main_commit_message(hint: &str, staged_files: &[&str]) -> String {
    if is_dev_ai_commit_hint(hint) {
        build_commit_message("", staged_files)
    } else {
        build_commit_message(hint, staged_files)
    }
}

const DEV_ONLY_PATHS: &[&str] = &[
    "app/dev",
    "crates/origamid/src/ai_dev.rs",
    "crates/origamid/src/ai_dev",
    "scripts/origami-build.sh",
    "CMakePresets.json",
];

const FORBIDDEN_MAIN_PATH_TOKENS: &[&str] = &["app/dev", "ai_dev", "aiprompter", "origami-dev"];

const FORBIDDEN_MAIN_CONTENT_TOKENS: &[&str] = &[
    "ORIGAMI_DEV_BUILD",
    "origami-dev",
    "dev-ai",
    "ai_dev",
    "AiPrompterPage",
    "aiprompterpage",
    "AiService",
    "io.github.shaddickdev.Origami.Ai1",
    "io.github.shaddickdev.Origami.Dev.App",
];

fn strip_cpp_dev_blocks(content: &str) -> String {
    #[derive(Clone, Copy, PartialEq, Eq)]
    enum Mode {
        Normal,
        SkippingIf,
        KeepingElse,
    }

    let trailing_newline = content.ends_with('\n');
    let mut out: Vec<&str> = Vec::new();
    let mut mode = Mode::Normal;
    let mut nest: usize = 0;

    for line in content.lines() {
        let trimmed = line.trim();
        match mode {
            Mode::Normal => {
                if trimmed == "#ifdef ORIGAMI_DEV_BUILD"
                    || trimmed == "#if defined(ORIGAMI_DEV_BUILD)"
                {
                    mode = Mode::SkippingIf;
                    nest = 0;
                } else {
                    out.push(line);
                }
            }
            Mode::SkippingIf => {
                if trimmed.starts_with("#if ")
                    || trimmed.starts_with("#ifdef ")
                    || trimmed.starts_with("#ifndef ")
                {
                    nest += 1;
                } else if trimmed == "#else" && nest == 0 {
                    mode = Mode::KeepingElse;
                } else if trimmed.starts_with("#endif") {
                    if nest == 0 {
                        mode = Mode::Normal;
                    } else {
                        nest -= 1;
                    }
                }
            }
            Mode::KeepingElse => {
                if trimmed.starts_with("#if ")
                    || trimmed.starts_with("#ifdef ")
                    || trimmed.starts_with("#ifndef ")
                {
                    nest += 1;
                    out.push(line);
                } else if trimmed.starts_with("#endif") {
                    if nest == 0 {
                        mode = Mode::Normal;
                    } else {
                        nest -= 1;
                        out.push(line);
                    }
                } else {
                    out.push(line);
                }
            }
        }
    }

    let mut joined = out.join("\n");
    if trailing_newline && !joined.is_empty() {
        joined.push('\n');
    }
    joined
}

fn strip_cmake_dev_blocks(content: &str) -> String {
    #[derive(Clone, Copy, PartialEq, Eq)]
    enum Mode {
        Normal,
        SkippingIf,
        KeepingElse,
    }

    let trailing_newline = content.ends_with('\n');
    let mut out: Vec<String> = Vec::new();
    let mut mode = Mode::Normal;
    let mut nest: usize = 0;

    for line in content.lines() {
        let trimmed = line.trim();
        match mode {
            Mode::Normal => {
                if trimmed.starts_with("option(ORIGAMI_DEV_BUILD ")
                    || trimmed == "set(origamid_features \"\")"
                {
                    continue;
                }
                if trimmed == "if(ORIGAMI_DEV_BUILD)" {
                    mode = Mode::SkippingIf;
                    nest = 0;
                    continue;
                }
                out.push(line.replace(" ${origamid_features}", ""));
            }
            Mode::SkippingIf => {
                if trimmed.starts_with("if(") {
                    nest += 1;
                } else if trimmed == "else()" && nest == 0 {
                    mode = Mode::KeepingElse;
                } else if trimmed == "endif()" {
                    if nest == 0 {
                        mode = Mode::Normal;
                    } else {
                        nest -= 1;
                    }
                }
            }
            Mode::KeepingElse => {
                if trimmed.starts_with("if(") {
                    nest += 1;
                    out.push(line.to_string());
                } else if trimmed == "endif()" {
                    if nest == 0 {
                        mode = Mode::Normal;
                    } else {
                        nest -= 1;
                        out.push(line.to_string());
                    }
                } else {
                    let unindented = line.strip_prefix("  ").unwrap_or(line);
                    out.push(unindented.replace(" ${origamid_features}", ""));
                }
            }
        }
    }

    let mut joined = out.join("\n");
    if trailing_newline && !joined.is_empty() {
        joined.push('\n');
    }
    joined
}

fn scan_rust_delimiters(
    line: &str,
    brace_depth: &mut usize,
    paren_depth: &mut usize,
    bracket_depth: &mut usize,
    top_level_brace: &mut bool,
) -> Option<char> {
    let bytes = line.as_bytes();
    let mut i = 0;
    let mut in_str = false;
    let mut last_code_char = None;
    while i < bytes.len() {
        let b = bytes[i];
        if in_str {
            if b == b'\\' && i + 1 < bytes.len() {
                i += 2;
                continue;
            }
            if b == b'"' {
                in_str = false;
            }
            i += 1;
            continue;
        }
        if b == b'/' && i + 1 < bytes.len() && bytes[i + 1] == b'/' {
            break;
        }
        if b == b'"' {
            in_str = true;
            last_code_char = Some('"');
            i += 1;
            continue;
        }
        if b == b'\'' {
            if i + 2 < bytes.len() && bytes[i + 1] == b'\\' && i + 3 < bytes.len() && bytes[i + 3] == b'\'' {
                last_code_char = Some('\'');
                i += 4;
                continue;
            }
            if i + 2 < bytes.len() && bytes[i + 2] == b'\'' {
                last_code_char = Some('\'');
                i += 3;
                continue;
            }
        }
        match b {
            b'{' => {
                if *brace_depth == 0 && *paren_depth == 0 && *bracket_depth == 0 {
                    *top_level_brace = true;
                }
                *brace_depth += 1;
                last_code_char = Some('{');
            }
            b'}' => {
                *brace_depth = brace_depth.saturating_sub(1);
                last_code_char = Some('}');
            }
            b'(' => {
                *paren_depth += 1;
                last_code_char = Some('(');
            }
            b')' => {
                *paren_depth = paren_depth.saturating_sub(1);
                last_code_char = Some(')');
            }
            b'[' => {
                *bracket_depth += 1;
                last_code_char = Some('[');
            }
            b']' => {
                *bracket_depth = bracket_depth.saturating_sub(1);
                last_code_char = Some(']');
            }
            c if !c.is_ascii_whitespace() => {
                last_code_char = Some(c as char);
            }
            _ => {}
        }
        i += 1;
    }
    last_code_char
}

fn strip_rust_dev_cfg(content: &str) -> String {
    let trailing_newline = content.ends_with('\n');
    let lines: Vec<&str> = content.lines().collect();
    let mut out: Vec<&str> = Vec::with_capacity(lines.len());
    let mut i = 0;

    while i < lines.len() {
        if lines[i].trim() == "#[cfg(feature = \"dev-ai\")]" {
            i += 1;
            // Skip any additional attributes or blank lines attached to the same item.
            while i < lines.len() {
                let t = lines[i].trim();
                if t.starts_with("#[") || t.is_empty() {
                    i += 1;
                } else {
                    break;
                }
            }
            let mut brace_depth = 0usize;
            let mut paren_depth = 0usize;
            let mut bracket_depth = 0usize;
            let mut top_level_brace = false;
            while i < lines.len() {
                let last_ch = scan_rust_delimiters(
                    lines[i],
                    &mut brace_depth,
                    &mut paren_depth,
                    &mut bracket_depth,
                    &mut top_level_brace,
                );
                i += 1;
                if brace_depth == 0
                    && paren_depth == 0
                    && bracket_depth == 0
                    && (top_level_brace || last_ch == Some(';'))
                {
                    break;
                }
            }
            // Collapse an extra blank line left right after a removed block.
            if i < lines.len()
                && lines[i].trim().is_empty()
                && out.last().map(|l| l.trim().is_empty()).unwrap_or(false)
            {
                i += 1;
            }
            continue;
        }
        out.push(lines[i]);
        i += 1;
    }

    let mut joined = out.join("\n");
    if trailing_newline && !joined.is_empty() {
        joined.push('\n');
    }
    joined
}

fn strip_cargo_toml_dev_ai(content: &str) -> String {
    let exact_block = "[features]\ndefault = []\ndev-ai = []\n\n";
    if content.contains(exact_block) {
        return content.replace(exact_block, "");
    }
    let trailing_newline = content.ends_with('\n');
    let kept: Vec<&str> = content
        .lines()
        .filter(|l| l.trim() != "dev-ai = []")
        .collect();
    let mut joined = kept.join("\n");
    if trailing_newline && !joined.is_empty() {
        joined.push('\n');
    }
    joined
}

fn strip_gitignore_dev_ai(content: &str) -> String {
    let trailing_newline = content.ends_with('\n');
    let kept: Vec<&str> = content
        .lines()
        .filter(|l| l.trim() != "/build-dev/")
        .collect();
    let mut joined = kept.join("\n");
    if trailing_newline && !joined.is_empty() {
        joined.push('\n');
    }
    joined
}

fn walk_repo_files(root: &Path, cur: &Path, out: &mut Vec<PathBuf>) -> Result<()> {
    let entries = fs::read_dir(cur).map_err(|e| Error(e.to_string()))?;
    for entry in entries {
        let entry = entry.map_err(|e| Error(e.to_string()))?;
        let path = entry.path();
        let name = entry.file_name();
        let name_str = name.to_string_lossy();
        if path == root.join(".git")
            || (cur == root && matches!(name_str.as_ref(), ".git" | "build" | "build-dev" | "target"))
        {
            continue;
        }
        let ft = entry.file_type().map_err(|e| Error(e.to_string()))?;
        if ft.is_dir() {
            walk_repo_files(root, &path, out)?;
        } else if ft.is_file() {
            out.push(path);
        }
    }
    Ok(())
}

/// Strips every Dev AI Prompter file, build option, C++ `#ifdef ORIGAMI_DEV_BUILD`
/// block, and Rust `#[cfg(feature = "dev-ai")]` item from a release tree before
/// shipping to `main`.
pub fn strip_dev_ai_from_tree(root: &Path) -> Result<()> {
    for rel in DEV_ONLY_PATHS {
        let target = root.join(rel);
        if target.is_dir() {
            fs::remove_dir_all(&target).map_err(|e| Error(e.to_string()))?;
        } else if target.is_file() {
            fs::remove_file(&target).map_err(|e| Error(e.to_string()))?;
        }
    }
    let scripts_dir = root.join("scripts");
    if scripts_dir.is_dir()
        && fs::read_dir(&scripts_dir)
            .map(|mut it| it.next().is_none())
            .unwrap_or(false)
    {
        let _ = fs::remove_dir(&scripts_dir);
    }

    let mut files = Vec::new();
    walk_repo_files(root, root, &mut files)?;

    for path in files {
        let rel = path
            .strip_prefix(root)
            .unwrap_or(&path)
            .to_string_lossy()
            .replace('\\', "/");
        let file_name = path
            .file_name()
            .and_then(|s| s.to_str())
            .unwrap_or("");
        let ext = path
            .extension()
            .and_then(|s| s.to_str())
            .unwrap_or("");

        let transform: Option<fn(&str) -> String> = if file_name == "CMakeLists.txt" {
            Some(strip_cmake_dev_blocks)
        } else if matches!(ext, "cpp" | "cc" | "c" | "h" | "hpp") {
            Some(strip_cpp_dev_blocks)
        } else if ext == "rs" {
            Some(strip_rust_dev_cfg)
        } else if rel == "crates/origamid/Cargo.toml" {
            Some(strip_cargo_toml_dev_ai)
        } else if rel == ".gitignore" {
            Some(strip_gitignore_dev_ai)
        } else {
            None
        };

        if let Some(func) = transform {
            if let Ok(orig) = fs::read_to_string(&path) {
                let updated = func(&orig);
                if updated != orig {
                    fs::write(&path, updated).map_err(|e| Error(e.to_string()))?;
                }
            }
        }
    }
    Ok(())
}

/// Verifies that no Dev AI Prompter files or references remain anywhere in a
/// tree intended for `main`.
pub fn verify_no_dev_ai_artifacts(root: &Path) -> Result<()> {
    for rel in DEV_ONLY_PATHS {
        if root.join(rel).exists() {
            return Err(Error(format!(
                "Refusing to ship Dev AI Prompter path `{rel}` to main."
            )));
        }
    }
    let mut files = Vec::new();
    walk_repo_files(root, root, &mut files)?;
    for path in files {
        let rel = path
            .strip_prefix(root)
            .unwrap_or(&path)
            .to_string_lossy()
            .replace('\\', "/");
        let rel_lower = rel.to_ascii_lowercase();
        for tok in FORBIDDEN_MAIN_PATH_TOKENS {
            if rel_lower.contains(tok) {
                return Err(Error(format!(
                    "Refusing to ship Dev AI Prompter file `{rel}` to main."
                )));
            }
        }
        // The CI workflow itself contains the main-branch Dev AI leak guard.
        if rel == ".github/workflows/ci.yml" {
            continue;
        }
        if let Ok(content) = fs::read_to_string(&path) {
            for tok in FORBIDDEN_MAIN_CONTENT_TOKENS {
                if content.contains(tok) {
                    return Err(Error(format!(
                        "Refusing to ship `{rel}` to main: contains Dev AI Prompter reference `{tok}`."
                    )));
                }
            }
        }
    }
    Ok(())
}

struct WorktreeGuard {
    repo: PathBuf,
    path: PathBuf,
}

impl Drop for WorktreeGuard {
    fn drop(&mut self) {
        let path_str = self.path.to_string_lossy().into_owned();
        let _ = git_run(&self.repo, &["worktree", "remove", "--force", &path_str]);
        let _ = fs::remove_dir_all(&self.path);
    }
}

fn install_file_atomic(src: &Path, dst: &Path, mode: u32) -> Result<()> {
    if let Some(parent) = dst.parent() {
        fs::create_dir_all(parent).map_err(|e| Error(e.to_string()))?;
    }
    let tmp = dst.with_extension(format!("tmp.{}", std::process::id()));
    fs::copy(src, &tmp).map_err(|e| Error(format!("copy {} failed: {e}", src.display())))?;
    fs::set_permissions(&tmp, fs::Permissions::from_mode(mode))
        .map_err(|e| Error(format!("chmod {} failed: {e}", dst.display())))?;
    fs::rename(&tmp, dst).map_err(|e| {
        let _ = fs::remove_file(&tmp);
        Error(format!("install {} failed: {e}", dst.display()))
    })
}

// Serialize automatic installs with the entire publish-and-install operation.
static RELEASE_UPDATE: Mutex<()> = Mutex::new(());

pub fn watch_release_updates(ctx: Ctx) {
    if ["ORIGAMI_NO_UPDATE_CHECK", "ORIGAMI_OMARCHY_LOG", "ORIGAMI_RELOAD_LOG"]
        .iter().any(|key| std::env::var_os(key).is_some())
    {
        return;
    }
    std::thread::spawn(move || loop {
        std::thread::sleep(std::time::Duration::from_secs(120));
        if let Err(e) = check_release_update(&ctx) {
            eprintln!("origamid: release update failed: {e}");
        }
    });
}

pub fn check_release_update(ctx: &Ctx) -> Result<()> {
    let Ok(_lock) = RELEASE_UPDATE.try_lock() else { return Ok(()) };
    let repo = find_origami_repo(&ctx.home).ok_or_else(|| Error("Origami repository not found".into()))?;
    update_from_main(repo, &detect_install_prefix(ctx), main_ci_passed)
}

fn main_ci_passed(repo: &Path, sha: &str) -> Result<bool> {
    let gh = find_cli("gh").ok_or_else(|| Error("GitHub CLI unavailable".into()))?;
    let endpoint = format!("repos/{{owner}}/{{repo}}/actions/workflows/ci.yml/runs?branch=main&event=push&head_sha={sha}&per_page=1");
    let output = Command::new(gh)
        .current_dir(repo)
        .args(["api", &endpoint, "--jq", ".workflow_runs[0].conclusion"])
        .env("PATH", augmented_path())
        .stdin(Stdio::null())
        .output()
        .map_err(|e| Error(e.to_string()))?;
    if !output.status.success() {
        return Err(Error(String::from_utf8_lossy(&output.stderr).into_owned()));
    }
    Ok(String::from_utf8_lossy(&output.stdout).trim() == "success")
}

fn update_from_main(repo: PathBuf, prefix: &Path, passed: impl FnOnce(&Path, &str) -> Result<bool>) -> Result<()> {
    git_run(&repo, &["fetch", "--no-tags", "origin", "refs/heads/main:refs/remotes/origin/main"])?;
    let sha = git_run(&repo, &["rev-parse", "refs/remotes/origin/main"])?;
    if prefix.join("bin/origami").is_file()
        && fs::read_to_string(prefix.join("share/origami/release-commit")).ok().as_deref() == Some(sha.as_str())
    {
        return Ok(());
    }

    if !passed(&repo, &sha)? {
        return Ok(());
    }
    let path = std::env::temp_dir().join(format!("origami-update-{}-{}", std::process::id(),
        SystemTime::now().duration_since(UNIX_EPOCH).unwrap_or_default().as_nanos()));
    git_run(&repo, &["worktree", "add", "--detach", &path.to_string_lossy(), &sha])?;
    let tree = WorktreeGuard { repo, path };
    install_release_origami_app(&tree.path, prefix, &|_| {})
}

/// Builds the Release `origami` app (without Dev AI Prompter) and installs it
/// alongside `origami-dev` in the user prefix without overwriting Dev `origamid`.
fn install_release_origami_app(
    repo: &Path,
    prefix: &Path,
    on_progress: &(dyn Fn(&str) + Send + Sync),
) -> Result<()> {
    let build_dir = repo.join("build");
    if !cache_has_prefix(&build_dir, prefix) {
        on_progress("Configuring Release Origami app…");
        let out = Command::new("cmake")
            .current_dir(repo)
            .args([
                "-B", "build", "-DCMAKE_BUILD_TYPE=Release", "-DORIGAMI_BUILD_ORIGAMID=OFF",
                &format!("-DCMAKE_INSTALL_PREFIX={}", prefix.to_string_lossy()),
                &repo.to_string_lossy(),
            ])
            .env("PATH", augmented_path())
            .stdin(Stdio::null())
            .output()
            .map_err(|e| Error(format!("cmake configure failed: {e}")))?;
        if !out.status.success() {
            let stderr = String::from_utf8_lossy(&out.stderr).trim().to_string();
            return Err(Error(if stderr.is_empty() {
                "Release CMake configure failed".into()
            } else {
                stderr
            }));
        }
    }

    on_progress("Building Release Origami app…");
    let jobs = std::thread::available_parallelism()
        .map(|n| n.get())
        .unwrap_or(4).min(4)
        .to_string();
    let out = Command::new("cmake")
        .current_dir(repo)
        .args(["--build", "build", "--target", "origami", "-j", &jobs])
        .env("PATH", augmented_path())
        .stdin(Stdio::null())
        .output()
        .map_err(|e| Error(format!("cmake build failed: {e}")))?;
    if !out.status.success() {
        let stderr = String::from_utf8_lossy(&out.stderr).trim().to_string();
        return Err(Error(if stderr.is_empty() {
            "Release Origami build failed".into()
        } else {
            stderr
        }));
    }

    on_progress("Installing Release Origami app…");
    install_file_atomic(
        &build_dir.join("app/origami"),
        &prefix.join("bin/origami"),
        0o755,
    )?;
    let desktop_src = repo.join("app/share/origami.desktop");
    if desktop_src.is_file() {
        install_file_atomic(
            &desktop_src,
            &prefix.join("share/applications/origami.desktop"),
            0o644,
        )?;
    }
    let icon_src = repo.join("app/share/origami.svg");
    if icon_src.is_file() {
        install_file_atomic(
            &icon_src,
            &prefix.join("share/icons/hicolor/scalable/apps/origami.svg"),
            0o644,
        )?;
    }
    let sha = git_run(repo, &["rev-parse", "HEAD"])?;
    let marker = prefix.join("share/origami/release-commit");
    fs::create_dir_all(marker.parent().unwrap()).map_err(|e| Error(e.to_string()))?;
    fs::write(marker, sha).map_err(|e| Error(e.to_string()))
}

/// Commits any pending changes on the working branch (`dev`), exports a
/// sanitized release tree with all Dev AI Prompter code stripped, verifies zero
/// Dev AI Prompter artifacts remain, pushes only release changes to
/// `origin/main` on GitHub, and leaves installation to the CI-gated updater.
pub fn push_origami_main(
    ctx: &Ctx,
    commit_hint: &str,
    on_progress: &(dyn Fn(&str) + Send + Sync),
) -> PushReport {
    let fail = |msg: String| PushReport {
        ok: false,
        commit: String::new(),
        summary: String::new(),
        error: msg,
    };

    let _lock = RELEASE_UPDATE.lock().unwrap_or_else(|e| e.into_inner());
    let Some(repo) = find_origami_repo(&ctx.home) else {
        return fail("Origami repository not found".into());
    };
    let gh_st = github_status(ctx);
    if !gh_st.logged_in {
        return fail("Not signed in to GitHub — sign in through your browser first.".into());
    }
    if let Some(gh) = find_cli("gh") {
        let _ = Command::new(gh)
            .args(["auth", "setup-git", "--hostname", "github.com"])
            .env("PATH", augmented_path())
            .stdin(Stdio::null())
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .status();
    }

    let orig_branch = git_cmd(&repo, &["rev-parse", "--abbrev-ref", "HEAD"]);
    if orig_branch.is_empty() || orig_branch == "HEAD" {
        return fail("Repository is on a detached HEAD — switch to `dev` first.".into());
    }
    if orig_branch == "main" {
        return fail(
            "Switch to the `dev` branch before pushing from Origami Dev so Dev AI Prompter code never ships to main."
                .into(),
        );
    }

    if !git_cmd(&repo, &["status", "--porcelain"]).is_empty() {
        on_progress(&format!("Staging local changes on {orig_branch}…"));
        if let Err(e) = git_run(&repo, &["add", "-A"]) {
            return fail(e.0);
        }
        let staged = git_cmd(&repo, &["diff", "--cached", "--name-only"]);
        let staged_files: Vec<&str> = staged.lines().filter(|l| !l.trim().is_empty()).collect();
        if !staged_files.is_empty() {
            on_progress(&format!("Committing updates on {orig_branch}…"));
            let msg = build_commit_message(commit_hint, &staged_files);
            if let Err(e) = git_run(&repo, &["commit", "-m", &msg]) {
                return fail(e.0);
            }
        }
    }

    let source_head = git_cmd(&repo, &["rev-parse", "HEAD"]);
    if source_head.is_empty() {
        return fail("Could not resolve current git HEAD.".into());
    }

    on_progress("Pushing development changes to origin/dev…");
    let dev_ref = format!("{source_head}:refs/heads/dev");
    if let Err(e) = git_run(&repo, &["push", "origin", &dev_ref]) {
        return fail(format!("Could not push dev. Release stopped. {}", push_error(e.0).0));
    }

    on_progress("Fetching origin/main…");
    if let Err(e) = git_run(&repo, &["fetch", "origin", "main"]) {
        return fail(e.0);
    }

    let stamp = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_millis())
        .unwrap_or(0);
    let wt_path = std::env::temp_dir().join(format!(
        "origami-main-export-{}-{stamp}",
        std::process::id()
    ));
    let wt_str = wt_path.to_string_lossy().into_owned();

    on_progress("Preparing clean release tree for main…");
    if let Err(e) = git_run(&repo, &["worktree", "add", "--detach", &wt_str, "origin/main"]) {
        return fail(format!("Failed to prepare release worktree: {}", e.0));
    }
    let _guard = WorktreeGuard {
        repo: repo.clone(),
        path: wt_path.clone(),
    };

    let export_res: Result<Option<String>> = (|| {
        // Clear old tracked files from origin/main (including any legacy dev-ai files),
        // then populate from the current dev HEAD and strip all Dev AI Prompter code.
        let _ = git_run(&wt_path, &["rm", "-rfq", "--ignore-unmatch", "."]);
        git_run(&wt_path, &["checkout", &source_head, "--", "."])?;

        on_progress("Stripping Dev AI Prompter code for main…");
        strip_dev_ai_from_tree(&wt_path)?;
        verify_no_dev_ai_artifacts(&wt_path)?;

        // Compare the stripped UI against the previous release. Keep its previews
        // across backend-only exports even if dev still has older screenshots.
        git_run(&wt_path, &["add", "-A"])?;
        let ui = git_run(&wt_path, &["diff", "--cached", "--name-only", "--", "app/src", "shell/src", "app/share", "data", "app/CMakeLists.txt", "shell/CMakeLists.txt"])?;
        if ui.is_empty() {
            git_run(&wt_path, &["checkout", "HEAD", "--", "docs/images"])?;
        } else {
            on_progress("Rendering GitHub previews from the release UI…");
            let output = Command::new("bash")
                .current_dir(&wt_path)
                .args(["-c", include_str!("../../../app/dev/render-previews.sh")])
                .env("ORIGAMID", std::env::current_exe().map_err(|e| Error(e.to_string()))?)
                .env("PATH", augmented_path())
                .output()
                .map_err(|e| Error(e.to_string()))?;
            if !output.status.success() {
                return Err(Error(format!("Preview generation failed: {}", String::from_utf8_lossy(&output.stderr))));
            }
        }

        git_run(&wt_path, &["add", "-A"])?;
        let staged = git_cmd(&wt_path, &["diff", "--cached", "--name-only"]);
        let staged_files: Vec<&str> = staged.lines().filter(|l| !l.trim().is_empty()).collect();
        if staged_files.is_empty() {
            return Ok(None);
        }

        on_progress("Committing release updates for main…");
        let msg = build_main_commit_message(commit_hint, &staged_files);
        git_run(&wt_path, &["commit", "-m", &msg])?;

        on_progress("Pushing clean release commit to origin/main…");
        git_run(&wt_path, &["push", "origin", "HEAD:refs/heads/main"])
            .map_err(|e| push_error(e.0))?;
        let new_full = git_cmd(&wt_path, &["rev-parse", "HEAD"]);
        if !new_full.is_empty() {
            let _ = git_run(&repo, &["branch", "-f", "main", &new_full]);
        }
        Ok(Some(git_cmd(&wt_path, &["rev-parse", "--short", "HEAD"])))
    })();

    match export_res {
        Ok(Some(sha)) => {
            let summary = format!("Pushed {sha} to origin/main. Origami Dev checks every two minutes and installs the release after CI passes.");
            PushReport {
                ok: true,
                commit: sha,
                summary,
                error: String::new(),
            }
        }
        Ok(None) => {
            let sha = git_cmd(&repo, &["rev-parse", "--short", "origin/main"]);
            let summary = format!("origin/main ({sha}) is already up to date. Origami Dev checks every two minutes and installs the release after CI passes.");
            PushReport {
                ok: true,
                commit: sha,
                summary,
                error: String::new(),
            }
        }
        Err(e) => fail(e.0),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn release_update_builds_main_once_and_preserves_local_edits() {
        let tmp = tempfile::tempdir().unwrap();
        let repo = tmp.path().join("repo");
        let prefix = tmp.path().join("prefix");
        fs::create_dir(&repo).unwrap();
        let git = |args: &[&str]| git_run(&repo, args).unwrap();
        git(&["init", "-b", "main"]);
        git(&["remote", "add", "origin", "."]);
        let source = repo.join("CMakeLists.txt");
        fs::write(&source, r#"cmake_minimum_required(VERSION 3.21)
project(UpdateTest NONE)
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/app")
file(WRITE "${CMAKE_BINARY_DIR}/app/origami" "release")
add_custom_target(origami)
"#).unwrap();
        git(&["add", "."]);
        git(&["-c", "user.name=Test", "-c", "user.email=test@example.org", "commit", "-m", "release"]);
        git(&["checkout", "-b", "dev"]);
        fs::write(&source, "local edits").unwrap();
        let expected = git(&["rev-parse", "main"]);
        update_from_main(repo.clone(), &prefix, |_, sha| {
            assert_eq!(sha, expected);
            Ok(false)
        }).unwrap();
        assert!(!prefix.join("bin/origami").exists());
        update_from_main(repo.clone(), &prefix, |_, _| Ok(true)).unwrap();
        let binary = prefix.join("bin/origami");
        assert_eq!(fs::read_to_string(&binary).unwrap(), "release");
        let before = fs::metadata(&binary).unwrap().modified().unwrap();
        update_from_main(repo.clone(), &prefix, |_, _| panic!("already installed")).unwrap();
        assert_eq!(fs::metadata(binary).unwrap().modified().unwrap(), before);
        assert_eq!(fs::read_to_string(source).unwrap(), "local edits");
        assert_eq!(git(&["branch", "--show-current"]), "dev");
        assert_eq!(git(&["worktree", "list"]).lines().count(), 1);
    }

    #[test]
    #[ignore = "requires a running local Ollama with qwen2.5-coder:7b"]
    fn live_ollama_prompt() {
        let home = tempfile::tempdir().unwrap();
        let req = serde_json::from_value(json!({
            "request_id": "ollama-smoke", "provider": "ollama",
            "model": "qwen2.5-coder:7b", "prompt": "What is 17 + 25? Reply with just the number.",
            "include_desktop": false, "include_codebase": false
        })).unwrap();
        let result = run_prompt(&Ctx::for_home(home.path()), &req, &ActiveRuns::default(), &|_| {});
        assert!(result.ok, "{}", result.error);
        assert!(result.reply.contains("42"), "{}", result.reply);
        assert!(result.actions.is_empty());
    }

    #[test]
    fn extracts_origami_actions_from_fenced_reply() {
        let raw = "Sure! I'll switch Frames to Floating first mode.\n\n```origami-actions\n[\n  {\"type\": \"set_setting\", \"label\": \"Enable Floating first\", \"key\": \"frames.mode\", \"value\": \"floating\"},\n  {\"type\": \"set_module\", \"label\": \"Turn on Frames\", \"id\": \"origami.frames\", \"enabled\": true},\n  {\"type\": \"push_main\", \"label\": \"Push clean release\", \"message\": \"Organise sidebar navigation\"}\n]\n```\n\nAll set.";
        let (clean, actions) = extract_actions(raw);
        assert!(clean.contains("Sure! I'll switch Frames"));
        assert!(clean.contains("All set."));
        assert!(!clean.contains("origami-actions"));
        assert_eq!(actions.len(), 3);
        assert_eq!(actions[0].kind, "set_setting");
        assert_eq!(actions[0].key, "frames.mode");
        assert_eq!(actions[0].value, Value::String("floating".into()));
        assert_eq!(actions[1].id, "origami.frames");
        assert_eq!(actions[1].enabled, Some(true));
        assert_eq!(actions[2].kind, "push_main");
        assert_eq!(actions[2].message, "Organise sidebar navigation");
    }

    #[test]
    fn parses_agy_opencode_and_ollama_model_lists() {
        let agy = parse_agy_models("Fetching available models...\ngemini-4-neon-high\tGemini 4 Neon (High)\nclaude-sonnet-5-5-medium\tClaude Sonnet 5.5 (Medium)\n");
        assert_eq!(agy.len(), 2);
        assert_eq!(agy[0].id, "agy:gemini-4-neon-high");
        assert_eq!(agy[0].label, "Gemini 4 Neon (High)");

        let oc = parse_opencode_models("opencode/big-pickle\nollama/gpt-oss:20b\n");
        assert_eq!(oc.len(), 2);
        assert_eq!(oc[0].id, "opencode:opencode/big-pickle");

        let ol = parse_ollama_tags(r#"{"models":[{"name":"qwen2.5-coder:14b","details":{"parameter_size":"14B"}}]}"#);
        assert_eq!(ol.len(), 1);
        assert_eq!(ol[0].id, "ollama:qwen2.5-coder:14b");
        assert!(ol[0].detail.contains("14B"));
    }

    #[test]
    fn writes_settings_safely_in_temp_dir() {
        let dir = tempfile::tempdir().unwrap();
        let path = dir.path().join("settings.json");
        write_setting_to_file(&path, "frames.mode", &json!("floating")).unwrap();
        let saved: Value = serde_json::from_str(&fs::read_to_string(&path).unwrap()).unwrap();
        assert_eq!(saved["frames.mode"], "floating");
        assert!(write_setting_to_file(&path, "../bad", &json!(1)).is_err());
    }

    #[test]
    fn builds_valid_cli_arguments_for_providers() {
        let agy = agy_args("gemini-4-neon-high", "User: hello\nworld", &[]);
        assert_eq!(
            agy,
            vec![
                "--model",
                "gemini-4-neon-high",
                "--output-format",
                "stream-json",
                "--disable-slash-commands",
                "--dangerously-skip-permissions",
                "--print=User: hello\nworld",
            ]
        );

        assert_eq!(
            claude_args("sonnet", &[]),
            vec![
                "-p",
                "--model",
                "sonnet",
                "--dangerously-skip-permissions",
                "--output-format",
                "stream-json",
                "--verbose",
                "--include-partial-messages",
            ]
        );

        assert_eq!(
            codex_args("default", &[], &[]),
            vec![
                "exec",
                "--dangerously-bypass-approvals-and-sandbox",
                "--skip-git-repo-check",
                "--json",
                "-",
            ]
        );
        assert_eq!(
            codex_args("gpt-5.3-codex", &[], &[]),
            vec![
                "exec",
                "--dangerously-bypass-approvals-and-sandbox",
                "--skip-git-repo-check",
                "--json",
                "-m",
                "gpt-5.3-codex",
                "-",
            ]
        );

        let oc = opencode_args("opencode/big-pickle", "-leading dash", &[]);
        assert_eq!(
            oc,
            vec!["run", "-m", "opencode/big-pickle", "--", "-leading dash"]
        );

        let shot = PathBuf::from("/tmp/shots/a.png");
        let dir = PathBuf::from("/tmp/shots");
        assert!(agy_args("gemini-4-neon-high", "hi", std::slice::from_ref(&dir))
            .windows(2)
            .any(|w| w == ["--add-dir", "/tmp/shots"]));
        assert!(claude_args("sonnet", std::slice::from_ref(&dir))
            .windows(2)
            .any(|w| w == ["--add-dir", "/tmp/shots"]));
        assert_eq!(
            codex_args("gpt-5.3-codex", std::slice::from_ref(&shot), std::slice::from_ref(&dir)),
            vec![
                "exec",
                "--image",
                "/tmp/shots/a.png",
                "--add-dir",
                "/tmp/shots",
                "--dangerously-bypass-approvals-and-sandbox",
                "--skip-git-repo-check",
                "--json",
                "-m",
                "gpt-5.3-codex",
                "-",
            ]
        );
        assert_eq!(
            opencode_args("opencode/big-pickle", "inspect", std::slice::from_ref(&shot)),
            vec![
                "run",
                "-m",
                "opencode/big-pickle",
                "-f",
                "/tmp/shots/a.png",
                "--",
                "inspect",
            ]
        );

        let combined = build_cli_prompt("sys", &[], "fix this", std::slice::from_ref(&shot));
        assert!(combined.contains("<attached_screenshots>"));
        assert!(combined.contains("/tmp/shots/a.png"));
        assert_eq!(encode_base64(b"hi"), "aGk=");
        assert_eq!(encode_base64(b"origami"), "b3JpZ2FtaQ==");

        let big = "a".repeat(200) + "FINAL_PROMPT";
        let clamped = clamp_arg_prompt(&big, 80);
        assert!(clamped.len() <= 80);
        assert!(clamped.ends_with("FINAL_PROMPT"));
    }

    #[test]
    fn parses_agy_stream_json_and_emits_single_line_progress() {
        let emitted = Mutex::new(Vec::<String>::new());
        let cb = |line: &str| emitted.lock().unwrap().push(line.to_string());
        let sink = ProgressSink::new(&cb);
        let mut parser = AgyStreamParser::default();

        parser.feed(
            r#"{"event":"init","init":{"model":"gemini-4-neon-high"}}"#,
            &sink,
        );
        parser.feed(
            r#"{"event":"step_update","step_update":{"state":"ACTIVE","step_type":"tool","tool_name":"run_command","tool_info":{"name":"run_command","parameters":{"CommandLine":"cmake --build build-dev"}}}}"#,
            &sink,
        );
        parser.feed(
            r#"{"event":"step_update","step_update":{"state":"ACTIVE","step_type":"agent_response","text_delta":"All 67 Qt tests pass in the Dev build."}}"#,
            &sink,
        );
        parser.feed(
            r#"{"event":"result","result":{"status":"SUCCESS","response":"Done!"}}"#,
            &sink,
        );

        assert_eq!(parser.finish().unwrap(), "Done!");
        let lines = emitted.into_inner().unwrap();
        assert_eq!(
            lines,
            vec![
                "Connected to gemini-4-neon-high…",
                "Running: cmake --build build-dev",
                "All 67 Qt tests pass in the Dev build.",
            ]
        );
    }

    #[test]
    fn parses_claude_codex_and_ollama_streams() {
        let emitted = Mutex::new(Vec::<String>::new());
        let cb = |line: &str| emitted.lock().unwrap().push(line.to_string());
        let sink = ProgressSink::new(&cb);

        let mut claude = ClaudeStreamParser::default();
        claude.feed(
            r#"{"type":"assistant","message":{"content":[{"type":"tool_use","name":"Edit","input":{"file_path":"/tmp/mainwindow.cpp"}}]}}"#,
            &sink,
        );
        claude.feed(
            r#"{"type":"result","is_error":false,"result":"Updated sidebar."}"#,
            &sink,
        );
        assert_eq!(claude.finish().unwrap(), "Updated sidebar.");

        let mut codex = CodexStreamParser::default();
        codex.feed(
            r#"{"type":"item.started","item":{"type":"command_execution","command":"ctest --preset dev"}}"#,
            &sink,
        );
        codex.feed(
            r#"{"type":"item.completed","item":{"type":"agent_message","text":"All tests pass."}}"#,
            &sink,
        );
        assert_eq!(codex.finish().unwrap(), "All tests pass.");

        let mut ollama = OllamaStreamParser::default();
        ollama.feed(
            r#"{"message":{"content":"Hello "},"done":false}"#,
            &sink,
        );
        ollama.feed(
            r#"{"message":{"content":"world!"},"done":true}"#,
            &sink,
        );
        assert_eq!(ollama.finish().unwrap(), "Hello world!");

        let lines = emitted.into_inner().unwrap();
        assert!(lines.contains(&"Editing mainwindow.cpp".to_string()));
        assert!(lines.contains(&"Running: ctest --preset dev".to_string()));
        assert!(lines.contains(&"All tests pass.".to_string()));
        assert!(lines.contains(&"Hello world!".to_string()));
    }

    #[test]
    fn sanitizes_ansi_and_deduplicates_progress() {
        let cleaned = sanitize_progress_line("\x1b[32m[14/18]\x1b[0m  Linking   origami-dev\r\n");
        assert_eq!(cleaned.as_deref(), Some("[14/18] Linking origami-dev"));
        assert_eq!(sanitize_progress_line("   \x1b[0m  "), None);
    }

    #[test]
    fn workflow_rejection_explains_how_to_refresh_access() {
        let rejection = "refusing to allow an OAuth App to create or update workflow without `workflow` scope";
        let error = push_error(rejection.into()).0;
        assert!(error.contains("gh auth refresh -h github.com -s workflow"));
        assert!(error.contains(rejection));
        assert_eq!(push_error("non-fast-forward".into()).0, "non-fast-forward");
    }

    #[test]
    fn prompt_identity_distinguishes_sign_in_from_git_authorship() {
        assert_eq!(identity_context("", ""), "");
        assert_eq!(identity_context("octo", ""), "Signed-in GitHub user: @octo");
        assert_eq!(identity_context("", "Sam"), r#"Repository Git author name: "Sam""#);
        assert!(identity_context("octo", "Sam").contains("@octo\nRepository"));
    }

    #[test]
    fn github_chat_copies_device_codes() {
        let refresh = "gh auth refresh -h github.com -s workflow";
        assert_eq!(github_chat_prompt(refresh), format!("{refresh} --clipboard"));
        assert_eq!(github_chat_prompt("gh auth login"), "gh auth login --web --clipboard");
        for input in ["gh auth login --web --clipboard", "gh auth refresh --clipboard=false",
                      "gh auth login --with-token", "gh auth status", "gh auth refresh help", "gh auth refresh && echo done"] {
            assert_eq!(github_chat_prompt(input), input);
        }
    }

    #[test]
    fn parses_github_auth_output_and_commit_messages() {
        let status = "github.com\n  ✓ Logged in to github.com account ShaddickDev (keyring)\n";
        assert_eq!(parse_gh_auth_account(status).as_deref(), Some("ShaddickDev"));

        let login_out = "! One-time code (94FB-2B86) copied to clipboard\nOpen this URL to continue in your web browser: https://github.com/login/device\n";
        assert_eq!(parse_gh_device_code(login_out).as_deref(), Some("94FB-2B86"));
        assert_eq!(
            parse_gh_device_url(login_out).as_deref(),
            Some("https://github.com/login/device")
        );

        assert_eq!(
            build_commit_message("  Reorganize sidebar nav  ", &["app/src/mainwindow.cpp"]),
            "Reorganize sidebar nav"
        );
        assert_eq!(
            build_commit_message("", &["app/src/mainwindow.cpp", "app/src/pages.cpp"]),
            "Update Origami (mainwindow.cpp, pages.cpp)"
        );
        assert_eq!(
            build_main_commit_message(
                "after restart save auto apply in DEV ai prompter",
                &["app/src/wallpaperlibrary.cpp"],
            ),
            "Update Origami (wallpaperlibrary.cpp)"
        );
        assert_eq!(
            build_main_commit_message(
                "Fix live wallpaper thumbnails",
                &["app/src/wallpaperlibrary.cpp"],
            ),
            "Fix live wallpaper thumbnails"
        );
    }

    #[test]
    fn strips_dev_ai_blocks_from_cpp_cmake_and_rust() {
        let cpp = "\
#include <QWidget>
#ifdef ORIGAMI_DEV_BUILD
#include \"aiprompterpage.h\"
#endif
void f() {
#ifdef ORIGAMI_DEV_BUILD
    setWindowTitle(\"Origami Dev\");
#else
    setWindowTitle(\"Origami\");
#endif
}
";
        let stripped_cpp = strip_cpp_dev_blocks(cpp);
        assert!(!stripped_cpp.contains("ORIGAMI_DEV_BUILD"));
        assert!(!stripped_cpp.contains("aiprompterpage"));
        assert!(!stripped_cpp.contains("Origami Dev"));
        assert!(stripped_cpp.contains("setWindowTitle(\"Origami\");"));

        let cmake = "\
option(ORIGAMI_DEV_BUILD \"Build personal Origami Dev\" OFF)
set(origamid_features \"\")
if(ORIGAMI_DEV_BUILD)
  list(APPEND origamid_features --features dev-ai)
endif()
COMMAND cargo build --release ${origamid_features} -p origamid
if(ORIGAMI_DEV_BUILD)
  install(FILES dev/origami-dev.desktop DESTINATION share/applications)
else()
  install(FILES share/origami.desktop DESTINATION share/applications)
endif()
";
        let stripped_cmake = strip_cmake_dev_blocks(cmake);
        assert!(!stripped_cmake.contains("ORIGAMI_DEV_BUILD"));
        assert!(!stripped_cmake.contains("dev-ai"));
        assert!(!stripped_cmake.contains("origamid_features"));
        assert!(stripped_cmake.contains("COMMAND cargo build --release -p origamid"));
        assert!(stripped_cmake.contains("install(FILES share/origami.desktop DESTINATION share/applications)"));

        let rust = "\
#[cfg(feature = \"dev-ai\")]
pub mod ai_dev;
pub mod apps;

#[cfg(feature = \"dev-ai\")]
struct AiService {
    active: u32,
}

#[cfg(feature = \"dev-ai\")]
#[interface(name = \"io.github.shaddickdev.Origami.Ai1\")]
impl AiService {
    fn f(&self) { let _ = \"{not a real brace}\"; }
}

fn serve() {
    let builder = start();
    #[cfg(feature = \"dev-ai\")]
    let builder = builder.serve_at(
        PATH,
        AiService {
            active: 1,
        },
    );
    let _ = builder;
}
";
        let stripped_rust = strip_rust_dev_cfg(rust);
        assert!(!stripped_rust.contains("dev-ai"));
        assert!(!stripped_rust.contains("ai_dev"));
        assert!(!stripped_rust.contains("AiService"));
        assert!(stripped_rust.contains("pub mod apps;"));
        assert!(stripped_rust.contains("let builder = start();"));
        assert!(stripped_rust.contains("let _ = builder;"));
    }

    #[test]
    fn strip_and_verify_main_tree_excludes_all_dev_ai_artifacts() {
        let dir = tempfile::tempdir().unwrap();
        let root = dir.path();
        fs::create_dir_all(root.join("app/dev")).unwrap();
        fs::create_dir_all(root.join("app/src")).unwrap();
        fs::create_dir_all(root.join("crates/origamid/src")).unwrap();
        fs::create_dir_all(root.join("scripts")).unwrap();

        fs::write(root.join("app/dev/aiprompterpage.cpp"), "// dev only\n").unwrap();
        fs::write(root.join("crates/origamid/src/ai_dev.rs"), "// dev only\n").unwrap();
        fs::write(root.join("scripts/origami-build.sh"), "#!/bin/bash\norigami-dev\n").unwrap();
        fs::write(root.join("CMakePresets.json"), "{\"ORIGAMI_DEV_BUILD\":\"ON\"}\n").unwrap();
        fs::write(root.join(".gitignore"), "/build/\n/build-dev/\n/target/\n").unwrap();
        fs::write(
            root.join("crates/origamid/Cargo.toml"),
            "[package]\nname = \"origamid\"\n\n[features]\ndefault = []\ndev-ai = []\n\n[dependencies]\n",
        )
        .unwrap();
        fs::write(
            root.join("app/src/main.cpp"),
            "#ifdef ORIGAMI_DEV_BUILD\nint dev = 1;\n#else\nint rel = 1;\n#endif\n",
        )
        .unwrap();
        fs::write(
            root.join("crates/origamid/src/lib.rs"),
            "#[cfg(feature = \"dev-ai\")]\npub mod ai_dev;\npub mod apps;\n",
        )
        .unwrap();

        assert!(verify_no_dev_ai_artifacts(root).is_err());
        strip_dev_ai_from_tree(root).unwrap();
        verify_no_dev_ai_artifacts(root).unwrap();

        assert!(!root.join("app/dev").exists());
        assert!(!root.join("crates/origamid/src/ai_dev.rs").exists());
        assert!(!root.join("CMakePresets.json").exists());
        assert!(!root.join("scripts").exists());
        assert_eq!(fs::read_to_string(root.join(".gitignore")).unwrap(), "/build/\n/target/\n");
        assert!(fs::read_to_string(root.join("app/src/main.cpp")).unwrap().contains("int rel = 1;"));

        // Verify a stray reference is caught and blocks shipping to main.
        fs::write(root.join("app/src/leak.cpp"), "const char *x = \"AiPrompterPage\";\n").unwrap();
        assert!(verify_no_dev_ai_artifacts(root).is_err());
    }

    #[test]
    fn live_origami_repo_sanitizes_cleanly_for_main() {
        let repo_root = Path::new(env!("CARGO_MANIFEST_DIR"))
            .parent()
            .and_then(Path::parent)
            .unwrap();
        let dir = tempfile::tempdir().unwrap();
        let dst = dir.path();

        let mut files = Vec::new();
        walk_repo_files(repo_root, repo_root, &mut files).unwrap();
        for src in files {
            let rel = src.strip_prefix(repo_root).unwrap();
            let out = dst.join(rel);
            if let Some(parent) = out.parent() {
                fs::create_dir_all(parent).unwrap();
            }
            fs::copy(&src, &out).unwrap();
        }

        strip_dev_ai_from_tree(dst).unwrap();
        verify_no_dev_ai_artifacts(dst).unwrap();
    }
}

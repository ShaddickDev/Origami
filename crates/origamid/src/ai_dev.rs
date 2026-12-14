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
use std::io::Write;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::{Arc, Mutex};
use std::time::Instant;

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
}

fn default_true() -> bool {
    true
}

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq)]
pub struct AiAction {
    /// `"set_setting"`, `"set_theme"`, `"set_module"`, `"focus_workspace"`,
    /// `"focus_window"`, `"move_window"`, `"set_display"`, `"shell"`.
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
    let mut models = Vec::new();

    // 1. Antigravity CLI (`agy models`)
    if let Some(agy) = find_cli("agy") {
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
            for (m, label) in [
                ("gemini-4-neon-medium", "Gemini 4 Neon (Medium)"),
                ("gemini-4-neon-high", "Gemini 4 Neon (High)"),
                ("claude-sonnet-5-5-medium", "Claude Sonnet 5.5 (Medium)"),
                ("claude-opus-5-5-medium", "Claude Opus 5.5 (Medium)"),
            ] {
                models.push(AiModel {
                    id: format!("agy:{m}"),
                    provider: "agy".to_string(),
                    model: m.to_string(),
                    label: label.to_string(),
                    detail: "Antigravity CLI".to_string(),
                });
            }
        } else {
            models.extend(parsed);
        }
    }

    // 2. Claude Code CLI
    if find_cli("claude").is_some() {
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
    if find_cli("codex").is_some() {
        for (m, label) in [
            ("gpt-5.4", "GPT-5.4"),
            ("gpt-5.3-codex", "GPT-5.3 Codex"),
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

    // 4. OpenCode CLI (`opencode models`)
    if let Some(oc) = find_cli("opencode") {
        if let Ok(out) = Command::new(&oc)
            .arg("models")
            .env("PATH", augmented_path())
            .stdin(Stdio::null())
            .stderr(Stdio::null())
            .output()
        {
            if out.status.success() {
                models.extend(parse_opencode_models(&String::from_utf8_lossy(&out.stdout)));
            }
        }
    }

    // 5. Local Ollama (`http://127.0.0.1:11434/api/tags`)
    if let Ok(out) = Command::new("curl")
        .args(["-fsS", "--max-time", "2", "http://127.0.0.1:11434/api/tags"])
        .stdin(Stdio::null())
        .stderr(Stdio::null())
        .output()
    {
        if out.status.success() {
            models.extend(parse_ollama_tags(&String::from_utf8_lossy(&out.stdout)));
        }
    }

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

fn build_system_instructions(snapshot: &ContextSnapshot) -> String {
    format!(
        "You are Origami Dev AI — Luke's personal, context-aware assistant embedded inside Origami Dev on his Arch/Omarchy Linux desktop.\n\
         Be concise, direct, and genuinely helpful. Use the live desktop, Origami settings, compositor, and repository context below.\n\n\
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
           {{\"type\": \"shell\", \"label\": \"Run command\", \"command\": \"...\"}}\n\
         ]\n\
         ```\n\
         Only include `origami-actions` when the user wants an action performed or clearly asks to apply/change something. Always include a short human-readable `label` on every action.\n\n\
         # Live Context\n{}",
        snapshot.prompt_context
    )
}

fn build_cli_prompt(system: &str, history: &[ChatTurn], user_prompt: &str) -> String {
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
            out.push_str(&format!("{who}: {}\n\n", turn.content));
        }
        out.push_str("</conversation_history>\n\n");
    }
    out.push_str("User: ");
    out.push_str(user_prompt);
    out
}

fn run_child_with_stdin(
    mut cmd: Command,
    stdin_payload: Option<&str>,
    request_id: &str,
    active: &ActiveRuns,
) -> Result<String> {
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
        .map_err(|e| Error(format!("failed to start AI backend: {e}")))?;
    let pid = child.id();
    if let Ok(mut map) = active.lock() {
        map.insert(request_id.to_string(), pid);
    }

    if let Some(payload) = stdin_payload {
        if let Some(mut stdin) = child.stdin.take() {
            let _ = stdin.write_all(payload.as_bytes());
        }
    }

    let output = child
        .wait_with_output()
        .map_err(|e| Error(format!("AI process error: {e}")))?;

    if let Ok(mut map) = active.lock() {
        map.remove(request_id);
    }

    let stdout = String::from_utf8_lossy(&output.stdout).trim().to_string();
    let stderr = String::from_utf8_lossy(&output.stderr).trim().to_string();
    if !output.status.success() {
        let msg = if !stderr.is_empty() {
            stderr
        } else if !stdout.is_empty() {
            stdout
        } else {
            format!("AI backend exited with {}", output.status)
        };
        return Err(Error(msg));
    }
    if stdout.is_empty() && !stderr.is_empty() {
        return Ok(stderr);
    }
    Ok(stdout)
}

/// Runs a prompt through the requested provider & model with live context.
pub fn run_prompt(ctx: &Ctx, req: &PromptRequest, active: &ActiveRuns) -> PromptReply {
    let started = Instant::now();
    let snapshot = build_context(ctx, req.include_desktop, req.include_codebase);
    let system = build_system_instructions(&snapshot);
    let repo_dir = req
        .include_codebase
        .then(|| find_origami_repo(&ctx.home))
        .flatten();

    let result: Result<String> = match req.provider.as_str() {
        "agy" => {
            if let Some(bin) = find_cli("agy") {
                let mut cmd = Command::new(bin);
                cmd.args(["-p", "--model", &req.model, "--output-format", "text"]);
                if let Some(dir) = &repo_dir {
                    cmd.current_dir(dir);
                }
                let combined = build_cli_prompt(&system, &req.history, &req.prompt);
                cmd.arg(combined);
                run_child_with_stdin(cmd, None, &req.request_id, active)
            } else {
                Err(Error("`agy` CLI not found".into()))
            }
        }
        "claude" => {
            if let Some(bin) = find_cli("claude") {
                let mut cmd = Command::new(bin);
                cmd.args(["-p", "--model", &req.model, "--output-format", "text"]);
                if let Some(dir) = &repo_dir {
                    cmd.current_dir(dir);
                }
                let combined = build_cli_prompt(&system, &req.history, &req.prompt);
                run_child_with_stdin(cmd, Some(&combined), &req.request_id, active)
            } else {
                Err(Error("`claude` CLI not found".into()))
            }
        }
        "codex" => {
            if let Some(bin) = find_cli("codex") {
                let mut cmd = Command::new(bin);
                cmd.args(["exec", "-m", &req.model, "--color", "never", "-"]);
                if let Some(dir) = &repo_dir {
                    cmd.current_dir(dir);
                }
                let combined = build_cli_prompt(&system, &req.history, &req.prompt);
                run_child_with_stdin(cmd, Some(&combined), &req.request_id, active)
            } else {
                Err(Error("`codex` CLI not found".into()))
            }
        }
        "opencode" => {
            if let Some(bin) = find_cli("opencode") {
                let mut cmd = Command::new(bin);
                cmd.args(["run", "-m", &req.model]);
                if let Some(dir) = &repo_dir {
                    cmd.current_dir(dir);
                }
                let combined = build_cli_prompt(&system, &req.history, &req.prompt);
                cmd.arg(combined);
                run_child_with_stdin(cmd, None, &req.request_id, active)
            } else {
                Err(Error("`opencode` CLI not found".into()))
            }
        }
        "ollama" => {
            let mut messages = vec![json!({ "role": "system", "content": system })];
            for turn in req.history.iter().rev().take(12).rev() {
                messages.push(json!({ "role": turn.role, "content": turn.content }));
            }
            messages.push(json!({ "role": "user", "content": req.prompt }));
            let body = json!({
                "model": req.model,
                "messages": messages,
                "stream": false,
            })
            .to_string();
            let mut cmd = Command::new("curl");
            cmd.args([
                "-fsS",
                "--max-time",
                "180",
                "-H",
                "Content-Type: application/json",
                "-d",
                "@-",
                "http://127.0.0.1:11434/api/chat",
            ]);
            run_child_with_stdin(cmd, Some(&body), &req.request_id, active).and_then(|raw| {
                let v: Value = serde_json::from_str(&raw)
                    .map_err(|e| Error(format!("invalid Ollama response: {e}")))?;
                v.get("message")
                    .and_then(|m| m.get("content"))
                    .and_then(Value::as_str)
                    .map(|s| s.trim().to_string())
                    .ok_or_else(|| Error("Ollama returned no message content".into()))
            })
        }
        other => Err(Error(format!("unknown AI provider: {other}"))),
    };

    let elapsed_ms = started.elapsed().as_millis() as u64;
    match result {
        Ok(raw_reply) => {
            let (reply, actions) = extract_actions(&raw_reply);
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
    let settings_path = ctx.config.join("settings.json");

    for a in actions {
        let desc = if a.label.is_empty() {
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
        format!("Applied {} action(s).", applied.len())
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

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn extracts_origami_actions_from_fenced_reply() {
        let raw = "Sure! I'll switch Frames to Floating first mode.\n\n```origami-actions\n[\n  {\"type\": \"set_setting\", \"label\": \"Enable Floating first\", \"key\": \"frames.mode\", \"value\": \"floating\"},\n  {\"type\": \"set_module\", \"label\": \"Turn on Frames\", \"id\": \"origami.frames\", \"enabled\": true}\n]\n```\n\nAll set.";
        let (clean, actions) = extract_actions(raw);
        assert!(clean.contains("Sure! I'll switch Frames"));
        assert!(clean.contains("All set."));
        assert!(!clean.contains("origami-actions"));
        assert_eq!(actions.len(), 2);
        assert_eq!(actions[0].kind, "set_setting");
        assert_eq!(actions[0].key, "frames.mode");
        assert_eq!(actions[0].value, Value::String("floating".into()));
        assert_eq!(actions[1].id, "origami.frames");
        assert_eq!(actions[1].enabled, Some(true));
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
}

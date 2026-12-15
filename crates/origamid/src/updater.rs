//! GitHub push update checker, interactive desktop notifications, and
//! self-updating runner.
//!
//! While `origamid serve` runs, a background watcher polls the configured
//! GitHub branch (using conditional `If-None-Match` / `ETag` requests so
//! unchanged polls do not consume rate limit). When a newer commit is pushed,
//! it sends a standard FreeDesktop desktop notification (`org.freedesktop.Notifications`)
//! with an **Update now** button. Clicking **Update now** launches a detached
//! updater that pulls, rebuilds, installs, records the new commit, restarts
//! `origamid`, and notifies when done.

use std::collections::HashMap;
use std::env;
use std::fs;
use std::os::unix::fs::PermissionsExt;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::{Arc, Mutex};
use std::thread;
use std::time::{Duration, SystemTime, UNIX_EPOCH};

use serde::{Deserialize, Serialize};
use serde_json::Value;

use crate::ctx::Ctx;
use crate::desktop::find_in_path;
use crate::error::{fail, At, Error, Result};
use crate::fsx;

const DEFAULT_REPO: &str = "ShaddickDev/Origami";
const DEFAULT_BRANCH: &str = "main";
const AGENT: &str = "Origami/0.1 (+https://github.com/ShaddickDev/Origami)";
const DEFAULT_CHECK_MINUTES: u64 = 15;

#[derive(Debug, Clone, Default, Serialize, Deserialize, PartialEq, Eq)]
pub struct CommitInfo {
    pub sha: String,
    pub short_sha: String,
    pub subject: String,
    pub date: String,
    pub url: String,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
struct UpdateState {
    #[serde(default)]
    latest: Option<CommitInfo>,
    #[serde(default)]
    etag: String,
    #[serde(default)]
    last_checked: i64,
    #[serde(default)]
    last_notified_sha: String,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct UpdateStatus {
    pub installed_commit: String,
    pub installed_short: String,
    pub latest_commit: String,
    pub latest_short: String,
    pub latest_subject: String,
    pub latest_date: String,
    pub latest_url: String,
    pub available: bool,
    pub busy: bool,
    pub notified: bool,
    pub repo: String,
    pub branch: String,
    pub last_checked: i64,
}

pub struct Updater {
    ctx: Ctx,
}

pub fn valid_sha(s: &str) -> bool {
    s.len() == 40 && s.bytes().all(|b| b.is_ascii_hexdigit())
}

fn short_sha(s: &str) -> String {
    s.chars().take(7).collect()
}

fn valid_repo(s: &str) -> bool {
    let mut parts = s.split('/');
    let (Some(owner), Some(name), None) = (parts.next(), parts.next(), parts.next()) else {
        return false;
    };
    !owner.is_empty()
        && !name.is_empty()
        && owner
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || b == b'-' || b == b'_' || b == b'.')
        && name
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || b == b'-' || b == b'_' || b == b'.')
}

fn valid_branch(s: &str) -> bool {
    !s.is_empty()
        && !s.starts_with('-')
        && !s.contains("..")
        && s.bytes()
            .all(|b| b.is_ascii_alphanumeric() || b"/._-".contains(&b))
}

fn now_unix() -> i64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_secs() as i64)
        .unwrap_or(0)
}

fn shell_quote(s: &str) -> String {
    format!("'{}'", s.replace('\'', "'\\''"))
}

impl Updater {
    pub fn new(ctx: Ctx) -> Self {
        Self { ctx }
    }

    pub fn from_env() -> Result<Self> {
        Ok(Self::new(Ctx::from_env()?))
    }

    fn state_file(&self) -> PathBuf {
        self.ctx.state.join("update.json")
    }

    fn commit_file(&self) -> PathBuf {
        self.ctx.state.join("installed.commit")
    }

    fn lock_file(&self) -> PathBuf {
        self.ctx.state.join("update.lock")
    }

    fn script_file(&self) -> PathBuf {
        self.ctx.state.join("run-update.sh")
    }

    fn log_file(&self) -> PathBuf {
        self.ctx.state.join("update.log")
    }

    fn load_state(&self) -> UpdateState {
        fs::read(self.state_file())
            .ok()
            .and_then(|b| serde_json::from_slice(&b).ok())
            .unwrap_or_default()
    }

    fn save_state(&self, st: &UpdateState) -> Result<()> {
        fs::create_dir_all(&self.ctx.state).at(&self.ctx.state)?;
        let bytes = serde_json::to_vec_pretty(st)?;
        fsx::write_atomic(&self.state_file(), &bytes, 0o600)
    }

    fn settings(&self) -> serde_json::Map<String, Value> {
        fs::read(self.ctx.config.join("settings.json"))
            .ok()
            .and_then(|b| serde_json::from_slice(&b).ok())
            .unwrap_or_default()
    }

    pub fn notify_enabled(&self) -> bool {
        self.settings()
            .get("updates.notify")
            .and_then(Value::as_bool)
            .unwrap_or(true)
    }

    pub fn check_interval(&self) -> Duration {
        let mins = self
            .settings()
            .get("updates.checkIntervalMinutes")
            .and_then(Value::as_u64)
            .unwrap_or(DEFAULT_CHECK_MINUTES)
            .clamp(5, 1440);
        Duration::from_secs(mins * 60)
    }

    pub fn repo(&self) -> String {
        if let Ok(r) = env::var("ORIGAMI_UPDATE_REPO") {
            if valid_repo(r.trim()) {
                return r.trim().to_string();
            }
        }
        DEFAULT_REPO.to_string()
    }

    pub fn branch(&self) -> String {
        if let Ok(b) = env::var("ORIGAMI_UPDATE_BRANCH") {
            if valid_branch(b.trim()) {
                return b.trim().to_string();
            }
        }
        if let Some(b) = self.settings().get("updates.branch").and_then(Value::as_str) {
            if valid_branch(b.trim()) {
                return b.trim().to_string();
            }
        }
        DEFAULT_BRANCH.to_string()
    }

    /// Resolves the currently installed git commit SHA.
    pub fn installed_commit(&self) -> String {
        if let Ok(v) = env::var("ORIGAMI_INSTALLED_COMMIT") {
            let trimmed = v.trim();
            if valid_sha(trimmed) {
                return trimmed.to_ascii_lowercase();
            }
        }
        if let Ok(text) = fs::read_to_string(self.commit_file()) {
            let trimmed = text.trim();
            if valid_sha(trimmed) {
                return trimmed.to_ascii_lowercase();
            }
        }
        if let Some(built) = option_env!("ORIGAMI_BUILD_COMMIT") {
            if valid_sha(built) {
                return built.to_ascii_lowercase();
            }
        }
        let plugin = self.ctx.home.join(".config/omarchy/plugins/omagami");
        if plugin.join(".git").exists() {
            if let Ok(out) = Command::new("git")
                .args(["-C", &plugin.to_string_lossy(), "rev-parse", "HEAD"])
                .stderr(Stdio::null())
                .output()
            {
                if out.status.success() {
                    let s = String::from_utf8_lossy(&out.stdout).trim().to_string();
                    if valid_sha(&s) {
                        return s.to_ascii_lowercase();
                    }
                }
            }
        }
        String::new()
    }

    /// Records the installed commit SHA in `~/.local/state/origami/installed.commit`.
    pub fn record_installed_commit(&self, sha: &str) -> Result<()> {
        let sha = sha.trim().to_ascii_lowercase();
        if !valid_sha(&sha) {
            return fail(format!("invalid commit sha: {sha:?}"));
        }
        fs::create_dir_all(&self.ctx.state).at(&self.ctx.state)?;
        fsx::write_atomic(&self.commit_file(), format!("{sha}\n").as_bytes(), 0o600)
    }

    fn is_busy(&self) -> bool {
        let lock = self.lock_file();
        if !lock.exists() {
            return false;
        }
        // Check via flock -n without modifying anything.
        if let Some(flock) = find_in_path("flock") {
            return !Command::new(flock)
                .args(["-n", &lock.to_string_lossy(), "true"])
                .stdout(Stdio::null())
                .stderr(Stdio::null())
                .status()
                .is_ok_and(|s| s.success());
        }
        false
    }

    /// Returns the cached update status without making a network request.
    pub fn status(&self) -> UpdateStatus {
        let st = self.load_state();
        self.build_status(&st)
    }

    fn build_status(&self, st: &UpdateState) -> UpdateStatus {
        let installed = self.installed_commit();
        let latest = st.latest.clone().unwrap_or_default();
        let available = !installed.is_empty() && !latest.sha.is_empty() && latest.sha != installed;
        let notified = !latest.sha.is_empty() && st.last_notified_sha == latest.sha;
        UpdateStatus {
            installed_short: short_sha(&installed),
            installed_commit: installed,
            latest_short: if latest.short_sha.is_empty() {
                short_sha(&latest.sha)
            } else {
                latest.short_sha
            },
            latest_commit: latest.sha,
            latest_subject: latest.subject,
            latest_date: latest.date,
            latest_url: latest.url,
            available,
            busy: self.is_busy(),
            notified,
            repo: self.repo(),
            branch: self.branch(),
            last_checked: st.last_checked,
        }
    }

    /// Parses a GitHub `/repos/<owner>/<repo>/commits/<branch>` JSON payload.
    pub fn parse_commit_json(body: &[u8]) -> Result<CommitInfo> {
        let v: Value = serde_json::from_slice(body)
            .map_err(|e| Error(format!("invalid GitHub commit response: {e}")))?;
        let sha = v
            .get("sha")
            .and_then(Value::as_str)
            .unwrap_or("")
            .trim()
            .to_ascii_lowercase();
        if !valid_sha(&sha) {
            return fail("GitHub commit response did not contain a valid commit sha");
        }
        let raw_msg = v
            .pointer("/commit/message")
            .and_then(Value::as_str)
            .unwrap_or("");
        let subject_line = raw_msg.lines().next().unwrap_or("").trim();
        let subject: String = subject_line.chars().take(120).collect();
        let date = v
            .pointer("/commit/committer/date")
            .or_else(|| v.pointer("/commit/author/date"))
            .and_then(Value::as_str)
            .unwrap_or("")
            .to_string();
        let url = v
            .get("html_url")
            .and_then(Value::as_str)
            .filter(|u| u.starts_with("https://github.com/"))
            .unwrap_or("")
            .to_string();
        Ok(CommitInfo {
            short_sha: short_sha(&sha),
            sha,
            subject,
            date,
            url,
        })
    }

    /// Queries GitHub for the latest commit on the configured branch.
    pub fn check(&self) -> Result<UpdateStatus> {
        let curl = find_in_path("curl")
            .ok_or_else(|| Error("checking for updates needs curl".into()))?;
        let url = env::var("ORIGAMI_UPDATE_URL").unwrap_or_else(|_| {
            format!(
                "https://api.github.com/repos/{}/commits/{}",
                self.repo(),
                self.branch()
            )
        });
        let mut st = self.load_state();

        fs::create_dir_all(&self.ctx.state).at(&self.ctx.state)?;
        let hdr_path = self.ctx.state.join(format!("update-hdr-{}.tmp", std::process::id()));
        let body_path = self.ctx.state.join(format!("update-body-{}.tmp", std::process::id()));

        let mut cmd = Command::new(curl);
        cmd.args([
            "-sS",
            "--max-time",
            "15",
            "-A",
            AGENT,
            "-H",
            "Accept: application/vnd.github+json",
            "-D",
            &hdr_path.to_string_lossy(),
            "-o",
            &body_path.to_string_lossy(),
            "-w",
            "%{http_code}",
        ]);
        if !st.etag.is_empty() && st.latest.is_some() {
            cmd.args(["-H", &format!("If-None-Match: {}", st.etag)]);
        }
        cmd.arg(&url).stdin(Stdio::null());

        let out = cmd.output();
        let headers = fs::read_to_string(&hdr_path).unwrap_or_default();
        let body = fs::read(&body_path).unwrap_or_default();
        let _ = fs::remove_file(&hdr_path);
        let _ = fs::remove_file(&body_path);

        let out = out.map_err(|e| Error(format!("could not run curl: {e}")))?;
        if !out.status.success() {
            let err = String::from_utf8_lossy(&out.stderr).trim().to_string();
            return fail(if err.is_empty() {
                "could not check GitHub for updates".into()
            } else {
                format!("could not check GitHub for updates: {err}")
            });
        }

        let code = String::from_utf8_lossy(&out.stdout).trim().to_string();
        match code.as_str() {
            "304" => {
                st.last_checked = now_unix();
                self.save_state(&st)?;
            }
            "200" | "000" => {
                // "000" happens for local `file://` URLs in tests.
                let info = Self::parse_commit_json(&body)?;
                if let Some(etag) = extract_etag(&headers) {
                    st.etag = etag;
                }
                st.latest = Some(info);
                st.last_checked = now_unix();
                self.save_state(&st)?;
            }
            other => {
                return fail(format!("GitHub returned HTTP {other} when checking updates"));
            }
        }

        Ok(self.build_status(&st))
    }

    pub fn should_notify(&self, status: &UpdateStatus) -> bool {
        if !status.available || status.latest_commit.is_empty() {
            return false;
        }
        let st = self.load_state();
        st.last_notified_sha != status.latest_commit
    }

    pub fn mark_notified(&self, sha: &str) -> Result<()> {
        let mut st = self.load_state();
        st.last_notified_sha = sha.to_string();
        self.save_state(&st)
    }

    /// Generates the self-contained update script that safely updates Origami
    /// outside the running `origamid` process (so restarting `origamid` cannot
    /// kill the updater mid-install).
    pub fn build_update_script(&self, notify: bool) -> String {
        let repo = self.repo();
        let branch = self.branch();
        let repo_url = format!("https://github.com/{repo}");
        let lock = self.lock_file();
        let log = self.log_file();
        let commit_file = self.commit_file();
        let state_dir = &self.ctx.state;
        let plugin_dir = self.ctx.home.join(".config/omarchy/plugins/omagami");
        let omagami_state = self.ctx.state.parent().unwrap_or(state_dir).join("origami-omagami");

        // Infer install prefix from the current origamid executable when possible.
        let prefix = env::current_exe()
            .ok()
            .and_then(|p| p.parent().and_then(|b| b.parent()).map(Path::to_path_buf))
            .unwrap_or_else(|| self.ctx.home.join(".local"));

        format!(
            r#"#!/usr/bin/env bash
set -euo pipefail

NOTIFY={notify}
REPO_URL={repo_url}
BRANCH={branch}
LOCK_FILE={lock}
LOG_FILE={log}
COMMIT_FILE={commit_file}
PLUGIN_DIR={plugin_dir}
OMAGAMI_STATE={omagami_state}
PREFIX={prefix}

mkdir -p "$(dirname "$LOCK_FILE")"

exec 9>"$LOCK_FILE"
if command -v flock >/dev/null 2>&1; then
  flock -n 9 || exit 0
fi

CARD_ID=0
STAGE="Fetching source"
notify() {{
  local summary="$1" body="$2" urgency="${{3:-normal}}"
  (( NOTIFY )) || return 0
  if command -v notify-send >/dev/null 2>&1; then
    CARD_ID="$(notify-send -p -r "$CARD_ID" -a Origami -i origami -u "$urgency" -- "$summary" "$body" 2>/dev/null)" || CARD_ID=0
  fi
}}

WORK=""
cleanup() {{
  if [[ -n $WORK && -d $WORK ]]; then
    rm -rf "$WORK"
  fi
}}
trap cleanup EXIT

on_error() {{
  trap - ERR
  local detail
  detail="$(grep -m1 -Ei 'fatal:|error(\[[^]]+\])?:|CMake Error|permission denied|no space left' "$LOG_FILE" || tail -n 1 "$LOG_FILE")"
  detail="$(printf '%s' "$detail" | sed -E 's@^/[^:]+/@@' | cut -c1-160)"
  echo "Update failed during $STAGE"
  (( NOTIFY )) || return 0
  command -v notify-send >/dev/null 2>&1 || return 0
  # Release the update lock while the card waits for input.
  (
    action="$(notify-send -r "$CARD_ID" -a Origami -i origami -u critical \
      -A 'log=View log' -- "Origami update failed · $STAGE" "$detail")" || exit 0
    if [[ $action == log ]]; then xdg-open "$LOG_FILE"; fi
  ) 9>&- >/dev/null 2>&1 &
}}
trap on_error ERR

exec >"$LOG_FILE" 2>&1
echo "=== Origami update started $(date -Is) ==="
notify "Updating Origami…" "Pulling and building the latest $BRANCH commit from GitHub."

stop_origami() {{
  pkill -x origamid 2>/dev/null || true
  pkill -x origami-bar 2>/dev/null || true
  pkill -x origami-flyout 2>/dev/null || true
  pkill -x origami-spotlight 2>/dev/null || true
  pkill -x origami-snap 2>/dev/null || true
  pkill -x origami-prism 2>/dev/null || true
  sleep 0.3
}}

restart_origami() {{
  local daemon="$1"
  if command -v busctl >/dev/null 2>&1; then
    busctl --user call org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus StartServiceByName su io.github.shaddickdev.Origami 0 >/dev/null 2>&1 || true
  fi
  if [[ -x $daemon ]]; then
    "$daemon" module sync || true
  fi
}}

NEW_SHA=""
NEW_SUBJECT=""

# 1. NixOS profile install
if [[ $PREFIX == /nix/store/* ]] || ([[ -r /etc/os-release ]] && grep -q '^ID=nixos' /etc/os-release); then
  STAGE="Updating Nix profile"
  nix --extra-experimental-features "nix-command flakes" profile install "github:{repo}/$BRANCH#origami" --refresh || \
    nix --extra-experimental-features "nix-command flakes" profile upgrade origami
  restart_origami "$(command -v origamid || echo origamid)"
  notify "Origami updated" "Updated Origami via Nix flake ($BRANCH)."
  exit 0
fi

# 2. Omarchy plugin checkout
if [[ -d "$PLUGIN_DIR/.git" ]]; then
  if command -v omarchy >/dev/null 2>&1; then
    omarchy plugin update omagami --yes || {{
      git -C "$PLUGIN_DIR" fetch --quiet origin "$BRANCH"
      git -C "$PLUGIN_DIR" merge --ff-only FETCH_HEAD
    }}
  else
    git -C "$PLUGIN_DIR" fetch --quiet origin "$BRANCH"
    git -C "$PLUGIN_DIR" merge --ff-only FETCH_HEAD
  fi
  SRC="$PLUGIN_DIR"
  INSTALL_PREFIX="$HOME/.local"
else
  # System non-writable prefix: hand off to a terminal so sudo/package manager can prompt.
  if [[ ! -w $PREFIX && ! ( ! -e $PREFIX && -w "$(dirname "$PREFIX")" ) ]]; then
    if command -v xdg-terminal-exec >/dev/null 2>&1; then
      xdg-terminal-exec -- bash -c "curl -fsSL https://raw.githubusercontent.com/{repo}/$BRANCH/install.sh | bash -s -- --package; read -rsn1 -t 30 -p 'Press any key to close.' || true"
      exit 0
    fi
    echo "Install prefix $PREFIX is not writable and xdg-terminal-exec is not available."
    exit 1
  fi
  WORK="$(mktemp -d "${{TMPDIR:-/tmp}}/origami-update.XXXXXX")"
  git clone --depth 1 --branch "$BRANCH" "$REPO_URL.git" "$WORK/src"
  SRC="$WORK/src"
  INSTALL_PREFIX="$PREFIX"
fi

NEW_SHA="$(git -C "$SRC" rev-parse HEAD 2>/dev/null || true)"
NEW_SUBJECT="$(git -C "$SRC" log -1 --pretty=%s 2>/dev/null | cut -c1-120 || true)"

[[ -n $WORK ]] || WORK="$(mktemp -d "${{TMPDIR:-/tmp}}/origami-update.XXXXXX")"
BUILD_DIR="$WORK/build"

JOBS=$(( ($(nproc 2>/dev/null || echo 4) + 1) / 2 ))
(( JOBS < 1 )) && JOBS=1

STAGE="Configuring build"
notify "Updating Origami…" "Building $BRANCH · ${{NEW_SHA:0:7}}"

# D-Bus activation can omit rustup's bin directory from PATH.
if ! command -v cargo >/dev/null 2>&1; then
  cargo_bin="${{CARGO_HOME:-$HOME/.cargo}}/bin"
  if [[ ! -x "$cargo_bin/cargo" ]]; then
    echo "Cargo is required for source updates. Install Rust or add cargo to PATH."
    exit 1
  fi
  export PATH="$cargo_bin:$PATH"
fi

cmake -S "$SRC" -B "$BUILD_DIR" \
  -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_TESTING=OFF \
  -DCMAKE_INSTALL_PREFIX="$INSTALL_PREFIX" \
  -DORIGAMI_SHIP_LIQUID_SOURCE=ON \
  -DORIGAMI_LIQUID_JOBS="$JOBS"
STAGE="Building Origami"
if command -v ionice >/dev/null 2>&1; then
  CARGO_BUILD_JOBS="$JOBS" nice -n 10 ionice -c 3 cmake --build "$BUILD_DIR" -j"$JOBS"
else
  CARGO_BUILD_JOBS="$JOBS" nice -n 10 cmake --build "$BUILD_DIR" -j"$JOBS"
fi

STAGE="Installing Origami"
notify "Updating Origami…" "Installing ${{NEW_SHA:0:7}} and restarting desktop services"
stop_origami
cmake --install "$BUILD_DIR"

if [[ -d "$PLUGIN_DIR/.git" ]]; then
  mkdir -p "$OMAGAMI_STATE"
  cp "$BUILD_DIR/install_manifest.txt" "$OMAGAMI_STATE/files"
  if [[ -f "$PLUGIN_DIR/plugin/omagami/leave" ]]; then
    install -m 0755 "$PLUGIN_DIR/plugin/omagami/leave" "$OMAGAMI_STATE/leave"
  fi
fi

if [[ -n $NEW_SHA ]]; then
  printf '%s\n' "$NEW_SHA" >"$COMMIT_FILE"
fi

restart_origami "$INSTALL_PREFIX/bin/origamid"

SHORT="${{NEW_SHA:0:7}}"
if [[ -n $SHORT && -n $NEW_SUBJECT ]]; then
  notify "Origami updated" "Now on $SHORT · $NEW_SUBJECT"
elif [[ -n $SHORT ]]; then
  notify "Origami updated" "Now on $SHORT"
else
  notify "Origami updated" "Updated to the latest $BRANCH commit."
fi
echo "=== Origami update completed $(date -Is) ($SHORT) ==="
"#,
            notify = if notify { 1 } else { 0 },
            repo_url = shell_quote(&repo_url),
            branch = shell_quote(&branch),
            lock = shell_quote(&lock.to_string_lossy()),
            log = shell_quote(&log.to_string_lossy()),
            commit_file = shell_quote(&commit_file.to_string_lossy()),
            plugin_dir = shell_quote(&plugin_dir.to_string_lossy()),
            omagami_state = shell_quote(&omagami_state.to_string_lossy()),
            prefix = shell_quote(&prefix.to_string_lossy()),
            repo = repo,
        )
    }

    /// Launches the detached updater in its own session (`setsid`) so it can
    /// rebuild, stop and replace `origamid`, and restart the daemon cleanly.
    pub fn spawn_apply(&self, notify: bool) -> Result<String> {
        if self.is_busy() {
            return Ok("an update is already running".into());
        }
        fs::create_dir_all(&self.ctx.state).at(&self.ctx.state)?;
        let script = self.script_file();
        let body = self.build_update_script(notify);
        fsx::write_atomic(&script, body.as_bytes(), 0o700)?;
        let _ = fs::set_permissions(&script, fs::Permissions::from_mode(0o700));

        if let Some(setsid) = find_in_path("setsid") {
            Command::new(setsid)
                .args(["-f", "bash", &script.to_string_lossy()])
                .stdin(Stdio::null())
                .stdout(Stdio::null())
                .stderr(Stdio::null())
                .spawn()
                .map_err(|e| Error(format!("could not start updater: {e}")))?;
        } else {
            Command::new("bash")
                .arg(&script)
                .stdin(Stdio::null())
                .stdout(Stdio::null())
                .stderr(Stdio::null())
                .spawn()
                .map_err(|e| Error(format!("could not start updater: {e}")))?;
        }
        Ok(format!(
            "update started (log: {})",
            self.ctx.show(&self.log_file())
        ))
    }

    /// Runs the update synchronously in the foreground (for CLI `origamid update apply --foreground`).
    pub fn apply_foreground(&self, notify: bool) -> Result<()> {
        if self.is_busy() {
            return fail("an update is already running");
        }
        fs::create_dir_all(&self.ctx.state).at(&self.ctx.state)?;
        let script = self.script_file();
        let body = self.build_update_script(notify);
        fsx::write_atomic(&script, body.as_bytes(), 0o700)?;
        let _ = fs::set_permissions(&script, fs::Permissions::from_mode(0o700));

        let status = Command::new("bash")
            .arg(&script)
            .status()
            .map_err(|e| Error(format!("could not run updater: {e}")))?;
        if !status.success() {
            return fail(format!(
                "update failed; see {}",
                self.ctx.show(&self.log_file())
            ));
        }
        Ok(())
    }
}

fn extract_etag(headers: &str) -> Option<String> {
    for line in headers.lines() {
        let lower = line.to_ascii_lowercase();
        if lower.starts_with("etag:") {
            if let Some((_, val)) = line.split_once(':') {
                let v = val.trim();
                if !v.is_empty() {
                    return Some(v.to_string());
                }
            }
        }
    }
    None
}

fn update_body(status: &UpdateStatus) -> String {
    let mut body = format!(
        "{} · {} → {}",
        status.branch, status.installed_short, status.latest_short
    );
    if !status.latest_subject.is_empty() {
        body.push('\n');
        body.push_str(&status.latest_subject);
    }
    body.replace('&', "&amp;").replace('<', "&lt;").replace('>', "&gt;")
}

/// Sends an interactive FreeDesktop desktop notification advertising an
/// available GitHub push update with an **Update now** action button.
pub async fn send_update_notification(
    conn: &zbus::Connection,
    replaces_id: u32,
    status: &UpdateStatus,
) -> Result<u32> {
    let proxy = zbus::Proxy::new(
        conn,
        "org.freedesktop.Notifications",
        "/org/freedesktop/Notifications",
        "org.freedesktop.Notifications",
    )
    .await
    .map_err(|e| Error(format!("notifications proxy: {e}")))?;

    let body = update_body(status);
    let actions: Vec<&str> = vec!["update", "Update now", "later", "Later"];
    let mut hints: HashMap<&str, zbus::Variant<'_>> = HashMap::new();
    hints.insert("desktop-entry", zbus::Variant::from("origami"));
    hints.insert("urgency", zbus::Variant::from(1u8));

    let id: u32 = proxy
        .call(
            "Notify",
            &(
                "Origami",
                replaces_id,
                "origami",
                "Origami update available",
                body.as_str(),
                actions,
                hints,
                -1i32,
            ),
        )
        .await
        .map_err(|e| Error(format!("could not send update notification: {e}")))?;
    Ok(id)
}

/// Async variant of [`notify_once`] safe to await inside `zbus` service handlers.
pub async fn notify_once_async(status: &UpdateStatus, active_id: &Arc<Mutex<u32>>) -> Result<u32> {
    let prev = *active_id.lock().unwrap_or_else(|e| e.into_inner());
    let conn = zbus::Connection::session()
        .await
        .map_err(|e| Error(format!("session D-Bus: {e}")))?;
    let id = send_update_notification(&conn, prev, status).await?;
    *active_id.lock().unwrap_or_else(|e| e.into_inner()) = id;
    Ok(id)
}

/// Sends a notification using a session bus connection (used by CLI
/// `origamid update check --notify` or background watcher threads).
pub fn notify_once(status: &UpdateStatus, active_id: &Arc<Mutex<u32>>) -> Result<u32> {
    zbus::block_on(notify_once_async(status, active_id))
}

async fn next_signal(stream: &mut zbus::proxy::SignalStream<'_>) -> Option<zbus::Message> {
    use zbus::export::futures_core::Stream;
    std::future::poll_fn(|cx| std::pin::Pin::new(&mut *stream).poll_next(cx)).await
}

/// Background watcher launched by `origamid serve`:
/// 1. Subscribes to `org.freedesktop.Notifications.ActionInvoked` so clicking
///    **Update now** triggers `Updater::spawn_apply(true)`.
/// 2. Periodically checks GitHub `main` (with ETag caching) and posts an
///    interactive notification once per new commit.
pub fn run_watcher<F>(ctx: Ctx, active_id: Arc<Mutex<u32>>, on_change: F)
where
    F: Fn(&UpdateStatus) + Send + Sync + 'static,
{
    if env::var_os("ORIGAMI_NO_UPDATE_CHECK").is_some()
        || env::var_os("ORIGAMI_OMARCHY_LOG").is_some()
        || env::var_os("ORIGAMI_RELOAD_LOG").is_some()
    {
        return;
    }

    // Thread A: listen for notification "Update now" button clicks.
    {
        let listen_ctx = ctx.clone();
        let listen_id = active_id.clone();
        thread::spawn(move || loop {
            zbus::block_on(async {
                let Ok(conn) = zbus::Connection::session().await else {
                    return;
                };
                let Ok(proxy) = zbus::Proxy::new(
                    &conn,
                    "org.freedesktop.Notifications",
                    "/org/freedesktop/Notifications",
                    "org.freedesktop.Notifications",
                )
                .await
                else {
                    return;
                };
                let Ok(mut stream) = proxy.receive_signal("ActionInvoked").await else {
                    return;
                };
                while let Some(msg) = next_signal(&mut stream).await {
                    if let Ok((id, action)) = msg.body().deserialize::<(u32, String)>() {
                        let current = *listen_id.lock().unwrap_or_else(|e| e.into_inner());
                        if current != 0
                            && id == current
                            && (action == "update" || action == "default")
                        {
                            let u = Updater::new(listen_ctx.clone());
                            if let Err(e) = u.spawn_apply(true) {
                                eprintln!("origamid: update from notification failed: {e}");
                            }
                        }
                    }
                }
            });
            thread::sleep(Duration::from_secs(10));
        });
    }

    // Thread B (this thread): periodic GitHub push poll.
    let initial_delay = env::var("ORIGAMI_UPDATE_INITIAL_DELAY_SECS")
        .ok()
        .and_then(|s| s.parse::<u64>().ok())
        .unwrap_or(20);
    thread::sleep(Duration::from_secs(initial_delay));

    let updater = Updater::new(ctx);
    loop {
        if updater.notify_enabled() {
            match updater.check() {
                Ok(status) => {
                    on_change(&status);
                    if updater.should_notify(&status) {
                        match notify_once(&status, &active_id) {
                            Ok(_) => {
                                let _ = updater.mark_notified(&status.latest_commit);
                            }
                            Err(e) => {
                                eprintln!("origamid: update notification failed: {e}");
                            }
                        }
                    }
                }
                Err(e) => {
                    eprintln!("origamid: update check failed: {e}");
                }
            }
        }
        thread::sleep(updater.check_interval());
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn update_card_and_release_script() {
        let home = tempfile::tempdir().unwrap();
        let updater = Updater::new(Ctx::for_home(home.path()));
        let mut status = updater.status();
        status.branch = "main".into();
        status.installed_short = "6ffc01c".into();
        status.latest_short = "519fc46".into();
        status.latest_subject = "Fix <shell> & bar".into();
        assert_eq!(update_body(&status), "main · 6ffc01c → 519fc46\nFix &lt;shell&gt; &amp; bar");
        let script = updater.build_update_script(true);
        assert!(script.contains("-DBUILD_TESTING=OFF"));
        assert!(Command::new("bash").args(["-n", "-c", &script]).status().unwrap().success());
    }

    #[test]
    fn parses_github_commit_json_and_truncates_subject() {
        let json = br#"{
            "sha": "616c0ee40244f8b7f4c31c26263bbaf711ab74be",
            "html_url": "https://github.com/ShaddickDev/Origami/commit/616c0ee40244f8b7f4c31c26263bbaf711ab74be",
            "commit": {
                "message": "Add distro-detecting installer\n\nLonger body line.",
                "committer": { "date": "2026-12-13T15:16:00Z" }
            }
        }"#;
        let info = Updater::parse_commit_json(json).unwrap();
        assert_eq!(info.sha, "616c0ee40244f8b7f4c31c26263bbaf711ab74be");
        assert_eq!(info.short_sha, "616c0ee");
        assert_eq!(info.subject, "Add distro-detecting installer");
        assert_eq!(info.date, "2026-12-13T15:16:00Z");
        assert!(info.url.starts_with("https://github.com/ShaddickDev/Origami/commit/"));
    }

    #[test]
    fn rejects_invalid_sha_or_non_github_url() {
        assert!(Updater::parse_commit_json(br#"{"sha":"not-a-sha"}"#).is_err());
        let json = br#"{
            "sha": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
            "html_url": "javascript:alert(1)",
            "commit": { "message": "hello" }
        }"#;
        let info = Updater::parse_commit_json(json).unwrap();
        assert_eq!(info.url, "");
    }

    #[test]
    fn extracts_etag_case_insensitively() {
        let headers = "HTTP/2 200 \r\ncontent-type: application/json\r\nETag: W/\"abc123\"\r\n";
        assert_eq!(extract_etag(headers).as_deref(), Some("W/\"abc123\""));
    }
}

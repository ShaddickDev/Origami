//! Hyprland, through its two IPC sockets: `.socket.sock` answers requests
//! (`j/monitors`, `dispatch …`), and `.socket2.sock` streams events, one
//! `name>>data` line each.
//!
//! Since 0.55 Hyprland's config is Lua, and `dispatch X` runs
//! `hl.dispatch(X)`. Origami sends the Lua form and falls back to the classic
//! dispatcher syntax on older versions. Every argument is checked against a
//! strict pattern first, so nothing a caller sends can become Lua code.

use std::collections::{BTreeSet, HashMap};
use std::env;
use std::io::{BufRead, BufReader, ErrorKind, Read, Write};
use std::net::Shutdown;
use std::os::unix::net::UnixStream;
use std::path::PathBuf;
use std::time::{Duration, Instant};

use serde_json::Value;

use super::{Backend, Compositor, Monitor, State, Topic, Window, Workspace};
use crate::error::{fail, At, Error, Result};

pub struct Hyprland {
    dir: PathBuf,
}

/// How long the event stream must be quiet before a burst is reported, and
/// the longest a busy stream can delay a report.
const QUIET: Duration = Duration::from_millis(30);
const MAX_DELAY: Duration = Duration::from_millis(120);

impl Hyprland {
    pub fn from_env() -> Result<Hyprland> {
        let sig = env::var("HYPRLAND_INSTANCE_SIGNATURE").unwrap_or_default();
        if sig.is_empty() || sig.contains('/') || sig.contains("..") {
            return fail("HYPRLAND_INSTANCE_SIGNATURE is not set");
        }
        let mut candidates = Vec::new();
        if let Some(runtime) = env::var_os("XDG_RUNTIME_DIR") {
            candidates.push(PathBuf::from(runtime).join("hypr").join(&sig));
        }
        candidates.push(PathBuf::from("/tmp/hypr").join(&sig));
        let dir = candidates
            .iter()
            .find(|d| d.join(".socket.sock").exists())
            .unwrap_or(&candidates[0])
            .clone();
        Ok(Hyprland { dir })
    }

    /// A Hyprland whose sockets are in `dir` (used by the tests).
    pub fn at(dir: impl Into<PathBuf>) -> Hyprland {
        Hyprland { dir: dir.into() }
    }

    fn request(&self, cmd: &str) -> Result<String> {
        let path = self.dir.join(".socket.sock");
        let mut sock = UnixStream::connect(&path).at(&path)?;
        sock.set_read_timeout(Some(Duration::from_secs(5)))
            .at(&path)?;
        sock.set_write_timeout(Some(Duration::from_secs(5)))
            .at(&path)?;
        sock.write_all(cmd.as_bytes()).at(&path)?;
        sock.shutdown(Shutdown::Write).at(&path)?;
        let mut out = Vec::new();
        sock.read_to_end(&mut out).at(&path)?;
        Ok(String::from_utf8_lossy(&out).into_owned())
    }

    fn json(&self, what: &str) -> Result<Value> {
        let reply = self.request(&format!("j/{what}"))?;
        serde_json::from_str(&reply).map_err(|e| Error(format!("Hyprland's {what} reply: {e}")))
    }

    fn dispatch(&self, lua: &str, classic: &str) -> Result<()> {
        let mut reply = self.request(&format!("dispatch {lua}"))?;
        if reply.contains("Invalid dispatcher") {
            reply = self.request(&format!("dispatch {classic}"))?;
        }
        match reply.trim() {
            "ok" => Ok(()),
            other => fail(format!("Hyprland: {other}")),
        }
    }
}

/// A window address such as `0x5616cc31b980`.
fn window_id(id: &str) -> Result<&str> {
    let hex = id.strip_prefix("0x").unwrap_or("");
    if hex.is_empty() || hex.len() > 16 || !hex.bytes().all(|b| b.is_ascii_hexdigit()) {
        return fail(format!("{id:?} is not a Hyprland window id"));
    }
    Ok(id)
}

/// A workspace number such as `3` (special workspaces are negative).
fn workspace_id(id: &str) -> Result<&str> {
    let digits = id.strip_prefix('-').unwrap_or(id);
    if digits.is_empty() || digits.len() > 9 || !digits.bytes().all(|b| b.is_ascii_digit()) {
        return fail(format!("{id:?} is not a Hyprland workspace id"));
    }
    Ok(id)
}

/// Validates a special workspace name (without the `special:` prefix) so it is
/// safe inside both Lua and classic Hyprland dispatch strings.
fn special_name(name: &str) -> Option<&str> {
    let n = name.strip_prefix("special:")?;
    (!n.is_empty()
        && n.len() <= 64
        && n.bytes()
            .all(|b| b.is_ascii_alphanumeric() || b"._-".contains(&b)))
    .then_some(n)
}

impl Hyprland {
    /// Resolves a negative workspace id (e.g. `"-98"`) to its special workspace
    /// name (e.g. `"scratchpad"`), since Hyprland parses bare negative numbers
    /// in `workspace` / `movetoworkspacesilent` as relative offsets.
    fn resolve_special(&self, id: &str) -> Result<String> {
        let num: i64 = id
            .parse()
            .map_err(|_| Error(format!("{id:?} is not a Hyprland workspace id")))?;
        let list = self.json("workspaces")?;
        let name = list
            .as_array()
            .into_iter()
            .flatten()
            .find(|w| w.get("id").and_then(Value::as_i64) == Some(num))
            .and_then(|w| w.get("name").and_then(Value::as_str))
            .and_then(special_name)
            .ok_or_else(|| Error(format!("no special workspace with id {id}")))?;
        Ok(name.to_string())
    }
}

impl Backend for Hyprland {
    fn kind(&self) -> Compositor {
        Compositor::Hyprland
    }

    fn state(&self) -> Result<State> {
        parse(
            &self.json("monitors")?,
            &self.json("workspaces")?,
            &self.json("clients")?,
            &self.json("activewindow")?,
        )
    }

    fn focus_window(&self, id: &str) -> Result<()> {
        let id = window_id(id)?;
        self.dispatch(
            &format!("hl.dsp.focus({{ window = \"address:{id}\" }})"),
            &format!("focuswindow address:{id}"),
        )
    }

    fn focus_workspace(&self, id: &str) -> Result<()> {
        let id = workspace_id(id)?;
        if id.starts_with('-') {
            let name = self.resolve_special(id)?;
            return self.dispatch(
                &format!("hl.dsp.workspace.toggle_special(\"{name}\")"),
                &format!("togglespecialworkspace {name}"),
            );
        }
        self.dispatch(
            &format!("hl.dsp.focus({{ workspace = \"{id}\" }})"),
            &format!("workspace {id}"),
        )
    }

    fn move_window_to_workspace(&self, window: &str, workspace: &str) -> Result<()> {
        let (w, ws) = (window_id(window)?, workspace_id(workspace)?);
        let target = if ws.starts_with('-') {
            format!("special:{}", self.resolve_special(ws)?)
        } else {
            ws.to_string()
        };
        self.dispatch(
            &format!("hl.dsp.window.move({{ workspace = \"{target}\", follow = false, window = \"address:{w}\" }})"),
            &format!("movetoworkspacesilent {target},address:{w}"),
        )
    }

    fn watch(&self, changed: &mut dyn FnMut(&[Topic])) -> Result<()> {
        let path = self.dir.join(".socket2.sock");
        let sock = UnixStream::connect(&path).at(&path)?;
        sock.set_read_timeout(Some(QUIET)).at(&path)?;
        let mut reader = BufReader::new(sock);
        let mut line = Vec::new();
        let mut pending = BTreeSet::new();
        let mut since: Option<Instant> = None;
        loop {
            let quiet = match reader.read_until(b'\n', &mut line) {
                Ok(0) => return fail("Hyprland's event stream ended"),
                Ok(_) => {
                    if line.ends_with(b"\n") {
                        pending.extend(topics(&String::from_utf8_lossy(&line)).iter().copied());
                        line.clear();
                        since.get_or_insert_with(Instant::now);
                    }
                    false
                }
                Err(e) if matches!(e.kind(), ErrorKind::WouldBlock | ErrorKind::TimedOut) => true,
                Err(e) if e.kind() == ErrorKind::Interrupted => false,
                Err(e) => return Err(e).at(&path),
            };
            let overdue = since.is_some_and(|t| t.elapsed() >= MAX_DELAY);
            if !pending.is_empty() && (quiet || overdue) {
                let burst: Vec<Topic> = pending.iter().copied().collect();
                changed(&burst);
                pending.clear();
                since = None;
            } else if pending.is_empty() {
                since = None;
            }
        }
    }
}

/// What an event line changes.
pub fn topics(event: &str) -> &'static [Topic] {
    use Topic::*;
    match event.split(">>").next().unwrap_or("").trim() {
        "workspace" | "workspacev2" | "focusedmon" | "focusedmonv2" | "activespecial"
        | "activespecialv2" => &[Workspaces, Focus],
        "createworkspace" | "createworkspacev2" | "destroyworkspace" | "destroyworkspacev2"
        | "renameworkspace" | "moveworkspace" | "moveworkspacev2" => &[Workspaces],
        "activewindow" | "activewindowv2" => &[Windows, Focus],
        "openwindow" | "closewindow" | "movewindow" | "movewindowv2" => &[Workspaces, Windows],
        "windowtitle" | "windowtitlev2" | "changefloatingmode" | "fullscreen" | "pin"
        | "minimized" | "urgent" => &[Windows],
        "monitoradded" | "monitoraddedv2" | "monitorremoved" | "monitorremovedv2" => {
            &[Monitors, Workspaces, Windows, Focus]
        }
        "configreloaded" => &[Monitors, Workspaces, Windows, Focus, Config],
        _ => &[],
    }
}

fn text(v: &Value, key: &str) -> String {
    v.get(key)
        .and_then(Value::as_str)
        .unwrap_or_default()
        .to_string()
}

fn int(v: &Value, key: &str) -> i64 {
    v.get(key).and_then(Value::as_i64).unwrap_or_default()
}

fn flag(v: &Value, key: &str) -> bool {
    match v.get(key) {
        Some(Value::Bool(b)) => *b,
        Some(Value::Number(n)) => n.as_i64().unwrap_or(0) != 0,
        _ => false,
    }
}

fn pair(v: &Value, key: &str) -> (i32, i32) {
    let item = |i: usize| {
        v.get(key)
            .and_then(|a| a.get(i))
            .and_then(Value::as_i64)
            .unwrap_or(0) as i32
    };
    (item(0), item(1))
}

fn list<'a>(v: &'a Value, what: &str) -> Result<&'a Vec<Value>> {
    v.as_array()
        .ok_or_else(|| Error(format!("Hyprland's {what} reply is not a list")))
}

/// Builds Origami's model from Hyprland's `j/monitors`, `j/workspaces`,
/// `j/clients` and `j/activewindow` replies.
pub fn parse(
    monitors: &Value,
    workspaces: &Value,
    clients: &Value,
    active: &Value,
) -> Result<State> {
    let mut out_monitors = Vec::new();
    let mut monitor_names: HashMap<i64, String> = HashMap::new();
    let mut shown: BTreeSet<i64> = BTreeSet::new();
    let mut focused_ws: BTreeSet<i64> = BTreeSet::new();
    for m in list(monitors, "monitors")? {
        if flag(m, "disabled") {
            continue;
        }
        let name = text(m, "name");
        monitor_names.insert(int(m, "id"), name.clone());
        let scale = m
            .get("scale")
            .and_then(Value::as_f64)
            .filter(|s| *s > 0.0)
            .unwrap_or(1.0);
        let (mut w, mut h) = (int(m, "width"), int(m, "height"));
        if int(m, "transform") % 2 == 1 {
            std::mem::swap(&mut w, &mut h);
        }
        let ws = m
            .get("activeWorkspace")
            .map(|a| int(a, "id"))
            .filter(|id| *id != 0);
        let special = m
            .get("specialWorkspace")
            .map(|a| int(a, "id"))
            .filter(|id| *id != 0);
        let focused = flag(m, "focused");
        for id in ws.into_iter().chain(special) {
            shown.insert(id);
            if focused {
                focused_ws.insert(id);
            }
        }
        out_monitors.push(Monitor {
            name,
            description: text(m, "description"),
            x: int(m, "x") as i32,
            y: int(m, "y") as i32,
            width: (w as f64 / scale).round() as i32,
            height: (h as f64 / scale).round() as i32,
            scale,
            focused,
            workspace: ws.map(|id| id.to_string()),
        });
    }

    let mut out_workspaces: Vec<Workspace> = list(workspaces, "workspaces")?
        .iter()
        .map(|w| {
            let id = int(w, "id");
            let monitor = text(w, "monitor");
            Workspace {
                id: id.to_string(),
                name: text(w, "name"),
                monitor: (!monitor.is_empty()).then_some(monitor),
                windows: int(w, "windows").max(0) as u32,
                active: shown.contains(&id),
                focused: focused_ws.contains(&id),
                special: id < 0,
            }
        })
        .collect();
    // Numbered workspaces in order, then special ones.
    out_workspaces.sort_by_key(|w| {
        let id: i64 = w.id.parse().unwrap_or(0);
        (w.special, id.abs())
    });

    let active_address = text(active, "address");
    let out_windows = list(clients, "clients")?
        .iter()
        .filter(|c| c.get("mapped").and_then(Value::as_bool).unwrap_or(true))
        .map(|c| {
            let (x, y) = pair(c, "at");
            let (width, height) = pair(c, "size");
            let address = text(c, "address");
            let ws = c
                .get("workspace")
                .map(|w| int(w, "id"))
                .filter(|id| *id != 0 && *id != -1);
            Window {
                focused: !active_address.is_empty() && address == active_address,
                id: address,
                title: text(c, "title"),
                app_id: text(c, "class"),
                workspace: ws.map(|id| id.to_string()),
                monitor: c
                    .get("monitor")
                    .and_then(Value::as_i64)
                    .and_then(|id| monitor_names.get(&id).cloned()),
                x,
                y,
                width,
                height,
                floating: flag(c, "floating"),
                fullscreen: flag(c, "fullscreen"),
                pid: int(c, "pid"),
            }
        })
        .collect();

    Ok(State {
        compositor: Compositor::Hyprland.to_string(),
        monitors: out_monitors,
        workspaces: out_workspaces,
        windows: out_windows,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn ids_are_strictly_checked() {
        assert!(window_id("0x5616cc31b980").is_ok());
        for bad in [
            "",
            "0x",
            "5616",
            "0xZZ",
            "0x1\" }) os.exit(",
            "0x12345678901234567",
        ] {
            assert!(window_id(bad).is_err(), "{bad:?}");
        }
        assert!(workspace_id("3").is_ok() && workspace_id("-98").is_ok());
        for bad in ["", "-", "name:web", "1 ", "3\"", "1234567890"] {
            assert!(workspace_id(bad).is_err(), "{bad:?}");
        }
    }

    #[test]
    fn events_map_to_topics() {
        assert_eq!(
            topics("workspacev2>>2,2\n"),
            &[Topic::Workspaces, Topic::Focus]
        );
        assert_eq!(
            topics("activewindowv2>>5616cc31b980"),
            &[Topic::Windows, Topic::Focus]
        );
        assert_eq!(topics("windowtitlev2>>abc,Title"), &[Topic::Windows]);
        assert!(topics("bell>>").is_empty());
    }
}

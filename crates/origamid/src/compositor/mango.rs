//! Mango (mangowm), through its IPC socket (`$MANGO_INSTANCE_SIGNATURE`), as
//! `mmsg` talks to it: one line per request (`get all-clients`,
//! `dispatch focusid client,12`), answered by one JSON line. `watch …` keeps
//! the connection open and sends the whole state again on each change.
//!
//! Mango has tags rather than workspaces, one set per monitor. Each tag that
//! is shown or holds a window becomes a workspace with the id `MONITOR:TAG`
//! (`DP-1:3`), so a workspace always says where it is.
//!
//! Requests are built from checked parts only: ids are numbers, tags are
//! numbers in range, and monitor names are plain words, so nothing a caller
//! sends can become another request.

use std::collections::BTreeSet;
use std::env;
use std::io::{BufRead, BufReader, Write};
use std::os::unix::net::UnixStream;
use std::path::PathBuf;
use std::sync::mpsc;
use std::time::{Duration, Instant};

use serde_json::Value;

use super::{Backend, Compositor, Monitor, State, Topic, Window, Workspace};
use crate::error::{fail, At, Error, Result};

const QUIET: Duration = Duration::from_millis(30);
const MAX_DELAY: Duration = Duration::from_millis(120);
/// Mango's most tags on a monitor.
const MAX_TAG: u32 = 31;

pub struct Mango {
    socket: PathBuf,
}

impl Mango {
    pub fn from_env() -> Result<Mango> {
        match env::var_os("MANGO_INSTANCE_SIGNATURE") {
            Some(s) if !s.is_empty() => Ok(Mango { socket: s.into() }),
            _ => fail("MANGO_INSTANCE_SIGNATURE is not set"),
        }
    }

    /// A Mango listening at `socket` (used by the tests).
    pub fn at(socket: impl Into<PathBuf>) -> Mango {
        Mango {
            socket: socket.into(),
        }
    }

    fn connect(&self, request: &str) -> Result<BufReader<UnixStream>> {
        let mut sock = UnixStream::connect(&self.socket).at(&self.socket)?;
        sock.set_write_timeout(Some(Duration::from_secs(5)))
            .at(&self.socket)?;
        sock.write_all(format!("{request}\n").as_bytes())
            .at(&self.socket)?;
        Ok(BufReader::new(sock))
    }

    fn request(&self, request: &str) -> Result<Value> {
        let mut reader = self.connect(request)?;
        reader
            .get_ref()
            .set_read_timeout(Some(Duration::from_secs(5)))
            .at(&self.socket)?;
        let mut line = String::new();
        reader.read_line(&mut line).at(&self.socket)?;
        answer(&line)
    }

    fn get(&self, what: &str, key: &str) -> Result<Value> {
        let v = self.request(&format!("get {what}"))?;
        v.get(key)
            .cloned()
            .ok_or_else(|| Error(format!("Mango's {what} reply has no {key}")))
    }

    fn dispatch(&self, call: &str) -> Result<()> {
        self.request(&format!("dispatch {call}")).map(|_| ())
    }
}

/// A reply, or its `error` as an error.
fn answer(line: &str) -> Result<Value> {
    let v: Value =
        serde_json::from_str(line.trim()).map_err(|e| Error(format!("Mango's reply: {e}")))?;
    if let Some(err) = v.get("error") {
        return fail(format!("Mango: {}", err.as_str().unwrap_or("refused")));
    }
    Ok(v)
}

fn client_id(id: &str) -> Result<u64> {
    if id.is_empty() || id.len() > 10 || !id.bytes().all(|b| b.is_ascii_digit()) {
        return fail(format!("{id:?} is not a Mango window id"));
    }
    id.parse()
        .ok()
        .filter(|n| *n > 0)
        .ok_or_else(|| Error(format!("{id:?} is not a Mango window id")))
}

/// `MONITOR:TAG` → the monitor and the tag, both checked.
fn workspace(id: &str) -> Result<(&str, u32)> {
    let bad = || Error(format!("{id:?} is not a Mango workspace (MONITOR:TAG)"));
    let (mon, tag) = id.rsplit_once(':').ok_or_else(bad)?;
    let plain = !mon.is_empty()
        && mon.len() <= 63
        && mon
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || matches!(b, b'-' | b'_' | b'.'));
    let tag: u32 = tag.parse().map_err(|_| bad())?;
    if !plain || tag == 0 || tag > MAX_TAG {
        return Err(bad());
    }
    Ok((mon, tag))
}

fn text(v: &Value, key: &str) -> String {
    v.get(key)
        .and_then(Value::as_str)
        .unwrap_or_default()
        .to_string()
}

fn int(v: &Value, key: &str) -> i32 {
    v.get(key)
        .and_then(Value::as_f64)
        .map(|f| f.round() as i32)
        .unwrap_or(0)
}

fn flag(v: &Value, key: &str) -> bool {
    v.get(key).and_then(Value::as_bool).unwrap_or(false)
}

/// The numbers in a list, without tag 0 (Mango's "every tag").
fn tags(v: &Value, key: &str) -> Vec<u32> {
    v.get(key)
        .and_then(Value::as_array)
        .map(|a| {
            a.iter()
                .filter_map(Value::as_u64)
                .filter(|t| *t > 0 && *t <= MAX_TAG as u64)
                .map(|t| t as u32)
                .collect()
        })
        .unwrap_or_default()
}

/// The state, from Mango's `get all-monitors` and `get all-clients` replies.
pub fn parse(monitors: &Value, clients: &Value) -> State {
    let mons = monitors.as_array().cloned().unwrap_or_default();
    let wins = clients.as_array().cloned().unwrap_or_default();

    let mut out_monitors = Vec::new();
    let mut out_workspaces = Vec::new();
    for m in &mons {
        let name = text(m, "name");
        let focused = flag(m, "active");
        let shown = tags(m, "active_tags");
        out_monitors.push(Monitor {
            name: name.clone(),
            description: String::new(),
            x: int(m, "x"),
            y: int(m, "y"),
            width: int(m, "width"),
            height: int(m, "height"),
            scale: m.get("scale").and_then(Value::as_f64).unwrap_or(1.0),
            focused,
            workspace: shown.first().map(|t| format!("{name}:{t}")),
        });
        for t in m
            .get("tags")
            .and_then(Value::as_array)
            .cloned()
            .unwrap_or_default()
        {
            let Some(index) = t.get("index").and_then(Value::as_u64) else {
                continue;
            };
            let windows = t.get("client_count").and_then(Value::as_u64).unwrap_or(0) as u32;
            let active = flag(&t, "is_active") || shown.contains(&(index as u32));
            if index == 0 || (!active && windows == 0) {
                continue;
            }
            out_workspaces.push(Workspace {
                id: format!("{name}:{index}"),
                name: index.to_string(),
                monitor: Some(name.clone()),
                windows,
                active,
                focused: active && focused,
                special: false,
            });
        }
    }

    let windows = wins
        .iter()
        .filter(|c| !flag(c, "is_scratchpad") && !flag(c, "is_minimized"))
        .map(|c| {
            let monitor = text(c, "monitor");
            let workspace = tags(c, "tags")
                .first()
                .filter(|_| !monitor.is_empty())
                .map(|t| format!("{monitor}:{t}"));
            Window {
                id: c.get("id").and_then(Value::as_u64).unwrap_or(0).to_string(),
                title: text(c, "title"),
                app_id: text(c, "appid"),
                workspace,
                monitor: (!monitor.is_empty()).then_some(monitor),
                x: int(c, "x"),
                y: int(c, "y"),
                width: int(c, "width"),
                height: int(c, "height"),
                floating: flag(c, "is_floating"),
                fullscreen: flag(c, "is_fullscreen") || flag(c, "is_fakefullscreen"),
                focused: flag(c, "is_focused"),
                pid: c.get("pid").and_then(Value::as_i64).unwrap_or(0),
            }
        })
        .collect();

    State {
        compositor: "mango".into(),
        monitors: out_monitors,
        workspaces: out_workspaces,
        windows,
    }
}

/// What each watch says has changed.
const WATCHES: &[(&str, &[Topic])] = &[
    ("watch all-monitors", &[Topic::Monitors, Topic::Workspaces]),
    ("watch all-tags", &[Topic::Workspaces]),
    (
        "watch all-clients",
        &[Topic::Windows, Topic::Workspaces, Topic::Focus],
    ),
];

impl Backend for Mango {
    fn kind(&self) -> Compositor {
        Compositor::Mango
    }

    fn state(&self) -> Result<State> {
        Ok(parse(
            &self.get("all-monitors", "monitors")?,
            &self.get("all-clients", "clients")?,
        ))
    }

    fn focus_window(&self, id: &str) -> Result<()> {
        self.dispatch(&format!("focusid client,{}", client_id(id)?))
    }

    fn focus_workspace(&self, id: &str) -> Result<()> {
        let (mon, tag) = workspace(id)?;
        self.dispatch(&format!("viewcrossmon,{tag},{mon}"))
    }

    fn move_window_to_workspace(&self, window: &str, workspace_id: &str) -> Result<()> {
        let id = client_id(window)?;
        let (mon, tag) = workspace(workspace_id)?;
        let on = self
            .state()?
            .windows
            .into_iter()
            .find(|w| w.id == id.to_string())
            .and_then(|w| w.monitor);
        if on.as_deref() == Some(mon) {
            self.dispatch(&format!("tagsilent,{tag} client,{id}"))
        } else {
            self.dispatch(&format!("tagcrossmon,{tag},{mon} client,{id}"))
        }
    }

    fn watch(&self, changed: &mut dyn FnMut(&[Topic])) -> Result<()> {
        struct StopStreams(Vec<UnixStream>);
        impl Drop for StopStreams {
            fn drop(&mut self) {
                for s in &self.0 {
                    let _ = s.shutdown(std::net::Shutdown::Both);
                }
            }
        }
        let (tx, rx) = mpsc::channel::<Option<&'static [Topic]>>();
        let mut stop = StopStreams(Vec::new());
        for (request, topics) in WATCHES {
            let mut reader = self.connect(request)?;
            if let Ok(clone) = reader.get_ref().try_clone() {
                stop.0.push(clone);
            }
            let tx = tx.clone();
            std::thread::spawn(move || {
                let mut line = String::new();
                // The first reply is the state as it is now.
                let _ = reader.read_line(&mut line);
                loop {
                    line.clear();
                    match reader.read_line(&mut line) {
                        Ok(n) if n > 0 => {
                            if tx.send(Some(topics)).is_err() {
                                return;
                            }
                        }
                        _ => {
                            let _ = tx.send(None);
                            return;
                        }
                    }
                }
            });
        }
        drop(tx);
        let mut pending = BTreeSet::new();
        let mut since: Option<Instant> = None;
        loop {
            let quiet = match rx.recv_timeout(QUIET) {
                Ok(Some(t)) => {
                    pending.extend(t.iter().copied());
                    since.get_or_insert_with(Instant::now);
                    false
                }
                Ok(None) | Err(mpsc::RecvTimeoutError::Disconnected) => {
                    return fail("Mango's event stream ended");
                }
                Err(mpsc::RecvTimeoutError::Timeout) => true,
            };
            // Sent once changes settle, or every MAX_DELAY while they don't.
            let overdue = since.is_some_and(|t| t.elapsed() >= MAX_DELAY);
            if !pending.is_empty() && (quiet || overdue) {
                let burst: Vec<Topic> = pending.iter().copied().collect();
                changed(&burst);
                pending.clear();
                since = None;
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;
    use std::io::Read;
    use std::os::unix::net::UnixListener;

    fn sample() -> (Value, Value) {
        let monitors = json!([
            {"name": "DP-1", "active": true, "x": 0, "y": 0, "width": 2560, "height": 1440, "scale": 1.0,
             "active_tags": [2], "tags": [
                {"index": 1, "is_active": false, "is_urgent": false, "layout": "T", "client_count": 1},
                {"index": 2, "is_active": true, "is_urgent": false, "layout": "T", "client_count": 1},
                {"index": 3, "is_active": false, "is_urgent": false, "layout": "T", "client_count": 0}]},
            {"name": "HDMI-A-1", "active": false, "x": 2560, "y": 0, "width": 1920, "height": 1080, "scale": 1.25,
             "active_tags": [1], "tags": [
                {"index": 1, "is_active": true, "is_urgent": false, "layout": "S", "client_count": 0}]}
        ]);
        let clients = json!([
            {"id": 12, "pid": 400, "title": "Docs", "appid": "firefox", "monitor": "DP-1", "tags": [2],
             "is_focused": true, "is_floating": false, "is_fullscreen": false, "x": 10, "y": 20,
             "width": 1200, "height": 1400},
            {"id": 13, "pid": 401, "title": "", "appid": "foot", "monitor": "DP-1", "tags": [1],
             "is_focused": false, "is_floating": true, "is_fakefullscreen": true, "x": 0, "y": 0,
             "width": 800, "height": 600},
            {"id": 14, "pid": 402, "title": "Notes", "appid": "notes", "monitor": "DP-1", "tags": [3],
             "is_scratchpad": true}
        ]);
        (monitors, clients)
    }

    #[test]
    fn mangos_replies_become_the_state() {
        let (m, c) = sample();
        let s = parse(&m, &c);
        assert_eq!(s.compositor, "mango");
        assert_eq!(s.monitors.len(), 2);
        assert!(s.monitors[0].focused && !s.monitors[1].focused);
        assert_eq!(s.monitors[0].workspace.as_deref(), Some("DP-1:2"));
        assert_eq!(s.monitors[1].scale, 1.25);
        // Shown tags and tags with windows; empty hidden tags are left out.
        let wss: Vec<(&str, bool, bool)> = s
            .workspaces
            .iter()
            .map(|w| (w.id.as_str(), w.active, w.focused))
            .collect();
        assert_eq!(
            wss,
            [
                ("DP-1:1", false, false),
                ("DP-1:2", true, true),
                ("HDMI-A-1:1", true, false)
            ]
        );
        // Scratchpad windows aren't on a workspace.
        assert_eq!(s.windows.len(), 2);
        let docs = &s.windows[0];
        assert_eq!(
            (
                docs.id.as_str(),
                docs.workspace.as_deref(),
                docs.width,
                docs.focused
            ),
            ("12", Some("DP-1:2"), 1200, true)
        );
        assert!(s.windows[1].floating && s.windows[1].fullscreen);
    }

    #[test]
    fn requests_take_only_checked_parts() {
        assert!(client_id("12 client,1").is_err());
        assert!(client_id("0").is_err());
        assert!(workspace("DP-1:2").is_ok());
        assert_eq!(workspace("DP-1:2").unwrap(), ("DP-1", 2));
        for bad in [
            "DP-1",
            "DP-1:0",
            "DP-1:32",
            "DP 1:2",
            "DP-1,x:2",
            ":2",
            "DP-1:2\nquit",
        ] {
            assert!(workspace(bad).is_err(), "{bad}");
        }
    }

    #[test]
    fn actions_go_to_mango_as_mmsg_sends_them() {
        let dir = tempfile::tempdir().unwrap();
        let path = dir.path().join("mango.sock");
        let listener = UnixListener::bind(&path).unwrap();
        let (m, c) = sample();
        let server = std::thread::spawn(move || {
            let mut got = Vec::new();
            for _ in 0..5 {
                let (mut s, _) = listener.accept().unwrap();
                let mut line = String::new();
                BufReader::new(s.try_clone().unwrap())
                    .read_line(&mut line)
                    .unwrap();
                let line = line.trim().to_string();
                let reply = match line.as_str() {
                    "get all-monitors" => json!({ "monitors": m }).to_string(),
                    "get all-clients" => json!({ "clients": c }).to_string(),
                    l if l.starts_with("dispatch viewcrossmon,9") => {
                        r#"{"error":"unknown function"}"#.to_string()
                    }
                    _ => r#"{"success":true}"#.to_string(),
                };
                got.push(line);
                s.write_all(format!("{reply}\n").as_bytes()).unwrap();
                let _ = s.read(&mut [0u8; 1]);
            }
            got
        });
        let mango = Mango::at(&path);
        mango.focus_window("12").unwrap();
        // Same monitor: tagged quietly; the state is read first to know.
        mango.move_window_to_workspace("12", "DP-1:3").unwrap();
        let err = mango.focus_workspace("DP-1:9").unwrap_err();
        assert!(err.0.contains("unknown function"), "{}", err.0);
        let got = server.join().unwrap();
        assert_eq!(
            got,
            [
                "dispatch focusid client,12",
                "get all-monitors",
                "get all-clients",
                "dispatch tagsilent,3 client,12",
                "dispatch viewcrossmon,9,DP-1"
            ]
        );
    }
}

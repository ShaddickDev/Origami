//! niri, through its IPC socket (`$NIRI_SOCKET`): one JSON request per
//! connection, answered by one JSON line (`{"Ok": …}` or `{"Err": "…"}`).
//! `"EventStream"` keeps the connection open and sends one event a line.
//!
//! Requests are built as JSON values, never as text, and ids are numbers, so
//! nothing a caller sends can become another request.

use std::collections::BTreeSet;
use std::env;
use std::io::{BufRead, BufReader, ErrorKind, Write};
use std::os::unix::net::UnixStream;
use std::path::PathBuf;
use std::time::{Duration, Instant};

use serde_json::{json, Value};

use super::{Backend, Compositor, Monitor, State, Topic, Window, Workspace};
use crate::error::{fail, At, Error, Result};

const QUIET: Duration = Duration::from_millis(30);
const MAX_DELAY: Duration = Duration::from_millis(120);

pub struct Niri {
    socket: PathBuf,
}

impl Niri {
    pub fn from_env() -> Result<Niri> {
        match env::var_os("NIRI_SOCKET") {
            Some(s) if !s.is_empty() => Ok(Niri { socket: s.into() }),
            _ => fail("NIRI_SOCKET is not set"),
        }
    }

    /// A niri listening at `socket` (used by the tests).
    pub fn at(socket: impl Into<PathBuf>) -> Niri {
        Niri {
            socket: socket.into(),
        }
    }

    fn connect(&self, request: &Value) -> Result<BufReader<UnixStream>> {
        let mut sock = UnixStream::connect(&self.socket).at(&self.socket)?;
        sock.set_write_timeout(Some(Duration::from_secs(5)))
            .at(&self.socket)?;
        sock.write_all(format!("{request}\n").as_bytes())
            .at(&self.socket)?;
        Ok(BufReader::new(sock))
    }

    fn request(&self, request: Value) -> Result<Value> {
        let mut reader = self.connect(&request)?;
        reader
            .get_ref()
            .set_read_timeout(Some(Duration::from_secs(5)))
            .at(&self.socket)?;
        let mut line = String::new();
        reader.read_line(&mut line).at(&self.socket)?;
        answer(&line)
    }

    fn get(&self, what: &str) -> Result<Value> {
        let ok = self.request(json!(what))?;
        ok.get(what)
            .cloned()
            .ok_or_else(|| Error(format!("niri's {what} reply has no {what}")))
    }

    fn action(&self, action: Value) -> Result<()> {
        self.request(json!({ "Action": action })).map(|_| ())
    }
}

/// The `Ok` part of a reply, or its `Err` as an error.
fn answer(line: &str) -> Result<Value> {
    let v: Value =
        serde_json::from_str(line.trim()).map_err(|e| Error(format!("niri's reply: {e}")))?;
    if let Some(err) = v.get("Err") {
        return fail(format!("niri: {}", err.as_str().unwrap_or("refused")));
    }
    v.get("Ok")
        .cloned()
        .ok_or_else(|| Error("niri's reply has neither Ok nor Err".into()))
}

fn number(id: &str, what: &str) -> Result<u64> {
    if id.is_empty() || id.len() > 19 || !id.bytes().all(|b| b.is_ascii_digit()) {
        return fail(format!("{id:?} is not a niri {what} id"));
    }
    id.parse()
        .map_err(|_| Error(format!("{id:?} is not a niri {what} id")))
}

fn text(v: &Value, key: &str) -> String {
    v.get(key)
        .and_then(Value::as_str)
        .unwrap_or_default()
        .to_string()
}

fn int(v: Option<&Value>) -> i32 {
    v.and_then(|n| n.as_f64())
        .map(|f| f.round() as i32)
        .unwrap_or(0)
}

/// The state, from niri's Outputs, Workspaces and Windows replies.
pub fn parse(outputs: &Value, workspaces: &Value, windows: &Value) -> State {
    let ws = workspaces.as_array().cloned().unwrap_or_default();
    let wins = windows.as_array().cloned().unwrap_or_default();
    let focused_output = ws
        .iter()
        .find(|w| w.get("is_focused").and_then(Value::as_bool) == Some(true))
        .map(|w| text(w, "output"));

    let mut monitors: Vec<Monitor> = outputs
        .as_object()
        .map(|o| o.values().cloned().collect::<Vec<_>>())
        .unwrap_or_default()
        .iter()
        .filter_map(|o| {
            let logical = o.get("logical").filter(|l| !l.is_null())?;
            let name = text(o, "name");
            Some(Monitor {
                description: format!("{} {}", text(o, "make"), text(o, "model"))
                    .trim()
                    .to_string(),
                x: int(logical.get("x")),
                y: int(logical.get("y")),
                width: int(logical.get("width")),
                height: int(logical.get("height")),
                scale: logical.get("scale").and_then(Value::as_f64).unwrap_or(1.0),
                focused: focused_output.as_deref() == Some(name.as_str()),
                workspace: ws
                    .iter()
                    .find(|w| {
                        text(w, "output") == name
                            && w.get("is_active").and_then(Value::as_bool) == Some(true)
                    })
                    .and_then(|w| w.get("id").and_then(Value::as_u64))
                    .map(|i| i.to_string()),
                name,
            })
        })
        .collect();
    monitors.sort_by(|a, b| (a.x, a.y, &a.name).cmp(&(b.x, b.y, &b.name)));

    // In order along each output, as niri shows them.
    let mut ordered: Vec<&Value> = ws.iter().collect();
    ordered.sort_by_key(|w| {
        (
            text(w, "output"),
            w.get("idx").and_then(Value::as_u64).unwrap_or(0),
        )
    });
    let workspaces: Vec<Workspace> = ordered
        .into_iter()
        .filter_map(|w| {
            let id = w.get("id")?.as_u64()?;
            let idx = w.get("idx").and_then(Value::as_u64).unwrap_or(id);
            Some(Workspace {
                id: id.to_string(),
                name: w
                    .get("name")
                    .and_then(Value::as_str)
                    .map(String::from)
                    .unwrap_or_else(|| idx.to_string()),
                monitor: Some(text(w, "output")).filter(|o| !o.is_empty()),
                windows: wins
                    .iter()
                    .filter(|x| x.get("workspace_id").and_then(Value::as_u64) == Some(id))
                    .count() as u32,
                active: w.get("is_active").and_then(Value::as_bool).unwrap_or(false),
                focused: w
                    .get("is_focused")
                    .and_then(Value::as_bool)
                    .unwrap_or(false),
                special: false,
            })
        })
        .collect();

    let windows = wins
        .iter()
        .filter_map(|x| {
            let id = x.get("id")?.as_u64()?;
            let workspace = x.get("workspace_id").and_then(Value::as_u64);
            let monitor = workspace.and_then(|wid| {
                ws.iter()
                    .find(|w| w.get("id").and_then(Value::as_u64) == Some(wid))
                    .map(|w| text(w, "output"))
                    .filter(|o| !o.is_empty())
            });
            let origin = monitor
                .as_ref()
                .and_then(|m| monitors.iter().find(|o| &o.name == m))
                .map(|o| (o.x, o.y))
                .unwrap_or((0, 0));
            let layout = x.get("layout");
            let pos = layout
                .and_then(|l| l.get("tile_pos_in_workspace_view"))
                .filter(|p| !p.is_null());
            let size = layout.and_then(|l| l.get("window_size"));
            Some(Window {
                id: id.to_string(),
                title: text(x, "title"),
                app_id: text(x, "app_id"),
                workspace: workspace.map(|w| w.to_string()),
                monitor,
                x: origin.0 + int(pos.and_then(|p| p.get(0))),
                y: origin.1 + int(pos.and_then(|p| p.get(1))),
                width: int(size.and_then(|s| s.get(0))),
                height: int(size.and_then(|s| s.get(1))),
                floating: x
                    .get("is_floating")
                    .and_then(Value::as_bool)
                    .unwrap_or(false),
                fullscreen: false,
                focused: x
                    .get("is_focused")
                    .and_then(Value::as_bool)
                    .unwrap_or(false),
                pid: x.get("pid").and_then(Value::as_i64).unwrap_or(0),
            })
        })
        .collect();

    State {
        compositor: Compositor::Niri.to_string(),
        monitors,
        workspaces,
        windows,
    }
}

/// What an event line changes.
pub fn topics(event: &str) -> &'static [Topic] {
    use Topic::*;
    let Ok(v) = serde_json::from_str::<Value>(event.trim()) else {
        return &[];
    };
    let name = v
        .as_object()
        .and_then(|o| o.keys().next().cloned())
        .unwrap_or_default();
    match name.as_str() {
        "WorkspacesChanged" => &[Monitors, Workspaces, Focus],
        "WorkspaceActivated" | "WorkspaceActiveWindowChanged" => &[Workspaces, Focus],
        "WindowsChanged" | "WindowOpenedOrChanged" | "WindowClosed" => &[Workspaces, Windows],
        "WindowFocusChanged" => &[Windows, Focus],
        "WindowLayoutsChanged" => &[Windows],
        "ConfigLoaded" => &[Monitors, Workspaces, Windows, Focus, Config],
        _ => &[],
    }
}

impl Backend for Niri {
    fn kind(&self) -> Compositor {
        Compositor::Niri
    }

    fn state(&self) -> Result<State> {
        Ok(parse(
            &self.get("Outputs")?,
            &self.get("Workspaces")?,
            &self.get("Windows")?,
        ))
    }

    fn focus_window(&self, id: &str) -> Result<()> {
        self.action(json!({ "FocusWindow": { "id": number(id, "window")? } }))
    }

    fn focus_workspace(&self, id: &str) -> Result<()> {
        self.action(
            json!({ "FocusWorkspace": { "reference": { "Id": number(id, "workspace")? } } }),
        )
    }

    fn move_window_to_workspace(&self, window: &str, workspace: &str) -> Result<()> {
        self.action(json!({ "MoveWindowToWorkspace": {
            "window_id": number(window, "window")?,
            "reference": { "Id": number(workspace, "workspace")? },
            "focus": false,
        } }))
    }

    fn watch(&self, changed: &mut dyn FnMut(&[Topic])) -> Result<()> {
        let mut reader = self.connect(&json!("EventStream"))?;
        let mut first = String::new();
        reader.read_line(&mut first).at(&self.socket)?;
        answer(&first)?;
        reader
            .get_ref()
            .set_read_timeout(Some(QUIET))
            .at(&self.socket)?;
        let mut line = Vec::new();
        let mut pending = BTreeSet::new();
        let mut since: Option<Instant> = None;
        loop {
            let quiet = match reader.read_until(b'\n', &mut line) {
                Ok(0) => return fail("niri's event stream ended"),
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
                Err(e) => return Err(e).at(&self.socket),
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

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Read;
    use std::os::unix::net::UnixListener;

    fn sample() -> (Value, Value, Value) {
        let outputs = json!({
            "DP-1": {"name": "DP-1", "make": "Dell", "model": "U27", "logical":
                {"x": 0, "y": 0, "width": 2560, "height": 1440, "scale": 1.0, "transform": "Normal"}},
            "HDMI-A-1": {"name": "HDMI-A-1", "make": "LG", "model": "TV", "logical":
                {"x": 2560, "y": 0, "width": 1600, "height": 900, "scale": 1.2, "transform": "Normal"}},
            "eDP-1": {"name": "eDP-1", "make": "", "model": "", "logical": null}
        });
        let workspaces = json!([
            {"id": 7, "idx": 2, "name": null, "output": "DP-1", "is_active": false, "is_focused": false},
            {"id": 5, "idx": 1, "name": "web", "output": "DP-1", "is_active": true, "is_focused": true},
            {"id": 9, "idx": 1, "name": null, "output": "HDMI-A-1", "is_active": true, "is_focused": false}
        ]);
        let windows = json!([
            {"id": 12, "title": "Docs", "app_id": "firefox", "pid": 400, "workspace_id": 5,
             "is_focused": true, "is_floating": false,
             "layout": {"tile_pos_in_workspace_view": [16.0, 8.0], "window_size": [1200, 1400]}},
            {"id": 13, "title": null, "app_id": "foot", "pid": 401, "workspace_id": 9,
             "is_focused": false, "is_floating": true, "layout": {"tile_pos_in_workspace_view": null, "window_size": [800, 600]}}
        ]);
        (outputs, workspaces, windows)
    }

    #[test]
    fn niris_replies_become_the_state() {
        let (o, ws, w) = sample();
        let s = parse(&o, &ws, &w);
        assert_eq!(s.compositor, "niri");
        // Outputs that are off are left out.
        let names: Vec<&str> = s.monitors.iter().map(|m| m.name.as_str()).collect();
        assert_eq!(names, ["DP-1", "HDMI-A-1"]);
        assert!(s.monitors[0].focused && !s.monitors[1].focused);
        assert_eq!(s.monitors[0].workspace.as_deref(), Some("5"));
        assert_eq!(s.monitors[0].description, "Dell U27");
        // In niri's order along each output, named or numbered.
        let wss: Vec<(&str, &str)> = s
            .workspaces
            .iter()
            .map(|w| (w.id.as_str(), w.name.as_str()))
            .collect();
        assert_eq!(wss, [("5", "web"), ("7", "2"), ("9", "1")]);
        assert_eq!(s.workspaces[0].windows, 1);
        assert!(s.workspaces[0].focused);
        let docs = &s.windows[0];
        assert_eq!(
            (docs.x, docs.y, docs.width, docs.monitor.as_deref()),
            (16, 8, 1200, Some("DP-1"))
        );
        assert!(docs.focused);
        let term = &s.windows[1];
        assert_eq!(
            (term.x, term.title.as_str(), term.floating),
            (2560, "", true)
        );
    }

    #[test]
    fn events_map_to_topics() {
        assert_eq!(
            topics(r#"{"WindowFocusChanged":{"id":12}}"#),
            &[Topic::Windows, Topic::Focus]
        );
        assert!(topics(r#"{"ConfigLoaded":{"failed":false}}"#).contains(&Topic::Config));
        assert!(topics(r#"{"KeyboardLayoutSwitched":{"idx":1}}"#).is_empty());
        assert!(topics("not json").is_empty());
    }

    #[test]
    fn actions_are_json_with_number_ids() {
        assert!(number("12; rm", "window").is_err());
        assert!(number("", "window").is_err());
        let dir = tempfile::tempdir().unwrap();
        let path = dir.path().join("niri.sock");
        let listener = UnixListener::bind(&path).unwrap();
        let server = std::thread::spawn(move || {
            let mut got = Vec::new();
            for _ in 0..2 {
                let (mut s, _) = listener.accept().unwrap();
                let mut line = String::new();
                BufReader::new(s.try_clone().unwrap())
                    .read_line(&mut line)
                    .unwrap();
                got.push(line.trim().to_string());
                let reply = if got.len() == 1 {
                    r#"{"Ok":"Handled"}"#
                } else {
                    r#"{"Err":"no such workspace"}"#
                };
                s.write_all(format!("{reply}\n").as_bytes()).unwrap();
                let _ = s.read(&mut [0u8; 1]);
            }
            got
        });
        let niri = Niri::at(&path);
        niri.move_window_to_workspace("12", "5").unwrap();
        let err = niri.focus_workspace("99").unwrap_err();
        assert!(err.0.contains("no such workspace"), "{}", err.0);
        let got = server.join().unwrap();
        let first: Value = serde_json::from_str(&got[0]).unwrap();
        assert_eq!(
            first,
            json!({"Action": {"MoveWindowToWorkspace": {"window_id": 12, "reference": {"Id": 5}, "focus": false}}})
        );
        assert_eq!(
            serde_json::from_str::<Value>(&got[1]).unwrap(),
            json!({"Action": {"FocusWorkspace": {"reference": {"Id": 99}}}})
        );
    }
}

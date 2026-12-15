//! The compositor layer against a fake Hyprland: real Unix sockets serving
//! made-up monitors, workspaces and windows, recording every dispatch, and
//! streaming events. The D-Bus test runs `origamid serve` on a private bus.

use std::io::{BufRead, BufReader, Read, Write};
use std::os::unix::net::{UnixListener, UnixStream};
use std::path::{Path, PathBuf};
use std::process::{Child, Command, Stdio};
use std::sync::mpsc;
use std::sync::{Arc, Mutex};
use std::thread;
use std::time::Duration;

use origamid::compositor::hyprland::Hyprland;
use origamid::compositor::{Backend, Topic};
use origamid::service::{
    BUS_NAME, COMPOSITOR_INTERFACE, DESKTOP_INTERFACE, MODULES_INTERFACE, PATH, SHELLS_INTERFACE,
    WALLPAPERS_INTERFACE,
};
use serde_json::Value;

const SIG: &str = "testsig_0_0";

struct FakeHyprland {
    _root: tempfile::TempDir,
    runtime: PathBuf,
    dir: PathBuf,
    requests: Arc<Mutex<Vec<String>>>,
    events: Arc<Mutex<Option<UnixStream>>>,
}

impl FakeHyprland {
    /// `classic`: behave like Hyprland before Lua, which rejects `hl.` dispatches.
    fn start(classic: bool) -> FakeHyprland {
        let root = tempfile::tempdir().unwrap();
        let runtime = root.path().to_path_buf();
        let dir = runtime.join("hypr").join(SIG);
        std::fs::create_dir_all(&dir).unwrap();
        let requests = Arc::new(Mutex::new(Vec::new()));
        let events = Arc::new(Mutex::new(None));

        let listener = UnixListener::bind(dir.join(".socket.sock")).unwrap();
        let log = requests.clone();
        thread::spawn(move || {
            for conn in listener.incoming() {
                let Ok(mut conn) = conn else { return };
                let mut req = String::new();
                conn.read_to_string(&mut req).unwrap();
                log.lock().unwrap().push(req.clone());
                let reply = if let Some(what) = req.strip_prefix("j/") {
                    std::fs::read_to_string(fixtures().join(format!("{what}.json"))).unwrap()
                } else if classic && req.starts_with("dispatch hl.") {
                    "Invalid dispatcher".to_string()
                } else {
                    "ok".to_string()
                };
                let _ = conn.write_all(reply.as_bytes());
            }
        });

        let listener = UnixListener::bind(dir.join(".socket2.sock")).unwrap();
        let slot = events.clone();
        thread::spawn(move || {
            for conn in listener.incoming() {
                let Ok(conn) = conn else { return };
                *slot.lock().unwrap() = Some(conn);
            }
        });
        FakeHyprland {
            _root: root,
            runtime,
            dir,
            requests,
            events,
        }
    }

    fn backend(&self) -> Hyprland {
        Hyprland::at(&self.dir)
    }

    fn dispatches(&self) -> Vec<String> {
        self.requests
            .lock()
            .unwrap()
            .iter()
            .filter(|r| r.starts_with("dispatch"))
            .cloned()
            .collect()
    }

    /// Sends event lines once a watcher is connected.
    fn send(&self, lines: &str) {
        for _ in 0..200 {
            if let Some(stream) = self.events.lock().unwrap().as_mut() {
                stream.write_all(lines.as_bytes()).unwrap();
                return;
            }
            thread::sleep(Duration::from_millis(10));
        }
        panic!("nothing connected to the event socket");
    }

    fn close_events(&self) {
        if let Some(s) = self.events.lock().unwrap().take() {
            let _ = s.shutdown(std::net::Shutdown::Both);
        }
    }
}

fn fixtures() -> PathBuf {
    Path::new(env!("CARGO_MANIFEST_DIR")).join("tests/fixtures/hyprland")
}

#[test]
fn state_is_read_and_normalised() {
    let hypr = FakeHyprland::start(false);
    let s = hypr.backend().state().unwrap();
    assert_eq!(s.compositor, "hyprland");

    // The switched-off monitor is left out; scale and rotation give logical sizes.
    assert_eq!(s.monitors.len(), 2);
    let a = &s.monitors[0];
    assert_eq!(
        (a.name.as_str(), a.width, a.height, a.focused),
        ("DP-1", 2560, 1440, true)
    );
    assert_eq!(a.workspace.as_deref(), Some("2"));
    let b = &s.monitors[1];
    assert_eq!(
        (b.width, b.height),
        (1080, 1920),
        "a rotated monitor swaps width and height"
    );

    // Numbered workspaces in order, special ones last.
    let ids: Vec<&str> = s.workspaces.iter().map(|w| w.id.as_str()).collect();
    assert_eq!(ids, ["1", "2", "11", "-98"]);
    let ws = |id: &str| s.workspaces.iter().find(|w| w.id == id).unwrap();
    assert!(ws("2").active && ws("2").focused);
    assert!(
        ws("11").active && !ws("11").focused,
        "shown, but not on the focused monitor"
    );
    assert!(!ws("1").active);
    assert!(ws("-98").special && ws("-98").active && ws("-98").focused);

    // Unmapped windows are left out; monitors are named; focus is marked.
    assert_eq!(s.windows.len(), 3);
    let shell = s.windows.iter().find(|w| w.id == "0xaa02").unwrap();
    assert!(shell.focused && shell.floating && shell.fullscreen);
    assert_eq!(shell.monitor.as_deref(), Some("DP-1"));
    assert_eq!(shell.workspace.as_deref(), Some("2"));
    let page = s.windows.iter().find(|w| w.id == "0xaa03").unwrap();
    assert_eq!(page.title, "Página ✓");
    assert_eq!(page.monitor.as_deref(), Some("HDMI-A-1"));
    assert_eq!(s.windows.iter().filter(|w| w.focused).count(), 1);
}

#[test]
fn actions_use_lua_dispatch() {
    let hypr = FakeHyprland::start(false);
    let h = hypr.backend();
    h.focus_window("0xaa01").unwrap();
    h.focus_workspace("3").unwrap();
    h.move_window_to_workspace("0xaa01", "4").unwrap();
    assert_eq!(
        hypr.dispatches(),
        [
            r#"dispatch hl.dsp.focus({ window = "address:0xaa01" })"#,
            r#"dispatch hl.dsp.focus({ workspace = "3" })"#,
            r#"dispatch hl.dsp.window.move({ workspace = "4", follow = false, window = "address:0xaa01" })"#,
        ]
    );
}

#[test]
fn older_hyprland_gets_classic_dispatch() {
    let hypr = FakeHyprland::start(true);
    let h = hypr.backend();
    h.focus_window("0xaa01").unwrap();
    h.move_window_to_workspace("0xaa01", "4").unwrap();
    let sent = hypr.dispatches();
    assert!(
        sent.contains(&"dispatch focuswindow address:0xaa01".to_string()),
        "{sent:?}"
    );
    assert!(
        sent.contains(&"dispatch movetoworkspacesilent 4,address:0xaa01".to_string()),
        "{sent:?}"
    );
}

#[test]
fn bad_ids_never_reach_hyprland() {
    let hypr = FakeHyprland::start(false);
    let h = hypr.backend();
    assert!(h.focus_window(r#"0x1" }) os.execute("x"#).is_err());
    assert!(h.focus_workspace(r#"1" }) os.execute("x"#).is_err());
    assert!(h.move_window_to_workspace("0xaa01", "name:web").is_err());
    assert!(hypr.dispatches().is_empty());
}

#[test]
fn event_bursts_arrive_as_one_change() {
    let hypr = FakeHyprland::start(false);
    let backend = hypr.backend();
    let (tx, rx) = mpsc::channel();
    let watcher =
        thread::spawn(move || backend.watch(&mut |topics| tx.send(topics.to_vec()).unwrap()));
    hypr.send(
        "openwindow>>aa05,2,editor,New\nwindowtitlev2>>aa05,New title\nactivewindowv2>>aa05\n",
    );
    let burst = rx.recv_timeout(Duration::from_secs(5)).unwrap();
    assert_eq!(burst, [Topic::Workspaces, Topic::Windows, Topic::Focus]);
    hypr.send("bell>>\n");
    assert!(
        rx.recv_timeout(Duration::from_millis(300)).is_err(),
        "events that change nothing are ignored"
    );
    hypr.send("monitoraddedv2>>3,DP-2,Panel\n");
    assert_eq!(rx.recv_timeout(Duration::from_secs(5)).unwrap().len(), 4);
    hypr.close_events();
    let ended = watcher.join().unwrap().unwrap_err().to_string();
    assert!(ended.contains("ended"), "{ended}");
}

/// A private session bus, so the test never touches the real one.
struct Bus {
    daemon: Child,
    address: String,
}

impl Bus {
    fn start() -> Option<Bus> {
        let mut daemon = Command::new("dbus-daemon")
            .args(["--session", "--nofork", "--print-address=1"])
            .stdout(Stdio::piped())
            .stderr(Stdio::null())
            .spawn()
            .ok()?;
        let mut line = String::new();
        BufReader::new(daemon.stdout.take().unwrap())
            .read_line(&mut line)
            .ok()?;
        Some(Bus {
            daemon,
            address: line.trim().to_string(),
        })
    }
}

impl Drop for Bus {
    fn drop(&mut self) {
        let _ = self.daemon.kill();
        let _ = self.daemon.wait();
    }
}

struct Served(Child);

impl Drop for Served {
    fn drop(&mut self) {
        let _ = self.0.kill();
        let _ = self.0.wait();
    }
}

#[test]
fn dbus_service_end_to_end() {
    let Some(bus) = Bus::start() else {
        assert!(
            std::env::var_os("ORIGAMI_REQUIRE_DBUS").is_none(),
            "dbus-daemon is required here"
        );
        eprintln!("skipping: dbus-daemon is not installed");
        return;
    };
    let hypr = FakeHyprland::start(false);
    let home = tempfile::tempdir().unwrap();
    let _served = Served(
        Command::new(env!("CARGO_BIN_EXE_origamid"))
            .args(["serve", "--address", &bus.address])
            .env("HOME", home.path())
            .env_remove("XDG_STATE_HOME")
            .env("HYPRLAND_INSTANCE_SIGNATURE", SIG)
            .env("XDG_RUNTIME_DIR", &hypr.runtime)
            .env_remove("NIRI_SOCKET")
            .spawn()
            .unwrap(),
    );

    let address = bus.address.clone();
    let (tx, rx) = mpsc::channel::<String>();
    let client = thread::spawn(move || {
        zbus::block_on(async move {
            let conn = zbus::connection::Builder::address(address.as_str())
                .build()
                .await
                .unwrap();
            let proxy = zbus::Proxy::new(&conn, BUS_NAME, PATH, COMPOSITOR_INTERFACE)
                .await
                .unwrap();
            // Wait for the service to claim its name.
            let mut state = None;
            for _ in 0..100 {
                match proxy.call::<_, _, String>("State", &()).await {
                    Ok(s) => {
                        state = Some(s);
                        break;
                    }
                    Err(_) => zbus_sleep(50).await,
                }
            }
            tx.send(state.expect("origamid never answered")).unwrap();

            let name: String = proxy.get_property("Name").await.unwrap();
            tx.send(name).unwrap();

            let mut changed = proxy.receive_signal("Changed").await.unwrap();
            tx.send("listening".into()).unwrap();
            let msg = next(&mut changed).await;
            let topics: Vec<String> = msg.body().deserialize().unwrap();
            tx.send(topics.join(",")).unwrap();

            proxy
                .call::<_, _, ()>("FocusWindow", &("0xaa03",))
                .await
                .unwrap();
            let bad = proxy
                .call::<_, _, ()>("FocusWorkspace", &("1\" }) x(",))
                .await;
            tx.send(format!("bad={}", bad.is_err())).unwrap();
        })
    });

    let state: Value =
        serde_json::from_str(&rx.recv_timeout(Duration::from_secs(10)).unwrap()).unwrap();
    assert_eq!(state["monitors"].as_array().unwrap().len(), 2);
    assert_eq!(state["windows"][1]["focused"], true);
    assert_eq!(rx.recv_timeout(Duration::from_secs(5)).unwrap(), "hyprland");
    assert_eq!(
        rx.recv_timeout(Duration::from_secs(5)).unwrap(),
        "listening"
    );
    hypr.send("workspacev2>>3,3\n");
    assert_eq!(
        rx.recv_timeout(Duration::from_secs(5)).unwrap(),
        "workspaces,focus"
    );
    assert_eq!(rx.recv_timeout(Duration::from_secs(5)).unwrap(), "bad=true");
    client.join().unwrap();
    assert_eq!(
        hypr.dispatches(),
        [r#"dispatch hl.dsp.focus({ window = "address:0xaa03" })"#]
    );

    // A second origamid exits straight away instead of queueing for the name.
    let mut second = Served(
        Command::new(env!("CARGO_BIN_EXE_origamid"))
            .args(["serve", "--address", &bus.address])
            .env("HOME", home.path())
            .env_remove("XDG_STATE_HOME")
            .env("HYPRLAND_INSTANCE_SIGNATURE", SIG)
            .env("XDG_RUNTIME_DIR", &hypr.runtime)
            .stderr(Stdio::piped())
            .spawn()
            .unwrap(),
    );
    let mut status = None;
    for _ in 0..100 {
        status = second.0.try_wait().unwrap();
        if status.is_some() {
            break;
        }
        thread::sleep(Duration::from_millis(50));
    }
    let status = status.expect("a second origamid kept running");
    assert!(!status.success());
    let mut err = String::new();
    second
        .0
        .stderr
        .take()
        .unwrap()
        .read_to_string(&mut err)
        .unwrap();
    assert!(err.contains("already running"), "{err}");
}

#[test]
fn dbus_desktop_themes_and_uptime() {
    let Some(bus) = Bus::start() else {
        assert!(
            std::env::var_os("ORIGAMI_REQUIRE_DBUS").is_none(),
            "dbus-daemon is required here"
        );
        eprintln!("skipping: dbus-daemon is not installed");
        return;
    };
    let hypr = FakeHyprland::start(false);
    let home = tempfile::tempdir().unwrap();
    let h = home.path();
    let theme = h.join(".config/omarchy/themes/paper");
    std::fs::create_dir_all(&theme).unwrap();
    std::fs::write(theme.join("colors.toml"), "accent = \"#123456\"\n").unwrap();
    std::fs::write(h.join("uptime"), "4000.5 1.0\n").unwrap();
    let omarchy = h.join("omarchy");
    std::fs::write(
        &omarchy,
        format!(
            "#!/bin/sh\n[ \"$2\" = list ] && echo paper && exit 0\n[ \"$2\" = set ] && echo \"$3\" > '{}' && exit 0\nexit 2\n",
            h.join("set").display()
        ),
    )
    .unwrap();
    use std::os::unix::fs::PermissionsExt;
    std::fs::set_permissions(&omarchy, std::fs::Permissions::from_mode(0o755)).unwrap();
    let _served = Served(
        Command::new(env!("CARGO_BIN_EXE_origamid"))
            .args(["serve", "--address", &bus.address])
            .env("HYPRLAND_INSTANCE_SIGNATURE", SIG)
            .env("XDG_RUNTIME_DIR", &hypr.runtime)
            .env("HOME", h)
            .env("OMARCHY_PATH", h.join("none"))
            .env("ORIGAMI_OMARCHY", &omarchy)
            .env("ORIGAMI_UPTIME_FILE", h.join("uptime"))
            .env(
                "ORIGAMI_SHELLS",
                std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("tests/fixtures/shells"),
            )
            .env("ORIGAMI_FAKE_PACKAGES", "quickshell")
            .env("ORIGAMI_CURL", "/bin/false")
            .env(
                "ORIGAMI_MODULES",
                std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../modules"),
            )
            .env("ORIGAMI_RELOAD_LOG", h.join("reloads"))
            .env("ORIGAMI_HOST", "omarchy")
            .env_remove("XDG_CONFIG_HOME")
            .env_remove("XDG_STATE_HOME")
            .env_remove("XDG_DATA_HOME")
            .env_remove("XDG_CACHE_HOME")
            .env_remove("NIRI_SOCKET")
            .spawn()
            .unwrap(),
    );

    let address = bus.address.clone();
    let (tx, rx) = mpsc::channel::<String>();
    let client = thread::spawn(move || {
        zbus::block_on(async move {
            let conn = zbus::connection::Builder::address(address.as_str())
                .build()
                .await
                .unwrap();
            let proxy = zbus::Proxy::new(&conn, BUS_NAME, PATH, DESKTOP_INTERFACE)
                .await
                .unwrap();
            let mut uptime = None;
            for _ in 0..100 {
                match proxy.call::<_, _, u64>("Uptime", &()).await {
                    Ok(u) => {
                        uptime = Some(u);
                        break;
                    }
                    Err(_) => zbus_sleep(50).await,
                }
            }
            tx.send(uptime.expect("origamid never answered").to_string())
                .unwrap();
            tx.send(proxy.call::<_, _, String>("Themes", &()).await.unwrap())
                .unwrap();

            let mut applied = proxy.receive_signal("ThemeApplied").await.unwrap();
            proxy
                .call::<_, _, ()>("SetTheme", &("paper",))
                .await
                .unwrap();
            let msg = next(&mut applied).await;
            let (id, ok, error): (String, bool, String) = msg.body().deserialize().unwrap();
            tx.send(format!("{id} {ok} {error}")).unwrap();
            proxy
                .call::<_, _, ()>("SetTheme", &("../x",))
                .await
                .unwrap();
            let msg = next(&mut applied).await;
            let (_, ok, error): (String, bool, String) = msg.body().deserialize().unwrap();
            tx.send(format!("{ok} {error}")).unwrap();

            let mods = zbus::Proxy::new(&conn, BUS_NAME, PATH, MODULES_INTERFACE)
                .await
                .unwrap();
            let list: String = mods.call("List", &()).await.unwrap();
            tx.send(list).unwrap();
            let mut changed = mods.receive_signal("ModulesChanged").await.unwrap();
            let added: Vec<String> = mods.call("Add", &("origami.bar",)).await.unwrap();
            next(&mut changed).await;
            tx.send(added.join("|")).unwrap();
            let bad = mods.call::<_, _, Vec<String>>("Add", &("../../etc",)).await;
            tx.send(format!("bad={}", bad.is_err())).unwrap();
            let removed: Vec<String> = mods.call("Remove", &("origami.bar",)).await.unwrap();
            tx.send(removed.join("|")).unwrap();

            // Shells: listed, and an install missing packages says which.
            let shells = zbus::Proxy::new(&conn, BUS_NAME, PATH, SHELLS_INTERFACE)
                .await
                .unwrap();
            let list: String = shells.call("List", &()).await.unwrap();
            tx.send(list).unwrap();
            let mut changed = shells.receive_signal("ShellChanged").await.unwrap();
            let () = shells
                .call("Install", &("tide-island", Vec::<String>::new()))
                .await
                .unwrap();
            let msg = next(&mut changed).await;
            let (id, ok, error, _): (String, bool, String, Vec<String>) =
                msg.body().deserialize().unwrap();
            tx.send(format!("{id} {ok} {error}")).unwrap();

            // Wallpapers: the account without its key, and a search that
            // can't reach Wallhaven says so.
            let walls = zbus::Proxy::new(&conn, BUS_NAME, PATH, WALLPAPERS_INTERFACE)
                .await
                .unwrap();
            let account: String = walls.call("Account", &()).await.unwrap();
            tx.send(account).unwrap();
            let mut done = walls.receive_signal("Done").await.unwrap();
            let token: u32 = walls
                .call("Search", &("sea", "top", 1u32, ""))
                .await
                .unwrap();
            let msg = next(&mut done).await;
            let (t, ok, error, _): (u32, bool, String, String) = msg.body().deserialize().unwrap();
            tx.send(format!("{} {ok} {error}", t == token)).unwrap();
            let bad = walls
                .call::<_, _, u32>("Search", &("", "nsfw", 1u32, ""))
                .await;
            tx.send(format!("bad={}", bad.is_err())).unwrap();
        })
    });

    let wait = || rx.recv_timeout(Duration::from_secs(10)).unwrap();
    assert_eq!(wait(), "4000");
    let themes: Value = serde_json::from_str(&wait()).unwrap();
    assert_eq!(themes["themes"][0]["id"], "paper");
    assert_eq!(themes["themes"][0]["colors"]["accent"], "#123456");
    assert_eq!(wait(), "paper true ");
    let refused = wait();
    assert!(refused.starts_with("false there is no theme"), "{refused}");
    let _modules = (wait(), wait(), wait(), wait());
    let shells: Value = serde_json::from_str(&wait()).unwrap();
    assert_eq!(shells[0]["id"], "tide-island");
    assert_eq!(shells[0]["missing"][0], "qt6-base");
    let refused = wait();
    assert!(
        refused.starts_with("tide-island false Tide Island needs these packages first: qt6-base"),
        "{refused}"
    );
    assert_eq!(wait(), r#"{"username":"","key":false}"#);
    assert_eq!(wait(), "true false Wallhaven couldn't be reached");
    assert_eq!(wait(), "bad=true");
    client.join().unwrap();
    // Logged, never run: tests must not reach a live desktop.
    let reloads = std::fs::read_to_string(home.path().join("reloads")).unwrap();
    assert!(reloads.contains("omarchy theme set paper"), "{reloads}");
    assert!(!home.path().join("set").exists());
}

async fn next(stream: &mut zbus::proxy::SignalStream<'_>) -> zbus::Message {
    use zbus::export::futures_core::Stream;
    std::future::poll_fn(|cx| std::pin::Pin::new(&mut *stream).poll_next(cx))
        .await
        .unwrap()
}

async fn zbus_sleep(ms: u64) {
    let (tx, rx) = std::sync::mpsc::channel::<()>();
    thread::spawn(move || {
        thread::sleep(Duration::from_millis(ms));
        let _ = tx.send(());
    });
    // Poll without blocking the runtime thread.
    std::future::poll_fn(|cx| match rx.try_recv() {
        Ok(()) => std::task::Poll::Ready(()),
        Err(_) => {
            cx.waker().wake_by_ref();
            std::task::Poll::Pending
        }
    })
    .await
}

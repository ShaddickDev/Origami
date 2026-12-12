//! The D-Bus service (`origamid serve`). The app, the bar and the Omagami
//! plugin all go through it, and never talk to a compositor directly.
//!
//! Bus name `io.github.shaddickdev.Origami`, object `/io/github/shaddickdev/Origami`.
//!
//! `Compositor1`:
//! - `State() -> s`: monitors, workspaces and windows as JSON.
//! - `FocusWindow(s)`, `FocusWorkspace(s)`, `MoveWindowToWorkspace(s, s)`.
//! - `Changed(as)`: which of monitors, workspaces, windows and focus changed.
//!   Bursts of compositor events arrive as one signal.
//! - Properties `Name` (hyprland, niri, mango) and `Version`.

use std::sync::Arc;
use std::thread;
use std::time::{Duration, Instant};

use zbus::fdo::{RequestNameFlags, RequestNameReply};
use zbus::object_server::SignalEmitter;
use zbus::{connection, fdo, interface};

use crate::compositor::{Backend, Topic};
use crate::error::{Error, Result};

pub const BUS_NAME: &str = "io.github.shaddickdev.Origami";
pub const PATH: &str = "/io/github/shaddickdev/Origami";
pub const COMPOSITOR_INTERFACE: &str = "io.github.shaddickdev.Origami.Compositor1";

pub struct CompositorService {
    backend: Arc<dyn Backend>,
}

fn failed(e: Error) -> fdo::Error {
    fdo::Error::Failed(e.0)
}

#[interface(name = "io.github.shaddickdev.Origami.Compositor1")]
impl CompositorService {
    #[zbus(property)]
    fn name(&self) -> String {
        self.backend.kind().to_string()
    }

    #[zbus(property)]
    fn version(&self) -> String {
        env!("CARGO_PKG_VERSION").to_string()
    }

    fn state(&self) -> fdo::Result<String> {
        let state = self.backend.state().map_err(failed)?;
        serde_json::to_string(&state).map_err(|e| fdo::Error::Failed(e.to_string()))
    }

    fn focus_window(&self, id: &str) -> fdo::Result<()> {
        self.backend.focus_window(id).map_err(failed)
    }

    fn focus_workspace(&self, id: &str) -> fdo::Result<()> {
        self.backend.focus_workspace(id).map_err(failed)
    }

    fn move_window_to_workspace(&self, window: &str, workspace: &str) -> fdo::Result<()> {
        self.backend
            .move_window_to_workspace(window, workspace)
            .map_err(failed)
    }

    #[zbus(signal)]
    async fn changed(emitter: &SignalEmitter<'_>, topics: Vec<String>) -> zbus::Result<()>;
}

/// Serves on the session bus, or on `address` when given (used by tests).
/// Runs until the compositor goes away.
///
/// The connection is built in `zbus::block_on`; once that returns, zbus's
/// helper thread answers method calls, and this thread watches the
/// compositor and sends `Changed`.
pub fn serve(backend: Arc<dyn Backend>, address: Option<&str>) -> Result<()> {
    let dbus = |e: zbus::Error| Error(format!("D-Bus: {e}"));
    let service = CompositorService {
        backend: backend.clone(),
    };
    let builder = match address {
        Some(a) => connection::Builder::address(a),
        None => connection::Builder::session(),
    };
    let conn = zbus::block_on(async move {
        let conn = builder.serve_at(PATH, service).build().await?;
        // Never wait in the queue for the name: a second origamid exits.
        let reply = conn
            .request_name_with_flags(BUS_NAME, RequestNameFlags::DO_NOT_QUEUE)
            .await?;
        Ok::<_, zbus::Error>((conn, reply))
    })
    .map_err(|e| match e {
        zbus::Error::NameTaken => Error("another origamid is already running".into()),
        e => dbus(e),
    })
    .and_then(|(conn, reply)| match reply {
        RequestNameReply::PrimaryOwner | RequestNameReply::AlreadyOwner => Ok(conn),
        _ => Err(Error("another origamid is already running".into())),
    })?;
    let emitter = SignalEmitter::new(&conn, PATH).map_err(dbus)?.into_owned();
    let result = watch(backend.as_ref(), &emitter);
    drop(conn);
    result
}

/// Forwards compositor events as `Changed` signals. Reconnects if the event
/// stream drops, and gives up when the compositor stays gone.
fn watch(backend: &dyn Backend, emitter: &SignalEmitter<'static>) -> Result<()> {
    let mut failures = 0;
    loop {
        let started = Instant::now();
        let err = match backend.watch(&mut |topics: &[Topic]| {
            let names: Vec<String> = topics.iter().map(|t| t.as_str().to_string()).collect();
            if let Err(e) = zbus::block_on(CompositorService::changed(emitter, names)) {
                eprintln!("origamid: could not send Changed: {e}");
            }
        }) {
            Ok(()) => return Ok(()),
            Err(e) => e,
        };
        failures = if started.elapsed() > Duration::from_secs(10) {
            1
        } else {
            failures + 1
        };
        if failures > 5 {
            return Err(Error(format!("the compositor went away: {err}")));
        }
        eprintln!("origamid: {err}; reconnecting");
        thread::sleep(Duration::from_millis(500));
    }
}

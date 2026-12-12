//! The compositor layer. Everything else in Origami asks this module about
//! monitors, workspaces, windows and focus, and never talks to a compositor
//! directly, so every feature works the same on Hyprland, niri and Mango.
//!
//! Ids are strings so each compositor can use its own kind (Hyprland window
//! addresses, niri's numbers).

pub mod hyprland;
pub mod mango;
pub mod niri;

use std::env;
use std::fmt;

use serde::Serialize;

use crate::error::{fail, Result};

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Compositor {
    Hyprland,
    Niri,
    Mango,
    Unknown,
}

impl fmt::Display for Compositor {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(match self {
            Compositor::Hyprland => "hyprland",
            Compositor::Niri => "niri",
            Compositor::Mango => "mango",
            Compositor::Unknown => "unknown",
        })
    }
}

/// A variable that's set to something.
fn set(name: &str) -> bool {
    env::var_os(name).is_some_and(|v| !v.is_empty())
}

/// Which compositor this session runs on, from what each one sets in the
/// environment of the programs it starts.
pub fn detect() -> Compositor {
    if set("HYPRLAND_INSTANCE_SIGNATURE") {
        return Compositor::Hyprland;
    }
    if set("NIRI_SOCKET") {
        return Compositor::Niri;
    }
    if set("MANGO_INSTANCE_SIGNATURE") {
        return Compositor::Mango;
    }
    let desktop = env::var("XDG_CURRENT_DESKTOP")
        .unwrap_or_default()
        .to_lowercase();
    if desktop.split(':').any(|d| d == "mango" || d == "mangowc") {
        return Compositor::Mango;
    }
    Compositor::Unknown
}

#[derive(Debug, Clone, PartialEq, Serialize)]
pub struct Monitor {
    pub name: String,
    pub description: String,
    /// Position and size in logical pixels (after scaling and rotation).
    pub x: i32,
    pub y: i32,
    pub width: i32,
    pub height: i32,
    pub scale: f64,
    pub focused: bool,
    /// The workspace it shows.
    pub workspace: Option<String>,
}

#[derive(Debug, Clone, PartialEq, Serialize)]
pub struct Workspace {
    pub id: String,
    pub name: String,
    pub monitor: Option<String>,
    pub windows: u32,
    /// Shown on its monitor.
    pub active: bool,
    /// Shown on the focused monitor.
    pub focused: bool,
    /// A scratchpad-style workspace that shows over the others.
    pub special: bool,
}

#[derive(Debug, Clone, PartialEq, Serialize)]
pub struct Window {
    pub id: String,
    pub title: String,
    pub app_id: String,
    pub workspace: Option<String>,
    pub monitor: Option<String>,
    pub x: i32,
    pub y: i32,
    pub width: i32,
    pub height: i32,
    pub floating: bool,
    pub fullscreen: bool,
    pub focused: bool,
    pub pid: i64,
}

#[derive(Debug, Clone, PartialEq, Serialize)]
pub struct State {
    pub compositor: String,
    pub monitors: Vec<Monitor>,
    pub workspaces: Vec<Workspace>,
    pub windows: Vec<Window>,
}

/// What changed, so clients only refresh what they show.
#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord, Hash)]
pub enum Topic {
    Monitors,
    Workspaces,
    Windows,
    Focus,
    /// The compositor read its config again.
    Config,
}

impl Topic {
    pub fn as_str(self) -> &'static str {
        match self {
            Topic::Monitors => "monitors",
            Topic::Workspaces => "workspaces",
            Topic::Windows => "windows",
            Topic::Focus => "focus",
            Topic::Config => "config",
        }
    }
}

/// One compositor. Every Origami feature is written against this.
pub trait Backend: Send + Sync {
    fn kind(&self) -> Compositor;
    fn state(&self) -> Result<State>;
    fn focus_window(&self, id: &str) -> Result<()>;
    fn focus_workspace(&self, id: &str) -> Result<()>;
    /// Moves a window without following it.
    fn move_window_to_workspace(&self, window: &str, workspace: &str) -> Result<()>;
    /// Blocks, calling `changed` with each burst of changes, until the
    /// compositor's event stream ends.
    fn watch(&self, changed: &mut dyn FnMut(&[Topic])) -> Result<()>;
}

/// The backend for this session.
pub fn backend() -> Result<Box<dyn Backend>> {
    match detect() {
        Compositor::Hyprland => Ok(Box::new(hyprland::Hyprland::from_env()?)),
        Compositor::Niri => Ok(Box::new(niri::Niri::from_env()?)),
        Compositor::Mango => Ok(Box::new(mango::Mango::from_env()?)),
        Compositor::Unknown => fail("no supported compositor found (Hyprland, niri or Mango)"),
    }
}

//! The compositor layer. Everything else in Origami asks this module about
//! workspaces, windows, monitors and focus, and never talks to a compositor
//! directly, so every feature works the same on Hyprland, niri and Mango.

use std::env;
use std::fmt;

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

/// Which compositor this session runs on, from what each one sets in the
/// environment of the programs it starts.
pub fn detect() -> Compositor {
    if env::var_os("HYPRLAND_INSTANCE_SIGNATURE").is_some() {
        return Compositor::Hyprland;
    }
    if env::var_os("NIRI_SOCKET").is_some() {
        return Compositor::Niri;
    }
    let desktop = env::var("XDG_CURRENT_DESKTOP")
        .unwrap_or_default()
        .to_lowercase();
    if desktop.split(':').any(|d| d == "mango" || d == "mangowc") {
        return Compositor::Mango;
    }
    Compositor::Unknown
}

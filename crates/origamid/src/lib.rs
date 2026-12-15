//! origamid: Origami's background service and the `origami` command's engine.
//!
//! Wave 1 is the foundation: the change log ([`ledger`]) that records and can
//! undo every change Origami makes, and the module system ([`module`]) built
//! on it. Wave 2 adds the compositor layer ([`compositor`]) and the D-Bus
//! service ([`service`]). Wave 4 adds the desktop around it ([`desktop`]):
//! uptime and Omarchy's themes. See docs/plan.md.

#[cfg(feature = "dev-ai")]
pub mod ai_dev;
pub mod app_manager;
pub mod apps;
pub mod colors;
pub mod compositor;
pub mod ctx;
pub mod desktop;
pub mod elsewhere;
pub mod error;
pub mod extras;
pub mod fsx;
pub mod host;
pub mod hypr;
pub mod jsonptr;
pub mod ledger;
pub mod liquid;
pub mod lock;
pub mod login;
pub mod made_themes;
pub mod migrate;
pub mod module;
mod native_bar;
pub mod motion;
pub mod moving;
pub mod organiser;
pub mod packages;
pub mod palettes;
pub mod service;
pub mod session;
pub mod shells;
pub mod shortcuts;
pub mod sources;
pub mod theme_sources;
pub mod updater;
pub mod wallpaper_engine;
pub mod wallpapers;

pub use ctx::Ctx;
pub use error::{Error, Result};
pub use module::{Origami, Session};

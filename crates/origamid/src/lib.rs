//! origamid: Origami's background service and the `origami` command's engine.
//!
//! Wave 1 is the foundation: the change log ([`ledger`]) that records and can
//! undo every change Origami makes, and the module system ([`module`]) built
//! on it. See docs/plan.md.

pub mod compositor;
pub mod ctx;
pub mod error;
pub mod fsx;
pub mod host;
pub mod jsonptr;
pub mod ledger;
pub mod module;

pub use ctx::Ctx;
pub use error::{Error, Result};
pub use module::{Origami, Session};

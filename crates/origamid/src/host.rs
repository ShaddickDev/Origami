//! What the session around Origami looks like: whether this is Omarchy, and
//! so whether the Omagami plugin and Omarchy's own bar are in play.

use std::path::Path;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Host {
    pub omarchy: bool,
}

pub fn detect() -> Host {
    // Tests pick the host: "omarchy" or "plain".
    if let Ok(forced) = std::env::var("ORIGAMI_HOST") {
        return Host {
            omarchy: forced == "omarchy",
        };
    }
    let home = std::env::var("HOME").unwrap_or_default();
    let omarchy = Path::new("/usr/share/omarchy").is_dir()
        || Path::new(&home).join(".local/share/omarchy").is_dir();
    Host { omarchy }
}

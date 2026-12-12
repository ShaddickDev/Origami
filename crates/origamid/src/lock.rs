//! Lock screen styles for Omarchy's own lock screen.
//!
//! Omarchy's lock reads its look from the `[lock]` section of shell.toml,
//! and a user's `~/.config/omarchy/shell.toml` wins over the theme's. A style
//! is a short `[lock]` block Origami adds to that file, between its own
//! markers, so the unlocking itself stays Omarchy's. Only the card and its
//! borders are set: Omarchy takes role names (accent, background, …) there,
//! which keeps every style following the theme.

use serde_json::{Map, Value};

/// The styles, as (id, what it looks like).
pub const STYLES: &[(&str, &str)] = &[
    ("omarchy", "Omarchy's own"),
    ("glass", "a see-through card with a soft edge"),
    ("paper", "a solid card with a fine edge"),
    ("outline", "no card, a bold accent outline"),
    ("underline", "no card, a line under the password"),
];

pub fn style(settings: &Map<String, Value>) -> &'static str {
    let wanted = settings
        .get("lock.style")
        .and_then(Value::as_str)
        .unwrap_or("glass");
    STYLES
        .iter()
        .map(|(id, _)| *id)
        .find(|id| *id == wanted)
        .unwrap_or("omarchy")
}

/// The block for the chosen style; empty for Omarchy's own.
pub fn render(settings: &Map<String, Value>) -> String {
    let keys: &[(&str, &str)] = match style(settings) {
        "glass" => &[
            ("background", "background"),
            ("background-alpha", "0.35"),
            ("border", "foreground"),
            ("border-active", "accent"),
            ("border-alpha", "0.45"),
            ("border-width", "1"),
        ],
        "paper" => &[
            ("background", "background"),
            ("background-alpha", "1.0"),
            ("border", "muted"),
            ("border-active", "foreground"),
            ("border-alpha", "1.0"),
            ("border-width", "1"),
        ],
        "outline" => &[
            ("background", "transparent"),
            ("border", "accent"),
            ("border-active", "accent"),
            ("border-alpha", "1.0"),
            ("border-width", "3"),
        ],
        "underline" => &[
            ("background", "transparent"),
            ("border", "foreground"),
            ("border-active", "accent"),
            ("border-alpha", "0.8"),
            ("border-width", "0 0 2 0"),
        ],
        _ => return String::new(),
    };
    let mut out = String::from("[lock]\n");
    for (k, v) in keys {
        // Numbers and width lists bare, role names quoted: both forms
        // Omarchy's shell.toml reader takes.
        if v.chars().next().is_some_and(|c| c.is_ascii_digit()) {
            out.push_str(&format!("{k} = {v}\n"));
        } else {
            out.push_str(&format!("{k} = \"{v}\"\n"));
        }
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    fn with(style: &str) -> Map<String, Value> {
        json!({ "lock.style": style }).as_object().unwrap().clone()
    }

    #[test]
    fn styles_follow_the_theme_and_unknown_ones_change_nothing() {
        assert_eq!(render(&with("omarchy")), "");
        assert_eq!(render(&with("../../etc")), "");
        assert_eq!(style(&Map::new()), "glass");
        let u = render(&with("underline"));
        assert!(u.starts_with("[lock]\n"), "{u}");
        assert!(u.contains("border-width = 0 0 2 0\n"), "{u}");
        assert!(u.contains("border-active = \"accent\"\n"), "{u}");
        for (id, _) in STYLES {
            // Never text colours: Omarchy takes only real colours there.
            assert!(!render(&with(id)).contains("\ntext"), "{id}");
        }
    }
}

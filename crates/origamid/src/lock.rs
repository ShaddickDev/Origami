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

/// The theme's colours for a locker, as `rrggbb`: ground, text, accent.
fn colours(home: &std::path::Path) -> (String, String, String) {
    (
        crate::apps::theme_hex(home, "background", "1a1b26"),
        crate::apps::theme_hex(home, "foreground", "c0caf5"),
        crate::apps::theme_hex(home, "accent", "7aa2f7"),
    )
}

fn rgba(hex: &str, alpha: f64) -> String {
    let n = u32::from_str_radix(hex, 16).unwrap_or(0);
    format!(
        "rgba({}, {}, {}, {alpha:.2})",
        n >> 16,
        (n >> 8) & 0xff,
        n & 0xff
    )
}

/// hyprlock's look for the chosen style, on Hyprland without Omarchy: a
/// file of Origami's that the user's hyprlock.conf sources. Empty for the
/// locker's own look.
pub fn hyprlock(settings: &Map<String, Value>, home: &std::path::Path) -> String {
    let (bg, fg, accent) = colours(home);
    let (inner, outer, thickness, rounding) = match style(settings) {
        "glass" => (rgba(&bg, 0.35), rgba(&fg, 0.45), 1, 12),
        "paper" => (rgba(&bg, 1.0), rgba(&fg, 0.3), 1, 6),
        "outline" => (rgba(&bg, 0.0), rgba(&accent, 1.0), 3, 8),
        "underline" => (rgba(&bg, 0.0), rgba(&fg, 0.8), 2, 0),
        _ => return String::new(),
    };
    format!(
        "# Written by Origami from the Lock screen page; turning its lock style\n\
         # off deletes this file and the line that sources it.\n\
         background {{\n    path = screenshot\n    blur_passes = 3\n    color = {ground}\n}}\n\
         input-field {{\n    size = 320, 52\n    outline_thickness = {thickness}\n    rounding = {rounding}\n    \
         inner_color = {inner}\n    outer_color = {outer}\n    check_color = {check}\n    fail_color = {fail}\n    \
         font_color = {font}\n    placeholder_text =\n    dots_center = true\n    fade_on_empty = false\n    \
         position = 0, -80\n    halign = center\n    valign = center\n}}\n\
         label {{\n    text = $TIME\n    color = {font}\n    font_size = 72\n    \
         position = 0, 120\n    halign = center\n    valign = center\n}}\n",
        ground = rgba(&bg, 1.0),
        check = rgba(&accent, 1.0),
        fail = rgba("e06c75", 1.0),
        font = rgba(&fg, 1.0),
    )
}

/// The line at the end of hyprlock.conf that sources Origami's file.
pub fn hyprlock_source(settings: &Map<String, Value>) -> String {
    if style(settings) == "omarchy" {
        return String::new();
    }
    "source = ~/.config/hypr/origami-hyprlock.conf\n".into()
}

/// swaylock's options for the chosen style, on niri and Mango: a marked
/// block at the end of its config, whose later options win. Empty for the
/// locker's own look.
pub fn swaylock(settings: &Map<String, Value>, home: &std::path::Path) -> String {
    let (bg, fg, accent) = colours(home);
    let (inside, ring, thickness) = match style(settings) {
        "glass" => (format!("{bg}59"), format!("{fg}73"), 2),
        "paper" => (format!("{bg}ff"), format!("{fg}4d"), 2),
        "outline" => (format!("{bg}00"), format!("{accent}ff"), 6),
        "underline" => (format!("{bg}00"), format!("{fg}cc"), 2),
        _ => return String::new(),
    };
    format!(
        "color={bg}\ninside-color={inside}\ninside-clear-color={inside}\ninside-ver-color={inside}\n\
         inside-wrong-color={inside}\nring-color={ring}\nring-clear-color={ring}\nring-ver-color={accent}ff\n\
         ring-wrong-color=e06c75ff\nkey-hl-color={accent}ff\nbs-hl-color=e06c75ff\nline-color=00000000\n\
         line-clear-color=00000000\nline-ver-color=00000000\nline-wrong-color=00000000\n\
         separator-color=00000000\ntext-color={fg}ff\ntext-clear-color={fg}ff\ntext-ver-color={fg}ff\n\
         text-wrong-color={fg}ff\nindicator-radius=90\nindicator-thickness={thickness}\n"
    )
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

    #[test]
    fn hyprlock_and_swaylock_wear_the_theme() {
        let home = tempfile::tempdir().unwrap();
        let dir = home.path().join(".local/state/omarchy/current/theme");
        std::fs::create_dir_all(&dir).unwrap();
        std::fs::write(
            dir.join("colors.toml"),
            "background = \"#101010\"\naccent = \"#FF8800\"\n",
        )
        .unwrap();
        let h = hyprlock(&with("outline"), home.path());
        assert!(h.contains("outer_color = rgba(255, 136, 0, 1.00)"), "{h}");
        assert!(h.contains("outline_thickness = 3"), "{h}");
        assert_eq!(h.matches('{').count(), h.matches('}').count());
        let s = swaylock(&with("glass"), home.path());
        assert!(
            s.contains("inside-color=10101059\n") && s.contains("key-hl-color=ff8800ff\n"),
            "{s}"
        );
        assert!(hyprlock(&with("omarchy"), home.path()).is_empty());
        assert!(swaylock(&with("omarchy"), home.path()).is_empty());
        assert!(hyprlock_source(&with("omarchy")).is_empty());
    }
}

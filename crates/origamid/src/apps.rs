//! App colours: GTK 3, GTK 4 (libadwaita) and Qt apps in the colours
//! Origami picks, rather than each toolkit's own.
//!
//! The scheme is `apps.scheme`:
//! - `system`: apps follow the Omarchy theme, as Omarchy sets them up.
//!   Origami changes nothing.
//! - `light` or `dark`: a calm light or dark ground in every app, with the
//!   theme's accent, whatever the theme is.
//! - `custom`: the ground, text and accent picked in Origami
//!   (`apps.background`, `apps.foreground`, `apps.accent`), each the
//!   theme's own until picked.
//!
//! GTK reads `@define-color`s from a marked block in `~/.config/gtk-3.0/gtk.css`
//! and `~/.config/gtk-4.0/gtk.css`; Qt apps read a KDE colour scheme that
//! qtengine, Omarchy's Qt platform theme, is pointed at. GNOME's light or dark
//! preference is set to match, and Omarchy's theme-set hook puts it back
//! after a theme change.

use serde_json::{Map, Value};
use std::path::Path;

pub const SCHEMES: &[&str] = &["system", "light", "dark", "custom"];

type Rgb = (u8, u8, u8);

pub fn scheme(settings: &Map<String, Value>) -> &'static str {
    let wanted = settings
        .get("apps.scheme")
        .and_then(Value::as_str)
        .unwrap_or("system");
    SCHEMES
        .iter()
        .copied()
        .find(|s| *s == wanted)
        .unwrap_or("system")
}

/// `#rrggbb`, or nothing.
fn hex(v: &str) -> Option<Rgb> {
    let v = v.trim();
    let h = v.strip_prefix('#')?;
    if h.len() != 6 || !h.bytes().all(|b| b.is_ascii_hexdigit()) {
        return None;
    }
    let n = u32::from_str_radix(h, 16).ok()?;
    Some(((n >> 16) as u8, (n >> 8) as u8, n as u8))
}

fn css((r, g, b): Rgb) -> String {
    format!("#{r:02x}{g:02x}{b:02x}")
}

fn kde((r, g, b): Rgb) -> String {
    format!("{r},{g},{b}")
}

/// `a` moved toward `b` by `t`.
fn mix(a: Rgb, b: Rgb, t: f64) -> Rgb {
    let m = |x: u8, y: u8| (x as f64 + (y as f64 - x as f64) * t).round() as u8;
    (m(a.0, b.0), m(a.1, b.1), m(a.2, b.2))
}

fn luminance((r, g, b): Rgb) -> f64 {
    let c = |x: u8| {
        let s = x as f64 / 255.0;
        if s <= 0.03928 {
            s / 12.92
        } else {
            ((s + 0.055) / 1.055).powf(2.4)
        }
    };
    0.2126 * c(r) + 0.7152 * c(g) + 0.0722 * c(b)
}

/// The theme's colours, from its colors.toml: quoted or bare, with or
/// without a comment after.
fn theme_colours(home: &Path) -> Map<String, Value> {
    let text = std::fs::read_to_string(home.join(".local/state/omarchy/current/theme/colors.toml"))
        .unwrap_or_default();
    let mut out = Map::new();
    for line in text.lines() {
        let trimmed = line.trim();
        if trimmed.is_empty() || trimmed.starts_with('#') {
            continue;
        }
        let Some((k, raw_v)) = trimmed.split_once('=') else {
            continue;
        };
        let raw_v = raw_v.trim();
        let val = if let Some(q) = raw_v.chars().next().filter(|&c| c == '"' || c == '\'') {
            raw_v[1..].split(q).next().unwrap_or("").trim()
        } else {
            // Bare value: #RRGGBB possibly followed by whitespace and a `# comment`.
            raw_v.split_whitespace().next().unwrap_or("").trim()
        };
        if val.starts_with('#') && val.len() == 7 && hex(val).is_some() {
            out.insert(k.trim().to_string(), Value::String(val.to_string()));
        }
    }
    out
}

/// One of the theme's colours as `rrggbb` (no `#`), or `fallback`.
pub fn theme_hex(home: &Path, key: &str, fallback: &str) -> String {
    theme_colours(home)
        .get(key)
        .and_then(Value::as_str)
        .map(|v| v.trim_start_matches('#').to_lowercase())
        .unwrap_or_else(|| fallback.to_string())
}

/// The colours apps are drawn in.
pub struct Palette {
    pub light: bool,
    window: Rgb,
    view: Rgb,
    header: Rgb,
    fg: Rgb,
    muted: Rgb,
    border: Rgb,
    accent: Rgb,
    on_accent: Rgb,
    red: Rgb,
    yellow: Rgb,
    green: Rgb,
    blue: Rgb,
    magenta: Rgb,
}

/// What apps are drawn in, or nothing while they follow the theme.
pub fn palette(settings: &Map<String, Value>, home: &Path) -> Option<Palette> {
    let theme = theme_colours(home);
    let from = |m: &Map<String, Value>, k: &str| m.get(k).and_then(Value::as_str).and_then(hex);
    let named = |k: &str, fallback: Rgb| from(&theme, k).unwrap_or(fallback);
    let theme_accent = named("accent", (0x7a, 0xa2, 0xf7));
    let (light, view, window, fg, accent) = match scheme(settings) {
        "light" => (
            true,
            (0xff, 0xff, 0xff),
            (0xf6, 0xf6, 0xf7),
            (0x1e, 0x1e, 0x22),
            theme_accent,
        ),
        "dark" => (
            false,
            (0x24, 0x24, 0x29),
            (0x1b, 0x1b, 0x1f),
            (0xe8, 0xe8, 0xeb),
            theme_accent,
        ),
        "custom" => {
            let bg = from(settings, "apps.background")
                .unwrap_or_else(|| named("background", (0x1a, 0x1b, 0x26)));
            let fg = from(settings, "apps.foreground")
                .unwrap_or_else(|| named("foreground", (0xc0, 0xca, 0xf5)));
            let accent = from(settings, "apps.accent").unwrap_or(theme_accent);
            let light = luminance(bg) > 0.4;
            // The window a shade off the content, toward the text.
            (light, bg, mix(bg, fg, 0.04), fg, accent)
        }
        _ => return None,
    };
    // Whichever of white or near-black reads better on the accent.
    let dark: Rgb = (0x14, 0x14, 0x17);
    let l = luminance(accent);
    let on_accent = if (l + 0.05) / (luminance(dark) + 0.05) > 1.05 / (l + 0.05) {
        dark
    } else {
        (0xff, 0xff, 0xff)
    };
    Some(Palette {
        light,
        window,
        view,
        header: mix(window, fg, 0.05),
        fg,
        muted: mix(fg, view, 0.4),
        border: mix(window, fg, 0.14),
        accent,
        on_accent,
        red: named("red", (0xe0, 0x4f, 0x5f)),
        yellow: named("yellow", (0xd9, 0xa4, 0x2c)),
        green: named("green", (0x4c, 0xae, 0x6a)),
        blue: named("blue", (0x4a, 0x8f, 0xe7)),
        magenta: named("magenta", (0xb0, 0x6c, 0xd4)),
    })
}

/// GTK 3's and libadwaita's named colours, which both read from gtk.css.
fn named_colours(p: &Palette) -> Vec<(&'static str, String)> {
    let shade = if p.light {
        "rgba(0, 0, 0, 0.07)"
    } else {
        "rgba(0, 0, 0, 0.36)"
    };
    vec![
        // libadwaita
        ("accent_color", css(p.accent)),
        ("accent_bg_color", css(p.accent)),
        ("accent_fg_color", css(p.on_accent)),
        ("destructive_color", css(p.red)),
        ("destructive_bg_color", css(p.red)),
        ("destructive_fg_color", "#ffffff".into()),
        ("success_color", css(p.green)),
        ("warning_color", css(p.yellow)),
        ("error_color", css(p.red)),
        ("window_bg_color", css(p.window)),
        ("window_fg_color", css(p.fg)),
        ("view_bg_color", css(p.view)),
        ("view_fg_color", css(p.fg)),
        ("headerbar_bg_color", css(p.header)),
        ("headerbar_fg_color", css(p.fg)),
        ("headerbar_border_color", css(p.fg)),
        ("headerbar_backdrop_color", css(p.window)),
        ("headerbar_shade_color", shade.into()),
        ("sidebar_bg_color", css(p.header)),
        ("sidebar_fg_color", css(p.fg)),
        ("sidebar_backdrop_color", css(p.window)),
        ("secondary_sidebar_bg_color", css(p.window)),
        ("secondary_sidebar_fg_color", css(p.fg)),
        ("card_bg_color", css(mix(p.view, p.fg, 0.03))),
        ("card_fg_color", css(p.fg)),
        ("dialog_bg_color", css(p.window)),
        ("dialog_fg_color", css(p.fg)),
        ("popover_bg_color", css(p.view)),
        ("popover_fg_color", css(p.fg)),
        ("thumbnail_bg_color", css(p.view)),
        ("thumbnail_fg_color", css(p.fg)),
        // GTK 3's Adwaita
        ("theme_bg_color", css(p.window)),
        ("theme_fg_color", css(p.fg)),
        ("theme_base_color", css(p.view)),
        ("theme_text_color", css(p.fg)),
        ("theme_selected_bg_color", css(p.accent)),
        ("theme_selected_fg_color", css(p.on_accent)),
        ("theme_unfocused_bg_color", css(p.window)),
        ("theme_unfocused_fg_color", css(p.fg)),
        ("theme_unfocused_base_color", css(p.view)),
        ("theme_unfocused_text_color", css(p.fg)),
        ("theme_unfocused_selected_bg_color", css(p.accent)),
        ("theme_unfocused_selected_fg_color", css(p.on_accent)),
        ("insensitive_bg_color", css(p.window)),
        ("insensitive_fg_color", css(p.muted)),
        ("borders", css(p.border)),
        ("unfocused_borders", css(p.border)),
    ]
}

/// The block for `~/.config/gtk-3.0/gtk.css`; empty while apps follow the theme.
pub fn gtk3(settings: &Map<String, Value>, home: &Path) -> String {
    let Some(p) = palette(settings, home) else {
        return String::new();
    };
    named_colours(&p)
        .into_iter()
        .map(|(k, v)| format!("@define-color {k} {v};\n"))
        .collect()
}

/// The block for `~/.config/gtk-4.0/gtk.css`: the same named colours, and
/// libadwaita 1.6's CSS variables, which newer apps read instead.
pub fn gtk4(settings: &Map<String, Value>, home: &Path) -> String {
    let Some(p) = palette(settings, home) else {
        return String::new();
    };
    let named = named_colours(&p);
    let mut out: String = named
        .iter()
        .map(|(k, v)| format!("@define-color {k} {v};\n"))
        .collect();
    out.push_str(":root {\n");
    for (k, v) in named
        .iter()
        .filter(|(k, _)| !k.starts_with("theme_") && !k.contains("border"))
    {
        out.push_str(&format!("  --{}: {v};\n", k.replace('_', "-")));
    }
    out.push_str("}\n");
    out
}

/// A KDE colour scheme for qtengine; empty while apps follow the theme.
pub fn qt(settings: &Map<String, Value>, home: &Path) -> String {
    let Some(p) = palette(settings, home) else {
        return String::new();
    };
    let mut out = String::from(
        "# Origami's app colours, for Qt apps through qtengine. Origami writes\n\
         # this file and takes it away when its app colours are turned off.\n\n\
         [General]\nColorScheme=Origami\nName=Origami\n\n[KDE]\ncontrast=0\n\n\
         [ColorEffects:Disabled]\nEnable=true\nIntensityEffect=0\nColorEffect=0\n\
         ContrastEffect=1\nContrastAmount=0.55\n\n\
         [ColorEffects:Inactive]\nEnable=false\nChangeSelectionColor=false\n",
    );
    let groups: [(&str, Rgb, Rgb, Rgb); 7] = [
        ("Window", p.window, p.fg, p.window),
        ("View", p.view, p.fg, p.view),
        ("Button", p.view, p.fg, p.view),
        ("Header", p.header, p.fg, p.header),
        ("Tooltip", p.header, p.fg, p.header),
        ("Complementary", p.header, p.fg, p.header),
        ("Selection", p.accent, p.on_accent, p.accent),
    ];
    for (name, bg, fg, base) in groups {
        for inactive in [false, true] {
            out.push_str(&format!(
                "\n[Colors:{name}]{}\n",
                if inactive { "[Inactive]" } else { "" }
            ));
            out.push_str(&format!("BackgroundNormal={}\n", kde(bg)));
            out.push_str(&format!(
                "BackgroundAlternate={}\n",
                kde(mix(base, p.fg, 0.05))
            ));
            out.push_str(&format!("ForegroundNormal={}\n", kde(fg)));
            out.push_str(&format!("ForegroundInactive={}\n", kde(mix(fg, bg, 0.34))));
            let active = if name == "Selection" { fg } else { p.accent };
            out.push_str(&format!("ForegroundActive={}\n", kde(active)));
            out.push_str(&format!("ForegroundLink={}\n", kde(p.blue)));
            out.push_str(&format!("ForegroundVisited={}\n", kde(p.magenta)));
            out.push_str(&format!("ForegroundNegative={}\n", kde(p.red)));
            out.push_str(&format!("ForegroundNeutral={}\n", kde(p.yellow)));
            out.push_str(&format!("ForegroundPositive={}\n", kde(p.green)));
            out.push_str(&format!("DecorationFocus={}\n", kde(p.accent)));
            out.push_str(&format!("DecorationHover={}\n", kde(p.accent)));
        }
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    fn map(v: Value) -> Map<String, Value> {
        v.as_object().cloned().unwrap()
    }

    fn home_with(colors: &str) -> tempfile::TempDir {
        let home = tempfile::tempdir().unwrap();
        let dir = home.path().join(".local/state/omarchy/current/theme");
        std::fs::create_dir_all(&dir).unwrap();
        std::fs::write(dir.join("colors.toml"), colors).unwrap();
        home
    }

    #[test]
    fn system_changes_nothing() {
        let home = home_with("accent = \"#ff8800\"\n");
        let s = map(json!({}));
        assert_eq!(scheme(&s), "system");
        assert!(gtk3(&s, home.path()).is_empty());
        assert!(gtk4(&s, home.path()).is_empty());
        assert!(qt(&s, home.path()).is_empty());
        // Anything unknown is system too.
        assert_eq!(scheme(&map(json!({"apps.scheme": "neon"}))), "system");
    }

    #[test]
    fn light_keeps_the_themes_accent() {
        // Quoted, bare, and with a comment after: all read.
        let home = home_with("accent = #ff8800 # amber\nbackground=\"#101010\"\nred = '#cc0000'\n");
        let s = map(json!({"apps.scheme": "light"}));
        let p = palette(&s, home.path()).unwrap();
        assert!(p.light);
        let css = gtk3(&s, home.path());
        assert!(css.contains("@define-color accent_bg_color #ff8800;"));
        assert!(css.contains("@define-color window_bg_color #f6f6f7;"));
        assert!(css.contains("@define-color destructive_color #cc0000;"));
        // A light accent takes dark text on it.
        assert!(css.contains("@define-color accent_fg_color #141417;"));
        let four = gtk4(&s, home.path());
        assert!(four.contains("  --window-bg-color: #f6f6f7;"));
        assert!(!four.contains("--theme-bg-color"));
        let qt = qt(&s, home.path());
        assert!(qt.contains("[Colors:Window]\nBackgroundNormal=246,246,247\n"));
        assert!(qt.contains("[Colors:Selection][Inactive]\nBackgroundNormal=255,136,0\n"));
    }

    #[test]
    fn custom_takes_the_picked_colours_and_the_theme_for_the_rest() {
        let home =
            home_with("background = \"#0a0a0a\"\nforeground = \"#eeeeee\"\naccent = \"#3366ff\"\n");
        let s = map(json!({"apps.scheme": "custom", "apps.background": "#f0e6d2"}));
        let p = palette(&s, home.path()).unwrap();
        assert!(p.light, "a pale background is light");
        let css = gtk3(&s, home.path());
        assert!(css.contains("@define-color view_bg_color #f0e6d2;"));
        assert!(css.contains("@define-color window_fg_color #eeeeee;"));
        assert!(css.contains("@define-color accent_bg_color #3366ff;"));
        assert!(css.contains("@define-color accent_fg_color #ffffff;"));
        // A picked colour that isn't one is the theme's.
        let s = map(json!({"apps.scheme": "custom", "apps.accent": "red; } * { color: x"}));
        assert!(gtk3(&s, home.path()).contains("accent_bg_color #3366ff;"));
        assert!(!palette(&s, home.path()).unwrap().light);
    }
}

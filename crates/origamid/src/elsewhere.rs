//! Frames and Glass on niri and Mango, from the same settings as Hyprland's
//! (see [`crate::hypr`]).
//!
//! Each compositor reads Origami's part from a file of its own beside its
//! config (`~/.config/niri/origami-frames.kdl`, `~/.config/mango/origami-frames.conf`),
//! and the config itself gets one marked line at its end that includes it:
//! `include "origami-frames.kdl"` (niri 25.11 and later) or
//! `source_optional=…` (Mango). Last in the file, Origami's settings win over
//! the user's own; turning the module off takes the line out and deletes the
//! file. Only a config that's already there gets the line, since a new one
//! would hide the compositor's own defaults.

use std::path::Path;
use std::process::Command;
use std::sync::OnceLock;

use serde_json::{Map, Value};

fn int(settings: &Map<String, Value>, key: &str, default: i64, lo: i64, hi: i64) -> i64 {
    settings
        .get(key)
        .and_then(|v| v.as_i64().or_else(|| v.as_f64().map(|f| f.round() as i64)))
        .unwrap_or(default)
        .clamp(lo, hi)
}

fn style(settings: &Map<String, Value>) -> &'static str {
    match settings.get("glass.style").and_then(Value::as_str) {
        Some("liquid") => "liquid",
        Some("clear") => "clear",
        _ => "frosted",
    }
}

/// The apps that stay solid, as a regular expression over app ids, with
/// each dot escaped by `escape` (doubled inside a KDL string).
fn solid_pattern(settings: &Map<String, Value>, escape: &str) -> Option<String> {
    let classes = crate::hypr::solid_classes(settings);
    (!classes.is_empty()).then(|| {
        format!(
            "^({})$",
            classes
                .iter()
                .map(|c| c.replace('.', escape))
                .collect::<Vec<_>>()
                .join("|")
        )
    })
}

/// niri's version as (year, month), when niri says.
fn niri_version() -> Option<(u32, u32)> {
    if let Ok(v) = std::env::var("ORIGAMI_NIRI_VERSION") {
        return parse_version(&v);
    }
    static FOUND: OnceLock<Option<(u32, u32)>> = OnceLock::new();
    *FOUND.get_or_init(|| {
        let out = Command::new("niri").arg("--version").output().ok()?;
        parse_version(&String::from_utf8_lossy(&out.stdout))
    })
}

/// "niri 26.04 (abc123)" → (26, 4).
fn parse_version(text: &str) -> Option<(u32, u32)> {
    let v = text.split_whitespace().find(|w| w.contains('.'))?;
    let mut parts = v.split('.');
    let year = parts.next()?.parse().ok()?;
    let month = parts
        .next()?
        .chars()
        .take_while(char::is_ascii_digit)
        .collect::<String>()
        .parse()
        .ok()?;
    Some((year, month))
}

const NIRI_HEAD: &str =
    "// Written by Origami from its settings; turning the module off or removing\n\
                         // it deletes this file and the line that includes it.\n";
const MANGO_HEAD: &str =
    "# Written by Origami from its settings; turning the module off or removing\n\
                          # it deletes this file and the line that sources it.\n";

pub fn niri_frames(s: &Map<String, Value>) -> String {
    let gaps_in = int(s, "frames.gapsIn", 5, 0, 40);
    let gaps_out = int(s, "frames.gapsOut", 10, 0, 60);
    let rounding = int(s, "frames.rounding", 0, 0, 30);
    let border = int(s, "frames.border", 2, 0, 8);
    // niri has one gap; the rest of the outer gap is a strut on each side.
    let strut = (gaps_out - gaps_in).max(0);
    let border = if border == 0 {
        "        off\n".to_string()
    } else {
        format!("        on\n        width {border}\n")
    };
    format!(
        "{NIRI_HEAD}// Frames: gaps, borders and corners from the Frames page.\n\
         layout {{\n    gaps {gaps_in}\n    struts {{\n        left {strut}\n        right {strut}\n        top {strut}\n        bottom {strut}\n    }}\n    \
         border {{\n{border}    }}\n}}\n\
         window-rule {{\n    geometry-corner-radius {rounding}\n    clip-to-geometry true\n}}\n"
    )
}

pub fn niri_glass(s: &Map<String, Value>) -> String {
    let frost = int(s, "glass.blur", 12, 0, 40);
    let clarity = int(s, "glass.opacity", 85, 40, 100);
    // Blur came in niri 26.04; an older niri would refuse the whole config.
    let can_blur = niri_version().is_none_or(|v| v >= (26, 4));
    let blur = style(s) != "clear" && frost > 0 && can_blur;
    let mut out = format!(
        "{NIRI_HEAD}// Glass: {}, frost {frost}, clarity {clarity}% from the Glass page.\n",
        style(s)
    );
    if clarity < 100 || blur {
        out += "window-rule {\n";
        if clarity < 100 {
            out += &format!("    opacity {:.2}\n", clarity as f64 / 100.0);
        }
        if blur {
            out += "    background-effect {\n        blur true\n    }\n";
        }
        out += "}\n";
    }
    if blur {
        // Origami's bar, Spotlight and the flyout get glass behind them too.
        out += "layer-rule {\n    match namespace=\"^origami-(bar|spotlight|flyout|snap)$\"\n    \
                background-effect {\n        blur true\n    }\n}\n";
    }
    if let Some(pattern) = solid_pattern(s, "\\\\.").filter(|_| clarity < 100 || blur) {
        out += &format!("// Apps that stay solid, from the Glass page.\nwindow-rule {{\n    match app-id=\"{pattern}\"\n    opacity 1.0\n");
        if can_blur {
            out += "    background-effect {\n        blur false\n    }\n";
        }
        out += "}\n";
    }
    out
}

pub fn mango_frames(s: &Map<String, Value>) -> String {
    let gaps_in = int(s, "frames.gapsIn", 5, 0, 40);
    let gaps_out = int(s, "frames.gapsOut", 10, 0, 60);
    let rounding = int(s, "frames.rounding", 0, 0, 30);
    let border = int(s, "frames.border", 2, 0, 8);
    format!(
        "{MANGO_HEAD}# Frames: gaps, borders and corners from the Frames page.\n\
         gap_inner_horizontal={gaps_in}\ngap_inner_vertical={gaps_in}\n\
         gap_outer_horizontal={gaps_out}\ngap_outer_vertical={gaps_out}\n\
         border_px={border}\nborder_radius={rounding}\n"
    )
}

pub fn mango_glass(s: &Map<String, Value>) -> String {
    let frost = int(s, "glass.blur", 12, 0, 40);
    let clarity = int(s, "glass.opacity", 85, 40, 100);
    let blur = style(s) != "clear" && frost > 0;
    let a = clarity as f64 / 100.0;
    let mut out = format!(
        "{MANGO_HEAD}# Glass: {}, frost {frost}, clarity {clarity}% from the Glass page.\n\
         focused_opacity={a:.2}\nunfocused_opacity={a:.2}\n",
        style(s)
    );
    if blur {
        // Frost sets how far the blur reaches; more of it takes another pass.
        let brightness = if style(s) == "liquid" { "1.0" } else { "0.9" };
        out += &format!(
            "blur=1\nblur_layer=1\nblur_optimized=1\nblur_params_radius={}\nblur_params_num_passes={}\n\
             blur_params_brightness={brightness}\nblur_params_noise=0.02\n",
            (frost / 2).max(1),
            2 + frost / 20
        );
    } else {
        out += "blur=0\nblur_layer=0\n";
    }
    if let Some(pattern) = solid_pattern(s, "\\.").filter(|_| clarity < 100) {
        out += &format!(
            "# Apps that stay solid, from the Glass page.\n\
             window_rule=focused_opacity:1.0,unfocused_opacity:1.0,app_id:{pattern}\n"
        );
    }
    out
}

/// The frame organiser on niri, which lays windows out in scrolling
/// columns: Super + Ctrl + Alt + Left and Right make the focused column
/// narrower or wider, Up fills the display, Down halves it, C centres it.
pub fn niri_organiser() -> String {
    format!(
        "{NIRI_HEAD}// The frame organiser: column widths on Super + Ctrl + Alt.\n\
         binds {{\n    \
         Mod+Ctrl+Alt+Left hotkey-overlay-title=\"Narrower column\" {{ set-column-width \"-10%\"; }}\n    \
         Mod+Ctrl+Alt+Right hotkey-overlay-title=\"Wider column\" {{ set-column-width \"+10%\"; }}\n    \
         Mod+Ctrl+Alt+Up hotkey-overlay-title=\"Column fills the display\" {{ maximize-column; }}\n    \
         Mod+Ctrl+Alt+Down hotkey-overlay-title=\"Column takes half\" {{ set-column-width \"50%\"; }}\n    \
         Mod+Ctrl+Alt+C hotkey-overlay-title=\"Centre the column\" {{ center-column; }}\n\
         }}\n"
    )
}

/// The line at the end of niri's config that includes `file`, or nothing
/// while there's no config of the user's to add it to.
pub fn niri_include(home: &Path, file: &str) -> String {
    if !home.join(".config/niri/config.kdl").is_file() {
        return String::new();
    }
    format!("include \"{file}\"\n")
}

/// The line at the end of Mango's config that sources `file`.
pub fn mango_source(home: &Path, file: &str) -> String {
    if !home.join(".config/mango/config.conf").is_file() {
        return String::new();
    }
    format!("source_optional=~/.config/mango/{file}\n")
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    fn map(v: Value) -> Map<String, Value> {
        v.as_object().cloned().unwrap()
    }

    #[test]
    fn niri_gets_one_gap_struts_and_corners() {
        let kdl = niri_frames(&map(
            json!({"frames.gapsIn": 6, "frames.gapsOut": 999, "frames.rounding": 9, "frames.border": 0}),
        ));
        assert!(kdl.contains("    gaps 6\n"), "{kdl}");
        assert!(kdl.contains("left 54\n"), "{kdl}");
        assert!(kdl.contains("border {\n        off\n"), "{kdl}");
        assert!(kdl.contains("geometry-corner-radius 9"), "{kdl}");
        assert_eq!(kdl.matches('{').count(), kdl.matches('}').count());
    }

    #[test]
    fn niri_glass_blurs_only_where_niri_can() {
        std::env::set_var("ORIGAMI_NIRI_VERSION", "niri 26.04 (abc)");
        let kdl = niri_glass(&map(
            json!({"glass.opacity": 80, "glass.solid": "mpv org.gimp.GIMP"}),
        ));
        assert!(kdl.contains("opacity 0.80"), "{kdl}");
        assert!(kdl.contains("blur true"), "{kdl}");
        assert!(
            kdl.contains("match app-id=\"^(mpv|org\\\\.gimp\\\\.GIMP)$\""),
            "{kdl}"
        );
        assert_eq!(kdl.matches('{').count(), kdl.matches('}').count());
        std::env::set_var("ORIGAMI_NIRI_VERSION", "niri 25.11");
        let old = niri_glass(&map(json!({"glass.opacity": 80, "glass.solid": "mpv"})));
        assert!(!old.contains("background-effect"), "{old}");
        assert!(old.contains("opacity 0.80"), "{old}");
        std::env::remove_var("ORIGAMI_NIRI_VERSION");
        assert_eq!(parse_version("niri 26.04-1 (x)"), Some((26, 4)));
    }

    #[test]
    fn mango_takes_its_own_option_names() {
        let conf = mango_frames(&map(json!({"frames.gapsIn": 7, "frames.border": 3})));
        assert!(
            conf.contains("gap_inner_vertical=7\n") && conf.contains("border_px=3\n"),
            "{conf}"
        );
        let glass = mango_glass(&map(
            json!({"glass.style": "clear", "glass.opacity": 90, "glass.solid": "mpv org.gimp.GIMP"}),
        ));
        assert!(
            glass.contains("blur=0\n") && glass.contains("unfocused_opacity=0.90\n"),
            "{glass}"
        );
        assert!(glass.contains("window_rule=focused_opacity:1.0,unfocused_opacity:1.0,app_id:^(mpv|org\\.gimp\\.GIMP)$"), "{glass}");
        assert!(mango_glass(&map(json!({"glass.blur": 20}))).contains("blur_params_radius=10\n"));
    }

    #[test]
    fn only_a_config_already_there_gets_the_line() {
        let home = tempfile::tempdir().unwrap();
        assert!(niri_include(home.path(), "origami-frames.kdl").is_empty());
        std::fs::create_dir_all(home.path().join(".config/niri")).unwrap();
        std::fs::write(home.path().join(".config/niri/config.kdl"), "").unwrap();
        assert_eq!(
            niri_include(home.path(), "origami-frames.kdl"),
            "include \"origami-frames.kdl\"\n"
        );
        assert!(mango_source(home.path(), "origami-glass.conf").is_empty());
    }
}

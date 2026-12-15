//! Hyprland settings a module asks for, written as a small Lua file into
//! Omarchy's `toggles/hypr` folder, which Omarchy loads after the user's own
//! config. Each file is built here from Origami's settings, never from text a
//! module supplies: every value is a number clamped to its range or one of a
//! few fixed words, so nothing else can reach Hyprland's config.
//!
//! On a Hyprland without Omarchy there's no such folder: the file is kept in
//! Origami's own state folder instead, and fed to the running Hyprland with
//! `hyprctl eval` (after each change, at login, and whenever Hyprland reloads
//! its config). Nothing of the user's is touched, and a config reload is all
//! it takes to drop it. The Lua uses only Hyprland's own `hl` API, with named
//! rules, so feeding it again replaces what it set rather than adding to it.

use std::path::{Path, PathBuf};

use serde::Deserialize;
use serde_json::{Map, Value};

/// What a file is built from besides the settings: things found on this
/// machine.
#[derive(Debug, Clone, Default)]
pub struct Found {
    /// Origami Liquid, when it's built or installed: liquid glass needs it.
    pub liquid: Option<PathBuf>,
    /// True when the active desktop theme is a light theme.
    pub light_theme: bool,
}

impl Found {
    pub fn here() -> Found {
        Found {
            liquid: crate::desktop::liquid_plugin(),
            light_theme: crate::desktop::Desktop::from_env().current_theme_light(),
        }
    }
}

/// What a `[[hyprland]]` part writes.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Deserialize)]
#[serde(rename_all = "kebab-case")]
pub enum Generator {
    /// Gaps, borders and corners from the Frames page.
    Frames,
    /// Blur, see-through frames and Origami's glassy surfaces from the Glass page.
    Glass,
    /// The frame organiser's keys.
    Organiser,
}

/// Where Omarchy picks the file up; the name says it is Origami's.
pub const FOLDER: &str = "~/.local/state/omarchy/toggles/hypr";

/// Where Origami keeps the files itself on a Hyprland without Omarchy.
pub const OWN_FOLDER: &str = "~/.local/state/origami-hyprland";

/// Feeds every file Origami keeps for a Hyprland without Omarchy to the
/// running Hyprland; returns how many went in.
pub fn feed(ctx: &crate::ctx::Ctx) -> usize {
    let Ok(dir) = ctx.expand(OWN_FOLDER) else {
        return 0;
    };
    let mut files: Vec<PathBuf> = std::fs::read_dir(&dir)
        .map(|d| d.flatten().map(|e| e.path()).collect())
        .unwrap_or_default();
    files.retain(|p| {
        p.file_name()
            .and_then(|n| n.to_str())
            .is_some_and(|n| n.starts_with("origami-") && n.ends_with(".lua"))
    });
    files.sort();
    let mut fed = 0;
    for f in files {
        if crate::desktop::logged(&format!("hyprctl eval {}", ctx.show(&f))) {
            fed += 1;
            continue;
        }
        let Ok(text) = std::fs::read_to_string(&f) else {
            continue;
        };
        let ok = std::process::Command::new("hyprctl")
            .args(["eval", &text])
            .stdin(std::process::Stdio::null())
            .stdout(std::process::Stdio::null())
            .stderr(std::process::Stdio::null())
            .status()
            .is_ok_and(|s| s.success());
        if ok {
            fed += 1;
        }
    }
    fed
}

impl Generator {
    pub fn name(self) -> &'static str {
        match self {
            Generator::Frames => "frames",
            Generator::Glass => "glass",
            Generator::Organiser => "organiser",
        }
    }

    /// Omarchy's toggles folder: where the file goes with Omarchy.
    pub fn target(self) -> String {
        self.target_for(true)
    }

    pub fn target_for(self, omarchy: bool) -> String {
        format!(
            "{}/origami-{}.lua",
            if omarchy { FOLDER } else { OWN_FOLDER },
            self.name()
        )
    }

    /// The file as written now, wherever it went.
    pub fn written(self, ctx: &crate::ctx::Ctx) -> Option<String> {
        [true, false]
            .iter()
            .filter_map(|o| ctx.expand(&self.target_for(*o)).ok())
            .find_map(|p| std::fs::read_to_string(p).ok())
    }

    /// The file's contents for these settings.
    pub fn render(self, settings: &Map<String, Value>, found: &Found) -> String {
        match self {
            Generator::Frames => frames(settings),
            Generator::Glass => glass(settings, found.liquid.as_deref(), found.light_theme),
            Generator::Organiser => organiser(settings),
        }
    }
}

/// An integer setting, as the app's own defaults and limits have it.
fn int(settings: &Map<String, Value>, key: &str, default: i64, lo: i64, hi: i64) -> i64 {
    settings
        .get(key)
        .and_then(|v| v.as_i64().or_else(|| v.as_f64().map(|f| f.round() as i64)))
        .unwrap_or(default)
        .clamp(lo, hi)
}

fn flag(settings: &Map<String, Value>, key: &str, default: bool) -> bool {
    settings
        .get(key)
        .and_then(Value::as_bool)
        .unwrap_or(default)
}

/// The apps that stay solid: window classes of plain characters only (they
/// go into a pattern), at most forty.
pub fn solid_classes(settings: &Map<String, Value>) -> Vec<String> {
    let mut out: Vec<String> = Vec::new();
    for c in settings
        .get("glass.solid")
        .and_then(Value::as_str)
        .unwrap_or("")
        .split_whitespace()
    {
        let ok = c.len() <= 80
            && c.bytes()
                .all(|b| b.is_ascii_alphanumeric() || b"._-".contains(&b));
        if ok && !out.iter().any(|o| o == c) && out.len() < 40 {
            out.push(c.to_string());
        }
    }
    out
}

fn word<'a>(
    settings: &Map<String, Value>,
    key: &str,
    default: &'a str,
    allowed: &[&'a str],
) -> &'a str {
    let v = settings.get(key).and_then(Value::as_str).unwrap_or(default);
    allowed.iter().copied().find(|a| *a == v).unwrap_or(default)
}

const HEAD: &str = "-- Written by Origami from its settings; turning the module off or removing\n\
                    -- it deletes this file and puts Hyprland back as it was.\n";

fn organiser(s: &Map<String, Value>) -> String {
    let mut out = format!("{HEAD}-- The frame organiser: arrows move a frame through its display's zones, and snap layouts open on their key.\n");
    for (setting, fallback, dir, what) in [
        ("keys.snapLeft", "SUPER + CTRL + ALT + LEFT", "left", "Snap frame left"),
        ("keys.snapRight", "SUPER + CTRL + ALT + RIGHT", "right", "Snap frame right"),
        ("keys.snapUp", "SUPER + CTRL + ALT + UP", "up", "Snap frame up, or fill the display"),
        ("keys.snapDown", "SUPER + CTRL + ALT + DOWN", "down", "Snap frame down, or back to the middle"),
    ] {
        if let Some(keys) = crate::shortcuts::own_key(s, setting, fallback) {
            // Unbound first, so feeding the file again never binds twice.
            out.push_str(&format!(
                "hl.unbind(\"{keys}\")\nhl.bind(\"{keys}\", hl.dsp.exec_cmd(\"origamid frame move {dir}\"), {{ description = \"{what}\" }})\n"
            ));
        }
    }
    // The snap-layout picker (Super + Z by default); G in it puts the last
    // snap group back together.
    if let Some(keys) = crate::shortcuts::own_key(s, "keys.snap", "SUPER + Z") {
        out.push_str(&format!(
            "hl.unbind(\"{keys}\")\nhl.bind(\"{keys}\", hl.dsp.exec_cmd(\"origami-snap\"), {{ description = \"Snap layouts\" }})\n"
        ));
    }
    out
}

fn frames(s: &Map<String, Value>) -> String {
    let gaps_in = int(s, "frames.gapsIn", 5, 0, 40);
    let gaps_out = int(s, "frames.gapsOut", 10, 0, 60);
    let rounding = int(s, "frames.rounding", 0, 0, 30);
    let border = int(s, "frames.border", 2, 0, 8);
    let mode = word(s, "frames.mode", "tiling", &["tiling", "floating"]);
    let mut out = format!(
        "{HEAD}-- Frames: gaps, borders and corners from the Frames page.\n\
         hl.config({{\n  general = {{\n    gaps_in = {gaps_in},\n    gaps_out = {gaps_out},\n    border_size = {border},\n  }},\n  \
         decoration = {{\n    rounding = {rounding},\n  }},\n}})\n"
    );
    if mode == "floating" {
        let edge_snap = flag(s, "frames.edgeSnap", true);
        let titlebars = flag(s, "frames.floatingTitlebars", true);
        let mon_snap = gaps_out.max(10);
        let win_snap = gaps_in.max(10);
        out.push_str(&format!(
            "-- Windows-like floating-first environment (Omagami-inspired).\n\
             if o and o.workspace_mode then\n  \
               o.workspace_mode({{ default = \"floating\" }})\n\
             else\n  \
               hl.window_rule({{ name = \"origami-floating-first\", match = {{ class = \".*\" }}, float = true, center = true }})\n\
             end\n\
             hl.config({{\n  \
               general = {{\n    \
                 snap = {{\n      \
                   enabled = {edge_snap},\n      \
                   monitor_gap = {mon_snap},\n      \
                   window_gap = {win_snap},\n      \
                   respect_gaps = true,\n    \
                 }},\n  \
               }},\n  \
               cursor = {{\n    \
                 no_warps = true,\n  \
               }},\n\
             }})\n"
        ));
        if edge_snap {
            out.push_str(
                &include_str!("edge_snap.lua")
                    .replace("__OUTER__", &gaps_out.to_string())
                    .replace("__INNER__", &gaps_in.to_string()),
            );
        }
        if titlebars {
            out.push_str(
                "-- Smooth snap transitions and double-click titlebar to maximize.\n\
                 hl.curve(\"origamiSnap\", { type = \"bezier\", points = { { 0.20, 0.90 }, { 0.28, 1.0 } } })\n\
                 hl.animation({ leaf = \"windowsMove\", enabled = true, speed = 3.8, bezier = \"origamiSnap\" })\n\
                 hl.config({\n  \
                   plugin = {\n    \
                     hyprbars = {\n      \
                       on_double_click = \"hyprctl dispatch fullscreen 1\",\n    \
                     },\n  \
                   },\n\
                 })\n",
            );
        }
    }
    out
}

fn self_glass_class() -> &'static str {
    #[allow(unreachable_code)]
    "^origami$"
}

fn liquid_config(s: &Map<String, Value>, frost: i64, light_theme: bool) -> String {
    // Liquid glass via Origami Liquid: smooth frosted body with a subtle
    // curved meniscus rim, light spectral dispersion, crisp specular
    // highlight, adaptive frost over overlapping windows, and balanced
    // dark/light tone mapping so text stays sharp and readable.
    let blur = if frost == 0 {
        0.0
    } else {
        0.80 + (frost as f64) * 0.14
    };
    let blur_iters = if frost <= 8 { 2 } else { 3 };
    let bend = int(s, "glass.refraction", 45, 0, 100) as f64 / 100.0;
    let shine = int(s, "glass.highlights", 60, 0, 100) as f64 / 100.0;
    let disp = int(s, "glass.dispersion", 15, 0, 100) as f64 / 100.0;
    let depth = int(s, "glass.depth", 12, 8, 32) as f64;
    let edge_px = (depth * 0.65).clamp(6.0, 22.0);
    let edge_height = (edge_px * 0.95).clamp(6.0, 22.0);
    let refract = (bend * 0.55).clamp(0.0, 0.75);
    let chroma = (disp * 0.45).clamp(0.0, 0.45);
    let tint_pct = int(s, "glass.tint", 28, 0, 100) as f64 / 100.0;
    let dark_tint_a = ((0.12 + 0.36 * tint_pct) * 255.0).round().clamp(0.0, 255.0) as u8;
    let light_tint_a = ((0.16 + 0.38 * tint_pct) * 255.0).round().clamp(0.0, 255.0) as u8;
    let spec = (shine * 0.55).clamp(0.0, 0.75);
    let bevel = (shine * 0.45).clamp(0.0, 0.65);
    let refl = (shine * 0.22).clamp(0.0, 0.40);
    let fresnel = (shine * 0.22).clamp(0.0, 0.40);
    let focus = (shine * 0.24).clamp(0.0, 0.45);
    let adaptive_frost = if flag(s, "glass.adaptiveFrost", true) {
        0.65
    } else {
        0.0
    };
    let theme_name = if light_theme { "light" } else { "dark" };
    format!(
            "liquid.config({{\n    \
               default_theme = \"{theme_name}\",\n    \
               blur_strength = {blur:.2},\n    \
               blur_iterations = {blur_iters},\n    \
               refraction_strength = {refract:.2},\n    \
               refraction_flow = 1.0,\n    \
               refraction_spread = 0.0,\n    \
               lens_distortion = 0.00,\n    \
               edge_thickness_px = {edge_px:.1},\n    \
               edge_height = {edge_height:.1},\n    \
               chromatic_aberration = {chroma:.2},\n    \
               fresnel_strength = {fresnel:.2},\n    \
               fresnel_tint = 0.20,\n    \
               fresnel_reflection = {refl:.2},\n    \
               specular_strength = {spec:.2},\n    \
               specular_angle = 315.0,\n    \
               bevel_strength = {bevel:.2},\n    \
               bevel_size = 1.5,\n    \
               bevel_tint = 0.25,\n    \
               bevel_angle = 315.0,\n    \
               bevel_shadow = 0.14,\n    \
               frost = {adaptive_frost:.2},\n    \
               frost_blur = 2.4,\n    \
               focus_light = {focus:.2},\n    \
               dark = {{\n      \
                 brightness = 0.78,\n      \
                 contrast = 0.98,\n      \
                 saturation = 0.95,\n      \
                 vibrancy = 0.14,\n      \
                 adaptive_dim = 0.45,\n      \
                 adaptive_boost = 0.00,\n      \
                 tint_color = 0x0d1017{dark_tint_a:02x},\n    \
               }},\n    \
               light = {{\n      \
                 brightness = 1.06,\n      \
                 contrast = 0.96,\n      \
                 saturation = 0.95,\n      \
                 vibrancy = 0.12,\n      \
                 adaptive_dim = 0.00,\n      \
                 adaptive_boost = 0.38,\n      \
                 tint_color = 0xf5f7fa{light_tint_a:02x},\n    \
               }},\n    \
               layers = {{\n      \
                 enabled = true,\n      \
                 mask_mode = \"contour\",\n      \
                 mask_threshold = 0.12,\n      \
                 mask_feather = 0.16,\n      \
                 live_resample = true,\n      \
                 live_resample_fps = 30,\n      \
                 popups = {{ enabled = true, mask_mode = \"contour\", mask_threshold = 0.12, mask_feather = 0.16 }},\n    \
               }},\n  \
             }})"
        )
}

// Only numeric, bounded settings enter the live Lua. Never load the plugin,
// register layer rules or interpolate a caller-provided key into a command.
pub fn glass_preview(
    mut s: Map<String, Value>,
    key: &str,
    value: i32,
    light_theme: bool,
) -> Option<String> {
    if !flag(&s, "glass.enabled", true) || s.get("glass.style")?.as_str()? != "liquid" {
        return None;
    }
    let body = match key {
        "glass.opacity" => {
            // Adding the first opacity rule also needs the solid exceptions.
            if int(&s, key, 85, 40, 100) == 100 {
                return None;
            }
            let a = value.clamp(40, 100) as f64 / 100.0;
            format!(
                r#"hl.window_rule({{ name = "origami-glass", match = {{ class = ".*" }}, opacity = "{a:.2} {a:.2}" }})"#
            )
        }
        "glass.blur" | "glass.refraction" | "glass.highlights" | "glass.dispersion"
        | "glass.depth" | "glass.tint" => {
            s.insert(key.into(), Value::from(value));
            liquid_config(&s, int(&s, "glass.blur", 12, 0, 40), light_theme)
        }
        _ => return None,
    };
    Some(format!(
        "local liquid = hl.plugin.origami_liquid\nif liquid then\n{body}\nend"
    ))
}

fn glass(s: &Map<String, Value>, liquid: Option<&Path>, light_theme: bool) -> String {
    if !flag(s, "glass.enabled", true) {
        return format!("{HEAD}-- Glass is paused on the Glass page.\n");
    }
    let style = word(s, "glass.style", "frosted", &["frosted", "liquid", "clear"]);
    let frost = int(s, "glass.blur", 12, 0, 40);
    let clarity = int(s, "glass.opacity", 85, 40, 100);
    let mut out = format!(
        "{HEAD}-- Glass: {style}, frost {frost}, clarity {clarity}% from the Glass page.\n"
    );
    // Only a path of plain characters is ever offered (see liquid_plugin).
    let liquid = liquid.and_then(Path::to_str).filter(|p| {
        p.bytes()
            .all(|b| b.is_ascii_alphanumeric() || b"/._+-".contains(&b))
    });
    let drawn_by_liquid = style == "liquid" && liquid.is_some();
    if let (true, Some(path)) = (drawn_by_liquid, liquid) {
        let config = liquid_config(s, frost, light_theme);
        out += &format!(
            "hl.plugin.load(\"{path}\")\n\
             if hl.plugin.origami_liquid then\n  \
             local liquid = hl.plugin.origami_liquid\n  \
             {config}\n  \
             -- Never apply glass to full-screen wallpaper layers.\n  \
             liquid.layer(\"omarchy-background\", {{ exclude = true }})\n  \
             liquid.layer(\"owe-background\", {{ exclude = true }})\n  \
             liquid.layer(\"origami-prism\", {{ exclude = true }})\n  \
             liquid.layer(\"wallpaper\", {{ exclude = true }})\n  \
             liquid.layer(\"swww-daemon\", {{ exclude = true }})\n  \
             liquid.layer(\"hyprpaper\", {{ exclude = true }})\n  \
             -- Each floating element (bar, dock, OSD, notifications, Spotlight, flyout) gets contoured liquid glass + live popups.\n  \
             liquid.layer(\"omarchy-bar\", {{ mask_mode = \"contour\", live_resample = true, popups = {{ enabled = true, mask_mode = \"contour\" }} }})\n  \
             liquid.layer(\"omarchy-dock\", {{ mask_mode = \"contour\", live_resample = true }})\n  \
             liquid.layer(\"omarchy-notifications\", {{ mask_mode = \"contour\", live_resample = true }})\n  \
             liquid.layer(\"omarchy-osd\", {{ mask_mode = \"contour\", live_resample = true }})\n  \
             liquid.layer(\"swayosd\", {{ mask_mode = \"contour\", live_resample = true }})\n  \
             liquid.layer(\"origami-bar\", {{ mask_mode = \"contour\", live_resample = true }})\n  \
             liquid.layer(\"origami-spotlight\", {{ mask_mode = \"contour\", live_resample = true }})\n  \
             liquid.layer(\"origami-flyout\", {{ mask_mode = \"contour\", live_resample = true }})\n  \
             liquid.layer(\"origami-snap\", {{ mask_mode = \"contour\", live_resample = true }})\n\
             end\n"
        );
    } else if style != "clear" && frost > 0 {
        // Frost sets how far the blur reaches; more of it takes another pass.
        // Liquid without Origami Liquid built falls back to a bright frost.
        let size = (frost / 2).max(1);
        let passes = 2 + frost / 20;
        let (vibrancy, brightness) = if style == "liquid" {
            ("0.5", "0.85")
        } else {
            ("0.35", "0.75")
        };
        // Blur costs every frame when the session draws on the CPU, so it is
        // left as it is there, as Omarchy's own glass does.
        out += &format!(
            "if not (o and o.software_rendering_defaults and o.software_rendering_defaults()) then\n  \
             hl.config({{\n    decoration = {{\n      blur = {{\n        enabled = true,\n        size = {size},\n        passes = {passes},\n        \
             new_optimizations = true,\n        xray = false,\n        brightness = {brightness},\n        noise = 0.01,\n        \
             vibrancy = {vibrancy},\n        vibrancy_darkness = 0.35,\n        popups = true,\n      }},\n    }},\n  }})\nend\n"
        );
    }
    if clarity < 100 {
        // Frames stay see-through while in use too, so the glass is there to see.
        // Origami's own window paints its translucent glass surface per-pixel so
        // controls and text stay 100% sharp while the backdrop blurs live.
        let a = clarity as f64 / 100.0;
        let self_class = self_glass_class();
        out += &format!(
            "hl.window_rule({{ name = \"origami-glass\", match = {{ class = \".*\" }}, opacity = \"{a:.2} {a:.2}\" }})\n\
             hl.window_rule({{ name = \"origami-self-glass\", match = {{ class = \"{self_class}\" }}, opacity = \"1.0 override 1.0 override\" }})\n"
        );
    }
    if clarity < 100 || drawn_by_liquid {
        // Apps that stay solid: fully opaque, and no liquid glass on them.
        let solid = "opacity = \"1.0 override 1.0 override\", tag = \"+origami_liquid_disabled\"";
        let mut rules = Vec::new();
        if flag(s, "glass.solidGames", true) {
            rules.push(("games", "{ tag = \"game\" }".to_string()));
        }
        if flag(s, "glass.solidVideo", true) {
            if drawn_by_liquid && clarity < 100 {
                // The plugin can isolate a player inside a translucent browser.
                out += r#"hl.window_rule({ name = "origami-browser-video", match = { class = "(?i)^(google-chrome|chromium|chrome|brave-browser|vivaldi|microsoft-edge|firefox|librewolf|zen|org[.]mozilla[.]firefox)(-stable|-beta|-dev|-nightly)?$" }, tag = "+origami_browser_video" })
"#;
            }
            rules.push(("video", "{ content = \"video\" }".to_string()));
        }
        let classes = solid_classes(s);
        if !classes.is_empty() {
            let pattern = classes
                .iter()
                .map(|c| c.replace('.', "\\\\."))
                .collect::<Vec<_>>()
                .join("|");
            rules.push(("apps", format!("{{ class = \"^({pattern})$\" }}")));
        }
        if !rules.is_empty() {
            out += "-- Apps that stay solid, from the Glass page.\n";
            for (name, m) in rules {
                out += &format!(
                    "hl.window_rule({{ name = \"origami-glass-solid-{name}\", match = {m}, {solid} }})\n"
                );
            }
        }
    }
    if !drawn_by_liquid {
        let blurred = style != "clear" && frost > 0;
        out += &format!(
            "hl.layer_rule({{\n  name = \"origami-glass-layers\",\n  match = {{ namespace = \"^(omarchy-bar|origami-bar|origami-spotlight|origami-flyout)$\" }},\n  blur = {blurred},\n  ignore_alpha = 0.3,\n}})\n"
        );
    }
    out
}

/// True when a written glass file asks for Origami Liquid.
pub fn asks_for_liquid(text: &str) -> bool {
    text.contains("hl.plugin.load(")
}

/// A short, stable fingerprint of a file's contents, so a module is applied
/// again when what it would write changes.
pub fn fingerprint(text: &str) -> String {
    let mut h: u64 = 0xcbf29ce484222325;
    for b in text.bytes() {
        h ^= u64::from(b);
        h = h.wrapping_mul(0x100000001b3);
    }
    format!("{h:016x}")
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    fn map(v: Value) -> Map<String, Value> {
        v.as_object().unwrap().clone()
    }

    #[test]
    fn frames_follow_the_page_within_limits() {
        let lua = Generator::Frames.render(
            &map(json!({"frames.gapsIn": 8, "frames.gapsOut": 999, "frames.rounding": -3})),
            &Found::default(),
        );
        assert!(lua.contains("gaps_in = 8,"));
        assert!(lua.contains("gaps_out = 60,"));
        assert!(lua.contains("rounding = 0,"));
        assert!(lua.contains("border_size = 2,"));
        assert!(!lua.contains("origami-floating-first"));
    }

    #[test]
    fn frames_floating_mode_emits_windows_like_config() {
        let lua = Generator::Frames.render(
            &map(json!({
                "frames.mode": "floating",
                "frames.gapsIn": 8,
                "frames.gapsOut": 14,
                "frames.edgeSnap": true,
                "frames.floatingTitlebars": true,
            })),
            &Found::default(),
        );
        assert!(lua.contains("default = \"floating\""), "{lua}");
        assert!(lua.contains("enabled = true,"), "{lua}");
        assert!(lua.contains("monitor_gap = 14,"), "{lua}");
        assert!(lua.contains("window_gap = 10,"), "{lua}");
        assert!(lua.contains("no_warps = true,"), "{lua}");
        assert!(lua.contains("local outer, inner = 14, 8"));
        let disabled = Generator::Frames.render(
            &map(json!({"frames.mode": "floating", "frames.edgeSnap": false})),
            &Found::default(),
        );
        assert!(!disabled.contains("mouse:272"));
        assert!(lua.contains("origamiSnap"), "{lua}");
        assert!(lua.contains("on_double_click"), "{lua}");
    }

    #[test]
    fn glass_kinds() {
        let frosted = Generator::Glass.render(&map(json!({})), &Found::default());
        assert!(frosted.contains("size = 6,"));
        assert!(frosted.contains("opacity = \"0.85 0.85\""));
        assert!(frosted.contains("blur = true,"));
        let clear = Generator::Glass.render(
            &map(json!({"glass.style": "clear", "glass.opacity": 100})),
            &Found::default(),
        );
        assert!(!clear.contains("hl.config"));
        assert!(!clear.contains("hl.window_rule"));
        assert!(clear.contains("blur = false,"));
        // Anything but the known words is the default.
        let odd = Generator::Glass.render(
            &map(json!({"glass.style": "\"}) os.execute(\"x"})),
            &Found::default(),
        );
        assert!(!odd.contains("os.execute"));
        assert!(odd.contains("Glass: frosted"));
    }

    #[test]
    fn some_apps_stay_solid() {
        let lua = Generator::Glass.render(
            &map(json!({"glass.solid": "mpv org.gimp.GIMP mpv bad\"name"})),
            &Found::default(),
        );
        assert!(lua.contains("hl.window_rule({ name = \"origami-glass-solid-games\", match = { tag = \"game\" }, opacity = \"1.0 override 1.0 override\", tag = \"+origami_liquid_disabled\" })"), "{lua}");
        assert!(lua.contains("match = { content = \"video\" }"), "{lua}");
        assert!(
            lua.contains("match = { class = \"^(mpv|org\\\\.gimp\\\\.GIMP)$\" }"),
            "{lua}"
        );
        assert!(!lua.contains("bad"), "{lua}");
        // The solid rules come after the see-through one, so they win.
        assert!(lua.find("class = \".*\"").unwrap() < lua.find("tag = \"game\"").unwrap());
        // Nothing of Omarchy's is needed, so it runs on any Hyprland.
        assert!(!lua.contains("o.window"), "{lua}");

        let none = Generator::Glass.render(
            &map(json!({"glass.solidGames": false, "glass.solidVideo": false})),
            &Found::default(),
        );
        assert!(!none.contains("Apps that stay solid"), "{none}");
    }

    #[test]
    fn liquid_is_drawn_by_origami_liquid() {
        let liquid = Found {
            liquid: Some(PathBuf::from("/usr/lib/origami/origami-liquid.so")),
            light_theme: false,
        };
        let lua = Generator::Glass.render(
            &map(json!({"glass.style": "liquid", "glass.blur": 16})),
            &liquid,
        );
        assert!(
            lua.contains("hl.plugin.load(\"/usr/lib/origami/origami-liquid.so\")"),
            "{lua}"
        );
        assert!(lua.contains("+origami_browser_video"), "{lua}");
        let disabled = Generator::Glass.render(
            &map(json!({"glass.style": "liquid", "glass.solidVideo": false})),
            &liquid,
        );
        assert!(!disabled.contains("origami_browser_video"));
        assert!(lua.contains("blur_strength = 3.04"), "{lua}");
        assert!(lua.contains("blur_iterations = 3"), "{lua}");
        assert!(lua.contains("refraction_strength = 0.25"), "{lua}");
        assert!(lua.contains("specular_strength = 0.33"), "{lua}");
        assert!(lua.contains("edge_thickness_px = 7.8"), "{lua}");
        assert!(lua.contains("edge_height = 7.4"), "{lua}");
        assert!(lua.contains("lens_distortion = 0.00"), "{lua}");
        assert!(lua.contains("bevel_strength = 0.27"), "{lua}");
        assert!(lua.contains("fresnel_reflection = 0.13"), "{lua}");
        assert!(lua.contains("frost = 0.65"), "{lua}");
        assert!(lua.contains("default_theme = \"dark\""), "{lua}");
        let expected_self = format!(
            "hl.window_rule({{ name = \"origami-self-glass\", match = {{ class = \"{}\" }}, opacity = \"1.0 override 1.0 override\" }})",
            self_glass_class()
        );
        assert!(lua.contains(&expected_self), "{lua}");
        assert!(
            lua.contains("liquid.layer(\"omarchy-bar\", { mask_mode = \"contour\", live_resample = true, popups = { enabled = true, mask_mode = \"contour\" } })"),
            "{lua}"
        );
        assert!(
            lua.contains("liquid.layer(\"origami-bar\", { mask_mode = \"contour\", live_resample = true })"),
            "{lua}"
        );
        let tuned = Generator::Glass.render(
            &map(json!({
                "glass.style": "liquid",
                "glass.blur": 6,
                "glass.refraction": 40,
                "glass.highlights": 0,
                "glass.dispersion": 20,
                "glass.depth": 20,
                "glass.adaptiveFrost": false
            })),
            &Found {
                liquid: liquid.liquid.clone(),
                light_theme: true,
            },
        );
        assert!(tuned.contains("blur_strength = 1.64"), "{tuned}");
        assert!(tuned.contains("blur_iterations = 2"), "{tuned}");
        assert!(tuned.contains("refraction_strength = 0.22"), "{tuned}");
        assert!(tuned.contains("specular_strength = 0.00"), "{tuned}");
        assert!(tuned.contains("chromatic_aberration = 0.09"), "{tuned}");
        assert!(tuned.contains("edge_thickness_px = 13.0"), "{tuned}");
        assert!(tuned.contains("frost = 0.00"), "{tuned}");
        assert!(tuned.contains("default_theme = \"light\""), "{tuned}");
        // Paused glass emits no rules.
        let paused = Generator::Glass.render(
            &map(json!({"glass.enabled": false, "glass.style": "liquid"})),
            &liquid,
        );
        assert!(!asks_for_liquid(&paused), "{paused}");
        assert!(!paused.contains("hl.window_rule"), "{paused}");
        // Liquid replaces Hyprland's blur, so none is asked for.
        assert!(!lua.contains("hl.config"), "{lua}");
        assert!(!lua.contains("hl.layer_rule"), "{lua}");
        assert!(asks_for_liquid(&lua));

        // Without the plugin, liquid is a bright frost and loads nothing.
        let lua =
            Generator::Glass.render(&map(json!({"glass.style": "liquid"})), &Found::default());
        assert!(!asks_for_liquid(&lua));
        assert!(lua.contains("vibrancy = 0.5,"), "{lua}");

        // A path that could break out of the string is never written.
        let odd = Found {
            liquid: Some(PathBuf::from("/tmp/x\");os.execute(\"y.so")),
            light_theme: false,
        };
        let lua = Generator::Glass.render(&map(json!({"glass.style": "liquid"})), &odd);
        assert!(!asks_for_liquid(&lua), "{lua}");

        // Frosted never loads it.
        let lua = Generator::Glass.render(&map(json!({})), &liquid);
        assert!(!asks_for_liquid(&lua));
    }

    #[test]
    fn live_glass_uses_the_same_bounded_optics_without_loading_plugins() {
        let s = map(serde_json::json!({"glass.style":"liquid"}));
        for key in [
            "glass.blur",
            "glass.refraction",
            "glass.highlights",
            "glass.dispersion",
            "glass.depth",
            "glass.tint",
            "glass.opacity",
        ] {
            let sample = glass_preview(s.clone(), key, 999, false).unwrap();
            assert_eq!(sample, glass_preview(s.clone(), key, 100, false).unwrap());
            assert!(!sample.contains("plugin.load") && !sample.contains("liquid.layer"));
        }
        assert!(glass_preview(s, "glass.enabled", 1, false).is_none());
        assert!(glass_preview(Map::new(), "glass.blur", 2, false).is_none());
    }

    #[test]
    fn fingerprints_follow_contents() {
        assert_eq!(fingerprint("a"), fingerprint("a"));
        assert_ne!(fingerprint("a"), fingerprint("b"));
    }
}

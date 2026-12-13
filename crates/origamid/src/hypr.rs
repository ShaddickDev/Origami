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
}

impl Found {
    pub fn here() -> Found {
        Found {
            liquid: crate::desktop::liquid_plugin(),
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
            Generator::Glass => glass(settings, found.liquid.as_deref()),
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
    format!(
        "{HEAD}-- Frames: gaps, borders and corners from the Frames page.\n\
         hl.config({{\n  general = {{\n    gaps_in = {gaps_in},\n    gaps_out = {gaps_out},\n    border_size = {border},\n  }},\n  \
         decoration = {{\n    rounding = {rounding},\n  }},\n}})\n"
    )
}

fn glass(s: &Map<String, Value>, liquid: Option<&Path>) -> String {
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
        // Real liquid glass, drawn by Origami Liquid: what's behind bends at
        // the edges, splits into colour and catches the light. Hyprland loads
        // it while this file asks for it and unloads it once it stops; the
        // plugin reloads the config when it's up, so its settings apply then.
        let blur = frost as f64 / 8.0;
        let bend = int(s, "glass.refraction", 60, 0, 100) as f64 / 100.0;
        let shine = int(s, "glass.highlights", 80, 0, 100) as f64 / 100.0;
        out += &format!(
            "hl.plugin.load(\"{path}\")\n\
             if hl.plugin.origami_liquid then\n  \
             local liquid = hl.plugin.origami_liquid\n  \
             liquid.config({{\n    blur_strength = {blur:.2},\n    refraction_strength = {bend:.2},\n    chromatic_aberration = 0.5,\n    \
             fresnel_strength = 0.6,\n    specular_strength = {shine:.2},\n    layers = {{ enabled = true, mask_threshold = 0.15 }},\n  }})\n  \
             -- Each shape Origami draws gets its own edge: the island, Spotlight's card.\n  \
             liquid.layer(\"origami-bar\", {{ mask_mode = \"contour\" }})\n  \
             liquid.layer(\"origami-spotlight\", {{ mask_mode = \"contour\" }})\n  \
             liquid.layer(\"origami-flyout\", {{ mask_mode = \"contour\" }})\n\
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
        let a = clarity as f64 / 100.0;
        out += &format!(
            "hl.window_rule({{ name = \"origami-glass\", match = {{ class = \".*\" }}, opacity = \"{a:.2} {a:.2}\" }})\n"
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
            "hl.layer_rule({{\n  name = \"origami-glass-layers\",\n  match = {{ namespace = \"^(origami-bar|origami-spotlight|origami-flyout)$\" }},\n  blur = {blurred},\n  ignore_alpha = 0.3,\n}})\n"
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
        };
        let lua = Generator::Glass.render(
            &map(json!({"glass.style": "liquid", "glass.blur": 16})),
            &liquid,
        );
        assert!(
            lua.contains("hl.plugin.load(\"/usr/lib/origami/origami-liquid.so\")"),
            "{lua}"
        );
        assert!(lua.contains("blur_strength = 2.00"), "{lua}");
        assert!(lua.contains("refraction_strength = 0.60"));
        assert!(lua.contains("specular_strength = 0.80"));
        let tuned = Generator::Glass.render(
            &map(json!({"glass.style":"liquid", "glass.refraction":32, "glass.highlights":0})),
            &liquid,
        );
        assert!(tuned.contains("refraction_strength = 0.32"));
        assert!(tuned.contains("specular_strength = 0.00"));
        assert!(
            lua.contains("liquid.layer(\"origami-bar\", { mask_mode = \"contour\" })"),
            "{lua}"
        );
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
        };
        let lua = Generator::Glass.render(&map(json!({"glass.style": "liquid"})), &odd);
        assert!(!asks_for_liquid(&lua), "{lua}");

        // Frosted never loads it.
        let lua = Generator::Glass.render(&map(json!({})), &liquid);
        assert!(!asks_for_liquid(&lua));
    }

    #[test]
    fn fingerprints_follow_contents() {
        assert_eq!(fingerprint("a"), fingerprint("a"));
        assert_ne!(fingerprint("a"), fingerprint("b"));
    }
}

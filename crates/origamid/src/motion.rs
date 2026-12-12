//! Playing moving wallpapers lightly. Omarchy plays video backgrounds with
//! owe, which pauses by its own config file; Origami writes that file from
//! the Wallpapers page's few choices. A fullscreen app always pauses it, so
//! a moving wallpaper never costs more than a still one then.

use serde_json::{Map, Value};

fn flag(s: &Map<String, Value>, key: &str, default: bool) -> bool {
    s.get(key).and_then(Value::as_bool).unwrap_or(default)
}

/// What owe does on battery: keep playing, hold the frame, or show a still.
pub fn battery(s: &Map<String, Value>) -> &'static str {
    match s.get("motion.battery").and_then(Value::as_str) {
        Some("play") => "play",
        Some("pause") => "pause",
        _ => "poster",
    }
}

/// Process names that pause the wallpaper while they run: plain names only.
fn blocklist(s: &Map<String, Value>) -> Vec<String> {
    s.get("motion.pauseFor")
        .and_then(Value::as_str)
        .unwrap_or_default()
        .split_whitespace()
        .filter(|n| {
            n.len() <= 32
                && n.bytes()
                    .all(|b| b.is_ascii_alphanumeric() || b"-_.".contains(&b))
        })
        .take(40)
        .map(String::from)
        .collect()
}

/// owe's config.toml for these settings.
pub fn owe_config(s: &Map<String, Value>) -> String {
    let covered = flag(s, "motion.pauseCovered", true);
    let battery = battery(s);
    let list = blocklist(s)
        .iter()
        .map(|n| format!("\"{n}\""))
        .collect::<Vec<_>>()
        .join(", ");
    format!(
        "# Written by Origami from its Wallpapers page; turning \"Play moving \
         wallpapers lightly\" off puts back what was here before.\n\n\
         [pause]\n\
         fullscreen = true\n\
         occupied_workspace = {covered}\n\
         battery_poster = {}\n\
         battery_mode = \"{battery}\"\n\
         blocklist = [{list}]\n",
        battery == "poster"
    )
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    #[test]
    fn light_by_default_and_names_are_checked() {
        let none = Map::new();
        let c = owe_config(&none);
        assert!(c.contains("fullscreen = true\noccupied_workspace = true\nbattery_poster = true\nbattery_mode = \"poster\"\nblocklist = []\n"), "{c}");
        let s = json!({"motion.pauseCovered": false, "motion.battery": "play", "motion.pauseFor": "obs steam \"evil\" a]b"});
        let c = owe_config(s.as_object().unwrap());
        assert!(c.contains("occupied_workspace = false"), "{c}");
        assert!(
            c.contains("battery_poster = false\nbattery_mode = \"play\""),
            "{c}"
        );
        assert!(c.contains("blocklist = [\"obs\", \"steam\"]"), "{c}");
    }
}

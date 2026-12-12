//! Bringing an old Omagami setup over to Origami.
//!
//! Omagami kept its settings in ~/.config/omagami (settings.json, and
//! spotlight.json for Spotlight's prefixes). Origami reads them, never writes
//! or deletes them, and sets only what Origami hasn't been told yet, so a
//! choice made in Origami always wins. Retiring Omagami is the user's own
//! step (`omarchy plugin remove`), named in the report.

use std::fs;
use std::path::PathBuf;

use serde_json::{Map, Value};

use crate::ctx::Ctx;
use crate::error::{At, Result};

pub struct Migration {
    ctx: Ctx,
}

fn read(path: &PathBuf) -> Map<String, Value> {
    fs::read(path)
        .ok()
        .and_then(|b| serde_json::from_slice::<Value>(&b).ok())
        .and_then(|v| v.as_object().cloned())
        .unwrap_or_default()
}

fn number(o: &Map<String, Value>, key: &str) -> Option<i64> {
    o.get(key).and_then(Value::as_f64).map(|f| f.round() as i64)
}

/// Origami's settings for an Omagami setup: (key, value, what it was).
pub fn translate(
    settings: &Map<String, Value>,
    spotlight: &Map<String, Value>,
) -> Vec<(String, Value, String)> {
    let mut out = Vec::new();
    let mut put = |k: &str, v: Value, why: String| out.push((k.to_string(), v, why));
    if let Some(on) = settings.get("glass").and_then(Value::as_bool) {
        put(
            "glass.enabled",
            on.into(),
            format!("glass {}", if on { "on" } else { "off" }),
        );
    }
    if let Some(o) = number(settings, "glassOpacity") {
        let v = o.clamp(40, 100);
        put(
            "glass.opacity",
            v.into(),
            format!("glass opacity {o}% → clarity {v}%"),
        );
    }
    if let Some(b) = number(settings, "blurStrength") {
        // Omagami's blur ran 0 to 100; Origami's frost runs 0 to 40.
        let v = (b.clamp(0, 100) * 40 + 50) / 100;
        put("glass.blur", v.into(), format!("blur {b} → frost {v}"));
    }
    if let Some(c) = number(settings, "cornerStrength").filter(|c| *c >= 0) {
        let v = c.clamp(0, 30);
        put("frames.rounding", v.into(), format!("corners {c} px"));
    }
    if let Some(b) = number(settings, "borderStrength").filter(|b| *b >= 0) {
        let v = b.clamp(0, 8);
        put("frames.border", v.into(), format!("borders {b} px"));
    }
    if let Some(prefixes) = spotlight.get("prefixes").and_then(Value::as_object) {
        for source in ["commands", "files", "calc"] {
            if let Some(p) = prefixes.get(source).and_then(Value::as_str) {
                let mut chars = p.chars();
                if let (Some(c), None) = (chars.next(), chars.next()) {
                    if !c.is_alphanumeric() && !c.is_whitespace() && !c.is_control() {
                        put(
                            &format!("spotlight.prefix.{source}"),
                            p.into(),
                            format!("Spotlight's {source} prefix {p}"),
                        );
                    }
                }
            }
        }
    }
    out
}

impl Migration {
    pub fn new(ctx: Ctx) -> Migration {
        Migration { ctx }
    }

    pub fn from_env() -> Result<Migration> {
        Ok(Migration::new(Ctx::from_env()?))
    }

    fn omagami(&self) -> PathBuf {
        self.ctx.home.join(".config/omagami")
    }

    fn done_marker(&self) -> PathBuf {
        self.ctx.state.join("migrated-omagami")
    }

    /// An Omagami setup is there and hasn't been brought over yet.
    pub fn pending(&self) -> bool {
        self.omagami().join("settings.json").is_file() && !self.done_marker().exists()
    }

    /// Brings it over (or, with `dry_run`, says what it would set).
    pub fn run(&self, dry_run: bool) -> Result<Vec<String>> {
        let dir = self.omagami();
        let found = translate(
            &read(&dir.join("settings.json")),
            &read(&dir.join("spotlight.json")),
        );
        let file = self.ctx.config.join("settings.json");
        let mut ours = read(&file);
        let mut report = Vec::new();
        for (key, value, why) in found {
            if ours.contains_key(&key) {
                report.push(format!("kept Origami's own {key} (Omagami had {why})"));
                continue;
            }
            report.push(format!(
                "{}{why}",
                if dry_run {
                    "would bring over "
                } else {
                    "brought over "
                }
            ));
            ours.insert(key, value);
        }
        if report.is_empty() {
            report.push("nothing of Omagami's to bring over".into());
        }
        if !dry_run {
            fs::create_dir_all(&self.ctx.config).at(&self.ctx.config)?;
            let part = file.with_extension("json.part");
            fs::write(&part, serde_json::to_vec_pretty(&Value::Object(ours))?).at(&part)?;
            fs::rename(&part, &file).at(&file)?;
            fs::create_dir_all(&self.ctx.state).at(&self.ctx.state)?;
            fs::write(self.done_marker(), "").at(&self.done_marker())?;
            report.push(
                "Omagami's own files are untouched; retire it with: omarchy plugin remove omagami"
                    .into(),
            );
        }
        Ok(report)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    #[test]
    fn omagami_settings_become_origamis() {
        let s = json!({"glass": true, "glassOpacity": 20, "blurStrength": 50, "cornerStrength": -1, "borderStrength": 3});
        let p = json!({"prefixes": {"commands": ":", "files": "ab", "calc": "=", "emoji": ";"}});
        let got = translate(s.as_object().unwrap(), p.as_object().unwrap());
        let keys: Vec<(&str, &Value)> = got.iter().map(|(k, v, _)| (k.as_str(), v)).collect();
        assert_eq!(
            keys,
            [
                ("glass.enabled", &json!(true)),
                ("glass.opacity", &json!(40)),
                ("glass.blur", &json!(20)),
                ("frames.border", &json!(3)),
                ("spotlight.prefix.commands", &json!(":")),
                ("spotlight.prefix.calc", &json!("=")),
            ]
        );
    }

    #[test]
    fn origamis_own_choices_win_and_omagami_is_left_alone() {
        let dir = tempfile::tempdir().unwrap();
        let ctx = Ctx::for_home(dir.path());
        let old = dir.path().join(".config/omagami");
        fs::create_dir_all(&old).unwrap();
        let before = r#"{"glass": false, "blurStrength": 100}"#;
        fs::write(old.join("settings.json"), before).unwrap();
        fs::create_dir_all(&ctx.config).unwrap();
        fs::write(
            ctx.config.join("settings.json"),
            r#"{"glass.enabled": true}"#,
        )
        .unwrap();
        let m = Migration::new(ctx.clone());
        assert!(m.pending());
        let dry = m.run(true).unwrap();
        assert!(
            dry.iter()
                .any(|l| l.starts_with("would bring over blur 100 → frost 40")),
            "{dry:?}"
        );
        assert!(m.pending());
        let report = m.run(false).unwrap();
        assert!(
            report
                .iter()
                .any(|l| l.starts_with("kept Origami's own glass.enabled")),
            "{report:?}"
        );
        let ours = read(&ctx.config.join("settings.json"));
        assert_eq!(ours.get("glass.enabled"), Some(&json!(true)));
        assert_eq!(ours.get("glass.blur"), Some(&json!(40)));
        assert_eq!(
            fs::read_to_string(old.join("settings.json")).unwrap(),
            before
        );
        assert!(!m.pending());
    }
}

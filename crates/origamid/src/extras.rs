//! The extras around a theme: the monospace font and the icon set (both
//! Omarchy's own commands), a background slideshow and day and night themes
//! (run by `origamid serve`), and profiles that save and load a whole setup.

use std::fs;
use std::path::PathBuf;

use serde::{Deserialize, Serialize};
use serde_json::{Map, Value};

use crate::ctx::Ctx;
use crate::desktop::Desktop;
use crate::error::{fail, At, Error, Result};

/// Options to pick from, and the one in use.
#[derive(Clone, Debug, Default, Serialize, PartialEq)]
pub struct Choice {
    pub options: Vec<String>,
    pub current: Option<String>,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Kind {
    Font,
    Icons,
}

impl Kind {
    pub fn parse(s: &str) -> Result<Kind> {
        match s {
            "font" => Ok(Kind::Font),
            "icons" => Ok(Kind::Icons),
            _ => fail(format!("{s:?}: pick a font or icons")),
        }
    }

    fn word(self) -> &'static str {
        match self {
            Kind::Font => "font",
            Kind::Icons => "icons",
        }
    }
}

pub fn choice(desktop: &Desktop, kind: Kind) -> Result<Choice> {
    let options = desktop.omarchy_lines(&[kind.word(), "list"])?;
    let current = desktop
        .omarchy_lines(&[kind.word(), "current"])
        .ok()
        .and_then(|l| l.into_iter().next())
        .filter(|c| options.contains(c));
    Ok(Choice { options, current })
}

/// Sets the font or icon set, only to one Omarchy lists.
pub fn set(desktop: &Desktop, kind: Kind, name: &str) -> Result<()> {
    if !choice(desktop, kind)?.options.iter().any(|o| o == name) {
        return fail(format!("there is no {} called {name:?}", kind.word()));
    }
    desktop.omarchy_do(&[kind.word(), "set", name])
}

// ---- The schedule ----

/// Minutes between slideshow steps; None when it's off.
pub fn slideshow(s: &Map<String, Value>) -> Option<u64> {
    s.get("wallpapers.slideshow")
        .and_then(Value::as_u64)
        .filter(|m| *m > 0)
        .map(|m| m.clamp(5, 1440))
}

fn minutes(hhmm: &str) -> Option<u32> {
    let (h, m) = hhmm.split_once(':')?;
    let (h, m): (u32, u32) = (h.parse().ok()?, m.parse().ok()?);
    (h < 24 && m < 60).then_some(h * 60 + m)
}

/// "day" or "night" at `now` (minutes since midnight), when day and night
/// themes are on.
pub fn period(s: &Map<String, Value>, now: u32) -> Option<&'static str> {
    if !s
        .get("themes.timeOfDay")
        .and_then(Value::as_bool)
        .unwrap_or(false)
    {
        return None;
    }
    let text = |k: &str, d: &'static str| s.get(k).and_then(Value::as_str).unwrap_or(d).to_string();
    let day = minutes(&text("themes.dayStarts", "07:00"))?;
    let night = minutes(&text("themes.nightStarts", "19:00"))?;
    let is_day = if day <= night {
        now >= day && now < night
    } else {
        now >= day || now < night
    };
    Some(if is_day { "day" } else { "night" })
}

/// The theme for a period, as set on the Themes page.
pub fn theme_for(s: &Map<String, Value>, period: &str) -> Option<String> {
    s.get(&format!("themes.{period}"))
        .and_then(Value::as_str)
        .filter(|t| !t.is_empty())
        .map(String::from)
}

#[derive(Default, Serialize, Deserialize)]
struct Schedule {
    #[serde(default)]
    period: Option<String>,
}

fn settings(ctx: &Ctx) -> Map<String, Value> {
    fs::read(ctx.config.join("settings.json"))
        .ok()
        .and_then(|b| serde_json::from_slice(&b).ok())
        .unwrap_or_default()
}

fn now_minutes() -> u32 {
    // Local time through `date`, which knows the time zone.
    std::process::Command::new("date")
        .arg("+%H:%M")
        .output()
        .ok()
        .and_then(|o| minutes(String::from_utf8_lossy(&o.stdout).trim()))
        .unwrap_or(12 * 60)
}

/// One look at the schedule: puts on the day or night theme when the period
/// has turned (so a theme picked by hand stays until the next turn), and
/// returns the period now.
pub fn tick(ctx: &Ctx, desktop: &Desktop, now: u32) -> Option<&'static str> {
    let s = settings(ctx);
    let file = ctx.state.join("schedule.json");
    let Some(p) = period(&s, now) else {
        let _ = fs::remove_file(&file);
        return None;
    };
    let mut saved: Schedule = fs::read(&file)
        .ok()
        .and_then(|b| serde_json::from_slice(&b).ok())
        .unwrap_or_default();
    if saved.period.as_deref() != Some(p) {
        if let Some(theme) = theme_for(&s, p) {
            let applied = if desktop.current_theme().as_deref() == Some(&theme) {
                true
            } else if let Err(e) = desktop.set_theme(&theme) {
                eprintln!("origamid: the {p} theme: {e}");
                false
            } else {
                true
            };
            if applied {
                saved.period = Some(p.to_string());
                let _ = fs::create_dir_all(&ctx.state);
                let _ = fs::write(&file, serde_json::to_vec(&saved).unwrap_or_default());
            }
        }
    }
    Some(p)
}

// Only advance through files recognised by the wallpaper store. Library
// metadata is never interpreted as a filesystem path.
fn next_slide(ctx: &Ctx, desktop: &Desktop, source: &str) -> Result<()> {
    if !matches!(source, "library" | "favourites") {
        desktop.next_background();
        return Ok(());
    }
    let meta: Value = fs::read(ctx.config.join("wallpaper-library.json"))
        .ok()
        .and_then(|b| serde_json::from_slice(&b).ok())
        .unwrap_or_default();
    let walls = crate::wallpapers::Wallpapers::new(ctx.clone(), desktop.clone());
    let slides: Vec<_> = walls
        .saved()
        .into_iter()
        .filter(|wall| {
            let name = wall.file.file_name().and_then(|n| n.to_str()).unwrap_or("");
            let ext = wall.file.extension().and_then(|n| n.to_str()).unwrap_or("");
            matches!(ext, "jpg" | "jpeg" | "png" | "webp")
                && (source == "library" || meta[name]["favourite"].as_bool() == Some(true))
        })
        .collect();
    if !slides.is_empty() {
        let next = slides
            .iter()
            .position(|w| w.current)
            .map_or(0, |i| (i + 1) % slides.len());
        if !slides[next].current {
            walls.use_saved(&slides[next].file)?;
        }
    }
    Ok(())
}

/// Runs the slideshow and the day and night themes, for `origamid serve`.
pub fn run(ctx: Ctx, desktop: Desktop) {
    let mut since_step = 0u64;
    loop {
        std::thread::sleep(std::time::Duration::from_secs(60));
        tick(&ctx, &desktop, now_minutes());
        let config = settings(&ctx);
        match slideshow(&config) {
            Some(every) => {
                since_step += 1;
                if since_step >= every {
                    since_step = 0;
                    let source = config
                        .get("wallpapers.source")
                        .and_then(Value::as_str)
                        .unwrap_or("theme");
                    if let Err(e) = next_slide(&ctx, &desktop, source) {
                        eprintln!("origamid: slideshow: {e}");
                    }
                }
            }
            None => since_step = 0,
        }
    }
}

// ---- Profiles ----

/// A whole setup, saved to load again later or on another machine.
#[derive(Clone, Debug, Default, Serialize, Deserialize, PartialEq)]
pub struct Profile {
    pub name: String,
    #[serde(default)]
    pub settings: Map<String, Value>,
    #[serde(default)]
    pub modules: Vec<String>,
    #[serde(default)]
    pub theme: Option<String>,
    #[serde(default)]
    pub font: Option<String>,
    #[serde(default)]
    pub icons: Option<String>,
}

pub fn slug(name: &str) -> Option<String> {
    let s: String = name
        .trim()
        .to_lowercase()
        .chars()
        .map(|c| if c.is_ascii_alphanumeric() { c } else { '-' })
        .collect();
    let s = s
        .split('-')
        .filter(|p| !p.is_empty())
        .collect::<Vec<_>>()
        .join("-");
    (!s.is_empty() && s.len() <= 48).then_some(s)
}

pub struct Profiles {
    ctx: Ctx,
    desktop: Desktop,
}

impl Profiles {
    pub fn new(ctx: Ctx, desktop: Desktop) -> Profiles {
        Profiles { ctx, desktop }
    }

    pub fn from_env() -> Result<Profiles> {
        Ok(Profiles::new(Ctx::from_env()?, Desktop::from_env()))
    }

    fn dir(&self) -> PathBuf {
        self.ctx.data.join("profiles")
    }

    pub fn list(&self) -> Vec<String> {
        let mut out: Vec<String> = fs::read_dir(self.dir())
            .into_iter()
            .flatten()
            .flatten()
            .filter_map(|e| {
                let b = fs::read(e.path()).ok()?;
                serde_json::from_slice::<Profile>(&b).ok().map(|p| p.name)
            })
            .collect();
        out.sort();
        out
    }

    /// Saves the setup in use now under `name`, replacing one of that name.
    pub fn save(&self, name: &str, modules: Vec<String>) -> Result<PathBuf> {
        let id = slug(name).ok_or_else(|| Error("give the profile a name".into()))?;
        let font = choice(&self.desktop, Kind::Font)
            .ok()
            .and_then(|c| c.current);
        let icons = choice(&self.desktop, Kind::Icons)
            .ok()
            .and_then(|c| c.current);
        let p = Profile {
            name: name
                .trim()
                .chars()
                .filter(|c| !c.is_control())
                .take(48)
                .collect(),
            settings: settings(&self.ctx),
            modules,
            theme: self.desktop.current_theme(),
            font,
            icons,
        };
        fs::create_dir_all(self.dir()).at(&self.dir())?;
        let file = self.dir().join(format!("{id}.json"));
        fs::write(&file, serde_json::to_vec_pretty(&p)?).at(&file)?;
        Ok(file)
    }

    pub fn get(&self, name: &str) -> Result<Profile> {
        let id = slug(name).ok_or_else(|| Error("which profile?".into()))?;
        let file = self.dir().join(format!("{id}.json"));
        let b =
            fs::read(&file).map_err(|_| Error(format!("there's no profile called {name:?}")))?;
        serde_json::from_slice(&b).map_err(|_| Error(format!("the profile {name:?} can't be read")))
    }

    pub fn forget(&self, name: &str) -> Result<()> {
        let id = slug(name).ok_or_else(|| Error("which profile?".into()))?;
        let file = self.dir().join(format!("{id}.json"));
        fs::remove_file(&file).at(&file)
    }

    /// Puts a profile's settings, theme, font and icons on. Its modules are
    /// for the caller to turn on, through the module manager.
    pub fn load(&self, name: &str) -> Result<(Profile, Vec<String>)> {
        let p = self.get(name)?;
        let mut report = Vec::new();
        fs::create_dir_all(&self.ctx.config).at(&self.ctx.config)?;
        let file = self.ctx.config.join("settings.json");
        let part = file.with_extension("json.part");
        fs::write(
            &part,
            serde_json::to_vec_pretty(&Value::Object(p.settings.clone()))?,
        )
        .at(&part)?;
        fs::rename(&part, &file).at(&file)?;
        report.push("put the profile's settings on".into());
        if let Some(t) = &p.theme {
            match self.desktop.set_theme(t) {
                Ok(()) => report.push(format!("put on the theme {t}")),
                Err(e) => report.push(format!("note: the theme {t}: {e}")),
            }
        }
        for (kind, v) in [(Kind::Font, &p.font), (Kind::Icons, &p.icons)] {
            if let Some(v) = v {
                match set(&self.desktop, kind, v) {
                    Ok(()) => report.push(format!("set the {} to {v}", kind.word())),
                    Err(e) => report.push(format!("note: {e}")),
                }
            }
        }
        Ok((p, report))
    }
}

/// The modules on now, for a profile.
pub fn modules_on(o: &crate::module::Origami) -> Vec<String> {
    o.modules()
        .iter()
        .filter(|m| m.enabled)
        .map(|m| m.id.clone())
        .collect()
}

/// Turns on exactly a profile's modules (that Origami ships), and the rest off.
pub fn apply_modules(o: &mut crate::module::Origami, wanted: &[String]) -> Result<Vec<String>> {
    let mut report = Vec::new();
    let installed: Vec<(String, bool)> = o
        .modules()
        .iter()
        .map(|m| (m.id.clone(), m.enabled))
        .collect();
    for (id, enabled) in &installed {
        if *enabled && !wanted.contains(id) {
            report.extend(o.disable(id, false)?);
        }
    }
    for id in wanted {
        match installed.iter().find(|(i, _)| i == id) {
            Some((_, true)) => {}
            Some((_, false)) => report.extend(o.enable(id)?),
            None => match o.add(id) {
                Ok(r) => report.extend(r),
                Err(e) => report.push(format!("note: {id}: {e}")),
            },
        }
    }
    report.extend(o.sync(None)?);
    Ok(report)
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    fn s(v: Value) -> Map<String, Value> {
        v.as_object().unwrap().clone()
    }

    #[test]
    fn day_and_night_turn_at_their_times() {
        let on = s(
            json!({"themes.timeOfDay": true, "themes.dayStarts": "06:30", "themes.nightStarts": "20:00"}),
        );
        assert_eq!(period(&on, 6 * 60 + 29), Some("night"));
        assert_eq!(period(&on, 6 * 60 + 30), Some("day"));
        assert_eq!(period(&on, 20 * 60), Some("night"));
        // Night owls: day can start after night does.
        let owl = s(
            json!({"themes.timeOfDay": true, "themes.dayStarts": "22:00", "themes.nightStarts": "10:00"}),
        );
        assert_eq!(period(&owl, 23 * 60), Some("day"));
        assert_eq!(period(&owl, 12 * 60), Some("night"));
        assert_eq!(period(&s(json!({})), 600), None);
        let bad = s(json!({"themes.timeOfDay": true, "themes.dayStarts": "25:00"}));
        assert_eq!(period(&bad, 600), None);
    }

    #[test]
    fn library_rotation_respects_favourites_and_skips_videos() {
        use std::os::unix::fs::{symlink, PermissionsExt};
        let dir = tempfile::tempdir().unwrap();
        let ctx = Ctx::for_home(dir.path());
        let command = dir.path().join("omarchy");
        let log = dir.path().join("picked");
        fs::write(&command, "#!/bin/sh\necho \"$4\" > \"${0%/*}/picked\"\n").unwrap();
        fs::set_permissions(&command, fs::Permissions::from_mode(0o755)).unwrap();
        let desktop = Desktop::at(
            dir.path().into(),
            dir.path().into(),
            Some(command),
            dir.path().join("uptime"),
        );
        let walls = crate::wallpapers::Wallpapers::new(ctx.clone(), desktop.clone());
        let folder = walls.folder();
        let current = dir.path().join(".local/state/omarchy/current");
        for path in [&ctx.config, &current, &folder] {
            fs::create_dir_all(path).unwrap();
        }
        let local = format!("local-{}.png", "a".repeat(64));
        for name in ["pexels-123.mp4", "wallhaven-abc123.jpg", local.as_str()] {
            fs::write(folder.join(name), b"photo").unwrap();
        }
        symlink(
            folder.join("wallhaven-abc123.jpg"),
            current.join("background"),
        )
        .unwrap();
        let metadata = ctx.config.join("wallpaper-library.json");
        fs::write(&metadata, r#"{"pexels-123.mp4":{"favourite":true}}"#).unwrap();
        next_slide(&ctx, &desktop, "favourites").unwrap();
        assert!(!log.exists());
        fs::write(
            &metadata,
            json!({(local.clone()): {"favourite":true}}).to_string(),
        )
        .unwrap();
        next_slide(&ctx, &desktop, "favourites").unwrap();
        assert!(fs::read_to_string(&log).unwrap().trim().ends_with(&local));
        fs::remove_file(&log).unwrap();
        next_slide(&ctx, &desktop, "library").unwrap();
        assert!(fs::read_to_string(&log).unwrap().trim().ends_with(&local));
        assert!(walls.forget("wallhaven-abc123").is_err());
        walls.forget(local.trim_end_matches(".png")).unwrap();
        assert!(!folder.join(local).exists());
    }

    #[test]
    fn slideshows_are_sensible_and_profiles_named_safely() {
        assert_eq!(slideshow(&s(json!({"wallpapers.slideshow": 0}))), None);
        assert_eq!(slideshow(&s(json!({"wallpapers.slideshow": 1}))), Some(5));
        assert_eq!(slideshow(&s(json!({"wallpapers.slideshow": 30}))), Some(30));
        assert_eq!(slug("  Work Desk! "), Some("work-desk".into()));
        assert_eq!(slug("../.."), None);
    }

    #[test]
    fn the_turn_puts_the_theme_on_once() {
        let dir = tempfile::tempdir().unwrap();
        let ctx = Ctx::for_home(dir.path());
        fs::create_dir_all(&ctx.config).unwrap();
        // With no theme chosen yet, the period isn't latched (so picking one
        // later takes effect at once).
        fs::write(
            ctx.config.join("settings.json"),
            r#"{"themes.timeOfDay": true, "themes.day": "", "themes.night": ""}"#,
        )
        .unwrap();
        let desktop = Desktop::at(
            dir.path().into(),
            dir.path().into(),
            None,
            dir.path().join("uptime"),
        );
        assert_eq!(tick(&ctx, &desktop, 8 * 60), Some("day"));
        assert!(!ctx.state.join("schedule.json").exists());

        // Once a theme is chosen and matches (or applies), the period latches.
        let cur = dir.path().join(".local/state/omarchy/current");
        fs::create_dir_all(&cur).unwrap();
        fs::write(cur.join("theme.name"), "tokyo-night\n").unwrap();
        fs::write(
            ctx.config.join("settings.json"),
            r#"{"themes.timeOfDay": true, "themes.day": "tokyo-night", "themes.night": ""}"#,
        )
        .unwrap();
        assert_eq!(tick(&ctx, &desktop, 8 * 60), Some("day"));
        let saved = fs::read_to_string(ctx.state.join("schedule.json")).unwrap();
        assert!(saved.contains("day"), "{saved}");
        assert_eq!(tick(&ctx, &desktop, 21 * 60), Some("night"));
    }
}

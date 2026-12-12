//! Themes folded from a wallpaper collection: a Wallhaven collection of the
//! user's, or the wallpapers Origami has downloaded, become an ordinary
//! Omarchy theme in ~/.config/omarchy/themes. Its backgrounds are copies of
//! the pictures (so it stands on its own), and its colours are Matugen's
//! palette from the first picture.
//!
//! Origami remembers the themes it made. Removing Origami deletes them,
//! after putting back the theme from before if one is in use, unless the
//! user keeps them (`--keep-themes`), when they stay as their own.

use std::fs;
use std::path::PathBuf;

use serde::{Deserialize, Serialize};

use crate::colors::Colors;
use crate::ctx::Ctx;
use crate::desktop::Desktop;
use crate::error::{fail, At, Error, Result};
use crate::wallpapers::Wallpapers;

/// The most pictures one theme takes.
const MOST: usize = 36;

/// Where a theme's pictures come from.
#[derive(Clone, Debug, PartialEq)]
pub enum Source {
    /// One of the user's Wallhaven collections, by id, with its name.
    Collection(u64, String),
    /// The wallpapers Origami has downloaded.
    Downloaded,
}

impl Source {
    /// "collection:<id>:<label>" or "downloaded".
    pub fn parse(s: &str) -> Result<Source> {
        if s == "downloaded" {
            return Ok(Source::Downloaded);
        }
        let mut parts = s.splitn(3, ':');
        match (
            parts.next(),
            parts.next().and_then(|i| i.parse().ok()),
            parts.next(),
        ) {
            (Some("collection"), Some(id), Some(label)) => {
                Ok(Source::Collection(id, label.to_string()))
            }
            _ => fail(format!(
                "{s:?}: a theme is made from collection:<id>:<name> or downloaded"
            )),
        }
    }
}

#[derive(Clone, Debug, Default, Serialize, Deserialize, PartialEq)]
pub struct Made {
    pub id: String,
    /// The theme in use when this one was put on, to go back to.
    #[serde(default)]
    pub before: Option<String>,
}

#[derive(Default, Serialize, Deserialize)]
struct Register {
    #[serde(default)]
    themes: Vec<Made>,
}

pub struct MadeThemes {
    ctx: Ctx,
    desktop: Desktop,
}

/// "Calm Nights!" → "calm-nights".
pub fn slug(label: &str) -> String {
    let mut out = String::new();
    for c in label.chars().flat_map(char::to_lowercase) {
        if c.is_ascii_alphanumeric() {
            out.push(c);
        } else if !out.ends_with('-') && !out.is_empty() {
            out.push('-');
        }
    }
    let out = out
        .trim_end_matches('-')
        .chars()
        .take(40)
        .collect::<String>();
    if out.is_empty() {
        "collection".into()
    } else {
        out
    }
}

impl MadeThemes {
    pub fn new(ctx: Ctx, desktop: Desktop) -> MadeThemes {
        MadeThemes { ctx, desktop }
    }

    pub fn from_env() -> Result<MadeThemes> {
        let ctx = Ctx::from_env()?;
        let desktop = Desktop::from_env().with_home(ctx.home.clone());
        Ok(MadeThemes::new(ctx, desktop))
    }

    fn register_file(&self) -> PathBuf {
        self.ctx.state.join("made-themes.json")
    }

    fn load(&self) -> Register {
        fs::read(self.register_file())
            .ok()
            .and_then(|b| serde_json::from_slice(&b).ok())
            .unwrap_or_default()
    }

    fn save(&self, r: &Register) -> Result<()> {
        fs::create_dir_all(&self.ctx.state).at(&self.ctx.state)?;
        fs::write(self.register_file(), serde_json::to_vec_pretty(r)?).at(&self.register_file())
    }

    pub fn list(&self) -> Vec<Made> {
        self.load().themes
    }

    /// Makes a theme from a source and returns its id. With `put_on`, it's
    /// put on too.
    pub fn make(&self, source: &Source, put_on: bool) -> Result<String> {
        let walls = Wallpapers::new(self.ctx.clone(), self.desktop.clone());
        let (label, pictures) = match source {
            Source::Downloaded => {
                let files: Vec<PathBuf> = walls
                    .saved()
                    .into_iter()
                    .map(|s| s.file)
                    .filter(|p| {
                        p.extension()
                            .and_then(|e| e.to_str())
                            .is_some_and(|e| {
                                matches!(
                                    e.to_ascii_lowercase().as_str(),
                                    "jpg" | "jpeg" | "png" | "webp"
                                )
                            })
                    })
                    .take(MOST)
                    .collect();
                ("downloads".to_string(), files)
            }
            Source::Collection(id, label) => {
                let mut files = Vec::new();
                let mut page = 1;
                loop {
                    let p = walls.collection(*id, page)?;
                    for w in &p.wallpapers {
                        if files.len() >= MOST {
                            break;
                        }
                        files.push(match &w.saved {
                            Some(f) => f.clone(),
                            None => walls.download(&w.id)?,
                        });
                    }
                    if files.len() >= MOST || page >= p.last_page {
                        break;
                    }
                    page += 1;
                }
                (label.clone(), files)
            }
        };
        if pictures.is_empty() {
            return fail("there are no pictures to make a theme from");
        }
        let light = self.desktop.current_theme_light();
        let palette =
            Colors::new(self.ctx.clone(), self.desktop.clone()).palette(&pictures[0], light)?;

        // A free folder name: wallhaven-calm, then wallhaven-calm-2…
        let themes = self.desktop.user_themes();
        let mut reg = self.load();
        let base = format!("wallhaven-{}", slug(&label));
        let mut id = base.clone();
        let mut n = 2;
        while themes.join(&id).exists() && !reg.themes.iter().any(|m| m.id == id) {
            id = format!("{base}-{n}");
            n += 1;
        }
        let dir = themes.join(&id);
        let backgrounds = dir.join("backgrounds");
        let _ = fs::remove_dir_all(&backgrounds);
        fs::create_dir_all(&backgrounds).at(&backgrounds)?;
        for (i, p) in pictures.iter().enumerate() {
            let name = p
                .file_name()
                .ok_or_else(|| Error("a picture has no name".into()))?;
            // Numbered, so Omarchy cycles them in the collection's order.
            let to = backgrounds.join(format!("{:02}-{}", i + 1, name.to_string_lossy()));
            fs::copy(p, &to).at(&to)?;
        }
        let safe_label: String = label
            .chars()
            .filter(|c| !c.is_control())
            .take(120)
            .collect();
        let mut text = format!(
            "# Made by Origami from {}, with Matugen.\n",
            if label == "downloads" {
                "your downloaded wallpapers".to_string()
            } else {
                format!("the Wallhaven collection {safe_label}")
            }
        );
        for (k, v) in &palette {
            text.push_str(&format!("{k} = \"{v}\"\n"));
        }
        fs::write(dir.join("colors.toml"), text).at(&dir)?;
        if !reg.themes.iter().any(|m| m.id == id) {
            reg.themes.push(Made {
                id: id.clone(),
                before: None,
            });
        }
        if put_on {
            let before = self
                .desktop
                .current_theme()
                .filter(|t| !reg.themes.iter().any(|m| &m.id == t));
            if let Some(m) = reg.themes.iter_mut().find(|m| m.id == id) {
                if m.before.is_none() {
                    m.before = before;
                }
            }
            self.save(&reg)?;
            self.desktop.set_theme(&id)?;
        } else {
            self.save(&reg)?;
        }
        Ok(id)
    }

    /// Deletes a made theme (not while it's in use).
    pub fn forget(&self, id: &str) -> Result<()> {
        let mut reg = self.load();
        if !reg.themes.iter().any(|m| m.id == id) {
            return fail(format!("{id} isn't a theme Origami made"));
        }
        if self.desktop.current_theme().as_deref() == Some(id) {
            return fail("that's the theme in use: put on another first");
        }
        let dir = self.desktop.user_themes().join(id);
        if dir.exists() {
            fs::remove_dir_all(&dir).at(&dir)?;
        }
        reg.themes.retain(|m| m.id != id);
        self.save(&reg)
    }

    /// Before uninstalling: made themes go (back to the theme from before if
    /// one is in use), unless kept.
    pub fn leave(&self, keep: bool) -> Result<Vec<String>> {
        let reg = self.load();
        let mut report = Vec::new();
        if reg.themes.is_empty() {
            return Ok(report);
        }
        if keep {
            let names: Vec<&str> = reg.themes.iter().map(|m| m.id.as_str()).collect();
            report.push(format!("kept the themes {}", names.join(", ")));
            return Ok(report);
        }
        let current = self.desktop.current_theme();
        if let Some(m) = reg.themes.iter().find(|m| Some(&m.id) == current.as_ref()) {
            let back = m.before.clone().unwrap_or_else(|| "tokyo-night".into());
            self.desktop.set_theme(&back)?;
            report.push(format!("back to the theme {back}"));
        }
        for m in &reg.themes {
            let dir = self.desktop.user_themes().join(&m.id);
            if dir.exists() {
                fs::remove_dir_all(&dir).at(&dir)?;
                report.push(format!("deleted the theme {}", m.id));
            }
        }
        Ok(report)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn names_become_folder_names() {
        assert_eq!(slug("Calm Nights!"), "calm-nights");
        assert_eq!(slug("  ✨ "), "collection");
        assert_eq!(
            Source::parse("collection:7:Calm").unwrap(),
            Source::Collection(7, "Calm".into())
        );
        assert_eq!(Source::parse("downloaded").unwrap(), Source::Downloaded);
        assert!(Source::parse("collection:x:y").is_err());
    }
}

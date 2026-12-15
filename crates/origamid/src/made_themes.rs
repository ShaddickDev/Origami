//! Themes folded from a wallpaper collection: a Wallhaven collection of the
//! user's, or the wallpapers Origami has downloaded, become an ordinary
//! Omarchy theme in ~/.config/omarchy/themes. Its backgrounds are copies of
//! the pictures (so it stands on its own), and its colours are Matugen's
//! palette from the first picture.
//!
//! Origami remembers the themes it made. Removing Origami deletes them,
//! after putting back the theme from before if one is in use, unless the
//! user keeps them (`--keep-themes`), when they stay as their own.

use std::collections::BTreeMap;
use std::fs;
use std::path::{Path, PathBuf};

use serde::{Deserialize, Serialize};

use crate::colors::Colors;
use crate::ctx::Ctx;
use crate::desktop::{valid_id, Desktop};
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

#[derive(Clone, Debug, Default, Serialize, Deserialize, PartialEq)]
pub struct ThemeDraft {
    pub id: String,
    pub name: String,
    pub light: bool,
    pub editable: bool,
    pub colors: BTreeMap<String, String>,
    pub backgrounds: Vec<String>,
}

#[derive(Clone, Debug, Default, Serialize, Deserialize)]
pub struct CustomThemeSpec {
    pub name: String,
    #[serde(default)]
    pub id: Option<String>,
    #[serde(default)]
    pub light: bool,
    #[serde(default)]
    pub colors: BTreeMap<String, String>,
    #[serde(default)]
    pub backgrounds: Vec<String>,
    #[serde(default)]
    pub apply: bool,
}

fn valid_hex(s: &str) -> bool {
    s.len() == 7 && s.starts_with('#') && s[1..].bytes().all(|b| b.is_ascii_hexdigit())
}

/// Copy before swapping so source files may be inside the theme being edited.
/// A failed copy leaves the previous wallpaper collection intact.
fn replace_backgrounds(dir: &Path, pictures: &[PathBuf]) -> Result<()> {
    use rustix::fs::{renameat_with, RenameFlags, CWD};

    let dest = dir.join("backgrounds");
    let flags = if dest.is_symlink() || (dest.exists() && !dest.is_dir()) {
        return fail("Cannot replace linked or non-directory backgrounds.");
    } else if dest.exists() {
        RenameFlags::EXCHANGE
    } else {
        RenameFlags::NOREPLACE
    };
    let stage = dir.join(format!(".origami-backgrounds-{}", std::process::id()));
    fs::create_dir(&stage).at(&stage)?;
    let result = (|| {
        for (i, picture) in pictures.iter().enumerate() {
            if !picture.is_file() {
                return fail(format!("Wallpaper unavailable: {}", picture.display()));
            }
            let name = picture
                .file_name()
                .ok_or_else(|| Error("Missing filename".into()))?
                .to_string_lossy();
            let name = match name.as_bytes() {
                [b'0'..=b'9', b'0'..=b'9', b'-', _, ..] => &name[3..],
                _ => &name,
            };
            let target = stage.join(format!("{:02}-{name}", i + 1));
            fs::copy(picture, &target).at(&target)?;
        }
        renameat_with(CWD, &stage, CWD, &dest, flags)
            .map_err(|e| Error(format!("Cannot replace backgrounds: {e}")))
    })();
    // After an exchange the stage contains the old collection.
    if let Err(e) = fs::remove_dir_all(&stage) {
        if e.kind() != std::io::ErrorKind::NotFound {
            eprintln!("origamid: cannot clear {}: {e}", stage.display());
        }
    }
    result
}

fn write_colors_toml(
    dir: &Path,
    name: &str,
    colors: &BTreeMap<String, String>,
    light: bool,
) -> Result<()> {
    let complete = crate::colors::complete_palette(colors, light);
    let safe_name: String = name.chars().filter(|c| !c.is_control()).take(120).collect();
    let mut out = format!("# {safe_name} — created with Origami Theme Studio.\n");
    for (k, v) in &complete {
        out.push_str(&format!("{k} = \"{v}\"\n"));
    }
    crate::fsx::write_atomic(&dir.join("colors.toml"), out.as_bytes(), 0o644)?;
    let light_flag = dir.join("light.mode");
    if light {
        crate::fsx::write_atomic(&light_flag, b"", 0o644)?;
    } else {
        crate::fsx::remove_file_opt(&light_flag)?;
    }
    Ok(())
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
        let bytes = serde_json::to_vec_pretty(r)?;
        crate::fsx::write_atomic(&self.register_file(), &bytes, 0o600)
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
                        p.extension().and_then(|e| e.to_str()).is_some_and(|e| {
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
        let colors = Colors::new(self.ctx.clone(), self.desktop.clone());
        let _ = colors.ensure_matugen()?;
        let palette = colors.palette(&pictures[0], light)?;

        // A free folder name: wallhaven-calm, then wallhaven-calm-2…
        let lock = self.desktop.lock_themes()?;
        let themes = self.desktop.user_themes();
        let mut reg = self.load();
        let base = format!("wallhaven-{}", slug(&label));
        let mut id = base.clone();
        let mut n = 2;
        while self.desktop.archive_dir().join(&id).exists()
            || themes.join(&id).is_symlink()
            || (self.desktop.theme_dir(&id).is_some() && !reg.themes.iter().any(|m| m.id == id))
        {
            id = format!("{base}-{n}");
            n += 1;
        }
        let dir = themes.join(&id);
        fs::create_dir_all(&dir).at(&dir)?;
        replace_backgrounds(&dir, &pictures)?;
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
        crate::fsx::write_atomic(&dir.join("colors.toml"), text.as_bytes(), 0o644)?;
        if !reg.themes.iter().any(|m| m.id == id) {
            reg.themes.push(Made {
                id: id.clone(),
                before: None,
            });
        }
        let light_flag = dir.join("light.mode");
        if light {
            crate::fsx::write_atomic(&light_flag, b"", 0o644)?;
        } else {
            crate::fsx::remove_file_opt(&light_flag)?;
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
            self.desktop.apply_theme(&id, &lock)?;
        } else {
            self.save(&reg)?;
        }
        Ok(id)
    }

    /// Creates a new Omarchy theme from an explicit list of user-selected
    /// downloaded/saved wallpapers (e.g. Ctrl+clicked in Library). Automatically
    /// installs Matugen when missing (tracked for safe removal), extracts the
    /// palette from the first selected image, copies every selected wallpaper
    /// into `backgrounds/`, and registers the theme for safe removal.
    pub fn make_from_files(
        &self,
        name: &str,
        files: &[PathBuf],
        light: bool,
        put_on: bool,
    ) -> Result<String> {
        let pictures: Vec<PathBuf> = files
            .iter()
            .filter(|p| p.is_file())
            .filter(|p| {
                p.extension().and_then(|e| e.to_str()).is_some_and(|e| {
                    matches!(
                        e.to_ascii_lowercase().as_str(),
                        "jpg" | "jpeg" | "png" | "webp" | "avif"
                    )
                })
            })
            .take(MOST)
            .cloned()
            .collect();
        if pictures.is_empty() {
            return fail(
                "select at least one still wallpaper image (JPG, PNG or WebP) to create a theme",
            );
        }
        let colors = Colors::new(self.ctx.clone(), self.desktop.clone());
        let _ = colors.ensure_matugen()?;
        let palette = colors.palette(&pictures[0], light)?;

        let clean_name = name.trim();
        let display_name = if clean_name.is_empty() {
            "Selected Wallpapers"
        } else {
            clean_name
        };
        let lock = self.desktop.lock_themes()?;
        let themes = self.desktop.user_themes();
        let mut reg = self.load();
        let base = slug(display_name);
        let mut id = base.clone();
        let mut n = 2;
        while self.desktop.archive_dir().join(&id).exists()
            || themes.join(&id).is_symlink()
            || (self.desktop.theme_dir(&id).is_some() && !reg.themes.iter().any(|m| m.id == id))
        {
            id = format!("{base}-{n}");
            n += 1;
        }
        let dir = themes.join(&id);
        fs::create_dir_all(&dir).at(&dir)?;
        replace_backgrounds(&dir, &pictures)?;
        write_colors_toml(&dir, display_name, &palette, light)?;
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
            self.desktop.apply_theme(&id, &lock)?;
        } else {
            self.save(&reg)?;
        }
        Ok(id)
    }

    /// Reads any installed or user theme into a full editable ThemeDraft.
    pub fn read_theme(&self, id: &str) -> Result<ThemeDraft> {
        if !valid_id(id) {
            return fail(format!("{id:?} is not a valid theme id"));
        }
        let theme = self
            .desktop
            .theme(id, None)
            .ok_or_else(|| Error(format!("theme {id} not found")))?;
        let colors = crate::colors::complete_palette(&theme.colors, theme.light);
        let backgrounds: Vec<String> = self
            .desktop
            .theme_backgrounds(id)
            .into_iter()
            .map(|p| p.to_string_lossy().to_string())
            .collect();
        Ok(ThemeDraft {
            id: id.to_string(),
            name: theme.name,
            light: theme.light,
            editable: theme.user && !self.desktop.user_themes().join(id).is_symlink(),
            colors,
            backgrounds,
        })
    }

    /// Creates or updates a custom user theme in ~/.config/omarchy/themes/<slug>/.
    pub fn save_custom(&self, spec: &CustomThemeSpec) -> Result<String> {
        let name = spec.name.trim();
        if name.is_empty() {
            return fail("theme name cannot be empty");
        }
        let lock = self.desktop.lock_themes()?;
        let themes = self.desktop.user_themes();
        let id = match spec.id.as_deref().map(str::trim).filter(|s| !s.is_empty()) {
            Some(id)
                if valid_id(id)
                    && fs::symlink_metadata(themes.join(id)).is_ok_and(|m| m.is_dir()) =>
            {
                id.to_string()
            }
            Some(_) => return fail("This theme cannot be edited. Save a copy instead."),
            None => {
                let base = slug(name);
                let mut id = base.clone();
                let mut n = 2;
                while self.desktop.theme_dir(&id).is_some()
                    || themes.join(&id).is_symlink()
                    || self.desktop.archive_dir().join(&id).exists()
                {
                    id = format!("{base}-{n}");
                    n += 1;
                }
                id
            }
        };
        let mut clean_colors = BTreeMap::new();
        for (k, v) in &spec.colors {
            if k == "mode" {
                continue;
            }
            if valid_hex(v)
                && !k.is_empty()
                && k.bytes()
                    .all(|b| b.is_ascii_alphanumeric() || b"_-".contains(&b))
            {
                clean_colors.insert(k.clone(), v.to_ascii_lowercase());
            }
        }
        let dir = self.desktop.user_themes().join(&id);
        fs::create_dir_all(&dir).at(&dir)?;
        let pictures: Vec<_> = spec.backgrounds.iter().map(PathBuf::from).collect();
        // A colour-only edit should never rename, truncate or copy the user's pictures.
        if pictures != self.desktop.theme_backgrounds(&id) {
            if pictures.len() > MOST {
                return fail(format!("Choose up to {MOST} wallpapers."));
            }
            replace_backgrounds(&dir, &pictures)?;
        }
        write_colors_toml(&dir, name, &clean_colors, spec.light)?;
        if spec.apply {
            self.desktop.apply_theme(&id, &lock)?;
        }
        Ok(id)
    }

    /// Forks any installed theme into a new editable user theme under ~/.config/omarchy/themes/.
    pub fn fork_theme(&self, source_id: &str, new_name: &str) -> Result<String> {
        let draft = self.read_theme(source_id)?;
        let label = if new_name.trim().is_empty() {
            format!("{} Custom", draft.name)
        } else {
            new_name.trim().to_string()
        };
        self.save_custom(&CustomThemeSpec {
            name: label,
            id: None,
            light: draft.light,
            colors: draft.colors,
            backgrounds: draft.backgrounds,
            apply: false,
        })
    }

    /// Deletes any user-owned theme in ~/.config/omarchy/themes/<id> (never the active one).
    pub fn delete_user_theme(&self, id: &str) -> Result<()> {
        let _lock = self.desktop.lock_themes()?;
        if !valid_id(id) {
            return fail(format!("{id:?} is not a valid theme id"));
        }
        if self.desktop.current_theme().as_deref() == Some(id) {
            return fail("that's the theme in use: put on another first");
        }
        let dir = self.desktop.user_themes().join(id);
        if dir.is_symlink() || !dir.is_dir() {
            return fail(format!("{id} is not a user theme that can be deleted"));
        }
        fs::remove_dir_all(&dir).at(&dir)?;
        let mut reg = self.load();
        if reg.themes.iter().any(|m| m.id == id) {
            reg.themes.retain(|m| m.id != id);
            let _ = self.save(&reg);
        }
        Ok(())
    }

    /// Extracts a complete Omarchy palette from an image via Matugen (scheme + seed index).
    pub fn extract_palette(
        &self,
        image: &Path,
        light: bool,
        scheme: &str,
        source_index: u8,
    ) -> Result<BTreeMap<String, String>> {
        if !image.is_file() {
            return fail("choose an existing image file first");
        }
        let colors = Colors::new(self.ctx.clone(), self.desktop.clone());
        let _ = colors.ensure_matugen()?;
        colors.palette_with_options(image, light, scheme, source_index)
    }

    /// Deletes a made theme (not while it's in use).
    pub fn forget(&self, id: &str) -> Result<()> {
        let _lock = self.desktop.lock_themes()?;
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
    fn theme_moves_respect_locks_active_theme_and_name_collisions() {
        let tmp = tempfile::tempdir().unwrap();
        let home = tmp.path();
        let d = Desktop::at(home.into(), home.into(), None, home.join("uptime"));
        let made = MadeThemes::new(Ctx::for_home(home), d.clone());
        let spec = CustomThemeSpec {
            name: "Blue".into(),
            ..Default::default()
        };
        assert_eq!(made.save_custom(&spec).unwrap(), "blue");
        let lock = d.lock_themes().unwrap();
        assert!(d.archive_theme("blue", false).is_err());
        assert!(made.delete_user_theme("blue").is_err());
        drop(lock);
        let current = home.join(".local/state/omarchy/current");
        fs::create_dir_all(&current).unwrap();
        fs::write(current.join("theme.name"), "blue").unwrap();
        assert!(d.archive_theme("blue", false).is_err());
        assert!(made.delete_user_theme("blue").is_err());
        fs::write(current.join("theme.name"), "green").unwrap();
        d.archive_theme("blue", false).unwrap();
        assert_eq!(d.themes().unwrap().archived, ["blue"]);
        assert_eq!(made.save_custom(&spec).unwrap(), "blue-2");
        let collision = d.user_themes().join("blue");
        fs::create_dir(&collision).unwrap();
        assert!(d.archive_theme("blue", true).is_err());
        fs::remove_dir(&collision).unwrap();
        d.archive_theme("blue", true).unwrap();
        assert!(made.read_theme("blue").unwrap().editable);
        assert!(d.themes().unwrap().archived.is_empty());
    }

    #[test]
    fn wallpaper_swap_recovers_from_copy_failure_and_reuses_existing_pictures() {
        let tmp = tempfile::tempdir().unwrap();
        let dir = tmp.path();
        fs::create_dir(dir.join("backgrounds")).unwrap();
        let src = dir.join("backgrounds/01-blue.jpg");
        fs::write(&src, "blue").unwrap();
        assert!(replace_backgrounds(dir, &[src.clone(), dir.join("missing.jpg")]).is_err());
        assert_eq!(fs::read_to_string(&src).unwrap(), "blue");
        replace_backgrounds(dir, std::slice::from_ref(&src)).unwrap();
        assert_eq!(fs::read_to_string(&src).unwrap(), "blue");
        replace_backgrounds(dir, &[]).unwrap();
        assert!(!src.exists());
    }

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

//! More places to find themes than the ones Omarchy ships.
//!
//! The catalog of omarchytheme.com (a free, keyless JSON copy of the
//! community's Omarchy themes, rebuilt daily from GitHub) is the default
//! source: it's listed with previews and palettes, and a theme is installed
//! by Omarchy itself (`omarchy theme install <repository>`), exactly as from
//! its own menu. A theme the catalog flags (scripts, anything beyond
//! colours) is installed only once those warnings were shown and accepted.
//!
//! Under Advanced, a base16 scheme (Tinted Theming's format, which most
//! other theme collections also publish) converts into an Omarchy theme,
//! keeping its name, author and where it came from.
//!
//! Themes installed from here are the user's own, like any other: removing
//! Origami leaves them.

use std::collections::BTreeMap;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::time::{Duration, SystemTime};

use serde::{Deserialize, Serialize};
use serde_json::Value;

use crate::ctx::Ctx;
use crate::desktop::Desktop;
use crate::error::{fail, At, Error, Result};
use crate::wallpapers::{base_args, curl, get_from, picture_kind};

const CATALOG: &str = "https://omarchytheme.com/api/v1/themes.json";
const SITE: &str = "omarchytheme.com";
const MAX_CATALOG: u64 = 16 * 1024 * 1024;
const MAX_PREVIEW: u64 = 8 * 1024 * 1024;
/// The catalog changes daily; an hour is the site's own advice.
const FRESH: Duration = Duration::from_secs(60 * 60);
/// Themes a page shows.
pub const PAGE: usize = 24;

#[derive(Clone, Debug, Serialize, Deserialize, PartialEq)]
pub struct CatalogTheme {
    pub slug: String,
    pub name: String,
    pub author: String,
    pub description: String,
    pub repository: String,
    pub stars: u64,
    pub hue: String,
    /// The palette, as Omarchy keys (`background`, `accent`, `color1`…).
    pub colors: BTreeMap<String, String>,
    /// What the theme does beyond colours, to show before installing.
    pub warnings: Vec<String>,
    /// The folder Omarchy installs it as.
    pub id: String,
    /// Installed already.
    pub installed: bool,
    /// The cached preview picture, once fetched.
    pub preview: Option<PathBuf>,
    #[serde(skip)]
    pub(crate) preview_url: String,
}

#[derive(Debug, Serialize, PartialEq)]
pub struct CatalogPage {
    pub themes: Vec<CatalogTheme>,
    pub page: u32,
    pub last_page: u32,
    pub total: usize,
}

/// The folder name Omarchy gives a repository: omarchy-theme-install's rule.
pub fn theme_id(repository: &str) -> Option<String> {
    let base = repository.trim_end_matches('/').rsplit('/').next()?;
    let base = base.strip_suffix(".git").unwrap_or(base);
    let base = base.strip_prefix("omarchy-").unwrap_or(base);
    let base = base.strip_suffix("-theme").unwrap_or(base);
    let id = base.to_ascii_lowercase();
    crate::desktop::valid_id(&id).then_some(id)
}

/// Only plain GitHub repositories are installed: https, an owner and a name.
fn valid_repository(url: &str) -> bool {
    let Some(rest) = url.strip_prefix("https://github.com/") else {
        return false;
    };
    if rest.len() > 256 {
        return false;
    }
    let parts: Vec<&str> = rest.trim_end_matches('/').split('/').collect();
    parts.len() == 2
        && parts.iter().all(|p| {
            !p.is_empty()
                && !p.starts_with('.')
                && !p.starts_with('-')
                && p.bytes()
                    .all(|b| b.is_ascii_alphanumeric() || b"._-".contains(&b))
        })
}

fn valid_slug(s: &str) -> bool {
    !s.is_empty()
        && s.len() <= 80
        && s.bytes()
            .all(|b| b.is_ascii_alphanumeric() || b"-_".contains(&b))
}

fn is_color(v: &str) -> bool {
    v.len() == 7 && v.starts_with('#') && v[1..].bytes().all(|b| b.is_ascii_hexdigit())
}

fn theme_from(v: &Value) -> Option<CatalogTheme> {
    let text = |k: &str| v.get(k).and_then(Value::as_str).unwrap_or("").to_string();
    if v.get("builtin").and_then(Value::as_bool) == Some(true) {
        return None;
    }
    let slug = text("slug");
    let repository = text("repository");
    if !valid_slug(&slug) || !valid_repository(&repository) {
        return None;
    }
    let id = theme_id(&repository)?;
    let colors = v
        .get("colors")
        .and_then(Value::as_object)
        .map(|m| {
            m.iter()
                .filter_map(|(k, c)| Some((k.clone(), c.as_str()?.to_ascii_lowercase())))
                .filter(|(k, c)| is_color(c) && k.len() < 32)
                .collect()
        })
        .unwrap_or_default();
    let preview_url = text("preview_url");
    Some(CatalogTheme {
        name: Some(text("name"))
            .filter(|n| !n.is_empty())
            .unwrap_or_else(|| slug.clone()),
        slug,
        author: text("author"),
        description: text("description").chars().take(280).collect(),
        repository,
        stars: v.get("stars").and_then(Value::as_u64).unwrap_or(0),
        hue: text("primary_hue"),
        colors,
        warnings: v
            .get("security_warnings")
            .and_then(Value::as_array)
            .map(|a| {
                a.iter()
                    .filter_map(|w| Some(w.as_str()?.to_string()))
                    .collect()
            })
            .unwrap_or_default(),
        id,
        installed: false,
        preview: None,
        preview_url: if preview_url.starts_with("https://") {
            preview_url
        } else {
            String::new()
        },
    })
}

pub struct ThemeSources {
    ctx: Ctx,
    desktop: Desktop,
}

impl ThemeSources {
    pub fn new(ctx: Ctx, desktop: Desktop) -> ThemeSources {
        ThemeSources { ctx, desktop }
    }

    pub fn from_env() -> Result<ThemeSources> {
        let ctx = Ctx::from_env()?;
        let desktop = Desktop::from_env().with_home(ctx.home.clone());
        Ok(ThemeSources::new(ctx, desktop))
    }

    fn cache(&self) -> PathBuf {
        self.ctx.cache.join("theme-catalog.json")
    }

    /// Only themes installed by Origami may be removed through the catalog.
    fn register(&self) -> PathBuf {
        self.ctx.state.join("catalog-themes.json")
    }

    fn installed_here(&self) -> Vec<String> {
        fs::read(self.register())
            .ok()
            .and_then(|b| serde_json::from_slice(&b).ok())
            .unwrap_or_default()
    }

    fn remember(&self, ids: &[String]) -> Result<()> {
        fs::create_dir_all(&self.ctx.state).at(&self.ctx.state)?;
        crate::fsx::write_atomic(&self.register(), &serde_json::to_vec_pretty(ids)?, 0o600)
    }

    fn previews(&self) -> PathBuf {
        self.ctx.cache.join("theme-previews")
    }

    /// Every catalog theme, from the cache while it's fresh.
    fn all(&self, refresh: bool) -> Result<Vec<CatalogTheme>> {
        let cache = self.cache();
        let fresh = fs::metadata(&cache)
            .and_then(|m| m.modified())
            .ok()
            .and_then(|t| SystemTime::now().duration_since(t).ok())
            .is_some_and(|age| age < FRESH);
        let body = if fresh && !refresh {
            fs::read(&cache).at(&cache)?
        } else {
            match get_from(SITE, CATALOG, None, MAX_CATALOG) {
                Ok(body) => {
                    fs::create_dir_all(&self.ctx.cache).at(&self.ctx.cache)?;
                    crate::fsx::write_atomic(&cache, &body, 0o600)?;
                    body
                }
                // Offline: an older copy is better than nothing.
                Err(e) => fs::read(&cache).map_err(|_| e)?,
            }
        };
        let v: Value = serde_json::from_slice(&body)
            .map_err(|e| Error(format!("{SITE} sent something unreadable: {e}")))?;
        let mut themes: Vec<CatalogTheme> = v
            .get("themes")
            .and_then(Value::as_array)
            .map(|a| a.iter().filter_map(theme_from).collect())
            .unwrap_or_default();
        themes.sort_by(|a, b| b.stars.cmp(&a.stars).then(a.name.cmp(&b.name)));
        let user = self.desktop.user_themes();
        for t in &mut themes {
            t.installed = user.join(&t.id).is_dir();
        }
        Ok(themes)
    }

    /// One page of the catalog, most stars first, filtered by words in the
    /// name, author or description, and by a colour ("blue").
    pub fn catalog(&self, query: &str, hue: &str, page: u32, refresh: bool) -> Result<CatalogPage> {
        let words: Vec<String> = query.split_whitespace().map(str::to_lowercase).collect();
        let hue = hue.to_lowercase();
        let matching: Vec<CatalogTheme> = self
            .all(refresh)?
            .into_iter()
            .filter(|t| hue.is_empty() || t.hue == hue)
            .filter(|t| {
                let hay =
                    format!("{} {} {} {}", t.name, t.author, t.description, t.slug).to_lowercase();
                words.iter().all(|w| hay.contains(w.as_str()))
            })
            .collect();
        let total = matching.len();
        let last_page = total.div_ceil(PAGE).max(1) as u32;
        let page = page.clamp(1, last_page);
        let mut themes: Vec<CatalogTheme> = matching
            .into_iter()
            .skip((page as usize - 1) * PAGE)
            .take(PAGE)
            .collect();
        self.fetch_previews(&mut themes);
        Ok(CatalogPage {
            themes,
            page,
            last_page,
            total,
        })
    }

    /// Previews not cached yet, side by side in one curl.
    fn fetch_previews(&self, themes: &mut [CatalogTheme]) {
        let dir = self.previews();
        if fs::create_dir_all(&dir).is_err() {
            return;
        }
        let cached = |slug: &str| {
            ["png", "jpg", "webp"]
                .iter()
                .map(|e| dir.join(format!("{slug}.{e}")))
                .find(|p| p.is_file())
        };
        let missing: Vec<&CatalogTheme> = themes
            .iter()
            .filter(|t| !t.preview_url.is_empty() && cached(&t.slug).is_none())
            .collect();
        if !missing.is_empty() {
            if let Ok(curl) = curl() {
                let mut args = base_args(MAX_PREVIEW);
                args.extend(["--parallel".into(), "--parallel-max".into(), "6".into()]);
                for t in &missing {
                    args.extend([
                        t.preview_url.clone(),
                        "--output".into(),
                        dir.join(format!("{}.part", t.slug))
                            .to_string_lossy()
                            .into_owned(),
                    ]);
                }
                let _ = Command::new(curl)
                    .args(&args)
                    .stdin(Stdio::null())
                    .stdout(Stdio::null())
                    .stderr(Stdio::null())
                    .status();
                for t in &missing {
                    let part = dir.join(format!("{}.part", t.slug));
                    match fs::read(&part).ok().as_deref().and_then(picture_kind) {
                        Some(ext) => {
                            let _ = fs::rename(&part, dir.join(format!("{}.{ext}", t.slug)));
                        }
                        None => {
                            let _ = fs::remove_file(&part);
                        }
                    }
                }
            }
        }
        for t in themes.iter_mut() {
            t.preview = cached(&t.slug);
        }
    }

    /// A repository URL has no catalog review. Never treat it like an
    /// unflagged catalog entry, even if the repository name looks familiar.
    fn install_source(&self, input: &str, accepted: bool) -> Result<String> {
        let input = input.trim();
        if valid_repository(input) {
            if !accepted {
                return fail(
                    "unverified themes may run scripts: confirm you trust this repository",
                );
            }
            return Ok(input.to_owned());
        }
        let slug = input
            .strip_prefix("https://omarchytheme.com/themes/")
            .map(|s| s.trim_end_matches('/'))
            .unwrap_or(input);
        if !valid_slug(slug) {
            return fail("expected a theme slug, GitHub repository or omarchytheme.com theme URL");
        }
        let t = self
            .all(false)?
            .into_iter()
            .find(|t| t.slug == slug)
            .ok_or_else(|| Error(format!("{SITE} has no theme {slug:?}")))?;
        if !t.warnings.is_empty() && !accepted {
            return fail(format!(
                "{} does more than set colours ({}): it's installed only once you've seen that",
                t.name,
                t.warnings.join("; ")
            ));
        }
        Ok(t.repository)
    }

    fn check_archive(&self, id: &str) -> Result<()> {
        let archived = self.desktop.archive_dir().join(id);
        if archived.try_exists().at(&archived)? {
            return fail(format!("restore {id} from your archived themes first"));
        }
        Ok(())
    }

    pub fn install(&self, slug: &str, accepted: bool) -> Result<String> {
        let source = self.install_source(slug, accepted)?;
        let source = source.trim_end_matches('/');
        let id = theme_id(source).ok_or_else(|| Error("invalid repository theme name".into()))?;
        let source = source.strip_suffix(".git").unwrap_or(source);
        let _lock = self.desktop.lock_themes()?;
        self.check_archive(&id)?;
        // Omarchy deletes an existing theme before cloning. Recheck under
        // the lock, including broken symlinks and built-in themes.
        let target = self.desktop.user_themes().join(&id);
        if self.desktop.theme_dir(&id).is_some()
            || target.is_symlink()
            || target.try_exists().at(&target)?
        {
            return fail(format!("a theme called {id} is already yours"));
        }
        self.desktop
            .omarchy_theme("install", &format!("{source}.git"))?;
        let mut ours = self.installed_here();
        if !ours.contains(&id) {
            ours.push(id.clone());
            self.remember(&ours)?;
        }
        Ok(id)
    }

    /// Removes a theme installed from the catalog (never one in use).
    pub fn remove(&self, slug: &str) -> Result<()> {
        let t = self
            .all(false)?
            .into_iter()
            .find(|t| t.slug == slug)
            .ok_or_else(|| Error(format!("{slug:?} isn't installed from {SITE}")))?;
        let _lock = self.desktop.lock_themes()?;
        let target = self.desktop.user_themes().join(&t.id);
        if !target.is_dir() || target.is_symlink() {
            return fail(format!("{slug:?} isn't installed from {SITE}"));
        }
        let mut ours = self.installed_here();
        if !ours.contains(&t.id) {
            return fail(format!(
                "{} is a theme of yours, not one Origami installed",
                t.id
            ));
        }
        if self.desktop.current_theme().as_deref() == Some(t.id.as_str()) {
            return fail("that's the theme in use: put on another first");
        }
        self.desktop.omarchy_theme("remove", &t.id)?;
        ours.retain(|i| i != &t.id);
        self.remember(&ours)
    }

    /// Converts a base16 scheme (YAML, Tinted Theming's format or the older
    /// one) into an Omarchy theme of the user's, and returns its id.
    pub fn convert_base16(&self, file: &Path) -> Result<String> {
        let lock = self.desktop.lock_themes()?;
        self.convert_locked(file, &lock)
    }

    pub(crate) fn convert_locked(&self, file: &Path, _lock: &crate::desktop::ThemeLock) -> Result<String> {
        let meta = fs::metadata(file).at(file)?;
        if !meta.is_file() || meta.len() > 1024 * 1024 {
            return fail("Choose a regular Base16 scheme file up to 1 MiB.");
        }
        let text = fs::read_to_string(file).at(file)?;
        let scheme = Base16::parse(&text)?;
        let id = format!("base16-{}", crate::made_themes::slug(&scheme.name));
        let dir = self.desktop.user_themes().join(&id);
        self.check_archive(&id)?;
        let mark = dir.join("origami-converted");
        if dir.is_symlink() || (dir.exists() && !mark.exists()) {
            return fail(format!("a theme called {id} is already yours"));
        }
        fs::create_dir_all(&dir).at(&dir)?;
        crate::fsx::write_atomic(&dir.join("colors.toml"), scheme.colors_toml(file).as_bytes(), 0o644)?;
        crate::fsx::write_atomic(
            &dir.join("README.md"),
            format!(
                "# {}\n\nA base16 scheme by {}, converted for Omarchy by Origami from `{}`.\n\
                 The colours keep the licence of the scheme they came from.\n",
                scheme.name,
                if scheme.author.is_empty() {
                    "an unknown author"
                } else {
                    &scheme.author
                },
                file.file_name()
                    .map(|n| n.to_string_lossy())
                    .unwrap_or_default()
            ).as_bytes(),
            0o644,
        )?;
        crate::fsx::write_atomic(&mark, b"", 0o644)?;
        Ok(id)
    }
}

/// A base16 scheme: sixteen colours, base00 (background) to base0F.
#[derive(Debug)]
pub struct Base16 {
    pub name: String,
    pub author: String,
    pub base: [String; 16],
}

impl Base16 {
    pub fn parse(text: &str) -> Result<Base16> {
        let mut name = String::new();
        let mut author = String::new();
        let mut base: [Option<String>; 16] = Default::default();
        for line in text.lines() {
            let line = line.trim();
            let Some((k, v)) = line.split_once(':') else {
                continue;
            };
            let v = v
                .trim()
                .split(" #")
                .next()
                .unwrap_or("")
                .trim()
                .trim_matches(|c| c == '"' || c == '\'')
                .trim();
            match k.trim() {
                "name" | "scheme" if name.is_empty() => name = v.to_string(),
                "author" => author = v.chars().take(200).collect(),
                k if k.len() == 6 && k.starts_with("base0") => {
                    if let Ok(i) = usize::from_str_radix(&k[5..], 16) {
                        let hex = v.trim_start_matches('#').to_ascii_lowercase();
                        if hex.len() == 6 && hex.bytes().all(|b| b.is_ascii_hexdigit()) {
                            base[i] = Some(format!("#{hex}"));
                        }
                    }
                }
                _ => {}
            }
        }
        let base = base
            .iter()
            .enumerate()
            .map(|(i, c)| {
                c.clone()
                    .ok_or_else(|| Error(format!("the scheme has no base0{i:X}")))
            })
            .collect::<Result<Vec<String>>>()?;
        if name.is_empty() {
            return fail("the scheme has no name");
        }
        Ok(Base16 {
            name,
            author,
            base: base.try_into().expect("sixteen"),
        })
    }

    fn light(&self) -> bool {
        let c = &self.base[0];
        let ch = |i: usize| u8::from_str_radix(&c[i..i + 2], 16).unwrap_or(0) as f64 / 255.0;
        0.2126 * ch(1) + 0.7152 * ch(3) + 0.0722 * ch(5) > 0.5
    }

    /// Omarchy's keys, by base16's styling guide (and base16-shell's
    /// terminal colours).
    pub fn colors_toml(&self, from: &Path) -> String {
        let b = |i: usize| self.base[i].as_str();
        let mut raw = BTreeMap::new();
        raw.insert("accent".into(), b(0xD).into());
        raw.insert("background".into(), b(0).into());
        raw.insert("dark_background".into(), b(0).into());
        raw.insert("lighter_background".into(), b(1).into());
        raw.insert("foreground".into(), b(5).into());
        raw.insert("dark_foreground".into(), b(4).into());
        raw.insert("light_foreground".into(), b(6).into());
        raw.insert("bright_foreground".into(), b(7).into());
        raw.insert("selection".into(), b(2).into());
        raw.insert("selection_background".into(), b(2).into());
        raw.insert("selection_foreground".into(), b(5).into());
        raw.insert("muted".into(), b(3).into());
        raw.insert("red".into(), b(8).into());
        raw.insert("orange".into(), b(9).into());
        raw.insert("yellow".into(), b(0xA).into());
        raw.insert("green".into(), b(0xB).into());
        raw.insert("cyan".into(), b(0xC).into());
        raw.insert("blue".into(), b(0xD).into());
        raw.insert("magenta".into(), b(0xE).into());
        raw.insert("brown".into(), b(0xF).into());
        let complete = crate::colors::complete_palette(&raw, self.light());
        let mut out = format!(
            "# {} by {}, converted from base16 by Origami ({}).\n",
            self.name,
            if self.author.is_empty() {
                "unknown"
            } else {
                &self.author
            },
            from.file_name()
                .map(|n| n.to_string_lossy())
                .unwrap_or_default()
        );
        for (k, v) in &complete {
            if k == "mode" && !self.light() {
                continue;
            }
            out.push_str(&format!("{k} = \"{v}\"\n"));
        }
        out.push_str(&format!("cursor = \"{}\"\n", b(5)));
        let terminal = [
            0, 8, 0xB, 0xA, 0xD, 0xE, 0xC, 5, 3, 8, 0xB, 0xA, 0xD, 0xE, 0xC, 7,
        ];
        for (i, base) in terminal.iter().enumerate() {
            out.push_str(&format!("color{i} = \"{}\"\n", b(*base)));
        }
        out
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn repositories_name_their_themes_as_omarchy_does() {
        assert_eq!(
            theme_id("https://github.com/a/omarchy-Calm-Sea-theme").as_deref(),
            Some("calm-sea")
        );
        assert_eq!(
            theme_id("https://github.com/a/nord.git").as_deref(),
            Some("nord")
        );
        assert!(theme_id("https://github.com/a/..").is_none());
        assert!(valid_repository("https://github.com/a-b/omarchy-x-theme"));
        assert!(!valid_repository("https://github.com/a/b/c"));
        assert!(!valid_repository("http://github.com/a/b"));
        assert!(!valid_repository("https://github.com/-a/b"));
        assert!(!valid_repository("https://evil.example/a/b"));
    }

    #[test]
    fn direct_theme_urls_require_trust_and_never_overwrite() {
        use std::os::unix::fs::{symlink, PermissionsExt};

        let root = tempfile::tempdir().unwrap();
        let home = root.path();
        let cmd = home.join("omarchy");
        fs::write(
            &cmd,
            r#"#!/bin/sh
test "$*" = "theme install https://github.com/sam/omarchy-moon-theme.git"
"#,
        )
        .unwrap();
        fs::set_permissions(&cmd, fs::Permissions::from_mode(0o755)).unwrap();
        let desktop = Desktop::at(home.into(), home.into(), Some(cmd), home.join("uptime"));
        let src = ThemeSources::new(Ctx::for_home(home), desktop);
        let repo = "https://github.com/sam/omarchy-moon-theme.git/";
        assert!(src.install(repo, false).unwrap_err().0.contains("trust"));
        for bad in [
            "https://github.com/sam/omarchy-..-theme",
            "https://github.com/sam/moon?x",
            "https://github.com/sam/moon..theme",
            "https://omarchytheme.com/themes/../moon",
            "git@github.com:sam/moon",
        ] {
            assert!(src.install(bad, true).is_err());
        }
        assert_eq!(src.install(repo, true).unwrap(), "moon");
        assert_eq!(src.installed_here(), ["moon"]);
        let dir = src.desktop.user_themes();
        fs::create_dir_all(&dir).unwrap();
        symlink("missing", dir.join("moon")).unwrap();
        assert!(src.install(repo, true).is_err());
        fs::remove_file(dir.join("moon")).unwrap();
        fs::create_dir_all(dir.join("moon")).unwrap();
        assert!(src.install(repo, true).is_err());

        fs::rename(dir, src.desktop.archive_dir()).unwrap();
        assert!(src.install(repo, true).unwrap_err().0.contains("restore"));

        fs::create_dir_all(&src.ctx.cache).unwrap();
        fs::write(src.cache(),r#"{"themes":[{"slug":"day","repository":"https://github.com/sam/day","security_warnings":["install.sh"]}]}"#).unwrap();
        let url = "https://omarchytheme.com/themes/day/";
        assert!(src
            .install_source(url, false)
            .unwrap_err()
            .0
            .contains("install.sh"));
        assert_eq!(
            src.install_source(url, true).unwrap(),
            "https://github.com/sam/day"
        );
    }

    #[test]
    fn both_base16_formats_read() {
        let new =
            "system: \"base16\"\nname: \"Calm\"\nauthor: \"Sam\"\nvariant: \"dark\"\npalette:\n"
                .to_string()
                + &(0..16)
                    .map(|i| format!("  base0{i:X}: \"#1{i:X}2233\"\n"))
                    .collect::<String>();
        let s = Base16::parse(&new).unwrap();
        assert_eq!(
            (s.name.as_str(), s.author.as_str(), s.base[0xD].as_str()),
            ("Calm", "Sam", "#1d2233")
        );
        let old = "scheme: \"Old\"\nauthor: \"Sam\"\n".to_string()
            + &(0..16)
                .map(|i| format!("base0{i:X}: \"f{i:X}f0f0\"\n"))
                .collect::<String>();
        let s = Base16::parse(&old).unwrap();
        assert!(s.light());
        assert!(s
            .colors_toml(Path::new("old.yaml"))
            .contains("mode = \"light\""));
        let unquoted = "scheme: \"Unquoted\"\nauthor: \"Sam\"\n".to_string()
            + &(0..16)
                .map(|i| format!("base0{i:X}: #1{i:X}2233 # comment\n"))
                .collect::<String>();
        let u = Base16::parse(&unquoted).unwrap();
        assert_eq!(u.base[0], "#102233");
        assert!(Base16::parse("name: x\nbase00: \"#000000\"").is_err());
    }
}

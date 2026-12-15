//! Palettes from colour-scheme collections, as Omarchy themes. Off until
//! turned on under Advanced, beside omarchytheme.com's catalog:
//!
//! - Tinted Theming's base16 schemes (MIT), each with its author, and
//! - Noctalia's community palettes, each in a dark and a light variant.
//!
//! Each collection is one public archive, fetched at most once a week and
//! kept in the cache. Installing writes a theme folder of the user's (marked
//! as converted, crediting where it came from) and puts it on; removing takes
//! out only folders Origami converted.

use std::collections::BTreeMap;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;
use std::time::{Duration, SystemTime};

use serde_json::Value;

use crate::ctx::Ctx;
use crate::desktop::Desktop;
use crate::error::{fail, At, Error, Result};
use crate::theme_sources::{Base16, CatalogPage, CatalogTheme, ThemeSources, PAGE};
use crate::wallpapers::{get_with, picture_kind};

const MAX_ARCHIVE: u64 = 16 * 1024 * 1024;
const FRESH: Duration = Duration::from_secs(7 * 24 * 60 * 60);
const MARK: &str = "origami-converted";

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Source {
    Tinted,
    Noctalia,
}

impl Source {
    pub fn parse(s: &str) -> Result<Source> {
        match s {
            "tinted" => Ok(Source::Tinted),
            "noctalia" => Ok(Source::Noctalia),
            _ => fail(format!("{s:?}: palettes come from tinted or noctalia")),
        }
    }

    pub fn name(self) -> &'static str {
        match self {
            Source::Tinted => "tinted",
            Source::Noctalia => "noctalia",
        }
    }

    fn site(self) -> &'static str {
        match self {
            Source::Tinted => "Tinted Theming",
            Source::Noctalia => "Noctalia",
        }
    }

    fn archive(self) -> &'static str {
        match self {
            Source::Tinted => "https://github.com/tinted-theming/schemes/archive/HEAD.tar.gz",
            Source::Noctalia => {
                "https://github.com/noctalia-dev/community-palettes/archive/HEAD.tar.gz"
            }
        }
    }

    fn repository(self) -> &'static str {
        match self {
            Source::Tinted => "https://github.com/tinted-theming/schemes",
            Source::Noctalia => "https://github.com/noctalia-dev/community-palettes",
        }
    }

    /// The archive's required members worth keeping.
    fn members(self) -> &'static [&'static str] {
        match self {
            Source::Tinted => &["*/base16/*.yaml"],
            Source::Noctalia => &["*/*/*.json"],
        }
    }

    /// Optional archive members (may match zero files without failing unpack).
    fn optional_members(self) -> &'static [&'static str] {
        match self {
            Source::Tinted => &[],
            Source::Noctalia => &["*/*/preview-*.png"],
        }
    }
}

/// Whether a slug, as the catalog shows it, is a palette's.
pub fn is_palette(slug: &str) -> bool {
    slug.starts_with("tinted:") || slug.starts_with("noctalia:")
}

fn is_hex(v: &str) -> bool {
    v.len() == 7 && v.starts_with('#') && v[1..].bytes().all(|b| b.is_ascii_hexdigit())
}

fn rgb(c: &str) -> (f64, f64, f64) {
    let ch = |i: usize| u8::from_str_radix(&c[i..i + 2], 16).unwrap_or(0) as f64 / 255.0;
    (ch(1), ch(3), ch(5))
}

fn is_light(background: &str) -> bool {
    let (r, g, b) = rgb(background);
    0.2126 * r + 0.7152 * g + 0.0722 * b > 0.5
}

/// The colour chip a palette's accent falls under, as omarchytheme.com names them.
pub fn hue_of(accent: &str) -> String {
    if !is_hex(accent) {
        return String::new();
    }
    let (r, g, b) = rgb(accent);
    let (max, min) = (r.max(g).max(b), r.min(g).min(b));
    let (l, d) = ((max + min) / 2.0, max - min);
    let s = if d == 0.0 {
        0.0
    } else {
        d / (1.0 - (2.0 * l - 1.0).abs())
    };
    if s < 0.2 || d < 0.08 {
        return "grey".into();
    }
    let h = if max == r {
        60.0 * (((g - b) / d) % 6.0)
    } else if max == g {
        60.0 * ((b - r) / d + 2.0)
    } else {
        60.0 * ((r - g) / d + 4.0)
    };
    let h = if h < 0.0 { h + 360.0 } else { h };
    match h as u32 {
        0..=14 | 345..=360 => "red",
        15..=37 => "orange",
        38..=69 => "yellow",
        70..=169 => "green",
        170..=254 => "blue",
        255..=324 => "purple",
        _ => "pink",
    }
    .into()
}

/// One palette, ready to show and to write as a theme.
#[derive(Clone, Debug)]
struct Palette {
    slug: String,
    id: String,
    name: String,
    author: String,
    file: PathBuf,
    colors: BTreeMap<String, String>,
    light: bool,
    preview: Option<PathBuf>,
}

impl Palette {
    fn colors_toml(&self, source: Source) -> String {
        let mut out = format!(
            "# {} by {}, converted from {} by Origami.\n",
            self.name,
            if self.author.is_empty() {
                "unknown"
            } else {
                &self.author
            },
            source.site()
        );
        let complete = crate::colors::complete_palette(&self.colors, self.light);
        for (k, v) in &complete {
            if !k.starts_with("color") && k != "cursor" {
                out.push_str(&format!("{k} = \"{v}\"\n"));
            }
        }
        if let Some(v) = self.colors.get("cursor") {
            out.push_str(&format!("cursor = \"{v}\"\n"));
        }
        for i in 0..16 {
            if let Some(v) = self.colors.get(&format!("color{i}")) {
                out.push_str(&format!("color{i} = \"{v}\"\n"));
            }
        }
        out
    }
}

/// Omarchy's keys from a base16 scheme, as the base16 converter writes them.
fn base16_colors(s: &Base16) -> BTreeMap<String, String> {
    let toml = s.colors_toml(Path::new("scheme.yaml"));
    let mut out = BTreeMap::new();
    for l in toml.lines() {
        if let Some((k, v)) = l.split_once(" = ") {
            let v = v.trim_matches('"');
            if is_hex(v) {
                out.insert(k.to_string(), v.to_string());
            }
        }
    }
    out
}

/// Omarchy's keys from one variant ("dark" or "light") of a Noctalia palette.
pub fn noctalia_colors(v: &Value) -> Option<BTreeMap<String, String>> {
    let hex = |v: Option<&Value>| {
        v.and_then(Value::as_str)
            .filter(|s| is_hex(s))
            .map(str::to_lowercase)
    };
    let term = v.get("terminal");
    let t = |k: &str| hex(term.and_then(|t| t.get(k)));
    let mut out = BTreeMap::new();
    out.insert("accent".into(), hex(v.get("primary"))?);
    out.insert(
        "background".into(),
        t("background").or_else(|| hex(v.get("surface")))?,
    );
    out.insert(
        "foreground".into(),
        t("foreground").or_else(|| hex(v.get("on_surface")))?,
    );
    for (key, from) in [
        ("cursor", "cursor"),
        ("selection_background", "selection_bg"),
        ("selection_foreground", "selection_fg"),
    ] {
        if let Some(c) = t(from) {
            out.insert(key.into(), c);
        }
    }
    let names = [
        "black", "red", "green", "yellow", "blue", "magenta", "cyan", "white",
    ];
    for (shade, base) in [("normal", 0), ("bright", 8)] {
        for (i, n) in names.iter().enumerate() {
            if let Some(c) = hex(term.and_then(|t| t.get(shade)).and_then(|s| s.get(*n))) {
                out.insert(format!("color{}", base + i), c);
            }
        }
    }
    Some(out)
}

pub struct Palettes {
    ctx: Ctx,
    desktop: Desktop,
}

impl Palettes {
    pub fn new(ctx: Ctx, desktop: Desktop) -> Palettes {
        Palettes { ctx, desktop }
    }

    pub fn from_env() -> Result<Palettes> {
        let ctx = Ctx::from_env()?;
        let desktop = Desktop::from_env().with_home(ctx.home.clone());
        Ok(Palettes::new(ctx, desktop))
    }

    fn dir(&self, source: Source) -> PathBuf {
        self.ctx.cache.join("palettes").join(source.name())
    }

    /// The collection's files, fetched again when a week old (or asked to).
    fn fetch(&self, source: Source, refresh: bool) -> Result<PathBuf> {
        let dir = self.dir(source);
        let stamp = dir.join(".fetched");
        let fresh = fs::metadata(&stamp)
            .and_then(|m| m.modified())
            .ok()
            .and_then(|t| SystemTime::now().duration_since(t).ok())
            .is_some_and(|age| age < FRESH);
        if fresh && !refresh {
            return Ok(dir);
        }
        let bytes = match get_with(source.site(), source.archive(), None, MAX_ARCHIVE) {
            Ok(b) => b,
            // Offline: last week's copy is better than nothing.
            Err(_) if stamp.exists() => return Ok(dir),
            Err(e) => return Err(e),
        };
        let parent = self.ctx.cache.join("palettes");
        fs::create_dir_all(&parent).at(&parent)?;
        let archive = parent.join(format!(".{}.tar.gz", source.name()));
        fs::write(&archive, &bytes).at(&archive)?;
        let fresh_dir = parent.join(format!(".{}.new", source.name()));
        let _ = fs::remove_dir_all(&fresh_dir);
        fs::create_dir_all(&fresh_dir).at(&fresh_dir)?;
        let mut tar = Command::new("tar");
        tar.arg("-xzf")
            .arg(&archive)
            .arg("-C")
            .arg(&fresh_dir)
            .args([
                "--strip-components=1",
                "--no-same-owner",
                "--no-same-permissions",
                "--wildcards",
            ])
            .args(source.members());
        let ok = tar.output().map(|o| o.status.success()).unwrap_or(false);
        if ok && !source.optional_members().is_empty() {
            let _ = Command::new("tar")
                .arg("-xzf")
                .arg(&archive)
                .arg("-C")
                .arg(&fresh_dir)
                .args([
                    "--strip-components=1",
                    "--no-same-owner",
                    "--no-same-permissions",
                    "--wildcards",
                ])
                .args(source.optional_members())
                .output();
        }
        let _ = fs::remove_file(&archive);
        if !ok {
            let _ = fs::remove_dir_all(&fresh_dir);
            return fail(format!(
                "{}'s collection couldn't be unpacked",
                source.site()
            ));
        }
        fs::write(fresh_dir.join(".fetched"), "").at(&fresh_dir)?;
        let _ = fs::remove_dir_all(&dir);
        fs::rename(&fresh_dir, &dir).at(&dir)?;
        Ok(dir)
    }

    /// Regular files only: the archive is someone else's.
    fn plain_files(dir: &Path) -> Vec<PathBuf> {
        let mut out: Vec<PathBuf> = fs::read_dir(dir)
            .into_iter()
            .flatten()
            .flatten()
            .map(|e| e.path())
            .filter(|p| fs::symlink_metadata(p).is_ok_and(|m| m.file_type().is_file()))
            .collect();
        out.sort();
        out
    }

    fn all(&self, source: Source, refresh: bool) -> Result<Vec<Palette>> {
        let dir = self.fetch(source, refresh)?;
        let mut out = Vec::new();
        match source {
            Source::Tinted => {
                for file in Self::plain_files(&dir.join("base16")) {
                    let Some(stem) = file.file_stem().map(|s| s.to_string_lossy().into_owned())
                    else {
                        continue;
                    };
                    let Ok(text) = fs::read_to_string(&file) else {
                        continue;
                    };
                    let Ok(scheme) = Base16::parse(&text) else {
                        continue;
                    };
                    let colors = base16_colors(&scheme);
                    out.push(Palette {
                        slug: format!("tinted:{}", crate::made_themes::slug(&stem)),
                        id: format!("base16-{}", crate::made_themes::slug(&scheme.name)),
                        light: colors.get("background").is_some_and(|b| is_light(b)),
                        name: scheme.name,
                        author: scheme.author,
                        file,
                        colors,
                        preview: None,
                    });
                }
            }
            Source::Noctalia => {
                let mut folders: Vec<PathBuf> = fs::read_dir(&dir)
                    .into_iter()
                    .flatten()
                    .flatten()
                    .map(|e| e.path())
                    .filter(|p| fs::symlink_metadata(p).is_ok_and(|m| m.is_dir()))
                    .collect();
                folders.sort();
                for folder in folders {
                    let Some(name) = folder.file_name().map(|s| s.to_string_lossy().into_owned())
                    else {
                        continue;
                    };
                    let file = folder.join(format!("{name}.json"));
                    if !fs::symlink_metadata(&file).is_ok_and(|m| m.is_file()) {
                        continue;
                    }
                    let Ok(v) = fs::read(&file)
                        .map_err(|_| ())
                        .and_then(|b| serde_json::from_slice::<Value>(&b).map_err(|_| ()))
                    else {
                        continue;
                    };
                    let name: String = name.chars().filter(|c| !c.is_control()).take(60).collect();
                    let base = crate::made_themes::slug(&name);
                    if base.is_empty() {
                        continue;
                    }
                    for variant in ["dark", "light"] {
                        let Some(colors) = v.get(variant).and_then(noctalia_colors) else {
                            continue;
                        };
                        let preview = folder.join(format!("preview-{variant}.png"));
                        let preview = fs::read(&preview)
                            .ok()
                            .filter(|b| picture_kind(b).is_some())
                            .map(|_| preview);
                        let light = variant == "light";
                        out.push(Palette {
                            slug: format!("noctalia:{base}:{variant}"),
                            id: if light {
                                format!("noctalia-{base}-light")
                            } else {
                                format!("noctalia-{base}")
                            },
                            name: if light {
                                format!("{name} Light")
                            } else {
                                name.clone()
                            },
                            author: String::new(),
                            file: file.clone(),
                            colors,
                            light,
                            preview,
                        });
                    }
                }
            }
        }
        for p in &mut out {
            p.colors.retain(|_, v| is_hex(v));
        }
        Ok(out)
    }

    fn entry(&self, source: Source, p: Palette) -> CatalogTheme {
        let installed = self.desktop.user_themes().join(&p.id).exists();
        let description = match source {
            Source::Tinted => format!(
                "A base16 scheme from Tinted Theming's collection (MIT), turned into an Omarchy theme{}.",
                if p.light { ", light" } else { "" }
            ),
            Source::Noctalia => format!(
                "A {} palette from Noctalia's community collection, turned into an Omarchy theme. The collection states no licence.",
                if p.light { "light" } else { "dark" }
            ),
        };
        CatalogTheme {
            slug: p.slug,
            name: p.name,
            author: if p.author.is_empty() {
                source.site().to_string()
            } else {
                p.author
            },
            description,
            repository: source.repository().into(),
            stars: 0,
            hue: hue_of(p.colors.get("accent").map(String::as_str).unwrap_or("")),
            colors: p.colors,
            warnings: Vec::new(),
            id: p.id,
            installed,
            preview: p.preview,
            preview_url: String::new(),
        }
    }

    /// A page of a collection's palettes, by name, filtered by words and colour.
    pub fn catalog(
        &self,
        source: Source,
        query: &str,
        hue: &str,
        page: u32,
        refresh: bool,
    ) -> Result<CatalogPage> {
        let words: Vec<String> = query.split_whitespace().map(str::to_lowercase).collect();
        let hue = hue.to_lowercase();
        let matching: Vec<CatalogTheme> = self
            .all(source, refresh)?
            .into_iter()
            .map(|p| self.entry(source, p))
            .filter(|t| hue.is_empty() || t.hue == hue)
            .filter(|t| {
                let hay = format!("{} {} {}", t.name, t.author, t.slug).to_lowercase();
                words.iter().all(|w| hay.contains(w.as_str()))
            })
            .collect();
        let total = matching.len();
        let last_page = total.div_ceil(PAGE).max(1) as u32;
        let page = page.clamp(1, last_page);
        let themes = matching
            .into_iter()
            .skip((page as usize - 1) * PAGE)
            .take(PAGE)
            .collect();
        Ok(CatalogPage {
            themes,
            page,
            last_page,
            total,
        })
    }

    fn find(&self, slug: &str) -> Result<(Source, Palette)> {
        let source = Source::parse(slug.split(':').next().unwrap_or(""))?;
        let p = self
            .all(source, false)?
            .into_iter()
            .find(|p| p.slug == slug)
            .ok_or_else(|| Error(format!("{} has no palette {slug:?}", source.site())))?;
        Ok((source, p))
    }

    /// Writes the palette as a theme of the user's and puts it on.
    pub fn install(&self, slug: &str) -> Result<String> {
        let (source, p) = self.find(slug)?;
        let lock = self.desktop.lock_themes()?;
        if self.desktop.archive_dir().join(&p.id).try_exists()? {
            return fail(format!("restore {} from your archived themes first", p.id));
        }
        let dir = self.desktop.user_themes().join(&p.id);
        if dir.is_symlink() || (dir.exists() && !dir.join(MARK).exists()) {
            return fail(format!("a theme called {} is already yours", p.id));
        }
        match source {
            Source::Tinted => {
                ThemeSources::new(self.ctx.clone(), self.desktop.clone())
                    .convert_locked(&p.file, &lock)?;
            }
            Source::Noctalia => {
                fs::create_dir_all(&dir).at(&dir)?;
                crate::fsx::write_atomic(&dir.join("colors.toml"), p.colors_toml(source).as_bytes(), 0o644)?;
                crate::fsx::write_atomic(
                    &dir.join("README.md"),
                    format!(
                        "# {}\n\nA palette from Noctalia's community collection ({}),\n\
                         converted for Omarchy by Origami. The collection states no licence.\n",
                        p.name,
                        source.repository()
                    ).as_bytes(),
                    0o644,
                )?;
                crate::fsx::write_atomic(&dir.join(MARK), b"", 0o644)?;
            }
        }
        if p.light {
            crate::fsx::write_atomic(&dir.join("light.mode"), b"", 0o644)?;
        } else {
            let _ = fs::remove_file(dir.join("light.mode"));
        }
        self.desktop.omarchy_theme("set", &p.id)?;
        Ok(p.id)
    }

    /// Removes a palette's theme Origami wrote (never the one in use).
    pub fn remove(&self, slug: &str) -> Result<()> {
        let (_, p) = self.find(slug)?;
        let _lock = self.desktop.lock_themes()?;
        let dir = self.desktop.user_themes().join(&p.id);
        if !dir.join(MARK).exists() {
            return fail(format!("{} isn't a theme Origami converted", p.id));
        }
        if self.desktop.current_theme().as_deref() == Some(p.id.as_str()) {
            return fail("that's the theme in use: put on another first");
        }
        fs::remove_dir_all(&dir).at(&dir)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    #[test]
    fn accents_fall_under_the_catalogs_colours() {
        assert_eq!(hue_of("#81a1c1"), "blue");
        assert_eq!(hue_of("#bf616a"), "red");
        assert_eq!(hue_of("#a3be8c"), "green");
        assert_eq!(hue_of("#b48ead"), "purple");
        assert_eq!(hue_of("#808080"), "grey");
        assert_eq!(hue_of("#ebcb8b"), "yellow");
        assert_eq!(hue_of("nope"), "");
    }

    #[test]
    fn noctalia_palettes_become_omarchy_keys() {
        let v = json!({"primary": "#A277FF", "surface": "#15141b", "on_surface": "#edecee",
            "terminal": {"background": "#110f18", "foreground": "#eeeeee", "cursor": "#a277ff",
              "selection_bg": "#29263c", "selection_fg": "#edecee",
              "normal": {"black": "#000000", "red": "#ff0000", "white": "javascript:"},
              "bright": {"black": "#444444"}}});
        let c = noctalia_colors(&v).unwrap();
        assert_eq!(c["accent"], "#a277ff");
        assert_eq!(c["background"], "#110f18");
        assert_eq!(c["color1"], "#ff0000");
        assert_eq!(c["color8"], "#444444");
        assert!(!c.contains_key("color7"));
        assert!(noctalia_colors(&json!({"surface": "#000000"})).is_none());
        assert!(is_palette("tinted:nord") && !is_palette("nord"));
    }
}

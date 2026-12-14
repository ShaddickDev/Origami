//! Unified wallpaper aggregator registry and discovery backend.
//!
//! Manages built-in aggregators (Wallhaven, Openverse, Pexels Photos, Reddit
//! wallpaper subreddits, MotionBGs, Pexels Videos) plus user-added custom
//! aggregators (local wallpaper folders and HTTPS RSS/JSON image feeds).
//!
//! Config lives in `~/.config/origami/sources.json`; credentials stay in their
//! existing `0600` files (`wallhaven.json`, `pexels.json`) so existing setups
//! keep working seamlessly.

use std::collections::BTreeMap;
use std::fs;
use std::path::{Path, PathBuf};
use std::time::Instant;

use serde::{Deserialize, Serialize};
use serde_json::Value;

use crate::ctx::Ctx;
use crate::desktop::Desktop;
use crate::error::{fail, At, Error, Result};
use crate::moving::{Moving, Provider};
use crate::wallpapers::{get_with, picture_kind, Sort, Wallpapers};

const MAX_FEED: u64 = 4 * 1024 * 1024;
const MAX_IMAGE: u64 = 64 * 1024 * 1024;
const DEFAULT_SUBREDDITS: &str = "wallpapers,MinimalWallpaper,EarthPorn,amoledbackgrounds";

#[derive(Clone, Debug, Default, Serialize, Deserialize)]
pub struct CustomSource {
    pub id: String,
    pub name: String,
    /// "folder" or "feed"
    pub kind: String,
    /// Directory path (folder) or HTTPS URL (feed)
    pub location: String,
    #[serde(default = "yes")]
    pub enabled: bool,
}

fn yes() -> bool {
    true
}

#[derive(Clone, Debug, Default, Serialize, Deserialize)]
struct SourcesConfig {
    #[serde(default)]
    enabled: BTreeMap<String, bool>,
    #[serde(default)]
    reddit_subreddits: String,
    #[serde(default)]
    wallhaven_categories: String,
    #[serde(default)]
    custom: Vec<CustomSource>,
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct SourceInfo {
    pub id: String,
    pub name: String,
    pub description: String,
    pub media: String,      // "still" | "moving"
    pub kind: String,       // "api" | "community" | "scraper" | "folder" | "feed"
    pub enabled: bool,
    pub auth_kind: String,  // "none" | "optional_user_key" | "required_key"
    pub has_key: bool,
    pub username: String,
    pub key_url: String,
    pub option_label: String,
    pub option_value: String,
    pub custom: bool,
    pub location: String,
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct HealthResult {
    pub id: String,
    pub ok: bool,
    pub state: String, // "ready" | "needs_key" | "error"
    pub message: String,
    pub latency_ms: u64,
}

#[derive(Clone, Debug, Default, Serialize, Deserialize)]
pub struct DiscoverQuery {
    #[serde(default)]
    pub source: String, // "" or "all" or specific source id
    #[serde(default)]
    pub media: String, // "" | "all" | "still" | "moving"
    #[serde(default)]
    pub query: String,
    #[serde(default)]
    pub sort: String, // "top" | "latest" | "random" | "views" | "favourites"
    #[serde(default)]
    pub categories: String, // Wallhaven 3-bit string "111"
    #[serde(default)]
    pub atleast: String, // e.g. "2560x1440"
    #[serde(default)]
    pub ratios: String, // e.g. "16x9"
    #[serde(default)]
    pub color: String, // e.g. "336699"
    #[serde(default = "one")]
    pub page: u32,
    #[serde(default)]
    pub seed: String,
}

fn one() -> u32 {
    1
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct DiscoverItem {
    pub source: String,
    pub source_name: String,
    pub id: String,
    pub media: String, // "still" | "moving"
    pub title: String,
    pub page: String,
    pub download_url: String,
    pub thumb: Option<PathBuf>,
    pub saved: Option<PathBuf>,
    pub width: u32,
    pub height: u32,
    pub size: u64,
    pub colors: Vec<String>,
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct DiscoverPage {
    pub page: u32,
    pub last_page: u32,
    pub has_more: bool,
    pub seed: Option<String>,
    pub items: Vec<DiscoverItem>,
    pub warnings: Vec<String>,
}

pub struct Sources {
    ctx: Ctx,
    desktop: Desktop,
}

impl Sources {
    pub fn new(ctx: Ctx, desktop: Desktop) -> Sources {
        Sources { ctx, desktop }
    }

    pub fn from_env() -> Result<Sources> {
        let ctx = Ctx::from_env()?;
        let desktop = Desktop::from_env().with_home(ctx.home.clone());
        Ok(Sources::new(ctx, desktop))
    }

    fn config_path(&self) -> PathBuf {
        self.ctx.config.join("sources.json")
    }

    fn walls(&self) -> Wallpapers {
        Wallpapers::new(self.ctx.clone(), self.desktop.clone())
    }

    fn moving(&self) -> Moving {
        Moving::new(self.ctx.clone(), self.walls())
    }

    fn load_config(&self) -> SourcesConfig {
        if let Ok(bytes) = fs::read(self.config_path()) {
            if let Ok(cfg) = serde_json::from_slice::<SourcesConfig>(&bytes) {
                return cfg;
            }
        }
        // First run: seed defaults cleanly from legacy settings.json flags.
        let mut cfg = SourcesConfig::default();
        let legacy: Value = fs::read(self.ctx.config.join("settings.json"))
            .ok()
            .and_then(|b| serde_json::from_slice(&b).ok())
            .unwrap_or(Value::Null);
        let more = legacy
            .get("wallpapers.more")
            .and_then(Value::as_bool)
            .unwrap_or(false);
        let find_motion = legacy
            .get("motion.find")
            .and_then(Value::as_bool)
            .unwrap_or(false);
        cfg.enabled.insert("wallhaven".into(), true);
        cfg.enabled.insert("openverse".into(), more);
        cfg.enabled.insert("pexelsphoto".into(), more);
        cfg.enabled.insert("reddit".into(), true);
        cfg.enabled.insert("wallpaper_engine".into(), true);
        cfg.enabled.insert("motionbgs".into(), find_motion);
        cfg.enabled.insert("pexels".into(), find_motion);
        cfg.reddit_subreddits = DEFAULT_SUBREDDITS.into();
        cfg.wallhaven_categories = "111".into();
        cfg
    }

    fn save_config(&self, cfg: &SourcesConfig) -> Result<()> {
        fs::create_dir_all(&self.ctx.config).at(&self.ctx.config)?;
        let path = self.config_path();
        let bytes = serde_json::to_vec_pretty(cfg)?;
        crate::fsx::write_atomic(&path, &bytes, 0o644)
    }

    fn is_enabled(&self, cfg: &SourcesConfig, id: &str, default: bool) -> bool {
        cfg.enabled.get(id).copied().unwrap_or(default)
    }

    pub fn list(&self) -> Vec<SourceInfo> {
        let cfg = self.load_config();
        let wh = self.walls().account_info();
        let has_pexels = self.moving().has_pexels_key();
        let subs = if cfg.reddit_subreddits.trim().is_empty() {
            DEFAULT_SUBREDDITS.to_string()
        } else {
            cfg.reddit_subreddits.clone()
        };
        let cats = if cfg.wallhaven_categories.len() == 3 {
            cfg.wallhaven_categories.clone()
        } else {
            "111".into()
        };

        let mut list = vec![
            SourceInfo {
                id: "wallhaven".into(),
                name: "Wallhaven".into(),
                description: "Curated high-resolution SFW wallpapers with categories, resolution filters and collections.".into(),
                media: "still".into(),
                kind: "api".into(),
                enabled: self.is_enabled(&cfg, "wallhaven", true),
                auth_kind: "optional_user_key".into(),
                has_key: wh.key,
                username: wh.username,
                key_url: "https://wallhaven.cc/settings/account".into(),
                option_label: "Default categories (General/Anime/People, e.g. 111)".into(),
                option_value: cats,
                custom: false,
                location: "https://wallhaven.cc".into(),
            },
            SourceInfo {
                id: "reddit".into(),
                name: "Reddit Wallpapers".into(),
                description: "SFW community picks from wallpaper subreddits (no API key required).".into(),
                media: "still".into(),
                kind: "community".into(),
                enabled: self.is_enabled(&cfg, "reddit", true),
                auth_kind: "none".into(),
                has_key: false,
                username: String::new(),
                key_url: String::new(),
                option_label: "Subreddits (comma-separated)".into(),
                option_value: subs,
                custom: false,
                location: "https://www.reddit.com/r/wallpapers".into(),
            },
            SourceInfo {
                id: "openverse".into(),
                name: "Openverse".into(),
                description: "Openly licensed photography & art from Wikimedia Commons, Flickr and museums.".into(),
                media: "still".into(),
                kind: "api".into(),
                enabled: self.is_enabled(&cfg, "openverse", false),
                auth_kind: "none".into(),
                has_key: false,
                username: String::new(),
                key_url: String::new(),
                option_label: String::new(),
                option_value: String::new(),
                custom: false,
                location: "https://openverse.org".into(),
            },
            SourceInfo {
                id: "pexelsphoto".into(),
                name: "Pexels Photos".into(),
                description: "Curated 4K photography from Pexels (free API key shared with Pexels Videos).".into(),
                media: "still".into(),
                kind: "api".into(),
                enabled: self.is_enabled(&cfg, "pexelsphoto", false),
                auth_kind: "required_key".into(),
                has_key: has_pexels,
                username: String::new(),
                key_url: "https://www.pexels.com/api/".into(),
                option_label: String::new(),
                option_value: String::new(),
                custom: false,
                location: "https://www.pexels.com".into(),
            },
            SourceInfo {
                id: "wallpaper_engine".into(),
                name: "Wallpaper Engine".into(),
                description: "Default native animated wallpapers from your signed-in Steam Wallpaper Engine library & Workshop.".into(),
                media: "moving".into(),
                kind: "steam".into(),
                enabled: self.is_enabled(&cfg, "wallpaper_engine", true),
                auth_kind: "steam".into(),
                has_key: crate::wallpaper_engine::WallpaperEngine::from_env()
                    .map(|we| {
                        let s = we.status();
                        s.steam_signed_in && s.owned
                    })
                    .unwrap_or(false),
                username: crate::wallpaper_engine::WallpaperEngine::from_env()
                    .map(|we| we.status().persona_name)
                    .unwrap_or_default(),
                key_url: "steam://url/SteamWorkshopPage/431960".into(),
                option_label: String::new(),
                option_value: String::new(),
                custom: false,
                location: "https://store.steampowered.com/app/431960/Wallpaper_Engine/".into(),
            },
            SourceInfo {
                id: "motionbgs".into(),
                name: "MotionBGs".into(),
                description: "Looping HD animated live wallpapers (plays lightly with owe).".into(),
                media: "moving".into(),
                kind: "scraper".into(),
                enabled: self.is_enabled(&cfg, "motionbgs", false),
                auth_kind: "none".into(),
                has_key: false,
                username: String::new(),
                key_url: String::new(),
                option_label: String::new(),
                option_value: String::new(),
                custom: false,
                location: "https://motionbgs.com".into(),
            },
            SourceInfo {
                id: "pexels".into(),
                name: "Pexels Videos".into(),
                description: "HD looping video backgrounds from Pexels (shares Pexels API key).".into(),
                media: "moving".into(),
                kind: "api".into(),
                enabled: self.is_enabled(&cfg, "pexels", false),
                auth_kind: "required_key".into(),
                has_key: has_pexels,
                username: String::new(),
                key_url: "https://www.pexels.com/api/".into(),
                option_label: String::new(),
                option_value: String::new(),
                custom: false,
                location: "https://www.pexels.com/videos/".into(),
            },
        ];

        for c in &cfg.custom {
            list.push(SourceInfo {
                id: c.id.clone(),
                name: c.name.clone(),
                description: if c.kind == "folder" {
                    format!("Local wallpaper folder: {}", c.location)
                } else {
                    format!("Custom image feed: {}", c.location)
                },
                media: "still".into(),
                kind: c.kind.clone(),
                enabled: c.enabled,
                auth_kind: "none".into(),
                has_key: false,
                username: String::new(),
                key_url: String::new(),
                option_label: String::new(),
                option_value: String::new(),
                custom: true,
                location: c.location.clone(),
            });
        }
        list
    }

    pub fn set_enabled(&self, id: &str, enabled: bool) -> Result<()> {
        let mut cfg = self.load_config();
        if let Some(c) = cfg.custom.iter_mut().find(|c| c.id == id) {
            c.enabled = enabled;
        } else {
            cfg.enabled.insert(id.to_string(), enabled);
        }
        self.save_config(&cfg)
    }

    pub fn set_config(&self, id: &str, payload: &Value) -> Result<()> {
        let mut cfg = self.load_config();
        if id == "wallhaven" {
            let user = payload
                .get("username")
                .and_then(Value::as_str)
                .map(str::trim);
            let key = payload.get("key").and_then(Value::as_str).map(str::trim);
            if user.is_some() || key.is_some() {
                let current = self.walls().account_info();
                let u = user.unwrap_or(&current.username);
                let k = key.unwrap_or("");
                self.walls().set_account(u, k)?;
            }
            if let Some(opt) = payload.get("option").and_then(Value::as_str) {
                let opt = opt.trim();
                if opt.len() == 3 && opt.bytes().all(|b| b == b'0' || b == b'1') && opt != "000" {
                    cfg.wallhaven_categories = opt.to_string();
                }
            }
        } else if id == "pexels" || id == "pexelsphoto" {
            if let Some(key) = payload.get("key").and_then(Value::as_str) {
                self.moving().set_pexels_key(key)?;
            }
        } else if id == "reddit" {
            if let Some(opt) = payload.get("option").and_then(Value::as_str) {
                let cleaned = sanitize_subreddits(opt);
                if cleaned.is_empty() {
                    return fail("enter at least one valid subreddit name");
                }
                cfg.reddit_subreddits = cleaned;
            }
        }
        self.save_config(&cfg)
    }

    pub fn clear_credentials(&self, id: &str) -> Result<()> {
        match id {
            "wallhaven" => self.walls().set_account("", ""),
            "pexels" | "pexelsphoto" => self.moving().set_pexels_key(""),
            _ => Ok(()),
        }
    }

    pub fn add_custom(&self, name: &str, kind: &str, location: &str) -> Result<CustomSource> {
        let name = name.trim();
        let location = location.trim();
        if name.is_empty() {
            return fail("aggregator name cannot be empty");
        }
        if kind != "folder" && kind != "feed" {
            return fail("custom aggregator kind must be folder or feed");
        }
        let resolved_loc = if kind == "folder" {
            let expanded = self.ctx.expand(location)?;
            if !expanded.is_dir() {
                return fail(format!("folder not found: {}", expanded.display()));
            }
            expanded.to_string_lossy().to_string()
        } else {
            if !location.starts_with("https://") || location.len() > 500 || location.contains(char::is_whitespace) {
                return fail("feed URL must start with https:// and contain no spaces");
            }
            location.to_string()
        };

        let mut cfg = self.load_config();
        let slug_part: String = crate::made_themes::slug(name)
            .replace('-', "_")
            .chars()
            .take(18)
            .collect();
        let base = format!("custom_{slug_part}");
        let mut id = base.clone();
        let mut n = 2;
        while cfg.custom.iter().any(|c| c.id == id) {
            id = format!("{base}_{n}");
            n += 1;
        }
        let item = CustomSource {
            id,
            name: name.to_string(),
            kind: kind.to_string(),
            location: resolved_loc,
            enabled: true,
        };
        cfg.custom.push(item.clone());
        self.save_config(&cfg)?;
        Ok(item)
    }

    pub fn remove_custom(&self, id: &str) -> Result<()> {
        let mut cfg = self.load_config();
        let before = cfg.custom.len();
        cfg.custom.retain(|c| c.id != id);
        if cfg.custom.len() == before {
            return fail(format!("custom aggregator {id} not found"));
        }
        self.save_config(&cfg)
    }

    pub fn test_source(&self, id: &str) -> HealthResult {
        let started = Instant::now();
        let res: Result<String> = match id {
            "wallhaven" => self
                .walls()
                .search("", Sort::Top, 1, None)
                .map(|p| format!("Ready · {} pictures available", p.total)),
            "reddit" => {
                let cfg = self.load_config();
                let subs = if cfg.reddit_subreddits.is_empty() {
                    DEFAULT_SUBREDDITS
                } else {
                    &cfg.reddit_subreddits
                };
                self.search_reddit(subs, "", "top", 1)
                    .map(|items| format!("Ready · {} posts found", items.len()))
            }
            "openverse" => self
                .moving()
                .search(Provider::Openverse, "landscape", 1)
                .map(|items| format!("Ready · {} results", items.len())),
            "pexelsphoto" => {
                if !self.moving().has_pexels_key() {
                    return HealthResult {
                        id: id.into(),
                        ok: false,
                        state: "needs_key".into(),
                        message: "Add your free Pexels API key to enable searches".into(),
                        latency_ms: started.elapsed().as_millis() as u64,
                    };
                }
                self.moving()
                    .search(Provider::PexelsPhoto, "", 1)
                    .map(|items| format!("Ready · {} curated photos", items.len()))
            }
            "pexels" => {
                if !self.moving().has_pexels_key() {
                    return HealthResult {
                        id: id.into(),
                        ok: false,
                        state: "needs_key".into(),
                        message: "Add your free Pexels API key to enable video searches".into(),
                        latency_ms: started.elapsed().as_millis() as u64,
                    };
                }
                self.moving()
                    .search(Provider::Pexels, "", 1)
                    .map(|items| format!("Ready · {} popular clips", items.len()))
            }
            "wallpaper_engine" => {
                match crate::wallpaper_engine::WallpaperEngine::from_env() {
                    Ok(we) => {
                        let st = we.status();
                        if !st.steam_signed_in || !st.owned {
                            return HealthResult {
                                id: id.into(),
                                ok: false,
                                state: "needs_steam".into(),
                                message: st.summary,
                                latency_ms: started.elapsed().as_millis() as u64,
                            };
                        }
                        Ok(st.summary)
                    }
                    Err(e) => Err(e),
                }
            }
            "motionbgs" => self
                .moving()
                .search(Provider::MotionBgs, "", 1)
                .map(|items| format!("Ready · {} animated wallpapers", items.len())),
            other => {
                let cfg = self.load_config();
                if let Some(c) = cfg.custom.iter().find(|c| c.id == other) {
                    self.search_custom(c, "", 1)
                        .map(|items| format!("Ready · {} items", items.len()))
                } else {
                    fail(format!("unknown aggregator {other}"))
                }
            }
        };
        let latency_ms = started.elapsed().as_millis() as u64;
        match res {
            Ok(msg) => HealthResult {
                id: id.into(),
                ok: true,
                state: "ready".into(),
                message: msg,
                latency_ms,
            },
            Err(e) => HealthResult {
                id: id.into(),
                ok: false,
                state: "error".into(),
                message: e.to_string(),
                latency_ms,
            },
        }
    }

    /// Unified search across one aggregator or all enabled aggregators.
    pub fn discover(&self, q: &DiscoverQuery) -> Result<DiscoverPage> {
        let cfg = self.load_config();
        let all_sources = self.list();
        let page = q.page.max(1);
        let want_media = q.media.as_str();

        let targets: Vec<SourceInfo> = if !q.source.is_empty() && q.source != "all" {
            all_sources
                .into_iter()
                .filter(|s| s.id == q.source)
                .collect()
        } else {
            all_sources
                .into_iter()
                .filter(|s| {
                    s.enabled
                        && (want_media.is_empty()
                            || want_media == "all"
                            || s.media == want_media)
                        && (s.auth_kind != "required_key" || s.has_key)
                })
                .collect()
        };

        if targets.is_empty() {
            return fail("no enabled aggregators match this filter — enable one in the Aggregators tab");
        }

        let mut items = Vec::new();
        let mut warnings = Vec::new();
        let mut max_last_page = page;
        let mut has_more = false;
        let mut out_seed: Option<String> = None;

        for src in &targets {
            match self.search_one(src, &cfg, q) {
                Ok((mut found, lp, more, seed)) => {
                    max_last_page = max_last_page.max(lp);
                    has_more |= more;
                    if out_seed.is_none() {
                        out_seed = seed;
                    }
                    items.append(&mut found);
                }
                Err(e) => {
                    warnings.push(format!("{}: {e}", src.name));
                }
            }
        }

        if items.is_empty() && !warnings.is_empty() && targets.len() == 1 {
            return fail(warnings.join("; "));
        }

        Ok(DiscoverPage {
            page,
            last_page: max_last_page,
            has_more,
            seed: out_seed,
            items,
            warnings,
        })
    }

    fn search_one(
        &self,
        src: &SourceInfo,
        cfg: &SourcesConfig,
        q: &DiscoverQuery,
    ) -> Result<(Vec<DiscoverItem>, u32, bool, Option<String>)> {
        let page = q.page.max(1);
        match src.id.as_str() {
            "wallhaven" => {
                let sort = Sort::parse(&q.sort).unwrap_or(Sort::Top);
                let cats = if q.categories.len() == 3 {
                    q.categories.as_str()
                } else if cfg.wallhaven_categories.len() == 3 {
                    cfg.wallhaven_categories.as_str()
                } else {
                    "111"
                };
                let seed = (!q.seed.is_empty()).then_some(q.seed.as_str());
                let res = self.walls().search_filtered(
                    &q.query, sort, page, seed, cats, &q.atleast, &q.ratios, &q.color,
                )?;
                let more = res.page < res.last_page;
                let items = res
                    .wallpapers
                    .into_iter()
                    .map(|w| DiscoverItem {
                        source: "wallhaven".into(),
                        source_name: "Wallhaven".into(),
                        id: w.id,
                        media: "still".into(),
                        title: format!("{} × {}", w.width, w.height),
                        page: w.page,
                        download_url: String::new(),
                        thumb: w.thumb,
                        saved: w.saved,
                        width: w.width,
                        height: w.height,
                        size: w.size,
                        colors: w.colors,
                    })
                    .collect();
                Ok((items, res.last_page, more, res.seed))
            }
            "openverse" | "pexelsphoto" | "pexels" | "motionbgs" => {
                let provider = Provider::parse(&src.id)?;
                let clips = self.moving().search(provider, &q.query, page)?;
                let more = !clips.is_empty() && page < 20;
                let items = clips
                    .into_iter()
                    .map(|c| DiscoverItem {
                        source: src.id.clone(),
                        source_name: src.name.clone(),
                        id: c.id,
                        media: src.media.clone(),
                        title: c.title,
                        page: c.page,
                        download_url: String::new(),
                        thumb: c.thumb,
                        saved: c.saved,
                        width: 0,
                        height: 0,
                        size: 0,
                        colors: Vec::new(),
                    })
                    .collect();
                Ok((items, if more { page + 1 } else { page }, more, None))
            }
            "wallpaper_engine" => {
                let we = crate::wallpaper_engine::WallpaperEngine::from_env()?;
                let projects = we.list(&q.query)?;
                let items = projects
                    .into_iter()
                    .map(|p| DiscoverItem {
                        source: "wallpaper_engine".into(),
                        source_name: format!("Wallpaper Engine · {}", p.kind),
                        id: p.id.clone(),
                        media: "moving".into(),
                        title: p.title,
                        page: format!(
                            "https://steamcommunity.com/sharedfiles/filedetails/?id={}",
                            p.id
                        ),
                        download_url: p.entry_file.to_string_lossy().into_owned(),
                        thumb: p.preview,
                        saved: Some(p.entry_file),
                        width: 0,
                        height: 0,
                        size: 0,
                        colors: Vec::new(),
                    })
                    .collect();
                Ok((items, page, false, None))
            }
            "reddit" => {
                let subs = if cfg.reddit_subreddits.trim().is_empty() {
                    DEFAULT_SUBREDDITS
                } else {
                    cfg.reddit_subreddits.as_str()
                };
                let items = self.search_reddit(subs, &q.query, &q.sort, page)?;
                Ok((items, page, false, None))
            }
            other => {
                let custom = cfg
                    .custom
                    .iter()
                    .find(|c| c.id == other)
                    .ok_or_else(|| Error(format!("aggregator {other} not found")))?;
                let items = self.search_custom(custom, &q.query, page)?;
                Ok((items, page, false, None))
            }
        }
    }

    fn search_reddit(
        &self,
        subreddits: &str,
        query: &str,
        sort: &str,
        page: u32,
    ) -> Result<Vec<DiscoverItem>> {
        if page > 1 {
            return Ok(Vec::new());
        }
        let multi = subreddits
            .split(',')
            .map(str::trim)
            .filter(|s| !s.is_empty())
            .collect::<Vec<_>>()
            .join("+");
        let listing = match sort {
            "latest" => "new",
            _ => "top",
        };
        let url = if query.trim().is_empty() {
            format!("https://www.reddit.com/r/{multi}/{listing}.json?t=month&limit=40&raw_json=1")
        } else {
            let encoded = encode_url(query.trim());
            format!(
                "https://www.reddit.com/r/{multi}/search.json?q={encoded}&restrict_sr=1&sort={listing}&t=year&limit=40&raw_json=1"
            )
        };
        let body = get_with("Reddit", &url, None, MAX_FEED)?;
        let v: Value = serde_json::from_slice(&body)
            .map_err(|_| Error("Reddit sent something unexpected".into()))?;
        let saved = self.walls().saved();
        let cache = self.ctx.cache.join("sources");
        let _ = fs::create_dir_all(&cache);
        let mut items = Vec::new();

        for child in v
            .pointer("/data/children")
            .and_then(Value::as_array)
            .into_iter()
            .flatten()
        {
            let d = &child["data"];
            if d.get("over_18").and_then(Value::as_bool).unwrap_or(true) {
                continue;
            }
            let Some(id) = d.get("id").and_then(Value::as_str) else {
                continue;
            };
            if !(3..=16).contains(&id.len()) || !id.bytes().all(|b| b.is_ascii_alphanumeric()) {
                continue;
            }
            let Some(img_url) = d.get("url_overridden_by_dest").or_else(|| d.get("url")).and_then(Value::as_str) else {
                continue;
            };
            if !allowed_reddit_image(img_url) {
                continue;
            }
            let title = d
                .get("title")
                .and_then(Value::as_str)
                .unwrap_or("Reddit wallpaper")
                .to_string();
            let sub = d
                .get("subreddit_name_prefixed")
                .and_then(Value::as_str)
                .unwrap_or("r/wallpapers");
            let permalink = d
                .get("permalink")
                .and_then(Value::as_str)
                .map(|p| format!("https://www.reddit.com{p}"))
                .unwrap_or_else(|| format!("https://redd.it/{id}"));
            let width = d
                .pointer("/preview/images/0/source/width")
                .and_then(Value::as_u64)
                .unwrap_or(0) as u32;
            let height = d
                .pointer("/preview/images/0/source/height")
                .and_then(Value::as_u64)
                .unwrap_or(0) as u32;
            // Pick a medium preview thumbnail when available for fast grid rendering.
            let thumb_url = d
                .pointer("/preview/images/0/resolutions")
                .and_then(Value::as_array)
                .and_then(|arr| {
                    arr.iter()
                        .find(|r| r.get("width").and_then(Value::as_u64).unwrap_or(0) >= 320)
                        .or_else(|| arr.last())
                })
                .and_then(|r| r.get("url"))
                .and_then(Value::as_str)
                .unwrap_or(img_url);
            let thumb = cache_thumb(&cache, &format!("reddit-{id}"), thumb_url);
            let saved_path = saved
                .iter()
                .find(|s| s.id == id && s.file.file_name().is_some_and(|n| n.to_string_lossy().starts_with("reddit-")))
                .map(|s| s.file.clone());
            items.push(DiscoverItem {
                source: "reddit".into(),
                source_name: format!("Reddit · {sub}"),
                id: id.to_string(),
                media: "still".into(),
                title,
                page: permalink,
                download_url: img_url.to_string(),
                thumb,
                saved: saved_path,
                width,
                height,
                size: 0,
                colors: Vec::new(),
            });
            if items.len() >= 24 {
                break;
            }
        }
        Ok(items)
    }

    fn search_custom(
        &self,
        custom: &CustomSource,
        query: &str,
        page: u32,
    ) -> Result<Vec<DiscoverItem>> {
        if page > 1 {
            return Ok(Vec::new());
        }
        let needle = query.trim().to_ascii_lowercase();
        if custom.kind == "folder" {
            let dir = PathBuf::from(&custom.location);
            let mut items = Vec::new();
            for entry in fs::read_dir(&dir).at(&dir)?.flatten() {
                let p = entry.path();
                if !p.is_file() {
                    continue;
                }
                let ext = p
                    .extension()
                    .and_then(|e| e.to_str())
                    .map(str::to_ascii_lowercase)
                    .unwrap_or_default();
                let media = if matches!(ext.as_str(), "jpg" | "jpeg" | "png" | "webp") {
                    "still"
                } else if matches!(ext.as_str(), "mp4" | "webm") {
                    "moving"
                } else {
                    continue;
                };
                let name = p
                    .file_stem()
                    .map(|s| s.to_string_lossy().to_string())
                    .unwrap_or_default();
                if !needle.is_empty() && !name.to_ascii_lowercase().contains(&needle) {
                    continue;
                }
                let id = short_hash(&p.to_string_lossy());
                items.push(DiscoverItem {
                    source: custom.id.clone(),
                    source_name: custom.name.clone(),
                    id,
                    media: media.into(),
                    title: name,
                    page: String::new(),
                    download_url: p.to_string_lossy().to_string(),
                    thumb: Some(p.clone()),
                    saved: Some(p),
                    width: 0,
                    height: 0,
                    size: entry.metadata().map(|m| m.len()).unwrap_or(0),
                    colors: Vec::new(),
                });
                if items.len() >= 60 {
                    break;
                }
            }
            items.sort_by(|a, b| a.title.cmp(&b.title));
            return Ok(items);
        }

        // Custom HTTPS JSON or RSS/Atom image feed
        let body = get_with(&custom.name, &custom.location, None, MAX_FEED)?;
        let cache = self.ctx.cache.join("sources");
        let _ = fs::create_dir_all(&cache);
        let saved = self.walls().saved();
        let mut raw_entries: Vec<(String, String, String)> = Vec::new(); // (title, img_url, page_url)

        if let Ok(json) = serde_json::from_slice::<Value>(&body) {
            let arr = json
                .as_array()
                .or_else(|| json.get("items").and_then(Value::as_array))
                .or_else(|| json.get("data").and_then(Value::as_array))
                .or_else(|| json.get("wallpapers").and_then(Value::as_array));
            if let Some(list) = arr {
                for entry in list {
                    let img = entry
                        .get("hdurl")
                        .or_else(|| entry.get("image"))
                        .or_else(|| entry.get("url"))
                        .or_else(|| entry.get("src"))
                        .and_then(Value::as_str)
                        .unwrap_or("");
                    if !img.starts_with("https://") {
                        continue;
                    }
                    let title = entry
                        .get("title")
                        .or_else(|| entry.get("name"))
                        .and_then(Value::as_str)
                        .unwrap_or("Feed wallpaper")
                        .to_string();
                    let page_url = entry
                        .get("page")
                        .or_else(|| entry.get("link"))
                        .and_then(Value::as_str)
                        .unwrap_or(img)
                        .to_string();
                    raw_entries.push((title, img.to_string(), page_url));
                }
            } else if let Some(img) = json
                .get("hdurl")
                .or_else(|| json.get("url"))
                .and_then(Value::as_str)
                .filter(|u| u.starts_with("https://"))
            {
                let title = json
                    .get("title")
                    .and_then(Value::as_str)
                    .unwrap_or(&custom.name)
                    .to_string();
                raw_entries.push((title, img.to_string(), custom.location.clone()));
            }
        } else {
            // Simple RSS / Atom XML image extraction (<enclosure url="..."> / <media:content url="...">)
            let text = String::from_utf8_lossy(&body);
            for chunk in text.split("url=\"").skip(1) {
                if let Some(url) = chunk.split('"').next() {
                    if url.starts_with("https://") && looks_like_image_url(url) {
                        raw_entries.push((custom.name.clone(), url.to_string(), custom.location.clone()));
                    }
                }
            }
        }

        let mut items = Vec::new();
        for (title, img_url, page_url) in raw_entries {
            if !needle.is_empty() && !title.to_ascii_lowercase().contains(&needle) {
                continue;
            }
            let id = short_hash(&img_url);
            let prefix = format!("{}-{id}.", custom.id);
            let saved_path = saved
                .iter()
                .find(|s| s.file.file_name().is_some_and(|n| n.to_string_lossy().starts_with(&prefix)))
                .map(|s| s.file.clone());
            let thumb = cache_thumb(&cache, &format!("{}-{id}", custom.id), &img_url);
            items.push(DiscoverItem {
                source: custom.id.clone(),
                source_name: custom.name.clone(),
                id,
                media: "still".into(),
                title,
                page: page_url,
                download_url: img_url,
                thumb,
                saved: saved_path,
                width: 0,
                height: 0,
                size: 0,
                colors: Vec::new(),
            });
            if items.len() >= 24 {
                break;
            }
        }
        Ok(items)
    }

    /// Saves an item from ANY aggregator into Origami's library (without applying).
    pub fn save_item(&self, source: &str, id: &str, download_url: &str) -> Result<PathBuf> {
        match source {
            "wallhaven" => self.walls().save(id),
            "openverse" | "pexelsphoto" | "pexels" | "motionbgs" => {
                self.moving().download(Provider::parse(source)?, id)
            }
            "wallpaper_engine" => {
                let we = crate::wallpaper_engine::WallpaperEngine::from_env()?;
                let projects = we.list("")?;
                let proj = projects
                    .into_iter()
                    .find(|p| p.id == id)
                    .ok_or_else(|| Error(format!("Wallpaper Engine item {id:?} was not found")))?;
                if proj.kind != "video" {
                    return Ok(proj.entry_file);
                }
                let ext = proj
                    .entry_file
                    .extension()
                    .and_then(|e| e.to_str())
                    .unwrap_or("mp4")
                    .to_ascii_lowercase();
                let safe_id: String = id
                    .chars()
                    .filter(|c| c.is_ascii_alphanumeric() || *c == '_' || *c == '-')
                    .take(48)
                    .collect();
                let dir = self.walls().folder();
                fs::create_dir_all(&dir).at(&dir)?;
                let dst = dir.join(format!("steamwe-{safe_id}.{ext}"));
                if !dst.is_file() {
                    fs::copy(&proj.entry_file, &dst).at(&dst)?;
                }
                if let Some(preview) = proj.preview.as_ref().filter(|p| p.is_file()) {
                    if let Some(pext) = preview
                        .extension()
                        .and_then(|e| e.to_str())
                        .map(str::to_ascii_lowercase)
                        .filter(|e| matches!(e.as_str(), "jpg" | "jpeg" | "png" | "webp"))
                    {
                        let thumb_dir = self.ctx.cache.join("moving");
                        if fs::create_dir_all(&thumb_dir).is_ok() {
                            let thumb_dst = thumb_dir.join(format!("steamwe-{safe_id}.{pext}"));
                            if !thumb_dst.is_file() {
                                let _ = fs::copy(preview, &thumb_dst);
                            }
                        }
                    }
                }
                Ok(dst)
            }
            "reddit" => {
                if !allowed_reddit_image(download_url) {
                    return fail("unsupported Reddit image URL");
                }
                self.download_direct("reddit", id, download_url)
            }
            other if other.starts_with("custom_") => {
                let p = Path::new(download_url);
                if p.is_file() {
                    // Local folder file: copy into library using clean prefix
                    let bytes = fs::read(p).at(p)?;
                    let ext = picture_kind(&bytes)
                        .ok_or_else(|| Error("that file is not a JPEG, PNG or WebP picture".into()))?;
                    let dir = self.walls().folder();
                    fs::create_dir_all(&dir).at(&dir)?;
                    let dst = dir.join(format!("{other}-{id}.{ext}"));
                    fs::write(&dst, &bytes).at(&dst)?;
                    return Ok(dst);
                }
                if !download_url.starts_with("https://") {
                    return fail("custom feed item URL must be HTTPS");
                }
                self.download_direct(other, id, download_url)
            }
            other => fail(format!("unknown aggregator {other}")),
        }
    }

    /// Downloads (if needed) and applies an item from ANY aggregator as the desktop wallpaper.
    pub fn apply_item(&self, source: &str, id: &str, download_url: &str) -> Result<PathBuf> {
        if source == "wallpaper_engine" {
            let we = crate::wallpaper_engine::WallpaperEngine::from_env()?;
            let _ = we.apply(id)?;
            return Ok(PathBuf::from(download_url));
        }
        // Local folder sources can apply directly without duplicating into library
        if source.starts_with("custom_") {
            let p = Path::new(download_url);
            if p.is_file() {
                self.desktop.set_background(p)?;
                return Ok(p.to_path_buf());
            }
        }
        let file = self.save_item(source, id, download_url)?;
        self.walls().use_saved(&file)?;
        Ok(file)
    }

    fn download_direct(&self, source: &str, id: &str, url: &str) -> Result<PathBuf> {
        let safe_id: String = id
            .chars()
            .filter(|c| c.is_ascii_alphanumeric() || *c == '_')
            .take(48)
            .collect();
        if safe_id.is_empty() {
            return fail("invalid wallpaper id");
        }
        let prefix = format!("{source}-{safe_id}.");
        if let Some(s) = self.walls().saved().into_iter().find(|s| {
            s.file
                .file_name()
                .is_some_and(|n| n.to_string_lossy().starts_with(&prefix))
        }) {
            return Ok(s.file);
        }
        let bytes = get_with(source, url, None, MAX_IMAGE)?;
        let ext = picture_kind(&bytes)
            .ok_or_else(|| Error("the downloaded file was not a JPEG, PNG or WebP picture".into()))?;
        let dir = self.walls().folder();
        fs::create_dir_all(&dir).at(&dir)?;
        let file = dir.join(format!("{source}-{safe_id}.{ext}"));
        let part = dir.join(format!(".{source}-{safe_id}.part"));
        fs::write(&part, &bytes).at(&part)?;
        fs::rename(&part, &file).at(&file)?;
        Ok(file)
    }
}

fn sanitize_subreddits(raw: &str) -> String {
    raw.split(|c: char| c == ',' || c == '+' || c.is_whitespace())
        .map(|s| s.trim().trim_start_matches("r/").trim_start_matches("/r/"))
        .filter(|s| {
            !s.is_empty()
                && s.len() <= 32
                && s.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'_')
        })
        .collect::<Vec<_>>()
        .join(",")
}

fn allowed_reddit_image(url: &str) -> bool {
    let lower = url.to_ascii_lowercase();
    let host_ok = lower.starts_with("https://i.redd.it/")
        || lower.starts_with("https://i.imgur.com/")
        || lower.starts_with("https://preview.redd.it/");
    host_ok && looks_like_image_url(&lower)
}

fn looks_like_image_url(url: &str) -> bool {
    let base = url.split('?').next().unwrap_or(url).to_ascii_lowercase();
    base.ends_with(".jpg")
        || base.ends_with(".jpeg")
        || base.ends_with(".png")
        || base.ends_with(".webp")
}

fn short_hash(s: &str) -> String {
    crate::hypr::fingerprint(s)
}

fn encode_url(s: &str) -> String {
    let mut out = String::new();
    for b in s.bytes() {
        if b.is_ascii_alphanumeric() || b"-_.~".contains(&b) {
            out.push(b as char);
        } else {
            out.push_str(&format!("%{b:02X}"));
        }
    }
    out
}

fn cache_thumb(cache: &Path, stem: &str, url: &str) -> Option<PathBuf> {
    for ext in ["jpg", "png", "webp"] {
        let p = cache.join(format!("{stem}.{ext}"));
        if p.is_file() {
            return Some(p);
        }
    }
    if !url.starts_with("https://") {
        return None;
    }
    let bytes = get_with("thumbnail", url, None, 4 * 1024 * 1024).ok()?;
    let ext = picture_kind(&bytes)?;
    let p = cache.join(format!("{stem}.{ext}"));
    let _ = fs::write(&p, &bytes);
    Some(p)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn subreddits_and_reddit_urls_are_checked() {
        assert_eq!(
            sanitize_subreddits("r/wallpapers, MinimalWallpaper, ../evil, EarthPorn"),
            "wallpapers,MinimalWallpaper,EarthPorn"
        );
        assert!(allowed_reddit_image("https://i.redd.it/abc123.jpg"));
        assert!(allowed_reddit_image("https://i.imgur.com/xyz.png?width=1920"));
        assert!(!allowed_reddit_image("http://i.redd.it/abc123.jpg"));
        assert!(!allowed_reddit_image("https://evil.example/a.jpg"));
        assert!(!allowed_reddit_image("https://i.redd.it/abc123.gif"));
    }
}

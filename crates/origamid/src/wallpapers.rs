//! Wallpapers from Wallhaven, safe for work only.
//!
//! Wallhaven answers without a key; a key (with its owner's username) also
//! opens the user's collections. Every search asks for SFW pictures only
//! (`purity=100`), and anything that comes back marked otherwise is dropped,
//! key or not. Thumbnails are cached in Origami's cache folder; a picture
//! picked as the background is downloaded into Origami's data folder and
//! handed to Omarchy (`omarchy theme bg set`). Nothing is written anywhere
//! else, so uninstalling takes the downloads too, after putting back the
//! background that was there before Origami set one (or moving them to
//! ~/Pictures/Wallpapers when the user keeps them).
//!
//! The network is reached through `curl`, HTTPS only, with timeouts and size
//! limits; the key is passed on curl's standard input, never its arguments,
//! so it doesn't show in the process list. `ORIGAMI_CURL` names another curl
//! (tests).

use std::env;
use std::fs;
use std::io::Write;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

use serde::{Deserialize, Serialize};
use serde_json::Value;

use crate::ctx::Ctx;
use crate::desktop::{find_in_path, Desktop};
use crate::error::{fail, At, Error, Result};

const API: &str = "https://wallhaven.cc/api/v1";
const AGENT: &str = "Origami/0.1 (+https://github.com/ShaddickDev/Origami)";
/// The biggest picture Origami downloads.
const MAX_PICTURE: u64 = 64 * 1024 * 1024;
const MAX_ANSWER: u64 = 4 * 1024 * 1024;
const MAX_THUMB: u64 = 2 * 1024 * 1024;

/// How a search is ordered.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Sort {
    Top,
    Latest,
    Random,
    Views,
    Favourites,
    Relevance,
}

impl Sort {
    pub fn parse(s: &str) -> Result<Sort> {
        Ok(match s {
            "" | "top" => Sort::Top,
            "latest" => Sort::Latest,
            "random" => Sort::Random,
            "views" => Sort::Views,
            "favourites" | "favorites" => Sort::Favourites,
            "relevance" => Sort::Relevance,
            _ => {
                return fail(format!(
                    "{s:?}: sort by top, latest, random, views, favourites or relevance"
                ))
            }
        })
    }

    fn query(self) -> &'static str {
        match self {
            Sort::Top => "sorting=toplist&topRange=1M",
            Sort::Latest => "sorting=date_added",
            Sort::Random => "sorting=random",
            Sort::Views => "sorting=views",
            Sort::Favourites => "sorting=favorites",
            Sort::Relevance => "sorting=relevance",
        }
    }
}

/// A picture on Wallhaven.
#[derive(Clone, Debug, Serialize, PartialEq)]
pub struct Wallpaper {
    pub id: String,
    /// Its page on Wallhaven, which credits where it came from.
    pub page: String,
    pub width: u32,
    pub height: u32,
    pub colors: Vec<String>,
    pub size: u64,
    /// The cached thumbnail, when it could be fetched.
    pub thumb: Option<PathBuf>,
    /// The downloaded picture, when it already is.
    pub saved: Option<PathBuf>,
    #[serde(skip)]
    full: String,
}

#[derive(Clone, Debug, Serialize, PartialEq)]
pub struct Page {
    pub page: u32,
    pub last_page: u32,
    pub total: u64,
    /// Repeats a random order when the next page is asked for.
    pub seed: Option<String>,
    pub wallpapers: Vec<Wallpaper>,
}

/// A collection of the user's, with a key.
#[derive(Clone, Debug, Serialize, PartialEq)]
pub struct Collection {
    pub id: u64,
    pub label: String,
    pub count: u64,
}

/// A downloaded picture or video.
#[derive(Clone, Debug, Serialize, PartialEq)]
pub struct Saved {
    pub id: String,
    pub file: PathBuf,
    pub page: String,
    pub current: bool,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub thumb: Option<PathBuf>,
}

#[derive(Default, Serialize, Deserialize)]
struct Account {
    #[serde(default)]
    username: String,
    #[serde(default)]
    key: String,
}

#[derive(Default, Serialize, Deserialize)]
struct Remembered {
    /// The background before Origami first set one, put back on uninstall.
    #[serde(default)]
    before: Option<PathBuf>,
}

/// What the app shows about the account: never the key itself.
#[derive(Clone, Debug, Serialize, PartialEq)]
pub struct AccountInfo {
    pub username: String,
    pub key: bool,
}

pub struct Wallpapers {
    ctx: Ctx,
    desktop: Desktop,
}

/// A Wallhaven picture id: a few lowercase letters and digits.
pub fn valid_id(id: &str) -> bool {
    (4..=16).contains(&id.len())
        && id
            .bytes()
            .all(|b| b.is_ascii_lowercase() || b.is_ascii_digit())
}

fn encode(s: &str) -> String {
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

/// A JPEG, PNG or WebP, by its first bytes: anything else is not kept.
pub(crate) fn picture_kind(bytes: &[u8]) -> Option<&'static str> {
    if bytes.starts_with(&[0xFF, 0xD8, 0xFF]) {
        Some("jpg")
    } else if bytes.starts_with(b"\x89PNG\r\n\x1a\n") {
        Some("png")
    } else if bytes.len() >= 12 && &bytes[..4] == b"RIFF" && &bytes[8..12] == b"WEBP" {
        Some("webp")
    } else {
        None
    }
}

pub(crate) fn curl() -> Result<PathBuf> {
    env::var_os("ORIGAMI_CURL")
        .map(PathBuf::from)
        .or_else(|| find_in_path("curl"))
        .ok_or_else(|| Error("wallpapers need curl, which isn't installed".into()))
}

pub(crate) fn base_args(max: u64) -> Vec<String> {
    [
        "--silent",
        "--show-error",
        "--fail",
        "--globoff",
        "--location",
        "--proto",
        "=https",
        "--proto-redir",
        "=https",
        "--max-redirs",
        "3",
        "--connect-timeout",
        "10",
        "--max-time",
        "120",
        "--user-agent",
        AGENT,
    ]
    .iter()
    .map(|s| s.to_string())
    .chain(["--max-filesize".to_string(), max.to_string()])
    .collect()
}

/// Fetches one URL, sending the key (if any) on standard input.
fn get(url: &str, key: Option<&str>, max: u64) -> Result<Vec<u8>> {
    get_from("Wallhaven", url, key, max)
}

/// Fetches one URL from a site, named in what goes wrong.
pub(crate) fn get_from(site: &str, url: &str, key: Option<&str>, max: u64) -> Result<Vec<u8>> {
    get_with(
        site,
        url,
        key.map(|k| format!("X-API-Key: {k}")).as_deref(),
        max,
    )
}

/// Fetches one URL, sending one header (a key) on standard input, never on
/// the command line where other users could read it.
pub(crate) fn get_with(site: &str, url: &str, header: Option<&str>, max: u64) -> Result<Vec<u8>> {
    let key = header;
    let mut args = base_args(max);
    if key.is_some() {
        args.extend(["--header".into(), "@-".into()]);
    }
    args.push(url.into());
    let mut child = Command::new(curl()?)
        .args(&args)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()
        .map_err(|e| Error(format!("could not run curl: {e}")))?;
    if let Some(mut stdin) = child.stdin.take() {
        if let Some(h) = key {
            let _ = writeln!(stdin, "{h}");
        }
    }
    let out = child.wait_with_output()?;
    if !out.status.success() {
        let why = String::from_utf8_lossy(&out.stderr).trim().to_string();
        return Err(Error(if why.contains("401") {
            format!("{site} didn't accept the API key")
        } else if why.contains("429") {
            format!("{site} asks to slow down: try again in a minute")
        } else if why.is_empty() {
            format!("{site} couldn't be reached")
        } else {
            format!("{site} couldn't be reached: {why}")
        }));
    }
    Ok(out.stdout)
}

fn wallpaper_from(v: &Value) -> Option<Wallpaper> {
    let id = v.get("id")?.as_str()?.to_string();
    // Safe for work only, whatever was asked.
    if !valid_id(&id) || v.get("purity")?.as_str()? != "sfw" {
        return None;
    }
    let full = v.get("path")?.as_str()?.to_string();
    if !full.starts_with("https://w.wallhaven.cc/full/") {
        return None;
    }
    let colors = v
        .get("colors")
        .and_then(Value::as_array)
        .map(|a| {
            a.iter()
                .filter_map(Value::as_str)
                .map(String::from)
                .collect()
        })
        .unwrap_or_default();
    Some(Wallpaper {
        page: format!("https://wallhaven.cc/w/{id}"),
        width: v.get("dimension_x").and_then(Value::as_u64).unwrap_or(0) as u32,
        height: v.get("dimension_y").and_then(Value::as_u64).unwrap_or(0) as u32,
        size: v.get("file_size").and_then(Value::as_u64).unwrap_or(0),
        colors,
        thumb: None,
        saved: None,
        full,
        id,
    })
}

fn thumb_url(id: &str) -> String {
    format!("https://th.wallhaven.cc/small/{}/{id}.jpg", &id[..2])
}

impl Wallpapers {
    pub fn new(ctx: Ctx, desktop: Desktop) -> Wallpapers {
        Wallpapers { ctx, desktop }
    }

    pub fn from_env() -> Result<Wallpapers> {
        Ok(Wallpapers::new(Ctx::from_env()?, Desktop::from_env()))
    }

    pub fn folder(&self) -> PathBuf {
        self.ctx.data.join("wallpapers")
    }

    fn thumbs(&self) -> PathBuf {
        self.ctx.cache.join("wallhaven")
    }

    fn account_file(&self) -> PathBuf {
        self.ctx.config.join("wallhaven.json")
    }

    fn remembered_file(&self) -> PathBuf {
        self.ctx.state.join("wallpapers.json")
    }

    fn account(&self) -> Account {
        fs::read(self.account_file())
            .ok()
            .and_then(|b| serde_json::from_slice(&b).ok())
            .unwrap_or_default()
    }

    fn key(&self) -> Option<String> {
        Some(self.account().key).filter(|k| !k.is_empty())
    }

    pub fn account_info(&self) -> AccountInfo {
        let a = self.account();
        AccountInfo {
            username: a.username,
            key: !a.key.is_empty(),
        }
    }

    /// Keeps the key (readable by the user alone) and the username its
    /// collections are listed under.
    pub fn set_account(&self, username: &str, key: &str) -> Result<()> {
        let username = username.trim();
        let key = key.trim();
        if username.len() > 64
            || !username
                .bytes()
                .all(|b| b.is_ascii_alphanumeric() || b"-_.".contains(&b))
        {
            return fail("that isn't a Wallhaven username");
        }
        if key.len() > 128 || !key.bytes().all(|b| b.is_ascii_alphanumeric()) {
            return fail("that isn't a Wallhaven API key: it's letters and digits, from Wallhaven's account settings");
        }
        let f = self.account_file();
        if username.is_empty() && key.is_empty() {
            return match fs::remove_file(&f) {
                Err(e) if e.kind() != std::io::ErrorKind::NotFound => Err(e).at(&f),
                _ => Ok(()),
            };
        }
        fs::create_dir_all(&self.ctx.config).at(&self.ctx.config)?;
        let text = serde_json::to_vec_pretty(&Account {
            username: username.into(),
            key: key.into(),
        })?;
        let tmp = f.with_extension("tmp");
        {
            use std::os::unix::fs::OpenOptionsExt;
            let mut file = fs::OpenOptions::new()
                .write(true)
                .create(true)
                .truncate(true)
                .mode(0o600)
                .open(&tmp)
                .at(&tmp)?;
            file.write_all(&text).at(&tmp)?;
        }
        fs::rename(&tmp, &f).at(&f)
    }

    /// One page of a search; an empty query lists them all.
    pub fn search(&self, query: &str, sort: Sort, page: u32, seed: Option<&str>) -> Result<Page> {
        self.search_filtered(query, sort, page, seed, "111", "", "", "")
    }

    /// One page of a Wallhaven search with optional categories (3-bit string like "111"),
    /// minimum resolution ("1920x1080"), aspect ratio ("16x9"), and hex color ("336699").
    #[allow(clippy::too_many_arguments)]
    pub fn search_filtered(
        &self,
        query: &str,
        sort: Sort,
        page: u32,
        seed: Option<&str>,
        categories: &str,
        atleast: &str,
        ratios: &str,
        color: &str,
    ) -> Result<Page> {
        if query.chars().count() > 200 {
            return fail("that search is too long");
        }
        let cats = if categories.len() == 3 && categories.bytes().all(|b| b == b'0' || b == b'1') && categories != "000" {
            categories
        } else {
            "111"
        };
        let mut url = format!(
            "{API}/search?categories={cats}&purity=100&{}&page={}",
            sort.query(),
            page.max(1)
        );
        if !query.trim().is_empty() {
            url.push_str(&format!("&q={}", encode(query.trim())));
        }
        if !atleast.is_empty()
            && atleast
                .bytes()
                .all(|b| b.is_ascii_digit() || b == b'x')
        {
            url.push_str(&format!("&atleast={atleast}"));
        }
        if !ratios.is_empty()
            && ratios
                .bytes()
                .all(|b| b.is_ascii_alphanumeric() || b == b'x' || b == b',')
        {
            url.push_str(&format!("&ratios={ratios}"));
        }
        let clean_color = color.trim().trim_start_matches('#');
        if clean_color.len() == 6 && clean_color.bytes().all(|b| b.is_ascii_hexdigit()) {
            url.push_str(&format!("&colors={}", clean_color.to_ascii_lowercase()));
        }
        if let Some(seed) =
            seed.filter(|s| s.len() <= 16 && s.bytes().all(|b| b.is_ascii_alphanumeric()))
        {
            url.push_str(&format!("&seed={seed}"));
        }
        self.page_at(&url)
    }

    pub fn collections(&self) -> Result<Vec<Collection>> {
        let key = self
            .key()
            .ok_or_else(|| Error("collections need a Wallhaven API key".into()))?;
        let body = get(&format!("{API}/collections"), Some(&key), MAX_ANSWER)?;
        let v: Value = serde_json::from_slice(&body)
            .map_err(|_| Error("Wallhaven sent something unexpected".into()))?;
        Ok(v.get("data")
            .and_then(Value::as_array)
            .map(|a| {
                a.iter()
                    .filter_map(|c| {
                        Some(Collection {
                            id: c.get("id")?.as_u64()?,
                            label: c.get("label")?.as_str()?.to_string(),
                            count: c.get("count").and_then(Value::as_u64).unwrap_or(0),
                        })
                    })
                    .collect()
            })
            .unwrap_or_default())
    }

    pub fn collection(&self, id: u64, page: u32) -> Result<Page> {
        let account = self.account();
        if account.username.is_empty() {
            return fail("collections need your Wallhaven username");
        }
        let url = format!(
            "{API}/collections/{}/{id}?purity=100&page={}",
            encode(&account.username),
            page.max(1)
        );
        self.page_at(&url)
    }

    fn page_at(&self, url: &str) -> Result<Page> {
        let key = self.key();
        let body = get(url, key.as_deref(), MAX_ANSWER)?;
        let v: Value = serde_json::from_slice(&body)
            .map_err(|_| Error("Wallhaven sent something unexpected".into()))?;
        let mut wallpapers: Vec<Wallpaper> = v
            .get("data")
            .and_then(Value::as_array)
            .map(|a| a.iter().filter_map(wallpaper_from).collect())
            .unwrap_or_default();
        let meta = v.get("meta").cloned().unwrap_or(Value::Null);
        self.fetch_thumbs(&mut wallpapers);
        let saved = self.saved();
        for w in &mut wallpapers {
            let prefix = format!("wallhaven-{}.", w.id);
            w.saved = saved
                .iter()
                .find(|s| {
                    s.file
                        .file_name()
                        .is_some_and(|n| n.to_string_lossy().starts_with(&prefix))
                })
                .map(|s| s.file.clone());
        }
        Ok(Page {
            page: meta
                .get("current_page")
                .and_then(Value::as_u64)
                .unwrap_or(1) as u32,
            last_page: meta.get("last_page").and_then(Value::as_u64).unwrap_or(1) as u32,
            total: meta.get("total").and_then(Value::as_u64).unwrap_or(0),
            seed: meta.get("seed").and_then(Value::as_str).map(String::from),
            wallpapers,
        })
    }

    /// Thumbnails not cached yet, fetched side by side in one curl.
    fn fetch_thumbs(&self, wallpapers: &mut [Wallpaper]) {
        let dir = self.thumbs();
        if fs::create_dir_all(&dir).is_err() {
            return;
        }
        let path = |id: &str| dir.join(format!("{id}.jpg"));
        let missing: Vec<&Wallpaper> = wallpapers
            .iter()
            .filter(|w| !path(&w.id).is_file())
            .collect();
        if !missing.is_empty() {
            if let Ok(curl) = curl() {
                let mut args = base_args(MAX_THUMB);
                args.extend(["--parallel".into(), "--parallel-max".into(), "6".into()]);
                for w in &missing {
                    args.extend([
                        thumb_url(&w.id),
                        "--output".into(),
                        path(&w.id)
                            .with_extension("part")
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
                for w in &missing {
                    let part = path(&w.id).with_extension("part");
                    match fs::read(&part) {
                        Ok(b) if picture_kind(&b).is_some() => {
                            let _ = fs::rename(&part, path(&w.id));
                        }
                        _ => {
                            let _ = fs::remove_file(&part);
                        }
                    }
                }
            }
        }
        for w in wallpapers {
            let p = path(&w.id);
            w.thumb = p.is_file().then_some(p);
        }
    }

    /// Downloads a picture (once) and makes it the background.
    pub fn set(&self, id: &str) -> Result<PathBuf> {
        let file = self.save(id)?;
        self.use_saved(&file)?;
        Ok(file)
    }

    pub fn save(&self, id: &str) -> Result<PathBuf> {
        if !valid_id(id) {
            return fail(format!("{id:?} isn't a Wallhaven picture"));
        }
        let prefix = format!("wallhaven-{id}.");
        let file = match self.saved().into_iter().find(|s| {
            s.file
                .file_name()
                .is_some_and(|n| n.to_string_lossy().starts_with(&prefix))
        }) {
            Some(s) => s.file,
            None => self.download(id)?,
        };
        Ok(file)
    }

    pub(crate) fn download(&self, id: &str) -> Result<PathBuf> {
        let key = self.key();
        let body = get(&format!("{API}/w/{id}"), key.as_deref(), MAX_ANSWER)?;
        let v: Value = serde_json::from_slice(&body)
            .map_err(|_| Error("Wallhaven sent something unexpected".into()))?;
        let w = v
            .get("data")
            .and_then(wallpaper_from)
            .filter(|w| w.id == id)
            .ok_or_else(|| Error(format!("{id} isn't a safe-for-work picture on Wallhaven")))?;
        let bytes = get(&w.full, None, MAX_PICTURE)?;
        let kind =
            picture_kind(&bytes).ok_or_else(|| Error("the download wasn't a picture".into()))?;
        let dir = self.folder();
        fs::create_dir_all(&dir).at(&dir)?;
        let file = dir.join(format!("wallhaven-{id}.{kind}"));
        let part = dir.join(format!(".wallhaven-{id}.part"));
        fs::write(&part, &bytes).at(&part)?;
        fs::rename(&part, &file).at(&file)?;
        Ok(file)
    }

    /// Makes an already-downloaded picture the background.
    pub fn use_saved(&self, file: &Path) -> Result<()> {
        let file = fs::canonicalize(file).at(file)?;
        let dir = fs::canonicalize(self.folder()).at(&self.folder())?;
        if file.parent() != Some(dir.as_path()) {
            return fail("only Origami's downloaded wallpapers are set from here");
        }
        let mut r: Remembered = fs::read(self.remembered_file())
            .ok()
            .and_then(|b| serde_json::from_slice(&b).ok())
            .unwrap_or_default();
        if r.before.is_none() {
            if let Some(now) = self
                .desktop
                .current_background()
                .filter(|p| !p.starts_with(&dir))
            {
                r.before = Some(now);
                fs::create_dir_all(&self.ctx.state).at(&self.ctx.state)?;
                fs::write(self.remembered_file(), serde_json::to_vec_pretty(&r)?)
                    .at(&self.remembered_file())?;
            }
        }
        self.desktop.set_background(&file)
    }

    fn is_video(file: &Path) -> bool {
        file.extension()
            .and_then(|e| e.to_str())
            .is_some_and(|ext| {
                matches!(
                    ext.to_ascii_lowercase().as_str(),
                    "mp4" | "mkv" | "webm" | "mov" | "m4v" | "avi"
                )
            })
    }

    /// Finds an already-cached poster thumbnail for a saved video wallpaper.
    fn saved_thumb(&self, file: &Path) -> Option<PathBuf> {
        if !Self::is_video(file) {
            return None;
        }
        let stem = file.file_stem()?.to_str()?;
        for subdir in ["moving", "sources", "video-thumbs"] {
            let dir = self.ctx.cache.join(subdir);
            for ext in ["jpg", "jpeg", "png", "webp"] {
                let candidate = dir.join(format!("{stem}.{ext}"));
                if candidate.is_file() {
                    return Some(candidate);
                }
            }
        }
        None
    }

    pub fn saved(&self) -> Vec<Saved> {
        let current = self.desktop.current_background();
        let mut out: Vec<Saved> = fs::read_dir(self.folder())
            .into_iter()
            .flatten()
            .flatten()
            .filter_map(|e| {
                let file = e.path();
                if !e.file_type().ok()?.is_file() {
                    return None;
                }
                let name = file.file_name()?.to_str()?;
                if name.starts_with('.') {
                    return None;
                }
                let (source, rest) = name.split_once('-')?;
                let id = rest.split('.').next()?.to_string();
                let page = match source {
                    "local"
                        if id.len() == 64
                            && id.bytes().all(|b| b.is_ascii_hexdigit())
                            && matches!(file.extension()?.to_str()?, "jpg" | "png" | "webp")
                            && file.file_stem()?.to_str()? == format!("local-{id}") =>
                    {
                        String::new()
                    }
                    "wallhaven" if valid_id(&id) => format!("https://wallhaven.cc/w/{id}"),
                    "motionbgs" | "pexels" | "pexelsphoto" if crate::moving::valid_id(&id) => {
                        crate::moving::page(source, &id)
                    }
                    "openverse" if crate::moving::valid_uuid(&id) => {
                        crate::moving::page(source, &id)
                    }
                    "steamwe"
                        if !id.is_empty()
                            && id.len() <= 64
                            && id.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'_' || b == b'-') =>
                    {
                        format!("https://steamcommunity.com/sharedfiles/filedetails/?id={id}")
                    }
                    "reddit"
                        if (3..=16).contains(&id.len())
                            && id.bytes().all(|b| b.is_ascii_alphanumeric()) =>
                    {
                        format!("https://redd.it/{id}")
                    }
                    s if s.starts_with("custom_")
                        && !id.is_empty()
                        && id.len() <= 64
                        && id.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'_') =>
                    {
                        String::new()
                    }
                    _ => return None,
                };
                let full = fs::canonicalize(&file).unwrap_or(file.clone());
                let thumb = self.saved_thumb(&file);
                Some(Saved {
                    page,
                    current: current.as_ref() == Some(&full),
                    id,
                    file,
                    thumb,
                })
            })
            .collect();
        out.sort_by(|a, b| a.id.cmp(&b.id));
        out
    }

    /// Deletes a downloaded picture. The background in use stays until
    /// another is picked. Accepts either a provider-prefixed stem
    /// (`wallhaven-abc123`) or a bare id (`abc123`).
    pub fn forget(&self, id: &str) -> Result<()> {
        let saved = self.saved();
        let s = saved
            .iter()
            .find(|s| {
                s.file
                    .file_stem()
                    .and_then(|st| st.to_str())
                    .is_some_and(|st| st == id)
            })
            .or_else(|| saved.iter().find(|s| s.id == id))
            .ok_or_else(|| Error(format!("{id} isn't downloaded")))?;
        if s.current {
            return fail("that's the background now: pick another one first");
        }
        fs::remove_file(&s.file).at(&s.file)
    }

    /// Before uninstalling: if the background is one of Origami's downloads,
    /// put back the one from before (or Omarchy's next). With `keep`, the
    /// downloads move to ~/Pictures/Wallpapers and the background follows.
    pub fn leave(&self, keep: bool) -> Result<Vec<String>> {
        let mut report = Vec::new();
        let saved = self.saved();
        let current = saved.iter().find(|s| s.current).map(|s| s.file.clone());
        if keep && !saved.is_empty() {
            let to = self.ctx.home.join("Pictures/Wallpapers");
            fs::create_dir_all(&to).at(&to)?;
            let mut now = None;
            for s in &saved {
                let mut dest = to.join(s.file.file_name().unwrap_or_default());
                let mut n = 1;
                while dest.exists() {
                    dest = to.join(format!(
                        "{}-{n}.{}",
                        s.file.file_stem().unwrap_or_default().to_string_lossy(),
                        s.file.extension().unwrap_or_default().to_string_lossy()
                    ));
                    n += 1;
                }
                fs::copy(&s.file, &dest).at(&dest)?;
                if Some(&s.file) == current.as_ref() {
                    now = Some(dest.clone());
                }
            }
            report.push(format!(
                "kept {} wallpaper(s) in {}",
                saved.len(),
                self.ctx.show(&to)
            ));
            if let Some(now) = now {
                self.desktop.set_background(&now)?;
                report.push(format!("background is now {}", self.ctx.show(&now)));
            }
            return Ok(report);
        }
        if current.is_some() {
            let before: Option<PathBuf> = fs::read(self.remembered_file())
                .ok()
                .and_then(|b| serde_json::from_slice::<Remembered>(&b).ok())
                .and_then(|r| r.before)
                .filter(|p| p.is_file());
            match before {
                Some(b) => {
                    self.desktop.set_background(&b)?;
                    report.push(format!("put back the background {}", self.ctx.show(&b)));
                }
                None => {
                    self.desktop.next_background();
                    report.push("moved the background on to the theme's next one".into());
                }
            }
        }
        Ok(report)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn only_safe_pictures_from_wallhaven_are_taken() {
        let ok = serde_json::json!({"id":"abc123","purity":"sfw","path":"https://w.wallhaven.cc/full/ab/wallhaven-abc123.jpg","dimension_x":3840,"dimension_y":2160,"colors":["#112233"]});
        let w = wallpaper_from(&ok).unwrap();
        assert_eq!((w.width, w.height), (3840, 2160));
        assert_eq!(w.page, "https://wallhaven.cc/w/abc123");
        let mut sketchy = ok.clone();
        sketchy["purity"] = "sketchy".into();
        assert!(wallpaper_from(&sketchy).is_none());
        let mut elsewhere = ok.clone();
        elsewhere["path"] = "https://example.com/x.jpg".into();
        assert!(wallpaper_from(&elsewhere).is_none());
        let mut odd = ok;
        odd["id"] = "../x".into();
        assert!(wallpaper_from(&odd).is_none());
    }

    #[test]
    fn searches_are_encoded_and_pictures_recognised() {
        assert_eq!(encode("blue sky & sea"), "blue%20sky%20%26%20sea");
        assert_eq!(picture_kind(&[0xFF, 0xD8, 0xFF, 0xE0]), Some("jpg"));
        assert_eq!(picture_kind(b"<html>"), None);
        assert!(Sort::parse("nsfw").is_err());
    }

    #[test]
    fn saved_videos_resolve_cached_thumbnails() {
        let root = std::env::temp_dir().join(format!(
            "origami-saved-video-thumbs-{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let ctx = Ctx::for_home(&root);
        let walls_dir = ctx.data.join("wallpapers");
        let moving_cache = ctx.cache.join("moving");
        let sources_cache = ctx.cache.join("sources");
        fs::create_dir_all(&walls_dir).unwrap();
        fs::create_dir_all(&moving_cache).unwrap();
        fs::create_dir_all(&sources_cache).unwrap();

        fs::write(walls_dir.join("motionbgs-1041.mp4"), b"fake-mp4").unwrap();
        let motion_thumb = moving_cache.join("motionbgs-1041.jpg");
        fs::write(&motion_thumb, [0xFF, 0xD8, 0xFF, 0xE0]).unwrap();

        fs::write(walls_dir.join("steamwe-77.mp4"), b"fake-mp4").unwrap();
        let steam_thumb = sources_cache.join("steamwe-77.png");
        fs::write(&steam_thumb, b"\x89PNG\r\n\x1a\n").unwrap();

        fs::write(walls_dir.join("wallhaven-abc123.jpg"), [0xFF, 0xD8, 0xFF, 0xE0]).unwrap();

        let desktop = Desktop::at(
            root.clone(),
            root.join("omarchy"),
            None,
            root.join("uptime"),
        );
        let saved = Wallpapers::new(ctx, desktop).saved();
        let by_id = |id: &str| saved.iter().find(|s| s.id == id).cloned().unwrap();

        assert_eq!(by_id("1041").thumb.as_deref(), Some(motion_thumb.as_path()));
        assert_eq!(by_id("77").thumb.as_deref(), Some(steam_thumb.as_path()));
        assert_eq!(by_id("abc123").thumb, None);

        let _ = fs::remove_dir_all(&root);
    }
}

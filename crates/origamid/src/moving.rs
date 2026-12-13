//! Places beyond Wallhaven to find a background, all off until turned on
//! under Advanced.
//!
//! Moving wallpapers, short videos Omarchy plays as the background (with owe):
//! - MotionBGs, read from its pages (no key, but it can break when the site
//!   changes), and
//! - Pexels Videos, through its API with the user's own free key.
//!
//! Still pictures:
//! - Openverse, openly licensed pictures gathered from Wikimedia Commons,
//!   Flickr and other collections (no key; mature results left out), and
//! - Pexels Photos, with the same key as Pexels Videos.
//!
//! What's picked is downloaded into the same folder as Wallhaven's pictures,
//! so picking, forgetting and uninstalling treat them alike.

use std::fs;
use std::io::Write;
use std::path::PathBuf;
use std::process::{Command, Stdio};

use serde::{Deserialize, Serialize};
use serde_json::Value;

use crate::ctx::Ctx;
use crate::error::{fail, At, Error, Result};
use crate::wallpapers::{base_args, curl, get_with, picture_kind, Wallpapers};

const MAX_PAGE: u64 = 4 * 1024 * 1024;
const MAX_THUMB: u64 = 2 * 1024 * 1024;
const MAX_VIDEO: u64 = 300 * 1024 * 1024;
const MAX_PICTURE: u64 = 60 * 1024 * 1024;

/// Tells a file's kind from its first bytes.
type Sniff = fn(&[u8]) -> Option<&'static str>;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Provider {
    MotionBgs,
    Pexels,
    PexelsPhoto,
    Openverse,
}

impl Provider {
    pub fn parse(s: &str) -> Result<Provider> {
        match s {
            "motionbgs" => Ok(Provider::MotionBgs),
            "pexels" => Ok(Provider::Pexels),
            "pexelsphoto" => Ok(Provider::PexelsPhoto),
            "openverse" => Ok(Provider::Openverse),
            _ => fail(format!(
                "{s:?}: wallpapers come from motionbgs, pexels, pexelsphoto or openverse"
            )),
        }
    }

    pub fn name(self) -> &'static str {
        match self {
            Provider::MotionBgs => "motionbgs",
            Provider::Pexels => "pexels",
            Provider::PexelsPhoto => "pexelsphoto",
            Provider::Openverse => "openverse",
        }
    }

    fn site(self) -> &'static str {
        match self {
            Provider::MotionBgs => "MotionBGs",
            Provider::Pexels | Provider::PexelsPhoto => "Pexels",
            Provider::Openverse => "Openverse",
        }
    }

    /// Whether what it finds is a picture rather than a video.
    pub fn still(self) -> bool {
        matches!(self, Provider::PexelsPhoto | Provider::Openverse)
    }

    /// An id this provider could have given.
    pub fn valid_id(self, id: &str) -> bool {
        match self {
            Provider::Openverse => valid_uuid(id),
            _ => valid_id(id),
        }
    }
}

/// Openverse's ids: lowercase UUIDs.
pub fn valid_uuid(id: &str) -> bool {
    id.len() == 36
        && id.bytes().enumerate().all(|(i, b)| {
            if [8, 13, 18, 23].contains(&i) {
                b == b'-'
            } else {
                b.is_ascii_digit() || (b'a'..=b'f').contains(&b)
            }
        })
}

/// A video's id on its site: digits.
pub fn valid_id(id: &str) -> bool {
    (1..=12).contains(&id.len()) && id.bytes().all(|b| b.is_ascii_digit())
}

/// Its page on its site, which credits where it came from.
pub fn page(source: &str, id: &str) -> String {
    match source {
        "pexels" => format!("https://www.pexels.com/video/{id}/"),
        "pexelsphoto" => format!("https://www.pexels.com/photo/{id}/"),
        "openverse" => format!("https://openverse.org/image/{id}"),
        _ => format!("https://motionbgs.com/dl/hd/{id}/"),
    }
}

/// One video found.
#[derive(Clone, Debug, Serialize, PartialEq)]
pub struct Clip {
    pub provider: String,
    pub id: String,
    pub title: String,
    pub page: String,
    pub thumb: Option<PathBuf>,
    pub saved: Option<PathBuf>,
    #[serde(skip)]
    thumb_url: String,
    #[serde(skip)]
    video_url: String,
}

#[derive(Default, Serialize, Deserialize)]
struct Key {
    #[serde(default)]
    pexels: String,
}

pub struct Moving {
    ctx: Ctx,
    walls: Wallpapers,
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

/// Results on a MotionBGs page: `<a title=… href=/slug> … media/ID/… <span class=ttl>Name</span>`.
pub fn parse_motionbgs(html: &str) -> Vec<Clip> {
    let mut out: Vec<Clip> = Vec::new();
    for part in html.split("<a ").skip(1) {
        let Some(end) = part.find("</a>") else {
            continue;
        };
        let a = &part[..end];
        let Some(m) = a.find("/media/") else { continue };
        let rest = &a[m + 7..];
        let Some(slash) = rest.find('/') else {
            continue;
        };
        let id = &rest[..slash];
        if !valid_id(id) || out.iter().any(|c| c.id == id) {
            continue;
        }
        // The small picture the page shows for it.
        let Some(src) = a.find("src=/i/c/364x205/media/") else {
            continue;
        };
        let thumb: String = a[src + 4..]
            .chars()
            .take_while(|c| !c.is_whitespace() && *c != '>' && *c != '"')
            .collect();
        if !thumb
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || b"/._-x".contains(&b))
        {
            continue;
        }
        let title = a
            .split("<span class=ttl>")
            .nth(1)
            .and_then(|t| t.split('<').next())
            .unwrap_or("")
            .trim()
            .chars()
            .filter(|c| !c.is_control())
            .take(80)
            .collect::<String>();
        out.push(Clip {
            provider: "motionbgs".into(),
            id: id.into(),
            title: html_text(&title),
            page: page("motionbgs", id),
            thumb: None,
            saved: None,
            thumb_url: format!("https://motionbgs.com{thumb}"),
            video_url: format!("https://motionbgs.com/dl/hd/{id}/"),
        });
    }
    out
}

fn html_text(s: &str) -> String {
    s.replace("&amp;", "&")
        .replace("&#39;", "'")
        .replace("&quot;", "\"")
        .replace("&lt;", "<")
        .replace("&gt;", ">")
}

/// Results from Pexels' API: the HD file of each, never bigger than 2560 wide.
pub fn parse_pexels(v: &Value) -> Vec<Clip> {
    let mut out = Vec::new();
    for video in v
        .get("videos")
        .and_then(Value::as_array)
        .into_iter()
        .flatten()
    {
        let Some(id) = video
            .get("id")
            .and_then(Value::as_u64)
            .map(|i| i.to_string())
        else {
            continue;
        };
        let files: Vec<&Value> = video
            .get("video_files")
            .and_then(Value::as_array)
            .into_iter()
            .flatten()
            .filter(|f| f.get("file_type").and_then(Value::as_str) == Some("video/mp4"))
            .filter(|f| f.get("width").and_then(Value::as_u64).unwrap_or(0) <= 2560)
            .collect();
        let best = files
            .iter()
            .max_by_key(|f| f.get("width").and_then(Value::as_u64).unwrap_or(0));
        let link = best
            .and_then(|f| f.get("link"))
            .and_then(Value::as_str)
            .unwrap_or("");
        let image = video.get("image").and_then(Value::as_str).unwrap_or("");
        let pexels = |u: &str| {
            u.strip_prefix("https://")
                .and_then(|rest| rest.split('/').next())
                .is_some_and(|host| !host.contains('@') && host.ends_with(".pexels.com"))
        };
        if !pexels(link) || !pexels(image) {
            continue;
        }
        let who = video
            .get("user")
            .and_then(|u| u.get("name"))
            .and_then(Value::as_str)
            .unwrap_or("Pexels");
        out.push(Clip {
            provider: "pexels".into(),
            title: format!(
                "by {}",
                who.chars()
                    .filter(|c| !c.is_control())
                    .take(60)
                    .collect::<String>()
            ),
            page: page("pexels", &id),
            id,
            thumb: None,
            saved: None,
            thumb_url: image.into(),
            video_url: link.into(),
        });
    }
    out
}

fn clean(s: &str, n: usize) -> String {
    s.chars().filter(|c| !c.is_control()).take(n).collect()
}

/// Pexels Photos' results: the picture at up to 4K, its photographer, and
/// only pictures kept on Pexels.
pub fn parse_pexels_photos(v: &Value) -> Vec<Clip> {
    let mut out = Vec::new();
    for photo in v
        .get("photos")
        .and_then(Value::as_array)
        .into_iter()
        .flatten()
    {
        let Some(id) = photo
            .get("id")
            .and_then(Value::as_u64)
            .map(|i| i.to_string())
        else {
            continue;
        };
        let src = |k: &str| {
            photo
                .get("src")
                .and_then(|s| s.get(k))
                .and_then(Value::as_str)
                .unwrap_or("")
                .to_string()
        };
        let (original, thumb) = (src("original"), src("medium"));
        let pexels = |u: &str| u.starts_with("https://images.pexels.com/");
        if !pexels(&original) || !pexels(&thumb) {
            continue;
        }
        let who = photo
            .get("photographer")
            .and_then(Value::as_str)
            .unwrap_or("Pexels");
        out.push(Clip {
            provider: "pexelsphoto".into(),
            title: format!("by {}", clean(who, 60)),
            page: page("pexelsphoto", &id),
            id,
            thumb: None,
            saved: None,
            thumb_url: thumb,
            // Pexels resizes on request: no bigger than a 4K display needs.
            video_url: format!(
                "{}?auto=compress&cs=tinysrgb&w=3840",
                original.split('?').next().unwrap_or("")
            ),
        });
    }
    out
}

/// A small copy of a Wikimedia Commons picture, made by Wikimedia (Openverse's
/// own thumbnails fail for Commons). Only raster pictures: SVGs and TIFFs use
/// different thumb filenames on Commons.
fn commons_thumb(url: &str) -> Option<String> {
    const COMMONS: &str = "https://upload.wikimedia.org/wikipedia/commons/";
    let rest = url.strip_prefix(COMMONS)?;
    let mut parts = rest.splitn(3, '/');
    let (a, b, name) = (parts.next()?, parts.next()?, parts.next()?);
    let hex = |s: &str, n: usize| s.len() == n && s.bytes().all(|c| c.is_ascii_hexdigit());
    let ext = name.rsplit('.').next()?.to_ascii_lowercase();
    if !hex(a, 1)
        || !hex(b, 2)
        || name.is_empty()
        || name.contains(['/', '?', '#'])
        || !matches!(ext.as_str(), "jpg" | "jpeg" | "png" | "webp")
    {
        return None;
    }
    Some(format!("{COMMONS}thumb/{a}/{b}/{name}/500px-{name}"))
}

/// Openverse's results: safe, landscape, raster, over https, with title, creator
/// and licence for the credit.
pub fn parse_openverse(v: &Value) -> Vec<Clip> {
    let mut out = Vec::new();
    for r in v
        .get("results")
        .and_then(Value::as_array)
        .into_iter()
        .flatten()
    {
        let text = |k: &str| r.get(k).and_then(Value::as_str).unwrap_or("");
        let id = text("id");
        let (url, thumb) = (text("url"), text("thumbnail"));
        let ft = text("filetype").to_ascii_lowercase();
        let raster = ft.is_empty() || matches!(ft.as_str(), "jpg" | "jpeg" | "png" | "webp");
        if !valid_uuid(id)
            || !raster
            || r.get("mature").and_then(Value::as_bool).unwrap_or(false)
            || !url.starts_with("https://")
            || !thumb.starts_with("https://api.openverse.org/")
        {
            continue;
        }
        let mut title = clean(text("title"), 60);
        if title.is_empty() {
            title = "Untitled".into();
        }
        let creator = clean(text("creator"), 40);
        let creator = creator
            .strip_prefix("by ")
            .unwrap_or(&creator)
            .trim()
            .to_string();
        let licence = clean(text("license"), 12).to_uppercase();
        let credit = match (creator.is_empty(), licence.is_empty()) {
            (false, false) => format!("{title}, by {creator} (CC {licence})"),
            (false, true) => format!("{title}, by {creator}"),
            (true, false) => format!("{title} (CC {licence})"),
            (true, true) => title,
        };
        out.push(Clip {
            provider: "openverse".into(),
            title: credit,
            page: page("openverse", id),
            id: id.into(),
            thumb: None,
            saved: None,
            thumb_url: commons_thumb(url).unwrap_or_else(|| thumb.into()),
            video_url: url.into(),
        });
    }
    out
}

/// An MP4 or WebM, by its first bytes.
pub fn video_kind(bytes: &[u8]) -> Option<&'static str> {
    if bytes.len() > 12 && &bytes[4..8] == b"ftyp" {
        Some("mp4")
    } else if bytes.starts_with(&[0x1a, 0x45, 0xdf, 0xa3]) {
        Some("webm")
    } else {
        None
    }
}

impl Moving {
    pub fn new(ctx: Ctx, walls: Wallpapers) -> Moving {
        Moving { ctx, walls }
    }

    pub fn from_env() -> Result<Moving> {
        Ok(Moving::new(Ctx::from_env()?, Wallpapers::from_env()?))
    }

    fn key_file(&self) -> PathBuf {
        self.ctx.config.join("pexels.json")
    }

    fn pexels_key(&self) -> Option<String> {
        fs::read(self.key_file())
            .ok()
            .and_then(|b| serde_json::from_slice::<Key>(&b).ok())
            .map(|k| k.pexels)
            .filter(|k| !k.is_empty())
    }

    pub fn has_pexels_key(&self) -> bool {
        self.pexels_key().is_some()
    }

    /// Keeps Pexels' key, readable by the user alone; empty forgets it.
    pub fn set_pexels_key(&self, key: &str) -> Result<()> {
        let key = key.trim();
        if key.len() > 128 || !key.bytes().all(|b| b.is_ascii_alphanumeric()) {
            return fail(
                "that isn't a Pexels API key: it's letters and digits, from pexels.com/api",
            );
        }
        let f = self.key_file();
        if key.is_empty() {
            return match fs::remove_file(&f) {
                Err(e) if e.kind() != std::io::ErrorKind::NotFound => Err(e).at(&f),
                _ => Ok(()),
            };
        }
        fs::create_dir_all(&self.ctx.config).at(&self.ctx.config)?;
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
            file.write_all(&serde_json::to_vec(&Key { pexels: key.into() })?)
                .at(&tmp)?;
        }
        fs::rename(&tmp, &f).at(&f)
    }

    /// One page of videos; an empty search shows what's popular.
    pub fn search(&self, provider: Provider, query: &str, page: u32) -> Result<Vec<Clip>> {
        if query.chars().count() > 100 {
            return fail("that search is too long");
        }
        let q = encode(query.trim());
        let page = page.clamp(1, 50);
        let mut clips = match provider {
            Provider::MotionBgs => {
                let raw_q = query.trim();
                let single_tag = !raw_q.is_empty()
                    && raw_q
                        .bytes()
                        .all(|b| b.is_ascii_alphanumeric() || b == b'-');
                if !raw_q.is_empty() && !single_tag && page > 1 {
                    // Multi-word searches on MotionBGs ignore `&page=N` and repeat page 1.
                    Vec::new()
                } else {
                    let url = if q.is_empty() && page == 1 {
                        "https://motionbgs.com/".to_string()
                    } else if q.is_empty() {
                        format!("https://motionbgs.com/{page}/")
                    } else if single_tag && page > 1 {
                        format!(
                            "https://motionbgs.com/tag:{}/{page}/",
                            raw_q.to_ascii_lowercase()
                        )
                    } else {
                        format!("https://motionbgs.com/search?q={q}")
                    };
                    let body = get_with("MotionBGs", &url, None, MAX_PAGE)?;
                    let clips = parse_motionbgs(&String::from_utf8_lossy(&body));
                    if clips.is_empty() && q.is_empty() && page == 1 {
                        return fail("MotionBGs' page didn't look as expected: it may have changed");
                    }
                    clips
                }
            }
            Provider::Pexels => {
                let key = self.pexels_key().ok_or_else(|| {
                    Error("Pexels needs your free API key, from pexels.com/api".into())
                })?;
                let url = if q.is_empty() {
                    format!("https://api.pexels.com/videos/popular?per_page=24&page={page}&min_width=1920")
                } else {
                    format!("https://api.pexels.com/videos/search?query={q}&per_page=24&page={page}&orientation=landscape")
                };
                let body = get_with(
                    "Pexels",
                    &url,
                    Some(&format!("Authorization: {key}")),
                    MAX_PAGE,
                )?;
                let v: Value = serde_json::from_slice(&body)
                    .map_err(|_| Error("Pexels sent something unexpected".into()))?;
                parse_pexels(&v)
            }
            Provider::PexelsPhoto => {
                let key = self.pexels_key().ok_or_else(|| {
                    Error("Pexels needs your free API key, from pexels.com/api".into())
                })?;
                let url = if q.is_empty() {
                    format!("https://api.pexels.com/v1/curated?per_page=24&page={page}")
                } else {
                    format!("https://api.pexels.com/v1/search?query={q}&per_page=24&page={page}&orientation=landscape&size=large")
                };
                let body = get_with(
                    "Pexels",
                    &url,
                    Some(&format!("Authorization: {key}")),
                    MAX_PAGE,
                )?;
                let v: Value = serde_json::from_slice(&body)
                    .map_err(|_| Error("Pexels sent something unexpected".into()))?;
                parse_pexels_photos(&v)
            }
            Provider::Openverse => {
                let mut url = format!(
                    "https://api.openverse.org/v1/images/?page_size=20&page={page}&aspect_ratio=wide&size=large&mature=false&extension=jpg,png,webp"
                );
                if !q.is_empty() {
                    url.push_str(&format!("&q={q}"));
                }
                let body = get_with("Openverse", &url, None, MAX_PAGE)?;
                let v: Value = serde_json::from_slice(&body)
                    .map_err(|_| Error("Openverse sent something unexpected".into()))?;
                parse_openverse(&v)
            }
        };
        self.fetch_thumbs(&mut clips);
        let saved = self.walls.saved();
        for c in &mut clips {
            let name = format!("{}-{}.", c.provider, c.id);
            c.saved = saved
                .iter()
                .find(|s| {
                    s.file
                        .file_name()
                        .is_some_and(|n| n.to_string_lossy().starts_with(&name))
                })
                .map(|s| s.file.clone());
        }
        Ok(clips)
    }

    fn fetch_thumbs(&self, clips: &mut [Clip]) {
        let dir = self.ctx.cache.join("moving");
        if fs::create_dir_all(&dir).is_err() {
            return;
        }
        let stem = |c: &Clip| format!("{}-{}", c.provider, c.id);
        let existing = |c: &Clip| {
            let s = stem(c);
            ["jpg", "png", "webp"]
                .iter()
                .map(|ext| dir.join(format!("{s}.{ext}")))
                .find(|p| p.is_file())
        };
        let part_of = |c: &Clip| dir.join(format!("{}.part", stem(c)));
        // Six at a time first; then one at a time for any a site turned away
        // for asking too fast (Wikimedia does).
        for parallel in [6, 1] {
            let missing: Vec<&Clip> = clips.iter().filter(|c| existing(c).is_none()).collect();
            let (false, Ok(curl)) = (missing.is_empty(), curl()) else {
                break;
            };
            let mut args = base_args(MAX_THUMB);
            if parallel > 1 {
                args.extend([
                    "--parallel".into(),
                    "--parallel-max".into(),
                    parallel.to_string(),
                ]);
            }
            for c in &missing {
                args.extend([
                    c.thumb_url.clone(),
                    "--output".into(),
                    part_of(c).to_string_lossy().into_owned(),
                ]);
            }
            let _ = Command::new(curl)
                .args(&args)
                .stdin(Stdio::null())
                .stdout(Stdio::null())
                .stderr(Stdio::null())
                .status();
            for c in &missing {
                let part = part_of(c);
                match fs::read(&part) {
                    Ok(b) => {
                        if let Some(ext) = picture_kind(&b) {
                            let dest = dir.join(format!("{}.{ext}", stem(c)));
                            let _ = fs::rename(&part, dest);
                        } else {
                            let _ = fs::remove_file(&part);
                        }
                    }
                    Err(_) => {
                        let _ = fs::remove_file(&part);
                    }
                }
            }
        }
        for c in clips {
            c.thumb = existing(c);
        }
    }

    /// Downloads a video or picture (once) into the library without changing the desktop.
    pub fn download(&self, provider: Provider, id: &str) -> Result<PathBuf> {
        if !provider.valid_id(id) {
            return fail(format!("{id:?} isn't on {}", provider.site()));
        }
        let prefix = format!("{}-{id}.", provider.name());
        if let Some(s) = self.walls.saved().into_iter().find(|s| {
            s.file
                .file_name()
                .is_some_and(|n| n.to_string_lossy().starts_with(&prefix))
        }) {
            return Ok(s.file);
        }
        let url = match provider {
            Provider::MotionBgs => format!("https://motionbgs.com/dl/hd/{id}/"),
            Provider::Pexels => {
                let key = self.pexels_key().ok_or_else(|| {
                    Error("Pexels needs your free API key, from pexels.com/api".into())
                })?;
                let body = get_with(
                    "Pexels",
                    &format!("https://api.pexels.com/videos/videos/{id}"),
                    Some(&format!("Authorization: {key}")),
                    MAX_PAGE,
                )?;
                let v: Value = serde_json::from_slice(&body)
                    .map_err(|_| Error("Pexels sent something unexpected".into()))?;
                parse_pexels(&serde_json::json!({ "videos": [v] }))
                    .into_iter()
                    .find(|c| c.id == id)
                    .map(|c| c.video_url)
                    .ok_or_else(|| Error(format!("{id} isn't a video on Pexels")))?
            }
            Provider::PexelsPhoto => {
                let key = self.pexels_key().ok_or_else(|| {
                    Error("Pexels needs your free API key, from pexels.com/api".into())
                })?;
                let body = get_with(
                    "Pexels",
                    &format!("https://api.pexels.com/v1/photos/{id}"),
                    Some(&format!("Authorization: {key}")),
                    MAX_PAGE,
                )?;
                let v: Value = serde_json::from_slice(&body)
                    .map_err(|_| Error("Pexels sent something unexpected".into()))?;
                parse_pexels_photos(&serde_json::json!({ "photos": [v] }))
                    .into_iter()
                    .find(|c| c.id == id)
                    .map(|c| c.video_url)
                    .ok_or_else(|| Error(format!("{id} isn't a picture on Pexels")))?
            }
            Provider::Openverse => {
                let body = get_with(
                    "Openverse",
                    &format!("https://api.openverse.org/v1/images/{id}/"),
                    None,
                    MAX_PAGE,
                )?;
                let v: Value = serde_json::from_slice(&body)
                    .map_err(|_| Error("Openverse sent something unexpected".into()))?;
                parse_openverse(&serde_json::json!({ "results": [v] }))
                    .into_iter()
                    .find(|c| c.id == id)
                    .map(|c| c.video_url)
                    .ok_or_else(|| Error(format!("{id} isn't a picture on Openverse")))?
            }
        };
        let (max, kind): (u64, Sniff) = if provider.still() {
            (MAX_PICTURE, picture_kind)
        } else {
            (MAX_VIDEO, video_kind)
        };
        let bytes = get_with(provider.site(), &url, None, max)?;
        let kind = kind(&bytes).ok_or_else(|| {
            Error(if provider.still() {
                "the download wasn't a picture".into()
            } else {
                "the download wasn't a video".into()
            })
        })?;
        let dir = self.walls.folder();
        fs::create_dir_all(&dir).at(&dir)?;
        let file = dir.join(format!("{}-{id}.{kind}", provider.name()));
        let part = dir.join(format!(".{}-{id}.part", provider.name()));
        fs::write(&part, &bytes).at(&part)?;
        fs::rename(&part, &file).at(&file)?;
        Ok(file)
    }

    /// Downloads a video or picture (once) and makes it the background.
    pub fn set(&self, provider: Provider, id: &str) -> Result<PathBuf> {
        let file = self.download(provider, id)?;
        self.walls.use_saved(&file)?;
        Ok(file)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    #[test]
    fn motionbgs_pages_are_read_carefully() {
        let html = r#"<a href=/tag:forest/>Forest</a><a title="Rainy Forest live wallpaper" href=/rainy-forest> <figure><picture><source srcset=/i/c/364x205/media/3510/rainy-forest.jpg.webp type=image/webp><img alt="rainy forest" src=/i/c/364x205/media/3510/rainy-forest.jpg width=364></picture></figure> <span class=ttl>Rainy &amp; Forest</span></a><a href=/x><img src=/i/c/364x205/media/../../etc.jpg><span class=ttl>Bad</span></a>"#;
        let clips = parse_motionbgs(html);
        assert_eq!(clips.len(), 1);
        assert_eq!(clips[0].id, "3510");
        assert_eq!(clips[0].title, "Rainy & Forest");
        assert_eq!(
            clips[0].thumb_url,
            "https://motionbgs.com/i/c/364x205/media/3510/rainy-forest.jpg"
        );
        assert_eq!(clips[0].video_url, "https://motionbgs.com/dl/hd/3510/");
    }

    #[test]
    fn pexels_files_stay_on_pexels_and_sensibly_sized() {
        let v = json!({"videos": [
            {"id": 123, "image": "https://images.pexels.com/v/123.jpg", "user": {"name": "Ana"},
             "video_files": [
                {"file_type": "video/mp4", "width": 3840, "link": "https://videos.pexels.com/4k.mp4"},
                {"file_type": "video/mp4", "width": 1920, "link": "https://videos.pexels.com/hd.mp4"},
                {"file_type": "video/mp4", "width": 640, "link": "https://videos.pexels.com/sd.mp4"}]},
            {"id": 9, "image": "https://evil.example/9.jpg",
             "video_files": [{"file_type": "video/mp4", "width": 1920, "link": "https://evil.example/x.mp4"}]}
        ]});
        let clips = parse_pexels(&v);
        assert_eq!(clips.len(), 1);
        assert_eq!(clips[0].video_url, "https://videos.pexels.com/hd.mp4");
        assert_eq!(clips[0].title, "by Ana");
    }

    #[test]
    fn pexels_photos_stay_on_pexels_at_up_to_4k() {
        let v = json!({"photos": [
            {"id": 77, "photographer": "Bo", "src": {
                "original": "https://images.pexels.com/photos/77/a.jpeg",
                "medium": "https://images.pexels.com/photos/77/a.jpeg?h=350"}},
            {"id": 78, "src": {"original": "https://evil.example/78.jpg", "medium": "https://images.pexels.com/x"}}
        ]});
        let found = parse_pexels_photos(&v);
        assert_eq!(found.len(), 1);
        assert_eq!(found[0].title, "by Bo");
        assert_eq!(
            found[0].video_url,
            "https://images.pexels.com/photos/77/a.jpeg?auto=compress&cs=tinysrgb&w=3840"
        );
        assert_eq!(found[0].page, "https://www.pexels.com/photo/77/");
    }

    #[test]
    fn openverse_keeps_safe_https_pictures_with_their_credit() {
        let id = "7bcef141-5db4-4d4b-874d-0250c616894c";
        let v = json!({"results": [
            {"id": id, "title": "Brook", "creator": "Jo", "license": "by-sa", "mature": false,
             "url": "https://upload.wikimedia.org/a.jpg",
             "thumbnail": format!("https://api.openverse.org/v1/images/{id}/thumb/")},
            {"id": "00000000-0000-0000-0000-000000000000", "mature": true,
             "url": "https://x/a.jpg", "thumbnail": "https://api.openverse.org/t"},
            {"id": "11111111-1111-1111-1111-111111111111",
             "url": "http://plain/a.jpg", "thumbnail": "https://api.openverse.org/t"},
            {"id": "../../etc", "url": "https://x/a.jpg", "thumbnail": "https://api.openverse.org/t"}
        ]});
        let found = parse_openverse(&v);
        assert_eq!(found.len(), 1);
        assert_eq!(found[0].title, "Brook, by Jo (CC BY-SA)");
        assert_eq!(
            commons_thumb("https://upload.wikimedia.org/wikipedia/commons/a/ac/Brook.jpg").as_deref(),
            Some("https://upload.wikimedia.org/wikipedia/commons/thumb/a/ac/Brook.jpg/500px-Brook.jpg")
        );
        assert_eq!(
            commons_thumb("https://upload.wikimedia.org/wikipedia/commons/a/ac/x/../y.jpg"),
            None
        );
        assert_eq!(commons_thumb("https://live.staticflickr.com/1/2.jpg"), None);
        assert_eq!(found[0].page, format!("https://openverse.org/image/{id}"));
        assert!(Provider::Openverse.valid_id(id) && !Provider::Openverse.valid_id("123"));
        assert!(!Provider::PexelsPhoto.valid_id(id) && Provider::PexelsPhoto.valid_id("123"));
    }

    #[test]
    fn only_videos_are_kept() {
        assert_eq!(video_kind(b"\0\0\0\x20ftypisom\0\0\0\0"), Some("mp4"));
        assert_eq!(video_kind(&[0x1a, 0x45, 0xdf, 0xa3, 1]), Some("webm"));
        assert_eq!(video_kind(b"<html>"), None);
        assert!(valid_id("3510") && !valid_id("35a") && !valid_id(""));
    }
}

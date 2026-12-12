//! Moving wallpapers: short videos Omarchy plays as the background (with
//! owe). Two places to find them, both off until turned on under Advanced:
//!
//! - MotionBGs, read from its pages (no key, but it can break when the site
//!   changes), and
//! - Pexels Videos, through its API with the user's own free key.
//!
//! Picked videos are downloaded into the same folder as Wallhaven's pictures,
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

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Provider {
    MotionBgs,
    Pexels,
}

impl Provider {
    pub fn parse(s: &str) -> Result<Provider> {
        match s {
            "motionbgs" => Ok(Provider::MotionBgs),
            "pexels" => Ok(Provider::Pexels),
            _ => fail(format!(
                "{s:?}: moving wallpapers come from motionbgs or pexels"
            )),
        }
    }

    pub fn name(self) -> &'static str {
        match self {
            Provider::MotionBgs => "motionbgs",
            Provider::Pexels => "pexels",
        }
    }

    fn site(self) -> &'static str {
        match self {
            Provider::MotionBgs => "MotionBGs",
            Provider::Pexels => "Pexels",
        }
    }
}

/// A video's id on its site: digits.
pub fn valid_id(id: &str) -> bool {
    (1..=12).contains(&id.len()) && id.bytes().all(|b| b.is_ascii_digit())
}

/// Its page on its site, which credits where it came from.
pub fn page(source: &str, id: &str) -> String {
    match source {
        "pexels" => format!("https://www.pexels.com/video/{id}/"),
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
        let pexels = |u: &str| u.starts_with("https://") && u.contains(".pexels.com/");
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
                let url = if q.is_empty() && page == 1 {
                    "https://motionbgs.com/".to_string()
                } else if q.is_empty() {
                    format!("https://motionbgs.com/{page}/")
                } else {
                    format!("https://motionbgs.com/search?q={q}&page={page}")
                };
                let body = get_with("MotionBGs", &url, None, MAX_PAGE)?;
                let clips = parse_motionbgs(&String::from_utf8_lossy(&body));
                if clips.is_empty() && page == 1 {
                    return fail("MotionBGs' page didn't look as expected: it may have changed");
                }
                clips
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
        let path = |c: &Clip| dir.join(format!("{}-{}.jpg", c.provider, c.id));
        let missing: Vec<&Clip> = clips.iter().filter(|c| !path(c).is_file()).collect();
        if let (false, Ok(curl)) = (missing.is_empty(), curl()) {
            let mut args = base_args(MAX_THUMB);
            args.extend(["--parallel".into(), "--parallel-max".into(), "6".into()]);
            for c in &missing {
                args.extend([
                    c.thumb_url.clone(),
                    "--output".into(),
                    path(c)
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
            for c in &missing {
                let part = path(c).with_extension("part");
                match fs::read(&part) {
                    Ok(b) if picture_kind(&b).is_some() => {
                        let _ = fs::rename(&part, path(c));
                    }
                    _ => {
                        let _ = fs::remove_file(&part);
                    }
                }
            }
        }
        for c in clips {
            let p = path(c);
            c.thumb = p.is_file().then_some(p);
        }
    }

    /// Downloads a video (once) and makes it the background.
    pub fn set(&self, provider: Provider, id: &str) -> Result<PathBuf> {
        if !valid_id(id) {
            return fail(format!("{id:?} isn't a video on {}", provider.site()));
        }
        let prefix = format!("{}-{id}.", provider.name());
        if let Some(s) = self.walls.saved().into_iter().find(|s| {
            s.file
                .file_name()
                .is_some_and(|n| n.to_string_lossy().starts_with(&prefix))
        }) {
            self.walls.use_saved(&s.file)?;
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
        };
        let bytes = get_with(provider.site(), &url, None, MAX_VIDEO)?;
        let kind = video_kind(&bytes).ok_or_else(|| Error("the download wasn't a video".into()))?;
        let dir = self.walls.folder();
        fs::create_dir_all(&dir).at(&dir)?;
        let file = dir.join(format!("{}-{id}.{kind}", provider.name()));
        let part = dir.join(format!(".{}-{id}.part", provider.name()));
        fs::write(&part, &bytes).at(&part)?;
        fs::rename(&part, &file).at(&file)?;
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
    fn only_videos_are_kept() {
        assert_eq!(video_kind(b"\0\0\0\x20ftypisom\0\0\0\0"), Some("mp4"));
        assert_eq!(video_kind(&[0x1a, 0x45, 0xdf, 0xa3, 1]), Some("webm"));
        assert_eq!(video_kind(b"<html>"), None);
        assert!(valid_id("3510") && !valid_id("35a") && !valid_id(""));
    }
}

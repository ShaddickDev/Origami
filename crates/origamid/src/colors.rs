//! Wallpaper colours: a palette Matugen makes from the picture on screen.
//!
//! - **Origami:** only Origami takes the colours. The palette is written to
//!   Origami's state folder (`wallpaper-colors.toml`), which the app, the
//!   bar and Spotlight read in place of the Omarchy theme's.
//! - **Everything:** Origami makes an Omarchy theme, `origami-wallpaper`,
//!   from the palette and the backgrounds of the theme that was in use, and
//!   switches to it, keeping the picture on screen. Picking another theme
//!   turns this off (that choice wins); turning it off, or removing Origami,
//!   goes back to the theme from before and deletes the made one.
//!
//! The palette follows the wallpaper: `origamid serve` watches Omarchy's
//! `current` folder and remakes it when the background changes. UI colours
//! are Material roles; the terminal hues are the usual red, green and so on,
//! leaned a little toward the wallpaper's accent so they belong with it.
//! `ORIGAMI_MATUGEN` names another matugen (tests).

use std::collections::BTreeMap;
use std::env;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::Mutex;
use std::time::{Duration, Instant};

use serde::{Deserialize, Serialize};
use serde_json::Value;

use crate::ctx::Ctx;
use crate::desktop::{find_in_path, Desktop};
use crate::error::{fail, At, Error, Result};

/// Serializes state-file reads/writes and syncs across `ColorsService` and `follow`.
static STATE_LOCK: Mutex<()> = Mutex::new(());

pub const THEME: &str = "origami-wallpaper";

#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize, Default)]
#[serde(rename_all = "lowercase")]
pub enum Mode {
    #[default]
    Off,
    Origami,
    Everything,
}

impl Mode {
    pub fn parse(s: &str) -> Result<Mode> {
        Ok(match s {
            "off" => Mode::Off,
            "origami" => Mode::Origami,
            "everything" => Mode::Everything,
            _ => {
                return fail(format!(
                    "{s:?}: wallpaper colours are off, origami or everything"
                ))
            }
        })
    }
}

#[derive(Default, Serialize, Deserialize)]
struct Remembered {
    #[serde(default)]
    mode: Mode,
    /// The picture the palette was made from.
    #[serde(default)]
    source: Option<PathBuf>,
    /// The theme to go back to from Everything, and whether it was light.
    #[serde(default)]
    previous_theme: Option<String>,
    #[serde(default)]
    light: bool,
    /// Everything has switched to the made theme.
    #[serde(default)]
    applied: bool,
    /// Matugen was installed for this, so it may go when this is off.
    #[serde(default)]
    installed_matugen: bool,
}

/// What the app shows.
#[derive(Clone, Debug, Serialize, PartialEq)]
pub struct Status {
    pub mode: Mode,
    pub matugen: bool,
    pub source: Option<PathBuf>,
    /// The palette in use, by Omarchy key.
    pub palette: BTreeMap<String, String>,
}

pub struct Colors {
    ctx: Ctx,
    desktop: Desktop,
}

pub fn available() -> bool {
    matugen().is_some()
}

pub fn is_video_path(p: &Path) -> bool {
    is_video(p)
}

fn matugen() -> Option<PathBuf> {
    env::var_os("ORIGAMI_MATUGEN")
        .map(PathBuf::from)
        .or_else(|| find_in_path("matugen"))
}

fn is_video(p: &Path) -> bool {
    p.extension().and_then(|e| e.to_str()).is_some_and(|e| {
        matches!(
            e.to_ascii_lowercase().as_str(),
            "mp4" | "m4v" | "mov" | "webm" | "mkv" | "avi" | "gif"
        )
    })
}

fn hex(c: &str) -> Option<(f64, f64, f64)> {
    let c = c.strip_prefix('#')?;
    if c.len() != 6 {
        return None;
    }
    let v = u32::from_str_radix(c, 16).ok()?;
    Some((
        ((v >> 16) & 255) as f64 / 255.0,
        ((v >> 8) & 255) as f64 / 255.0,
        (v & 255) as f64 / 255.0,
    ))
}

fn to_hex((r, g, b): (f64, f64, f64)) -> String {
    let c = |x: f64| (x.clamp(0.0, 1.0) * 255.0).round() as u8;
    format!("#{:02x}{:02x}{:02x}", c(r), c(g), c(b))
}

fn hue_of((r, g, b): (f64, f64, f64)) -> f64 {
    let max = r.max(g).max(b);
    let min = r.min(g).min(b);
    let d = max - min;
    if d < 1e-9 {
        return 0.0;
    }
    let h = if max == r {
        ((g - b) / d).rem_euclid(6.0)
    } else if max == g {
        (b - r) / d + 2.0
    } else {
        (r - g) / d + 4.0
    };
    h * 60.0
}

fn from_hsl(h: f64, s: f64, l: f64) -> (f64, f64, f64) {
    let c = (1.0 - (2.0 * l - 1.0).abs()) * s;
    let x = c * (1.0 - ((h / 60.0).rem_euclid(2.0) - 1.0).abs());
    let m = l - c / 2.0;
    let (r, g, b) = match (h.rem_euclid(360.0) / 60.0) as u32 {
        0 => (c, x, 0.0),
        1 => (x, c, 0.0),
        2 => (0.0, c, x),
        3 => (0.0, x, c),
        4 => (x, 0.0, c),
        _ => (c, 0.0, x),
    };
    (r + m, g + m, b + m)
}

/// A usual terminal hue, leaned toward the accent's by at most 15 degrees,
/// at a lightness that reads on the background.
fn harmonized(hue: f64, accent: f64, light: bool) -> String {
    let mut d = (accent - hue).rem_euclid(360.0);
    if d > 180.0 {
        d -= 360.0;
    }
    let lean = d.signum() * (d.abs() / 2.0).min(15.0);
    let l = if light { 0.40 } else { 0.68 };
    to_hex(from_hsl(hue + lean, 0.60, l))
}

fn mix_rgb(a: (f64, f64, f64), b: (f64, f64, f64), t: f64) -> (f64, f64, f64) {
    let t = t.clamp(0.0, 1.0);
    (
        a.0 + (b.0 - a.0) * t,
        a.1 + (b.1 - a.1) * t,
        a.2 + (b.2 - a.2) * t,
    )
}

fn mix_hex(a: &str, b: &str, t: f64) -> String {
    let ca = hex(a).unwrap_or((0.1, 0.1, 0.1));
    let cb = hex(b).unwrap_or((0.9, 0.9, 0.9));
    to_hex(mix_rgb(ca, cb, t))
}

fn brighten(color: &str, light: bool) -> String {
    let target = if light { "#000000" } else { "#ffffff" };
    mix_hex(color, target, if light { 0.16 } else { 0.22 })
}

/// Fills in every canonical Omarchy `colors.toml` semantic key from whatever
/// subset (Matugen, Base16, Noctalia, or user-picked core roles) is present.
pub fn complete_palette(
    base: &BTreeMap<String, String>,
    light: bool,
) -> BTreeMap<String, String> {
    let mut p = base.clone();
    p.insert("mode".into(), if light { "light" } else { "dark" }.into());

    let get = |m: &BTreeMap<String, String>, keys: &[&str], fallback: &str| -> String {
        for k in keys {
            if let Some(v) = m.get(*k) {
                if hex(v).is_some() {
                    return v.to_ascii_lowercase();
                }
            }
        }
        fallback.to_string()
    };

    let bg = get(&p, &["background", "color0"], if light { "#f5f5f7" } else { "#14161b" });
    let fg = get(&p, &["foreground", "color7"], if light { "#181a20" } else { "#e6e9ef" });
    let accent = get(&p, &["accent", "color4"], if light { "#2463eb" } else { "#7aa2f7" });
    let dark_bg = get(
        &p,
        &["dark_background"],
        &mix_hex(&bg, if light { "#d8dce6" } else { "#000000" }, if light { 0.35 } else { 0.28 }),
    );
    let darker_bg = get(
        &p,
        &["darker_background"],
        &mix_hex(&dark_bg, if light { "#c8cdd8" } else { "#000000" }, if light { 0.30 } else { 0.35 }),
    );
    let lighter_bg = get(
        &p,
        &["lighter_background", "color8"],
        &mix_hex(&bg, &fg, if light { 0.08 } else { 0.12 }),
    );
    let dark_fg = get(&p, &["dark_foreground"], &mix_hex(&fg, &bg, 0.26));
    let light_fg = get(
        &p,
        &["light_foreground"],
        &mix_hex(&fg, if light { "#000000" } else { "#ffffff" }, 0.14),
    );
    let bright_fg = get(
        &p,
        &["bright_foreground", "color15"],
        &mix_hex(&fg, if light { "#000000" } else { "#ffffff" }, 0.32),
    );
    let selection = get(
        &p,
        &["selection", "selection_background"],
        &mix_hex(&bg, &accent, 0.28),
    );
    let sel_fg = get(&p, &["selection_foreground"], &fg);
    let muted = get(&p, &["muted", "color8"], &mix_hex(&bg, &fg, 0.48));

    let accent_hue = hue_of(hex(&accent).unwrap_or((0.5, 0.5, 0.5)));
    let red = get(&p, &["red", "color1"], &harmonized(4.0, accent_hue, light));
    let orange = get(&p, &["orange"], &harmonized(28.0, accent_hue, light));
    let yellow = get(&p, &["yellow", "color3"], &harmonized(48.0, accent_hue, light));
    let green = get(&p, &["green", "color2"], &harmonized(128.0, accent_hue, light));
    let cyan = get(&p, &["cyan", "color6"], &harmonized(185.0, accent_hue, light));
    let blue = get(&p, &["blue", "color4"], &harmonized(218.0, accent_hue, light));
    let magenta = get(&p, &["magenta", "color5"], &harmonized(295.0, accent_hue, light));
    let brown = get(&p, &["brown"], &mix_hex(&orange, &bg, 0.35));

    let bright_red = get(&p, &["bright_red", "color9"], &brighten(&red, light));
    let bright_yellow = get(&p, &["bright_yellow", "color11"], &brighten(&yellow, light));
    let bright_green = get(&p, &["bright_green", "color10"], &brighten(&green, light));
    let bright_cyan = get(&p, &["bright_cyan", "color14"], &brighten(&cyan, light));
    let bright_blue = get(&p, &["bright_blue", "color12"], &brighten(&blue, light));
    let bright_magenta = get(&p, &["bright_magenta", "color13"], &brighten(&magenta, light));

    for (k, v) in [
        ("background", bg),
        ("dark_background", dark_bg),
        ("darker_background", darker_bg),
        ("lighter_background", lighter_bg),
        ("foreground", fg),
        ("dark_foreground", dark_fg),
        ("light_foreground", light_fg),
        ("bright_foreground", bright_fg),
        ("accent", accent),
        ("selection", selection.clone()),
        ("selection_background", selection),
        ("selection_foreground", sel_fg),
        ("muted", muted),
        ("red", red),
        ("orange", orange),
        ("yellow", yellow),
        ("green", green),
        ("cyan", cyan),
        ("blue", blue),
        ("magenta", magenta),
        ("brown", brown),
        ("bright_red", bright_red),
        ("bright_yellow", bright_yellow),
        ("bright_green", bright_green),
        ("bright_cyan", bright_cyan),
        ("bright_blue", bright_blue),
        ("bright_magenta", bright_magenta),
    ] {
        p.insert(k.into(), v);
    }
    p
}

fn scheme_flag(scheme: &str) -> &'static str {
    match scheme {
        "vibrant" => "scheme-vibrant",
        "fidelity" => "scheme-fidelity",
        "neutral" => "scheme-neutral",
        "content" => "scheme-content",
        "monochrome" => "scheme-monochrome",
        "expressive" => "scheme-expressive",
        "fruit-salad" => "scheme-fruit-salad",
        "rainbow" => "scheme-rainbow",
        _ => "scheme-tonal-spot",
    }
}

fn read_matugen_role(matugen_json: &Value, name: &str, scheme: &str) -> Option<String> {
    matugen_json
        .pointer(&format!("/colors/{name}/{scheme}/color"))
        .or_else(|| matugen_json.pointer(&format!("/colors/{name}/{scheme}")))
        .and_then(Value::as_str)
        .filter(|c| hex(c).is_some())
        .map(|c| c.to_ascii_lowercase())
}

/// Extracts all available Material Design 3 roles from Matugen's JSON output.
pub fn roles_from_json(matugen_json: &Value, light: bool) -> Result<BTreeMap<String, String>> {
    let scheme = if light { "light" } else { "dark" };
    let mut roles = BTreeMap::new();
    const ALL_ROLES: &[&str] = &[
        "source_color",
        "primary",
        "on_primary",
        "primary_container",
        "on_primary_container",
        "secondary",
        "on_secondary",
        "secondary_container",
        "on_secondary_container",
        "tertiary",
        "on_tertiary",
        "tertiary_container",
        "on_tertiary_container",
        "background",
        "on_background",
        "surface",
        "surface_dim",
        "surface_bright",
        "surface_container_lowest",
        "surface_container_low",
        "surface_container",
        "surface_container_high",
        "surface_container_highest",
        "on_surface",
        "on_surface_variant",
        "outline",
        "outline_variant",
        "error",
        "on_error",
        "error_container",
        "on_error_container",
    ];
    for name in ALL_ROLES {
        if let Some(c) = read_matugen_role(matugen_json, name, scheme) {
            roles.insert((*name).to_string(), c);
        }
    }
    for required in ["primary", "surface", "on_surface"] {
        if !roles.contains_key(required) {
            return fail(format!("Matugen gave no {required} colour"));
        }
    }
    Ok(roles)
}

fn run_matugen_json(cache: &Path, args: &[std::ffi::OsString]) -> Result<Value> {
    let matugen = matugen()
        .ok_or_else(|| Error("wallpaper colours need Matugen, which isn't installed".into()))?;
    // An empty config with `[templates]` (required by Matugen 4.x), so the user's
    // own Matugen templates never run.
    fs::create_dir_all(cache).at(cache)?;
    let config = cache.join("matugen.toml");
    crate::fsx::write_atomic(&config, b"[config]\n[templates]\n", 0o644)?;
    let mut child = Command::new(matugen)
        .args(args)
        .arg("--config")
        .arg(&config)
        .stdin(Stdio::null())
        .stdout(Stdio::piped())
        .stderr(Stdio::null())
        .spawn()
        .map_err(|e| Error(format!("could not run matugen: {e}")))?;
    let mut stdout = child
        .stdout
        .take()
        .ok_or_else(|| Error("could not read matugen output".into()))?;
    let reader = std::thread::spawn(move || {
        let mut buf = Vec::new();
        let _ = std::io::Read::read_to_end(&mut stdout, &mut buf);
        buf
    });
    let started = Instant::now();
    loop {
        if child.try_wait()?.is_some() {
            break;
        }
        if started.elapsed() > Duration::from_secs(60) {
            let _ = child.kill();
            let _ = child.wait();
            let _ = reader.join();
            return fail("Matugen took too long with that picture");
        }
        std::thread::sleep(Duration::from_millis(50));
    }
    let _ = child.wait()?;
    let stdout_bytes = reader.join().unwrap_or_default();
    serde_json::from_slice(&stdout_bytes)
        .map_err(|_| Error("Matugen couldn't read that picture".into()))
}

/// Generates full Material Design 3 roles from an image via Matugen.
pub fn matugen_roles_from_image(
    cache: &Path,
    picture: &Path,
    light: bool,
    scheme: &str,
    source_index: u8,
) -> Result<BTreeMap<String, String>> {
    let idx = source_index.min(3).to_string();
    let args: Vec<std::ffi::OsString> = vec![
        "image".into(),
        picture.as_os_str().to_os_string(),
        "--mode".into(),
        (if light { "light" } else { "dark" }).into(),
        "--type".into(),
        scheme_flag(scheme).into(),
        "--json".into(),
        "hex".into(),
        "--dry-run".into(),
        "--source-color-index".into(),
        idx.into(),
    ];
    let v = run_matugen_json(cache, &args)?;
    roles_from_json(&v, light)
}

/// Generates full Material Design 3 roles from a `#rrggbb` seed colour via Matugen.
pub fn matugen_roles_from_hex(
    cache: &Path,
    seed_hex: &str,
    light: bool,
    scheme: &str,
) -> Result<BTreeMap<String, String>> {
    if hex(seed_hex).is_none() {
        return fail(format!("invalid seed colour {seed_hex:?}"));
    }
    let args: Vec<std::ffi::OsString> = vec![
        "color".into(),
        "hex".into(),
        seed_hex.into(),
        "--mode".into(),
        (if light { "light" } else { "dark" }).into(),
        "--type".into(),
        scheme_flag(scheme).into(),
        "--json".into(),
        "hex".into(),
        "--dry-run".into(),
    ];
    let v = run_matugen_json(cache, &args)?;
    let mut roles = roles_from_json(&v, light)?;
    roles
        .entry("source_color".into())
        .or_insert_with(|| seed_hex.to_ascii_lowercase());
    Ok(roles)
}

/// Matugen's roles → an Omarchy colors.toml palette.
pub fn palette_from(matugen_json: &Value, light: bool) -> Result<BTreeMap<String, String>> {
    let scheme = if light { "light" } else { "dark" };
    let role = |name: &str| -> Result<String> {
        read_matugen_role(matugen_json, name, scheme)
            .ok_or_else(|| Error(format!("Matugen gave no {name} colour")))
    };
    let mut p = BTreeMap::new();
    p.insert("mode".into(), scheme.to_string());
    for (key, name) in [
        ("accent", "primary"),
        ("background", "surface"),
        ("foreground", "on_surface"),
        ("selection", "primary_container"),
        ("selection_foreground", "on_primary_container"),
        ("muted", "outline"),
        ("dark_background", "surface_container_lowest"),
        ("lighter_background", "surface_container_high"),
        ("dark_foreground", "on_surface_variant"),
        ("red", "error"),
    ] {
        p.insert(key.to_string(), role(name)?);
    }
    let accent = hue_of(hex(&p["accent"]).unwrap_or((0.5, 0.5, 0.5)));
    for (key, hue) in [
        ("orange", 28.0),
        ("yellow", 48.0),
        ("green", 125.0),
        ("cyan", 185.0),
        ("blue", 218.0),
        ("magenta", 295.0),
    ] {
        p.insert(key.to_string(), harmonized(hue, accent, light));
    }
    Ok(complete_palette(&p, light))
}

fn toml_text(p: &BTreeMap<String, String>) -> String {
    let mut out = String::from("# Made by Origami from the wallpaper with Matugen.\n");
    for (k, v) in p {
        out.push_str(&format!("{k} = \"{v}\"\n"));
    }
    out
}

impl Colors {
    pub fn new(ctx: Ctx, desktop: Desktop) -> Colors {
        Colors { ctx, desktop }
    }

    pub fn from_env() -> Result<Colors> {
        let ctx = Ctx::from_env()?;
        let desktop = Desktop::from_env().with_home(ctx.home.clone());
        Ok(Colors::new(ctx, desktop))
    }

    fn state_file(&self) -> PathBuf {
        self.ctx.state.join("wallpaper-colors.json")
    }

    /// The palette Origami alone reads, in Origami mode.
    pub fn published(&self) -> PathBuf {
        self.ctx.state.join("wallpaper-colors.toml")
    }

    fn theme_dir(&self) -> PathBuf {
        self.desktop.user_themes().join(THEME)
    }

    fn load(&self) -> Remembered {
        fs::read(self.state_file())
            .ok()
            .and_then(|b| serde_json::from_slice(&b).ok())
            .unwrap_or_default()
    }

    fn save(&self, r: &Remembered) -> Result<()> {
        fs::create_dir_all(&self.ctx.state).at(&self.ctx.state)?;
        let f = self.state_file();
        let bytes = serde_json::to_vec_pretty(r)?;
        crate::fsx::write_atomic(&f, &bytes, 0o600)
    }

    /// Installs `matugen` automatically via `pkexec` using the detected distro
    /// package manager when missing, and records `installed_matugen = true` so
    /// Origami can safely remove it later without touching user-installed packages.
    pub fn ensure_matugen(&self) -> Result<bool> {
        if matugen().is_some() {
            return Ok(false);
        }
        if env::var_os("ORIGAMI_MATUGEN").is_some() || env::var_os("ORIGAMI_OMARCHY_LOG").is_some()
        {
            return fail("wallpaper colours need Matugen, which isn't installed");
        }
        crate::packages::install_with_pkexec(&["matugen"], "Matugen")?;
        if matugen().is_none() {
            return fail("could not install matugen automatically");
        }
        let _guard = STATE_LOCK.lock().unwrap_or_else(|e| e.into_inner());
        let mut r = self.load();
        r.installed_matugen = true;
        self.save(&r)?;
        Ok(true)
    }

    /// Safely removes `matugen` when Origami installed it and wallpaper colours
    /// are no longer active (or user explicitly asks to remove Origami's copy).
    pub fn remove_matugen(&self) -> Result<bool> {
        let _guard = STATE_LOCK.lock().unwrap_or_else(|e| e.into_inner());
        let mut r = self.load();
        if !r.installed_matugen {
            return Ok(false);
        }
        if matugen().is_none() {
            r.installed_matugen = false;
            self.save(&r)?;
            return Ok(true);
        }
        crate::packages::remove_with_pkexec(&["matugen"], "Matugen")?;
        r.installed_matugen = false;
        self.save(&r)?;
        Ok(true)
    }

    /// Whether Origami installed `matugen` itself (eligible for safe removal).
    pub fn installed_by_origami(&self) -> bool {
        self.load().installed_matugen
    }

    pub fn status(&self) -> Status {
        let r = self.load();
        let file = match r.mode {
            Mode::Origami => self.published(),
            Mode::Everything => self.theme_dir().join("colors.toml"),
            Mode::Off => PathBuf::new(),
        };
        let palette = fs::read_to_string(file)
            .ok()
            .and_then(|t| toml::from_str::<BTreeMap<String, String>>(&t).ok())
            .unwrap_or_default();
        Status {
            mode: r.mode,
            matugen: matugen().is_some(),
            source: r.source,
            palette,
        }
    }

    /// Makes a palette from a picture.
    pub fn palette(&self, picture: &Path, light: bool) -> Result<BTreeMap<String, String>> {
        self.palette_with_options(picture, light, "tonal-spot", 0)
    }

    /// Makes a palette from a picture with selectable Matugen scheme and seed index.
    pub fn palette_with_options(
        &self,
        picture: &Path,
        light: bool,
        scheme: &str,
        source_index: u8,
    ) -> Result<BTreeMap<String, String>> {
        let (palette, _) = self.palette_and_seed(picture, light, scheme, source_index)?;
        Ok(palette)
    }

    fn palette_and_seed(
        &self,
        picture: &Path,
        light: bool,
        scheme: &str,
        source_index: u8,
    ) -> Result<(BTreeMap<String, String>, Option<String>)> {
        let idx = source_index.min(3).to_string();
        let args: Vec<std::ffi::OsString> = vec![
            "image".into(),
            picture.as_os_str().to_os_string(),
            "--mode".into(),
            (if light { "light" } else { "dark" }).into(),
            "--type".into(),
            scheme_flag(scheme).into(),
            "--json".into(),
            "hex".into(),
            "--dry-run".into(),
            "--source-color-index".into(),
            idx.into(),
        ];
        let v = run_matugen_json(&self.ctx.cache, &args)?;
        let scheme_name = if light { "light" } else { "dark" };
        let seed = read_matugen_role(&v, "source_color", scheme_name);
        let palette = palette_from(&v, light)?;
        Ok((palette, seed))
    }

    /// Turns wallpaper colours off, or on for Origami or everything. `got`
    /// names packages the app just installed for it (matugen).
    pub fn set_mode(&self, mode: Mode, got: &[String]) -> Result<Vec<String>> {
        let _guard = STATE_LOCK.lock().unwrap_or_else(|e| e.into_inner());
        let mut r = self.load();
        if got.iter().any(|g| g == "matugen") {
            r.installed_matugen = true;
        }
        let mut report = Vec::new();
        if mode != Mode::Off && matugen().is_none() {
            return fail("wallpaper colours need Matugen, which isn't installed");
        }
        // Leaving Everything: back to the theme from before.
        if r.mode == Mode::Everything && mode != Mode::Everything {
            report.extend(self.leave_theme(&mut r)?);
        }
        if mode == Mode::Everything && r.mode != Mode::Everything {
            let now = self.desktop.current_theme().filter(|t| t != THEME);
            r.light = self.desktop.current_theme_light();
            r.previous_theme = now;
            r.applied = false;
        }
        r.mode = mode;
        r.source = None;
        let _ = fs::remove_file(self.published());
        self.save(&r)?;
        if mode == Mode::Off {
            report.push("wallpaper colours are off".into());
            return Ok(report);
        }
        report.extend(self.sync_locked(true)?);
        Ok(report)
    }

    fn leave_theme(&self, r: &mut Remembered) -> Result<Vec<String>> {
        let mut report = Vec::new();
        if r.applied && self.desktop.current_theme().as_deref() == Some(THEME) {
            if let Some(back) = r.previous_theme.clone() {
                self.desktop.set_theme(&back)?;
                report.push(format!("back to the theme {back}"));
            }
        }
        let dir = self.theme_dir();
        if dir.exists() {
            fs::remove_dir_all(&dir).at(&dir)?;
            report.push(format!("deleted {}", self.ctx.show(&dir)));
        }
        r.applied = false;
        r.previous_theme = None;
        Ok(report)
    }

    /// Remakes the palette if the wallpaper changed (or always, with `force`).
    pub fn sync(&self, force: bool) -> Result<Vec<String>> {
        let _guard = STATE_LOCK.lock().unwrap_or_else(|e| e.into_inner());
        self.sync_locked(force)
    }

    fn sync_locked(&self, force: bool) -> Result<Vec<String>> {
        let mut r = self.load();
        if r.mode == Mode::Off || matugen().is_none() {
            return Ok(Vec::new());
        }
        // Another theme was picked while everything followed the wallpaper:
        // that choice wins.
        if r.mode == Mode::Everything
            && r.applied
            && self.desktop.current_theme().as_deref() != Some(THEME)
        {
            let dir = self.theme_dir();
            let _ = fs::remove_dir_all(&dir);
            r = Remembered {
                installed_matugen: r.installed_matugen,
                ..Default::default()
            };
            self.save(&r)?;
            return Ok(vec![
                "another theme was picked, so wallpaper colours are off".into(),
            ]);
        }
        let Some(picture) = self.desktop.current_background() else {
            return Ok(Vec::new());
        };
        let light = match r.mode {
            Mode::Everything => r.light,
            _ => self.desktop.current_theme_light(),
        };
        if !force
            && r.source.as_ref() == Some(&picture)
            && (r.mode != Mode::Origami || r.light == light)
        {
            return Ok(Vec::new());
        }
        // Remembered even when nothing comes of it, so it isn't tried again.
        r.source = Some(picture.clone());
        if r.mode == Mode::Origami {
            r.light = light;
        }
        self.save(&r)?;
        if is_video(&picture) {
            return Ok(vec!["the background is a video, so the colours stay".into()]);
        }
        let (palette, seed) = self.palette_and_seed(&picture, light, "tonal-spot", 0)?;
        let text = toml_text(&palette);
        match r.mode {
            Mode::Origami => {
                let f = self.published();
                crate::fsx::write_atomic(&f, text.as_bytes(), 0o644)?;
                Ok(vec![format!("colours from {}", self.ctx.show(&picture))])
            }
            Mode::Everything => {
                let dir = self.theme_dir();
                fs::create_dir_all(&dir).at(&dir)?;
                crate::fsx::write_atomic(&dir.join("colors.toml"), text.as_bytes(), 0o644)?;
                // Give Chromium-family browsers Matugen's Material You seed colour
                // (rather than near-black background) so Chrome/Chromium/Brave/Edge
                // generate a cohesive tonal palette.
                let browser_hex = seed
                    .as_deref()
                    .or_else(|| palette.get("accent").map(String::as_str))
                    .unwrap_or("#7aa2f7");
                if let Some((r_f, g_f, b_f)) = hex(browser_hex) {
                    let rgb_line = format!(
                        "{},{},{}\n",
                        (r_f * 255.0).round() as u8,
                        (g_f * 255.0).round() as u8,
                        (b_f * 255.0).round() as u8
                    );
                    let _ = crate::fsx::write_atomic(
                        &dir.join("chromium.theme"),
                        rgb_line.as_bytes(),
                        0o644,
                    );
                }
                if !r.applied {
                    self.link_backgrounds(r.previous_theme.as_deref(), &picture)?;
                }
                self.desktop.set_theme_keeping_background(THEME)?;
                r.applied = true;
                self.save(&r)?;
                Ok(vec![format!(
                    "the theme {THEME} now takes its colours from {}",
                    self.ctx.show(&picture)
                )])
            }
            Mode::Off => Ok(Vec::new()),
        }
    }

    /// The made theme cycles through the old theme's backgrounds, and has
    /// at least the one on screen.
    fn link_backgrounds(&self, from: Option<&str>, on_screen: &Path) -> Result<()> {
        let dir = self.theme_dir().join("backgrounds");
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).at(&dir)?;
        let mut pictures = from
            .map(|t| self.desktop.theme_backgrounds(t))
            .unwrap_or_default();
        if !pictures.iter().any(|p| p == on_screen) {
            pictures.push(on_screen.to_path_buf());
        }
        for p in pictures {
            if let Some(name) = p.file_name() {
                let link = dir.join(name);
                if !link.exists() {
                    std::os::unix::fs::symlink(&p, &link).at(&link)?;
                }
            }
        }
        Ok(())
    }

    /// Matugen, when Origami installed it, it's off, and nothing needs it.
    pub fn leftovers(&self) -> Vec<String> {
        let r = self.load();
        if !r.installed_matugen || r.mode != Mode::Off {
            return Vec::new();
        }
        match crate::packages::unneeded_packages() {
            Some(u) if u.contains("matugen") => vec!["matugen".into()],
            _ => Vec::new(),
        }
    }

    /// Before uninstalling: back to the theme from before, without the made one.
    pub fn leave(&self) -> Result<Vec<String>> {
        let mut r = self.load();
        let mut report = self.leave_theme(&mut r)?;
        if r.installed_matugen && matugen().is_some() {
            report.push(format!(
                "Matugen was installed for wallpaper colours: {}",
                crate::packages::remove_hint("matugen")
            ));
        }
        Ok(report)
    }
}

/// Follows the wallpaper and the theme: remakes the palette whenever
/// Omarchy's `current` folder changes, until the process ends. `changed` is
/// told when something was remade. Watches the nearest folder that exists,
/// so Omarchy coming later is noticed too.
pub fn follow(home: &Path, colors: &dyn Fn() -> Result<Colors>, changed: &dyn Fn()) {
    follow_with_hook(home, colors, changed, &|| {});
}

/// Like [`follow`], and also invokes `desktop_changed` whenever Omarchy's
/// `current` folder updates (`background`, `theme`, `theme.name`), even when
/// wallpaper-theme mode is `Off` (e.g. so `origami.apps` in `matugen` mode
/// tracks wallpaper and theme changes live).
pub fn follow_with_hook(
    home: &Path,
    colors: &dyn Fn() -> Result<Colors>,
    changed: &dyn Fn(),
    desktop_changed: &dyn Fn(),
) {
    use rustix::event::{poll, PollFd, PollFlags};
    use rustix::fs::inotify;
    let current = home.join(".local/state/omarchy/current");
    let settle = rustix::event::Timespec {
        tv_sec: 0,
        tv_nsec: 120_000_000,
    };
    let flags = inotify::WatchFlags::CREATE
        | inotify::WatchFlags::MOVED_TO
        | inotify::WatchFlags::CLOSE_WRITE
        | inotify::WatchFlags::DELETE_SELF
        | inotify::WatchFlags::MOVE_SELF;
    let mut buf = [std::mem::MaybeUninit::<u8>::uninit(); 4096];

    loop {
        let Ok(fd) = inotify::init(inotify::CreateFlags::NONBLOCK | inotify::CreateFlags::CLOEXEC)
        else {
            return;
        };
        let mut watched = current.clone();
        while !watched.exists() {
            match watched.parent() {
                Some(p) => watched = p.to_path_buf(),
                None => return,
            }
        }
        let there = watched == current;
        if inotify::add_watch(&fd, &watched, flags).is_err() {
            return;
        }
        // Keep this inotify fd alive across bursts so events arriving during
        // `c.sync(false)` stay queued in the kernel and are never dropped.
        loop {
            let mut fds = [PollFd::new(&fd, PollFlags::IN)];
            if !matches!(poll(&mut fds, None), Ok(n) if n > 0) {
                continue;
            }
            let mut relevant = false;
            let mut rearm = false;
            loop {
                let mut reader = inotify::Reader::new(&fd, &mut buf);
                while let Ok(e) = reader.next() {
                    let ev_flags = e.events();
                    if ev_flags.intersects(
                        inotify::ReadFlags::DELETE_SELF
                            | inotify::ReadFlags::MOVE_SELF
                            | inotify::ReadFlags::IGNORED,
                    ) {
                        rearm = true;
                    }
                    let name = e
                        .file_name()
                        .map(|n| n.to_string_lossy().into_owned())
                        .unwrap_or_default();
                    if !there || matches!(name.as_str(), "background" | "theme.name" | "theme") {
                        relevant = true;
                    }
                }
                let mut fds = [PollFd::new(&fd, PollFlags::IN)];
                if !matches!(poll(&mut fds, Some(&settle)), Ok(n) if n > 0) {
                    break;
                }
            }
            if there && relevant {
                if let Ok(c) = colors() {
                    if c.sync(false).is_ok_and(|r| !r.is_empty()) {
                        changed();
                    }
                }
                desktop_changed();
            }
            if rearm || (!there && current.exists()) {
                break;
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn material_roles_become_omarchy_keys() {
        let mut colors = serde_json::Map::new();
        for (role, c) in [
            ("primary", "#ffb3ae"),
            ("surface", "#1a1111"),
            ("on_surface", "#f1dedd"),
            ("primary_container", "#733330"),
            ("on_primary_container", "#ffdad7"),
            ("outline", "#a08c8a"),
            ("surface_container_lowest", "#140c0b"),
            ("surface_container_high", "#322827"),
            ("on_surface_variant", "#d8c2bf"),
            ("error", "#ffb4ab"),
        ] {
            colors.insert(
                role.into(),
                serde_json::json!({"dark": {"color": c}, "light": {"color": "#FFFFFF"}}),
            );
        }
        let v = serde_json::json!({ "colors": colors });
        let p = palette_from(&v, false).unwrap();
        assert_eq!(p["accent"], "#ffb3ae");
        assert_eq!(p["background"], "#1a1111");
        assert_eq!(p["mode"], "dark");
        // Green stays green, leaned at most 15° toward the pink accent.
        let g = hue_of(hex(&p["green"]).unwrap());
        // (8-bit colour rounds a degree or so either way.)
        assert!((108.0..=127.0).contains(&g), "{g}");
        assert_eq!(palette_from(&v, true).unwrap()["accent"], "#ffffff");
        assert!(palette_from(&serde_json::json!({}), false).is_err());
    }
}

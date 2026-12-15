//! The desktop around the compositor: how long it has been up, and Omarchy's
//! themes. Themes are listed by Omarchy (`omarchy theme list --folders`, so
//! a theme made for other hardware is left out exactly as Omarchy leaves it
//! out) and applied by Omarchy (`omarchy theme set`). Origami never writes a
//! theme itself, so a theme picked here is the user's own choice, made the
//! same way as from Omarchy's switcher, and stays when Origami is removed.

use std::collections::BTreeMap;
use std::env;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

use serde::Serialize;

use crate::error::{Error, Result};

#[derive(Clone, Debug)]
pub struct Desktop {
    home: PathBuf,
    /// Omarchy's own files (`$OMARCHY_PATH`), where its built-in themes live.
    omarchy_path: PathBuf,
    /// The `omarchy` command, or None when this isn't Omarchy.
    omarchy: Option<PathBuf>,
    uptime_file: PathBuf,
}

#[derive(Clone, Debug, Serialize, PartialEq)]
pub struct Theme {
    /// The folder name, which `omarchy theme set` takes.
    pub id: String,
    /// The name Omarchy shows.
    pub name: String,
    pub current: bool,
    pub light: bool,
    /// Installed by the user (in ~/.config/omarchy/themes), not built in.
    pub user: bool,
    /// The palette's colours by key (background, foreground, accent, red…).
    pub colors: BTreeMap<String, String>,
    /// A picture of it: preview.png, or else its first background.
    pub preview: Option<PathBuf>,
}

#[derive(Clone, Debug, Serialize, PartialEq)]
pub struct Themes {
    /// False when there is no Omarchy to list or apply themes with.
    pub omarchy: bool,
    pub current: Option<String>,
    pub themes: Vec<Theme>,
    pub archived: Vec<String>,
}

pub(crate) struct ThemeLock(fs::File);

impl Drop for ThemeLock {
    fn drop(&mut self) {
        // A concurrent fork can retain a duplicate descriptor until exec.
        // Release the lock now so the next request can start immediately.
        let _ = self.0.unlock();
    }
}

impl Desktop {
    /// The real desktop. `ORIGAMI_OMARCHY` names another `omarchy` command,
    /// and `ORIGAMI_UPTIME_FILE` another /proc/uptime (both for tests).
    pub fn from_env() -> Desktop {
        let home = env::var_os("HOME").map(PathBuf::from).unwrap_or_default();
        let omarchy_path = env::var_os("OMARCHY_PATH")
            .map(PathBuf::from)
            .unwrap_or_else(|| PathBuf::from("/usr/share/omarchy"));
        let omarchy = env::var_os("ORIGAMI_OMARCHY")
            .map(PathBuf::from)
            .or_else(|| find_in_path("omarchy"));
        let uptime_file = env::var_os("ORIGAMI_UPTIME_FILE")
            .map(PathBuf::from)
            .unwrap_or_else(|| PathBuf::from("/proc/uptime"));
        Desktop::at(home, omarchy_path, omarchy, uptime_file)
    }

    /// The same desktop, for the user whose home is `home`.
    pub fn with_home(mut self, home: PathBuf) -> Desktop {
        self.home = home;
        self
    }

    pub fn at(
        home: PathBuf,
        omarchy_path: PathBuf,
        omarchy: Option<PathBuf>,
        uptime_file: PathBuf,
    ) -> Desktop {
        Desktop {
            home,
            omarchy_path,
            omarchy,
            uptime_file,
        }
    }

    /// Whole seconds since the machine started.
    pub fn uptime(&self) -> Result<u64> {
        let text = fs::read_to_string(&self.uptime_file).map_err(|e| {
            Error(format!(
                "could not read {}: {e}",
                self.uptime_file.display()
            ))
        })?;
        parse_uptime(&text)
            .ok_or_else(|| Error(format!("{} isn't an uptime", self.uptime_file.display())))
    }

    /// The theme in use, by folder name.
    pub fn current_theme(&self) -> Option<String> {
        let name =
            fs::read_to_string(self.home.join(".local/state/omarchy/current/theme.name")).ok()?;
        let name = name.trim();
        (!name.is_empty()).then(|| name.to_string())
    }

    pub fn themes(&self) -> Result<Themes> {
        let Some(omarchy) = &self.omarchy else {
            return Ok(Themes {
                omarchy: false,
                current: None,
                themes: Vec::new(),
                archived: self.archived_themes(),
            });
        };
        let out = theme_output(omarchy, &["list", "--folders"], false)?;
        if !out.status.success() {
            return Err(Error(format!(
                "omarchy theme list failed: {}",
                String::from_utf8_lossy(&out.stderr).trim()
            )));
        }
        let current = self.current_theme();
        let themes = String::from_utf8_lossy(&out.stdout)
            .lines()
            .map(str::trim)
            .filter(|id| valid_id(id))
            .filter_map(|id| self.theme(id, current.as_deref()))
            .collect();
        Ok(Themes {
            omarchy: true,
            current,
            themes,
            archived: self.archived_themes(),
        })
    }

    pub(crate) fn theme(&self, id: &str, current: Option<&str>) -> Option<Theme> {
        let user_dir = self.home.join(".config/omarchy/themes").join(id);
        let (dir, user) = if user_dir.is_dir() {
            (user_dir, true)
        } else {
            (self.omarchy_path.join("themes").join(id), false)
        };
        if !dir.is_dir() {
            return None;
        }
        let colors = fs::read_to_string(dir.join("colors.toml"))
            .map(|t| parse_colors(&t))
            .unwrap_or_default();
        let light =
            dir.join("light.mode").exists() || colors.get("mode").is_some_and(|m| m == "light");
        let colors = colors
            .into_iter()
            .filter(|(_, v)| v.starts_with('#'))
            .collect();
        Some(Theme {
            id: id.to_string(),
            name: display_name(id),
            current: current == Some(id),
            light,
            user,
            colors,
            preview: preview(&dir),
        })
    }

    /// Applies a theme through Omarchy. Only a theme Omarchy lists is passed
    /// on, so nothing else ever reaches the command line.
    /// The background Omarchy shows now (its `current/background` link).
    pub fn current_background(&self) -> Option<PathBuf> {
        let link = self.home.join(".local/state/omarchy/current/background");
        fs::canonicalize(link).ok()
    }

    /// Shows a picture as the background, the way Omarchy's own switcher
    /// does (`omarchy theme bg set`). The next theme switch replaces it.
    pub fn set_background(&self, picture: &Path) -> Result<()> {
        let omarchy = self
            .omarchy
            .as_ref()
            .ok_or_else(|| Error("backgrounds need Omarchy".into()))?;
        let path = picture
            .to_str()
            .ok_or_else(|| Error("the picture's path is not text".into()))?;
        if logged(&format!("omarchy theme bg set {path}")) {
            return Ok(());
        }
        crate::wallpaper_engine::stop_active(&crate::ctx::Ctx::for_home(self.home.clone()));
        let out = run_output(omarchy, &["theme", "bg", "set", path])
            .map_err(|e| Error(format!("could not run omarchy: {e}")))?;
        if out.status.success() {
            Ok(())
        } else {
            let why = String::from_utf8_lossy(&out.stderr).trim().to_string();
            Err(Error(format!(
                "omarchy theme bg set failed{}",
                if why.is_empty() {
                    String::new()
                } else {
                    format!(": {why}")
                }
            )))
        }
    }

    /// Switches to one of the user's themes and keeps the picture on screen
    /// (`OMARCHY_THEME_SKIP_BACKGROUND`): for a theme made from that picture.
    pub fn set_theme_keeping_background(&self, id: &str) -> Result<()> {
        let _lock = self.lock_themes()?;
        let omarchy = self
            .omarchy
            .as_ref()
            .ok_or_else(|| Error("themes need Omarchy".into()))?;
        if !valid_id(id) {
            return Err(Error(format!("there is no theme called {id:?}")));
        }
        if logged(&format!("omarchy theme set {id} (keeping the background)")) {
            return Ok(());
        }
        let out = theme_output(omarchy, &["set", id], true)?;
        if out.status.success() {
            self.sync_theme_browser(id);
            Ok(())
        } else {
            Err(Error(format!("omarchy theme set {id} failed")))
        }
    }

    /// Whether the theme in use is a light one.
    pub fn current_theme_light(&self) -> bool {
        let dir = self.home.join(".local/state/omarchy/current/theme");
        if dir.join("light.mode").exists() {
            return true;
        }
        fs::read_to_string(dir.join("colors.toml")).is_ok_and(|t| {
            t.lines().any(|l| {
                let l = l.trim();
                if l.is_empty() || l.starts_with('#') {
                    return false;
                }
                let Some((k, v)) = l.split_once('=') else {
                    return false;
                };
                if k.trim() != "mode" {
                    return false;
                }
                let v = v.split('#').next().unwrap_or("").trim().trim_matches(|c| c == '"' || c == '\'');
                v.eq_ignore_ascii_case("light")
            })
        })
    }

    /// The folder of the user's own themes.
    pub fn user_themes(&self) -> PathBuf {
        self.home.join(".config/omarchy/themes")
    }

    // A per-home advisory lock covers the daemon, scheduled changes and CLI.
    // Never queue stale requests or block a D-Bus executor waiting for a writer.
    pub(crate) fn lock_themes(&self) -> Result<ThemeLock> {
        let dir = self.home.join(".config/omarchy");
        fs::create_dir_all(&dir)?;
        let lock = fs::File::open(dir)?;
        match lock.try_lock() {
            Ok(()) => Ok(ThemeLock(lock)),
            Err(fs::TryLockError::WouldBlock) => Err(Error(
                "Another theme change is in progress. Please try again when it finishes.".into(),
            )),
            Err(fs::TryLockError::Error(e)) => Err(e.into()),
        }
    }

    // Keep archives beside the live folder so moves stay on the same filesystem.
    pub(crate) fn archive_dir(&self) -> PathBuf {
        self.home.join(".config/omarchy/origami-archived-themes")
    }

    fn archived_themes(&self) -> Vec<String> {
        let dir = self.archive_dir();
        if dir.is_symlink() {
            return Vec::new();
        }
        let mut ids: Vec<_> = fs::read_dir(dir)
            .into_iter()
            .flatten()
            .flatten()
            .filter(|e| e.file_type().is_ok_and(|t| t.is_dir()))
            .filter_map(|e| e.file_name().into_string().ok())
            .filter(|id| valid_id(id))
            .collect();
        ids.sort();
        ids
    }

    pub fn archive_theme(&self, id: &str, restore: bool) -> Result<()> {
        use rustix::fs::{renameat_with, RenameFlags, CWD};
        if !valid_id(id) {
            return Err(Error("Invalid theme name".into()));
        }
        let _lock = self.lock_themes()?;
        if self.current_theme().as_deref() == Some(id) {
            return Err(Error("Switch to another theme first.".into()));
        }
        let (mut from, mut to) = (self.user_themes(), self.archive_dir());
        if restore {
            std::mem::swap(&mut from, &mut to);
        }
        if from.is_symlink() || to.is_symlink() || !fs::symlink_metadata(from.join(id))?.is_dir() {
            return Err(Error("Only ordinary user theme folders can be moved.".into()));
        }
        fs::create_dir_all(&to)?;
        renameat_with(CWD, from.join(id), CWD, to.join(id), RenameFlags::NOREPLACE)
            .map_err(|e| Error(format!("Could not move {id}: {e}")))
    }

    /// Every background a theme has: its own, and those the user added.
    pub fn theme_backgrounds(&self, id: &str) -> Vec<PathBuf> {
        if !valid_id(id) {
            return Vec::new();
        }
        let dirs = [
            self.omarchy_path
                .join("themes")
                .join(id)
                .join("backgrounds"),
            self.user_themes().join(id).join("backgrounds"),
            self.home.join(".config/omarchy/backgrounds").join(id),
        ];
        let mut out: Vec<PathBuf> = dirs
            .iter()
            .flat_map(|d| fs::read_dir(d).into_iter().flatten().flatten())
            .filter_map(|e| fs::canonicalize(e.path()).ok())
            .filter(|p| p.is_file())
            .collect();
        out.sort();
        out.dedup();
        out
    }

    /// The lines `omarchy <args>` prints, for its list and current commands.
    pub fn omarchy_lines(&self, args: &[&str]) -> Result<Vec<String>> {
        let omarchy = self
            .omarchy
            .as_ref()
            .ok_or_else(|| Error("this needs Omarchy".into()))?;
        let out =
            run_output(omarchy, args).map_err(|e| Error(format!("could not run omarchy: {e}")))?;
        if !out.status.success() {
            return Err(Error(format!("omarchy {} failed", args.join(" "))));
        }
        Ok(String::from_utf8_lossy(&out.stdout)
            .lines()
            .map(|l| l.trim().to_string())
            .filter(|l| !l.is_empty())
            .collect())
    }

    /// Runs `omarchy <args>` for a change, such as `font set <name>`.
    pub fn omarchy_do(&self, args: &[&str]) -> Result<()> {
        if logged(&format!("omarchy {}", args.join(" "))) {
            return Ok(());
        }
        self.omarchy_lines(args).map(|_| ())
    }

    /// Moves Omarchy on to the theme's next background.
    pub fn next_background(&self) -> bool {
        if logged("omarchy theme bg next") {
            return true;
        }
        self.omarchy.as_ref().is_some_and(|o| {
            run_output(o, &["theme", "bg", "next"]).is_ok_and(|out| out.status.success())
        })
    }

    /// Runs `omarchy theme <verb> <arg>`, which installs a theme from a git
    /// repository (and puts it on) or removes a user's theme.
    pub fn omarchy_theme(&self, verb: &str, arg: &str) -> Result<()> {
        let omarchy = self
            .omarchy
            .as_ref()
            .ok_or_else(|| Error("themes need Omarchy".into()))?;
        // A scratch run (or a test) must never reach the live desktop:
        // `omarchy theme` also recolours the shell, browsers and boot splash.
        if logged(&format!("omarchy theme {verb} {arg}")) {
            return Ok(());
        }
        let out = theme_output(omarchy, &[verb, arg], false)?;
        if out.status.success() {
            return Ok(());
        }
        let mut why = String::from_utf8_lossy(&out.stderr).trim().to_string();
        if why.is_empty() {
            why = String::from_utf8_lossy(&out.stdout).trim().to_string();
        }
        let why = why.lines().last().unwrap_or("").to_string();
        Err(Error(if why.is_empty() {
            format!("omarchy theme {verb} failed")
        } else {
            format!("omarchy theme {verb} failed: {why}")
        }))
    }

    pub(crate) fn theme_dir(&self, id: &str) -> Option<PathBuf> {
        let user = self.user_themes().join(id);
        if user.is_dir() {
            return Some(user);
        }
        let built = self.omarchy_path.join("themes").join(id);
        if built.is_dir() {
            return Some(built);
        }
        None
    }

    /// Reads the target theme's background colour (`rrggbb`, no `#`) for fast
    /// Chromium-family policy pre-application.
    fn theme_background_hex(&self, id: &str) -> Option<String> {
        let dir = self.theme_dir(id)?;
        read_dir_browser_hex(&dir)
    }

    /// Update browser policy only after a successful switch, under the same lock.
    fn sync_theme_browser(&self, id: &str) {
        if std::env::var_os("ORIGAMI_OMARCHY_LOG").is_some()
            || std::env::var_os("ORIGAMI_RELOAD_LOG").is_some()
            || !Path::new("/usr/bin/omarchy-theme-set-browser-policy").is_file()
        {
            return;
        }
        let Some(hex) = self.theme_background_hex(id) else {
            return;
        };
        let _ = apply_browser_theme_color(&hex);
    }

    pub fn set_theme(&self, id: &str) -> Result<()> {
        let lock = self.lock_themes()?;
        self.apply_theme(id, &lock)
    }

    pub(crate) fn apply_theme(&self, id: &str, _lock: &ThemeLock) -> Result<()> {
        let omarchy = self
            .omarchy
            .as_ref()
            .ok_or_else(|| Error("themes need Omarchy".into()))?;
        if !valid_id(id) || self.theme_dir(id).is_none() {
            return Err(Error(format!("there is no theme called {id:?}")));
        }
        if logged(&format!("omarchy theme set {id}")) {
            return Ok(());
        }
        let out = theme_output(omarchy, &["set", id], false)?;
        if out.status.success() {
            self.sync_theme_browser(id);
            // If the activated theme asks for Origami's live Prism wallpaper, start it once without leaving zombies.
            if let Some(dir) = self.theme_dir(id) {
                if (dir.join("origami-wallpaper").exists() || dir.join("omagami-wallpaper").exists())
                    && !process_running("origami-prism")
                {
                    if let Some(bin) = find_in_path("origami-prism").or_else(|| {
                        let local = self.home.join(".local/bin/origami-prism");
                        local.is_file().then_some(local)
                    }) {
                        std::thread::spawn(move || {
                            if let Ok(mut child) = Command::new(bin)
                                .arg("--wallpaper")
                                .stdin(Stdio::null())
                                .stdout(Stdio::null())
                                .stderr(Stdio::null())
                                .spawn()
                            {
                                let _ = child.wait();
                            }
                        });
                    }
                }
            }
            // Keep Liquid Glass `default_theme` (light/dark) aligned with the newly applied theme.
            if std::env::var_os("ORIGAMI_OMARCHY_LOG").is_none() {
                std::thread::spawn(|| {
                    if let Ok(mut o) = crate::module::Origami::open_env() {
                        let _ = o.sync(Some("origami.glass"));
                    }
                });
            }
            Ok(())
        } else {
            let why = String::from_utf8_lossy(&out.stderr);
            let why = why.trim();
            Err(Error(if why.is_empty() {
                format!("omarchy theme set {id} failed")
            } else {
                format!("omarchy theme set {id} failed: {why}")
            }))
        }
    }
}

/// A display as Omarchy's monitor panel sees it.
#[derive(Clone, Debug, Serialize, serde::Deserialize, PartialEq)]
#[serde(rename_all = "camelCase")]
pub struct Display {
    pub name: String,
    #[serde(default)]
    pub make: String,
    #[serde(default)]
    pub model: String,
    #[serde(default)]
    pub enabled: bool,
    #[serde(default)]
    pub focused: bool,
    pub width: u32,
    pub height: u32,
    #[serde(default)]
    pub refresh_rate: f64,
    #[serde(default = "one")]
    pub scale: f64,
    #[serde(default)]
    pub x: i32,
    #[serde(default)]
    pub y: i32,
    #[serde(default)]
    pub transform: u8,
    #[serde(default)]
    pub available_modes: Vec<String>,
}

fn one() -> f64 {
    1.0
}

/// What `SetDisplay` can change.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum DisplayPart {
    /// WIDTHxHEIGHT@RATE
    Mode,
    /// A number such as 1.25
    Scale,
    /// 0, 90, 180 or 270
    Rotation,
}

impl DisplayPart {
    pub fn parse(what: &str) -> Result<DisplayPart> {
        match what {
            "mode" => Ok(DisplayPart::Mode),
            "scale" => Ok(DisplayPart::Scale),
            "rotation" => Ok(DisplayPart::Rotation),
            _ => Err(Error(format!("a display has no {what:?} to set"))),
        }
    }
}

impl Desktop {
    /// The displays, from `omarchy monitor state` (its last line is them as
    /// JSON).
    pub fn displays(&self) -> Result<Vec<Display>> {
        let omarchy = self
            .omarchy
            .as_ref()
            .ok_or_else(|| Error("displays need Omarchy".into()))?;
        let out = run_output(omarchy, &["monitor", "state"])
            .map_err(|e| Error(format!("could not run omarchy: {e}")))?;
        if !out.status.success() {
            return Err(Error("omarchy monitor state failed".into()));
        }
        let text = String::from_utf8_lossy(&out.stdout);
        let json = text
            .lines()
            .rev()
            .find(|l| l.trim_start().starts_with('['))
            .ok_or_else(|| Error("omarchy monitor state listed no displays".into()))?;
        serde_json::from_str(json).map_err(|e| Error(format!("could not read the displays: {e}")))
    }

    /// Changes one thing about a display through Omarchy, which applies it
    /// and saves it for that monitor. Only a listed display, and a value of
    /// the right shape, ever reaches the command line.
    pub fn set_display(&self, name: &str, what: DisplayPart, value: &str) -> Result<()> {
        let display = self.listed(name)?;
        let (command, value) = match what {
            DisplayPart::Mode => {
                // Hyprland lists modes as 2560x1440@279.96Hz; Omarchy takes them without the unit.
                let mode = value.trim_end_matches("Hz");
                let known = display
                    .available_modes
                    .iter()
                    .any(|m| m.trim_end_matches("Hz") == mode);
                if !known || !valid_mode(mode) {
                    return Err(Error(format!("{name} has no mode {value:?}")));
                }
                ("resolution", mode.to_string())
            }
            DisplayPart::Scale => {
                let scale: f64 = value
                    .parse()
                    .ok()
                    .filter(|s: &f64| (0.25..=4.0).contains(s))
                    .ok_or_else(|| Error(format!("{value:?} isn't a scale")))?;
                ("scaling", format_scale(scale))
            }
            DisplayPart::Rotation => {
                if !["0", "90", "180", "270"].contains(&value) {
                    return Err(Error(format!("{value:?} isn't a rotation")));
                }
                ("rotate", value.to_string())
            }
        };
        self.omarchy_run(&["hyprland", "monitor", command, "--monitor", name, &value])
    }

    /// Places displays: `NAME=XxY` for each, in Hyprland's layout space.
    pub fn arrange_displays(&self, layout: &str) -> Result<()> {
        let known = self.displays()?;
        let mut args = vec!["hyprland".to_string(), "monitor".into(), "layout".into()];
        for place in layout.split_whitespace() {
            let (name, at) = place
                .split_once('=')
                .ok_or_else(|| Error(format!("{place:?} isn't NAME=XxY")))?;
            if !known.iter().any(|d| d.name == name) {
                return Err(Error(format!("there is no display called {name:?}")));
            }
            let (x, y) = at
                .split_once('x')
                .and_then(|(x, y)| Some((x.parse::<i32>().ok()?, y.parse::<i32>().ok()?)))
                .filter(|(x, y)| x.abs() <= 100_000 && y.abs() <= 100_000)
                .ok_or_else(|| Error(format!("{at:?} isn't a position")))?;
            args.push(format!("{name}={x}x{y}"));
        }
        if args.len() == 3 {
            return Err(Error("nothing to arrange".into()));
        }
        let args: Vec<&str> = args.iter().map(String::as_str).collect();
        self.omarchy_run(&args)
    }

    fn listed(&self, name: &str) -> Result<Display> {
        self.displays()?
            .into_iter()
            .find(|d| d.name == name)
            .ok_or_else(|| Error(format!("there is no display called {name:?}")))
    }

    fn omarchy_run(&self, args: &[&str]) -> Result<()> {
        let omarchy = self
            .omarchy
            .as_ref()
            .ok_or_else(|| Error("this needs Omarchy".into()))?;
        if logged(&format!("omarchy {}", args.join(" "))) {
            return Ok(());
        }
        let out =
            run_output(omarchy, args).map_err(|e| Error(format!("could not run omarchy: {e}")))?;
        if out.status.success() {
            return Ok(());
        }
        let why = String::from_utf8_lossy(&out.stderr);
        let why = why.trim();
        let what = format!("omarchy {}", args.join(" "));
        Err(Error(if why.is_empty() {
            format!("{what} failed")
        } else {
            format!("{what} failed: {why}")
        }))
    }
}

/// WIDTHxHEIGHT@RATE, as Omarchy accepts it.
fn valid_mode(mode: &str) -> bool {
    let (size, rate) = mode.split_once('@').unwrap_or((mode, "1"));
    let Some((w, h)) = size.split_once('x') else {
        return false;
    };
    let digits = |t: &str| !t.is_empty() && t.len() <= 6 && t.bytes().all(|b| b.is_ascii_digit());
    let rate_ok = {
        let (a, b) = rate.split_once('.').unwrap_or((rate, "0"));
        digits(a) && digits(b)
    };
    digits(w) && digits(h) && rate_ok
}

/// 1.25 → "1.25", 2.0 → "2".
fn format_scale(scale: f64) -> String {
    let s = format!("{scale:.6}");
    s.trim_end_matches('0').trim_end_matches('.').to_string()
}

pub(crate) fn find_in_path(command: &str) -> Option<PathBuf> {
    env::split_paths(&env::var_os("PATH")?)
        .map(|dir| dir.join(command))
        .find(|p| p.is_file())
}

/// A theme folder name: matches `omarchy-theme-install` and catalog slugs.
pub(crate) fn valid_id(id: &str) -> bool {
    let mut bytes = id.bytes();
    let Some(first) = bytes.next() else {
        return false;
    };
    id.len() <= 64
        && (first.is_ascii_lowercase() || first.is_ascii_digit() || first == b'_')
        && !id.contains("..")
        && bytes.all(|b| {
            b.is_ascii_lowercase() || b.is_ascii_digit() || b"._+-".contains(&b)
        })
}

/// tokyo-night → Tokyo Night, as `omarchy theme list` shows it.
fn display_name(id: &str) -> String {
    id.split('-')
        .filter(|w| !w.is_empty())
        .map(|w| {
            let mut c = w.chars();
            c.next()
                .map(|f| f.to_uppercase().chain(c).collect())
                .unwrap_or_default()
        })
        .collect::<Vec<String>>()
        .join(" ")
}

fn parse_uptime(text: &str) -> Option<u64> {
    let secs: f64 = text.split_whitespace().next()?.parse().ok()?;
    (secs.is_finite() && secs >= 0.0).then_some(secs as u64)
}

/// `key = value` lines, as theme files write them: quoted, bare, or with a
/// comment after. A bare `#abc` is a colour; a `#` after a space starts a
/// comment.
fn parse_colors(text: &str) -> BTreeMap<String, String> {
    let mut out = BTreeMap::new();
    for line in text.lines() {
        let line = line.trim();
        if line.starts_with('#') || line.starts_with('[') {
            continue;
        }
        let Some((key, value)) = line.split_once('=') else {
            continue;
        };
        let key = key.trim();
        let value = value.trim();
        let value = match value.chars().next() {
            Some(q @ ('"' | '\'')) => value[1..].split(q).next().unwrap_or(""),
            _ => value.split_whitespace().next().unwrap_or(""),
        };
        if !key.is_empty() && !value.is_empty() {
            out.insert(key.to_string(), value.to_string());
        }
    }
    out
}

fn preview(dir: &Path) -> Option<PathBuf> {
    let p = dir.join("preview.png");
    if p.is_file() {
        return Some(p);
    }
    let mut backgrounds: Vec<PathBuf> = fs::read_dir(dir.join("backgrounds"))
        .ok()?
        .filter_map(|e| e.ok().map(|e| e.path()))
        .filter(|p| {
            p.extension().and_then(|e| e.to_str()).is_some_and(|e| {
                matches!(
                    e.to_ascii_lowercase().as_str(),
                    "png" | "jpg" | "jpeg" | "webp"
                )
            })
        })
        .collect();
    backgrounds.sort();
    backgrounds.into_iter().next()
}

/// Bus name and object of Origami's bar while it runs.
pub const BAR_NAME: &str = "io.github.shaddickdev.Origami.Bar";
pub const BAR_PATH: &str = "/io/github/shaddickdev/Origami/Bar";
pub const BAR_INTERFACE: &str = "io.github.shaddickdev.Origami.Bar1";

/// With `ORIGAMI_RELOAD_LOG` set (tests), follow-ups are written to that
/// file instead of reaching the desktop.
pub(crate) fn logged(what: &str) -> bool {
    let Some(log) = env::var_os("ORIGAMI_RELOAD_LOG") else {
        return false;
    };
    use std::io::Write;
    if let Ok(mut f) = fs::OpenOptions::new().create(true).append(true).open(log) {
        let _ = writeln!(f, "{what}");
    }
    true
}

/// Runs a desktop command, quietly; true when it ran and succeeded.
pub fn run_quiet(command: &str, args: &[&str]) -> bool {
    if logged(&format!("{command} {}", args.join(" "))) {
        return true;
    }
    find_in_path(command).is_some_and(|exe| {
        Command::new(exe)
            .args(args)
            .stdin(std::process::Stdio::null())
            .stdout(std::process::Stdio::null())
            .stderr(std::process::Stdio::null())
            .status()
            .is_ok_and(|s| s.success())
    })
}

/// Bound Omarchy and its hooks as a process group. Listing must finish before
/// the client's 10s D-Bus deadline. Installation can involve a network clone.
fn theme_output(program: &Path, args: &[&str], keep_background: bool) -> Result<std::process::Output> {
    let limit = match args.first() {
        Some(&"list") => "7s",
        Some(&"install") => "120s",
        _ => "30s",
    };
    let mut cmd = Command::new("/usr/bin/timeout");
    cmd.args(["--kill-after=2s", limit]).arg(program).arg("theme").args(args);
    if keep_background {
        cmd.env("OMARCHY_THEME_SKIP_BACKGROUND", "1");
    }
    let out = cmd.output().map_err(|e| Error(format!("could not run omarchy: {e}")))?;
    if matches!(out.status.code(), Some(124 | 137)) || out.status.code().is_none() {
        return Err(Error("Omarchy theme command timed out or was interrupted.".into()));
    }
    Ok(out)
}

/// Runs a program for its output. A program written a moment ago can still
/// be held open for writing by a process another thread is forking, which
/// makes running it fail with "text file busy"; that passes in a moment, so
/// try a few times.
fn run_output(program: &Path, args: &[&str]) -> std::io::Result<std::process::Output> {
    let mut tries = 0;
    loop {
        match Command::new(program).args(args).output() {
            Err(e) if e.kind() == std::io::ErrorKind::ExecutableFileBusy && tries < 20 => {
                tries += 1;
                std::thread::sleep(std::time::Duration::from_millis(25));
            }
            other => return other,
        }
    }
}

/// One of Origami's own resident programs: the bar, or Spotlight. Each owns
/// a D-Bus name, so a second copy never starts, and quits when asked.
pub struct Helper {
    pub exe: &'static str,
    pub name: &'static str,
    pub path: &'static str,
    pub interface: &'static str,
    /// The variable that points at a copy to use instead (for tests).
    pub env: &'static str,
}

pub const BAR: Helper = Helper {
    exe: "origami-bar",
    name: BAR_NAME,
    path: BAR_PATH,
    interface: BAR_INTERFACE,
    env: "ORIGAMI_BAR",
};

pub const SPOTLIGHT: Helper = Helper {
    exe: "origami-spotlight",
    name: "io.github.shaddickdev.Origami.Spotlight",
    path: "/io/github/shaddickdev/Origami/Spotlight",
    interface: "io.github.shaddickdev.Origami.Spotlight1",
    env: "ORIGAMI_SPOTLIGHT",
};

pub const FLYOUT: Helper = Helper {
    exe: "origami-flyout",
    name: "io.github.shaddickdev.Origami.Flyout",
    path: "/io/github/shaddickdev/Origami/Flyout",
    interface: "io.github.shaddickdev.Origami.Flyout1",
    env: "ORIGAMI_FLYOUT",
};

/// Origami Liquid, the Hyprland plugin behind liquid glass: the variable,
/// installed beside Origami's programs, or built in this checkout. Only a
/// path of plain characters is offered, since it is written into Hyprland's
/// config.
pub fn liquid_plugin() -> Option<PathBuf> {
    let found = crate::liquid::Liquid::from_env()
        .ok()
        .and_then(|l| l.plugin())
        .or_else(|| crate::liquid::shipped().into_iter().next())?;
    let path = found.canonicalize().ok()?;
    let plain = path
        .to_str()?
        .bytes()
        .all(|b| b.is_ascii_alphanumeric() || b"/._+-".contains(&b));
    (plain && path.is_file()).then_some(path)
}

impl Helper {
    /// Where it is: the variable, installed, or built beside this checkout's
    /// origamid.
    fn find(&self) -> Option<PathBuf> {
        if let Some(p) = env::var_os(self.env) {
            return Some(PathBuf::from(p));
        }
        if let Some(p) = find_in_path(self.exe) {
            return Some(p);
        }
        let here = env::current_exe().ok()?;
        let dir = here.parent()?;
        [
            self.exe.to_string(),
            format!("../../build/shell/{}", self.exe),
            format!("../../../build/shell/{}", self.exe),
        ]
        .iter()
        .map(|rel| dir.join(rel))
        .find(|p| p.is_file())
    }

    fn running(&self) -> bool {
        zbus::block_on(async {
            let conn = zbus::Connection::session().await.ok()?;
            let dbus = zbus::fdo::DBusProxy::new(&conn).await.ok()?;
            dbus.name_has_owner(self.name.try_into().ok()?).await.ok()
        })
        .unwrap_or(false)
    }

    /// Starts it unless it is already running.
    pub fn start(&self) -> bool {
        if logged(&format!("start {}", self.exe)) {
            return true;
        }
        if self.running() {
            return false;
        }
        let Some(exe) = self.find() else {
            eprintln!(
                "origamid: {} isn't installed, so it starts at next login",
                self.exe
            );
            return false;
        };
        match Command::new(&exe)
            .stdin(std::process::Stdio::null())
            .stdout(std::process::Stdio::null())
            .stderr(std::process::Stdio::null())
            .spawn()
        {
            // Reaped on its own thread, so a long-lived origamid leaves no zombie.
            Ok(mut child) => {
                std::thread::spawn(move || child.wait());
                true
            }
            Err(e) => {
                eprintln!("origamid: could not start {}: {e}", exe.display());
                false
            }
        }
    }

    /// Asks it to quit, over D-Bus.
    pub fn stop(&self) -> bool {
        if logged(&format!("stop {}", self.exe)) {
            return true;
        }
        zbus::block_on(async {
            let conn = zbus::Connection::session().await.ok()?;
            conn.call_method(
                Some(self.name),
                self.path,
                Some(self.interface),
                "Quit",
                &(),
            )
            .await
            .ok()
        })
        .is_some()
    }
}

/// Checks `/proc/*/comm` for an active process named `target` without forking.
pub fn process_running(target: &str) -> bool {
    let Ok(entries) = fs::read_dir("/proc") else {
        return false;
    };
    for entry in entries.flatten() {
        let name = entry.file_name();
        let Some(s) = name.to_str() else {
            continue;
        };
        if !s.bytes().all(|b| b.is_ascii_digit()) {
            continue;
        }
        if let Ok(comm) = fs::read_to_string(entry.path().join("comm")) {
            if comm.trim() == target {
                return true;
            }
        }
    }
    false
}

/// Reads a theme directory's browser colour (`rrggbb`, no `#`) from
/// `chromium.theme` (`R,G,B`) or `colors.toml` (`background`).
fn read_dir_browser_hex(dir: &Path) -> Option<String> {
    if let Ok(text) = fs::read_to_string(dir.join("chromium.theme")) {
        let parts: Vec<u8> = text
            .trim()
            .split(',')
            .filter_map(|p| p.trim().parse::<u8>().ok())
            .collect();
        if parts.len() == 3 {
            return Some(format!("{:02x}{:02x}{:02x}", parts[0], parts[1], parts[2]));
        }
    }
    let text = fs::read_to_string(dir.join("colors.toml")).ok()?;
    for line in text.lines() {
        let trimmed = line.trim();
        if trimmed.is_empty() || trimmed.starts_with('#') {
            continue;
        }
        let Some((k, raw_v)) = trimmed.split_once('=') else {
            continue;
        };
        if k.trim() != "background" {
            continue;
        }
        let raw_v = raw_v.trim();
        let val = if let Some(q) = raw_v.chars().next().filter(|&c| c == '"' || c == '\'') {
            raw_v[1..].split(q).next().unwrap_or("").trim()
        } else {
            raw_v.split_whitespace().next().unwrap_or("").trim()
        };
        let hex = val.trim_start_matches('#').to_ascii_lowercase();
        if hex.len() == 6 && hex.bytes().all(|b| b.is_ascii_hexdigit()) {
            return Some(hex);
        }
    }
    None
}

/// Applies a 6-digit lowercase hex colour (`rrggbb`, no `#`) to Chromium-family
/// browsers' managed `BrowserThemeColor` policy and refreshes running browsers.
///
/// Respects `ORIGAMI_RELOAD_LOG` / `ORIGAMI_OMARCHY_LOG` so tests never touch
/// the live desktop; tests can set `ORIGAMI_BROWSER_POLICY` to capture calls.
pub fn apply_browser_theme_color(hex: &str) -> bool {
    let hex = hex.trim().trim_start_matches('#').to_ascii_lowercase();
    if hex.len() != 6 || !hex.bytes().all(|b| b.is_ascii_hexdigit()) {
        return false;
    }
    if let Some(custom) = env::var_os("ORIGAMI_BROWSER_POLICY") {
        return Command::new(custom)
            .arg(&hex)
            .stdin(Stdio::null())
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .status()
            .is_ok_and(|s| s.success());
    }
    if env::var_os("ORIGAMI_OMARCHY_LOG").is_some()
        || env::var_os("ORIGAMI_RELOAD_LOG").is_some()
        || !Path::new("/usr/bin/omarchy-theme-set-browser-policy").is_file()
    {
        return false;
    }
    let ok = Command::new("sudo")
        .args(["-n", "/usr/bin/omarchy-theme-set-browser-policy", &hex])
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .status()
        .is_ok_and(|s| s.success());
    if ok {
        refresh_running_browsers();
    }
    ok
}

/// Restores Chromium-family browsers to the active Omarchy theme's own colour.
pub fn restore_browser_theme_color(home: &Path) -> bool {
    let dir = home.join(".local/state/omarchy/current/theme");
    let Some(hex) = read_dir_browser_hex(&dir) else {
        return false;
    };
    apply_browser_theme_color(&hex)
}

/// Sends `--refresh-platform-policy --no-startup-window` to every running
/// Chromium-family browser (including Helium, Chromium, Chrome, Brave, Edge,
/// and Vivaldi) so browser chrome follows theme changes in ~150 ms.
fn refresh_running_browsers() {
    let mut comms = std::collections::HashSet::new();
    if let Ok(entries) = fs::read_dir("/proc") {
        for entry in entries.flatten() {
            let name = entry.file_name();
            if name
                .to_str()
                .is_some_and(|s| s.bytes().all(|b| b.is_ascii_digit()))
            {
                if let Ok(c) = fs::read_to_string(entry.path().join("comm")) {
                    comms.insert(c.trim().to_string());
                }
            }
        }
    }
    const BROWSERS: &[(&str, &[&str])] = &[
        ("helium", &["helium-browser", "helium"]),
        ("chromium", &["chromium"]),
        ("chrome", &["google-chrome-stable", "google-chrome"]),
        ("brave", &["brave", "brave-browser"]),
        ("brave-origin", &["brave-origin"]),
        ("msedge", &["microsoft-edge-stable", "microsoft-edge"]),
        ("vivaldi-bin", &["vivaldi-stable", "vivaldi"]),
    ];
    for (comm, bins) in BROWSERS {
        if !comms.contains(*comm) {
            continue;
        }
        let Some(bin) = bins.iter().find_map(|b| find_in_path(b)) else {
            continue;
        };
        if let Ok(mut child) = Command::new(bin)
            .args(["--refresh-platform-policy", "--no-startup-window"])
            .stdin(Stdio::null())
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .spawn()
        {
            std::thread::spawn(move || {
                let _ = child.wait();
            });
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn inherited_descriptor_does_not_hold_finished_theme_lock() {
        let tmp = tempfile::tempdir().unwrap();
        let home = tmp.path();
        let desktop = Desktop::at(home.into(), home.into(), None, home.join("uptime"));
        let lock = desktop.lock_themes().unwrap();
        let _inherited = lock.0.try_clone().unwrap();
        assert!(desktop.lock_themes().is_err());
        drop(lock);
        assert!(desktop.lock_themes().is_ok());
    }

    #[test]
    fn modes_and_scales_are_checked() {
        assert!(valid_mode("2560x1440@279.96"));
        assert!(valid_mode("1920x1080"));
        assert!(!valid_mode("1920x1080@60;rm"));
        assert!(!valid_mode("x1080@60"));
        assert!(!valid_mode("--monitor"));
        assert_eq!(format_scale(1.25), "1.25");
        assert_eq!(format_scale(2.0), "2");
        assert_eq!(format_scale(1.0 + 2.0 / 3.0), "1.666667");
    }

    #[test]
    fn colours_read_every_way_themes_write_them() {
        let c = parse_colors("mode = \"light\"\naccent = \"#112233\"\nbg = #fafafa # paper\nfg = '#202020'\n# x = #000\n");
        assert_eq!(c["mode"], "light");
        assert_eq!(c["accent"], "#112233");
        assert_eq!(c["bg"], "#fafafa");
        assert_eq!(c["fg"], "#202020");
        assert!(!c.contains_key("x"));
    }

    #[test]
    fn names_and_ids() {
        assert_eq!(display_name("tokyo-night"), "Tokyo Night");
        assert_eq!(display_name("retro-82"), "Retro 82");
        assert!(valid_id("catppuccin-latte"));
        assert!(valid_id("snow_black"));
        assert!(valid_id("agentuity.theme"));
        for bad in ["", "-x", "Tokyo Night", "../etc", "a..b", "a;b", "a/b"] {
            assert!(!valid_id(bad), "{bad}");
        }
        assert_eq!(parse_uptime("12345.67 9999.0\n"), Some(12345));
        assert_eq!(parse_uptime("nope"), None);
    }
}

//! Modules: every Origami feature is one. A module is a folder with a
//! `module.toml` that declares what it changes. Turning a module on applies
//! its changes through the change log; turning it off or removing it undoes
//! exactly those changes.

use std::collections::{BTreeMap, BTreeSet};
use std::fs::{self, File};
use std::path::{Component, Path, PathBuf};

use serde::{Deserialize, Serialize};
use serde_json::Value;

use crate::compositor::{self, Compositor};
use crate::ctx::Ctx;
use crate::error::{fail, At, Error, Result};
use crate::fsx;
use crate::host;
use crate::ledger::Store;

#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Manifest {
    pub id: String,
    pub name: String,
    pub version: String,
    #[serde(default)]
    pub description: String,
    /// "any", "omarchy", or compositor names. Empty means any.
    #[serde(default)]
    pub hosts: Vec<String>,
    /// Advanced modules stay off until enabled under Advanced settings.
    #[serde(default)]
    pub advanced: bool,
    #[serde(default, rename = "file")]
    pub files: Vec<FileAction>,
    #[serde(default, rename = "json")]
    pub json: Vec<JsonAction>,
    #[serde(default, rename = "hyprland")]
    pub hyprland: Vec<HyprAction>,
    #[serde(default, rename = "block")]
    pub blocks: Vec<BlockAction>,
    #[serde(default, rename = "generated")]
    pub generated: Vec<GeneratedAction>,
    /// The value a `when` setting has before the user ever changes it: on or
    /// off, or a word for a `key=value` condition.
    #[serde(default)]
    pub defaults: BTreeMap<String, Value>,
    /// What to tell after the module's changes land or are undone. Only these
    /// known names, never a command: see [`Reload`].
    #[serde(default)]
    pub reload: Vec<Reload>,
}

/// Follow-ups a module can ask for. Each is a fixed, harmless action, so a
/// module can never run a command of its own choosing.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Deserialize, Serialize)]
#[serde(rename_all = "kebab-case")]
pub enum Reload {
    /// Omarchy's bar re-reads its `bar-off` flag.
    OmarchyBar,
    /// Origami's own bar starts when the module is on, and quits when off.
    OrigamiBar,
    /// Spotlight starts when the module is on, and quits when off.
    OrigamiSpotlight,
    /// The flyout picker starts when the module is on, and quits when off.
    OrigamiFlyout,
    /// Hyprland reads its config again (`hyprctl reload`), when it's running.
    Hyprland,
    /// owe, Omarchy's wallpaper player, reads its config again.
    Owe,
    /// GNOME's light or dark preference, which GTK apps follow, matches
    /// Origami's app colours while they're on, and the theme's when off.
    GnomeScheme,
    /// Chromium-family browsers' managed `BrowserThemeColor` policy matches
    /// Origami's app colours (e.g. Matugen's Material You seed) while they're
    /// on, and returns to Omarchy's theme colour when off.
    BrowserTheme,
    /// Mango reads its config again (`mmsg dispatch reload_config`), when
    /// it's running. niri needs nothing: it watches its config itself.
    Mango,
}

/// When a part of a module applies: only on some hosts, and only while a
/// setting is on.
#[derive(Debug, Default, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Condition {
    /// A setting in ~/.config/origami/settings.json, such as
    /// "bar.hideOmarchyBar". The part applies while it is true; or, written
    /// "apps.scheme=light" or "apps.scheme!=system", while it is (or isn't)
    /// that word.
    #[serde(default)]
    pub when: Option<String>,
    /// Like the module's `hosts`, for this part alone.
    #[serde(default)]
    pub hosts: Vec<String>,
}

/// Puts a file from the module folder at `target`.
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct FileAction {
    pub source: String,
    pub target: String,
    #[serde(default)]
    pub mode: Option<u32>,
    #[serde(flatten)]
    pub only: Condition,
}

/// Sets one setting in a JSON file, such as Omarchy's shell.json.
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct JsonAction {
    pub file: String,
    pub pointer: String,
    pub value: Value,
    #[serde(flatten)]
    pub only: Condition,
}

/// Text built from Origami's settings, kept as a marked block at the end of
/// a file the user also edits, such as Omarchy's shell.toml.
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct BlockAction {
    pub file: String,
    pub generator: BlockGenerator,
    /// Optional line anchor: place the block right before the line containing this text.
    #[serde(default)]
    pub before: Option<String>,
    #[serde(flatten)]
    pub only: Condition,
}

/// A whole file built from Origami's settings, for a program that keeps its
/// settings in a file of its own (owe's config.toml). Undoing puts back
/// what was there before.
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct GeneratedAction {
    pub file: String,
    pub generator: FileGenerator,
    #[serde(flatten)]
    pub only: Condition,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Deserialize)]
#[serde(rename_all = "kebab-case")]
pub enum FileGenerator {
    /// owe's pausing rules: see [`crate::motion`].
    Owe,
    /// A KDE colour scheme for Qt apps: see [`crate::apps`].
    QtColors,
    /// Frames and Glass for niri and Mango: see [`crate::elsewhere`].
    NiriFrames,
    NiriGlass,
    MangoFrames,
    MangoGlass,
    /// hyprlock's look, for Hyprland without Omarchy: see [`crate::lock`].
    Hyprlock,
    /// The frame organiser's column keys on niri.
    NiriOrganiser,
    /// The keybind manager wrapper loaded by Hyprland.
    Shortcuts,
}

impl FileGenerator {
    pub fn name(self) -> &'static str {
        match self {
            FileGenerator::Owe => "owe",
            FileGenerator::QtColors => "qt-colors",
            FileGenerator::NiriFrames => "niri-frames",
            FileGenerator::NiriGlass => "niri-glass",
            FileGenerator::MangoFrames => "mango-frames",
            FileGenerator::MangoGlass => "mango-glass",
            FileGenerator::Hyprlock => "hyprlock",
            FileGenerator::NiriOrganiser => "niri-organiser",
            FileGenerator::Shortcuts => "shortcuts",
        }
    }

    pub fn render(self, settings: &serde_json::Map<String, Value>, home: &Path) -> String {
        match self {
            FileGenerator::Owe => crate::motion::owe_config(settings),
            FileGenerator::QtColors => crate::apps::qt(settings, home),
            FileGenerator::NiriFrames => crate::elsewhere::niri_frames(settings),
            FileGenerator::NiriGlass => crate::elsewhere::niri_glass(settings),
            FileGenerator::MangoFrames => crate::elsewhere::mango_frames(settings),
            FileGenerator::MangoGlass => crate::elsewhere::mango_glass(settings),
            FileGenerator::Hyprlock => crate::lock::hyprlock(settings, home),
            FileGenerator::NiriOrganiser => crate::elsewhere::niri_organiser(),
            FileGenerator::Shortcuts => crate::shortcuts::keybinds_lua(),
        }
    }
}

/// What a block is built from. Only these, never text of a module's own.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Deserialize)]
#[serde(rename_all = "kebab-case")]
pub enum BlockGenerator {
    /// The lock screen style: see [`crate::lock`].
    Lock,
    /// GTK 3's colours, in its gtk.css: see [`crate::apps`].
    Gtk3,
    /// GTK 4's and libadwaita's colours, in its gtk.css.
    Gtk4,
    /// The line in niri's or Mango's config that brings in Origami's file.
    NiriFrames,
    NiriGlass,
    MangoFrames,
    MangoGlass,
    /// The line in hyprlock.conf that sources Origami's hyprlock file.
    Hyprlock,
    /// swaylock's options, for niri and Mango.
    Swaylock,
    /// The line in niri's config that brings in the organiser's keys.
    NiriOrganiser,
    /// The line in hyprland.lua that loads origami-keybinds.lua before Omarchy's bindings.
    Shortcuts,
}

impl BlockGenerator {
    pub fn name(self) -> &'static str {
        match self {
            BlockGenerator::Lock => "lock",
            BlockGenerator::Gtk3 => "gtk3",
            BlockGenerator::Gtk4 => "gtk4",
            BlockGenerator::NiriFrames => "frames",
            BlockGenerator::NiriGlass => "glass",
            BlockGenerator::MangoFrames => "frames",
            BlockGenerator::MangoGlass => "glass",
            BlockGenerator::Hyprlock => "hyprlock",
            BlockGenerator::Swaylock => "swaylock",
            BlockGenerator::NiriOrganiser => "organiser",
            BlockGenerator::Shortcuts => "shortcuts",
        }
    }

    pub fn render(self, settings: &serde_json::Map<String, Value>, home: &Path) -> String {
        match self {
            BlockGenerator::Lock => crate::lock::render(settings),
            BlockGenerator::Gtk3 => crate::apps::gtk3(settings, home),
            BlockGenerator::Gtk4 => crate::apps::gtk4(settings, home),
            BlockGenerator::NiriFrames => {
                crate::elsewhere::niri_include(home, "origami-frames.kdl")
            }
            BlockGenerator::NiriGlass => crate::elsewhere::niri_include(home, "origami-glass.kdl"),
            BlockGenerator::MangoFrames => {
                crate::elsewhere::mango_source(home, "origami-frames.conf")
            }
            BlockGenerator::MangoGlass => {
                crate::elsewhere::mango_source(home, "origami-glass.conf")
            }
            BlockGenerator::Hyprlock => crate::lock::hyprlock_source(settings),
            BlockGenerator::Swaylock => crate::lock::swaylock(settings, home),
            BlockGenerator::NiriOrganiser => {
                crate::elsewhere::niri_include(home, "origami-organiser.kdl")
            }
            BlockGenerator::Shortcuts => crate::shortcuts::hyprland_hook(home),
        }
    }
}

/// Hyprland settings built from Origami's settings, written where Omarchy
/// loads them: see [`crate::hypr`].
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct HyprAction {
    pub generator: crate::hypr::Generator,
    #[serde(flatten)]
    pub only: Condition,
}

fn valid_id(id: &str) -> bool {
    id.contains('.')
        && !id.starts_with(['.', '-'])
        && !id.ends_with(['.', '-'])
        && !id.contains("..")
        && id
            .chars()
            .all(|c| c.is_ascii_lowercase() || c.is_ascii_digit() || c == '.' || c == '-')
}

impl Manifest {
    pub fn load(dir: &Path) -> Result<Manifest> {
        let file = dir.join("module.toml");
        let text = fs::read_to_string(&file).at(&file)?;
        let m: Manifest =
            toml::from_str(&text).map_err(|e| Error(format!("{}: {e}", file.display())))?;
        if !valid_id(&m.id) {
            return fail(format!(
                "{:?}: a module id is lowercase words joined by dots, like origami.bar",
                m.id
            ));
        }
        if m.version.trim().is_empty() || m.name.trim().is_empty() {
            return fail(format!("{}: name and version are required", m.id));
        }
        Ok(m)
    }

    /// Checks everything that can be checked before changing anything.
    pub fn validate(&self, dir: &Path, ctx: &Ctx) -> Result<()> {
        for f in &self.files {
            let rel = Path::new(&f.source);
            if f.source.is_empty() || !rel.components().all(|c| matches!(c, Component::Normal(_))) {
                return fail(format!(
                    "{}: source {:?} must be a path inside the module",
                    self.id, f.source
                ));
            }
            let src = dir.join(rel);
            let meta = fs::symlink_metadata(&src).at(&src)?;
            if !meta.file_type().is_file() {
                return fail(format!(
                    "{}: source {:?} is not a plain file",
                    self.id, f.source
                ));
            }
            ctx.expand(&f.target)?;
        }
        for h in &self.hyprland {
            ctx.expand(&h.generator.target_for(true))?;
            ctx.expand(&h.generator.target_for(false))?;
        }
        for j in &self.json {
            ctx.expand(&j.file)?;
            if !j.pointer.starts_with('/') {
                return fail(format!(
                    "{}: {:?} must be a JSON pointer such as /bar/id",
                    self.id, j.pointer
                ));
            }
        }
        for b in &self.blocks {
            ctx.expand(&b.file)?;
        }
        for g in &self.generated {
            ctx.expand(&g.file)?;
        }
        Ok(())
    }
}

// Fingerprint and write from the same snapshot even when another slider
// update replaces settings.json while a sync is in progress.
struct RenderInputs {
    settings: serde_json::Map<String, Value>,
    found: Option<crate::hypr::Found>,
}

impl RenderInputs {
    fn new(ctx: &Ctx) -> Self {
        Self {
            settings: read_settings(ctx),
            found: None,
        }
    }
}

/// Origami's settings, as the app saved them.
fn read_settings(ctx: &Ctx) -> serde_json::Map<String, Value> {
    fsx::read_opt(&ctx.config.join("settings.json"))
        .ok()
        .flatten()
        .and_then(|(bytes, _)| serde_json::from_slice(&bytes).ok())
        .unwrap_or_default()
}

/// Whether a `when` condition holds: `key` while it's on, `key=word` while
/// it's that word, `key!=word` while it isn't.
fn holds(
    when: &str,
    saved: &serde_json::Map<String, Value>,
    defaults: &BTreeMap<String, Value>,
) -> bool {
    let value = |k: &str| saved.get(k).or_else(|| defaults.get(k)).cloned();
    if let Some((k, word)) = when.split_once("!=") {
        return value(k).as_ref().and_then(Value::as_str) != Some(word);
    }
    if let Some((k, word)) = when.split_once('=') {
        return value(k).as_ref().and_then(Value::as_str) == Some(word);
    }
    value(when)
        .as_ref()
        .and_then(Value::as_bool)
        .unwrap_or(false)
}

/// Runs a module's follow-ups after its changes land (`on`) or are undone.
/// Best effort: a desktop that isn't running is no error.
fn reload_with(
    ctx: &Ctx,
    what: &[Reload],
    on: bool,
    check_liquid_unload: bool,
    report: &mut Vec<String>,
) {
    for r in what {
        match r {
            Reload::OmarchyBar => {
                // Ask omarchy-shell to clear component cache and reload plugins so
                // fresh Bar.qml code takes effect immediately instead of staying cached.
                if on {
                    let _ = crate::desktop::run_quiet("omarchy-shell", &["-q", "shell", "reloadPlugins"]);
                }
                if crate::desktop::run_quiet("omarchy-shell", &["-q", "omarchy.bar", "syncHidden"])
                {
                    report.push("told Omarchy's bar".into());
                }
            }
            Reload::Owe => {
                if crate::desktop::run_quiet("owe", &["reload-config"]) {
                    report.push("told owe".into());
                }
            }
            Reload::Hyprland => {
                // Under a test's reload log with no compositor at all (CI),
                // it counts as running, so the reload shows in the log.
                let found = compositor::detect();
                let running = found == Compositor::Hyprland
                    || (found == Compositor::Unknown
                        && std::env::var_os("ORIGAMI_RELOAD_LOG").is_some());
                if running && crate::desktop::run_quiet("hyprctl", &["reload"]) {
                    report.push("reloaded Hyprland".into());
                }
                // Without Omarchy, Hyprland's own config has nothing of
                // Origami's in it: feed it what's still on.
                if running && !crate::host::detect().omarchy {
                    let fed = crate::hypr::feed(ctx);
                    if fed > 0 {
                        report.push(format!("gave Hyprland {fed} of Origami's files"));
                    }
                }
                // Hyprland unloads a plugin its config stops asking for;
                // whenever Origami's glass no longer asks for Origami Liquid,
                // make sure it's gone too. Skip on unrelated module syncs.
                if running && check_liquid_unload {
                    let glass = crate::hypr::Generator::Glass.written(ctx);
                    let wanted = glass.as_deref().is_some_and(crate::hypr::asks_for_liquid);
                    if !wanted {
                        if let Some(liquid) = crate::desktop::liquid_plugin() {
                            let path = liquid.to_string_lossy();
                            if crate::desktop::run_quiet("hyprctl", &["plugin", "unload", &path]) {
                                report.push("unloaded Origami Liquid".into());
                            }
                        }
                    }
                }
            }
            Reload::Mango => {
                let running = compositor::detect() == Compositor::Mango;
                if running && crate::desktop::run_quiet("mmsg", &["dispatch", "reload_config"]) {
                    report.push("reloaded Mango".into());
                }
            }
            Reload::GnomeScheme => {
                let settings = read_settings(ctx);
                let ours = crate::apps::palette(&settings, &ctx.home).filter(|_| on);
                let done = match ours {
                    Some(p) => {
                        let (scheme, theme) = if p.light {
                            ("prefer-light", "Adwaita")
                        } else {
                            ("prefer-dark", "Adwaita-dark")
                        };
                        let set_if_needed = |k: &str, v: &str| {
                            if std::env::var_os("ORIGAMI_RELOAD_LOG").is_none() {
                                let current = std::process::Command::new("gsettings")
                                    .args(["get", "org.gnome.desktop.interface", k])
                                    .stdin(std::process::Stdio::null())
                                    .output()
                                    .ok()
                                    .filter(|o| o.status.success())
                                    .map(|o| {
                                        String::from_utf8_lossy(&o.stdout)
                                            .trim()
                                            .trim_matches('\'')
                                            .to_string()
                                    });
                                if current.as_deref() == Some(v) {
                                    return true;
                                }
                            }
                            crate::desktop::run_quiet(
                                "gsettings",
                                &["set", "org.gnome.desktop.interface", k, v],
                            )
                        };
                        set_if_needed("color-scheme", scheme) & set_if_needed("gtk-theme", theme)
                    }
                    // The theme's own, as Omarchy sets it.
                    None => crate::desktop::run_quiet("omarchy-theme-set-gnome", &[]),
                };
                if done {
                    report.push("told GTK apps light or dark".into());
                }
            }
            Reload::BrowserTheme => {
                let settings = read_settings(ctx);
                let hex = if on {
                    crate::apps::browser_hex(&settings, &ctx.home)
                } else {
                    None
                };
                match hex {
                    Some(h) => {
                        if crate::desktop::apply_browser_theme_color(&h) {
                            report.push(format!("themed browsers with #{h}"));
                        }
                    }
                    None => {
                        if crate::desktop::restore_browser_theme_color(&ctx.home) {
                            report.push("restored browsers to the theme's colour".into());
                        }
                    }
                }
            }
            Reload::OrigamiBar | Reload::OrigamiSpotlight | Reload::OrigamiFlyout => {
                let (helper, what) = match r {
                    Reload::OrigamiBar => (&crate::desktop::BAR, "Origami's bar"),
                    Reload::OrigamiSpotlight => (&crate::desktop::SPOTLIGHT, "Spotlight"),
                    _ => (&crate::desktop::FLYOUT, "the flyout picker"),
                };
                if on
                    && (crate::session::disabled(ctx)
                        || (matches!(r, Reload::OrigamiBar) && host::detect().omarchy))
                {
                    continue;
                }
                if on {
                    if helper.start() {
                        report.push(format!("started {what}"));
                    }
                } else if helper.stop() {
                    report.push(format!("stopped {what}"));
                }
            }
        }
    }
}

fn reload(ctx: &Ctx, what: &[Reload], on: bool, report: &mut Vec<String>) {
    reload_with(ctx, what, on, true, report);
}

/// The session a module would run in.
#[derive(Debug, Clone, Copy)]
pub struct Session {
    pub compositor: Compositor,
    pub omarchy: bool,
}

impl Session {
    pub fn detect() -> Session {
        Session {
            compositor: compositor::detect(),
            omarchy: host::detect().omarchy,
        }
    }

    pub fn allows(&self, hosts: &[String]) -> bool {
        hosts.is_empty()
            || hosts.iter().any(|h| {
                h == "any"
                    || (h == "standalone" && !self.omarchy)
                    || (h == "omarchy" && self.omarchy)
                    || (h == "hyprland-only"
                        && !self.omarchy
                        && self.compositor == Compositor::Hyprland)
                    || *h == self.compositor.to_string()
            })
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Installed {
    pub id: String,
    pub name: String,
    pub version: String,
    pub enabled: bool,
    /// The `when` settings that were on when its changes were applied.
    #[serde(default)]
    pub on: Vec<String>,
}

#[derive(Debug, Default, Serialize, Deserialize)]
struct Registry {
    /// In install order.
    #[serde(default)]
    modules: Vec<Installed>,
    /// Folders Origami created for itself (such as ~/.local/state), removed
    /// on uninstall when empty.
    #[serde(default)]
    own_dirs: Vec<PathBuf>,
}

pub struct Origami {
    pub(crate) ctx: Ctx,
    pub(crate) session: Session,
    pub(crate) store: Store,
    reg: Registry,
    _lock: Option<File>,
}

impl Origami {
    pub fn open(ctx: Ctx, session: Session) -> Result<Origami> {
        let file = ctx.state.join("modules.json");
        let reg = match fsx::read_opt(&file)? {
            Some((bytes, _)) if bytes.iter().all(|b| b.is_ascii_whitespace()) => {
                Registry::default()
            }
            Some((bytes, _)) => serde_json::from_slice(&bytes).at(&file)?,
            None => Registry::default(),
        };
        let store = Store::open(&ctx)?;
        Ok(Origami {
            ctx,
            session,
            store,
            reg,
            _lock: None,
        })
    }

    /// Origami for this user and this desktop.
    pub fn open_env() -> Result<Origami> {
        Origami::open(Ctx::from_env()?, Session::detect())
    }

    pub fn modules(&self) -> &[Installed] {
        &self.reg.modules
    }

    pub fn store(&self) -> &Store {
        &self.store
    }

    fn module_dir(&self, id: &str) -> PathBuf {
        self.ctx.data.join("modules").join(id)
    }

    fn save_reg(&self) -> Result<()> {
        let bytes = serde_json::to_vec_pretty(&self.reg)?;
        fsx::write_atomic(&self.ctx.state.join("modules.json"), &bytes, 0o600)
    }

    /// Creates Origami's own folders, remembering which parents it had to
    /// create, and takes the lock so two changes never run at once.
    pub(crate) fn begin(&mut self) -> Result<()> {
        if self._lock.is_some() {
            return Ok(());
        }
        for dir in [self.ctx.state.clone(), self.ctx.data.clone()] {
            if !dir.exists() {
                for d in fsx::missing_dirs(&dir.join("x"), &self.ctx.home) {
                    if !self.reg.own_dirs.contains(&d) {
                        self.reg.own_dirs.push(d);
                    }
                }
                fs::create_dir_all(&dir).at(&dir)?;
            }
        }
        let lock_path = self.ctx.state.join("lock");
        let lock = File::create(&lock_path).at(&lock_path)?;
        lock.lock().at(&lock_path)?;
        self._lock = Some(lock);
        // Another run may have changed things while we waited for the lock.
        let reg_own = std::mem::take(&mut self.reg.own_dirs);
        let fresh = Origami::open(self.ctx.clone(), self.session)?;
        self.store = fresh.store;
        self.reg = fresh.reg;
        for d in reg_own {
            if !self.reg.own_dirs.contains(&d) {
                self.reg.own_dirs.push(d);
            }
        }
        self.save_reg()
    }

    fn find(&self, id: &str) -> Result<usize> {
        self.reg
            .modules
            .iter()
            .position(|m| m.id == id)
            .ok_or_else(|| Error(format!("{id} is not installed")))
    }

    /// Installs a module from a folder and turns it on. If turning it on
    /// fails, the install is undone too.
    pub fn install(&mut self, src: &Path) -> Result<Vec<String>> {
        let m = Manifest::load(src)?;
        m.validate(src, &self.ctx)?;
        if !self.session.allows(&m.hosts) {
            return fail(format!(
                "{} doesn't run here (it needs {})",
                m.id,
                m.hosts.join(" or ")
            ));
        }
        self.begin()?;
        if self.find(&m.id).is_ok() {
            return fail(format!("{} is already installed", m.id));
        }
        let dest = self.module_dir(&m.id);
        if dest.exists() {
            fs::remove_dir_all(&dest).at(&dest)?;
        }
        fsx::copy_dir(src, &dest)?;
        self.reg.modules.push(Installed {
            id: m.id.clone(),
            name: m.name.clone(),
            version: m.version.clone(),
            enabled: false,
            on: Vec::new(),
        });
        self.save_reg()?;
        let mut report = vec![format!("installed {} {}", m.name, m.version)];
        match self.enable(&m.id) {
            Ok(lines) => report.extend(lines),
            Err(e) => {
                let _ = self.remove(&m.id, false);
                return Err(e);
            }
        }
        Ok(report)
    }

    pub fn enable(&mut self, id: &str) -> Result<Vec<String>> {
        self.begin()?;
        let i = self.find(id)?;
        if self.reg.modules[i].enabled {
            return Ok(vec![format!("{id} is already on")]);
        }
        let dir = self.module_dir(id);
        let m = Manifest::load(&dir)?;
        m.validate(&dir, &self.ctx)?;
        let mut report = Vec::new();
        let mut inputs = RenderInputs::new(&self.ctx);
        let on = self.settings_on(&m, &mut inputs);
        if let Err(e) = self.apply(&m, &dir, &on, &mut inputs, &mut report) {
            let _ = self.store.undo_module(id, false);
            return fail(format!(
                "{id} could not be turned on, and nothing was changed: {e}"
            ));
        }
        self.reg.modules[i].enabled = true;
        self.reg.modules[i].on = on.into_iter().collect();
        self.save_reg()?;
        reload(&self.ctx, &m.reload, true, &mut report);
        Ok(report)
    }

    pub fn preview_glass(&self, key: &str, value: i32) {
        if !self
            .modules()
            .iter()
            .any(|m| m.enabled && m.id == "origami.glass")
            || compositor::detect() != Compositor::Hyprland
        {
            return;
        }
        let light = crate::desktop::Desktop::from_env().current_theme_light();
        if let Some(lua) = crate::hypr::glass_preview(read_settings(&self.ctx), key, value, light) {
            crate::desktop::run_quiet("hyprctl", &["eval", &lua]);
        }
    }

    /// The `when` settings of a module that are on now, and a fingerprint of
    /// each Hyprland file it would write (`hyprland:NAME:HASH`), so a change
    /// to a gap or a blur applies the module again.
    fn settings_on(
        &self,
        m: &Manifest,
        inputs: &mut RenderInputs,
    ) -> BTreeSet<String> {
        let saved = &inputs.settings;
        let keys = m
            .files
            .iter()
            .map(|f| &f.only)
            .chain(m.json.iter().map(|j| &j.only))
            .chain(m.hyprland.iter().map(|h| &h.only))
            .chain(m.blocks.iter().map(|b| &b.only))
            .chain(m.generated.iter().map(|g| &g.only))
            .filter_map(|c| c.when.clone());
        let mut on: BTreeSet<String> = keys.filter(|k| holds(k, saved, &m.defaults)).collect();
        if m.id == "origami.bar" && self.session.omarchy {
            let edge = saved
                .get("bar.position")
                .and_then(Value::as_str)
                .filter(|e| matches!(*e, "top" | "bottom" | "left" | "right"))
                .unwrap_or("top");
            on.insert(format!("native-bar:{edge}"));
            on.insert(format!(
                "native-bar-rev:{}",
                crate::native_bar::revision_fingerprint()
            ));
        }
        let gen_keys: Vec<String> = m
            .generated
            .iter()
            .filter(|g| Self::applies(self.session, &g.only, &on))
            .map(|g| {
                let text = g.generator.render(saved, &self.ctx.home);
                format!(
                    "generated:{}:{}",
                    g.generator.name(),
                    crate::hypr::fingerprint(&text)
                )
            })
            .collect();
        on.extend(gen_keys);
        let block_keys: Vec<String> = m
            .blocks
            .iter()
            .filter(|b| Self::applies(self.session, &b.only, &on))
            .map(|b| {
                let text = b.generator.render(saved, &self.ctx.home);
                format!(
                    "block:{}:{}",
                    b.generator.name(),
                    crate::hypr::fingerprint(&text)
                )
            })
            .collect();
        on.extend(block_keys);
        let applicable_hypr: Vec<_> = m
            .hyprland
            .iter()
            .filter(|h| Self::applies(self.session, &h.only, &on))
            .collect();
        if !applicable_hypr.is_empty() {
            let found = inputs.found.get_or_insert_with(crate::hypr::Found::here);
            for h in applicable_hypr {
                let text = h.generator.render(saved, found);
                on.insert(format!(
                    "hyprland:{}:{}",
                    h.generator.name(),
                    crate::hypr::fingerprint(&text)
                ));
            }
        }
        on
    }

    fn applies(session: Session, c: &Condition, on: &BTreeSet<String>) -> bool {
        session.allows(&c.hosts) && c.when.as_ref().is_none_or(|k| on.contains(k))
    }

    /// Brings modules in line with the settings: a module whose `when`
    /// settings changed has its changes undone and applied again. Modules
    /// whose settings didn't change are left alone.
    pub fn sync(&mut self, only: Option<&str>) -> Result<Vec<String>> {
        self.sync_with(only, false)
    }

    /// Undoes an installed module's changes and applies them again, as its
    /// settings say now: for when what its files are built from changed
    /// (Origami Liquid rebuilt), not its settings.
    pub fn reapply(&mut self, id: &str) -> Result<Vec<String>> {
        self.sync_with(Some(id), true)
    }

    fn sync_with(&mut self, only: Option<&str>, force: bool) -> Result<Vec<String>> {
        self.begin()?;
        let ids: Vec<String> = self
            .reg
            .modules
            .iter()
            .filter(|m| m.enabled && only.is_none_or(|o| o == m.id))
            .map(|m| m.id.clone())
            .collect();
        if let Some(o) = only {
            self.find(o)?;
        }
        let mut report = Vec::new();
        let mut inputs = RenderInputs::new(&self.ctx);
        let mut pending_reloads: Vec<Reload> = Vec::new();
        let mut check_liquid_unload = false;
        for id in ids {
            let dir = self.module_dir(&id);
            let m = Manifest::load(&dir)?;
            let on = self.settings_on(&m, &mut inputs);
            let i = self.find(&id)?;
            let was: BTreeSet<String> = self.reg.modules[i].on.iter().cloned().collect();
            if on == was && !force {
                continue;
            }
            if id == "origami.glass" {
                check_liquid_unload = true;
            }
            // Fast-path A: moving the native Omarchy bar edge or upgrading its
            // generated QML revision updates files atomically in-place without
            // deleting `~/.config/omarchy/plugins/origami.bar/` or flipping `/bar/id`.
            if !force && id == "origami.bar" && self.session.omarchy {
                let only_native_bar = was
                    .symmetric_difference(&on)
                    .all(|k| k.starts_with("native-bar:") || k.starts_with("native-bar-rev:"));
                if only_native_bar {
                    let edge_changed = was
                        .symmetric_difference(&on)
                        .any(|k| k.starts_with("native-bar:"));
                    let rev_changed = was
                        .symmetric_difference(&on)
                        .any(|k| k.starts_with("native-bar-rev:"));
                    let mut ok = true;
                    if rev_changed {
                        ok &= crate::native_bar::update_in_place(&self.ctx, &mut self.store, &inputs.settings)?;
                        if ok {
                            report.push("updated origami.bar QML in place".into());
                        }
                    }
                    if ok && edge_changed {
                        let edge = on
                            .iter()
                            .find_map(|k| k.strip_prefix("native-bar:"))
                            .unwrap_or("top");
                        let shell = self.ctx.expand("~/.config/omarchy/shell.json")?;
                        ok = self.store.json_update_in_place(
                            "origami.bar",
                            &shell,
                            "/bar/position",
                            serde_json::json!(edge),
                        )?;
                        if ok {
                            report.push(format!(
                                "moved bar to {edge} in {}",
                                self.ctx.show(&shell)
                            ));
                        }
                    }
                    if ok {
                        self.reg.modules[i].on = on.into_iter().collect();
                        self.save_reg()?;
                        for r in &m.reload {
                            if !pending_reloads.contains(r) {
                                pending_reloads.push(*r);
                            }
                        }
                        continue;
                    }
                }
            }
            // Fast-path B: Hyprland-only value updates (e.g. glass/frames sliders)
            // overwrite generated Lua files atomically in-place instead of deleting
            // and recreating them, eliminating double-reloads from Hyprland's watcher.
            if !force
                && !m.hyprland.is_empty()
                && was
                    .symmetric_difference(&on)
                    .all(|k| k.starts_with("hyprland:"))
            {
                let found = inputs.found.get_or_insert_with(crate::hypr::Found::here);
                let mut all_in_place = true;
                let mut written = Vec::new();
                for h in m
                    .hyprland
                    .iter()
                    .filter(|h| Self::applies(self.session, &h.only, &on))
                {
                    let target = self
                        .ctx
                        .expand(&h.generator.target_for(self.session.omarchy))?;
                    let text = h.generator.render(&inputs.settings, found);
                    if self
                        .store
                        .write_file_in_place(&m.id, &target, text.as_bytes(), 0o644)?
                    {
                        written.push(format!("updated {}", self.ctx.show(&target)));
                    } else {
                        all_in_place = false;
                        break;
                    }
                }
                if all_in_place {
                    report.extend(written);
                    self.reg.modules[i].on = on.into_iter().collect();
                    self.save_reg()?;
                    for r in &m.reload {
                        if !pending_reloads.contains(r) {
                            pending_reloads.push(*r);
                        }
                    }
                    continue;
                }
            }
            report.extend(self.store.undo_module(&id, false)?);
            if let Err(e) = self.apply(&m, &dir, &on, &mut inputs, &mut report) {
                let _ = self.store.undo_module(&id, false);
                self.reg.modules[i].enabled = false;
                self.reg.modules[i].on.clear();
                self.save_reg()?;
                reload(&self.ctx, &m.reload, false, &mut report);
                return fail(format!(
                    "{id} was turned off, because its new settings couldn't be applied: {e}"
                ));
            }
            self.reg.modules[i].on = on.into_iter().collect();
            self.save_reg()?;
            for r in &m.reload {
                if !pending_reloads.contains(r) {
                    pending_reloads.push(*r);
                }
            }
        }
        if !pending_reloads.is_empty() {
            reload_with(
                &self.ctx,
                &pending_reloads,
                true,
                check_liquid_unload,
                &mut report,
            );
        }
        Ok(report)
    }

    fn apply(
        &mut self,
        m: &Manifest,
        dir: &Path,
        on: &BTreeSet<String>,
        inputs: &mut RenderInputs,
        report: &mut Vec<String>,
    ) -> Result<()> {
        let session = self.session;
        let settings = &inputs.settings;
        if m.id == "origami.bar" && session.omarchy {
            let edge = on
                .iter()
                .find_map(|k| k.strip_prefix("native-bar:"))
                .unwrap_or("top");
            crate::native_bar::install(&self.ctx, &mut self.store, edge, settings)?;
        }
        for f in m
            .files
            .iter()
            .filter(|f| Self::applies(session, &f.only, on))
        {
            let target = self.ctx.expand(&f.target)?;
            let src = dir.join(&f.source);
            let bytes = fs::read(&src).at(&src)?;
            self.store
                .write_file(&m.id, &target, &bytes, f.mode.unwrap_or(0o644))?;
            report.push(format!("wrote {}", self.ctx.show(&target)));
        }
        for j in m
            .json
            .iter()
            .filter(|j| Self::applies(session, &j.only, on))
        {
            let file = self.ctx.expand(&j.file)?;
            self.store
                .json_set(&m.id, &file, &j.pointer, j.value.clone())?;
            report.push(format!("set {} in {}", j.pointer, self.ctx.show(&file)));
        }
        let applicable_hypr: Vec<_> = m
            .hyprland
            .iter()
            .filter(|h| Self::applies(session, &h.only, on))
            .collect();
        if !applicable_hypr.is_empty() {
            let found = inputs.found.get_or_insert_with(crate::hypr::Found::here);
            for h in applicable_hypr {
                let target = self.ctx.expand(&h.generator.target_for(session.omarchy))?;
                let text = h.generator.render(settings, found);
                self.store
                    .write_file(&m.id, &target, text.as_bytes(), 0o644)?;
                report.push(format!("wrote {}", self.ctx.show(&target)));
            }
        }
        for g in m
            .generated
            .iter()
            .filter(|g| Self::applies(session, &g.only, on))
        {
            let file = self.ctx.expand(&g.file)?;
            let text = g.generator.render(settings, &self.ctx.home);
            // Nothing to say (a locker's own look): no file at all.
            if text.is_empty() {
                continue;
            }
            self.store
                .write_file(&m.id, &file, text.as_bytes(), 0o644)?;
            report.push(format!("wrote {}", self.ctx.show(&file)));
        }
        for b in m
            .blocks
            .iter()
            .filter(|b| Self::applies(session, &b.only, on))
        {
            let text = b.generator.render(settings, &self.ctx.home);
            if text.is_empty() {
                continue;
            }
            let file = self.ctx.expand(&b.file)?;
            self.store.block_set_before(
                &m.id,
                &file,
                b.generator.name(),
                &text,
                b.before.as_deref(),
            )?;
            report.push(format!(
                "set the {} style in {}",
                b.generator.name(),
                self.ctx.show(&file)
            ));
        }
        Ok(())
    }

    /// Turns a module off: every change it made is undone, but it stays installed.
    pub fn disable(&mut self, id: &str, dry_run: bool) -> Result<Vec<String>> {
        self.find(id)?;
        if dry_run {
            return self.store.undo_module(id, true);
        }
        self.begin()?;
        let i = self.find(id)?;
        let mut report = self.store.undo_module(id, false)?;
        self.reg.modules[i].enabled = false;
        self.reg.modules[i].on.clear();
        self.save_reg()?;
        if let Ok(m) = Manifest::load(&self.module_dir(id)) {
            reload(&self.ctx, &m.reload, false, &mut report);
        }
        Ok(report)
    }

    /// Turns a module off and deletes it.
    pub fn remove(&mut self, id: &str, dry_run: bool) -> Result<Vec<String>> {
        self.find(id)?;
        if dry_run {
            let mut lines = self.store.undo_module(id, true)?;
            lines.push(format!("delete {}", self.ctx.show(&self.module_dir(id))));
            return Ok(lines);
        }
        self.begin()?;
        let mut report = self.store.undo_module(id, false)?;
        let dir = self.module_dir(id);
        if let Ok(m) = Manifest::load(&dir) {
            reload(&self.ctx, &m.reload, false, &mut report);
        }
        if dir.exists() {
            fs::remove_dir_all(&dir).at(&dir)?;
        }
        let i = self.find(id)?;
        let gone = self.reg.modules.remove(i);
        self.save_reg()?;
        report.push(format!("removed {}", gone.name));
        Ok(report)
    }

    /// Removes every module, undoes anything left in the change log, then
    /// deletes Origami's own folders. Afterwards nothing of Origami remains.
    pub fn uninstall(self, dry_run: bool) -> Result<Vec<String>> {
        self.uninstall_keeping(dry_run, false)
    }

    /// Uninstalls; `keep_wallpapers` moves downloaded wallpapers to
    /// ~/Pictures/Wallpapers instead of deleting them.
    pub fn uninstall_keeping(self, dry_run: bool, keep_wallpapers: bool) -> Result<Vec<String>> {
        self.uninstall_with(dry_run, keep_wallpapers, false)
    }

    /// Uninstalls, keeping downloaded wallpapers and the themes Origami made
    /// as asked.
    pub fn uninstall_keeping_all(
        self,
        dry_run: bool,
        keep_wallpapers: bool,
        keep_themes: bool,
    ) -> Result<Vec<String>> {
        self.uninstall_with(dry_run, keep_wallpapers, keep_themes)
    }

    fn uninstall_with(
        mut self,
        dry_run: bool,
        keep_wallpapers: bool,
        keep_themes: bool,
    ) -> Result<Vec<String>> {
        let walls = crate::wallpapers::Wallpapers::new(
            self.ctx.clone(),
            crate::desktop::Desktop::from_env().with_home(self.ctx.home.clone()),
        );
        let own = [
            self.ctx.state.clone(),
            self.ctx.data.clone(),
            self.ctx.cache.clone(),
            self.ctx.config.clone(),
        ];
        if dry_run {
            let mut lines = self.store.undo_all(true)?;
            let n = walls.saved().len();
            if n > 0 && keep_wallpapers {
                lines.push(format!(
                    "keep {n} downloaded wallpaper(s) in ~/Pictures/Wallpapers"
                ));
            } else if walls.saved().iter().any(|s| s.current) {
                lines.push("put back the background from before Origami".into());
            }
            if crate::login::is_active() {
                lines.push("put SDDM's own login screen back (asks for admin rights)".into());
            }
            for d in own.iter().filter(|d| d.exists()) {
                lines.push(format!("delete {}", self.ctx.show(d)));
            }
            return Ok(lines);
        }
        if !own.iter().any(|d| d.exists()) {
            return Ok(vec!["Origami is not installed; nothing to remove".into()]);
        }
        self.begin()?;
        // The login screen is the system's: put SDDM's own choice back.
        if crate::login::is_active() {
            let mut lines = Vec::new();
            match crate::login::remove() {
                Ok(()) => lines.push("put SDDM's own login screen back".to_string()),
                Err(e) => lines.push(format!(
                    "note: the login screen: {e}; run origamid login remove"
                )),
            }
            for l in lines {
                eprintln!("{l}");
            }
        }
        // Shells first: they keep things outside Origami's folders too.
        let mut report = self.shells_remove_all()?;
        report.extend(
            crate::colors::Colors::new(
                self.ctx.clone(),
                crate::desktop::Desktop::from_env().with_home(self.ctx.home.clone()),
            )
            .leave()?,
        );
        report.extend(
            crate::made_themes::MadeThemes::new(
                self.ctx.clone(),
                crate::desktop::Desktop::from_env().with_home(self.ctx.home.clone()),
            )
            .leave(keep_themes)?,
        );
        report.extend(walls.leave(keep_wallpapers)?);
        let mut ids: Vec<(u64, usize, String)> = self
            .reg
            .modules
            .iter()
            .enumerate()
            .map(|(i, m)| (self.store.latest_entry_id(&m.id), i, m.id.clone()))
            .collect();
        // Undo modules with the newest ledger entries first, so re-enabled or
        // synced modules sharing a file don't block removing later-installed ones.
        ids.sort_by(|a, b| b.0.cmp(&a.0).then_with(|| b.1.cmp(&a.1)));
        for (_, _, id) in ids {
            report.extend(self.remove(&id, false)?);
        }
        report.extend(self.store.undo_all(false)?);
        if !self.store.is_empty() {
            return fail("the change log could not be emptied; Origami's folders were kept so nothing is lost");
        }
        let own_dirs = std::mem::take(&mut self.reg.own_dirs);
        self._lock = None;
        for d in &own {
            if d.exists() {
                fs::remove_dir_all(d).at(d)?;
                report.push(format!("deleted {}", self.ctx.show(d)));
            }
        }
        fsx::remove_empty_dirs(&own_dirs);
        Ok(report)
    }
}

/// Folders holding the modules Origami ships: `ORIGAMI_MODULES` (a list
/// like PATH), or installed beside origamid, or this checkout's modules/.
pub fn shipped_dirs() -> Vec<PathBuf> {
    if let Some(list) = std::env::var_os("ORIGAMI_MODULES") {
        return std::env::split_paths(&list).collect();
    }
    let mut dirs = Vec::new();
    if let Some(bin) = std::env::current_exe()
        .ok()
        .and_then(|e| e.parent().map(Path::to_path_buf))
    {
        dirs.push(bin.join("../share/origami/modules"));
        dirs.push(bin.join("../../modules"));
    }
    dirs.push(PathBuf::from("/usr/share/origami/modules"));
    dirs
}

/// A module Origami ships, and whether it's installed and on.
#[derive(Debug, Clone, Serialize)]
pub struct Offered {
    pub id: String,
    pub name: String,
    pub description: String,
    pub version: String,
    pub advanced: bool,
    /// False when it doesn't run on this desktop.
    pub fits: bool,
    pub installed: bool,
    pub enabled: bool,
}

/// Every module in the shipped folders, the first folder winning a tie.
pub fn shipped() -> Vec<(Manifest, PathBuf)> {
    let mut seen = BTreeSet::new();
    let mut out = Vec::new();
    for dir in shipped_dirs() {
        let Ok(entries) = fs::read_dir(&dir) else {
            continue;
        };
        let mut paths: Vec<PathBuf> = entries.filter_map(|e| e.ok().map(|e| e.path())).collect();
        // Shipped modules live alongside installed copies (`origami.<name>`) in
        // `~/.local/share/origami/modules/`. Scan short shipped folder names
        // before dotted installed copies so `spotlight` / `shortcuts` win over
        // `origami.spotlight` / `origami.shortcuts`.
        paths.sort_by_key(|p| {
            let dotted = p
                .file_name()
                .is_some_and(|n| n.to_string_lossy().contains('.'));
            (dotted, p.clone())
        });
        for p in paths {
            if let Ok(m) = Manifest::load(&p) {
                if seen.insert(m.id.clone()) {
                    out.push((m, p));
                }
            }
        }
    }
    out
}

impl Origami {
    /// What can be installed, and what is.
    pub fn offered(&self) -> Vec<Offered> {
        let mut out: Vec<Offered> = shipped()
            .into_iter()
            .map(|(m, _)| {
                let mine = self.reg.modules.iter().find(|i| i.id == m.id);
                Offered {
                    fits: self.session.allows(&m.hosts),
                    installed: mine.is_some(),
                    enabled: mine.is_some_and(|i| i.enabled),
                    id: m.id,
                    name: m.name,
                    description: m.description,
                    version: m.version,
                    advanced: m.advanced,
                }
            })
            .collect();
        for i in &self.reg.modules {
            if !out.iter().any(|o| o.id == i.id) {
                out.push(Offered {
                    id: i.id.clone(),
                    name: i.name.clone(),
                    description: String::new(),
                    version: i.version.clone(),
                    advanced: false,
                    fits: true,
                    installed: true,
                    enabled: i.enabled,
                });
            }
        }
        out
    }

    /// Installs a module Origami ships, by id. If the module is already
    /// installed (for example after a profile switch or `module disable`),
    /// refreshes its shipped copy when available and turns it back on.
    pub fn add(&mut self, id: &str) -> Result<Vec<String>> {
        let shipped_dir = shipped()
            .into_iter()
            .find(|(m, _)| m.id == id)
            .map(|(_, d)| d);
        if shipped_dir.is_none() && self.find(id).is_err() {
            return fail(format!("Origami doesn't ship a module called {id}"));
        }
        self.begin()?;
        if let Ok(i) = self.find(id) {
            if self.reg.modules[i].enabled {
                return Ok(vec![format!("{id} is already on")]);
            }
            if let Some(dir) = shipped_dir {
                let m = Manifest::load(&dir)?;
                m.validate(&dir, &self.ctx)?;
                if !self.session.allows(&m.hosts) {
                    return fail(format!(
                        "{} doesn't run here (it needs {})",
                        m.id,
                        m.hosts.join(" or ")
                    ));
                }
                let dest = self.module_dir(&m.id);
                let same =
                    dest.exists() && fs::canonicalize(&dir).ok() == fs::canonicalize(&dest).ok();
                if !same {
                    if dest.exists() {
                        fs::remove_dir_all(&dest).at(&dest)?;
                    }
                    fsx::copy_dir(&dir, &dest)?;
                }
                self.reg.modules[i].name = m.name.clone();
                self.reg.modules[i].version = m.version.clone();
                self.save_reg()?;
            }
            return self.enable(id);
        }
        let dir = shipped_dir
            .ok_or_else(|| Error(format!("Origami doesn't ship a module called {id}")))?;
        self.install(&dir)
    }
}

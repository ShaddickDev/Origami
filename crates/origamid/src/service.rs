//! The D-Bus service (`origamid serve`). The app, the bar and the Omagami
//! plugin all go through it, and never talk to a compositor directly.
//!
//! Bus name `io.github.shaddickdev.Origami`, object `/io/github/shaddickdev/Origami`.
//!
//! `Compositor1`:
//! - `State() -> s`: monitors, workspaces and windows as JSON.
//! - `FocusWindow(s)`, `FocusWorkspace(s)`, `MoveWindowToWorkspace(s, s)`.
//! - `Changed(as)`: which of monitors, workspaces, windows and focus changed.
//!   Bursts of compositor events arrive as one signal.
//! - Properties `Name` (hyprland, niri, mango) and `Version`.
//!
//! `Modules1`:
//! - `List() -> s`: the modules Origami ships and has installed, as JSON.
//! - `Add(s id) -> as`, `Remove(s id) -> as`: install a shipped module (and
//!   turn it on), or remove one and undo everything it changed. The lines
//!   say what was done.
//! - `Sync() -> as`: bring modules in line with ~/.config/origami/settings.json.
//! - `ModulesChanged()`: after any of those changed something.
//!
//! `Desktop1`:
//! - `Uptime() -> t`: seconds since the machine started.
//! - `Themes() -> s`: Omarchy's themes as JSON (see [`crate::desktop::Themes`]).
//! - `SetTheme(s)`: applies a theme through Omarchy. It returns at once; the
//!   theme takes a few seconds, and `ThemeApplied(s id, b ok, s error)` says
//!   how it went.

use std::sync::{Arc, Mutex};
use std::thread;
use std::time::{Duration, Instant};

use zbus::fdo::{RequestNameFlags, RequestNameReply};
use zbus::object_server::SignalEmitter;
use zbus::{connection, fdo, interface};

use crate::compositor::{self, Backend, Topic};
use crate::desktop::Desktop;
use crate::error::{Error, Result};
use crate::module::{Origami, Session};
use crate::Ctx;

pub const BUS_NAME: &str = "io.github.shaddickdev.Origami";
pub const PATH: &str = "/io/github/shaddickdev/Origami";
pub const COMPOSITOR_INTERFACE: &str = "io.github.shaddickdev.Origami.Compositor1";
pub const DESKTOP_INTERFACE: &str = "io.github.shaddickdev.Origami.Desktop1";
pub const MODULES_INTERFACE: &str = "io.github.shaddickdev.Origami.Modules1";
pub const SHELLS_INTERFACE: &str = "io.github.shaddickdev.Origami.Shells1";
pub const WALLPAPERS_INTERFACE: &str = "io.github.shaddickdev.Origami.Wallpapers1";
pub const COLORS_INTERFACE: &str = "io.github.shaddickdev.Origami.Colors1";

pub struct CompositorService {
    backend: Arc<dyn Backend>,
}

fn failed(e: Error) -> fdo::Error {
    fdo::Error::Failed(e.0)
}

#[interface(name = "io.github.shaddickdev.Origami.Compositor1")]
impl CompositorService {
    #[zbus(property)]
    fn name(&self) -> String {
        self.backend.kind().to_string()
    }

    #[zbus(property)]
    fn version(&self) -> String {
        env!("CARGO_PKG_VERSION").to_string()
    }

    async fn state(&self) -> fdo::Result<String> {
        let backend = self.backend.clone();
        spawn_blocking(move || {
            let state = backend.state()?;
            serde_json::to_string(&state).map_err(|e| Error(e.to_string()))
        })
        .await
        .unwrap_or_else(|_| Err(Error("compositor state failed".into())))
        .map_err(failed)
    }

    async fn focus_window(&self, id: String) -> fdo::Result<()> {
        let backend = self.backend.clone();
        spawn_blocking(move || backend.focus_window(&id))
            .await
            .unwrap_or_else(|_| Err(Error("focus_window failed".into())))
            .map_err(failed)
    }

    async fn focus_workspace(&self, id: String) -> fdo::Result<()> {
        let backend = self.backend.clone();
        spawn_blocking(move || backend.focus_workspace(&id))
            .await
            .unwrap_or_else(|_| Err(Error("focus_workspace failed".into())))
            .map_err(failed)
    }

    async fn move_window_to_workspace(
        &self,
        window: String,
        workspace: String,
    ) -> fdo::Result<()> {
        let backend = self.backend.clone();
        spawn_blocking(move || backend.move_window_to_workspace(&window, &workspace))
            .await
            .unwrap_or_else(|_| Err(Error("move_window_to_workspace failed".into())))
            .map_err(failed)
    }

    #[zbus(signal)]
    async fn changed(emitter: &SignalEmitter<'_>, topics: Vec<String>) -> zbus::Result<()>;
}

pub struct DesktopService {
    desktop: Desktop,
}

/// Display changes move monitors and take a moment: done on their own
/// thread, then announced.
fn displays_in_background(
    emitter: SignalEmitter<'_>,
    work: impl FnOnce() -> Result<()> + Send + 'static,
) {
    let emitter = emitter.into_owned();
    thread::spawn(move || {
        let (ok, error) = match work() {
            Ok(()) => (true, String::new()),
            Err(e) => (false, e.0),
        };
        if let Err(e) = zbus::block_on(DesktopService::displays_applied(&emitter, ok, error)) {
            eprintln!("origamid: could not send DisplaysApplied: {e}");
        }
    });
}

#[interface(name = "io.github.shaddickdev.Origami.Desktop1")]
impl DesktopService {
    /// The monospace fonts ("font") or icon sets ("icons") Omarchy has, and
    /// the one in use, as JSON.
    async fn choice(&self, kind: String) -> fdo::Result<String> {
        let desktop = self.desktop.clone();
        spawn_blocking(move || {
            let k = crate::extras::Kind::parse(&kind)?;
            serde_json::to_string(&crate::extras::choice(&desktop, k)?)
                .map_err(|e| Error(e.to_string()))
        })
        .await
        .unwrap_or_else(|_| Err(Error("couldn't read desktop choice".into())))
        .map_err(failed)
    }

    async fn set_choice(&self, kind: String, name: String) -> fdo::Result<()> {
        let desktop = self.desktop.clone();
        spawn_blocking(move || {
            let k = crate::extras::Kind::parse(&kind)?;
            crate::extras::set(&desktop, k, &name)
        })
        .await
        .unwrap_or_else(|_| Err(Error("couldn't change desktop choice".into())))
        .map_err(failed)
    }

    /// Whether the login screen can take Origami's theme, and whether it has.
    fn login_status(&self) -> fdo::Result<String> {
        to_json(&crate::login::status())
    }

    /// Puts Origami's theme on the login screen, or SDDM's own back
    /// (`on` false). Asks for admin rights; slow while the dialog is open.
    async fn set_login(&self, on: bool) -> fdo::Result<()> {
        spawn_blocking(move || {
            if on {
                crate::login::apply(&Ctx::from_env()?)
            } else {
                crate::login::remove()
            }
        })
        .await
        .unwrap_or_else(|_| Err(Error("the login screen couldn't be changed".into())))
        .map_err(failed)
    }

    fn profiles(&self) -> fdo::Result<Vec<String>> {
        Ok(crate::extras::Profiles::from_env().map_err(failed)?.list())
    }

    /// Saves the setup in use now as a profile.
    async fn save_profile(&self, name: String) -> fdo::Result<()> {
        let on = modules_async(|o| Ok(crate::extras::modules_on(o))).await?;
        spawn_blocking(move || {
            crate::extras::Profiles::from_env()
                .and_then(|p| p.save(&name, on))
                .map(|_| ())
        })
        .await
        .unwrap_or_else(|_| Err(Error("saving the profile failed".into())))
        .map_err(failed)
    }

    /// Puts a profile on: settings, theme, font, icons and modules.
    async fn load_profile(&self, name: String) -> fdo::Result<Vec<String>> {
        let (p, mut report) = spawn_blocking(move || {
            crate::extras::Profiles::from_env().and_then(|p| p.load(&name))
        })
        .await
        .unwrap_or_else(|_| Err(Error("loading the profile failed".into())))
        .map_err(failed)?;
        let mods = p.modules;
        report.extend(modules_async(move |o| crate::extras::apply_modules(o, &mods)).await?);
        Ok(report)
    }

    fn forget_profile(&self, name: String) -> fdo::Result<()> {
        crate::extras::Profiles::from_env()
            .and_then(|p| p.forget(&name))
            .map_err(failed)
    }

    /// Every shortcut: Origami's own and the desktop's, as JSON.
    async fn shortcuts(&self) -> fdo::Result<String> {
        spawn_blocking(|| {
            let list = crate::shortcuts::Shortcuts::from_env()?.list();
            serde_json::to_string(&list).map_err(|e| Error(e.to_string()))
        })
        .await
        .unwrap_or_else(|_| Err(Error("couldn't read shortcuts".into())))
        .map_err(failed)
    }

    /// Applies keybind changes (`{ "id": "NEW KEYS" }` JSON). Enables
    /// `origami.shortcuts` automatically when desktop bindings are remapped.
    async fn apply_shortcuts(&self, changes_json: String) -> fdo::Result<()> {
        let changes: std::collections::BTreeMap<String, String> =
            serde_json::from_str(&changes_json)
                .map_err(|e| fdo::Error::Failed(format!("bad shortcut changes: {e}")))?;
        let (own_changed, desktop_changed) = spawn_blocking(move || {
            crate::shortcuts::Shortcuts::from_env()?.apply(&changes)
        })
        .await
        .unwrap_or_else(|_| Err(Error("couldn't save shortcuts".into())))
        .map_err(failed)?;
        if own_changed || desktop_changed {
            let _ = modules_async(move |o| {
                if desktop_changed && !o.offered().iter().any(|m| m.id == "origami.shortcuts" && m.enabled) {
                    let _ = o.add("origami.shortcuts");
                }
                if own_changed {
                    let _ = o.sync(Some("origami.organiser"));
                }
                Ok(())
            })
            .await;
            if desktop_changed {
                let _ = spawn_blocking(|| {
                    crate::shortcuts::reload_hyprland();
                })
                .await;
            }
        }
        Ok(())
    }

    /// Resets every Origami and desktop shortcut back to its default.
    async fn reset_shortcuts(&self) -> fdo::Result<()> {
        let (own_changed, desktop_changed) =
            spawn_blocking(|| crate::shortcuts::Shortcuts::from_env()?.reset_all())
                .await
                .unwrap_or_else(|_| Err(Error("couldn't reset shortcuts".into())))
                .map_err(failed)?;
        if own_changed {
            let _ = modules_async(|o| {
                let _ = o.sync(Some("origami.organiser"));
                Ok(())
            })
            .await;
        }
        if desktop_changed {
            let _ = spawn_blocking(|| {
                crate::shortcuts::reload_hyprland();
            })
            .await;
        }
        Ok(())
    }

    /// Enters or leaves Hyprland's key-capture submap while recording keys.
    fn capture_shortcuts(&self, on: bool) -> fdo::Result<()> {
        crate::shortcuts::capture(on).map_err(failed)
    }

    fn uptime(&self) -> fdo::Result<u64> {
        self.desktop.uptime().map_err(failed)
    }

    async fn themes(&self) -> fdo::Result<String> {
        let desktop = self.desktop.clone();
        spawn_blocking(move || {
            let themes = desktop.themes()?;
            serde_json::to_string(&themes).map_err(|e| Error(e.to_string()))
        })
        .await
        .unwrap_or_else(|_| Err(Error("couldn't list themes".into())))
        .map_err(failed)
    }

    fn set_theme(
        &self,
        id: String,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> fdo::Result<()> {
        // Applying a theme restarts parts of the desktop and takes seconds:
        // serialized on a background thread so rapid clicks never race each other.
        static THEME_LOCK: std::sync::Mutex<()> = std::sync::Mutex::new(());
        let desktop = self.desktop.clone();
        let emitter = emitter.into_owned();
        thread::spawn(move || {
            let _guard = THEME_LOCK.lock().unwrap_or_else(|e| e.into_inner());
            let (ok, error) = match desktop.set_theme(&id) {
                Ok(()) => (true, String::new()),
                Err(e) => (false, e.0),
            };
            if let Err(e) = zbus::block_on(DesktopService::theme_applied(&emitter, id, ok, error)) {
                eprintln!("origamid: could not send ThemeApplied: {e}");
            }
        });
        Ok(())
    }

    async fn displays(&self) -> fdo::Result<String> {
        let desktop = self.desktop.clone();
        spawn_blocking(move || {
            let displays = desktop.displays()?;
            serde_json::to_string(&displays).map_err(|e| Error(e.to_string()))
        })
        .await
        .unwrap_or_else(|_| Err(Error("couldn't read displays".into())))
        .map_err(failed)
    }

    /// Changes a display's mode, scale or rotation; `DisplaysApplied` says how
    /// it went.
    fn set_display(
        &self,
        name: String,
        what: String,
        value: String,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> fdo::Result<()> {
        let part = crate::desktop::DisplayPart::parse(&what).map_err(failed)?;
        let desktop = self.desktop.clone();
        displays_in_background(emitter, move || desktop.set_display(&name, part, &value));
        Ok(())
    }

    /// Places displays: "NAME=XxY NAME=XxY".
    fn arrange_displays(
        &self,
        layout: String,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> fdo::Result<()> {
        let desktop = self.desktop.clone();
        displays_in_background(emitter, move || desktop.arrange_displays(&layout));
        Ok(())
    }

    #[zbus(signal)]
    async fn displays_applied(
        emitter: &SignalEmitter<'_>,
        ok: bool,
        error: String,
    ) -> zbus::Result<()>;

    #[zbus(signal)]
    async fn theme_applied(
        emitter: &SignalEmitter<'_>,
        id: String,
        ok: bool,
        error: String,
    ) -> zbus::Result<()>;
}

#[derive(Default)]
pub struct WallpapersService {
    next: std::sync::atomic::AtomicU32,
}

fn to_json(value: &impl serde::Serialize) -> fdo::Result<String> {
    serde_json::to_string(value).map_err(|e| fdo::Error::Failed(e.to_string()))
}

impl WallpapersService {
    /// Runs network work on its own thread and returns its token at once;
    /// `Done(token, …)` carries the answer as JSON.
    fn later<T: serde::Serialize>(
        &self,
        emitter: SignalEmitter<'_>,
        work: impl FnOnce(&crate::wallpapers::Wallpapers) -> Result<T> + Send + 'static,
    ) -> u32 {
        let token = self.next.fetch_add(1, std::sync::atomic::Ordering::Relaxed) + 1;
        let emitter = emitter.into_owned();
        thread::spawn(move || {
            let done = crate::wallpapers::Wallpapers::from_env()
                .and_then(|w| work(&w))
                .and_then(|v| serde_json::to_string(&v).map_err(Error::from));
            let (ok, error, json) = match done {
                Ok(j) => (true, String::new(), j),
                Err(e) => (false, e.0, String::new()),
            };
            if let Err(e) =
                zbus::block_on(WallpapersService::done(&emitter, token, ok, error, json))
            {
                eprintln!("origamid: could not send Done: {e}");
            }
        });
        token
    }
}

#[interface(name = "io.github.shaddickdev.Origami.Wallpapers1")]
impl WallpapersService {
    /// A page of Wallhaven's safe-for-work pictures. `sort`: top, latest,
    /// random, views or favourites; `seed` repeats a random order.
    fn search(
        &self,
        query: String,
        sort: String,
        page: u32,
        seed: String,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> fdo::Result<u32> {
        let sort = crate::wallpapers::Sort::parse(&sort).map_err(failed)?;
        Ok(self.later(emitter, move |w| {
            w.search(
                &query,
                sort,
                page,
                Some(seed.as_str()).filter(|s| !s.is_empty()),
            )
        }))
    }

    fn collections(&self, #[zbus(signal_emitter)] emitter: SignalEmitter<'_>) -> u32 {
        self.later(emitter, |w| w.collections())
    }

    fn collection(
        &self,
        id: u64,
        page: u32,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> u32 {
        self.later(emitter, move |w| w.collection(id, page))
    }

    /// Downloads a picture (once) and makes it the background.
    fn set(&self, id: String, #[zbus(signal_emitter)] emitter: SignalEmitter<'_>) -> u32 {
        self.later(emitter, move |w| w.set(&id))
    }

    /// A page of moving wallpapers from "motionbgs" or "pexels". Done's JSON
    /// is a list of clips.
    fn moving_search(
        &self,
        provider: String,
        query: String,
        page: u32,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> fdo::Result<u32> {
        let p = crate::moving::Provider::parse(&provider).map_err(failed)?;
        Ok(self.later(emitter, move |_| {
            crate::moving::Moving::from_env()?.search(p, &query, page)
        }))
    }

    /// Downloads a moving wallpaper (once) and makes it the background.
    fn moving_set(
        &self,
        provider: String,
        id: String,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> fdo::Result<u32> {
        let p = crate::moving::Provider::parse(&provider).map_err(failed)?;
        Ok(self.later(emitter, move |_| {
            crate::moving::Moving::from_env()?.set(p, &id)
        }))
    }

    fn has_pexels_key(&self) -> bool {
        crate::moving::Moving::from_env().is_ok_and(|m| m.has_pexels_key())
    }

    /// Keeps Pexels' key for the user alone; empty forgets it.
    fn set_pexels_key(&self, key: String) -> fdo::Result<()> {
        crate::moving::Moving::from_env()
            .and_then(|m| m.set_pexels_key(&key))
            .map_err(failed)
    }

    fn save(&self, id: String, #[zbus(signal_emitter)] emitter: SignalEmitter<'_>) -> u32 {
        self.later(emitter, move |w| w.save(&id))
    }

    fn use_saved(&self, file: String, #[zbus(signal_emitter)] emitter: SignalEmitter<'_>) -> u32 {
        self.later(emitter, move |w| {
            w.use_saved(std::path::Path::new(&file)).map(|()| file)
        })
    }

    /// Makes an Omarchy theme from "collection:<id>:<name>" or "downloaded",
    /// putting it on with `put_on`. Done's JSON is the theme's id.
    fn make_theme(
        &self,
        source: String,
        put_on: bool,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> fdo::Result<u32> {
        let source = crate::made_themes::Source::parse(&source).map_err(failed)?;
        Ok(self.later(emitter, move |_| {
            crate::made_themes::MadeThemes::from_env()?.make(&source, put_on)
        }))
    }

    /// A page of omarchytheme.com's catalog (most stars first), filtered by
    /// words and a colour ("blue", or empty). Done's JSON is the page.
    fn theme_catalog(
        &self,
        query: String,
        hue: String,
        page: u32,
        refresh: bool,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> u32 {
        self.later(emitter, move |_| {
            crate::theme_sources::ThemeSources::from_env()?.catalog(&query, &hue, page, refresh)
        })
    }

    /// A page of a collection's palettes ("tinted" or "noctalia"), as
    /// ThemeCatalog answers; their slugs install through InstallTheme.
    fn palette_catalog(
        &self,
        source: String,
        query: String,
        hue: String,
        page: u32,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> u32 {
        self.later(emitter, move |_| {
            let source = crate::palettes::Source::parse(&source)?;
            crate::palettes::Palettes::from_env()?.catalog(source, &query, &hue, page, false)
        })
    }

    /// Installs a catalog theme with Omarchy, which puts it on; one with
    /// warnings needs `accepted`. Done's JSON is the theme's id.
    fn install_theme(
        &self,
        slug: String,
        accepted: bool,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> u32 {
        self.later(emitter, move |_| {
            if crate::palettes::is_palette(&slug) {
                return crate::palettes::Palettes::from_env()?.install(&slug);
            }
            crate::theme_sources::ThemeSources::from_env()?.install(&slug, accepted)
        })
    }

    /// Removes a theme installed from the catalog. Done's JSON is null.
    fn remove_theme(
        &self,
        slug: String,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> u32 {
        self.later(emitter, move |_| {
            if crate::palettes::is_palette(&slug) {
                return crate::palettes::Palettes::from_env()?.remove(&slug);
            }
            crate::theme_sources::ThemeSources::from_env()?.remove(&slug)
        })
    }

    /// Converts a base16 scheme file into an Omarchy theme; returns its id.
    fn convert_base16(&self, file: String) -> fdo::Result<String> {
        crate::theme_sources::ThemeSources::from_env()
            .and_then(|s| s.convert_base16(std::path::Path::new(&file)))
            .map_err(failed)
    }

    /// Reads any installed or user theme into an editable ThemeDraft JSON.
    async fn read_theme_draft(&self, id: String) -> fdo::Result<String> {
        spawn_blocking(move || {
            let draft = crate::made_themes::MadeThemes::from_env()?.read_theme(&id)?;
            serde_json::to_string(&draft).map_err(|e| Error(e.to_string()))
        })
        .await
        .unwrap_or_else(|_| Err(Error("couldn't read theme draft".into())))
        .map_err(failed)
    }

    /// Saves a custom theme created or edited in Theme Studio.
    fn save_custom_theme(
        &self,
        spec_json: String,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> u32 {
        self.later(emitter, move |_| {
            let spec: crate::made_themes::CustomThemeSpec = serde_json::from_str(&spec_json)
                .map_err(|e| crate::error::Error(format!("invalid theme data: {e}")))?;
            crate::made_themes::MadeThemes::from_env()?.save_custom(&spec)
        })
    }

    /// Creates a theme from an explicit list of selected wallpaper files
    /// (automatically installing Matugen if missing and registering for safe removal).
    fn make_theme_from_files(
        &self,
        name: String,
        files: Vec<String>,
        light: bool,
        put_on: bool,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> u32 {
        self.later(emitter, move |_| {
            let paths: Vec<std::path::PathBuf> = files.into_iter().map(std::path::PathBuf::from).collect();
            crate::made_themes::MadeThemes::from_env()?.make_from_files(&name, &paths, light, put_on)
        })
    }

    /// Inspects Steam sign-in, Wallpaper Engine (AppID 431960) ownership/install,
    /// available renderers, and Workshop item counts as JSON.
    async fn wallpaper_engine_status(&self) -> fdo::Result<String> {
        spawn_blocking(|| {
            let st = crate::wallpaper_engine::WallpaperEngine::from_env()?.status();
            serde_json::to_string(&st).map_err(|e| Error(e.to_string()))
        })
        .await
        .unwrap_or_else(|_| Err(Error("couldn't check Wallpaper Engine status".into())))
        .map_err(failed)
    }

    /// Duplicates any installed theme into a new user-editable theme.
    fn fork_theme(
        &self,
        source_id: String,
        new_name: String,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> u32 {
        self.later(emitter, move |_| {
            crate::made_themes::MadeThemes::from_env()?.fork_theme(&source_id, &new_name)
        })
    }

    /// Deletes a user theme in ~/.config/omarchy/themes/<id>.
    fn delete_user_theme(&self, id: String) -> fdo::Result<()> {
        crate::made_themes::MadeThemes::from_env()
            .and_then(|m| m.delete_user_theme(&id))
            .map_err(failed)
    }

    /// Extracts a complete Omarchy palette from an image via Matugen.
    fn extract_palette(
        &self,
        image: String,
        light: bool,
        scheme: String,
        source_index: u32,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> u32 {
        self.later(emitter, move |_| {
            crate::made_themes::MadeThemes::from_env()?.extract_palette(
                std::path::Path::new(&image),
                light,
                &scheme,
                source_index.min(3) as u8,
            )
        })
    }

    /// The themes Origami made, as JSON.
    fn made_themes(&self) -> fdo::Result<String> {
        to_json(
            &crate::made_themes::MadeThemes::from_env()
                .map_err(failed)?
                .list(),
        )
    }

    /// Downloaded pictures, as JSON.
    fn saved(&self) -> fdo::Result<String> {
        to_json(
            &crate::wallpapers::Wallpapers::from_env()
                .map_err(failed)?
                .saved(),
        )
    }

    fn forget(&self, id: String) -> fdo::Result<()> {
        crate::wallpapers::Wallpapers::from_env()
            .and_then(|w| w.forget(&id))
            .map_err(failed)
    }

    /// The username and whether a key is kept (never the key), as JSON.
    fn account(&self) -> fdo::Result<String> {
        to_json(
            &crate::wallpapers::Wallpapers::from_env()
                .map_err(failed)?
                .account_info(),
        )
    }

    /// Keeps the username and key; both empty forgets them.
    fn set_account(&self, username: String, key: String) -> fdo::Result<()> {
        crate::wallpapers::Wallpapers::from_env()
            .and_then(|w| w.set_account(&username, &key))
            .map_err(failed)
    }

    /// Lists all built-in and custom wallpaper aggregators as JSON.
    fn list_sources(&self) -> fdo::Result<String> {
        to_json(
            &crate::sources::Sources::from_env()
                .map_err(failed)?
                .list(),
        )
    }

    fn set_source_enabled(&self, id: String, enabled: bool) -> fdo::Result<()> {
        crate::sources::Sources::from_env()
            .and_then(|s| s.set_enabled(&id, enabled))
            .map_err(failed)
    }

    fn set_source_config(&self, id: String, payload_json: String) -> fdo::Result<()> {
        let v: serde_json::Value = serde_json::from_str(&payload_json)
            .map_err(|e| fdo::Error::Failed(format!("invalid source config: {e}")))?;
        crate::sources::Sources::from_env()
            .and_then(|s| s.set_config(&id, &v))
            .map_err(failed)
    }

    fn clear_source_credentials(&self, id: String) -> fdo::Result<()> {
        crate::sources::Sources::from_env()
            .and_then(|s| s.clear_credentials(&id))
            .map_err(failed)
    }

    fn add_custom_source(&self, name: String, kind: String, location: String) -> fdo::Result<String> {
        to_json(
            &crate::sources::Sources::from_env()
                .and_then(|s| s.add_custom(&name, &kind, &location))
                .map_err(failed)?,
        )
    }

    fn remove_custom_source(&self, id: String) -> fdo::Result<()> {
        crate::sources::Sources::from_env()
            .and_then(|s| s.remove_custom(&id))
            .map_err(failed)
    }

    fn test_source(&self, id: String, #[zbus(signal_emitter)] emitter: SignalEmitter<'_>) -> u32 {
        self.later(emitter, move |_| {
            Ok(crate::sources::Sources::from_env()?.test_source(&id))
        })
    }

    fn discover_search(
        &self,
        query_json: String,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> u32 {
        self.later(emitter, move |_| {
            let q: crate::sources::DiscoverQuery = serde_json::from_str(&query_json)
                .map_err(|e| crate::error::Error(format!("invalid search query: {e}")))?;
            crate::sources::Sources::from_env()?.discover(&q)
        })
    }

    fn discover_save(
        &self,
        source: String,
        id: String,
        download_url: String,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> u32 {
        self.later(emitter, move |_| {
            crate::sources::Sources::from_env()?.save_item(&source, &id, &download_url)
        })
    }

    fn discover_apply(
        &self,
        source: String,
        id: String,
        download_url: String,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> u32 {
        self.later(emitter, move |_| {
            crate::sources::Sources::from_env()?.apply_item(&source, &id, &download_url)
        })
    }

    #[zbus(signal)]
    async fn done(
        emitter: &SignalEmitter<'_>,
        token: u32,
        ok: bool,
        error: String,
        json: String,
    ) -> zbus::Result<()>;
}

pub struct ColorsService;

#[interface(name = "io.github.shaddickdev.Origami.Colors1")]
impl ColorsService {
    /// The mode, whether Matugen is there, the picture and the palette, as JSON.
    fn status(&self) -> fdo::Result<String> {
        to_json(&crate::colors::Colors::from_env().map_err(failed)?.status())
    }

    /// off, origami or everything; `got` names packages just installed for
    /// it. Returns at once; ColorsChanged says how it went.
    fn set_mode(
        &self,
        mode: String,
        got: Vec<String>,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> fdo::Result<()> {
        let mode = crate::colors::Mode::parse(&mode).map_err(failed)?;
        let emitter = emitter.into_owned();
        thread::spawn(move || {
            let done = crate::colors::Colors::from_env().and_then(|c| c.set_mode(mode, &got));
            let (ok, error) = match done {
                Ok(_) => (true, String::new()),
                Err(e) => (false, e.0),
            };
            let _ = zbus::block_on(ColorsService::colors_changed(&emitter, ok, error));
        });
        Ok(())
    }

    /// Matugen, when Origami installed it and nothing needs it now.
    async fn leftovers(&self) -> fdo::Result<Vec<String>> {
        spawn_blocking(|| Ok(crate::colors::Colors::from_env()?.leftovers()))
            .await
            .unwrap_or_else(|_| Err(Error("couldn't check leftovers".into())))
            .map_err(failed)
    }

    /// Safely removes Matugen when Origami installed it itself.
    async fn remove_matugen(&self) -> fdo::Result<bool> {
        spawn_blocking(|| crate::colors::Colors::from_env()?.remove_matugen())
            .await
            .unwrap_or_else(|_| Err(Error("couldn't remove matugen".into())))
            .map_err(failed)
    }

    /// Whether Origami itself installed Matugen (eligible for safe removal).
    fn matugen_installed_by_origami(&self) -> fdo::Result<bool> {
        Ok(crate::colors::Colors::from_env()
            .map_err(failed)?
            .installed_by_origami())
    }

    #[zbus(signal)]
    async fn colors_changed(
        emitter: &SignalEmitter<'_>,
        ok: bool,
        error: String,
    ) -> zbus::Result<()>;
}

pub struct ShellsService;

/// Shell work that takes a while (fetching and building, removing) on its
/// own thread, announced with `ShellChanged` when it's done.
fn shell_in_background(
    emitter: SignalEmitter<'_>,
    id: String,
    work: impl FnOnce(&mut Origami) -> Result<Vec<String>> + Send + 'static,
) {
    let emitter = emitter.into_owned();
    thread::spawn(move || {
        let done = Origami::open_env().and_then(|mut o| work(&mut o));
        let (ok, error, report) = match done {
            Ok(r) => (true, String::new(), r),
            Err(e) => (false, e.0, Vec::new()),
        };
        if let Err(e) = zbus::block_on(ShellsService::shell_changed(
            &emitter, id, ok, error, report,
        )) {
            eprintln!("origamid: could not send ShellChanged: {e}");
        }
    });
}

#[interface(name = "io.github.shaddickdev.Origami.Shells1")]
impl ShellsService {
    /// The shells Origami offers, as JSON.
    async fn list(&self) -> fdo::Result<String> {
        let list = modules_async(|o| Ok(o.shells())).await?;
        serde_json::to_string(&list).map_err(|e| fdo::Error::Failed(e.to_string()))
    }

    /// Fetches and builds a shell; `got` names the packages the app just
    /// installed for it. Returns at once.
    fn install(
        &self,
        id: String,
        got: Vec<String>,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) {
        let who = id.clone();
        shell_in_background(emitter, who, move |o| o.shell_install(&id, &got));
    }

    fn remove(&self, id: String, #[zbus(signal_emitter)] emitter: SignalEmitter<'_>) {
        let who = id.clone();
        shell_in_background(emitter, who, move |o| o.shell_remove(&id));
    }

    fn start(&self, id: String, #[zbus(signal_emitter)] emitter: SignalEmitter<'_>) {
        let who = id.clone();
        shell_in_background(emitter, who, move |o| o.shell_start(&id));
    }

    fn stop(&self, id: String, #[zbus(signal_emitter)] emitter: SignalEmitter<'_>) {
        let who = id.clone();
        shell_in_background(emitter, who, move |o| o.shell_stop(&id));
    }

    fn set_at_login(
        &self,
        id: String,
        on: bool,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) {
        let who = id.clone();
        shell_in_background(emitter, who, move |o| o.shell_at_login(&id, on));
    }

    /// Packages installed for a shell that nothing else needs.
    async fn leftovers(&self, id: String) -> fdo::Result<Vec<String>> {
        modules_async(move |o| Ok(o.shell_leftover_packages(&id))).await
    }

    #[zbus(signal)]
    async fn shell_changed(
        emitter: &SignalEmitter<'_>,
        id: String,
        ok: bool,
        error: String,
        report: Vec<String>,
    ) -> zbus::Result<()>;
}

pub struct ModulesService;

/// Runs blocking work on a worker thread and resolves without blocking zbus's
/// async executor thread.
fn spawn_blocking<T: Send + 'static>(
    work: impl FnOnce() -> T + Send + 'static,
) -> impl std::future::Future<Output = std::result::Result<T, ()>> {
    struct Slot<T> {
        done: Option<std::result::Result<T, ()>>,
        waker: Option<std::task::Waker>,
    }
    struct Blocking<T>(Arc<std::sync::Mutex<Slot<T>>>);
    impl<T> std::future::Future for Blocking<T> {
        type Output = std::result::Result<T, ()>;
        fn poll(
            self: std::pin::Pin<&mut Self>,
            cx: &mut std::task::Context<'_>,
        ) -> std::task::Poll<Self::Output> {
            let mut s = self.0.lock().unwrap_or_else(|e| e.into_inner());
            if let Some(v) = s.done.take() {
                std::task::Poll::Ready(v)
            } else {
                s.waker = Some(cx.waker().clone());
                std::task::Poll::Pending
            }
        }
    }
    let slot = Arc::new(std::sync::Mutex::new(Slot {
        done: None,
        waker: None,
    }));
    let out = slot.clone();
    thread::spawn(move || {
        let res = std::panic::catch_unwind(std::panic::AssertUnwindSafe(work)).map_err(|_| ());
        let waker = {
            let mut s = slot.lock().unwrap_or_else(|e| e.into_inner());
            s.done = Some(res);
            s.waker.take()
        };
        if let Some(w) = waker {
            w.wake();
        }
    });
    Blocking(out)
}

/// Runs module work on its own thread without blocking zbus's async executor:
/// starting or stopping the bar talks D-Bus itself.
async fn modules_async<T: Send + 'static>(
    work: impl FnOnce(&mut Origami) -> Result<T> + Send + 'static,
) -> fdo::Result<T> {
    spawn_blocking(move || {
        let mut o = Origami::open(Ctx::from_env()?, Session::detect())?;
        work(&mut o)
    })
    .await
    .unwrap_or_else(|_| Err(Error("module work failed".into())))
    .map_err(failed)
}

#[interface(name = "io.github.shaddickdev.Origami.Modules1")]
impl ModulesService {
    // Called without a reply after the CLI has released its module lock.
    fn quit_if_disabled(&self) {
        if Ctx::from_env().is_ok_and(|ctx| crate::session::disabled(&ctx)) {
            std::process::exit(0);
        }
    }

    async fn list(&self) -> fdo::Result<String> {
        let list = modules_async(|o| Ok(o.offered())).await?;
        serde_json::to_string(&list).map_err(|e| fdo::Error::Failed(e.to_string()))
    }

    async fn add(
        &self,
        id: String,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> fdo::Result<Vec<String>> {
        let report = modules_async(move |o| o.add(&id)).await?;
        let _ = ModulesService::modules_changed(&emitter).await;
        Ok(report)
    }

    async fn remove(
        &self,
        id: String,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> fdo::Result<Vec<String>> {
        let report = modules_async(move |o| o.remove(&id, false)).await?;
        let _ = ModulesService::modules_changed(&emitter).await;
        Ok(report)
    }

    async fn sync(
        &self,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> fdo::Result<Vec<String>> {
        let report = modules_async(|o| o.sync(None)).await?;
        if !report.is_empty() {
            let _ = ModulesService::modules_changed(&emitter).await;
        }
        Ok(report)
    }

    /// An old Omagami setup is there and hasn't been brought over yet.
    fn omagami_pending(&self) -> bool {
        crate::migrate::Migration::from_env().is_ok_and(|m| m.pending())
    }

    /// Brings Omagami's settings over (Origami's own choices win), then
    /// applies them. Returns what it did.
    async fn migrate_omagami(
        &self,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> fdo::Result<Vec<String>> {
        let mut report = spawn_blocking(|| {
            crate::migrate::Migration::from_env().and_then(|m| m.run(false))
        })
        .await
        .unwrap_or_else(|_| Err(Error("migration failed".into())))
        .map_err(failed)?;
        report.extend(modules_async(|o| o.sync(None)).await?);
        let _ = ModulesService::modules_changed(&emitter).await;
        Ok(report)
    }

    #[zbus(signal)]
    async fn modules_changed(emitter: &SignalEmitter<'_>) -> zbus::Result<()>;
}

/// Serves on the session bus, or on `address` when given (used by tests).
/// Runs until the compositor goes away.
///
/// The connection is built in `zbus::block_on`; once that returns, zbus's
/// helper thread answers method calls, and this thread watches the
/// compositor and sends `Changed`.
/// Origami Liquid against the running Hyprland, for the Glass page.
pub struct LiquidService {
    busy: Arc<std::sync::atomic::AtomicBool>,
}

#[interface(name = "io.github.shaddickdev.Origami.Liquid1")]
impl LiquidService {
    /// state ("ready", "missing", "stale", "restart" or "unknown"), the
    /// plugin, the Hyprland it was built for, running and installed, and
    /// whether it can be rebuilt here, as JSON.
    async fn status(&self) -> fdo::Result<String> {
        let rebuilding = self.busy.load(std::sync::atomic::Ordering::SeqCst);
        spawn_blocking(move || {
            let mut v = serde_json::to_value(crate::liquid::Liquid::from_env()?.status())
                .map_err(|e| Error(e.to_string()))?;
            v["rebuilding"] = rebuilding.into();
            Ok(v.to_string())
        })
        .await
        .unwrap_or_else(|_| Err(Error("couldn't check Liquid status".into())))
        .map_err(failed)
    }

    /// Rebuilds Liquid for the installed Hyprland in the background, and
    /// puts glass back on with it; LiquidChanged says how it went.
    fn rebuild(&self, #[zbus(signal_emitter)] emitter: SignalEmitter<'_>) -> fdo::Result<()> {
        use std::sync::atomic::Ordering;
        if self.busy.swap(true, Ordering::SeqCst) {
            return Err(fdo::Error::Failed("Liquid is already being rebuilt".into()));
        }
        let emitter = emitter.into_owned();
        let busy = self.busy.clone();
        thread::spawn(move || {
            struct BusyGuard(Arc<std::sync::atomic::AtomicBool>);
            impl Drop for BusyGuard {
                fn drop(&mut self) {
                    self.0.store(false, Ordering::SeqCst);
                }
            }
            let _guard = BusyGuard(busy);
            let done = crate::liquid::rebuild_and_reapply();
            drop(_guard);
            let (ok, error) = match done {
                Ok(_) => (true, String::new()),
                Err(e) => (false, e.0),
            };
            let _ = zbus::block_on(LiquidService::liquid_changed(&emitter, ok, error));
        });
        Ok(())
    }

    #[zbus(signal)]
    async fn liquid_changed(
        emitter: &SignalEmitter<'_>,
        ok: bool,
        error: String,
    ) -> zbus::Result<()>;
}

struct AppsService;

#[interface(name = "io.github.shaddickdev.Origami.Apps1")]
impl AppsService {
    async fn list(&self) -> fdo::Result<String> {
        let home = Ctx::from_env()
            .map_err(|e| fdo::Error::Failed(e.0))?
            .home;
        let items = spawn_blocking(move || crate::app_manager::list_apps(&home))
            .await
            .map_err(|_| fdo::Error::Failed("app scan cancelled".into()))?;
        serde_json::to_string(&items).map_err(|e| fdo::Error::Failed(e.to_string()))
    }

    async fn bulk_remove(
        &self,
        items_json: String,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> fdo::Result<()> {
        let requests: Vec<crate::app_manager::RemoveRequest> =
            serde_json::from_str(&items_json).map_err(|e| fdo::Error::InvalidArgs(e.to_string()))?;
        let home = Ctx::from_env()
            .map_err(|e| fdo::Error::Failed(e.0))?
            .home;
        let em = emitter.into_owned();
        thread::spawn(move || {
            let report = crate::app_manager::bulk_remove(&home, &requests);
            let detail = serde_json::to_string(&report).unwrap_or_default();
            let _ = zbus::block_on(Self::apps_removed(&em, report.ok, report.summary, detail));
        });
        Ok(())
    }

    #[zbus(signal)]
    async fn apps_removed(
        emitter: &SignalEmitter<'_>,
        ok: bool,
        summary: String,
        detail_json: String,
    ) -> zbus::Result<()>;
}

#[cfg(feature = "dev-ai")]
struct AiService {
    active: crate::ai_dev::ActiveRuns,
}

#[cfg(feature = "dev-ai")]
#[interface(name = "io.github.shaddickdev.Origami.Ai1")]
impl AiService {
    async fn models(&self) -> fdo::Result<String> {
        let list = spawn_blocking(crate::ai_dev::list_models)
            .await
            .map_err(|_| fdo::Error::Failed("model scan cancelled".into()))?;
        serde_json::to_string(&list).map_err(|e| fdo::Error::Failed(e.to_string()))
    }

    async fn context_snapshot(
        &self,
        include_desktop: bool,
        include_codebase: bool,
    ) -> fdo::Result<String> {
        let ctx = Ctx::from_env().map_err(|e| fdo::Error::Failed(e.0))?;
        let snap = spawn_blocking(move || {
            crate::ai_dev::build_context(&ctx, include_desktop, include_codebase)
        })
        .await
        .map_err(|_| fdo::Error::Failed("context build cancelled".into()))?;
        serde_json::to_string(&snap).map_err(|e| fdo::Error::Failed(e.to_string()))
    }

    async fn prompt(
        &self,
        request_json: String,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> fdo::Result<()> {
        let req: crate::ai_dev::PromptRequest = serde_json::from_str(&request_json)
            .map_err(|e| fdo::Error::InvalidArgs(e.to_string()))?;
        let ctx = Ctx::from_env().map_err(|e| fdo::Error::Failed(e.0))?;
        let active = self.active.clone();
        let em = emitter.into_owned();
        thread::spawn(move || {
            let req_id_progress = req.request_id.clone();
            let reply = crate::ai_dev::run_prompt(&ctx, &req, &active, &|line: &str| {
                let _ = zbus::block_on(Self::prompt_progress(
                    &em,
                    req_id_progress.clone(),
                    line.to_string(),
                ));
            });
            let ok = reply.ok;
            let request_id = reply.request_id.clone();
            let payload = serde_json::to_string(&reply).unwrap_or_default();
            let _ = zbus::block_on(Self::prompt_finished(&em, request_id, ok, payload));
        });
        Ok(())
    }

    async fn cancel(&self, request_id: String) -> fdo::Result<bool> {
        Ok(crate::ai_dev::cancel_prompt(&request_id, &self.active))
    }

    async fn apply_actions(&self, actions_json: String) -> fdo::Result<String> {
        let actions: Vec<crate::ai_dev::AiAction> = serde_json::from_str(&actions_json)
            .map_err(|e| fdo::Error::InvalidArgs(e.to_string()))?;
        let ctx = Ctx::from_env().map_err(|e| fdo::Error::Failed(e.0))?;
        let report = spawn_blocking(move || crate::ai_dev::apply_actions(&ctx, &actions))
            .await
            .map_err(|_| fdo::Error::Failed("action apply cancelled".into()))?;
        serde_json::to_string(&report).map_err(|e| fdo::Error::Failed(e.to_string()))
    }

    async fn apply_dev_update(&self, app_pid: i64, page: String) -> fdo::Result<String> {
        let ctx = Ctx::from_env().map_err(|e| fdo::Error::Failed(e.0))?;
        crate::ai_dev::spawn_dev_relaunch(&ctx, app_pid, &page)
            .map_err(|e| fdo::Error::Failed(e.0))
    }

    async fn check_release_update(&self) -> fdo::Result<()> {
        let ctx = Ctx::from_env().map_err(|e| fdo::Error::Failed(e.0))?;
        thread::spawn(move || {
            if let Err(e) = crate::ai_dev::check_release_update(&ctx) {
                eprintln!("Origami release update failed: {}", e.0);
            }
        });
        Ok(())
    }

    async fn github_status(&self) -> fdo::Result<String> {
        let ctx = Ctx::from_env().map_err(|e| fdo::Error::Failed(e.0))?;
        let st = spawn_blocking(move || crate::ai_dev::github_status(&ctx))
            .await
            .map_err(|_| fdo::Error::Failed("github status cancelled".into()))?;
        serde_json::to_string(&st).map_err(|e| fdo::Error::Failed(e.to_string()))
    }

    async fn github_login(&self, #[zbus(signal_emitter)] emitter: SignalEmitter<'_>) -> fdo::Result<()> {
        let ctx = Ctx::from_env().map_err(|e| fdo::Error::Failed(e.0))?;
        let em = emitter.into_owned();
        thread::spawn(move || {
            let res = crate::ai_dev::github_login(&ctx, &|code: &str, url: &str| {
                let _ = zbus::block_on(Self::github_auth_code(
                    &em,
                    code.to_string(),
                    url.to_string(),
                ));
            });
            match res {
                Ok(account) => {
                    let _ = zbus::block_on(Self::github_auth_finished(
                        &em,
                        true,
                        account,
                        String::new(),
                    ));
                }
                Err(e) => {
                    let _ = zbus::block_on(Self::github_auth_finished(
                        &em,
                        false,
                        String::new(),
                        e.0,
                    ));
                }
            }
        });
        Ok(())
    }

    async fn github_logout(&self) -> fdo::Result<String> {
        let ctx = Ctx::from_env().map_err(|e| fdo::Error::Failed(e.0))?;
        spawn_blocking(move || crate::ai_dev::github_logout(&ctx))
            .await
            .map_err(|_| fdo::Error::Failed("github logout cancelled".into()))?
            .map_err(|e| fdo::Error::Failed(e.0))?;
        Ok("logged_out".into())
    }

    async fn push_main(
        &self,
        commit_hint: String,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> fdo::Result<()> {
        let ctx = Ctx::from_env().map_err(|e| fdo::Error::Failed(e.0))?;
        let em = emitter.into_owned();
        thread::spawn(move || {
            let report = crate::ai_dev::push_origami_main(&ctx, &commit_hint, &|line: &str| {
                let _ = zbus::block_on(Self::github_push_progress(&em, line.to_string()));
            });
            let _ = zbus::block_on(Self::github_push_finished(
                &em,
                report.ok,
                report.commit,
                report.summary,
                report.error,
            ));
        });
        Ok(())
    }

    #[zbus(signal)]
    async fn prompt_progress(
        emitter: &SignalEmitter<'_>,
        request_id: String,
        line: String,
    ) -> zbus::Result<()>;

    #[zbus(signal)]
    async fn prompt_finished(
        emitter: &SignalEmitter<'_>,
        request_id: String,
        ok: bool,
        reply_json: String,
    ) -> zbus::Result<()>;

    #[zbus(signal)]
    async fn github_auth_code(
        emitter: &SignalEmitter<'_>,
        code: String,
        url: String,
    ) -> zbus::Result<()>;

    #[zbus(signal)]
    async fn github_auth_finished(
        emitter: &SignalEmitter<'_>,
        ok: bool,
        account: String,
        error: String,
    ) -> zbus::Result<()>;

    #[zbus(signal)]
    async fn github_push_progress(
        emitter: &SignalEmitter<'_>,
        line: String,
    ) -> zbus::Result<()>;

    #[zbus(signal)]
    async fn github_push_finished(
        emitter: &SignalEmitter<'_>,
        ok: bool,
        commit: String,
        summary: String,
        error: String,
    ) -> zbus::Result<()>;
}

struct UpdatesService {
    active_notify_id: Arc<Mutex<u32>>,
}

#[interface(name = "io.github.shaddickdev.Origami.Updates1")]
impl UpdatesService {
    async fn status(&self) -> fdo::Result<String> {
        let u = crate::updater::Updater::from_env().map_err(|e| fdo::Error::Failed(e.0))?;
        serde_json::to_string(&u.status()).map_err(|e| fdo::Error::Failed(e.to_string()))
    }

    async fn check(
        &self,
        notify: bool,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> fdo::Result<String> {
        let u = crate::updater::Updater::from_env().map_err(|e| fdo::Error::Failed(e.0))?;
        let status = u.check().map_err(|e| fdo::Error::Failed(e.0))?;
        if notify
            && status.available
            && crate::updater::notify_once_async(&status, &self.active_notify_id)
                .await
                .is_ok()
        {
            let _ = u.mark_notified(&status.latest_commit);
        }
        let json = serde_json::to_string(&status).map_err(|e| fdo::Error::Failed(e.to_string()))?;
        let _ = Self::updates_changed(&emitter, json.clone()).await;
        Ok(json)
    }

    async fn apply(&self) -> fdo::Result<String> {
        let u = crate::updater::Updater::from_env().map_err(|e| fdo::Error::Failed(e.0))?;
        u.spawn_apply(true).map_err(|e| fdo::Error::Failed(e.0))
    }

    #[zbus(signal)]
    async fn updates_changed(
        emitter: &SignalEmitter<'_>,
        status_json: String,
    ) -> zbus::Result<()>;
}

pub fn serve(backend: Arc<dyn Backend>, desktop: Desktop, address: Option<&str>) -> Result<()> {
    let dbus = |e: zbus::Error| Error(format!("D-Bus: {e}"));
    let service = CompositorService {
        backend: backend.clone(),
    };
    let liquid_busy = Arc::new(std::sync::atomic::AtomicBool::new(false));
    let liquid_served = liquid_busy.clone();
    let update_notify_id = Arc::new(Mutex::new(0u32));
    let update_served_id = update_notify_id.clone();
    let builder = match address {
        Some(a) => connection::Builder::address(a),
        None => connection::Builder::session(),
    };
    let conn = zbus::block_on(async move {
        let builder = builder
            .serve_at(PATH, service)
            .serve_at(PATH, DesktopService { desktop })
            .serve_at(PATH, ModulesService)
            .serve_at(PATH, ShellsService)
            .serve_at(PATH, WallpapersService::default())
            .serve_at(PATH, ColorsService)
            .serve_at(
                PATH,
                LiquidService {
                    busy: liquid_served,
                },
            )
            .serve_at(
                PATH,
                UpdatesService {
                    active_notify_id: update_served_id,
                },
            )
            .serve_at(PATH, AppsService);
        #[cfg(feature = "dev-ai")]
        let builder = builder.serve_at(
            PATH,
            AiService {
                active: Arc::new(Mutex::new(std::collections::HashMap::new())),
            },
        );
        let conn = builder
            .build()
            .await?;
        // Never wait in the queue for the name: a second origamid exits.
        let reply = conn
            .request_name_with_flags(BUS_NAME, RequestNameFlags::DO_NOT_QUEUE)
            .await?;
        Ok::<_, zbus::Error>((conn, reply))
    })
    .map_err(|e| match e {
        zbus::Error::NameTaken => Error("another origamid is already running".into()),
        e => dbus(e),
    })
    .and_then(|(conn, reply)| match reply {
        RequestNameReply::PrimaryOwner | RequestNameReply::AlreadyOwner => Ok(conn),
        _ => Err(Error("another origamid is already running".into())),
    })?;
    let emitter = SignalEmitter::new(&conn, PATH).map_err(dbus)?.into_owned();
    // Wallpaper colours follow the wallpaper while origamid runs, and
    // `origami.apps` in Matugen mode follows wallpaper & theme changes live.
    if let Ok(ctx) = Ctx::from_env() {
        let colors = emitter.clone();
        thread::spawn(move || {
            let home = ctx.home.clone();
            let settings_path = ctx.config.join("settings.json");
            crate::colors::follow_with_hook(
                &home,
                &crate::colors::Colors::from_env,
                &|| {
                    let _ =
                        zbus::block_on(ColorsService::colors_changed(&colors, true, String::new()));
                },
                &|| {
                    let settings = std::fs::read(&settings_path)
                        .ok()
                        .and_then(|b| serde_json::from_slice::<serde_json::Value>(&b).ok())
                        .and_then(|v| v.as_object().cloned())
                        .unwrap_or_default();
                    if crate::apps::scheme(&settings) == "matugen" {
                        if let Ok(mut o) = crate::Origami::open_env() {
                            let _ = o.reapply("origami.apps");
                        }
                    }
                },
            )
        });
    }
    // The slideshow and the day and night themes.
    if let Ok(ctx) = Ctx::from_env() {
        let d = Desktop::from_env();
        thread::spawn(move || crate::extras::run(ctx, d));
    }
    // Sync enabled modules (e.g., origami.bar after a revision upgrade) in the background on startup.
    if address.is_none() {
        let sync_emitter = emitter.clone();
        thread::spawn(move || {
            if let Ok(mut o) = crate::Origami::open_env() {
                if let Ok(report) = o.sync(Some("origami.bar")) {
                    if !report.is_empty() {
                        let _ = zbus::block_on(ModulesService::modules_changed(&sync_emitter));
                    }
                }
            }
        });
    }
    // Watch GitHub pushes and post an interactive "Update now" notification.
    if address.is_none() {
        if let Ok(ctx) = Ctx::from_env() {
            #[cfg(feature = "dev-ai")]
            crate::ai_dev::watch_release_updates(ctx.clone());
            let updates = emitter.clone();
            let active_id = update_notify_id.clone();
            thread::spawn(move || {
                crate::updater::run_watcher(ctx, active_id, move |status| {
                    if let Ok(json) = serde_json::to_string(status) {
                        let _ = zbus::block_on(UpdatesService::updates_changed(&updates, json));
                    }
                });
            });
        }
    }
    // Without Omarchy, a new Hyprland session starts without Origami's
    // glass and frames: give them to it.
    if compositor::detect() == compositor::Compositor::Hyprland && !crate::host::detect().omarchy {
        if let Ok(ctx) = Ctx::from_env() {
            crate::hypr::feed(&ctx);
        }
    }
    // Hyprland updated since Liquid was built, and glass wants it: rebuild.
    {
        let liquid = emitter.clone();
        let busy = liquid_busy.clone();
        thread::spawn(move || {
            use std::sync::atomic::Ordering;
            if busy.swap(true, Ordering::SeqCst) {
                return;
            }
            struct BusyGuard(Arc<std::sync::atomic::AtomicBool>);
            impl Drop for BusyGuard {
                fn drop(&mut self) {
                    self.0.store(false, Ordering::SeqCst);
                }
            }
            let _guard = BusyGuard(busy);
            let healed = crate::liquid::heal();
            drop(_guard);
            if let Some(done) = healed {
                let (ok, error) = match done {
                    Ok(_) => (true, String::new()),
                    Err(e) => (false, e.0),
                };
                if !ok {
                    eprintln!("origamid: rebuilding Origami Liquid: {error}");
                }
                let _ = zbus::block_on(LiquidService::liquid_changed(&liquid, ok, error));
            }
        });
    }
    let result = watch(backend.as_ref(), &emitter);
    drop(conn);
    result
}

/// Forwards compositor events as `Changed` signals. Reconnects if the event
/// stream drops, and gives up when the compositor stays gone.
fn watch(backend: &dyn Backend, emitter: &SignalEmitter<'static>) -> Result<()> {
    let mut failures = 0;
    loop {
        let started = Instant::now();
        let err = match backend.watch(&mut |topics: &[Topic]| {
            // Without Omarchy, Origami's glass and frames live only in the
            // running Hyprland: a config reload drops them, so they go back.
            if backend.kind() == compositor::Compositor::Hyprland
                && topics.contains(&Topic::Config)
                && !crate::host::detect().omarchy
            {
                if let Ok(ctx) = Ctx::from_env() {
                    crate::hypr::feed(&ctx);
                }
            }
            let names: Vec<String> = topics.iter().map(|t| t.as_str().to_string()).collect();
            if let Err(e) = zbus::block_on(CompositorService::changed(emitter, names)) {
                eprintln!("origamid: could not send Changed: {e}");
            }
        }) {
            Ok(()) => return Ok(()),
            Err(e) => e,
        };
        failures = if started.elapsed() > Duration::from_secs(10) {
            1
        } else {
            failures + 1
        };
        if failures > 5 {
            return Err(Error(format!("the compositor went away: {err}")));
        }
        eprintln!("origamid: {err}; reconnecting");
        thread::sleep(Duration::from_millis(500));
    }
}

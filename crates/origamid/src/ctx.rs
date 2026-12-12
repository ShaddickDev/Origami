//! Where Origami keeps its own things, and how module targets are resolved.

use std::env;
use std::path::{Component, Path, PathBuf};

use crate::error::{fail, Error, Result};

#[derive(Debug, Clone)]
pub struct Ctx {
    pub home: PathBuf,
    /// The change log, the registry and saved originals.
    pub state: PathBuf,
    /// Installed modules.
    pub data: PathBuf,
    pub cache: PathBuf,
    /// The app's own settings.
    pub config: PathBuf,
}

impl Ctx {
    pub fn for_home(home: impl Into<PathBuf>) -> Ctx {
        let home = home.into();
        Ctx {
            state: home.join(".local/state/origami"),
            data: home.join(".local/share/origami"),
            cache: home.join(".cache/origami"),
            config: home.join(".config/origami"),
            home,
        }
    }

    pub fn from_env() -> Result<Ctx> {
        let home = env::var_os("HOME")
            .filter(|h| !h.is_empty())
            .map(PathBuf::from)
            .filter(|h| h.is_absolute())
            .ok_or_else(|| Error("HOME is not set".into()))?;
        let mut ctx = Ctx::for_home(home);
        let xdg = |var: &str| {
            env::var_os(var)
                .map(PathBuf::from)
                .filter(|p| p.is_absolute())
        };
        if let Some(p) = xdg("XDG_STATE_HOME") {
            ctx.state = p.join("origami");
        }
        if let Some(p) = xdg("XDG_DATA_HOME") {
            ctx.data = p.join("origami");
        }
        if let Some(p) = xdg("XDG_CACHE_HOME") {
            ctx.cache = p.join("origami");
        }
        if let Some(p) = xdg("XDG_CONFIG_HOME") {
            ctx.config = p.join("origami");
        }
        Ok(ctx)
    }

    /// Resolves a module target such as `~/.config/omarchy/shell.json`.
    /// Targets stay inside the home folder and outside Origami's own folders.
    /// System files need admin rights and come in a later wave.
    pub fn expand(&self, target: &str) -> Result<PathBuf> {
        let Some(rest) = target.strip_prefix("~/") else {
            return fail(format!("{target}: targets must start with ~/"));
        };
        let rel = Path::new(rest);
        if rest.is_empty() || !rel.components().all(|c| matches!(c, Component::Normal(_))) {
            return fail(format!("{target}: not a plain path inside the home folder"));
        }
        let full = self.home.join(rel);
        if self.is_own(&full) {
            return fail(format!("{target}: inside Origami's own folders"));
        }
        Ok(full)
    }

    pub fn is_own(&self, path: &Path) -> bool {
        [&self.state, &self.data, &self.cache, &self.config]
            .iter()
            .any(|d| path.starts_with(d))
    }

    /// `/home/x/.config/a` → `~/.config/a`, for reports.
    pub fn show(&self, path: &Path) -> String {
        match path.strip_prefix(&self.home) {
            Ok(rel) => format!("~/{}", rel.display()),
            Err(_) => path.display().to_string(),
        }
    }
}

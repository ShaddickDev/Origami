//! Modules: every Origami feature is one. A module is a folder with a
//! `module.toml` that declares what it changes. Turning a module on applies
//! its changes through the change log; turning it off or removing it undoes
//! exactly those changes.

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
}

/// Puts a file from the module folder at `target`.
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct FileAction {
    pub source: String,
    pub target: String,
    #[serde(default)]
    pub mode: Option<u32>,
}

/// Sets one setting in a JSON file, such as Omarchy's shell.json.
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct JsonAction {
    pub file: String,
    pub pointer: String,
    pub value: Value,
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
        for j in &self.json {
            ctx.expand(&j.file)?;
            if !j.pointer.starts_with('/') {
                return fail(format!(
                    "{}: {:?} must be a JSON pointer such as /bar/id",
                    self.id, j.pointer
                ));
            }
        }
        Ok(())
    }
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
                h == "any" || (h == "omarchy" && self.omarchy) || *h == self.compositor.to_string()
            })
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Installed {
    pub id: String,
    pub name: String,
    pub version: String,
    pub enabled: bool,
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
    ctx: Ctx,
    session: Session,
    store: Store,
    reg: Registry,
    _lock: Option<File>,
}

impl Origami {
    pub fn open(ctx: Ctx, session: Session) -> Result<Origami> {
        let file = ctx.state.join("modules.json");
        let reg = match fsx::read_opt(&file)? {
            Some((bytes, _)) => serde_json::from_slice(&bytes)?,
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
    fn begin(&mut self) -> Result<()> {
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
        if let Err(e) = self.apply(&m, &dir, &mut report) {
            let _ = self.store.undo_module(id, false);
            return fail(format!(
                "{id} could not be turned on, and nothing was changed: {e}"
            ));
        }
        self.reg.modules[i].enabled = true;
        self.save_reg()?;
        Ok(report)
    }

    fn apply(&mut self, m: &Manifest, dir: &Path, report: &mut Vec<String>) -> Result<()> {
        for f in &m.files {
            let target = self.ctx.expand(&f.target)?;
            let src = dir.join(&f.source);
            let bytes = fs::read(&src).at(&src)?;
            self.store
                .write_file(&m.id, &target, &bytes, f.mode.unwrap_or(0o644))?;
            report.push(format!("wrote {}", self.ctx.show(&target)));
        }
        for j in &m.json {
            let file = self.ctx.expand(&j.file)?;
            self.store
                .json_set(&m.id, &file, &j.pointer, j.value.clone())?;
            report.push(format!("set {} in {}", j.pointer, self.ctx.show(&file)));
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
        let report = self.store.undo_module(id, false)?;
        self.reg.modules[i].enabled = false;
        self.save_reg()?;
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
    pub fn uninstall(mut self, dry_run: bool) -> Result<Vec<String>> {
        let own = [
            self.ctx.state.clone(),
            self.ctx.data.clone(),
            self.ctx.cache.clone(),
            self.ctx.config.clone(),
        ];
        if dry_run {
            let mut lines = self.store.undo_all(true)?;
            for d in own.iter().filter(|d| d.exists()) {
                lines.push(format!("delete {}", self.ctx.show(d)));
            }
            return Ok(lines);
        }
        if !own.iter().any(|d| d.exists()) {
            return Ok(vec!["Origami is not installed; nothing to remove".into()]);
        }
        self.begin()?;
        let mut report = Vec::new();
        let ids: Vec<String> = self
            .reg
            .modules
            .iter()
            .rev()
            .map(|m| m.id.clone())
            .collect();
        for id in ids {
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

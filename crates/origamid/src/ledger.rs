//! The change log. Every change Origami makes outside its own folders goes
//! through here, and undoing the log puts the system back as it was.
//!
//! - Before a path is first touched, its original bytes and permissions are
//!   saved (or the fact that it did not exist, and which folders were missing).
//! - Each change is written to the log *before* it is made, so a crash never
//!   leaves an unrecorded change.
//! - Whole files are restored from the copy taken just before each write.
//! - JSON settings are undone key by key, so the user's own later changes to
//!   other keys are kept. When the last Origami change to a file is undone and
//!   the content matches the original, the original bytes are written back, so
//!   formatting is restored exactly.

use std::collections::BTreeMap;
use std::fs;
use std::path::{Path, PathBuf};

use serde::{Deserialize, Serialize};
use serde_json::Value;

use crate::ctx::Ctx;
use crate::error::{fail, At, Result};
use crate::{fsx, jsonptr};

#[derive(Debug, Default, Serialize, Deserialize)]
pub struct Ledger {
    #[serde(default)]
    next_id: u64,
    #[serde(default)]
    pub entries: Vec<Entry>,
    /// Keyed by path: the state of each touched path before Origami.
    #[serde(default)]
    pub originals: BTreeMap<String, Original>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Original {
    /// None when the path did not exist.
    pub saved: Option<Saved>,
    /// Folders Origami had to create for it, outermost first.
    #[serde(default)]
    pub created_dirs: Vec<PathBuf>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Saved {
    pub blob: String,
    pub mode: u32,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Entry {
    pub id: u64,
    pub module: String,
    #[serde(flatten)]
    pub change: Change,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(tag = "kind", rename_all = "snake_case")]
pub enum Change {
    WriteFile {
        path: PathBuf,
        before: Option<Saved>,
        /// Fingerprint of what Origami wrote, to notice later edits.
        wrote: String,
    },
    JsonSet {
        path: PathBuf,
        pointer: String,
        value: Value,
        previous: Option<Value>,
        #[serde(default)]
        created: Vec<String>,
    },
    /// A block of text between Origami's markers, in a file the user also
    /// edits. Undoing takes out only the block.
    Block {
        path: PathBuf,
        name: String,
        text: String,
    },
}

/// The lines around a block: comments in the file's own language, since a
/// `#` line in a CSS or KDL file would break the parser.
fn markers(name: &str, path: &Path) -> (String, String) {
    let about = format!("origami: {name} (Origami removes this block when it's turned off)");
    match path.extension().and_then(|e| e.to_str()) {
        Some("css") => (
            format!("/* >>> {about} */\n"),
            format!("/* <<< origami: {name} */\n"),
        ),
        Some("kdl") => (
            format!("// >>> {about}\n"),
            format!("// <<< origami: {name}\n"),
        ),
        Some("lua") => (
            format!("-- >>> {about}\n"),
            format!("-- <<< origami: {name}\n"),
        ),
        _ => (
            format!("# >>> {about}\n"),
            format!("# <<< origami: {name}\n"),
        ),
    }
}

/// `text` without the named block, and whether it had one.
pub fn strip_block(text: &str, name: &str, path: &Path) -> (String, bool) {
    let (start, end) = markers(name, path);
    let Some(a) = text.find(&start) else {
        return (text.to_string(), false);
    };
    let end_no_nl = end.trim_end_matches('\n');
    let b = if let Some(len) = text[a..].find(&end) {
        a + len + end.len()
    } else if let Some(len) = text[a..].find(end_no_nl) {
        let after = a + len + end_no_nl.len();
        if after == text.len() {
            after
        } else {
            return (text.to_string(), false);
        }
    } else {
        return (text.to_string(), false);
    };
    let mut head = text[..a].to_string();
    // The blank line Origami put before the block goes with it.
    if head.ends_with("\n\n") {
        head.pop();
    }
    (head + &text[b..], true)
}

/// `text` with the named block put at the end (or right before `anchor`, when
/// given and present), replacing an older one.
pub fn put_block(text: &str, name: &str, block: &str, path: &Path) -> String {
    put_block_before(text, name, block, path, None)
}

pub fn put_block_before(
    text: &str,
    name: &str,
    block: &str,
    path: &Path,
    before: Option<&str>,
) -> String {
    let (mut out, _) = strip_block(text, name, path);
    let (start, end) = markers(name, path);
    let mut rendered = String::new();
    rendered.push_str(&start);
    rendered.push_str(block);
    if !block.ends_with('\n') {
        rendered.push('\n');
    }
    rendered.push_str(&end);
    if let Some(anchor) = before.filter(|a| !a.is_empty()) {
        if let Some(pos) = out.find(anchor) {
            let line_start = out[..pos].rfind('\n').map(|i| i + 1).unwrap_or(0);
            let mut result = String::with_capacity(out.len() + rendered.len() + 2);
            result.push_str(&out[..line_start]);
            if !result.is_empty() {
                result.push('\n');
            }
            result.push_str(&rendered);
            result.push_str(&out[line_start..]);
            return result;
        }
    }
    if !out.is_empty() {
        if !out.ends_with('\n') {
            out.push('\n');
        }
        out.push('\n');
    }
    out.push_str(&rendered);
    out
}

impl Change {
    pub fn path(&self) -> &Path {
        match self {
            Change::WriteFile { path, .. }
            | Change::JsonSet { path, .. }
            | Change::Block { path, .. } => path,
        }
    }

    /// Whether undoing `self` would trample `later`, a change made after it.
    fn clashes_with(&self, later: &Change) -> bool {
        if self.path() != later.path() {
            return false;
        }
        match (self, later) {
            (Change::JsonSet { pointer: a, .. }, Change::JsonSet { pointer: b, .. }) => {
                a == b || a.starts_with(&format!("{b}/")) || b.starts_with(&format!("{a}/"))
            }
            (Change::Block { name: a, .. }, Change::Block { name: b, .. }) => a == b,
            _ => true,
        }
    }
}

pub struct Store {
    ctx: Ctx,
    pub ledger: Ledger,
}

fn key(path: &Path) -> String {
    path.to_string_lossy().into_owned()
}

fn same_json(a: &[u8], b: &[u8]) -> bool {
    match (
        serde_json::from_slice::<Value>(a),
        serde_json::from_slice::<Value>(b),
    ) {
        (Ok(x), Ok(y)) => x == y,
        _ => false,
    }
}

/// The JSON in `path` and its permissions; an empty object when it is missing.
fn read_json(path: &Path) -> Result<Option<(Value, u32)>> {
    match fsx::read_opt(path)? {
        None => Ok(None),
        Some((bytes, mode)) => match serde_json::from_slice(&bytes) {
            Ok(doc) => Ok(Some((doc, mode))),
            Err(e) => fail(format!(
                "{} is not valid JSON ({e}); Origami won't change it",
                path.display()
            )),
        },
    }
}

fn write_json(path: &Path, doc: &Value, mode: u32) -> Result<()> {
    let mut bytes = serde_json::to_vec_pretty(doc)?;
    bytes.push(b'\n');
    if let Some(parent) = path.parent() {
        fs::create_dir_all(parent).at(parent)?;
    }
    fsx::write_atomic(path, &bytes, mode)
}

impl Store {
    pub fn open(ctx: &Ctx) -> Result<Store> {
        let file = ctx.state.join("ledger.json");
        let ledger = match fsx::read_opt(&file)? {
            Some((bytes, _)) if bytes.iter().all(|b| b.is_ascii_whitespace()) => Ledger::default(),
            Some((bytes, _)) => serde_json::from_slice(&bytes).at(&file)?,
            None => Ledger::default(),
        };
        Ok(Store {
            ctx: ctx.clone(),
            ledger,
        })
    }

    pub fn is_empty(&self) -> bool {
        self.ledger.entries.is_empty() && self.ledger.originals.is_empty()
    }

    fn save(&self) -> Result<()> {
        fs::create_dir_all(&self.ctx.state).at(&self.ctx.state)?;
        let bytes = serde_json::to_vec_pretty(&self.ledger)?;
        fsx::write_atomic(&self.ctx.state.join("ledger.json"), &bytes, 0o600)
    }

    fn blobs(&self) -> PathBuf {
        self.ctx.state.join("originals")
    }

    fn next_id(&mut self) -> u64 {
        self.ledger.next_id += 1;
        self.ledger.next_id
    }

    fn put_blob(&mut self, bytes: &[u8], mode: u32) -> Result<Saved> {
        let id = format!("{}", self.next_id());
        let dir = self.blobs();
        fs::create_dir_all(&dir).at(&dir)?;
        fsx::write_atomic(&dir.join(&id), bytes, 0o600)?;
        Ok(Saved { blob: id, mode })
    }

    fn get_blob(&self, saved: &Saved) -> Result<Vec<u8>> {
        let path = self.blobs().join(&saved.blob);
        fs::read(&path).at(&path)
    }

    fn drop_blob(&self, saved: &Saved) {
        let _ = fs::remove_file(self.blobs().join(&saved.blob));
    }

    fn snapshot(&mut self, path: &Path) -> Result<Option<Saved>> {
        match fsx::read_opt(path)? {
            Some((bytes, mode)) => Ok(Some(self.put_blob(&bytes, mode)?)),
            None => Ok(None),
        }
    }

    /// Saves the original of `path` the first time Origami touches it.
    fn record_original(&mut self, path: &Path) -> Result<()> {
        if fsx::is_symlink(path) {
            return fail(format!(
                "{} is a link; Origami does not write through links",
                self.ctx.show(path)
            ));
        }
        if self.ledger.originals.contains_key(&key(path)) {
            return Ok(());
        }
        let original = match self.snapshot(path)? {
            Some(saved) => Original {
                saved: Some(saved),
                created_dirs: Vec::new(),
            },
            None => {
                // Folders above it that another of Origami's files created
                // are this one's to tidy too: whichever goes last removes
                // them, not the first.
                let mut created_dirs = fsx::missing_dirs(path, &self.ctx.home);
                for other in self.ledger.originals.values() {
                    for d in &other.created_dirs {
                        if path.starts_with(d) && !created_dirs.contains(d) {
                            created_dirs.push(d.clone());
                        }
                    }
                }
                // Outermost first, as missing_dirs has them: removal runs
                // innermost first.
                created_dirs.sort_by_key(|d| d.components().count());
                Original {
                    saved: None,
                    created_dirs,
                }
            }
        };
        self.ledger.originals.insert(key(path), original);
        Ok(())
    }

    fn push(&mut self, module: &str, change: Change) -> Result<u64> {
        let id = self.next_id();
        self.ledger.entries.push(Entry {
            id,
            module: module.to_string(),
            change,
        });
        self.save()?;
        Ok(id)
    }

    /// Highest ledger entry id belonging to `module`, if any.
    pub fn latest_entry_id(&self, module: &str) -> u64 {
        self.ledger
            .entries
            .iter()
            .filter(|e| e.module == module)
            .map(|e| e.id)
            .max()
            .unwrap_or(0)
    }

    /// Removes an entry whose atomic write never succeeded, without touching
    /// the target file (which was never modified).
    fn discard_entry(&mut self, id: u64) {
        let Some(idx) = self.ledger.entries.iter().position(|e| e.id == id) else {
            return;
        };
        let entry = self.ledger.entries.remove(idx);
        if let Change::WriteFile {
            before: Some(saved),
            ..
        } = &entry.change
        {
            self.drop_blob(saved);
        }
        let path = entry.change.path();
        if !self.ledger.entries.iter().any(|e| e.change.path() == path) {
            if let Some(orig) = self.ledger.originals.remove(&key(path)) {
                if let Some(saved) = &orig.saved {
                    self.drop_blob(saved);
                }
            }
        }
        let _ = self.save();
    }

    /// Replaces a whole file.
    pub fn write_file(&mut self, module: &str, path: &Path, bytes: &[u8], mode: u32) -> Result<()> {
        self.record_original(path)?;
        let before = self.snapshot(path)?;
        let id = self.push(
            module,
            Change::WriteFile {
                path: path.into(),
                before,
                wrote: fsx::fingerprint(bytes),
            },
        )?;
        let made = (|| {
            if let Some(parent) = path.parent() {
                fs::create_dir_all(parent).at(parent)?;
            }
            fsx::write_atomic(path, bytes, mode)
        })();
        if let Err(e) = made {
            self.discard_entry(id);
            return Err(e);
        }
        Ok(())
    }

    /// Updates a file already managed by `module` atomically in-place without
    /// deleting it first or losing the pre-Origami original snapshot. Returns
    /// `Ok(true)` when updated in-place, or `Ok(false)` when no safe in-place
    /// entry exists (caller should fall back to undo + apply).
    pub fn write_file_in_place(
        &mut self,
        module: &str,
        path: &Path,
        bytes: &[u8],
        mode: u32,
    ) -> Result<bool> {
        if fsx::is_symlink(path) {
            return Ok(false);
        }
        let Some(idx) = self.ledger.entries.iter().rposition(|e| {
            e.module == module && matches!(&e.change, Change::WriteFile { path: p, .. } if p == path)
        }) else {
            return Ok(false);
        };
        let change = self.ledger.entries[idx].change.clone();
        if self.ledger.entries[idx + 1..]
            .iter()
            .any(|later| change.clashes_with(&later.change))
        {
            return Ok(false);
        }
        if let Some(parent) = path.parent() {
            fs::create_dir_all(parent).at(parent)?;
        }
        fsx::write_atomic(path, bytes, mode)?;
        if let Change::WriteFile { wrote, .. } = &mut self.ledger.entries[idx].change {
            *wrote = fsx::fingerprint(bytes);
        }
        self.save()?;
        Ok(true)
    }

    /// Updates one JSON key already managed by `module` atomically in-place
    /// without reverting to the pre-Origami value first. Preserves `previous`,
    /// `created`, and `originals` so uninstall still restores the exact prior
    /// state.
    pub fn json_update_in_place(
        &mut self,
        module: &str,
        path: &Path,
        pointer: &str,
        value: Value,
    ) -> Result<bool> {
        if fsx::is_symlink(path) {
            return Ok(false);
        }
        let Some(idx) = self.ledger.entries.iter().rposition(|e| {
            e.module == module
                && matches!(&e.change, Change::JsonSet { path: p, pointer: ptr, .. } if p == path && ptr == pointer)
        }) else {
            return Ok(false);
        };
        let change = self.ledger.entries[idx].change.clone();
        if self.ledger.entries[idx + 1..]
            .iter()
            .any(|later| change.clashes_with(&later.change))
        {
            return Ok(false);
        }
        let (mut doc, mode) =
            read_json(path)?.unwrap_or((Value::Object(Default::default()), 0o644));
        jsonptr::set(&mut doc, pointer, value.clone())?;
        write_json(path, &doc, mode)?;
        if let Change::JsonSet { value: v, .. } = &mut self.ledger.entries[idx].change {
            *v = value;
        }
        self.save()?;
        Ok(true)
    }

    /// Sets one key in a JSON file, creating the file if needed.
    pub fn json_set(
        &mut self,
        module: &str,
        path: &Path,
        pointer: &str,
        value: Value,
    ) -> Result<()> {
        if fsx::is_symlink(path) {
            return fail(format!(
                "{} is a link; Origami does not write through links",
                self.ctx.show(path)
            ));
        }
        let (mut doc, mode) =
            read_json(path)?.unwrap_or((Value::Object(Default::default()), 0o644));
        let previous = doc.pointer(pointer).cloned();
        let created = jsonptr::set(&mut doc, pointer, value.clone())?;
        self.record_original(path)?;
        let id = self.push(
            module,
            Change::JsonSet {
                path: path.into(),
                pointer: pointer.into(),
                value,
                previous,
                created,
            },
        )?;
        if let Err(e) = write_json(path, &doc, mode) {
            self.discard_entry(id);
            return Err(e);
        }
        Ok(())
    }

    /// Puts a named block of text at the end of a file (or before `before`,
    /// when given and present), between Origami's markers, creating the file if
    /// needed.
    pub fn block_set(&mut self, module: &str, path: &Path, name: &str, text: &str) -> Result<()> {
        self.block_set_before(module, path, name, text, None)
    }

    pub fn block_set_before(
        &mut self,
        module: &str,
        path: &Path,
        name: &str,
        text: &str,
        before: Option<&str>,
    ) -> Result<()> {
        if fsx::is_symlink(path) {
            return fail(format!(
                "{} is a link; Origami does not write through links",
                self.ctx.show(path)
            ));
        }
        let (now, mode) = match fsx::read_opt(path)? {
            Some((bytes, mode)) => match String::from_utf8(bytes) {
                Ok(s) => (s, mode),
                Err(_) => return fail(format!("{} isn't text", self.ctx.show(path))),
            },
            None => (String::new(), 0o644),
        };
        self.record_original(path)?;
        let id = self.push(
            module,
            Change::Block {
                path: path.into(),
                name: name.into(),
                text: text.into(),
            },
        )?;
        let made = (|| {
            if let Some(parent) = path.parent() {
                fs::create_dir_all(parent).at(parent)?;
            }
            fsx::write_atomic(
                path,
                put_block_before(&now, name, text, path, before).as_bytes(),
                mode,
            )
        })();
        if let Err(e) = made {
            self.discard_entry(id);
            return Err(e);
        }
        Ok(())
    }

    /// One line describing what undoing `entry` will do.
    pub fn describe(&self, entry: &Entry) -> String {
        match &entry.change {
            Change::WriteFile {
                path,
                before: Some(_),
                ..
            } => format!("restore {}", self.ctx.show(path)),
            Change::WriteFile {
                path, before: None, ..
            } => format!("delete {}", self.ctx.show(path)),
            Change::JsonSet {
                path,
                pointer,
                previous: Some(_),
                ..
            } => {
                format!("put back {pointer} in {}", self.ctx.show(path))
            }
            Change::JsonSet {
                path,
                pointer,
                previous: None,
                ..
            } => {
                format!("remove {pointer} from {}", self.ctx.show(path))
            }
            Change::Block { path, name, .. } => {
                format!("take Origami's {name} block out of {}", self.ctx.show(path))
            }
        }
    }

    fn undo_entry(&mut self, id: u64, report: &mut Vec<String>) -> Result<()> {
        let Some(idx) = self.ledger.entries.iter().position(|e| e.id == id) else {
            return Ok(());
        };
        let entry = self.ledger.entries[idx].clone();
        let show = |p: &Path| self.ctx.show(p);
        match &entry.change {
            Change::WriteFile {
                path,
                before,
                wrote,
            } => {
                if let Some((now, _)) = fsx::read_opt(path)? {
                    if fsx::fingerprint(&now) != *wrote {
                        report.push(format!(
                            "note: {} was edited after Origami wrote it",
                            show(path)
                        ));
                    }
                }
                match before {
                    Some(saved) => {
                        let bytes = self.get_blob(saved)?;
                        if let Some(parent) = path.parent() {
                            fs::create_dir_all(parent).at(parent)?;
                        }
                        fsx::write_atomic(path, &bytes, saved.mode)?;
                        report.push(format!("restored {}", show(path)));
                    }
                    None => {
                        if fsx::remove_file_opt(path)? {
                            report.push(format!("deleted {}", show(path)));
                        }
                    }
                }
            }
            Change::JsonSet {
                path,
                pointer,
                value,
                previous,
                created,
            } => match read_json(path)? {
                None => report.push(format!("note: {} was already gone", show(path))),
                Some((mut doc, mode)) => {
                    if doc.pointer(pointer) != Some(value) {
                        report.push(format!(
                            "note: {pointer} in {} was changed after Origami set it",
                            show(path)
                        ));
                    }
                    match previous {
                        Some(old) => {
                            jsonptr::set(&mut doc, pointer, old.clone())?;
                            report.push(format!("put back {pointer} in {}", show(path)));
                        }
                        None => {
                            jsonptr::remove(&mut doc, pointer);
                            for parent in created.iter().rev() {
                                if jsonptr::is_empty_object(doc.pointer(parent)) {
                                    jsonptr::remove(&mut doc, parent);
                                }
                            }
                            report.push(format!("removed {pointer} from {}", show(path)));
                        }
                    }
                    write_json(path, &doc, mode)?;
                }
            },
            Change::Block { path, name, .. } => match fsx::read_opt(path)? {
                None => report.push(format!("note: {} was already gone", show(path))),
                Some((bytes, mode)) => {
                    let now = String::from_utf8_lossy(&bytes);
                    let (out, had) = strip_block(&now, name, path);
                    if had {
                        fsx::write_atomic(path, out.as_bytes(), mode)?;
                        report.push(format!("took Origami's {name} block out of {}", show(path)));
                    } else {
                        report.push(format!(
                            "note: Origami's {name} block in {} was already gone",
                            show(path)
                        ));
                    }
                }
            },
        }
        self.ledger.entries.remove(idx);
        self.save()?;
        if let Change::WriteFile {
            before: Some(saved),
            ..
        } = &entry.change
        {
            self.drop_blob(saved);
        }
        let path = entry.change.path();
        if !self.ledger.entries.iter().any(|e| e.change.path() == path) {
            self.finalize(path, report)?;
        }
        Ok(())
    }

    /// Called when no Origami change to `path` remains: makes it match the
    /// original exactly, unless the user has changed it since.
    fn finalize(&mut self, path: &Path, report: &mut Vec<String>) -> Result<()> {
        let Some(original) = self.ledger.originals.remove(&key(path)) else {
            return Ok(());
        };
        let now = fsx::read_opt(path)?;
        match &original.saved {
            Some(saved) => {
                let bytes = self.get_blob(saved)?;
                match &now {
                    Some((cur, mode)) if *cur == bytes && *mode == saved.mode => {}
                    Some((cur, _))
                        if *cur == bytes
                            || same_json(cur, &bytes)
                            || (!bytes.ends_with(b"\n")
                                && cur.strip_suffix(b"\n") == Some(bytes.as_slice())) =>
                    {
                        fsx::write_atomic(path, &bytes, saved.mode)?;
                    }
                    Some(_) => report.push(format!(
                        "note: kept your own later changes to {}",
                        self.ctx.show(path)
                    )),
                    None => {
                        if let Some(parent) = path.parent() {
                            fs::create_dir_all(parent).at(parent)?;
                        }
                        fsx::write_atomic(path, &bytes, saved.mode)?;
                        report.push(format!("restored {}", self.ctx.show(path)));
                    }
                }
            }
            None => {
                if let Some((cur, _)) = &now {
                    let empty = cur.iter().all(u8::is_ascii_whitespace)
                        || serde_json::from_slice::<Value>(cur)
                            .map(|v| jsonptr::is_empty_object(Some(&v)))
                            .unwrap_or(false);
                    if empty {
                        fsx::remove_file_opt(path)?;
                        report.push(format!("deleted {}", self.ctx.show(path)));
                    } else {
                        report.push(format!(
                            "note: kept {}: it has content added after Origami created it",
                            self.ctx.show(path)
                        ));
                    }
                }
                fsx::remove_empty_dirs(&original.created_dirs);
            }
        }
        self.save()?;
        if let Some(saved) = &original.saved {
            self.drop_blob(saved);
        }
        Ok(())
    }

    fn module_entries(&self, module: &str) -> Vec<Entry> {
        let mut mine: Vec<Entry> = self
            .ledger
            .entries
            .iter()
            .filter(|e| e.module == module)
            .cloned()
            .collect();
        mine.sort_by_key(|e| std::cmp::Reverse(e.id));
        mine
    }

    /// Undoes everything one module changed, newest first. Refuses, changing
    /// nothing, when another module changed the same thing afterwards.
    pub fn undo_module(&mut self, module: &str, dry_run: bool) -> Result<Vec<String>> {
        let mine = self.module_entries(module);
        let mut blockers: Vec<&str> = Vec::new();
        for e in &mine {
            for later in &self.ledger.entries {
                if later.id > e.id
                    && later.module != module
                    && e.change.clashes_with(&later.change)
                    && !blockers.contains(&later.module.as_str())
                {
                    blockers.push(&later.module);
                }
            }
        }
        if !blockers.is_empty() {
            return fail(format!(
                "{module} can't be undone yet: {} changed the same settings after it. Remove {} first.",
                blockers.join(", "),
                if blockers.len() == 1 { "it" } else { "them" }
            ));
        }
        if dry_run {
            return Ok(mine.iter().map(|e| self.describe(e)).collect());
        }
        let mut report = Vec::new();
        for e in &mine {
            self.undo_entry(e.id, &mut report)?;
        }
        Ok(report)
    }

    /// Undoes every change in the log, newest first.
    pub fn undo_all(&mut self, dry_run: bool) -> Result<Vec<String>> {
        let mut all = self.ledger.entries.clone();
        all.sort_by_key(|e| std::cmp::Reverse(e.id));
        if dry_run {
            return Ok(all.iter().map(|e| self.describe(e)).collect());
        }
        let mut report = Vec::new();
        for e in &all {
            self.undo_entry(e.id, &mut report)?;
        }
        let leftover: Vec<String> = self.ledger.originals.keys().cloned().collect();
        for path in leftover {
            self.finalize(Path::new(&path), &mut report)?;
        }
        Ok(report)
    }
}

//! Small file helpers: atomic writes that keep permissions, and folder
//! bookkeeping so Origami removes exactly the folders it created.

use std::fs;
use std::io::{ErrorKind, Write};
use std::os::unix::fs::{OpenOptionsExt, PermissionsExt};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicU64, Ordering};

use crate::error::{At, Error, Result};

static TMP_SEQ: AtomicU64 = AtomicU64::new(0);

/// The file's bytes and permission bits, or None when it does not exist.
pub fn read_opt(path: &Path) -> Result<Option<(Vec<u8>, u32)>> {
    match fs::read(path) {
        Ok(bytes) => {
            let mode = fs::metadata(path).at(path)?.permissions().mode() & 0o7777;
            Ok(Some((bytes, mode)))
        }
        Err(e) if e.kind() == ErrorKind::NotFound => Ok(None),
        Err(e) => Err(e).at(path),
    }
}

/// Writes through a temporary file and a rename, so a crash never leaves a
/// half-written config behind.
pub fn write_atomic(path: &Path, bytes: &[u8], mode: u32) -> Result<()> {
    let name = path
        .file_name()
        .ok_or_else(|| Error(format!("{}: not a file path", path.display())))?;
    let pid = std::process::id();
    let mut attempt = 0u32;
    let (mut file, tmp) = loop {
        let seq = TMP_SEQ.fetch_add(1, Ordering::Relaxed);
        let tmp = path.with_file_name(format!(
            ".{}.origami-tmp.{pid}.{seq}",
            name.to_string_lossy()
        ));
        match fs::OpenOptions::new()
            .write(true)
            .create_new(true)
            .mode(mode & 0o777)
            .open(&tmp)
        {
            Ok(f) => break (f, tmp),
            Err(e) if e.kind() == ErrorKind::AlreadyExists && attempt < 16 => {
                attempt += 1;
            }
            Err(e) => return Err(e).at(&tmp),
        }
    };
    let written = (|| -> Result<()> {
        file.write_all(bytes).at(&tmp)?;
        // Apply exact mode (e.g. overriding umask or preserving special bits).
        fs::set_permissions(&tmp, fs::Permissions::from_mode(mode)).at(&tmp)?;
        // Flush data extents before renaming so a sudden power loss on btrfs/ext4
        // never leaves a zero-byte file behind.
        file.sync_all().at(&tmp)?;
        drop(file);
        fs::rename(&tmp, path).at(path)
    })();
    if written.is_err() {
        let _ = fs::remove_file(&tmp);
    }
    written
}

/// Removes a file; true when there was one.
pub fn remove_file_opt(path: &Path) -> Result<bool> {
    match fs::remove_file(path) {
        Ok(()) => Ok(true),
        Err(e) if e.kind() == ErrorKind::NotFound => Ok(false),
        Err(e) => Err(e).at(path),
    }
}

/// The folders above `path` that do not exist yet, outermost first, stopping
/// at the home folder.
pub fn missing_dirs(path: &Path, home: &Path) -> Vec<PathBuf> {
    let mut out = Vec::new();
    let mut cur = path.parent();
    while let Some(dir) = cur {
        if dir == home || !dir.starts_with(home) || dir.exists() {
            break;
        }
        out.push(dir.to_path_buf());
        cur = dir.parent();
    }
    out.reverse();
    out
}

/// Removes folders Origami created, innermost first, only while empty.
pub fn remove_empty_dirs(dirs: &[PathBuf]) {
    for dir in dirs.iter().rev() {
        let _ = fs::remove_dir(dir);
    }
}

pub fn is_symlink(path: &Path) -> bool {
    fs::symlink_metadata(path)
        .map(|m| m.file_type().is_symlink())
        .unwrap_or(false)
}

/// FNV-1a: enough to notice that a file changed after Origami wrote it.
pub fn fingerprint(bytes: &[u8]) -> String {
    let mut h: u64 = 0xcbf2_9ce4_8422_2325;
    for b in bytes {
        h ^= u64::from(*b);
        h = h.wrapping_mul(0x0100_0000_01b3);
    }
    format!("{h:016x}")
}

/// Copies a module folder. Links are refused so a module can't smuggle in
/// files from elsewhere.
pub fn copy_dir(from: &Path, to: &Path) -> Result<()> {
    fs::create_dir_all(to).at(to)?;
    for entry in fs::read_dir(from).at(from)? {
        let entry = entry.at(from)?;
        let kind = entry.file_type().at(&entry.path())?;
        let dest = to.join(entry.file_name());
        if kind.is_dir() {
            copy_dir(&entry.path(), &dest)?;
        } else if kind.is_file() {
            fs::copy(entry.path(), &dest).at(&dest)?;
        } else {
            return Err(Error(format!(
                "{}: links are not allowed in modules",
                entry.path().display()
            )));
        }
    }
    Ok(())
}

//! User-selected GitHub shells and explicitly configured local recipes.
use std::collections::{BTreeMap, BTreeSet};
use std::fs;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

use serde::{Deserialize, Serialize};

use crate::ctx::Ctx;
use crate::desktop::{logged, run_quiet};
use crate::error::{fail, At, Error, Result};
use crate::fsx;
use crate::module::Origami;
use crate::packages::{self, PackageManager};

#[derive(Debug, Clone, Copy, Default, PartialEq, Eq, Deserialize, Serialize)]
#[serde(rename_all = "kebab-case")]
pub enum Build {
    /// `cmake` configure, build and install into the shell's own prefix.
    #[default]
    Cmake,
    /// Nothing to build: Quickshell runs the folder as it is.
    Qml,
    Launcher,
}

/// Lines the shell may add to one of the user's files, such as a `source`
/// of its own shortcuts: removed on uninstall, nothing else in the file.
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Unhook {
    pub file: String,
    /// Lines holding this text are the shell's.
    #[serde(default)]
    pub marker: String,
    /// Or a block: from a line holding `begin` to the next holding `end`.
    #[serde(default)]
    pub begin: String,
    #[serde(default)]
    pub end: String,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Recipe {
    pub id: String,
    pub name: String,
    #[serde(default)]
    pub description: String,
    /// https://github.com/owner/repo
    pub repo: String,
    /// The full commit hash it is pinned to.
    pub commit: String,
    #[serde(default)]
    pub licence: String,
    /// Compositors it runs on: "hyprland", "niri", "mango". Empty means any.
    #[serde(default)]
    pub compositors: Vec<String>,
    pub build: Build,
    /// Cmake: the program to run, inside the prefix (bin/tide-island).
    /// Qml: the folder holding shell.qml, inside the source ("." for the top).
    pub run: String,
    /// Packages it needs (canonical/Arch names, mapped automatically on other distros).
    #[serde(default)]
    pub needs: Vec<String>,
    /// Optional explicit per-distro package overrides keyed by distro family
    /// (`arch`, `fedora`, `debian`, `opensuse`, `nix`).
    #[serde(default)]
    pub needs_by_distro: BTreeMap<String, Vec<String>>,
    /// Folders it keeps its own settings and caches in (~/.config/x).
    #[serde(default)]
    pub own: Vec<String>,
    #[serde(default)]
    pub unhook: Vec<Unhook>,
}

fn valid_id(id: &str) -> bool {
    !id.is_empty()
        && id.len() <= 64
        && !id.starts_with('-')
        && id
            .bytes()
            .all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'-')
}

fn valid_package(p: &str) -> bool {
    !p.is_empty()
        && !p.starts_with('-')
        && p.bytes()
            .all(|b| b.is_ascii_alphanumeric() || b"@._+-".contains(&b))
}

fn plain_rel(p: &str) -> bool {
    p == "."
        || (!p.is_empty()
            && Path::new(p)
                .components()
                .all(|c| matches!(c, std::path::Component::Normal(_))))
}

impl Recipe {
    fn matches_install(&self, installed: &Installed) -> bool {
        installed.commit == self.commit
            && (self.build == Build::Cmake
                || installed
                    .source
                    .as_ref()
                    .is_some_and(|old| old.build == self.build && old.run == self.run))
    }

    pub fn load(dir: &Path) -> Result<Recipe> {
        let file = dir.join("shell.toml");
        let text = fs::read_to_string(&file).at(&file)?;
        Self::parse(&text, &file)
    }

    fn parse(text: &str, file: &Path) -> Result<Recipe> {
        let r: Recipe =
            toml::from_str(text).map_err(|e| Error(format!("{}: {e}", file.display())))?;
        if !valid_id(&r.id) {
            return fail(format!(
                "{:?}: a shell id is lowercase words joined by dashes",
                r.id
            ));
        }
        // Only GitHub and local test repos; never a git option or transport.
        let repo_ok = (r.repo.starts_with("https://github.com/") || r.repo.starts_with("file:///"))
            && !r.repo.contains(char::is_whitespace);
        if !repo_ok {
            return fail(format!(
                "{}: repo {:?} must be a https://github.com/ address",
                r.id, r.repo
            ));
        }
        if r.commit.len() != 40 || !r.commit.bytes().all(|b| b.is_ascii_hexdigit()) {
            return fail(format!("{}: commit must be a full 40-character hash", r.id));
        }
        if !plain_rel(&r.run) {
            return fail(format!(
                "{}: run {:?} must be a path inside the shell",
                r.id, r.run
            ));
        }
        if let Some(p) = r.needs.iter().find(|p| !valid_package(p)) {
            return fail(format!("{}: {p:?} isn't a package name", r.id));
        }
        for pkgs in r.needs_by_distro.values() {
            if let Some(p) = pkgs.iter().find(|p| !valid_package(p)) {
                return fail(format!("{}: {p:?} isn't a package name", r.id));
            }
        }
        Ok(r)
    }

    /// Resolves the package list for the host distro.
    pub fn resolved_needs(&self) -> Vec<String> {
        if std::env::var_os("ORIGAMI_FAKE_PACKAGES").is_some()
            && std::env::var_os("ORIGAMI_PKG_MANAGER").is_none()
        {
            return self.needs.clone();
        }
        let Some(pm) = PackageManager::detect() else {
            return self.needs.clone();
        };
        if let Some(list) = self.needs_by_distro.get(pm.distro_key()) {
            return list.clone();
        }
        packages::map_packages(pm, &self.needs)
    }

    /// Checks the folders and files it names are plain paths in the home.
    pub fn validate(&self, ctx: &Ctx) -> Result<()> {
        for o in &self.own {
            ctx.expand(o)?;
        }
        for u in &self.unhook {
            ctx.expand(&u.file)?;
            let line = u.marker.trim().len() >= 4 && u.begin.is_empty() && u.end.is_empty();
            let block = u.marker.is_empty() && u.begin.trim().len() >= 4 && u.end.trim().len() >= 4;
            if !line && !block {
                return fail(format!(
                    "{}: an unhook names a marker, or a begin and an end, saying which lines are the shell's",
                    self.id
                ));
            }
        }
        Ok(())
    }
}

/// Folders holding the shell recipes Origami ships, like modules.
pub fn shipped_dirs() -> Vec<PathBuf> {
    if let Some(list) = std::env::var_os("ORIGAMI_SHELLS") {
        return std::env::split_paths(&list).collect();
    }
    let mut dirs = Vec::new();
    if let Some(bin) = std::env::current_exe()
        .ok()
        .and_then(|e| e.parent().map(Path::to_path_buf))
    {
        dirs.push(bin.join("../share/origami/shells"));
        dirs.push(bin.join("../../shells"));
    }
    dirs.push(PathBuf::from("/usr/share/origami/shells"));
    dirs
}

pub fn recipes() -> Vec<Recipe> {
    let mut seen = BTreeSet::new();
    let mut out = Vec::new();
    if std::env::var_os("ORIGAMI_SHELLS").is_none() {
        return out;
    }
    for dir in shipped_dirs() {
        let Ok(entries) = fs::read_dir(&dir) else {
            continue;
        };
        let mut paths: Vec<PathBuf> = entries.filter_map(|e| e.ok().map(|e| e.path())).collect();
        paths.sort();
        for p in paths {
            if let Ok(r) = Recipe::load(&p) {
                if seen.insert(r.id.clone()) {
                    out.push(r);
                }
            }
        }
    }
    out
}

pub(crate) fn import_id(input: &str) -> Result<String> {
    Ok(github(input)?.id)
}

const TIDE_NEW: &str = "https://github.com/enhaoswen/Tide-Island-New";

fn github(input: &str) -> Result<Recipe> {
    if let Some((repo, path)) = input
        .split_once('#')
        .filter(|_| !input.contains(char::is_whitespace))
    {
        if !plain_rel(path)
            || path == "."
            || !path
                .bytes()
                .all(|b| b.is_ascii_alphanumeric() || b"/._-".contains(&b))
        {
            return fail("Expected a relative launcher path inside the repository");
        }
        let mut r = github(repo)?;
        r.description = format!("Launcher: {path}");
        if Path::new(path)
            .file_name()
            .is_some_and(|n| n == "shell.qml")
        {
            r.build = Build::Qml;
            r.run = path.strip_suffix("/shell.qml").unwrap_or(".").into();
            r.needs = vec!["quickshell".into()];
        } else {
            r.build = Build::Launcher;
            r.run = path.into();
        }
        return Ok(r);
    }
    let invalid = || {
        Error("Paste a GitHub repository URL, git clone URL or gh repo clone owner/repo. Additional commands are blocked.".into())
    };
    let words: Vec<_> = input.split_ascii_whitespace().collect();
    let path = match words.as_slice() {
        [url] | ["git", "clone", url] | ["gh", "repo", "clone", url] | ["gh", "install", url] => {
            url.strip_prefix("https://github.com/")
                .or_else(|| url.strip_prefix("git@github.com:"))
                .unwrap_or(url)
        }
        // Recognise raw GitHub installer links without downloading the script.
        [tool, rest @ ..] if matches!(*tool, "curl" | "wget" | "bash" | "sh") => {
            let mut found = None;
            for word in rest {
                let url = word.trim_matches(['"', '\'', ')']);
                let raw = if let Some(path) = url.strip_prefix("https://raw.githubusercontent.com/")
                {
                    path
                } else if let Some(path) = url.strip_prefix("https://github.com/") {
                    if !path
                        .splitn(3, '/')
                        .nth(2)
                        .is_some_and(|p| p.starts_with("releases/"))
                    {
                        return Err(invalid());
                    }
                    path
                } else {
                    continue;
                };
                let mut parts = raw.split('/');
                let owner = parts.next().ok_or_else(invalid)?;
                let repo = parts.next().ok_or_else(invalid)?;
                if parts.count() < 2 {
                    return Err(invalid());
                }
                let path = &raw[..owner.len() + 1 + repo.len()];
                if found.replace(path).is_some_and(|old| old != path) {
                    return Err(invalid());
                }
            }
            found.ok_or_else(invalid)?
        }
        _ => return Err(invalid()),
    };
    let path = path.trim_end_matches('/');
    let (owner, name) = path
        .strip_suffix(".git")
        .unwrap_or(path)
        .split_once('/')
        .ok_or_else(invalid)?;
    if ![owner, name].iter().all(|s| {
        !s.is_empty()
            && s.len() <= 100
            && !s.starts_with(['.', '-'])
            && s.bytes()
                .all(|b| b.is_ascii_alphanumeric() || b"-_.".contains(&b))
    }) {
        return Err(invalid());
    }
    let id = name.to_ascii_lowercase().replace(['_', '.'], "-");
    if !valid_id(&id) {
        return Err(invalid());
    }
    let repo = format!("https://github.com/{owner}/{name}");
    if repo.eq_ignore_ascii_case(TIDE_NEW) {
        return Ok(Recipe {
            id,
            repo,
            name: "Tide Island New".into(),
            run: "bin/Tide-island".into(),
            build: Build::Cmake,
            ..Default::default()
        });
    }
    // Reuse dependency metadata only for the exact upstream repository.
    let tide = Recipe::parse(
        include_str!("../../../shells/tide-island/shell.toml"),
        Path::new("tide-island/shell.toml"),
    )?;
    if tide.repo.eq_ignore_ascii_case(&repo) {
        return Ok(tide);
    }
    Ok(Recipe {
        name: name.into(),
        repo,
        run: format!("bin/{id}"),
        id,
        build: Build::Cmake,
        ..Default::default()
    })
}

fn executable(root: &Path, path: &Path) -> bool {
    use std::os::unix::fs::PermissionsExt;
    path.metadata()
        .is_ok_and(|m| m.is_file() && m.permissions().mode() & 0o111 != 0)
        && path
            .canonicalize()
            .is_ok_and(|p| root.canonicalize().is_ok_and(|base| p.starts_with(base)))
}

fn qml_directory(src: &Path) -> Result<String> {
    if src.join("shell.qml").is_file() {
        return Ok(".".into());
    }
    let mut dirs = vec![src.to_owned()];
    let mut found = None;
    while let Some(dir) = dirs.pop() {
        for entry in fs::read_dir(&dir).at(&dir)? {
            let entry = entry.at(&dir)?;
            let kind = entry.file_type().at(&dir)?;
            if kind.is_dir() {
                dirs.push(entry.path());
            } else if kind.is_file() && entry.file_name() == "shell.qml" {
                if found.is_some() {
                    return fail(
                        "Multiple shells found. Select one with owner/repo#path/to/shell.qml",
                    );
                }
                found = Some(
                    dir.strip_prefix(src)
                        .unwrap()
                        .to_string_lossy()
                        .into_owned(),
                );
            }
        }
    }
    found.ok_or_else(|| Error("No shell.qml or CMakeLists.txt. Specify an executable with owner/repo#path/to/launcher".into()))
}

fn valid_hash(hash: &str) -> bool {
    hash.len() == 40 && hash.bytes().all(|b| b.is_ascii_hexdigit())
}

pub fn check(input: &str) -> Result<String> {
    let r = resolve(input)?;
    Ok(format!("{} {}", r.repo, r.commit))
}

fn resolve(input: &str) -> Result<Recipe> {
    let mut r = github(input)?;
    let mut refs = vec![String::from("HEAD")];
    if input.contains("/releases/latest/download/") {
        let slug = r.repo.trim_start_matches("https://github.com/");
        let url = format!("https://api.github.com/repos/{slug}/releases/latest");
        let response = Command::new("curl")
            .args(["-q", "-fsS", "--max-time", "12", &url])
            .output()
            .map_err(|e| Error(e.to_string()))?;
        let release: serde_json::Value =
            serde_json::from_slice(&response.stdout).unwrap_or_default();
        let tag = release["tag_name"]
            .as_str()
            .filter(|t| response.status.success() && !t.is_empty() && !t.contains(['*', '?', '[']))
            .ok_or_else(|| Error(format!("Cannot resolve the latest release of {slug}")))?;
        refs = vec![format!("refs/tags/{tag}"), format!("refs/tags/{tag}^{{}}")];
    }
    let output = Command::new("git")
        .env("GIT_TERMINAL_PROMPT", "0")
        .args(["ls-remote", "--exit-code", &r.repo])
        .args(&refs)
        .output()
        .map_err(|e| Error(e.to_string()))?;
    let response = String::from_utf8_lossy(&output.stdout);
    // Prefer the commit behind an annotated tag over its tag object.
    let hash = refs
        .iter()
        .rev()
        .find_map(|reference| {
            response.lines().find_map(|line| {
                let (hash, name) = line.split_once('\t')?;
                (name == reference).then_some(hash)
            })
        })
        .unwrap_or_default();
    if !output.status.success() || !valid_hash(hash) {
        return fail(format!(
            "Cannot read {}. Check the address and connection.",
            r.repo
        ));
    }
    r.commit = hash.into();
    Ok(r)
}

fn installed_packages(names: &[String]) -> BTreeSet<String> {
    packages::installed_packages(names)
}

/// A shell Origami has installed.
#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct Installed {
    pub id: String,
    pub commit: String,
    /// Packages that were missing and installed for it: offered for removal
    /// with it when nothing else needs them.
    #[serde(default)]
    pub packages: Vec<String>,
    /// Started at login.
    #[serde(default)]
    pub at_login: bool,
    #[serde(default)]
    pub source: Option<Recipe>,
}

#[derive(Debug, Default, Serialize, Deserialize)]
struct Registry {
    #[serde(default)]
    shells: Vec<Installed>,
}

/// A shell as the app shows it.
#[derive(Debug, Clone, Serialize)]
pub struct Offered {
    pub id: String,
    pub name: String,
    pub description: String,
    pub repo: String,
    pub commit: String,
    pub licence: String,
    pub needs: Vec<String>,
    /// Needed packages that aren't installed.
    pub missing: Vec<String>,
    /// False when it doesn't run on this compositor.
    pub fits: bool,
    pub installed: bool,
    /// Installed at another commit than the recipe pins now.
    pub update: bool,
    pub running: bool,
    pub at_login: bool,
}

fn unit(id: &str) -> String {
    format!("origami-shell-{id}")
}

fn running(id: &str) -> bool {
    if let Some(log) = std::env::var_os("ORIGAMI_RELOAD_LOG") {
        let log = fs::read_to_string(log).unwrap_or_default();
        let (start, stop) = (format!("start shell {id}"), format!("stop shell {id}"));
        return log
            .lines()
            .rev()
            .find(|l| *l == start || *l == stop)
            .is_some_and(|l| *l == start);
    }
    Command::new("systemctl")
        .args(["--user", "is-active", "--quiet", &unit(id)])
        .status()
        .is_ok_and(|s| s.success())
}

fn run(program: &str, args: &[&str], dir: Option<&Path>) -> Result<()> {
    let mut c = Command::new(program);
    c.args(args).stdin(Stdio::null());
    if let Some(d) = dir {
        c.current_dir(d);
    }
    let out = c
        .output()
        .map_err(|e| Error(format!("could not run {program}: {e}")))?;
    if out.status.success() {
        return Ok(());
    }
    let why = String::from_utf8_lossy(&out.stderr);
    let last: Vec<&str> = why.lines().rev().take(6).collect();
    let last: Vec<&str> = last.into_iter().rev().collect();
    fail(format!(
        "{program} {} failed:\n{}",
        args.join(" "),
        last.join("\n")
    ))
}

impl Origami {
    fn shells_file(&self) -> PathBuf {
        self.ctx.state.join("shells.json")
    }

    fn shell_reg(&self) -> Registry {
        fsx::read_opt(&self.shells_file())
            .ok()
            .flatten()
            .and_then(|(b, _)| serde_json::from_slice(&b).ok())
            .unwrap_or_default()
    }

    fn save_shell_reg(&self, reg: &Registry) -> Result<()> {
        fsx::write_atomic(&self.shells_file(), &serde_json::to_vec_pretty(reg)?, 0o600)
    }

    /// Where a shell's source, build and prefix live: Origami's own folder.
    pub fn shell_dir(&self, id: &str) -> PathBuf {
        self.ctx.data.join("shells").join(id)
    }

    fn checked_shell_dir(&self, id: &str) -> Result<PathBuf> {
        if !valid_id(id) {
            return fail("Invalid shell id");
        }
        let dir = self.shell_dir(id);
        if fsx::is_symlink(&self.ctx.data.join("shells")) || fsx::is_symlink(&dir) {
            return fail("Refusing to manage a shell through a symbolic link");
        }
        Ok(dir)
    }

    fn fits(&self, r: &Recipe) -> bool {
        r.compositors.is_empty()
            || r.compositors
                .iter()
                .any(|c| *c == self.session.compositor.to_string())
    }

    fn sources(&self, reg: &Registry) -> Vec<Recipe> {
        let mut list = recipes();
        for entry in &reg.shells {
            if !valid_id(&entry.id) || list.iter().any(|r| r.id == entry.id) {
                continue;
            }
            // Old registries only stored an id. Read an old installed recipe for that id alone.
            let mut source = entry
                .source
                .clone()
                .or_else(|| {
                    shipped_dirs().iter().find_map(|d| {
                        Recipe::load(&d.join(&entry.id))
                            .ok()
                            .filter(|r| r.id == entry.id)
                    })
                })
                .unwrap_or_else(|| Recipe {
                    id: entry.id.clone(),
                    name: entry.id.clone(),
                    run: format!("bin/{}", entry.id),
                    ..Default::default()
                });
            source.commit = entry.commit.clone();
            list.push(source);
        }
        list
    }

    fn recipe(&self, id: &str) -> Result<Recipe> {
        self.sources(&self.shell_reg())
            .into_iter()
            .find(|r| r.id == id)
            .ok_or_else(|| Error(format!("unknown shell {id}")))
    }

    pub fn shells(&self) -> Vec<Offered> {
        let reg = self.shell_reg();
        self.sources(&reg)
            .into_iter()
            .map(|r| self.offer(r, &reg))
            .collect()
    }

    pub fn preview_shell(&self, input: &str) -> Result<Offered> {
        let r = resolve(input)?;
        let reg = self.shell_reg();
        if reg.shells.iter().any(|s| s.id == r.id)
            && !self.recipe(&r.id)?.repo.eq_ignore_ascii_case(&r.repo)
        {
            return fail("Another repository already uses this shell name");
        }
        Ok(self.offer(r, &reg))
    }

    fn offer(&self, r: Recipe, reg: &Registry) -> Offered {
        let needs = r.resolved_needs();
        let have = installed_packages(&needs);
        let inst = reg.shells.iter().find(|s| s.id == r.id);
        Offered {
            missing: needs
                .iter()
                .filter(|n| !have.contains(*n))
                .cloned()
                .collect(),
            fits: self.fits(&r),
            installed: inst.is_some(),
            update: inst.is_some_and(|s| !r.matches_install(s)),
            running: inst.is_some() && running(&r.id),
            at_login: inst.is_some_and(|s| s.at_login),
            id: r.id,
            name: r.name,
            description: r.description,
            repo: r.repo,
            commit: r.commit,
            licence: r.licence,
            needs,
        }
    }

    /// Fetches the pinned commit and builds it. Missing packages stop it
    /// before anything is fetched: the app installs them first, with the
    /// user's go-ahead, and says which were installed (`packages`).
    pub fn shell_install(&mut self, id: &str, packages: &[String]) -> Result<Vec<String>> {
        let r = self.recipe(id)?;
        self.install_source(r, packages, false)
    }

    pub fn import_shell(&mut self, input: &str, commit: &str) -> Result<Vec<String>> {
        self.import_with_packages(input, commit, &[])
    }

    pub fn import_with_packages(
        &mut self,
        input: &str,
        commit: &str,
        packages: &[String],
    ) -> Result<Vec<String>> {
        let mut r = github(input)?;
        if !valid_hash(commit) {
            return fail("Expected a full Git commit hash");
        }
        r.commit = commit.into();
        self.install_source(r, packages, true)
    }

    fn install_source(
        &mut self,
        mut r: Recipe,
        packages: &[String],
        import: bool,
    ) -> Result<Vec<String>> {
        let key = r.id.clone();
        let id = key.as_str();
        r.validate(&self.ctx)?;
        if !self.fits(&r) {
            return fail(format!(
                "{} runs on {}, not here",
                r.name,
                r.compositors.join(" or ")
            ));
        }
        let needs = r.resolved_needs();
        let have = installed_packages(&needs);
        let missing: Vec<&String> = needs.iter().filter(|n| !have.contains(*n)).collect();
        if !missing.is_empty() {
            let list: Vec<&str> = missing.iter().map(|s| s.as_str()).collect();
            return fail(format!(
                "{} needs these packages first: {}",
                r.name,
                list.join(" ")
            ));
        }
        self.begin()?;
        let mut reg = self.shell_reg();
        let was = reg.shells.iter().find(|s| s.id == id).cloned();
        if import && recipes().iter().any(|recipe| recipe.id == id) {
            return fail(
                "Use Install for a catalog shell to keep its reviewed commit and dependencies",
            );
        }
        if import && was.is_some() {
            let old = self.recipe(id)?;
            if !old.repo.eq_ignore_ascii_case(&r.repo) {
                return fail("Another repository already uses this shell name");
            }
            r.own = old.own;
            r.unhook = old.unhook;
        }
        if was.as_ref().is_some_and(|s| r.matches_install(s)) {
            return Ok(vec![format!("{} is already installed", r.name)]);
        }
        let mut report = Vec::new();
        let dir = self.checked_shell_dir(id)?;
        let fresh = dir.join("next");
        if fresh.exists() {
            fs::remove_dir_all(&fresh).at(&fresh)?;
        }
        fs::create_dir_all(&fresh).at(&fresh)?;
        let built = self.fetch_and_build(&mut r, import, &fresh, &mut report);
        if let Err(e) = built {
            let _ = fs::remove_dir_all(&fresh);
            let _ = fs::remove_dir(&dir);
            return Err(e);
        }
        // The new build replaces the old in one step; a running shell is
        // restarted on it.
        let restart = was.is_some() && running(id);
        if restart {
            self.shell_stop(id)?;
        }
        let current = dir.join("current");
        let previous = dir.join("previous");
        let old_reg = self.shell_reg();
        let swap = (|| -> Result<()> {
            if previous.exists() && current.exists() {
                fs::remove_dir_all(&previous).at(&previous)?;
            }
            if current.exists() {
                fs::rename(&current, &previous).at(&current)?;
            }
            fs::rename(&fresh, &current).at(&current)?;
            Ok(())
        })();
        if let Err(e) = swap {
            if !current.exists() && previous.exists() {
                fs::rename(&previous, &current).at(&current)?;
            }
            if restart {
                self.shell_start(id)?;
            }
            return Err(e);
        }
        let mut entry = was.unwrap_or_else(|| Installed {
            id: id.into(),
            ..Default::default()
        });
        entry.source = Some(r.clone());
        entry.commit = r.commit.clone();
        for p in packages.iter().filter(|p| needs.contains(p)) {
            if !entry.packages.contains(p) {
                entry.packages.push(p.clone());
            }
        }
        reg.shells.retain(|s| s.id != id);
        reg.shells.push(entry);
        let activate = self.save_shell_reg(&reg).and_then(|_| {
            if restart {
                report.extend(self.shell_start(id)?);
            }
            Ok(())
        });
        if let Err(e) = activate {
            fs::remove_dir_all(&current).at(&current)?;
            if previous.exists() {
                fs::rename(&previous, &current).at(&current)?;
            }
            self.save_shell_reg(&old_reg)?;
            if restart {
                self.shell_start(id)?;
            }
            return Err(e);
        }
        if previous.exists() {
            fs::remove_dir_all(&previous).at(&previous)?;
        }
        report.push(format!("installed {} at {}", r.name, &r.commit[..12]));
        Ok(report)
    }

    fn fetch_and_build(
        &self,
        r: &mut Recipe,
        import: bool,
        root: &Path,
        report: &mut Vec<String>,
    ) -> Result<()> {
        let src = root.join("src");
        let src_s = src.to_string_lossy().into_owned();
        // A fresh repository fetching exactly the pinned commit: no branch
        // or tag can move it.
        run("git", &["init", "-q", &src_s], None)?;
        run(
            "git",
            &[
                "-c",
                "protocol.file.allow=always",
                "fetch",
                "-q",
                "--depth",
                "1",
                &r.repo,
                &r.commit,
            ],
            Some(&src),
        )?;
        run(
            "git",
            &[
                "-c",
                "advice.detachedHead=false",
                "checkout",
                "-q",
                "FETCH_HEAD",
            ],
            Some(&src),
        )?;
        let head = Command::new("git")
            .args(["rev-parse", "HEAD"])
            .current_dir(&src)
            .output()
            .map_err(|e| Error(format!("could not run git: {e}")))?;
        let head = String::from_utf8_lossy(&head.stdout).trim().to_string();
        if !head.eq_ignore_ascii_case(&r.commit) {
            return fail(format!(
                "{}: fetched {head}, not the pinned {}",
                r.name, r.commit
            ));
        }
        fs::remove_dir_all(src.join(".git")).at(&src)?;
        report.push(format!("fetched {} {}", r.repo, &r.commit[..12]));
        if import && r.build == Build::Cmake && !src.join("CMakeLists.txt").is_file() {
            r.build = Build::Qml;
            r.run = qml_directory(&src)?;
        }
        match r.build {
            Build::Launcher => {
                if !executable(&src, &src.join(&r.run)) {
                    return fail(format!(
                        "{} must be an executable inside the repository",
                        r.run
                    ));
                }
            }
            Build::Qml => {
                let entry = src.join(&r.run).join("shell.qml");
                if !entry.is_file()
                    || (import
                        && !entry
                            .canonicalize()
                            .at(&entry)?
                            .starts_with(src.canonicalize().at(&src)?))
                {
                    return fail(format!("{}: no shell.qml in {}", r.name, r.run));
                }
            }
            Build::Cmake => {
                // Imported build scripts must only write to staging or temporary storage.
                let cmake = |args: &[&str]| {
                    if !import {
                        return run("cmake", args, None);
                    }
                    let stage = root.to_string_lossy();
                    let mut sandbox = vec![
                        "--die-with-parent",
                        "--unshare-all",
                        "--ro-bind",
                        "/",
                        "/",
                        "--dev",
                        "/dev",
                        "--proc",
                        "/proc",
                        "--tmpfs",
                        "/tmp",
                        "--bind",
                        &stage,
                        &stage,
                        "--chdir",
                        &stage,
                        "--clearenv",
                        "--setenv",
                        "PATH",
                        "/usr/bin:/bin",
                        "--setenv",
                        "HOME",
                        "/tmp",
                        "--",
                        "cmake",
                    ];
                    sandbox.extend_from_slice(args);
                    run("bwrap", &sandbox, None)
                };
                let build = root.join("build").to_string_lossy().into_owned();
                let prefix = root.join("prefix").to_string_lossy().into_owned();
                let jobs = std::thread::available_parallelism()
                    .map_or(2, |n| n.get().min(3))
                    .to_string();
                let prefix_arg = format!("-DCMAKE_INSTALL_PREFIX={prefix}");
                let mut configure = vec![
                    "-S",
                    &src_s,
                    "-B",
                    &build,
                    &prefix_arg,
                    "-DCMAKE_BUILD_TYPE=Release",
                ];
                let (hook_arg, resources_arg);
                if import && r.repo.eq_ignore_ascii_case(TIDE_NEW) {
                    let hook = root.join("tide.cmake");
                    fs::write(&hook, include_str!("tide-island-new.cmake")).at(&hook)?;
                    hook_arg = format!("-DCMAKE_PROJECT_Tide-island_INCLUDE={}", hook.display());
                    let resources = root.with_file_name("current").join("src/resource");
                    resources_arg = format!("-DORIGAMI_RESOURCES={}", resources.display());
                    configure.extend([hook_arg.as_str(), resources_arg.as_str()]);
                }
                cmake(&configure)?;
                cmake(&["--build", &build, "--parallel", &jobs])?;
                cmake(&["--install", &build])?;
                fs::remove_dir_all(root.join("build")).at(root)?;
                let prefix = root.join("prefix");
                if import && !executable(&prefix, &prefix.join(&r.run)) {
                    let bin = prefix.join("bin");
                    let mut candidates = fs::read_dir(&bin)
                        .at(&bin)?
                        .filter_map(|e| e.ok())
                        .filter(|e| executable(&prefix, &e.path()));
                    let Some(entry) = candidates.next().filter(|_| candidates.next().is_none())
                    else {
                        return fail(format!(
                            "{}: expected {} or a single executable in bin",
                            r.name, r.run
                        ));
                    };
                    r.run = format!("bin/{}", entry.file_name().to_string_lossy());
                }
                if !prefix.join(&r.run).is_file() {
                    return fail(format!("{}: the build has no {}", r.name, r.run));
                }
                report.push(format!("built {}", r.name));
            }
        }
        Ok(())
    }

    fn command_for(&self, r: &Recipe) -> Vec<String> {
        let current = self.shell_dir(&r.id).join("current");
        match r.build {
            Build::Launcher => vec![current
                .join("src")
                .join(&r.run)
                .to_string_lossy()
                .into_owned()],
            Build::Cmake => vec![current
                .join("prefix")
                .join(&r.run)
                .to_string_lossy()
                .into_owned()],
            Build::Qml => vec![
                "quickshell".into(),
                "-p".into(),
                current
                    .join("src")
                    .join(&r.run)
                    .to_string_lossy()
                    .into_owned(),
            ],
        }
    }

    /// Runs it as a passing systemd user unit: nothing is written for it.
    pub fn shell_start(&mut self, id: &str) -> Result<Vec<String>> {
        let r = self.recipe(id)?;
        if !self.shell_reg().shells.iter().any(|s| s.id == id) {
            return fail(format!("{} isn't installed", r.name));
        }
        if running(id) {
            return Ok(vec![format!("{} is already running", r.name)]);
        }
        if logged(&format!("start shell {id}")) {
            return Ok(vec![format!("started {}", r.name)]);
        }
        let cmd = self.command_for(&r);
        let unit = unit(id);
        let home = self.checked_shell_dir(id)?.join("home");
        if fsx::is_symlink(&home) {
            return fail("Refusing to use a linked shell home");
        }
        fs::create_dir_all(&home).at(&home)?;
        let vars = [
            "HOME",
            "XDG_CONFIG_HOME",
            "XDG_CACHE_HOME",
            "XDG_DATA_HOME",
            "XDG_STATE_HOME",
        ]
        .iter()
        .zip(["", ".config", ".cache", ".local/share", ".local/state"])
        .map(|(k, p)| format!("--setenv={k}={}", home.join(p).display()))
        .collect::<Vec<_>>();
        let writable = format!("--property=ReadWritePaths={}", home.display());
        let mut args = vec!["--user", "--collect", "--quiet", "--unit", &unit];
        args.extend([
            "--property=ProtectSystem=strict",
            "--property=PrivateTmp=yes",
            &writable,
        ]);
        let working;
        if r.build == Build::Launcher {
            working = format!(
                "--working-directory={}",
                self.shell_dir(id).join("current/src").display()
            );
            args.push(&working);
        }
        args.extend(vars.iter().map(String::as_str));
        args.push("--");
        args.extend(cmd.iter().map(String::as_str));
        run("systemd-run", &args, None)?;
        Ok(vec![format!("started {}", r.name)])
    }

    pub fn shell_stop(&mut self, id: &str) -> Result<Vec<String>> {
        if logged(&format!("stop shell {id}")) {
            return Ok(vec![format!("stopped {id}")]);
        }
        if running(id) {
            if !run_quiet("systemctl", &["--user", "stop", &unit(id)]) {
                return fail("Could not stop the shell");
            }
            return Ok(vec![format!("stopped {id}")]);
        }
        Ok(Vec::new())
    }

    /// Starts it at login (an autostart entry through the change log), or not.
    pub fn shell_at_login(&mut self, id: &str, on: bool) -> Result<Vec<String>> {
        let r = self.recipe(id)?;
        self.begin()?;
        let mut reg = self.shell_reg();
        let Some(entry) = reg.shells.iter_mut().find(|s| s.id == id) else {
            return fail(format!("{} isn't installed", r.name));
        };
        let owner = format!("shell:{id}");
        let mut report = self.store.undo_module(&owner, false)?;
        if on {
            let target = self
                .ctx
                .expand(&format!("~/.config/autostart/origami-shell-{id}.desktop"))?;
            let text = format!(
                "[Desktop Entry]\nType=Application\nName={}\nComment=Started by Origami's shell manager\nExec=origamid shell start {id}\nNoDisplay=true\nX-GNOME-Autostart-enabled=true\n",
                r.name
            );
            self.store
                .write_file(&owner, &target, text.as_bytes(), 0o644)?;
            report.push(format!("wrote {}", self.ctx.show(&target)));
        }
        entry.at_login = on;
        self.save_shell_reg(&reg)?;
        Ok(report)
    }

    /// Takes a shell away completely: stopped, its build, its own folders and
    /// the lines it added, and its autostart entry. Returns what it did; the
    /// packages installed for it that nothing else needs are in
    /// [`Origami::shell_leftover_packages`] beforehand.
    pub fn shell_remove(&mut self, id: &str) -> Result<Vec<String>> {
        let dir = self.checked_shell_dir(id)?;
        let r = self.recipe(id).ok();
        self.begin()?;
        let mut reg = self.shell_reg();
        if !reg.shells.iter().any(|s| s.id == id) {
            return fail(format!("{id} isn't installed"));
        }
        let mut report = self.shell_stop(id)?;
        report.extend(self.store.undo_module(&format!("shell:{id}"), false)?);
        if let Some(r) = &r {
            for o in &r.own {
                let p = self.ctx.expand(o)?;
                if p.exists() && !fsx::is_symlink(&p) {
                    fs::remove_dir_all(&p).at(&p)?;
                    report.push(format!("deleted {}", self.ctx.show(&p)));
                }
            }
            for u in &r.unhook {
                let p = self.ctx.expand(&u.file)?;
                if let Some(n) = unhook(&p, u)? {
                    report.push(format!(
                        "took {n} line{} of {} out of {}",
                        if n == 1 { "" } else { "s" },
                        r.name,
                        self.ctx.show(&p)
                    ));
                }
            }
        }
        if dir.exists() {
            fs::remove_dir_all(&dir).at(&dir)?;
        }
        reg.shells.retain(|s| s.id != id);
        self.save_shell_reg(&reg)?;
        report.push(format!("removed {}", r.map_or(id.to_string(), |r| r.name)));
        Ok(report)
    }

    /// Packages installed for a shell that no other installed shell needs:
    /// offered for removal with it (the app asks, with admin rights).
    pub fn shell_leftover_packages(&self, id: &str) -> Vec<String> {
        let reg = self.shell_reg();
        let Some(entry) = reg.shells.iter().find(|s| s.id == id) else {
            return Vec::new();
        };
        let others: BTreeSet<String> = reg
            .shells
            .iter()
            .filter(|s| s.id != id)
            .filter_map(|s| self.recipe(&s.id).ok())
            .flat_map(|r| r.resolved_needs())
            .collect();
        let unneeded = packages::unneeded_packages();
        entry
            .packages
            .iter()
            .filter(|p| !others.contains(*p))
            .filter(|p| unneeded.as_ref().is_none_or(|u| u.contains(*p)))
            .cloned()
            .collect()
    }

    /// Every shell, removed (for uninstall).
    pub fn shells_remove_all(&mut self) -> Result<Vec<String>> {
        let ids: Vec<String> = self.shell_reg().shells.into_iter().map(|s| s.id).collect();
        let mut report = Vec::new();
        for id in ids {
            report.extend(self.shell_remove(&id)?);
        }
        Ok(report)
    }
}

/// Takes the shell's lines out of a file, keeping everything else byte for
/// byte and its permissions. None when there were none. A block whose end
/// never comes is left alone: what follows its beginning may be the user's.
fn unhook(path: &Path, u: &Unhook) -> Result<Option<usize>> {
    if fsx::is_symlink(path) {
        return Ok(None);
    }
    let Some((bytes, mode)) = fsx::read_opt(path)? else {
        return Ok(None);
    };
    let text = String::from_utf8_lossy(&bytes);
    let lines: Vec<&str> = text.split_inclusive('\n').collect();
    let mut gone = vec![false; lines.len()];
    if u.begin.is_empty() {
        for (i, l) in lines.iter().enumerate() {
            gone[i] = l.contains(u.marker.as_str());
        }
    } else {
        let mut i = 0;
        while i < lines.len() {
            if lines[i].contains(u.begin.as_str()) {
                if let Some(j) = (i..lines.len()).find(|&j| lines[j].contains(u.end.as_str())) {
                    gone[i..=j].iter_mut().for_each(|g| *g = true);
                    i = j;
                }
            }
            i += 1;
        }
    }
    let taken = gone.iter().filter(|g| **g).count();
    let kept: String = lines
        .iter()
        .zip(&gone)
        .filter(|(_, g)| !**g)
        .map(|(l, _)| *l)
        .collect();
    if taken == 0 {
        return Ok(None);
    }
    fsx::write_atomic(path, kept.as_bytes(), mode)?;
    Ok(Some(taken))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn tide_rewrite_has_its_own_launcher() {
        let r = github("https://github.com/enhaoswen/Tide-Island-New.git").unwrap();
        assert_eq!(r.id, "tide-island-new");
        assert_eq!(r.run, "bin/Tide-island");
        assert_eq!(
            github("other/Tide-Island-New").unwrap().run,
            "bin/tide-island-new"
        );
    }

    #[test]
    fn unhook_takes_only_the_shells_lines() {
        let dir = tempfile::tempdir().unwrap();
        let f = dir.path().join("hyprland.conf");
        let line = Unhook {
            file: String::new(),
            marker: "tide-island/".into(),
            begin: String::new(),
            end: String::new(),
        };
        fs::write(
            &f,
            "a = 1\nsource = ~/.config/tide-island/hyprland-shortcuts.conf\nb = 2",
        )
        .unwrap();
        assert_eq!(unhook(&f, &line).unwrap(), Some(1));
        assert_eq!(fs::read_to_string(&f).unwrap(), "a = 1\nb = 2");
        assert_eq!(unhook(&f, &line).unwrap(), None);
        assert_eq!(unhook(&dir.path().join("none"), &line).unwrap(), None);

        let block = Unhook {
            file: String::new(),
            marker: String::new(),
            begin: "-- Tide Island shortcuts: begin".into(),
            end: "-- Tide Island shortcuts: end.".into(),
        };
        let lua = dir.path().join("hyprland.lua");
        fs::write(
            &lua,
            "require(\"a\")\n-- Tide Island shortcuts: begin (managed).\nhl.bind(1)\nhl.bind(2)\n-- Tide Island shortcuts: end.\nhl.bind(3)\n",
        )
        .unwrap();
        assert_eq!(unhook(&lua, &block).unwrap(), Some(4));
        assert_eq!(
            fs::read_to_string(&lua).unwrap(),
            "require(\"a\")\nhl.bind(3)\n"
        );
        // A beginning without an end leaves the file alone.
        fs::write(&lua, "-- Tide Island shortcuts: begin\nhl.bind(9)\n").unwrap();
        assert_eq!(unhook(&lua, &block).unwrap(), None);
    }

    #[test]
    fn installer_text_only_identifies_one_repository() {
        let block = "curl -fLO https://github.com/enhaoswen/Tide-island/releases/latest/download/tide-island-source.tar.xz
curl -fLO https://github.com/enhaoswen/Tide-island/releases/latest/download/SHA256SUMS
sha256sum --check SHA256SUMS
tar -xf tide-island-source.tar.xz
cd Tide-island-*
./install.sh";
        let r = github(block).unwrap();
        assert_eq!(r.id, "tide-island");
        assert!(r.needs.contains(&"cliphist".to_string()));
        assert!(github(&format!(
            "{block} https://github.com/other/repo/releases/latest"
        ))
        .is_err());
        assert!(github("gh repo clone foo/bar && echo hi").is_err());
        assert_eq!(
            github("gh install foo/bar").unwrap().repo,
            "https://github.com/foo/bar"
        );
    }

    #[test]
    fn names_are_checked() {
        assert!(valid_package("qt6-5compat"));
        assert!(!valid_package("--noconfirm"));
        assert!(!valid_package("a b"));
        assert!(plain_rel("."));
        assert!(plain_rel("bin/tide-island"));
        assert!(!plain_rel("../x"));
        assert!(!plain_rel("/usr/bin/x"));
    }
}

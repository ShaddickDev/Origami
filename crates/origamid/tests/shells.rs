//! The shell manager against made-up shells in local git repos: installed at
//! the pinned commit only, run, started at login, and removed with nothing of
//! theirs left, while the user's own lines and files stay as they were.

use std::collections::BTreeMap;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

struct World {
    dir: tempfile::TempDir,
}

fn git(dir: &Path, args: &[&str]) -> String {
    let out = Command::new("git")
        .args([
            "-c",
            "user.name=t",
            "-c",
            "user.email=t@t",
            "-c",
            "commit.gpgsign=false",
        ])
        .args(args)
        .current_dir(dir)
        .output()
        .unwrap();
    assert!(
        out.status.success(),
        "git {args:?}: {}",
        String::from_utf8_lossy(&out.stderr)
    );
    String::from_utf8_lossy(&out.stdout).trim().to_string()
}

impl World {
    fn new() -> World {
        let dir = tempfile::tempdir().unwrap();
        let w = World { dir };
        fs::create_dir_all(w.path("home/.config/hypr")).unwrap();
        fs::write(
            w.path("home/.config/hypr/hyprland.conf"),
            "# mine\nmonitor = , preferred, auto, 1\n",
        )
        .unwrap();
        w
    }

    fn path(&self, rel: &str) -> PathBuf {
        self.dir.path().join(rel)
    }

    /// A repo with a QML shell, and one with a CMake-built program; returns
    /// the commits.
    fn repos(&self) -> (String, String) {
        let qml = self.path("repos/drift");
        fs::create_dir_all(qml.join("ui")).unwrap();
        git(&qml, &["init", "-q"]);
        fs::write(
            qml.join("ui/shell.qml"),
            "import Quickshell\nShellRoot {}\n",
        )
        .unwrap();
        git(&qml, &["add", "."]);
        git(&qml, &["commit", "-q", "-m", "one"]);
        let drift = git(&qml, &["rev-parse", "HEAD"]);
        // A later commit the recipe doesn't pin.
        fs::write(qml.join("ui/shell.qml"), "// moved on\n").unwrap();
        git(&qml, &["commit", "-qam", "two"]);

        let built = self.path("repos/tidal");
        fs::create_dir_all(&built).unwrap();
        git(&built, &["init", "-q"]);
        fs::write(built.join("tidal.sh"), "#!/bin/sh\nexit 0\n").unwrap();
        fs::write(
            built.join("CMakeLists.txt"),
            "cmake_minimum_required(VERSION 3.16)\nproject(tidal NONE)\ninstall(PROGRAMS tidal.sh DESTINATION bin RENAME tidal)\n",
        )
        .unwrap();
        git(&built, &["add", "."]);
        git(&built, &["commit", "-q", "-m", "one"]);
        let tidal = git(&built, &["rev-parse", "HEAD"]);
        (drift, tidal)
    }

    fn recipe(&self, id: &str, body: &str) {
        let d = self.path(&format!("recipes/{id}"));
        fs::create_dir_all(&d).unwrap();
        fs::write(d.join("shell.toml"), body).unwrap();
    }

    fn standard(&self) -> (String, String) {
        let (drift, tidal) = self.repos();
        self.recipe(
            "drift",
            &format!(
                "id = \"drift\"\nname = \"Drift\"\nrepo = \"file://{}\"\ncommit = \"{drift}\"\nbuild = \"qml\"\nrun = \"ui\"\n\
                 needs = [\"quickshell\", \"cliphist\"]\nown = [\"~/.config/drift\"]\n\
                 [[unhook]]\nfile = \"~/.config/hypr/hyprland.conf\"\nmarker = \"drift/shortcuts\"\n",
                self.path("repos/drift").display()
            ),
        );
        self.recipe(
            "tidal",
            &format!(
                "id = \"tidal\"\nname = \"Tidal\"\nrepo = \"file://{}\"\ncommit = \"{tidal}\"\nbuild = \"cmake\"\nrun = \"bin/tidal\"\nneeds = [\"quickshell\"]\n",
                self.path("repos/tidal").display()
            ),
        );
        (drift, tidal)
    }

    fn origamid(&self, args: &[&str], packages: &str) -> (bool, String) {
        let out = Command::new(env!("CARGO_BIN_EXE_origamid"))
            .args(args)
            .env("HOME", self.path("home"))
            .env("ORIGAMI_SHELLS", self.path("recipes"))
            .env("ORIGAMI_MODULES", self.path("no-modules"))
            .env("ORIGAMI_RELOAD_LOG", self.path("log"))
            .env("ORIGAMI_FAKE_PACKAGES", packages)
            .env("ORIGAMI_HOST", "omarchy")
            .env_remove("XDG_CONFIG_HOME")
            .env_remove("XDG_STATE_HOME")
            .env_remove("XDG_DATA_HOME")
            .env_remove("XDG_CACHE_HOME")
            .output()
            .unwrap();
        let text = format!(
            "{}{}",
            String::from_utf8_lossy(&out.stdout),
            String::from_utf8_lossy(&out.stderr)
        );
        (out.status.success(), text)
    }

    fn ok(&self, args: &[&str]) -> String {
        let (ok, text) = self.origamid(args, "quickshell cliphist");
        assert!(ok, "origamid {args:?}: {text}");
        text
    }

    fn list(&self) -> serde_json::Value {
        serde_json::from_str(&self.ok(&["shell", "list"])).unwrap()
    }

    fn snapshot(&self) -> BTreeMap<PathBuf, Option<Vec<u8>>> {
        fn walk(root: &Path, dir: &Path, out: &mut BTreeMap<PathBuf, Option<Vec<u8>>>) {
            for e in fs::read_dir(dir).unwrap() {
                let p = e.unwrap().path();
                let rel = p.strip_prefix(root).unwrap().to_path_buf();
                if p.is_dir() {
                    out.insert(rel, None);
                    walk(root, &p, out);
                } else {
                    out.insert(rel, Some(fs::read(&p).unwrap()));
                }
            }
        }
        let mut out = BTreeMap::new();
        walk(&self.path("home"), &self.path("home"), &mut out);
        out
    }
}

#[test]
fn missing_packages_stop_it_before_anything_is_fetched() {
    let w = World::new();
    w.standard();
    let shells = w.list();
    let drift = shells
        .as_array()
        .unwrap()
        .iter()
        .find(|s| s["id"] == "drift")
        .unwrap()
        .clone();
    assert_eq!(drift["installed"], false);
    let (ok, text) = w.origamid(&["shell", "install", "drift"], "quickshell");
    assert!(!ok);
    assert!(
        text.contains("needs these packages first: cliphist"),
        "{text}"
    );
    assert!(!w.path("home/.local/share/origami/shells/drift").exists());
    let (_, list) = w.origamid(&["shell", "list"], "quickshell");
    assert!(
        list.contains("\"missing\": [\n      \"cliphist\""),
        "{list}"
    );
}

#[test]
fn a_shell_comes_and_goes_without_a_trace() {
    let w = World::new();
    let (drift, _) = w.standard();
    let before = w.snapshot();

    let out = w.ok(&["shell", "install", "drift", "--got", "cliphist"]);
    assert!(
        out.contains(&format!("installed Drift at {}", &drift[..12])),
        "{out}"
    );
    let src = w.path("home/.local/share/origami/shells/drift/current/src");
    // The pinned commit, not the newer one, and no git history kept.
    assert_eq!(
        fs::read_to_string(src.join("ui/shell.qml")).unwrap(),
        "import Quickshell\nShellRoot {}\n"
    );
    assert!(!src.join(".git").exists());

    w.ok(&["shell", "start", "drift"]);
    assert_eq!(w.list()[0]["running"], true);
    w.ok(&["shell", "at-login", "drift", "on"]);
    let autostart = w.path("home/.config/autostart/origami-shell-drift.desktop");
    assert!(fs::read_to_string(&autostart)
        .unwrap()
        .contains("Exec=origamid shell start drift"));

    // What the shell does on its own while it runs: its settings folder, and
    // a line in the user's config sourcing its shortcuts.
    fs::create_dir_all(w.path("home/.config/drift")).unwrap();
    fs::write(w.path("home/.config/drift/settings.json"), "{}").unwrap();
    let conf = w.path("home/.config/hypr/hyprland.conf");
    let mut text = fs::read_to_string(&conf).unwrap();
    text.push_str("source = ~/.config/drift/shortcuts.conf\n");
    fs::write(&conf, &text).unwrap();
    // And a line of the user's own after it, which must stay.
    text.push_str("bind = SUPER, X, exec, foot\n");
    fs::write(&conf, &text).unwrap();

    assert_eq!(w.ok(&["shell", "leftovers", "drift"]).trim(), "cliphist");
    let out = w.ok(&["shell", "remove", "drift"]);
    assert!(out.contains("stopped drift"), "{out}");
    assert!(out.contains("deleted ~/.config/drift"), "{out}");
    assert!(
        out.contains("took 1 line of Drift out of ~/.config/hypr/hyprland.conf"),
        "{out}"
    );
    assert_eq!(
        fs::read_to_string(&conf).unwrap(),
        "# mine\nmonitor = , preferred, auto, 1\nbind = SUPER, X, exec, foot\n"
    );
    // Put the user's own line back out to compare with the start.
    fs::write(&conf, "# mine\nmonitor = , preferred, auto, 1\n").unwrap();
    w.ok(&["uninstall"]);
    assert_eq!(w.snapshot(), before);
}

#[test]
fn built_shells_run_from_their_own_prefix() {
    let w = World::new();
    w.standard();
    let out = w.ok(&["shell", "install", "tidal"]);
    assert!(out.contains("built Tidal"), "{out}");
    let exe = w.path("home/.local/share/origami/shells/tidal/current/prefix/bin/tidal");
    assert!(exe.is_file());
    assert!(!w
        .path("home/.local/share/origami/shells/tidal/current/build")
        .exists());
    // Installed again at the same commit: nothing to do.
    assert!(w
        .ok(&["shell", "install", "tidal"])
        .contains("already installed"));
    w.ok(&["uninstall"]);
    assert!(!w.path("home/.local/share/origami").exists());
}

#[test]
fn only_the_pinned_commit_is_ever_installed() {
    let w = World::new();
    w.repos();
    w.recipe(
        "ghost",
        &format!(
            "id = \"ghost\"\nname = \"Ghost\"\nrepo = \"file://{}\"\ncommit = \"{}\"\nbuild = \"qml\"\nrun = \"ui\"\n",
            w.path("repos/drift").display(),
            "0123456789abcdef0123456789abcdef01234567"
        ),
    );
    let (ok, text) = w.origamid(&["shell", "install", "ghost"], "");
    assert!(!ok, "{text}");
    assert!(!w
        .path("home/.local/share/origami/shells/ghost/current")
        .exists());
    assert!(!w
        .path("home/.local/share/origami/shells/ghost/next")
        .exists());
}

#[test]
fn recipes_that_could_reach_further_are_ignored() {
    let w = World::new();
    w.recipe(
        "sly",
        "id = \"sly\"\nname = \"Sly\"\nrepo = \"--upload-pack=touch /tmp/x\"\ncommit = \"0123456789abcdef0123456789abcdef01234567\"\nbuild = \"qml\"\nrun = \".\"\n",
    );
    w.recipe(
        "wander",
        "id = \"wander\"\nname = \"Wander\"\nrepo = \"https://github.com/a/b\"\ncommit = \"0123456789abcdef0123456789abcdef01234567\"\nbuild = \"qml\"\nrun = \"../../etc\"\n",
    );
    w.recipe(
        "greedy",
        "id = \"greedy\"\nname = \"Greedy\"\nrepo = \"https://github.com/a/b\"\ncommit = \"0123456789abcdef0123456789abcdef01234567\"\nbuild = \"qml\"\nrun = \".\"\nneeds = [\"--noconfirm\"]\n",
    );
    assert_eq!(w.list(), serde_json::json!([]));
}

#[test]
fn tide_removal_preserves_standalone_settings() {
    let w = World::new();
    let home = w.path("home");
    let managed = home.join(".local/share/origami/shells/tide-island");
    let state = home.join(".local/state/origami");
    let standalone = home.join(".config/tide-island");
    for path in [
        &managed.join("home/.config/tide-island"),
        &state,
        &standalone,
    ] {
        fs::create_dir_all(path).unwrap();
    }
    fs::write(standalone.join("settings.json"), "mine").unwrap();
    let conf = home.join(".config/hypr/hyprland.conf");
    let shortcut = "source = ~/.config/tide-island/hyprland-shortcuts.conf\n";
    fs::write(&conf, shortcut).unwrap();
    let shell = |args: &[&str]| {
        let out = Command::new(env!("CARGO_BIN_EXE_origamid"))
            .arg("shell")
            .args(args)
            .env("HOME", &home)
            .env_remove("ORIGAMI_SHELLS")
            .env("ORIGAMI_RELOAD_LOG", w.path("log"))
            .env("ORIGAMI_FAKE_PACKAGES", "quickshell")
            .env("ORIGAMI_HOST", "omarchy")
            .env_remove("XDG_STATE_HOME")
            .env_remove("XDG_DATA_HOME")
            .env_remove("XDG_CONFIG_HOME")
            .output()
            .unwrap();
        assert!(
            out.status.success(),
            "{}",
            String::from_utf8_lossy(&out.stderr)
        );
        String::from_utf8(out.stdout).unwrap()
    };
    let list: serde_json::Value = serde_json::from_str(&shell(&["list"])).unwrap();
    assert_eq!(list, serde_json::json!([]));
    fs::write(
        state.join("shells.json"),
        serde_json::json!({"shells":[{"id":"tide-island","commit":"b8932f4a45ef1ab9b3d4b4807e37c010d457a334"}]}).to_string(),
    )
    .unwrap();
    shell(&["remove", "tide-island"]);
    assert!(!managed.exists());
    assert_eq!(
        fs::read_to_string(standalone.join("settings.json")).unwrap(),
        "mine"
    );
    assert_eq!(fs::read_to_string(conf).unwrap(), shortcut);
}

#[test]
fn install_rejects_a_redirected_shell_directory() {
    let w = World::new();
    w.standard();
    let shells = w.path("home/.local/share/origami/shells");
    fs::create_dir_all(&shells).unwrap();
    fs::create_dir_all(w.path("external/next")).unwrap();
    std::os::unix::fs::symlink(w.path("external"), shells.join("tidal")).unwrap();
    let (ok, message) = w.origamid(&["shell", "install", "tidal"], "quickshell cliphist");
    assert!(!ok && message.contains("symbolic link"), "{message}");
    assert!(w.path("external/next").exists());
}

#[test]
fn command_import_pins_and_removes_a_private_shell() {
    let w = World::new();
    w.repos();
    let repo = w.path("repos/drift");
    fs::write(repo.join("shell.qml"), "// reviewed").unwrap();
    git(&repo, &["add", "."]);
    git(&repo, &["commit", "-qm", "review"]);
    fs::write(
        w.path("home/.gitconfig"),
        format!(
            "[url \"file://{}\"]\n insteadOf = https://github.com/test/drift\n",
            repo.display()
        ),
    )
    .unwrap();
    let preview = w.ok(&["shell", "check", "gh repo clone test/drift"]);
    let hash = preview.split_whitespace().nth(1).unwrap();
    assert_eq!(hash, git(&repo, &["rev-parse", "HEAD"]));
    fs::write(repo.join("shell.qml"), "// changed").unwrap();
    git(&repo, &["commit", "-qam", "later"]);
    w.ok(&["shell", "import", "test/drift", hash]);
    let dir = w.path("home/.local/share/origami/shells/drift");
    assert_eq!(
        fs::read_to_string(dir.join("current/src/shell.qml")).unwrap(),
        "// reviewed"
    );
    assert_eq!(w.list()[0]["commit"], hash);
    w.ok(&["shell", "remove", "drift"]);
    assert!(!dir.exists());
    assert_eq!(w.list(), serde_json::json!([]));
}

#[test]
fn custom_launcher_and_nested_shell_are_managed() {
    use std::os::unix::fs::PermissionsExt;
    let w = World::new();
    w.repos();
    let repo = w.path("repos/drift");
    let launcher = repo.join("ui/start");
    fs::write(&launcher, "#!/bin/sh\nexit 1\n").unwrap();
    fs::set_permissions(&launcher, fs::Permissions::from_mode(0o755)).unwrap();
    git(&repo, &["add", "."]);
    git(&repo, &["commit", "-qm", "launcher"]);
    let hash = git(&repo, &["rev-parse", "HEAD"]);
    fs::write(
        w.path("home/.gitconfig"),
        format!(
            "[url \"file://{}\"]\n insteadOf = https://github.com/test/drift\n",
            repo.display()
        ),
    )
    .unwrap();
    w.ok(&["shell", "import", "test/drift", &hash]);
    let dir = w.path("home/.local/share/origami/shells/drift");
    assert!(dir.join("current/src/ui/shell.qml").is_file());
    for bad in ["../start", "/bin/sh", "ui/missing"] {
        assert!(
            !w.origamid(
                &["shell", "import", &format!("test/drift#{bad}"), &hash],
                ""
            )
            .0
        );
    }
    w.ok(&["shell", "check", "test/drift#ui/start"]);
    w.ok(&["shell", "import", "test/drift#ui/start", &hash]);
    assert_eq!(w.list()[0]["description"], "Launcher: ui/start");
    w.ok(&["shell", "remove", "drift"]);
    assert!(!dir.exists());
}

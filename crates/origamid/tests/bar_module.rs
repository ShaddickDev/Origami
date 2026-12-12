//! The shipped `origami.bar` module, driven through the CLI in a made-up home:
//! its parts follow the Bar page's settings, and removing it leaves nothing.

use std::collections::BTreeMap;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

struct Home {
    dir: tempfile::TempDir,
    omarchy: bool,
}

impl Home {
    /// `omarchy`: whether the made-up home looks like Omarchy.
    fn new(omarchy: bool) -> Home {
        let dir = tempfile::tempdir().unwrap();
        fs::create_dir_all(dir.path().join(".config/autostart")).unwrap();
        fs::write(
            dir.path().join(".config/autostart/other.desktop"),
            "[Desktop Entry]\n",
        )
        .unwrap();
        if omarchy {
            fs::create_dir_all(dir.path().join(".local/share/omarchy")).unwrap();
        }
        Home { dir, omarchy }
    }

    fn path(&self, rel: &str) -> PathBuf {
        self.dir.path().join(rel)
    }

    fn run(&self, args: &[&str]) -> String {
        let modules = Path::new(env!("CARGO_MANIFEST_DIR")).join("../../modules");
        let out = Command::new(env!("CARGO_BIN_EXE_origamid"))
            .args(args)
            .env("HOME", self.dir.path())
            .env("ORIGAMI_MODULES", modules)
            .env("ORIGAMI_RELOAD_LOG", self.dir.path().join("reloads"))
            .env(
                "ORIGAMI_HOST",
                if self.omarchy { "omarchy" } else { "plain" },
            )
            .env_remove("XDG_CONFIG_HOME")
            .env_remove("XDG_STATE_HOME")
            .env_remove("XDG_DATA_HOME")
            .env_remove("XDG_CACHE_HOME")
            .output()
            .unwrap();
        assert!(
            out.status.success(),
            "origamid {args:?} failed: {}",
            String::from_utf8_lossy(&out.stderr)
        );
        String::from_utf8_lossy(&out.stdout).into_owned()
    }

    fn set(&self, key: &str, on: bool) {
        let dir = self.path(".config/origami");
        fs::create_dir_all(&dir).unwrap();
        fs::write(
            dir.join("settings.json"),
            format!("{{\"{key}\": {on}, \"bar.style\": \"island\"}}\n"),
        )
        .unwrap();
    }

    fn reloads(&self) -> Vec<String> {
        let r = fs::read_to_string(self.path("reloads")).unwrap_or_default();
        let _ = fs::remove_file(self.path("reloads"));
        r.lines().map(String::from).collect()
    }

    /// Every file and folder under the home, with its contents.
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
        walk(self.dir.path(), self.dir.path(), &mut out);
        out.remove(Path::new("reloads"));
        out
    }
}

const FLAG: &str = ".local/state/omarchy/toggles/bar-off";
const AUTOSTART: &str = ".config/autostart/origami-bar.desktop";

#[test]
fn shipped_bar_is_offered() {
    let home = Home::new(true);
    let out = home.run(&["module", "available"]);
    assert!(out.contains("origami.bar"), "{out}");
}

#[test]
fn bar_parts_follow_the_settings_and_leave_no_trace() {
    let home = Home::new(true);
    let before = home.snapshot();

    // Untouched settings: Omarchy's bar hides by default.
    home.run(&["module", "add", "origami.bar"]);
    assert!(home.path(AUTOSTART).is_file());
    assert!(home.path(FLAG).is_file());
    assert_eq!(
        home.reloads(),
        [
            "omarchy-shell -q omarchy.bar syncHidden",
            "start origami-bar"
        ]
    );

    // "Hide Omarchy's bar" off: only the flag goes.
    home.set("bar.hideOmarchyBar", false);
    home.run(&["module", "sync"]);
    assert!(!home.path(FLAG).exists());
    assert!(
        !home.path(".local/state/omarchy").exists(),
        "the folders it made go too"
    );
    assert!(home.path(AUTOSTART).is_file());
    assert_eq!(home.reloads().len(), 2);

    // Nothing changed: sync does nothing, and tells no one.
    let out = home.run(&["module", "sync"]);
    assert!(out.contains("nothing to change"), "{out}");
    assert!(home.reloads().is_empty());

    home.set("bar.hideOmarchyBar", true);
    home.run(&["module", "sync"]);
    assert!(home.path(FLAG).is_file());

    home.run(&["module", "remove", "origami.bar"]);
    assert!(home.reloads().contains(&"stop origami-bar".to_string()));
    fs::remove_dir_all(home.path(".config/origami")).unwrap();
    home.run(&["uninstall"]);
    assert_eq!(home.snapshot(), before);
}

#[test]
fn a_bar_you_had_hidden_stays_hidden() {
    let home = Home::new(true);
    fs::create_dir_all(home.path(".local/state/omarchy/toggles")).unwrap();
    fs::write(home.path(FLAG), "").unwrap();
    home.run(&["module", "add", "origami.bar"]);
    home.run(&["module", "remove", "origami.bar"]);
    assert!(
        home.path(FLAG).is_file(),
        "the flag you set yourself is kept"
    );
}

#[test]
fn off_omarchy_the_flag_is_never_written() {
    let home = Home::new(false);
    home.run(&["module", "add", "origami.bar"]);
    assert!(home.path(AUTOSTART).is_file());
    assert!(!home.path(".local/state/omarchy").exists());
}

#[test]
fn spotlight_starts_at_login_and_leaves_no_trace() {
    let home = Home::new(true);
    let before = home.snapshot();
    let out = home.run(&["module", "available"]);
    assert!(out.contains("origami.spotlight"), "{out}");

    home.run(&["module", "add", "origami.spotlight"]);
    assert!(home
        .path(".config/autostart/origami-spotlight.desktop")
        .is_file());
    assert_eq!(home.reloads(), ["start origami-spotlight"]);
    // Its key lives in Hyprland only while it runs: no Hyprland file appears.
    assert!(!home.path(".config/hypr").exists());

    home.run(&["module", "remove", "origami.spotlight"]);
    assert_eq!(home.reloads(), ["stop origami-spotlight"]);
    home.run(&["uninstall"]);
    assert_eq!(home.snapshot(), before);
}

//! Wallpaper colours with a fake Matugen and a fake Omarchy: Origami-only
//! palettes, the made theme coming and going, and the user's own theme pick
//! winning.

use std::fs;
use std::os::unix::fs::PermissionsExt;
use std::path::{Path, PathBuf};
use std::sync::Mutex;

use origamid::colors::{Colors, Mode, THEME};
use origamid::desktop::Desktop;
use origamid::Ctx;

/// Matugen is named by a variable, so one test at a time.
static ONE: Mutex<()> = Mutex::new(());

struct World {
    _dir: tempfile::TempDir,
    root: PathBuf,
    home: PathBuf,
}

fn script(path: &Path, body: &str) {
    fs::write(path, format!("#!/bin/bash\n{body}")).unwrap();
    fs::set_permissions(path, fs::Permissions::from_mode(0o755)).unwrap();
}

impl World {
    fn new() -> World {
        let dir = tempfile::tempdir().unwrap();
        let root = dir.path().to_path_buf();
        let home = root.join("home");
        let theme = root.join("omarchy/themes/tokyo-night");
        fs::create_dir_all(theme.join("backgrounds")).unwrap();
        fs::write(
            theme.join("colors.toml"),
            "accent = \"#7aa2f7\"\nbackground = \"#1a1b26\"\n",
        )
        .unwrap();
        fs::write(theme.join("backgrounds/1-night.jpg"), "night").unwrap();
        let current = home.join(".local/state/omarchy/current");
        fs::create_dir_all(current.join("theme")).unwrap();
        fs::write(current.join("theme.name"), "tokyo-night\n").unwrap();
        fs::create_dir_all(home.join("Pictures")).unwrap();
        fs::write(home.join("Pictures/sea.jpg"), "sea").unwrap();
        std::os::unix::fs::symlink(home.join("Pictures/sea.jpg"), current.join("background"))
            .unwrap();
        // Matugen: one palette per mode, and the arguments it was given.
        let colors =
            |c: &str| format!(r##"{{"dark":{{"color":"{c}"}},"light":{{"color":"#fafafa"}}}}"##);
        let roles: Vec<String> = [
            ("primary", "#ffb3ae"),
            ("surface", "#1a1111"),
            ("on_surface", "#f1dedd"),
            ("primary_container", "#733330"),
            ("on_primary_container", "#ffdad7"),
            ("outline", "#a08c8a"),
            ("surface_container_lowest", "#140c0b"),
            ("surface_container_high", "#322827"),
            ("on_surface_variant", "#d8c2bf"),
            ("error", "#ffb4ab"),
        ]
        .iter()
        .map(|(r, c)| format!(r#""{r}":{}"#, colors(c)))
        .collect();
        script(
            &root.join("matugen"),
            &format!(
                "echo \"$*\" >> {}\ncat <<'JSON'\n{{\"colors\":{{{}}}}}\nJSON\n",
                root.join("matugen.log").display(),
                roles.join(",")
            ),
        );
        // Omarchy: lists its one theme and logs what it's asked, with
        // whether the background is to stay.
        script(
            &root.join("omarchy-cmd"),
            &format!(
                "echo \"$* skip=${{OMARCHY_THEME_SKIP_BACKGROUND:-0}}\" >> {log}\n\
                 if [[ \"$1 $2\" == 'theme list' ]]; then echo tokyo-night; ls {user} 2>/dev/null; fi\n\
                 if [[ \"$1 $2\" == 'theme set' ]]; then echo \"$3\" > {current}/theme.name; fi\n",
                log = root.join("omarchy.log").display(),
                user = home.join(".config/omarchy/themes").display(),
                current = current.display()
            ),
        );
        std::env::set_var("ORIGAMI_MATUGEN", root.join("matugen"));
        World {
            _dir: dir,
            root,
            home,
        }
    }

    fn colors(&self) -> Colors {
        Colors::new(
            Ctx::for_home(&self.home),
            Desktop::at(
                self.home.clone(),
                self.root.join("omarchy"),
                Some(self.root.join("omarchy-cmd")),
                self.root.join("uptime"),
            ),
        )
    }

    fn log(&self, which: &str) -> String {
        fs::read_to_string(self.root.join(which)).unwrap_or_default()
    }
}

#[test]
fn origami_alone_takes_the_wallpapers_colours() {
    let _one = ONE.lock().unwrap_or_else(|e| e.into_inner());
    let w = World::new();
    let c = w.colors();
    c.set_mode(Mode::Origami, &[]).unwrap();
    let text = fs::read_to_string(c.published()).unwrap();
    assert!(text.contains("accent = \"#ffb3ae\""), "{text}");
    assert!(text.contains("mode = \"dark\""));
    let m = w.log("matugen.log");
    assert!(
        m.contains("sea.jpg") && m.contains("--dry-run") && m.contains("--mode dark"),
        "{m}"
    );
    // The user's own Matugen config is never read.
    assert!(m.contains(
        &w.home
            .join(".cache/origami/matugen.toml")
            .display()
            .to_string()
    ));
    assert!(
        !w.log("omarchy.log").contains("theme set"),
        "Omarchy's theme is left alone"
    );
    assert_eq!(c.status().palette["accent"], "#ffb3ae");

    // Same picture: nothing to do. Another: remade.
    assert!(c.sync(false).unwrap().is_empty());
    let link = w.home.join(".local/state/omarchy/current/background");
    fs::write(w.home.join("Pictures/hill.jpg"), "hill").unwrap();
    fs::remove_file(&link).unwrap();
    std::os::unix::fs::symlink(w.home.join("Pictures/hill.jpg"), &link).unwrap();
    assert_eq!(c.sync(false).unwrap().len(), 1);
    assert!(w.log("matugen.log").contains("hill.jpg"));

    c.set_mode(Mode::Off, &[]).unwrap();
    assert!(!c.published().exists());
}

#[test]
fn everything_makes_a_theme_and_gives_it_back() {
    let _one = ONE.lock().unwrap_or_else(|e| e.into_inner());
    let w = World::new();
    let c = w.colors();
    c.set_mode(Mode::Everything, &["matugen".into()]).unwrap();
    let dir = w.home.join(".config/omarchy/themes").join(THEME);
    assert!(fs::read_to_string(dir.join("colors.toml"))
        .unwrap()
        .contains("#ffb3ae"));
    // It cycles through the old theme's backgrounds, and has the one on screen.
    assert!(dir.join("backgrounds/1-night.jpg").exists());
    assert!(dir.join("backgrounds/sea.jpg").exists());
    assert!(w
        .log("omarchy.log")
        .contains(&format!("theme set {THEME} skip=1")));

    c.set_mode(Mode::Off, &[]).unwrap();
    assert!(
        w.log("omarchy.log")
            .ends_with("theme set tokyo-night skip=0\n"),
        "{}",
        w.log("omarchy.log")
    );
    assert!(!dir.exists());
    assert_eq!(c.status().mode, Mode::Off);
}

#[test]
fn picking_another_theme_wins() {
    let _one = ONE.lock().unwrap_or_else(|e| e.into_inner());
    let w = World::new();
    let c = w.colors();
    c.set_mode(Mode::Everything, &[]).unwrap();
    fs::write(
        w.home.join(".local/state/omarchy/current/theme.name"),
        "catppuccin\n",
    )
    .unwrap();
    let said = c.sync(false).unwrap();
    assert!(said[0].contains("another theme was picked"), "{said:?}");
    assert_eq!(c.status().mode, Mode::Off);
    assert!(!w.home.join(".config/omarchy/themes").join(THEME).exists());
    assert!(
        !w.log("omarchy.log").contains("theme set tokyo-night"),
        "the user's pick stays"
    );
}

#[test]
fn removing_origami_takes_the_made_theme_with_it() {
    let _one = ONE.lock().unwrap_or_else(|e| e.into_inner());
    let w = World::new();
    let c = w.colors();
    c.set_mode(Mode::Everything, &[]).unwrap();
    let report = c.leave().unwrap();
    assert!(
        report
            .iter()
            .any(|l| l.contains("back to the theme tokyo-night")),
        "{report:?}"
    );
    assert!(!w.home.join(".config/omarchy/themes").join(THEME).exists());
}

#[test]
fn a_new_background_is_followed_at_once() {
    let _one = ONE.lock().unwrap_or_else(|e| e.into_inner());
    let w = World::new();
    w.colors().set_mode(Mode::Origami, &[]).unwrap();
    let (tx, rx) = std::sync::mpsc::channel();
    let home = w.home.clone();
    let root = w.root.clone();
    std::thread::spawn(move || {
        let make = || {
            Ok(Colors::new(
                Ctx::for_home(&home),
                Desktop::at(
                    home.clone(),
                    root.join("omarchy"),
                    Some(root.join("omarchy-cmd")),
                    root.join("uptime"),
                ),
            ))
        };
        origamid::colors::follow(&home, &make, &|| {
            let _ = tx.send(());
        });
    });
    std::thread::sleep(std::time::Duration::from_millis(200));
    // What `omarchy theme bg set` does: a new link in place of the old.
    let link = w.home.join(".local/state/omarchy/current/background");
    fs::write(w.home.join("Pictures/hill.jpg"), "hill").unwrap();
    let next = link.with_file_name("background.new");
    std::os::unix::fs::symlink(w.home.join("Pictures/hill.jpg"), &next).unwrap();
    fs::rename(&next, &link).unwrap();
    rx.recv_timeout(std::time::Duration::from_secs(5))
        .expect("the new background was followed");
    assert!(w.log("matugen.log").contains("hill.jpg"));
}

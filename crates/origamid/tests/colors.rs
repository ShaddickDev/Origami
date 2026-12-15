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
            ("source_color", "#184b7d"),
            ("primary", "#ffb3ae"),
            ("on_primary", "#561e1a"),
            ("surface", "#1a1111"),
            ("on_surface", "#f1dedd"),
            ("primary_container", "#733330"),
            ("on_primary_container", "#ffdad7"),
            ("outline", "#a08c8a"),
            ("outline_variant", "#534341"),
            ("surface_container_lowest", "#140c0b"),
            ("surface_container_low", "#231918"),
            ("surface_container", "#271d1c"),
            ("surface_container_high", "#322827"),
            ("on_surface_variant", "#d8c2bf"),
            ("error", "#ffb4ab"),
            ("on_error", "#690005"),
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
    // Chromium browser seed comes from Matugen's source_color (24,75,125),
    // not near-black background.
    assert_eq!(
        fs::read_to_string(dir.join("chromium.theme"))
            .unwrap()
            .trim(),
        "24,75,125"
    );
    // Matugen 4.x requires `[templates]` in the config file.
    assert!(
        fs::read_to_string(w.home.join(".cache/origami/matugen.toml"))
            .unwrap()
            .contains("[templates]")
    );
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

#[test]
fn matugen_app_colours_drive_gtk_qt_and_browser_policy() {
    let _one = ONE.lock().unwrap_or_else(|e| e.into_inner());
    let w = World::new();
    let current_theme = w.home.join(".local/state/omarchy/current/theme");
    fs::write(
        current_theme.join("colors.toml"),
        "mode = \"dark\"\nbackground = \"#1a1b26\"\nforeground = \"#c0caf5\"\naccent = \"#7aa2f7\"\n",
    )
    .unwrap();
    fs::create_dir_all(w.home.join(".config/origami")).unwrap();
    fs::write(
        w.home.join(".config/origami/settings.json"),
        r#"{"apps.scheme": "matugen", "apps.matugenSource": "wallpaper", "apps.matugenType": "vibrant", "apps.browser": true}"#,
    )
    .unwrap();
    fs::create_dir_all(w.home.join(".config/qtengine")).unwrap();
    fs::write(
        w.home.join(".config/qtengine/config.json"),
        "{\n  \"theme\": {\n    \"colorScheme\": \"~/.local/state/omarchy/current/theme/qtengine.colors\"\n  }\n}\n",
    )
    .unwrap();

    let browser_log = w.root.join("browser.log");
    let fake_browser = w.root.join("browser-policy");
    script(
        &fake_browser,
        &format!("echo \"$1\" >> {}\n", browser_log.display()),
    );

    let run = |args: &[&str]| {
        let out = std::process::Command::new(env!("CARGO_BIN_EXE_origamid"))
            .args(args)
            .env("HOME", &w.home)
            .env("ORIGAMI_HOST", "omarchy")
            .env("ORIGAMI_MATUGEN", w.root.join("matugen"))
            .env("ORIGAMI_BROWSER_POLICY", &fake_browser)
            .env("ORIGAMI_RELOAD_LOG", w.root.join("reloads.log"))
            .env("ORIGAMI_MODULES", format!("{}/../../modules", env!("CARGO_MANIFEST_DIR")))
            .env_remove("XDG_CONFIG_HOME")
            .env_remove("XDG_STATE_HOME")
            .env_remove("XDG_DATA_HOME")
            .env_remove("XDG_CACHE_HOME")
            .output()
            .unwrap();
        assert!(
            out.status.success(),
            "origamid {:?} failed:\n{}",
            args,
            String::from_utf8_lossy(&out.stderr)
        );
    };

    run(&["module", "add", "origami.apps"]);

    // GTK 4 receives full Material 3 tonal roles from Matugen.
    let gtk4 = fs::read_to_string(w.home.join(".config/gtk-4.0/gtk.css")).unwrap();
    assert!(gtk4.contains("@define-color window_bg_color #1a1111;"), "{gtk4}");
    assert!(gtk4.contains("@define-color view_bg_color #140c0b;"), "{gtk4}");
    assert!(gtk4.contains("@define-color headerbar_bg_color #271d1c;"), "{gtk4}");
    assert!(gtk4.contains("@define-color sidebar_bg_color #231918;"), "{gtk4}");
    assert!(gtk4.contains("@define-color popover_bg_color #322827;"), "{gtk4}");
    assert!(gtk4.contains("@define-color accent_bg_color #ffb3ae;"), "{gtk4}");
    assert!(gtk4.contains("@define-color accent_fg_color #561e1a;"), "{gtk4}");

    // Qt receives the same Material 3 tonal surfaces.
    let qt = fs::read_to_string(w.home.join(".config/qtengine/origami.colors")).unwrap();
    assert!(qt.contains("[Colors:Window]\nBackgroundNormal=26,17,17\n"), "{qt}");
    assert!(qt.contains("[Colors:View]\nBackgroundNormal=20,12,11\n"), "{qt}");
    assert!(qt.contains("[Colors:Selection]\nBackgroundNormal=255,179,174\n"), "{qt}");

    // The dummy image cannot be averaged, so tint the dark surface with the fallback primary.
    let blog = fs::read_to_string(&browser_log).unwrap();
    assert_eq!(blog.lines().collect::<Vec<_>>(), vec!["432e2d"]);

    // Matugen ran only once (cache reused across gtk3, gtk4, qt, browser reload).
    let mlog = w.log("matugen.log");
    assert_eq!(mlog.lines().count(), 1, "expected 1 cached matugen call, got:\n{mlog}");
    assert!(mlog.contains("--type scheme-vibrant"), "{mlog}");

    // Turning off origami.apps restores the Omarchy theme's browser colour (`1a1b26`).
    run(&["module", "disable", "origami.apps"]);
    let blog = fs::read_to_string(&browser_log).unwrap();
    assert_eq!(blog.lines().collect::<Vec<_>>(), vec!["432e2d", "1a1b26"]);
}

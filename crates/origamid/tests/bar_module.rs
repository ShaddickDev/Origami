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
        self.run_on(None, args)
    }

    /// As `run`, in a session of the given compositor ("niri" or "mango").
    fn run_on(&self, compositor: Option<&str>, args: &[&str]) -> String {
        let modules = Path::new(env!("CARGO_MANIFEST_DIR")).join("../../modules");
        let out = Command::new(env!("CARGO_BIN_EXE_origamid"))
            .args(args)
            .env("HOME", self.dir.path())
            .env("ORIGAMI_MODULES", modules)
            .env("ORIGAMI_RELOAD_LOG", self.dir.path().join("reloads"))
            // A made-up Origami Liquid, present only once a test builds it.
            .env(
                "ORIGAMI_LIQUID",
                self.dir.path().join("lib/origami-liquid.so"),
            )
            .env(
                "ORIGAMI_HOST",
                if self.omarchy { "omarchy" } else { "plain" },
            )
            .env_remove("XDG_CONFIG_HOME")
            .env_remove("XDG_STATE_HOME")
            .env_remove("XDG_DATA_HOME")
            .env_remove("XDG_CACHE_HOME")
            .env("ORIGAMI_NIRI_VERSION", "niri 26.04")
            .envs(session(compositor))
            .output()
            .unwrap();
        assert!(
            out.status.success(),
            "origamid {args:?} failed: {}",
            String::from_utf8_lossy(&out.stderr)
        );
        String::from_utf8_lossy(&out.stdout).into_owned()
    }

    /// Saves the app's settings as given.
    fn settings(&self, json: &str) {
        let dir = self.path(".config/origami");
        fs::create_dir_all(&dir).unwrap();
        fs::write(dir.join("settings.json"), json).unwrap();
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

/// The session variables for a compositor: its own set, the others' cleared
/// (an empty value is no compositor, as origamid reads them). `None` keeps
/// the environment the tests run in.
fn session(compositor: Option<&str>) -> Vec<(&'static str, &'static str)> {
    let Some(c) = compositor else {
        return vec![];
    };
    let mut vars = vec![
        ("HYPRLAND_INSTANCE_SIGNATURE", ""),
        ("NIRI_SOCKET", ""),
        ("MANGO_INSTANCE_SIGNATURE", ""),
        ("XDG_CURRENT_DESKTOP", ""),
    ];
    let own = match c {
        "hyprland" => ("HYPRLAND_INSTANCE_SIGNATURE", "origami-test"),
        "niri" => ("NIRI_SOCKET", "/nonexistent/niri.sock"),
        _ => ("MANGO_INSTANCE_SIGNATURE", "/nonexistent/mango.sock"),
    };
    vars.retain(|(k, _)| *k != own.0);
    vars.push(own);
    vars
}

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

    home.run(&["module", "add", "origami.bar"]);
    assert!(!home.path(AUTOSTART).exists());
    assert!(!home.path(FLAG).exists());
    assert!(!home.reloads().contains(&"start origami-bar".to_string()));
    home.settings(r#"{"bar.position":"bottom"}"#);
    home.run(&["module", "sync"]);
    if home
        .path(".config/omarchy/plugins/origami.bar/Bar.qml")
        .exists()
    {
        let qml =
            fs::read_to_string(home.path(".config/omarchy/plugins/origami.bar/Bar.qml")).unwrap();
        assert!(qml.contains("Math.min(520, span * 0.84)"));
        assert!(qml.contains("(foldPill.island && (!root.foldHide || foldRevealed)) ? foldInput : null"));
        assert!(qml.contains("id: foldDeck"));
        assert!(qml.contains(r#"model: ["Workspaces", "Clock", "System"]"#));
        assert!(qml.contains("property int page: -1"));
        assert_eq!(qml.matches("readonly property var selectedGroup:").count(), 2);
        assert_eq!(qml.matches("id: rightModules").count(), 2);
        assert!(qml.contains("id: foldSections"));
        for page in 0..3 {
            assert_eq!(qml.matches(&format!("foldPill.page === {page}")).count(), 2);
        }
        let shell: serde_json::Value =
            serde_json::from_slice(&fs::read(home.path(".config/omarchy/shell.json")).unwrap())
                .unwrap();
        assert_eq!(shell["bar"]["id"], "origami.bar");
        assert_eq!(shell["bar"]["position"], "bottom");
    }
    assert!(home.run(&["module", "sync"]).contains("nothing to change"));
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

#[test]
fn frames_follow_the_page_through_omarchys_toggles() {
    let home = Home::new(true);
    // Omarchy's own toggles folder already holds one of its flags.
    let toggles = home.path(".local/state/omarchy/toggles/hypr");
    fs::create_dir_all(&toggles).unwrap();
    fs::write(toggles.join("flags.lua"), "-- Omarchy's\n").unwrap();
    let before = home.snapshot();

    home.settings(r#"{"frames.gapsIn": 7, "frames.rounding": 12}"#);
    home.run(&["module", "add", "origami.frames"]);
    let lua = fs::read_to_string(toggles.join("origami-frames.lua")).unwrap();
    assert!(lua.contains("gaps_in = 7,"), "{lua}");
    assert!(lua.contains("rounding = 12,"), "{lua}");
    assert_eq!(home.reloads(), ["hyprctl reload"]);
    // Nothing of the user's Hyprland config is touched.
    assert!(!home.path(".config/hypr").exists());

    // A gap changed on the page is applied by a sync; an unrelated setting isn't.
    home.settings(r#"{"frames.gapsIn": 20, "frames.rounding": 12}"#);
    home.run(&["module", "sync"]);
    let lua = fs::read_to_string(toggles.join("origami-frames.lua")).unwrap();
    assert!(lua.contains("gaps_in = 20,"), "{lua}");
    assert_eq!(home.reloads(), ["hyprctl reload"]);
    home.settings(r#"{"frames.gapsIn": 20, "frames.rounding": 12, "bar.style": "island"}"#);
    home.run(&["module", "sync"]);
    assert!(home.reloads().is_empty());

    home.run(&["module", "remove", "origami.frames"]);
    assert!(!toggles.join("origami-frames.lua").exists());
    assert_eq!(
        fs::read_to_string(toggles.join("flags.lua")).unwrap(),
        "-- Omarchy's\n"
    );
    assert_eq!(home.reloads(), ["hyprctl reload"]);
    home.settings(r#"{"frames.gapsIn": 7, "frames.rounding": 12}"#);
    home.run(&["uninstall"]);
    let mut after = home.snapshot();
    after.retain(|p, _| !p.starts_with(".config/origami"));
    let mut want = before;
    want.retain(|p, _| !p.starts_with(".config/origami"));
    assert_eq!(after, want);
}

#[test]
fn glass_comes_and_goes_with_its_switch() {
    let home = Home::new(true);
    let before = home.snapshot();
    let file = home.path(".local/state/omarchy/toggles/hypr/origami-glass.lua");

    // On by default.
    home.run(&["module", "add", "origami.glass"]);
    let lua = fs::read_to_string(&file).unwrap();
    assert!(lua.contains("origami-bar|origami-spotlight"), "{lua}");
    assert!(lua.contains("opacity = \"0.85 0.85\""), "{lua}");
    assert_eq!(home.reloads(), ["hyprctl reload"]);

    home.settings(r#"{"glass.enabled": false}"#);
    home.run(&["module", "sync"]);
    assert!(!file.exists());
    assert_eq!(home.reloads(), ["hyprctl reload"]);

    home.settings(r#"{"glass.enabled": true, "glass.style": "clear", "glass.opacity": 70}"#);
    home.run(&["module", "sync"]);
    let lua = fs::read_to_string(&file).unwrap();
    assert!(!lua.contains("hl.config"), "{lua}");
    assert!(lua.contains("0.70 0.70"), "{lua}");

    home.run(&["uninstall"]);
    assert!(!file.exists());
    let mut after = home.snapshot();
    after.retain(|p, _| !p.starts_with(".config/origami"));
    assert_eq!(after, before);
}

#[test]
fn hyprland_modules_need_hyprland() {
    let home = Home::new(false);
    let out = home.run(&["module", "available"]);
    assert!(out.contains("origami.frames"), "{out}");
    let res = plain(&home, None)
        .args(["module", "add", "origami.frames"])
        .output()
        .unwrap();
    assert!(!res.status.success());
    assert!(home.reloads().is_empty());
}

/// origamid on a plain host: Omarchy absent, Hyprland running or not.
fn plain(home: &Home, hyprland: Option<&str>) -> Command {
    let mut c = Command::new(env!("CARGO_BIN_EXE_origamid"));
    c.env("HOME", home.dir.path())
        .env(
            "ORIGAMI_MODULES",
            Path::new(env!("CARGO_MANIFEST_DIR")).join("../../modules"),
        )
        .env("ORIGAMI_RELOAD_LOG", home.path("reloads"))
        .env("ORIGAMI_HOST", "plain")
        .env("ORIGAMI_LIQUID", home.path("lib/origami-liquid.so"))
        .env_remove("NIRI_SOCKET")
        .env_remove("XDG_CURRENT_DESKTOP")
        .env_remove("HYPRLAND_INSTANCE_SIGNATURE")
        .env_remove("XDG_CONFIG_HOME")
        .env_remove("XDG_STATE_HOME")
        .env_remove("XDG_DATA_HOME")
        .env_remove("XDG_CACHE_HOME");
    if let Some(sig) = hyprland {
        c.env("HYPRLAND_INSTANCE_SIGNATURE", sig);
    }
    c
}

#[test]
fn hyprland_without_omarchy_is_fed_glass_and_frames_live() {
    let home = Home::new(false);
    let before = home.snapshot();
    let run = |args: &[&str]| {
        let out = plain(&home, Some("test")).args(args).output().unwrap();
        assert!(
            out.status.success(),
            "{}",
            String::from_utf8_lossy(&out.stderr)
        );
    };
    run(&["module", "add", "origami.frames"]);
    // Kept in Origami's own folder, never in a config of the user's.
    let file = home.path(".local/state/origami-hyprland/origami-frames.lua");
    let lua = fs::read_to_string(&file).unwrap();
    assert!(lua.contains("gaps_in = 5"), "{lua}");
    assert!(!home.path(".local/state/omarchy").exists());
    assert!(!home.path(".config/hypr").exists());
    assert_eq!(
        home.reloads(),
        [
            "hyprctl reload",
            "hyprctl eval ~/.local/state/origami-hyprland/origami-frames.lua"
        ]
    );

    run(&["module", "add", "origami.glass"]);
    let glass =
        fs::read_to_string(home.path(".local/state/origami-hyprland/origami-glass.lua")).unwrap();
    assert!(!glass.contains("o.window"), "{glass}");
    assert!(home
        .reloads()
        .contains(&"hyprctl eval ~/.local/state/origami-hyprland/origami-glass.lua".to_string()));

    // Off: a config reload drops it, and only what's still on goes back in.
    run(&["module", "remove", "origami.frames"]);
    assert!(!file.exists());
    assert_eq!(
        home.reloads(),
        [
            "hyprctl reload",
            "hyprctl eval ~/.local/state/origami-hyprland/origami-glass.lua"
        ]
    );
    run(&["uninstall"]);
    let mut after = home.snapshot();
    after.retain(|p, _| !p.starts_with(".config/origami"));
    assert_eq!(after, before);
}

#[test]
fn liquid_glass_loads_origami_liquid_and_lets_it_go() {
    let home = Home::new(true);
    let file = home.path(".local/state/omarchy/toggles/hypr/origami-glass.lua");
    let plugin = home.path("lib/origami-liquid.so");

    // Not built: liquid is a bright frost, and nothing is loaded.
    home.settings(r#"{"glass.style": "liquid"}"#);
    home.run(&["module", "add", "origami.glass"]);
    assert!(!fs::read_to_string(&file)
        .unwrap()
        .contains("hl.plugin.load"));
    let unload = format!("hyprctl plugin unload {}", plugin.display());
    assert_eq!(home.reloads(), ["hyprctl reload"]);

    // Built: the next sync loads it.
    fs::create_dir_all(plugin.parent().unwrap()).unwrap();
    fs::write(&plugin, "not really a plugin").unwrap();
    home.settings(r#"{"glass.style": "liquid", "glass.blur": 13}"#);
    home.run(&["module", "sync"]);
    let lua = fs::read_to_string(&file).unwrap();
    let real = plugin.canonicalize().unwrap();
    assert!(
        lua.contains(&format!("hl.plugin.load(\"{}\")", real.display())),
        "{lua}"
    );
    assert_eq!(home.reloads(), ["hyprctl reload"]);

    // Back to frosted: Hyprland drops it, and Origami makes sure.
    home.settings(r#"{"glass.style": "frosted", "glass.blur": 13}"#);
    home.run(&["module", "sync"]);
    assert!(!fs::read_to_string(&file)
        .unwrap()
        .contains("hl.plugin.load"));
    let unload = unload.replace(&plugin.display().to_string(), &real.display().to_string());
    assert_eq!(home.reloads(), ["hyprctl reload", unload.as_str()]);

    // Liquid again, then the module removed: unloaded with it.
    home.settings(r#"{"glass.style": "liquid", "glass.blur": 13}"#);
    home.run(&["module", "sync"]);
    home.reloads();
    home.run(&["module", "remove", "origami.glass"]);
    assert!(!file.exists());
    assert_eq!(home.reloads(), ["hyprctl reload", unload.as_str()]);
}

#[test]
fn the_flyout_starts_at_login_and_leaves_no_trace() {
    let home = Home::new(true);
    let before = home.snapshot();
    home.run(&["module", "add", "origami.flyout"]);
    assert!(home
        .path(".config/autostart/origami-flyout.desktop")
        .is_file());
    assert_eq!(home.reloads(), ["start origami-flyout"]);
    assert!(!home.path(".config/hypr").exists());
    home.run(&["module", "remove", "origami.flyout"]);
    assert_eq!(home.reloads(), ["stop origami-flyout"]);
    home.run(&["uninstall"]);
    assert_eq!(home.snapshot(), before);
}

#[test]
fn lock_styles_live_in_a_block_of_their_own() {
    let home = Home::new(true);
    let toml = home.path(".config/omarchy/shell.toml");
    fs::create_dir_all(toml.parent().unwrap()).unwrap();
    let mine = "[font]\nbase-size = 13\n";
    fs::write(&toml, mine).unwrap();
    let before = home.snapshot();

    home.settings(r#"{"lock.style": "paper"}"#);
    home.run(&["module", "add", "origami.lock"]);
    let text = fs::read_to_string(&toml).unwrap();
    assert!(text.starts_with(mine), "{text}");
    assert!(
        text.contains("[lock]\nbackground = \"background\"\nbackground-alpha = 1.0\n"),
        "{text}"
    );
    assert!(home.reloads().is_empty());

    // Your own later edit above the block stays when the style changes.
    fs::write(&toml, text.replace("base-size = 13", "base-size = 14")).unwrap();
    home.settings(r#"{"lock.style": "underline"}"#);
    home.run(&["module", "sync"]);
    let text = fs::read_to_string(&toml).unwrap();
    assert!(
        text.starts_with("[font]\nbase-size = 14\n\n# >>> origami: lock"),
        "{text}"
    );
    assert!(text.contains("border-width = 0 0 2 0"), "{text}");
    assert_eq!(text.matches("[lock]").count(), 1, "{text}");

    // Omarchy's own: no block at all.
    home.settings(r#"{"lock.style": "omarchy"}"#);
    home.run(&["module", "sync"]);
    assert_eq!(
        fs::read_to_string(&toml).unwrap(),
        "[font]\nbase-size = 14\n"
    );

    home.settings(r#"{"lock.style": "glass"}"#);
    home.run(&["module", "sync"]);
    fs::write(
        &toml,
        fs::read_to_string(&toml).unwrap().replace("14", "13"),
    )
    .unwrap();
    home.run(&["uninstall"]);
    let mut after = home.snapshot();
    after.retain(|p, _| !p.starts_with(".config/origami"));
    assert_eq!(after, before);
}

#[test]
fn a_lock_style_alone_leaves_no_shell_toml_behind() {
    let home = Home::new(true);
    let before = home.snapshot();
    home.run(&["module", "add", "origami.lock"]);
    assert!(home.path(".config/omarchy/shell.toml").is_file());
    home.run(&["uninstall"]);
    let mut after = home.snapshot();
    after.retain(|p, _| !p.starts_with(".config/origami"));
    assert_eq!(after, before);
}

#[test]
fn the_organiser_binds_its_keys_and_leaves_no_trace() {
    let home = Home::new(true);
    let before = home.snapshot();
    let file = home.path(".local/state/omarchy/toggles/hypr/origami-organiser.lua");
    home.run(&["module", "add", "origami.organiser"]);
    let lua = fs::read_to_string(&file).unwrap();
    assert_eq!(lua.matches("hl.bind(").count(), 5, "{lua}");
    assert!(
        lua.contains("hl.bind(\"SUPER + Z\", hl.dsp.exec_cmd(\"origami-snap\")"),
        "{lua}"
    );
    assert!(
        lua.contains("hl.unbind(\"SUPER + CTRL + ALT + LEFT\")"),
        "{lua}"
    );
    assert!(lua.contains("origamid frame move down"), "{lua}");
    assert_eq!(home.reloads(), ["hyprctl reload"]);
    home.run(&["uninstall"]);
    let mut after = home.snapshot();
    after.retain(|p, _| !p.starts_with(".config/origami"));
    assert_eq!(after, before);
}

#[test]
fn moving_wallpapers_pause_by_the_page_and_leave_no_trace() {
    let home = Home::new(true);
    let before = home.snapshot();
    let file = home.path(".config/owe/config.toml");
    home.run(&["module", "add", "origami.motion"]);
    let text = fs::read_to_string(&file).unwrap();
    assert!(text.contains("occupied_workspace = true"), "{text}");
    assert_eq!(home.reloads(), ["owe reload-config"]);
    home.settings(r#"{"motion.pauseCovered": false, "motion.battery": "play"}"#);
    home.run(&["module", "sync"]);
    let text = fs::read_to_string(&file).unwrap();
    assert!(
        text.contains("occupied_workspace = false") && text.contains("battery_mode = \"play\""),
        "{text}"
    );
    home.run(&["uninstall"]);
    let mut after = home.snapshot();
    after.retain(|p, _| !p.starts_with(".config/origami"));
    assert_eq!(after, before);
}

#[test]
fn a_profile_brings_back_settings_and_modules() {
    let home = Home::new(true);
    home.settings(r#"{"lock.style": "paper", "frames.gapsIn": 7}"#);
    home.run(&["module", "add", "origami.lock"]);
    home.run(&["profile", "save", "Work Desk"]);
    assert_eq!(
        home.run(&["profile", "list"]).trim(),
        "[\n  \"Work Desk\"\n]"
    );

    home.settings(r#"{"lock.style": "outline"}"#);
    home.run(&["module", "disable", "origami.lock"]);
    home.run(&["module", "add", "origami.organiser"]);
    home.run(&["profile", "load", "work desk"]);
    let settings = fs::read_to_string(home.path(".config/origami/settings.json")).unwrap();
    assert!(
        settings.contains("\"paper\"") && settings.contains("\"frames.gapsIn\": 7"),
        "{settings}"
    );
    let toml = fs::read_to_string(home.path(".config/omarchy/shell.toml")).unwrap();
    assert!(toml.contains("background-alpha = 1.0"), "{toml}");
    assert!(!home
        .path(".local/state/omarchy/toggles/hypr/origami-organiser.lua")
        .exists());
    home.run(&["profile", "forget", "Work Desk"]);
    assert_eq!(home.run(&["profile", "list"]).trim(), "[]");
}

#[test]
fn app_colours_reach_gtk_and_qt_and_leave_no_trace() {
    let home = Home::new(true);
    // Matugen may populate ~/.cache/origami. Uninstall owns that subtree
    // only, and must preserve the shared cache root and other apps' files.
    fs::create_dir_all(home.path(".cache")).unwrap();
    fs::write(home.path(".cache/other-app"), "keep").unwrap();
    let theme = home.path(".local/state/omarchy/current/theme");
    fs::create_dir_all(&theme).unwrap();
    fs::write(theme.join("colors.toml"), "accent = \"#ff8800\"\n").unwrap();
    let gtk4 = home.path(".config/gtk-4.0/gtk.css");
    fs::create_dir_all(gtk4.parent().unwrap()).unwrap();
    let mine = "window { border-radius: 0; }\n";
    fs::write(&gtk4, mine).unwrap();
    let qt = home.path(".config/qtengine/config.json");
    fs::create_dir_all(qt.parent().unwrap()).unwrap();
    fs::write(
        &qt,
        "{\n  \"theme\": {\n    \"colorScheme\": \"~/.local/state/omarchy/current/theme/qtengine.colors\",\n    \"style\": \"Fusion\"\n  }\n}\n",
    )
    .unwrap();
    let hook = home.path(".config/omarchy/hooks/theme-set.d/origami-apps");
    let before = home.snapshot();

    // System installs the generated palette and keeps it in sync.
    home.run(&["module", "add", "origami.apps"]);
    assert!(fs::read_to_string(&gtk4).unwrap().contains("/* >>> origami: gtk4"));
    assert!(home.path(".config/qtengine/origami.colors").exists());
    assert!(hook.exists());
    home.reloads();

    // Light: both gtk.css files, Qt's scheme, and the hook.
    home.settings(r#"{"apps.scheme": "light"}"#);
    home.run(&["module", "sync"]);
    let css = fs::read_to_string(&gtk4).unwrap();
    assert!(css.starts_with(mine), "{css}");
    assert!(css.contains("/* >>> origami: gtk4"), "{css}");
    assert!(
        css.contains("@define-color accent_bg_color #ff8800;"),
        "{css}"
    );
    assert!(css.contains("--window-bg-color: #f6f6f7;"), "{css}");
    assert!(!css.contains("\n# "), "no shell comments in CSS: {css}");
    let three = fs::read_to_string(home.path(".config/gtk-3.0/gtk.css")).unwrap();
    assert!(
        three.contains("@define-color theme_bg_color #f6f6f7;"),
        "{three}"
    );
    let config = fs::read_to_string(&qt).unwrap();
    assert!(
        config.contains("\"colorScheme\": \"~/.config/qtengine/origami.colors\""),
        "{config}"
    );
    assert!(config.contains("\"style\": \"Fusion\""), "{config}");
    let colors = fs::read_to_string(home.path(".config/qtengine/origami.colors")).unwrap();
    assert!(
        colors.contains("[Colors:Selection]\nBackgroundNormal=255,136,0\n"),
        "{colors}"
    );
    assert!(fs::read_to_string(&hook)
        .unwrap()
        .contains("origamid module reapply origami.apps"));
    assert_eq!(
        home.reloads(),
        [
            "gsettings set org.gnome.desktop.interface color-scheme prefer-light",
            "gsettings set org.gnome.desktop.interface gtk-theme Adwaita"
        ]
    );

    // A new theme's accent arrives when the hook asks.
    fs::write(theme.join("colors.toml"), "accent = \"#3366ff\"\n").unwrap();
    home.run(&["module", "reapply", "origami.apps"]);
    let css = fs::read_to_string(&gtk4).unwrap();
    assert!(css.contains("accent_bg_color #3366ff;"), "{css}");
    assert_eq!(css.matches("/* >>> origami: gtk4").count(), 1, "{css}");

    // Dark, then off: everything as it was, and the theme's preference back.
    home.settings(r#"{"apps.scheme": "dark"}"#);
    home.run(&["module", "sync"]);
    assert!(home.reloads().iter().any(|r| r.ends_with("prefer-dark")));
    home.run(&["module", "disable", "origami.apps"]);
    assert_eq!(home.reloads(), ["omarchy-theme-set-gnome "]);
    fs::write(theme.join("colors.toml"), "accent = \"#ff8800\"\n").unwrap();
    home.run(&["uninstall"]);
    let mut after = home.snapshot();
    after.retain(|p, _| !p.starts_with(".config/origami"));
    assert_eq!(after, before);
}

#[test]
fn frames_and_glass_reach_niri_and_mango_and_leave_no_trace() {
    for (compositor, config, mine, frames, glass) in [
        (
            "niri",
            ".config/niri/config.kdl",
            "layout {\n    gaps 16\n}\n",
            ".config/niri/origami-frames.kdl",
            ".config/niri/origami-glass.kdl",
        ),
        (
            "mango",
            ".config/mango/config.conf",
            "border_px=4\n",
            ".config/mango/origami-frames.conf",
            ".config/mango/origami-glass.conf",
        ),
    ] {
        let home = Home::new(false);
        let config = home.path(config);
        fs::create_dir_all(config.parent().unwrap()).unwrap();
        fs::write(&config, mine).unwrap();
        let before = home.snapshot();
        home.settings(r#"{"frames.gapsIn": 7, "glass.opacity": 80}"#);
        home.run_on(Some(compositor), &["module", "add", "origami.frames"]);
        home.run_on(Some(compositor), &["module", "add", "origami.glass"]);
        let text = fs::read_to_string(&config).unwrap();
        assert!(text.starts_with(mine), "{compositor}: {text}");
        let (inc_frames, inc_glass) = if compositor == "niri" {
            (
                "include \"origami-frames.kdl\"",
                "include \"origami-glass.kdl\"",
            )
        } else {
            (
                "source_optional=~/.config/mango/origami-frames.conf",
                "source_optional=~/.config/mango/origami-glass.conf",
            )
        };
        assert!(
            text.contains(inc_frames) && text.contains(inc_glass),
            "{compositor}: {text}"
        );
        let f = fs::read_to_string(home.path(frames)).unwrap();
        assert!(f.contains("7"), "{f}");
        let g = fs::read_to_string(home.path(glass)).unwrap();
        assert!(g.contains("0.80"), "{g}");
        // Hyprland's files aren't written on another compositor.
        assert!(!home.path(".local/state/origami-hyprland").exists());
        let reloads = home.reloads();
        if compositor == "mango" {
            assert!(
                reloads.iter().all(|r| r == "mmsg dispatch reload_config"),
                "{reloads:?}"
            );
            assert!(!reloads.is_empty());
        } else {
            assert!(reloads.is_empty(), "{reloads:?}");
        }
        // Glass off: its line and file go, Frames' stay.
        home.settings(r#"{"frames.gapsIn": 7, "glass.enabled": false}"#);
        home.run_on(Some(compositor), &["module", "sync"]);
        let text = fs::read_to_string(&config).unwrap();
        assert!(
            text.contains(inc_frames) && !text.contains(inc_glass),
            "{text}"
        );
        assert!(!home.path(glass).exists());
        home.run_on(Some(compositor), &["uninstall"]);
        let mut after = home.snapshot();
        after.retain(|p, _| !p.starts_with(".config/origami"));
        assert_eq!(after, before, "{compositor}");
    }
}

#[test]
fn no_config_of_their_own_means_no_line_in_it() {
    let home = Home::new(false);
    home.run_on(Some("niri"), &["module", "add", "origami.frames"]);
    assert!(!home.path(".config/niri/config.kdl").exists());
    home.run_on(Some("niri"), &["uninstall"]);
    assert!(!home.path(".config/niri").exists());
}

#[test]
fn lock_styles_reach_hyprlock_and_swaylock_and_leave_no_trace() {
    // Hyprland without Omarchy: hyprlock sources Origami's file.
    let home = Home::new(false);
    let conf = home.path(".config/hypr/hyprlock.conf");
    fs::create_dir_all(conf.parent().unwrap()).unwrap();
    fs::write(&conf, "general {\n    hide_cursor = true\n}\n").unwrap();
    let before = home.snapshot();
    home.settings(r#"{"lock.style": "outline"}"#);
    home.run_on(Some("hyprland"), &["module", "add", "origami.lock"]);
    let text = fs::read_to_string(&conf).unwrap();
    assert!(text.starts_with("general {"), "{text}");
    assert!(
        text.contains("source = ~/.config/hypr/origami-hyprlock.conf"),
        "{text}"
    );
    let look = fs::read_to_string(home.path(".config/hypr/origami-hyprlock.conf")).unwrap();
    assert!(look.contains("outline_thickness = 3"), "{look}");
    assert!(!home.path(".config/omarchy/shell.toml").exists());
    // The locker's own look: nothing of Origami's.
    home.settings(r#"{"lock.style": "omarchy"}"#);
    home.run_on(Some("hyprland"), &["module", "sync"]);
    assert!(!home.path(".config/hypr/origami-hyprlock.conf").exists());
    assert!(!fs::read_to_string(&conf).unwrap().contains("origami"));
    home.run_on(Some("hyprland"), &["uninstall"]);
    let mut after = home.snapshot();
    after.retain(|p, _| !p.starts_with(".config/origami"));
    assert_eq!(after, before);

    // niri: swaylock's config, made if it wasn't there and gone again after.
    let home = Home::new(false);
    let before = home.snapshot();
    home.settings(r#"{"lock.style": "glass"}"#);
    home.run_on(Some("niri"), &["module", "add", "origami.lock"]);
    let text = fs::read_to_string(home.path(".config/swaylock/config")).unwrap();
    assert!(text.contains("indicator-radius=90\n"), "{text}");
    assert!(!home.path(".config/hypr").exists());
    home.run_on(Some("niri"), &["uninstall"]);
    let mut after = home.snapshot();
    after.retain(|p, _| !p.starts_with(".config/origami"));
    assert_eq!(after, before);
}

#[test]
fn omarchy_lock_never_writes_hyprlock_even_with_hyprland_running() {
    let home = Home::new(true);
    home.settings(r#"{"lock.style": "paper"}"#);
    // Simulate a real Omarchy desktop where both Omarchy and Hyprland are active.
    home.run_on(Some("hyprland"), &["module", "add", "origami.lock"]);
    assert!(home.path(".config/omarchy/shell.toml").exists());
    assert!(!home.path(".config/hypr/origami-hyprlock.conf").exists());
    assert!(!home.path(".config/hypr/hyprlock.conf").exists());
    home.run_on(Some("hyprland"), &["uninstall"]);
}

#[test]
fn the_organiser_sets_niri_column_widths_and_leaves_no_trace() {
    let home = Home::new(false);
    let config = home.path(".config/niri/config.kdl");
    fs::create_dir_all(config.parent().unwrap()).unwrap();
    fs::write(&config, "binds {\n    Mod+T { spawn \"foot\"; }\n}\n").unwrap();
    let before = home.snapshot();
    home.run_on(Some("niri"), &["module", "add", "origami.organiser"]);
    let kdl = fs::read_to_string(home.path(".config/niri/origami-organiser.kdl")).unwrap();
    assert!(kdl.contains("Mod+Ctrl+Alt+Up hotkey-overlay-title=\"Column fills the display\" { maximize-column; }"), "{kdl}");
    assert_eq!(kdl.matches('{').count(), kdl.matches('}').count());
    let cfg = fs::read_to_string(&config).unwrap();
    assert!(
        cfg.contains("// >>> origami: organiser") && !cfg.contains("# >>>"),
        "niri config.kdl must use // comments: {cfg}"
    );
    assert!(cfg.contains("include \"origami-organiser.kdl\""));
    assert!(!home.path(".local/state/omarchy").exists());
    home.run_on(Some("niri"), &["uninstall"]);
    let mut after = home.snapshot();
    after.retain(|p, _| !p.starts_with(".config/origami"));
    assert_eq!(after, before);
}

#[test]
fn shortcuts_module_wraps_hyprland_lua_before_omarchy_and_leaves_no_trace() {
    let home = Home::new(true);
    let hypr = home.path(".config/hypr/hyprland.lua");
    fs::create_dir_all(hypr.parent().unwrap()).unwrap();
    let original = "dofile(\"/usr/share/omarchy/default/hypr/bootstrap.lua\")\n\nrequire(\"default.hypr.omarchy\")\nrequire(\"hypr.bindings\")\n";
    fs::write(&hypr, original).unwrap();
    let before = home.snapshot();

    home.run_on(Some("hyprland"), &["module", "add", "origami.shortcuts"]);
    assert!(home.path(".config/hypr/origami-keybinds.lua").is_file());
    let hooked = fs::read_to_string(&hypr).unwrap();
    let hook_pos = hooked.find("-- >>> origami: shortcuts").unwrap();
    let omarchy_pos = hooked.find("require(\"default.hypr.omarchy\")").unwrap();
    assert!(
        hook_pos < omarchy_pos,
        "hook must precede Omarchy's bindings:\n{hooked}"
    );

    home.run_on(Some("hyprland"), &["uninstall"]);
    assert_eq!(fs::read_to_string(&hypr).unwrap(), original);
    assert!(!home.path(".config/hypr/origami-keybinds.lua").exists());
    let mut after = home.snapshot();
    after.retain(|p, _| !p.starts_with(".config/origami"));
    assert_eq!(after, before);
}

#[test]
fn kill_and_enable_remember_only_active_modules() {
    let home = Home::new(true);
    home.run(&["module", "add", "origami.spotlight"]);
    home.run(&["module", "add", "origami.bar"]);
    home.run(&["module", "add", "origami.flyout"]);
    home.run(&["module", "disable", "origami.flyout"]);
    for _ in 0..2 {
        home.run(&["session", "disable"]);
        assert!(home.path(".local/state/origami/disabled.json").exists());
        assert!(!home
            .path(".config/autostart/origami-spotlight.desktop")
            .exists());
        assert!(!home
            .path(".config/omarchy/plugins/origami.bar/Bar.qml")
            .exists());
    }
    home.run(&["session", "enable"]);
    assert!(!home.path(".local/state/origami/disabled.json").exists());
    assert!(home
        .path(".config/autostart/origami-spotlight.desktop")
        .exists());
    assert!(!home
        .path(".config/autostart/origami-flyout.desktop")
        .exists());
    assert_eq!(
        home.run(&["module", "list"])
            .lines()
            .filter(|l| l.contains(" on "))
            .count(),
        2
    );
}

#[test]
fn empty_disabled_marker_does_not_block_reenable() {
    let home = Home::new(true);
    let marker = home.path(".local/state/origami/disabled.json");
    fs::create_dir_all(marker.parent().unwrap()).unwrap();
    fs::write(&marker, b"").unwrap();

    home.run(&["session", "enable"]);
    assert!(!marker.exists());

    // Re-disabling when an empty marker exists rewrites it cleanly.
    fs::write(&marker, b"").unwrap();
    home.run(&["session", "disable"]);
    assert!(marker.exists());
    assert!(!fs::read(&marker).unwrap().is_empty());
}

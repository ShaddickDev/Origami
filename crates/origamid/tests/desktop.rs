//! Uptime and themes against a made-up home, Omarchy folder and `omarchy`
//! command that records what it is asked to do.

use std::fs;
use std::os::unix::fs::PermissionsExt;
use std::path::{Path, PathBuf};

use origamid::desktop::Desktop;

struct FakeOmarchy {
    root: tempfile::TempDir,
}

impl FakeOmarchy {
    fn new() -> FakeOmarchy {
        let root = tempfile::tempdir().unwrap();
        let r = root.path();
        let user = r.join("home/.config/omarchy/themes/starsend");
        fs::create_dir_all(user.join("backgrounds")).unwrap();
        fs::write(
            user.join("colors.toml"),
            "accent = \"#e15a48\"\nbackground = #12101c # night\n",
        )
        .unwrap();
        fs::write(user.join("backgrounds/2.jpg"), "x").unwrap();
        fs::write(user.join("backgrounds/1.png"), "x").unwrap();
        let built = r.join("omarchy/themes/catppuccin-latte");
        fs::create_dir_all(&built).unwrap();
        fs::write(
            built.join("colors.toml"),
            "mode = \"light\"\naccent = '#1e66f5'\n",
        )
        .unwrap();
        fs::write(built.join("preview.png"), "x").unwrap();
        fs::create_dir_all(r.join("home/.local/state/omarchy/current")).unwrap();
        fs::write(
            r.join("home/.local/state/omarchy/current/theme.name"),
            "starsend\n",
        )
        .unwrap();
        fs::write(r.join("uptime"), "93784.21 1000.00\n").unwrap();
        // Lists two real themes and one Omarchy would list but has no folder.
        let script = format!(
            "#!/bin/sh\nif [ \"$1 $2 $3\" = 'theme list --folders' ]; then printf 'catppuccin-latte\\nghost\\nstarsend\\n'; exit 0; fi\n\
             if [ \"$1 $2\" = 'theme set' ]; then echo \"$3\" >> '{}'; [ \"$3\" = starsend ] && {{ echo 'it broke' >&2; exit 3; }}; exit 0; fi\nexit 2\n",
            r.join("calls").display()
        );
        fs::write(r.join("omarchy-cmd"), script).unwrap();
        fs::set_permissions(r.join("omarchy-cmd"), fs::Permissions::from_mode(0o755)).unwrap();
        FakeOmarchy { root }
    }

    fn path(&self, p: &str) -> PathBuf {
        self.root.path().join(p)
    }

    fn desktop(&self) -> Desktop {
        Desktop::at(
            self.path("home"),
            self.path("omarchy"),
            Some(self.path("omarchy-cmd")),
            self.path("uptime"),
        )
    }

    fn calls(&self) -> Vec<String> {
        fs::read_to_string(self.path("calls"))
            .unwrap_or_default()
            .lines()
            .map(String::from)
            .collect()
    }
}

fn file_name(p: &Option<PathBuf>) -> &str {
    p.as_deref()
        .and_then(Path::file_name)
        .and_then(|n| n.to_str())
        .unwrap_or("")
}

#[test]
fn uptime_is_whole_seconds() {
    let fake = FakeOmarchy::new();
    assert_eq!(fake.desktop().uptime().unwrap(), 93784);
}

#[test]
fn themes_are_listed_as_omarchy_lists_them() {
    let fake = FakeOmarchy::new();
    let t = fake.desktop().themes().unwrap();
    assert!(t.omarchy);
    assert_eq!(t.current.as_deref(), Some("starsend"));
    let ids: Vec<&str> = t.themes.iter().map(|t| t.id.as_str()).collect();
    assert_eq!(
        ids,
        ["catppuccin-latte", "starsend"],
        "a listed theme with no folder is left out"
    );

    let latte = &t.themes[0];
    assert_eq!(latte.name, "Catppuccin Latte");
    assert!(latte.light && !latte.user && !latte.current);
    assert_eq!(latte.colors["accent"], "#1e66f5");
    assert!(
        !latte.colors.contains_key("mode"),
        "only colours are passed on"
    );
    assert_eq!(file_name(&latte.preview), "preview.png");

    let star = &t.themes[1];
    assert!(star.current && star.user && !star.light);
    assert_eq!(star.colors["background"], "#12101c");
    assert_eq!(
        file_name(&star.preview),
        "1.png",
        "no preview: the first background"
    );
}

#[test]
fn only_a_listed_theme_reaches_omarchy() {
    let fake = FakeOmarchy::new();
    let d = fake.desktop();
    d.set_theme("catppuccin-latte").unwrap();
    for bad in ["ghost", "nope", "../../etc", "--help", "a b", ""] {
        assert!(d.set_theme(bad).is_err(), "{bad:?}");
    }
    let err = d.set_theme("starsend").unwrap_err();
    assert!(err.0.contains("it broke"), "{}", err.0);
    assert_eq!(fake.calls(), ["catppuccin-latte", "starsend"]);
}

#[test]
fn without_omarchy_there_are_no_themes() {
    let fake = FakeOmarchy::new();
    let d = Desktop::at(
        fake.path("home"),
        fake.path("omarchy"),
        None,
        fake.path("uptime"),
    );
    let t = d.themes().unwrap();
    assert!(!t.omarchy && t.themes.is_empty());
    assert!(d.set_theme("starsend").is_err());
}

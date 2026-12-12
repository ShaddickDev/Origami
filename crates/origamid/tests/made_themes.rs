//! Themes made from a wallpaper collection, through fakes of curl, Matugen
//! and Omarchy: a standalone Omarchy theme, and gone again on removal.

use std::fs;
use std::os::unix::fs::PermissionsExt;
use std::path::{Path, PathBuf};
use std::sync::Mutex;

use origamid::ctx::Ctx;
use origamid::desktop::Desktop;
use origamid::made_themes::{MadeThemes, Source};
use origamid::wallpapers::Wallpapers;

static ONE: Mutex<()> = Mutex::new(());

fn script(path: &Path, body: &str) {
    fs::write(path, format!("#!/bin/bash\n{body}")).unwrap();
    fs::set_permissions(path, fs::Permissions::from_mode(0o755)).unwrap();
}

struct World {
    _dir: tempfile::TempDir,
    root: PathBuf,
    home: PathBuf,
}

impl World {
    fn new() -> World {
        let dir = tempfile::tempdir().unwrap();
        let root = dir.path().to_path_buf();
        let home = root.join("home");
        let current = home.join(".local/state/omarchy/current");
        fs::create_dir_all(current.join("theme")).unwrap();
        fs::write(current.join("theme.name"), "tokyo-night\n").unwrap();
        fs::create_dir_all(root.join("omarchy/themes/tokyo-night")).unwrap();
        // Wallhaven: a collection of two safe pictures and one that isn't.
        script(
            &root.join("curl"),
            r##"for a in "$@"; do case "$a" in
  https://wallhaven.cc/api/v1/collections/*) echo '{"data":[
    {"id":"aaa111","purity":"sfw","path":"https://w.wallhaven.cc/full/aa/wallhaven-aaa111.jpg"},
    {"id":"bad666","purity":"nsfw","path":"https://w.wallhaven.cc/full/ba/wallhaven-bad666.jpg"},
    {"id":"bbb222","purity":"sfw","path":"https://w.wallhaven.cc/full/bb/wallhaven-bbb222.jpg"}],
    "meta":{"current_page":1,"last_page":1,"total":3}}' ;;
  https://wallhaven.cc/api/v1/w/aaa111) echo '{"data":{"id":"aaa111","purity":"sfw","path":"https://w.wallhaven.cc/full/aa/wallhaven-aaa111.jpg"}}' ;;
  https://wallhaven.cc/api/v1/w/bbb222) echo '{"data":{"id":"bbb222","purity":"sfw","path":"https://w.wallhaven.cc/full/bb/wallhaven-bbb222.jpg"}}' ;;
  https://w.wallhaven.cc/*) printf '\xff\xd8\xff\xe0picture' ;;
esac; done
"##,
        );
        let role =
            |c: &str| format!(r##"{{"dark":{{"color":"{c}"}},"light":{{"color":"#fafafa"}}}}"##);
        let roles: Vec<String> = [
            "primary",
            "surface",
            "on_surface",
            "primary_container",
            "on_primary_container",
            "outline",
            "surface_container_lowest",
            "surface_container_high",
            "on_surface_variant",
            "error",
        ]
        .iter()
        .map(|r| format!(r#""{r}":{}"#, role("#336699")))
        .collect();
        script(
            &root.join("matugen"),
            &format!(
                "echo \"$*\" >> {}\ncat <<'JSON'\n{{\"colors\":{{{}}}}}\nJSON\n",
                root.join("matugen.log").display(),
                roles.join(",")
            ),
        );
        script(
            &root.join("omarchy-cmd"),
            &format!(
                "echo \"$*\" >> {log}\nif [[ \"$1 $2\" == 'theme list' ]]; then echo tokyo-night; ls {user} 2>/dev/null; fi\n\
                 if [[ \"$1 $2\" == 'theme set' ]]; then echo \"$3\" > {current}/theme.name; fi\n",
                log = root.join("omarchy.log").display(),
                user = home.join(".config/omarchy/themes").display(),
                current = current.display()
            ),
        );
        std::env::set_var("ORIGAMI_CURL", root.join("curl"));
        std::env::set_var("ORIGAMI_MATUGEN", root.join("matugen"));
        std::env::remove_var("ORIGAMI_RELOAD_LOG");
        let w = World {
            _dir: dir,
            root,
            home,
        };
        // An account, for collections.
        w.walls().set_account("sam", "abc123").unwrap();
        w
    }

    fn desktop(&self) -> Desktop {
        Desktop::at(
            self.home.clone(),
            self.root.join("omarchy"),
            Some(self.root.join("omarchy-cmd")),
            self.root.join("uptime"),
        )
    }

    fn walls(&self) -> Wallpapers {
        Wallpapers::new(Ctx::for_home(&self.home), self.desktop())
    }

    fn made(&self) -> MadeThemes {
        MadeThemes::new(Ctx::for_home(&self.home), self.desktop())
    }
}

#[test]
fn a_collection_becomes_a_theme_of_its_own() {
    let _one = ONE.lock().unwrap_or_else(|e| e.into_inner());
    let w = World::new();
    let id = w
        .made()
        .make(&Source::Collection(7, "Calm Nights".into()), true)
        .unwrap();
    assert_eq!(id, "wallhaven-calm-nights");
    let dir = w.home.join(".config/omarchy/themes").join(&id);
    let mut backgrounds: Vec<String> = fs::read_dir(dir.join("backgrounds"))
        .unwrap()
        .map(|e| e.unwrap().file_name().to_string_lossy().into_owned())
        .collect();
    backgrounds.sort();
    // Only the safe pictures, copied (not linked), in the collection's order.
    assert_eq!(
        backgrounds,
        ["01-wallhaven-aaa111.jpg", "02-wallhaven-bbb222.jpg"]
    );
    assert!(
        !fs::symlink_metadata(dir.join("backgrounds/01-wallhaven-aaa111.jpg"))
            .unwrap()
            .file_type()
            .is_symlink()
    );
    let colors = fs::read_to_string(dir.join("colors.toml")).unwrap();
    assert!(
        colors.contains("accent = \"#336699\"") && colors.contains("Calm Nights"),
        "{colors}"
    );
    assert!(fs::read_to_string(w.root.join("omarchy.log"))
        .unwrap()
        .contains(&format!("theme set {id}")));

    // Made again: the same theme, refreshed, not a second one.
    assert_eq!(
        w.made()
            .make(&Source::Collection(7, "Calm Nights".into()), false)
            .unwrap(),
        id
    );
    assert_eq!(w.made().list().len(), 1);
    // In use, it stays until another is put on.
    assert!(w.made().forget(&id).is_err());
}

#[test]
fn a_users_own_theme_of_that_name_is_never_touched() {
    let _one = ONE.lock().unwrap_or_else(|e| e.into_inner());
    let w = World::new();
    let theirs = w.home.join(".config/omarchy/themes/wallhaven-calm");
    fs::create_dir_all(&theirs).unwrap();
    fs::write(theirs.join("colors.toml"), "mine").unwrap();
    let id = w
        .made()
        .make(&Source::Collection(7, "Calm".into()), false)
        .unwrap();
    assert_eq!(id, "wallhaven-calm-2");
    assert_eq!(
        fs::read_to_string(theirs.join("colors.toml")).unwrap(),
        "mine"
    );
}

#[test]
fn removing_origami_puts_back_the_theme_from_before() {
    let _one = ONE.lock().unwrap_or_else(|e| e.into_inner());
    let w = World::new();
    w.walls().set("aaa111").ok();
    let id = w.made().make(&Source::Downloaded, true).unwrap();
    assert_eq!(id, "wallhaven-downloads");
    let report = w.made().leave(false).unwrap();
    assert!(
        report.iter().any(|l| l == "back to the theme tokyo-night"),
        "{report:?}"
    );
    assert!(!w.home.join(".config/omarchy/themes").join(&id).exists());

    // Kept, it stays as the user's own.
    let id = w.made().make(&Source::Downloaded, false).unwrap();
    w.made().leave(true).unwrap();
    assert!(w
        .home
        .join(".config/omarchy/themes")
        .join(&id)
        .join("colors.toml")
        .exists());
}

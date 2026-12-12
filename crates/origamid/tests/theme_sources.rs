//! omarchytheme.com's catalog and base16 conversion, through fakes of curl
//! and Omarchy.

use std::fs;
use std::os::unix::fs::PermissionsExt;
use std::path::{Path, PathBuf};
use std::sync::Mutex;

use origamid::ctx::Ctx;
use origamid::desktop::Desktop;
use origamid::theme_sources::ThemeSources;

static ONE: Mutex<()> = Mutex::new(());

fn script(path: &Path, body: &str) {
    fs::write(path, format!("#!/bin/bash\n{body}")).unwrap();
    fs::set_permissions(path, fs::Permissions::from_mode(0o755)).unwrap();
}

const CATALOG: &str = r##"{"count":5,"themes":[
 {"slug":"nord","name":"Nord","builtin":true,"repository":"https://github.com/basecamp/omarchy","stars":9999},
 {"slug":"calm-sea","name":"Calm Sea","author":"sam","description":"Quiet blues","stars":40,"primary_hue":"blue",
  "repository":"https://github.com/sam/omarchy-calm-sea-theme","colors":{"background":"#102030","accent":"#4488CC","color1":"red"},
  "security_warnings":[],"preview_url":"https://raw.githubusercontent.com/sam/omarchy-calm-sea-theme/main/preview.png"},
 {"slug":"ember","name":"Ember","author":"kit","stars":90,"primary_hue":"orange",
  "repository":"https://github.com/kit/omarchy-ember-theme","colors":{"background":"#201010"},
  "security_warnings":["suspicious file: install.sh"],"preview_url":"https://raw.githubusercontent.com/kit/omarchy-ember-theme/main/preview.png"},
 {"slug":"sly","name":"Sly","stars":10,"repository":"https://github.com/x/y/z"},
 {"slug":"odd","name":"Odd","stars":10,"repository":"http://github.com/x/omarchy-odd-theme"}
]}"##;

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
        fs::create_dir_all(&current).unwrap();
        fs::write(current.join("theme.name"), "tokyo-night\n").unwrap();
        fs::write(root.join("catalog.json"), CATALOG).unwrap();
        script(
            &root.join("curl"),
            &format!(
                r##"echo "$*" >> {log}
out=""; urls=()
while [[ $# -gt 0 ]]; do case "$1" in
  --output) out="$2"; shift 2;;
  https://*) urls+=("$1"); shift;;
  *) shift;;
esac; done
for u in "${{urls[@]}}"; do case "$u" in
  https://omarchytheme.com/api/v1/themes.json) cat {catalog} ;;
  *calm-sea*) printf '\x89PNG\r\n\x1a\npicture' > "$out" ;;
  *ember*) printf 'not a picture' > "$out" ;;
esac; done
"##,
                log = root.join("curl.log").display(),
                catalog = root.join("catalog.json").display()
            ),
        );
        script(
            &root.join("omarchy-cmd"),
            &format!(
                "echo \"$*\" >> {log}\nif [[ \"$1 $2\" == 'theme install' ]]; then n=$(basename \"$3\" .git); n=${{n#omarchy-}}; n=${{n%-theme}}; mkdir -p {user}/$n; echo $n > {current}/theme.name; fi\n\
                 if [[ \"$1 $2\" == 'theme remove' ]]; then rm -rf {user}/$3; fi\n",
                log = root.join("omarchy.log").display(),
                user = home.join(".config/omarchy/themes").display(),
                current = current.display()
            ),
        );
        std::env::set_var("ORIGAMI_CURL", root.join("curl"));
        World {
            _dir: dir,
            root,
            home,
        }
    }

    fn sources(&self) -> ThemeSources {
        let desktop = Desktop::at(
            self.home.clone(),
            self.root.join("omarchy"),
            Some(self.root.join("omarchy-cmd")),
            self.root.join("uptime"),
        );
        ThemeSources::new(Ctx::for_home(&self.home), desktop)
    }

    fn omarchy_log(&self) -> String {
        fs::read_to_string(self.root.join("omarchy.log")).unwrap_or_default()
    }
}

#[test]
fn the_catalog_lists_safe_repositories_with_their_previews() {
    let _one = ONE.lock().unwrap_or_else(|e| e.into_inner());
    let w = World::new();
    let page = w.sources().catalog("", "", 1, false).unwrap();
    // Built-in and odd repositories left out; most stars first.
    let slugs: Vec<&str> = page.themes.iter().map(|t| t.slug.as_str()).collect();
    assert_eq!(slugs, ["ember", "calm-sea"]);
    let calm = &page.themes[1];
    assert_eq!(calm.id, "calm-sea");
    assert_eq!(
        calm.colors.get("accent").map(String::as_str),
        Some("#4488cc")
    );
    assert!(!calm.colors.contains_key("color1"));
    assert!(calm
        .preview
        .as_ref()
        .is_some_and(|p| p.extension().unwrap() == "png"));
    // Something that isn't a picture is not kept.
    assert!(page.themes[0].preview.is_none());

    // Words and colours narrow it; the catalog comes from the cache.
    let blue = w.sources().catalog("quiet", "blue", 1, false).unwrap();
    assert_eq!(blue.total, 1);
    let fetched = fs::read_to_string(w.root.join("curl.log")).unwrap();
    assert_eq!(
        fetched.matches("api/v1/themes.json").count(),
        1,
        "{fetched}"
    );
}

#[test]
fn a_theme_that_does_more_than_colours_waits_to_be_accepted() {
    let _one = ONE.lock().unwrap_or_else(|e| e.into_inner());
    let w = World::new();
    let err = w.sources().install("ember", false).unwrap_err();
    assert!(err.0.contains("install.sh"), "{}", err.0);
    assert!(w.omarchy_log().is_empty());
    assert_eq!(w.sources().install("ember", true).unwrap(), "ember");
    assert!(w
        .omarchy_log()
        .contains("theme install https://github.com/kit/omarchy-ember-theme.git"));

    // In use, it can't go; once another is on, it can.
    assert!(w.sources().remove("ember").is_err());
    assert_eq!(w.sources().install("calm-sea", false).unwrap(), "calm-sea");
    let page = w.sources().catalog("", "", 1, false).unwrap();
    assert!(page.themes.iter().all(|t| t.installed));
    w.sources().remove("ember").unwrap();
    assert!(!w.home.join(".config/omarchy/themes/ember").exists());
}

#[test]
fn a_users_own_theme_is_never_replaced_by_the_catalog() {
    let _one = ONE.lock().unwrap_or_else(|e| e.into_inner());
    let w = World::new();
    // Installed counts as installed: Omarchy's own install would replace it.
    let mine = w.home.join(".config/omarchy/themes/calm-sea");
    fs::create_dir_all(&mine).unwrap();
    let page = w.sources().catalog("calm", "", 1, false).unwrap();
    assert!(page.themes[0].installed);
    let err = w.sources().install("calm-sea", false).unwrap_err();
    assert!(err.0.contains("already yours"), "{}", err.0);
    assert!(w.sources().remove("calm-sea").is_err());
    assert!(mine.is_dir());
    assert!(w.omarchy_log().is_empty());
}

#[test]
fn a_base16_scheme_becomes_an_omarchy_theme() {
    let _one = ONE.lock().unwrap_or_else(|e| e.into_inner());
    let w = World::new();
    let file = w.root.join("calm.yaml");
    let mut yaml =
        "system: \"base16\"\nname: \"Calm Dusk\"\nauthor: \"Sam\"\npalette:\n".to_string();
    for i in 0..16 {
        yaml.push_str(&format!("  base0{i:X}: \"#10{i:X}0{i:X}0\"\n"));
    }
    fs::write(&file, yaml).unwrap();
    let id = w.sources().convert_base16(&file).unwrap();
    assert_eq!(id, "base16-calm-dusk");
    let dir = w.home.join(".config/omarchy/themes").join(&id);
    let colors = fs::read_to_string(dir.join("colors.toml")).unwrap();
    assert!(colors.contains("background = \"#100000\""), "{colors}");
    assert!(colors.contains("accent = \"#10d0d0\""), "{colors}");
    assert!(colors.contains("Sam") && !colors.contains("mode"));
    assert!(fs::read_to_string(dir.join("README.md"))
        .unwrap()
        .contains("by Sam"));
    // Converting again refreshes its own; a theme of the user's stops it.
    assert_eq!(w.sources().convert_base16(&file).unwrap(), id);
    fs::remove_file(dir.join("origami-converted")).unwrap();
    assert!(w.sources().convert_base16(&file).is_err());
}

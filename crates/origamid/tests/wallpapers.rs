//! Wallhaven through a fake curl: only safe pictures, the key never in a
//! command line, downloads only in Origami's folder, and uninstalling puts
//! the old background back.

use std::fs;
use std::os::unix::fs::PermissionsExt;
use std::path::{Path, PathBuf};
use std::sync::Mutex;

use origamid::compositor::Compositor;
use origamid::desktop::Desktop;
use origamid::wallpapers::{Sort, Wallpapers};
use origamid::{Ctx, Origami, Session};

/// Curl and the log are named by variables, so one test at a time.
static ONE: Mutex<()> = Mutex::new(());

const SEARCH: &str = r##"{"data":[
 {"id":"abc123","purity":"sfw","path":"https://w.wallhaven.cc/full/ab/wallhaven-abc123.jpg","dimension_x":3840,"dimension_y":2160,"file_size":10,"colors":["#112233"]},
 {"id":"bad666","purity":"sketchy","path":"https://w.wallhaven.cc/full/ba/wallhaven-bad666.jpg"},
 {"id":"def456","purity":"sfw","path":"https://w.wallhaven.cc/full/de/wallhaven-def456.png","dimension_x":1920,"dimension_y":1080}
],"meta":{"current_page":1,"last_page":7,"total":160,"seed":null}}"##;

struct World {
    _dir: tempfile::TempDir,
    home: PathBuf,
    log: PathBuf,
}

impl World {
    fn new() -> World {
        let dir = tempfile::tempdir().unwrap();
        let home = dir.path().join("home");
        fs::create_dir_all(&home).unwrap();
        let fixtures = dir.path().join("fixtures");
        fs::create_dir_all(&fixtures).unwrap();
        fs::write(fixtures.join("search.json"), SEARCH).unwrap();
        fs::write(
            fixtures.join("w.json"),
            r#"{"data":{"id":"abc123","purity":"sfw","path":"https://w.wallhaven.cc/full/ab/wallhaven-abc123.jpg"}}"#,
        )
        .unwrap();
        let log = dir.path().join("log");
        // Logs its arguments and what came on its standard input; answers
        // API calls from the fixtures and pictures with a JPEG's first bytes.
        let curl = dir.path().join("curl");
        fs::write(
            &curl,
            format!(
                r#"#!/bin/bash
echo "args: $*" >> {log}
if [[ " $* " == *" @- "* ]]; then echo "stdin: $(cat)" >> {log}; fi
out=""; for a in "$@"; do
  case "$a" in
    https://wallhaven.cc/api/v1/search*|https://wallhaven.cc/api/v1/collections/*) cat {f}/search.json ;;
    https://wallhaven.cc/api/v1/w/*) cat {f}/w.json ;;
    https://wallhaven.cc/api/v1/collections) echo '{{"data":[{{"id":7,"label":"Calm","count":3}}]}}' ;;
    https://w.wallhaven.cc/*) printf '\xff\xd8\xff\xe0picture' ;;
  esac
  if [[ $out == next ]]; then printf '\xff\xd8\xff\xe0thumb' > "$a"; fi
  [[ $a == --output ]] && out=next || out=""
done
"#,
                log = log.display(),
                f = fixtures.display()
            ),
        )
        .unwrap();
        fs::set_permissions(&curl, fs::Permissions::from_mode(0o755)).unwrap();
        std::env::set_var("ORIGAMI_CURL", &curl);
        std::env::set_var("ORIGAMI_RELOAD_LOG", &log);
        std::env::set_var("ORIGAMI_OMARCHY", "/bin/false");
        World {
            _dir: dir,
            home,
            log,
        }
    }

    fn walls(&self) -> Wallpapers {
        Wallpapers::new(
            Ctx::for_home(&self.home),
            Desktop::from_env().with_home(self.home.clone()),
        )
    }

    fn log(&self) -> String {
        fs::read_to_string(&self.log).unwrap_or_default()
    }

    /// What Omarchy would do: point its background link at the picture.
    fn show(&self, picture: &Path) {
        let link = self.home.join(".local/state/omarchy/current/background");
        fs::create_dir_all(link.parent().unwrap()).unwrap();
        let _ = fs::remove_file(&link);
        std::os::unix::fs::symlink(picture, link).unwrap();
    }
}

#[test]
fn only_safe_pictures_come_back_with_thumbnails() {
    let _one = ONE.lock().unwrap_or_else(|e| e.into_inner());
    let w = World::new();
    let page = w.walls().search("blue sky", Sort::Latest, 2, None).unwrap();
    let ids: Vec<&str> = page.wallpapers.iter().map(|p| p.id.as_str()).collect();
    assert_eq!(ids, ["abc123", "def456"]);
    assert_eq!((page.last_page, page.total), (7, 160));
    let log = w.log();
    assert!(log.contains("purity=100"), "{log}");
    assert!(
        log.contains("sorting=date_added")
            && log.contains("q=blue%20sky")
            && log.contains("page=2")
    );
    assert!(log.contains("--proto =https"));
    for p in &page.wallpapers {
        let thumb = p.thumb.as_ref().unwrap();
        assert!(thumb.starts_with(w.home.join(".cache/origami/wallhaven")));
        assert!(fs::read(thumb).unwrap().starts_with(&[0xFF, 0xD8]));
    }
}

#[test]
fn the_key_never_shows_in_a_command_line() {
    let _one = ONE.lock().unwrap_or_else(|e| e.into_inner());
    let w = World::new();
    let walls = w.walls();
    assert!(walls.set_account("sam", "not a key!").is_err());
    walls.set_account("sam", "Abc123secret").unwrap();
    let file = w.home.join(".config/origami/wallhaven.json");
    assert_eq!(
        fs::metadata(&file).unwrap().permissions().mode() & 0o777,
        0o600
    );
    let info = walls.account_info();
    assert!(info.key && info.username == "sam");
    assert!(!serde_json::to_string(&info)
        .unwrap()
        .contains("Abc123secret"));

    let mine = walls.collections().unwrap();
    assert_eq!(mine[0].label, "Calm");
    walls.collection(7, 1).unwrap();
    let log = w.log();
    assert!(log.contains("stdin: X-API-Key: Abc123secret"), "{log}");
    assert!(log.contains("collections/sam/7?purity=100"), "{log}");
    assert!(log
        .lines()
        .filter(|l| l.starts_with("args:"))
        .all(|l| !l.contains("Abc123secret")));

    walls.set_account("", "").unwrap();
    assert!(!file.exists());
    assert!(walls.collections().is_err());
}

#[test]
fn a_picked_picture_lives_in_origamis_folder_and_goes_with_it() {
    let _one = ONE.lock().unwrap_or_else(|e| e.into_inner());
    let w = World::new();
    let before = w.home.join("Pictures/mine.jpg");
    fs::create_dir_all(before.parent().unwrap()).unwrap();
    fs::write(&before, "mine").unwrap();
    w.show(&before);

    let walls = w.walls();
    let file = walls.set("abc123").unwrap();
    assert_eq!(
        file,
        w.home
            .join(".local/share/origami/wallpapers/wallhaven-abc123.jpg")
    );
    assert!(w
        .log()
        .contains(&format!("omarchy theme bg set {}", file.display())));
    assert!(walls.set("../../x").is_err());
    w.show(&file);
    assert!(walls.saved()[0].current);
    assert!(
        walls.forget("abc123").is_err(),
        "the background in use stays"
    );

    let session = Session {
        compositor: Compositor::Hyprland,
        omarchy: true,
    };
    let report = Origami::open(Ctx::for_home(&w.home), session)
        .unwrap()
        .uninstall(false)
        .unwrap();
    assert!(
        report.iter().any(|l| l.contains("put back the background")),
        "{report:?}"
    );
    assert!(w.log().ends_with(&format!(
        "omarchy theme bg set {}\n",
        fs::canonicalize(&before).unwrap().display()
    )));
    assert!(!w.home.join(".local/share/origami").exists());
    assert_eq!(fs::read_to_string(&before).unwrap(), "mine");
}

#[test]
fn kept_wallpapers_move_to_pictures() {
    let _one = ONE.lock().unwrap_or_else(|e| e.into_inner());
    let w = World::new();
    let walls = w.walls();
    let file = walls.set("abc123").unwrap();
    w.show(&file);
    let session = Session {
        compositor: Compositor::Hyprland,
        omarchy: true,
    };
    Origami::open(Ctx::for_home(&w.home), session)
        .unwrap()
        .uninstall_keeping(false, true)
        .unwrap();
    let kept = w.home.join("Pictures/Wallpapers/wallhaven-abc123.jpg");
    assert!(fs::read(&kept).unwrap().starts_with(&[0xFF, 0xD8]));
    assert!(w
        .log()
        .ends_with(&format!("omarchy theme bg set {}\n", kept.display())));
    assert!(!w.home.join(".local/share/origami").exists());
}

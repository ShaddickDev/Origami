//! The no-trace guarantee: install modules on a fake Omarchy home, use them,
//! remove Origami, and the home must be byte-for-byte what it was before:
//! contents, permissions and folders.

use std::collections::BTreeMap;
use std::fs;
use std::os::unix::fs::PermissionsExt;
use std::path::{Path, PathBuf};
use std::process::Command;

use origamid::compositor::Compositor;
use origamid::{Ctx, Origami, Session};
use serde_json::Value;

type Snapshot = BTreeMap<String, (char, u32, Vec<u8>)>;

/// Every file, folder and link under `root`, with permissions and contents.
fn snapshot(root: &Path) -> Snapshot {
    fn walk(root: &Path, dir: &Path, out: &mut Snapshot) {
        for entry in fs::read_dir(dir).unwrap() {
            let path = entry.unwrap().path();
            let rel = path.strip_prefix(root).unwrap().display().to_string();
            let meta = fs::symlink_metadata(&path).unwrap();
            let mode = meta.permissions().mode() & 0o7777;
            if meta.file_type().is_symlink() {
                let target = fs::read_link(&path).unwrap();
                out.insert(rel, ('l', 0, target.display().to_string().into_bytes()));
            } else if meta.is_dir() {
                out.insert(rel, ('d', mode, Vec::new()));
                walk(root, &path, out);
            } else {
                out.insert(rel, ('f', mode, fs::read(&path).unwrap()));
            }
        }
    }
    let mut out = Snapshot::new();
    walk(root, root, &mut out);
    out
}

fn assert_same(before: &Snapshot, after: &Snapshot) {
    let paths: std::collections::BTreeSet<&String> = before.keys().chain(after.keys()).collect();
    let diffs: Vec<String> = paths
        .into_iter()
        .filter(|p| before.get(*p) != after.get(*p))
        .map(|p| match (before.get(p), after.get(p)) {
            (None, Some(_)) => format!("left behind: {p}"),
            (Some(_), None) => format!("missing: {p}"),
            (Some(a), Some(b)) if a.1 != b.1 => {
                format!("permissions changed: {p} {:o} -> {:o}", a.1, b.1)
            }
            _ => format!("content changed: {p}"),
        })
        .collect();
    assert!(
        diffs.is_empty(),
        "Origami left a trace:\n  {}",
        diffs.join("\n  ")
    );
}

/// A home folder shaped like a small Omarchy setup. shell.json is written
/// with 4-space indents and no final newline, so a rewrite would show.
fn fake_home() -> tempfile::TempDir {
    let home = tempfile::tempdir().unwrap();
    let omarchy = home.path().join(".config/omarchy");
    fs::create_dir_all(&omarchy).unwrap();
    fs::write(
        omarchy.join("shell.json"),
        "{\n    \"bar\": { \"id\": \"omarchy.bar\", \"position\": \"top\" },\n    \"dock\": {\n        \"pinned\": [\"discord\", \"files\"]\n    }\n}",
    )
    .unwrap();
    let existing = omarchy.join("existing.conf");
    fs::write(&existing, "the user's own settings\n").unwrap();
    fs::set_permissions(&existing, fs::Permissions::from_mode(0o600)).unwrap();
    fs::write(omarchy.join("broken.json"), "{ not json").unwrap();
    fs::create_dir_all(home.path().join(".local/share")).unwrap();
    home
}

fn fixture(name: &str) -> PathBuf {
    Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("tests/fixtures")
        .join(name)
}

fn origami(home: &Path) -> Origami {
    let session = Session {
        compositor: Compositor::Hyprland,
        omarchy: true,
    };
    Origami::open(Ctx::for_home(home), session).unwrap()
}

fn shell_json(home: &Path) -> Value {
    serde_json::from_slice(&fs::read(home.join(".config/omarchy/shell.json")).unwrap()).unwrap()
}

#[test]
fn install_then_uninstall_leaves_no_trace() {
    let home = fake_home();
    let before = snapshot(home.path());

    let mut o = origami(home.path());
    o.install(&fixture("hello")).unwrap();

    let h = home.path();
    assert_eq!(
        fs::read_to_string(h.join(".config/origami-hello/hello.conf")).unwrap(),
        "greeting = hello\n"
    );
    assert_eq!(
        fs::read_to_string(h.join(".config/omarchy/existing.conf")).unwrap(),
        "replaced by origami.hello\n"
    );
    let shell = shell_json(h);
    assert_eq!(shell["bar"]["origami"]["enabled"], Value::Bool(true));
    assert_eq!(shell["dock"]["pinned"][0], "origami");
    assert!(h.join(".config/origami-hello/state.json").exists());
    assert!(h.join(".local/state/origami").exists());

    // The app's own settings go too.
    fs::create_dir_all(h.join(".config/origami")).unwrap();
    fs::write(h.join(".config/origami/settings.json"), "{}").unwrap();

    let report = o.uninstall(false).unwrap();
    assert!(
        report.iter().any(|l| l.contains("removed Hello")),
        "{report:?}"
    );
    assert!(
        report
            .iter()
            .any(|l| l.contains("deleted ~/.config/origami")),
        "{report:?}"
    );
    assert_same(&before, &snapshot(h));
}

#[test]
fn turning_a_module_off_and_on_again() {
    let home = fake_home();
    let before = snapshot(home.path());
    let mut o = origami(home.path());
    o.install(&fixture("hello")).unwrap();
    o.disable("origami.hello", false).unwrap();
    assert!(!home.path().join(".config/origami-hello").exists());
    assert_eq!(shell_json(home.path())["dock"]["pinned"][0], "discord");
    o.enable("origami.hello").unwrap();
    assert_eq!(shell_json(home.path())["dock"]["pinned"][0], "origami");
    o.uninstall(false).unwrap();
    assert_same(&before, &snapshot(home.path()));
}

#[test]
fn the_users_own_later_changes_are_kept() {
    let home = fake_home();
    let h = home.path();
    let mut o = origami(h);
    o.install(&fixture("hello")).unwrap();

    // The user changes a setting Origami never touched.
    let mut shell = shell_json(h);
    shell["bar"]["position"] = "left".into();
    fs::write(
        h.join(".config/omarchy/shell.json"),
        serde_json::to_vec_pretty(&shell).unwrap(),
    )
    .unwrap();

    o.uninstall(false).unwrap();
    let shell = shell_json(h);
    assert_eq!(
        shell["bar"]["position"], "left",
        "the user's change was lost"
    );
    assert!(
        shell["bar"].get("origami").is_none(),
        "Origami's key was left behind"
    );
    assert_eq!(shell["dock"]["pinned"][0], "discord");
    assert!(!h.join(".local/state/origami").exists());
}

#[test]
fn modules_sharing_a_file_undo_in_a_safe_order() {
    let home = fake_home();
    let before = snapshot(home.path());
    let mut o = origami(home.path());
    o.install(&fixture("hello")).unwrap();
    o.install(&fixture("other")).unwrap();
    assert_eq!(shell_json(home.path())["bar"]["position"], "bottom");

    // other overwrote hello's file afterwards, so hello can't go first.
    let err = o.remove("origami.hello", false).unwrap_err().to_string();
    assert!(err.contains("origami.other"), "{err}");
    assert!(
        o.remove("origami.hello", true).is_err(),
        "the dry run must refuse too"
    );

    o.remove("origami.other", false).unwrap();
    assert_eq!(shell_json(home.path())["bar"]["position"], "top");
    o.remove("origami.hello", false).unwrap();
    o.uninstall(false).unwrap();
    assert_same(&before, &snapshot(home.path()));
}

#[test]
fn uninstall_handles_any_install_order() {
    let home = fake_home();
    let before = snapshot(home.path());
    let mut o = origami(home.path());
    o.install(&fixture("hello")).unwrap();
    o.install(&fixture("other")).unwrap();
    o.uninstall(false).unwrap();
    assert_same(&before, &snapshot(home.path()));
}

#[test]
fn a_failed_install_changes_nothing() {
    let home = fake_home();
    let before = snapshot(home.path());
    let mut o = origami(home.path());
    let err = o.install(&fixture("broken")).unwrap_err().to_string();
    assert!(err.contains("nothing was changed"), "{err}");
    assert!(
        !home.path().join(".config/origami-broken").exists(),
        "the first change was not undone"
    );
    assert!(o.modules().is_empty());
    o.uninstall(false).unwrap();
    assert_same(&before, &snapshot(home.path()));
}

#[test]
fn a_dry_run_changes_nothing() {
    let home = fake_home();
    let mut o = origami(home.path());
    o.install(&fixture("hello")).unwrap();
    let during = snapshot(home.path());
    let plan = o.remove("origami.hello", true).unwrap();
    assert!(
        plan.iter()
            .any(|l| l.contains("remove /bar/origami/enabled")),
        "{plan:?}"
    );
    o.disable("origami.hello", true).unwrap();
    assert_same(&during, &snapshot(home.path()));
    let plan = origami(home.path()).uninstall(true).unwrap();
    assert!(
        plan.iter()
            .any(|l| l.contains("delete ~/.local/state/origami")),
        "{plan:?}"
    );
    assert_same(&during, &snapshot(home.path()));
}

#[test]
fn modules_cannot_reach_outside_the_home_folder() {
    let home = fake_home();
    let ctx = Ctx::for_home(home.path());
    for bad in [
        "/etc/passwd",
        "~/../x",
        "~/",
        "~/.local/state/origami/ledger.json",
        "~/.config/origami/settings.json",
        "relative/path",
    ] {
        assert!(ctx.expand(bad).is_err(), "{bad} was allowed");
    }
}

#[test]
fn the_command_line_end_to_end() {
    let home = fake_home();
    let before = snapshot(home.path());
    let run = |args: &[&str]| {
        let out = Command::new(env!("CARGO_BIN_EXE_origamid"))
            .args(args)
            .env("HOME", home.path())
            .env_remove("XDG_STATE_HOME")
            .env_remove("XDG_DATA_HOME")
            .env_remove("XDG_CACHE_HOME")
            .env_remove("XDG_CONFIG_HOME")
            .output()
            .unwrap();
        assert!(
            out.status.success(),
            "{args:?}: {}",
            String::from_utf8_lossy(&out.stderr)
        );
        String::from_utf8(out.stdout).unwrap()
    };
    run(&["module", "install", fixture("hello").to_str().unwrap()]);
    assert!(run(&["module", "list"]).contains("origami.hello"));
    assert!(run(&["log"]).contains("remove /bar/origami/enabled"));
    run(&["uninstall", "--dry-run"]);
    let out = run(&["uninstall"]);
    assert!(out.contains("deleted ~/.local/state/origami"), "{out}");
    assert_same(&before, &snapshot(home.path()));
}

#[test]
fn add_reenables_disabled_module_and_prefers_shipped_folder() {
    let home = fake_home();
    // Put the shipped module inside ~/.local/share/origami/modules/spotlight
    // alongside the installed copy ~/.local/share/origami/modules/origami.spotlight
    // (where "origami.spotlight" sorts alphabetically before "spotlight").
    let modules_dir = home.path().join(".local/share/origami/modules");
    let shipped = modules_dir.join("spotlight");
    fs::create_dir_all(shipped.join("files")).unwrap();
    fs::write(
        shipped.join("module.toml"),
        r#"
id = "origami.spotlight"
name = "Spotlight"
version = "0.1.0"
description = "Test spotlight."

[[file]]
source = "files/note.txt"
target = "~/.config/origami-spotlight/note.txt"
"#,
    )
    .unwrap();
    fs::write(shipped.join("files/note.txt"), "v1\n").unwrap();

    let run = |args: &[&str]| {
        let out = Command::new(env!("CARGO_BIN_EXE_origamid"))
            .args(args)
            .env("HOME", home.path())
            .env("ORIGAMI_MODULES", &modules_dir)
            .env_remove("XDG_STATE_HOME")
            .env_remove("XDG_DATA_HOME")
            .env_remove("XDG_CACHE_HOME")
            .env_remove("XDG_CONFIG_HOME")
            .output()
            .unwrap();
        assert!(
            out.status.success(),
            "{args:?}: {}",
            String::from_utf8_lossy(&out.stderr)
        );
        String::from_utf8(out.stdout).unwrap()
    };

    run(&["module", "add", "origami.spotlight"]);
    assert_eq!(
        fs::read_to_string(home.path().join(".config/origami-spotlight/note.txt")).unwrap(),
        "v1\n"
    );

    // Disable (as profile switching or `module disable` does), leaving it installed & off.
    run(&["module", "disable", "origami.spotlight"]);
    assert!(!home.path().join(".config/origami-spotlight/note.txt").exists());

    // Update the shipped copy while disabled, then toggle back on via `module add`.
    fs::write(
        shipped.join("module.toml"),
        r#"
id = "origami.spotlight"
name = "Spotlight"
version = "0.2.0"
description = "Test spotlight."

[[file]]
source = "files/note.txt"
target = "~/.config/origami-spotlight/note.txt"
"#,
    )
    .unwrap();
    fs::write(shipped.join("files/note.txt"), "v2\n").unwrap();

    run(&["module", "add", "origami.spotlight"]);
    assert_eq!(
        fs::read_to_string(home.path().join(".config/origami-spotlight/note.txt")).unwrap(),
        "v2\n"
    );
    let list = run(&["module", "list"]);
    assert!(list.contains("0.2.0") && list.contains("on"), "{list}");

    // Adding an already-enabled module succeeds idempotently.
    let again = run(&["module", "add", "origami.spotlight"]);
    assert!(again.contains("already on"), "{again}");
}

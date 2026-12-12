//! When the login screen's theme is offered, and what it asks root to do,
//! against a made-up system root (nothing real is touched).

use std::fs;
use std::os::unix::fs::symlink;
use std::process::Command;

fn origamid(
    root: &std::path::Path,
    home: &std::path::Path,
    encrypted: bool,
    args: &[&str],
) -> (bool, String) {
    let out = Command::new(env!("CARGO_BIN_EXE_origamid"))
        .args(args)
        .env("HOME", home)
        .env("ORIGAMI_SYSTEM_ROOT", root)
        .env("ORIGAMI_ENCRYPTED", if encrypted { "1" } else { "0" })
        .env(
            "ORIGAMI_LOGIN_HELPER",
            root.join("usr/lib/origami/origami-login"),
        )
        .env("ORIGAMI_RELOAD_LOG", home.join("log"))
        .env_remove("XDG_CONFIG_HOME")
        .env_remove("XDG_STATE_HOME")
        .env_remove("XDG_DATA_HOME")
        .env_remove("XDG_CACHE_HOME")
        .output()
        .unwrap();
    let text =
        String::from_utf8_lossy(&out.stdout).into_owned() + &String::from_utf8_lossy(&out.stderr);
    (out.status.success(), text)
}

#[test]
fn offered_only_with_sddm_and_no_encrypted_drive() {
    let root = tempfile::tempdir().unwrap();
    let home = tempfile::tempdir().unwrap();
    let r = root.path();
    let (_, s) = origamid(r, home.path(), false, &["login", "status"]);
    assert!(
        s.contains("\"offered\": false") && s.contains("no login screen"),
        "{s}"
    );

    fs::create_dir_all(r.join("etc/systemd/system")).unwrap();
    symlink(
        "/usr/lib/systemd/system/sddm.service",
        r.join("etc/systemd/system/display-manager.service"),
    )
    .unwrap();
    let (_, s) = origamid(r, home.path(), false, &["login", "status"]);
    assert!(s.contains("system package"), "{s}");

    fs::create_dir_all(r.join("usr/share/sddm/themes/origami")).unwrap();
    fs::write(r.join("usr/share/sddm/themes/origami/Main.qml"), "").unwrap();
    fs::create_dir_all(r.join("usr/lib/origami")).unwrap();
    fs::write(r.join("usr/lib/origami/origami-login"), "").unwrap();
    let (_, s) = origamid(r, home.path(), true, &["login", "status"]);
    assert!(s.contains("encrypted"), "{s}");
    let (ok, _) = origamid(r, home.path(), true, &["login", "apply"]);
    assert!(!ok, "never applied with an encrypted drive");

    let (_, s) = origamid(r, home.path(), false, &["login", "status"]);
    assert!(s.contains("\"offered\": true"), "{s}");
    let theme = home.path().join(".local/state/omarchy/current/theme");
    fs::create_dir_all(&theme).unwrap();
    fs::write(
        theme.join("colors.toml"),
        "background = \"#101010\"\nforeground = \"#eeeeee\"\naccent = \"#ff8800\"\n",
    )
    .unwrap();
    let (ok, s) = origamid(r, home.path(), false, &["login", "apply"]);
    assert!(ok, "{s}");
    let log = fs::read_to_string(home.path().join("log")).unwrap();
    assert!(
        log.contains("pkexec") && log.ends_with("apply #101010 #eeeeee #ff8800\n"),
        "{log}"
    );
}

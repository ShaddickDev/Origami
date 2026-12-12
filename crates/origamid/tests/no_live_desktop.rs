//! With ORIGAMI_RELOAD_LOG set (tests, scratch runs), nothing that changes the
//! desktop may run: Omarchy's theme command alone recolours the running shell,
//! the browsers and the boot splash, whatever HOME says.

use std::fs;
use std::os::unix::fs::PermissionsExt;
use std::process::Command;

#[test]
fn omarchy_changes_are_only_logged() {
    let home = tempfile::tempdir().unwrap();
    let h = home.path();
    // A stand-in omarchy: answers lists, and leaves a mark if asked to change anything.
    let fake = h.join("omarchy");
    fs::write(
        &fake,
        format!(
            "#!/bin/sh\ncase \"$1 $2\" in\n  'font list') echo Iosevka ;;\n  'font current') echo Iosevka ;;\n  'theme list') ;;\n  *) touch '{}' ;;\nesac\n",
            h.join("ran").display()
        ),
    )
    .unwrap();
    fs::set_permissions(&fake, fs::Permissions::from_mode(0o755)).unwrap();
    let run = |args: &[&str]| {
        Command::new(env!("CARGO_BIN_EXE_origamid"))
            .args(args)
            .env("HOME", h)
            .env("ORIGAMI_OMARCHY", &fake)
            .env("ORIGAMI_RELOAD_LOG", h.join("log"))
            .env_remove("XDG_CONFIG_HOME")
            .env_remove("XDG_STATE_HOME")
            .env_remove("XDG_DATA_HOME")
            .env_remove("XDG_CACHE_HOME")
            .output()
            .unwrap()
    };
    let out = run(&["extras", "font", "set", "Iosevka"]);
    assert!(
        out.status.success(),
        "{}",
        String::from_utf8_lossy(&out.stderr)
    );
    assert!(!h.join("ran").exists(), "omarchy ran for real");
    let log = fs::read_to_string(h.join("log")).unwrap();
    assert!(log.contains("omarchy font set Iosevka"), "{log}");
}

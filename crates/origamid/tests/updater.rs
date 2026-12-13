//! GitHub push update checker and self-update script tests.

use std::fs;
use std::process::Command;

use origamid::updater::Updater;
use origamid::Ctx;

#[test]
fn update_check_detects_new_github_commit_and_deduplicates_notifications() {
    let dir = tempfile::tempdir().unwrap();
    let payload = dir.path().join("commit.json");
    let old_sha = "1111111111111111111111111111111111111111";
    let new_sha = "2222222222222222222222222222222222222222";
    fs::write(
        &payload,
        format!(
            r#"{{
  "sha": "{new_sha}",
  "html_url": "https://github.com/ShaddickDev/Origami/commit/{new_sha}",
  "commit": {{
    "message": "Polish Notch animation\n\nDetails here.",
    "committer": {{ "date": "2026-12-13T16:00:00Z" }}
  }}
}}"#
        ),
    )
    .unwrap();

    let url = format!("file://{}", payload.display());
    let out = Command::new(env!("CARGO_BIN_EXE_origamid"))
        .args(["update", "check"])
        .env("HOME", dir.path())
        .env("XDG_STATE_HOME", dir.path().join("state"))
        .env("XDG_CONFIG_HOME", dir.path().join("config"))
        .env("ORIGAMI_UPDATE_URL", &url)
        .env("ORIGAMI_INSTALLED_COMMIT", old_sha)
        .output()
        .unwrap();
    assert!(
        out.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&out.stderr)
    );
    let st: serde_json::Value = serde_json::from_slice(&out.stdout).unwrap();
    assert_eq!(st["available"], true);
    assert_eq!(st["installed_commit"], old_sha);
    assert_eq!(st["latest_commit"], new_sha);
    assert_eq!(st["latest_short"], "2222222");
    assert_eq!(st["latest_subject"], "Polish Notch animation");

    // Once installed matches latest, available becomes false.
    let out2 = Command::new(env!("CARGO_BIN_EXE_origamid"))
        .args(["update", "status"])
        .env("HOME", dir.path())
        .env("XDG_STATE_HOME", dir.path().join("state"))
        .env("XDG_CONFIG_HOME", dir.path().join("config"))
        .env("ORIGAMI_INSTALLED_COMMIT", new_sha)
        .output()
        .unwrap();
    assert!(out2.status.success());
    let st2: serde_json::Value = serde_json::from_slice(&out2.stdout).unwrap();
    assert_eq!(st2["available"], false);

    // Notification deduplication: notifies once per commit.
    let ctx = Ctx {
        home: dir.path().to_path_buf(),
        config: dir.path().join("config/origami"),
        state: dir.path().join("state/origami"),
        data: dir.path().join("data/origami"),
        cache: dir.path().join("cache/origami"),
    };
    let updater = Updater::new(ctx);
    updater.record_installed_commit(old_sha).unwrap();
    let status = updater.status();
    assert!(updater.should_notify(&status));
    updater.mark_notified(new_sha).unwrap();
    assert!(!updater.should_notify(&status));
}

#[test]
fn generated_update_script_passes_bash_syntax_check() {
    let dir = tempfile::tempdir().unwrap();
    let ctx = Ctx {
        home: dir.path().to_path_buf(),
        config: dir.path().join("config/origami"),
        state: dir.path().join("state/origami"),
        data: dir.path().join("data/origami"),
        cache: dir.path().join("cache/origami"),
    };
    let updater = Updater::new(ctx);
    let script_path = dir.path().join("run-update.sh");
    fs::write(&script_path, updater.build_update_script(true)).unwrap();

    let out = Command::new("bash")
        .args(["-n", &script_path.to_string_lossy()])
        .output()
        .unwrap();
    assert!(
        out.status.success(),
        "bash -n failed: {}",
        String::from_utf8_lossy(&out.stderr)
    );
}

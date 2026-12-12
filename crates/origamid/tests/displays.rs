//! Displays through a made-up `omarchy` that lists two monitors and records
//! what it's asked to change: only listed displays and well-formed values
//! ever reach it.

use std::fs;
use std::os::unix::fs::PermissionsExt;

use origamid::desktop::{Desktop, DisplayPart};

const STATE: &str = r#"[{"name":"DP-1","make":"Paper Co","model":"Fold 27","enabled":true,"focused":true,"width":2560,"height":1440,"refreshRate":143.99,"scale":1.25,"x":0,"y":0,"transform":0,"availableModes":["2560x1440@143.99Hz","1920x1080@60.00Hz"]},{"name":"HDMI-A-1","width":1920,"height":1080,"x":2048,"y":0,"availableModes":["1920x1080@60.00Hz"]}]"#;

struct Fake {
    dir: tempfile::TempDir,
}

impl Fake {
    fn new() -> Fake {
        let dir = tempfile::tempdir().unwrap();
        fs::write(
            dir.path().join("state"),
            format!("65\n\nDP-1\n1\n{STATE}\n"),
        )
        .unwrap();
        let script = format!(
            "#!/bin/sh\nif [ \"$1 $2\" = 'monitor state' ]; then cat '{}'; exit 0; fi\n\
             if [ \"$1 $2\" = 'hyprland monitor' ]; then echo \"$*\" >> '{}'; exit 0; fi\nexit 2\n",
            dir.path().join("state").display(),
            dir.path().join("calls").display()
        );
        fs::write(dir.path().join("omarchy"), script).unwrap();
        fs::set_permissions(
            dir.path().join("omarchy"),
            fs::Permissions::from_mode(0o755),
        )
        .unwrap();
        Fake { dir }
    }

    fn desktop(&self) -> Desktop {
        Desktop::at(
            self.dir.path().join("home"),
            self.dir.path().join("share"),
            Some(self.dir.path().join("omarchy")),
            self.dir.path().join("uptime"),
        )
    }

    fn calls(&self) -> Vec<String> {
        fs::read_to_string(self.dir.path().join("calls"))
            .unwrap_or_default()
            .lines()
            .map(String::from)
            .collect()
    }
}

#[test]
fn displays_are_read_from_omarchy() {
    let fake = Fake::new();
    let displays = fake.desktop().displays().unwrap();
    assert_eq!(displays.len(), 2);
    assert_eq!(displays[0].name, "DP-1");
    assert_eq!(displays[0].scale, 1.25);
    assert_eq!(displays[0].available_modes.len(), 2);
    // Missing fields take sensible values.
    assert_eq!(displays[1].scale, 1.0);
    assert_eq!(displays[1].x, 2048);
}

#[test]
fn changes_go_through_omarchy() {
    let fake = Fake::new();
    let d = fake.desktop();
    d.set_display("DP-1", DisplayPart::Mode, "1920x1080@60.00Hz")
        .unwrap();
    d.set_display("DP-1", DisplayPart::Scale, "1.5").unwrap();
    d.set_display("HDMI-A-1", DisplayPart::Rotation, "90")
        .unwrap();
    d.arrange_displays("DP-1=0x0 HDMI-A-1=-1920x120").unwrap();
    assert_eq!(
        fake.calls(),
        [
            "hyprland monitor resolution --monitor DP-1 1920x1080@60.00",
            "hyprland monitor scaling --monitor DP-1 1.5",
            "hyprland monitor rotate --monitor HDMI-A-1 90",
            "hyprland monitor layout DP-1=0x0 HDMI-A-1=-1920x120",
        ]
    );
}

#[test]
fn nothing_odd_reaches_omarchy() {
    let fake = Fake::new();
    let d = fake.desktop();
    assert!(d.set_display("DP-9", DisplayPart::Scale, "1").is_err());
    assert!(d
        .set_display("DP-1", DisplayPart::Mode, "3840x2160@60")
        .is_err());
    assert!(d.set_display("DP-1", DisplayPart::Scale, "9").is_err());
    assert!(d
        .set_display("DP-1", DisplayPart::Scale, "1;reboot")
        .is_err());
    assert!(d.set_display("DP-1", DisplayPart::Rotation, "45").is_err());
    assert!(d.arrange_displays("DP-1=0x0;x").is_err());
    assert!(d.arrange_displays("DP-9=0x0").is_err());
    assert!(d.arrange_displays("").is_err());
    assert!(DisplayPart::parse("brightness").is_err());
    assert!(fake.calls().is_empty());
}

//! A persistent off switch. Keep the original selection until every restore
//! operation has succeeded, so an interrupted restore can be retried.
use crate::{
    colors::{Colors, Mode},
    ctx::Ctx,
    desktop, extras, fsx, login, Origami, Result,
};
use serde::{Deserialize, Serialize};
use std::fs;

#[derive(Default, Serialize, Deserialize)]
struct Selection {
    modules: Vec<String>,
    shells: Vec<(String, bool, bool)>,
    colors: Mode,
    login: bool,
}

fn snapshot_selection(origami: &Origami, colors: &Colors) -> Selection {
    Selection {
        modules: extras::modules_on(origami),
        shells: origami
            .shells()
            .into_iter()
            .filter(|s| s.installed && (s.running || s.at_login))
            .map(|s| (s.id, s.running, s.at_login))
            .collect(),
        colors: colors.status().mode,
        login: login::is_active(),
    }
}

pub fn disabled(ctx: &Ctx) -> bool {
    ctx.state.join("disabled.json").exists()
}

impl Origami {
    pub fn set_session(&mut self, enable: bool) -> Result<()> {
        self.begin()?;
        let marker = self.ctx.state.join("disabled.json");
        let colors = Colors::from_env()?;
        let saved: Selection = if marker.exists() {
            match fs::read(&marker)
                .ok()
                .and_then(|bytes| serde_json::from_slice(&bytes).ok())
            {
                Some(saved) => saved,
                // A zero-byte or corrupt marker (e.g. after a hard reset) must
                // never lock the user out of re-enabling or re-disabling Origami.
                None if enable => Selection::default(),
                None => {
                    let selection = snapshot_selection(self, &colors);
                    fsx::write_atomic(&marker, &serde_json::to_vec(&selection)?, 0o600)?;
                    selection
                }
            }
        } else if enable {
            return Ok(());
        } else {
            let selection = snapshot_selection(self, &colors);
            fsx::write_atomic(&marker, &serde_json::to_vec(&selection)?, 0o600)?;
            selection
        };
        if enable {
            for id in &saved.modules {
                self.enable(id)?;
            }
            for (id, running, at_login) in &saved.shells {
                if *at_login {
                    self.shell_at_login(id, true)?;
                }
                if *running {
                    self.shell_start(id)?;
                }
            }
            if saved.colors != Mode::Off {
                colors.set_mode(saved.colors, &[])?;
            }
            if saved.login && !login::is_active() {
                login::apply(&self.ctx)?;
            }
            fs::remove_file(marker)?;
            // Only now may helpers activate origamid on the session bus.
            for id in &saved.modules {
                match id.as_str() {
                    "origami.spotlight" => {
                        desktop::SPOTLIGHT.start();
                    }
                    "origami.flyout" => {
                        desktop::FLYOUT.start();
                    }
                    "origami.bar" if !self.session.omarchy => {
                        desktop::BAR.start();
                    }
                    _ => {}
                }
            }
        } else {
            for id in extras::modules_on(self).iter().rev() {
                self.disable(id, false)?;
            }
            for (id, running, at_login) in &saved.shells {
                if *running {
                    self.shell_stop(id)?;
                }
                if *at_login {
                    self.shell_at_login(id, false)?;
                }
            }
            if saved.colors != Mode::Off {
                colors.set_mode(Mode::Off, &[])?;
            }
            if saved.login {
                login::remove()?;
            }
            // Also catch resident helpers whose owning module has already gone.
            for helper in [&desktop::BAR, &desktop::SPOTLIGHT, &desktop::FLYOUT] {
                helper.stop();
            }
        }
        Ok(())
    }
}

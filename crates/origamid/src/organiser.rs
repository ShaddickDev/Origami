//! The frame organiser's keys: Super + Ctrl + Alt + arrows move the focused
//! frame through zones of its display, the way snap layouts do. Halves come
//! first, then quarters, up to the whole display; the way back down returns
//! the frame to a centred size. A frame that was tiled floats to take its
//! zone (Super + T tiles it again).

use serde_json::{Map, Value};

use crate::error::{fail, Error, Result};

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Dir {
    Left,
    Right,
    Up,
    Down,
}

impl Dir {
    pub fn parse(s: &str) -> Result<Dir> {
        Ok(match s {
            "left" => Dir::Left,
            "right" => Dir::Right,
            "up" => Dir::Up,
            "down" => Dir::Down,
            _ => return fail(format!("{s:?}: move left, right, up or down")),
        })
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Zone {
    Whole,
    Left,
    Right,
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight,
    Centre,
}

pub const ZONES: [Zone; 8] = [
    Zone::Whole,
    Zone::Left,
    Zone::Right,
    Zone::TopLeft,
    Zone::TopRight,
    Zone::BottomLeft,
    Zone::BottomRight,
    Zone::Centre,
];

#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Rect {
    pub x: f64,
    pub y: f64,
    pub w: f64,
    pub h: f64,
}

impl Rect {
    // Hyprland positions the client below the external titlebar.
    fn inset_top(self, pixels: f64) -> Self {
        Self {
            y: self.y + pixels,
            h: (self.h - pixels).max(1.0),
            ..self
        }
    }

    fn near(&self, o: &Rect) -> bool {
        let t = 12.0;
        (self.x - o.x).abs() <= t
            && (self.y - o.y).abs() <= t
            && (self.w - o.w).abs() <= t
            && (self.h - o.h).abs() <= t
    }
}

/// Where a zone lies in a display's free area, with `outer` gaps at the
/// display's edges and `inner` gaps between zones.
pub fn zone_rect(zone: Zone, area: Rect, outer: f64, inner: f64) -> Rect {
    let x0 = area.x + outer;
    let y0 = area.y + outer;
    let w = (area.w - 2.0 * outer).max(1.0);
    let h = (area.h - 2.0 * outer).max(1.0);
    let half_w = ((w - inner) / 2.0).floor();
    let half_h = ((h - inner) / 2.0).floor();
    let right = x0 + w - half_w;
    let bottom = y0 + h - half_h;
    let r = |x, y, w, h| Rect { x, y, w, h };
    match zone {
        Zone::Whole => r(x0, y0, w, h),
        Zone::Left => r(x0, y0, half_w, h),
        Zone::Right => r(right, y0, half_w, h),
        Zone::TopLeft => r(x0, y0, half_w, half_h),
        Zone::TopRight => r(right, y0, half_w, half_h),
        Zone::BottomLeft => r(x0, bottom, half_w, half_h),
        Zone::BottomRight => r(right, bottom, half_w, half_h),
        Zone::Centre => {
            let (cw, ch) = ((w * 0.6).floor(), (h * 0.7).floor());
            r(
                x0 + ((w - cw) / 2.0).floor(),
                y0 + ((h - ch) / 2.0).floor(),
                cw,
                ch,
            )
        }
    }
}

/// Which zone a frame fills now, if any.
pub fn zone_of(frame: Rect, area: Rect, outer: f64, inner: f64) -> Option<Zone> {
    ZONES
        .into_iter()
        .find(|z| zone_rect(*z, area, outer, inner).near(&frame))
}

/// Where a key takes a frame from a zone (or from no zone); None when it's
/// already as far as that key goes.
pub fn next(from: Option<Zone>, dir: Dir) -> Option<Zone> {
    use Dir as D;
    use Zone as Z;
    match (from, dir) {
        (None | Some(Z::Centre) | Some(Z::Whole), D::Left) => Some(Z::Left),
        (None | Some(Z::Centre) | Some(Z::Whole), D::Right) => Some(Z::Right),
        (None | Some(Z::Centre), D::Up) => Some(Z::Whole),
        (None | Some(Z::Whole), D::Down) => Some(Z::Centre),
        (Some(Z::Whole), D::Up) | (Some(Z::Centre), D::Down) => None,

        (Some(Z::Left), D::Left) | (Some(Z::Right), D::Right) => None,
        (Some(Z::Left), D::Right) | (Some(Z::Right), D::Left) => Some(Z::Centre),
        (Some(Z::Left), D::Up) => Some(Z::TopLeft),
        (Some(Z::Left), D::Down) => Some(Z::BottomLeft),
        (Some(Z::Right), D::Up) => Some(Z::TopRight),
        (Some(Z::Right), D::Down) => Some(Z::BottomRight),

        (Some(Z::TopLeft), D::Up) | (Some(Z::TopRight), D::Up) => Some(Z::Whole),
        (Some(Z::TopLeft), D::Down) => Some(Z::Left),
        (Some(Z::TopRight), D::Down) => Some(Z::Right),
        (Some(Z::TopLeft), D::Right) => Some(Z::TopRight),
        (Some(Z::TopRight), D::Left) => Some(Z::TopLeft),
        (Some(Z::TopLeft), D::Left) | (Some(Z::TopRight), D::Right) => None,

        (Some(Z::BottomLeft), D::Up) => Some(Z::Left),
        (Some(Z::BottomRight), D::Up) => Some(Z::Right),
        (Some(Z::BottomLeft), D::Right) => Some(Z::BottomRight),
        (Some(Z::BottomRight), D::Left) => Some(Z::BottomLeft),
        (Some(Z::BottomLeft), D::Left | D::Down) | (Some(Z::BottomRight), D::Right | D::Down) => {
            None
        }
    }
}

/// The display's free area in layout pixels: its size over its scale,
/// turned when it's rotated, less what bars keep for themselves.
pub fn free_area(monitor: &Value) -> Option<Rect> {
    let n = |k: &str| monitor.get(k).and_then(Value::as_f64);
    let scale = n("scale").filter(|s| *s > 0.0).unwrap_or(1.0);
    let (mut w, mut h) = (n("width")? / scale, n("height")? / scale);
    if n("transform").unwrap_or(0.0) as i64 % 2 == 1 {
        std::mem::swap(&mut w, &mut h);
    }
    let res: Vec<f64> = monitor
        .get("reserved")
        .and_then(Value::as_array)
        .map(|a| a.iter().filter_map(Value::as_f64).collect())
        .unwrap_or_default();
    let r = |i: usize| res.get(i).copied().unwrap_or(0.0);
    Some(Rect {
        x: n("x")? + r(0),
        y: n("y")? + r(1),
        w: w - r(0) - r(2),
        h: h - r(1) - r(3),
    })
}

fn gaps(settings: &Map<String, Value>) -> (f64, f64) {
    let get = |k: &str, d: f64| {
        settings
            .get(k)
            .and_then(Value::as_f64)
            .unwrap_or(d)
            .clamp(0.0, 60.0)
    };
    (get("frames.gapsOut", 10.0), get("frames.gapsIn", 5.0))
}

fn titlebar_height() -> f64 {
    hyprctl_query(&["getoption", "plugin:hyprbars:bar_height"])
        .ok()
        .and_then(|v| v["int"].as_f64())
        .unwrap_or(0.0)
        .max(0.0)
}

fn hyprctl_json(what: &str) -> Result<Value> {
    hyprctl_query(&[what])
}

fn hyprctl_query(args: &[&str]) -> Result<Value> {
    let out = std::process::Command::new("hyprctl")
        .arg("-j")
        .args(args)
        .output()
        .map_err(|e| Error(format!("could not run hyprctl: {e}")))?;
    serde_json::from_slice(&out.stdout).map_err(|_| Error("Hyprland didn't answer".into()))
}

/// What to tell Hyprland to put a frame in a zone.
pub fn commands(address: &str, floating: bool, to: Rect) -> Vec<String> {
    let w = format!("address:{address}");
    let mut out = Vec::new();
    if !floating {
        out.push(format!(
            "hl.dsp.window.float({{ window = \"{w}\", action = \"toggle\" }})"
        ));
    }
    out.push(format!(
        "hl.dsp.window.resize({{ window = \"{w}\", x = {}, y = {} }})",
        to.w as i64, to.h as i64
    ));
    out.push(format!(
        "hl.dsp.window.move({{ window = \"{w}\", x = {}, y = {} }})",
        to.x as i64, to.y as i64
    ));
    out
}

/// The snap layouts the picker offers: each zone as fractions of the
/// display (left, top, right, bottom).
pub const LAYOUTS: &[(&str, &[[f64; 4]])] = &[
    ("halves", &[[0.0, 0.0, 0.5, 1.0], [0.5, 0.0, 1.0, 1.0]]),
    (
        "thirds",
        &[
            [0.0, 0.0, 1.0 / 3.0, 1.0],
            [1.0 / 3.0, 0.0, 2.0 / 3.0, 1.0],
            [2.0 / 3.0, 0.0, 1.0, 1.0],
        ],
    ),
    (
        "wide-left",
        &[[0.0, 0.0, 2.0 / 3.0, 1.0], [2.0 / 3.0, 0.0, 1.0, 1.0]],
    ),
    (
        "wide-middle",
        &[
            [0.0, 0.0, 0.25, 1.0],
            [0.25, 0.0, 0.75, 1.0],
            [0.75, 0.0, 1.0, 1.0],
        ],
    ),
    (
        "quarters",
        &[
            [0.0, 0.0, 0.5, 0.5],
            [0.5, 0.0, 1.0, 0.5],
            [0.0, 0.5, 0.5, 1.0],
            [0.5, 0.5, 1.0, 1.0],
        ],
    ),
    (
        "side-stack",
        &[
            [0.0, 0.0, 0.5, 1.0],
            [0.5, 0.0, 1.0, 0.5],
            [0.5, 0.5, 1.0, 1.0],
        ],
    ),
];

/// A zone of a layout in the display's free area: gaps at the display's
/// edges, half an inner gap on each side between zones.
pub fn layout_rect(f: [f64; 4], area: Rect, outer: f64, inner: f64) -> Rect {
    let x0 = area.x + outer;
    let y0 = area.y + outer;
    let w = (area.w - 2.0 * outer).max(1.0);
    let h = (area.h - 2.0 * outer).max(1.0);
    let edge = |start: f64, size: f64, frac: f64, lead: bool| {
        let at = start + (size * frac).round();
        if frac <= 0.0 || frac >= 1.0 {
            at
        } else if lead {
            at + (inner / 2.0).ceil()
        } else {
            at - (inner / 2.0).floor()
        }
    };
    let (l, t) = (edge(x0, w, f[0], true), edge(y0, h, f[1], true));
    let (r, b) = (edge(x0, w, f[2], false), edge(y0, h, f[3], false));
    Rect {
        x: l,
        y: t,
        w: (r - l).max(1.0),
        h: (b - t).max(1.0),
    }
}

/// A built-in layout's zones, or one of the user's own.
pub fn layout(name: &str) -> Result<Vec<[f64; 4]>> {
    if let Some((_, z)) = LAYOUTS.iter().find(|(n, _)| *n == name) {
        return Ok(z.to_vec());
    }
    customs()
        .into_iter()
        .find(|c| c.name == name)
        .map(|c| c.zones)
        .ok_or_else(|| Error(format!("{name:?} isn't a snap layout")))
}

/// A snap layout of the user's own, from the Frames page: for one display
/// (by its name) or, with no display, for every one.
#[derive(Clone, Debug, PartialEq, serde::Serialize, serde::Deserialize)]
pub struct Custom {
    pub name: String,
    #[serde(default)]
    pub display: String,
    pub zones: Vec<[f64; 4]>,
}

const MAX_CUSTOM: usize = 24;
const MAX_ZONES: usize = 8;

/// A layout that can be used: a plain name not taken by a built-in one,
/// a plain display name, and one to eight zones inside the display, each
/// with some size.
pub fn valid_custom(c: &Custom) -> bool {
    let plain = |s: &str, empty_ok: bool| {
        (empty_ok || !s.is_empty())
            && s.len() <= 40
            && s.chars()
                .all(|ch| ch.is_alphanumeric() || " -_.".contains(ch))
    };
    plain(&c.name, false)
        && !c.name.trim().is_empty()
        && plain(&c.display, true)
        && !LAYOUTS.iter().any(|(n, _)| *n == c.name)
        && (1..=MAX_ZONES).contains(&c.zones.len())
        && c.zones.iter().all(|z| {
            z.iter().all(|v| v.is_finite() && (0.0..=1.0).contains(v))
                && z[2] - z[0] >= 0.05
                && z[3] - z[1] >= 0.05
        })
}

fn customs_file() -> Option<std::path::PathBuf> {
    crate::ctx::Ctx::from_env()
        .ok()
        .map(|c| c.config.join("layouts.json"))
}

/// The user's own layouts that can be used, at most MAX_CUSTOM.
pub fn customs() -> Vec<Custom> {
    customs_file()
        .and_then(|p| std::fs::read(p).ok())
        .and_then(|b| serde_json::from_slice::<Vec<Custom>>(&b).ok())
        .unwrap_or_default()
        .into_iter()
        .filter(valid_custom)
        .take(MAX_CUSTOM)
        .collect()
}

/// The layouts offered on `display`: the built-in ones, then the user's
/// own for every display or for this one.
pub fn layouts_for(display: Option<&str>, own: &[Custom]) -> Vec<(String, Vec<[f64; 4]>)> {
    let mut out: Vec<(String, Vec<[f64; 4]>)> = LAYOUTS
        .iter()
        .map(|(n, z)| (n.to_string(), z.to_vec()))
        .collect();
    for c in own {
        if c.display.is_empty() || Some(c.display.as_str()) == display {
            out.push((c.name.clone(), c.zones.clone()));
        }
    }
    out
}

/// The focused display's name, when Hyprland says.
pub fn focused_display() -> Option<String> {
    hyprctl_json("monitors")
        .ok()?
        .as_array()?
        .iter()
        .find_map(|m| {
            (m.get("focused").and_then(Value::as_bool) == Some(true))
                .then(|| m.get("name").and_then(Value::as_str).map(str::to_string))
                .flatten()
        })
}

/// Frames snapped together, to put back together later.
#[derive(Clone, Debug, PartialEq, serde::Serialize, serde::Deserialize)]
pub struct Group {
    pub layout: String,
    /// Each frame's zone and address.
    pub frames: Vec<(usize, String)>,
}

const MAX_GROUPS: usize = 12;

fn groups_file() -> Result<std::path::PathBuf> {
    Ok(crate::ctx::Ctx::from_env()?.state.join("snap-groups.json"))
}

fn read_groups() -> Vec<Group> {
    groups_file()
        .ok()
        .and_then(|p| std::fs::read(p).ok())
        .and_then(|b| serde_json::from_slice(&b).ok())
        .unwrap_or_default()
}

/// `groups` with `new` added last: a frame belongs to one group, so older
/// groups lose it (and go when fewer than two are left), and only the
/// newest MAX_GROUPS stay.
pub fn add_group(mut groups: Vec<Group>, new: Group) -> Vec<Group> {
    for g in &mut groups {
        g.frames
            .retain(|(_, a)| !new.frames.iter().any(|(_, b)| a == b));
    }
    groups.retain(|g| g.frames.len() >= 2);
    groups.push(new);
    let over = groups.len().saturating_sub(MAX_GROUPS);
    groups.drain(..over);
    groups
}

/// Remembers frames snapped together with a layout.
pub fn save_group(layout_name: &str, frames: &[(usize, String)]) -> Result<()> {
    let zones = layout(layout_name)?;
    if frames.len() < 2 {
        return fail("a group is two frames or more");
    }
    if frames
        .iter()
        .any(|(z, a)| *z >= zones.len() || !valid_address(a))
    {
        return fail("that isn't a frame in a zone of the layout");
    }
    let groups = add_group(
        read_groups(),
        Group {
            layout: layout_name.to_string(),
            frames: frames.to_vec(),
        },
    );
    let path = groups_file()?;
    if let Some(dir) = path.parent() {
        std::fs::create_dir_all(dir).map_err(|e| Error(format!("{}: {e}", dir.display())))?;
    }
    let text = serde_json::to_vec_pretty(&groups).map_err(|e| Error(e.to_string()))?;
    crate::fsx::write_atomic(&path, &text, 0o600)
}

/// The newest group with `address` in it, keeping only frames still open.
pub fn group_of(groups: &[Group], address: &str, open: &[String]) -> Option<Group> {
    let g = groups
        .iter()
        .rev()
        .find(|g| g.frames.iter().any(|(_, a)| a == address))?;
    let frames: Vec<(usize, String)> = g
        .frames
        .iter()
        .filter(|(_, a)| open.contains(a))
        .cloned()
        .collect();
    (frames.len() >= 2).then(|| Group {
        layout: g.layout.clone(),
        frames,
    })
}

/// Runs a `;`-separated `hyprctl --batch` command list and checks that every
/// dispatcher reply succeeded (`hyprctl --batch` exits 0 even when a command
/// fails with `error: ...` on stdout).
fn hyprctl_batch(cmds: &[String]) -> Result<()> {
    let batch = cmds
        .iter()
        .map(|c| format!("dispatch {c}"))
        .collect::<Vec<_>>()
        .join(" ; ");
    let out = std::process::Command::new("hyprctl")
        .args(["--batch", &batch])
        .output()
        .map_err(|_| Error("Hyprland didn't move the frame".into()))?;
    if !out.status.success() {
        return fail("Hyprland didn't move the frame");
    }
    let reply = String::from_utf8_lossy(&out.stdout);
    let ok = reply
        .lines()
        .map(str::trim)
        .filter(|l| !l.is_empty())
        .all(|l| l == "ok");
    if ok {
        Ok(())
    } else {
        fail("Hyprland didn't move the frame")
    }
}

/// Puts the focused (or explicitly named) frame's group back together on its
/// display and workspace, each frame in its zone, and leaves that frame focused.
/// Says how many moved.
pub fn restore_group(settings: &Map<String, Value>) -> Result<usize> {
    restore_group_for(settings, None)
}

pub fn restore_group_for(settings: &Map<String, Value>, address: Option<&str>) -> Result<usize> {
    let clients = hyprctl_json("clients")?;
    let active = hyprctl_json("activewindow")?;
    let address = match address {
        Some(a) if valid_address(a) => a.to_string(),
        Some(_) => return fail("that isn't a frame's address"),
        None => match active
            .get("address")
            .and_then(Value::as_str)
            .filter(|a| valid_address(a))
        {
            Some(a) => a.to_string(),
            None => return Ok(0),
        },
    };
    let anchor = clients
        .as_array()
        .into_iter()
        .flatten()
        .find(|c| c.get("address").and_then(Value::as_str) == Some(address.as_str()))
        .unwrap_or(&active);
    let monitor_id = anchor.get("monitor").and_then(Value::as_i64);
    let target_ws = anchor
        .get("workspace")
        .and_then(|w| w.get("id"))
        .and_then(Value::as_i64);
    let open: Vec<String> = clients
        .as_array()
        .into_iter()
        .flatten()
        .filter_map(|c| c.get("address").and_then(Value::as_str).map(str::to_string))
        .collect();
    let Some(group) = group_of(&read_groups(), &address, &open) else {
        return Ok(0);
    };
    let zones = layout(&group.layout)?;
    let monitors = hyprctl_json("monitors")?;
    let monitor = monitors
        .as_array()
        .and_then(|a| {
            a.iter()
                .find(|m| m.get("id").and_then(Value::as_i64) == monitor_id)
        })
        .ok_or_else(|| Error("couldn't find the display".into()))?;
    let area =
        free_area(monitor).ok_or_else(|| Error("Hyprland didn't say the display's size".into()))?;
    let (outer, inner) = gaps(settings);

    let bar = titlebar_height();
    let place = |zone: usize, a: &str| -> Result<()> {
        let f = *zones.get(zone).ok_or_else(|| {
            Error(format!(
                "the {} layout has {} zones",
                group.layout,
                zones.len()
            ))
        })?;
        let client = clients
            .as_array()
            .into_iter()
            .flatten()
            .find(|c| c.get("address").and_then(Value::as_str) == Some(a))
            .ok_or_else(|| Error("that frame has gone".into()))?;
        let floating = client
            .get("floating")
            .and_then(Value::as_bool)
            .unwrap_or(false);
        let client_ws = client
            .get("workspace")
            .and_then(|w| w.get("id"))
            .and_then(Value::as_i64);
        let mut cmds = Vec::new();
        if let (Some(ws), true) = (target_ws, client_ws != target_ws) {
            if ws > 0 {
                cmds.push(format!(
                    "hl.dsp.window.move({{ workspace = \"{ws}\", follow = false, window = \"address:{a}\" }})"
                ));
            }
        }
        cmds.extend(commands(
            a,
            floating,
            layout_rect(f, area, outer, inner).inset_top(bar),
        ));
        cmds.push(format!("hl.dsp.focus({{ window = \"address:{a}\" }})"));
        hyprctl_batch(&cmds)
    };

    for (zone, a) in group.frames.iter().filter(|(_, a)| *a != address) {
        place(*zone, a)?;
    }
    // The focused frame last, so it ends focused.
    if let Some((zone, _)) = group.frames.iter().find(|(_, a)| *a == address) {
        place(*zone, &address)?;
    }
    Ok(group.frames.len())
}

fn valid_address(a: &str) -> bool {
    a.len() > 2
        && a.len() <= 20
        && a.starts_with("0x")
        && a[2..].bytes().all(|b| b.is_ascii_hexdigit())
}

/// A frame the picker can offer to fill a zone.
#[derive(Clone, Debug, serde::Serialize, PartialEq)]
pub struct Frame {
    pub address: String,
    pub class: String,
    pub title: String,
    pub focused: bool,
}

/// The frames on the focused frame's workspace, the focused one first.
pub fn frames_here() -> Result<Vec<Frame>> {
    let win = hyprctl_json("activewindow")?;
    let focused = win
        .get("address")
        .and_then(Value::as_str)
        .unwrap_or("")
        .to_string();
    let ws = win
        .get("workspace")
        .and_then(|w| w.get("id"))
        .and_then(Value::as_i64);
    let clients = hyprctl_json("clients")?;
    let mut out: Vec<Frame> = clients
        .as_array()
        .into_iter()
        .flatten()
        .filter(|c| {
            c.get("workspace")
                .and_then(|w| w.get("id"))
                .and_then(Value::as_i64)
                == ws
        })
        .filter(|c| c.get("mapped").and_then(Value::as_bool).unwrap_or(true))
        .filter_map(|c| {
            let address = c.get("address")?.as_str()?.to_string();
            valid_address(&address).then(|| Frame {
                focused: address == focused,
                address,
                class: c
                    .get("class")
                    .and_then(Value::as_str)
                    .unwrap_or("")
                    .chars()
                    .take(60)
                    .collect(),
                title: c
                    .get("title")
                    .and_then(Value::as_str)
                    .unwrap_or("")
                    .chars()
                    .take(120)
                    .collect(),
            })
        })
        .collect();
    out.sort_by_key(|f| !f.focused);
    Ok(out)
}

/// Puts a frame (the focused one when `address` is None) in a layout's zone
/// on the focused frame's display.
pub fn put(
    settings: &Map<String, Value>,
    name: &str,
    zone: usize,
    address: Option<&str>,
) -> Result<()> {
    let zones = layout(name)?;
    let f = *zones
        .get(zone)
        .ok_or_else(|| Error(format!("the {name} layout has {} zones", zones.len())))?;
    let target = match address {
        Some(a) if valid_address(a) => a.to_string(),
        Some(_) => return fail("that isn't a frame's address"),
        None => hyprctl_json("activewindow")?
            .get("address")
            .and_then(Value::as_str)
            .filter(|a| valid_address(a))
            .ok_or_else(|| Error("no frame is focused".into()))?
            .to_string(),
    };
    let clients = hyprctl_json("clients")?;
    let client = clients
        .as_array()
        .into_iter()
        .flatten()
        .find(|c| c.get("address").and_then(Value::as_str) == Some(target.as_str()))
        .ok_or_else(|| Error("that frame has gone".into()))?;
    let monitor_id = client.get("monitor").and_then(Value::as_i64);
    let floating = client
        .get("floating")
        .and_then(Value::as_bool)
        .unwrap_or(false);
    let monitors = hyprctl_json("monitors")?;
    let monitor = monitors
        .as_array()
        .and_then(|a| {
            a.iter()
                .find(|m| m.get("id").and_then(Value::as_i64) == monitor_id)
        })
        .ok_or_else(|| Error("couldn't find the display".into()))?;
    let area =
        free_area(monitor).ok_or_else(|| Error("Hyprland didn't say the display's size".into()))?;
    let (outer, inner) = gaps(settings);
    let rect = layout_rect(f, area, outer, inner).inset_top(titlebar_height());
    let mut cmds = commands(&target, floating, rect);
    cmds.push(format!("hl.dsp.focus({{ window = \"address:{target}\" }})"));
    hyprctl_batch(&cmds)
}

/// Origami's saved settings, for the gaps.
pub fn saved_settings() -> Map<String, Value> {
    crate::ctx::Ctx::from_env()
        .ok()
        .and_then(|c| std::fs::read(c.config.join("settings.json")).ok())
        .and_then(|b| serde_json::from_slice(&b).ok())
        .unwrap_or_default()
}

/// Moves the focused frame one step `dir`. Returns where it went.
pub fn move_focused(settings: &Map<String, Value>, dir: Dir) -> Result<Option<Zone>> {
    let win = hyprctl_json("activewindow")?;
    let Some(address) = win.get("address").and_then(Value::as_str) else {
        return Ok(None);
    };
    if !address.starts_with("0x") || !address[2..].bytes().all(|b| b.is_ascii_hexdigit()) {
        return fail("Hyprland gave an odd window address");
    }
    if win.get("fullscreen").and_then(Value::as_i64).unwrap_or(0) != 0 {
        return Ok(None);
    }
    let monitor_id = win.get("monitor").and_then(Value::as_i64);
    let monitors = hyprctl_json("monitors")?;
    let monitor = monitors
        .as_array()
        .and_then(|a| {
            a.iter()
                .find(|m| m.get("id").and_then(Value::as_i64) == monitor_id)
        })
        .ok_or_else(|| Error("couldn't find the frame's display".into()))?;
    let area =
        free_area(monitor).ok_or_else(|| Error("Hyprland didn't say the display's size".into()))?;
    let pair = |k: &str| -> Option<(f64, f64)> {
        let a = win.get(k)?.as_array()?;
        Some((a.first()?.as_f64()?, a.get(1)?.as_f64()?))
    };
    let ((x, y), (w, h)) = (
        pair("at").unwrap_or_default(),
        pair("size").unwrap_or_default(),
    );
    let floating = win
        .get("floating")
        .and_then(Value::as_bool)
        .unwrap_or(false);
    let (outer, inner) = gaps(settings);
    let bar = titlebar_height();
    let from = if floating {
        let client = Rect { x, y, w, h };
        zone_of(client.inset_top(-bar), area, outer, inner)
            .or_else(|| zone_of(client, area, outer, inner))
    } else {
        None
    };
    let Some(to) = next(from, dir) else {
        return Ok(from);
    };
    let cmds = commands(
        address,
        floating,
        zone_rect(to, area, outer, inner).inset_top(bar),
    );
    hyprctl_batch(&cmds)?;
    Ok(Some(to))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn custom(name: &str, display: &str, zones: Vec<[f64; 4]>) -> Custom {
        Custom {
            name: name.into(),
            display: display.into(),
            zones,
        }
    }

    #[test]
    fn own_layouts_are_checked_and_offered_where_they_belong() {
        let good = custom(
            "Wide left",
            "DP-1",
            vec![[0.0, 0.0, 0.7, 1.0], [0.7, 0.0, 1.0, 1.0]],
        );
        assert!(valid_custom(&good));
        for bad in [
            custom("halves", "", vec![[0.0, 0.0, 1.0, 1.0]]),
            custom("", "", vec![[0.0, 0.0, 1.0, 1.0]]),
            custom("a\"b", "", vec![[0.0, 0.0, 1.0, 1.0]]),
            custom("x", "DP-1;rm", vec![[0.0, 0.0, 1.0, 1.0]]),
            custom("x", "", vec![]),
            custom("x", "", vec![[0.0, 0.0, 1.5, 1.0]]),
            custom("x", "", vec![[0.5, 0.0, 0.52, 1.0]]),
            custom("x", "", vec![[0.0, 0.0, 1.0, 1.0]; 9]),
        ] {
            assert!(!valid_custom(&bad), "{bad:?}");
        }
        let everywhere = custom(
            "Thirds",
            "",
            vec![
                [0.0, 0.0, 0.33, 1.0],
                [0.33, 0.0, 0.66, 1.0],
                [0.66, 0.0, 1.0, 1.0],
            ],
        );
        let own = vec![good.clone(), everywhere];
        let names = |d| {
            layouts_for(d, &own)
                .into_iter()
                .map(|(n, _)| n)
                .collect::<Vec<_>>()
        };
        assert!(names(Some("DP-1")).contains(&"Wide left".to_string()));
        assert!(!names(Some("HDMI-A-1")).contains(&"Wide left".to_string()));
        assert!(names(Some("HDMI-A-1")).contains(&"Thirds".to_string()));
        assert_eq!(names(None).len(), LAYOUTS.len() + 1);
    }

    #[test]
    fn a_frame_belongs_to_its_newest_group() {
        let g = |frames: &[(usize, &str)]| Group {
            layout: "halves".into(),
            frames: frames.iter().map(|(z, a)| (*z, a.to_string())).collect(),
        };
        let mut groups = add_group(vec![], g(&[(0, "0xa"), (1, "0xb")]));
        groups = add_group(groups, g(&[(0, "0xc"), (1, "0xd")]));
        // 0xb joins a new group: the first is left with one frame, and goes.
        groups = add_group(groups, g(&[(0, "0xb"), (1, "0xe")]));
        assert_eq!(groups.len(), 2);
        let open = ["0xb", "0xc", "0xd", "0xe"].map(String::from);
        let found = group_of(&groups, "0xb", &open).unwrap();
        assert_eq!(found.frames, vec![(0, "0xb".into()), (1, "0xe".into())]);
        // A group with one frame still open isn't a group.
        assert!(group_of(&groups, "0xc", &["0xc".to_string()]).is_none());
        assert!(group_of(&groups, "0xa", &open).is_none());
        for i in 0..20 {
            groups = add_group(
                groups,
                g(&[(0, &format!("0x{i}a")), (1, &format!("0x{i}b"))]),
            );
        }
        assert_eq!(groups.len(), MAX_GROUPS);
    }

    use serde_json::json;

    const AREA: Rect = Rect {
        x: 1920.0,
        y: 26.0,
        w: 2560.0,
        h: 1414.0,
    };

    #[test]
    fn zones_fill_the_display_with_its_gaps() {
        let l = zone_rect(Zone::Left, AREA, 10.0, 5.0);
        let r = zone_rect(Zone::Right, AREA, 10.0, 5.0);
        let client = l.inset_top(30.0);
        assert_eq!(client.y, 66.0);
        assert_eq!(client.y + client.h, l.y + l.h);
        assert_eq!(client.inset_top(-30.0), l);
        assert_eq!((l.x, l.y, l.h), (1930.0, 36.0, 1394.0));
        assert_eq!(r.x + r.w, AREA.x + AREA.w - 10.0);
        assert!(r.x - (l.x + l.w) >= 5.0);
        let br = zone_rect(Zone::BottomRight, AREA, 10.0, 5.0);
        assert_eq!(br.y + br.h, AREA.y + AREA.h - 10.0);
        for z in ZONES {
            assert_eq!(
                zone_of(zone_rect(z, AREA, 10.0, 5.0), AREA, 10.0, 5.0),
                Some(z)
            );
        }
    }

    #[test]
    fn keys_walk_halves_then_quarters_and_back() {
        let mut at = None;
        for (d, want) in [
            (Dir::Left, Some(Zone::Left)),
            (Dir::Up, Some(Zone::TopLeft)),
            (Dir::Right, Some(Zone::TopRight)),
            (Dir::Down, Some(Zone::Right)),
            (Dir::Down, Some(Zone::BottomRight)),
            (Dir::Up, Some(Zone::Right)),
            (Dir::Left, Some(Zone::Centre)),
            (Dir::Up, Some(Zone::Whole)),
            (Dir::Down, Some(Zone::Centre)),
        ] {
            at = next(at, d);
            assert_eq!(at, want, "{d:?}");
        }
        assert_eq!(next(Some(Zone::Left), Dir::Left), None);
        assert_eq!(next(Some(Zone::Whole), Dir::Up), None);
    }

    #[test]
    fn the_free_area_leaves_room_for_bars_and_follows_scale() {
        let m = json!({"x": 1920, "y": 0, "width": 2560, "height": 1440, "scale": 1.0, "transform": 0, "reserved": [0, 26, 0, 0]});
        assert_eq!(free_area(&m), Some(AREA));
        let turned = json!({"x": 0, "y": 0, "width": 3840, "height": 2160, "scale": 2.0, "transform": 1, "reserved": [0, 0, 0, 0]});
        assert_eq!(
            free_area(&turned),
            Some(Rect {
                x: 0.0,
                y: 0.0,
                w: 1080.0,
                h: 1920.0
            })
        );
    }

    #[test]
    fn layouts_tile_the_display_with_even_gaps() {
        for (name, zones) in LAYOUTS {
            let rects: Vec<Rect> = zones
                .iter()
                .map(|f| layout_rect(*f, AREA, 10.0, 6.0))
                .collect();
            for r in &rects {
                assert!(
                    r.x >= AREA.x + 10.0 && r.x + r.w <= AREA.x + AREA.w - 10.0,
                    "{name} {r:?}"
                );
                assert!(
                    r.y >= AREA.y + 10.0 && r.y + r.h <= AREA.y + AREA.h - 10.0,
                    "{name} {r:?}"
                );
            }
            for (i, a) in rects.iter().enumerate() {
                for b in &rects[i + 1..] {
                    let apart_x = b.x - (a.x + a.w) >= 6.0 || a.x - (b.x + b.w) >= 6.0;
                    let apart_y = b.y - (a.y + a.h) >= 6.0 || a.y - (b.y + b.h) >= 6.0;
                    assert!(apart_x || apart_y, "{name}: {a:?} and {b:?} touch");
                }
            }
        }
        let halves = layout("halves").unwrap();
        // A frame put in a half by the picker counts as that half for the keys.
        assert!(layout_rect(halves[0], AREA, 10.0, 5.0).near(&zone_rect(
            Zone::Left,
            AREA,
            10.0,
            5.0
        )));
        assert!(layout("spiral").is_err());
    }

    #[test]
    fn a_tiled_frame_floats_to_take_its_zone() {
        let c = commands(
            "0xabc",
            false,
            Rect {
                x: 1.0,
                y: 2.0,
                w: 3.0,
                h: 4.0,
            },
        );
        assert_eq!(c.len(), 3);
        assert!(c[0].contains("float") && c[0].contains("address:0xabc"));
        assert_eq!(commands("0xabc", true, AREA).len(), 2);
    }
}

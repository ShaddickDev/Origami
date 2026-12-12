//! Desktop and Origami keybindings: inspect every binding on the desktop,
//! remap or unbind any of them, and restore everything cleanly when Origami is
//! turned off or removed.
//!
//! Origami's own shortcuts live in `settings.json` (`keys.*`) so Spotlight,
//! the flyout picker and the frame organiser follow them live. Desktop remaps
//! live in `~/.config/origami/keybinds` (one `FROM<TAB>TO[<TAB>DESCRIPTION]`
//! line per change) and are applied by `~/.config/hypr/origami-keybinds.lua`
//! (loaded by the `origami.shortcuts` module right before Omarchy's bindings,
//! and tracked by the change log so turning the module off restores
//! `hyprland.lua` byte-for-byte).

use std::collections::{BTreeMap, HashMap};
use std::fs;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

use serde::{Deserialize, Serialize};
use serde_json::{Map, Value};

use crate::ctx::Ctx;
use crate::error::{fail, At, Error, Result};
use crate::fsx;

const MODIFIERS: &[&str] = &["SUPER", "CTRL", "ALT", "SHIFT"];

/// One keybind entry shown by the Shortcuts page.
#[derive(Clone, Debug, Serialize, Deserialize, PartialEq)]
pub struct Entry {
    pub id: String,
    pub original: String,
    pub keys: String,
    pub default_keys: String,
    pub description: String,
    pub descriptions: Vec<String>,
    pub group: String,
    pub owner: String,
    pub source: String,
    pub special: String,
    pub mouse: bool,
    pub shared: bool,
    pub modified: bool,
}

/// Origami's own configurable shortcuts.
pub struct OwnKey {
    pub id: &'static str,
    pub setting: &'static str,
    pub default_keys: &'static str,
    pub description: &'static str,
}

pub const OWN_KEYS: &[OwnKey] = &[
    OwnKey {
        id: "spotlight",
        setting: "keys.spotlight",
        default_keys: "SUPER + PERIOD",
        description: "Spotlight",
    },
    OwnKey {
        id: "spotlight-tap",
        setting: "keys.spotlightTap",
        default_keys: "SUPER + Super_L",
        description: "Spotlight (tap Super)",
    },
    OwnKey {
        id: "flyout",
        setting: "keys.flyout",
        default_keys: "SUPER + P",
        description: "Flyout picker",
    },
    OwnKey {
        id: "snap",
        setting: "keys.snap",
        default_keys: "SUPER + Z",
        description: "Snap layouts",
    },
    OwnKey {
        id: "snap-left",
        setting: "keys.snapLeft",
        default_keys: "SUPER + CTRL + ALT + LEFT",
        description: "Snap frame left",
    },
    OwnKey {
        id: "snap-right",
        setting: "keys.snapRight",
        default_keys: "SUPER + CTRL + ALT + RIGHT",
        description: "Snap frame right",
    },
    OwnKey {
        id: "snap-up",
        setting: "keys.snapUp",
        default_keys: "SUPER + CTRL + ALT + UP",
        description: "Snap frame up, or fill the display",
    },
    OwnKey {
        id: "snap-down",
        setting: "keys.snapDown",
        default_keys: "SUPER + CTRL + ALT + DOWN",
        description: "Snap frame down, or back to the middle",
    },
];

/// Canonical key combo string: `"super + shift + return"` -> `"SUPER + SHIFT + RETURN"`.
/// Preserves `code:*` / `mouse*` lowercase and modifier keysym casing (`Super_L`).
pub fn canonical(keys: &str) -> Option<String> {
    let parts: Vec<&str> = keys
        .split('+')
        .map(str::trim)
        .filter(|p| !p.is_empty())
        .collect();
    if parts.is_empty() {
        return None;
    }
    let mut held = [false; 4];
    let last = parts.len() - 1;
    for part in &parts[..last] {
        let up = part.to_ascii_uppercase();
        let idx = match up.as_str() {
            "SUPER" | "WIN" | "LOGO" | "MOD4" | "META" => 0,
            "CTRL" | "CONTROL" => 1,
            "ALT" | "MOD1" => 2,
            "SHIFT" => 3,
            _ => return None,
        };
        held[idx] = true;
    }
    let raw_key = parts[last];
    if raw_key.len() > 64
        || !raw_key
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || b":_-".contains(&b))
    {
        return None;
    }
    let lower = raw_key.to_ascii_lowercase();
    let key = if lower.starts_with("code:") || lower.starts_with("mouse") {
        lower
    } else {
        match lower.as_str() {
            "super_l" => "Super_L".to_string(),
            "super_r" => "Super_R".to_string(),
            "alt_l" => "Alt_L".to_string(),
            "alt_r" => "Alt_R".to_string(),
            "control_l" => "Control_L".to_string(),
            "control_r" => "Control_R".to_string(),
            "shift_l" => "Shift_L".to_string(),
            "shift_r" => "Shift_R".to_string(),
            "meta_l" => "Meta_L".to_string(),
            "meta_r" => "Meta_R".to_string(),
            "hyper_l" => "Hyper_L".to_string(),
            "hyper_r" => "Hyper_R".to_string(),
            _ => raw_key.to_ascii_uppercase(),
        }
    };
    let mut out = Vec::new();
    for (i, m) in MODIFIERS.iter().enumerate() {
        if held[i] {
            out.push(*m);
        }
    }
    out.push(&key);
    Some(out.join(" + "))
}

/// Reads an Origami key setting from `settings.json`, falling back to `default`.
/// An explicitly empty string means unbound (returns `None`).
pub fn own_key(settings: &Map<String, Value>, setting: &str, default: &str) -> Option<String> {
    match settings.get(setting).and_then(Value::as_str) {
        Some(v) if v.trim().is_empty() => None,
        Some(v) => canonical(v).or_else(|| canonical(default)),
        None => canonical(default),
    }
}

#[derive(Clone, Debug, PartialEq)]
struct Remap {
    from: String,
    to: String,
    description: String,
}

fn read_remaps(path: &Path) -> Vec<Remap> {
    let Ok(text) = fs::read_to_string(path) else {
        return Vec::new();
    };
    let mut out = Vec::new();
    for line in text.lines() {
        let trimmed = line.trim();
        if trimmed.is_empty() || trimmed.starts_with('#') {
            continue;
        }
        let mut cols = line.splitn(3, '\t');
        let Some(from) = cols.next().and_then(canonical) else {
            continue;
        };
        let to_raw = cols.next().unwrap_or("").trim();
        let to = if to_raw.is_empty() {
            String::new()
        } else {
            let Some(c) = canonical(to_raw) else {
                continue;
            };
            c
        };
        let description = cols.next().unwrap_or("").trim().to_string();
        out.push(Remap {
            from,
            to,
            description,
        });
    }
    out
}

fn write_remaps(path: &Path, remaps: &[Remap]) -> Result<()> {
    if remaps.is_empty() {
        let _ = fsx::remove_file_opt(path);
        return Ok(());
    }
    if let Some(parent) = path.parent() {
        fs::create_dir_all(parent).at(parent)?;
    }
    let mut text = String::new();
    for r in remaps {
        text.push_str(&r.from);
        text.push('\t');
        text.push_str(&r.to);
        if !r.description.is_empty() {
            text.push('\t');
            text.push_str(&r.description);
        }
        text.push('\n');
    }
    fsx::write_atomic(path, text.as_bytes(), 0o644)
}

#[derive(Deserialize)]
struct CatalogRow {
    original: String,
    #[serde(default)]
    description: String,
    #[serde(default)]
    source: String,
    #[serde(default)]
    mouse: bool,
    #[serde(default)]
    release: bool,
}

fn group_for(source: &str, owner: &str, config_home: &Path) -> String {
    if owner == "origami" {
        return "origami".into();
    }
    if owner == "other" {
        let cfg = config_home.to_string_lossy();
        if let Some(rest) = source.strip_prefix(&format!("{cfg}/")) {
            let app = rest.split('/').next().unwrap_or("");
            if !app.is_empty() && app != "hypr" {
                return format!("app:{app}");
            }
        }
        return "yours".into();
    }
    let name = Path::new(source)
        .file_stem()
        .and_then(|s| s.to_str())
        .unwrap_or("")
        .to_ascii_lowercase();
    match name.as_str() {
        "tiling" | "workspaces" | "windows" | "qconsole" | "monitor-workspaces" => {
            "windows".into()
        }
        "applications" | "apps" => "apps".into(),
        "utilities" | "system" | "power" => "system".into(),
        "media" | "hardware" => "media".into(),
        "clipboard" | "dictation" | "input-method" | "jis" | "input" => "input".into(),
        _ => "other".into(),
    }
}

fn modmask_keys(modmask: u64, key: &str, keycode: i64) -> Option<String> {
    let mut parts: Vec<String> = Vec::new();
    if modmask & 64 != 0 {
        parts.push("SUPER".into());
    }
    if modmask & 4 != 0 {
        parts.push("CTRL".into());
    }
    if modmask & 8 != 0 {
        parts.push("ALT".into());
    }
    if modmask & 1 != 0 {
        parts.push("SHIFT".into());
    }
    if !key.is_empty() {
        parts.push(key.to_string());
    } else if keycode > 0 {
        parts.push(format!("code:{keycode}"));
    } else {
        return None;
    }
    canonical(&parts.join(" + "))
}

fn live_hypr_catalog() -> Vec<CatalogRow> {
    if std::env::var_os("HYPRLAND_INSTANCE_SIGNATURE").is_none() {
        return Vec::new();
    }
    let Ok(out) = Command::new("hyprctl")
        .args(["binds", "-j"])
        .stdin(Stdio::null())
        .stderr(Stdio::null())
        .output()
    else {
        return Vec::new();
    };
    if !out.status.success() {
        return Vec::new();
    }
    let Ok(Value::Array(items)) = serde_json::from_slice::<Value>(&out.stdout) else {
        return Vec::new();
    };
    let mut rows = Vec::new();
    for b in items {
        if !b
            .get("submap")
            .and_then(Value::as_str)
            .unwrap_or("")
            .is_empty()
        {
            continue;
        }
        let description = b
            .get("description")
            .and_then(Value::as_str)
            .unwrap_or("")
            .trim()
            .to_string();
        if description.is_empty() {
            continue;
        }
        // Skip Origami's own runtime/organiser bindings (shown under Origami).
        if matches!(
            description.as_str(),
            "Origami Spotlight"
                | "Origami Spotlight (tap Super)"
                | "Origami flyout picker"
                | "Snap layouts"
                | "Snap frame left"
                | "Snap frame right"
                | "Snap frame up, or fill the display"
                | "Snap frame down, or back to the middle"
        ) {
            continue;
        }
        let modmask = b.get("modmask").and_then(Value::as_u64).unwrap_or(0);
        let key = b.get("key").and_then(Value::as_str).unwrap_or("");
        let keycode = b.get("keycode").and_then(Value::as_i64).unwrap_or(0);
        let Some(original) = modmask_keys(modmask, key, keycode) else {
            continue;
        };
        let mouse = b.get("mouse").and_then(Value::as_bool).unwrap_or(false)
            || original.contains("mouse");
        let release = b.get("release").and_then(Value::as_bool).unwrap_or(false);
        rows.push(CatalogRow {
            original,
            description,
            source: "/usr/share/omarchy/default/hypr/bindings/utilities.lua".into(),
            mouse,
            release,
        });
    }
    rows
}

/// The Lua wrapper installed as `~/.config/hypr/origami-keybinds.lua` by
/// `origami.shortcuts`, loaded right before Omarchy's bindings so every
/// `hl.bind` (including Lua function closures) can be remapped or unbound.
pub fn keybinds_lua() -> String {
    r#"-- Written by Origami (origami.shortcuts): wraps hl.bind before Omarchy's
-- bindings load so shortcuts remapped on Origami's Shortcuts page apply cleanly.
-- Turning the module off deletes this file and restores hyprland.lua.

local home = os.getenv("HOME") or ""
local config = os.getenv("XDG_CONFIG_HOME")
if not config or config == "" then config = home .. "/.config" end
local state = os.getenv("XDG_STATE_HOME")
if not state or state == "" then state = home .. "/.local/state" end

local MODIFIERS = { "SUPER", "CTRL", "ALT", "SHIFT" }
local MODIFIER_ALIASES = {
  SUPER = "SUPER", WIN = "SUPER", LOGO = "SUPER", MOD4 = "SUPER", META = "SUPER",
  CTRL = "CTRL", CONTROL = "CTRL",
  ALT = "ALT", MOD1 = "ALT",
  SHIFT = "SHIFT",
}
local MOD_KEYSYMS = {
  super_l = "Super_L", super_r = "Super_R",
  alt_l = "Alt_L", alt_r = "Alt_R",
  control_l = "Control_L", control_r = "Control_R",
  shift_l = "Shift_L", shift_r = "Shift_R",
  meta_l = "Meta_L", meta_r = "Meta_R",
  hyper_l = "Hyper_L", hyper_r = "Hyper_R",
}

local function canonical(keys)
  if type(keys) ~= "string" then return nil end
  local held, key = {}, nil
  local parts = {}
  for part in keys:gmatch("[^+]+") do
    local p = part:match("^%s*(.-)%s*$")
    if p ~= "" then parts[#parts + 1] = p end
  end
  if #parts == 0 then return nil end
  for i, part in ipairs(parts) do
    local modifier = MODIFIER_ALIASES[part:upper()]
    if modifier and i < #parts then
      held[modifier] = true
    elseif i == #parts and part ~= "" then
      local lower = part:lower()
      if lower:match("^code:") or lower:match("^mouse") then
        key = lower
      elseif MOD_KEYSYMS[lower] then
        key = MOD_KEYSYMS[lower]
      else
        key = part:upper()
      end
    else
      return nil
    end
  end
  local out = {}
  for _, modifier in ipairs(MODIFIERS) do
    if held[modifier] then out[#out + 1] = modifier end
  end
  out[#out + 1] = key
  return table.concat(out, " + ")
end

local remaps, described = {}, {}
do
  local file = io.open(config .. "/origami/keybinds", "r")
  if file then
    for line in file:lines() do
      local from, rest = line:match("^([^\t#]+)\t?(.*)$")
      from = canonical(from)
      if from then
        local to, description = rest:match("^([^\t]*)\t(.+)$")
        if not to then to = rest end
        to = to:match("^%s*(.-)%s*$")
        local target = false
        if to ~= "" then target = canonical(to) or false end
        if description then
          described[from] = described[from] or {}
          described[from][description] = target
        else
          remaps[from] = target
        end
      end
    end
    file:close()
  end
end

-- Hyprland keeps hl across reloads: wrap the real functions, never a wrapper.
local raw_bind = rawget(hl, "origami_raw_bind") or hl.bind
local raw_unbind = rawget(hl, "origami_raw_unbind") or hl.unbind
hl.origami_raw_bind, hl.origami_raw_unbind = raw_bind, raw_unbind

local catalog = {}

local function source_of()
  for level = 3, 12 do
    local info = debug.getinfo(level, "S")
    if not info then break end
    local source = info.source or ""
    if source:sub(1, 1) == "@" and not source:find("helpers%.lua$") and not source:find("origami%-keybinds%.lua$") then
      return source:sub(2)
    end
  end
  return ""
end

local function placed(original, description)
  local own = described[original]
  if own and description and own[description] ~= nil then return own[description] end
  local remap = remaps[original]
  if remap == nil then return original end
  return remap
end

hl.bind = function(keys, dispatcher, options, ...)
  local original = canonical(keys)
  local opts = type(options) == "table" and options or nil
  local in_submap = opts and opts.submap
  if not original or in_submap or original:upper():find("^SWITCH:") then
    return raw_bind(keys, dispatcher, options, ...)
  end
  local description = opts and opts.description or ""
  local now = placed(original, description)
  catalog[#catalog + 1] = {
    original = original,
    keys = now or "",
    description = description,
    source = source_of(),
    mouse = original:find("mouse") ~= nil,
    release = opts and opts.release == true or false,
  }
  if now == false then return end
  return raw_bind(now == original and keys or now, dispatcher, options, ...)
end

hl.unbind = function(keys, ...)
  local original = canonical(keys)
  if not original then return raw_unbind(keys, ...) end
  local targets = {}
  local now = placed(original)
  if now then targets[now] = true end
  for _, target in pairs(described[original] or {}) do
    if target then targets[target] = true end
  end
  for i = #catalog, 1, -1 do
    if catalog[i].original == original then table.remove(catalog, i) end
  end
  local result
  for target in pairs(targets) do
    result = raw_unbind(target == original and keys or target, ...)
  end
  return result
end

local function quote(text)
  return '"' .. tostring(text):gsub('[%c"\\]', function(c)
    if c == '"' then return '\\"' end
    if c == "\\" then return "\\\\" end
    return string.format("\\u%04x", c:byte())
  end) .. '"'
end

hl.timer(function()
  local rows = {}
  for _, entry in ipairs(catalog) do
    rows[#rows + 1] = string.format('{"original":%s,"keys":%s,"description":%s,"source":%s,"mouse":%s,"release":%s}',
      quote(entry.original), quote(entry.keys), quote(entry.description), quote(entry.source),
      entry.mouse and "true" or "false", entry.release and "true" or "false")
  end
  local dir = state .. "/origami"
  os.execute("mkdir -p '" .. dir:gsub("'", "'\\''") .. "'")
  local path = dir .. "/keybinds.json"
  local file = io.open(path .. ".tmp", "w")
  if not file then return end
  file:write("[\n" .. table.concat(rows, ",\n") .. "\n]\n")
  file:close()
  os.rename(path .. ".tmp", path)
end, { type = "oneshot", timeout = 1 })

-- While Origami records new keys, nothing else answers them; Super+Escape exits.
hl.define_submap("origami-capture", function()
  raw_bind("SUPER + ESCAPE", hl.dsp.submap("reset"))
end)
"#
    .to_string()
}

/// The line inserted into `~/.config/hypr/hyprland.lua` (only when that file
/// already exists, so Origami never creates a Hyprland config from scratch).
pub fn hyprland_hook(home: &Path) -> String {
    if !home.join(".config/hypr/hyprland.lua").is_file() {
        return String::new();
    }
    "pcall(dofile, (os.getenv(\"HOME\") or \"\") .. \"/.config/hypr/origami-keybinds.lua\")\n"
        .to_string()
}

pub struct Shortcuts {
    ctx: Ctx,
}

impl Shortcuts {
    pub fn new(ctx: Ctx) -> Shortcuts {
        Shortcuts { ctx }
    }

    pub fn from_env() -> Result<Shortcuts> {
        Ok(Shortcuts::new(Ctx::from_env()?))
    }

    fn remaps_file(&self) -> PathBuf {
        self.ctx.config.join("keybinds")
    }

    fn catalog_file(&self) -> PathBuf {
        self.ctx.state.join("keybinds.json")
    }

    fn settings_file(&self) -> PathBuf {
        self.ctx.config.join("settings.json")
    }

    fn read_settings(&self) -> Map<String, Value> {
        fsx::read_opt(&self.settings_file())
            .ok()
            .flatten()
            .and_then(|(b, _)| serde_json::from_slice(&b).ok())
            .unwrap_or_default()
    }

    /// Every shortcut: Origami's own first, then the desktop's (from the Lua
    /// catalog when `origami.shortcuts` is loaded, or live `hyprctl binds -j`).
    pub fn list(&self) -> Vec<Entry> {
        let settings = self.read_settings();
        let remaps = read_remaps(&self.remaps_file());

        let placed = |original: &str, descriptions: &[String]| -> String {
            for r in &remaps {
                if r.from == original
                    && !r.description.is_empty()
                    && descriptions.iter().any(|d| d == &r.description)
                {
                    return r.to.clone();
                }
            }
            for r in &remaps {
                if r.from == original && r.description.is_empty() {
                    return r.to.clone();
                }
            }
            original.to_string()
        };

        let mut list = Vec::new();
        for own in OWN_KEYS {
            let keys = own_key(&settings, own.setting, own.default_keys).unwrap_or_default();
            let fallback = canonical(own.default_keys).unwrap_or_default();
            list.push(Entry {
                id: format!("origami:{}", own.id),
                original: format!("origami:{}", own.id),
                modified: keys != fallback,
                keys,
                default_keys: fallback,
                description: own.description.to_string(),
                descriptions: vec![own.description.to_string()],
                group: "origami".into(),
                owner: "origami".into(),
                source: String::new(),
                special: own.id.to_string(),
                mouse: false,
                shared: false,
            });
        }

        let catalog: Vec<CatalogRow> = fs::read(self.catalog_file())
            .ok()
            .and_then(|b| serde_json::from_slice(&b).ok())
            .unwrap_or_else(live_hypr_catalog);

        struct Part {
            source: String,
            shown: Vec<String>,
            all: Vec<String>,
            mouse: bool,
        }
        let mut originals: Vec<String> = Vec::new();
        let mut parts: HashMap<String, Vec<Part>> = HashMap::new();
        for row in catalog {
            let Some(original) = canonical(&row.original) else {
                continue;
            };
            if row.description.is_empty() {
                continue;
            }
            // Skip Origami's organiser Lua file (already listed under OWN_KEYS).
            if row.source.ends_with("/origami-organiser.lua") {
                continue;
            }
            if !parts.contains_key(&original) {
                originals.push(original.clone());
            }
            let on_keys = parts.entry(original.clone()).or_default();
            let part = match on_keys.iter_mut().find(|p| p.source == row.source) {
                Some(p) => p,
                None => {
                    on_keys.push(Part {
                        source: row.source.clone(),
                        shown: Vec::new(),
                        all: Vec::new(),
                        mouse: false,
                    });
                    on_keys.last_mut().unwrap()
                }
            };
            if !part.all.contains(&row.description) {
                part.all.push(row.description.clone());
            }
            if !row.release && !part.shown.contains(&row.description) {
                part.shown.push(row.description.clone());
            }
            part.mouse = part.mouse || row.mouse || original.contains("mouse");
        }

        let omarchy_path = std::env::var("OMARCHY_PATH").unwrap_or_else(|_| "/usr/share/omarchy".into());
        let config_home = self
            .ctx
            .config
            .parent()
            .map(Path::to_path_buf)
            .unwrap_or_else(|| self.ctx.home.join(".config"));

        for original in originals {
            let Some(on_keys) = parts.get(&original) else {
                continue;
            };
            let shared = on_keys.len() > 1;
            for (i, part) in on_keys.iter().enumerate() {
                let shown = if part.shown.is_empty() {
                    &part.all
                } else {
                    &part.shown
                };
                let keys = placed(&original, &part.all);
                let owner = if part.source.contains("/origami-") {
                    "origami"
                } else if part.source.starts_with(&format!("{omarchy_path}/"))
                    || part.source.contains("/omarchy/default/")
                {
                    "omarchy"
                } else {
                    "other"
                };
                let group = group_for(&part.source, owner, &config_home);
                list.push(Entry {
                    id: if shared {
                        format!("{original}#{}", i + 1)
                    } else {
                        original.clone()
                    },
                    original: original.clone(),
                    modified: keys != original,
                    keys,
                    default_keys: original.clone(),
                    description: shown.join(" · "),
                    descriptions: part.all.clone(),
                    group,
                    owner: owner.to_string(),
                    source: part.source.clone(),
                    special: String::new(),
                    mouse: part.mouse,
                    shared,
                });
            }
        }
        list
    }

    /// Applies changes keyed by entry `id` -> new canonical keys (or `""` to
    /// unbind). Returns `(own_changed, desktop_changed)`.
    pub fn apply(&self, changes: &BTreeMap<String, String>) -> Result<(bool, bool)> {
        let entries = self.list();
        let mut settings = self.read_settings();
        let mut remaps = read_remaps(&self.remaps_file());
        let mut own_changed = false;
        let mut desktop_changed = false;

        for (id, raw_to) in changes {
            let to = if raw_to.trim().is_empty() {
                String::new()
            } else {
                canonical(raw_to).ok_or_else(|| Error(format!("{raw_to:?} isn't a valid shortcut")))?
            };
            if let Some(special) = id.strip_prefix("origami:") {
                if let Some(own) = OWN_KEYS.iter().find(|k| k.id == special) {
                    settings.insert(own.setting.to_string(), Value::String(to));
                    own_changed = true;
                }
                continue;
            }
            let Some(entry) = entries.iter().find(|e| &e.id == id && e.special.is_empty()) else {
                continue;
            };
            remaps.retain(|r| {
                !(r.from == entry.original
                    && (!entry.shared || entry.descriptions.contains(&r.description)))
            });
            if to != entry.original {
                if entry.shared {
                    for d in &entry.descriptions {
                        remaps.push(Remap {
                            from: entry.original.clone(),
                            to: to.clone(),
                            description: d.clone(),
                        });
                    }
                } else {
                    remaps.push(Remap {
                        from: entry.original.clone(),
                        to: to.clone(),
                        description: String::new(),
                    });
                }
            }
            desktop_changed = true;
        }

        if own_changed {
            let path = self.settings_file();
            if let Some(parent) = path.parent() {
                fs::create_dir_all(parent).at(parent)?;
            }
            let bytes = serde_json::to_vec_pretty(&Value::Object(settings))?;
            fsx::write_atomic(&path, &bytes, 0o644)?;
        }
        if desktop_changed {
            write_remaps(&self.remaps_file(), &remaps)?;
        }
        Ok((own_changed, desktop_changed))
    }

    /// Resets every Origami and desktop keybind remap back to its default.
    pub fn reset_all(&self) -> Result<(bool, bool)> {
        let mut settings = self.read_settings();
        let mut own_changed = false;
        for own in OWN_KEYS {
            if settings.remove(own.setting).is_some() {
                own_changed = true;
            }
        }
        if own_changed {
            let path = self.settings_file();
            if let Some(parent) = path.parent() {
                fs::create_dir_all(parent).at(parent)?;
            }
            let bytes = serde_json::to_vec_pretty(&Value::Object(settings))?;
            fsx::write_atomic(&path, &bytes, 0o644)?;
        }
        let desktop_changed = fsx::remove_file_opt(&self.remaps_file())?;
        Ok((own_changed, desktop_changed))
    }
}

/// Enters or leaves Hyprland's `origami-capture` submap so desktop shortcuts
/// like `Super + Q` reach Origami's keybind recorder instead of firing.
pub fn capture(on: bool) -> Result<()> {
    let submap = if on { "origami-capture" } else { "reset" };
    if crate::desktop::logged(&format!("hyprctl submap {submap}")) {
        return Ok(());
    }
    if std::env::var_os("HYPRLAND_INSTANCE_SIGNATURE").is_none() {
        return Ok(());
    }
    if on {
        let _ = Command::new("hyprctl")
            .args([
                "eval",
                "hl.define_submap(\"origami-capture\", function() hl.bind(\"SUPER + ESCAPE\", hl.dsp.submap(\"reset\")) end)",
            ])
            .stdin(Stdio::null())
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .status();
    }
    let ok = Command::new("hyprctl")
        .args(["dispatch", &format!("hl.dsp.submap(\"{submap}\")")])
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .status()
        .is_ok_and(|s| s.success());
    if !ok {
        return fail("Hyprland couldn't switch key capture mode");
    }
    Ok(())
}

/// Reloads Hyprland so remapped desktop bindings take effect.
pub fn reload_hyprland() {
    if crate::desktop::logged("hyprctl reload") {
        return;
    }
    if std::env::var_os("HYPRLAND_INSTANCE_SIGNATURE").is_none() {
        return;
    }
    let _ = Command::new("hyprctl")
        .arg("reload")
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .status();
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn canonical_normalises_modifiers_and_keys() {
        assert_eq!(
            canonical("shift + super + return").as_deref(),
            Some("SUPER + SHIFT + RETURN")
        );
        assert_eq!(
            canonical("win + super_l").as_deref(),
            Some("SUPER + Super_L")
        );
        assert_eq!(
            canonical("SUPER + Code:49").as_deref(),
            Some("SUPER + code:49")
        );
        assert_eq!(canonical("bad+mod+A"), None);
        assert_eq!(canonical("SUPER + a;rm"), None);
    }

    #[test]
    fn list_apply_and_reset_work_without_hyprland() {
        let dir = tempfile::tempdir().unwrap();
        let ctx = Ctx::for_home(dir.path());
        fs::create_dir_all(&ctx.state).unwrap();
        fs::write(
            ctx.state.join("keybinds.json"),
            r#"[
              {"original":"SUPER + W","keys":"SUPER + W","description":"Close window","source":"/usr/share/omarchy/default/hypr/bindings/tiling.lua","mouse":false,"release":false},
              {"original":"SUPER + RETURN","keys":"SUPER + RETURN","description":"Terminal","source":"/usr/share/omarchy/default/hypr/bindings/applications.lua","mouse":false,"release":false}
            ]"#,
        )
        .unwrap();
        let sc = Shortcuts::new(ctx.clone());
        let list = sc.list();
        assert!(list.iter().any(|e| e.id == "origami:spotlight" && e.keys == "SUPER + PERIOD"));
        assert!(list.iter().any(|e| e.id == "SUPER + W" && e.group == "windows" && e.owner == "omarchy"));

        let mut changes = BTreeMap::new();
        changes.insert("origami:flyout".into(), "super + alt + p".into());
        changes.insert("SUPER + W".into(), "SUPER + Q".into());
        let (own, desk) = sc.apply(&changes).unwrap();
        assert!(own && desk);

        let updated = sc.list();
        assert_eq!(
            updated.iter().find(|e| e.id == "origami:flyout").unwrap().keys,
            "SUPER + ALT + P"
        );
        let close = updated.iter().find(|e| e.id == "SUPER + W").unwrap();
        assert_eq!(close.keys, "SUPER + Q");
        assert!(close.modified);

        let (own_r, desk_r) = sc.reset_all().unwrap();
        assert!(own_r && desk_r);
        let reset = sc.list();
        assert_eq!(
            reset.iter().find(|e| e.id == "origami:flyout").unwrap().keys,
            "SUPER + P"
        );
        assert!(!reset.iter().find(|e| e.id == "SUPER + W").unwrap().modified);
    }
}

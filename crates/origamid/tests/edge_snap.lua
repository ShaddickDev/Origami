-- Run from the repository root with lua crates/origamid/tests/edge_snap.lua
local press, release, pos, move, size
local win = { address = "0x1", floating = true, fullscreen = 0 }
local monitor = { x = 1920, y = 0, width = 2560, height = 1440, scale = 1, transform = 0,
                  reserved = { left = 0, top = 26, right = 0, bottom = 0 } }
hl = {
  bind = function(key, cb, opts)
    assert(key == "mouse:272" and opts.ignore_mods and opts.non_consuming)
    if opts.release then release = cb else press = cb end
  end,
  get_cursor_pos = function() return pos end,
  get_active_window = function() return win end,
  get_monitor_at_cursor = function() return monitor end,
  get_config = function() return 30 end,
  timer = function(cb) cb() end,
  dispatch = function() end,
  dsp = { window = {
    move = function(v) move = v end,
    resize = function(v) size = v end,
  } },
}
local file = assert(io.open("crates/origamid/src/edge_snap.lua"))
local source = file:read("*a"):gsub("__OUTER__", "10"):gsub("__INNER__", "5")
file:close()
assert(load(source))()

local function drop(x, y, expected, action)
  pos, move, size = { x = 2500, y = 500 }, nil, nil
  win.at, win.size = { x = 2400, y = 490 }, { x = 800, y = 600 }
  press()
  pos = { x = x, y = y }
  if action ~= "selection" then win.at = { x = x - 100, y = y - 10 } end
  if action == "resize" then win.size.x = 900 end
  release()
  if expected then
    assert(move.x == expected[1] and move.y == expected[2])
    assert(size.x == expected[3] and size.y == expected[4])
  else
    assert(not move and not size)
  end
end

drop(1920, 500, {1930, 66, 1268, 1364})
drop(4479, 500, {3203, 66, 1267, 1364})
drop(2600, 0, {1930, 66, 2540, 1364})
drop(4479, 1439, {3203, 766, 1267, 664})
drop(2600, 1439)
drop(2600, 500)
drop(1920, 500, nil, "selection")
drop(1920, 500, nil, "resize")
monitor.x, monitor.y, monitor.scale, monitor.transform = -720, 180, 2, 1
drop(-720, 180, {-710, 246, 348, 585})

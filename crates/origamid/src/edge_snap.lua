-- Observe left drags without taking clicks away from apps or the move binding.
do
  local outer, inner = __OUTER__, __INNER__
  local press
  hl.bind("mouse:272", function()
    press = nil
    local w, p = hl.get_active_window(), hl.get_cursor_pos()
    if not w or not w.floating or w.fullscreen ~= 0 or not p then return end
    press = { address = w.address, x = p.x, y = p.y, wx = w.at.x, wy = w.at.y, width = w.size.x, height = w.size.y }
  end, { ignore_mods = true, non_consuming = true, transparent = true })

  hl.bind("mouse:272", function()
    local start = press
    press = nil
    if not start then return end
    local w, p = hl.get_active_window(), hl.get_cursor_pos()
    if not w or w.address ~= start.address or not w.floating or w.fullscreen ~= 0 or not p then return end
    -- Ignore selections, clicks and border resizes.
    if w.size.x ~= start.width or w.size.y ~= start.height then return end
    if math.max(math.abs(p.x - start.x), math.abs(p.y - start.y)) < 12 then return end
    if math.max(math.abs(w.at.x - start.wx), math.abs(w.at.y - start.wy)) < 8 then return end

    local m = hl.get_monitor_at_cursor()
    if not m then return end
    local width, height = math.floor(m.width / m.scale), math.floor(m.height / m.scale)
    if m.transform % 2 == 1 then width, height = height, width end
    local dx, dy = p.x - m.x, p.y - m.y
    local side = math.min(dx, width - dx)
    local endDistance = math.min(dy, height - dy)
    local corner = side <= 64 and endDistance <= 64 and math.min(side, endDistance) <= 12
    if not corner and side > 12 and dy > 12 then return end

    local r = m.reserved
    local x, y = m.x + r.left + outer, m.y + r.top + outer
    local widthFree = width - r.left - r.right - 2 * outer
    local heightFree = height - r.top - r.bottom - 2 * outer
    local function split(pos, length, second)
      local mid = math.ceil(length / 2)
      if not second then return pos, mid - math.floor(inner / 2) end
      local offset = mid + math.ceil(inner / 2)
      return pos + offset, length - offset
    end
    if corner or side <= 12 then x, widthFree = split(x, widthFree, dx > width / 2) end
    if corner then y, heightFree = split(y, heightFree, dy > height / 2) end
    local bar = tonumber((hl.get_config("plugin.hyprbars.bar_height"))) or 0
    if widthFree <= 0 or heightFree <= bar then return end
    -- Finish Hyprland's move gesture before committing the drop.
    hl.timer(function()
      local target = hl.get_active_window()
      if not target or target.address ~= start.address or not target.floating or target.fullscreen ~= 0 then return end
      hl.dispatch(hl.dsp.window.resize({ window = target, relative = false, x = widthFree, y = heightFree - bar }))
      hl.dispatch(hl.dsp.window.move({ window = target, relative = false, x = x, y = y + bar }))
    end, { type = "oneshot", timeout = 1 })
  end, { release = true, ignore_mods = true, non_consuming = true, transparent = true })
end

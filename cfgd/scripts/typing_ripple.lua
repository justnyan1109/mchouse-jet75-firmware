-- Typing ripple: every press sends a cyan wave across neighbouring keys.
params = {
  speed  = { min = 0.3, max = 3, default = 1,   step = 0.1,  label = "Скорость волны" },
  bright = { min = 0.2, max = 1, default = 0.9, step = 0.05, label = "Яркость" },
}

local ripples = {}

function frame(ctx)
  local p = ctx.param
  local by_index = {}
  for _, k in ipairs(ctx.keys) do
    by_index[k.index] = k
  end
  for _, idx in ipairs(ctx.pressed) do
    local k = by_index[idx]
    if k then
      table.insert(ripples, { x = k.x, y = k.y, t = ctx.t })
    end
  end
  for i = #ripples, 1, -1 do
    if ctx.t - ripples[i].t > 1.4 then table.remove(ripples, i) end
  end
  for _, k in ipairs(ctx.keys) do
    local r, g, b = 3, 5, 12
    for _, rp in ipairs(ripples) do
      local age = ctx.t - rp.t
      local dx = k.x - rp.x
      local dy = (k.y - rp.y) * 1.2
      local d = math.sqrt(dx * dx + dy * dy)
      local wave = 1.0 - math.abs(d - age * 9 * p.speed) / 1.25
      if wave > 0 then
        local inten = wave * (1.0 - age / 1.4) * p.bright
        g = g + 190 * inten
        b = b + 255 * inten
      end
    end
    if k.pressed then
      r = r + 140; g = g + 140; b = b + 140
    end
    ctx.set(k.index, r, g, b)
  end
end

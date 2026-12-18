-- Audio VU meter: feed ctx.host.audio (0..1) from the host (POST /api/scripts/host
-- with {"audio": level}, e.g. tools/host_visualizer.py --mode audio --sink cfgd).
params = {
  gain  = { min = 0.2, max = 4,  default = 1.5, step = 0.05, label = "Чувствительность" },
  bright = { min = 0.2, max = 1, default = 0.9, step = 0.05, label = "Яркость" },
}

local env = 0

function frame(ctx)
  local p = ctx.param
  local level = clamp((ctx.host.audio or 0) * p.gain, 0, 1)
  env = math.max(level, env * 0.86)       -- fast attack, smooth release
  local rows = 6
  for _, k in ipairs(ctx.keys) do
    local bar = clamp(env * rows - (5 - k.y), 0, 1)
    local r, g, b
    if bar > 0 then
      local wave = 0.86 + 0.14 * math.sin(k.x * 0.8 + ctx.t * 7.0)
      local v = clamp((0.35 + 0.65 * bar) * wave * p.bright, 0, 1)
      r, g, b = hsv(130 - 130 * bar, 0.9, v)  -- green bottom -> red top
    else
      r, g, b = 2, 4, 10
    end
    if k.pressed then
      r, g, b = mix(r, 255, 0.65), mix(g, 255, 0.65), mix(b, 255, 0.65)
    end
    ctx.set(k.index, r, g, b)
  end
end

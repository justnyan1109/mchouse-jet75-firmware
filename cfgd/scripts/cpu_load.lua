-- Host CPU load meter: feed ctx.host.cpu (0..1) via POST /api/scripts/host
-- (tools/host_visualizer.py --mode cpu --sink cfgd).
params = {
  gain   = { min = 0.2, max = 3, default = 1.0, step = 0.05, label = "Усиление" },
  bright = { min = 0.2, max = 1, default = 0.9, step = 0.05, label = "Яркость" },
}

local env = 0

function frame(ctx)
  local p = ctx.param
  local level = clamp((ctx.host.cpu or 0) * p.gain, 0, 1)
  env = math.max(level, env * 0.92)
  local rows = 6
  for _, k in ipairs(ctx.keys) do
    local bar = clamp(env * rows - (5 - k.y), 0, 1)
    local r, g, b
    if bar > 0 then
      local shimmer = 0.90 + 0.10 * math.sin(ctx.t * 4.0 + k.x * 0.45)
      local v = clamp((0.35 + 0.65 * bar) * shimmer * p.bright, 0, 1)
      r, g, b = hsv(200 - 200 * bar, 0.88, v)  -- cyan/blue -> yellow -> red
    else
      r, g, b = 2, 4, 9
    end
    if k.pressed then
      r, g, b = mix(r, 255, 0.65), mix(g, 255, 0.65), mix(b, 255, 0.65)
    end
    ctx.set(k.index, r, g, b)
  end
end

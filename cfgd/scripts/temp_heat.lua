-- Host temperature meter: feed ctx.host.temp (0..1, already normalised to --min-temp..--max-temp)
-- via POST /api/scripts/host (tools/host_visualizer.py --mode temp --sink cfgd).
params = {
  bright = { min = 0.2, max = 1, default = 0.9, step = 0.05, label = "Яркость" },
  alarm  = { min = 0.5, max = 1, default = 0.88, step = 0.01, label = "Порог тревоги" },
}

local env = 0

function frame(ctx)
  local p = ctx.param
  local level = clamp(ctx.host.temp or 0, 0, 1)
  env = math.max(level, env * 0.95)
  local alarm = env >= p.alarm and (math.sin(ctx.t * 2.0 * math.pi * 4.0) > 0)
  local rows = 6
  for _, k in ipairs(ctx.keys) do
    local bar = clamp(env * rows - (5 - k.y), 0, 1)
    local r, g, b
    if bar > 0 then
      if alarm then
        r, g, b = hsv(0, 0.95, p.bright)
      else
        local v = clamp((0.35 + 0.65 * bar) * p.bright, 0, 1)
        r, g, b = hsv(220 - 220 * bar, 0.85, v)  -- blue/cool -> yellow -> red/hot
      end
    else
      r, g, b = 2, 4, 9
    end
    if k.pressed then
      r, g, b = mix(r, 255, 0.65), mix(g, 255, 0.65), mix(b, 255, 0.65)
    end
    ctx.set(k.index, r, g, b)
  end
end

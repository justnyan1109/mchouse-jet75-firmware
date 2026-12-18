-- Procedural fire: warm flames rising from the bottom rows, with a little ember flicker.
params = {
  speed  = { min = 0.2, max = 4, default = 1,   step = 0.1,  label = "Скорость" },
  bright = { min = 0.2, max = 1, default = 0.85, step = 0.05, label = "Яркость" },
}

function frame(ctx)
  local p = ctx.param
  local t = ctx.t * p.speed
  for _, k in ipairs(ctx.keys) do
    local x = k.x * 0.75
    local y = k.y / 5.0
    local n = math.sin(x * 3.1 - t * 2.2) +
              math.sin(x * 5.3 + t * 3.1 + 1.7) * 0.6 +
              math.sin(x * 1.7 - t * 1.3 + 0.4) * 0.8
    local heat = (0.30 + 0.26 * n) * (0.55 + 0.75 * y)
    local v = clamp(heat * p.bright, 0, 1)
    local r = clamp(v * 3.0, 0, 1) * 255
    local g = clamp((v - 0.28) * 2.2, 0, 1) * 255
    local b = clamp((v - 0.68) * 2.4, 0, 1) * 255
    if k.pressed then
      g = g + 90; b = b + 90
    end
    ctx.set(k.index, r, g, b)
  end
end

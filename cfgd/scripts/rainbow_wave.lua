-- Rainbow wave across the physical keyboard; pressed keys flash softly.
params = {
  speed  = { min = 0.1, max = 5,   default = 1,   step = 0.1,  label = "Скорость" },
  bright = { min = 0.1, max = 1,   default = 0.8, step = 0.05, label = "Яркость" },
}

function frame(ctx)
  local p = ctx.param
  for _, k in ipairs(ctx.keys) do
    local hue = (k.x * 28 + k.y * 14 - ctx.t * 70 * p.speed) % 360
    local r, g, b = hsv(hue, 1, p.bright)
    if k.pressed then
      r, g, b = hsv(hue, 0.35, 1)
    end
    ctx.set(k.index, r, g, b)
  end
end

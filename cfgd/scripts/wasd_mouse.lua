-- WASD → аналоговая мышь по глубине Холла (пример универсального скрипта БЕЗ подсветки).
-- Запуск: вкладка «Скрипты» → wasd_mouse → Запустить.
-- Скрипт не трогает подсветку (frame не определён): работает только tick(ctx) и inject_mouse().
-- Примечание: физические клавиши при этом продолжают отправлять свои обычные HID-действия;
-- для чистой работы используйте слой/переназначение клавиш под конкретную задачу.
params = {
  speed    = { min = 4,  max = 40, default = 18, step = 1,    label = "Скорость, ед/тик" },
  deadzone = { min = 0,  max = 1.5, default = 0.2, step = 0.05, label = "Мёртвая зона, мм" },
}

local fx, fy = 0, 0

function init(ctx)
  print("wasd_mouse: запущен, скорость", ctx.param.speed)
end

function tick(ctx)
  local dz = ctx.param.deadzone * 400
  local span = 1600 - dz
  if span <= 1 then return end
  local x, y = 0, 0
  for _, k in ipairs(ctx.keys) do
    local d = (k.depth or 0) - dz
    if d > 0 then
      if k.name == "A" then x = x - d
      elseif k.name == "D" then x = x + d
      elseif k.name == "W" then y = y - d
      elseif k.name == "S" then y = y + d
      end
    end
  end
  if x == 0 and y == 0 then return end
  local scale = ctx.param.speed / span
  fx = fx + x * scale
  fy = fy + y * scale
  local dx = (fx >= 0 and 1 or -1) * math.floor(math.abs(fx))
  local dy = (fy >= 0 and 1 or -1) * math.floor(math.abs(fy))
  if dx ~= 0 or dy ~= 0 then
    inject_mouse(0, dx, dy, 0)
    fx = fx - dx
    fy = fy - dy
  end
end

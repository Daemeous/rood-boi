-- One ring of points around a world position, drawn every battle frame as one primitive. Not shipped:
-- pc/tests/prims_native_smoke.py loads it and drives it from the REPL (M.ring(x, y, z, r), M.remove()).
local M = {}

function M.ring(x, y, z, r)
  local points = {}
  for row = 0, 2 do
    for col = 0, 15 do
      local a = col * math.pi * 2 / 16
      local rr = r * (1 - row * 0.3)
      points[#points + 1] = { math.floor(x + rr * math.cos(a)), y - row * 120, math.floor(z + rr * math.sin(a)) }
    end
  end
  return rood.effects.patch("ring", {
    rows = 3, cols = 16, wrap = true, flat = true, points = points,
    rgb = 0x40C0FF, uv = { 0, 255, 0, 255 }, tpage = 0, clut = 0,
  })
end

-- A plain (untextured) square standing over the position, drawn as a list of one quad.
function M.quad(x, y, z, r)
  return rood.effects.quads("quad", {
    quads = { { points = { { x - r, y - 600, z }, { x + r, y - 600, z }, { x - r, y - 100, z }, { x + r, y - 100, z } }, rgb = 0xFF40C0 } },
    tpage = 0, clut = 0, textured = false,
  })
end

function M.remove() rood.effects.remove("ring") rood.effects.remove("quad") end

return M

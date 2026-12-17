-- rood.fps_camera's tests (lua_smoke runs them with the others; fps_camera_smoke drives the game).
local t = rood.test
local R = require("rules")

t.case("engaged: the toggle or Always, never over the game's own first-person look", function()
  t.eq(R.engaged(false, false, false), false)
  t.eq(R.engaged(true, false, false), true)
  t.eq(R.engaged(false, true, false), true)
  t.eq(R.engaged(true, true, true), false, "the game's first person")
end)

t.case("toggle: flips; Always keeps it on", function()
  t.eq(R.toggle(false, false), true)
  t.eq(R.toggle(true, false), false)
  t.eq(R.toggle(true, true), true)
end)

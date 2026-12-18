-- rood.ots_camera's tests (lua_smoke runs them with the others; ots_camera_smoke drives the game).
local t = rood.test
local R = require("rules")

t.case("engaged: the weapon drawn or not, not the first-person view", function()
  t.eq(R.engaged({ battle = true }, false), true)
  t.eq(R.engaged({ battle = false }, false), true, "sheathed")
  t.eq(R.engaged({ battle = true }, true), false, "first person")
  t.eq(R.engaged(nil, false), false, "no Ashley")
end)

t.case("target: the switch and the range", function()
  local tg = { actor = 3, angle = 30, distance = 900 }
  t.eq(R.target(tg, { frame_target = true, target_range = 2500 }), tg)
  t.eq(R.target(tg, { frame_target = false, target_range = 2500 }), nil, "off")
  t.eq(R.target(tg, { frame_target = true, target_range = 800 }), nil, "out of range")
  t.eq(R.target(nil, { frame_target = true, target_range = 2500 }), nil)
end)

t.case("aim: the facing in degrees, turned toward the target", function()
  t.eq(R.aim({ facing = 1024 }, nil), 90)
  t.eq(R.aim({ facing = 1024 }, { angle = -45 }), 45)
  t.eq(R.aim({ facing = 0 }, { angle = 170 }), 170)
end)

t.case("side: right, left, the target's side", function()
  t.eq(R.side("right", { angle = -30 }), 1)
  t.eq(R.side("left", nil), -1)
  t.eq(R.side("follow_target", { angle = -30 }), -1)
  t.eq(R.side("follow_target", { angle = 30 }), 1)
  t.eq(R.side("follow_target", nil), 1)
end)

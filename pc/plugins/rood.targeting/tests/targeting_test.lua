-- rood.targeting's tests (lua_smoke runs them with the others; targeting_smoke drives the game).
local t = rood.test
local R = require("rules")

-- Two enemies 40 degrees either side, a third behind, a chest; body parts with their hit chances.
local function list()
  return {
    { index = 1, actor = 2, limb = 0, hit = 91, angle = 40, distance = 130, enemy = true },
    { index = 2, actor = 2, limb = 1, hit = 77, angle = 40, distance = 130, enemy = true },
    { index = 3, actor = 2, limb = 3, hit = 100, angle = 40, distance = 130, enemy = true },
    { index = 4, actor = 3, limb = 0, hit = 80, angle = -35, distance = 160, enemy = true },
    { index = 5, actor = 3, limb = 3, hit = 100, angle = -35, distance = 160, enemy = true },
    { index = 6, actor = 3, limb = 4, hit = 100, angle = -35, distance = 160, enemy = true },
    { index = 7, actor = 4, limb = 0, hit = 100, angle = 170, distance = 60, enemy = true },
    { index = 8, hit = 50, angle = 0, distance = 10 }, -- a chest: never picked
  }
end

t.case("facing: the smallest turn inside the cone, the nearer on a tie", function()
  t.eq(R.pick_actor(list(), 60), 3)
  local l = list()
  for _, e in ipairs(l) do if e.actor == 3 then e.angle = -40 end end
  t.eq(R.pick_actor(l, 60), 2, "tie on the turn: the nearer")
end)

t.case("facing: measured from a reference (a first-person view's centre)", function()
  t.eq(R.pick_actor(list(), 60, 40), 2, "the view turned 40 toward actor 2")
  t.eq(R.pick_actor(list(), 60, -35), 3, "the view turned 35 toward actor 3")
  t.eq(R.pick_actor(list(), 20, 170), 4, "behind his facing, centred in the view")
  t.eq(R.choose(list(), nil, { facing = true, best_part = true, cone = 60, reference = 40 }), 3)
end)

t.case("facing: nothing in the cone is the nearest of all", function()
  t.eq(R.pick_actor(list(), 20), 4)
end)

t.case("facing: hostile first, any actor when none is", function()
  local l = list()
  for _, e in ipairs(l) do if e.actor == 3 then e.enemy = false end end
  t.eq(R.pick_actor(l, 60), 2)
  for _, e in ipairs(l) do e.enemy = false end
  t.eq(R.pick_actor(l, 60), 3)
  t.eq(R.pick_actor({ { index = 1, hit = 0, angle = 0, distance = 0 } }, 60), nil, "no actor")
end)

t.case("best part: the highest hit, list order on a tie; off: the actor's first", function()
  t.eq(R.pick_entry(list(), 2, true), 3)
  t.eq(R.pick_entry(list(), 3, true), 5)
  t.eq(R.pick_entry(list(), 3, false), 4)
end)

t.case("the switches", function()
  local l = list()
  t.eq(R.choose(l, nil, { facing = true, best_part = true, cone = 60 }), 5)
  t.eq(R.choose(l, nil, { facing = true, best_part = false, cone = 60 }), 4)
  t.eq(R.choose(l, { selected = 2 }, { facing = false, best_part = true, cone = 60 }), 3, "best part on the game's enemy")
  t.eq(R.choose(l, { selected = 2 }, { facing = false, best_part = false, cone = 60 }), nil, "both off: the game's")
end)

t.case("the action's sides: facing for the other side, the game's default when Ashley is listed", function()
  -- Ashley (actor 0) listed first, as the game lists a heal's targets; the game's cursor on him.
  local l = list()
  table.insert(l, 1, { index = 0, actor = 0, limb = 0, hit = 100, angle = 0, distance = 0, enemy = false })
  for i, e in ipairs(l) do e.index = i end
  local opts = { facing = true, best_part = true, cone = 60 }
  local heal = { selected = 1, sides = { self = true, ally = true, enemy = false, neutral = false } }
  local list_self = { selected = 1, sides = { self = true, ally = false, enemy = false, neutral = false } }
  t.eq(R.choose(l, list_self, opts), 1, "a buff on Ashley alone: him")
  t.eq(R.choose(l, heal, opts), 1, "a heal: Ashley, not the faced enemy")
  local either = { selected = 1, sides = { self = true, ally = true, enemy = true, neutral = false } }
  t.eq(R.choose(l, either, opts), 1, "either side: the game's default")
  t.eq(R.choose(l, either, { facing = true, best_part = false, cone = 60 }), nil, "either side, best part off: left to the game")
  local attack = { selected = 1, sides = { self = false, ally = true, enemy = true, neutral = false } }
  t.eq(R.choose(l, attack, opts), 6, "an attack: the faced enemy's best part")
  t.ok(R.aims_at_enemies(nil), "no sides known: the attack's rule")
  t.ok(not R.aims_at_enemies(heal.sides) and not R.aims_at_enemies(either.sides) and R.aims_at_enemies(attack.sides))
end)

t.case("the settings and the page", function()
  for _, name in ipairs { "facing", "best_part", "action_mode", "cone", "hold" } do
    t.ok(rood.settings.get("plugin:rood.targeting/" .. name) ~= nil, name)
  end
  t.eq(rood.settings.get("plugin:rood.targeting/cone"), 60)
  t.near(rood.settings.get("plugin:rood.targeting/hold"), 0.33, 1e-5) -- (stored as a float)
end)

t.case("rood.battle outside a target list", function()
  t.eq(rood.battle.targets(), nil)
  t.eq(rood.battle.state(), nil)
  t.eq(rood.battle.select(1), false)
  t.eq(rood.battle.attack(1), false)
  local m = rood.battle.action_mode()
  t.eq(type(m.on), "boolean")
end)

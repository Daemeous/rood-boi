local t = rood.test
local S = rood.settings

-- A test resumes at the cut its wait ends, after that cut's tick handlers: no field ran in between, so what the tick
-- read from the view is what a read gives now.
t.case("a tick reads the cut's view", function()
  t.wait(3)
  t.ok(VIEW.ticks >= 3, "the tick ran")
  t.eq(VIEW.mode, rood.game.mode())
  t.eq(VIEW.first_person, rood.game.first_person())
  t.ok(VIEW.ashley == rood.game.ashley(), "the same vsync's ashley table")
  t.ok(VIEW.room == rood.game.room(), "the same vsync's room table")
  t.ok(VIEW.again == VIEW.ashley, "a second read in a tick: the same table")
  t.eq(VIEW.kinds, rood.registry.kinds())
  t.ok(VIEW.kinds ~= VIEW.kinds2, "a plain table is a new one each read")
  t.eq(VIEW.kinds, VIEW.kinds2)
end)

t.case("a tick reads its own change (its queue applied first)", function()
  S.set(VIEW.level, 3)
  t.wait(1)
  VIEW.write_to = 7
  t.wait(1)
  t.eq(VIEW.before, 3)
  t.eq(VIEW.after, 7)
  t.eq(S.get(VIEW.level), 7)
  S.set(VIEW.level, 3)
end)

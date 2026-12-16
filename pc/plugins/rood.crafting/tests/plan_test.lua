local t = rood.test
local plan = require("plan")

-- A stubbed combine: a table lookup "A+B" -> result, by item names. Like the game's, it hands a result back as a table
-- with a `raw` (fed to a later combine as an operand) and refuses two operands that share a record.
local function stub(recipes)
  local calls, n = {}, 0
  local function name(x) return x.raw and x.result.name or x.name end
  local function records(x)
    if x.raw then return { x.first.record, x.second.record } end
    return { x.record }
  end
  local function combine(a, b)
    calls[#calls + 1] = { a, b }
    for _, ra in ipairs(records(a)) do
      for _, rb in ipairs(records(b)) do
        if ra == rb then return nil, "shares a record" end
      end
    end
    local r = recipes[name(a) .. "+" .. name(b)]
    if not r then return nil, "no recipe" end
    n = n + 1
    return {
      kind = a.kind, raw = string.format("%02x", n), allowed = true,
      first = { record = a.raw and a.first.record or a.record, name = name(a) },
      second = { record = b.raw and b.first.record or b.record, name = name(b) },
      result = { name = r, material = "Iron" },
    }
  end
  return combine, calls
end

local function blade(record, name, extra)
  local it = { kind = "blade", record = record, name = name, material = "Iron", dp = 10, pp = 5 }
  for k, v in pairs(extra or {}) do it[k] = v end
  return it
end

local function env(recipes, bag, store, templates)
  local combine, calls = stub(recipes)
  return {
    bag = function() return bag end,
    storage = function() return store or {} end,
    templates = templates,
    combine = combine,
  }, calls
end

local function row(rows, type_)
  for _, r in ipairs(rows) do
    if r.key == "blade/" .. type_ .. "/Iron" then return r end
  end
end

t.case("one_step_row", function()
  local e = env({ ["A+B"] = "C" }, { blade(1, "A"), blade(2, "B") })
  local rows = plan.reachable(e)
  t.eq(#rows, 1)
  t.eq(rows[1].key, "blade/C/Iron")
  t.eq(#rows[1].best.steps, 1)
  t.eq(rows[1].best.steps[1].a.record, 1)
  t.eq(rows[1].best.steps[1].b.record, 2)
  t.eq(rows[1].best.result.name, "C")
end)

t.case("two_step_row", function()
  local e, calls = env({ ["A+B"] = "C", ["C+D"] = "E" }, { blade(1, "A"), blade(2, "B"), blade(3, "D") })
  local rows = plan.reachable(e)
  t.eq(#rows, 2)
  local r = row(rows, "E")
  t.ok(r ~= nil)
  t.eq(#r.best.steps, 2)
  t.eq(r.best.steps[2].a.name, "C") -- the predicted intermediate, as an item
  local fed = false
  for _, c in ipairs(calls) do
    if c[1].raw and c[2].name == "D" then fed = true end
  end
  t.ok(fed, "the predicted C reached combine as a result table")
end)

t.case("prefers_loose", function()
  local e = env({ ["A+B"] = "C" }, { blade(5, "A", { equipped = true }), blade(1, "A"), blade(2, "B") })
  local r = row(plan.reachable(e), "C")
  t.eq(r.best.steps[1].a.record, 1)
  t.ok(not r.best.steps[1].a.equipped)
  -- with only the equipped one, it is used
  local e2 = env({ ["A+B"] = "C" }, { blade(5, "A", { equipped = true }), blade(2, "B") })
  local r2 = row(plan.reachable(e2), "C")
  t.eq(r2.best.steps[1].a.record, 5)
end)

t.case("storage_ranked_after_bag", function()
  local e = env({ ["A+B"] = "C" }, { blade(1, "A"), blade(2, "B") }, { blade(7, "B", { storage = true }) })
  t.eq(row(plan.reachable(e), "C").best.storage, 0)
  local e2 = env({ ["A+B"] = "C" }, { blade(1, "A") }, { blade(7, "B", { storage = true }) })
  local r = row(plan.reachable(e2), "C")
  t.eq(r.best.storage, 1)
  t.ok(r.best.steps[1].b.storage)
end)

t.case("a stored part is fetched after the combines that free a slot", function()
  -- (A+B)+B* and (A+B*)+B use the same leaves: the one that fetches last is kept, either way the pairs come
  for _, order in ipairs({ { 1, 2 }, { 2, 1 } }) do
    local bag = { blade(1, "A"), blade(2, "B") }
    bag[1], bag[2] = bag[order[1]], bag[order[2]]
    local e = env({ ["A+B"] = "C", ["C+B"] = "D" }, bag, { blade(7, "B", { storage = true }) })
    local r = row(plan.reachable(e), "D")
    t.ok(r ~= nil)
    t.eq(#r.best.steps, 2)
    t.ok(not r.best.steps[1].a.storage and not r.best.steps[1].b.storage, "the first combine takes no stored part")
    t.ok(r.best.steps[2].b.storage, "the second fetches it")
  end
end)

t.case("cap", function()
  local recipes = { ["A+B"] = "C", ["C+D"] = "E", ["E+F"] = "G" }
  local bag = { blade(1, "A"), blade(2, "B"), blade(3, "D"), blade(4, "F") }
  local rows = plan.reachable((env(recipes, bag)), { max_steps = 2 })
  t.ok(row(rows, "G") == nil)
  t.ok(row(rows, "E") ~= nil)
  local all = plan.reachable((env(recipes, bag)))
  t.eq(#row(all, "G").best.steps, 3)
end)

t.case("routes_to_partial", function()
  local templates = function() return { blade(900, "B", { missing = true }) } end
  local e = env({ ["A+B"] = "C" }, { blade(1, "A") }, nil, templates)
  local list = plan.routes_to(e, { kind = "blade", type = "C" })
  t.eq(#list, 1)
  t.eq(list[1].ready, 1)
  t.eq(list[1].total, 2)
  t.eq(#list[1].missing, 1)
  t.eq(list[1].missing[1].name, "B")
  -- owning the item makes the route whole
  local e2 = env({ ["A+B"] = "C" }, { blade(1, "A"), blade(2, "B") }, nil, templates)
  local full = plan.routes_to(e2, { kind = "blade", type = "C" })
  t.eq(full[1].ready, 2)
  t.eq(full[1].total, 2)
  t.eq(#full[1].missing, 0)
end)

t.case("same_name_twins", function()
  local e = env({ ["A+A"] = "T" }, { blade(1, "A"), blade(2, "A") })
  local r = row(plan.reachable(e), "T")
  t.ok(r ~= nil)
  local s = r.best.steps[1]
  t.ok(s.a.record ~= s.b.record)
  -- a single one cannot combine with itself
  t.eq(#plan.reachable((env({ ["A+A"] = "T" }, { blade(1, "A") }))), 0)
end)

t.case("a record is never reused by a route", function()
  -- A+B -> C, C+A would reuse A: not offered
  local e = env({ ["A+B"] = "C", ["C+A"] = "X" }, { blade(1, "A"), blade(2, "B") })
  t.ok(row(plan.reachable(e), "X") == nil)
end)

t.case("a job gives the sync answer in slices", function()
  local recipes = { ["A+B"] = "C", ["C+D"] = "E", ["E+F"] = "G" }
  local function bag() return { blade(1, "A"), blade(2, "B"), blade(3, "D"), blade(4, "F") } end
  local sync = plan.reachable((env(recipes, bag())))
  local job = plan.start("reachable", (env(recipes, bag())), { slice = 5, pump_every = 1 })
  local steps = 0
  while not job:step() do steps = steps + 1 end
  t.ok(steps > 1, "the work is cut into slices")
  t.eq(#job.result, #sync)
  for i, r in ipairs(sync) do t.eq(job.result[i].key, r.key) end
  local to = plan.start("routes_to", (env(recipes, bag())), { kind = "blade", type = "G" })
  while not to:step() do end
  t.eq(#to.result, 1)
  t.eq(to.result[1].total, 4)
end)

t.case("a result the workshop would not make is hidden unless asked for", function()
  local e = env({ ["A+B"] = "C" }, { blade(1, "A"), blade(2, "B") })
  local inner = e.combine
  e.combine = function(a, b)
    local c, why = inner(a, b)
    if c then c.allowed = false end
    return c, why
  end
  t.eq(#plan.reachable(e), 0)
  t.eq(#plan.reachable(e, { any_workshop = true }), 1)
end)

t.case("pruning keeps a partner for what the kept nodes share", function()
  -- five ways to make K; four cheap ones all use L, the dear one does not; only that one can combine with L (K+L -> Z)
  local recipes = { ["L+X1"] = "K", ["L+X2"] = "K", ["L+X3"] = "K", ["L+X4"] = "K", ["M1+M2"] = "K", ["K+L"] = "Z" }
  local function bag()
    local items = { blade(1, "L", { value = 1 }), blade(6, "M1", { value = 50 }), blade(7, "M2", { value = 50 }) }
    for i = 1, 4 do items[#items + 1] = blade(1 + i, "X" .. i, { value = 1 }) end
    return items
  end
  local rows = plan.reachable((env(recipes, bag())))
  t.ok(row(rows, "Z") ~= nil, "the route through the dear K is kept")
  local rows2, info = plan.reachable((env(recipes, bag())), { keep = 2 })
  t.ok(row(rows2, "Z") ~= nil, "also with room for two")
  t.ok(info.pruned > 0, "the drops are counted")
  t.eq(info.truncated, false)
  -- without the partner rule the route is lost, and it is reported as a drop
  local rows3, info3 = plan.reachable((env(recipes, bag())), { keep = 4, diverse = 0 })
  t.ok(row(rows3, "Z") == nil)
  t.ok(info3.pruned > 0)
end)

t.case("twins cover every leaf a route can use", function()
  -- four identical blades: A+A twice, then B+B (3 steps)
  local recipes = { ["A+A"] = "B", ["B+B"] = "C" }
  local bag = { blade(1, "A"), blade(2, "A"), blade(3, "A"), blade(4, "A"), blade(5, "A") }
  local rows, info = plan.reachable((env(recipes, bag)))
  t.ok(row(rows, "C") ~= nil, "a route that needs four identical items")
  t.eq(#row(rows, "C").best.steps, 3)
  t.ok(info.pruned > 0, "the fifth twin is a counted drop")
  -- with two steps the cap is three leaves: the same bag cannot make C
  t.ok(row((plan.reachable((env(recipes, bag)), { max_steps = 2 })), "C") == nil)
end)

t.case("a loose stored blade beats one locked in a stored weapon", function()
  local locked = blade(8, "B", { storage = true, weapon = 2 })
  local loose = blade(9, "B", { storage = true, weapon = 0 })
  local e = env({ ["A+B"] = "C" }, { blade(1, "A") }, { locked, loose })
  local r = row(plan.reachable(e), "C")
  t.eq(r.best.steps[1].b.record, 9)
  t.eq(#r.best.fetch_weapons, 0)
  -- only the locked one: the route appears, marked
  local e2 = env({ ["A+B"] = "C" }, { blade(1, "A") }, { blade(8, "B", { storage = true, weapon = 2 }) })
  local r2 = row(plan.reachable(e2), "C")
  t.ok(r2 ~= nil)
  t.eq(r2.best.fetch_weapons[1], 2)
  t.ok(r2.best.special > 0)
  t.eq(r2.best.storage, 1)
end)

t.case("the budget truncates and says so", function()
  local recipes = { ["A+B"] = "C", ["C+D"] = "E" }
  local bag = { blade(1, "A"), blade(2, "B"), blade(3, "D") }
  local _, info = plan.reachable((env(recipes, bag)), { budget = 2 })
  t.eq(info.truncated, true)
  t.ok(info.calls <= 2)
  local _, full = plan.reachable((env(recipes, bag)))
  t.eq(full.truncated, false)
end)

t.case("stand-in generation counts against the budget and is sliced", function()
  local e = env({ ["A+B"] = "C" }, { blade(1, "A") }, nil, function(target, ctx)
    t.eq(target.type, "C")
    local out = {}
    for i = 1, 5 do
      ctx.pump()
      ctx.call(blade(100 + i, "A"), blade(200 + i, "B")) -- stands for the game's checks of a stand-in pair
    end
    out[1] = blade(900, "B", { missing = true })
    return out
  end)
  local job = plan.start("routes_to", e, { kind = "blade", type = "C" }, { budget = 3, slice = 1 })
  local steps = 0
  while not job:step() do steps = steps + 1 end
  t.ok(steps >= 5, "the template calls were pumped")
  t.eq(job.info.truncated, true)
  t.eq(job.info.calls, 3)
end)

-- The stand-in scan reads the game's whole pair table (thousands of lookups): it must pump along the way, or the job's first
-- step alone runs past a plugin handler's few milliseconds and the job dies (the list never fills).
t.case("template_scan_pumps", function()
  local _, names = plan.catalogs()
  local live = plan.live_env()
  if not (names and live.templates) then return end
  local pumps = 0
  local ctx = {
    pump = function() pumps = pumps + 1 end,
    call = function() return nil end,
    truncated = function() return true end, -- (no combo is tried: only the scan pumps)
  }
  live.templates({ kind = "blade", type = names[plan.layout.blade.first + 1] }, ctx)
  t.ok(pumps >= 8, "the pair-table scan pumps (" .. pumps .. ")")
end)

-- A step the plugin budget cut short (a heap collection landed in it) kills the coroutine, not the answer: the query starts over.
t.case("job_survives_a_budget_kill", function()
  local e = env({ ["A+B"] = "C" }, { blade(1, "A"), blade(2, "B") })
  local combine, killed = e.combine, false
  e.combine = function(a, b)
    if not killed then killed = true error("budget exceeded: 4.2 ms and 4001 instructions", 0) end
    return combine(a, b)
  end
  local job = plan.start("reachable", e, { slice = 1 })
  local n = 0
  while not job:step() do n = n + 1 if n > 10000 then break end end
  t.ok(killed and job.done, "the job finished after the kill")
  t.eq(job.restarts, 1)
  t.eq(#job.result, 1)
  -- another error is the caller's
  local bad = env({}, { blade(1, "A"), blade(2, "B") })
  bad.combine = function() error("boom", 0) end
  local j2 = plan.start("reachable", bad, { slice = 1 })
  local ok = pcall(function() while not j2:step() do end end)
  t.ok(not ok, "other errors still raise")
end)

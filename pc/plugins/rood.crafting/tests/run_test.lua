local t = rood.test
local run = require("run")

-- A small game behind the runner's env and effect. Like the real one it answers its queries once a vsync (`vsync()`
-- takes the view the queries give until the next), an effect changes the game at once, a combine puts the result into the
-- first record and clears the second, a fetch lands in the first free slot, and `busy` ticks run out one a vsync.
local function new_game(spec)
  local g = { blades = {}, weapons = {}, grips = {}, gems = {}, store = {}, log = {}, busy = 0, spec = spec or {} }
  g.counts = spec and spec.counts or {}
  g.materials = spec and spec.materials or { "Iron", "Bronze" }
  local function part(kind, record, f)
    local p = { kind = kind, record = record }
    for k, v in pairs(f) do p[k] = v end
    return p
  end
  function g.add_blade(record, name, extra) g.blades[record] = part("blade", record, { name = name, material = "Iron" })
    for k, v in pairs(extra or {}) do g.blades[record][k] = v end end
  function g.add_grip(record, name, extra) g.grips[record] = part("grip", record, { name = name, gem_slots = 3 })
    for k, v in pairs(extra or {}) do g.grips[record][k] = v end end
  function g.add_gem(record) g.gems[record] = part("gem", record, { name = "Gem" .. record }) end
  function g.add_weapon(record, blade, grip, gems, equipped)
    g.weapons[record] = { kind = "weapon", record = record, blade = blade, grip = grip, gems = gems or {}, equipped = equipped or false }
    g.blades[blade].weapon = record
    g.blades[blade].equipped = equipped or nil
    g.grips[grip].weapon = record
  end
  function g.add_store(record, name, extra)
    local p = part("blade", record, { name = name, material = "Iron", storage = true, category = 1, raw = "raw" .. name })
    for k, v in pairs(extra or {}) do p[k] = v end
    g.store[#g.store + 1] = p
  end
  local function sorted(map)
    local out = {}
    for _, p in pairs(map) do out[#out + 1] = p end
    table.sort(out, function(x, y) return x.record < y.record end)
    return out
  end
  function g.vsync()
    local view = { blades = sorted(g.blades), grips = sorted(g.grips), gems = sorted(g.gems), counts = {} }
    local c = {}
    for _, n in ipairs({ "weapons", "blades", "grips", "shields", "armor", "gems", "misc" }) do
      c[n] = { count = 0, capacity = g.counts[n] or 99 }
    end
    c.blades.count, c.grips.count, c.gems.count = #view.blades, #view.grips, #view.gems
    c.weapons.count = #sorted(g.weapons)
    for n, v in pairs(g.spec.used or {}) do c[n].count = v end
    view.counts = c
    local weapons = {}
    for _, w in ipairs(sorted(g.weapons)) do
      weapons[#weapons + 1] = { kind = "weapon", record = w.record, blade = g.blades[w.blade], grip = g.grips[w.grip],
        gems = w.gems, equipped = w.equipped }
    end
    local store = {}
    for _, p in ipairs(g.store) do store[#store + 1] = p end
    g.view = { inventory = view, weapons = weapons, store = store }
    if g.busy > 0 then g.busy = g.busy - 1 end
  end
  g.vsync()
  g.env = {
    inventory = function() return g.view.inventory end,
    weapons = function() return g.view.weapons end,
    shields = function() return {} end,
    armour = function() return {} end,
    storage = function() return g.view.store end,
    workshop = function() return { materials = g.materials } end,
    grip_fits = function(grip, blade)
      if grip.fits == false then return false end
      return not (g.spec.nofit and grip.record and g.spec.nofit[grip.record])
    end,
  }
  if g.spec.store_cap then -- (a container with room for store_cap blades)
    g.env.storage_counts = function()
      local c = {}
      for _, n in ipairs({ "weapons", "blades", "grips", "shields", "armor", "gems", "misc" }) do
        c[n] = { count = 0, capacity = 999 }
      end
      c.blades = { count = #g.view.store, capacity = g.spec.store_cap }
      return c
    end
  end
  local function first_free(map, cap)
    for i = 1, cap do if not map[i] then return i end end
  end
  local function refusal(name, args)
    if g.busy > 0 then return "busy" end
    if name == "workshop.combine" then
      local a, b = g.blades[args.a + 1], g.blades[args.b + 1]
      if not a or not b or args.a == args.b then return "no_item" end
      if g.spec.refuse then return g.spec.refuse end
    elseif name == "container.fetch" then
      if args.category == 1 then
        local p = g.store[args.index + 1]
        if not p then return "no_item" end
        if p.weapon then return "assembled" end
      elseif args.category == 0 then
        if not g.weapon_store or not g.weapon_store[args.index + 1] then return "no_item" end
      end
    elseif name == "workshop.assemble" then
      if not g.blades[args.blade + 1] or not g.grips[args.grip + 1] then return "no_item" end
    elseif name == "equip.weapon" then
      if not g.weapons[args.record + 1] then return "no_item" end
    elseif name == "container.store_bag_item" then
      local p = args.category == 1 and g.blades[args.slot + 1]
      if not p then return "no_item" end
      if p.weapon then return "assembled" end
      if not g.spec.store_cap then return "no_store" end
      if #g.store >= g.spec.store_cap then return "full" end
    end
  end
  g.effect = {
    check = function(name, args)
      local code = refusal(name, args)
      return code == nil, code or "ok"
    end,
    run = function(name, args)
      local code = refusal(name, args)
      if code then return false, code end
      g.log[#g.log + 1] = name .. ":" .. (args.a or args.index or args.blade or args.record or args.slot) .. (args.b and ("," .. args.b) or "")
        .. (args.category and ("@" .. args.category) or "")
      if name == "workshop.combine" then
        local a, b = g.blades[args.a + 1], g.blades[args.b + 1]
        local w = function(x)
          local wr = x.weapon
          if wr then
            g.blades[x.record].weapon, g.blades[x.record].equipped = nil, nil
            g.grips[g.weapons[wr].grip].weapon = nil
            g.weapons[wr] = nil
          end
        end
        w(a)
        w(b)
        g.blades[args.a + 1] = part("blade", args.a + 1, { name = a.name .. b.name, material = "Iron" })
        g.blades[args.b + 1] = nil
        g.busy = g.spec.busy or 0
      elseif name == "container.fetch" then
        if args.category == 1 then
          local p = table.remove(g.store, args.index + 1)
          local rec = first_free(g.blades, 16)
          g.blades[rec] = part("blade", rec, { name = p.name, material = p.material })
          for i, q in ipairs(g.store) do q.record = i end
        else
          local ws = table.remove(g.weapon_store, args.index + 1)
          for i = #g.store, 1, -1 do
            if g.store[i].weapon == args.index + 1 then table.remove(g.store, i) end
          end
          for i, q in ipairs(g.store) do q.record = i end
          local rec = first_free(g.blades, 16)
          g.blades[rec] = part("blade", rec, { name = ws.blade, material = "Iron" })
          local grip = first_free(g.grips, 16)
          g.add_grip(grip, ws.grip)
          local wrec = first_free(g.weapons, 8)
          g.add_weapon(wrec, rec, grip, {}, false)
        end
      elseif name == "workshop.assemble" then
        local wrec = first_free(g.weapons, 8)
        g.add_weapon(wrec, args.blade + 1, args.grip + 1, {}, false)
        g.log[#g.log] = g.log[#g.log] .. ";gems=" .. args.gems
      elseif name == "equip.weapon" then
        g.weapons[args.record + 1].equipped = true
        g.busy = g.spec.busy or 0
      elseif name == "container.store_bag_item" then
        local p = g.blades[args.slot + 1]
        g.blades[args.slot + 1] = nil
        g.add_store(#g.store + 1, p.name)
      end
      return true, "ok"
    end,
  }
  return g
end

local function leaf(record, name, extra)
  local it = { kind = "blade", record = record, name = name, material = "Iron" }
  for k, v in pairs(extra or {}) do it[k] = v end
  return it
end

local function result(name) return { kind = "blade", name = name, material = "Iron", predicted = true, raw = "r" .. name } end

local function route(steps, last)
  return { steps = steps, result = last or steps[#steps].result }
end

-- Ticks until it stops running (or `limit`), a vsync before each; the tick results.
local function drive(g, runner, limit)
  local out = {}
  for _ = 1, limit or 50 do
    g.vsync()
    local state, why = runner:tick(g.effect)
    out[#out + 1] = state
    if state ~= "running" then return out, state, why end
  end
  return out, "running"
end

t.case("resolve_after_free", function()
  -- step 1 clears record 1 (the second operand) and leaves its result in record 3; the stored blade fetched for step 2
  -- lands in that free record 1; step 2 combines record 3 with it: the plan's own numbers (store position 5) are stale
  local g = new_game()
  g.add_blade(1, "A")
  g.add_blade(2, "B")
  g.add_blade(3, "C")
  g.add_store(1, "S")
  local r1 = result("CA")
  local r2 = result("final")
  local a, b = leaf(3, "C"), leaf(1, "A")
  local s = leaf(5, "S", { storage = true, raw = "rawS" })
  local rt = route({ { kind = "blade", a = a, b = b, result = r1 }, { kind = "blade", a = r1, b = s, result = r2 } })
  local runner = run.start(rt, "loose", g.env)
  local _, state = drive(g, runner)
  t.eq(state, "done")
  t.eq(g.log[1], "workshop.combine:2,0@1")
  t.eq(g.log[2], "container.fetch:0@1")
  t.eq(g.log[3], "workshop.combine:2,0@1") -- a = the first step's result (record 3), b = the fetched blade (record 1)
  t.eq(g.blades[3].name, "CAS")
  t.ok(g.blades[1] == nil)
end)

t.case("one_effect_a_tick", function()
  local g = new_game()
  g.add_blade(1, "A")
  g.add_blade(2, "B")
  g.add_blade(3, "C")
  local r1, r2 = result("AB"), result("ABC")
  local rt = route({ { kind = "blade", a = leaf(1, "A"), b = leaf(2, "B"), result = r1 },
    { kind = "blade", a = r1, b = leaf(3, "C"), result = r2 } })
  local runner = run.start(rt, "loose", g.env)
  g.vsync()
  t.eq(runner:tick(g.effect), "running")
  t.eq(#g.log, 1)
  g.vsync()
  t.eq(runner:tick(g.effect), "running")
  t.eq(#g.log, 2)
  g.vsync()
  t.eq(runner:tick(g.effect), "done")
  t.eq(#g.log, 2)
end)

t.case("waits_busy", function()
  local g = new_game({ busy = 3 })
  g.add_blade(1, "A")
  g.add_blade(2, "B")
  g.add_blade(3, "C")
  local r1, r2 = result("AB"), result("ABC")
  local rt = route({ { kind = "blade", a = leaf(1, "A"), b = leaf(2, "B"), result = r1 },
    { kind = "blade", a = r1, b = leaf(3, "C"), result = r2 } })
  local runner = run.start(rt, "loose", g.env)
  local ticks, state = drive(g, runner)
  t.eq(state, "done")
  t.eq(#g.log, 2)
  -- the first combine (tick 1), three vsyncs of busy (the same step again), the second combine, then done
  t.ok(#ticks >= 5, "the runner waited: " .. #ticks .. " ticks")
  t.eq(g.log[2], "workshop.combine:0,2@1")
end)

t.case("busy_gives_up", function()
  local g = new_game({ busy = 0 })
  g.add_blade(1, "A")
  g.add_blade(2, "B")
  local rt = route({ { kind = "blade", a = leaf(1, "A"), b = leaf(2, "B"), result = result("AB") } })
  local runner = run.start(rt, "loose", g.env)
  g.busy = 1e9
  local saved = run.look.busy_ticks
  run.look.busy_ticks = 5
  local _, state, why = drive(g, runner, 20)
  run.look.busy_ticks = saved
  t.eq(state, "stopped")
  t.eq(why, "busy")
  t.eq(#g.log, 0)
end)

t.case("stops_on_refusal", function()
  local g = new_game({ refuse = "no_combine" })
  g.add_blade(1, "A")
  g.add_blade(2, "B")
  g.add_blade(3, "C")
  local r1, r2 = result("AB"), result("ABC")
  local rt = route({ { kind = "blade", a = leaf(1, "A"), b = leaf(2, "B"), result = r1 },
    { kind = "blade", a = r1, b = leaf(3, "C"), result = r2 } })
  local runner = run.start(rt, "loose", g.env)
  local _, state, why = drive(g, runner)
  t.eq(state, "stopped")
  t.eq(why, "no_combine")
  t.eq(#g.log, 0)
  t.eq(g.blades[1].name .. g.blades[2].name .. g.blades[3].name, "ABC") -- nothing changed
  -- and it stays stopped: nothing runs after
  g.spec.refuse = nil
  g.vsync()
  t.eq(runner:tick(g.effect), "stopped")
  t.eq(#g.log, 0)
end)

t.case("stops_when_the_bag_changed", function()
  local g = new_game()
  g.add_blade(1, "A")
  g.add_blade(2, "Other") -- not the B the route was made with
  local rt = route({ { kind = "blade", a = leaf(1, "A"), b = leaf(2, "B"), result = result("AB") } })
  local runner = run.start(rt, "loose", g.env)
  local _, state, why = drive(g, runner)
  t.eq(state, "stopped")
  t.eq(why, "changed")
  t.eq(#g.log, 0)
  t.eq(g.blades[1].name .. g.blades[2].name, "AOther")
end)

t.case("stops_half_way_and_keeps_the_steps", function()
  -- the third blade is swapped for another of the same record before the second step: the check of the effect would
  -- pass (a blade is there), the runner's own look at the bag does not
  local g = new_game()
  g.add_blade(1, "A")
  g.add_blade(2, "B")
  g.add_blade(3, "C")
  local r1, r2 = result("AB"), result("ABC")
  local rt = route({ { kind = "blade", a = leaf(1, "A"), b = leaf(2, "B"), result = r1 },
    { kind = "blade", a = r1, b = leaf(3, "C"), result = r2 } })
  local runner = run.start(rt, "loose", g.env)
  g.vsync()
  runner:tick(g.effect) -- the first step
  g.blades[3].name = "Impostor"
  g.vsync()
  local state, why = runner:tick(g.effect)
  t.eq(state, "stopped")
  t.eq(why, "changed")
  t.eq(#g.log, 1)
  t.eq(g.blades[1].name, "AB") -- the first step stands as the original leaves it
  t.eq(g.blades[3].name, "Impostor") -- the second changed nothing
end)

t.case("stops_when_the_first_result_is_not_there", function()
  local g = new_game()
  g.add_blade(1, "A")
  g.add_blade(2, "B")
  g.add_blade(3, "C")
  local r1, r2 = result("AB"), result("ABC")
  local rt = route({ { kind = "blade", a = leaf(1, "A"), b = leaf(2, "B"), result = r1 },
    { kind = "blade", a = r1, b = leaf(3, "C"), result = r2 } })
  local runner = run.start(rt, "loose", g.env)
  g.vsync()
  runner:tick(g.effect)
  g.blades[1].name = "Else" -- not what step 1 made
  g.vsync()
  local _, why = runner:tick(g.effect)
  t.eq(why, "changed")
  t.eq(#g.log, 1)
end)

t.case("preflight_counts_returned_parts", function()
  -- a stored weapon's blade is fetched through the weapon: the weapon brings its grip, the bag's grips are full
  local g = new_game({ counts = { grips = 16 }, used = { grips = 16 } })
  g.add_blade(1, "A")
  g.add_store(1, "S", { weapon = 2 })
  g.vsync()
  local s = leaf(1, "S", { storage = true, raw = "rawS", weapon = 2 })
  local rt = route({ { kind = "blade", a = leaf(1, "A"), b = s, result = result("AS") } })
  local ok, reason, kind = run.preflight(g.env, rt, "loose")
  t.ok(ok == nil)
  t.eq(reason, "grips")
  t.eq(kind, "room")
  -- one slot free: it fits
  g.spec.used = { grips = 15 }
  g.vsync()
  t.ok(run.preflight(g.env, rt, "loose") == true)
end)

t.case("preflight_stored_weapon", function()
  local g = new_game({ counts = { weapons = 8 }, used = { weapons = 8 } })
  g.add_blade(1, "A")
  g.add_store(1, "S", { weapon = 1 })
  g.vsync()
  local s = leaf(1, "S", { storage = true, raw = "rawS", weapon = 1 })
  local rt = route({ { kind = "blade", a = leaf(1, "A"), b = s, result = result("AS") } })
  local ok, reason = run.preflight(g.env, rt, "loose")
  t.ok(ok == nil)
  t.eq(reason, "weapons")
  -- a plain stored blade needs a blade slot only
  g.add_store(2, "P")
  g.vsync()
  local p = leaf(2, "P", { storage = true, raw = "rawP" })
  local rt2 = route({ { kind = "blade", a = leaf(1, "A"), b = p, result = result("AP") } })
  t.ok(run.preflight(g.env, rt2, "loose") == true)
  g.counts = { blades = 16 }
  g.spec.used = { blades = 16 }
  g.vsync()
  local _, why = run.preflight(g.env, rt2, "loose")
  t.eq(why, "blades")
end)

t.case("preflight_materials_and_items", function()
  local g = new_game({ materials = { "Iron" } })
  g.add_blade(1, "A")
  g.add_blade(2, "B", {})
  g.blades[2].material = "Bronze"
  g.vsync()
  local b = leaf(2, "B", { material = "Bronze" })
  local rt = route({ { kind = "blade", a = leaf(1, "A"), b = b, result = result("AB") } })
  local ok, reason, kind = run.preflight(g.env, rt, "loose")
  t.ok(ok == nil)
  t.eq(reason, "Bronze")
  t.eq(kind, "material")
  g.materials = { "Iron", "Bronze" }
  t.ok(run.preflight(g.env, rt, "loose") == true)
  -- an item that is gone
  g.blades[2] = nil
  g.vsync()
  local _, name, k = run.preflight(g.env, rt, "loose")
  t.eq(name, "B")
  t.eq(k, "missing")
  -- not at a workshop
  g.env.workshop = function() return nil end
  local _, w, kw = run.preflight(g.env, rt, "loose")
  t.eq(kw, "workshop")
end)

local function worn_route(g)
  g.add_blade(1, "A")
  g.add_blade(2, "B")
  g.add_grip(1, "Grip")
  g.add_gem(1)
  g.add_gem(2)
  g.add_weapon(1, 1, 1, { g.gems[1], g.gems[2] }, true)
  g.vsync()
  return route({ { kind = "blade", a = leaf(1, "A", { weapon = 1, equipped = true }), b = leaf(2, "B"), result = result("AB") } })
end

t.case("after_options", function()
  local g = new_game()
  g.add_blade(1, "A")
  g.add_blade(2, "B")
  g.vsync()
  local plain = route({ { kind = "blade", a = leaf(1, "A"), b = leaf(2, "B"), result = result("AB") } })
  t.ok(run.after_options(g.env, plain) == nil, "nothing assembled or equipped: no line")
  local g2 = new_game()
  local rt = worn_route(g2)
  local o = run.after_options(g2.env, rt)
  t.ok(o and o.reassemble == true)
  local g3 = new_game({ nofit = { [1] = true } })
  local rt3 = worn_route(g3)
  local o3 = run.after_options(g3.env, rt3)
  t.ok(o3 and o3.reassemble == false and o3.reason == "no_fit")
end)

t.case("reassemble_and_equip", function()
  local g = new_game({ busy = 2 })
  local rt = worn_route(g)
  local runner = run.start(rt, "reassemble", g.env)
  local _, state = drive(g, runner)
  t.eq(state, "done")
  t.eq(g.log[1], "workshop.combine:0,1@1")
  -- the old grip (record 1) and gems (records 1 and 2) packed one a byte
  t.eq(g.log[2], "workshop.assemble:0;gems=" .. (1 | (2 << 8)))
  t.eq(g.log[3], "equip.weapon:0")
  t.eq(#g.log, 3)
  t.ok(g.weapons[1].equipped)
  t.eq(g.blades[1].name, "AB")
end)

t.case("leave_loose", function()
  local g = new_game()
  local rt = worn_route(g)
  local runner = run.start(rt, "loose", g.env)
  local _, state = drive(g, runner)
  t.eq(state, "done")
  t.eq(#g.log, 1)
  t.ok(g.weapons[1] == nil)
end)

t.case("reassemble_not_fitting_leaves_loose", function()
  local g = new_game({ nofit = { [1] = true } })
  local rt = worn_route(g)
  local runner = run.start(rt, "reassemble", g.env)
  local _, state, note = drive(g, runner)
  t.eq(state, "done")
  t.eq(note, "no_fit")
  t.eq(#g.log, 1)
end)

t.case("stored_weapon_reassembles", function()
  -- the stored weapon's blade is fetched through the weapon; its grip fits, so the route ends with it assembled again
  local g = new_game()
  g.add_blade(1, "A")
  g.add_store(1, "S", { weapon = 1 })
  g.weapon_store = { { blade = "S", grip = "SGrip" } }
  g.vsync()
  local s = leaf(1, "S", { storage = true, raw = "rawS", weapon = 1 })
  local rt = route({ { kind = "blade", a = leaf(1, "A"), b = s, result = result("AS") } })
  local runner = run.start(rt, "reassemble", g.env)
  local _, state = drive(g, runner)
  t.eq(state, "done")
  t.eq(g.log[1], "container.fetch:0@0")
  t.eq(g.log[2], "workshop.combine:0,1@1")
  t.eq(g.log[3]:sub(1, 18), "workshop.assemble:")
  t.eq(#g.log, 3)
end)

t.case("reassemble_prefers_the_worn_weapons_grip", function()
  -- two weapons taken apart, the loose one's blade first in the route: the worn one's grip is still the one used
  local g = new_game()
  g.add_blade(1, "A")
  g.add_blade(2, "B")
  g.add_grip(1, "LooseGrip")
  g.add_grip(2, "WornGrip")
  g.add_weapon(1, 1, 1, {}, false)
  g.add_weapon(2, 2, 2, {}, true)
  g.vsync()
  local rt = route({ { kind = "blade", a = leaf(1, "A", { weapon = 1 }), b = leaf(2, "B", { weapon = 2, equipped = true }),
    result = result("AB") } })
  local runner = run.start(rt, "reassemble", g.env)
  local _, state = drive(g, runner)
  t.eq(state, "done")
  t.eq(g.log[2]:sub(1, 20), "workshop.assemble:0;")
  t.eq(g.weapons[1].grip, 2)
  t.eq(g.log[3], "equip.weapon:0")
end)

t.case("cancel_runs_nothing_more", function()
  local g = new_game()
  g.add_blade(1, "A")
  g.add_blade(2, "B")
  g.add_blade(3, "C")
  local r1, r2 = result("AB"), result("ABC")
  local rt = route({ { kind = "blade", a = leaf(1, "A"), b = leaf(2, "B"), result = r1 },
    { kind = "blade", a = r1, b = leaf(3, "C"), result = r2 } })
  local runner = run.start(rt, "loose", g.env)
  g.vsync()
  runner:tick(g.effect)
  runner:cancel()
  g.vsync()
  t.eq(runner:tick(g.effect), "stopped")
  t.eq(#g.log, 1)
end)

t.case("after_pick_is_remembered", function()
  local id = "plugin:rood.crafting/after"
  rood.settings.reset(id)
  t.eq(run.get_after(), "reassemble")
  run.set_after("loose")
  t.eq(run.get_after(), "loose")
  run.set_after("nonsense")
  t.eq(run.get_after(), "loose")
  rood.settings.reset(id)
  t.eq(run.get_after(), "reassemble")
end)

t.case("preflight_counts_the_stored_weapons_gems", function()
  local g = new_game({ counts = { gems = 48 }, used = { gems = 47 } })
  g.add_blade(1, "A")
  g.add_store(1, "S", { weapon = 1 })
  g.vsync()
  local function rt(n)
    local s = leaf(1, "S", { storage = true, raw = "rawS", weapon = 1, stored_gems = n })
    return route({ { kind = "blade", a = leaf(1, "A"), b = s, result = result("AS") } })
  end
  local ok, why, kind = run.preflight(g.env, rt(2), "loose")
  t.ok(ok == nil)
  t.eq(why, "gems")
  t.eq(kind, "room")
  t.ok(run.preflight(g.env, rt(1), "loose") == true)
end)

local function stored_weapon_leaf(extra)
  return leaf(1, "S", { storage = true, raw = "rawS", weapon = 1, grip = { gem_slots = 2 }, stored_gems = 1 }), extra
end

t.case("after_options_gems", function()
  -- two gems on a grip with one slot cannot go back
  local g = new_game()
  g.add_blade(1, "A")
  g.add_blade(2, "B")
  g.add_grip(1, "Grip", { gem_slots = 1 })
  g.add_gem(1)
  g.add_gem(2)
  g.add_weapon(1, 1, 1, { g.gems[1], g.gems[2] }, true)
  g.vsync()
  local rt = route({ { kind = "blade", a = leaf(1, "A", { weapon = 1, equipped = true }), b = leaf(2, "B"),
    result = result("AB") } })
  local o = run.after_options(g.env, rt)
  t.ok(o and o.reassemble == false)
  t.eq(o.reason, "gems")
end)

t.case("after_options_stored_weapon", function()
  local g = new_game()
  g.add_blade(1, "A")
  g.add_store(1, "S", { weapon = 1 })
  g.vsync()
  local s = stored_weapon_leaf()
  local rt = route({ { kind = "blade", a = leaf(1, "A"), b = s, result = result("AS") } })
  local o = run.after_options(g.env, rt)
  t.ok(o and o.reassemble == true, "the stored weapon's own grip fits")
  s.grip.fits = false
  o = run.after_options(g.env, rt)
  t.ok(o and o.reassemble == false and o.reason == "no_fit", "the stored weapon's grip is known not to fit")
  s.grip.fits, s.grip.gem_slots, s.stored_gems = nil, 1, 2
  o = run.after_options(g.env, rt)
  t.ok(o and o.reassemble == false and o.reason == "gems")
end)

t.case("after_options_mixed", function()
  -- a bag weapon that cannot take its grip back and a stored one that can: Reassemble is on; both known no-fit: off
  local g = new_game({ nofit = { [1] = true } })
  g.add_blade(1, "A")
  g.add_grip(1, "Grip")
  g.add_weapon(1, 1, 1, {}, false)
  g.add_store(1, "S", { weapon = 1 })
  g.vsync()
  local s = stored_weapon_leaf()
  local rt = route({ { kind = "blade", a = leaf(1, "A", { weapon = 1 }), b = s, result = result("AS") } })
  local o = run.after_options(g.env, rt)
  t.ok(o and o.reassemble == true)
  s.grip.fits = false
  o = run.after_options(g.env, rt)
  t.ok(o and o.reassemble == false and o.reason == "no_fit")
  -- and the other way: the bag weapon fits, the stored one does not
  g.spec.nofit = nil
  o = run.after_options(g.env, rt)
  t.ok(o and o.reassemble == true)
end)

t.case("reassemble_stops_when_the_grip_or_a_gem_is_gone", function()
  local function setup()
    local g = new_game()
    local rt = worn_route(g)
    local runner = run.start(rt, "reassemble", g.env)
    g.vsync()
    runner:tick(g.effect) -- the combine
    return g, runner
  end
  -- the grip is back in a weapon
  local g, runner = setup()
  g.grips[1].weapon = 5
  g.vsync()
  local state, why = runner:tick(g.effect)
  t.eq(state, "stopped")
  t.eq(why, "changed")
  t.eq(#g.log, 1)
  -- a gem is set in another weapon
  g, runner = setup()
  g.gems[2].weapon = 5
  g.vsync()
  state, why = runner:tick(g.effect)
  t.eq(state, "stopped")
  t.eq(why, "changed")
  t.eq(#g.log, 1)
  -- the new blade is not what the route made
  g, runner = setup()
  g.blades[1].name = "Else"
  g.vsync()
  state, why = runner:tick(g.effect)
  t.eq(why, "changed")
  t.eq(#g.log, 1)
end)

t.case("full_bag_sends_to_storage", function()
  -- the bag's blades are full: the fetch the route needs first sends a blade the route does not use (the highest record)
  -- to storage, then fetches, then combines
  local g = new_game({ counts = { blades = 3 }, store_cap = 10 })
  g.add_blade(1, "A")
  g.add_blade(2, "X")
  g.add_blade(3, "Y")
  g.add_store(1, "S")
  g.vsync()
  local s = leaf(1, "S", { storage = true, raw = "rawS" })
  local rt = route({ { kind = "blade", a = leaf(1, "A"), b = s, result = result("AS") } })
  t.ok(run.preflight(g.env, rt, "loose") == true)
  local runner = run.start(rt, "loose", g.env)
  local _, state = drive(g, runner)
  t.eq(state, "done")
  t.eq(g.log[1], "container.store_bag_item:2@1") -- Y (record 3) to storage
  t.eq(g.log[2], "container.fetch:0@1")
  t.eq(g.log[3], "workshop.combine:0,2@1")
  t.eq(g.blades[1].name, "AS")
  t.eq(g.blades[2].name, "X")
  t.eq(runner.stored, 1)
end)

t.case("full_bag_and_storage_stop", function()
  local g = new_game({ counts = { blades = 2 }, store_cap = 1 })
  g.add_blade(1, "A")
  g.add_blade(2, "X")
  g.add_store(1, "S")
  g.vsync()
  local s = leaf(1, "S", { storage = true, raw = "rawS" })
  local rt = route({ { kind = "blade", a = leaf(1, "A"), b = s, result = result("AS") } })
  local ok, why, kind = run.preflight(g.env, rt, "loose")
  t.ok(ok == nil)
  t.eq(why, "blades")
  t.eq(kind, "storage_full")
  local runner = run.start(rt, "loose", g.env)
  local _, state, reason = drive(g, runner)
  t.eq(state, "stopped")
  t.eq(reason, "storage_full")
  t.eq(#g.log, 0) -- nothing ran
end)

t.case("full_bag_keeps_what_the_route_uses", function()
  -- the only other blade is the route's own second operand: nothing can go, the route stops for room
  local g = new_game({ counts = { blades = 2 }, store_cap = 10 })
  g.add_blade(1, "A")
  g.add_blade(2, "B")
  g.add_store(1, "S")
  g.vsync()
  local s = leaf(1, "S", { storage = true, raw = "rawS" })
  local r1 = result("AB")
  local rt = route({ { kind = "blade", a = leaf(1, "A"), b = s, result = r1 }, { kind = "blade", a = r1, b = leaf(2, "B"),
    result = result("ABS") } })
  local runner = run.start(rt, "loose", g.env)
  local _, state, reason = drive(g, runner)
  t.eq(state, "stopped")
  t.eq(reason, "room")
end)

-- The route runner: pre-flight checks and one effect a tick. The planner's route (plan.lua) names its operands by the
-- record numbers of the moment it was made; the runner never trusts them past that moment. Before the first effect it
-- checks that every item is still there, and each step then finds its operands in the live bag: a combine leaves its
-- result in the first operand's record and clears the second's, a fetch lands in whatever slot the game finds free (told
-- by the bag before and after), a stored part is found in the container by the record it is stored as.
--
-- The game's queries answer once a vsync, so what an effect did is read at the start of the next tick, not after it.
--
--   run.preflight(env, route, after) -> true | nil, reason, kind   kind: "workshop" | "material" | "missing" | "room"
--                                                                       | "storage_full"
--   run.start(route, after, env?)    -> runner
--   runner:tick(effect?)             -> "running" | "done" | "stopped", reason?   (one effect a call; waits on "busy")
--   run.after_options(env, route)    -> nil | {reassemble = bool, reason = string?}
--
-- A full bag does not stop a route: before a fetch (or Reassemble) the bag lacks room for, the runner sends something of
-- the route's own category it does not use to storage (container.store_bag_item, as rood.storage's Send to storage does):
-- a loose part first, the highest record first, then a whole weapon or shield not worn. The route stops only when the
-- storage is full too ("storage_full"), or nothing the route leaves alone can go ("room"). A combine never needs room (its
-- result takes the first operand's record, the second's is cleared).
--
-- env (injected, so the tests can stub it; run.live_env() is the game's):
--   env.inventory() -> rood.game.inventory()   env.weapons(), env.shields(), env.armour(), env.storage(), env.workshop()
--   env.grip_fits(grip, blade) -> rood.game.grip_fits
--   env.storage_counts() -> rood.game.storage_counts() (nil: no container; the env may lack it: no overflow)
-- effect: rood.game.effect (check and run).
local M = {}

-- Tunables (data, not constants in the code).
M.look = {
  busy_ticks = 900,   -- ticks a step waits for a model reload before the route stops (a reload takes a few frames)
}

M.setting = "after"
M.options = { "reassemble", "loose" }

local CATEGORY = { blade = 1, shield = 3, armor = 4 } -- the effects' (and the container's) category of each kind
local COUNT = { [0] = "weapons", "blades", "grips", "shields", "armor", "gems", "misc" }

local function look(name) return M.look[name] end

-- ---- the setting ----------------------------------------------------------------------------------------------------

-- Define the remembered After pick (call from the plugin's main).
function M.define()
  return rood.settings.define(M.setting, {
    type = "enum", options = M.options, default = "reassemble", label = "After",
    help = "What a route that takes apart a weapon does with its grip and gems",
  })
end

function M.get_after()
  local ok, v = pcall(rood.settings.get, "plugin:rood.crafting/" .. M.setting)
  if ok and (v == "reassemble" or v == "loose") then return v end
  return "reassemble"
end

function M.set_after(v)
  if v ~= "reassemble" and v ~= "loose" then return end
  pcall(rood.settings.set, "plugin:rood.crafting/" .. M.setting, v)
end

-- ---- the live environment -------------------------------------------------------------------------------------------

function M.live_env()
  return {
    inventory = function() return rood.game.inventory() end,
    weapons = function() return rood.game.weapons() end,
    shields = function() return rood.game.shields() end,
    armour = function() return rood.game.armour() end,
    storage = function() return rood.game.storage() end,
    workshop = function() return rood.game.workshop() end,
    grip_fits = function(grip, blade) return rood.game.grip_fits(grip, blade) end,
    storage_counts = function() return rood.game.storage_counts() end,
  }
end

-- ---- reading the bag --------------------------------------------------------------------------------------------------

-- The bag's parts of a kind, by record.
local function bag_parts(env, kind)
  local list
  if kind == "blade" then
    local inv = env.inventory()
    list = inv and inv.blades
  elseif kind == "shield" then
    list = env.shields()
  elseif kind == "armor" then
    list = env.armour()
  end
  local by = {}
  for _, p in ipairs(list or {}) do by[p.record] = p end
  return by
end

local function records_of(list)
  local set = {}
  for _, p in ipairs(list or {}) do set[p.record] = true end
  return set
end

local function new_records(before, list)
  local out = {}
  for _, p in ipairs(list or {}) do
    if not before[p.record] then out[#out + 1] = p end
  end
  return out
end

local function same_part(leaf, part)
  return part ~= nil and part.name == leaf.name and part.material == leaf.material
end

-- The route's leaves in the order its steps use them, each with where it stands: {item, step, side}.
local function leaves_of(route)
  local out, seen = {}, {}
  for i, st in ipairs(route.steps) do
    for _, side in ipairs({ "a", "b" }) do
      local op = st[side]
      if not op.predicted and not seen[op] then
        seen[op] = true
        out[#out + 1] = op
      end
    end
  end
  return out
end

-- The weapon a bag blade is part of: {grip = part, gems = {part...}, equipped = bool}, or nil.
local function weapon_of(env, blade)
  if not blade or not blade.weapon or blade.weapon == 0 then return nil end
  for _, w in ipairs(env.weapons() or {}) do
    if w.record == blade.weapon then
      local gems = {}
      for _, g in ipairs(w.gems or {}) do gems[#gems + 1] = g end
      return { grip = w.grip, gems = gems, equipped = w.equipped and true or false }
    end
  end
  return nil
end

-- ---- pre-flight -------------------------------------------------------------------------------------------------------

local function counts_of(env)
  local inv = env.inventory() or {}
  local out = {}
  for i = 0, 6 do
    local c = inv.counts and inv.counts[COUNT[i]]
    out[COUNT[i]] = c and { count = c.count, capacity = c.capacity } or { count = 0, capacity = math.huge }
  end
  return out
end

local function material_names(env)
  local w = env.workshop()
  if not w then return nil end
  local set = {}
  for _, m in ipairs(w.materials or {}) do set[m] = true end
  return set
end

-- Whether an operand's material is one the workshop works.
local function worked(materials, item)
  return item.material == nil or materials[item.material] == true
end

local function stored_matches(env, leaf)
  local n = 0
  local cat = CATEGORY[leaf.kind]
  for _, p in ipairs(env.storage() or {}) do
    if p.category == cat and (leaf.raw == nil or p.raw == leaf.raw) and p.name == leaf.name
      and p.material == leaf.material and (p.weapon ~= nil and p.weapon ~= 0) == (leaf.weapon ~= nil and leaf.weapon ~= 0) then
      n = n + 1
    end
  end
  return n
end

-- What a fetch of a stored leaf brings into the bag, per bag category (a stored weapon: itself, its blade, its grip, its
-- gems; a shield: itself and its gems).
local function brings(leaf)
  if leaf.weapon ~= nil and leaf.weapon ~= 0 then
    return { weapons = 1, blades = 1, grips = 1, gems = leaf.stored_gems or 0 }
  end
  if leaf.kind == "shield" then return { shields = 1, gems = leaf.stored_gems or 0 } end
  return { [COUNT[CATEGORY[leaf.kind]]] = 1 }
end

-- The bag's room per category, step by step, as the route's effects will use it: a fetch adds what it brings, a combine
-- clears the second record and takes the first's weapon apart, Reassemble takes a free weapon slot. What does not fit
-- goes to storage while the container has room in that category (env.storage_counts; the runner picks what goes). Returns
-- the category that runs out and whether the storage is full too, or nil.
local function room(env, route, assembles)
  local c = counts_of(env)
  local store = env.storage_counts and env.storage_counts()
  local function add(name, n)
    c[name].count = c[name].count + n
    if c[name].count <= c[name].capacity then return nil end
    local sc = store and store[name]
    if sc and sc.count + (c[name].count - c[name].capacity) <= sc.capacity then -- (the overflow sent to storage)
      sc.count = sc.count + c[name].count - c[name].capacity
      c[name].count = c[name].capacity
      return nil
    end
    return name, store ~= nil and sc ~= nil
  end
  local fetched = {}
  local function fetch(leaf)
    if leaf.storage then
      if leaf.weapon ~= nil and leaf.weapon ~= 0 then
        if fetched[leaf.weapon] then return nil end
        fetched[leaf.weapon] = true
      end
      for _, name in ipairs({ "weapons", "blades", "grips", "shields", "armor", "gems" }) do
        local n = brings(leaf)[name]
        if n and n > 0 then
          local full, both = add(name, n)
          if full then return full, both end
        end
      end
      -- (the container's record leaves it only after: what makes room goes first)
      local sc = store and store[COUNT[leaf.weapon ~= nil and leaf.weapon ~= 0 and 0 or CATEGORY[leaf.kind]]]
      if sc then sc.count = sc.count - 1 end
    end
  end
  local dismantled = {}
  for _, st in ipairs(route.steps) do
    for _, side in ipairs({ "a", "b" }) do
      local op = st[side]
      if not op.predicted then
        local full, both = fetch(op)
        if full then return full, both end
        if op.kind == "blade" and ((op.weapon ~= nil and op.weapon ~= 0) or op.equipped) then
          local key = op.storage and ("s" .. tostring(op.weapon)) or ("b" .. tostring(op.weapon))
          if not dismantled[key] then
            dismantled[key] = true
            add("weapons", -1)
          end
        end
      end
    end
    add(COUNT[CATEGORY[st.kind]], -1)
  end
  if assembles then
    local full, both = add("weapons", 1)
    if full then return full, both end
  end
  return nil
end

function M.preflight(env, route, after)
  local materials = material_names(env)
  if not materials then return nil, "not_workshop", "workshop" end
  for _, st in ipairs(route.steps) do
    for _, side in ipairs({ "a", "b" }) do
      local op = st[side]
      if not worked(materials, op) then return nil, op.material, "material" end
    end
  end
  -- every item is still there (a stored one as many times as the route uses it)
  local need = {}
  local bag = {}
  for _, leaf in ipairs(leaves_of(route)) do
    if leaf.storage then
      local key = tostring(leaf.kind) .. "|" .. tostring(leaf.raw) .. "|" .. leaf.name .. "|" .. tostring(leaf.material)
      need[key] = need[key] or { leaf = leaf, n = 0 }
      need[key].n = need[key].n + 1
    else
      bag[leaf.kind] = bag[leaf.kind] or bag_parts(env, leaf.kind)
      if not same_part(leaf, bag[leaf.kind][leaf.record]) then return nil, leaf.name, "missing" end
    end
  end
  for _, e in pairs(need) do
    if stored_matches(env, e.leaf) < e.n then return nil, e.leaf.name, "missing" end
  end
  local opts = after == "reassemble" and M.after_options(env, route)
  local full, both = room(env, route, opts and opts.reassemble)
  if full then return nil, full, both and "storage_full" or "room" end
  return true
end

-- ---- the After pick ---------------------------------------------------------------------------------------------------

-- The weapons the route takes apart: {grip, gems, equipped} for a bag blade that is part of one (read now). A stored
-- weapon's grip and gems are in the container's record of the blade (`grip`, `stored_gems`): {grip = {raw, gem_slots},
-- gems = n}.
local function dismantled_of(env, route)
  local out = {}
  local by = bag_parts(env, "blade")
  for _, leaf in ipairs(leaves_of(route)) do
    if leaf.kind == "blade" then
      if leaf.storage then
        if leaf.weapon ~= nil and leaf.weapon ~= 0 then
          out[#out + 1] = { grip = leaf.grip, gems = leaf.stored_gems or 0, equipped = false, stored = true }
        end
      else
        local w = weapon_of(env, by[leaf.record] or leaf)
        if w then out[#out + 1] = w end
      end
    end
  end
  return out
end

-- Whether a weapon's own grip and gems go back on the new blade: the grip fits it, and its gems fit the grip (the game's
-- own gems_ok rule, minus the "set in another weapon" test: they are being taken out of this one). Nil, or why not.
local function fits(env, w, result)
  if not w.grip or env.grip_fits(w.grip, result) ~= true then return "no_fit" end
  local n = type(w.gems) == "table" and #w.gems or w.gems
  if n > (w.grip.gem_slots or 0) then return "gems" end
  if type(w.gems) == "table" then
    local seen = {}
    for _, g in ipairs(w.gems) do
      if seen[g.record] then return "gems" end
      seen[g.record] = true
    end
  end
  return nil
end

function M.after_options(env, route)
  local last = route.steps[#route.steps]
  if not last or last.kind ~= "blade" then return nil end
  local list = dismantled_of(env, route)
  if #list == 0 then return nil end
  local reason
  for _, w in ipairs(list) do
    local why = fits(env, w, last.result)
    if not why then return { reassemble = true } end
    if reason ~= "no_fit" then reason = why end -- (a grip that does not fit is the more telling reason)
  end
  return { reassemble = false, reason = reason }
end

-- ---- running ----------------------------------------------------------------------------------------------------------

local Runner = {}
Runner.__index = Runner

function M.start(route, after, env)
  return setmetatable({
    route = route, after = after or "reassemble", env = env or M.live_env(),
    state = "running", rec = {}, i = 1, waited = 0, removed = {}, dismantled = {}, started = false,
  }, Runner)
end

function Runner:stop(reason, detail)
  self.state, self.reason, self.detail = "stopped", reason, detail
  return "stopped", reason
end

-- The first tick: everything the route stands on is checked against the live game, and the weapons it takes apart are
-- read now (a combine takes them apart).
function Runner:begin()
  local env = self.env
  self.started = true
  for _, leaf in ipairs(leaves_of(self.route)) do
    if leaf.storage then
      if stored_matches(env, leaf) == 0 then return "changed", leaf.name end
    else
      local parts = bag_parts(env, leaf.kind)
      local part = parts[leaf.record]
      if not same_part(leaf, part) then return "changed", leaf.name end
      self.rec[leaf] = leaf.record
      if leaf.kind == "blade" then
        local w = weapon_of(env, part)
        if w then self.dismantled[#self.dismantled + 1] = w end
      end
    end
  end
  return nil
end

-- The container's part for a stored leaf: the one at its (shifted) position when it is the same record, else any that is.
function Runner:find_stored(leaf)
  local cat = CATEGORY[leaf.kind]
  local shift = 0
  for _, p in ipairs(self.removed[cat] or {}) do
    if p < leaf.record then shift = shift + 1 end
  end
  local expect = leaf.record - shift
  local lockedleaf = leaf.weapon ~= nil and leaf.weapon ~= 0
  local found
  for _, p in ipairs(self.env.storage() or {}) do
    if p.category == cat and p.name == leaf.name and p.material == leaf.material
      and (leaf.raw == nil or p.raw == leaf.raw) and (p.weapon ~= nil and p.weapon ~= 0) == lockedleaf then
      if p.record == expect then return p end
      found = found or p
    end
  end
  return found
end

-- ---- room in the bag ---------------------------------------------------------------------------------------------------

-- The bag records the route stands on now: its operands and results (self.rec), the weapons and shields holding them, and
-- the grips and gems Reassemble puts back.
function Runner:protected()
  local env = self.env
  local keep = { blades = {}, shields = {}, armor = {}, grips = {}, gems = {}, weapons = {} }
  local name = { blade = "blades", shield = "shields", armor = "armor" }
  for op, r in pairs(self.rec) do
    if name[op.kind] then keep[name[op.kind]][r] = true end
  end
  for _, w in ipairs(self.dismantled) do
    if w.grip and w.grip.record then keep.grips[w.grip.record] = true end
    for _, g in ipairs(type(w.gems) == "table" and w.gems or {}) do keep.gems[g.record] = true end
  end
  if self.asm and self.asm.weapon then keep.weapons[self.asm.weapon] = true end
  for _, w in ipairs(env.weapons() or {}) do
    if w.blade and keep.blades[w.blade.record] then keep.weapons[w.record] = true end
  end
  for _, sh in ipairs(env.shields() or {}) do
    if keep.shields[sh.record] then
      for _, g in ipairs(sh.gems or {}) do keep.gems[g.record] = true end
    end
  end
  return keep
end

local function loose(p) return (p.weapon == nil or p.weapon == 0) and (p.shield == nil or p.shield == 0) end

-- What could go to storage to free a record of a bag category: {category, slot} for container.store_bag_item, the loose
-- parts first (the highest record first), then whole weapons or shields not worn (each takes its parts along).
function Runner:candidates(cat, keep)
  local env, out = self.env, {}
  local inv = env.inventory() or {}
  local function add(category, list, free)
    local sorted = {}
    for _, p in ipairs(list or {}) do
      if free(p) then sorted[#sorted + 1] = p end
    end
    table.sort(sorted, function(x, y) return x.record > y.record end)
    for _, p in ipairs(sorted) do out[#out + 1] = { category = category, slot = p.record - 1, name = p.name } end
  end
  local function weapon_free(w)
    if w.equipped or keep.weapons[w.record] then return false end
    if w.blade and keep.blades[w.blade.record] then return false end
    if w.grip and keep.grips[w.grip.record] then return false end
    for _, g in ipairs(w.gems or {}) do
      if keep.gems[g.record] then return false end
    end
    return true
  end
  local function shield_free(sh)
    if sh.equipped or keep.shields[sh.record] then return false end
    for _, g in ipairs(sh.gems or {}) do
      if keep.gems[g.record] then return false end
    end
    return true
  end
  local function part_free(set) return function(p) return loose(p) and not p.equipped and not set[p.record] end end
  if cat == "blades" then
    add(1, inv.blades, part_free(keep.blades))
    add(0, env.weapons(), weapon_free)
  elseif cat == "grips" then
    add(2, inv.grips, part_free(keep.grips))
    add(0, env.weapons(), weapon_free)
  elseif cat == "gems" then
    add(5, inv.gems, part_free(keep.gems))
    add(0, env.weapons(), function(w) return #(w.gems or {}) > 0 and weapon_free(w) end)
    add(3, env.shields(), function(sh) return #(sh.gems or {}) > 0 and shield_free(sh) end)
  elseif cat == "weapons" then
    add(0, env.weapons(), weapon_free)
  elseif cat == "shields" then
    add(3, env.shields(), shield_free)
  elseif cat == "armor" then
    add(4, env.armour(), function(p) return not p.equipped and not keep.armor[p.record] end)
  end
  return out
end

-- Before an effect that brings `need` ({category name = records}) into the bag: nil when it fits; else the effect that
-- sends one thing the route leaves alone to storage, or nil and why ("storage_full": the container has no room for it
-- either; "room": nothing can go).
function Runner:make_room(need, effect)
  local counts = counts_of(self.env)
  for _, cat in ipairs({ "weapons", "blades", "grips", "shields", "armor", "gems" }) do
    local n = need[cat]
    if n and n > 0 and counts[cat].count + n > counts[cat].capacity then
      local full = false
      for _, c in ipairs(self:candidates(cat, self:protected())) do
        local args = { category = c.category, slot = c.slot }
        local ok, code = effect.check("container.store_bag_item", args)
        if ok then
          return { name = "container.store_bag_item", args = args, stored = c.name, settle = function() end }
        end
        if code == "full" or code == "no_store" then full = full or code end
      end
      if full == "full" then return nil, "storage_full", cat end
      return nil, "room", cat
    end
  end
  return nil
end

local function pack_gems(gems)
  local n = 0
  for k, g in ipairs(gems) do n = n | (g.record << ((k - 1) * 8)) end
  return n
end

-- The next effect the route needs, or nil when it is whole; or nil, a reason. State moves only when an effect has run
-- (its `settle`), so asking again after a refusal or a busy gives the same answer.
function Runner:next_action(effect)
  local env, steps = self.env, self.route.steps
  while self.i <= #steps do
    local st = steps[self.i]
    for _, side in ipairs({ "a", "b" }) do
      local op = st[side]
      if not self.rec[op] then
        if op.predicted then return nil, "changed", op.name end -- (an earlier step's result that was never made)
        -- a stored operand: fetched now, into the bag, as the game's own Container does
        local part = self:find_stored(op)
        if not part then return nil, "changed", op.name end
        local made, why, cat = self:make_room(brings(part), effect)
        if made then return made end
        if why then return nil, why, cat end
        local locked = part.weapon ~= nil and part.weapon ~= 0
        local cat = locked and 0 or CATEGORY[op.kind]
        local index = (locked and part.weapon or part.record) - 1
        local plan_pos = part.record
        return {
          name = "container.fetch", args = { category = cat, index = index }, step = self.i,
          snap = function(r)
            local snap = { bag = records_of(r:parts(op.kind)) }
            if locked then snap.weapons = records_of(r.env.weapons()) end
            return snap
          end,
          settle = function(r, snap)
            local gained = new_records(snap.bag, r:parts(op.kind))
            if #gained ~= 1 then return "changed", op.name end
            r.rec[op] = gained[1].record
            r.removed[CATEGORY[op.kind]] = r.removed[CATEGORY[op.kind]] or {}
            table.insert(r.removed[CATEGORY[op.kind]], plan_pos)
            if locked then
              local w = new_records(snap.weapons, r.env.weapons())
              if #w == 1 then
                local gems = {}
                for _, g in ipairs(w[1].gems or {}) do gems[#gems + 1] = g end
                r.dismantled[#r.dismantled + 1] = { grip = w[1].grip, gems = gems, equipped = false }
              end
            end
          end,
        }
      end
    end
    local ra, rb = self.rec[st.a], self.rec[st.b]
    local i = self.i
    -- the bag as it is now: both records hold what the route expects (a leaf, or the earlier step's result)
    local parts = bag_parts(env, st.kind)
    if not same_part(st.a, parts[ra]) then return nil, "changed", st.a.name end
    if not same_part(st.b, parts[rb]) then return nil, "changed", st.b.name end
    return {
      name = "workshop.combine", args = { category = CATEGORY[st.kind], a = ra - 1, b = rb - 1 }, step = i,
      settle = function(r)
        r.rec[st.result] = ra -- the result takes the first's record; the second's is clear
        r.i = i + 1
      end,
    }
  end
  -- after the combines: the weapon put together again
  if self.after ~= "reassemble" or self.asm == false then return nil end
  local last = steps[#steps]
  if not last or last.kind ~= "blade" or #self.dismantled == 0 then return nil end
  local blade = self.rec[last.result]
  if not self.asm then
    -- the worn weapon's grip first (it is the one the player re-equips), then the others in the route's order
    for _, worn in ipairs({ true, false }) do
      for _, w in ipairs(self.dismantled) do
        if not self.asm and w.equipped == worn and w.grip and fits(env, w, last.result) == nil then
          self.asm = { grip = w.grip, gems = w.gems, equipped = w.equipped }
        end
      end
    end
    if not self.asm then
      self.asm = false
      self.note = "no_fit" -- the pieces stay in the bag, as the game leaves them
      return nil
    end
  end
  -- the blade, the grip and the gems are what they were when the weapon was taken apart: loose and in their records
  local asm = self.asm
  if not asm.done then
    local pool = { grips = {}, gems = {} }
    local inv = env.inventory() or {}
    for _, g in ipairs(inv.grips or {}) do pool.grips[g.record] = g end
    for _, g in ipairs(inv.gems or {}) do pool.gems[g.record] = g end
    local bl = bag_parts(env, "blade")[blade]
    if not same_part(last.result, bl) then return nil, "changed", last.result.name end
    local grip = pool.grips[asm.grip.record]
    if not grip or grip.name ~= asm.grip.name or (grip.weapon ~= nil and grip.weapon ~= 0) then
      return nil, "changed", asm.grip.name
    end
    for _, g in ipairs(asm.gems) do
      local live = pool.gems[g.record]
      if not live or live.name ~= g.name or (live.weapon ~= nil and live.weapon ~= 0)
        or (live.shield ~= nil and live.shield ~= 0) then
        return nil, "changed", g.name
      end
    end
  end
  if not asm.done then
    local made, why, cat = self:make_room({ weapons = 1 }, effect)
    if made then return made end
    if why then return nil, why, cat end
    return {
      name = "workshop.assemble", args = { blade = blade - 1, grip = asm.grip.record - 1, gems = pack_gems(asm.gems) },
      snap = function(r) return { weapons = records_of(r.env.weapons()) } end,
      settle = function(r, snap)
        asm.done = true
        local w = new_records(snap.weapons, r.env.weapons())
        asm.weapon = w[1] and w[1].record
        if not asm.weapon then return "changed", "weapon" end
      end,
    }
  end
  if asm.equipped and not asm.worn then
    return {
      name = "equip.weapon", args = { record = asm.weapon - 1 },
      settle = function(r) asm.worn = true end,
    }
  end
  return nil
end

-- The bag's parts of a kind, as a list.
function Runner:parts(kind)
  local out = {}
  for _, p in pairs(bag_parts(self.env, kind)) do out[#out + 1] = p end
  return out
end

function Runner:tick(effect)
  if self.state ~= "running" then return self.state, self.reason end
  effect = effect or rood.game.effect
  if not self.started then
    local err, detail = self:begin()
    if err then return self:stop(err, detail) end
  end
  if self.pending then
    local p = self.pending
    self.pending = nil
    local err, detail = p.settle(self, p.snap)
    if err then return self:stop(err, detail) end
  end
  local act, err, detail = self:next_action(effect)
  if err then return self:stop(err, detail) end
  if not act then
    self.state = "done"
    return "done", self.note
  end
  local ok, code = effect.check(act.name, act.args)
  if not ok then
    if code == "busy" then return self:wait() end
    return self:stop(code, act.name)
  end
  local snap = act.snap and act.snap(self)
  ok, code = effect.run(act.name, act.args)
  if not ok then
    if code == "busy" then return self:wait() end
    return self:stop(code, act.name)
  end
  self.waited = 0
  if act.stored then self.stored = (self.stored or 0) + 1 end
  self.pending = { settle = act.settle, snap = snap }
  return "running"
end

-- The screen is going (the menu closed, the plugin reloads): no effect runs after this; what is done stands.
function Runner:cancel()
  if self.state == "running" then self.state, self.reason = "stopped", "cancelled" end
end

function Runner:wait()
  self.waited = self.waited + 1
  if self.waited > look("busy_ticks") then return self:stop("busy") end
  return "running"
end

return M

-- The crafting planner: pure Lua over plain data. Routes of combines, found breadth-first over ordered pairs, each step
-- predicted by the game's own combine (env.combine); no recipe is typed here.
--
--   item:  {kind, record, storage=bool, weapon=n, equipped=bool, name, material, type, value, raw=?, missing=bool}
--   step:  {kind, a=item, b=item, result=item}
--   route: {steps={step...}, result=item, storage=n, cost=n, special=n, leaves={item...}}
--
-- env (injected, so the tests can stub it):
--   env.bag()        -> the bag's blades, shields and armour as items (equipped / assembled ones flagged)
--   env.storage()    -> the container's, as items with storage = true
--   env.templates(target) -> optional: stand-ins for items the player does not own (missing = true), for routes_to
--   env.combine(a, b) -> rood.game.combine's answer (operands: an item, or an earlier result table, recognised by `raw`)
local M = {}

-- Tunables (data, not constants in the code).
M.look = {
  max_steps = 3,   -- longest route, in combines
  keep = 4,        -- nodes kept per (kind, type, material, steps): the alternatives later steps can still combine
  twins = nil,     -- interchangeable items (same name, material and stats) kept per signature: nil derives max_steps + 1,
                   -- the most leaves a route of max_steps combines can use
  diverse = 4,     -- nodes kept beyond `keep` so that every kept node has a kept partner it can combine with
  template_combos = 2, -- material pairs of stand-ins kept per pair of templates
  budget = 20000,  -- combine calls per search; the search stops there and says it was truncated
  template_scan = 1000, -- pair-table slots a stand-in scan reads between two pumps (the scan is thousands of lookups)
  template_pairs = 12,  -- stand-in pairs offered for a target: the ones the player already owns the most of
  any_workshop = false, -- true: results the current workshop would not make still count (a reference view)
  slice = 3000,    -- pairs looked at per job step (a plugin handler has a few ms: see start)
  others = 4,      -- other routes listed under a row
  routes = 8,      -- routes routes_to returns
  restarts = 4,    -- times a job starts over when a step overran the plugin budget (a heap collection landed in it)
}

local function look(opts, name)
  if opts and opts[name] ~= nil then return opts[name] end
  return M.look[name]
end

local function twins_of(opts)
  local n = look(opts, "twins")
  return n or look(opts, "max_steps") + 1
end

-- ---- ordering -------------------------------------------------------------------------------------------------------

-- The search's order: a route with a stand-in is worse than one without, an assembled or equipped item worse than a
-- loose one, then fewest steps, fewest storage items and the lowest summed value used up; the leaf ids make it total.
local function prefer(n1, n2)
  if n1.missing ~= n2.missing then return n1.missing < n2.missing end
  if n1.special ~= n2.special then return (n1.special > 0 and 1 or 0) < (n2.special > 0 and 1 or 0) end
  if n1.steps ~= n2.steps then return n1.steps < n2.steps end
  if n1.storage ~= n2.storage then return n1.storage < n2.storage end
  if n1.cost ~= n2.cost then return n1.cost < n2.cost end
  return n1.sig < n2.sig
end

-- ---- items ----------------------------------------------------------------------------------------------------------

local function key_of(item)
  return (item.type or item.name or "?") .. "/" .. tostring(item.material or "")
end

local function id_of(item)
  return item.kind .. ":" .. (item.storage and "s" or item.missing and "t" or "b") .. tostring(item.record)
end

local function assembled(item)
  return not item.storage and item.weapon ~= nil and item.weapon ~= 0
end

-- A stored blade that is part of a stored weapon: using it fetches the whole weapon.
local function locked(item)
  return item.storage and item.weapon ~= nil and item.weapon ~= 0
end

local function table_sig(t)
  if not t then return "" end
  local keys = {}
  for k in pairs(t) do keys[#keys + 1] = k end
  table.sort(keys)
  local out = {}
  for _, k in ipairs(keys) do out[#out + 1] = k .. "=" .. tostring(t[k]) end
  return table.concat(out, ",")
end

-- Items that stand for one another (twins): the same name, material and stats.
local function signature(item)
  return table.concat({ item.kind, item.name or "", item.material or "", tostring(item.dp), tostring(item.pp),
    tostring(item.dp_max), tostring(item.pp_max), tostring(item.str), tostring(item.int), tostring(item.agl),
    table_sig(item.classes), table_sig(item.affinities) }, "|")
end

local function value_of(item)
  if item.value then return item.value end
  return (item.dp_max or item.dp or 0) + (item.pp_max or item.pp or 0) + (item.str or 0) + (item.int or 0)
    + (item.agl or 0)
end

local function leaf_node(item)
  local id = id_of(item)
  return {
    kind = item.kind, key = key_of(item), item = item, operand = item, steps = 0, ids = { [id] = true },
    leaves = { item }, storage = item.storage and 1 or 0, cost = value_of(item),
    special = (item.equipped or assembled(item) or locked(item)) and 1 or 0, missing = item.missing and 1 or 0, sig = id,
  }
end

-- Interchangeable leaves: keep the best few of each signature.
local function leaves_of(items, twins, st)
  local nodes = {}
  for _, item in ipairs(items) do
    if item.kind == "blade" or item.kind == "shield" or item.kind == "armor" then nodes[#nodes + 1] = leaf_node(item) end
  end
  table.sort(nodes, prefer)
  local per, out = {}, {}
  for _, n in ipairs(nodes) do
    local sig = signature(n.item) .. (n.missing > 0 and "|missing" or "")
    per[sig] = (per[sig] or 0) + 1
    if per[sig] <= twins then out[#out + 1] = n else st.pruned = st.pruned + 1 end
  end
  return out
end

-- ---- the search -----------------------------------------------------------------------------------------------------

local function disjoint(a, b)
  for id in pairs(a.ids) do
    if b.ids[id] then return false end
  end
  return true
end

local function sorted_ids(ids)
  local list = {}
  for id in pairs(ids) do list[#list + 1] = id end
  table.sort(list)
  return table.concat(list, ";")
end

local function item_of(c, a)
  local r = c.result or {}
  return {
    kind = c.kind or a.kind, record = (c.first and c.first.record) or a.item.record, name = r.name,
    material = r.material, type = r.type or r.name, raw = c.raw, combine = c, predicted = true,
    dp = r.dp, pp = r.pp, dp_max = r.dp_max, pp_max = r.pp_max, str = r.str, int = r.int, agl = r.agl,
    classes = r.classes, affinities = r.affinities, category = r.category, value = nil,
    range = r.range, risk = r.risk, damage_type = r.damage_type, types = r.types, -- (display only: the modern card)
  }
end

-- The search walks results by key (type and material) first: the game's recipe decides a result's type and material from
-- its operands' types and materials alone, so one combine per pair of keys (memoised, refusals too) tells every pair of
-- nodes with those keys what they make. A node's own combine (its stats, and the operand a later step needs) runs only
-- when it is wanted: a key pair not yet learned, or a route that reaches the player. A route is checked as it is
-- materialised: the game's answer must give the key the search expected, or the route is dropped.
local function fill(item, new)
  for k, v in pairs(new) do item[k] = v end
end

-- All the nodes of every depth up to max_steps: { all = {nodes}, levels = {[0]=leaves, [1]=..}, calls, truncated }.
local function search(env, items, max_steps, opts, pump, meter)
  local keep, budget, diverse = look(opts, "keep"), look(opts, "budget"), look(opts, "diverse")
  local st = meter
  st.levels, st.all = {}, {}
  st.levels[0] = leaves_of(items, twins_of(opts), st)
  local memo = {}
  st.any = look(opts, "any_workshop")
  for _, n in ipairs(st.levels[0]) do st.all[#st.all + 1] = n end

  local function call(a, b)
    if st.calls >= budget then
      st.truncated = true
      return nil
    end
    st.calls = st.calls + 1
    return env.combine(a, b)
  end

  -- The operand a node stands for: a leaf's item, or the game's combine of its operands' (made on the first ask).
  local function operand(node)
    if node.operand then return node.operand end
    if node.dead then return nil end
    local oa, ob = operand(node.a), operand(node.b)
    if not (oa and ob) then return nil end
    local c = call(oa, ob)
    if not c or (c.allowed == false and not st.any) then
      node.dead = not st.truncated
      return nil
    end
    local item = item_of(c, node.a)
    if key_of(item) ~= node.key then
      st.mismatched = st.mismatched + 1
      node.dead = true
      return nil
    end
    fill(node.item, item)
    node.operand = c
    return c
  end
  -- A whole route's results are real (every node of it materialised), or it is no route.
  function st.ensure(node)
    if node.steps == 0 then return true end
    if not (st.ensure(node.a) and st.ensure(node.b)) then return false end
    return operand(node) ~= nil
  end

  for s = 1, max_steps do
    local buckets, order = {}, {}
    local function insert(node)
      local bk = node.kind .. "/" .. node.key
      local list = buckets[bk]
      if not list then
        list = {}
        buckets[bk] = list
        order[#order + 1] = bk
      end
      for i, old in ipairs(list) do
        if old.sig == node.sig then
          if prefer(node, old) then list[i] = node end
          return
        end
      end
      list[#list + 1] = node
      table.sort(list, prefer)
      if #list > keep then
        -- the best `keep`; then, for a kept node that no other kept node can combine with (they all share one of its
        -- leaves), the best dropped node that can: a later step may need that pair
        local kept, taken = {}, {}
        for i = 1, keep do kept[i], taken[list[i]] = list[i], true end
        local extra = 0
        for i = 1, keep do
          local n = kept[i]
          local free = false
          for _, o in ipairs(kept) do
            if o ~= n and disjoint(n, o) then
              free = true
              break
            end
          end
          if not free and extra < diverse then
            for _, o in ipairs(list) do
              if not taken[o] and disjoint(n, o) then
                kept[#kept + 1], taken[o] = o, true
                extra = extra + 1
                break
              end
            end
          end
        end
        st.pruned = st.pruned + #list - #kept
        for i = 1, #list do list[i] = kept[i] end
      end
    end
    for i = 0, s - 1 do
      for _, a in ipairs(st.levels[i] or {}) do
        for _, b in ipairs(st.levels[s - 1 - i] or {}) do
          if st.truncated then goto done end
          pump()
          if a.kind == b.kind and not a.dead and not b.dead and disjoint(a, b) then
            local tag = a.kind .. "|" .. a.key .. (a.steps == 0 and a.item.storage and "*" or "") .. "|" .. b.key
              .. (b.steps == 0 and b.item.storage and "*" or "")
            local m = memo[tag]
            local first
            if m == nil then
              local oa, ob = operand(a), operand(b)
              local c = oa and ob and call(oa, ob)
              if c and (c.allowed ~= false or st.any) then
                first = c
                local r = c.result or {}
                m = { type = r.type or r.name, material = r.material }
              elseif oa and ob and not st.truncated then
                m = false
              end
              if m ~= nil then memo[tag] = m end
            end
            if m then
              local ids = {}
              for id in pairs(a.ids) do ids[id] = true end
              for id in pairs(b.ids) do ids[id] = true end
              local leaves = {}
              for _, l in ipairs(a.leaves) do leaves[#leaves + 1] = l end
              for _, l in ipairs(b.leaves) do leaves[#leaves + 1] = l end
              local item = { kind = a.kind, record = a.item.record, name = m.type, type = m.type, material = m.material,
                predicted = true }
              local node = {
                kind = a.kind, key = key_of(item), item = item, steps = s, ids = ids, leaves = leaves, a = a, b = b,
                step = { kind = a.kind, a = a.item, b = b.item, result = item },
                storage = a.storage + b.storage, cost = a.cost + b.cost, special = a.special + b.special,
                missing = a.missing + b.missing, sig = sorted_ids(ids),
              }
              if first then
                fill(item, item_of(first, a))
                node.operand = first
              end
              insert(node)
            end
          end
        end
      end
    end
    ::done::
    table.sort(order)
    st.levels[s] = {}
    for _, bk in ipairs(order) do
      for _, n in ipairs(buckets[bk]) do
        st.levels[s][#st.levels[s] + 1] = n
        st.all[#st.all + 1] = n
      end
    end
    if st.truncated then break end
  end
  return st
end

local function flatten(node, steps)
  if node.steps == 0 then return steps end
  flatten(node.a, steps)
  flatten(node.b, steps)
  steps[#steps + 1] = node.step
  return steps
end

-- The stored weapons the route takes apart: using a stored weapon's blade fetches the whole weapon.
local function fetch_weapons(node)
  local out = {}
  for _, l in ipairs(node.leaves) do
    if locked(l) then out[#out + 1] = l.weapon end
  end
  return out
end

local function route_of(node)
  return {
    steps = flatten(node, {}), result = node.item, storage = node.storage, cost = node.cost, special = node.special,
    leaves = node.leaves, missing = node.missing, fetch_weapons = fetch_weapons(node),
  }
end

-- ---- the queries ----------------------------------------------------------------------------------------------------

local function owned(env)
  local items = {}
  for _, it in ipairs(env.bag() or {}) do items[#items + 1] = it end
  for _, it in ipairs(env.storage and env.storage() or {}) do
    if not it.storage then -- (a query's parts are read-only: mark a copy)
      local copy = {}
      for k, v in pairs(it) do copy[k] = v end
      copy.storage = true
      it = copy
    end
    items[#items + 1] = it
  end
  return items
end

-- rows[i] = {key, kind, type, material, best = route, others = {route...}}, in key order; a second value says how the
-- search went ({calls, truncated}).
local function new_meter() return { calls = 0, truncated = false, mismatched = 0, pruned = 0 } end

local function info_of(st)
  return { calls = st.calls, truncated = st.truncated, mismatched = st.mismatched, pruned = st.pruned }
end

local function reachable(env, opts, pump)
  local st = search(env, owned(env), look(opts, "max_steps"), opts, pump, new_meter())
  local by_key, keys = {}, {}
  for _, n in ipairs(st.all) do
    if n.steps > 0 then
      local k = n.kind .. "/" .. n.key
      if not by_key[k] then
        by_key[k] = {}
        keys[#keys + 1] = k
      end
      table.insert(by_key[k], n)
    end
  end
  table.sort(keys)
  local rows = {}
  for _, k in ipairs(keys) do
    local nodes = by_key[k]
    table.sort(nodes, prefer)
    local routes = {}
    for _, n in ipairs(nodes) do
      if #routes > look(opts, "others") then break end
      if st.ensure(n) then routes[#routes + 1] = route_of(n) end
    end
    pump()
    if routes[1] then
      local others = {}
      for i = 2, #routes do others[#others + 1] = routes[i] end
      rows[#rows + 1] = { key = k, kind = nodes[1].kind, type = routes[1].result.type,
        material = routes[1].result.material, best = routes[1], others = others }
    end
  end
  return rows, info_of(st)
end

-- Routes to a target {kind, type, material?}, with stand-ins (env.templates) for what the player does not own:
-- list[i] = {route, ready, total, missing = {item...}}, the most ready first.
local function routes_to(env, target, opts, pump)
  local items = owned(env)
  local meter = new_meter()
  -- what a template source may use: the job's pump, and the search's combine budget (its calls count)
  local ctx = {
    pump = pump, opts = opts, truncated = function() return meter.truncated end,
    call = function(a, b)
      if meter.calls >= look(opts, "budget") then
        meter.truncated = true
        return nil
      end
      meter.calls = meter.calls + 1
      return env.combine(a, b)
    end,
  }
  for _, it in ipairs(env.templates and env.templates(target, ctx) or {}) do
    local copy = {}
    for k, v in pairs(it) do copy[k] = v end
    copy.missing = true
    items[#items + 1] = copy
  end
  local st = search(env, items, look(opts, "max_steps"), opts, pump, meter)
  local hits = {}
  for _, n in ipairs(st.all) do
    local r = n.item
    if n.steps > 0 and n.kind == target.kind and r.type == target.type
      and (target.material == nil or r.material == target.material) then
      hits[#hits + 1] = n
    end
  end
  table.sort(hits, prefer)
  local list = {}
  for _, n in ipairs(hits) do
    pump()
    if #list >= look(opts, "routes") then break end
    if not st.ensure(n) then goto skip end
    local missing = {}
    for _, l in ipairs(n.leaves) do
      if l.missing then missing[#missing + 1] = l end
    end
    list[#list + 1] = { route = route_of(n), ready = #n.leaves - #missing, total = #n.leaves, missing = missing }
    ::skip::
  end
  return list, info_of(st)
end

local function nothing() end

function M.reachable(env, opts) return reachable(env, opts, nothing) end

function M.routes_to(env, target, opts) return routes_to(env, target, opts, nothing) end

-- The same queries as a job, for a plugin handler (a few ms each: rood's plugin budget): `job:step()` does one slice of
-- work (opts.slice pairs) and says whether it is done; the answer is then job.result and job.info (what the sync call
-- returns). A caller steps it from a tick, one or two steps a frame, and shows what it has when it is done.
--   local job = plan.start("reachable", env, opts)  |  plan.start("routes_to", env, target, opts)
function M.start(query, env, a, b)
  local job = { done = false }
  -- (the body leaves its answer on the job itself: a step cut short by the budget just after the coroutine finished would
  -- otherwise lose it, with nothing left to resume)
  local function make()
    local function pump() coroutine.yield() end
    if query == "reachable" then
      return coroutine.create(function()
        job.result, job.info = reachable(env, a, pump)
        job.finished = true
      end)
    elseif query == "routes_to" then
      return coroutine.create(function()
        job.result, job.info = routes_to(env, a, b, pump)
        job.finished = true
      end)
    end
    error("unknown query " .. tostring(query))
  end
  local co = make()
  local opts = query == "reachable" and a or b
  local slice, restarts = look(opts, "slice"), look(opts, "restarts")
  -- the coroutine yields on every unit; a step resumes `slice` of them
  function job:step()
    if self.done then return true end
    if self.finished then
      self.done = true
      return true
    end
    if self.again then -- (a step the plugin budget cut short: the query starts over; its search is deterministic)
      self.again, co = nil, make()
    end
    for _ = 1, slice do
      -- (pcall: the budget's error is raised in the coroutine, or in this frame once the resume has returned)
      local called, ok, result = pcall(coroutine.resume, co)
      if not called then ok, result = false, ok end
      if not ok then
        -- A handler's few milliseconds are wall time: a collection of the Lua heap landing in a step can spend them with a
        -- few thousand instructions run. That kills the coroutine, not the answer: the next step starts the query again.
        if tostring(result):find("budget exceeded", 1, true) and (self.restarts or 0) < restarts then
          self.restarts, self.again = (self.restarts or 0) + 1, true
          return false
        end
        error(result, 0)
      end
      if self.finished then
        self.done = true
        return true
      end
    end
    return false
  end
  return job
end

-- ---- the live environment ---------------------------------------------------------------------------------------------

-- The game's workshop catalog and item names, read once (each call builds a table of thousands of entries: left to the
-- collector a query at a time, they are the heap whose collections spend a handler's milliseconds). nil, nil until loaded.
local catalogs
function M.catalogs()
  if not catalogs then
    local c, n = rood.game.workshop_catalog(), rood.game.item_catalog("names")
    if not (c and n) then return nil, nil end
    catalogs = { c, n }
  end
  return catalogs[1], catalogs[2]
end

-- Where the game's workshop_catalog() keeps each kind's pairs: `pair.<slot>` is the result's row, the slot made of the
-- two operands' template ids (ContentCatalogs.md, "Workshop recipes"); `first` the lowest id, `names` the offset from a
-- row to the item catalog's name. The recipes themselves stay the game's.
M.layout = {
  blade = { width = 96, first = 0, names = 0 },
  shield = { width = 17, first = 0, names = 126 },
  armor = { width = 65, first = 16, names = 126 },
}

local function copy(t, extra)
  local out = {}
  for k, v in pairs(t) do out[k] = v end
  for k, v in pairs(extra or {}) do out[k] = v end
  return out
end

-- Stand-ins for the items a route to `target` {kind, type, material?} may still lack: for every pair of templates the
-- game's pair matrix makes into the target's type, the materials (1..7) of the two that the game's combine, run on
-- the stand-ins, turns into the target's material (any material: the first that works). They are rood.game.template
-- parts with a record number of their own, so two of a kind never count as the same item.
local function templates(target, ctx)
  local lay = M.layout[target.kind]
  local catalog, names = M.catalogs()
  if not (lay and catalog and names) then return {} end
  local id
  local first = lay.first == 0 and 1 or lay.first
  for row = first, lay.first + lay.width - 1 do
    if names[row + lay.names] == target.type then
      id = row
      break
    end
  end
  if not id then return {} end
  local own = {} -- name -> material -> true: what the player carries or stores
  local inv = rood.game.inventory()
  for _, list in ipairs({ inv and inv.blades or {}, rood.game.shields() or {}, rood.game.armour() or {},
    rood.game.storage() or {} }) do
    for _, p in ipairs(list) do
      own[p.name] = own[p.name] or {}
      own[p.name][p.material or ""] = true
    end
  end
  local function owns(row, material)
    local m = own[names[row + lay.names]]
    return m and m[material or ""] and 1 or 0
  end
  local pairs_to = {}
  local scan = look(ctx.opts, "template_scan")
  for slot = 0, lay.width * lay.width - 1 do
    if slot % scan == 0 then ctx.pump() end -- (a handler has a few ms: the scan alone is more)
    if catalog[target.kind .. ".pair." .. slot] == id then
      local a, b = slot // lay.width + lay.first, slot % lay.width + lay.first
      local score = (own[names[a + lay.names]] and 1 or 0) + (own[names[b + lay.names]] and 1 or 0)
      pairs_to[#pairs_to + 1] = { a = a, b = b, score = score, slot = slot }
    end
  end
  table.sort(pairs_to, function(x, y)
    if x.score ~= y.score then return x.score > y.score end
    return x.slot < y.slot
  end)
  local function opt(name) return look(ctx.opts, name) end
  local per_pair = target.material == nil and 1 or opt("template_combos")
  local out, number = {}, 0
  for i = 1, math.min(#pairs_to, opt("template_pairs")) do
    local a, b = pairs_to[i].a, pairs_to[i].b
    -- the material pairs, those that match what the player owns of either operand first
    local pa, pb, combos = {}, {}, {}
    for m = 1, 7 do
      pa[m], pb[m] = rood.game.template(target.kind, a, m), rood.game.template(target.kind, b, m)
    end
    for ma = 1, 7 do
      for mb = 1, 7 do
        if pa[ma] and pb[mb] then
          combos[#combos + 1] = { ma = ma, mb = mb, score = owns(a, pa[ma].material) + owns(b, pb[mb].material) }
        end
      end
    end
    table.sort(combos, function(x, y)
      if x.score ~= y.score then return x.score > y.score end
      if x.ma ~= y.ma then return x.ma < y.ma end
      return x.mb < y.mb
    end)
    local matched = 0
    for _, cb in ipairs(combos) do
      if matched >= per_pair or ctx.truncated() then break end
      ctx.pump()
      local c = ctx.call(copy(pa[cb.ma], { record = 1 }), copy(pb[cb.mb], { record = 2 }))
      local r = c and c.result
      if r and (target.material == nil or r.material == target.material) then
        matched = matched + 1
        out[#out + 1] = copy(pa[cb.ma], { record = number + 1, missing = true })
        out[#out + 1] = copy(pb[cb.mb], { record = number + 2, missing = true })
        number = number + 2
      end
    end
  end
  return out
end

-- The bag's, the container's (stored parts carry their raw record: the game's combine reads them as it reads a result)
-- and the game's combine.
function M.live_env()
  local function parts(list, out)
    for _, p in ipairs(list or {}) do
      if p.kind == "blade" or p.kind == "shield" or p.kind == "armor" then out[#out + 1] = p end
    end
    return out
  end
  return {
    bag = function()
      local inv = rood.game.inventory()
      local out = parts(inv and inv.blades, {})
      parts(rood.game.shields(), out)
      return parts(rood.game.armour(), out)
    end,
    storage = function() return parts((rood.game.storage()), {}) end,
    combine = rood.game.combine,
    templates = templates,
  }
end

return M

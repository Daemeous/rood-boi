-- The crafting planner: pure Lua over plain data. Routes of combines, found level by level (a route of s combines joins
-- two shorter ones), each step predicted by the game's own combine (env.combine); no recipe is typed here.
--
--   item:  {kind, record, storage=bool, weapon=n, equipped=bool, name, material, type, value, raw=?, missing=bool}
--   step:  {kind, a=item, b=item, result=item}
--   route: {steps={step...}, result=item, storage=n, cost=n, special=n, leaves={item...}}
--
-- env (injected, so the tests can stub it):
--   env.bag(pump)    -> the bag's blades, shields and armour as items (equipped / assembled ones flagged); pump (optional)
--                       called as it reads them
--   env.storage(pump) -> the container's, as items with storage = true
--   env.templates(target) -> optional: stand-ins for items the player does not own (missing = true), for routes_to
--   env.combine(a, b) -> rood.game.combine's answer (operands: an item, or an earlier result table, recognised by `raw`)
--   env.combine_key(a, b) -> optional: rood.game.combine_key's (name, material, allowed, raw, first and second records,
--                       class; nil when refused): what a pair makes without the result table (its numbers are asked of
--                       env.combine when a screen reads them)
--   env.memo_key()   -> optional: what a combine's answer depends on besides its operands (the workshop). With it,
--                       finished answers are cached by a digest of everything they depend on (M.digest, M.cached).
local M = {}

-- Tunables (data, not constants in the code).
M.look = {
  max_steps = 3,   -- longest route, in combines
  keep = 4,        -- nodes kept per (kind, type, material, steps): the alternatives later steps can still combine
  twins = nil,     -- interchangeable items (same name, material and stats) kept per signature: nil derives max_steps + 1,
                   -- the most leaves a route of max_steps combines can use
  diverse = 4,     -- nodes kept beyond `keep` so that every kept node has a kept partner it can combine with
  template_combos = 2, -- material pairs of stand-ins kept per pair of templates
  budget = 120000,  -- combine calls per search; the search stops there and says it was truncated
  template_scan = 1000, -- pair-table slots a stand-in scan reads between two pumps (the scan is thousands of lookups)
  template_pairs = 12,  -- stand-in pairs offered for a target: the ones the player already owns the most of
  any_workshop = false, -- true: results the current workshop would not make still count (a reference view)
  slice = 3000,    -- pumps a job step resumes (see pump_every)
  pump_every = 16, -- units of search (a pair of keys, a pair of nodes) between two pumps: a pump (a coroutine's yield and
                   -- resume) costs about what a unit does
  others = 4,      -- other routes listed under a row
  routes = 8,      -- routes routes_to returns
  restarts = 4,    -- times a job starts over when a step overran the plugin budget (the work it learned is kept)
  stream_s = 0.12, -- real seconds of searching between two snapshots of what has been found (job.partial)
  stream_growth = 2, -- each wait between two snapshots is this times the one before
  cache_entries = 8,  -- finished answers kept by what they were asked of (the bag, the container, the workshop, the query)
  cache_rows = 1500,  -- and no more rows than this in all of them (a big inventory's answer is a few MB of the plugin's heap)
}

local function look(opts, name)
  if opts and opts[name] ~= nil then return opts[name] end
  return M.look[name]
end

local function twins_of(opts)
  local n = look(opts, "twins")
  return n or look(opts, "max_steps") + 1
end

local KINDS = { "blade", "shield", "armor" }

local clock = function() return rood and rood.clock and rood.clock.real() or os.clock() end

-- ---- ordering -------------------------------------------------------------------------------------------------------

-- The search's order: a route with stand-ins is worse than one without, one with an assembled or equipped item worse than
-- one with fewer, then fewest steps, fewest storage items, the lowest summed value used up; the leaves, then the order the
-- nodes were made in, make it total. Every number is a sum over the leaves, so a pair of better nodes makes a better node:
-- the search uses that to stop early (pairs_of).
--
-- A node's three counts are one integer, `w` (stand-ins << 20 | assembled or equipped << 10 | storage items: each a count
-- of leaves, below 1024), so a node is small (a search makes tens of thousands) and a pair's counts are a sum.
local function weight(missing, special, storage) return (missing << 20) | (special << 10) | storage end
local function missing_of(n) return n.w >> 20 end
local function special_of(n) return (n.w >> 10) & 1023 end
local function storage_of(n) return n.w & 1023 end

local function prefer(n1, n2)
  local h1, h2 = n1.w >> 10, n2.w >> 10
  if h1 ~= h2 then return h1 < h2 end
  if n1.steps ~= n2.steps then return n1.steps < n2.steps end
  if n1.w ~= n2.w then return n1.w < n2.w end
  if n1.cost ~= n2.cost then return n1.cost < n2.cost end
  local s1, s2 = n1.set, n2.set
  for i = 1, (#s1 < #s2 and #s1 or #s2) do
    if s1[i] ~= s2[i] then return s1[i] < s2[i] end
  end
  if #s1 ~= #s2 then return #s1 < #s2 end
  return n1.seq < n2.seq
end

-- A pair's numbers against a node of the same depth: -1 better, 1 worse, 0 the same (the leaves then decide).
local function versus(w, cost, n)
  if w ~= n.w then return w < n.w and -1 or 1 end
  if cost ~= n.cost then return cost < n.cost and -1 or 1 end
  return 0
end

-- A found node: {r = its result, steps, set, a, b, w, cost, seq}; its kind and key are its result's.
local NODE = {
  __index = function(n, k)
    if k == "kind" then return n.r.kind end
    if k == "key" or k == "kid" then return n.r.key end
    return nil
  end,
}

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

-- `list` sorted by `less` (a strict total order), pump() called as it goes (once a call, and every 16 elements merged: a unit
-- each): a merge sort, for the lists of thousands a search sorts (table.sort's comparisons are out of a coroutine's reach: a
-- handler's milliseconds can run out inside one).
local function sort(list, less, pump)
  local n = #list
  pump() -- (a unit for a short list too: a search sorts hundreds of them in a row)
  if n < 2 then return list end
  if n <= 64 then
    table.sort(list, less)
    return list
  end
  local a, b = list, {}
  local width, moved = 1, 0
  while width < n do
    local i = 1
    while i <= n do
      local mid, hi = math.min(i + width, n + 1), math.min(i + 2 * width, n + 1)
      local l, r, k = i, mid, i
      while l < mid and r < hi do
        if less(a[r], a[l]) then
          b[k], r = a[r], r + 1
        else
          b[k], l = a[l], l + 1
        end
        k, moved = k + 1, moved + 1
        if moved % 16 == 0 then pump() end
      end
      while l < mid do b[k], l, k = a[l], l + 1, k + 1 end
      while r < hi do b[k], r, k = a[r], r + 1, k + 1 end
      i = hi
      pump()
    end
    a, b = b, a
    width = width * 2
  end
  if a ~= list then
    for i = 1, n do list[i] = a[i] end
  end
  return list
end
M.sort = sort

local function by_kid(x, y) return x.kid < y.kid end
local function less_than(x, y) return x < y end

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

-- A leaf: `set` its own number (the leaves are numbered in the order of their ids), `kid` the key its group is by (a
-- stored part's has a mark of its own: the game reads its record from the container, and what it makes may differ).
local function leaf_node(item)
  local key = key_of(item)
  return {
    kind = item.kind, key = key, kid = key .. (item.storage and "*" or ""), item = item, steps = 0, cost = value_of(item),
    w = weight(item.missing and 1 or 0, (item.equipped or assembled(item) or locked(item)) and 1 or 0,
      item.storage and 1 or 0),
    id = id_of(item),
  }
end

-- The leaves, numbered; interchangeable ones (twins) kept to the best few of each signature.
local function leaves_of(items, twins, st, pump)
  local nodes = {}
  for i, item in ipairs(items) do
    if item.kind == "blade" or item.kind == "shield" or item.kind == "armor" then nodes[#nodes + 1] = leaf_node(item) end
    if i % 16 == 0 then pump() end
  end
  sort(nodes, function(x, y) return x.id < y.id end, pump)
  for i, n in ipairs(nodes) do n.set, n.seq = { i }, i end
  sort(nodes, prefer, pump)
  local per, out = {}, {}
  for i, n in ipairs(nodes) do
    if i % 8 == 0 then pump() end
    local sig = signature(n.item) .. (missing_of(n) > 0 and "|missing" or "")
    per[sig] = (per[sig] or 0) + 1
    if per[sig] <= twins then out[#out + 1] = n else st.pruned = st.pruned + 1 end
  end
  return out
end

-- ---- leaf sets (a node's leaves: at most max_steps + 1 numbers, ascending) -----------------------------------------------

local function disjoint(s1, s2)
  local i, j, n1, n2 = 1, 1, #s1, #s2
  while i <= n1 and j <= n2 do
    local x, y = s1[i], s2[j]
    if x == y then return false end
    if x < y then i = i + 1 else j = j + 1 end
  end
  return true
end

local function merged(s1, s2)
  local out, i, j, n1, n2 = {}, 1, 1, #s1, #s2
  while i <= n1 or j <= n2 do
    local x, y = s1[i], s2[j]
    if y == nil or (x ~= nil and x < y) then
      out[#out + 1] = x
      i = i + 1
    else
      out[#out + 1] = y
      j = j + 1
    end
  end
  return out
end

-- The step (in a route's order: flatten's) of the pair (a, b) that first takes a stored part; past the last if none.
local function fetch_step(a, b)
  local i, first = 0, nil
  local function walk(x, y)
    for _, n in ipairs({ x, y }) do
      if n.steps > 0 then walk(n.a, n.b) end
    end
    i = i + 1
    if not first and ((x.steps == 0 and x.item.storage) or (y.steps == 0 and y.item.storage)) then first = i end
  end
  walk(a, b)
  return first or i + 1
end

local function same_set(s1, s2)
  if #s1 ~= #s2 then return false end
  for i = 1, #s1 do
    if s1[i] ~= s2[i] then return false end
  end
  return true
end

-- A found node's item: what the search predicted (its type and material, the record of its first leaf), made when it is
-- first asked for (a search offers a few hundred thousand pairs: the nodes it keeps carry only their result).
local function node_item(n)
  local it = n.item
  if it then return it end
  local r = n.r
  it = { kind = n.kind, record = node_item(n.a).record, name = r.type, type = r.type, material = r.material, predicted = true }
  n.item = it
  return it
end

-- A predicted item from the game's whole answer: its numbers and words.
local function item_of(c, a)
  local r = c.result or {}
  return {
    kind = c.kind or a.kind, record = (c.first and c.first.record) or node_item(a).record, name = r.name,
    material = r.material, type = r.type or r.name, raw = c.raw, predicted = true,
    dp = r.dp, pp = r.pp, dp_max = r.dp_max, pp_max = r.pp_max, str = r.str, int = r.int, agl = r.agl,
    classes = r.classes, affinities = r.affinities, category = r.category, value = nil,
    range = r.range, risk = r.risk, damage_type = r.damage_type, types = r.types, -- (display only: the modern card)
  }
end

-- What a later combine needs of an answer (its kind, record and the two records it stands for, the result's name), kept
-- in place of the whole answer.
local function operand_of(c, a)
  local r = c.result or {}
  return {
    kind = c.kind or a.kind, raw = c.raw, allowed = c.allowed,
    first = c.first and { record = c.first.record, name = c.first.name },
    second = c.second and { record = c.second.record, name = c.second.name },
    result = { name = r.name, type = r.type, material = r.material },
  }
end

-- A predicted item made from the game's answer in a word (env.combine_key): its numbers and tables are asked of the game
-- (env.combine, the whole answer) the first time a screen reads one, by `again`.
local DETAIL = { dp = true, pp = true, dp_max = true, pp_max = true, str = true, int = true, agl = true, classes = true,
  affinities = true, types = true, range = true, risk = true, damage_type = true, category = true }
local lean = {
  __index = function(item, k)
    if not DETAIL[k] then return nil end
    local again = rawget(item, "again")
    if not again then return nil end
    item.again = nil
    local c = again()
    local r = c and c.result
    if r then
      for f in pairs(DETAIL) do rawset(item, f, r[f]) end
    end
    return rawget(item, k)
  end,
}

-- The identity combine gives an operand (`first.record` of what it makes): a result's first, a stored part's position
-- negated, a stand-in's past 1000000, a bag part's record.
local function identity(op)
  if op.first then return op.first.record end
  if op.storage and op.raw then return -op.record end
  if op.template and op.raw then return -(1000000 + op.record) end
  if op.kind == "weapon" and op.blade then return op.blade.record end
  return op.record
end

-- An item's class word (a stored part's `category` is the container's number: its word is `category_name`).
local function class_of(item)
  local c = item.category_name or item.category
  return type(c) == "string" and c or nil
end

local function fill(item, new)
  for k, v in pairs(new) do item[k] = v end
end

-- ---- what the search learns of pairs of keys ------------------------------------------------------------------------------

-- The game's recipe decides a result's type from its operands' types and its material from their materials and classes
-- (ContentCatalogs.md "Workshop recipes"), so one combine per ordered pair of keys tells every pair of nodes with those
-- keys what they make (refusals too), and what it taught of the type and material answers other pairs. With env.memo_key
-- the type and material answers outlive the search, per workshop (what the workshop works is part of the answer).
-- Per kind: what pairs of types make, what pairs of materials-and-classes make of a type (the shared answer {type,
-- material}, or its `off` {off = true, ans}: the workshop does not work that material), the class word of each type. A
-- search's own: what it learns depends on what it asked first, and a search's answer must depend only on what it is
-- asked of (the cache keeps finished answers).
local function new_memo()
  local m = { answers = {} }
  for _, kind in ipairs(KINDS) do m[kind] = { types = {}, mats = {}, cats = {} } end
  return m
end

-- Finished answers dropped (the dev window's button; tests).
function M.forget() M.clear_cache() end

-- ---- the search -----------------------------------------------------------------------------------------------------

-- st: the search's state and its meter. st.levels[s] the nodes of s combines (st.levels[0] the leaves), st.buckets the
-- level being searched (its nodes so far, by result), st.ensure(node) makes a node's route real.
local function search(env, items, max_steps, opts, pump, st, hooks)
  local keep, budget, diverse = look(opts, "keep"), look(opts, "budget"), look(opts, "diverse")
  local cap = keep + diverse
  st.levels, st.groups = {}, {}
  st.levels[0] = leaves_of(items, twins_of(opts), st, pump)
  st.any = look(opts, "any_workshop")
  local memo = new_memo()
  local every, units = look(opts, "pump_every"), 0
  local function unit()
    units = units + 1
    if units >= every then
      units = 0
      pump()
    end
  end
  local seq = #items
  local results = {} -- kind -> key -> {type, material, key, bucket key}: one table a result key

  local function call(a, b)
    if st.calls >= budget then
      st.truncated = true
      return nil
    end
    st.calls = st.calls + 1
    return env.combine(a, b)
  end

  -- The game's answer for a node, asked once whoever asks first (false: refused, or not the key the search expected).
  -- Uncounted: what the search counts is `operand`'s, so a snapshot that made a node real early (hooks.partial) changes
  -- nothing the search decides.
  local function phys(node)
    if node.steps == 0 then return node.item end
    if node.phys ~= nil then return node.phys end
    local pa, pb = phys(node.a), phys(node.b)
    if not (pa and pb) then
      node.phys = false
      return false
    end
    local item, op
    if env.combine_key then -- (the answer in a word; the numbers when a screen reads them)
      local typ, material, allowed, raw, ra, rb, class = env.combine_key(pa, pb)
      if typ == nil or (not allowed and not st.any) then
        node.phys = false
        return false
      end
      item = setmetatable({ kind = node.kind, record = ra, name = typ, type = typ, material = material, raw = raw,
        predicted = true }, lean)
      if class then rawset(item, "category", class) end
      op = { kind = node.kind, raw = raw, allowed = allowed, first = { record = ra or identity(pa) },
        second = { record = rb or identity(pb) }, result = { name = typ, type = typ, material = material } }
    else
      local c = env.combine(pa, pb)
      if not c or (c.allowed == false and not st.any) then
        node.phys = false
        return false
      end
      item, op = item_of(c, node.a), operand_of(c, node.a)
    end
    if key_of(item) ~= node.key then
      node.phys, node.mismatch = false, true
      return false
    end
    item.again = function() return env.combine(pa, pb) end
    local it = node_item(node)
    for k, v in pairs(item) do it[k] = v end
    if getmetatable(item) then setmetatable(it, lean) end
    node.phys = op
    return op
  end

  -- The operand a node stands for, as the search counts it: a leaf's item, or the game's combine of its operands' (one
  -- call of the budget, the first time).
  local function operand(node)
    if node.steps == 0 then return node.item end
    if node.charged then return node.phys or nil end
    local oa, ob = operand(node.a), operand(node.b)
    if not (oa and ob) then return nil end
    if st.calls >= budget then
      st.truncated = true
      return nil
    end
    st.calls = st.calls + 1
    node.charged = true
    local c = phys(node)
    if not c then
      if node.mismatch then st.mismatched = st.mismatched + 1 end
      return nil
    end
    -- (its class, learned here and not where a snapshot made it real: the search must not depend on its snapshots)
    local it = node.item
    local class = it and rawget(it, "category")
    if type(class) == "string" and it.type then memo[node.kind].cats[it.type] = class end
    return c
  end
  -- A whole route's results are real (every node of it materialised), or it is no route.
  function st.ensure(node)
    if node.steps == 0 then return true end
    if not (st.ensure(node.a) and st.ensure(node.b)) then return false end
    return operand(node) ~= nil
  end
  -- The same, uncounted (a snapshot's).
  function st.seen(node) return phys(node) and true or false end

  local function result_of(kind, typ, material)
    local per = results[kind]
    if not per then
      per = {}
      results[kind] = per
    end
    local key = (typ or "?") .. "/" .. tostring(material or "")
    local r = per[key]
    if not r then
      r = { kind = kind, type = typ, material = material, key = key, bk = kind .. "/" .. key }
      per[key] = r
    end
    return r
  end

  -- One table an answer (a type and a material), shared by every pair of keys that makes it; and the search's result
  -- record of it.
  local function answer_of(typ, material)
    local key = tostring(typ) .. "/" .. tostring(material)
    local a = memo.answers[key]
    if not a then
      a = { typ, material }
      memo.answers[key] = a
    end
    return a
  end
  local by_answer = {}
  local function result_for(kind, a)
    local per = by_answer[kind]
    if not per then
      per = {}
      by_answer[kind] = per
    end
    local r = per[a]
    if not r then
      r = result_of(kind, a[1], a[2])
      per[a] = r
    end
    return r
  end

  -- A group's class word (a blade's weapon class, an armour piece's body part: the game's material table reads it), known
  -- once one item of its type has been read.
  local function cat_of(kind, g)
    if g.cat == nil then g.cat = memo[kind].cats[g.type] end
    return g.cat
  end

  -- What a pair of keys makes. The game's recipe takes the result's type from the operands' types and its material from
  -- their materials and classes (ContentCatalogs.md "Workshop recipes"), so what one pair taught of each part answers
  -- other pairs too; else the game's combine of the first pair of the groups' nodes that can be asked (its answer is kept
  -- on st.rep for that pair's node). Every answer is checked when a route is made real (st.mismatched). nil: nothing to
  -- ask with (or the budget is spent).
  -- A group's material-and-class key (nil while its class is not known).
  local function mkey_of(kind, g)
    if g.mkey == nil then
      local c = cat_of(kind, g)
      if c then g.mkey = g.material .. "/" .. c end
    end
    return g.mkey
  end

  -- (the pairs of keys whose classes are unknown: what they made, for this search only)
  local by_keys = {}
  local function learn(kind, ga, gb)
    local mk = memo[kind]
    local tt = mk.types[ga.type]
    local t = tt and tt[gb.type]
    if t == false then return false end
    local ka, kb = mkey_of(kind, ga), mkey_of(kind, gb)
    if t and ka and kb then
      local m1 = mk.mats[ka]
      local m2 = m1 and m1[kb]
      local mt = m2 and m2[t]
      if mt then
        if mt.off then -- (a material the workshop does not work)
          if not st.any then return false end
          return result_for(kind, mt.ans)
        end
        return result_for(kind, mt)
      end
    end
    local row = by_keys[ga]
    local known = row and row[gb]
    if known ~= nil then
      if not known then return false end
      return result_for(kind, known)
    end
    for _, a in ipairs(ga.list) do
      local oa = operand(a)
      if oa then
        for _, b in ipairs(gb.list) do
          unit()
          if disjoint(a.set, b.set) then
            local ob = operand(b)
            if ob then
              if st.calls >= budget then
                st.truncated = true
                return nil
              end
              st.calls = st.calls + 1
              local typ, material, allowed, c
              if env.combine_key then -- (the result's key alone: no result table is built)
                typ, material, allowed = env.combine_key(oa, ob)
                if typ == nil and type(material) == "string" and material:find("record", 1, true) then
                  goto next_pair -- (these two share a record the game tracks: another pair of the groups may not)
                end
              else
                c = env.combine(oa, ob)
                local r = c and c.result or {}
                typ, material, allowed = c and (r.type or r.name), r.material, c and c.allowed ~= false
              end
              if typ == nil then -- (refused: this pair of groups, whatever else the reason)
                by_keys[ga] = row or {}
                by_keys[ga][gb] = false
                return false
              end
              mk.types[ga.type] = mk.types[ga.type] or {}
              mk.types[ga.type][gb.type] = typ
              local ans = answer_of(typ, material)
              ka, kb = mkey_of(kind, ga), mkey_of(kind, gb) -- (the nodes asked with are real now: their classes are known)
              if ka and kb then
                mk.mats[ka] = mk.mats[ka] or {}
                mk.mats[ka][kb] = mk.mats[ka][kb] or {}
                if allowed then
                  mk.mats[ka][kb][typ] = ans
                else
                  ans.off = ans.off or { off = true, ans = ans }
                  mk.mats[ka][kb][typ] = ans.off
                end
              else
                by_keys[ga] = row or {}
                by_keys[ga][gb] = (allowed or st.any) and ans or false
              end
              if not (allowed or st.any) then return false end
              if c then st.rep_a, st.rep_b, st.rep_c = a, b, c end
              return result_for(kind, ans)
            end
          end
          ::next_pair::
          if st.truncated then return nil end
        end
      end
      if st.truncated then return nil end
    end
    return nil
  end

  -- A pair offered to the bucket of its result: kept among its best `cap`. A pair made of the same leaves as a kept one
  -- takes its place only if it fetches its first stored part later (fetch_step): the combines before a fetch free the
  -- bag slots it lands in. false when it is strictly worse than all of a full bucket on the numbers: every pair after it
  -- in the caller's order is too.
  local function offer(bucket, a, b, s)
    local list = bucket.list
    local w, cost = a.w + b.w, a.cost + b.cost
    if #list >= cap and versus(w, cost, list[#list]) > 0 then
      st.pruned = st.pruned + 1
      return false
    end
    local set = merged(a.set, b.set)
    local twin
    for i, o in ipairs(list) do
      if same_set(o.set, set) then
        if storage_of(o) == 0 or fetch_step(a, b) <= fetch_step(o.a, o.b) then return true end
        twin = i
        break
      end
    end
    local r = bucket.result
    seq = seq + 1
    local node = setmetatable({ r = r, steps = s, set = set, a = a, b = b, w = w, cost = cost, seq = seq }, NODE)
    if st.rep_a == a and st.rep_b == b then -- (the pair the keys were learned from: its answer is this node's, counted)
      local oa, ob = a.phys or node_item(a), b.phys or node_item(b)
      local item = node_item(node)
      fill(item, item_of(st.rep_c, a))
      if type(item.category) == "string" and item.type then memo[a.kind].cats[item.type] = item.category end
      item.again = function() return env.combine(oa, ob) end
      node.phys, node.charged = operand_of(st.rep_c, a), true
    end
    if twin then -- (the same numbers and leaves: its place in the order is the one it takes)
      list[twin] = node
      return true
    end
    local i = #list + 1
    while i > 1 and prefer(node, list[i - 1]) do
      list[i] = list[i - 1]
      i = i - 1
    end
    list[i] = node
    if #list > cap then
      list[#list] = nil
      st.pruned = st.pruned + 1
    end
    return true
  end

  -- The pairs of two key groups (each in the search's order), best first as far as it matters: (i, j) is only worse than
  -- every (i', j') with i' <= i and j' <= j, so past `cap` better pairs (and one more for each pair that shares a leaf) none
  -- can be kept; a pair the full bucket refuses ends its row, and a refused first of a row ends the pairs.
  local function pairs_of(A, B, bucket, s)
    local room = cap
    for i = 1, #A do
      if i > room then return end
      local a = A[i]
      for j = 1, #B do
        if i * j > room then break end
        unit()
        local b = B[j]
        if disjoint(a.set, b.set) then
          if not offer(bucket, a, b, s) then
            if j == 1 then return end
            break
          end
        elseif room < cap * 4 then
          room = room + 1
        end
      end
    end
  end

  -- The bucket's best `keep`; then, for a kept node that no other kept node can combine with (they all share one of its
  -- leaves), the best dropped node that can: a later step may need that pair.
  local function settle(list)
    if #list <= keep then return list end
    local kept, taken = {}, {}
    for i = 1, keep do kept[i], taken[list[i]] = list[i], true end
    local extra = 0
    for i = 1, keep do
      local n = kept[i]
      local free = false
      for _, o in ipairs(kept) do
        if o ~= n and disjoint(n.set, o.set) then
          free = true
          break
        end
      end
      if not free and extra < diverse then
        for _, o in ipairs(list) do
          if not taken[o] and disjoint(n.set, o.set) then
            kept[#kept + 1], taken[o] = o, true
            extra = extra + 1
            break
          end
        end
      end
    end
    st.pruned = st.pruned + #list - #kept
    table.sort(kept, prefer)
    return kept
  end

  -- A level's nodes by kind, in groups of one key (each group in the search's order, the groups by key).
  local function group(level)
    local by = {}
    for _, kind in ipairs(KINDS) do by[kind] = {} end
    local index = {}
    for _, n in ipairs(level) do
      unit()
      local gk = n.kind .. "/" .. n.kid
      local g = index[gk]
      if not g then
        local it = n.item or n.r
        local mark = n.steps == 0 and it.storage and "*" or ""
        g = { kid = n.kid, type = (it.type or it.name or "?") .. mark, material = tostring(it.material or ""), list = {} }
        local cat = n.steps == 0 and class_of(it) or nil
        if cat then
          g.cat = cat
          memo[n.kind].cats[g.type] = cat
        end
        index[gk] = g
        local list = by[n.kind]
        if list then list[#list + 1] = g end
      end
      g.list[#g.list + 1] = n
    end
    for _, kind in ipairs(KINDS) do
      sort(by[kind], by_kid, unit)
      for _, g in ipairs(by[kind]) do sort(g.list, prefer, unit) end
    end
    return by
  end

  st.groups[0] = group(st.levels[0])
  if hooks and hooks.level then hooks.level(st, 0) end
  for s = 1, max_steps do
    local buckets, order = {}, {}
    st.buckets, st.bucket_order = buckets, order
    for i = 0, s - 1 do
      local GA, GB = st.groups[i], st.groups[s - 1 - i]
      for _, kind in ipairs(KINDS) do
        for _, ga in ipairs(GA[kind]) do
          for _, gb in ipairs(GB[kind]) do
            unit()
            if st.truncated then goto done end
            local r = learn(kind, ga, gb)
            if r then
              local bucket = buckets[r.bk]
              if not bucket then
                bucket = { result = r, list = {} }
                buckets[r.bk] = bucket
                order[#order + 1] = r.bk
              end
              pairs_of(ga.list, gb.list, bucket, s)
            end
          end
          if hooks and hooks.due and hooks.due() then hooks.partial(st) end
        end
      end
    end
    ::done::
    sort(order, less_than, unit)
    local level = {}
    for _, bk in ipairs(order) do
      unit()
      for _, n in ipairs(settle(buckets[bk].list)) do level[#level + 1] = n end
    end
    st.levels[s], st.buckets, st.bucket_order = level, nil, nil
    st.groups[s] = group(level)
    if hooks and hooks.level then hooks.level(st, s) end
    if st.truncated then break end
  end
  return st
end

local function flatten(node, steps)
  if node.steps == 0 then return steps end
  flatten(node.a, steps)
  flatten(node.b, steps)
  node.step = node.step or { kind = node.kind, a = node_item(node.a), b = node_item(node.b), result = node_item(node) }
  steps[#steps + 1] = node.step
  return steps
end

local function leaves(node, out)
  if node.steps == 0 then
    out[#out + 1] = node.item
    return out
  end
  leaves(node.a, out)
  return leaves(node.b, out)
end

-- The stored weapons the route takes apart: using a stored weapon's blade fetches the whole weapon.
local function fetch_weapons(list)
  local out = {}
  for _, l in ipairs(list) do
    if locked(l) then out[#out + 1] = l.weapon end
  end
  return out
end

local function route_of(node)
  if node.route then return node.route end
  local list = leaves(node, {})
  node.route = {
    steps = flatten(node, {}), result = node_item(node), storage = storage_of(node), cost = node.cost,
    special = special_of(node), leaves = list, missing = missing_of(node), fetch_weapons = fetch_weapons(list),
  }
  return node.route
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

local function new_meter() return { calls = 0, truncated = false, mismatched = 0, pruned = 0 } end

local function info_of(st)
  return { calls = st.calls, truncated = st.truncated, mismatched = st.mismatched, pruned = st.pruned }
end

-- Every node found so far (the levels done, then the one being searched), steps > 0.
local function found(st, pump)
  local out = {}
  for s = 1, #st.levels do
    for i, n in ipairs(st.levels[s]) do
      out[#out + 1] = n
      if i % 64 == 0 then pump() end
    end
  end
  if st.buckets then
    for _, bk in ipairs(st.bucket_order) do
      for _, n in ipairs(st.buckets[bk].list) do out[#out + 1] = n end
      pump()
    end
  end
  return out
end

-- rows[i] = {key, kind, type, material, best = route, others = {route...}}, in key order, of the nodes found so far.
local function rows_of(st, opts, pump, ensure)
  local by_key, keys = {}, {}
  for i, n in ipairs(found(st, pump)) do
    if i % 16 == 0 then pump() end
    local k = n.kind .. "/" .. n.key
    if not by_key[k] then
      by_key[k] = {}
      keys[#keys + 1] = k
    end
    table.insert(by_key[k], n)
  end
  sort(keys, less_than, pump)
  local rows = {}
  for _, k in ipairs(keys) do
    local nodes = by_key[k]
    sort(nodes, prefer, pump)
    local routes = {}
    for _, n in ipairs(nodes) do
      if #routes > look(opts, "others") then break end
      pump()
      if ensure(n) then routes[#routes + 1] = route_of(n) end
    end
    if routes[1] then
      local others = {}
      for i = 2, #routes do others[#others + 1] = routes[i] end
      rows[#rows + 1] = { key = k, kind = nodes[1].kind, type = routes[1].result.type,
        material = routes[1].result.material, best = routes[1], others = others }
    end
  end
  return rows
end

-- `publish(answer, info)`: a snapshot of what was found so far (each the same deterministic function of the search so far:
-- the last one is the answer itself), at each level's end, and between when stream_s has passed since the last; each wait
-- is stream_growth times the one before (a snapshot is made of all found so far: the later, the dearer).
local function hooks_of(opts, publish, make)
  if not publish then return nil end
  local wait, growth, last = look(opts, "stream_s"), look(opts, "stream_growth"), clock()
  local function snap(st)
    publish(make(st), info_of(st))
    last = clock()
    wait = wait * growth
  end
  return {
    due = function() return clock() - last >= wait end,
    partial = snap,
    level = function(st, s)
      if s > 0 then snap(st) end
    end,
  }
end

local function reachable(env, opts, pump, publish)
  local st = new_meter()
  search(env, owned(env), look(opts, "max_steps"), opts, pump, st,
    hooks_of(opts, publish, function(s) return rows_of(s, opts, pump, s.seen) end))
  return rows_of(st, opts, pump, st.ensure), info_of(st)
end

-- Routes to a target {kind, type, material?}, with stand-ins (env.templates) for what the player does not own:
-- list[i] = {route, ready, total, missing = {item...}}, the most ready first.
local function routes_list(st, target, opts, pump, ensure)
  local hits = {}
  for _, n in ipairs(found(st, pump)) do
    local r = n.item or n.r
    if n.kind == target.kind and r.type == target.type and (target.material == nil or r.material == target.material) then
      hits[#hits + 1] = n
    end
  end
  sort(hits, prefer, pump)
  local list = {}
  for _, n in ipairs(hits) do
    pump()
    if #list >= look(opts, "routes") then break end
    if ensure(n) then
      local route = route_of(n)
      local missing = {}
      for _, l in ipairs(route.leaves) do
        if l.missing then missing[#missing + 1] = l end
      end
      list[#list + 1] = { route = route, ready = #route.leaves - #missing, total = #route.leaves, missing = missing }
    end
  end
  return list
end

local function routes_to(env, target, opts, pump, publish)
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
  local st = search(env, items, look(opts, "max_steps"), opts, pump, meter,
    hooks_of(opts, publish, function(s) return routes_list(s, target, opts, pump, s.seen) end))
  return routes_list(st, target, opts, pump, st.ensure), info_of(st)
end

local function nothing() end

function M.reachable(env, opts) return reachable(env, opts, nothing) end

function M.routes_to(env, target, opts) return routes_to(env, target, opts, nothing) end

-- ---- what an answer was asked of ----------------------------------------------------------------------------------------

-- A digest of everything a query's answer depends on: every owned part as the planner reads it, the workshop
-- (env.memo_key), the query and its tunables. Two equal digests give equal answers.
local function part_sig(p)
  return table.concat({ p.kind or "", tostring(p.record), p.storage and "s" or "b", p.name or "", p.material or "",
    tostring(p.dp), tostring(p.pp), tostring(p.dp_max), tostring(p.pp_max), tostring(p.str), tostring(p.int),
    tostring(p.agl), tostring(p.weapon), tostring(p.equipped), p.raw or "", tostring(p.stored_gems),
    table_sig(p.classes), table_sig(p.affinities), table_sig(p.types) }, "|")
end

local TUNABLES = { "max_steps", "keep", "twins", "diverse", "template_combos", "budget", "template_pairs", "any_workshop",
  "others", "routes" }

function M.digest(env, query, target, opts, pump)
  pump = pump or nothing
  local out = { query, env.memo_key and env.memo_key() or "?" }
  pump()
  if target then out[#out + 1] = tostring(target.kind) .. "/" .. tostring(target.type) .. "/" .. tostring(target.material) end
  for _, name in ipairs(TUNABLES) do out[#out + 1] = tostring(look(opts, name)) end
  local bag = env.bag(pump) or {}
  pump()
  local stored = env.storage and env.storage(pump) or {}
  pump()
  for _, list in ipairs({ bag, stored }) do
    for _, p in ipairs(list) do
      out[#out + 1] = part_sig(p)
      pump()
    end
  end
  return table.concat(out, "\n")
end

-- Finished answers by digest (only for an env with memo_key: the live game's); the least recently used is dropped.
local cache, cache_order = {}, {}

function M.cached(digest)
  local hit = cache[digest]
  if hit then
    for i, k in ipairs(cache_order) do
      if k == digest then table.remove(cache_order, i) break end
    end
    table.insert(cache_order, 1, digest)
    M.hits = (M.hits or 0) + 1
  end
  return hit
end

function M.remember(digest, result, info, opts)
  if cache[digest] then return end
  cache[digest] = { result = result, info = info }
  table.insert(cache_order, 1, digest)
  local rows = 0
  for i, k in ipairs(cache_order) do
    rows = rows + #cache[k].result
    if i > 1 and (i > look(opts, "cache_entries") or rows > look(opts, "cache_rows")) then
      for j = #cache_order, i, -1 do cache[table.remove(cache_order, j)] = nil end
      break
    end
  end
end

function M.clear_cache()
  cache, cache_order = {}, {}
  M.hits = 0
end

-- The same queries as a job, for a plugin handler (a few ms each: rood's plugin budget): `job:step()` does one slice of
-- work (opts.slice units) and says whether it is done; the answer is then job.result and job.info (what the sync call
-- returns). While it works, job.partial (and job.partial_info) is the latest snapshot of what it has found, job.version
-- counting them: the list can fill as it goes, and the last snapshot is the answer. An env with memo_key is answered
-- from the cache when nothing it depends on changed since (job.cached).
--   local job = plan.start("reachable", env, opts)  |  plan.start("routes_to", env, target, opts)
function M.start(query, env, a, b)
  local job = { done = false, version = 0 }
  local opts = query == "reachable" and a or b
  local target = query == "routes_to" and a or nil
  if query ~= "reachable" and query ~= "routes_to" then error("unknown query " .. tostring(query)) end
  local function publish(result, info)
    job.partial, job.partial_info, job.version = result, info, job.version + 1
  end
  -- (the body leaves its answer on the job itself: a step cut short by the budget just after the coroutine finished would
  -- otherwise lose it, with nothing left to resume)
  local function make()
    local function pump() coroutine.yield() end
    return coroutine.create(function()
      local digest = env.memo_key and M.digest(env, query, target, opts, pump)
      local hit = digest and M.cached(digest)
      if hit then
        job.result, job.info, job.cached = hit.result, hit.info, true
      elseif query == "reachable" then
        job.result, job.info = reachable(env, a, pump, publish)
      else
        job.result, job.info = routes_to(env, a, b, pump, publish)
      end
      if digest and not hit then M.remember(digest, job.result, job.info, opts) end
      job.partial, job.partial_info, job.version = job.result, job.info, job.version + 1
      job.finished = true
    end)
  end
  local co = make()
  local slice, restarts = look(opts, "slice"), look(opts, "restarts")
  local function again()
    if (job.restarts or 0) >= restarts then return false end
    job.restarts, co = (job.restarts or 0) + 1, make()
    return true
  end
  -- the coroutine yields every look.pump_every units of search; a step resumes `slice` of those, or fewer: `enough` (optional),
  -- asked after each resume, true when the caller's handler has no room for another (main.lua's step_job: its budget)
  function job:step(enough)
    if self.done then return true end
    if self.finished then
      self.done = true
      return true
    end
    -- A step the plugin budget cut short ends the handler with the coroutine dead and the step's own lines unrun (once a
    -- call is over budget, every instruction fails until it returns): the query starts again, what it learned kept.
    if coroutine.status(co) == "dead" then
      if not again() then error("the planner stopped " .. (job.restarts or 0) .. " times", 0) end
    end
    for _ = 1, slice do
      -- (pcall: the budget's error is raised in the coroutine, or in this frame once the resume has returned)
      local called, ok, result = pcall(coroutine.resume, co)
      if not called then ok, result = false, ok end
      if not ok then
        -- A step that overran the handler's budget (a caller that does not bound its steps by it) kills the coroutine, not the
        -- answer: the next step starts the query again.
        if tostring(result):find("budget exceeded", 1, true) and again() then return false end
        error(result, 0)
      end
      if self.finished then
        self.done = true
        return true
      end
      if enough and enough() then return false end
    end
    return false
  end
  return job
end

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
local pair_slots = {} -- kind/id -> the pair-table slots that make it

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
  -- the pairs of templates the pair table makes into the target (the catalog's: scanned once a target)
  local slots = pair_slots[target.kind .. "/" .. id]
  if not slots then
    local list = {}
    local scan = look(ctx.opts, "template_scan")
    for slot = 0, lay.width * lay.width - 1 do
      if slot % scan == 0 then ctx.pump() end -- (a handler has a few ms: the scan alone is more)
      if catalog[target.kind .. ".pair." .. slot] == id then list[#list + 1] = slot end
    end
    slots = list
    pair_slots[target.kind .. "/" .. id] = slots
  end
  local pairs_to = {}
  for _, slot in ipairs(slots) do
    local a, b = slot // lay.width + lay.first, slot % lay.width + lay.first
    local score = (own[names[a + lay.names]] and 1 or 0) + (own[names[b + lay.names]] and 1 or 0)
    pairs_to[#pairs_to + 1] = { a = a, b = b, score = score, slot = slot }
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
  local function parts(list, out, pump)
    for i, p in ipairs(list or {}) do
      if p.kind == "blade" or p.kind == "shield" or p.kind == "armor" then out[#out + 1] = p end
      if pump and i % 8 == 0 then pump() end -- (each entry a read through the game's read-only view)
    end
    return out
  end
  return {
    bag = function(pump)
      local inv = rood.game.inventory()
      local out = parts(inv and inv.blades, {}, pump)
      parts(rood.game.shields(), out, pump)
      return parts(rood.game.armour(), out, pump)
    end,
    storage = function(pump) return parts((rood.game.storage()), {}, pump) end,
    combine = rood.game.combine,
    combine_key = rood.game.combine_key,
    templates = templates,
    -- what a combine's answer depends on besides its operands: the workshop (the materials it works)
    memo_key = function()
      local w = rood.game.workshop()
      if not w then return "none" end
      return tostring(w.number) .. ":" .. table.concat(w.materials or {}, ",")
    end,
  }
end

return M

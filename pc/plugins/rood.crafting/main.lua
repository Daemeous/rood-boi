-- The Crafting plugin: the screen that replaces Setup > Combine (menu.workshop_screen). The planner (plan.lua) and the route
-- runner (run.lua) are pure Lua; this file holds the screen's state, its input, and the glue that steps a job or the
-- runner one slice a tick (effects run only inside tick). The wording and the drawing are screens.lua.
--
-- Pages: make (every result the bag and the container can reach), any (a target picker, then the routes to it, with
-- the items still missing), confirm (Requires, Result, After; one press crafts), run (the runner's progress).
local plan = require("plan")
local run = require("run")
local screens = require("screens")

run.define() -- the After pick, remembered

local M = { plan = plan, run = run, screens = screens }

M.look = require("look") -- every string, both looks' geometry and styles (look.lua: data, a module of its own so the tests read it)

local KINDS = { "blade", "shield", "armor" }
local ARMOUR_SLOTS = { "right_arm", "left_arm", "head", "body", "legs" }

-- What the screens' draw is given: the strings and the look's own values in one table.
local function look_of(flavour)
  local merged = {}
  for k, v in pairs(M.look) do merged[k] = v end
  for k, v in pairs(M.look[flavour]) do merged[k] = v end
  return merged
end

-- ---- the state --------------------------------------------------------------------------------------------------------

local S -- the open screen's state (nil: none open)

local targets = {} -- kind -> {{kind, id, type}...}, read once from the game's catalogs (a job: a few thousand lookups)

local function opts_of() return { max_steps = M.look.max_steps, slice = M.look.slice, stream_s = M.look.stream_s,
  stream_growth = M.look.stream_growth } end

-- What the last searches took (RPC lua eval `require("plan").stats`; the dev window): per query its start, the first rows
-- and the end (real seconds), the ticks it took, the job's work and its longest tick (real seconds), whether the cache
-- answered.
plan.stats = plan.stats or {}

local function stat_start(query)
  plan.stats[query] = { query = query, t0 = rood.clock.real(), ticks = 0, work = 0 }
end

-- A job a slice at a time until the tick's time is spent (a plugin handler has 4 ms: M.look.step_s of real time), and
-- the job when it is done.
local function step_job(slot, share)
  local job = S[slot]
  if not job then return end
  local t0 = rood.clock.real()
  local st = job.stat
  if st then st.ticks = st.ticks + 1 end
  local function spent()
    if not st then return end
    local d = rood.clock.real() - t0
    st.work = st.work + d
    if d > (st.longest or 0) then st.longest = d end
  end
  repeat
    if job:step() then -- (the caller keeps it in S until it has taken the result: a tick the budget cuts short loses nothing)
      spent()
      return job
    end
  until rood.clock.real() - t0 >= M.look.step_s * (share or 1)
  spent()
end

-- A planner job for the screen, its timings kept in plan.stats[query].
local function start_job(query, ...)
  local job = plan.start(query, plan.live_env(), ...)
  stat_start(query)
  job.stat = plan.stats[query]
  return job
end

-- What a job's snapshots and end leave in the stats: the first rows, the end, the cache.
local function stat_seen(job, n, done)
  local st = job.stat
  if not st then return end
  local now = rood.clock.real()
  if n > 0 and not st.first then st.first, st.first_ticks = now - st.t0, st.ticks end
  if done then
    st.total, st.total_ticks, st.cached, st.rows = now - st.t0, st.ticks, job.cached or false, n
    st.calls, st.truncated = job.info and job.info.calls, job.info and job.info.truncated
  end
end

-- The catalogs' result ids per kind, in a job (`step` yields every 1500 pairs).
local function targets_job()
  local catalog, names = plan.catalogs()
  if not (catalog and names) then return nil end
  local function make() return coroutine.create(function()
    local n = 0
    for _, kind in ipairs(KINDS) do
      local lay = plan.layout[kind]
      local seen, ids = {}, {}
      for slot = 0, lay.width * lay.width - 1 do
        local id = catalog[kind .. ".pair." .. slot]
        local name = id and names[id + lay.names]
        if name and name ~= "" and not seen[id] then
          seen[id] = true
          ids[#ids + 1] = id
        end
        n = n + 1
        if n % 1500 == 0 then coroutine.yield() end
      end
      table.sort(ids)
      local list = {}
      for _, id in ipairs(ids) do list[#list + 1] = { kind = kind, id = id, type = names[id + lay.names] } end
      targets[kind] = list
    end
  end) end
  local co = make()
  return {
    step = function()
      if coroutine.status(co) == "dead" then return true end -- (done; a tick cut short just after it must not resume it)
      local called, ok, err = pcall(coroutine.resume, co)
      if not called then ok, err = false, ok end
      if not ok then
        -- (a step the plugin budget cut short: the scan starts over, as plan.lua's jobs do)
        if tostring(err):find("budget exceeded", 1, true) then
          co = make()
          return false
        end
        error(err, 0)
      end
      return coroutine.status(co) == "dead"
    end,
  }
end

-- The part a result is compared with: the blade of the worn weapon (its grip and gems stay), the worn shield, the worn
-- armour piece of the result's body part.
local function held_part(result)
  local eq = rood.game.equipment()
  if not eq then return nil end
  if result.kind == "blade" then return eq.weapon and eq.weapon.blade end
  if result.kind == "shield" then return eq.shield end
  for _, slot in ipairs(ARMOUR_SLOTS) do
    local p = eq[slot]
    if p and p.category == result.category then return p end
  end
  return nil
end

local function compare_of(result)
  S.cmp = S.cmp or setmetatable({}, { __mode = "k" })
  local c = S.cmp[result]
  if not c then
    c = screens.compare(S.L, result, held_part(result), rood.game.labels())
    S.cmp[result] = c
  end
  return c
end

-- The rows of the section shown (blades, shields or armour: the game's own categories).
local function section_rows()
  local out = {}
  for _, row in ipairs(S.rows or {}) do
    if row.kind == KINDS[S.kind] then out[#out + 1] = row end
  end
  return out
end

-- The rows sort as the bag's lists do (rood.game.workshop_screen.sort_*): by a game criterion (highest first), By name (a to z) or the
-- screen's own steps order, equal ones in the steps order. `key`: "steps", "name" or the criterion's stat number.
local SORT_NAME, SORT_OWN = 57, 1000

local function sorted_rows(rows, key)
  local ws = rood.game.workshop_screen
  return screens.sort_rows(rows, key, function(row)
    return ws.sort_value(row.kind, key, row.best.result.raw or "")
  end, function(row) return screens.item_name(S.L, row.best.result) end)
end

-- The sort the section shows: the classic look's from its game list (S.csort), the modern look's the player's pick for the section.
local function sort_key()
  if S.look == "classic" then
    if not S.csort or S.csort == SORT_OWN then return "steps" end
    return S.csort == SORT_NAME and "name" or S.csort
  end
  return S.sort[S.section] or "steps"
end

local function resort()
  S.kind_key = KINDS[S.kind]
  S.shown = sorted_rows(section_rows(), sort_key())
  S.flat = {}
  for _, row in ipairs(S.shown) do
    S.flat[#S.flat + 1] = { row = row, route = row.best }
    if S.expanded == row then
      for _, r in ipairs(row.others) do S.flat[#S.flat + 1] = { row = row, route = r, sub = true } end
    end
  end
  if S.cur > #S.flat then S.cur = math.max(#S.flat, 1) end
end

-- The rows the list shows: the modern look's draw says how many fit (its first draw: the look's own guess), the classic list's are fixed.
local function shown_rows() return S.vis or S.L.rows or S.L.rows_default end

-- The first row shown, the cursor's row in view. A list longer than its rows fades its first row while more are above and its
-- last while more are below (the classic look's scroll marks): the cursor stays a row inside them.
local function clamp_top(rows)
  local n = S.page == "any" and (S.sub == "pick" and #(S.targets or {}) or #(S.routes or {})) or #S.flat
  local edge = (S.look == "classic" and n > rows and rows > 2) and 1 or 0
  if S.cur < S.top + edge then S.top = S.cur - edge end
  if S.cur > S.top + rows - 1 - edge then S.top = S.cur - rows + 1 + edge end
  if S.top > math.max(n - rows + 1, 1) then S.top = math.max(n - rows + 1, 1) end
  if S.top < 1 then S.top = 1 end
end

local function start_make()
  S.page, S.sub = "make", nil
  S.kind = S.kind or 1
  S.rows, S.info, S.expanded, S.cmp = nil, nil, nil, nil
  S.flat, S.shown, S.cur, S.top = {}, {}, 1, 1
  S.status, S.runner, S.lines = nil, nil, nil
  S.sorting, S.details = nil, nil
  S.make_job = start_job("reachable", opts_of())
  S.make_seen = 0
  S.index = nil
end

local function make_index()
  if S.index then return S.index end
  if not S.rows then return nil end
  S.index = {}
  for _, row in ipairs(S.rows) do S.index[row.kind .. "/" .. row.type .. "/" .. tostring(row.material)] = row end
  return S.index
end

local function makeable(leaf)
  local idx = make_index()
  local row = idx and idx[leaf.kind .. "/" .. tostring(leaf.type) .. "/" .. tostring(leaf.material)]
  return row and #row.best.steps or nil
end

-- ---- the pages --------------------------------------------------------------------------------------------------------

local function enter_confirm(route, back)
  S.back_page = back
  S.sorting, S.details = nil, nil
  S.route = route
  S.opts = run.after_options(run.live_env(), route)
  S.pick = run.get_after()
  S.lines = screens.confirm_lines(S.L, route, S.opts, S.pick)
  S.page, S.status, S.status_bad = "confirm", nil, false
end

local function pick_after(v)
  if not S.opts then return end
  if v == "reassemble" and S.opts.reassemble == false then return end
  S.pick = v
  run.set_after(v)
  S.lines = screens.confirm_lines(S.L, S.route, S.opts, S.pick)
end

local function enter_any()
  S.page, S.sub = "any", "pick"
  S.kind = S.kind or 1
  S.targets = targets[KINDS[S.kind]] or {}
  S.cur, S.top, S.material = 1, 1, nil
end

-- The modern look's sections (L.sections: Blades, Shields, Armor, Any weapon), `delta` along: a kind's Make rows, or the type picker of
-- Any weapon (over the blade targets). Each starts at its top with the Steps order.
local function set_section(delta)
  local n = #S.L.sections
  S.section = (S.section - 1 + delta) % n + 1
  S.expanded, S.csort, S.note, S.route_job = nil, nil, nil, nil
  S.sort[S.section], S.sorting, S.details = "steps", nil, nil -- (a stat of one kind is none of another: each section starts with Steps)
  if S.L.sections[S.section] == "any" then
    S.kind = 1
    enter_any()
  else
    S.kind = S.section
    S.page, S.sub = "make", nil
    S.cur, S.top = 1, 1
    resort()
  end
end

-- The game's materials (1..n: the catalog's `material.N.*` fields; 0 is no material), read once.
local material_n
local function material_count()
  if material_n then return material_n end
  material_n = 0
  for key in pairs(rood.game.material_catalog() or {}) do
    local n = tonumber(key:match("^material%.(%d+)%."))
    if n and n > material_n then material_n = n end
  end
  return material_n
end

-- The materials a target is made in (read once a target row: a draw asks every frame).
local function target_materials(t)
  if t.mats then return t.mats end
  local out = {}
  for m = 1, material_count() do
    local p = rood.game.template(t.kind, t.id, m)
    if p and p.material then out[#out + 1] = p.material end
  end
  t.mats = out
  return out
end

-- A target's raw record (its category: the row's icon), the template in the first material.
local function target_raw(t)
  if t.raw == nil then
    local p = rood.game.template(t.kind, t.id, 1)
    t.raw = p and p.raw or false
  end
  return t.raw or nil
end

-- A part's record for its row's icon (a result's own; else the template of its type, in the first material).
local function raw_of(it)
  if it.raw then return it.raw end
  for _, t in ipairs(targets[it.kind] or {}) do
    if t.type == it.type then return target_raw(t) end
  end
  return nil
end

-- The game's own pieces beside the list (rood.game.workshop_screen): the focused result's record for its stat panels, the section's
-- category icon in the strip. Asked of the game when they change, not every frame.
local function sync()
  if not S or S.look ~= "classic" then return end
  local ws = rood.game.workshop_screen
  local kind, res
  if S.page == "make" then
    local e = S.flat[S.cur]
    kind, res = KINDS[S.kind], e and e.route.result
  elseif S.page == "any" then
    kind = KINDS[S.kind]
    if S.sub == "pick" then
      local t = S.targets[S.cur]
      res = t and { kind = t.kind, raw = target_raw(t) }
    else
      local r = S.routes and S.routes[S.cur]
      res = r and r.route.result
    end
  elseif S.route then
    res = S.route.result
  end
  local raw = res and res.raw
  -- (not on Confirm, whose rows take the room of the panels, nor on the type picker: a type has no stats before its parts are chosen)
  -- (nor under the game's sort list: the bag's has no stat page beside its rows)
  local panels = (S.page == "make" or (S.page == "any" and S.sub == "routes")) and not ws.sorting()
  if S.shown_panels ~= panels then
    S.shown_panels = panels
    ws.panels(panels)
  end
  if S.shown_kind ~= kind then
    S.shown_kind = kind
    ws.category(kind)
  end
  local pushed = raw and (res.kind .. raw) or false
  if S.shown_stats ~= pushed then
    S.shown_stats = pushed
    if pushed then ws.stats(res.kind, raw) else ws.stats() end
  end
end

local function start_routes()
  local t = S.targets[S.cur]
  if not t then return end
  local mats = target_materials(t)
  S.materials = mats
  S.target = { kind = t.kind, type = t.type, material = S.material and mats[S.material] or nil }
  S.sub, S.routes, S.info, S.cur, S.top = "routes", nil, nil, 1, 1
  S.route_job = start_job("routes_to", S.target, opts_of())
  S.route_seen = 0
end

-- The steps of a route that are ready (every item they stand on is owned): a route that can be crafted so far.
local function ready_part(route)
  local done, steps = {}, {}
  for _, st in ipairs(route.steps) do
    local function ok(op)
      if op.predicted then return done[op] end
      return not op.missing
    end
    if ok(st.a) and ok(st.b) then
      done[st.result] = true
      steps[#steps + 1] = st
    end
  end
  if #steps == 0 then return nil end
  local part = {}
  for k, v in pairs(route) do part[k] = v end
  part.steps = steps
  part.result = steps[#steps].result
  part.missing = nil
  return part
end

-- ---- input ------------------------------------------------------------------------------------------------------------

local function move(delta, count)
  if count == 0 then return end
  S.cur = S.cur + delta
  if S.cur < 1 then S.cur = count end
  if S.cur > count then S.cur = 1 end
  clamp_top(shown_rows())
end

-- The other routes closed again, the focus on their row.
local function collapse()
  local row = S.expanded
  if not row then return end
  S.expanded = nil
  resort()
  for i, e in ipairs(S.flat) do
    if e.row == row and not e.sub then S.cur = i break end
  end
  clamp_top(shown_rows())
end

-- The rows sorted anew, the focus on the row it was on (by its key: a new snapshot of the planner's has new rows; an
-- other route keeps its place under its row while that row has as many).
local function keep_focus_resort()
  local e = S.flat[S.cur]
  local key, sub = e and e.row.key, nil
  if e and e.sub then
    for i, r in ipairs(e.row.others) do
      if r == e.route then sub = i end
    end
  end
  if S.expanded then
    local open = S.expanded.key
    S.expanded = nil
    for _, row in ipairs(S.rows or {}) do
      if row.key == open then S.expanded = row end
    end
  end
  resort()
  if key then
    for i, f in ipairs(S.flat) do
      if f.row.key == key and not f.sub then
        S.cur = i
        if sub and S.flat[i + sub] and S.flat[i + sub].sub then S.cur = i + sub end
        break
      end
    end
  end
  clamp_top(shown_rows())
end

-- The sort card's entries for the section: Steps, the game's criteria of its kind, Name ({key, label, help}; the key is "steps", a stat
-- number or "name").
local function sort_entries()
  local L, ws = S.L, rood.game.workshop_screen
  local out = { { key = "steps", label = L.words.sort_steps, help = L.words.sort_steps_help } }
  for _, c in ipairs(ws.sort_criteria(KINDS[S.kind]) or {}) do
    out[#out + 1] = { key = c.stat, label = screens.sort_label(L, c.name, c.stat), help = c.help }
  end
  out[#out + 1] = { key = "name", label = L.words.sort_name, help = L.words.sort_name_help }
  return out
end

-- Select on the modern look: the sort card opens on the section's current sort.
local function open_sort()
  if #S.flat == 0 then return end
  S.sort_entries = sort_entries()
  local cur = 1
  for i, e in ipairs(S.sort_entries) do
    if e.key == (S.sort[S.section] or "steps") then cur = i end
  end
  S.sorting, S.details = { cur = cur, top = 1 }, nil
end

-- The pad while the sort card is open: Up and Down move (wrapping), Circle applies the sort and closes, Cross and Select close it.
local function press_sort(name)
  local K, n = S.L.keys, #S.sort_entries
  if name == K.up then
    S.sorting.cur = (S.sorting.cur - 2) % n + 1
  elseif name == K.down then
    S.sorting.cur = S.sorting.cur % n + 1
  elseif name == K.ok then
    S.sort[S.section] = S.sort_entries[S.sorting.cur].key
    S.sorting = nil
    keep_focus_resort()
  elseif name == K.back or name == K.sort then
    S.sorting = nil
  end
end

local function press_make(name)
  local K = S.L.keys
  if S.look == "modern" and (name == K.section_prev or name == K.section_next) then
    set_section(name == K.section_next and 1 or -1) -- (while the planner works too)
    return
  end
  if S.make_job and #S.flat == 0 then -- (nothing found yet: only leaving)
    if name == K.back then S.leave = "back" elseif name == K.classic then S.leave = "classic" end
    return
  end
  if S.sorting then return press_sort(name) end
  if S.look == "modern" and S.details and name == K.back then
    S.details = nil
    return
  end
  if S.look == "modern" and name == K.details then
    S.details = not S.details and #S.flat > 0 or nil
    return
  end
  if name == K.up then
    move(-1, #S.flat)
  elseif name == K.down then
    move(1, #S.flat)
  elseif name == K.right then
    local e = S.flat[S.cur]
    if e and not S.expanded and #e.row.others > 0 then
      S.expanded = e.row
      resort()
      clamp_top(shown_rows())
    end
  elseif name == K.left then
    collapse()
  elseif name == K.sort then
    if S.look == "classic" then
      rood.game.workshop_screen.sort_open(KINDS[S.kind], S.L.sort_label, S.L.sort_help) -- (the game's list: its own pad until it ends)
    else
      open_sort()
    end
  elseif name == K.kind_prev or name == K.kind_next then
    S.kind = (S.kind - 1 + (name == K.kind_next and 1 or -1)) % #KINDS + 1
    S.expanded, S.cur, S.top, S.csort = nil, 1, 1, nil -- (a section's sort list is its own)
    resort()
  elseif name == K.any then
    enter_any()
  elseif name == K.classic then
    S.leave = "classic"
  elseif name == K.back then
    if S.expanded then collapse() else S.leave = "back" end
  elseif name == K.ok then
    local e = S.flat[S.cur]
    if e then enter_confirm(e.route, "make") end
  end
end

local function press_any(name)
  local K = S.L.keys
  if S.sub == "pick" then
    if S.look == "modern" and (name == K.section_prev or name == K.section_next) then
      set_section(name == K.section_next and 1 or -1)
    elseif name == K.up then
      move(-1, #S.targets)
      S.material = nil
    elseif name == K.down then
      move(1, #S.targets)
      S.material = nil
    elseif name == K.left or name == K.right then
      local t = S.targets[S.cur]
      if t then
        S.materials = target_materials(t)
        local n = #S.materials
        local v = (S.material or 0) + (name == K.right and 1 or -1)
        if v > n then v = 0 elseif v < 0 then v = n end
        S.material = v > 0 and v or nil
      end
    elseif name == K.back then
      if S.look == "modern" then
        S.leave = "back" -- (the picker is a section of its own: Cross leaves, as it does Make)
      else
        S.page = "make"
        S.cur, S.top = 1, 1
        resort()
      end
    elseif name == K.classic then
      S.leave = "classic"
    elseif name == K.ok then
      start_routes()
    end
    return
  end
  -- the routes
  if S.route_job and not (S.routes and #S.routes > 0) then -- (nothing found yet: only going back)
    if name == K.back then S.route_job, S.sub = nil, "pick" S.cur, S.top = 1, 1 S.targets = targets[KINDS[S.kind]] or {} end
    return
  end
  S.note = nil
  if S.look == "modern" and S.details and name == K.back then
    S.details = nil
  elseif S.look == "modern" and name == K.details then
    S.details = not S.details and S.routes ~= nil and #S.routes > 0 or nil
  elseif name == K.up then
    move(-1, #(S.routes or {}))
  elseif name == K.down then
    move(1, #(S.routes or {}))
  elseif name == K.back then
    S.sub, S.route_job = "pick", nil
    S.cur, S.top = 1, 1
    for i, t in ipairs(targets[KINDS[S.kind]] or {}) do
      if t.type == S.target.type then S.cur = i break end
    end
    S.targets = targets[KINDS[S.kind]] or {}
    clamp_top(shown_rows())
  elseif name == K.classic then
    S.leave = "classic"
  elseif name == K.ok then
    local r = S.routes and S.routes[S.cur]
    if not r then return end
    local part = ready_part(r.route)
    if part then enter_confirm(part, "any") else S.note = S.L.nothing_ready end
  end
end

local function press_confirm(name)
  local K = S.L.keys
  if name == K.back then
    S.page = S.back_page or "make"
    S.lines = nil
  elseif name == K.left or name == K.right then
    pick_after(name == K.left and "reassemble" or "loose")
  elseif name == K.ok then
    local after = screens.effective_after(S.opts, S.pick) or run.get_after()
    local ok, detail, kind = run.preflight(run.live_env(), S.route, after)
    if not ok then
      S.status, S.status_bad = screens.reason_text(S.L, kind, detail), true
      return
    end
    S.runner = run.start(S.route, after)
    S.make_job, S.route_job = nil, nil -- (the bag is about to change: what they would find is stale)
    S.page, S.status, S.status_bad = "run", S.L.working, false
  end
end

local function press_run(name)
  local K = S.L.keys
  if S.runner then return end -- (the route runs to its end: no stopping half way by a press)
  if name == K.ok or name == K.back then
    local was = S.section
    start_make()
    if S.look == "modern" and S.L.sections[was] == "any" then -- (back to the section the player was in)
      S.section, S.kind = was, 1
      enter_any()
    end
  end
end

local function button(name)
  if not S then return end
  if S.page == "make" then
    press_make(name)
  elseif S.page == "any" then
    press_any(name)
  elseif S.page == "confirm" then
    press_confirm(name)
  elseif S.page == "run" then
    press_run(name)
  end
end

-- ---- the modern look's footer and strip ------------------------------------------------------------------------------------

-- The section counts (the strip): the rows of each kind, and the blade types of Any weapon once the scan has them.
local function sync_counts()
  local any = targets.blade
  if S.counts_for == S.rows and S.counts_any == any then return end
  S.counts_for, S.counts_any = S.rows, any
  local c = {}
  if S.rows then
    c = { 0, 0, 0 }
    for _, row in ipairs(S.rows) do
      for i, kind in ipairs(KINDS) do
        if row.kind == kind then c[i] = c[i] + 1 end
      end
    end
  end
  c[4] = any and #any or nil
  S.counts = c
end

-- The footer's prompts and the breadcrumb (rood.game.workshop_screen.prompts), sent when the page, the section or the focused result's
-- name changes: the section's name, then the focused result's.
local function sync_prompts()
  local L = S.L
  local page = S.page == "any" and (S.sub == "pick" and "pick" or "routes") or S.page
  local focus
  if page == "make" then
    local e = S.flat[S.cur]
    focus = e and e.route.result.name
  elseif page == "pick" then
    local t = S.targets and S.targets[S.cur]
    focus = t and t.type
  elseif page == "routes" then
    focus = S.target and S.target.type
  else
    focus = S.route and S.route.result.name
  end
  if page == "run" and S.runner then page = "busy" end
  -- (the sort card and Details have prompts and a crumb part of their own)
  local mode = S.sorting and "sort" or S.details and "details" or nil
  -- (the frame's width is asked of the game now and then, not every tick: a window resize shows within a second)
  S.frame_ticks = (S.frame_ticks or 0) - 1
  if S.frame_ticks <= 0 then
    local frame = rood.game.workshop_screen.frame()
    S.frame_ticks = frame and L.frame_ticks or 0 -- (no frame yet: asked again next tick, and nothing sent before it is known)
    if frame and (frame.w < L.crumb_min_w) ~= S.narrow then S.narrow, S.prompt_page = frame.w < L.crumb_min_w, nil end
  end
  if S.narrow == nil then return end
  local narrow = S.narrow
  if S.prompt_page == page and S.prompt_section == S.section and S.prompt_focus == focus and S.prompt_mode == mode then return end
  S.prompt_page, S.prompt_section, S.prompt_focus, S.prompt_mode = page, S.section, focus, mode
  -- (a narrow frame has the footer's prompts take the room: the strip already names the section and the card the result, so the
  -- crumb keeps the page's own part, Sort or Details)
  local crumb = {}
  if not narrow then
    crumb[1] = L.sections[S.section] == "any" and L.any_head or L.kind_names[KINDS[S.section]]
    if focus then crumb[2] = focus end
  end
  if mode then crumb[#crumb + 1] = mode == "sort" and L.words.crumb_sort or L.words.crumb_details end
  local list = L.prompts[page] or {}
  if mode == "sort" then list = L.prompts.sort elseif mode == "details" then list = L.prompts[page .. "_details"] or list end
  rood.game.workshop_screen.prompts(list, crumb)
end

-- ---- the tick ---------------------------------------------------------------------------------------------------------

-- A snapshot of the routes to the target: the focus stays on the route it was on (a route is the same table in every
-- snapshot of one search), the first snapshot starts at the top.
local function take_routes(list, info)
  local was = S.routes and S.routes[S.cur] and S.routes[S.cur].route
  local first = S.routes == nil
  S.routes, S.info = list, info
  if first then
    S.cur, S.top = 1, 1
    return
  end
  for i, r in ipairs(list) do
    if r.route == was then S.cur = i end
  end
  if S.cur > #list then S.cur = math.max(#list, 1) end
  clamp_top(shown_rows())
end

local function tick()
  if not S then return "running" end
  if S.leave then
    local to = S.leave
    S.leave = nil
    return to
  end
  if S.look == "classic" then
    local chosen = rood.game.workshop_screen.sort_poll()
    if chosen then
      S.csort = chosen
      keep_focus_resort()
    end
  end
  local share = ((S.make_job or S.route_job) and S.targets_job) and 0.5 or 1 -- (the jobs share the handler's few milliseconds)
  if S.make_job then
    local job = S.make_job
    local done = step_job("make_job", share)
    -- (the rows found so far, a snapshot at a time; the last is the answer: the focus stays on its row. A tick that ends
    -- the job takes the answer alone: one sort of the rows a tick)
    if not done and job.version ~= S.make_seen and job.partial then
      S.make_seen = job.version
      S.rows, S.info, S.index = job.partial, job.partial_info, nil
      if S.page == "make" then keep_focus_resort() end -- (on Any weapon the picker's cursor and material are the player's: Make resorts when it is entered)
      stat_seen(job, #job.partial, false)
    end
    if done then
      S.rows, S.info, S.index = job.result, job.info, nil
      S.make_job = nil
      if S.page == "make" then keep_focus_resort() end
      stat_seen(job, #job.result, true) -- (the first rows too, when the answer came in one tick: the cache's)
    end
  elseif S.route_job then
    local job = S.route_job
    local done = step_job("route_job", share)
    if not done and job.version ~= S.route_seen and job.partial then
      S.route_seen = job.version
      take_routes(job.partial, job.partial_info)
      stat_seen(job, #job.partial, false)
    end
    if done then
      take_routes(job.result, job.info)
      S.route_job = nil
      stat_seen(job, #job.result, true)
    end
  end
  if S.targets_job then
    if step_job("targets_job", share) then
      S.targets_job = nil
      S.targets = S.page == "any" and targets[KINDS[S.kind or 1]] or S.targets
    end
  end
  if S.runner then
    local state, reason = S.runner:tick()
    if state == "done" then
      local stored = S.runner.stored
      S.status, S.status_bad = stored and string.format(S.L.done_stored, stored) or S.L.done, false
      S.runner, S.lines = nil, {} -- (what the route required is gone)
      S.rows, S.info, S.index = nil, nil, nil -- (the bag has changed: the plan, and the strip's counts, are the next one's)
    elseif state == "stopped" then
      S.status, S.status_bad = screens.reason_text(S.L, reason, S.runner.detail), true
      S.runner, S.lines = nil, {}
      S.rows, S.info, S.index = nil, nil, nil -- (some steps may have run)
    end
  end
  sync()
  if S.look == "modern" then
    sync_counts()
    sync_prompts()
  end
  return "running"
end

-- ---- the draw ---------------------------------------------------------------------------------------------------------

local function draw(d, view)
  -- (not once the game has closed the screen: a soft reset or any path out of the menu ends it without the plugin's say)
  if not S or not rood.game.workshop_screen.open() then return end
  local A = S.A[view.flavour]
  if not A then return end
  S.L = A.L
  if view.flavour == "classic" then d.anchor("centre") end -- (each piece then holds its own edge: screens.lua)
  S.compare = compare_of
  S.held = held_part
  S.target_raw = target_raw
  S.raw_of = raw_of
  S.kind_key = KINDS[S.kind]
  S.makeable = makeable
  S.searching = (S.page == "make" and S.make_job) or (S.page == "any" and S.sub == "routes" and S.route_job) or nil
  -- (Looking... in the list's place while nothing is found yet; once rows are there, the cue says more are coming)
  S.job = S.searching and ((S.page == "make" and #S.flat == 0) or (S.page == "any" and not (S.routes and #S.routes > 0))) or nil
  S.cue = S.searching and screens.cue(S.L, rood.clock.real()) or nil
  local page = S.page
  if page == "make" then
    screens.draw_make(d, A, view, S)
  elseif page == "any" then
    if S.sub == "pick" then
      S.materials = S.targets[S.cur] and target_materials(S.targets[S.cur]) or {}
      screens.draw_pick(d, A, view, S)
    else
      screens.draw_routes(d, A, view, S)
    end
  else
    screens.draw_confirm(d, A, view, S)
  end
end

-- ---- the hook ---------------------------------------------------------------------------------------------------------

local function open(look)
  local A = {}
  for _, flavour in ipairs({ "classic", "modern" }) do
    A[flavour] = { look = flavour, L = look_of(flavour) }
  end
  S = { A = A, L = A[look == "modern" and "modern" or "classic"].L, sort = {}, cur = 1, top = 1, flat = {}, shown = {},
    look = look, section = 1 }
  start_make()
  if not targets.blade or not targets.shield or not targets.armor then S.targets_job = targets_job() end
  rood.draw.panel(draw, { classic = true })
end

local function close()
  if S and S.runner then S.runner:cancel() end
  rood.draw.panel(nil)
  S = nil
end

rood.registry.register("menu.workshop_screen", "rood.crafting/screen", {
  open = open, button = button, tick = tick, close = close,
})

-- ---- the developer window -------------------------------------------------------------------------------------------------

-- Window > Crafting search (the dev.tools capability): the last searches' timings and the search's tunables, live. The same
-- values are RPC lua eval's (`require("plan").look`, `.stats`; the screen's own in look.lua): a change applies to the next search.
if rood.dev and rood.dev.window and rood.imgui then
  local imgui = rood.imgui
  local function ms(v) return v and string.format("%.0f ms", v * 1000) or "-" end
  local function slider(label, get, set, lo, hi, int)
    local changed, v
    if int then changed, v = imgui.SliderInt(label, get(), lo, hi) else changed, v = imgui.SliderFloat(label, get(), lo, hi) end
    if changed then set(v) end
  end
  rood.dev.window {
    id = "search", title = "Crafting search", size = { 380, 320 },
    draw = function()
      for _, q in ipairs({ "reachable", "routes_to" }) do
        local st = plan.stats[q]
        if st then
          imgui.Text(string.format("%s: first %s (%s ticks), done %s (%s ticks), work %s", q, ms(st.first),
            tostring(st.first_ticks or "-"), ms(st.total), tostring(st.total_ticks or "-"), ms(st.work)))
          imgui.Text(string.format("  %s rows, %s calls, longest tick %s%s%s", tostring(st.rows or "-"),
            tostring(st.calls or "-"), string.format("%.1f ms", (st.longest or 0) * 1000), st.cached and ", cached" or "",
            st.truncated and ", truncated" or ""))
        end
      end
      imgui.Text(string.format("cache hits %d", plan.hits or 0))
      slider("tick budget (ms)", function() return M.look.step_s * 1000 end, function(v) M.look.step_s = v / 1000 end, 0.1, 3.5)
      slider("first snapshot after (s)", function() return M.look.stream_s end, function(v) M.look.stream_s = v end, 0.02, 1)
      slider("snapshot wait growth", function() return M.look.stream_growth end, function(v) M.look.stream_growth = v end, 1, 4)
      slider("pumps a step", function() return M.look.slice end, function(v) M.look.slice = v end, 1, 64, true)
      slider("longest route", function() return M.look.max_steps end, function(v) M.look.max_steps = v end, 1, 4, true)
      slider("combine budget", function() return plan.look.budget end, function(v) plan.look.budget = v end, 1000, 200000, true)
      slider("kept a result", function() return plan.look.keep end, function(v) plan.look.keep = v end, 1, 8, true)
      slider("cue frame (s)", function() return M.look.cue_s end, function(v) M.look.cue_s = v end, 0.05, 1)
      if imgui.Button("Forget what was learned") then
        plan.forget()
        plan.clear_cache()
      end
    end,
  }
end

return M

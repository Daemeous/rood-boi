-- The crafting screens: the wording (pure functions the tests call) and the draw of each page, which goes to the look's own file:
-- classic.lua (the game's own menu pieces) or modern.lua (the modern Items screen's rows and card).
local classic = require("classic")
local modern = require("modern")
local S = {}
classic.S = S -- (the classic look's words are cut by these rules too)

local CLASSES = { "human", "beast", "undead", "phantom", "dragon", "evil" }
local AFFINITIES = { "physical", "air", "fire", "earth", "water", "light", "dark" }
local TYPES = { "blunt", "edged", "piercing" }

-- ---- wording ----------------------------------------------------------------------------------------------------------

-- An item as the screens name it: its material, then its name (both the game's).
function S.item_name(L, item)
  local m = item.material
  -- (armour names carry the material already: "Leather Glove")
  if m and m ~= "" and not item.name:lower():find(m:lower(), 1, true) then return string.format(L.item, m, item.name) end
  return item.name
end

-- A route as one line of words: its pieces joined by `+`, a piece that was itself made in the route in parentheses, then the result:
-- `A + B + (C + D) -> R` (names only, the materials are in the rows). A chain of combines reads `A + B + C -> R`. Parentheses are
-- never nested: a route whose made piece holds another one made on its right (`A + (B + (C + D))`) is its steps instead, each
-- `a + b -> made`, joined by L.route_sep.
function S.route_text(L, route)
  local made = {}
  for _, st in ipairs(route.steps) do made[st.result] = st end
  local deep = false
  -- (`depth`: the parentheses around this piece; a piece made on the right opens one, one made on the left reads on)
  local function expr(item, depth, opens)
    local st = made[item]
    if not st then return item.name end
    if opens then depth = depth + 1 end
    if depth > 1 then deep = true end
    local text = expr(st.a, depth, false) .. " + " .. expr(st.b, depth, true)
    return opens and ("(" .. text .. ")") or text
  end
  local last = route.steps[#route.steps]
  local text = expr(last.result, 0, false)
  if not deep then return string.format(L.route_fmt, text, last.result.name) end
  local out = {}
  for _, st in ipairs(route.steps) do
    out[#out + 1] = string.format(L.route_fmt, st.a.name .. " + " .. st.b.name, st.result.name)
  end
  return table.concat(out, L.route_sep or "; ")
end

-- `lines` (one paragraph's, in order) cut before a parenthesis they open and do not close (what was cut off held its close): the
-- line it is in ends there in `ellipsis`, the lines after it are left out. In place; true when it cut.
function S.close_cut(lines, ellipsis)
  local open -- (the first parenthesis still open: line, byte)
  local depth = 0
  for i, line in ipairs(lines) do
    local j = line:find("[()]")
    while j do
      if line:byte(j) == 40 then -- "("
        if depth == 0 then open = { i, j } end
        depth = depth + 1
      elseif depth > 0 then
        depth = depth - 1
      end
      j = line:find("[()]", j + 1)
    end
  end
  if depth == 0 then return false end
  local i, j = open[1], open[2]
  for k = #lines, i + 1, -1 do lines[k] = nil end
  local head = lines[i]:sub(1, j - 1):gsub("[%s,;:/%+%-]+$", "")
  if head:sub(-#ellipsis) ~= ellipsis then head = head .. ellipsis end
  lines[i] = head
  if head == ellipsis then lines[i] = nil end
  return true
end

-- Whether `text`'s parentheses are balanced and never nested (the screens' words: the tests check every one they reach).
function S.parens_ok(text)
  local depth = 0
  for ch in tostring(text):gmatch("[()]") do
    depth = depth + (ch == "(" and 1 or -1)
    if depth < 0 or depth > 1 then return false end
  end
  return depth == 0
end

-- The items a route uses up, in the order its steps use them.
function S.leaves(route)
  local out, seen = {}, {}
  for _, st in ipairs(route.steps) do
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

-- Whether the route takes apart (or unequips) a weapon: a blade leaf that is worn.
local function worn_blade(route)
  for _, leaf in ipairs(S.leaves(route)) do
    if leaf.kind == "blade" and leaf.equipped then return true end
  end
  return false
end

-- The After pick the run will use: opts is run.after_options (nil: nothing to pick), `pick` the player's.
function S.effective_after(opts, pick)
  if not opts then return nil end
  if opts.reassemble == false then return "loose" end
  return pick == "loose" and "loose" or "reassemble"
end

-- The Confirm page's lines: {kind = "head" | "item" | "result" | "after", text, dim?, options?}.
--   Requires, every item the route uses up (tagged "(Storage)" and ", equipped"), Result, and the After line only when
--   `opts` (run.after_options) is not nil: {label, options = {{id, text, on, off, reason}...}}.
function S.confirm_lines(L, route, opts, pick)
  local lines = { { kind = "head", text = L.requires } }
  for _, leaf in ipairs(S.leaves(route)) do
    local name = S.item_name(L, leaf)
    local text = name
    if leaf.equipped then text = string.format(L.equipped, text) end
    if leaf.storage then text = text .. " " .. L.storage end
    lines[#lines + 1] = { kind = "item", text = text, name = name, tagged = text ~= name and text or nil, missing = leaf.missing, part = leaf }
  end
  local after = S.effective_after(opts, pick)
  local result = S.item_name(L, route.result)
  if after == "reassemble" and worn_blade(route) then result = string.format(L.equipped, result) end
  lines[#lines + 1] = { kind = "head", text = L.result }
  lines[#lines + 1] = { kind = "result", text = result, name = S.item_name(L, route.result), tagged = result ~= S.item_name(L, route.result) and result or nil,
    part = route.result }
  if opts then
    lines[#lines + 1] = {
      kind = "after", text = L.after, reason = opts.reassemble == false and opts.reason or nil,
      options = {
        { id = "reassemble", text = L.reassemble, on = after == "reassemble", off = opts.reassemble == false },
        { id = "loose", text = L.loose, on = after == "loose" },
      },
    }
  end
  return lines
end

-- The result against what is worn: {label, diff} for every stat, class, affinity and type that changes. `held` is the
-- worn part to compare with (nil: nothing worn there, every value a gain); `labels` is rood.game.labels().
function S.compare(L, result, held, labels)
  local out = {}
  local function diff(key, label, a, b)
    local d = (a or 0) - (b or 0)
    if d ~= 0 then out[#out + 1] = { key = key, label = label, diff = d } end
  end
  for _, st in ipairs(L.stats) do
    diff(st[1], st[2], result[st[1]], held and held[st[1]])
  end
  local groups = { { "classes", CLASSES, labels and labels.classes }, { "affinities", AFFINITIES, labels and labels.affinities },
    { "types", TYPES, labels and labels.types } }
  for _, g in ipairs(groups) do
    local a, b = result[g[1]], held and held[g[1]]
    if a or b then
      for i, key in ipairs(g[2]) do
        diff(g[1] .. "." .. key, g[3] and g[3][i] or key, a and a[key], b and b[key])
      end
    end
  end
  return out
end

-- Rows in the order of sort `key`, a new list: "steps" (fewest steps, then the least taken from the storage, then the row's key), "name"
-- (a to z, case folded) or a stat number (`value_of(row)` highest first). Equal ones keep the steps order; a key the rows have no
-- value for (nil from `value_of`) or one that is not known is the steps order.
function S.sort_rows(rows, key, value_of, name_of)
  local out = {}
  for i, r in ipairs(rows) do out[i] = r end
  -- (each row's numbers read once: a big inventory sorts hundreds of rows, in a plugin handler's few milliseconds)
  local order = {}
  for _, r in ipairs(out) do order[r] = (#r.best.steps << 20) | (r.best.storage or 0) end
  local want = {}
  if key == "name" and name_of then
    for _, r in ipairs(out) do want[r] = tostring(name_of(r) or ""):lower() end
  elseif type(key) == "number" and value_of then
    local any = false
    for _, r in ipairs(out) do
      want[r] = value_of(r)
      any = any or want[r] ~= nil
    end
    if not any then want = {} end
  end
  local by_name = key == "name"
  table.sort(out, function(a, b)
    local va, vb = want[a], want[b]
    if va ~= vb then
      if va == nil then return false end
      if vb == nil then return true end
      if by_name then return va < vb end
      return va > vb
    end
    local oa, ob = order[a], order[b]
    if oa ~= ob then return oa < ob end
    return a.key < b.key
  end)
  return out
end

-- A sort criterion's name as the screens write it: the game's capitals in title case, the words in L.sort_keep as they are,
-- L.sort_stat_labels[stat] where the game's name for the criterion `stat` is not one to show.
function S.sort_label(L, name, stat)
  local own = stat ~= nil and L.sort_stat_labels and L.sort_stat_labels[stat]
  if own then return own end
  local keep = {}
  for _, w in ipairs(L.sort_keep or {}) do keep[w:upper()] = true end
  return (tostring(name):gsub("%S+", function(word)
    if keep[word:upper()] then return word:upper() end
    return word:sub(1, 1):upper() .. word:sub(2):lower()
  end))
end

-- The reason line for a pre-flight or a runner stop (kind: "workshop", "material", "missing", "room", "storage_full" or a
-- refusal code).
function S.reason_text(L, reason, detail)
  local fmt = L.stops[reason]
  if fmt then
    if detail and fmt:find("%%s") then return string.format(fmt, tostring(detail)) end
    return fmt
  end
  return string.format(L.stopped, tostring(reason))
end

-- The cue that more results are still being looked for: one of L.cue_frames, a frame every L.cue_s seconds of `now`.
function S.cue(L, now)
  local frames = L.cue_frames
  if not frames or #frames == 0 then return nil end
  local i = math.floor(now / math.max(L.cue_s or 1, 0.01)) % #frames + 1
  return frames[i]
end

-- ---- drawing ----------------------------------------------------------------------------------------------------------

local function tag_of(L, route)
  local n = #route.steps
  local tag = string.format(n == 1 and L.step or L.steps, n)
  if (route.storage or 0) > 0 then tag = tag .. " " .. string.format(L.storage_n, route.storage) end
  return tag
end

S.tag_of = tag_of

-- Make: the list, the focused row's route and how it compares. `st` is main.lua's state.
function S.draw_make(d, A, view, st)
  return (A.look == "classic" and classic or modern).make(d, A, view, st, S)
end

-- Any weapon, the target picker.
function S.draw_pick(d, A, view, st)
  return (A.look == "classic" and classic or modern).pick(d, A, view, st, S)
end

-- Any weapon, the routes to the target: how far along each is and what is still missing.
function S.draw_routes(d, A, view, st)
  return (A.look == "classic" and classic or modern).routes(d, A, view, st, S)
end

-- Confirm (and the run's progress under it).
function S.draw_confirm(d, A, view, st)
  return (A.look == "classic" and classic or modern).confirm(d, A, view, st, S)
end

return S

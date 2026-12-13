-- The crafting screens: the wording (pure functions the tests call) and the draw of each page. The classic look's draw is classic.lua (the
-- game's own menu pieces); the modern look's is here: dark panels, the label font, centred.
local classic = require("classic")
local S = {}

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
-- `A + B + (C + D) -> R` (names only, the materials are in the rows). A chain of combines reads `A + B + C -> R`.
function S.route_text(L, route)
  local made = {}
  for _, st in ipairs(route.steps) do made[st.result] = st end
  local function expr(item, nested)
    local st = made[item]
    if not st then return item.name end
    local text = expr(st.a, false) .. " + " .. expr(st.b, true)
    return nested and ("(" .. text .. ")") or text
  end
  local last = route.steps[#route.steps]
  return string.format(L.route_fmt, expr(last.result, false), last.result.name)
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

-- "+3" / "-2" (L.minus: the typographic minus when the font has it).
function S.signed(L, v)
  if v > 0 then return "+" .. v end
  return L.minus .. (-v)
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

-- How much a comparison gains: the sum of the stats L.gain names.
function S.gain(L, cmp)
  local sum, want = 0, {}
  for _, k in ipairs(L.gain) do want[k] = true end
  for _, e in ipairs(cmp) do
    if want[e.key] then sum = sum + e.diff end
  end
  return sum
end

-- The kind of a row, for the type sort's order.
local KIND_ORDER = { blade = 1, shield = 2, armor = 3 }

-- Rows in the order of sort `mode` ("steps", "gain", "type"); `info_of(row)` -> {gain}; a new list.
function S.sorted(rows, mode, gain_of)
  local out = {}
  for i, r in ipairs(rows) do out[i] = r end
  local function key(r) return r.key end
  local function steps(r) return #r.best.steps end
  local function storage(r) return r.best.storage or 0 end
  table.sort(out, function(a, b)
    if mode == "gain" then
      local ga, gb = gain_of(a), gain_of(b)
      if ga ~= gb then return ga > gb end
    elseif mode == "type" then
      local ka, kb = KIND_ORDER[a.kind] or 9, KIND_ORDER[b.kind] or 9
      if ka ~= kb then return ka < kb end
    end
    if mode ~= "type" then
      if steps(a) ~= steps(b) then return steps(a) < steps(b) end
      if storage(a) ~= storage(b) then return storage(a) < storage(b) end
    end
    return key(a) < key(b)
  end)
  return out
end

-- The reason line for a pre-flight or a runner stop (kind: "workshop", "material", "missing", "room" or a refusal code).
function S.reason_text(L, reason, detail)
  local fmt = L.stops[reason]
  if fmt then
    if detail and fmt:find("%%s") then return string.format(fmt, tostring(detail)) end
    return fmt
  end
  return string.format(L.stopped, tostring(reason))
end

-- ---- drawing ----------------------------------------------------------------------------------------------------------

-- A piece (a window): its anchor (classic: the screen edge it holds in 16:9) and its left x in the coordinates that
-- follow. Classic x is the game's pixel from the left at 4:3; modern x is the distance from the piece's side.
local function piece(d, A, view, g)
  local L = A.L
  local x = g.x
  if g.side == "right" then
    x = view.width - g.x - g.w
  elseif g.side == "centre" then
    x = (view.width - g.w) / 2
  end
  d.rect(x, g.y, g.w, g.h, L.panel, L.alpha)
  d.rect(x, g.y, g.w, L.edge_w, L.edge)
  d.rect(x, g.y + g.h - L.edge_w, g.w, L.edge_w, L.edge)
  return x + (g.pad or L.pad), g.y + (g.pad or L.pad), g.w - 2 * (g.pad or L.pad)
end

-- `s` cut to `w` pixels, ending "..": the classic look places text as the game does, without scaling it to fit.
local function clip(d, A, style, s, w)
  if d.measure(A.styles[style], s) <= w then return s end
  local n = utf8.len(s) or #s
  while n > 1 do
    n = n - 1
    local cut = s:sub(1, (utf8.offset(s, n + 1) or (n + 1)) - 1) .. A.L.ellipsis
    if d.measure(A.styles[style], cut) <= w then return cut end
  end
  return A.L.ellipsis
end

local function put(d, A, style, s, x, y, w)
  d.fit(A.styles[style], clip(d, A, style, s, w), x, y, w, A.L.line_h)
end

local function put_right(d, A, style, s, x, y, w)
  local tw = d.measure(A.styles[style], s)
  d.fit(A.styles[style], s, x + w - tw, y, tw + 2, A.L.line_h)
end

-- A small arrow (a scroll cue): a few rects, so both looks draw it the same way.
local function arrow(d, L, x, y, up)
  local n = L.cue_h
  for i = 0, n - 1 do
    d.rect(x + n - 1 - i, y + (up and i or n - 1 - i), 1 + i * 2, 1, L.cue)
  end
end

local function scroll_cues(d, A, g, x, w, top, shown, total)
  local L = A.L
  if top > 1 then arrow(d, L, x + w - L.cue_inset, g.y + L.cue_top, true) end
  if top + shown - 1 < total then arrow(d, L, x + w - L.cue_inset, g.y + g.h - L.cue_bottom, false) end
end

-- The row's focus: a lit bar (modern; the classic look's is the game's lit row and hand: classic.lua).
local function focus(d, A, x, y, w)
  local L = A.L
  d.rect(x - 1, y, w + 2, L.line_h, L.focus, L.focus_alpha)
end

-- The head window: the title and the sort and count, then the pad's prompts flowing over the next lines.
local function head_window(d, A, view, title, right, hints)
  local L = A.L
  local x, y, w = piece(d, A, view, L.head)
  local rw = right and d.measure(A.styles.dim, right) or 0
  put(d, A, "head", title, x, y, w - rw - L.hint_gap)
  if right then put_right(d, A, "dim", right, x, y, w) end
  local line, used = 1, 0
  local gh = L.line_h - 2
  for _, h in ipairs(hints) do
    local gw = d.glyph_width(h.button, gh)
    local label = h.text
    if gw == 0 and L.glyph_text[h.button] then label = L.glyph_text[h.button] .. " " .. label end -- (a pad with no icon for it)
    local tw = d.measure(A.styles.dim, label)
    local need = (gw > 0 and gw + 2 or 0) + tw
    if used > 0 and used + need > w then line, used = line + 1, 0 end
    local ix, iy = x + used, y + line * L.line_h
    local g = d.glyph(h.button, ix, iy + L.line_h / 2, gh, A.styles.dim)
    d.fit(A.styles.dim, label, ix + (g > 0 and g + 2 or 0), iy, tw + 2, L.line_h)
    used = used + need + L.prompt_gap
  end
end

-- The comparison as one flowing line of `label +n` entries over `lines` lines; what does not fit is a count, set after the
-- last entry that stays on the last line (never over one: entries are taken off that line until the count has room).
local function compare_inline(d, A, x, y, w, cmp, lines)
  local L = A.L
  if #cmp == 0 then
    put(d, A, "dim", L.no_change, x, y, w)
    return
  end
  local placed, cx, line = {}, 0, 0
  for _, e in ipairs(cmp) do
    local value = S.signed(L, e.diff)
    local style = e.diff > 0 and "good" or "bad"
    local lw, vw = d.measure(A.styles.text, e.label), d.measure(A.styles[style], value)
    local need = lw + 3 + vw
    if cx > 0 and cx + need > w then line, cx = line + 1, 0 end
    if line >= lines then break end
    placed[#placed + 1] = { e = e, value = value, style = style, lw = lw, vw = vw, line = line, x = cx, need = need }
    cx = cx + need + L.entry_gap
  end
  -- the end of what is on the last line: where its count starts
  local function tail()
    local p = placed[#placed]
    return p and p.line == lines - 1 and p.x + p.need + L.entry_gap or 0
  end
  local rest, rw
  if #placed < #cmp then
    while true do
      rest = string.format(L.more, #cmp - #placed)
      rw = d.measure(A.styles.dim, rest)
      local p = placed[#placed]
      if not p or p.line < lines - 1 or tail() + rw <= w then break end
      placed[#placed] = nil
    end
  end
  for _, p in ipairs(placed) do
    local py = y + p.line * L.line_h
    d.fit(A.styles.text, p.e.label, x + p.x, py, p.lw + 2, L.line_h)
    d.fit(A.styles[p.style], p.value, x + p.x + p.lw + 3, py, p.vw + 2, L.line_h)
  end
  if rest then d.fit(A.styles.dim, rest, x + tail(), y + (lines - 1) * L.line_h, rw + 2, L.line_h) end
end
S.compare_inline = compare_inline

-- A step's line without the materials (long names would not fit a line).
local function plain_lines(L, route)
  local out = {}
  for _, st in ipairs(route.steps) do
    out[#out + 1] = string.format(L.step_line, st.a.name, st.b.name, st.result.name)
  end
  return out
end

local function tag_of(L, route)
  local n = #route.steps
  local tag = string.format(n == 1 and L.step or L.steps, n)
  if (route.storage or 0) > 0 then tag = tag .. " " .. string.format(L.storage_n, route.storage) end
  return tag
end

S.tag_of = tag_of

-- A list row: the name on the left, the tag on the right, the focus on the row.
local function list_row(d, A, x, y, w, focused, name, tag, dim, indent)
  local L = A.L
  if focused then focus(d, A, x, y, w) end
  local tw = tag and d.measure(A.styles.dim, tag) or 0
  local nx = x + L.cursor_room + (indent or 0)
  put(d, A, dim and "dim" or "text", name, nx, y, w - L.cursor_room - (indent or 0) - tw - L.hint_gap)
  if tag then put_right(d, A, "dim", tag, x, y, w) end
end

-- The lower window of Make: the route (a line a combine) and, in the lines left, what it changes.
local function route_and_compare(d, A, x, y, w, route, cmp)
  local L = A.L
  local lines = plain_lines(L, route)
  local n = math.min(#lines, L.lower_lines - 1)
  for i = 1, n do put(d, A, "text", lines[i], x, y + (i - 1) * L.line_h, w) end
  compare_inline(d, A, x, y + n * L.line_h, w, cmp, L.lower_lines - n)
end

-- Make: the list, the focused row's route and how it compares. `st` is main.lua's state.
function S.draw_make(d, A, view, st)
  if A.look == "classic" then return classic.make(d, A, view, st, S) end
  local L = A.L
  local e = st.flat[st.cur]
  local x, y, w = piece(d, A, view, L.list)
  if st.job then
    put(d, A, "dim", L.planning, x, y, w)
  elseif #st.flat == 0 then
    put(d, A, "dim", L.nothing, x, y, w)
  else
    for i = st.top, math.min(#st.flat, st.top + L.rows - 1) do
      local f = st.flat[i]
      local ry = y + (i - st.top) * L.line_h
      if f.sub then
        local lines = plain_lines(L, f.route)
        list_row(d, A, x, ry, w - L.cue_w, i == st.cur, lines[#lines], tag_of(L, f.route), true, L.indent)
      else
        local name = S.item_name(L, f.row.best.result)
        local tag = tag_of(L, f.row.best)
        if #f.row.others > 0 and st.expanded ~= f.row then tag = tag .. " " .. string.format(L.others, #f.row.others) end
        list_row(d, A, x, ry, w - L.cue_w, i == st.cur, name, tag)
      end
    end
    scroll_cues(d, A, L.list, x - (L.list.pad or L.pad), L.list.w, st.top, L.rows, #st.flat)
  end
  head_window(d, A, view, L.make_head .. "  " .. L.kind_names[st.kind_key], string.format(L.head_right, string.format(L.sort_label, L.sort_names[L.sorts[st.sort]]),
    #st.flat > 0 and string.format(L.count, st.cur, #st.flat) or ""), st.hints)
  local lx, ly, lw = piece(d, A, view, L.lower)
  if e and not st.job then
    route_and_compare(d, A, lx, ly, lw, e.route, st.compare(e.route.result))
  elseif st.info and st.info.truncated then
    put(d, A, "dim", L.incomplete, lx, ly, lw)
  end
end

-- Any weapon, the target picker.
function S.draw_pick(d, A, view, st)
  if A.look == "classic" then return classic.pick(d, A, view, st, S) end
  local L = A.L
  local list = st.targets
  local x, y, w = piece(d, A, view, L.list)
  if #list == 0 then put(d, A, "dim", L.planning, x, y, w) end
  for i = st.top, math.min(#list, st.top + L.rows - 1) do
    list_row(d, A, x, y + (i - st.top) * L.line_h, w - L.cue_w, i == st.cur, list[i].type)
  end
  scroll_cues(d, A, L.list, x - (L.list.pad or L.pad), L.list.w, st.top, L.rows, #list)
  head_window(d, A, view, L.any_head .. "  " .. L.kind_names[st.kind_key], #list > 0 and string.format(L.count, st.cur, #list) or nil, st.hints)
  local lx, ly, lw = piece(d, A, view, L.lower)
  local mat = st.material and st.materials[st.material] or L.any_material
  put(d, A, "text", string.format(L.material_pick, mat), lx, ly, lw)
end

-- Any weapon, the routes to the target: how far along each is and what is still missing.
function S.draw_routes(d, A, view, st)
  if A.look == "classic" then return classic.routes(d, A, view, st, S) end
  local L = A.L
  local title = st.target.type .. (st.target.material and (" " .. st.target.material) or "")
  local x, y, w = piece(d, A, view, L.list)
  if st.job then
    put(d, A, "dim", L.planning, x, y, w)
  elseif #st.routes == 0 then
    put(d, A, "dim", L.no_routes, x, y, w)
  else
    for i = st.top, math.min(#st.routes, st.top + L.rows - 1) do
      local r = st.routes[i]
      list_row(d, A, x, y + (i - st.top) * L.line_h, w - L.cue_w, i == st.cur, string.format(L.ready, r.ready, r.total),
        tag_of(L, r.route), r.ready ~= r.total)
    end
    scroll_cues(d, A, L.list, x - (L.list.pad or L.pad), L.list.w, st.top, L.rows, #st.routes)
  end
  head_window(d, A, view, title, st.note or (st.routes and #st.routes > 0 and string.format(L.count, st.cur, #st.routes) or nil), st.hints)
  local lx, ly, lw = piece(d, A, view, L.lower)
  local r = st.routes and st.routes[st.cur]
  if r and not st.job then
    -- the items the route stands on, two columns, the missing ones grey (and what can be made of what is owned)
    local leaves = S.leaves(r.route)
    local colw = lw / 2
    local per = L.lower_lines
    for i, leaf in ipairs(leaves) do
      if i > per * 2 then
        put(d, A, "dim", string.format(L.more, #leaves - per * 2 + 1), lx + colw * 2 - L.overflow_w, ly + (per - 1) * L.line_h, L.overflow_w)
        break
      end
      local line = S.item_name(L, leaf)
      if leaf.storage then line = line .. " " .. L.storage end
      if leaf.missing then
        local made = st.makeable(leaf)
        if made then line = line .. " " .. string.format(L.makeable, made) end
      end
      local col, row = (i - 1) // per, (i - 1) % per
      put(d, A, leaf.missing and "dim" or "text", line, lx + col * colw, ly + row * L.line_h, colw - L.hint_gap)
    end
  elseif st.info and st.info.truncated then
    put(d, A, "dim", L.incomplete, lx, ly, lw)
  end
end

-- Confirm (and the run's progress under it).
function S.draw_confirm(d, A, view, st)
  if A.look == "classic" then return classic.confirm(d, A, view, st, S) end
  local L = A.L
  local x, y, w = piece(d, A, view, L.page)
  for _, line in ipairs(st.lines or {}) do
    if line.kind == "head" then
      put(d, A, "head", line.text, x, y, w)
    elseif line.kind == "after" then
      y = y + L.gap
      put(d, A, "head", line.text, x, y, L.after_w)
      local ox = x + L.after_w
      for _, o in ipairs(line.options) do
        local style = o.off and "dim" or (o.on and "good" or "text")
        local label = o.on and string.format(L.picked, o.text) or o.text
        local lw = d.measure(A.styles[style], label)
        d.fit(A.styles[style], label, ox, y, lw + 2, L.line_h)
        ox = ox + lw + L.hint_gap
      end
      if line.reason then
        y = y + L.line_h
        put(d, A, "dim", S.reason_text(L, line.reason), x, y, w)
      end
    else
      put(d, A, line.missing and "dim" or "text", line.text, x, y, w)
    end
    y = y + L.line_h
  end
  if st.status then
    y = y + L.gap
    put(d, A, st.status_bad and "bad" or "good", st.status, x, y, w)
    y = y + L.line_h
  end
  -- what the result changes, in the lines left at the bottom of the window
  local bottom = L.page.y + L.page.h - (L.page.pad or L.pad)
  local room = math.floor((bottom - y - L.gap) / L.line_h)
  if room >= 1 then
    compare_inline(d, A, x, bottom - room * L.line_h, w, st.compare(st.route.result), math.min(room, L.compare_lines))
  end
  head_window(d, A, view, L.confirm_head, nil, st.hints) -- (last: its piece sets the left edge for what follows)
end

return S

-- The crafting screens in the modern look, drawn as the modern Items screen is: a section strip, rows (an icon in a ring, the name, a
-- sub line, a tag at the right) and the focused result's card. Colours, text sizes, fonts, the row height and the margin are the modern
-- menus' own, read live from rood.draw.theme(); where the layout sits is the hand-off's frame (rood.game.workshop_screen.frame());
-- the numbers the theme has none for are look.lua's. Nothing here is a colour, a size or a font of its own.
--
-- A draw reads the theme and the frame once (`M.env`) and hands them down: `T` is the theme, `F` the frame, `lay` the layout of the
-- panel's pixels (`M.layout`), `L` the look. Text goes through d.fit, so a long name is condensed to its place, never over it.
local M = {}

-- The seams the tests replace: the theme and frame, the style maker, the game's labels.
M.env = function() return rood.draw.theme(), rood.game.workshop_screen.frame() end
M.style_maker = function(spec) return rood.draw.style(spec) end
M.labels = function() return rood.game.labels() end

-- ---- layout -----------------------------------------------------------------------------------------------------------------

-- The columns in panel pixels: the section strip across the top of the body, the list on the left, the card on the right (`details`:
-- the wider card of Details).
function M.layout(L, T, F, details)
  local u, S = F.unit, T.sizes
  local mx = S.margin_x
  local room = F.w - 2 * mx - L.gap
  local wide = F.w >= L.wide_w
  local card_w = math.min(wide and L.card_w_wide or L.card_w_narrow, room * L.card_share)
  if details then card_w = math.min(wide and L.details_w_wide or L.details_w_narrow, room * L.details_share) end
  local body_y = F.top + L.strip_h + L.strip_gap
  local body_h = F.h - L.bottom - body_y
  local function box(x, y, w, h) return { x = F.x + x * u, y = F.y + y * u, w = w * u, h = h * u } end
  return {
    unit = u,
    row_h = S.row_height * u,
    strip = box(mx, F.top, F.w - 2 * mx, L.strip_h),
    list = box(mx, body_y, room - card_w, body_h),
    card = box(F.w - mx - card_w, body_y, card_w, body_h),
  }
end

-- ---- styles -----------------------------------------------------------------------------------------------------------------

-- Styles are immutable handles and a plugin has at most 256: they are made as a draw needs them, kept while the theme and the scale
-- stay the same, and all dropped when either changes (a new set is made, the old ones let go; a collection when the room runs out).
local cache, cache_n, current = {}, 0, nil

local function make_style(spec)
  local ok, h = pcall(M.style_maker, spec)
  if not ok then
    collectgarbage()
    h = M.style_maker(spec)
  end
  return h
end

local function handle(font, size, tracking)
  local key = font .. "|" .. size .. "|" .. tracking
  local h = cache[key]
  if not h then
    h = make_style({ font = font, size = size, tracking = tracking })
    cache[key] = h
    cache_n = cache_n + 1
  end
  return h
end

-- The draw's styles for this look, theme and scale: `name` (a row's name), `sub` (its sub line), `label` (the small spaced capitals),
-- `data` (numbers and lines), `small` (the Details bars' words), `card_name` (the card's heading), `value` (the card's stat values).
-- Cached by font, size and tracking.
local sig = {} -- what the styles were made for (compared field by field: no table is built per call)

function M.styles(L, T, unit)
  local S, f, C = T.sizes, T.fonts, L.card
  if sig.unit ~= unit or sig.name_size ~= S.name_size or sig.label_size ~= S.label_size or sig.body_size ~= S.body_size
    or sig.fname ~= f.name or sig.flabel ~= f.label or sig.fdata ~= f.data or sig.label_tracking ~= L.label_tracking
    or sig.sub_tracking ~= L.sub_tracking or sig.name_scale ~= C.name_scale or sig.value_scale ~= C.value_scale then
    sig.unit, sig.name_size, sig.label_size, sig.body_size = unit, S.name_size, S.label_size, S.body_size
    sig.fname, sig.flabel, sig.fdata, sig.label_tracking = f.name, f.label, f.data, L.label_tracking
    sig.sub_tracking, sig.name_scale, sig.value_scale = L.sub_tracking, C.name_scale, C.value_scale
    cache, cache_n, current = {}, 0, nil
  end
  if current then return current end
  current = {
    name = handle(f.name, S.name_size * unit, 0),
    sub = handle(f.label, S.label_size * unit, L.sub_tracking),
    label = handle(f.label, S.label_size * unit, L.label_tracking),
    data = handle(f.data, S.body_size * unit, 0),
    small = handle(f.data, S.label_size * unit, 0),
    card_name = handle(f.name, S.name_size * C.name_scale * unit, 0),
    value = handle(f.data, S.body_size * C.value_scale * unit, 0),
  }
  return current
end

function M.cache_size() return cache_n end

function M.drop_styles()
  cache, cache_n, current = {}, 0, nil
  for k in pairs(sig) do sig[k] = nil end
end

-- ---- pieces -----------------------------------------------------------------------------------------------------------------

-- Text in `colour` (a theme colour's name) at its theme opacity.
local function fit(d, T, style, s, x, y, w, h, colour)
  d.fit(style, s, x, y, w, h, T.colors[colour], T.alpha[colour])
end

local function rect(d, T, x, y, w, h, colour)
  d.rect(x, y, w, h, T.colors[colour], T.alpha[colour])
end

local function width(d, style, s) return (d.measure(style, s)) end

-- Text ending at `xr`; returns its width.
local function fit_right(d, T, style, s, xr, y, h, colour, slack)
  local w = width(d, style, s) + slack
  fit(d, T, style, s, xr - w, y, w, h, colour)
  return w
end

-- The label's box height.
local function label_h(L, T, u) return T.sizes.label_size * L.label_h * u end

local function upper(s) return (tostring(s):upper()) end

-- ---- the section strip ------------------------------------------------------------------------------------------------------

-- The sections as Items' chips: the name, its count after it, the lit one (`cur`) in bone with an accent underline.
function M.sections(d, L, T, lay, cur, counts)
  local st = M.styles(L, T, lay.unit)
  local u, s = lay.unit, lay.strip
  local rule = L.rule_w * u
  local ul = L.underline * u
  local lh = s.h - ul - L.slack * u
  local x = s.x
  rect(d, T, s.x, s.y + s.h - rule, s.w, rule, "rule")
  for i, name in ipairs(L.section_names) do
    local on = i == cur
    local nw = width(d, st.label, name) + L.slack * u
    local count = counts and counts[i] and tostring(counts[i]) or nil
    local cw = count and (L.count_gap * u + width(d, st.label, count) + L.slack * u) or 0
    if x + nw + cw > s.x + s.w then break end
    fit(d, T, st.label, name, x, s.y, nw, lh, on and "bone" or "ash")
    if count then fit(d, T, st.label, count, x + nw + L.count_gap * u, s.y, cw - L.count_gap * u, lh, "dim") end
    if on then rect(d, T, x, s.y + s.h - ul, nw + cw, ul, "accent") end
    x = x + nw + cw + L.chip_gap * u
  end
  return x
end

-- The cue that more results are still looked for, at the strip's right end in its label style ("LOOKING" and the cue's dots, the
-- dots in a place of their own so the word stands still); nothing when the chips leave no room (`from`: where they end).
function M.searching(d, L, T, lay, cue, from)
  if not cue then return end
  local st = M.styles(L, T, lay.unit)
  local u, s = lay.unit, lay.strip
  local lh = s.h - L.underline * u - L.slack * u
  local dots = width(d, st.label, L.cue_frames[#L.cue_frames]) + L.slack * u
  local word = upper(L.words.searching)
  local ww = width(d, st.label, word) + L.slack * u
  local x = s.x + s.w - dots - ww - L.count_gap * u
  if x < from then return end
  fit(d, T, st.label, word, x, s.y, ww, lh, "dim")
  fit(d, T, st.label, cue, x + ww + L.count_gap * u, s.y, dots, lh, "dim")
end

-- ---- rows -------------------------------------------------------------------------------------------------------------------

-- One row at `y` in `box` (the list's, or a card's inner width): the focus band, the ring and its icon, the name over the sub line,
-- the storage tag at the right.
local function row(d, L, T, lay, st, r, y, on, box)
  local u, rh = lay.unit, lay.row_h
  box = box or lay.list
  local x0, w = box.x, box.w
  if on then
    d.gradient(x0, y, w, rh, T.colors.accent_soft, T.colors.ground, false, T.alpha.accent_soft)
    rect(d, T, x0, y + L.bar_inset * u, L.bar_w * u, rh - 2 * L.bar_inset * u, "accent")
  end
  local cx, cy = x0 + (L.ring_pad + L.ring_r) * u, y + rh / 2
  if on then d.circle(cx, cy, (L.ring_r + L.glow_extra) * u, T.colors.accent_soft, T.alpha.accent_soft, L.glow_w * u) end
  local ring = on and "accent" or "rule2"
  d.circle(cx, cy, L.ring_r * u, T.colors[ring], T.alpha[ring], L.ring_w * u)
  local ink = r.dim and "dim" or on and "bone" or "ash"
  d.item_icon(r.kind, cx, cy, L.icon_size * u, T.colors[ink], T.alpha[ink], r.icon_sub)
  local right = x0 + w - L.right_pad * u
  if r.storage then
    local tag_w = fit_right(d, T, st.label, L.words.storage_tag, right, cy - label_h(L, T, u) / 2, label_h(L, T, u), "gold", L.slack * u)
    right = right - tag_w - L.tag_gap * u
  end
  local nx = cx + (L.ring_r + L.text_gap) * u
  local nw = math.max(right - nx, 0)
  if r.sub and r.sub ~= "" then
    fit(d, T, st.name, r.name, nx, y + rh * L.name_top, nw, rh * L.name_h, ink)
    fit(d, T, st.sub, r.sub, nx, y + rh * L.sub_top, nw, rh * L.sub_h, (on and not r.dim) and "ash" or "dim")
  else
    fit(d, T, st.name, r.name, nx, y + rh * (1 - L.name_h) / 2, nw, rh * L.name_h, ink)
  end
  rect(d, T, x0, y + rh - L.rule_w * u, w, L.rule_w * u, "rule")
end

-- The list's rows from `top`, whole rows only, `cur` kept in view. `list` holds {name, sub, kind, icon_sub, storage, dim}. Returns the
-- first row shown and how many fit (the caller keeps the first for the next draw and the count for its moves).
function M.rows(d, L, T, lay, list, cur, top)
  local st = M.styles(L, T, lay.unit)
  local vis = math.max(math.floor(lay.list.h / lay.row_h), 1)
  local n = #list
  local last = math.max(n - vis + 1, 1)
  top = math.max(1, math.min(top or 1, last))
  if cur < top then top = cur elseif cur > top + vis - 1 then top = cur - vis + 1 end
  top = math.max(1, math.min(top, last))
  for i = top, math.min(n, top + vis - 1) do
    row(d, L, T, lay, st, list[i], lay.list.y + (i - top) * lay.row_h, i == cur)
  end
  return top, vis
end

-- ---- the card ---------------------------------------------------------------------------------------------------------------

-- The damage type's word, the game's own (its label list is in the order blunt, edged, piercing).
local DAMAGE = { blunt = 1, edged = 2, piercing = 3 }

local function title(s)
  return (tostring(s):gsub("%S+", function(w) return w:sub(1, 1):upper() .. w:sub(2):lower() end))
end

local function damage_word(key)
  local labels = M.labels()
  local i = DAMAGE[key]
  return title(labels and labels.types and i and labels.types[i] or key) -- (Items' own: the game's capitals in title case)
end

-- The Details bars (the Equipment compare card's): for each group of the look (classes, affinities, types) a head and a row a
-- class, affinity or type: its word, a bar of the result's value, the value. The range is the largest value (the result's or the held
-- part's) rounded up to the look's step, the bar runs from the left, or from a centre zero line when a value in the group is negative.
-- A tick marks what the held part has. Returns where the bars end.
local function bars(d, L, T, lay, st, x, xr, y, limit, res, held, labels)
  local D, u = L.details, lay.unit
  local lh = label_h(L, T, u)
  local rh = D.row_h * u
  local top = y
  for _, g in ipairs(D.groups) do
    if not (g.skip and g.skip[res.kind]) then
      local have, was = res[g.key] or {}, held and held[g.key] or {}
      local range, negative = D.range_step, false
      for _, name in ipairs(g.names) do
        local a, b = have[name] or 0, was[name] or 0
        range = math.max(range, math.abs(a), math.abs(b))
        negative = negative or a < 0 or b < 0
      end
      range = math.ceil(range / D.range_step) * D.range_step
      if y + lh + D.head_gap * u + rh > limit + 0.01 then break end
      fit(d, T, st.label, upper(g.head), x, y, xr - x, lh, "dim")
      y = y + lh + D.head_gap * u
      local tx0, tx1 = x + D.label_w * u, xr - D.value_w * u
      local function at(v)
        local frac = negative and 0.5 + 0.5 * v / range or v / range
        return tx0 + (tx1 - tx0) * math.max(0, math.min(frac, 1))
      end
      for i, name in ipairs(g.names) do
        if y + rh > limit + 0.01 then break end
        local v = have[name] or 0
        local cy = y + rh / 2
        local th = D.track_h * u
        fit(d, T, st.small, labels and labels[g.key] and labels[g.key][i] or name, x, y, D.label_w * u, rh, "ash")
        rect(d, T, tx0, cy - th / 2, tx1 - tx0, th, "rule")
        local zero, fin = at(0), at(v)
        if fin ~= zero then rect(d, T, math.min(zero, fin), cy - th / 2, math.abs(fin - zero), th, g.colour) end
        if negative then rect(d, T, zero - D.zero_w * u / 2, cy - D.zero_h * u / 2, D.zero_w * u, D.zero_h * u, "rule2") end
        local hv = held and (was[name] or 0) -- (a held part has a value for every row: none is 0)
        if hv then rect(d, T, at(hv) - D.tick_w * u / 2, cy - D.tick_h * u / 2, D.tick_w * u, D.tick_h * u, "ash") end
        fit_right(d, T, st.small, v < 0 and L.minus .. (-v) or tostring(v), xr, y, rh, "ash", L.slack * u)
        y = y + rh
      end
      y = y + D.group_gap * u
    end
  end
  return math.max(y - D.group_gap * u, top)
end

-- A draw that measures but draws nothing: the card's first pass, to learn how tall its content is.
local probe_d, probe_d_made
local function probe(d)
  if probe_d == d then return probe_d_made end
  local nothing = function() end
  probe_d, probe_d_made = d, setmetatable({
    measure = d.measure,
    glyph_width = d.glyph_width,
    glyph = function(button, _, _, h) return d.glyph_width(button, h) end,
  }, { __index = function() return nothing end })
  return probe_d_made
end

-- The card's content from its top; returns where it ends. Nothing that would run past the card's bottom is drawn.
local function content(d, L, T, lay, st, res, cmp, route, others, extra)
  local u, C, S, box = lay.unit, L.card, T.sizes, lay.card
  local x0, full = box.x + C.pad * u, box.w - 2 * C.pad * u
  local det = extra and extra.details
  local cw = det and (full - L.details.col_gap * u) / 2 or full -- (Details: the card's content in the left column, the bars at the right)
  local limit = box.y + box.h - C.pad * u
  local y = box.y + C.pad * u
  local lh = label_h(L, T, u)
  local line = S.body_size * C.line_h * u
  local gap = C.line_gap * u
  local function room(h) return y + h <= limit + 0.01 end
  local function words(h, s, colour, style, x, w)
    fit(d, T, style or st.data, s, x or x0, y, w or cw, h or line, colour or "ash")
  end

  -- the kind, the storage tag
  local head = extra and extra.head or L.kind_one[res.kind] or ""
  if not (extra and extra.head) and res.category and res.category ~= "" then head = head .. L.words.dot .. res.category end
  local tag_w = 0
  if route and (route.storage or 0) > 0 then
    tag_w = fit_right(d, T, st.label, L.words.storage_tag, x0 + full, y, lh, "gold", L.slack * u) + C.gap * u
  end
  fit(d, T, st.label, upper(head), x0, y, full - tag_w, lh, "ash")
  y = y + lh + C.gap * u
  -- the name
  local nh = S.name_size * C.name_scale * C.name_h * u
  fit(d, T, st.card_name, res.name or "", x0, y, full, nh, "bone")
  y = y + nh + C.name_gap * u
  -- the damage type and material
  local meta = {}
  if res.damage_type then meta[#meta + 1] = damage_word(res.damage_type) end
  if res.material and res.material ~= "" then meta[#meta + 1] = res.material end
  if #meta > 0 then
    fit(d, T, st.label, upper(table.concat(meta, L.words.dot)), x0, y, full, lh, "ash")
    y = y + lh + C.meta_gap * u
  else
    y = y + L.pad_small * u
  end
  local top_cols = y
  -- what a page says of its own (lines under the name)
  for _, e in ipairs(extra and extra.lines or {}) do
    if room(line) then
      words(line, e[1], e[2], st.data)
      y = y + line + gap
    end
  end
  if extra and extra.lines and #extra.lines > 0 then y = y + C.lines_gap * u end -- (air before the bars)
  -- DP and PP
  local bar_h = C.bar_h * u
  local function meter(x, w, label, cur, max, colour)
    fit(d, T, st.label, label, x, y, w * L.meter_label_share, lh, "dim")
    local mw = fit_right(d, T, st.data, " / " .. max, x + w, y, lh, "dim", L.slack * u)
    fit_right(d, T, st.data, tostring(cur or 0), x + w - mw, y, lh, "bone", L.slack * u)
    local by = y + lh + L.pad_small * u
    rect(d, T, x, by, w, bar_h, "rule")
    local frac = max > 0 and math.max(0, math.min((cur or 0) / max, 1)) or 0
    if frac > 0 then rect(d, T, x, by, w * frac, bar_h, colour) end
  end
  if (res.dp_max or 0) > 0 and room(C.bar_block * u) then
    local hw = (cw - C.col_gap * u) / 2
    meter(x0, hw, "DP", res.dp, res.dp_max, "hp")
    if (res.pp_max or 0) > 0 then meter(x0 + hw + C.col_gap * u, hw, "PP", res.pp, res.pp_max, "gold") end
    y = y + (C.bar_block + C.bar_gap) * u
  end
  -- STR / INT / AGL as changes, RANGE / RISK / the damage type
  local vh = S.body_size * C.value_scale * C.value_h * u
  local function cells(labels, values, colours)
    if not room(lh + L.label_gap * u + vh) then return end
    local colw = cw / 3
    for i = 1, 3 do
      local cx = x0 + (i - 1) * colw
      fit(d, T, st.label, labels[i], cx, y, colw - C.col_gap * u / 2, lh, "dim")
      fit(d, T, st.value, values[i], cx, y + lh + L.label_gap * u, colw - C.col_gap * u / 2, vh, colours[i])
    end
    y = y + lh + L.label_gap * u + vh + C.cell_gap * u
  end
  local change = {}
  for _, e in ipairs(cmp or {}) do change[e.key] = e.diff end
  local labels, values, colours = {}, {}, {}
  for i, key in ipairs(L.card_stats) do
    for _, s in ipairs(L.stats) do
      if s[1] == key then labels[i] = s[2] end
    end
    local diff = change[key] or 0
    if diff > 0 then
      values[i], colours[i] = "+" .. diff, "up"
    elseif diff < 0 then
      values[i], colours[i] = L.minus .. (-diff), "down"
    else
      values[i], colours[i] = L.words.none, "dim"
    end
  end
  if cmp then cells(labels, values, colours) end -- (a page with no comparison, the type picker, has no stats to show)
  if res.range ~= nil or res.risk ~= nil or res.damage_type ~= nil then
    cells({ L.words.range, L.words.risk, L.words.damage },
      { res.range ~= nil and tostring(res.range) or L.words.none, res.risk ~= nil and tostring(res.risk) or L.words.none,
        res.damage_type and damage_word(res.damage_type) or L.words.none }, { "bone", "bone", "bone" })
  end
  -- the route: a line a step; the lines under it are kept room
  local foot = 0
  if route and (route.storage or 0) > 0 then foot = foot + 1 end
  if others and others > 0 then foot = foot + 1 end
  if others then foot = foot + 1 end
  local steps = route and route.steps or {}
  if #steps > 0 and room(C.section_gap * u + lh + gap) then
    y = y + C.section_gap * u
    fit(d, T, st.label, L.words.route_head, x0, y, cw, lh, "dim")
    y = y + lh + gap
    local avail = math.floor((limit - y - foot * (line + gap)) / (line + gap) + 0.01)
    local n = #steps
    local more = 0
    if n > avail then n, more = math.max(avail - 1, 0), n - math.max(avail - 1, 0) end
    for i = 1, n do
      local s = steps[i]
      words(line, string.format(L.step_line, s.a.name, s.b.name, s.result.name), "ash")
      y = y + line + gap
    end
    if more > 0 and avail >= 1 then
      words(line, string.format(L.more, more), "dim")
      y = y + line + gap
    end
  end
  -- the storage it takes, the other routes (Right), the original Combine (Start)
  if route and (route.storage or 0) > 0 and room(line) then
    words(line, string.format(L.words.storage_need, route.storage), "gold")
    y = y + line + gap
  end
  -- A pad button and its words: the icon first (`before`) or the words first; a pad with no icon for it gets its name as words.
  local function hint(button, text, before)
    local gh = line * L.hint_glyph
    local ink = "ash"
    local function icon(x)
      local g = d.glyph(button, x, y + line / 2, gh, nil, T.colors[ink], T.alpha[ink])
      if g > 0 then return g end
      local name = L.glyph_text[button]
      local nw = width(d, st.data, name) + L.slack * u
      fit(d, T, st.data, name, x, y, nw, line, ink)
      return nw
    end
    local function say_words(x)
      fit(d, T, st.data, text, x, y, math.max(math.min(width(d, st.data, text) + L.slack * u, x0 + cw - x), 0), line, ink)
      return math.min(width(d, st.data, text) + L.slack * u, x0 + cw - x)
    end
    if before then
      say_words(x0 + icon(x0) + gap)
    else
      icon(x0 + say_words(x0) + gap)
    end
  end
  if others and others > 0 and room(line) then
    hint("right", string.format(L.words.others, others), false)
    y = y + line + gap
  end
  if others and room(line) then
    hint("start", L.words.original, true)
    y = y + line + gap
  end
  local bottom = y - gap
  if det then
    local rx = x0 + cw + L.details.col_gap * u
    local fin = bars(d, L, T, lay, st, rx, x0 + full, top_cols, limit, res, det.held, det.labels)
    local rule = L.rule_w * u
    rect(d, T, rx - L.details.col_gap * u / 2, top_cols, rule, math.max(math.max(bottom, fin) - top_cols, 0), "rule")
    bottom = math.max(bottom, fin)
  end
  return bottom
end

-- The card's panel and its hairlines, as tall as its content (`bottom`, the content's end) and the padding want, never past the body.
local function frame_card(d, L, T, lay, bottom)
  local u, box = lay.unit, lay.card
  local h = math.min(bottom + L.card.pad * u - box.y, box.h)
  rect(d, T, box.x, box.y, box.w, h, "panel")
  local rule = L.rule_w * u
  rect(d, T, box.x, box.y, box.w, rule, "rule")
  rect(d, T, box.x, box.y + h - rule, box.w, rule, "rule")
  rect(d, T, box.x, box.y, rule, h, "rule")
  rect(d, T, box.x + box.w - rule, box.y, rule, h, "rule")
end

-- The result's card: kind and category, the name, the material and damage type, DP / PP, the stats as changes, RANGE / RISK / the damage
-- type, ROUTE (a line a step), the storage it takes, "N other routes" (`others` > 0) and the Start hint (`others` a number: the Make page).
-- `res` the predicted result, `cmp` rood.crafting's comparison with what is worn, `extra` a page's own: `head` (the kind line instead),
-- `lines` ({text, colour} lines under the name).
function M.card(d, L, T, lay, res, cmp, route, others, extra)
  local st = M.styles(L, T, lay.unit)
  frame_card(d, L, T, lay, content(probe(d), L, T, lay, st, res, cmp, route, others, extra))
  content(d, L, T, lay, st, res, cmp, route, others, extra)
end

-- The result's card with the class, affinity and type bars at the right (Details; `lay` from M.layout(L, T, F, true)): `held` the part
-- worn in its place (its values are the ticks), `labels` the game's names (rood.game.labels()).
function M.details(d, L, T, lay, res, held, labels, cmp, route, others, extra)
  local more = { details = { held = held, labels = labels } }
  for k, v in pairs(extra or {}) do more[k] = v end
  return M.card(d, L, T, lay, res, cmp, route, others, more)
end

-- ---- the sort card ---------------------------------------------------------------------------------------------------------

-- `s` in lines of at most `w` panel pixels (a word is never split).
local function wrap(d, style, s, w)
  local lines, line = {}, ""
  for word in tostring(s):gmatch("%S+") do
    local try = line == "" and word or line .. " " .. word
    if line ~= "" and width(d, style, try) > w then
      lines[#lines + 1], line = line, word
    else
      line = try
    end
  end
  if line ~= "" then lines[#lines + 1] = line end
  return lines
end

-- Items' sort card, in the card's place: the head, the criteria as rows (`entries`: {key, label}), the focused one (`cur`) on the focus
-- band, a rule and the focused one's `help` under it. The rows are whole ones from `top` (the window moves only when the focus leaves
-- it); returns the top the draw used, for the next draw.
function M.sort_card(d, L, T, lay, entries, cur, help, top, head)
  local st = M.styles(L, T, lay.unit)
  local u, box, C, Q, S = lay.unit, lay.card, L.card, L.sort, T.sizes
  local x0, w = box.x + C.pad * u, box.w - 2 * C.pad * u
  local lh = label_h(L, T, u)
  local line = S.body_size * Q.help_line_h * u
  local lines = wrap(d, st.data, help or "", w)
  for i = #lines, Q.help_lines + 1, -1 do lines[i] = nil end
  local rh = Q.row_h * u
  local y = box.y + C.pad * u
  local list_y = y + lh + Q.head_gap * u
  local under = (#lines > 0 and (Q.rule_gap + Q.help_gap) * u + #lines * line or 0)
  local avail = box.y + box.h - C.pad * u - under - list_y
  local n = #entries
  local vis = math.max(math.min(math.floor(avail / rh), n), 1)
  top = math.max(1, math.min(top or 1, n - vis + 1))
  if cur < top then top = cur elseif cur > top + vis - 1 then top = cur - vis + 1 end
  top = math.max(1, math.min(top, n - vis + 1))
  local list_end = list_y + vis * rh
  local bottom = list_end + under
  frame_card(d, L, T, lay, bottom)
  fit(d, T, st.label, upper(head or ""), x0, y, w, lh, "ash")
  local nh = S.name_size * C.name_h * u
  for i = top, math.min(n, top + vis - 1) do
    local ry = list_y + (i - top) * rh
    local on = i == cur
    if on then
      d.gradient(box.x + Q.band_inset * u, ry, box.w - (Q.band_inset + Q.band_right) * u, rh, T.colors.accent_soft, T.colors.ground, false,
        T.alpha.accent_soft)
    end
    fit(d, T, st.name, entries[i].label, x0 + Q.row_pad * u, ry + (rh - nh) / 2, w - 2 * Q.row_pad * u, nh, on and "bone" or "ash")
  end
  if n > vis then
    local sw = Q.scroll_w * u
    local sx = box.x + box.w - Q.scroll_gap * u - sw
    local track = vis * rh
    local thumb = track * vis / n
    rect(d, T, sx, list_y, sw, track, "rule")
    rect(d, T, sx, list_y + (track - thumb) * (top - 1) / (n - vis), sw, thumb, "ash")
  end
  if #lines > 0 then
    local ry = list_end + Q.rule_gap * u
    rect(d, T, x0, ry, w, L.rule_w * u, "rule")
    ry = ry + Q.help_gap * u
    for _, text in ipairs(lines) do
      fit(d, T, st.data, text, x0, ry, w, line, "ash")
      ry = ry + line
    end
  end
  return top
end

-- ---- the pages --------------------------------------------------------------------------------------------------------------

-- A word in the list's place (Looking..., Nothing to make here).
local function say(d, L, T, lay, text)
  local st = M.styles(L, T, lay.unit)
  local lh = label_h(L, T, lay.unit)
  fit(d, T, st.label, text, lay.list.x, lay.list.y + L.pad_small * lay.unit, lay.list.w, lh, "ash")
end

-- The row's sub line: the category, the steps, the other routes it has.
local function sub_of(L, S, res, route, others)
  local parts = { res.category and res.category ~= "" and res.category or L.kind_one[res.kind] }
  local n = #route.steps
  parts[#parts + 1] = string.format(n == 1 and L.step or L.steps, n)
  if others and others > 0 then parts[#parts + 1] = others == 1 and L.words.others_row_one or string.format(L.words.others_row, others) end
  return table.concat(parts, L.words.dot)
end

-- The Make rows from the state's flat list (anew when the list or the opened row changes), each made when it is first
-- shown: a big inventory lists hundreds, and the list changes as the search goes.
local function make_rows(L, S, st)
  if st.mrows and st.mrows_flat == st.flat and st.mrows_open == st.expanded then return st.mrows end
  local flat, expanded = st.flat, st.expanded
  local out = setmetatable({}, {
    __len = function() return #flat end,
    __index = function(t, i)
      local f = flat[i]
      if not f then return nil end
      local res = f.route.result
      local r
      if f.sub then
        r = { name = S.route_text(L, f.route), sub = sub_of(L, S, res, f.route), kind = res.kind, icon_sub = res.category,
          storage = (f.route.storage or 0) > 0, dim = true }
      else
        local others = expanded ~= f.row and #f.row.others or 0
        r = { name = S.item_name(L, res), sub = sub_of(L, S, res, f.route, others), kind = res.kind, icon_sub = res.category,
          storage = (f.route.storage or 0) > 0 }
      end
      rawset(t, i, r)
      return r
    end,
  })
  st.mrows, st.mrows_flat, st.mrows_open = out, flat, expanded
  return out
end

-- Any weapon's routes as rows: the pieces the route uses (so the routes tell apart), then how far along it is ("2 of 3 ready") and how
-- long it is; dim unless all are ready.
local function route_rows(L, S, st)
  if st.rrows and st.rrows_src == st.routes then return st.rrows end
  local out = {}
  for i, r in ipairs(st.routes) do
    local res = r.route.result
    local names = {}
    for j, leaf in ipairs(S.leaves(r.route)) do names[j] = S.item_name(L, leaf) end
    local n = #r.route.steps
    out[i] = { name = table.concat(names, " + "),
      sub = string.format(L.ready, r.ready, r.total) .. L.words.dot .. string.format(n == 1 and L.step or L.steps, n), kind = res.kind,
      icon_sub = res.category, storage = (r.route.storage or 0) > 0, dim = r.ready ~= r.total }
  end
  st.rrows, st.rrows_src = out, st.routes
  return out
end

-- The card of the focused result: the sort card while the player sorts, the Details one when asked, else the result's own.
local function result_card(d, L, T, lay, st, res, cmp, route, others, extra)
  if st.sorting then
    local entry = st.sort_entries[st.sorting.cur]
    st.sorting.top = M.sort_card(d, L, T, lay, st.sort_entries, st.sorting.cur, entry and entry.help,
      st.sorting.top, string.format(L.words.sort_head, L.kind_names[st.kind_key] or ""))
  elseif st.details then
    M.details(d, L, T, lay, res, st.held and st.held(res), M.labels(), cmp, route, others, extra)
  else
    M.card(d, L, T, lay, res, cmp, route, others, extra)
  end
end

-- Make: the strip, the rows, the focused result's card.
function M.make(d, A, view, st, S)
  local T, F = M.env()
  if not (T and F) then return end
  local L = A.L
  local lay = M.layout(L, T, F, st.details and not st.sorting)
  local chips = M.sections(d, L, T, lay, st.section, st.counts)
  if st.job then return say(d, L, T, lay, L.words.planning) end
  M.searching(d, L, T, lay, st.cue, chips)
  if #st.flat == 0 then
    return say(d, L, T, lay, st.info and st.info.truncated and L.incomplete or L.words.nothing)
  end
  st.top, st.vis = M.rows(d, L, T, lay, make_rows(L, S, st), st.cur, st.top)
  local e = st.flat[st.cur]
  if e then
    local res = e.route.result
    local others = (not e.sub and st.expanded ~= e.row) and #e.row.others or 0
    result_card(d, L, T, lay, st, res, st.compare(res), e.route, others)
  end
end

-- Any weapon, the type picker: the types of the section's kind, the material at the card.
function M.pick(d, A, view, st, S)
  local T, F = M.env()
  if not (T and F) then return end
  local L = A.L
  local lay = M.layout(L, T, F)
  M.sections(d, L, T, lay, st.section, st.counts)
  local targets = st.targets or {}
  if #targets == 0 then return say(d, L, T, lay, L.words.planning) end
  if not (st.prows and st.prows_src == targets) then
    local out = {}
    for i, t in ipairs(targets) do out[i] = { name = t.type, sub = L.kind_one[t.kind], kind = t.kind } end
    st.prows, st.prows_src = out, targets
  end
  st.top, st.vis = M.rows(d, L, T, lay, st.prows, st.cur, st.top)
  local t = targets[st.cur]
  if t then
    local mat = st.material and st.materials[st.material] or L.any_material
    M.card(d, L, T, lay, { kind = t.kind, name = t.type }, nil, nil, nil,
      { head = L.any_head, lines = { { string.format(L.material_pick, mat), "bone" } } })
  end
end

-- Any weapon, the routes to a type: how far along each is, the focused one's result and what it still needs.
function M.routes(d, A, view, st, S)
  local T, F = M.env()
  if not (T and F) then return end
  local L = A.L
  local lay = M.layout(L, T, F, st.details)
  local chips = M.sections(d, L, T, lay, st.section, st.counts)
  if st.job then return say(d, L, T, lay, L.words.planning) end
  M.searching(d, L, T, lay, st.cue, chips)
  if not st.routes or #st.routes == 0 then return say(d, L, T, lay, st.note or L.no_routes) end
  st.top, st.vis = M.rows(d, L, T, lay, route_rows(L, S, st), st.cur, st.top)
  local r = st.routes[st.cur]
  if r then
    local res = r.route.result
    local lines = {}
    local missing = {}
    for _, leaf in ipairs(S.leaves(r.route)) do
      if leaf.missing then
        local n = st.makeable and st.makeable(leaf) -- (what the bag could make of it: the steps it would take)
        missing[#missing + 1] = S.item_name(L, leaf) .. (n and " " .. string.format(L.makeable, n) or "")
      end
    end
    if st.note then
      lines[#lines + 1] = { st.note, "gold" }
    elseif #missing > 0 then
      lines[#lines + 1] = { string.format(L.missing_fmt, table.concat(missing, ", ")), "gold" }
    end
    result_card(d, L, T, lay, st, res, st.compare(res), r.route, nil, { lines = lines })
  end
end

-- Confirm's content in the card: Requires (a row an item), Result, the After choice, the status. Returns where it ends. A route that
-- is done or stopped has no lines left (what it required is gone): the result and the status.
local function confirm_content(d, L, T, lay, st, S)
  local u, C, card = lay.unit, L.card, lay.card
  local ls = M.styles(L, T, u)
  local lh = label_h(L, T, u)
  local box = { x = card.x + C.pad * u, w = card.w - 2 * C.pad * u }
  local bottom = card.y + card.h - C.pad * u
  local y = card.y + C.pad * u
  fit(d, T, ls.label, upper(L.confirm_head), box.x, y, box.w, lh, "ash")
  y = y + lh + C.gap * u
  local lines = st.lines or {}
  if #lines == 0 and st.route then
    local res = st.route.result
    lines = { { kind = "head", text = L.result }, { kind = "result", name = S.item_name(L, res), part = res } }
  end
  local hh = L.head_h * u
  for _, line in ipairs(lines) do
    if line.kind == "head" then
      if y + hh > bottom then break end
      fit(d, T, ls.label, upper(line.text), box.x, y + (hh - lh) / 2, box.w, lh, "dim")
      y = y + hh
    elseif line.kind == "after" then
      y = y + L.pad_small * u
      if y + hh > bottom then break end
      local x = box.x
      local aw = width(d, ls.label, upper(line.text)) + L.slack * u
      fit(d, T, ls.label, upper(line.text), x, y + (hh - lh) / 2, aw, lh, "dim")
      x = x + aw + L.chip_gap * u
      for _, o in ipairs(line.options) do
        local ow = width(d, ls.data, o.text) + L.slack * u
        if x + ow <= box.x + box.w then
          fit(d, T, ls.data, o.text, x, y + (hh - lh) / 2, ow, lh, o.off and "dim" or (o.on and "bone" or "ash"))
          -- the picked one: bone with an accent underline, as the section strip's lit tab
          if o.on then rect(d, T, x, y + (hh + lh) / 2 + L.pad_small * u / 2, ow, L.underline * u, "accent") end
        end
        x = x + ow + L.chip_gap * u
      end
      y = y + hh
      if line.reason and y + lh <= bottom then
        fit(d, T, ls.sub, S.reason_text(L, line.reason), box.x, y, box.w, lh, "dim")
        y = y + hh
      end
    else
      if y + lay.row_h > bottom then break end
      local part = line.part
      local equipped = part.equipped or (line.kind == "result" and line.tagged ~= nil)
      row(d, L, T, lay, ls, { name = line.name or line.text, sub = equipped and L.words.equipped or nil, kind = part.kind,
        icon_sub = part.category, storage = part.storage, dim = line.missing }, y, false, box)
      y = y + lay.row_h
    end
  end
  if st.status and y + lh <= bottom then
    fit(d, T, ls.label, upper(st.status), box.x, y + L.pad_small * u, box.w, lh, st.status_bad and "down" or "up")
    y = y + L.pad_small * u + lh
  end
  return y
end

-- Confirm (and the run's progress): the list the player came from stays, the card is Confirm's.
function M.confirm(d, A, view, st, S)
  local T, F = M.env()
  if not (T and F) then return end
  local L = A.L
  local lay = M.layout(L, T, F)
  M.sections(d, L, T, lay, st.section, st.counts)
  if #(st.lines or {}) > 0 then -- (not once the route is done: what the list showed is gone)
    local rows
    if st.back_page == "any" then
      rows = st.routes and #st.routes > 0 and route_rows(L, S, st)
    else
      rows = #st.flat > 0 and make_rows(L, S, st)
    end
    if rows then st.top, st.vis = M.rows(d, L, T, lay, rows, st.cur, st.top) end
  end
  frame_card(d, L, T, lay, confirm_content(probe(d), L, T, lay, st, S))
  confirm_content(d, L, T, lay, st, S)
end

return M

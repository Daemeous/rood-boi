-- The modern look (modern.lua) against a recording draw and a fake theme with distinctive colours.
local t = rood.test
local modern = require("modern")
local screens = require("screens")

local L = {}
for k, v in pairs(require("look")) do L[k] = v end
for k, v in pairs(L.modern) do L[k] = v end

-- ---- the fixtures ------------------------------------------------------------------------------------------------------

local COLOR_NAMES = { "ground", "panel", "rule", "rule2", "bone", "ash", "dim", "accent", "accent_soft", "gold", "hp", "mp", "risk", "up", "down" }

local function theme()
  local T = { colors = {}, alpha = {}, sizes = {}, fonts = { name = "theme_name", label = "theme_label", data = "theme_data" } }
  for i, name in ipairs(COLOR_NAMES) do
    T.colors[name] = 0x010203 + (i - 1) * 0x0A0B0C -- (bone = 0x010203 + 4 steps: every one distinct)
    T.alpha[name] = 0.5 + i / 40
  end
  T.colors.bone = 0x010203
  T.colors.ground = 0x030405
  T.sizes = { tab_size = 15, label_size = 11, name_size = 19, body_size = 14.5, hint_size = 12, margin_x = 56, top = 34, tab_height = 44,
    row_height = 46, rail_width = 448, layout_min_w = 720, focus_grow = 0.1 }
  return T
end

local function frame(w, h)
  return { x = 0, y = 0, unit = 240 / (h or 720), w = w or 1280, h = h or 720, top = 160, prompts = 0 }
end

-- A draw that records every call; a letter is 3 panel pixels wide, the prompt icons 8.
local function recorder()
  local calls = {}
  local d = setmetatable({}, { __index = function(_, name)
    if name == "measure" then return function(_, s) return #s * 3, 6 end end
    if name == "glyph_width" then return function() return 8 end end
    if name == "glyph" then
      return function(...)
        calls[#calls + 1] = { name = "glyph", args = { ... } }
        return 8
      end
    end
    if name == "rect" or name == "gradient" or name == "circle" or name == "item_icon" or name == "fit" or name == "text" then
      return function(...) calls[#calls + 1] = { name = name, args = { ... } } end
    end
    error("the modern look drew with d." .. tostring(name))
  end })
  return d, calls
end

local function of(calls, name)
  local out = {}
  for _, c in ipairs(calls) do
    if c.name == name then out[#out + 1] = c.args end
  end
  return out
end

-- the fit calls whose text is `s`
local function texts(calls, s)
  local out = {}
  for _, a in ipairs(of(calls, "fit")) do
    if a[2] == s then out[#out + 1] = a end
  end
  return out
end

-- Styles are made by a counting stub; the cache starts empty.
local function with_styles(fn)
  local made = 0
  local was = modern.style_maker
  modern.style_maker = function(spec)
    made = made + 1
    return { spec = spec, id = made }
  end
  modern.drop_styles()
  local ok, err = pcall(fn, function() return made end)
  modern.style_maker = was
  modern.drop_styles()
  if not ok then error(err, 0) end
end

-- the draw's own theme and frame
local function with_env(T, F, fn)
  local was = modern.env
  modern.env = function() return T, F end
  local ok, err = pcall(fn)
  modern.env = was
  if not ok then error(err, 0) end
end

local function leaf(name, material, extra)
  local it = { kind = "blade", name = name, material = material, record = 1 }
  for k, v in pairs(extra or {}) do it[k] = v end
  return it
end

local function result(name, material, extra)
  local it = { kind = "blade", name = name, material = material, predicted = true }
  for k, v in pairs(extra or {}) do it[k] = v end
  return it
end

local function route_of(steps, r, extra)
  local rt = { steps = steps, result = r, storage = 0 }
  for k, v in pairs(extra or {}) do rt[k] = v end
  return rt
end

local function row_list(n, storage_at)
  local list = {}
  for i = 1, n do
    list[i] = { name = "Name " .. i, sub = "Sub " .. i, kind = (i % 2 == 0) and "shield" or "blade", icon_sub = "Cat" .. i, storage = i == storage_at }
  end
  return list
end

local function inside(c, r, what)
  local eps = 0.01
  local a = c.args
  local x0, y0, x1, y1
  if c.name == "rect" or c.name == "gradient" or c.name == "fit" then
    local x, y, w, h
    if c.name == "fit" then x, y, w, h = a[3], a[4], a[5], a[6] else x, y, w, h = a[1], a[2], a[3], a[4] end
    x0, y0, x1, y1 = x, y, x + w, y + h
  elseif c.name == "circle" then
    local width = a[6] or 0
    x0, y0, x1, y1 = a[1] - a[3] - width * 0.5, a[2] - a[3] - width * 0.5, a[1] + a[3] + width * 0.5, a[2] + a[3] + width * 0.5
  elseif c.name == "item_icon" then
    x0, y0, x1, y1 = a[2] - a[4] / 2, a[3] - a[4] / 2, a[2] + a[4] / 2, a[3] + a[4] / 2
  elseif c.name == "glyph" then
    x0, y0, x1, y1 = a[2], a[3] - a[4] / 2, a[2] + 8, a[3] + a[4] / 2
  else
    return
  end
  t.ok(x0 >= r.x - eps and x1 <= r.x + r.w + eps and y0 >= r.y - eps and y1 <= r.y + r.h + eps,
    string.format("%s: a %s at (%.1f, %.1f)-(%.1f, %.1f) is outside (%.1f, %.1f)-(%.1f, %.1f)%s", what, c.name, x0, y0, x1, y1, r.x, r.y,
      r.x + r.w, r.y + r.h, c.name == "fit" and (" [" .. tostring(a[2]) .. "]") or ""))
end

-- ---- the tests ---------------------------------------------------------------------------------------------------------

t.case("modern rows_have_ring_icon_name_sub", function()
  with_styles(function()
    local T, F = theme(), frame()
    local lay = modern.layout(L, T, F)
    local d, calls = recorder()
    modern.rows(d, L, T, lay, row_list(3), 2, 1)
    local icons = of(calls, "item_icon")
    t.eq(#icons, 3)
    local want = { { "blade", "Cat1" }, { "shield", "Cat2" }, { "blade", "Cat3" } }
    for i, w in ipairs(want) do
      t.eq(icons[i][1], w[1])
      t.eq(icons[i][7], w[2], "the part's category word reaches the icon")
    end
    t.eq(#of(calls, "circle"), 4, "three rings and the focused row's glow")
    for i = 1, 3 do
      t.eq(#texts(calls, "Name " .. i), 1, "name " .. i)
      t.eq(#texts(calls, "Sub " .. i), 1, "sub " .. i)
    end
    -- the focus: ring in accent, the others in rule2; the name in bone, the others in ash
    local rings = of(calls, "circle")
    local accents = 0
    for _, c in ipairs(rings) do
      if c[4] == T.colors.accent then accents = accents + 1 end
    end
    t.eq(accents, 1)
    t.eq(texts(calls, "Name 2")[1][7], T.colors.bone)
    t.eq(texts(calls, "Name 1")[1][7], T.colors.ash)
    -- the focus band: the theme's soft accent to nothing, and the accent bar
    local g = of(calls, "gradient")
    t.eq(#g, 1)
    t.eq(g[1][5], T.colors.accent_soft)
  end)
end)

t.case("modern storage_tag_only_when_storage", function()
  with_styles(function()
    local T = theme()
    local lay = modern.layout(L, T, frame())
    local d, calls = recorder()
    modern.rows(d, L, T, lay, row_list(3, 2), 1, 1)
    local tag = texts(calls, L.words.storage_tag)
    t.eq(#tag, 1)
    t.eq(tag[1][7], T.colors.gold)
  end)
end)

t.case("modern sections_strip_counts", function()
  with_styles(function()
    local T = theme()
    local lay = modern.layout(L, T, frame())
    local d, calls = recorder()
    modern.sections(d, L, T, lay, 2, { 3, 14, 5, 6 })
    t.eq(#L.section_names, 4)
    for i, name in ipairs(L.section_names) do
      local f = texts(calls, name)
      t.eq(#f, 1, name)
      t.eq(f[1][7], i == 2 and T.colors.bone or T.colors.ash, name)
    end
    for _, n in ipairs({ "3", "14", "5", "6" }) do t.eq(#texts(calls, n), 1, "the count " .. n) end
    -- the lit one has the accent underline
    local under = 0
    for _, r in ipairs(of(calls, "rect")) do
      if r[5] == T.colors.accent then under = under + 1 end
    end
    t.eq(under, 1)
  end)
end)

t.case("modern card_values", function()
  with_styles(function()
    local T = theme()
    local lay = modern.layout(L, T, frame())
    local a, b = leaf("Axe", "Iron"), leaf("Mace", "Bronze")
    local m = result("Pick", "Iron")
    local r = result("Hammer", "Hagane", { dp = 40, dp_max = 50, pp = 10, pp_max = 20, range = 3, risk = 2, damage_type = "edged", category = "Sword" })
    local rt = route_of({ { kind = "blade", a = a, b = b, result = m }, { kind = "blade", a = m, b = leaf("Club", "Wood"), result = r } }, r, { storage = 1 })
    local cmp = { { key = "str", label = "STR", diff = 2 }, { key = "agl", label = "AGL", diff = -1 } }
    local d, calls = recorder()
    modern.card(d, L, T, lay, r, cmp, rt, 2)
    local up, down = texts(calls, "+2"), texts(calls, L.minus .. "1")
    t.eq(#up, 1)
    t.eq(up[1][7], T.colors.up)
    t.eq(#down, 1)
    t.eq(down[1][7], T.colors.down)
    -- the bars: DP in hp, PP in gold
    local fills = {}
    for _, rc in ipairs(of(calls, "rect")) do fills[rc[5]] = (fills[rc[5]] or 0) + 1 end
    t.ok(fills[T.colors.hp] and fills[T.colors.gold], "DP and PP bars")
    t.eq(#texts(calls, "40"), 1)
    t.eq(#texts(calls, "3"), 1, "the range")
    t.eq(#texts(calls, "2"), 1, "the risk")
    -- one ROUTE line a step
    t.eq(#texts(calls, L.words.route_head), 1)
    t.eq(#texts(calls, string.format(L.step_line, "Axe", "Mace", "Pick")), 1)
    t.eq(#texts(calls, string.format(L.step_line, "Pick", "Club", "Hammer")), 1)
    t.eq(#texts(calls, string.format(L.words.others, 2)), 1)
    t.eq(#texts(calls, L.words.original), 1)
    t.eq(#texts(calls, string.format(L.words.storage_need, 1)), 1)
    t.eq(#texts(calls, "Hammer"), 1, "the name")
    -- no others, no hint, when the page has none to give (nil)
    local d2, calls2 = recorder()
    modern.card(d2, L, T, lay, r, cmp, rt, nil)
    t.eq(#texts(calls2, L.words.original), 0)
    local d3, calls3 = recorder()
    modern.card(d3, L, T, lay, r, cmp, rt, 0)
    t.eq(#texts(calls3, L.words.original), 1)
    t.eq(#texts(calls3, string.format(L.words.others, 0)), 0)
  end)
end)

-- A Make draw the draw tests share: `n` rows, the cursor on `cur`.
local function make_state(n, cur)
  local flat = {}
  for i = 1, n do
    local r = result("Long Name Of A Very Rare Blade Number " .. i, "Damascus", { dp = 10, dp_max = 20, pp = 1, pp_max = 5, range = 2, risk = 1, damage_type = "edged", category = "Sword" })
    local rt = route_of({ { kind = "blade", a = leaf("A" .. i, "Iron"), b = leaf("B" .. i, "Bronze"), result = r } }, r, { storage = i % 3 == 0 and 1 or 0 })
    flat[i] = { row = { kind = "blade", best = rt, others = {} }, route = rt }
  end
  return { section = 1, counts = { n, 0, 0, 0 }, flat = flat, cur = cur, top = 1, kind_key = "blade", page = "make",
    compare = function() return { { key = "str", label = "STR", diff = 3 } } end }
end

-- the fit calls whose rectangle is inside `r` (a card's box) and whose text is `s`
local function icons_in(calls, r)
  local n = 0
  for _, a in ipairs(of(calls, "item_icon")) do
    if a[2] >= r.x and a[2] <= r.x + r.w and a[3] >= r.y and a[3] <= r.y + r.h then n = n + 1 end
  end
  return n
end

t.case("modern opened_row_lists_its_other_routes", function()
  with_styles(function()
    local st = make_state(2, 1)
    -- Right opened the first row: its routes follow it as sub rows, each its steps in one line
    local row = st.flat[1].row
    local alt = route_of({ { kind = "blade", a = leaf("C", "Iron"), b = leaf("D", "Bronze"), result = st.flat[1].route.result } }, st.flat[1].route.result)
    row.others = { alt }
    st.expanded = row
    st.flat = { st.flat[1], { row = row, route = alt, sub = true }, st.flat[2] }
    local d, calls = recorder()
    with_env(theme(), frame(), function() modern.make(d, { L = L, look = "modern" }, { flavour = "modern" }, st, screens) end)
    t.eq(#texts(calls, string.format(L.route_fmt, "C + D", "Long Name Of A Very Rare Blade Number 1")), 1)
  end)
end)

t.case("modern any_routes_tell_apart_and_hint_what_can_be_made", function()
  with_styles(function()
    local r = result("Scramasax", "Bronze", { dp = 5, dp_max = 9, pp = 1, pp_max = 2, damage_type = "edged" })
    local function mk(a, b) return route_of({ { kind = "blade", a = a, b = b, result = r } }, r) end
    local lost = leaf("Axe", "Iron", { missing = true })
    local r1, r2 = mk(lost, leaf("Mace", "Bronze")), mk(leaf("Club", "Iron"), leaf("Kudi", "Bronze"))
    local st = { section = 4, routes = { { route = r1, ready = 1, total = 2 }, { route = r2, ready = 2, total = 2 } }, cur = 1, top = 1,
      kind_key = "blade", page = "any", sub = "routes", compare = function() return {} end,
      makeable = function(l) return l == lost and 3 or nil end }
    local d, calls = recorder()
    with_env(theme(), frame(), function() modern.routes(d, { L = L, look = "modern" }, { flavour = "modern" }, st, screens) end)
    -- each row is its route's pieces, then how far along it is and how long
    t.eq(#texts(calls, "Iron Axe + Bronze Mace"), 1)
    t.eq(#texts(calls, "Iron Club + Bronze Kudi"), 1)
    t.eq(#texts(calls, "1 of 2 ready" .. L.words.dot .. "1 step"), 1)
    t.eq(#texts(calls, "2 of 2 ready" .. L.words.dot .. "1 step"), 1)
    -- the card says what is missing and what can be made of it
    t.eq(#texts(calls, string.format(L.missing_fmt, "Iron Axe " .. string.format(L.makeable, 3))), 1)
  end)
end)

t.case("modern damage_word_is_title_case", function()
  with_styles(function()
    local r = result("Scramasax", "Bronze", { dp = 5, dp_max = 9, pp = 1, pp_max = 2, damage_type = "edged" })
    local d, calls = recorder()
    with_env(theme(), frame(), function()
      modern.card(d, L, theme(), modern.layout(L, theme(), frame()), r, {}, route_of({}, r), nil, nil)
    end)
    t.eq(#texts(calls, "Edged"), 1)
  end)
end)

t.case("modern sort_card_rows_and_help", function()
  with_styles(function()
    local T = theme()
    local lay = modern.layout(L, T, frame())
    local entries = {}
    for i = 1, 9 do entries[i] = { key = i, label = "Criterion " .. i } end
    local d, calls = recorder()
    modern.sort_card(d, L, T, lay, entries, 9, "Orders the list by this.", 1, "Sort Blades by")
    for i = 1, 9 do t.eq(#texts(calls, "Criterion " .. i), 1, "row " .. i) end
    -- in order, top to bottom
    local last = -1
    for i = 1, 9 do
      local y = texts(calls, "Criterion " .. i)[1][4]
      t.ok(y > last, "row " .. i .. " is under the one before")
      last = y
    end
    t.eq(#texts(calls, "Orders the list by this."), 1, "the focused entry's help")
    t.eq(#texts(calls, "SORT BLADES BY"), 1, "the head")
    t.eq(texts(calls, "Criterion 9")[1][7], T.colors.bone, "the focused row in bone")
    t.eq(texts(calls, "Criterion 8")[1][7], T.colors.ash)
    for _, c in ipairs(calls) do inside(c, lay.card, "sort card") end
    -- more rows than the card has room for: a window with the focus in it, whole rows
    local many = {}
    for i = 1, 40 do many[i] = { key = i, label = "Row " .. i } end
    local d2, calls2 = recorder()
    local top = modern.sort_card(d2, L, T, lay, many, 30, "Help", 1, "Sort")
    t.ok(top > 1 and top <= 30, "the window moved to the focus (" .. tostring(top) .. ")")
    t.eq(#texts(calls2, "Row 30"), 1)
    t.eq(#texts(calls2, "Row 1"), 0)
    t.eq(#texts(calls2, "Help"), 1, "the help stays")
    for _, c in ipairs(calls2) do inside(c, lay.card, "long sort card") end
    -- the window holds still while the focus moves inside it
    local d3 = recorder()
    t.eq(modern.sort_card(d3, L, T, lay, many, 29, "Help", top, "Sort"), top)
  end)
end)

t.case("modern details_bars", function()
  with_styles(function()
    local T = theme()
    local F = frame()
    F.top = 100 -- (the first layout units under the sub-tab strip, as the game has them)
    local lay = modern.layout(L, T, F, true)
    t.ok(lay.card.w > modern.layout(L, T, F).card.w, "Details widens the card")
    local labels = { classes = { "Human", "Beast", "Undead", "Phantom", "Dragon", "Evil" },
      affinities = { "Phys", "Air", "Fire", "Earth", "Water", "Light", "Dark" }, types = { "Blunt", "Edged", "Piercing" } }
    local res = { kind = "shield", name = "Buckler", classes = { human = 3, beast = -2 }, affinities = { fire = 5 }, types = { edged = 4 },
      dp = 10, dp_max = 20 }
    local held = { classes = { human = 1 } }
    local d, calls = recorder()
    modern.details(d, L, T, lay, res, held, labels)
    -- one row for each class, affinity and type
    for _, group in ipairs({ labels.classes, labels.affinities, labels.types }) do
      for _, name in ipairs(group) do t.eq(#texts(calls, name), 1, name) end
    end
    local function fills(colour)
      local out = {}
      for _, r in ipairs(of(calls, "rect")) do
        if r[5] == colour then out[#out + 1] = r end
      end
      return out
    end
    -- the class bars (gold): human +3 to the right of the zero line, beast -2 to its left; the range is 10
    local gold = fills(T.colors.gold)
    local bars = {}
    for _, r in ipairs(gold) do
      if r[3] < lay.card.w and r[4] > 0 then bars[#bars + 1] = r end
    end
    local human, beast
    for _, r in ipairs(bars) do
      if not human then human = r elseif not beast then beast = r end
    end
    t.ok(human and beast, "a bar for the two classes that have a value")
    t.near(human[3] / beast[3], 3 / 2, 0.001, "widths are in proportion to the value")
    -- a zero line, since a value is negative: where the bars meet
    t.near(human[1], beast[1] + beast[3], 0.01, "the bars meet at the zero line")
    local zero = 0
    for _, r in ipairs(of(calls, "rect")) do
      if r[5] == T.colors.rule2 then zero = zero + 1 end
    end
    t.eq(zero, 6, "a zero line on each class row (a value is negative there); the other groups have none")
    -- the held part's tick (ash, thin): a row each (a value it has none for is 0), the class it has 1 in at 1
    local function tick_count(list)
      local n = 0
      for _, r in ipairs(of(list, "rect")) do
        if r[5] == T.colors.ash and r[3] <= L.details.tick_w * lay.unit + 0.001 then n = n + 1 end
      end
      return n
    end
    t.eq(tick_count(calls), 16, "a tick on each of the 6 + 7 + 3 rows")
    -- a held value of 0 is a value: the tick is there, level with the bar's start
    local d0, calls0 = recorder()
    modern.details(d0, L, T, lay, { kind = "blade", name = "Blade", classes = { human = 3 }, affinities = {}, types = {} },
      { classes = { human = 0 } }, labels)
    t.eq(tick_count(calls0), 13, "a held 0 draws its tick (6 + 7 rows; a blade has no type)")
    local d1, calls1 = recorder()
    modern.details(d1, L, T, lay, { kind = "blade", name = "Blade", classes = { human = 3 }, affinities = {}, types = {} }, nil, labels)
    t.eq(tick_count(calls1), 0, "no part held, no tick")
    -- the bars' range from the largest value rounded up to 10: a value of 13 gives 20
    local res2 = { kind = "armor", name = "Plate", classes = { human = 13 }, affinities = {}, types = {} }
    local d2, calls2 = recorder()
    modern.details(d2, L, T, lay, res2, nil, labels)
    local g2 = {}
    for _, r in ipairs(of(calls2, "rect")) do
      if r[5] == T.colors.gold and r[4] > 0 and r[3] < lay.card.w then g2[#g2 + 1] = r end
    end
    t.eq(#g2, 1)
    local track
    for _, r in ipairs(of(calls2, "rect")) do
      if r[5] == T.colors.rule and r[4] == g2[1][4] and r[3] > g2[1][3] then track = r end
    end
    t.ok(track, "the track")
    t.near(g2[1][3] / track[3], 13 / 20, 0.001)
    for _, c in ipairs(calls) do inside(c, lay.card, "details") end
    for _, c in ipairs(calls2) do inside(c, lay.card, "details (no part held)") end
    -- blades have no type page
    local d3, calls3 = recorder()
    modern.details(d3, L, T, lay, { kind = "blade", name = "Blade", classes = {}, affinities = {}, types = { edged = 1 } }, nil, labels)
    t.eq(#texts(calls3, "Edged"), 0)
    t.eq(#texts(calls3, "Human"), 1)
  end)
end)

t.case("modern confirm_card", function()
  with_styles(function()
    local T, F = theme(), frame()
    local lay = modern.layout(L, T, F)
    local a = leaf("Axe", "Iron", { equipped = true })
    local b = leaf("Mace", "Bronze", { storage = true })
    local r = result("Hammer", "Hagane", { dp = 40, dp_max = 50, category = "Sword" })
    local rt = route_of({ { kind = "blade", a = a, b = b, result = r } }, r, { storage = 1 })
    local opts = { reassemble = false, reason = "no_fit" }
    local st = { section = 1, counts = { 1, 0, 0, 0 }, flat = {}, cur = 1, top = 1, page = "confirm", back_page = "make", route = rt,
      lines = screens.confirm_lines(L, rt, opts, "reassemble"), compare = function() return {} end, kind_key = "blade" }
    local d, calls = recorder()
    with_env(T, F, function() modern.confirm(d, { L = L, look = "modern" }, { flavour = "modern" }, st, screens) end)
    local on_card = {}
    for _, c in ipairs(of(calls, "fit")) do on_card[#on_card + 1] = c end
    local re = texts(calls, L.reassemble)
    t.eq(#re, 1)
    t.eq(re[1][7], T.colors.dim, "Reassemble is not available: dim")
    t.eq(#texts(calls, screens.reason_text(L, "no_fit")), 1, "the reason")
    t.eq(texts(calls, L.loose)[1][7], T.colors.bone, "the pick: Leave loose, in bone, no brackets")
    -- the Requires rows: an icon each, the result's too
    t.eq(icons_in(calls, lay.card), 3, "an icon for each of the two leaves and the result")
    t.eq(#texts(calls, L.requires:upper()), 1)
    t.eq(#texts(calls, L.result:upper()), 1)
    t.eq(#texts(calls, "Bronze Mace"), 1)
    t.eq(#texts(calls, L.words.storage_tag), 1, "the storage tag on the part that comes from it")
    t.eq(#texts(calls, "Hagane Hammer, equipped"), 0, "(it will not be worn: reassemble is not available)")
    -- (the strip above the card is Make's too)
    local function card_calls(list)
      local out = {}
      for _, c in ipairs(list) do
        local y = c.name == "fit" and c.args[4] or c.args[2]
        if y >= lay.card.y - 0.01 then out[#out + 1] = c end
      end
      return out
    end
    t.ok(#card_calls(calls) > 10, "the card is drawn")
    for _, c in ipairs(card_calls(calls)) do inside(c, lay.card, "confirm card") end
    -- the status: a stop in down, done in up
    st.status, st.status_bad = L.stops.changed, true
    local d2, calls2 = recorder()
    with_env(T, F, function() modern.confirm(d2, { L = L, look = "modern" }, { flavour = "modern" }, st, screens) end)
    t.eq(texts(calls2, L.stops.changed:upper())[1][7], T.colors.down)
    st.status, st.status_bad, st.lines = L.done, false, {}
    local d3, calls3 = recorder()
    with_env(T, F, function() modern.confirm(d3, { L = L, look = "modern" }, { flavour = "modern" }, st, screens) end)
    t.eq(texts(calls3, L.done:upper())[1][7], T.colors.up)
    for _, c in ipairs(card_calls(calls3)) do inside(c, lay.card, "done card") end
  end)
end)

t.case("modern no_literal_colours", function()
  with_styles(function()
    local T, F = theme(), frame()
    local valid = {}
    for _, v in pairs(T.colors) do valid[v] = true end
    local d, calls = recorder()
    with_env(T, F, function()
      modern.make(d, { L = L, look = "modern" }, { flavour = "modern" }, make_state(5, 2), screens)
    end)
    t.ok(#calls > 20, "something was drawn")
    local at = { rect = { 5 }, gradient = { 5, 6 }, circle = { 4 }, item_icon = { 5 }, fit = { 7 }, glyph = { 6 }, text = { 5 } }
    for _, c in ipairs(calls) do
      for _, i in ipairs(at[c.name] or {}) do
        t.ok(valid[c.args[i]], c.name .. " argument " .. i .. " is a theme colour (" .. tostring(c.args[i]) .. ")")
      end
    end
  end)
end)

t.case("modern layout_fits_narrow_and_wide", function()
  for _, w in ipairs({ 720, 960, 1280 }) do
    with_styles(function()
      local T, F = theme(), frame(w)
      local lay = modern.layout(L, T, F)
      t.ok(lay.list.w > 0 and lay.card.w > 0, w .. ": the columns have room")
      t.ok(lay.list.x + lay.list.w <= lay.card.x, w .. ": the list ends before the card")
      t.near(lay.row_h, T.sizes.row_height * F.unit, 0.001)
      local st = make_state(30, 30)
      local d, calls = recorder()
      local top = modern.rows(d, L, T, lay, (function()
        local out = {}
        for i, f in ipairs(st.flat) do
          out[i] = { name = f.route.result.name, sub = "A very long sub line of words and more words " .. i, kind = "blade", icon_sub = "Sword", storage = true }
        end
        return out
      end)(), 30, 1)
      for _, c in ipairs(calls) do inside(c, lay.list, w .. " rows") end
      t.ok(top > 1, w .. ": the list scrolled to the focus")
      t.eq(#texts(calls, st.flat[30].route.result.name), 1, w .. ": the focused row is drawn")
      local cd, ccalls = recorder()
      local r = st.flat[30].route.result
      local steps = {}
      for i = 1, 12 do steps[i] = { kind = "blade", a = leaf("Alpha" .. i, "Iron"), b = leaf("Beta" .. i, "Iron"), result = r } end
      local rt = route_of(steps, r, { storage = 2 })
      modern.card(cd, L, T, lay, r, { { key = "str", label = "STR", diff = 3 } }, rt, 4)
      for _, c in ipairs(ccalls) do inside(c, lay.card, w .. " card") end
      local sd, scalls = recorder()
      modern.sections(sd, L, T, lay, 4, { 12, 12, 12, 12 })
      for _, c in ipairs(scalls) do inside(c, lay.strip, w .. " strip") end
    end)
  end
end)

t.case("modern draw_without_frame_or_rows", function()
  with_styles(function()
    local T, F = theme(), frame()
    local A = { L = L, look = "modern" }
    -- no frame, or no theme: nothing is drawn, nothing raises
    for _, env in ipairs({ { T, nil }, { nil, F }, { nil, nil } }) do
      local d, calls = recorder()
      with_env(env[1], env[2], function()
        modern.make(d, A, { flavour = "modern" }, make_state(3, 1), screens)
        modern.pick(d, A, { flavour = "modern" }, { section = 4, targets = {}, cur = 1, top = 1, materials = {} , kind_key = "blade" }, screens)
        modern.routes(d, A, { flavour = "modern" }, { section = 4, target = { type = "x" }, cur = 1, top = 1 }, screens)
        modern.confirm(d, A, { flavour = "modern" }, { section = 1, lines = {}, cur = 1, top = 1 }, screens)
      end)
      t.eq(#calls, 0)
    end
    -- a planner still working
    local st = make_state(0, 1)
    st.job = true
    local d, calls = recorder()
    with_env(T, F, function() modern.make(d, A, { flavour = "modern" }, st, screens) end)
    t.eq(#texts(calls, L.words.planning), 1)
    -- a section with no rows
    st.job = nil
    local d2, calls2 = recorder()
    with_env(T, F, function() modern.make(d2, A, { flavour = "modern" }, st, screens) end)
    t.eq(#texts(calls2, L.words.nothing), 1)
    t.eq(#of(calls2, "item_icon"), 0)
    -- the strip is still there
    t.eq(#texts(calls2, L.section_names[1]), 1)
  end)
end)

t.case("modern style_cache_rebuilds_on_change", function()
  with_styles(function(made)
    local T = theme()
    local a = modern.styles(L, T, 0.5)
    local n = made()
    t.ok(n >= 4 and n <= 8, "a frame's styles: " .. n)
    local b = modern.styles(L, T, 0.5)
    t.eq(made(), n, "the same inputs make no handle")
    t.eq(a.name, b.name)
    t.eq(a.label, b.label)
    t.eq(modern.cache_size(), n)
    -- a new unit: new handles, the old ones dropped
    local c = modern.styles(L, T, 0.75)
    t.ok(c.name ~= a.name, "new handles for a new unit")
    t.eq(modern.cache_size(), n, "the cache is the same size")
    -- a new theme size: new handles again
    local T2 = theme()
    T2.sizes.name_size = 24
    local e = modern.styles(L, T2, 0.75)
    t.ok(e.name ~= c.name)
    t.eq(modern.cache_size(), n)
    -- a window drag: many units, the cache never grows
    for i = 1, 300 do modern.styles(L, T, 0.3 + i / 1000) end
    t.eq(modern.cache_size(), n)
    t.eq(made(), n * (300 + 3))
  end)
end)

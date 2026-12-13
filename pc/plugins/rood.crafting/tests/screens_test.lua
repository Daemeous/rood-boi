local t = rood.test
local screens = require("screens")
local L = require("look")
local CL = {}
for k, v in pairs(L) do CL[k] = v end
for k, v in pairs(L.modern) do CL[k] = v end
L = CL -- (the look the screens are given: the strings and the modern look's own values)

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

-- a one-step route: A + B -> R
local function route(a, b, r, extra)
  local rt = { steps = { { kind = a.kind, a = a, b = b, result = r } }, result = r, storage = 0 }
  for k, v in pairs(extra or {}) do rt[k] = v end
  return rt
end

t.case("the strings are the owner's wording", function()
  t.eq(L.requires, "Requires")
  t.eq(L.result, "Result")
  t.eq(L.storage, "(Storage)")
  t.eq(L.storage_n, "(Storage, %dx)")
  t.eq(L.after, "After")
  t.eq(L.reassemble, "Reassemble")
  t.eq(L.loose, "Leave loose")
  t.eq(L.equipped, "%s, equipped")
  t.eq(L.max_steps, 3)
  t.eq(L.sorts[1], "steps")
  t.eq(L.sorts[2], "gain")
  t.eq(L.sorts[3], "type")
end)

t.case("route_text: A + B -> C, a made piece in parentheses", function()
  local a, b = leaf("Axe", "Iron"), leaf("Mace", "Bronze")
  local m = result("Pick", "Iron")
  local c = leaf("Club", "Wood")
  local r = result("Hammer", "Hagane")
  local rt = route(a, b, m)
  rt.steps[2] = { kind = "blade", a = m, b = c, result = r }
  rt.result = r
  local CL2 = { route_fmt = "%s -> %s" }
  t.eq(screens.route_text(CL2, route(a, b, m)), "Axe + Mace -> Pick")
  t.eq(screens.route_text(CL2, rt), "Axe + Mace + Club -> Hammer")
  local d, e = leaf("Bow", "Wood"), leaf("Rod", "Wood")
  local n = result("Staff", "Wood")
  local rt3 = route(a, b, m)
  rt3.steps[2] = { kind = "blade", a = d, b = e, result = n }
  rt3.steps[3] = { kind = "blade", a = m, b = n, result = r }
  rt3.result = r
  t.eq(screens.route_text(CL2, rt3), "Axe + Mace + (Bow + Rod) -> Hammer")
end)

t.case("confirm_lines: Requires, tags, Result; no After line when nothing is assembled", function()
  local a = leaf("Axe", "Iron", { equipped = true })
  local b = leaf("Mace", "Bronze", { storage = true })
  local r = result("Hammer", "Hagane")
  local lines = screens.confirm_lines(L, route(a, b, r), nil, "reassemble")
  t.eq(lines[1].text, "Requires")
  t.eq(lines[2].text, "Iron Axe, equipped")
  t.eq(lines[3].text, "Bronze Mace (Storage)")
  t.eq(lines[4].text, "Result")
  t.eq(lines[5].text, "Hagane Hammer")
  t.eq(#lines, 5)
  for _, line in ipairs(lines) do t.ok(line.kind ~= "after") end
end)

t.case("confirm_lines: the After line, and the worn weapon in the Result", function()
  local a = leaf("Axe", "Iron", { equipped = true, weapon = 1 })
  local b = leaf("Mace", "Bronze")
  local r = result("Hammer", "Hagane")
  local rt = route(a, b, r)
  local lines = screens.confirm_lines(L, rt, { reassemble = true }, "reassemble")
  t.eq(lines[#lines].kind, "after")
  t.eq(lines[#lines].text, "After")
  t.eq(lines[#lines].options[1].text, "Reassemble")
  t.eq(lines[#lines].options[1].on, true)
  t.eq(lines[#lines].options[2].text, "Leave loose")
  t.eq(lines[#lines].options[2].on, false)
  t.eq(lines[5].text, "Hagane Hammer, equipped") -- Reassemble re-equips the old weapon's new blade
  local loose = screens.confirm_lines(L, rt, { reassemble = true }, "loose")
  t.eq(loose[5].text, "Hagane Hammer")
  t.eq(loose[#loose].options[2].on, true)
  -- Reassemble greyed out: the pick is Leave loose, with the reason
  local grey = screens.confirm_lines(L, rt, { reassemble = false, reason = "no_fit" }, "reassemble")
  t.eq(grey[#grey].options[1].off, true)
  t.eq(grey[#grey].options[2].on, true)
  t.eq(grey[#grey].reason, "no_fit")
  t.eq(grey[5].text, "Hagane Hammer")
end)

t.case("compare: signed changes against what is worn", function()
  local labels = { classes = { "HUMAN", "BEAST", "UNDEAD", "PHANTOM", "DRAGON", "EVIL" },
    affinities = { "PHYS", "AIR", "FIRE", "EARTH", "WATER", "LIGHT", "DARK" }, types = { "BLUNT", "EDGED", "PIERCING" } }
  local new = { dp = 50, pp = 10, str = 5, int = 2, agl = 0, classes = { human = 3, beast = 0 }, affinities = { fire = -2 } }
  local worn = { dp = 40, pp = 10, str = 8, int = 2, agl = 0, classes = { human = 1, beast = 0 }, affinities = { fire = 1 } }
  local cmp = screens.compare(L, new, worn, labels)
  local text = {}
  for _, e in ipairs(cmp) do text[#text + 1] = e.label .. screens.signed(L, e.diff) end
  t.eq(table.concat(text, ","), "DP+10,STR-3,HUMAN+2,FIRE-3")
  t.eq(screens.gain(L, cmp), 7)
  -- nothing worn there: every value is a gain
  t.eq(#screens.compare(L, new, nil, labels), 6)
end)

t.case("sorted: steps, gain, type", function()
  local function row(key, kind, steps, storage)
    local rt = { steps = {}, storage = storage or 0 }
    for i = 1, steps do rt.steps[i] = {} end
    return { key = key, kind = kind, best = rt }
  end
  local rows = { row("b", "armor", 2), row("a", "blade", 3), row("c", "shield", 1), row("d", "blade", 1, 1) }
  local function names(list)
    local out = {}
    for _, r in ipairs(list) do out[#out + 1] = r.key end
    return table.concat(out)
  end
  t.eq(names(screens.sorted(rows, "steps", function() return 0 end)), "cdba")
  local gains = { a = 1, b = 9, c = 5, d = 5 }
  t.eq(names(screens.sorted(rows, "gain", function(r) return gains[r.key] end)), "bcda")
  t.eq(names(screens.sorted(rows, "type", function() return 0 end)), "adcb") -- blades, shields, armour
end)

t.case("reason_text: a pre-flight kind or a refusal code", function()
  t.eq(screens.reason_text(L, "changed"), L.stops.changed)
  t.eq(screens.reason_text(L, "missing", "Iron Axe"), "Iron Axe is gone")
  t.eq(screens.reason_text(L, "zzz"), "Stopped: zzz")
end)

-- Every code the runner, the pre-flight and the game's effects can give has its own words (the effects' list is also
-- checked against menu_effects.c by the smoke).
t.case("reason_text: every code has a string", function()
  local codes = { "changed", "not_workshop", "no_fit", "gems", "busy", "cancelled", "workshop", "material", "missing",
    "room", "full", "no_item", "assembled", "equipped", "no_store", "key", "no_combine", "refused" }
  for _, code in ipairs(codes) do
    t.ok(L.stops[code] ~= nil, "no string for " .. code)
    t.ok(not screens.reason_text(L, code, "X"):find("^Stopped"), code .. " is shown raw")
  end
end)

-- compare_inline against a recording draw: a letter is one unit wide, so the boxes' extents are exact
local function recorder()
  local d = { boxes = {} }
  function d.measure(_, s) return #s end
  function d.fit(style, s, x, y, w) d.boxes[#d.boxes + 1] = { style = style, s = s, x0 = x, x1 = x + #s, y = y } end
  return d
end

local function entries(n)
  local cmp = {}
  for i = 1, n do cmp[i] = { label = "STAT" .. i, diff = (i % 2 == 0) and -1 or 1 } end
  return cmp
end

local function overlaps(boxes)
  for i = 1, #boxes do
    for j = i + 1, #boxes do
      local a, b = boxes[i], boxes[j]
      if a.y == b.y and a.x0 < b.x1 and b.x0 < a.x1 then return a.s .. " over " .. b.s end
    end
  end
end

t.case("compare_inline: the count of what does not fit overdraws no entry", function()
  local A = { L = L, styles = { text = "text", dim = "dim", good = "good", bad = "bad" } }
  for _, w in ipairs({ 30, 36, 40, 47, 52, 80 }) do
    for n = 1, 12 do
      local d = recorder()
      screens.compare_inline(d, A, 0, 0, w, entries(n), 2)
      t.eq(overlaps(d.boxes), nil, "w " .. w .. ", " .. n .. " entries")
      for _, b in ipairs(d.boxes) do t.eq(b.x1 <= w + 2, true, "inside the window: " .. b.s) end
    end
  end
  -- 11 entries of 9 units (label, value) on two lines of 40: the count is the last box, after the last entry kept, on line 2
  local d = recorder()
  screens.compare_inline(d, A, 0, 0, 40, entries(11), 2)
  local last = d.boxes[#d.boxes]
  t.eq(last.style, "dim")
  t.eq(last.y, L.line_h)
  t.eq(last.s, string.format(L.more, 11 - (#d.boxes - 1) // 2))
  t.eq(last.x0 > 0, true, "set after an entry, not at the line's start")
  -- everything fits: no count
  local fit = recorder()
  screens.compare_inline(fit, A, 0, 0, 80, entries(4), 2)
  for _, b in ipairs(fit.boxes) do t.eq(b.style ~= "dim", true) end
end)

-- The classic look is the menus' own pieces: rows, hand, the information box; never a text box window, loose rects or stats of its
-- own (the game's panels show them).
local function classic_draw(page, st)
  local CC = {}
  for k, v in pairs(require("look")) do CC[k] = v end
  for k, v in pairs(CC.classic) do CC[k] = v end
  local A = { L = CC, look = "classic", styles = {} }
  local calls = {}
  local d = setmetatable({}, { __index = function(_, name)
    if name == "window" or name == "rect" or name == "text" or name == "fit" or name == "gradient" or name == "stat_bar"
      or name == "menu_int" or name == "text_raw" or name == "value" then
      error("the classic look drew with d." .. name)
    end
    if name == "font_width" then return function(s) return #s * 6 end end
    return function(...) calls[#calls + 1] = { name = name, args = { ... } } end
  end })
  screens["draw_" .. page](d, A, { width = 320, height = 224 }, st)
  return calls
end

t.case("classic make: menu rows, hand and information; no window", function()
  local res = { kind = "blade", name = "Broad Sword", material = "Bronze", raw = "00000200" }
  local rt = { steps = { { a = leaf("Bow", "Bronze"), b = leaf("Axe", "Bronze"), result = res } }, result = res, storage = 0 }
  local st = { kind_key = "blade", sort = 1, top = 1, cur = 1, flat = { { row = { kind = "blade", best = rt, others = {} }, route = rt } } }
  local calls = classic_draw("make", st)
  local kinds, info, edges = {}, nil, {}
  for _, c in ipairs(calls) do
    kinds[c.name] = (kinds[c.name] or 0) + 1
    if c.name == "information" then info = c.args[1] end
    if c.name == "edge" then edges[c.args[1]] = true end
  end
  t.ok(kinds.menu_item >= 2, "the heading and a row are menu rows")
  t.eq(kinds.cursor, 1)
  t.ok(info and info:find("Bow + Axe -> Broad Sword", 1, true), "the route is in the information box")
  t.ok(edges.right, "the list holds the right edge")
end)

t.case("classic confirm: each Requires row has its own part's icon and mark", function()
  -- parts as rood.game.player's bag gives them: a record, its raw (the record as the game stores it: the category is its fourth byte)
  local bow = leaf("Bow", "Wood", { raw = "00000003" })
  local axe = leaf("Axe", "Iron", { raw = "00000005" })
  local res = { kind = "blade", name = "Broad Sword", material = "Bronze", raw = "00000009" }
  local rt = { steps = { { kind = "blade", a = bow, b = axe, result = res } }, result = res, storage = 0 }
  local st = { route = rt, lines = screens.confirm_lines(L, rt, nil, nil), raw_of = function(p) return p.raw end }
  local calls = classic_draw("confirm", st)
  local rows = {}
  for _, c in ipairs(calls) do
    if c.name == "menu_item" and c.args[1].icon and c.args[1].icon > 0 and c.args[1].material then rows[#rows + 1] = c.args[1] end
  end
  t.eq(#rows, 3)
  t.eq(rows[1].icon, 3)
  t.eq(rows[2].icon, 5)
  t.eq(rows[3].icon, 9)
  t.ok(rows[1].material ~= rows[2].material, "Wood and Iron differ")
end)

t.case("classic: an unavailable row is marked unselectable (the game's dim words)", function()
  local res = { kind = "blade", name = "Broad Sword", material = "Bronze", raw = "00000009" }
  local rt = { steps = { { kind = "blade", a = leaf("Bow", "Wood", { raw = "00000003" }), b = leaf("Axe", "Iron", { raw = "00000005" }), result = res } },
    result = res, storage = 0 }
  local lines = screens.confirm_lines(L, rt, nil, nil)
  lines[#lines + 1] = { kind = "after", text = "After", options = { { text = "Reassemble", off = true }, { text = "Leave loose", on = true } } }
  local calls = classic_draw("confirm", { route = rt, lines = lines, raw_of = function(p) return p.raw end })
  local dim, lit
  for _, c in ipairs(calls) do
    local r = c.args[1]
    if c.name == "menu_item" and r.text == "Reassemble" then dim = r end
    if c.name == "menu_item" and r.text and r.text:find("Leave loose", 1, true) then lit = r end
  end
  t.ok(dim and dim.unselectable == 1 and (dim.color or 0) == 0, "the unavailable row sends unselectable = 1, as the game marks one")
  t.ok(lit and (lit.unselectable or 0) == 0, "the available one is not")
  for _, c in ipairs(calls) do
    if c.name == "menu_item" then
      for k in pairs(c.args[1]) do
        t.ok(({ x = 1, y = 1, w = 1, text = 1, icon = 1, material = 1, selected = 1, gradient = 1, color = 1, invert = 1, background = 1, count = 1, max = 1, scroll = 1, outset = 1, unselectable = 1 })[k], "a field d.menu_item knows: " .. k)
      end
    end
  end
end)

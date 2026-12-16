-- The crafting screens in the classic look, from the game's own menu pieces (pc/docs/Extensions.md d.menu_item, d.cursor,
-- d.information, rood.game.workshop_screen): the heading and the blue list rows are the menus' rows by their own emit, the hand
-- is theirs, the item category strip, the DP / PP gauges, the class / affinity / type page and the ORG / EQP numbers are the
-- Items and Equip screens' own (the screen hands the focused result's record to them: main.lua `sync`), and the words are the
-- information box's. No text box window (that is the dialogue's box, not a menu piece). Every place is look.lua's.
local C = {} -- (C.S: screens.lua, set when it loads)

-- ---- pieces -----------------------------------------------------------------------------------------------------------

local function item(d, g, y, text, extra)
  local row = { x = g.x, y = y, w = g.w, text = text, icon = g.icon, material = g.material, gradient = g.gradient or 0,
    background = g.background or 0, selected = 0 }
  if extra then
    for k, v in pairs(extra) do row[k] = v end
  end
  d.menu_item(row)
end

-- A row's text kept inside the game's row (31 glyphs): a long name ends in L.ellipsis.
local function clip(L, s, n)
  n = n or 31
  if (utf8.len(s) or #s) <= n then return s end
  return s:sub(1, utf8.offset(s, n - #L.ellipsis + 1) - 1) .. L.ellipsis
end

local function title(d, A, text)
  local g = A.L.title
  d.edge(g.side)
  item(d, g, g.y, clip(A.L, text), { selected = 1 })
end

local function heading(d, A, text)
  local g = A.L.heading
  d.edge(g.side)
  item(d, g, g.y, clip(A.L, text, 22), { selected = 1, color = g.color })
end

-- The list's rows, the focused one lit with the hand on it. `rows` {text, icon?, material?, dim?, count?}, `top` the first shown, `cur`.
-- `count` is the number at the row's right end (the game's item count place); the first and last row shown carry the game's scroll
-- arrows when there are rows above or below.
-- (`total`: the rows the list holds, when `rows` has only the shown ones)
local function list(d, A, rows, top, cur, total)
  local L = A.L
  local g = L.list
  total = total or #rows
  d.edge(g.side)
  local n = math.min(total, top + L.rows - 1)
  for i = top, n do
    local r = rows[i]
    local y = g.y + (i - top) * g.step
    local scroll = (i == top and top > 1) and 1 or (i == n and n < total) and 2 or 0 -- (up / down: vs_battle_menuItemScrollable)
    item(d, g, y, clip(L, r.text), { selected = i == cur and 1 or 0, gradient = i == cur and g.gradient or 0,
      icon = r.icon or g.icon, material = r.material or 0, unselectable = r.dim and 1 or 0, count = r.count or 0, scroll = scroll })
    if i == cur then d.cursor(g.x + L.hand.dx, y + L.hand.dy) end
  end
end

-- ---- the information band ---------------------------------------------------------------------------------------------

-- `text` cut into lines no wider than the room, in the information box's font (the words kept whole).
local function wrap(d, text, g)
  local words, lines, line = {}, {}, {}
  for word in text:gmatch("%S+") do words[#words + 1] = word end
  local function width(list) return d.font_width(table.concat(list, " "), 0) end
  local function flush()
    lines[#lines + 1] = table.concat(line, " ")
    line = {}
  end
  for _, word in ipairs(words) do
    line[#line + 1] = word
    if width(line) > g.width and #line > 1 then
      table.remove(line)
      flush()
      line[#line + 1] = word
    end
  end
  if #line > 0 then flush() end
  -- a last line of one word under a long one: the word before it comes down too, when both lines still fit
  local n = #lines
  if n >= 2 and not lines[n]:find(" ", 1, true) then
    local prev = {}
    for word in lines[n - 1]:gmatch("%S+") do prev[#prev + 1] = word end
    if #prev >= 3 then
      local moved = table.remove(prev)
      local first, second = table.concat(prev, " "), moved .. " " .. lines[n]
      if d.font_width(first, 0) <= g.width and d.font_width(second, 0) <= g.width then
        lines[n - 1], lines[n] = first, second
      end
    end
  end
  return lines
end

-- The line shortened until it fits, ending in L.ellipsis.
local function shorten(d, L, line, width)
  if d.font_width(line, 0) <= width then return line end
  while #line > 1 and d.font_width(line .. L.ellipsis, 0) > width do
    line = line:sub(1, (utf8.offset(line, -1) or #line) - 1)
  end
  return line .. L.ellipsis
end

-- The words under INFORMATION: each paragraph starts a line and wraps by the box's width; what does not fit its two lines is cut
-- after the last one. `keep` is a paragraph that is never left out (the storage need), `extras` candidates (one set of words each, in
-- order) of which the first that fits the lines still free is added (the step count, the pad's controls). While the game's sort list is
-- open it has the box (its criterion's description).
local function info(d, A, paragraphs, keep, extras)
  if rood.game.workshop_screen.sorting() then return end
  local L = A.L
  local g = L.info
  local out, tail = {}, {}
  if keep then tail = wrap(d, keep, g) end
  for _, text in ipairs(paragraphs) do
    for _, line in ipairs(wrap(d, text, g)) do out[#out + 1] = line end
  end
  local room = math.max(g.lines - #tail, 0)
  if #out > room then
    while #out > room do out[#out] = nil end
    if #out > 0 then out[#out] = shorten(d, L, out[#out] .. L.ellipsis, g.width) end
    C.S.close_cut(out, L.ellipsis) -- (a parenthesis whose close was cut off)
  else
    for _, text in ipairs(extras or {}) do
      local lines = wrap(d, text, g)
      if #out + #lines <= room then
        for _, line in ipairs(lines) do out[#out + 1] = line end
        break
      end
    end
  end
  for _, line in ipairs(tail) do out[#out + 1] = line end
  if #out > 0 and not keep then
    local last = shorten(d, L, out[#out], g.width)
    if last ~= out[#out] then
      out[#out] = last
      C.S.close_cut(out, L.ellipsis)
    end
  end
  d.information(table.concat(out, "\n"))
end

-- ---- the pages ----------------------------------------------------------------------------------------------------------

-- The game's row icon of a part (its menu's rule, 2D10.c: a blade its category, a shield its own, armour its limb's + 14) from its raw
-- record (hex: the category is the fourth byte), and its material mark (1 Wood .. 7 Damascus).
local function icon_of(L, kind, raw)
  if kind == "shield" then return L.icons.shield end
  local category = raw and tonumber(raw:sub(7, 8), 16) or nil
  if not category then return L.icons[kind] end
  return kind == "armor" and category + L.icons.armor_base or category
end

local function material_of(L, name)
  for i, m in ipairs(L.materials) do
    if m == name then return i end
  end
  return 0
end

local function row_of(S, A, kind, name, raw, material)
  local L = A.L
  return { text = name, icon = icon_of(L, kind, raw), material = material_of(L, material) }
end

-- A heading's words and, while more results are still looked for, the cue after them (look.lua cue_frames: the title bar's
-- own font, so the cue is the menu's).
local function with_cue(st, text)
  if st.cue and not st.job then return text .. " " .. st.cue end
  return text
end

-- The section's heading: its title bar's words, as the game names a screen and its category.
local function section_heading(d, A, st)
  heading(d, A, with_cue(st, string.format(A.L.title_fmt, A.L.kind_names[st.kind_key])))
end

function C.make(d, A, view, st, S)
  local L = A.L
  section_heading(d, A, st)
  if st.job then
    info(d, A, { L.planning })
    return
  end
  if #st.flat == 0 then
    info(d, A, { L.nothing }, nil, { L.controls })
    return
  end
  local rows = {} -- (the shown ones only: a big inventory lists hundreds, and this runs every frame)
  for i = st.top, math.min(#st.flat, st.top + L.rows - 1) do
    local f = st.flat[i]
    if f.sub then
      rows[i] = { text = string.rep(" ", 2) .. S.route_text(L, f.route), icon = L.icons.route, dim = true, count = #f.route.steps }
    else
      local name = S.item_name(L, f.row.best.result)
      local r = f.row.best.result
      rows[i] = row_of(S, A, f.row.kind, name, r.raw, r.material)
      rows[i].count = #f.row.best.steps
    end
  end
  list(d, A, rows, st.top, st.cur, #st.flat)
  local e = st.flat[st.cur]
  if e then
    local others = #e.row.others
    local tag = S.tag_of(L, e.route)
    if others > 0 and not e.sub then tag = tag .. ", " .. string.format(L.others_info, others) end
    local extras = { tag .. " / " .. L.controls, L.controls, tag }
    if (e.route.storage or 0) > 0 then
      info(d, A, { S.route_text(L, e.route) }, tag)
    else
      info(d, A, { S.route_text(L, e.route) }, nil, extras)
    end
  elseif st.info and st.info.truncated then
    info(d, A, { L.incomplete })
  end
end

function C.pick(d, A, view, st, S)
  local L = A.L
  heading(d, A, string.format(L.heading_fmt, L.any_head, string.format(L.count, st.cur, #st.targets)))
  local rows = {}
  for i, t in ipairs(st.targets) do rows[i] = row_of(S, A, t.kind, t.type, st.target_raw(t), nil) end
  if #rows == 0 then
    info(d, A, { L.planning })
    return
  end
  list(d, A, rows, st.top, st.cur)
  local mat = st.material and st.materials[st.material] or L.any_material
  info(d, A, { string.format(L.material_pick, mat) })
end

function C.routes(d, A, view, st, S)
  local L = A.L
  local target = st.target
  heading(d, A, with_cue(st, target.type .. (target.material and (" " .. target.material) or "")))
  if st.job then
    info(d, A, { L.planning })
    return
  end
  if not st.routes or #st.routes == 0 then
    info(d, A, { st.note or L.no_routes })
    return
  end
  local rows = {}
  for i, r in ipairs(st.routes) do
    rows[i] = { text = string.format(L.ready, r.ready, r.total), icon = L.icons.route, dim = r.ready ~= r.total }
  end
  list(d, A, rows, st.top, st.cur)
  local r = st.routes[st.cur]
  if r then
    local missing = {}
    for _, leaf in ipairs(S.leaves(r.route)) do
      if leaf.missing then missing[#missing + 1] = S.item_name(L, leaf) end
    end
    local paragraphs = {}
    if st.note then
      paragraphs[1] = st.note
    elseif #missing > 0 then
      paragraphs[1] = string.format(L.missing_fmt, table.concat(missing, ", "))
    else
      paragraphs[1] = S.tag_of(L, r.route)
    end
    info(d, A, paragraphs)
  end
end

function C.confirm(d, A, view, st, S)
  local L = A.L
  title(d, A, string.format(L.title_fmt, L.confirm_head))
  local rows, tagged, fetched = {}, {}, 0
  for _, line in ipairs(st.lines or {}) do
    if line.kind == "head" then
      rows[#rows + 1] = { text = line.text, title = true }
    elseif line.kind == "after" then
      rows[#rows + 1] = { text = line.text, title = true }
      for _, o in ipairs(line.options) do
        local label = o.on and string.format(L.picked, o.text) or o.text
        rows[#rows + 1] = { text = label, dim = o.off, icon = 0 }
      end
    else
      -- (the name only: what a part is tagged with, stored or worn, is said under INFORMATION; each row's icon and mark are its
      -- own part's)
      rows[#rows + 1] = { text = line.name or line.text, dim = line.missing, icon = icon_of(L, line.part.kind, st.raw_of(line.part)),
        material = material_of(L, line.part.material) }
      -- (what is fetched from the container is said first: the words run out after two lines)
      if line.tagged then
        table.insert(tagged, line.part.storage and (fetched + 1) or #tagged + 1, line.tagged)
        fetched = fetched + (line.part.storage and 1 or 0)
      end
    end
  end
  local g = L.list
  d.edge(g.side)
  -- Rows run no lower than the INFORMATION band: a route of many steps keeps the heads, the Result and the After choices, and says
  -- how many of the Requires rows it leaves out.
  local excess = #rows - L.confirm_rows
  if excess > 0 then
    -- (the Requires rows are the first block of item rows: the Result's one follows its head)
    local block = {}
    for i = 2, #rows do
      if rows[i].title then break end
      block[#block + 1] = i
    end
    local drop = math.min(excess + 1, #block - 1)
    if drop > 1 then
      for k = 1, drop do table.remove(rows, block[#block - k + 1]) end
      table.insert(rows, block[#block - drop + 1], { text = string.format(L.more_n, drop), icon = 0, dim = true })
    end
  end
  for i, r in ipairs(rows) do
    local y = g.y + (i - 1) * g.step
    if r.title then
      item(d, L.section, y, clip(L, r.text), { selected = 1, color = L.section.color })
    else
      item(d, g, y, clip(L, r.text), { gradient = 0, icon = r.icon or g.icon, material = r.material or 0, unselectable = r.dim and 1 or 0 })
    end
  end
  local paragraphs = {}
  if st.status then
    paragraphs[1] = st.status
  else
    if #tagged > 0 then paragraphs[1] = table.concat(tagged, "; ") end
    for _, line in ipairs(st.lines or {}) do
      if line.kind == "after" and line.reason then paragraphs[#paragraphs + 1] = S.reason_text(L, line.reason) end
    end
  end
  info(d, A, paragraphs)
end

return C

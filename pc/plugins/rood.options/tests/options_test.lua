-- rood.options' tests (rood_rpc.py lua-test --plugin rood.options; lua_smoke runs them with the
-- others). The pages against the settings catalog (rood.settings.list: every row the catalog
-- shows now, with its home page), what each screen shows, and values read through a page.
local t = rood.test
local ids = { "gameplay", "walls_cut", "walls_fade", "see_player", "walls_circle", "display", "graphics", "audio",
  "interface", "controls", "bindings" }

local function setting_rows(page, where)
  local out = {}
  for _, r in ipairs(rood.menu.rows("rood.options/" .. page, where) or {}) do
    if r.form == "setting" then out[#out + 1] = r.id end
  end
  return out
end

t.case("the pages: stable ids, the Option screen's order, the Walls choices' pages under Gameplay, Bindings under Controls", function()
  local core = {}
  for _, p in ipairs(rood.menu.pages()) do
    if p.source == "rood.options" then core[#core + 1] = p end
  end
  t.eq(#core, #ids + 1) -- and the Plugins page after them
  t.eq(core[#ids + 1].id, "rood.options/plugins")
  for i, id in ipairs(ids) do
    t.eq(core[i].id, "rood.options/" .. id)
  end
  for i = 2, 5 do
    t.eq(core[i].parent, "rood.options/gameplay")
    t.eq(core[i].depth, 1)
  end
  t.eq(core[11].parent, "rood.options/controls")
  t.eq(core[11].depth, 1)
  t.eq(core[1].group, "system")
end)

-- the See-through circle's look rows that Graphics shows too, after the silhouettes' own: the same settings
local silhouette_look = "occlusion_style,occlusion_radius,occlusion_softness,occlusion_dither_scale,"
  .. "occlusion_dither_density,occlusion_dither_animate"

t.case("every catalog row at home on exactly one page, in the catalog's order; Graphics also shows the silhouettes' look", function()
  local want, seen, home = {}, {}, {}
  for _, s in ipairs(rood.settings.list()) do
    if s.source == "system" then
      want[s.page] = want[s.page] or {}
      table.insert(want[s.page], s.id)
      home[s.id] = s.page
    end
  end
  for _, page in ipairs(ids) do
    local got, away = {}, {}
    for _, id in ipairs(setting_rows(page, "all")) do
      if home[id] == page then got[#got + 1] = id else away[#away + 1] = id end
    end
    t.eq(table.concat(got, ","), table.concat(want[page] or {}, ","), page)
    t.eq(table.concat(away, ","), page == "graphics" and silhouette_look or "", page .. ": rows away from home")
    for _, id in ipairs(got) do
      t.ok(not seen[id], id .. " at home on one page only")
      seen[id] = true
    end
  end
  for _, id in ipairs(setting_rows("graphics", "all")) do
    if id == "occlusion_style" then break end
    t.ok(home[id] == "graphics", "the look after the silhouettes' own rows: " .. id)
  end
  for page in pairs(want) do
    t.ok(rood.menu.rows("rood.options/" .. page), "home page " .. page .. " is a page")
  end
end)

t.case("the classic screen: no game options, Bindings by a link", function()
  local gameplay = table.concat(setting_rows("gameplay", "classic"), ",")
  t.ok(not gameplay:find("puzzle_mode") and not gameplay:find("map"), "game options left out: " .. gameplay)
  t.ok(table.concat(setting_rows("gameplay", "modern"), ","):find("puzzle_mode"), "the modern screen shows them")
  local links = {}
  for _, r in ipairs(rood.menu.rows("rood.options/gameplay", "classic")) do
    if r.kind == "link" then links[#links + 1] = r.page end
  end
  t.eq(table.concat(links, ","), "rood.options/walls_cut,rood.options/walls_fade,rood.options/see_player,"
    .. "rood.options/walls_circle", "Gameplay links to each Walls choice's page")
  local controls = rood.menu.rows("rood.options/controls", "classic")
  local last = controls[#controls]
  t.eq(last.kind, "link")
  t.eq(last.page, "rood.options/bindings")
  t.ok(last.enabled)
  local modern = rood.menu.rows("rood.options/controls", "modern")
  t.eq(modern[#modern].id, "vibration")
end)

t.case("values read through a page follow the setting", function()
  local function text()
    for _, r in ipairs(rood.menu.rows("rood.options/controls")) do
      if r.id == "qol_map_invert" then return r.text end
    end
  end
  local before = rood.settings.get("qol_map_invert")
  rood.settings.set("qol_map_invert", not before)
  t.eq(text(), before and "Off" or "On")
  rood.settings.set("qol_map_invert", before)
  t.eq(text(), before and "On" or "Off")
end)

t.case("the Plugins page lists the optional plugins only, one switch each", function()
  local want = {}
  for _, p in ipairs(rood.plugins.list()) do
    if p.optional then want[#want + 1] = "plugin:rood.options/on_" .. p.id:gsub("[^%w]", "_") end
  end
  local got = {}
  for _, r in ipairs(rood.menu.rows("rood.options/plugins", "all") or {}) do
    if r.form == "setting" then got[#got + 1] = r.id end
  end
  t.eq(table.concat(got, ","), table.concat(want, ","))
  for _, id in ipairs(got) do
    t.ok(not id:find("rood_options") and not id:find("rood_classic"), id)
  end
end)

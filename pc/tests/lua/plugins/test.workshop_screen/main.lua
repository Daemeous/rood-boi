-- A workshop screen for crafting_smoke: it draws a label, counts the pad's edges, goes back on Circle and hands the
-- original Combine back on Square. A route of effects (route = {{name, args}, ...}) runs one step per tick while `go` > 0
-- (the smoke sets both from the RPC); `done` counts the steps that ran ok, `last` is the last step's result, `ran` any step.
LABEL = "WORKSHOP SCREEN FIXTURE"
opened, closed, looks, shown = 0, 0, {}, false
presses = {}  -- button name -> edges seen
cross = 0
route, go, done, ran, last = nil, 0, 0, 0, ""
prompt_now, criteria_now, many_now, many, criteria = false, false, false, nil, nil  -- the smoke sets prompt_now / criteria_now: tick runs the call once; criteria: #sort_criteria("blade"), and the first name
ticks = 0  -- tick() calls (the smoke checks there is one a frame)

local style = rood.draw.style { font = "menu", size = 7, color = 0xFFFFFF }
local theme_style = rood.draw.style { font = "theme_label", size = 7, color = 0xFFFFFF }
probe, theme = false, nil  -- probe: draw a circle, an item icon and a theme-font fit (modern only); theme: rood.draw.theme()

local function draw(d, view)
  if not shown then return end
  d.fit(style, LABEL .. " " .. cross, 8, 60, 300, 12)
  if probe and view.flavour == "modern" then
    theme = rood.draw.theme()
    d.circle(100, 100, 6, 0xFFFFFF, 1)
    d.item_icon("armor", 120, 100, 12, 0xFFFFFF, 1, "Helm")
    d.fit(theme_style, "THEME LABEL", 8, 80, 100, 12)
  end
end

rood.registry.register("menu.workshop_screen", "test.workshop_screen/screen", {
  open = function(look)
    opened = opened + 1
    looks[#looks + 1] = look
    shown = true
    back, classic = false, false
    rood.draw.panel(draw, { classic = true })
  end,
  button = function(name)
    presses[name] = (presses[name] or 0) + 1
    if name == "cross" then cross = cross + 1 end
    if name == "circle" then back = true end
    if name == "square" then classic = true end
  end,
  tick = function()
    ticks = ticks + 1
    if prompt_now then
      prompt_now = false
      rood.game.workshop_screen.prompts({{"circle", "Select"}, {"l2", "r2", "Section"}}, {"Blades"})
    end
    if many_now then
      many_now = false
      local list = {}
      for i = 1, 5 do list[i] = {"l2", "r2", "Prompt " .. i} end
      many = pcall(rood.game.workshop_screen.prompts, list, {"A", "B", "C"})
    end
    if criteria_now then
      criteria_now = false
      local list = rood.game.workshop_screen.sort_criteria("blade")
      criteria = {#list, list[1].name, list[1].help, list[1].stat}
    end
    if route and go > 0 and done < #route then
      go = go - 1
      local step = route[done + 1]
      local ok, code = rood.game.effect.run(step[1], step[2])
      ran = ran + 1
      last = tostring(ok) .. "," .. tostring(code)
      if ok then done = done + 1 end
    end
    if back then back = false return "back" end
    if classic then classic = false return "classic" end
    return "running"
  end,
  close = function()
    closed = closed + 1
    shown = false
    route = nil
    rood.draw.panel(nil)
  end,
})

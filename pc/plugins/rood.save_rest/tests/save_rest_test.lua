local t = rood.test
local words = require("words")
local ID = "plugin:rood.save_rest/save_anywhere"

local function state() return rood.registry.get("menu.data_save", "rood.save_rest/save").data.state() end

t.case("the switch is off, and nothing is offered", function()
  t.eq(rood.settings.get(ID), false)
  t.eq(select("#", state()), 1)
  t.eq(state(), nil)
end)

t.case("on, it answers what the core says, with words when it refuses", function()
  rood.settings.set(ID, true)
  local ok, line = state()
  rood.settings.set(ID, false)
  local safe, code = rood.game.save_safe()
  t.eq(ok, safe)
  t.eq(line, not safe and words.reasons[code] or nil)
end)

t.case("the words fit the menu's line", function()
  for code, line in pairs(words.reasons) do
    t.ok(#line > 0 and #line <= 50, code)
  end
end)

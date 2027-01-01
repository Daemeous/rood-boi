-- Save and rest: DATA > Save away from a save point, and autosaves. Whether a moment is safe is the core's answer (rood.game.save_safe):
-- this file only offers a save, asks for one and says why not (words.lua).
local M = {}

M.words = require("words")

local anywhere = rood.settings.define("save_anywhere", { type = "boolean", default = false, label = "Save anywhere",
  help = "Data > Save works in any room without enemies. Where it cannot, it says why." })
local autosave = rood.settings.define("autosave", { type = "boolean", default = false, label = "Autosave",
  help = "Saves by itself when a room is cleared of enemies and on entering one without any. Your own saves are never replaced." })
local auto_slots = rood.settings.define("auto_slots", { type = "number", default = 3, min = 1, max = 20, step = 1,
  label = "Autosaves kept", help = "How many autosaves each game you play keeps. A new one replaces its oldest, but not the one you continued from: with 1, that one stays beside the new one." })
M.settings = { save_anywhere = anywhere, autosave = autosave, auto_slots = auto_slots }

M.page = rood.menu.page {
  id = "save_rest", title = "Save and rest",
  help = "Saving away from save points, and autosaves.",
  rows = { anywhere, autosave, auto_slots },
}

rood.registry.register("menu.data_save", "rood.save_rest/save", {
  state = function()
    if not rood.settings.get(anywhere) then return nil end
    local ok, code = rood.game.save_safe()
    if ok then return true end
    return false, M.words.reasons[code] or M.words.other
  end,
})

rood.on("room.clear", function(e)
  if e.cause ~= "loaded" and rood.settings.get(autosave) then -- (what was just loaded is a save already)
    rood.game.effect.run("save.auto", { slots = math.tointeger(rood.settings.get(auto_slots)) })
  end
end)
local failing = false -- told once, until one is written or the switch turned
rood.settings.on_change(autosave, function(on)
  failing = false
  if not on then rood.game.effect.run("save.auto", { slots = 0 }) end -- (the one still waiting)
end)
rood.on("save.written", function()
  failing = false
  rood.hud.notice(M.words.saved)
end)
rood.on("save.failed", function()
  if not failing then rood.hud.notice(M.words.failed) end
  failing = true
end)

return M

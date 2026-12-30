-- Save and rest: DATA > Save away from a save point. Whether a moment is safe is the core's answer (rood.game.save_safe):
-- this file only offers it and says why not (words.lua).
local M = {}

M.words = require("words")

local anywhere = rood.settings.define("save_anywhere", { type = "boolean", default = false, label = "Save anywhere",
  help = "Data > Save works in any room without enemies. Where it cannot, it says why." })
M.settings = { save_anywhere = anywhere }

M.page = rood.menu.page {
  id = "save_rest", title = "Save and rest",
  help = "Saving away from save points.",
  rows = { anywhere },
}

rood.registry.register("menu.data_save", "rood.save_rest/save", {
  state = function()
    if not rood.settings.get(anywhere) then return nil end
    local ok, code = rood.game.save_safe()
    if ok then return true end
    return false, M.words.reasons[code] or M.words.other
  end,
})

return M

-- Storage extras: Send to storage, the loot's Organize row for it, and Take all's overflow question.
-- Everything here is data and questions: the core's named effects (rood.game.effect) validate and move the
-- items with the game's own logic, so a save stays valid whatever this file says. The words are this plugin's
-- (the disc has none): edit them here, hot-reloaded.
local M = {}

M.words = {
  label = "Send to storage",
  help = "Sends it to your storage container.",
  question = "Some loot does not fit your bag.\nSend it to storage?",
  reasons = {
    full = "The storage has no room for it.",
    equipped = "An equipped item cannot be stored.",
    assembled = "Store the weapon or shield instead.",
    no_store = "No storage container is available.",
    key = "Key items cannot be stored.",
  },
  other = "It cannot be stored.",
}

local BAG, LOOT = "container.store_bag_item", "container.store_loot_row"
local effect = rood.game.effect

-- The Items menus' action list (MENU3's Items menu, the loot's Organize inventory, the modern Items screen and the
-- Loot screen's bag panel): after Move where the menu has one, else last.
rood.registry.register("menu.item_action", "rood.storage/send", {
  label = M.words.label,
  help = M.words.help,
  state = function(item)
    local ok, code = effect.check(BAG, item)
    if ok then return true end
    return false, M.words.reasons[code] or M.words.other
  end,
  run = function(item)
    effect.run(BAG, item)
  end,
}, { after = "core/move" })

-- The loot's Organize menu: a row for a loot row the bag has no room for, offered while the container can take it.
rood.registry.register("menu.loot_organize", "rood.storage/send_row", {
  label = M.words.label,
  help = M.words.help,
  state = function(row)
    return (effect.check(LOOT, row))
  end,
  run = function(row)
    effect.run(LOOT, row)
  end,
})

-- Take all: when rows would stay behind that the container could take, ask first; Yes takes what fits and sends the rest.
rood.registry.register("menu.take_all_hook", "rood.storage/take_all", {
  ask = function(left)
    for _, row in ipairs(left) do
      if effect.check(LOOT, row) then return M.words.question end
    end
  end,
  apply = function(row)
    effect.run(LOOT, row)
  end,
})

return M

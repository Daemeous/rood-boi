local t = rood.test

t.case("registers its rows and its hook", function()
  t.eq(rood.registry.get("menu.item_action", "rood.storage/send").data.label, "Send to storage")
  t.eq(rood.registry.get("menu.loot_organize", "rood.storage/send_row").data.label, "Send to storage")
  t.ok(rood.registry.get("menu.take_all_hook", "rood.storage/take_all") ~= nil)
end)

t.case("the item action follows Move", function()
  t.eq(rood.registry.get("menu.item_action", "rood.storage/send").after[1], "core/move")
end)

t.case("the effects are queries outside a menu action", function()
  local ok, code = rood.game.effect.check("container.store_bag_item", { category = "misc", slot = 0 })
  t.eq(type(ok), "boolean")
  t.eq(type(code), "string")
  t.raises(function() rood.game.effect.run("container.store_bag_item", { category = "misc", slot = 0 }) end)
end)

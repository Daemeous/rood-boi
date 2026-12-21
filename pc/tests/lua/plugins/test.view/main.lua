-- A tick handler that reads as a plugin's tick does (pc/src/lua/lua_view.cpp: its reads come from the view published at
-- the cut; its writes are queued to the next cut); tests/view_test.lua checks what it saw. VIEW is this plugin's global: its tests share it.
local S = rood.settings
VIEW = { ticks = 0, level = S.define("level", { type = "number", min = 0, max = 10, step = 1, default = 3 }) }

rood.on("tick", function(e)
  VIEW.ticks = VIEW.ticks + 1
  VIEW.vsync = e.vsync
  VIEW.mode = rood.game.mode()
  VIEW.ashley = rood.game.ashley()
  VIEW.again = rood.game.ashley()
  VIEW.room = rood.game.room()
  VIEW.first_person = rood.game.first_person()
  VIEW.kinds = rood.registry.kinds()
  VIEW.kinds2 = rood.registry.kinds()
  if VIEW.write_only then -- queued: lands at the next cut (lua_smoke watches it from the console)
    VIEW.set_result = S.set(VIEW.level, VIEW.write_only)
    VIEW.write_only = nil
  end
  if VIEW.write_to then
    VIEW.before = S.get(VIEW.level)
    S.set(VIEW.level, VIEW.write_to)
    VIEW.after = S.get(VIEW.level)
    VIEW.write_to = nil
  end
end)

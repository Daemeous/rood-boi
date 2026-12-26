-- Tests only (pc/tests/lua_smoke.py settings_writer): a number setting set every tick, so its settings.json (written off the
-- game thread, lua_api_settings.cpp) always has a newer text on its way. WRITER.n is the setting (a set lands at the next cut);
-- WRITER.hold true stops the setting changing (the failed-write check).
local S = rood.settings
local N = S.define("n", { type = "number", min = 0, max = 1e9, step = 1, default = 0 })
WRITER = { n = N, hold = false }
rood.on("tick", function(e)
  if not WRITER.hold then
    S.set(N, e.vsync % 1000000)
  end
end)

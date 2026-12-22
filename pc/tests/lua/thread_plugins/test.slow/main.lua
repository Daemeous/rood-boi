-- A plugin whose tick costs what its settings say (pc/tests/plugin_thread_smoke.py; the plugin thread,
-- pc/src/lua/lua_pipeline.cpp): `ms` of wall time spun each tick, `jitter` more at random (so its ticks end at no
-- fixed time), while it reads the cut's view, queues a write and makes a game call. SLOW.trace digests what it saw,
-- tick by tick: runs that differ only in how long the ticks took must give the same trace.
local S = rood.settings
SLOW = {
  ms = S.define("ms", { type = "number", min = 0, max = 200, step = 1, default = 0 }),
  jitter = S.define("jitter", { type = "number", min = 0, max = 200, step = 1, default = 0 }),
  mark = S.define("mark", { type = "number", min = 0, max = 1e9, step = 1, default = 0 }),
  ticks = 0, trace = 0, heard = 0,
}

local function mix(h, v) return (h * 31 + math.floor(v)) % 2147483647 end

rood.on("test.slow/ping", function() SLOW.heard = SLOW.heard + 1 end)

rood.on("tick", function(e)
  local start = rood.clock.real()
  SLOW.ticks = SLOW.ticks + 1
  local a = rood.game.ashley()
  local h = mix(SLOW.trace, e.vsync)
  h = mix(h, S.get(SLOW.mark)) -- the write queued by the last tick: landed at this cut
  if a and a.position then
    h = mix(mix(mix(h, a.position.x or 0), a.position.y or 0), a.position.z or 0)
  end
  h = mix(h, SLOW.heard)
  SLOW.trace = h
  local spin = S.get(SLOW.ms) + math.random() * S.get(SLOW.jitter)
  while (rood.clock.real() - start) * 1000 < spin do end
  S.set(SLOW.mark, e.vsync % 1000000) -- queued: the next cut
  if e.vsync % 30 == 0 then rood.emit("test.slow/ping") end -- a game call: the tick waits for the next cut
end)

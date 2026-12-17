-- Over-the-shoulder camera (optional, off by default: Options > Plugins; design
-- pc/docs/plans/2026-12-17-ots-camera-design.md). In battle mode the camera eases in behind and beside Ashley and looks
-- along his facing, or toward the target he last struck; leaving battle mode eases back to the player's own camera (its
-- yaw, zoom and right-stick state). The camera's mechanics are the host's (rood.follow_camera.shoulder: the easing, the
-- right stick's orbit, the camera collision, and the menus, targeting sphere, events and photo mode that suspend it); this
-- plugin says when and where to look. The numbers are settings (its Option page; also the dev tools' Details and RPC
-- lua rood.settings.set).
local M = require("rules")

local function num(name, spec)
  spec.type = "number"
  return rood.settings.define(name, spec)
end

-- ---------------------------------------------------------------- the player's settings (Options: Over-the-shoulder
-- camera; saved in the plugin's own settings.json)
local SET = {
  side = rood.settings.define("side", { type = "enum", options = { "right", "left", "follow_target" },
    default = "right", label = "Shoulder", help = "Which shoulder the camera looks past; follow target: the side "
      .. "the target stands on." }),
  distance = num("distance", { min = 200, max = 2000, step = 10, default = 620, label = "Distance",
    help = "How far behind the shoulder the camera sits (the game's own camera: 1536)." }),
  height = num("height", { min = -200, max = 400, step = 5, default = 40, label = "Height",
    help = "The shoulder point above the game's look-at." }),
  offset = num("offset", { min = 0, max = 400, step = 5, default = 110, label = "Side offset",
    help = "How far to the side of Ashley the camera sits." }),
  pitch = num("pitch", { min = -20, max = 60, step = 1, default = 12, label = "Pitch",
    help = "Degrees the camera looks down from behind (the game's own camera: 34)." }),
  look_ahead = num("look_ahead", { min = 0, max = 4000, step = 50, default = 900, label = "Look-ahead",
    help = "How far beyond Ashley's shoulder the view aims; further keeps the view steadier when a wall pulls the "
      .. "camera in." }),
  ease_in = num("ease_in", { min = 0, max = 2, step = 0.05, default = 0.45, label = "Ease in",
    help = "Seconds to move in behind the shoulder." }),
  ease_out = num("ease_out", { min = 0, max = 2, step = 0.05, default = 0.45, label = "Ease out",
    help = "Seconds to go back to your own camera." }),
  lag = num("lag", { min = 0, max = 2, step = 0.05, default = 0.35, label = "Follow lag",
    help = "Seconds the camera takes to swing round after Ashley turns." }),
  frame_target = rood.settings.define("frame_target", { type = "boolean", default = true, label = "Frame the target",
    help = "After an attack, the camera looks toward the enemy struck while it stands within range." }),
  target_range = num("target_range", { min = 200, max = 6000, step = 50, default = 2500, label = "Target range",
    help = "How far the struck enemy may be for the camera to frame it." }),
  orbit_yaw = num("orbit_yaw", { min = 0, max = 180, step = 5, default = 60, label = "Stick orbit (sideways)",
    help = "Degrees the right stick turns the view either way." }),
  orbit_pitch = num("orbit_pitch", { min = 0, max = 60, step = 5, default = 25, label = "Stick orbit (up and down)",
    help = "Degrees the right stick tilts the view either way." }),
  recentre = num("recentre", { min = 0, max = 10, step = 0.25, default = 1.5, label = "Recentre after",
    help = "Seconds after the right stick lets go before the view swings back (0: never)." }),
  radius = num("radius", { min = 0, max = 200, step = 5, default = 40, label = "Collision radius",
    help = "How far the camera keeps from walls; it moves in toward Ashley rather than go into one." }),
  let_out = num("let_out", { min = 100, max = 6000, step = 50, default = 900, label = "Collision let-out",
    help = "How fast the camera moves back out after a wall pulled it in (units per second)." }),
  lift = num("lift", { min = 0, max = 60, step = 5, default = 30, label = "Collision lift",
    help = "Degrees the camera may rise to look down over Ashley's shoulder when a wall behind him pulls it in "
      .. "(0: never)." }),
  keep_body = rood.settings.define("keep_body", { type = "boolean", default = true, label = "Keep Ashley in view",
    help = "The camera also rises (within Collision lift) where a step or a block would stand between it and Ashley's "
      .. "body." }),
  fov = num("fov", { min = 15, max = 90, step = 0.2, default = 26.4, label = "Field of view",
    help = "Degrees from the bottom of the view to the top (the game's own camera: 26.4); an action's zoom still "
      .. "zooms." }),
}
M.settings = SET

local ORDER = { "side", "distance", "height", "offset", "pitch", "fov", "look_ahead", "ease_in", "ease_out", "lag",
  "frame_target", "target_range", "orbit_yaw", "orbit_pitch", "recentre", "radius", "let_out", "lift", "keep_body" }
local rows = {}
for _, k in ipairs(ORDER) do rows[#rows + 1] = SET[k] end
M.page = rood.menu.page {
  id = "ots_camera", title = "Over-the-shoulder camera",
  help = "Where the camera sits behind Ashley in battle mode, how it eases and follows, and how it keeps out of walls.",
  rows = rows,
}

local function get(key) return rood.settings.get(SET[key]) end

M.last = nil -- the last request {engaged, aim, side, target} (REPL, tests)

local function update()
  local ashley = rood.game.ashley()
  local engaged = M.engaged(ashley, rood.game.first_person())
  local target = engaged and M.target(rood.battle.last_target(), {
    frame_target = get("frame_target"), target_range = get("target_range") }) or nil
  local side = M.side(get("side"), target)
  local aim = M.last and M.last.aim or 0
  if ashley then aim = M.aim(ashley, target) end
  M.last = { engaged = engaged, aim = aim, side = side, target = target and target.actor }
  rood.follow_camera.shoulder {
    engaged = engaged, aim = aim, side = side * get("offset"), distance = get("distance"), height = get("height"),
    pitch = get("pitch"), look_ahead = get("look_ahead"), ease_in = get("ease_in"), ease_out = get("ease_out"),
    lag = get("lag"), orbit_yaw = get("orbit_yaw"), orbit_pitch = get("orbit_pitch"), recentre = get("recentre"),
    radius = get("radius"), let_out = get("let_out"), lift = get("lift"), keep_body = get("keep_body"),
    fov = get("fov"), fov_fixed = false,
  }
end

rood.on("tick", update)
update()

return M

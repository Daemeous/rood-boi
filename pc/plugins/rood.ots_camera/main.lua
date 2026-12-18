-- Over-the-shoulder camera (optional, off by default: Options > Plugins; design
-- pc/docs/plans/2026-12-17-ots-camera-design.md). While it is on the camera eases in behind and beside Ashley, his weapon
-- drawn or not; the right stick orbits it freely (L3 swaps the shoulder, R3 recentres) and it stays where it is put,
-- swinging back behind him (or toward the target he last struck) once the stick is idle and he moves; turning it off (or the first-person
-- view) eases back to the player's own camera (its yaw, zoom and right-stick state). The camera's mechanics are the host's (rood.follow_camera.shoulder: the easing, the
-- right stick's orbit, the recentre, the camera collision, and the menus, targeting sphere, events and photo mode that suspend it); this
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
  offset = num("offset", { min = 0, max = 400, step = 5, default = 70, label = "Side offset",
    help = "How far to the side of Ashley the camera sits (70: Ashley on the third line of a 4:3 view)." }),
  pitch = num("pitch", { min = -20, max = 60, step = 1, default = 12, label = "Pitch",
    help = "Degrees the camera looks down from behind (the game's own camera: 34)." }),
  look_ahead = num("look_ahead", { min = 0, max = 4000, step = 50, default = 900, label = "Look-ahead",
    help = "How far beyond Ashley's shoulder the view aims; further keeps the view steadier when a wall pulls the "
      .. "camera in." }),
  ease_in = num("ease_in", { min = 0, max = 2, step = 0.05, default = 0.45, label = "Ease in",
    help = "Seconds to move in behind the shoulder." }),
  ease_out = num("ease_out", { min = 0, max = 2, step = 0.05, default = 0.45, label = "Ease out",
    help = "Seconds to go back to your own camera." }),
  frame_margin = num("frame_margin", { min = 0.3, max = 1, step = 0.05, default = 0.75, label = "Keep Ashley framed",
    help = "How far from the middle of the view Ashley may stand (1: the edge) before the view turns to keep him in it." }),
  frame_target = rood.settings.define("frame_target", { type = "boolean", default = true, label = "Frame the target",
    help = "After an attack, the camera looks toward the enemy struck while it stands within range." }),
  target_range = num("target_range", { min = 200, max = 6000, step = 50, default = 2500, label = "Target range",
    help = "How far the struck enemy may be for the camera to frame it." }),
  turn_speed = num("turn_speed", { min = 30, max = 400, step = 10, default = 150, label = "Stick turn speed",
    help = "Degrees a second the right stick turns the camera round Ashley (all the way round) and tilts it." }),
  turn_smoothing = num("turn_smoothing", { min = 0, max = 0.5, step = 0.01, default = 0.08, label = "Stick smoothing",
    help = "Seconds the stick's turn takes to build up and to settle (0: at once)." }),
  pitch_min = num("pitch_min", { min = -60, max = 40, step = 5, default = -20, label = "Lowest tilt",
    help = "Degrees: how far the stick may tilt the camera to look up (negative: from below)." }),
  pitch_max = num("pitch_max", { min = 0, max = 80, step = 5, default = 55, label = "Highest tilt",
    help = "Degrees: how far the stick may tilt the camera to look down on Ashley." }),
  recentre = num("recentre", { min = 0, max = 10, step = 0.25, default = 1.5, label = "Recentre after",
    help = "Seconds after the right stick lets go before the camera swings back behind Ashley while he moves "
      .. "(0: never; R3 recentres at once)." }),
  recentre_speed = num("recentre_speed", { min = 10, max = 360, step = 10, default = 90, label = "Recentre speed",
    help = "Degrees a second the camera swings back behind Ashley at most." }),
  recentre_arc = num("recentre_arc", { min = 30, max = 180, step = 5, default = 120, label = "Recentre arc",
    help = "Degrees: Ashley facing further round toward the camera than this (running at it) leaves it where it is." }),
  lag = num("lag", { min = 0, max = 2, step = 0.05, default = 0.35, label = "Recentre smoothing",
    help = "Seconds the recentre eases over (and the swing behind Ashley as the camera comes in)." }),
  swap_time = num("swap_time", { min = 0, max = 2, step = 0.05, default = 0.3, label = "Shoulder swap time",
    help = "Seconds L3 takes to move the camera to the other shoulder." }),
  radius = num("radius", { min = 0, max = 200, step = 5, default = 40, label = "Collision radius",
    help = "How far the camera keeps from walls; it moves in toward Ashley rather than go into one." }),
  let_out = num("let_out", { min = 100, max = 6000, step = 50, default = 900, label = "Collision let-out",
    help = "How fast the camera moves back out after a wall pulled it in (units per second)." }),
  lift = num("lift", { min = 0, max = 80, step = 5, default = 60, label = "Collision lift",
    help = "Degrees the camera may rise to look down over Ashley's shoulder when a wall behind him pulls it in "
      .. "(0: never)." }),
  closest = num("closest", { min = 0, max = 1000, step = 10, default = 250, label = "Closest",
    help = "How close a wall behind Ashley may push the camera before it rises (within Collision lift) to keep "
      .. "him in view." }),
  keep_body = rood.settings.define("keep_body", { type = "boolean", default = true, label = "Keep Ashley in view",
    help = "The camera also rises (within Collision lift) where a step or a block would stand between it and Ashley's "
      .. "body." }),
  fov = num("fov", { min = 15, max = 90, step = 0.2, default = 26.4, label = "Field of view",
    help = "Degrees from the bottom of the view to the top (the game's own camera: 26.4); an action's zoom still "
      .. "zooms." }),
}
M.settings = SET

local ORDER = { "side", "distance", "height", "offset", "pitch", "fov", "look_ahead", "ease_in", "ease_out",
  "turn_speed", "turn_smoothing", "pitch_min", "pitch_max", "recentre", "recentre_speed", "recentre_arc", "lag",
  "swap_time", "frame_margin", "frame_target", "target_range", "radius", "let_out", "lift", "closest", "keep_body" }
local rows = {}
for _, k in ipairs(ORDER) do rows[#rows + 1] = SET[k] end
M.page = rood.menu.page {
  id = "ots_camera", title = "Over-the-shoulder camera",
  help = "Where the camera sits behind Ashley, how it eases and follows, and how it keeps out of walls.",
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
    turn_speed = get("turn_speed"), turn_smoothing = get("turn_smoothing"), pitch_min = get("pitch_min"),
    pitch_max = get("pitch_max"), recentre = get("recentre"), recentre_speed = get("recentre_speed"),
    recentre_arc = get("recentre_arc"), lag = get("lag"), hold_aim = target ~= nil, swap_time = get("swap_time"),
    frame_margin = get("frame_margin"),
    radius = get("radius"), let_out = get("let_out"), lift = get("lift"),
    closest = get("closest"), keep_body = get("keep_body"),
    fov = get("fov"), fov_fixed = false,
  }
end

rood.on("tick", update)
update()

return M

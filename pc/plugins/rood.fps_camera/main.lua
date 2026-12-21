-- First-person camera (optional, off by default: Options > Plugins; design pc/docs/plans/2026-12-17-fps-camera-design.md).
-- Its button (Bindings > First-person camera), or Always, puts the view at Ashley's eyes: his body drawn, his head
-- hidden; the right stick looks round, the left stick walks where the view looks, and his body turns to the view when
-- he stands. Battle mode is the game's: the target screen and action mode start on the enemy nearest the view's centre
-- (rood.targeting, when it is on), and an attack, spell or item keeps the view at his eyes. The camera's mechanics are the
-- host's (rood.follow_camera.eye: the head's place and the stabiliser, the stick, collision, the near plane, the cutaway
-- off, and the menus, targeting sphere, events and photo mode that suspend it); this plugin says when, and its numbers.
-- The numbers are settings (its Option page; also the dev tools' Details and RPC lua rood.settings.set).
local M = require("rules")

local function num(name, spec)
  spec.type = "number"
  return rood.settings.define(name, spec)
end

-- ---------------------------------------------------------------- the player's settings (Options: First-person camera;
-- saved in the plugin's own settings.json)
local SET = {
  always = rood.settings.define("always", { type = "boolean", default = false, label = "Always",
    help = "The view stays at Ashley's eyes (else its button switches it: Bindings > First-person camera)." }),
  fov = num("fov", { min = 30, max = 110, step = 1, default = 60, label = "Field of view",
    help = "Degrees from the bottom of the view to the top (the game's own camera: 26.4)." }),
  up = num("up", { min = -40, max = 40, step = 1, default = 0, label = "Eye height",
    help = "How far above the middle of his head the eye sits." }),
  forward = num("forward", { min = -20, max = 60, step = 1, default = 12, label = "Eye forward",
    help = "How far ahead of the middle of his head, along the view, the eye sits." }),
  near = num("near", { min = 1, max = 32, step = 1, default = 4, label = "Near plane",
    help = "How close a wall or his own arm may come before it is cut off (the game's own: 32)." }),
  bob = num("bob", { min = 0, max = 1, step = 0.05, default = 0.35, label = "Head bob",
    help = "How much of his head's motion as he walks and fights the view keeps (0: none)." }),
  smoothing = num("smoothing", { min = 0, max = 0.5, step = 0.01, default = 0.12, label = "Smoothing",
    help = "Seconds over which the view follows his head's motion." }),
  body_lag = num("body_lag", { min = 0, max = 1.5, step = 0.05, default = 0.25, label = "Body turn lag",
    help = "Seconds his body takes to turn to the view when he stands." }),
  turn_speed = num("turn_speed", { min = 30, max = 400, step = 5, default = 150, label = "Turn speed",
    help = "Degrees per second the right stick turns the view at full tilt." }),
  pitch_up = num("pitch_up", { min = 0, max = 85, step = 1, default = 70, label = "Look up limit",
    help = "Degrees the view may look up." }),
  pitch_down = num("pitch_down", { min = 0, max = 85, step = 1, default = 80, label = "Look down limit",
    help = "Degrees the view may look down (at his body)." }),
  radius = num("radius", { min = 0, max = 40, step = 1, default = 12, label = "Collision radius",
    help = "How far the eye keeps from walls; it moves back toward his body rather than go into one." }),
  ease = num("ease", { min = 0, max = 1.5, step = 0.05, default = 0.35, label = "Ease",
    help = "Seconds to move to his eyes and back." }),
  hide_head = rood.settings.define("hide_head", { type = "boolean", default = true, label = "Hide his head",
    help = "His head is not drawn in this view (his drop shadow keeps it; the ray-traced light sees him as drawn)." }),
  head_depth = num("head_depth", { min = 0, max = 80, step = 1, default = 30, label = "Head depth",
    help = "How far down from the top of his head the parts hidden reach (hair, head, neck)." }),
}
M.settings = SET

local ORDER = { "always", "fov", "up", "forward", "near", "bob", "smoothing", "body_lag", "turn_speed", "pitch_up",
  "pitch_down", "radius", "ease", "hide_head", "head_depth" }
local rows = { { setting = "bind_fps_camera" } }
for _, k in ipairs(ORDER) do rows[#rows + 1] = SET[k] end
M.page = rood.menu.page {
  id = "fps_camera", title = "First-person camera",
  help = "Where the eye sits, how the view follows his head and turns, and how close walls come.",
  rows = rows,
}

local function get(key) return rood.settings.get(SET[key]) end

M.on = false -- the toggle (its button); Always overrides
M.last = nil -- the last request {engaged} (REPL, tests)

local function update()
  local engaged = M.engaged(M.on, get("always"), rood.game.first_person())
  M.last = { engaged = engaged }
  rood.follow_camera.eye {
    engaged = engaged, up = get("up"), forward = get("forward"), fov = get("fov"), near = get("near"), bob = get("bob"),
    smoothing = get("smoothing"), body_lag = get("body_lag"), turn_speed = get("turn_speed"),
    pitch_up = get("pitch_up"), pitch_down = get("pitch_down"), radius = get("radius"), ease_in = get("ease"),
    ease_out = get("ease"), hide_head = get("hide_head"), head_depth = get("head_depth"),
  }
end

rood.on("input.action", function(e)
  if e.name ~= "fps_camera" then return end
  M.on = M.toggle(M.on, get("always"))
  update()
end)
rood.on("tick", update)
-- A change of its settings (Options, Always, the dev tools) reaches the view at once, from the settings' poll on the
-- game's thread: what the tick writes lands at the next cut (pc/docs/Extensions.md "Where Lua runs").
for _, id in pairs(SET) do rood.settings.on_change(id, update) end
update()

return M

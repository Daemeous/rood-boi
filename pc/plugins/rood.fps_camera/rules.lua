-- rood.fps_camera's rules (main.lua uses them; tests/fps_test.lua checks them): plain functions. No game state here.
local M = {}

-- Whether the eye view applies: the toggle (or Always) on, and not the game's own first-person look. Menus, the targeting
-- sphere, events and photo mode suspend it in the host (pc/src/camera_stick.c "the eye view"), which knows the game's
-- modes.
function M.engaged(on, always, first_person)
  return (on or always) and not first_person
end

-- The toggle's new state on its button: flips (Always on: stays on).
function M.toggle(on, always)
  if always then return true end
  return not on
end

return M

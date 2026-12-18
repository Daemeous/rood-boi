-- rood.ots_camera's rules (main.lua uses them; tests/ots_test.lua checks them): plain functions over rood.game.ashley()
-- ({facing, battle, ...}) and rood.battle.last_target() ({angle, distance, ...}). No game state here.
local M = {}

-- Whether the view applies: whenever the plugin is on (the weapon drawn or not; owner, 2026-12-18), not the first-person
-- view. Menus, the targeting sphere, events and photo mode suspend it in the host (pc/src/camera_stick.c "the shoulder
-- view"), which knows the game's modes.
function M.engaged(ashley, first_person)
  return ashley ~= nil and not first_person
end

-- The target framed: the last one struck while it stands within range; else nil.
function M.target(target, opts)
  if not opts.frame_target or not target then return nil end
  if target.distance > opts.target_range then return nil end
  return target
end

-- The yaw to follow, degrees in the follow camera's sense (Ashley's facing, 4096 a turn): his facing, or toward the
-- target (its turn from his facing added).
function M.aim(ashley, target)
  local aim = (ashley and ashley.facing or 0) * 360 / 4096
  if target then aim = aim + target.angle end
  return aim
end

-- Which shoulder: 1 right, -1 left; "follow_target" takes the side the target stands on (right with none).
function M.side(choice, target)
  if choice == "left" then return -1 end
  if choice == "follow_target" and target and target.angle < 0 then return -1 end
  return 1
end

return M

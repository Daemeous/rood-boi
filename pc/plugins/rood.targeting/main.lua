-- Targeting (optional, off by default: Options > Plugins). The game still decides what is in range, the hit chances and
-- the attack (rood.battle, pc/docs/Extensions.md "Battle targeting"); this plugin only chooses, faster:
--   Facing target   the target screen opens on the enemy nearest Ashley's facing (actions aimed at enemies: a heal, a
--                   buff or a spell for either side starts on the game's own default target)
--   Best body part  on that enemy, the body part with the highest hit chance
--   Action mode     a tap of Circle (weapon drawn) picks both and attacks with no target screen; holding it opens the
--                   usual screen. Chains and defence are the game's: the attack is its normal attack.
-- The rules are below and the numbers are settings (its Option page): edit and save, the running game reloads it.
local M = require("rules")

-- ---------------------------------------------------------------- the player's settings (Options: Targeting; saved in
-- the plugin's own settings.json)
local SET = {
  facing = rood.settings.define("facing", { type = "boolean", default = true, label = "Facing target",
    help = "The target screen starts on the enemy nearest the way Ashley faces." }),
  best_part = rood.settings.define("best_part", { type = "boolean", default = true, label = "Best body part",
    help = "On that enemy, the target screen starts on the body part with the highest hit chance." }),
  action = rood.settings.define("action_mode", { type = "boolean", default = false, label = "Action mode",
    help = "With the weapon drawn, tap Circle to attack the enemy you face at its best body part, no target screen. "
      .. "Hold Circle for the target screen." }),
  cone = rood.settings.define("cone", { type = "number", min = 10, max = 180, step = 5, default = 60,
    label = "Facing cone", help = "Degrees either side of Ashley's facing an enemy counts as faced. None inside: "
      .. "the nearest enemy." }),
  hold = rood.settings.define("hold", { type = "number", min = 0.1, max = 1, step = 0.01, default = 0.33,
    label = "Hold for screen", help = "Action mode: seconds Circle is held to open the target screen instead of "
      .. "attacking." }),
}
M.settings = SET

M.page = rood.menu.page {
  id = "targeting", title = "Targeting",
  help = "How the target screen starts, and action mode's tap and hold.",
  rows = { SET.facing, SET.best_part, SET.action, SET.cone, SET.hold },
}

local function get(key) return rood.settings.get(SET[key]) end

-- ---------------------------------------------------------------- the game's list

M.last = nil -- the last choice {index, hidden} (REPL, tests)

-- A first-person view drawn (rood.fps_camera; the host's eye view): faced means nearest the view's centre, not his facing.
local function reference()
  local eye = rood.follow_camera and rood.follow_camera.eye_state and rood.follow_camera.eye_state()
  if eye and eye.weight and eye.weight >= 0.5 then return eye.view_from_facing end
  return 0
end

rood.on("battle.targets", function(e)
  if not e.direct or e.count == 0 then return end
  local list = rood.battle.targets()
  if not list then return end
  if e.hidden then -- action mode's tap: both picks, the attack (else the game cancels it, as Cross would)
    local i = M.choose(list, rood.battle.state(), { facing = true, best_part = true, cone = get("cone"),
      reference = reference() })
    M.last = { index = i, hidden = true }
    if i then rood.battle.attack(i) end
    return
  end
  local i = M.choose(list, rood.battle.state(), { facing = get("facing"), best_part = get("best_part"), cone = get("cone"),
    reference = reference() })
  M.last = { index = i, hidden = false }
  if i then rood.battle.select(i) end
end)

-- Action mode: the core holds Circle back and times it (the game's own held count) by this plugin's number.
local function apply_mode()
  if get("action") then
    rood.battle.action_mode { hold = get("hold") }
  else
    rood.battle.action_mode(false)
  end
end
rood.settings.on_change(SET.action, apply_mode)
rood.settings.on_change(SET.hold, apply_mode)
apply_mode()

return M

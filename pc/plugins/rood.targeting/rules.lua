-- rood.targeting's rules (main.lua uses them; tests/targeting_test.lua checks them): plain functions over
-- rood.battle.targets()'s list ({index, actor, limb, hit, angle, distance, enemy}, in list order) and rood.battle.state()
-- ({selected, sides, ...}). No game state here.
local M = {}

-- The enemy to aim at: by its turn from Ashley's facing inside the cone (the smallest first, the nearer on a tie), else the
-- nearest of all. Hostile actors first; none listed: any actor. `reference` (degrees, default 0): the turn from his facing
-- the turns are measured from instead (a first-person view's centre: rood.follow_camera.eye_state().view_from_facing).
-- Returns the actor or nil.
function M.pick_actor(list, cone, reference)
  local best, best_any
  local function better(a, b)
    if not b then return true end
    if a.inside ~= b.inside then return a.inside end
    if a.inside then
      if math.abs(a.angle) ~= math.abs(b.angle) then return math.abs(a.angle) < math.abs(b.angle) end
      return a.distance < b.distance
    end
    if a.distance ~= b.distance then return a.distance < b.distance end
    return math.abs(a.angle) < math.abs(b.angle)
  end
  for _, t in ipairs(list) do
    if t.actor then
      local angle = (t.angle - (reference or 0) + 180) % 360 - 180
      local c = { actor = t.actor, angle = angle, distance = t.distance, inside = math.abs(angle) <= cone }
      if t.enemy and better(c, best) then best = c end
      if better(c, best_any) then best_any = c end
    end
  end
  local pick = best or best_any
  return pick and pick.actor
end

-- The entry on that actor: the highest hit chance (the first in list order on a tie) when `best`, else its first.
function M.pick_entry(list, actor, best)
  local pick
  for _, t in ipairs(list) do
    if t.actor == actor and (not pick or (best and t.hit > pick.hit)) then pick = t end
  end
  return pick and pick.index
end

-- Whether the action is aimed at the other side (rood.battle.state().sides: who the game lists for it, by the action's own
-- data): the facing pick is for those. The game's heals and buffs list Ashley himself (`self`: their category includes the
-- caster) and start on its default target, Ashley, even where they may also reach an enemy (a heal on the undead): such an
-- action starts where the game starts it. No sides known (no state): the attack's rule.
function M.aims_at_enemies(sides)
  if not sides then return true end
  return sides.enemy and not sides.self
end

-- The entry the switches choose (nil: leave the game's).
function M.choose(list, state, opts)
  local facing = opts.facing and M.aims_at_enemies(state and state.sides)
  local actor
  if facing then
    actor = M.pick_actor(list, opts.cone, opts.reference)
  elseif state and state.selected then
    actor = list[state.selected] and list[state.selected].actor
  end
  if not actor then return nil end
  if not facing and not opts.best_part then return nil end
  return M.pick_entry(list, actor, opts.best_part)
end

return M

-- Why DATA > Save is off, as its help line says it: what the player can do about it. Edit them here, hot-reloaded.
return {
  -- by rood.game.save_safe's code
  reasons = {
    no_room = "There is no room to save in yet.",
    warped = "Saving is off after a room warp.",
    event = "Saving is possible again after this scene.",
    game_over = "Saving is not possible now.",
    disabled = "Saving is not possible in this part of the story.",
    menu = "Close the other menu first.",
    time_attack = "Saving is not possible in a Time Attack.",
    timer = "Saving is possible again once the timer ends.",
    hostile = "Defeat the enemies in this room first.",
    falling = "Stand on the floor first.",
    climbing = "Stand on the floor first.",
    carrying = "Put down what you carry first.",
    on_crate = "Stand on the floor first.",
    trap = "Wait until the trap is over.",
    busy = "Wait a moment and try again.",
    drops = "Take the loot first.",
    room_state = "Save in another room or at a save point.",
  },
  -- an autosave's notice
  saved = "Autosaved",
  failed = "Autosave failed",
  other = "Saving is not possible now.",
}

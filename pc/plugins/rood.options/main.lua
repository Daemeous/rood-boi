-- rood.options: the pages of the Option screens (pc/docs/Extensions.md "Option pages";
-- plan pc/docs/plans/2026-10-18-lua-m1-options.md). In the game's own Option screen they
-- are entries below its rows; the modern System tab lists them too. A row is a setting's
-- key (the settings catalog, pc/src/ui/ui_settings.cpp; rood.settings.list() names them),
-- or a table: { setting = key, label = ..., help = ..., where = "classic" | "modern" },
-- { header = text }, { help = text }, { page = id } (a link), { action = id }.
--
-- With this plugin off (or broken) the C++ fallback (pc/src/ui/option_pages.cpp) builds
-- the same pages from each setting's home page: keep the two equal (a probe compares
-- them). A new setting: its key in the right list below. Saving this file reloads it;
-- open pages follow.
local M = {}

M.pages = {
  { id = "gameplay", title = "Gameplay", help = "Quality-of-life options and the game's own options.",
    rows = {
      "qol_weapon_slots",
      "qol_skip_charging", "qol_skip_charging_who", "qol_skip_charging_name",
      "qol_skip_charging_hold_mine", "qol_skip_charging_hold_enemy",
      "qol_fast_travel", "qol_fast_travel_cost", "qol_fast_travel_flat", "qol_fast_travel_scale",
      "qol_fast_travel_prompt",
      -- Walls: one way at a time (Classic, the original's cutaway, by default); the classic screen reaches each other
      -- way's page from here, the modern list shows them as entries
      "gameplay_walls", "gameplay_walls_angle",
      { page = "walls_cut", where = "classic" },
      { page = "walls_fade", where = "classic" },
      { page = "see_player", where = "classic" },
      { page = "walls_circle", where = "classic" },
      "skip_intro",
      "save_states",
      -- the game's own options (saved with the game): the classic screen has its own rows for them
      "map", "ability_timing", "weapon_status", "armor_status", "cursor_memory", "information", "puzzle_mode",
    } },
  { id = "walls_cut", title = "Cut whole walls",
    help = "Walls go only while they are in the way, always whole.",
    parent = "gameplay",
    rows = { "gameplay_walls_near" } },
  { id = "walls_fade", title = "Fade whole walls",
    help = "Walls in the way fade instead of going, with a window around Ashley.",
    parent = "gameplay",
    rows = {
      "gameplay_walls_see_whole", "gameplay_walls_see_radius", "gameplay_walls_see_softness", "gameplay_walls_see_opacity",
      "gameplay_walls_see_style", "gameplay_walls_see_dither_scale", "gameplay_walls_see_dither_noise",
      "gameplay_walls_see_enemies",
    } },
  { id = "see_player", title = "Hole around Ashley",
    help = "A soft hole in what stands between the camera and Ashley, so you always see him.",
    parent = "gameplay",
    rows = {
      "see_player", "see_player_radius", "see_player_taper", "see_player_behind", "see_player_softness", "see_player_opacity",
      "see_player_style", "see_player_height", "see_player_floor", "see_player_stop", "see_player_dither_scale",
      "see_player_dither_noise",
    } },
  { id = "walls_circle", title = "See-through circle",
    help = "What hides Ashley fades in a soft circle around him.",
    parent = "gameplay",
    rows = {
      "occlusion_visibility", "occlusion_radius", "occlusion_softness", "occlusion_style",
      "occlusion_dither_scale", "occlusion_dither_density", "occlusion_dither_animate",
    } },
  { id = "display", title = "Display", help = "Widescreen, scaling, the window and brightness.",
    rows = {
      "view_aspect", "aspect", "filter", "interpolate", "present_rate", "present_pacing", "window_mode", "display", "fullscreen_mode",
      "vsync", "remember_window", "brightness", "renderer",
      { action = "setup.open" }, -- the first-run setup again
    } },
  { id = "graphics", title = "Graphics", help = "Lighting, resolution, anti-aliasing and the 3D picture.",
    rows = {
      "lighting_preset", "dynamic_lights", "gi_method", "shadows", "haze", "ao",
      "internal_resolution", "aa", "msaa", "ssaa", "aa_downsample",
      "perspective_textures", "subpixel", "smooth_textures", "environment", "emissive", "dust",
      "occlusion", "occlusion_silhouette_ashley", "occlusion_silhouette_brightness", "occlusion_tint_ashley",
      "occlusion_tint_enemy",
      -- the silhouettes' look: the See-through circle's own settings (they live there too), the same values
      "occlusion_style", "occlusion_radius", "occlusion_softness",
      "occlusion_dither_scale", "occlusion_dither_density", "occlusion_dither_animate",
    } },
  { id = "audio", title = "Audio", help = "Volume and the game's sound output.",
    rows = { "master_volume", "sound" } },
  { id = "interface", title = "Interface", help = "Menus, text, 2D upscaling and button prompts.",
    rows = {
      "ui_menus", "ui_container_split", "list_page_step", "ui_menu_opacity", "ui_scale", "ui_text_min", "ui_menu_tint", "ui_menu_tint_r", "ui_menu_tint_g", "ui_menu_tint_b",
      "ui_text", "ui_text_stem_darkening", "ui_upscale", "ui_lines", "ui_outline_boost", "ui_wire_width", "ui_bubbles", "hud_figure",
      "button_prompts", "button_prompts_style", "button_prompts_scale", "ui_subpixel",
    } },
  { id = "controls", title = "Controls", help = "The right stick camera and vibration.",
    rows = {
      "camera_stick", "camera_stick_speed", "camera_stick_deadzone", "camera_stick_curve", "camera_stick_invert_x",
      "camera_stick_zoom", "camera_stick_invert_y", "camera_stick_zoom_speed", "camera_stick_collision", "action_camera",
      "camera_stick_r3_reset", "camera_stick_idle_reset", "camera_stick_keys", "reset_camera",
      "qol_fp_invert_y", "qol_map_invert", "qol_map_controls", "qol_confirm_cross", "qol_field_cross_attack",
      "shortcut_menu",
      "analog_move", "analog_dead_zone", "analog_pace", "analog_run", "analog_curve", "analog_min_speed",
      "analog_anim_rate", "anim_blend", "analog_hysteresis", "cursor_autohide", "rumble_strength",
      "vibration",
      -- the classic screen reaches Bindings from here; the modern list shows it as an entry
      { page = "bindings", where = "classic" },
    } },
  { id = "bindings", title = "Bindings", help = "Keys and gamepad buttons for each PlayStation button.",
    parent = "controls",
    rows = {
      "bind_circle", "bind_cross", "bind_triangle", "bind_square", "bind_l1", "bind_r1", "bind_l2", "bind_r2",
      "bind_start", "bind_select", "bind_l3", "bind_r3", "bind_up", "bind_down", "bind_left", "bind_right",
      "bind_travel", "bind_travel_clear",
      "bind_state_save", "bind_state_load", "bind_state_slot_prev", "bind_state_slot_next", "bind_photo",
      "bind_fps_camera",
      "bind_reset",
    } },
}

-- The look of the pages in the game's own Option screen (the classic look: its windows, cursor and
-- font) and the "Keep these settings?" countdown (pc/src/ui/option_style.h; positions in the PS1's
-- 320 x 240 pixels). Saving this file applies them; RPC options {style = {...}} tries values live.
M.style = {
  classic = {
    row_x = 65,          -- a row's window left edge (it reaches the screen's right edge)
    row_w = 255,         -- its width (the game's windows are at most 255)
    value_x = 140,       -- the value column, from the window's left edge
    uppercase = true,    -- labels and values in capitals, as the game's own rows
    toggle_gap = 10,     -- between ON and OFF
    bar_colour = 1,      -- a slider's gauge: the HP / MP / RISK bars' colours 0-3
    bar_width = 64,      -- the gauge at its maximum (the game's bars: 64)
    lit = 1,             -- the current value's colour: 0 white, 1 the game's lit yellow, 3 grey
    other = 3,           -- the other toggle value's
    help_width = 270,    -- a help line in the information box (the game's own descriptions: 270 at the longest)
    help_seconds = 3,    -- a help longer than the box holds: a box at a time, this long each
    help_lines = 2,      -- the box's lines (the game's own descriptions: up to 2, broken at a sentence's end)
  },
  confirm = { seconds = 10 }, -- a risky display change reverts by itself after this long
}
rood.menu.style(M.style)

-- Defines one page (also from the REPL: M.define{ id = "gameplay", ... } redefines it live).
function M.define(page)
  return rood.menu.page(page)
end

for _, page in ipairs(M.pages) do
  M.define(page)
end

-- The Plugins page: a switch for each optional plugin (the manifest's `optional`; the shipped core ones, rood.classic,
-- rood.options and the like, are not listed and cannot be switched here). A switch writes settings.cfg's plugin_enabled
-- through rood.plugins.set_enabled and the plugin loads or unloads at once. The rows are made from the plugin list when
-- this plugin loads and again when a plugin appears or goes.
local function slug(id)
  return "on_" .. id:gsub("[^%w]", "_")
end

local function optional_plugins()
  local list = {}
  for _, p in ipairs(rood.plugins.list()) do
    if p.optional then list[#list + 1] = p end
  end
  return list
end

local watching = {}

function M.plugins_page()
  local rows = {}
  local list = optional_plugins()
  for _, p in ipairs(list) do
    local help = p.description ~= "" and p.description or "Turns " .. p.name .. " on or off."
    -- (default off whatever the plugin is now: a define is fixed once made, and sync below gives the row its value)
    rows[#rows + 1] = { define = slug(p.id), kind = "toggle", default = false, label = p.name,
      help = help .. " Takes effect at once." }
  end
  if #rows == 0 then rows[1] = { help = "No optional plugins are installed." } end
  return { id = "plugins", title = "Plugins", help = "Turn the optional plugins on or off.", rows = rows }, list
end

local function sync(p)
  local id = "plugin:rood.options/" .. slug(p.id)
  if rood.settings.get(id) ~= p.enabled then rood.settings.set(id, p.enabled) end
end

function M.refresh()
  local page, list = M.plugins_page()
  M.define(page)
  for _, p in ipairs(list) do
    sync(p)
    if not watching[p.id] then
      watching[p.id] = true
      rood.settings.on_change("plugin:rood.options/" .. slug(p.id), function(value)
        rood.plugins.set_enabled(p.id, value == true)
      end)
    end
  end
end

if rood.plugins and rood.settings then -- (not in the Lua probes: no settings there)
  M.refresh()
  local function again() M.refresh() end
  rood.on("plugin.loaded", again)
  rood.on("plugin.unloaded", again)
end

return M

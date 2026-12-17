// The game-side variables and calls ui_settings.cpp reaches, for its probe
// (ui_settings_probe.cpp): plain variables with the game's defaults, and
// setters that record what they were called with. The anti-aliasing
// (antialias.c), right-stick camera (camera_stick.c) and bindings
// (boot_controller.c) are the real modules.
//   default:                  with the game options bridge, no feature hooks
//   UI_SETTINGS_PROBE_HOOKS:  no game options bridge (rows hidden), every
//                             hook (window mode, volume, brightness, capture)
#include "ui_settings_stubs.h"
#include "lighting_quality.h"
#include "ui/game_options.h"
#include <cstdio>
#include <cstring>

extern "C" {
int pc_hw_active = 1, pc_hw_scale_setting = 4, pc_gl_filter = 2, pc_gl_aspect, pc_view_mode,
    pc_hw_perspective = 1, pc_hw_subpixel = 1, pc_hw_interpolate = 1, pc_hw_texture_filter, pc_present_rate = 1, pc_present_pacing = 1;
int pc_env_global = 1, pc_lights_enabled = 1, pc_qol_weapon_slots, pc_skip_intro, pc_ui_menus;
int pc_save_states; // savestate_slots.c: the save state slots' keys act (Gameplay > Save states)
float pc_emissive = 1.0f; // emissive.cpp: glowing surfaces' strength
int pc_dust; // particles.cpp: dust motes (0 off)
int pc_qol_map_invert, pc_qol_fp_invert_y, pc_qol_map_controls, pc_qol_skip_charging, pc_qol_skip_charging_who, pc_santa_hats;
int pc_qol_confirm_cross, pc_qol_field_cross_attack, pc_shortcut_menu;
int pc_analog_move = 1, pc_analog_dead_zone = 20, pc_analog_run = 70, pc_rumble_strength = 100;
int pc_analog_pace = 1, pc_analog_curve = 100, pc_analog_min_speed = 10, pc_analog_anim_rate = 100, pc_analog_hysteresis = 15;
int pc_enemy_free_angle, pc_anim_blend = 100;
float pc_qol_skip_charging_name = 1.0f;
float pc_qol_skip_charging_hold_mine = 0.0f, pc_qol_skip_charging_hold_enemy = 0.35f;
int pc_qol_fast_travel = 1, pc_qol_fast_travel_cost, pc_qol_fast_travel_flat = 15, pc_qol_fast_travel_prompt = 1,
    pc_qol_fast_travel_prompt_anchor = 2;
float pc_qol_fast_travel_scale = 0.5f, pc_qol_fast_travel_prompt_offset_x = -0.025f,
    pc_qol_fast_travel_prompt_offset_y = 0.035f, pc_qol_fast_travel_prompt_scale = 1.0f;
float pc_ui_menu_opacity = 0.94f;
float pc_ui_wire_width = 1.5f;
int pc_ui_container_split = 1; // project_settings.cpp: the Container's split view
int pc_list_page_step = 0;      // project_settings.cpp: L1 / R1 list paging (list_paging.h)
int pc_ui_scale = 100;          // project_settings.cpp: Interface size (percent)
float pc_ui_text_min = 0.0f;    // project_settings.cpp: smallest text (percent of the height)
float pc_ui_text_stem_darkening = 0.5f; // ui_text.c: stem darkening (output pixels)
int pc_hud_figure_mode;         // hud_figure.c: Ashley's status figure (PC_FIGURE_AUTO)
int pc_ui_menu_tint, pc_ui_menu_tint_custom[3] = {8, 7, 7};
// ui_theme.cpp: the theme file's ground (#110f0e), Lea Monde's colour (ui_tint.cpp)
void pc_ui_theme_file_ground_rgb(int* r, int* g, int* b) { *r = 0x11, *g = 0x0f, *b = 0x0e; }
int pc_lighting_preset = PC_PRESET_HIGH, pc_gi_method = PC_GI_PROBES, pc_shadow_mode = PC_SHADOWS_MAPS,
    pc_haze_quality = PC_HAZE_LOW, pc_ao = 1;
int pc_ui_text, pc_ui_upscale, pc_ui_subpixel, pc_ui_lines = 1, pc_ui_outline_boost, pc_ui_bubbles;
int pc_button_prompts, pc_button_prompts_style;
float pc_button_prompts_scale = 0.7f;
int pc_gameplay_walls, pc_gameplay_walls_see_style, pc_gameplay_walls_see_dither_noise,
    pc_gameplay_walls_see_enemies = 1;
float pc_gameplay_walls_see_radius = 150, pc_gameplay_walls_see_softness = 0.5f, pc_gameplay_walls_see_opacity = 0.2f,
      pc_gameplay_walls_see_dither_scale = 1, pc_gameplay_walls_see_whole = 0.35f;
float pc_gameplay_walls_angle = 45, pc_gameplay_walls_near = 600;
int pc_see_player = 1, pc_see_player_style, pc_see_player_dither_noise; // see_player.c: auto, soft
float pc_see_player_radius = 90, pc_see_player_taper = 0.75f, pc_see_player_behind = 8, pc_see_player_softness = 0.4f, pc_see_player_opacity, pc_see_player_height = 100,
      pc_see_player_floor = 16, pc_see_player_stop = 40, pc_see_player_dither_scale = 1;
int pc_occlusion; // occlusion.c: off (silhouettes)
float pc_occlusion_visibility = 0.35f, pc_occlusion_radius = 96, pc_occlusion_softness = 0.45f;
int pc_occlusion_style = 0, pc_occlusion_dither_animate = 0;
float pc_occlusion_dither_scale = 1, pc_occlusion_dither_density = 1, pc_occlusion_silhouette_ashley = 0.3f,
    pc_occlusion_silhouette_brightness = 1;
float pc_occlusion_tint_ashley[3] = { 0.42f, 0.50f, 0.60f }, pc_occlusion_tint_enemy[3] = { 0.58f, 0.26f, 0.22f };

int pc_hw_scale_auto; // internal_resolution auto (gpu_hw.c): pc_hw_set_scale(0)
int pc_hw_set_scale(int scale)
{
    stub.set_scale_calls++;
    stub.last_scale = scale;
    pc_hw_scale_auto = scale == 0;
    if (scale)
        pc_hw_scale_setting = scale;
    return scale;
}

void pc_settings_save(void) { stub.saves++; }

int pc_aa_msaa_max(void) { return stub.msaa_max; }

// The lighting keys the rows use, as lighting_quality.cpp parses them.
int pc_lighting_set(const char* key, const char* value)
{
    std::snprintf(stub.last_lighting, sizeof stub.last_lighting, "%s %s", key, value);
    stub.lighting_calls++;
    static const char* const presets[] = {"original", "low", "medium", "high", "ultra", "custom"};
    static const char* const gi[] = {"off", "screen", "probes", "path"};
    static const char* const shadows[] = {"off", "maps", "traced"};
    static const char* const haze[] = {"off", "low", "high"};
    auto pick = [&](const char* const* names, int n, int* var) {
        for (int i = 0; i < n; i++)
            if (!std::strcmp(value, names[i]))
                return *var = i, 1;
        return 0;
    };
    if (!std::strcmp(key, "lighting_preset"))
        return pick(presets, 6, &pc_lighting_preset);
    if (!std::strcmp(key, "gi_method"))
        return pick(gi, 4, &pc_gi_method);
    if (!std::strcmp(key, "shadows"))
        return pick(shadows, 3, &pc_shadow_mode);
    if (!std::strcmp(key, "haze"))
        return pick(haze, 3, &pc_haze_quality);
    if (!std::strcmp(key, "dynamic_lights"))
        return pc_lights_enabled = value[0] == '1', 1;
    if (!std::strcmp(key, "ao"))
        return pc_ao = value[0] == '1', 1;
    return 0;
}

// No ray tracing here: path-traced GI, traced shadows and High haze are out.
const char* pc_lighting_unavailable(const char* key, int value)
{
    if (!std::strcmp(key, "gi_method") && value == PC_GI_SCREEN)
        return "Screen-space GI is not implemented yet";
    if (!stub.traced && ((!std::strcmp(key, "gi_method") && value == PC_GI_PATH)
            || (!std::strcmp(key, "shadows") && value == PC_SHADOWS_TRACED)
            || (!std::strcmp(key, "haze") && value == PC_HAZE_HIGH)))
        return "Needs a GPU with Vulkan ray queries";
    return nullptr;
}

void pc_lighting_caps(pc_lighting_caps_t* c)
{
    std::memset(c, 0, sizeof *c);
    c->hardware = pc_hw_active;
    c->vulkan = stub.vulkan;
    c->ray_query = stub.traced && stub.vulkan;
    c->traced = stub.traced;
}

#ifndef UI_SETTINGS_PROBE_HOOKS
// The game's options (game_options.c's contract).
int pc_game_option_get(int option)
{
    return option >= 0 && option < PC_GAME_OPT_COUNT ? stub.game[option] : -1;
}
const char* pc_game_option_unavailable(int option)
{
    if (option == PC_GAME_OPT_PUZZLE_MODE && stub.puzzle_disabled)
        return "Cannot change in the middle of a puzzle";
    if (option == PC_GAME_OPT_VIBRATION)
        return "No effect on PC yet";
    return nullptr;
}
int pc_game_option_set(int option, int choice)
{
    stub.game_sets++;
    if (pc_game_option_unavailable(option) || stub.game[option] == choice)
        return 0;
    stub.game[option] = choice;
    return 1;
}
#else
int pc_window_mode_get(void) { return stub.window_mode; }
void pc_window_mode_set(int mode) { stub.window_mode = mode; }
static const char* const stub_mode_values[] = {"desktop", "1920x1080@60", "1280x720@60"};
static const char* const stub_mode_labels[] = {"Desktop", "1920 x 1080, 60 Hz", "1280 x 720, 60 Hz"};
int pc_fullscreen_mode_count(void) { return 3; }
const char* pc_fullscreen_mode_label(int i) { return i >= 0 && i < 3 ? stub_mode_labels[i] : nullptr; }
const char* pc_fullscreen_mode_value(int i) { return i >= 0 && i < 3 ? stub_mode_values[i] : nullptr; }
int pc_fullscreen_mode_current(void)
{
    for (int i = 0; i < 3; i++)
        if (!std::strcmp(stub.fullscreen_mode, stub_mode_values[i]))
            return i;
    return 0;
}
void pc_fullscreen_mode_choose(const char* value)
{
    std::snprintf(stub.fullscreen_mode, sizeof stub.fullscreen_mode, "%s", value ? value : "desktop");
}
// boot_window.c's contract: the setting (wanted), held on while display pacing (present_pacing 1) runs.
static int stub_vsync;
int pc_vsync_held(void) { return pc_present_pacing == 1; }
int pc_vsync_get(void) { return stub_vsync || pc_vsync_held(); }
int pc_vsync_wanted(void) { return stub_vsync; }
void pc_vsync_set(int on) { stub_vsync = on != 0; }
int pc_master_volume_get(void) { return stub.volume; }
void pc_master_volume_set(int volume) { stub.volume = volume; }
int pc_brightness_get(void) { return stub.brightness; }
void pc_brightness_set(int value) { stub.brightness = value; }
int pc_ui_capture_begin(void) { return ++stub.captures, 1; }
#endif
}

Stub stub;

#include "blend_style.h"
#include "game_clock.h" /* game time: pc_clock_seconds */
#include "range_disk.h"
#include "hud_figure.h"
#include <mutex>
// User settings for everything not tied to a room: graphics, post effects,
// path tracer quality and shared lighting values. Loaded at startup from the
// file named by ROOD_SETTINGS (pc/run-game.sh passes pc/user/settings.cfg;
// tests leave it unset and keep the built-in defaults), saved from the
// editor (File > Save settings) and reloaded when the file changes on disk.
// One "key value..." line per setting; unknown keys are ignored.
#include "view.h"
#include "hud/hud.h"
#include "hud/ui_damage.h"
#include "render_thread.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <map>
#include <set>
#include <string>
#include <vector>

extern "C" {
extern int pc_gl_filter, pc_gl_aspect, pc_hw_perspective, pc_hw_subpixel,
    pc_hw_interpolate, pc_hw_texture_filter, pc_hw_scale, pc_hw_scale_setting, pc_hw_scale_hold,
    pc_present_rate, pc_present_pacing;
int pc_hw_set_scale(int scale);
extern int pc_gi_enabled, pc_rt_shadows, pc_baked_shadows, pc_shadow_samples, pc_gi_bounces, pc_gi_rays,
    pc_fog_steps, pc_gi_denoise, pc_baked_estimate, pc_glow_shadows;
extern float pc_shadow_history, pc_shadow_motion_clip, pc_gi_resolution;
extern int pc_lights_enabled;
extern float pc_shadow_softness, pc_normal_smoothing;
extern int pc_drop_shadow_mode __attribute__((weak)); // battle builds (actor_shadow.c)
extern int pc_native_occlusion, pc_native_actor_order, pc_native_room_order,
    pc_room_texture_lod, pc_vertex_snap;
extern float pc_native_actor_window; /* render.c: characters in the room's PS1 order near its surfaces */
extern int pc_editor_hide_masks, pc_editor_game_cutaway, pc_editor_cutaway, pc_editor_cutaway_auto;
extern int pc_photo_full_room; /* room_native.c: a plugin's free camera sees the whole room */
extern float pc_editor_cutaway_radius, pc_editor_cutaway_opacity;
extern int pc_lights_snap;
extern int pc_lights_gizmo_space;
extern int pc_env_global; /* environment.cpp */
extern float pc_emissive; /* emissive.cpp: glowing surfaces' strength (0 off) */
/* emissive_editor.cpp: the texture view's look (editor_emissive_view_*) */
int pc_emissive_view_setting(const char* key, const char* rest);
void pc_emissive_view_settings_write(FILE* f);
extern int pc_fog_global; /* atmosphere.cpp */
/* cutscene.cpp: the cutscene player's marks and the instant replay */
extern int pc_take_interval, pc_take_marks_max, pc_take_budget_mb, pc_instant_replay, pc_instant_replay_seconds,
    pc_instant_replay_interval, pc_cutscene_auto_advance;
extern float pc_cutscene_dialogue_seconds;
extern float pc_fog_disturb[4]; /* atmosphere.cpp: the interactive fog's weights per source */
extern int pc_fog_sim_budget;
extern int pc_fog_volume_render, pc_fog_volume_steps, pc_fog_volume_steps_gl, pc_fog_volume_shadows; /* atmosphere.cpp */
extern float pc_fog_volume_resolution, pc_fog_volume_history, pc_fog_volume_ambient, pc_fog_volume_glow,
    pc_fog_volume_scattering, pc_fog_volume_halo;
extern float pc_fog_detail_wind, pc_fog_detail_rise, pc_fog_flow_cycle; /* atmosphere.cpp */
extern int pc_dust, pc_particles_lights, pc_particles_glow_shadows, pc_particles_cpu_rays; /* particles.cpp */
extern float pc_dust_low, pc_particles_glow;
extern float pc_lights_snap_move, pc_lights_snap_angle;
/* Gameplay options, read by the game side. qol_weapon_slots: the weapon
 * slots quick swap on L2 + R2 (weapon_slots.c, battle builds), off by default. */
int pc_qol_weapon_slots;
extern "C" int pc_container_capacity; /* ui/container_caps.c */
/* file_cue_extra_ms, file_cue_max_ms (main.c pc_file_cue_hold): a chosen file is read or written once the select sound has
 * ended and file_cue_extra_ms more have passed (file_cue_max_ms at most), so the select and done sounds stay two cues. */
extern "C" {
int pc_file_cue_extra_ms = 100;
int pc_file_cue_max_ms = 2000;
}
/* title_menu_panel 1 (default) | 0: what is behind the title menu's labels. 1 (soft): the original disc's darker panel (the ring's lines and text
 * dimmed so the labels read), its edges feathered into the backdrop over title_menu_feather game pixels (0..64) so no rectangle shows; 0 (clear): the
 * plain backdrop, the ring's text running under the labels (TITLE 22C.c _uploadMenuPatch). */
int pc_title_menu_panel = 1, pc_title_menu_feather = 24;
#include "save_picture.h"
/* Its look and timing (weapon_slots.c): qol_weapon_slots_name_ticks, how long
 * a swapped weapon's name stays up (game ticks); qol_weapon_slots_label<N>
 * (N 0..7: 0..3 the button group, 4..7 the D-pad group) a label's text x, y
 * and bullet x, y with the overlay slid in (PS1 pixels); qol_weapon_slots_hint
 * the x, y of the line under the overlay (what Select does). */
int pc_qol_weapon_slots_name_ticks = 150;
int pc_qol_weapon_slots_label[8][4] = {
    { 242, 99, 237, 101 }, { 214, 108, 213, 115 }, { 252, 111, 247, 113 }, { 223, 126, 223, 127 },
    { 94, 99, 89, 101 }, { 71, 112, 70, 115 }, { 103, 117, 98, 113 }, { 81, 124, 80, 127 },
};
int pc_qol_weapon_slots_hint[2] = { 160, 142 };
/* With ui_text font the labels and the hint are set in the labels style (hud/hud_draw.cpp pc_weapon_slots_text_draw): its
 * font, stretch, tracking and outline are ui_text_labels_*; qol_weapon_slots_text_cap is the capitals' height in PS1 pixels
 * at labels size 1 (7: the overlay's own words), qol_weapon_slots_text_dy moves them down (PS1 pixels, from the capitals'
 * middle on the game's glyph row's), qol_weapon_slots_color0..3 the lettering's red, green, blue for the game's palettes
 * (white, yellow, orange, dim). */
float pc_qol_weapon_slots_text_cap = 7.0f, pc_qol_weapon_slots_text_dy = 5.0f;
int pc_qol_weapon_slots_color[4][3] = { { 255, 255, 255 }, { 255, 255, 28 }, { 255, 80, 72 }, { 144, 144, 168 } };
/* skip_intro: start at the title, without the publisher and developer logos
 * and the intro movie (boot_runtime.c); off by default (the original start). */
int pc_skip_intro;
/* qol_map_invert: the map screen pans the other way on both axes (MENU5);
 * qol_fp_invert_y: up/down look the other way in the first-person view
 * (BATTLE vs_field_updateFirstPersonCamera), the D-pad and the right stick alike. Off by
 * default. */
int pc_qol_map_invert, pc_qol_fp_invert_y;
/* rumble_strength: the gamepad's motors, percent of what the game's actuator
 * bytes ask for (boot_gamepad.c; the game's own Vibration setting still gates
 * what it asks for); 0 is off. analog_move: the left stick walks and runs
 * Ashley at any angle (analog_move.c; on by default, a gamepad's stick: the d-pad's eight
 * directions stay the original's); analog_dead_zone and analog_run are percent of
 * the stick's travel: below the dead zone nothing moves, from analog_run up
 * Ashley runs (the D-pad's pace), between he walks (the pace R2 held gives). */
int pc_rumble_strength = 100;
/* audio_latency_ms: how much sound the audio thread keeps queued ahead of the audio device
 * (audio_output.c; 10..500). More rides out a longer stall of that thread on a loaded machine, and
 * delays what is heard by as much. Without an audio device the sound is clocked by the game's fields
 * instead and this does nothing. */
int pc_audio_latency_ms = 50;
/* gi_tex_pairs_max: how many (page, palette) pairs the traced lighting keeps as texture resources at once (gpu_hw.c; 16..4096). The pairs of rooms
 * left behind are let go when the next room's triangles are built, so this bounds one room and its casters; a pair past it is read the unflagged way
 * (render_stats gi_tex_pairs_dropped counts them). */
int pc_gi_tex_pairs_max = 4096;
bool pc_xa_replace = true; /* use plugin WAVs at XA stream start */
bool pc_sample_replace = true; /* use plugin WAVs when a sample bank is loaded */
/* sound_autopan_quirk: the LFO wave types of 16 and up (auto pan 30, 40, 65, 72 in MUSIC047, 147, 159, 169, 172) read a few
 * bytes of the PS1 executable's code as their wave on the original (25AC.c pc_sound_lfo_wave). 1 (default): the same, so those
 * tracks sound as they did; 0: a flat wave, no pan movement. */
int pc_sound_autopan_quirk = 1;
int pc_analog_move = 1, pc_analog_dead_zone = 20, pc_analog_run = 70;
/* analog_pace: 1 (default) the stick's pressure is Ashley's speed, continuous (analog_min_speed percent of the run at the
 * dead zone's edge, the run at a full push, along analog_curve percent: 100 linear, 25..400); 0 the original's two paces
 * (analog_run). analog_anim_rate: how far his stride's playback follows the speed (0 the original's fixed rate, 100 the
 * feet keep up). analog_hysteresis: degrees past a 45 degree boundary his facing must go before chests, doors, blocks
 * and the step lock pick the other of two tile directions (0 the original's nearest; analog_move.c). enemy_free_angle:
 * the enemies' free-angle steps carry the step's lost fraction too, so their heading is exact (0 the original's). */
int pc_analog_pace = 1, pc_analog_curve = 100, pc_analog_min_speed = 10, pc_analog_anim_rate = 100, pc_analog_hysteresis = 15;
int pc_enemy_free_angle;
/* anim_blend: percent; Ashley's slowed stride is drawn at the fraction between its animation ticks (pose_blend.c), so a
 * light push on the stick moves his feet on every image instead of every few. 0 is the original's stepped poses; game
 * state is the same either way (draw only). */
int pc_anim_blend = 100;
/* hud_label_opaque: the battle stat bars' label (HP, MP, RISK) is drawn as an
 * opaque sprite (1, default), like its digits; 0 draws the original's
 * semi-transparent one (BATTLE _renderStatBar, sprite flag 0x180). */
int pc_hud_label_opaque = 1;
/* opacity_2d: 2D drawn at an opacity (a text box's text fading out) is drawn
 * as primitives on the hardware renderer (1, default); 0 keeps the game's own
 * read-back and upload (gpu_hw.c pc_hw_opacity_on; ROOD_OPACITY_2D, when set,
 * wins). */
int pc_opacity_2d = 1;
/* Enemy difficulty: pending user settings; active values live with game state. */
int pc_difficulty_base_percent, pc_difficulty_clear_percent;
/* Boot-only builds have no BATTLE unit. The strong game-owned definitions are snapshotted. */
int pc_difficulty_active_base __attribute__((weak)), pc_difficulty_active_clear __attribute__((weak)),
    pc_difficulty_active_completions __attribute__((weak));
/* menu_fade plain | original: a main-menu screen's background fade (MAINMENU _renderBackground, over the same 8
 * game frames either way). plain (default): the field dims to black (a black tile at the opacity), then the menu's
 * picture comes in from black; original: the game's own cross-fade of the menu's picture added to a half-blend of
 * the previous screen. Plain needs 2D at an opacity (opacity_2d, the hardware renderer): without it the original
 * runs. menu_fade_dip (0..1) is where in the fade the field is black. */
int pc_menu_fade = 1;
/* list_page_step: L1 / R1 move a list's cursor this many rows (list_paging.h; 0 off), stopping at the list's ends: loot,
 * the workshop's item lists, the quick item list, Score, the map's areas, Magick, ..., and the item lists whose L1 / R1
 * change the category (classic Items and Storage, the modern Container), which change it with L2 / R2 instead while
 * this is on. Off by default (the original's L1 / R1); 8 is a page of the loot and bag lists. Status' character and
 * the modern menus' tabs keep L1 / R1 and do not page. */
extern "C" {
int pc_list_page_step = 0;
}
float pc_menu_fade_dip = 0.5f;
/* info_box_* (the text boxes' band and header: INFORMATION, CAUTION, CHECK, the scene messages; battle_helpers.c pc_info_box_emit): the classic
 * look's numbers for the one layout the band, its fading edge and the header are made from. The band is black over the picture, solid past
 * a feather of info_box_feather_min .. info_box_feather_max game lines (the box's growing lines first, the settled box's the least) whose
 * opacity runs from info_box_alpha_near to info_box_alpha_far (0..1); it covers info_box_cover game pixels past the screen's sides.
 * The header sits info_box_inset from the viewport's left edge, its top info_box_header_dy from the box's settled top (240 - (13 lines + 4));
 * the body's first line sits info_box_body_dy from the same top, a menu's information text info_box_body_indent past the inset. All are
 * in game pixels of the viewport's height / 240, the same in output pixels whatever the aspect mode (pc_info_box_pixel_ratio). */
extern "C" {
float pc_info_box_feather_min = 4.0f, pc_info_box_feather_max = 16.0f, pc_info_box_alpha_near = 0.0f, pc_info_box_alpha_far = 1.0f,
      pc_info_box_cover = 96.0f, pc_info_box_inset = 10.0f, pc_info_box_body_indent = 6.0f, pc_info_box_header_dy = -3.0f, pc_info_box_body_dy = 6.0f;
/* The output pixels of a game pixel across, over those of one down (1: square: the fit modes; the stretch mode of a window of another shape: not). */
extern int pc_gl_view[4] __attribute__((weak));
float pc_info_box_pixel_ratio(void)
{
    if (!&pc_gl_view || pc_gl_view[2] <= 0 || pc_gl_view[3] <= 0)
        return 1.0f;
    return ((float)pc_gl_view[2] * pc_view_k(pc_view_n()) /* the view record's squeeze (view.h) */ / 320.0f) / ((float)pc_gl_view[3] / 240.0f);
}
}
/* quick_sort_hint: the classic quick item list (L2 + Up) shows the game's Square button and SORT (MAINMENU C48.c). */
extern "C" int pc_quick_sort_hint;
int pc_quick_sort_hint = 1;
extern "C" int pc_hw_opacity_on(void) __attribute__((weak)); /* hw_registry.c */
extern "C" int pc_native_sphere; /* draw_items.c */
extern "C" float pc_weather_density, pc_weather_size, pc_weather_brightness; /* draw_items.c (weather_native.inc) */
extern "C" float pc_effect_brightness; /* draw_items.c (prim_native.inc) */
extern "C" int pc_effect_hidden_by_surfaces; /* effect_native.c */
extern "C" float pc_weather_box_size, pc_weather_box_density, pc_weather_box_fade;
extern "C" int pc_bubble_shadow_dx, pc_bubble_shadow_dy, pc_bubble_shadow_color, pc_bubble_outline_color, pc_bubble_outline_width; /* draw_items.c (bubble_native.inc) */
extern "C" float pc_sky_dome_scale, pc_sky_dome_lift; /* draw_items.c (sky_native.inc) */
extern int pc_hw_active __attribute__((weak));
extern int pc_ui_menus;
extern "C" int pc_classic_parity_on(void) __attribute__((weak)); /* classic_parity.c: ROOD_CLASSIC_PARITY (the gate compares the game's own draws) */
extern "C" int pc_present_ui_record_on(int kind)
{
    if (kind == PC_HUD_FIGURE) // (Ashley's model in place of the limb sprites: its own setting, and on whatever the menus are)
        return pc_hud_figure_native();
    if (pc_ui_menus || !&pc_hw_active || !pc_hw_active)
        return 0;
    switch (kind) {
    case PC_HUD_DAMAGE: /* (the parity gate checks the game's own numbers: the presenter would take them out of its frame) */
        return pc_ui_damage_ready() && !(pc_classic_parity_on && pc_classic_parity_on());
    case PC_HUD_ACTOR_WORD:
        return pc_ui_actor_word_ready();
    case PC_HUD_GAUGES:
        return pc_ui_gauges_ready();
    default:
        return 0;
    }
}
/* The classic menus' pointing hand glides between cells at the display's rate (pc/docs/plans/2026-12-01-t2-display-rate.md). The glide is
 * data: ui_glide_curve (the exponent of the ease-out: 1 linear) and ui_glide_max (the farthest a hand glides, in game pixels: a longer move jumps). */
float pc_ui_glide_curve = 2.0f, pc_ui_glide_max = 48.0f;
extern "C" int pc_window_display_images(void) __attribute__((weak)); /* boot_window.c: images a vsync can show at the display's refresh */
/* The modern menus (ui_menus 1) at the display's rate on Vulkan (issue #33, pc/docs/plans/2026-12-01-t2-display-rate.md "Why the modern UI
 * is at 60, not 144"). The overlay is built once per game field; the menus are drawn again, visual only (no input, no requests, no plugin
 * frame), ui_modern_phases times a field at even steps of it, and each image shows the picture nearest its time (on a 60 Hz
 * display the overlay is the one build). ui_modern_phases 0 (auto: two for each image a vsync can show, at most 8) | 2 .. 8. */
int pc_ui_modern_phases = 0;
extern "C" int pc_present_modern_phases(void)
{
    if (!(pc_hw_interpolate && &pc_hw_active && pc_hw_active))
        return 1;
    int images = pc_window_display_images ? pc_window_display_images() : 1;
    if (images < 2)
        return 1;
    if (pc_ui_modern_phases > 0)
        return pc_ui_modern_phases;
    return images * 2 > 8 ? 8 : images * 2;
}
/* load_screen auto | always, load_screen_delay (seconds; T9, pc/docs/plans/2026-11-29-t9-disc-assets.md): the NOW LOADING picture and the waits
 * of the load paths (start-up, the restart from play, title into the game, and a room change: no picture there, the screen stays the transition's black). auto (default): the load completes as soon as its work is done
 * (a file is read when asked for; the game's per-vsync countdowns and the fixed waits are not slept through) and the picture appears only
 * when a load is still going after load_screen_delay (default 0.5 s; an image of the host's: the load's vblanks are the same); always: the original picture and waits, as main's. */
int pc_load_screen = 0; /* 0 auto, 1 always */
float pc_load_screen_delay = 0.5f;
extern "C" int pc_pause_unfocused = 1; /* the game stands still while its window has lost the focus (boot_window.c, dev_rpc.c) */
/* watch_files: files edited outside the game reload live (files_due.h pc_watch_files). Off on Windows, where each look is a slow
 * call and the watchers look many times a second; the developer overlay and the editor watch whatever this says. */
#ifdef _WIN32
extern "C" int pc_watch_files_setting = 0;
#else
extern "C" int pc_watch_files_setting = 1;
#endif
extern "C" {
bool pc_disc_log_reads = false;
}
/* movie_filter 0 | 1 (T21 M4): how the presenters sample the intro movie's 320x224 picture: 0 nearest (the original's hard pixels, the default),
 * 1 bilinear. */
extern "C" int pc_movie_filter = 0;
extern "C" int pc_movie_scale = 0; /* fit | fill */
extern "C" int pc_load_screen_auto(void) { return pc_load_screen == 0; }
extern "C" float pc_load_screen_delay_seconds(void) { return pc_load_screen_delay; }
/* The plain fade at a step of the game's (1..15 of 16: the main menu's _renderBackground, and the classic Lua's menu_background):
 * 1 and the opacity (0..256) of the black tile over the field (dim) and of the menu's picture (open) at this step; 0 when the
 * game's own cross-fade runs (menu_fade original, or no 2D at an opacity: the null renderer, opacity_2d 0). */
extern "C" int pc_menu_fade_levels(int step, int* dim, int* open)
{
    if (!pc_menu_fade || !pc_hw_opacity_on || !pc_hw_opacity_on())
        return 0;
    float cut = pc_menu_fade_dip < 0.05f ? 0.05f : pc_menu_fade_dip > 0.95f ? 0.95f : pc_menu_fade_dip;
    float t = (float)step / 16.0f, black = t / cut, shown = (t - cut) / (1.0f - cut);
    black = black < 0.0f ? 0.0f : black > 1.0f ? 1.0f : black;
    shown = shown < 0.0f ? 0.0f : shown > 1.0f ? 1.0f : shown;
    *dim = (int)(black * 256.0f + 0.5f), *open = (int)(shown * 256.0f + 0.5f);
    return 1;
}
/* qol_map_controls: the map screen's right stick and triggers (map_pad.h):
 * 0 Modern (default: the right stick turns and tilts, L2 / R2 zoom), 1
 * Original (the PlayStation's: L2 / R2 + right stick, the stick pans). */
int pc_qol_map_controls;
/* qol_skip_charging: battle charging (a spell's casting, an item's or a
 * Break Art's wind-up before it takes effect) is skipped, the action's
 * outcome unchanged (charge_skip.c): 0 off (the original, default), 1 Skip
 * (older settings' 2 too: their Fast and Skip ran it faster). Whose actions:
 * qol_skip_charging_who 0 mine (Ashley's, default), 1 all (enemies' too).
 * qol_skip_charging_name: how long a skipped wind-up's name window stays up
 * at least, seconds (0..2, default 1; 0 closes it at the release, never
 * longer than the original's own 2 s).
 * qol_skip_charging_hold_mine / _hold_enemy: how much of a skipped wind-up's
 * hold is shown first, paced, from the camera's arrival at the caster,
 * seconds (0..1.5; never longer than the original's own hold): for Ashley's
 * actions (default 0) and for the enemies' (default 0.35: a beat to see the
 * spell or art coming, and not press into its release, charge_skip.inc). */
int pc_qol_skip_charging, pc_qol_skip_charging_who;
int pc_santa_hats; /* santa_hat.c: 1 a hat on every character whose head the model names */
float pc_qol_skip_charging_name = 1.0f;
float pc_qol_skip_charging_hold_mine = 0.0f, pc_qol_skip_charging_hold_enemy = 0.35f;
/* qol_confirm_cross: Cross confirms and Circle cancels in menus and dialogs;
 * qol_field_cross_attack: in the field Cross draws the weapon and attacks,
 * Circle interacts and sheathes. Off by default; button_roles.c exchanges the
 * two buttons in the pad word where the game's context calls for it. */
int pc_qol_confirm_cross, pc_qol_field_cross_attack;
/* shortcut_menu hold | tap (or 0 / 1): how the shortcut menu opens. hold (the game's own): open while L2 is held.
 * tap: L2's press opens it and it stays open until L2 is pressed again, a shortcut is chosen or Cross with nothing
 * on its slot closes it (battle_exec.zig field modes 1 and 6); R2 held then counts as L2 + R2 (weapon_slots.c).
 * An accessibility option; one setting for every shortcut menu. */
int pc_shortcut_menu;
static const char* const shortcut_menu_names[2] = { "hold", "tap" };
/* Fast travel (fast_travel.h, pc/docs/Fast_Travel.md): qol_fast_travel offers
 * the game's Teleportation from the first Circle of Magic once the prologue is
 * over (on by default; the game's own unlock always applies); while it is
 * on, before and after the game's own unlock, a trip costs
 * qol_fast_travel_cost 0 free (default), 1 flat
 * (qol_fast_travel_flat MP), 2 scaled (qol_fast_travel_scale x the game's), 3
 * the game's. The Travel prompt on a Circle: qol_fast_travel_prompt, its
 * place in the game picture (fast_travel_prompt.cpp): the anchor (0 top left,
 * 1 top, 2 top right (default), 3 left, 4 centre, 5 right, 6 bottom left, 7
 * bottom, 8 bottom right; the plate's same corner or edge goes there), moved
 * by offset_x / _y (fractions of the picture's width / height, + right and
 * down), its size (x qol_fast_travel_prompt_size), and how long it stays after
 * the field last offered travel (qol_fast_travel_prompt_seconds, 0.13: game time,
 * whole fields). */
int pc_qol_fast_travel = 1, pc_qol_fast_travel_cost = 0, pc_qol_fast_travel_flat = 15, pc_qol_fast_travel_prompt = 1,
    pc_qol_fast_travel_prompt_anchor = 2;
float pc_qol_fast_travel_prompt_seconds = 0.13f;
/* The Travel prompt's look (fast_travel_prompt.cpp): drawn like the HUD's
 * own words, the HUD labels' font (ui_text_labels_font), outlined, no plate
 * unless qol_fast_travel_prompt_backdrop; sizes in the menus' layout units
 * (720 high); colours red, green, blue, alpha 0..1; stretch 0: the HUD
 * labels' (ui_text_labels_stretch). Button prompts' icon (x the text size),
 * icon-to-verb gap and the verb's tracking (em), shared with the menus' hint
 * bar (ui/ui_draw.cpp): ui_prompt_icon, ui_prompt_gap, ui_prompt_tracking. */
int pc_qol_fast_travel_prompt_backdrop = 0;
float pc_qol_fast_travel_prompt_size = 18, pc_qol_fast_travel_prompt_stroke = 2.5f,
    pc_qol_fast_travel_prompt_stretch = 0, pc_qol_fast_travel_prompt_pad_x = 12, pc_qol_fast_travel_prompt_pad_y = 6,
    pc_qol_fast_travel_prompt_border = 1;
float pc_qol_fast_travel_prompt_color[4] = { 0.922f, 0.894f, 0.839f, 1.0f },
    pc_qol_fast_travel_prompt_stroke_color[4] = { 0.0f, 0.0f, 0.0f, 0.88f };
float pc_ui_prompt_icon = 1.6f, pc_ui_prompt_gap = 9, pc_ui_prompt_tracking = 0.22f;
float pc_qol_fast_travel_scale = 0.5f, pc_qol_fast_travel_prompt_offset_x = -0.025f,
    pc_qol_fast_travel_prompt_offset_y = 0.035f, pc_qol_fast_travel_prompt_scale = 1.0f;

/* Modern menus (pc/src/ui, pc/docs/Modern_Menus.md): 0 the game's own
 * menus, 1 the modern shell. Off by default until the screens are verified. */
int pc_ui_menus;
/* Modern menus' Container (pc/docs/Modern_Menus.md "Container"): 1 the bag and the container side by side, one action
 * moves an item across (the original's single transfer, whole); 0 the original's steps (a direction, staging, the
 * commit). Read when the container opens. */
int pc_ui_container_split = 1;
/* Modern menus: the opacity of their backdrop over the game and their panels
 * (System > Interface > Menu opacity; ui/ui_theme.cpp theme()), 0..1. The
 * default is the theme's own ground alpha (0xF0): the menus' look before the
 * setting. */
float pc_ui_menu_opacity = 0.94f;
/* settings ui_scale (percent, 100..175) and ui_text_min (percent of the picture's height, 0 off): the modern menus' and
 * HUD's size for play at a distance (ui_draw.cpp pc_ui_layout_scale, hud_draw.cpp, ui_text.c pc_ui_text_scale). */
int pc_ui_scale = 100;
float pc_ui_text_min = 0.0f;
/* Modern menus: the backdrop and panel colour (System > Interface > Menu
 * tint; ui/ui_tint.h, ui/ui_theme.cpp theme()). 0 Lea Monde = the theme
 * file's own colours (the default). */
int pc_ui_menu_tint;                         /* PC_UI_TINT_* */
int pc_ui_menu_tint_custom[3] = { 8, 7, 7 }; /* Custom's colour, 0..31 per channel */
}
#include "camera_stick.h" /* the right-stick camera (camera_stick_*) */
#include "cursor_autohide.h" /* the mouse cursor hides after the gamepad (cursor_autohide) */
#include "editor_overlays.h"
#include "gameplay_walls.h" /* gameplay_walls_angle, _radius, _near, _see_* */
#include <cstdio>
#include "occlusion.h" /* occlusion off | fade | fade_silhouette | silhouette, occlusion_* */
#include "actor_rim.h" /* actor_rim_* (the characters' rim light) */
#include "see_player.h" /* see_player off | auto | on, see_player_* */
#include "lighting_quality.h" /* the lighting quality keys (lighting_preset, gi_method, shadows, ...) */
#include "probe_gi.h"
#include "ui_upscale.h" /* 2D / UI: ui_upscale nearest | mmpx, ui_subpixel */
#include "ui/option_peek.h" /* ui_preview_fade */
extern int pc_menu_slide; /* gpu_hw.c */
extern float pc_menu_end_fade, pc_menu_end_fade_length; /* gpu_hw.c */
#include "ui_text.h"    /* 2D / UI: ui_text original | font, ui_text_<style>_font ... */
#include "ui_bubbles.h" /* 2D / UI: ui_lines, ui_outline_boost, ui_bubbles, ui_bubble_outline */
#include "button_prompts.h" /* button_prompts auto | ...; bind_key_* / bind_pad_* */
#include "antialias.h" /* aa (msaa4+smaa ...), aa_downsample */
#include "lighting_layers.h" /* lighting_packs, lighting_active_pack */
#include "platform.h"
#include "display_confirm.h" /* risky display changes save their old values until kept */
#include "ui/ui_tint.h" /* ui_menu_tint lea_monde | classic | ... | custom, ui_menu_tint_custom r g b */
#include "post.h" /* post_* (post profiles; the old post_flags, focus_mode, ... still load) */
#include "editor_selection.h" /* editor_hidden_<zone>_<room>: objects hidden in the editor */
#include "editor_colour.h" /* editor_colour_tabs, editor_recent_colours */
#include "lua/lua_runtime.h" /* plugins_elevated, plugin_enabled, plugin_order, plugin_grant, plugin_budget_* */
#include "editor_fit_window.h" /* editor_fit_window_offset, _kelvin */
#include "editor_shell.h" /* editor_shell_*, editor_palette_* */
#include "editor_library.h" /* editor_library_view, _docked, _window, _favourites */
#ifdef ROOD_VULKAN
#include "shader_reload.h" /* shader_reload, shader_reload_poll_ms */
#endif
extern bool pc_lights_show_gizmos;
extern "C" int pc_light_clock; /* lights.cpp: the lights animate on the wall clock (1) or the game's frames (0) */
extern "C" int pc_save_states; /* savestate_slots.c: the save state slots' keys act (0 off, default) */
namespace rood_lights {
extern int animate; /* light actors' flicker and pulse (lights.cpp) */
}

/* System > Display / Audio (pc/src/ui/ui_settings.h hooks): window_mode
 * windowed | borderless | fullscreen (boot_window.c), master_volume 0..100
 * (audio_output.c), brightness 0..100, 50 unchanged (gl_present.c). Applied
 * live through their setters; weak for builds without them. */
extern "C" {
int pc_window_mode_get(void) __attribute__((weak));
void pc_window_mode_set(int mode) __attribute__((weak));
int pc_master_volume_get(void) __attribute__((weak));
void pc_master_volume_set(int volume) __attribute__((weak));
int pc_brightness_get(void) __attribute__((weak));
void pc_brightness_set(int value) __attribute__((weak));
/* System > Display back-ends (boot_window.c): display, fullscreen_mode, vsync, remember_window, window_rect. */
const char* pc_display_setting(void) __attribute__((weak));
void pc_display_choose(const char* value) __attribute__((weak));
const char* pc_fullscreen_mode_setting(void) __attribute__((weak));
void pc_fullscreen_mode_choose(const char* value) __attribute__((weak));
int pc_vsync_wanted(void) __attribute__((weak));
void pc_vsync_set(int on) __attribute__((weak));
int pc_window_remember_get(void) __attribute__((weak));
void pc_window_remember_set(int on) __attribute__((weak));
int pc_window_rect_get(int out[4]) __attribute__((weak));
void pc_window_rect_set(const int r[4]) __attribute__((weak));
extern int pc_hw_scale_auto; /* gpu_hw.c: internal_resolution auto ("Match window") */
/* card1 / card2: the memory card files (memory_card.c), "" for pc/save/cardN.mcd. */
void pc_memory_card_set_path(int slot, const char* path);
const char* pc_memory_card_path_setting(int slot);
/* Native save folder (memory_card.c). */
char pc_setup_image[512]; /* setup_image: the disc image the setup screen last found right (ui_setup.cpp) */
void pc_save_dir_set(const char* path);
const char* pc_save_dir_setting(void);
}
static const char* const window_mode_names[3] = { "windowed", "borderless", "fullscreen" };

extern "C" int pc_gim_text; /* gim_text.cpp */
extern "C" float pc_gim_text_size, pc_gim_text_gradient, pc_gim_text_caps, pc_gim_text_glow;
extern "C" char pc_gim_text_fill[1024];
extern "C" int pc_gim_text_fill_force;

const char* const pc_blend_names[PC_BLEND_STYLE_COUNT] = { "classic", "linear", "modern", "opaque", "alpha" };
const char* const pc_trail_blend_names[2] = { "classic", "world" };
static std::mutex blend_mutex;
static pc_blend_settings blend_settings = { { PC_BLEND_MODERN, PC_BLEND_CLASSIC }, 0.5f, 1.0f, 1.0f, 0 };

pc_blend_settings pc_blend_get(void)
{
    const std::lock_guard<std::mutex> lock(blend_mutex);
    return blend_settings;
}

void pc_blend_set(pc_blend_settings settings)
{
    const std::lock_guard<std::mutex> lock(blend_mutex);
    blend_settings = settings;
}

namespace {
struct BlendOverride {
    int style = -1;
    float add_gain = -1.0f, half_alpha = -1.0f, sub_strength = -1.0f;
};

struct BlendOverrides {
    BlendOverride effects[PC_BLEND_EFFECT_COUNT];

    BlendOverrides()
    {
        const char* path = getenv("ROOD_BLEND_OVERRIDES");
        FILE* file = fopen(path && *path ? path : "pc/assets/blend/overrides.txt", "r");
        if (!file)
            return;
        const char* const names[] = { "", "save_point", "trail" };
        static_assert(sizeof names / sizeof names[0] == PC_BLEND_EFFECT_COUNT);
        char line[256];
        while (fgets(line, sizeof line, file)) {
            char effect[32], key[32], value[32];
            if (sscanf(line, "%31s %31s %31s", effect, key, value) != 3 || effect[0] == '#')
                continue;
            int id = 1;
            while (id < PC_BLEND_EFFECT_COUNT && strcmp(effect, names[id]))
                ++id;
            if (id == PC_BLEND_EFFECT_COUNT)
                continue;
            BlendOverride& entry = effects[id];
            if (!strcmp(key, "style")) {
                for (int style = 0; style < PC_BLEND_STYLE_COUNT; ++style)
                    if (!strcmp(value, pc_blend_names[style]))
                        entry.style = style;
                continue;
            }
            char* end;
            const float number = strtof(value, &end);
            if (end == value || *end || !(number >= 0.0f))
                continue;
            if (!strcmp(key, "add_gain") && number <= PC_BLEND_ADD_GAIN_MAX)
                entry.add_gain = number;
            else if (!strcmp(key, "half_alpha") && number <= 1.0f)
                entry.half_alpha = number;
            else if (!strcmp(key, "sub_strength") && number <= 1.0f)
                entry.sub_strength = number;
        }
        fclose(file);
    }
};
}

void pc_blend_apply_effect(pc_blend_effect effect, int* style, pc_blend_settings* settings)
{
    if (effect == PC_BLEND_EFFECT_TRAIL && !settings->trail_world) {
        *style = PC_BLEND_CLASSIC;
        return;
    }
    if (*style != PC_BLEND_MODERN || effect <= PC_BLEND_EFFECT_NONE || effect >= PC_BLEND_EFFECT_COUNT)
        return;
    static const BlendOverrides overrides;
    const BlendOverride& entry = overrides.effects[effect];
    if (entry.style >= 0)
        *style = entry.style;
    if (entry.add_gain >= 0.0f)
        settings->add_gain = entry.add_gain;
    if (entry.half_alpha >= 0.0f)
        settings->half_alpha = entry.half_alpha;
    if (entry.sub_strength >= 0.0f)
        settings->sub_strength = entry.sub_strength;
}

namespace {
struct Entry {
    const char* key;
    int* ints; // one of ints / floats / bools
    float* floats;
    int count;
    bool* bools;
};
#define I(key, var) { key, &(var), nullptr, 1, nullptr }
#define F(key, var) { key, nullptr, &(var), 1, nullptr }
#define FN(key, var, n) { key, nullptr, var, n, nullptr }
#define IN(key, var, n) { key, var, nullptr, n, nullptr }
#define B(key, var) { key, nullptr, nullptr, 1, &(var) }
const Entry entries[] = {
    I("internal_resolution_hold", pc_hw_scale_hold), /* presents a lower need must hold before the targets shrink */
    I("filter", pc_gl_filter),
    I("pause_unfocused", pc_pause_unfocused), /* 1 (default): the game holds, its sound stopped, while the window has lost the focus; 0 runs on */
    I("watch_files", pc_watch_files_setting), /* 1: files edited outside the game reload live; 0 (Windows default): only with F1 or the editor open */
    I("movie_filter", pc_movie_filter),
    B("disc_log_reads", pc_disc_log_reads),
    I("aspect", pc_gl_aspect),
    I("view_square", pc_view_square), /* 1: the internal resolution also meets the picture's width (square pixels at any shape); 0: the height alone */
    F("view_aspect_min", pc_view_aspect_min), /* the picture is never narrower than this shape (4:3 or more; bars below it) */
    F("view_aspect_max", pc_view_aspect_max), /* ... nor wider (a wider window shows bars at the sides) */
    I("perspective_textures", pc_hw_perspective),
    I("subpixel", pc_hw_subpixel),
    I("present_rate", pc_present_rate),
    I("render_thread", pc_render_thread), // 2 (default) the renderer on its own thread, async; 1 lockstep (the game thread waits for each call); 0 the renderer on the game's thread (render_thread.h)
    I("present_pacing", pc_present_pacing), // 0 classic (the fields' deadlines), 1 display (default) (the display's vblank, real-time phase)
    I("smooth_textures", pc_hw_texture_filter),
    I("ui_subpixel", pc_ui_subpixel),
    I("ui_outline_boost", pc_ui_outline_boost),
    F("ui_bubble_outline", pc_ui_bubble_outline),
    F("ui_wire_width", pc_ui_wire_width),
    /* The battle range disk as a decal (range_disk.c; "range_disk classic | decal" is parsed above): colour, the ramp down the screen, the rim's
     * softness, how far above the plane a surface still takes it (world units) and its fade, the up-facing surface. */
    FN("range_disk_color", pc_range_disk_color, 3),
    F("range_disk_top", pc_range_disk_top),
    F("range_disk_bottom", pc_range_disk_bottom),
    F("range_disk_rim", pc_range_disk_rim),
    F("range_disk_above", pc_range_disk_above),
    F("range_disk_below", pc_range_disk_below),
    F("range_disk_soft", pc_range_disk_soft),
    F("range_disk_up", pc_range_disk_up),
    /* The battle HUD's figure as Ashley's shaded model ("hud_figure sprite | model | auto" is parsed above; hud_figure.c): his pose (animation, frame), the bone of
     * each of 32 that moves each part (the game's limb: 0 and 1 the arms, 2 head, 3 body, 4 legs), the view (turn, tilt, size), the offset in game pixels, the lights
     * (azimuth, elevation, strength), the rim (strength, sharpness), the light everywhere, and the game's condition colours' saturation and brightness. */
    FN("hud_figure_pose", pc_hud_figure_pose, 2),
    FN("hud_figure_bones", pc_hud_figure_bones, PC_FIGURE_BONES),
    FN("hud_figure_view", pc_hud_figure_view, 3),
    FN("hud_figure_offset", pc_hud_figure_offset, 2),
    FN("hud_figure_key", pc_hud_figure_key, 3),
    FN("hud_figure_fill", pc_hud_figure_fill, 3),
    FN("hud_figure_fill_color", pc_hud_figure_fill_color, 3),
    FN("hud_figure_rim", pc_hud_figure_rim, 2),
    F("hud_figure_ambient", pc_hud_figure_ambient),
    F("hud_figure_wrap", pc_hud_figure_wrap),
    F("hud_figure_saturation", pc_hud_figure_saturation),
    F("hud_figure_brightness", pc_hud_figure_brightness),
    F("hud_figure_edge", pc_hud_figure_edge),
    F("hud_figure_outline", pc_hud_figure_outline),
    FN("hud_figure_outline_color", pc_hud_figure_outline_color, 3),
    F("hud_figure_hem", pc_hud_figure_hem),
    FN("hud_figure_color_critical", pc_hud_figure_colors[0], 3),
    FN("hud_figure_color_damaged", pc_hud_figure_colors[1], 3),
    FN("hud_figure_color_wounded", pc_hud_figure_colors[2], 3),
    FN("hud_figure_color_good", pc_hud_figure_colors[3], 3),
    FN("hud_figure_color_excellent", pc_hud_figure_colors[4], 3),
    I("native_sphere", pc_native_sphere), /* the battle targeting sphere drawn from the game's state as a world object (draw_items.h), 0 the game's stepped lines */
    F("sky_dome_scale", pc_sky_dome_scale), /* the sky's gradient dome (the renderer's: pc/assets/environment/sky_dome.txt): its size about the eye, 1 the game's */
    F("weather_density", pc_weather_density), /* the weather's sparkles the renderer draws: the share of them (1: all, the game's) */
    F("weather_size", pc_weather_size),       /* their size (1: the game's) */
    F("weather_brightness", pc_weather_brightness), /* and their brightness (1: the game's) */
    F("effect_brightness", pc_effect_brightness), /* the effect primitives' colour scale (1: as the plugins built it) */
    I("effect_hidden_by_surfaces", pc_effect_hidden_by_surfaces), /* the effect patches (rings, grids, trails) hidden behind nearer surfaces of the room: 0 never (the game's), 1 as the particles are */
    F("weather_box_size", pc_weather_box_size),       /* the box of rain, snow and streaks about a free camera: its edge in world units */
    F("weather_box_density", pc_weather_box_density), /* its density per volume as a multiple of the game's at the game's camera */
    F("weather_box_fade", pc_weather_box_fade),       /* the frames the game's particles take to give way to the box's when a free camera starts, and back */
    I("bubble_shadow_dx", pc_bubble_shadow_dx),     /* the talk bubbles' shadows the renderer draws: their offset in pixels (2, 2: the game's) */
    I("bubble_shadow_dy", pc_bubble_shadow_dy),
    I("bubble_shadow_color", pc_bubble_shadow_color),   /* their colour, 0xRRGGBB as a number (0: black, the game's) */
    I("bubble_outline_color", pc_bubble_outline_color), /* the colour of their outline (0: black, the game's) */
    I("bubble_outline_width", pc_bubble_outline_width), /* and its width in pixels (1: the game's lines) */
    F("sky_dome_lift", pc_sky_dome_lift),   /* and the screen pixels it is moved down, 0 the game's */
    I("gim_text", pc_gim_text),
    I("gim_text_fill_force", pc_gim_text_fill_force), /* GIM pictures of text as real text (gim_text.cpp), 0 off */
    F("gim_text_size", pc_gim_text_size),
    F("gim_text_gradient", pc_gim_text_gradient),
    F("gim_text_glow", pc_gim_text_glow),
    F("gim_text_caps", pc_gim_text_caps),
    I("native_occlusion", pc_native_occlusion),
    I("native_room_order", pc_native_room_order),
    I("vertex_snap", pc_vertex_snap),
    I("room_texture_lod", pc_room_texture_lod),
    I("cutscene_mark_interval", pc_take_interval),
    I("cutscene_marks_max", pc_take_marks_max),
    I("cutscene_budget_mb", pc_take_budget_mb),
    I("instant_replay", pc_instant_replay),
    I("instant_replay_seconds", pc_instant_replay_seconds),
    I("instant_replay_interval", pc_instant_replay_interval),
    I("cutscene_auto_advance", pc_cutscene_auto_advance),
    F("cutscene_dialogue_seconds", pc_cutscene_dialogue_seconds),
    I("native_actor_order", pc_native_actor_order),
    F("native_actor_window", pc_native_actor_window),
    I("baked_estimate", pc_baked_estimate),
    F("shadow_history", pc_shadow_history),
    F("shadow_motion_clip", pc_shadow_motion_clip),
    I("haze_steps", pc_fog_steps),
    /* Probe GI's own settings (probe_gi.h; gi_method, probe_spacing and probe_rays are lighting quality keys). */
    F("probe_hysteresis", pc_probe_hysteresis),
    I("probe_budget", pc_probe_budget),
    I("probe_show", pc_probe_show),
    I("light_animation", rood_lights::animate),
    I("light_clock", pc_light_clock), /* 0 the lights animate on the game's frames (the same picture whatever the machine does), 1 on the wall clock (a paused game's lights keep flickering) */
    I("environment", pc_env_global), /* the rooms' sun and sky (environment.cpp) */
    F("emissive", pc_emissive), /* glowing surfaces (emissive.cpp, pc/docs/Emissive.md): strength 0..2, 0 off */
    I("fog", pc_fog_global), /* the rooms' ground fog and fog volumes (atmosphere.cpp) */
    /* The interactive fog (fog_sim.h): each disturbance source's weight (0 off; a volume's disturb_* override). */
    F("fog_disturb_player", pc_fog_disturb[0]),
    F("fog_disturb_actors", pc_fog_disturb[1]),
    F("fog_disturb_attacks", pc_fog_disturb[2]),
    F("fog_disturb_spells", pc_fog_disturb[3]),
    I("fog_sim_budget", pc_fog_sim_budget), /* the most simulated volumes per room (0..4) */
    /* The fog volumes' own renderer (atmosphere.h): on, its resolution, samples, history, light. */
    I("fog_volume_render", pc_fog_volume_render),
    F("fog_volume_resolution", pc_fog_volume_resolution),
    I("fog_volume_steps", pc_fog_volume_steps),
    I("fog_volume_steps_gl", pc_fog_volume_steps_gl),
    F("fog_volume_history", pc_fog_volume_history),
    F("fog_volume_ambient", pc_fog_volume_ambient),
    F("fog_volume_glow", pc_fog_volume_glow),
    F("fog_volume_scattering", pc_fog_volume_scattering),
    F("fog_volume_halo", pc_fog_volume_halo),
    I("fog_volume_shadows", pc_fog_volume_shadows),
    /* The fog's detail noise in motion (atmosphere.h): drift x the wind, rise per second, the flow map's cycle. */
    F("fog_detail_wind", pc_fog_detail_wind),
    F("fog_detail_rise", pc_fog_detail_rise),
    F("fog_flow_cycle", pc_fog_flow_cycle),
    /* Particles (particles.h, pc/docs/Particles.md): Dust (0 off, 1 low, 2 high), Low's share, the glows'
     * light on them, sources per mote, glow shadows, OpenGL's shadow rays a frame. */
    I("dust", pc_dust),
    F("dust_low", pc_dust_low),
    F("particles_glow", pc_particles_glow),
    I("particles_lights", pc_particles_lights),
    I("particles_glow_shadows", pc_particles_glow_shadows),
    I("particles_cpu_rays", pc_particles_cpu_rays),
    F("normal_smoothing", pc_normal_smoothing),
    F("gameplay_walls_angle", pc_gameplay_walls_angle), /* degrees, 0..45: 45 the game's cutaway */
    /* See-through cut walls (gameplay_walls fade: gameplay_walls.h; gameplay_walls_see_style below). */
    F("gameplay_walls_see_radius", pc_gameplay_walls_see_radius), /* world units at Ashley */
    F("gameplay_walls_see_softness", pc_gameplay_walls_see_softness), /* the edge's share of the radius */
    F("gameplay_walls_see_opacity", pc_gameplay_walls_see_opacity), /* the wall in the region's middle */
    F("gameplay_walls_see_whole", pc_gameplay_walls_see_whole), /* a piece in the way, whole (1: the window only) */
    F("gameplay_walls_see_dither_scale", pc_gameplay_walls_see_dither_scale), /* internal pixels */
    I("gameplay_walls_see_dither_noise", pc_gameplay_walls_see_dither_noise), /* 0 Bayer, 1 noise */
    I("gameplay_walls_see_enemies", pc_gameplay_walls_see_enemies),
    F("gameplay_walls_radius", pc_gameplay_walls_radius), /* world units around Ashley: in the way */
    F("gameplay_walls_near", pc_gameplay_walls_near), /* world units from the eye: near pieces over the view */
    F("gameplay_walls_play_radius", pc_gameplay_walls_play_radius), /* world units: the play floor around Ashley */
    F("gameplay_walls_play_share", pc_gameplay_walls_play_share), /* of it a piece may hide and stay */
    F("gameplay_walls_mount_distance", pc_gameplay_walls_mount_distance), /* world units: a mount this near its wall */
    F("gameplay_walls_mount_size", pc_gameplay_walls_mount_size), /* world units: a mount's extent at most (0 none) */
    F("gameplay_walls_mount_gap", pc_gameplay_walls_mount_gap), /* world units: standing on a surface this near below */
    I("gameplay_walls_outside_shade", pc_gameplay_walls_outside_shade), /* 0..255: a wall's dark outside */
    I("gameplay_walls_fade_out", pc_gameplay_walls_fade_out), /* game frames */
    I("gameplay_walls_fade_in", pc_gameplay_walls_fade_in),
    I("gameplay_walls_clear", pc_gameplay_walls_clear),
    I("editor_hide_masks", pc_editor_hide_masks),
    I("editor_game_cutaway", pc_editor_game_cutaway),
    I("editor_cutaway", pc_editor_cutaway),
    F("editor_cutaway_radius", pc_editor_cutaway_radius),
    F("editor_cutaway_opacity", pc_editor_cutaway_opacity),
    I("editor_cutaway_auto", pc_editor_cutaway_auto),
    I("photo_full_room", pc_photo_full_room),
    /* Editor viewport (editor_overlays.h) and snapping. */
    B("editor_show_lights", pc_lights_show_gizmos),
    I("editor_wireframe", pc_overlay_wire),
    I("editor_points", pc_overlay_points),
    I("editor_character_wireframe", pc_overlay_actor_wire),
    I("editor_snap_show", pc_overlay_snap_show),
    F("editor_occluded_opacity", pc_overlay_occluded),
    I("editor_snap_grid", pc_lights_snap),
    I("editor_gizmo_space", pc_lights_gizmo_space), /* 0 world, 1 local (move and rotate) */
    F("editor_snap_move", pc_lights_snap_move),
    F("editor_snap_angle", pc_lights_snap_angle),
    I("editor_snap_point", pc_snap_point),
    I("editor_snap_edge", pc_snap_edge),
    I("editor_snap_midpoint", pc_snap_midpoint),
    I("editor_snap_surface", pc_snap_surface),
    F("editor_snap_radius", pc_snap_radius),
    F("editor_snap_highlight", pc_snap_highlight),
    F("editor_snap_offset", pc_snap_offset),
    /* The right-stick camera (camera_stick.c). */
    I("camera_stick", pc_camera_stick),
    F("camera_stick_speed", pc_camera_stick_speed),
    F("camera_stick_deadzone", pc_camera_stick_deadzone),
    F("camera_stick_curve", pc_camera_stick_curve),
    I("camera_stick_invert_x", pc_camera_stick_invert_x),
    I("camera_stick_invert_y", pc_camera_stick_invert_y),
    I("camera_stick_zoom", pc_camera_stick_zoom),
    F("camera_stick_zoom_speed", pc_camera_stick_zoom_speed),
    F("camera_stick_zoom_min", pc_camera_stick_zoom_min),
    F("camera_stick_zoom_max", pc_camera_stick_zoom_max),
    F("camera_stick_zoom_pitch", pc_camera_stick_zoom_pitch),
    I("camera_stick_collision", pc_camera_stick_collision),
    I("camera_stick_r3_reset", pc_camera_stick_r3),
    F("camera_stick_idle_reset", pc_camera_stick_idle_reset),
    I("camera_stick_keys", pc_camera_stick_keys),
    F("camera_stick_action_release", pc_camera_stick_action_release), /* seconds: easing back to the game's view */
    I("action_camera", pc_action_camera), /* 0 stays put, 1 the original's framing (camera_stick.c "the action camera") */
    F("action_camera_margin", pc_action_camera_margin),
    F("action_camera_size", pc_action_camera_size),
    F("action_camera_ease", pc_action_camera_ease),
    F("action_camera_room", pc_action_camera_room),
    I("action_camera_effects", pc_action_camera_effects),
    I("cursor_autohide", pc_cursor_autohide), /* 0 off, 1 controller: hidden while the gamepad was the last device */
    I("cursor_motion_px", pc_cursor_motion_px), /* mouse travel (pixels) that brings the cursor back */
    I("cursor_pad_axis", pc_cursor_pad_axis), /* stick travel (of 32767) that counts as the gamepad */
    I("qol_map_invert", pc_qol_map_invert),
    I("qol_map_controls", pc_qol_map_controls),
    I("qol_fp_invert_y", pc_qol_fp_invert_y),
    I("rumble_strength", pc_rumble_strength), /* percent, 0..100 */
    I("audio_latency_ms", pc_audio_latency_ms), /* 10..500 */
    I("gi_tex_pairs_max", pc_gi_tex_pairs_max), /* 16..4096 */
    B("xa_replace", pc_xa_replace),
    B("sample_replace", pc_sample_replace),
    I("sound_autopan_quirk", pc_sound_autopan_quirk), /* 1: the original's auto pan of types 16 and up; 0: flat */
    I("analog_move", pc_analog_move),
    I("analog_dead_zone", pc_analog_dead_zone), /* percent of the stick's travel */
    I("analog_run", pc_analog_run), /* percent: at or past it Ashley runs (analog_pace 0) */
    I("analog_pace", pc_analog_pace), /* 1 continuous speed by the stick's pressure, 0 the original's two paces */
    I("analog_curve", pc_analog_curve), /* percent exponent of the pressure's curve: 25..400 */
    I("analog_min_speed", pc_analog_min_speed), /* percent of the run at the dead zone's edge: 0..50 */
    I("analog_anim_rate", pc_analog_anim_rate), /* percent: the stride follows the speed, 0..100 */
    I("analog_hysteresis", pc_analog_hysteresis), /* degrees: interaction's tile direction, 0..44 */
    I("anim_blend", pc_anim_blend), /* percent: his slowed stride drawn between its ticks, 0..100 */
    I("enemy_free_angle", pc_enemy_free_angle), /* the enemies' free-angle steps carry their lost fraction */
    I("hud_label_opaque", pc_hud_label_opaque), /* the stat bars' label opaque (1) or the original's 0x180 (0) */
    F("ui_preview_fade", pc_ui_preview_fade), /* the Option pages' preview: seconds the room's menu dim takes to fade out and back (0 at once) */
    /* ... its readout in the classic look: capitals' height (PS1 pixels) until ui_text measures the game's, the baseline
     * above the picture's bottom (the game's pixels), red, green, blue */
    F("ui_preview_label_cap", pc_option_peek_classic_cap),
    F("ui_preview_label_margin", pc_option_peek_classic_margin),
    IN("ui_preview_label_color", pc_option_peek_classic_rgb, 3),
    F("menu_fade_dip", pc_menu_fade_dip), /* menu_fade plain: where the field is black, 0.05..0.95 of the fade */
    I("opacity_2d", pc_opacity_2d), /* 2D at an opacity as primitives (1) or the game's read-back (0; ROOD_OPACITY_2D wins) */
    I("screen_owner", pc_screen_owner), /* enable the matte declared by fullscreen artwork */
    IN("screen_owner_fill", pc_screen_owner_fill, 3), /* ... to this colour: red green blue, 0..255 */
    F("menu_end_fade", pc_menu_end_fade), /* 0..1: how far a menu list's end rows fade out toward the list's edge; 0 is the game's own twelve stepped lines */
    F("menu_end_fade_length", pc_menu_end_fade_length), /* the lines (of 240) that take to fade out (the row is 12 high) */
    I("list_page_step", pc_list_page_step), /* L1 / R1 page a list this many rows (0 off); list_paging.h */
    I("menu_slide", pc_menu_slide), /* 16:9: the menus' rows slide in from the view's edges (1) or from the 4:3 screen's (0, the original's clip) */
    F("ui_glide_curve", pc_ui_glide_curve), /* the pointing hand's glide between two cells: the ease-out's exponent (1 linear, 2 default, 3 sharper) */
    F("ui_glide_max", pc_ui_glide_max),     /* and the farthest it glides in game pixels (a longer move, a new screen, jumps) */
    F("info_box_feather_min", pc_info_box_feather_min), /* the text boxes' band: its feather's least length in game lines */
    F("info_box_feather_max", pc_info_box_feather_max), /* ... and its greatest (a box still growing) */
    F("info_box_alpha_near", pc_info_box_alpha_near),   /* the band's opacity (0..1) where the feather starts */
    F("info_box_alpha_far", pc_info_box_alpha_far),     /* ... and where it ends (solid black past it) */
    F("info_box_cover", pc_info_box_cover),             /* game pixels the band reaches past the screen's sides (the view's whatever its shape) */
    F("info_box_inset", pc_info_box_inset),             /* the header's distance from the viewport's left edge, in game pixels */
    F("info_box_body_indent", pc_info_box_body_indent), /* a menu's information text, past the inset */
    F("info_box_header_dy", pc_info_box_header_dy),     /* the header's top from the box's settled top */
    F("info_box_body_dy", pc_info_box_body_dy),         /* the text's first line from the same top */
    I("qol_confirm_cross", pc_qol_confirm_cross),
    I("qol_field_cross_attack", pc_qol_field_cross_attack),
    /* Gameplay. */
    I("qol_weapon_slots", pc_qol_weapon_slots),
    I("container_capacity", pc_container_capacity), /* the storage container: items per category, 1..999 */
    I("file_cue_extra_ms", pc_file_cue_extra_ms), /* after the file screens' select sound: ms before the file is read or written */
    I("file_cue_max_ms", pc_file_cue_max_ms),     /* the longest that wait may be */
    I("title_menu_panel", pc_title_menu_panel),
    I("title_menu_feather", pc_title_menu_feather),
    /* The picture a save keeps of its room (save_picture.h). */
    I("save_picture", pc_save_picture),
    I("save_picture_ashley", pc_save_picture_ashley),
    IN("save_picture_size", pc_save_picture_size, 2), /* width, height of the stored picture */
    I("save_picture_hold", pc_save_picture_hold),
    I("save_picture_settle", pc_save_picture_settle),
    I("save_picture_still_frames", pc_save_picture_still_frames), /* game frames the menu's view stands still before the capture starts */
    I("save_picture_still_wait", pc_save_picture_still_wait),     /* game frames it may take to: the capture starts then whatever */
    F("save_picture_light_radius", pc_save_picture_light_radius), /* world units */
    F("save_picture_light_strength", pc_save_picture_light_strength),
    F("save_picture_zoom", pc_save_picture_zoom),
    F("save_picture_dx", pc_save_picture_dx),
    F("save_picture_dy", pc_save_picture_dy),
    I("qol_weapon_slots_name_ticks", pc_qol_weapon_slots_name_ticks), /* game ticks */
    IN("qol_weapon_slots_label0", pc_qol_weapon_slots_label[0], 4), /* text x y, bullet x y */
    IN("qol_weapon_slots_label1", pc_qol_weapon_slots_label[1], 4),
    IN("qol_weapon_slots_label2", pc_qol_weapon_slots_label[2], 4),
    IN("qol_weapon_slots_label3", pc_qol_weapon_slots_label[3], 4),
    IN("qol_weapon_slots_label4", pc_qol_weapon_slots_label[4], 4),
    IN("qol_weapon_slots_label5", pc_qol_weapon_slots_label[5], 4),
    IN("qol_weapon_slots_label6", pc_qol_weapon_slots_label[6], 4),
    IN("qol_weapon_slots_label7", pc_qol_weapon_slots_label[7], 4),
    IN("qol_weapon_slots_hint", pc_qol_weapon_slots_hint, 2),
    F("qol_weapon_slots_text_cap", pc_qol_weapon_slots_text_cap),
    F("qol_weapon_slots_text_dy", pc_qol_weapon_slots_text_dy),
    IN("qol_weapon_slots_color0", pc_qol_weapon_slots_color[0], 3),
    IN("qol_weapon_slots_color1", pc_qol_weapon_slots_color[1], 3),
    IN("qol_weapon_slots_color2", pc_qol_weapon_slots_color[2], 3),
    IN("qol_weapon_slots_color3", pc_qol_weapon_slots_color[3], 3),
    I("difficulty_base_percent", pc_difficulty_base_percent),
    I("difficulty_clear_percent", pc_difficulty_clear_percent),
    I("qol_skip_charging", pc_qol_skip_charging), /* 0 off, 1 skip (apply_line: older 2 is 1) */
    I("santa_hats", pc_santa_hats), /* 0 (default) none, 1 santa hats on the characters (santa_hat.c) */
    I("qol_skip_charging_who", pc_qol_skip_charging_who), /* 0 mine, 1 all */
    F("qol_skip_charging_name", pc_qol_skip_charging_name), /* seconds, 0..2 */
    F("qol_skip_charging_hold_mine", pc_qol_skip_charging_hold_mine), /* seconds, 0..1.5 */
    F("qol_skip_charging_hold_enemy", pc_qol_skip_charging_hold_enemy), /* seconds, 0..1.5 */
    I("qol_fast_travel", pc_qol_fast_travel),
    I("qol_fast_travel_cost", pc_qol_fast_travel_cost), /* 0 free, 1 flat, 2 scaled, 3 game */
    I("qol_fast_travel_flat", pc_qol_fast_travel_flat),
    F("qol_fast_travel_scale", pc_qol_fast_travel_scale),
    I("qol_fast_travel_prompt", pc_qol_fast_travel_prompt),
    I("qol_fast_travel_prompt_anchor", pc_qol_fast_travel_prompt_anchor), /* 0..8, 2 top right */
    F("qol_fast_travel_prompt_offset_x", pc_qol_fast_travel_prompt_offset_x), /* fractions of the picture */
    F("qol_fast_travel_prompt_offset_y", pc_qol_fast_travel_prompt_offset_y),
    F("qol_fast_travel_prompt_scale", pc_qol_fast_travel_prompt_scale),
    F("qol_fast_travel_prompt_seconds", pc_qol_fast_travel_prompt_seconds), /* game seconds after the last poll */
    I("qol_fast_travel_prompt_backdrop", pc_qol_fast_travel_prompt_backdrop), /* the menus' hint plate */
    F("qol_fast_travel_prompt_size", pc_qol_fast_travel_prompt_size), /* layout units */
    F("qol_fast_travel_prompt_stroke", pc_qol_fast_travel_prompt_stroke), /* the outline (0: none) */
    F("qol_fast_travel_prompt_stretch", pc_qol_fast_travel_prompt_stretch), /* 0: the HUD labels' */
    F("qol_fast_travel_prompt_pad_x", pc_qol_fast_travel_prompt_pad_x), /* the plate's margins */
    F("qol_fast_travel_prompt_pad_y", pc_qol_fast_travel_prompt_pad_y),
    F("qol_fast_travel_prompt_border", pc_qol_fast_travel_prompt_border), /* the plate's rule */
    FN("qol_fast_travel_prompt_color", pc_qol_fast_travel_prompt_color, 4), /* r g b a, 0..1 */
    FN("qol_fast_travel_prompt_stroke_color", pc_qol_fast_travel_prompt_stroke_color, 4),
    F("ui_prompt_icon", pc_ui_prompt_icon), /* x the text size */
    F("ui_prompt_gap", pc_ui_prompt_gap), /* layout units */
    F("ui_prompt_tracking", pc_ui_prompt_tracking), /* em */
    I("skip_intro", pc_skip_intro),
    I("ui_menus", pc_ui_menus),
    I("ui_container_split", pc_ui_container_split),
    I("quick_sort_hint", pc_quick_sort_hint),
    I("hud_classic_override", pc_hud_classic_override), /* HUD claims honoured with ui_menus 0 too (hud.h) */
    /* the classic look drawn in Lua per kind (a claim made for the classic flavour: rood.classic; hud.h);
     * on for the kinds through the parity gate (pc/src/classic/classic_parity.h) */
    I("hud_classic_status", pc_hud_classic_status),
    I("hud_classic_chain", pc_hud_classic_chain),
    I("hud_classic_buff", pc_hud_classic_buff),
    I("hud_classic_damage", pc_hud_classic_damage),
    I("hud_classic_gauges", pc_hud_classic_gauges),
    I("hud_classic_figure", pc_hud_classic_figure),
    I("hud_classic_status_icons", pc_hud_classic_status_icons),
    I("hud_classic_battle_mode", pc_hud_classic_battle_mode),
    I("hud_classic_ability_icons", pc_hud_classic_ability_icons),
    I("hud_classic_actor_word", pc_hud_classic_actor_word),
    I("hud_classic_timer", pc_hud_classic_timer),
    I("hud_classic_emote", pc_hud_classic_emote),
    I("hud_classic_text_frame", pc_hud_classic_text_frame),
    I("hud_classic_text_band", pc_hud_classic_text_band),
    I("hud_classic_box_text", pc_hud_classic_box_text),
    I("hud_classic_image", pc_hud_classic_image),
    I("hud_classic_target_row", pc_hud_classic_target_row),
    I("hud_classic_target_line", pc_hud_classic_target_line),
    I("hud_classic_target_marker", pc_hud_classic_target_marker),
    I("hud_classic_menu_background", pc_hud_classic_menu_background),
    I("hud_classic_menu_command", pc_hud_classic_menu_command),
    I("hud_classic_menu_row", pc_hud_classic_menu_row),
    I("hud_classic_menu_cursor", pc_hud_classic_menu_cursor),
    I("hud_classic_menu_tabs", pc_hud_classic_menu_tabs),
    I("hud_classic_option_value", pc_hud_classic_option_value),
    I("hud_classic_items_category", pc_hud_classic_items_category),
    I("hud_classic_items_status_button", pc_hud_classic_items_status_button),
    I("hud_classic_equip_stats", pc_hud_classic_equip_stats),
    I("hud_classic_dp_pp_bars", pc_hud_classic_dp_pp_bars),
    I("hud_classic_gem_slots", pc_hud_classic_gem_slots),
    I("hud_classic_stat_page", pc_hud_classic_stat_page),
    I("hud_classic_ok_mark", pc_hud_classic_ok_mark),
    I("hud_classic_storage_buttons", pc_hud_classic_storage_buttons),
    I("hud_classic_storage_counts", pc_hud_classic_storage_counts),
    I("hud_classic_loot_capacities", pc_hud_classic_loot_capacities),
    I("hud_classic_discard_count", pc_hud_classic_discard_count),
    I("hud_classic_rename_grid", pc_hud_classic_rename_grid),
    I("hud_classic_rename_box", pc_hud_classic_rename_box),
    I("hud_classic_file_menu", pc_hud_classic_file_menu),
    I("hud_classic_file_element", pc_hud_classic_file_element),
    I("hud_classic_menuf", pc_hud_classic_menuf),
    I("hud_classic_menuf_load", pc_hud_classic_menuf_load),
    I("hud_classic_map_rooms", pc_hud_classic_map_rooms),
    I("hud_classic_minimap", pc_hud_classic_minimap),
    I("save_states", pc_save_states), /* the save state slots (savestate_slots.c), 0 off */
#ifdef ROOD_VULKAN
    I("shader_reload", pc_shader_reload), /* shader hot reload (shader_reload.cpp), 0 off */
    I("shader_reload_poll_ms", pc_shader_reload_poll_ms),
#endif
    F("ui_menu_opacity", pc_ui_menu_opacity),
    I("ui_scale", pc_ui_scale),
    F("ui_text_min", pc_ui_text_min),
};
const char* path()
{
    const char* p = getenv("ROOD_SETTINGS");
    return p && *p ? p : nullptr;
}
long long loaded_mtime;
bool loaded_once;
char status[200];

long long mtime_of(const char* file)
{
    struct stat st;
    return stat(file, &st) ? 0 : PC_MTIME_NS(st);
}

/* One "key value..." line; *scale takes internal_resolution. With `now`, a
 * lighting_preset applies at once (the editor's undo) instead of after the
 * whole file (pc_lighting_settings_loaded). Returns 1 when it was a setting. */
int apply_line(const char* line, int* scale, bool now)
{
    char key[64];
    int used;
    if (line[0] == '#' || sscanf(line, "%63s%n", key, &used) != 1)
        return 0;
    const char* rest = line + used;
    if (!strcmp(key, "internal_resolution")) { /* 1..8, or auto: the window's resolution (-1 here) */
        char word[16] = "";
        sscanf(rest, "%15s", word);
        *scale = !strcmp(word, "auto") ? -1 : atoi(rest);
        return 0;
    }
    /* the display back-ends (boot_window.c; their own parsing of the value) */
    if (!strcmp(key, "display") || !strcmp(key, "fullscreen_mode")) {
        std::string value = rest;
        size_t a = value.find_first_not_of(" \t\r\n"), b = value.find_last_not_of(" \t\r\n");
        value = a == std::string::npos ? std::string() : value.substr(a, b - a + 1);
        if (key[0] == 'd' && pc_display_choose)
            pc_display_choose(value.c_str());
        else if (key[0] == 'f' && pc_fullscreen_mode_choose)
            pc_fullscreen_mode_choose(value.c_str());
        return 1;
    }
    /* Durations once given in vsyncs, now in game seconds (game_clock.h): an old file's value is converted. */
    if (!strcmp(key, "qol_fast_travel_prompt_hold")) {
        pc_qol_fast_travel_prompt_seconds = (float)pc_clock_seconds(atof(rest));
        return 1;
    }
    if (!strcmp(key, "cutscene_dialogue_hold")) {
        pc_cutscene_dialogue_seconds = (float)pc_clock_seconds(atof(rest));
        return 1;
    }
    if (!strcmp(key, "vsync") || !strcmp(key, "remember_window")) { /* 0 | 1 */
        int on = atoi(rest) != 0;
        if (key[0] == 'v' && pc_vsync_set)
            pc_vsync_set(on);
        else if (key[0] == 'r' && pc_window_remember_set)
            pc_window_remember_set(on);
        return 1;
    }
    if (!strcmp(key, "window_rect")) { /* x y w h: where the window was last left windowed */
        int r[4];
        if (sscanf(rest, "%d %d %d %d", &r[0], &r[1], &r[2], &r[3]) == 4 && pc_window_rect_set)
            pc_window_rect_set(r);
        return 1;
    }
    if (!strcmp(key, "save_picture_vram"))
        return 0; /* retired: the save list's row pictures are an image whose place is the host's (image_homes.h); dropped */
    if (!strcmp(key, "qol_file_flash_fix"))
        return 0; /* retired: 0 read the byte past the file flash's table (MENU7 260.c _fileFlashColour); the fade always ends at 0; dropped */
    if (!strcmp(key, "qol_fast_travel_prompt_x") || !strcmp(key, "qol_fast_travel_prompt_y"))
        return 0; /* before the anchor: the centre in fractions of the window; dropped (the anchor's default) */
    if (!strcmp(key, "denoise")) { /* before gi_denoiser: on/off; "on" keeps the default */
        if (!atoi(rest))
            pc_gi_denoise = 0;
        return 0;
    }
    if (now && !strcmp(key, "lighting_preset")) {
        char name[32];
        if (sscanf(rest, "%31s", name) == 1)
            pc_lighting_set("lighting_preset", name);
        return 1;
    }
    if (pc_lighting_settings_parse(key, rest))
        return 1;
    if (pc_post_settings_parse(key, rest))
        return 1;
    if (!strcmp(key, "blend_style") || !strcmp(key, "blend_style_2d")) {
        char name[32] = "";
        sscanf(rest, "%31s", name);
        for (int i = 0; i < PC_BLEND_STYLE_COUNT; i++) {
            if (!strcmp(name, pc_blend_names[i])) {
                pc_blend_settings settings = pc_blend_get();
                settings.style[!strcmp(key, "blend_style_2d")] = i;
                pc_blend_set(settings);
                return 1;
            }
        }
        fprintf(stderr, "[settings] %s: unknown value '%s'\n", key, name);
        return 1;
    }
    if (!strcmp(key, "trail_blend")) { /* classic (default) | world: how a weapon's trail is blended */
        char name[32] = "";
        sscanf(rest, "%31s", name);
        for (int i = 0; i < 2; i++)
            if (!strcmp(name, pc_trail_blend_names[i])) {
                pc_blend_settings settings = pc_blend_get();
                settings.trail_world = i;
                pc_blend_set(settings);
                return 1;
            }
        fprintf(stderr, "[settings] %s: unknown value '%s'\n", key, name);
        return 1;
    }
    if (!strcmp(key, "blend_modern_add_gain")) {
        float value;
        if (sscanf(rest, "%f", &value) == 1 && value >= 0.0f && value <= PC_BLEND_ADD_GAIN_MAX) {
            pc_blend_settings settings = pc_blend_get();
            settings.add_gain = value;
            pc_blend_set(settings);
        }
        return 1;
    }
    if (!strcmp(key, "blend_modern_half_alpha") || !strcmp(key, "blend_modern_sub_strength")) {
        float value;
        if (sscanf(rest, "%f", &value) == 1 && value >= 0.0f && value <= 1.0f) {
            pc_blend_settings settings = pc_blend_get();
            if (!strcmp(key, "blend_modern_half_alpha"))
                settings.half_alpha = value;
            else
                settings.sub_strength = value;
            pc_blend_set(settings);
        }
        return 1;
    }
    if (!strcmp(key, "aa")) { /* off | fxaa | smaa, msaa2/4/8, ssaa[factor], joined by '+' */
        char text[64] = "";
        sscanf(rest, "%63s", text);
        if (!pc_aa_parse(text))
            fprintf(stderr, "[settings] aa: unknown value '%s' (off, fxaa, smaa, msaa2/4/8, ssaa[factor], joined by '+')\n",
                text);
        return 1;
    }
    if (!strcmp(key, "antialiasing")) { /* before aa: 1 FXAA, 0 off */
        pc_gl_aa = atoi(rest) ? PC_AA_FXAA : PC_AA_OFF;
        return 1;
    }
    if (!strcmp(key, "aa_device_lost")) { /* the aa value the last session lost the graphics device with (antialias.h) */
        char text[64] = "";
        sscanf(rest, "%63s", text);
        snprintf(pc_aa_lost_note, sizeof pc_aa_lost_note, "%s", text);
        return 1;
    }
    if (!strcmp(key, "aa_downsample")) { /* area | lanczos | bilinear */
        char name[32] = "";
        sscanf(rest, "%31s", name);
        for (int k = 0; k < 3; k++)
            if (!strcmp(name, pc_aa_downsample_names[k]))
                pc_aa_downsample = k;
        return 1;
    }
    if (!strcmp(key, "ui_upscale")) { /* nearest | mmpx (or 0 / 1) */
        char name[32] = "";
        sscanf(rest, "%31s", name);
        for (int k = 0; k < 2; k++)
            if (!strcmp(name, pc_ui_upscale_names[k]) || (name[0] == '0' + k && !name[1]))
                pc_ui_upscale = k;
        return 1;
    }
    if (pc_ui_text_setting(key, rest))
        return 1;
    if (!strcmp(key, "ui_lines") || !strcmp(key, "ui_bubbles")) { /* joined | legacy, original | vector (or 0 / 1) */
        char name[32] = "";
        sscanf(rest, "%31s", name);
        int lines = !strcmp(key, "ui_lines");
        const char* const* names = lines ? pc_ui_lines_names : pc_ui_bubbles_names;
        for (int k = 0; k < 2; k++)
            if (!strcmp(name, names[k]) || (name[0] == '0' + k && !name[1]))
                *(lines ? &pc_ui_lines : &pc_ui_bubbles) = k;
        return 1;
    }
    if (pc_button_prompts_setting(key, rest))
        return 1;
    if (pc_occlusion_setting(key, rest)) /* occlusion off | fade | fade_silhouette | silhouette, occlusion_* */
        return 1;
    if (pc_actor_rim_setting(key, rest)) /* actor_rim_strength, _width, _softness, _side */
        return 1;
    if (pc_see_player_setting(key, rest)) /* see_player off | auto | on, see_player_* */
        return 1;
    if (pc_lua_settings_parse(key, rest))
        return 1;
    if (!strcmp(key, "menu_fade")) { /* original | plain (or 0 / 1) */
        char name[32] = "";
        sscanf(rest, "%31s", name);
        if (!strcmp(name, "original") || !strcmp(name, "0"))
            pc_menu_fade = 0;
        else if (!strcmp(name, "plain") || !strcmp(name, "1"))
            pc_menu_fade = 1;
        return 1;
    }
    if (!strcmp(key, "load_screen")) { /* auto | always */
        char name[32] = "";
        sscanf(rest, "%31s", name);
        if (!strcmp(name, "auto") || !strcmp(name, "0"))
            pc_load_screen = 0;
        else if (!strcmp(name, "always") || !strcmp(name, "1"))
            pc_load_screen = 1;
        return 1;
    }
    if (!strcmp(key, "load_screen_delay")) { /* seconds */
        float seconds = pc_load_screen_delay;
        if (sscanf(rest, "%f", &seconds) == 1)
            pc_load_screen_delay = seconds < 0 ? 0 : seconds > 30 ? 30 : seconds;
        return 1;
    }
    if (!strcmp(key, "ui_modern_phases")) { /* 0 (auto) | 2 .. 8 */
        int n = 0;
        if (sscanf(rest, "%d", &n) == 1)
            pc_ui_modern_phases = n <= 0 ? 0 : n < 2 ? 2 : n > 8 ? 8 : n;
        return 1;
    }
    if (!strcmp(key, "movie_scale")) {
        char name[16] = "";
        sscanf(rest, "%15s", name);
        if (!strcmp(name, "fit"))
            pc_movie_scale = 0;
        else if (!strcmp(name, "fill"))
            pc_movie_scale = 1;
        else
            fprintf(stderr, "[settings] movie_scale expects fit or fill\n");
        return 1;
    }
    if (!strcmp(key, "view_aspect") || !strcmp(key, "widescreen")) { /* 4:3 | 16:9 | auto | W:H | a number; the old widescreen 0 | 1 is 4:3 | 16:9 */
        char name[40] = "";
        sscanf(rest, "%39s", name);
        if (!strcmp(key, "widescreen") && (name[0] == '0' || name[0] == '1') && !name[1])
            pc_view_set_env(name);
        else if (!pc_view_parse(name))
            fprintf(stderr, "[settings] %s: expected 4:3, 16:9, auto or a ratio such as 21:9\n", key);
        return 1;
    }
    if (!strcmp(key, "shortcut_menu")) { /* hold | tap (or 0 / 1) */
        char name[16] = "";
        sscanf(rest, "%15s", name);
        for (int k = 0; k < 2; k++)
            if (!strcmp(name, shortcut_menu_names[k]) || (name[0] == '0' + k && !name[1]))
                pc_shortcut_menu = k;
        return 1;
    }
    if (!strcmp(key, "gameplay_walls_see_style")) { /* soft | dither (or 0 / 1) */
        char name[32] = "";
        sscanf(rest, "%31s", name);
        for (int k = 0; k < 2; k++)
            if (!strcmp(name, pc_gameplay_walls_see_style_names[k]) || (name[0] == '0' + k && !name[1]))
                pc_gameplay_walls_see_style = k;
        return 1;
    }
    /* The ghost walls these replaced (smart walls' dithered ghosts with their edges): ghosts on become see-through
     * cut walls (gameplay_walls fade), their opacity the wall's in the region. */
    if (!strcmp(key, "gameplay_walls_ghost")) {
        if (atoi(rest))
            pc_gameplay_walls = PC_WALLS_FADE;
        return 1;
    }
    /* The retired see-through switch: on is gameplay_walls fade. */
    if (!strcmp(key, "gameplay_walls_see_through")) {
        if (atoi(rest))
            pc_gameplay_walls = PC_WALLS_FADE;
        return 1;
    }
    if (!strcmp(key, "gameplay_walls_opacity")) {
        float opacity = (float)atof(rest);
        pc_gameplay_walls_see_opacity = opacity < 0 ? 0 : opacity > 1 ? 1 : opacity;
        return 1;
    }
    /* How walls in the way are kept out of it (gameplay_walls.h): classic | cut | fade | hole | circle (or 0..4; the
     * retired original | smart: classic | fade, pc_settings_load sets smart's angle). */
    if (!strcmp(key, "gameplay_walls")) {
        char name[32] = "";
        sscanf(rest, "%31s", name);
        int mode = pc_gameplay_walls_mode(name);
        if (mode >= 0)
            pc_gameplay_walls = mode;
        return 1;
    }
    if (!strcmp(key, "range_disk")) { /* classic | decal (or 0 / 1): the battle range disk's fill (range_disk.c) */
        char name[32] = "";
        sscanf(rest, "%31s", name);
        if (!strcmp(name, "classic") || !strcmp(name, "0"))
            pc_range_disk = 0;
        else if (!strcmp(name, "decal") || !strcmp(name, "1"))
            pc_range_disk = 1;
        else
            fprintf(stderr, "[settings] range_disk: expected classic or decal\n");
        return 1;
    }
    if (!strcmp(key, "hud_figure")) { /* sprite | model | auto (the game's sprites, Ashley's model, or the model when the modern menus are on) */
        char name[32] = "";
        sscanf(rest, "%31s", name);
        if (!strcmp(name, "auto"))
            pc_hud_figure_mode = PC_FIGURE_AUTO;
        else if (!strcmp(name, "sprite") || !strcmp(name, "0"))
            pc_hud_figure_mode = PC_FIGURE_SPRITE;
        else if (!strcmp(name, "model") || !strcmp(name, "1"))
            pc_hud_figure_mode = PC_FIGURE_MODEL;
        else
            fprintf(stderr, "[settings] hud_figure: expected sprite, model or auto\n");
        return 1;
    }
    if (!strcmp(key, "lighting_packs") || !strcmp(key, "lighting_active_pack")) {
        /* Comma-separated pack names, lowest first (lighting/README.md). */
        std::string value = rest;
        /* The same blanks at both ends: an empty value ("lighting_active_pack \n",
         * as saved when no pack is active) is "", not "\n" (that changed the
         * lighting config, and the room reloaded and lost its undo history). */
        size_t a = value.find_first_not_of(" \t\r\n"), b = value.find_last_not_of(" \t\r\n");
        value = a == std::string::npos ? std::string() : value.substr(a, b - a + 1);
        if (!strcmp(key, "lighting_packs"))
            lighting::set_packs(value);
        else
            lighting::set_active_pack(value);
        return 1;
    }
    if (!strcmp(key, "window_mode")) { /* windowed | borderless | fullscreen (or 0 / 1 / 2); else ignored */
        char name[32] = "", extra[2];
        if (sscanf(rest, "%31s %1s", name, extra) != 1) {
            fprintf(stderr, "[settings] window_mode: expected windowed, borderless or fullscreen\n");
            return 1;
        }
        for (int k = 0; k < 3; k++)
            if ((!strcmp(name, window_mode_names[k]) || (name[0] == '0' + k && !name[1])) && pc_window_mode_set)
                pc_window_mode_set(k);
        return 1;
    }
    if (!strcmp(key, "master_volume") || !strcmp(key, "brightness")) { /* 0..100 (clamped); else ignored */
        int value;
        char extra[2];
        if (sscanf(rest, "%d %1s", &value, extra) != 1) {
            fprintf(stderr, "[settings] %s: expected a number from 0 to 100\n", key);
            return 1;
        }
        if (key[0] == 'm' && pc_master_volume_set)
            pc_master_volume_set(value);
        else if (key[0] == 'b' && pc_brightness_set)
            pc_brightness_set(value);
        return 1;
    }
    if (!strcmp(key, "ui_menu_tint")) { /* lea_monde | classic | slate | crimson | verdant | custom (or 0..5) */
        char name[32] = "", extra[2];
        int tint = sscanf(rest, "%31s %1s", name, extra) == 1 ? pc_ui_tint_from_name(name) : -1;
        if (tint < 0)
            fprintf(stderr, "[settings] ui_menu_tint: expected lea_monde, classic, slate, crimson, verdant or custom\n");
        else
            pc_ui_menu_tint = tint;
        return 1;
    }
    if (!strcmp(key, "gim_text_fill")) { /* the global fill of the GIM pictures' words: `[STEM-or-glob=]fill; ...` ("-" or empty: none; gim_text.cpp) */
        while (*rest == ' ' || *rest == '\t')
            ++rest;
        snprintf(pc_gim_text_fill, sizeof pc_gim_text_fill, "%s", strcmp(rest, "-") ? rest : "");
        pc_gim_text_fill[strcspn(pc_gim_text_fill, "\r\n")] = 0;
        return 1;
    }
    if (!strcmp(key, "ui_menu_tint_custom")) { /* r g b, 0..31 each (clamped) */
        int rgb[3];
        char extra[2];
        if (sscanf(rest, "%d %d %d %1s", &rgb[0], &rgb[1], &rgb[2], extra) != 3) {
            fprintf(stderr, "[settings] ui_menu_tint_custom: expected red, green and blue from 0 to 31\n");
            return 1;
        }
        for (int c = 0; c < 3; c++)
            pc_ui_menu_tint_custom[c] = rgb[c] < 0 ? 0 : rgb[c] > PC_UI_TINT_MAX ? PC_UI_TINT_MAX : rgb[c];
        return 1;
    }
    if (!strcmp(key, "drop_shadows")) {
        if (&pc_drop_shadow_mode)
            pc_drop_shadow_mode = atoi(rest);
        return 0;
    }
    if (!strncmp(key, "editor_hidden_", 14)) /* editor state: objects hidden in a room (editor_selection.h) */
        return rood_selection::parse_hidden(key, rest) ? 1 : 0;
    if (!strcmp(key, "camera_stick_menus")) { /* menu contexts, space separated (camera_stick.h); "none" */
        pc_camera_stick_menus_set(rest);
        return 1;
    }
    if (!strcmp(key, "card1") || !strcmp(key, "card2")) { /* the rest of the line: a path, spaces allowed */
        pc_memory_card_set_path(key[4] - '1', rest);
        return 1;
    }
    if (!strcmp(key, "setup_image")) { /* the rest of the line: a path, spaces allowed */
        rest += strspn(rest, " \t");
        snprintf(pc_setup_image, sizeof pc_setup_image, "%.*s", (int)strcspn(rest, "\r\n"), rest);
        return 1;
    }
    if (!strcmp(key, "save_dir")) { /* the rest of the line: a folder, spaces allowed */
        pc_save_dir_set(rest);
        return 1;
    }
    if (rood_library::parse_setting(key, rest)) /* editor state: the library's view, place and favourites */
        return 1;
    if (rood_fit::parse_setting(key, rest)) /* editor tools: fit to window's offset and colour */
        return 1;
    if (rood_shell::parse_setting(key, rest)) /* the editor shell: the default layout, the palette */
        return 1;
    if (rood_colour::parse_setting(key, rest)) /* editor state: the colour popover's tabs and recent colours */
        return 1;
    if (pc_emissive_view_setting(key, rest)) /* editor tools: the emissive texture view's look */
        return 1;
    if (!strcmp(key, "render_thread")) {
        char* end;
        long mode = strtol(rest, &end, 10);
        if (end != rest && mode >= 0 && mode <= 2)
            pc_rt_set_mode((int)mode);
        return 1;
    }
    if (!strcmp(key, "qol_skip_charging")) { /* 0 off, else skip (older settings: 1 fast, 2 skip) */
        char* end;
        long v = strtol(rest, &end, 10);
        if (end != rest)
            pc_qol_skip_charging = v != 0;
        return 1;
    }
    int applied = 0;
    for (const Entry& e : entries) {
        if (strcmp(e.key, key))
            continue;
        const char* cursor = rest;
        for (int i = 0; i < e.count; i++) {
            char* end;
            double v = strtod(cursor, &end);
            if (end == cursor)
                break;
            cursor = end;
            if (e.ints)
                e.ints[i] = (int)v;
            else if (e.bools)
                e.bools[i] = v != 0;
            else
                e.floats[i] = (float)v;
        }
        ++applied;
    }
    return applied;
}
} // namespace

/* ---- Environment overrides ----
 * Some environment variables override a saved key for this run
 * (ROOD_WIDESCREEN, ROOD_PERSPECTIVE, ROOD_SCALE, ROOD_AA,
 * ROOD_LIGHTING_PRESET, ROOD_GI=0, ROOD_PRESENT_RATE, ROOD_NATIVE_*,
 * ROOD_RECONSTRUCT). The code that applies one calls
 * pc_settings_env_override(key) right after: a save then writes the key as
 * the file had it (or leaves it out when the file did not have it), so the
 * override never becomes the user's setting. Unless the setting changed
 * since: when the line it would write differs from the one the variable gave
 * (any change, from System, the editor or the RPC), or System changed it
 * (pc_settings_touched; also a change back to the variable's value). Keys
 * whose value the variable only sets indirectly (ROOD_GI=0, marked in
 * pc_settings_load) use pc_settings_env_override_flag: they keep the file's
 * value unless System changes them. */
extern "C" void pc_settings_write(FILE* f);
namespace {
struct EnvOverride {
    std::string line; /* the key's line right after the variable applied ("": compare nothing) */
};
std::map<std::string, EnvOverride> env_overrides;
std::map<std::string, std::string> file_lines; /* key -> its line in the file, as last loaded */
std::string line_key(const std::string& line)
{
    size_t end = line.find_first_of(" \t");
    return line.substr(0, end);
}
/* The key's line(s) as pc_settings_write gives them now ("" when it writes none). */
std::string current_line(const char* key)
{
    size_t size = 0;
    char* text = pc_capture_file(pc_settings_write, &size);
    std::string found;
    for (const char* p = text; p && *p;) {
        const char* end = strchr(p, '\n');
        std::string line(p, end ? (size_t)(end - p) : strlen(p));
        if (line_key(line) == key)
            found = line;
        p = end ? end + 1 : p + line.size();
    }
    free(text);
    return found;
}
/* The settings as they start, before the file: key -> its lines (take_defaults, at the first load). The file keeps the keys
 * that differ from these (pc_settings_save): a value the user never changed is not frozen into the file, so a later
 * default reaches them (a temporary default, ui_text_layout glyph, once stayed in every saved file for good). */
std::map<std::string, std::vector<std::string>> default_lines;
bool defaults_taken;
std::map<std::string, std::vector<std::string>> lines_by_key(const char* text)
{
    std::map<std::string, std::vector<std::string>> out;
    for (const char* p = text; p && *p;) {
        const char* end = strchr(p, '\n');
        std::string line(p, end ? (size_t)(end - p) : strlen(p));
        p = end ? end + 1 : p + line.size();
        if (!line.empty())
            out[line_key(line)].push_back(line);
    }
    return out;
}
void take_defaults()
{
    if (defaults_taken)
        return;
    defaults_taken = true;
    size_t size = 0;
    char* text = pc_capture_file(pc_settings_write, &size);
    default_lines = lines_by_key(text);
    free(text);
}
/* Keys whose absence from the file is not the default's value: the file's presence of aa starts the anti-aliasing
 * autodetect, the preset decides how the lighting keys load, the resolution's auto is its own line. */
std::set<std::string> env_keys; /* the keys an environment variable ever set: their start values are not the defaults */
bool always_saved(const std::string& key)
{
    return key == "aa" || key == "lighting_preset" || key == "internal_resolution" || env_keys.count(key);
}
} // namespace
extern "C" void pc_settings_env_override(const char* key)
{
    env_keys.insert(key);
    if (!env_overrides.count(key))
        env_overrides[key].line = current_line(key);
}
extern "C" void pc_settings_env_override_flag(const char* key)
{
    env_keys.insert(key);
    if (!env_overrides.count(key))
        env_overrides[key].line.clear();
}
extern "C" void pc_settings_touched(const char* key) { env_overrides.erase(key); }
/* A key's value as the settings file has it now (read from the file, not the live settings: the window is
 * placed before the settings load, boot_window.c pc_window_place); 0 when the file lacks it. */
extern "C" int pc_settings_peek(const char* key, char* out, int size)
{
    const char* file = path();
    FILE* f = file ? fopen(file, "r") : nullptr;
    char line[512];
    int found = 0;
    size_t n = strlen(key);
    while (f && fgets(line, sizeof line, f))
        if (!strncmp(line, key, n) && (line[n] == ' ' || line[n] == '\t')) {
            std::string value = line + n;
            size_t a = value.find_first_not_of(" \t\r\n"), b = value.find_last_not_of(" \t\r\n");
            snprintf(out, (size_t)size, "%s", a == std::string::npos ? "" : value.substr(a, b - a + 1).c_str());
            found = 1; /* (the last one wins, as the loader's) */
        }
    if (f)
        fclose(f);
    return found;
}
/* RPC settings {get}: the key's line as pc_settings_write gives it now; 0 when it writes none. */
extern "C" int pc_settings_line(const char* key, char* out, int size)
{
    std::string line = current_line(key);
    snprintf(out, (size_t)size, "%s", line.c_str());
    return !line.empty();
}

/* A plain numeric key's values (the entries table: qol_fast_travel_prompt_size, ...; rood.settings
 * reads them, lua_api_settings.cpp): how many (0: not one of those), at most max in values. */
extern "C" int pc_settings_numbers(const char* key, double* values, int max)
{
    for (const Entry& e : entries) {
        if (strcmp(e.key, key))
            continue;
        int n = e.count < max ? e.count : max;
        for (int i = 0; i < n; i++)
            values[i] = e.ints ? (double)e.ints[i] : e.bools ? (double)e.bools[i] : (double)e.floats[i];
        return n;
    }
    return 0;
}

extern "C" const char* pc_settings_status(void) { return status; }
extern "C" const char* pc_settings_path(void) { return path(); }

/* Load the settings file (startup, and again when it changes on disk). */
extern "C" void pc_settings_load(void)
{
    /* ROOD_TEST_INTERPOLATE=0 (tests): no image between the game's frames from the start on, as RPC graphics {interpolate: false}. Not a
     * setting: a player's game always has them. */
    static bool interpolate_read;
    if (const char* v = interpolate_read ? nullptr : getenv("ROOD_TEST_INTERPOLATE"))
        pc_hw_interpolate = atoi(v) != 0;
    interpolate_read = true;
    const char* file = path();
    if (!file)
        return;
    /* ROOD_GI=0 (ptgi.c) turns the path tracer off when it first starts, and lighting_quality.cpp derives
     * these keys from that: marked here, whether or not the tracer ever starts this run. */
    const char* gi = getenv("ROOD_GI");
    if (gi && *gi == '0')
        for (const char* key : { "gi_method", "shadows", "characters_shadow_baked" })
            pc_settings_env_override_flag(key);
    take_defaults();
    FILE* f = fopen(file, "r");
    loaded_mtime = mtime_of(file);
    if (!f) {
        snprintf(status, sizeof status, "No settings saved yet (%s)", file);
        pc_lighting_settings_loaded(0); /* first run: detect the lighting quality preset */
        pc_aa_autodetect_pending = 1; /* and the anti-aliasing */
        return;
    }
    char line[512];
    rood_selection::clear_hidden(); /* the file's sets replace them */
    pc_lua_settings_begin(); /* the file's plugin lines replace them */
    int applied = 0, scale = 0, aa_seen = 0, walls_smart = 0, walls_angle = 0;
    file_lines.clear();
    while (fgets(line, sizeof line, f)) {
        std::string text = line;
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
            text.pop_back();
        if (!text.empty() && text[0] != '#')
            file_lines[line_key(text)] = text; /* the environment overrides' saved values (above) */
        applied += apply_line(line, &scale, false);
        aa_seen |= !strncmp(line, "aa ", 3) || !strncmp(line, "antialiasing ", 13);
        char walls[32] = "";
        walls_smart |= sscanf(line, "gameplay_walls %31s", walls) == 1 && !strcmp(walls, "smart");
        walls_angle |= !strncmp(line, "gameplay_walls_angle ", 21);
    }
    /* Smart walls' players move to fading wall pieces (apply_line: gameplay_walls smart is fade) at the angle that
     * suits them (20 degrees: the owner's pick with smart walls retired), unless the file sets the angle itself. */
    if (walls_smart && !walls_angle)
        pc_gameplay_walls_angle = 20;
    if (!aa_seen && !loaded_once)
        pc_aa_autodetect_pending = 1;
    loaded_once = true;
    fclose(f);
    pc_lua_settings_end();
    pc_lighting_settings_loaded(1);
    if (scale == -1 || (scale > 0 && (scale != pc_hw_scale_setting || pc_hw_scale_auto)))
        pc_hw_set_scale(scale < 0 ? 0 : scale); /* 0: auto */
    snprintf(status, sizeof status, "Loaded %d settings from %s", applied, file);
}

/* Every setting as "key value..." lines (the file's body; the editor's undo
 * compares them). */
extern "C" void pc_settings_write(FILE* f)
{
    if (pc_hw_scale_auto)
        fprintf(f, "internal_resolution auto\n");
    else
        fprintf(f, "internal_resolution %d\n", pc_hw_scale_setting);
    const pc_blend_settings blend = pc_blend_get();
    fprintf(f, "blend_style %s\nblend_style_2d %s\n", pc_blend_names[blend.style[0]], pc_blend_names[blend.style[1]]);
    fprintf(f, "trail_blend %s\n", pc_trail_blend_names[blend.trail_world]);
    fprintf(f, "blend_modern_add_gain %g\n", blend.add_gain);
    fprintf(f, "blend_modern_half_alpha %g\nblend_modern_sub_strength %g\n", blend.half_alpha, blend.sub_strength);
    fprintf(f, "aa %s\n", pc_aa_string());
    if (pc_aa_lost_note[0])
        fprintf(f, "aa_device_lost %s\n", pc_aa_lost_note);
    fprintf(f, "aa_downsample %s\n", pc_aa_downsample_names[pc_aa_downsample]);
    if (&pc_drop_shadow_mode)
        fprintf(f, "drop_shadows %d\n", pc_drop_shadow_mode);
    pc_lighting_settings_write(f);
    fprintf(f, "ui_upscale %s\n", pc_ui_upscale_names[pc_ui_upscale ? 1 : 0]);
    pc_ui_text_settings_write(f);
    fprintf(f, "ui_lines %s\n", pc_ui_lines_names[pc_ui_lines ? 1 : 0]);
    fprintf(f, "ui_bubbles %s\n", pc_ui_bubbles_names[pc_ui_bubbles ? 1 : 0]);
    pc_button_prompts_settings_write(f);
    fprintf(f, "menu_fade %s\n", pc_menu_fade ? "plain" : "original");
    fprintf(f, "load_screen %s\nload_screen_delay %g\n", pc_load_screen ? "always" : "auto", pc_load_screen_delay);
    fprintf(f, "ui_modern_phases %d\n", pc_ui_modern_phases);
    {
        char view[40];
        pc_view_text(view, sizeof view);
        fprintf(f, "view_aspect %s\n", view);
    }
    fprintf(f, "movie_scale %s\n", pc_movie_scale ? "fill" : "fit");
    fprintf(f, "gameplay_walls %s\n", pc_gameplay_walls_names[(unsigned)pc_gameplay_walls % PC_WALLS_MODES]);
    fprintf(f, "gameplay_walls_see_style %s\n", pc_gameplay_walls_see_style_names[pc_gameplay_walls_see_style ? 1 : 0]);
    fprintf(f, "shortcut_menu %s\n", shortcut_menu_names[pc_shortcut_menu ? 1 : 0]);
    fprintf(f, "range_disk %s\n", pc_range_disk ? "decal" : "classic");
    fprintf(f, "hud_figure %s\n", pc_hud_figure_mode == PC_FIGURE_MODEL ? "model" : pc_hud_figure_mode == PC_FIGURE_SPRITE ? "sprite" : "auto");
    pc_occlusion_settings_write(f);
    pc_actor_rim_settings_write(f);
    pc_see_player_settings_write(f);
    fprintf(f, "gim_text_fill %s\n", *pc_gim_text_fill ? pc_gim_text_fill : "-");
    fprintf(f, "ui_menu_tint %s\n", pc_ui_tint_id(pc_ui_tint_current()));
    fprintf(f, "ui_menu_tint_custom %d %d %d\n", pc_ui_menu_tint_custom[0], pc_ui_menu_tint_custom[1],
        pc_ui_menu_tint_custom[2]);
    if (pc_window_mode_get)
        fprintf(f, "window_mode %s\n", window_mode_names[pc_window_mode_get() % 3]);
    if (pc_master_volume_get)
        fprintf(f, "master_volume %d\n", pc_master_volume_get());
    if (pc_brightness_get)
        fprintf(f, "brightness %d\n", pc_brightness_get());
    if (pc_display_setting)
        fprintf(f, "display %s\n", pc_display_setting());
    if (pc_fullscreen_mode_setting)
        fprintf(f, "fullscreen_mode %s\n", pc_fullscreen_mode_setting());
    if (pc_vsync_wanted)
        fprintf(f, "vsync %d\n", pc_vsync_wanted()); // the player's choice, not what display pacing holds
    if (pc_window_remember_get) {
        int r[4];
        fprintf(f, "remember_window %d\n", pc_window_remember_get());
        if (pc_window_remember_get() && pc_window_rect_get && pc_window_rect_get(r))
            fprintf(f, "window_rect %d %d %d %d\n", r[0], r[1], r[2], r[3]);
    }
    if (strcmp(pc_camera_stick_menus, pc_camera_stick_menus_default)) /* (only a choice: the default may grow) */
        fprintf(f, "camera_stick_menus %s\n", *pc_camera_stick_menus ? pc_camera_stick_menus : "none");
    for (int slot = 0; slot < 2; slot++) {
        const char* card = pc_memory_card_path_setting(slot);
        fprintf(f, "card%d %s\n", slot + 1, *card ? card : "default");
    }
    if (*pc_setup_image)
        fprintf(f, "setup_image %s\n", pc_setup_image);
    fprintf(f, "save_dir %s\n", *pc_save_dir_setting() ? pc_save_dir_setting() : "default");
    pc_post_settings_write(f);
    fprintf(f, "lighting_packs %s\n", lighting::packs_setting().c_str());
    fprintf(f, "lighting_active_pack %s\n", lighting::active_pack_setting().c_str());
    for (const Entry& e : entries) {
        fprintf(f, "%s", e.key);
        for (int i = 0; i < e.count; i++) {
            if (e.ints)
                fprintf(f, " %d", e.ints[i]);
            else if (e.bools)
                fprintf(f, " %d", e.bools[i] ? 1 : 0);
            else
                fprintf(f, " %g", e.floats[i]);
        }
        fputc('\n', f);
    }
    pc_lua_settings_write(f);
    rood_selection::write_hidden(f);
    rood_colour::write_settings(f);
    rood_library::write_settings(f);
    rood_fit::write_settings(f);
    rood_shell::write_settings(f);
    pc_emissive_view_settings_write(f);
}

/* Apply settings lines now (the editor's undo: the lines that differ, a
 * lighting_preset line first), then let the lighting quality settle. */
extern "C" void pc_settings_apply(const char* text)
{
    int scale = 0;
    const char* p = text;
    while (*p) {
        const char* end = strchr(p, '\n');
        size_t n = end ? (size_t)(end - p) : strlen(p);
        char line[512];
        snprintf(line, sizeof line, "%.*s", (int)(n < sizeof line - 1 ? n : sizeof line - 1), p);
        apply_line(line, &scale, true);
        p += n + (end ? 1 : 0);
    }
    if (scale == -1 || (scale > 0 && (scale != pc_hw_scale_setting || pc_hw_scale_auto)))
        pc_hw_set_scale(scale < 0 ? 0 : scale); /* 0: auto */
    pc_lighting_sync();
}

extern "C" void pc_settings_save(void)
{
    const char* file = path();
    if (!file) {
        snprintf(status, sizeof status, "Settings are not saved (ROOD_SETTINGS unset; pc/run-game.sh sets it)");
        return;
    }
    char dir[256];
    snprintf(dir, sizeof dir, "%s", file);
    if (char* slash = strrchr(dir, '/')) {
        *slash = 0;
        pc_mkdir(dir);
    }
    /* The lines, with the environment's overrides put back to the file's values (above). */
    size_t size = 0;
    char* text = pc_capture_file(pc_settings_write, &size);
    std::string body;
    const auto written = lines_by_key(text);
    for (const char* p = text; p && *p;) {
        const char* end = strchr(p, '\n');
        std::string line(p, end ? (size_t)(end - p) : strlen(p));
        p = end ? end + 1 : p + line.size();
        /* A risky display change not confirmed yet (display_confirm.h): the value it had saves. */
        char held[PC_DISPLAY_CONFIRM_VALUE];
        if (pc_display_confirm_held(line_key(line).c_str(), held, (int)sizeof held))
            line = line_key(line) + " " + held;
        auto o = env_overrides.find(line_key(line));
        if (o != env_overrides.end()) {
            if (o->second.line.empty() || o->second.line == line) {
                auto saved = file_lines.find(o->first);
                if (saved != file_lines.end())
                    body += saved->second + "\n";
                continue;
            }
            env_overrides.erase(o); /* changed since: the user's now */
        }
        /* A one-line key still at its default is left out (default_lines). */
        auto d = default_lines.find(line_key(line));
        if (d != default_lines.end() && d->second.size() == 1 && d->second[0] == line && !always_saved(d->first)
            && written.at(d->first).size() == 1)
            continue;
        body += line + "\n";
    }
    free(text);
    /* Written whole to <file>.tmp, then put in place (never a half-written file). */
    std::string temp = std::string(file) + ".tmp";
    FILE* f = fopen(temp.c_str(), "w");
    if (!f) {
        snprintf(status, sizeof status, "Cannot write %s", temp.c_str());
        return;
    }
    fprintf(f, "# rood-boi user settings (pc/src/project_settings.cpp); per-room values live in lighting/ and pc/user/lighting\n");
    bool ok = fwrite(body.data(), 1, body.size(), f) == body.size();
    ok = fclose(f) == 0 && ok;
    if (!ok || pc_replace_file(temp.c_str(), file)) {
        remove(temp.c_str());
        snprintf(status, sizeof status, "Cannot write %s", file);
        return;
    }
    loaded_mtime = mtime_of(file);
    snprintf(status, sizeof status, "Saved settings to %s", file);
}

/* Reload when the file was changed by something else (an editor, a script):
 * called about twice a second. */
extern "C" void pc_settings_poll(void)
{
    const char* file = path();
    if (!file)
        return;
    long long m = mtime_of(file);
    if (m && m != loaded_mtime) {
        pc_settings_load();
        snprintf(status + strlen(status), sizeof status - strlen(status), " (changed on disk)");
    }
}

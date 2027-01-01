// The System tab's settings model (pc/src/ui/ui_settings.cpp) without the
// game: pages and rows, value text, wrap and clamp, greyed rows and their
// reasons, the debounced save, bindings. Built twice (CMakeLists.txt): with
// the game options bridge and without the feature hooks, and the other way
// round (UI_SETTINGS_PROBE_HOOKS).
#include "ui/ui_settings.h"
#include "display_confirm.h"
extern "C" int pc_hw_scale_auto, pc_present_rate; // ui_settings_stubs.cpp
#include "ui/option_pages.h"
#include "ui/game_options.h"
#include "antialias.h"
#include <SDL3/SDL_gamepad.h> /* before boot_controller.h: SDL keeps its own linkage */
#include <SDL3/SDL_keycode.h>
extern "C" {
#include "boot_controller.h" /* C declarations without extern "C" */
}
#include "button_prompts.h"
#include "camera_stick.h"
#include "fast_travel.h"
#include "gameplay_walls.h" /* gameplay_walls: the Walls choice */
#include "occlusion.h" /* the silhouettes */
#include "lighting_quality.h"
#include "ui/ui_tint.h"
#include "ui_settings_stubs.h"
#include <cstdio>
#include <cstring>
#include <string>

extern "C" {
extern int pc_hw_active, pc_hw_interpolate, pc_hw_scale_setting, pc_gl_aspect, pc_view_mode, pc_ui_menus,
    pc_button_prompts, pc_qol_map_invert, pc_qol_map_controls, pc_qol_skip_charging, pc_qol_skip_charging_who, pc_qol_confirm_cross, pc_shortcut_menu;
extern float pc_emissive, pc_qol_skip_charging_name, pc_qol_skip_charging_hold_mine, pc_qol_skip_charging_hold_enemy;
extern int pc_dust, pc_present_pacing;
int pc_vsync_get(void), pc_vsync_wanted(void);
}

static int failures;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);                                                    \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

static int find(int page, const char* id)
{
    pc_ui_setting_row r;
    for (int i = 0; i < pc_ui_settings_rows(page); i++)
        if (pc_ui_settings_row(page, i, &r) && !std::strcmp(r.id, id))
            return i;
    return -1;
}
static pc_ui_setting_row row(int page, const char* id)
{
    pc_ui_setting_row r;
    std::memset(&r, 0, sizeof r);
    int i = find(page, id);
    if (i < 0 || !pc_ui_settings_row(page, i, &r))
        std::printf("no row %s on page %d\n", id, page);
    return r;
}
static std::string value(int page, const char* id) { return row(page, id).value; }
static int change(int page, const char* id, int delta) { return pc_ui_settings_change(page, find(page, id), delta); }

// The System pages are the Option page model's (option_pages.h; the C++
// fallback pages here): found by id.
static int G, D, A, I, C, B, P;

#ifdef UI_SETTINGS_PROBE_HOOKS
const bool game = false;
#else
const bool game = true;
#endif

static void pages()
{
    CHECK(pc_ui_settings_pages() == 11);
    // the Option screen's order (the sub-pages right after their parents: the Walls choices' pages under Gameplay,
    // Bindings under Controls)
    const char* titles[] = {"Gameplay", "Cut whole walls", "Fade whole walls", "Hole around Ashley", "See-through circle",
        "Display", "Graphics", "Audio", "Interface", "Controls", "Bindings"};
    for (int p = 0; p < 11; p++)
        CHECK(!std::strcmp(pc_ui_settings_page_title(p), titles[p]));
    CHECK(!std::strcmp(pc_ui_settings_page_id(D), "display"));
    CHECK(pc_ui_settings_page_index("rood.options/display") == D && pc_ui_settings_page_index("nothing") == -1);
    CHECK(!std::strcmp(pc_ui_settings_page_help(C), "The right stick camera and vibration."));
    CHECK(pc_ui_settings_page_depth(B) == 1 && pc_ui_settings_page_depth(C) == 0);
    CHECK(pc_ui_settings_page_depth(pc_ui_settings_page_index("rood.options/see_player")) == 1);
    CHECK(pc_ui_settings_rows(pc_ui_settings_page_index("rood.options/see_player")) == 12);
    CHECK(pc_ui_settings_page_title(11) == nullptr);
    // with Silhouettes, their strength, brightness and two colours, and their look (the See-through circle's six)
    CHECK(pc_ui_settings_rows(G) == 28);
    int walls_cut = pc_ui_settings_page_index("rood.options/walls_cut"), walls_fade = pc_ui_settings_page_index(
                                                                             "rood.options/walls_fade"),
        circle = pc_ui_settings_page_index("rood.options/walls_circle");
    CHECK(pc_ui_settings_page_depth(walls_cut) == 1 && pc_ui_settings_rows(walls_cut) == 1);
    CHECK(pc_ui_settings_page_depth(walls_fade) == 1 && pc_ui_settings_rows(walls_fade) == 8);
    CHECK(pc_ui_settings_page_depth(circle) == 1 && pc_ui_settings_rows(circle) == 7);
    // Glowing surfaces (emissive): after Sun and sky, a slider 0..2, Off at 0
    CHECK(find(G, "emissive") == find(G, "environment") + 1);
    CHECK(value(G, "emissive") == "1.0");
    pc_emissive = 0;
    CHECK(value(G, "emissive") == "Off");
    pc_emissive = 1.0f;
    // Dust (particles.h): after Glowing surfaces, Off / Low / High, Off by default
    CHECK(find(G, "dust") == find(G, "emissive") + 1);
    CHECK(value(G, "dust") == "Off");
    pc_dust = 2;
    CHECK(value(G, "dust") == "High");
    pc_dust = 0;
    // Silhouettes (occlusion.h): after Dust, Off by default; their strength and colours greyed while off
    CHECK(find(G, "occlusion") == find(G, "dust") + 1);
    CHECK(value(G, "occlusion") == "Off");
    CHECK(find(G, "occlusion_silhouette_ashley") == find(G, "occlusion") + 1);
    CHECK(!row(G, "occlusion_silhouette_ashley").enabled);
    CHECK(value(G, "occlusion_tint_ashley") == "Cool");
    CHECK(value(G, "occlusion_tint_enemy") == "Rust");
    // See-through circle (Walls' choice; its page under Gameplay): amount, size, softness, the look (Dither by
    // default; the silhouettes' too) and the dither's size, density and animation, greyed unless it is chosen
    CHECK(find(circle, "occlusion_visibility") == 0 && value(circle, "occlusion_visibility") == "0.35");
    CHECK(value(circle, "occlusion_radius") == "96" && value(circle, "occlusion_softness") == "0.45");
    CHECK(value(circle, "occlusion_style") == "Dither" && value(circle, "occlusion_dither_scale") == "1 px");
    CHECK(find(circle, "occlusion_dither_animate") == find(circle, "occlusion_style") + 3);
    CHECK(!row(circle, "occlusion_visibility").enabled && !row(circle, "occlusion_style").enabled);
    pc_occlusion = PC_OCCLUSION_SILHOUETTE; // the silhouettes take the look
    CHECK(row(circle, "occlusion_style").enabled && !row(circle, "occlusion_visibility").enabled
        && row(G, "occlusion_silhouette_ashley").enabled);
    // the look's rows on Graphics too, right after the silhouettes' own: the same settings as the circle's
    CHECK(find(G, "occlusion_style") == find(G, "occlusion_tint_enemy") + 1);
    CHECK(find(G, "occlusion_dither_animate") == find(G, "occlusion_style") + 5);
    CHECK(row(G, "occlusion_style").enabled && value(G, "occlusion_style") == "Dither");
    CHECK(find(G, "occlusion_visibility") == -1); // the fade's amount is the circle's alone
    CHECK(pc_ui_settings_set(G, find(G, "occlusion_style"), 1) == 1);
    CHECK(pc_occlusion_style == PC_OCCLUSION_SOFT && value(circle, "occlusion_style") == "Soft");
    CHECK(!row(G, "occlusion_dither_scale").enabled); // the dither's rows need the Dither look, on both pages
    CHECK(pc_ui_settings_set(circle, find(circle, "occlusion_style"), 0) == 1 && value(G, "occlusion_style") == "Dither");
    CHECK(pc_ui_settings_set(circle, find(circle, "occlusion_dither_scale"), 3) == 1
        && value(G, "occlusion_dither_scale") == "3 px");
    pc_occlusion_dither_scale = 1;
    pc_occlusion = PC_OCCLUSION_OFF;
    CHECK(!row(G, "occlusion_style").enabled);
    // Every choice, toggle and slider offers the Option pages' preview (option_peek.h) ...
    pc_ui_setting_row pr;
    CHECK(pc_ui_settings_row(circle, find(circle, "occlusion_radius"), &pr) && pr.preview);
    CHECK(pc_ui_settings_row(G, find(G, "aa"), &pr) && pr.preview);
    CHECK(pc_ui_settings_row(D, find(D, "view_aspect"), &pr) && pr.preview);
    CHECK(pc_ui_settings_row(D, find(D, "brightness"), &pr) && pr.preview);
    CHECK(pc_ui_settings_row(A, find(A, "master_volume"), &pr) && pr.preview);
    CHECK(pc_ui_settings_row(I, find(I, "hud_figure"), &pr) && pr.preview);
    CHECK(pc_ui_settings_row(I, find(I, "button_prompts_scale"), &pr) && pr.preview);
    // the Interface page's rows change the HUD and the 2D text: their preview keeps the HUD drawn; no other page's
    CHECK(pc_ui_settings_row(I, find(I, "hud_figure"), &pr) && pr.hud);
    CHECK(pc_ui_settings_row(I, find(I, "ui_scale"), &pr) && pr.hud);
    CHECK(pc_ui_settings_row(I, find(I, "ui_menus"), &pr) && !pr.hud); // (no preview)
    CHECK(pc_ui_settings_row(G, find(G, "aa"), &pr) && !pr.hud);
    CHECK(pc_ui_settings_row(D, find(D, "brightness"), &pr) && !pr.hud);
    // ... but those whose change shows only in the menus (hidden by the preview), the risky display changes and
    // the rows with no value (the renderer's read-out)
    CHECK(pc_ui_settings_row(I, find(I, "ui_menus"), &pr) && !pr.preview);
    CHECK(pc_ui_settings_row(I, find(I, "ui_menu_tint_g"), &pr) && !pr.preview);
    CHECK(pc_ui_settings_row(I, find(I, "list_page_step"), &pr) && !pr.preview);
    for (int k = 0, n = pc_ui_settings_rows(D); k < n; k++) // (Window, Display, Fullscreen mode where the window can)
        CHECK(pc_ui_settings_row(D, k, &pr) && !(pr.confirm && pr.preview));
    CHECK(pc_ui_settings_row(D, find(D, "renderer"), &pr) && !pr.preview);
    CHECK(pc_ui_settings_rows(D) == 14); // Images per vsync shows: interpolation is on; the last is Setup, an action
    CHECK(pc_ui_settings_rows(A) == (game ? 2 : 1));
    CHECK(pc_ui_settings_rows(I) == 22); // with Container, List paging, Menu opacity, Interface size, Smallest text, Menu tint, Tint red, green, blue, Small text weight after Text, the Wire width after Outline boost, and Battle figure
    CHECK(find(I, "ui_container_split") == 1 && find(I, "list_page_step") == 2 && find(I, "ui_scale") == 4
        && find(I, "ui_text_min") == 5);
    CHECK(find(I, "ui_menu_tint") == 6 && find(I, "ui_menu_tint_b") == 9);
    CHECK(value(I, "list_page_step") == "0"); // off by default: the original's L1 / R1
    // the 2D rows in order: Lines, Outline boost, Wire width (the targeting sphere's lines), Talk bubbles
    CHECK(find(I, "ui_outline_boost") == find(I, "ui_lines") + 1 && find(I, "ui_wire_width") == find(I, "ui_outline_boost") + 1
        && find(I, "ui_bubbles") == find(I, "ui_wire_width") + 1);
    CHECK(value(I, "ui_wire_width") == "1.5 px");
    CHECK(pc_ui_settings_rows(C) == (game ? 32 : 31)); // with the action camera, the six analog pace, curve, speed, stride, smoothing and hold rows, the mouse cursor and the shortcut menu
    CHECK(find(C, "action_camera") == find(C, "camera_stick_collision") + 1 && value(C, "action_camera") == "Stays put");
    CHECK(change(C, "action_camera", 1) == 1 && pc_action_camera == 1 && value(C, "action_camera") == "Original");
    CHECK(change(C, "action_camera", -1) == 1 && pc_action_camera == 0);
    // the look inversions after the stick camera (qol_fp_invert_y, qol_map_invert)
    CHECK(find(C, "qol_fp_invert_y") == find(C, "reset_camera") + 1 && find(C, "qol_map_invert") == find(C, "reset_camera") + 2);
    CHECK(value(C, "qol_map_invert") == "Off" && change(C, "qol_map_invert", 1) == 1 && pc_qol_map_invert == 1);
    pc_qol_map_invert = 0;
    // Map controls after them: Modern (0, default) or Original
    CHECK(find(C, "qol_map_controls") == find(C, "qol_map_invert") + 1);
    CHECK(value(C, "qol_map_controls") == "Modern" && change(C, "qol_map_controls", 1) == 1
        && pc_qol_map_controls == 1 && value(C, "qol_map_controls") == "Original");
    pc_qol_map_controls = 0;
    // then the button roles (qol_confirm_cross, qol_field_cross_attack)
    CHECK(find(C, "qol_confirm_cross") == find(C, "qol_map_controls") + 1
        && find(C, "qol_field_cross_attack") == find(C, "qol_map_controls") + 2);
    CHECK(value(C, "qol_confirm_cross") == "Off" && change(C, "qol_confirm_cross", 1) == 1 && pc_qol_confirm_cross == 1);
    pc_qol_confirm_cross = 0;
    // the L2 shortcut menu after them: Hold (0, the game's own) or Tap
    CHECK(find(C, "shortcut_menu") == find(C, "qol_field_cross_attack") + 1);
    CHECK(value(C, "shortcut_menu") == "Hold" && change(C, "shortcut_menu", 1) == 1 && pc_shortcut_menu == 1
        && value(C, "shortcut_menu") == "Tap");
    pc_shortcut_menu = 0;
    CHECK(pc_ui_settings_rows(B) == 25); // the 16 PS1 buttons, Travel, Unbind Travel, the 4 save state actions, Photo mode,
                                         // First-person camera, Reset
    CHECK(find(B, "bind_travel") == find(B, "bind_reset") - 8 && row(B, "bind_travel").button == PC_BIND_TRAVEL
        && find(B, "bind_travel_clear") == find(B, "bind_travel") + 1);
    // the save state slots' actions (savestate_slots.c), after Unbind Travel
    CHECK(find(B, "bind_state_save") == find(B, "bind_travel_clear") + 1
        && row(B, "bind_state_save").button == PC_BIND_STATE_SAVE && row(B, "bind_state_load").button == PC_BIND_STATE_LOAD
        && row(B, "bind_state_slot_prev").button == PC_BIND_STATE_SLOT_PREV
        && row(B, "bind_state_slot_next").button == PC_BIND_STATE_SLOT_NEXT
        && find(B, "bind_state_slot_next") == find(B, "bind_photo") - 1
        && row(B, "bind_photo").button == PC_BIND_PHOTO && find(B, "bind_photo") == find(B, "bind_reset") - 2
        && row(B, "bind_fps_camera").button == PC_BIND_FPS && find(B, "bind_fps_camera") == find(B, "bind_reset") - 1);
    // Save states: off by default
    CHECK(find(P, "save_states") >= 0 && value(P, "save_states") == "Off");
    CHECK(pc_ui_settings_rows(P) == (game ? 20 : 13)); // fast travel: on, its cost, its prompt; Walls and the cutaway angle; save states (each Walls choice: its own page)
    // fast travel after battle charging (whose, the name's time, the holds): On, Free; Flat shows its MP, Scaled its factor
    CHECK(find(P, "qol_fast_travel") == find(P, "qol_skip_charging_hold_enemy") + 1
        && find(P, "qol_fast_travel_cost") == find(P, "qol_fast_travel") + 1);
    CHECK(value(P, "qol_fast_travel") == "On" && value(P, "qol_fast_travel_cost") == "Free");
    CHECK(change(P, "qol_fast_travel_cost", 1) == 1 && pc_qol_fast_travel_cost == 1
        && pc_ui_settings_rows(P) == (game ? 21 : 14) && find(P, "qol_fast_travel_flat") == find(P, "qol_fast_travel_cost") + 1);
    CHECK(change(P, "qol_fast_travel_cost", 1) == 1 && pc_qol_fast_travel_cost == 2
        && find(P, "qol_fast_travel_scale") == find(P, "qol_fast_travel_cost") + 1 && find(P, "qol_fast_travel_flat") < 0);
    pc_qol_fast_travel_cost = 0;
    pc_qol_fast_travel = 0;
    CHECK(!row(P, "qol_fast_travel_cost").enabled); // greyed: needs fast travel
    // ... not the prompt: the game's own Teleportation shows it whatever the setting
    CHECK(row(P, "qol_fast_travel_prompt").enabled);
    pc_qol_fast_travel = 1;
    // battle charging after the weapon quick slots: Off, Skip; then whose: Mine, All, and the name's time
    // (1 s), the wind-up shown first, mine (0 s) and the enemies' (0.35 s; theirs greyed while whose is Mine);
    // all greyed while off
    CHECK(find(P, "qol_skip_charging") == find(P, "qol_weapon_slots") + 1
        && find(P, "qol_skip_charging_who") == find(P, "qol_skip_charging") + 1
        && find(P, "qol_skip_charging_name") == find(P, "qol_skip_charging_who") + 1
        && find(P, "qol_skip_charging_hold_mine") == find(P, "qol_skip_charging_name") + 1
        && find(P, "qol_skip_charging_hold_enemy") == find(P, "qol_skip_charging_hold_mine") + 1);
    CHECK(row(P, "qol_skip_charging").count == 2 && value(P, "qol_skip_charging_who") == "Mine"
        && !row(P, "qol_skip_charging_who").enabled && !row(P, "qol_skip_charging_name").enabled
        && !row(P, "qol_skip_charging_hold_mine").enabled && !row(P, "qol_skip_charging_hold_enemy").enabled
        && pc_qol_skip_charging_name == 1.0f && pc_qol_skip_charging_hold_mine == 0.0f
        && pc_qol_skip_charging_hold_enemy == 0.35f);
    CHECK(value(P, "qol_skip_charging") == "Off" && change(P, "qol_skip_charging", 1) == 1 && pc_qol_skip_charging == 1
        && value(P, "qol_skip_charging") == "Skip" && row(P, "qol_skip_charging_who").enabled
        && row(P, "qol_skip_charging_name").enabled && row(P, "qol_skip_charging_hold_mine").enabled
        && !row(P, "qol_skip_charging_hold_enemy").enabled);
    CHECK(change(P, "qol_skip_charging_who", 1) == 1 && pc_qol_skip_charging_who == 1
        && value(P, "qol_skip_charging_who") == "All" && row(P, "qol_skip_charging_hold_enemy").enabled);
    CHECK(change(P, "qol_skip_charging_hold_enemy", 1) == 1 && pc_qol_skip_charging_hold_enemy > 0.39f
        && pc_qol_skip_charging_hold_enemy < 0.41f);
    pc_qol_skip_charging_hold_enemy = 0.35f;
    pc_qol_skip_charging = pc_qol_skip_charging_who = 0;
    CHECK(pc_ui_settings_rows(-1) == 0 && pc_ui_settings_rows(11) == 0);
    pc_ui_setting_row r;
    CHECK(!pc_ui_settings_row(G, 99, &r));
    // Images per vsync only while interpolating
    pc_hw_interpolate = 0;
    CHECK(pc_ui_settings_rows(D) == 13);
    CHECK(find(D, "present_rate") < 0);
    pc_hw_interpolate = 1;
    CHECK(find(D, "present_rate") == 4);
    int fp = -1, fr = -1;
    CHECK(pc_ui_settings_find("present_rate", &fp, &fr) == 1 && fp == D && fr == 4);
    pc_hw_interpolate = 0;
    CHECK(pc_ui_settings_find("present_rate", &fp, &fr) == 2); /* exists, not shown now */
    pc_hw_interpolate = 1;
    CHECK(pc_ui_settings_find("no_such_row", &fp, &fr) == 0);
    // game options: there with the bridge, gone without
    CHECK((find(P, "puzzle_mode") >= 0) == game);
    CHECK((find(A, "sound") >= 0) == game);
    CHECK((find(C, "vibration") >= 0) == game);
}

static void values()
{
    // toggle
    CHECK(value(D, "view_aspect") == "4:3");
    pc_ui_setting_row w = row(D, "view_aspect");
    CHECK(w.kind == PC_UI_SET_CHOICE && w.count == 3 && w.index == 0 && w.enabled && !w.reason[0]);
    CHECK(change(D, "view_aspect", 1) == 1);
    CHECK(pc_view_mode == 1 && value(D, "view_aspect") == "16:9");
    CHECK(change(D, "view_aspect", 1) == 1 && pc_view_mode == 2 && value(D, "view_aspect") == "Auto");
    CHECK(change(D, "view_aspect", 1) == 1 && pc_view_mode == 0); // wraps
    // choice wraps
    CHECK(value(D, "aspect") == "Keep aspect");
    CHECK(change(D, "aspect", -1) == 1 && pc_gl_aspect == 2 && value(D, "aspect") == "Integer scale");
    CHECK(change(D, "aspect", 1) == 1 && pc_gl_aspect == 0);
    const char* name = nullptr;
    const char* why = nullptr;
    CHECK(pc_ui_settings_choice(D, find(D, "aspect"), 1, &name, &why) && !std::strcmp(name, "Stretch to window") && !why);
    CHECK(!pc_ui_settings_choice(D, find(D, "aspect"), 3, &name, &why));
    // set (mouse)
    CHECK(pc_ui_settings_set(D, find(D, "filter"), 0) == 1 && value(D, "filter") == "Nearest");
    CHECK(pc_ui_settings_set(D, find(D, "filter"), 0) == 0);
    CHECK(pc_ui_settings_set(D, find(D, "filter"), 5) == 0);
    // slider through pc_hw_set_scale, clamped
    CHECK(value(G, "internal_resolution") == "4x");
    CHECK(change(G, "internal_resolution", 1) == 1 && stub.last_scale == 5 && pc_hw_scale_setting == 5);
    CHECK(change(G, "internal_resolution", 10) == 1 && stub.last_scale == 0 && pc_hw_scale_auto); // the top: auto
    CHECK(value(G, "internal_resolution") == "Match window" && row(G, "internal_resolution").number == 9);
    int calls = stub.set_scale_calls;
    CHECK(change(G, "internal_resolution", 1) == 0 && stub.set_scale_calls == calls); // at the top
    CHECK(change(G, "internal_resolution", -1) == 1 && stub.last_scale == 8 && !pc_hw_scale_auto);
    CHECK(pc_ui_settings_set(G, find(G, "internal_resolution"), 0) == 1 && pc_hw_scale_setting == 1);
    pc_ui_settings_set(G, find(G, "internal_resolution"), 4);
    pc_ui_setting_row s = row(G, "internal_resolution");
    CHECK(s.kind == PC_UI_SET_SLIDER && s.min == 1 && s.max == 9 && s.step == 1 && s.number == 4);
    // a pointer drag previews it (the targets rebuild once, at its end); other sliders apply as they go
    calls = stub.set_scale_calls;
    int ir = find(G, "internal_resolution");
    CHECK(pc_ui_settings_preview(G, ir, 2.4) == 1 && value(G, "internal_resolution") == "2x");
    CHECK(pc_ui_settings_preview(G, ir, 6) == 1 && row(G, "internal_resolution").number == 6);
    CHECK(stub.set_scale_calls == calls && pc_hw_scale_setting == 4);
    CHECK(pc_ui_settings_set(G, ir, 6) == 1 && stub.set_scale_calls == calls + 1 && pc_hw_scale_setting == 6);
    CHECK(value(G, "internal_resolution") == "6x");
    pc_ui_settings_preview(G, ir, 3); // a drag the menu closed under: the flush applies it
    pc_ui_settings_flush();
    CHECK(pc_hw_scale_setting == 3 && value(G, "internal_resolution") == "3x");
    pc_ui_settings_set(G, ir, 4);
    CHECK(pc_ui_settings_preview(C, find(C, "camera_stick_speed"), 150) == 1 && pc_camera_stick_speed == 150.0f);
    pc_ui_settings_set(C, find(C, "camera_stick_speed"), 120);
    // float slider with steps; text at the minimum
    CHECK(value(C, "camera_stick_speed") == "120 deg/s");
    CHECK(change(C, "camera_stick_speed", 1) == 1 && pc_camera_stick_speed == 135.0f);
    CHECK(value(C, "camera_stick_idle_reset") == "Off");
    CHECK(change(C, "camera_stick_idle_reset", 2) == 1 && value(C, "camera_stick_idle_reset") == "after 2 s");
    CHECK(pc_ui_settings_set(I, find(I, "button_prompts_scale"), 0.83) == 1);
    CHECK(value(I, "button_prompts_scale") == "0.85");
    CHECK(value(I, "ui_outline_boost") == "Off");
    CHECK(change(I, "ui_outline_boost", 1) == 1 && value(I, "ui_outline_boost") == "+1 px");
    // present_rate text
    CHECK(value(D, "present_rate") == "60 fps");
    CHECK(change(D, "present_rate", -1) == 1 && pc_present_rate == 0 && value(D, "present_rate") == "Match display");
    CHECK(change(D, "present_rate", 1) == 1 && pc_present_rate == 1);
    // renderer info
    pc_ui_setting_row info = row(D, "renderer");
    CHECK(info.kind == PC_UI_SET_INFO && std::string(info.value) == "OpenGL");
    CHECK(change(D, "renderer", 1) == 0 && pc_ui_settings_activate(D, find(D, "renderer")) == 0);
}

static void lighting_and_aa()
{
    // preset through pc_lighting_set; Custom is skipped
    CHECK(value(G, "lighting_preset") == "High");
    CHECK(change(G, "lighting_preset", 1) == 1 && !std::strcmp(stub.last_lighting, "lighting_preset ultra"));
    CHECK(change(G, "lighting_preset", 1) == 1 && value(G, "lighting_preset") == "Original"); // past Custom
    pc_lighting_preset = PC_PRESET_CUSTOM;
    CHECK(value(G, "lighting_preset") == "Custom");
    CHECK(change(G, "lighting_preset", -1) == 1 && value(G, "lighting_preset") == "Ultra");
    // GI: Screen-space never, Path traced not without ray tracing
    CHECK(value(G, "gi_method") == "Probes");
    CHECK(change(G, "gi_method", 1) == 1 && value(G, "gi_method") == "Off"); // Path traced skipped, wraps
    CHECK(change(G, "gi_method", 1) == 1 && value(G, "gi_method") == "Probes"); // Screen-space skipped
    const char* why = nullptr;
    CHECK(pc_ui_settings_choice(G, find(G, "gi_method"), 3, nullptr, &why) && why && std::strstr(why, "ray queries"));
    stub.traced = 1;
    CHECK(change(G, "gi_method", 1) == 1 && value(G, "gi_method") == "Path traced");
    CHECK(!std::strcmp(stub.last_lighting, "gi_method path"));
    stub.traced = 0;
    // the current choice cannot run here: still enabled, with a note
    pc_ui_setting_row gi = row(G, "gi_method");
    CHECK(gi.enabled && std::strstr(gi.reason, "ray queries"));
    // toggles through pc_lighting_set
    CHECK(change(G, "dynamic_lights", 1) == 1 && !std::strcmp(stub.last_lighting, "dynamic_lights 0"));
    pc_ui_setting_row sh = row(G, "shadows");
    CHECK(!sh.enabled && !std::strcmp(sh.reason, "Needs dynamic lights on"));
    CHECK(change(G, "shadows", 1) == 0);
    change(G, "dynamic_lights", 1);
    // MSAA: 8x is past this backend's maximum (4)
    CHECK(value(G, "msaa") == "Off");
    CHECK(change(G, "msaa", -1) == 1 && pc_aa_msaa == 4); // 8x skipped
    CHECK(change(G, "msaa", 1) == 1 && pc_aa_msaa == 0);
    // supersampling choices; the downsample filter greyed without it
    CHECK(!row(G, "aa_downsample").enabled && !std::strcmp(row(G, "aa_downsample").reason, "Needs supersampling"));
    CHECK(change(G, "ssaa", 1) == 1 && pc_aa_ssaa == 1.5f && value(G, "ssaa") == "1.5x");
    CHECK(row(G, "aa_downsample").enabled);
    CHECK(change(G, "ssaa", -1) == 1 && pc_aa_ssaa == 0);
    // the post filter
    CHECK(value(G, "aa") == "FXAA");
    CHECK(change(G, "aa", 1) == 1 && pc_gl_aa == PC_AA_SMAA);
}

static void greyed()
{
    // no hardware renderer
    pc_hw_active = 0;
    pc_ui_setting_row r = row(G, "internal_resolution");
    CHECK(!r.enabled && !std::strcmp(r.reason, "Needs the hardware renderer"));
    int calls = stub.set_scale_calls;
    CHECK(change(G, "internal_resolution", 1) == 0 && stub.set_scale_calls == calls);
    CHECK(pc_ui_settings_set(G, find(G, "internal_resolution"), 2) == 0);
    CHECK(!row(I, "ui_text").enabled && row(I, "ui_menus").enabled);
    CHECK(row(D, "view_aspect").enabled && !row(D, "interpolate").enabled);
    CHECK(find(D, "present_rate") < 0);
    CHECK(std::string(row(D, "renderer").value) == "OpenGL, software");
    pc_hw_active = 1;
    // dependent rows
    pc_camera_stick = 0;
    r = row(C, "camera_stick_speed");
    CHECK(!r.enabled && !std::strcmp(r.reason, "Needs Right stick camera on"));
    CHECK(!row(C, "reset_camera").enabled && pc_ui_settings_activate(C, find(C, "reset_camera")) == 0);
    pc_camera_stick = 1;
    pc_camera_stick_zoom = 0;
    CHECK(!std::strcmp(row(C, "camera_stick_zoom_speed").reason, "Needs Stick zooms on"));
    pc_camera_stick_zoom = 1;
    CHECK(row(C, "camera_stick_zoom_speed").enabled);
    pc_button_prompts = 5;
    CHECK(!row(I, "button_prompts_style").enabled);
    pc_button_prompts = 0;
    // Walls: Classic by default, the choice and the cutaway angle together; the other choices' numbers greyed
    {
        int walls_cut = pc_ui_settings_page_index("rood.options/walls_cut"),
            walls_fade = pc_ui_settings_page_index("rood.options/walls_fade");
        CHECK(value(P, "gameplay_walls") == "Classic" && row(P, "gameplay_walls").preview);
        CHECK(row(P, "gameplay_walls_angle").enabled && find(P, "gameplay_walls_angle") == find(P, "gameplay_walls") + 1);
        CHECK(!row(walls_fade, "gameplay_walls_see_radius").enabled && !row(walls_cut, "gameplay_walls_near").enabled);
        CHECK(!std::strcmp(row(walls_cut, "gameplay_walls_near").reason, "Needs Walls: Cut or Fade whole walls"));
        CHECK(change(P, "gameplay_walls", 1) == 1 && pc_gameplay_walls == PC_WALLS_CUT
            && row(walls_cut, "gameplay_walls_near").enabled && !row(walls_fade, "gameplay_walls_see_radius").enabled);
        CHECK(change(P, "gameplay_walls", 1) == 1 && change(P, "gameplay_walls", 1) == 1);
        CHECK(pc_gameplay_walls == PC_WALLS_HOLE);
        CHECK(row(P, "gameplay_walls_angle").enabled);
        CHECK(!row(walls_cut, "gameplay_walls_near").enabled);
        pc_gameplay_walls = PC_WALLS_CLASSIC;
    }
    // the hooks of later features
    pc_ui_setting_row wm = row(D, "window_mode"), br = row(D, "brightness"), mv = row(A, "master_volume");
    pc_ui_setting_row bind = row(B, "bind_circle");
    if (game) {
        CHECK(!wm.enabled && !std::strcmp(wm.reason, "Coming in this phase") && wm.index == 0
            && std::string(wm.value) == "Windowed");
        CHECK(!br.enabled && br.number == 50 && std::string(br.value) == "50");
        CHECK(!mv.enabled && std::string(mv.value) == "100%");
        CHECK(!bind.enabled && !std::strcmp(bind.reason, "Coming in this phase"));
        CHECK(change(D, "window_mode", 1) == 0 && change(D, "brightness", 1) == 0);
        CHECK(pc_ui_settings_activate(B, find(B, "bind_circle")) == 0 && pc_ui_settings_capture_button() == -1);
    } else {
        CHECK(wm.enabled && br.enabled && mv.enabled && bind.enabled);
        // Vertical sync under display pacing: held on, with the reason; Frame pacing Classic frees it (off really off), Display holds it again
        CHECK(row(D, "present_pacing").enabled && value(D, "present_pacing") == "Display");
        CHECK(!row(D, "vsync").enabled && value(D, "vsync") == "On" && !std::strcmp(row(D, "vsync").reason, "Held on by Frame pacing: Display"));
        CHECK(change(D, "vsync", 1) == 0 && pc_vsync_get() == 1);
        CHECK(change(D, "present_pacing", -1) == 1 && pc_present_pacing == 0 && value(D, "present_pacing") == "Classic");
        CHECK(row(D, "vsync").enabled && value(D, "vsync") == "Off" && pc_vsync_get() == 0);
        CHECK(change(D, "vsync", 1) == 1 && pc_vsync_get() == 1 && value(D, "vsync") == "On");
        CHECK(change(D, "vsync", 1) == 1 && pc_vsync_get() == 0 && value(D, "vsync") == "Off");
        CHECK(change(D, "present_pacing", 1) == 1 && pc_present_pacing == 1 && pc_vsync_get() == 1 && !row(D, "vsync").enabled);
        CHECK(pc_vsync_wanted() == 0); // the choice is kept (and saved) while held
        CHECK(change(D, "window_mode", -1) == 1 && stub.window_mode == 2 && value(D, "window_mode") == "Fullscreen");
        // the window mode applies and saves at once: no "Keep these settings?"
        char held[96];
        CHECK(!pc_display_confirm_pending() && !pc_display_confirm_held("window_mode", held, sizeof held));
        // the exclusive mode does (a mode the display cannot show): applied, held unsaved until kept,
        // reverted on request
        CHECK(row(D, "fullscreen_mode").enabled && value(D, "fullscreen_mode") == "Desktop");
        CHECK(change(D, "fullscreen_mode", 1) == 1 && std::string(stub.fullscreen_mode) == "1920x1080@60");
        CHECK(pc_display_confirm_pending() && pc_display_confirm_count() == 1);
        CHECK(pc_display_confirm_held("fullscreen_mode", held, sizeof held) && std::string(held) == "desktop");
        pc_display_confirm_revert();
        CHECK(!pc_display_confirm_pending() && std::string(stub.fullscreen_mode) == "desktop"
            && value(D, "fullscreen_mode") == "Desktop");
        CHECK(change(D, "fullscreen_mode", 1) == 1 && change(D, "fullscreen_mode", 1) == 1
            && std::string(stub.fullscreen_mode) == "1280x720@60" && pc_display_confirm_count() == 1
            && pc_display_confirm_held("fullscreen_mode", held, sizeof held) && std::string(held) == "desktop");
        CHECK(change(D, "fullscreen_mode", -1) == 1 && pc_display_confirm_pending());
        CHECK(change(D, "fullscreen_mode", -1) == 1 && std::string(stub.fullscreen_mode) == "desktop"
            && !pc_display_confirm_pending()); // back: let go
        CHECK(change(D, "fullscreen_mode", 1) == 1 && pc_display_confirm_pending());
        int kept_saves = stub.saves;
        pc_display_confirm_keep();
        CHECK(!pc_display_confirm_pending() && std::string(stub.fullscreen_mode) == "1920x1080@60"
            && stub.saves == kept_saves + 1);
        CHECK(!pc_display_confirm_held("fullscreen_mode", held, sizeof held));
        CHECK(change(D, "window_mode", -1) == 1 && stub.window_mode == 1 && !pc_display_confirm_pending());
        CHECK(!row(D, "fullscreen_mode").enabled
            && !std::strcmp(row(D, "fullscreen_mode").reason, "Needs Window: Fullscreen"));
        CHECK(change(D, "window_mode", 1) == 1 && stub.window_mode == 2);
        CHECK(change(D, "brightness", 1) == 1 && stub.brightness == 55 && value(D, "brightness") == "55");
        CHECK(change(A, "master_volume", 1) == 0); // at 100
        CHECK(change(A, "master_volume", -2) == 1 && stub.volume == 90 && value(A, "master_volume") == "90%");
        pc_ui_settings_flush();
    }
}

static void saving()
{
    pc_ui_settings_flush();
    int saves = stub.saves;
    CHECK(!pc_ui_settings_dirty());
    // a change saves after one quiet second
    change(D, "view_aspect", 1);
    CHECK(pc_ui_settings_dirty());
    pc_ui_settings_tick(10.0);
    pc_ui_settings_tick(10.9);
    CHECK(stub.saves == saves);
    change(D, "view_aspect", 1); // another change restarts the second
    pc_ui_settings_tick(10.95);
    pc_ui_settings_tick(11.5);
    CHECK(stub.saves == saves);
    pc_ui_settings_tick(11.95);
    CHECK(stub.saves == saves + 1 && !pc_ui_settings_dirty());
    pc_ui_settings_tick(20.0);
    CHECK(stub.saves == saves + 1); // nothing more to save
    // flush (leaving the page) saves at once, once
    change(I, "ui_menus", 1);
    CHECK(pc_ui_menus == 1 && value(I, "ui_menus") == "Modern");
    CHECK(pc_ui_settings_dirty());
    pc_ui_settings_flush();
    CHECK(stub.saves == saves + 2);
    pc_ui_settings_flush();
    CHECK(stub.saves == saves + 2);
    change(I, "ui_menus", 1);
    CHECK(pc_ui_menus == 0);
    pc_ui_settings_flush();
    CHECK(stub.saves == saves + 3);
    // no change, nothing to save
    CHECK(change(D, "renderer", 1) == 0 && !pc_ui_settings_dirty());
    // actions that only act (Reset camera) do not save
    CHECK(pc_ui_settings_activate(C, find(C, "reset_camera")) == 1 && !pc_ui_settings_dirty());
}

static void game_options()
{
    if (!game)
        return;
    int saves = stub.saves;
    pc_ui_setting_row map = row(P, "map");
    CHECK(map.kind == PC_UI_SET_CHOICE && map.count == 3 && std::string(map.value) == "Frame" && map.game_option);
    CHECK(change(P, "map", 1) == 1 && stub.game[PC_GAME_OPT_MAP] == 1 && value(P, "map") == "Simple");
    CHECK(change(P, "map", 2) == 1 && value(P, "map") == "Off");
    CHECK(change(P, "map", 1) == 1 && value(P, "map") == "Frame"); // wraps
    CHECK(!pc_ui_settings_dirty()); // saved with the game, not settings.cfg
    CHECK(value(A, "sound") == "Stereo" && change(A, "sound", 1) == 1 && stub.game[PC_GAME_OPT_SOUND] == 1);
    CHECK(value(P, "ability_timing") == "On" && change(P, "ability_timing", 1) == 1 && value(P, "ability_timing") == "Off");
    // vibration: greyed
    pc_ui_setting_row v = row(C, "vibration");
    CHECK(!v.enabled && !std::strcmp(v.reason, "No effect on PC yet") && std::string(v.value) == "On");
    int sets = stub.game_sets;
    CHECK(change(C, "vibration", 1) == 0 && stub.game_sets == sets);
    // puzzle mode greyed while the game locks it
    CHECK(row(P, "puzzle_mode").enabled);
    stub.puzzle_disabled = 1;
    pc_ui_setting_row pz = row(P, "puzzle_mode");
    CHECK(!pz.enabled && std::strstr(pz.reason, "middle of a puzzle"));
    CHECK(change(P, "puzzle_mode", 1) == 0);
    stub.puzzle_disabled = 0;
    CHECK(change(P, "puzzle_mode", 1) == 1 && stub.game[PC_GAME_OPT_PUZZLE_MODE] == 0);
    pc_ui_settings_tick(100);
    pc_ui_settings_tick(102);
    CHECK(stub.saves == saves);
}

static void bindings()
{
    pc_bindings_reset();
    pc_ui_settings_flush();
    int saves = stub.saves;
    // order: Circle first
    pc_ui_setting_row c;
    CHECK(pc_ui_settings_row(B, 0, &c) && !std::strcmp(c.id, "bind_circle") && c.kind == PC_UI_SET_BINDING);
    CHECK(c.button == PC_PROMPT_CIRCLE && !std::strcmp(c.label, "Circle"));
    CHECK(!std::strcmp(c.keys, "Z") && !std::strcmp(c.pad, "East") && !std::strcmp(c.value, "Z / East"));
    CHECK(!std::strcmp(row(B, "bind_start").keys, "Enter"));
    CHECK(!std::strcmp(row(B, "bind_l3").keys, "None") && !std::strcmp(row(B, "bind_l2").pad, "Left trigger"));
    // key already Cross's: swapped
    CHECK(pc_ui_settings_bind(PC_PROMPT_CIRCLE, PC_UI_CAPTURE_KEY, SDLK_X) == PC_PROMPT_CROSS);
    CHECK(pc_bind_keys[PC_PROMPT_CIRCLE][0] == SDLK_X && pc_bind_keys[PC_PROMPT_CROSS][0] == SDLK_Z);
    CHECK(pc_ui_settings_dirty());
    // the swap's note: on the status line for 3 s from the next tick
    CHECK(pc_ui_settings_note() && !std::strcmp(pc_ui_settings_note(), "X moved from Cross to Circle; Cross gets Z"));
    pc_ui_settings_tick(500);
    pc_ui_settings_tick(502.5);
    CHECK(pc_ui_settings_note() != nullptr);
    pc_ui_settings_tick(503.5);
    CHECK(pc_ui_settings_note() == nullptr);
    CHECK(stub.saves == saves + 1 && !pc_ui_settings_dirty()); // (the debounce saved meanwhile)
    saves = stub.saves;
    // a free key: the first key replaced, nobody else changes
    CHECK(pc_ui_settings_bind(PC_PROMPT_CIRCLE, PC_UI_CAPTURE_KEY, SDLK_F5) == -1);
    CHECK(pc_bind_keys[PC_PROMPT_CIRCLE][0] == SDLK_F5 && value(B, "bind_circle") == "F5 / East");
    CHECK(pc_ui_settings_bind(PC_PROMPT_CIRCLE, PC_UI_CAPTURE_KEY, SDLK_F5) == -1); // no change
    // an unnamed key cannot be saved: refused
    CHECK(pc_ui_settings_bind(PC_PROMPT_CIRCLE, PC_UI_CAPTURE_KEY, 0x40000999) == -2);
    CHECK(pc_ui_settings_bind(99, PC_UI_CAPTURE_KEY, SDLK_A) == -2);
    // reserved keys: the editor's, the desktop's, the camera keys while they are on
    for (SDL_Keycode k : {SDLK_ESCAPE, SDLK_F1, SDLK_F2, SDLK_LALT, SDLK_RALT, SDLK_J, SDLK_O})
        CHECK(pc_ui_settings_bind(PC_PROMPT_CIRCLE, PC_UI_CAPTURE_KEY, k) == -2 && pc_ui_settings_key_reserved(k));
    CHECK(!pc_ui_settings_key_reserved(SDLK_LSHIFT) && !pc_ui_settings_key_reserved(SDLK_F5));
    pc_camera_stick_keys = 0;
    CHECK(pc_ui_settings_bind(PC_PROMPT_CIRCLE, PC_UI_CAPTURE_KEY, SDLK_J) == -1);
    pc_camera_stick_keys = 1;
    // a swap never leaves a button with the same key twice: Cross has M and Circle's first key J
    pc_binding_setting("bind_key_cross", "m,j");
    CHECK(pc_ui_settings_bind(PC_PROMPT_CIRCLE, PC_UI_CAPTURE_KEY, SDLK_M) == PC_PROMPT_CROSS);
    CHECK(pc_bind_keys[PC_PROMPT_CROSS][0] == SDLK_J && pc_bind_keys[PC_PROMPT_CROSS][1] == 0);
    CHECK(pc_bind_keys[PC_PROMPT_CIRCLE][0] == SDLK_M);
    // gamepad: south is Cross's, swapped
    CHECK(pc_ui_settings_bind(PC_PROMPT_CIRCLE, PC_UI_CAPTURE_PAD, SDL_GAMEPAD_BUTTON_SOUTH) == PC_PROMPT_CROSS);
    CHECK(pc_bind_pad[PC_PROMPT_CIRCLE] == SDL_GAMEPAD_BUTTON_SOUTH && pc_bind_pad[PC_PROMPT_CROSS] == SDL_GAMEPAD_BUTTON_EAST);
    CHECK(pc_ui_settings_bind(PC_PROMPT_L3, PC_UI_CAPTURE_PAD, PC_PAD_AXIS(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER))
        == PC_PROMPT_R2);
    CHECK(!std::strcmp(row(B, "bind_r2").pad, "Left stick"));
    pc_ui_settings_flush();
    CHECK(stub.saves == saves + 1);
    // reset defaults (an action that saves)
    pc_ui_setting_row reset = row(B, "bind_reset");
    CHECK(reset.kind == PC_UI_SET_ACTION && reset.enabled);
    CHECK(pc_ui_settings_activate(B, find(B, "bind_reset")) == 1);
    CHECK(pc_bind_keys[PC_PROMPT_CIRCLE][0] == SDLK_Z && pc_bind_pad[PC_PROMPT_CROSS] == SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(pc_ui_settings_dirty());
    pc_ui_settings_flush();
    // Travel: a key added, then Unbind Travel takes it off its key and its pad element
    CHECK(pc_ui_settings_bind(PC_BIND_TRAVEL, PC_UI_CAPTURE_KEY, SDLK_T) == -1 && pc_bind_keys[PC_BIND_TRAVEL][0] == SDLK_T);
    CHECK(pc_bind_pad[PC_BIND_TRAVEL] == SDL_GAMEPAD_BUTTON_BACK && row(B, "bind_travel_clear").enabled);
    CHECK(pc_ui_settings_activate(B, find(B, "bind_travel_clear")) == 1 && pc_ui_settings_dirty());
    CHECK(!pc_bind_keys[PC_BIND_TRAVEL][0] && !pc_bind_keys[PC_BIND_TRAVEL][1] && pc_bind_pad[PC_BIND_TRAVEL] == PC_PAD_NONE);
    CHECK(!row(B, "bind_travel_clear").enabled); // nothing left to unbind
    CHECK(pc_bind_keys[PC_PROMPT_SELECT][0] && pc_bind_pad[PC_PROMPT_SELECT] == SDL_GAMEPAD_BUTTON_BACK); // Select kept
    pc_bindings_reset();
    pc_ui_settings_flush();
    if (!game) {
        // capture: Circle on a binding row starts one; what arrives binds that button
        CHECK(pc_ui_settings_activate(B, find(B, "bind_square")) == 1 && stub.captures == 1);
        CHECK(pc_ui_settings_capture_button() == PC_PROMPT_SQUARE);
        CHECK(pc_ui_settings_capture_done(PC_UI_CAPTURE_KEY, SDLK_D) == -1);
        CHECK(pc_bind_keys[PC_PROMPT_SQUARE][0] == SDLK_D && pc_ui_settings_capture_button() == -1);
        pc_ui_settings_activate(B, find(B, "bind_square"));
        // a reserved key is refused with a reason; the capture goes on
        CHECK(!pc_ui_settings_capture_note());
        CHECK(pc_ui_settings_capture_refuse(PC_UI_CAPTURE_KEY, SDLK_F1) == 1);
        CHECK(pc_ui_settings_capture_note() && std::strstr(pc_ui_settings_capture_note(), "F1"));
        CHECK(pc_ui_settings_capture_refuse(PC_UI_CAPTURE_KEY, SDLK_D) == 0);
        CHECK(pc_ui_settings_capture_button() == PC_PROMPT_SQUARE);
        CHECK(pc_ui_settings_capture_done(-1, 0) == -1 && pc_ui_settings_capture_button() == -1); // cancelled
        CHECK(!pc_ui_settings_capture_note());
        CHECK(pc_ui_settings_capture_done(PC_UI_CAPTURE_KEY, SDLK_D) == -2); // none running
        pc_bindings_reset();
    }
}

static bool rgb_is(int page, int r, int g, int b)
{
    return value(page, "ui_menu_tint_r") == std::to_string(r) && value(page, "ui_menu_tint_g") == std::to_string(g)
        && value(page, "ui_menu_tint_b") == std::to_string(b);
}
static bool swatch_is(const pc_ui_setting_row& r, int red, int green, int blue)
{
    return r.swatch && r.swatch_rgb[0] == red && r.swatch_rgb[1] == green && r.swatch_rgb[2] == blue;
}

// Menu tint: presets set the sliders; a slider makes the tint Custom with the shown colour.
static void tint()
{
    // the first tint is named for the menus in use: the game's own menus (ui_menus 0) show it as no tint at all, the modern ones as Lea Monde
    int menus_was = pc_ui_menus;
    pc_ui_menus = 0;
    CHECK(value(I, "ui_menu_tint") == "Original");
    pc_ui_menus = 1;
    pc_ui_settings_flush();
    CHECK(value(I, "ui_menu_tint") == "Le\xc3\xa1 Monde" && rgb_is(I, 8, 7, 7));
    pc_ui_setting_row t = row(I, "ui_menu_tint");
    CHECK(t.kind == PC_UI_SET_CHOICE && t.count == PC_UI_TINTS && swatch_is(t, 66, 58, 58));
    pc_ui_setting_row red = row(I, "ui_menu_tint_r");
    CHECK(red.kind == PC_UI_SET_SLIDER && red.min == 0 && red.max == 31 && red.step == 1 && !red.swatch);
    CHECK(change(I, "ui_menu_tint", 1) == 1 && pc_ui_menu_tint == PC_UI_TINT_CLASSIC);
    CHECK(value(I, "ui_menu_tint") == "Classic" && rgb_is(I, 4, 8, 25) && pc_ui_settings_dirty());
    CHECK(swatch_is(row(I, "ui_menu_tint"), 33, 66, 206));
    char buf[16384];
    pc_ui_settings_json(I, buf, sizeof buf);
    CHECK(std::strstr(buf, "\"swatch\":\"#2142ce\""));
    // a slider: Custom, from the preset's colour
    CHECK(change(I, "ui_menu_tint_r", 1) == 1 && pc_ui_menu_tint == PC_UI_TINT_CUSTOM);
    CHECK(pc_ui_menu_tint_custom[0] == 5 && pc_ui_menu_tint_custom[1] == 8 && pc_ui_menu_tint_custom[2] == 25);
    CHECK(value(I, "ui_menu_tint") == "Custom" && rgb_is(I, 5, 8, 25));
    // presets around it; Custom comes back with its colour
    CHECK(change(I, "ui_menu_tint", -1) == 1 && pc_ui_menu_tint == PC_UI_TINT_VERDANT && rgb_is(I, 3, 10, 6));
    CHECK(change(I, "ui_menu_tint", 1) == 1 && pc_ui_menu_tint == PC_UI_TINT_CUSTOM && rgb_is(I, 5, 8, 25));
    // the same value: no change, the preset stays
    pc_ui_settings_set(I, find(I, "ui_menu_tint"), PC_UI_TINT_CLASSIC);
    CHECK(pc_ui_settings_set(I, find(I, "ui_menu_tint_b"), 25) == 0 && pc_ui_menu_tint == PC_UI_TINT_CLASSIC);
    // clamped; Custom
    CHECK(pc_ui_settings_set(I, find(I, "ui_menu_tint_b"), 40) == 1 && pc_ui_menu_tint == PC_UI_TINT_CUSTOM);
    CHECK(rgb_is(I, 4, 8, 31) && pc_ui_menu_tint_custom[2] == 31);
    // at the top: no change
    CHECK(change(I, "ui_menu_tint_b", 1) == 0 && pc_ui_menu_tint_custom[2] == 31);
    CHECK(change(I, "ui_menu_tint_g", -1) == 1 && rgb_is(I, 4, 7, 31));
    // the custom colour's swatch
    CHECK(swatch_is(row(I, "ui_menu_tint"), 33, 58, 255));
    // back to the default
    pc_ui_settings_set(I, find(I, "ui_menu_tint"), PC_UI_TINT_LEA_MONDE);
    pc_ui_menu_tint_custom[0] = 8, pc_ui_menu_tint_custom[1] = 7, pc_ui_menu_tint_custom[2] = 7;
    CHECK(value(I, "ui_menu_tint") == "Le\xc3\xa1 Monde");
    pc_ui_settings_flush();
    // the module's names
    CHECK(pc_ui_tint_from_name("crimson") == PC_UI_TINT_CRIMSON && pc_ui_tint_from_name("5") == PC_UI_TINT_CUSTOM);
    CHECK(pc_ui_tint_from_name("blue") == -1 && pc_ui_tint_from_name("6") == -1 && pc_ui_tint_from_name("") == -1);
    CHECK(!std::strcmp(pc_ui_tint_id(PC_UI_TINT_LEA_MONDE), "lea_monde") && pc_ui_tint_id(PC_UI_TINTS) == nullptr);
    pc_ui_menu_tint = 9; // out of range: Leá Monde
    CHECK(pc_ui_tint_current() == PC_UI_TINT_LEA_MONDE);
    pc_ui_menu_tint = 0;
    pc_ui_menus = menus_was;
}

static void json()
{
    char buf[16384];
    int n = pc_ui_settings_json(D, buf, sizeof buf);
    CHECK(n > 0 && n < (int)sizeof buf);
    CHECK(std::strstr(buf, "{\"page\":\"display\",\"title\":\"Display\""));
    CHECK(std::strstr(buf, "\"id\":\"view_aspect\",\"label\":\"Aspect ratio\",\"kind\":\"choice\""));
    CHECK(std::strstr(buf, "\"kind\":\"info\""));
    pc_ui_settings_json(P, buf, sizeof buf);
    CHECK((std::strstr(buf, "\"game\":true") != nullptr) == game);
    pc_ui_settings_json(B, buf, sizeof buf);
    CHECK(std::strstr(buf, "\"id\":\"bind_circle\"") && std::strstr(buf, "\"button\":5"));
    char small[16];
    n = pc_ui_settings_json(G, small, sizeof small);
    CHECK(n == 15 && std::strlen(small) == 15);
}

// ---- the System pages are the page model's (option_pages.h) ----
// A provider's row (lua_api_settings.cpp gives plugins' settings): one slider.
static float speed = 2;
static int fake_find(const char* id) { return !std::strcmp(id, "plugin:me.test/speed") ? 0 : -1; }
static int fake_row(int handle, pc_ui_setting_row* out)
{
    if (handle != 0)
        return 0;
    out->id = "plugin:me.test/speed", out->label = "Speed", out->help = "How fast.";
    out->kind = PC_UI_SET_SLIDER, out->enabled = 1, out->min = 0, out->max = 10, out->step = 1, out->number = speed;
    std::snprintf(out->value, sizeof out->value, "%g", (double)speed);
    return 1;
}
static int fake_choice(int, int, const char**) { return 0; }
static int fake_set(int, double v)
{
    if ((float)v == speed)
        return 0;
    speed = (float)v;
    return 1;
}

static void page_model()
{
    static const pc_ui_settings_provider provider = {fake_find, fake_row, fake_choice, fake_set};
    pc_ui_settings_set_provider(&provider);
    unsigned gen = pc_ui_settings_generation();
    const pc_option_row_def rows[] = {
        {PC_OPT_HEADER, nullptr, "Picture", nullptr, 0, 0},
        {PC_OPT_SETTING, "view_aspect", "Wide", nullptr, 0, 0},
        {PC_OPT_SETTING, "plugin:me.test/speed", nullptr, nullptr, 0, 0},
        {PC_OPT_NOTE, nullptr, "Restart to apply.", nullptr, 0, 0},
        {PC_OPT_ACTION, "settings.save", nullptr, nullptr, 0, 0},
        {PC_OPT_LINK, "rood.options/display", nullptr, nullptr, 0, 0},
        {PC_OPT_SETTING, "skip_intro", nullptr, nullptr, PC_UI_WHERE_CLASSIC, 0}, // not on the modern screen
    };
    pc_option_page_def d = {};
    d.id = "me.test/tweaks", d.title = "Tweaks", d.help = "Mine.", d.group = "plugins";
    d.rows = rows, d.row_count = (int)(sizeof rows / sizeof rows[0]);
    CHECK(pc_option_pages_define("me.test", &d) == PC_OPT_OK);
    CHECK(pc_ui_settings_generation() != gen && pc_ui_settings_pages() == 12);
    int t = pc_ui_settings_page_index("me.test/tweaks");
    CHECK(t == 11 && !std::strcmp(pc_ui_settings_page_id(t), "me.test/tweaks")); // after every core page
    CHECK(!std::strcmp(pc_ui_settings_page_title(t), "Tweaks") && !std::strcmp(pc_ui_settings_page_help(t), "Mine."));
    CHECK(pc_ui_settings_rows(t) == 6);
    pc_ui_setting_row r;
    CHECK(pc_ui_settings_row(t, 0, &r) && r.kind == PC_UI_SET_HEADER && !r.enabled);
    // a catalog setting on another page: the same row, its own label here
    CHECK(pc_ui_settings_row(t, 1, &r) && !std::strcmp(r.id, "view_aspect") && !std::strcmp(r.label, "Wide"));
    pc_view_mode = 0;
    CHECK(pc_ui_settings_change(t, 1, 1) == 1 && pc_view_mode == 1 && value(D, "view_aspect") == "16:9");
    CHECK(pc_ui_settings_change(t, 1, -1) == 1 && pc_view_mode == 0);
    // the provider's row
    CHECK(pc_ui_settings_row(t, 2, &r) && r.kind == PC_UI_SET_SLIDER && !std::strcmp(r.value, "2"));
    CHECK(pc_ui_settings_change(t, 2, 1) == 1 && speed == 3 && pc_ui_settings_set(t, 2, 20) == 1 && speed == 10);
    CHECK(pc_ui_settings_set(t, 2, 10) == 0);
    int i = pc_ui_settings_catalog_index("plugin:me.test/speed");
    CHECK(i >= pc_ui_settings_catalog_count() && pc_ui_settings_catalog_shown(i)
        && pc_ui_settings_catalog_set(i, 4) == 1 && speed == 4);
    CHECK(pc_ui_settings_find("plugin:me.test/speed", nullptr, nullptr) == 1);
    // an action (option_actions.h): Save now, greyed while nothing is unsaved
    pc_ui_settings_flush();
    CHECK(pc_ui_settings_row(t, 4, &r) && r.kind == PC_UI_SET_ACTION && !r.enabled && !std::strcmp(r.label, "Save now"));
    CHECK(pc_ui_settings_activate(t, 4) == 0);
    pc_ui_settings_change(D, find(D, "view_aspect"), 1);
    int saves = stub.saves;
    CHECK(pc_ui_settings_row(t, 4, &r) && r.enabled && pc_ui_settings_activate(t, 4) == 1 && stub.saves == saves + 1);
    pc_ui_settings_change(D, find(D, "view_aspect"), 1);
    pc_ui_settings_flush();
    // a link: the page it opens
    CHECK(pc_ui_settings_row(t, 5, &r) && r.kind == PC_UI_SET_LINK && !std::strcmp(r.value, "Display"));
    CHECK(pc_ui_settings_link(t, 5) == D && pc_ui_settings_link(t, 4) == -1);
    char buf[8192];
    pc_ui_settings_json(t, buf, sizeof buf);
    CHECK(std::strstr(buf, "\"kind\":\"header\"") && std::strstr(buf, "\"kind\":\"link\"")
        && std::strstr(buf, "\"page\":\"display\""));
    // the plugin goes: its page with it
    CHECK(pc_option_pages_remove_source("me.test") == 1 && pc_ui_settings_pages() == 11);
    pc_ui_settings_set_provider(nullptr);
    CHECK(pc_ui_settings_catalog_index("plugin:me.test/speed") == -1);
}

int main()
{
    G = pc_ui_settings_page_index("graphics"), D = pc_ui_settings_page_index("display");
    A = pc_ui_settings_page_index("audio"), I = pc_ui_settings_page_index("interface");
    C = pc_ui_settings_page_index("controls"), B = pc_ui_settings_page_index("bindings");
    P = pc_ui_settings_page_index("gameplay");
    pages();
    values();
    lighting_and_aa();
    greyed();
    saving();
    game_options();
    bindings();
    tint();
    json();
    page_model();
    if (failures) {
        std::printf("ui_settings_probe: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("ui_settings_probe%s: ok\n", game ? "" : " (hooks)");
    return 0;
}

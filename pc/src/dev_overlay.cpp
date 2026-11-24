#include <algorithm>
// Developer overlay: Dear ImGui over the OpenGL presentation (F1 toggles).
//
// Input comes from SDL through Dear ImGui's upstream SDL3 platform backend
// (imgui_impl_sdl3) and drawing goes through the upstream OpenGL3 backend.
// Panels: graphics settings (internal resolution, presentation filter,
// aspect), live game state, and run control (pause, frame step). Settings
// persist in pc/build/boot/imgui.ini.
extern "C" double pc_window_ui_present_delta(void) __attribute__((weak));
extern "C" double pc_window_ui_field_delta(void) __attribute__((weak));
#include <SDL3/SDL.h>
#include "game_clock.h" /* game time: pc_clock_seconds */
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "view.h"
#include "frame_cost.h"
#include "emissive.h"
#include "imgui.h"
#include "imgui_internal.h" /* ClearActiveID (RPC editor_input) */
#include "dev_state.h"
#include "render.h"
#include "room_editor.h"
#include "gameplay_walls.h"
#include "occlusion.h"
#include "actor_rim.h"
#include "see_player.h"
#include "range_disk.h"
#include "hud_figure.h"
#include "ui/option_peek.h"
#include "editor_overlays.h"
#include "lighting_quality.h"
#include "editor_undo.h"
#include "editor_details.h"
#include "editor_handles.h"
#include "editor_fit_window.h"
#include "editor_library.h"
#include "editor_colour.h"
#include "editor_inspect.h"
#include "editor_scene.h"
#include "editor_shell.h"    /* docking, the Game panel, the command palette */
#include "editor_commands.h" /* the command registry (the palette, RPC editor_command) */
#include "environment_internal.h"
#include "particles.h"
#include "particles_internal.h"
#include "editor_selection.h"
#include "camera_stick.h"
#include <cfloat>
#include <string>
#include "fast_travel.h"
#include "save_safe.h"
#include "quit_options.h"
#include "host_thread.h" /* SDL window calls on the window thread, injected events in its queue (T1 W1) */
#include "ui/ui_shell.h"
#include "ui/map_frame.h"
#include "ui/data_frame.h"
#include "ui/ui_workshop.h"
#include "backends/imgui_impl_opengl3.h"
#include "backends/imgui_impl_sdl3.h"
#include "ImGuizmo.h"
#include "cutscene_internal.h" /* the Cutscene window, the instant replay key */
extern "C" int pc_studio_wants_mouse(void); /* studio.cpp: a click in the studio picks a texel */
#include "ui/ui_setup.h" /* the first-run setup takes the keyboard and the pointer */
extern "C" int pc_studio_app_active(void); /* studio.cpp: rood-studio's own screen takes the keyboard and the pointer */
extern "C" int pc_keyboard_replay(SDL_Keycode key); /* boot_controller.c */
#ifdef ROOD_VULKAN
#include "vk_hooks.h" /* ROOD_RENDERER=vulkan: drawn by vk_overlay.cpp */
#include "shader_reload.h" /* the Graphics tab's Shader hot reload, the error banner */
#endif

extern "C" {
extern int pc_hw_active, pc_hw_scale;
extern void pc_hw_target_size(int* w, int* h); /* gpu_hw.c */
int pc_hw_set_scale(int scale);
extern int pc_hw_scale_setting;
extern int pc_hw_scale_auto; /* gpu_hw.c: internal_resolution auto */
extern int pc_gl_filter, pc_gl_aspect, pc_hw_perspective, pc_gl_show_depth;
extern int pc_hw_subpixel, pc_hw_texture_filter, pc_present_rate, pc_present_pacing;
unsigned pc_vsync_count(void);
unsigned pc_battle_frame_count(void);
void pc_rpc_set_paused(int paused);
void pc_rpc_request_step(long vsyncs);
int pc_rpc_is_paused(void);
#include "sound_bank.h"
}

extern "C" void pc_settings_load(void);
extern "C" bool pc_disc_log_reads; /* project_settings.cpp */
extern "C" void pc_lua_frame(double dt);        /* pc/src/lua: plugins' frame handlers (ImGui frame open) */
extern "C" void pc_lua_console_menu_item(void); /* lua_console.cpp */
extern "C" void pc_lua_console_window(void);
extern "C" void pc_lua_dev_menu_items(void); /* lua_dev_tools.cpp: plugins' tool windows */
extern "C" void pc_lua_dev_windows(void);
extern "C" int pc_lua_dev_keys(void);
extern "C" int pc_lua_dev_replaced(const char* name);
extern "C" void pc_fast_travel_prompt_draw(void); /* fast_travel_prompt.cpp */
extern "C" void pc_weapon_slots_text_draw(void); /* hud/hud_draw.cpp: the weapon slots' labels in the labels style */
extern "C" void pc_hud_frame(void);               /* lua_api_hud.cpp: claimed HUD elements */
extern "C" void pc_hud_panels(float dt, int view_w, int view_h); /* lua_api_hud.cpp: plugins' panels (rood.draw.panel) */
extern "C" void pc_savestate_notice_hud(void);  /* savestate_notice.cpp: the save state slots' notice */
extern "C" void pc_savestate_notice_draw(void);
extern "C" void pc_fast_travel_prompt_hud(void);  /* fast_travel_prompt.cpp: the prompt as a HUD element */
extern "C" int pc_editor_active(void);
extern "C" void pc_editor_toggle(void);
extern "C" int pc_editor_flying(void);
extern "C" int pc_cutscene_camera_flying(void);
extern "C" void pc_cutscene_camera_input(void);
extern "C" void pc_editor_input(void);
extern "C" void pc_editor_panel(void);
extern "C" void pc_editor_grid(void);

static bool active, visible;
static void register_commands(); /* the command registry: File/Edit/View/Window items, tools, shortcuts */
static bool show_help; /* Help > Keyboard shortcuts */
static int outliner_tab_request = -1; /* Window menu / toolbar: 0 Outliner, 1 the Library */
static bool place_tab_shown;
/* The Details tabs: the selection's Details first (it follows the
 * selection), then the room-wide settings on their own tabs (RPC editor_ui
 * {details}: by name). */
enum DetailsTab {
    TAB_DETAILS,
    TAB_LIGHTING,
    TAB_INSPECTOR,
    TAB_ATMOSPHERE,
    TAB_POST,
    TAB_GRAPHICS,
    TAB_EMISSIVE,
    TAB_MATERIAL,
    TAB_DIAGNOSTICS,
    TAB_COUNT
};
static const char* const details_tabs[TAB_COUNT] = { "details", "lighting", "inspector", "atmosphere", "post", "graphics",
    "emissive", "material", "diagnostics" };
static int details_tab_request = -1;
static int details_tab_shown = TAB_DETAILS;
extern "C" int pc_lights_place_cancel(void);
extern "C" void pc_lights_place_menu(void);
extern "C" void pc_lights_editor_windows(void);
extern "C" bool* pc_lights_fixture_mode(void);
extern "C" int pc_lights_light_fixture(float x, float y);
extern "C" void pc_lights_light_all_fixtures(void);
extern "C" int pc_lights_delete_selection(void);
extern "C" int* pc_lights_gizmo_operation(void);
extern "C" int pc_lights_has_selection(void);
extern "C" void pc_window_release_keys(void) __attribute__((weak));
static bool focus_search_request; /* RPC editor_input {focus "search"}: the Outliner's search field */
static bool clear_focus_request; /* RPC editor_input {focus "none"} */
static double last_time;
static float ui_scale = 1.0f, applied_scale = 0.0f;
static ImGuiStyle base_style;
static SDL_Window* overlay_window;
/* Relative mouse mode while the editor's free camera flies: the pointer is
 * hidden and held, and its motion collects here (window pixels). */
static bool relative;
static float look_dx, look_dy, held_x, held_y;

/* Overlay scale for high-DPI screens: ROOD_UI_SCALE, else the desktop's
 * content scale as SDL reports it (Xft.dpi or GDK_SCALE on X11, the output
 * scale on Wayland); 1.0 is 96 DPI. Fonts rasterize at the scaled size, so
 * text stays sharp. */
static float detect_scale(SDL_Window* window)
{
    const char* env = getenv("ROOD_UI_SCALE");
    if (env && atof(env) > 0)
        return (float)atof(env);
    (void)window;
    pc_window_state st;
    pc_host_window_state(&st);
    float scale = st.content_scale;
    if (scale <= 0)
        scale = 1.0f;
    return scale < 1.0f ? 1.0f : scale > 4.0f ? 4.0f : scale;
}
static void apply_scale()
{
    if (ui_scale == applied_scale)
        return;
    ImGuiStyle& style = ImGui::GetStyle();
    style = base_style;
    style.ScaleAllSizes(ui_scale);
    style.FontScaleMain = ui_scale;
    applied_scale = ui_scale;
}

/* Dear ImGui's SDL3 platform backend makes SDL video calls (cursors, mouse capture, IME, the clipboard): its init and shutdown run
 * on the window thread (host_thread.c), and its per-frame step (ImGui_ImplSDL3_NewFrame) is replaced by platform_frame below,
 * which reads the window thread's snapshot and posts what changes. Its event handling (ImGui_ImplSDL3_ProcessEvent) makes no
 * SDL call for one viewport and stays on the game's thread. */
struct platform_init_call {
    SDL_Window* window;
    SDL_GLContext context;
    bool ok;
};
static void platform_init_now(void* arg)
{
    auto* c = (platform_init_call*)arg;
    c->ok = c->context ? ImGui_ImplSDL3_InitForOpenGL(c->window, c->context) : ImGui_ImplSDL3_InitForVulkan(c->window);
}
struct ime_call {
    SDL_Window* window;
    bool want, visible;
    SDL_Rect area;
    int cursor;
};
static SDL_Window* ime_window; /* (the window thread's) the text input the IME placement started, as the backend kept it */
static void ime_now(void* arg)
{
    auto* c = (ime_call*)arg;
    if (!c->want && ime_window) {
        SDL_StopTextInput(ime_window);
        ime_window = nullptr;
    }
    if (!c->want || !c->window)
        return;
    if (c->visible) {
        SDL_SetTextInputArea(c->window, &c->area, c->cursor);
        ime_window = c->window;
    }
    if (!SDL_TextInputActive(c->window))
        SDL_StartTextInput(c->window);
}
static void platform_set_ime(ImGuiContext*, ImGuiViewport*, ImGuiPlatformImeData* data)
{
    static ime_call last;
    ime_call c = { overlay_window, data->WantVisible || data->WantTextInput, data->WantVisible,
        { (int)data->InputPos.x, (int)data->InputPos.y, 1, (int)data->InputLineHeight }, 0 };
    if (c.want == last.want && c.visible == last.visible && !memcmp(&c.area, &last.area, sizeof c.area))
        return;
    last = c;
    pc_host_window_post(ime_now, &c, sizeof c);
}
static const char* platform_get_clipboard(ImGuiContext*)
{
    static std::string text;
    size_t n = pc_host_clipboard(nullptr, 0);
    text.assign(n + 1, '\0');
    pc_host_clipboard(&text[0], n + 1);
    text.resize(n);
    return text.c_str();
}
static void platform_set_clipboard(ImGuiContext*, const char* text) { pc_host_clipboard_set(text); }
static void open_url_now(void* url) { SDL_OpenURL((const char*)url); }
static bool platform_open(ImGuiContext*, const char* url)
{
    pc_host_window_post(open_url_now, url, strlen(url) + 1);
    return true;
}
static bool platform_init(SDL_Window* window, SDL_GLContext context)
{
    platform_init_call c = { window, context, false };
    pc_host_window_call(platform_init_now, &c);
    if (!c.ok)
        return false;
    ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
    pio.Platform_SetImeDataFn = platform_set_ime;
    pio.Platform_GetClipboardTextFn = platform_get_clipboard;
    pio.Platform_SetClipboardTextFn = platform_set_clipboard;
    pio.Platform_OpenInShellFn = platform_open;
    return true;
}
/* The mouse captured while a button is held (Windows) or dragged (X11), as the backend did; SDL captures nowhere else. */
static void capture_now(void* on) { SDL_CaptureMouse(*(bool*)on); }
static void warp_now(void* xy) { SDL_WarpMouseInWindow(overlay_window, ((float*)xy)[0], ((float*)xy)[1]); }
static unsigned overlay_window_id()
{
    pc_window_state st;
    pc_host_window_state(&st);
    return st.window_id;
}
extern "C" void pc_window_cursor_want(int system_cursor); /* boot_window.c: -1 none */
static void platform_frame()
{
    ImGuiIO& io = ImGui::GetIO();
    pc_window_state st;
    pc_host_window_state(&st);
    static bool captured;
    const char* driver = st.video_driver ? st.video_driver : "";
    bool capture = false;
    if (!strcmp(driver, "windows"))
        capture = ImGui::IsAnyMouseDown();
    else if (!strcmp(driver, "x11")) /* once a drag has begun (a debugger's break leaves no grab behind a click) */
        for (int b = 0; b < ImGuiMouseButton_COUNT && !capture; b++)
            capture = ImGui::IsMouseDragging(b, 1.0f);
    if (capture != captured) {
        captured = capture;
        pc_host_window_post(capture_now, &capture, sizeof capture);
    }
    if (io.WantSetMousePos && st.keyboard_focus) {
        float xy[2] = { io.MousePos.x, io.MousePos.y };
        pc_host_window_post(warp_now, xy, sizeof xy);
    }
    if (io.ConfigFlags & ImGuiConfigFlags_NoMouseCursorChange)
        return;
    static const SDL_SystemCursor shapes[ImGuiMouseCursor_COUNT] = { SDL_SYSTEM_CURSOR_DEFAULT, SDL_SYSTEM_CURSOR_TEXT,
        SDL_SYSTEM_CURSOR_MOVE, SDL_SYSTEM_CURSOR_NS_RESIZE, SDL_SYSTEM_CURSOR_EW_RESIZE, SDL_SYSTEM_CURSOR_NESW_RESIZE,
        SDL_SYSTEM_CURSOR_NWSE_RESIZE, SDL_SYSTEM_CURSOR_POINTER, SDL_SYSTEM_CURSOR_WAIT, SDL_SYSTEM_CURSOR_PROGRESS,
        SDL_SYSTEM_CURSOR_NOT_ALLOWED };
    ImGuiMouseCursor cursor = ImGui::GetMouseCursor();
    pc_window_cursor_want(io.MouseDrawCursor || cursor < 0 || cursor >= ImGuiMouseCursor_COUNT ? -1 : (int)shapes[cursor]);
}
extern "C" void pc_overlay_init(SDL_Window* window, SDL_GLContext context)
{
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    /* $ROOD_IMGUI_INI: the tests' own (pc/tests/run.py), so a run neither reads
     * nor rewrites the player's window layout. */
    const char* ini = getenv("ROOD_IMGUI_INI");
    io.IniFilename = ini && *ini ? ini : "pc/build/boot/imgui.ini";
    /* Numbers are typed as in Unreal: a click (without dragging) on a
     * drag field edits it as text, a drag scrubs; sliders take a
     * double-click (or Ctrl+click). Enter commits, Escape cancels, Tab
     * moves to the next field. */
    io.ConfigDragClickToInputText = true;
    ImGui::StyleColorsDark();
    ImGui::GetStyle().Alpha = 0.95f;
    base_style = ImGui::GetStyle();
    ui_scale = detect_scale(window);
    rood_shell::init(); /* docking on, the layout's ini section */
    register_commands();
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        if (!platform_init(window, nullptr) || !pc_vk_overlay_init()) {
            fprintf(stderr, "[overlay] SDL3/Vulkan backends unavailable\n");
            ImGui::DestroyContext();
            return;
        }
    } else
#endif
    if (!platform_init(window, context) || !ImGui_ImplOpenGL3_Init("#version 330 core")) {
        fprintf(stderr, "[overlay] SDL3/OpenGL3 backends unavailable\n");
        ImGui::DestroyContext();
        return;
    }
    /* Gamepads play the game; the overlay never opens them. */
    ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, nullptr, 0);
    overlay_window = window;
    active = true;
    pc_settings_load();
    fprintf(stderr, "[overlay] Dear ImGui %s ready (scale %.2f); F1 toggles the developer overlay\n",
        IMGUI_VERSION, ui_scale);
}

/* Before an engine reload (engine_reload.c): Dear ImGui's backends and
 * context go while the renderer they draw with is still up. What the
 * overlay showed (F1, the editor) is returned for the next library. */
static void set_visible(bool show);
extern "C" void pc_vk_overlay_shutdown(void) __attribute__((weak));
extern "C" void pc_ui_draw_shutdown(void); // ui_draw.cpp
extern "C" void pc_overlay_shutdown(int* was_visible, int* editor)
{
    *was_visible = active && visible;
    *editor = active && pc_editor_active();
    if (!active)
        return;
    pc_ui_draw_shutdown(); // (the modern menus' own draw list: freed with the context it was made against)
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        if (pc_vk_overlay_shutdown)
            pc_vk_overlay_shutdown();
    } else
#endif
        ImGui_ImplOpenGL3_Shutdown();
    pc_host_window_call([](void*) { ImGui_ImplSDL3_Shutdown(); }, nullptr); /* (its cursors are the window thread's) */
    ImGui::DestroyContext();
    active = visible = relative = false;
    overlay_window = nullptr;
}
/* After a reload: show what the old library showed. */
extern "C" void pc_overlay_restore(int was_visible, int editor)
{
    if (!active)
        return;
    if (was_visible && !visible)
        set_visible(true);
    if (editor && !pc_editor_active())
        pc_editor_toggle();
}
extern "C" int pc_overlay_visible(void) { return active && visible; }
extern "C" int pc_watch_files_setting; /* project_settings.cpp: watch_files */
extern "C" int pc_watch_files(void)
{
    /* (ROOD_WATCH_FILES stands in for the setting; with 0 the tools still watch while they are open) */
    static const int asked = [] {
        const char* v = getenv("ROOD_WATCH_FILES");
        return v && *v ? atoi(v) != 0 : -1;
    }();
    return (asked >= 0 ? asked : pc_watch_files_setting) || (active && visible) || pc_editor_active() || pc_studio_app_active();
}
/* Dear ImGui is up and draws each frame (the modern menus draw through it:
 * pc/src/ui/menu_bridge.c keeps the original menus when it is not). */
extern "C" int pc_overlay_active(void) { return active; }

/* The free camera's mouse motion since the last call, while it holds the
 * mouse in relative mode; otherwise *dx, *dy are left alone and 0 returned. */
extern "C" int pc_overlay_look_delta(float* dx, float* dy)
{
    if (!relative)
        return 0;
    *dx = look_dx, *dy = look_dy;
    look_dx = look_dy = 0;
    return 1;
}

static void set_visible(bool show)
{
    visible = show;
    if (visible) {
        if (pc_window_release_keys) /* the editor takes the keys' releases now */
            pc_window_release_keys();
        return;
    }
    /* A drag the editor's frames would have ended on release ends now: its
     * value stays and its undo step closes (editor_details.cpp, editor_handles.cpp). */
    rood_details::ladder_finish();
    rood_handles::finish();
    /* Tools armed for the next click in the view disarm (the first click after reopening only selects). */
    rood_fit::cancel();
    pc_lights_place_cancel(); /* a Library drag (or a placing ghost) */
    /* Keys and buttons held when the editor closes never see their release. */
    ImGuiIO& io = ImGui::GetIO();
    io.ClearInputKeys();
    io.ClearInputMouse();
}

/* RPC editor_ui {help}: the Keyboard shortcuts window (1 open, 0 closed, -1 reads). */
extern "C" int pc_overlay_set_help(int show)
{
    if (show >= 0)
        show_help = show != 0;
    return show_help;
}
/* RPC editor_ui {tab}: 0 the Outliner, 1 the Library (-1 reads; returns 1
 * when the Library's tab shows). */
extern "C" int pc_overlay_set_tab(int tab)
{
    if (tab >= 0)
        outliner_tab_request = tab;
    return tab >= 0 ? tab == 1 : place_tab_shown;
}
/* RPC editor_ui {details}: select a Details tab by name; returns 0 for none. */
extern "C" int pc_overlay_set_details_tab(const char* name)
{
    for (int i = 0; i < TAB_COUNT; i++)
        if (!strcmp(name, details_tabs[i]))
            return details_tab_request = i, 1;
    return 0;
}
/* RPC editor_ui: the Details tab shown in the last frame. */
extern "C" const char* pc_overlay_details_tab(void) { return details_tabs[details_tab_shown]; }
/* RPC editor_ui: open (1) or close (0) the editor; -1 only reads. */
extern "C" int pc_overlay_set_visible(int show)
{
    if (!active)
        return 0;
    if (show >= 0 && (show != 0) != visible)
        set_visible(show != 0);
    return visible;
}

/* RPC editor_input: keys (a JSON list of names: "delete", "backspace",
 * "escape", "enter", "tab", "f2", a letter or digit) pressed and released
 * through SDL's event queue, so they take the same path as the keyboard
 * (pc_overlay_event, Dear ImGui, the shortcuts); text typed (text input
 * events); focus "search" (the Outliner's search field) or "none"; hold:
 * modifiers ("ctrl", "shift", "alt") pressed and kept down across requests
 * until one with release. Replies with what the editor saw last frame. */
extern "C" int pc_overlay_input(const char* keys, const char* text, int ctrl, int shift, const char* focus, const char* hold,
    int release, char* out, int size)
{
    if (!active || !overlay_window) {
        snprintf(out, size, "the overlay is not running");
        return -1;
    }
    if (focus && !strcmp(focus, "search"))
        focus_search_request = true, outliner_tab_request = 0;
    else if (focus && !strcmp(focus, "none"))
        clear_focus_request = true;
    /* hold: modifiers kept down across requests (a handle dragged with Ctrl,
     * Shift or Alt) until a request with release. */
    static SDL_Keymod held;
    static const struct {
        const char* name;
        SDL_Keycode key;
        SDL_Keymod mod;
    } modifiers[] = { { "ctrl", SDLK_LCTRL, SDL_KMOD_LCTRL }, { "shift", SDLK_LSHIFT, SDL_KMOD_LSHIFT },
        { "alt", SDLK_LALT, SDL_KMOD_LALT } };
    auto push_modifier = [](SDL_Keycode key, bool down, SDL_Keymod mods) {
        SDL_Event e;
        memset(&e, 0, sizeof e);
        e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        e.key.windowID = overlay_window_id();
        e.key.key = key;
        e.key.scancode = (SDL_Scancode)pc_host_scancode((int)key);
        e.key.mod = mods;
        e.key.down = down;
        pc_host_events_inject(&e);
    };
    if (release)
        for (const auto& m : modifiers)
            if (held & m.mod) {
                held = (SDL_Keymod)(held & ~m.mod);
                push_modifier(m.key, false, held);
            }
    for (const char* p = hold ? strchr(hold, '"') : nullptr; p; p = strchr(p, '"')) {
        const char* end = strchr(p + 1, '"');
        if (!end)
            break;
        char name[16];
        snprintf(name, sizeof name, "%.*s", (int)(end - p - 1), p + 1);
        p = end + 1;
        bool known = false;
        for (const auto& m : modifiers)
            if (!strcmp(name, m.name)) {
                known = true;
                held = (SDL_Keymod)(held | m.mod);
                push_modifier(m.key, true, held);
            }
        if (!known) {
            snprintf(out, size, "unknown modifier %s (ctrl, shift, alt)", name);
            return -1;
        }
    }
    SDL_Keymod mod = (SDL_Keymod)((ctrl ? SDL_KMOD_LCTRL : 0) | (shift ? SDL_KMOD_LSHIFT : 0) | held);
    for (const char* p = keys ? strchr(keys, '"') : nullptr; p; p = strchr(p, '"')) {
        const char* end = strchr(p + 1, '"');
        if (!end)
            break;
        char name[32];
        snprintf(name, sizeof name, "%.*s", (int)(end - p - 1), p + 1);
        p = end + 1;
        SDL_Keycode key = !strcmp(name, "delete") ? SDLK_DELETE
            : !strcmp(name, "backspace")          ? SDLK_BACKSPACE
            : !strcmp(name, "escape")             ? SDLK_ESCAPE
            : !strcmp(name, "enter")              ? SDLK_RETURN
            : !strcmp(name, "tab")                ? SDLK_TAB
            : !strcmp(name, "f2")                 ? SDLK_F2
            : strlen(name) == 1 && ((name[0] >= 'a' && name[0] <= 'z') || (name[0] >= '0' && name[0] <= '9'))
            ? (SDL_Keycode)name[0]
            : SDLK_UNKNOWN;
        if (key == SDLK_UNKNOWN) {
            snprintf(out, size, "unknown key %s", name);
            return -1;
        }
        for (int down = 1; down >= 0; down--) {
            SDL_Event e;
            memset(&e, 0, sizeof e);
            e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            e.key.windowID = overlay_window_id();
            e.key.key = key;
            e.key.scancode = (SDL_Scancode)pc_host_scancode((int)key);
            e.key.mod = mod;
            e.key.down = down != 0;
            pc_host_events_inject(&e);
        }
    }
    if (text && *text) {
        static char held[128]; /* the event points at it until it is read */
        snprintf(held, sizeof held, "%s", text);
        SDL_Event e;
        memset(&e, 0, sizeof e);
        e.type = SDL_EVENT_TEXT_INPUT;
        e.text.windowID = overlay_window_id();
        e.text.text = held;
        pc_host_events_inject(&e);
    }
    ImGuiIO& io = ImGui::GetIO();
    char held_names[48] = "";
    for (const auto& m : modifiers)
        if (held & m.mod)
            snprintf(held_names + strlen(held_names), sizeof held_names - strlen(held_names), "%s\"%s\"",
                held_names[0] ? "," : "", m.name);
    snprintf(out, size, "{\"visible\":%s,\"want_text_input\":%s,\"item_active\":%s,\"gizmo\":%d,\"held\":[%s]}",
        visible ? "true" : "false", io.WantTextInput ? "true" : "false", ImGui::IsAnyItemActive() ? "true" : "false",
        *pc_lights_gizmo_operation(), held_names);
    return 0;
}

/* The modern menus' name field (Items > Workshop: a weapon's name) takes the
 * keyboard while it shows and the editor is closed (ui/ui_workshop.h). */
static bool shell_typing() { return !visible && (pc_ui_workshop_typing() || pc_setup_typing()); }
static bool shell_text_on; /* text input started for it */
/* Typing is armed once no key is held after the field opened: the press that
 * opened it (a key bound to Circle, Enter) neither types nor, held, repeats
 * into the field (an auto-repeated Enter would be Done at once). */
static bool shell_text_armed;
/* SDL's window calls run on the window thread (host_thread.c). */
static void text_input_start(void* w) { SDL_StartTextInput(*(SDL_Window**)w); }
static void text_input_stop(void* w) { SDL_StopTextInput(*(SDL_Window**)w); }
static void shell_text_input()
{
    bool want = shell_typing();
    if (want != shell_text_on && overlay_window) {
        if (want)
            pc_host_window_post(text_input_start, &overlay_window, sizeof overlay_window);
        else if (!visible) /* the editor manages it while it shows */
            pc_host_window_post(text_input_stop, &overlay_window, sizeof overlay_window);
        shell_text_on = want;
        shell_text_armed = false;
    }
    if (shell_text_on && !shell_text_armed) {
        pc_window_state st;
        pc_host_window_state(&st);
        bool held = st.keys_held;
        shell_text_armed = !held;
    }
}

// Returns 1 when the event belongs to the overlay (game input should ignore it).
extern "C" int pc_overlay_event(const SDL_Event* event)
{
    if (!active)
        return 0;
    ImGuiIO& io = ImGui::GetIO();
    /* Mouse positions in window pixels, as the presenter and editor use. */
    SDL_Event scaled = *event;
    pc_window_state st;
    pc_host_window_state(&st);
    float density = st.pixel_density;
    /* The pointer left the window: Dear ImGui's position goes (the backend's frame step did this). */
    if (event->type == SDL_EVENT_WINDOW_MOUSE_LEAVE)
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    if (density > 0 && density != 1) {
        if (scaled.type == SDL_EVENT_MOUSE_MOTION)
            scaled.motion.x *= density, scaled.motion.y *= density;
        if (scaled.type == SDL_EVENT_MOUSE_BUTTON_DOWN || scaled.type == SDL_EVENT_MOUSE_BUTTON_UP)
            scaled.button.x *= density, scaled.button.y *= density;
    }
    switch (event->type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        bool down = event->type == SDL_EVENT_KEY_DOWN;
        SDL_Keycode key = event->key.key;
        if (pc_setup_active()) /* the first-run setup: no editor yet; its path field types */
            return pc_setup_key((int)key, down, event->key.repeat, (event->key.mod & SDL_KMOD_CTRL) != 0, shell_text_armed);
        /* The name field: its editing keys, and no key press reaches the
         * game (the characters come as text input); a release still does,
         * so a button the field's opening press held is let go. F1 still
         * opens the editor. */
        if (shell_typing() && key != SDLK_F1) {
            if (down && shell_text_armed) {
                int k = key == SDLK_BACKSPACE ? PC_UI_WSK_BACKSPACE
                    : key == SDLK_DELETE      ? PC_UI_WSK_DELETE
                    : key == SDLK_LEFT        ? PC_UI_WSK_LEFT
                    : key == SDLK_RIGHT       ? PC_UI_WSK_RIGHT
                    : key == SDLK_HOME        ? PC_UI_WSK_HOME
                    : key == SDLK_END         ? PC_UI_WSK_END
                    : key == SDLK_RETURN || key == SDLK_KP_ENTER ? PC_UI_WSK_ENTER
                    : key == SDLK_ESCAPE      ? PC_UI_WSK_ESCAPE
                                              : -1;
                /* Done and back act on a press, never on its auto-repeat */
                if (event->key.repeat && (k == PC_UI_WSK_ENTER || k == PC_UI_WSK_ESCAPE))
                    k = -1;
                if (k >= 0)
                    pc_ui_workshop_key(k);
            }
            return down;
        }
        /* A field being typed in (a number or a name) takes every key: Escape
         * cancels the edit there instead of closing the editor, and no
         * editor shortcut fires (viewport_keys and the free camera check the
         * same). */
        bool typing = visible && io.WantTextInput;
        /* Escape during a handle drag puts its value back, or stops aiming (editor_handles.cpp). */
        if (key == SDLK_ESCAPE && visible && down && !typing && rood_handles::cancel())
            return 1;
        /* Escape closes the colour popover (editor_colour.cpp). */
        if (key == SDLK_ESCAPE && visible && down && !typing && rood_colour::cancel())
            return 1;
        /* Escape during a value ladder drag cancels it (editor_details.cpp). */
        if (key == SDLK_ESCAPE && visible && down && !typing && rood_details::ladder_cancel())
            return 1;
        /* Escape disarms "fit rect light to window" (editor_fit_window.cpp). */
        if (key == SDLK_ESCAPE && visible && down && !typing && rood_fit::cancel())
            return 1;
        /* Escape during a drag from the Library cancels the drag only. */
        if (key == SDLK_ESCAPE && visible && down && !typing && pc_lights_place_cancel())
            return 1;
        /* An inspected surface or model selected: Escape clears it first (click-to-inspect); the next closes the editor. */
        if (key == SDLK_ESCAPE && visible && down && !typing && !event->key.repeat && rood_inspect::escape_clears())
            return 1;
        /* Escape or F1: open or close the editor.
         * Closing hands the camera back. */
        if (key == SDLK_F1 || (key == SDLK_ESCAPE && !typing && !pc_studio_app_active())) {
            if (down && !event->key.repeat) {
                set_visible(!visible);
                if (!visible && pc_editor_active())
                    pc_editor_toggle();
            }
            /* A release still reaches the fields (Escape that cancelled one
             * was pressed while typing; its release comes after). */
            if (!down && visible)
                ImGui_ImplSDL3_ProcessEvent(event);
            return 1;
        }
        /* The instant replay key (bind_key_replay, F8): freeze and open the Cutscene window (cutscene.cpp). */
        if (!typing && pc_keyboard_replay(key)) {
            if (down && !event->key.repeat) {
                pc_take_hotkey();
                set_visible(true);
            }
            return 1;
        }
        if (key == SDLK_F2 && !typing) { /* free camera; opens the editor */
            if (down && !event->key.repeat) {
                pc_editor_toggle();
                if (pc_editor_active())
                    set_visible(true);
            }
            return 1;
        }
        if (!visible && !cutscene::free_camera_on() && !pc_studio_app_active()) {
            // A key pressed while flying may be released after the camera was returned.
            if (!down)
                ImGui_ImplSDL3_ProcessEvent(event);
            return 0;
        }
        ImGui_ImplSDL3_ProcessEvent(event);
        return 1; /* the editor or cutscene camera owns the keyboard, even with F1 closed */
    }
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_TEXT_EDITING:
        if (!visible && shell_typing()) {
            if (event->type == SDL_EVENT_TEXT_INPUT && shell_text_armed)
                (pc_setup_typing() ? pc_setup_text : pc_ui_workshop_text)(event->text.text);
            return 1;
        }
        if (!visible && !pc_studio_app_active())
            return 0;
        ImGui_ImplSDL3_ProcessEvent(event);
        return 1;
    case SDL_EVENT_MOUSE_MOTION:
        if (relative) {
            look_dx += event->motion.xrel * (density > 0 ? density : 1);
            look_dy += event->motion.yrel * (density > 0 ? density : 1);
            return 1;
        }
        ImGui_ImplSDL3_ProcessEvent(&scaled); /* keep the pointer current for when the editor opens */
        return visible;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
        if (!visible) {
            /* The modern menus (pc/src/ui) take clicks and the wheel while
             * they show (the shell, the Map frame, the Loot screen: as
             * ui_draw.cpp pc_ui_shell_wants_mouse); ui_draw hit-tests them
             * against ImGui's pointer. A release always reaches ImGui: the
             * click that closed the shell must not leave its button held
             * there. */
            if (!cutscene::free_camera_on() && !pc_ui_shell_drawn() && !pc_ui_map_visible()
                && !pc_ui_loot_visible() && !pc_ui_data_visible() && !pc_studio_wants_mouse() && !pc_setup_active()) {
                if (event->type == SDL_EVENT_MOUSE_BUTTON_UP)
                    ImGui_ImplSDL3_ProcessEvent(&scaled);
                return 0;
            }
            ImGui_ImplSDL3_ProcessEvent(&scaled);
            return 1;
        }
        ImGui_ImplSDL3_ProcessEvent(&scaled);
        return 1;
    default:
        /* Window focus, pointer enter/leave and display changes; gamepads
         * are left to the game. */
        if (event->type < SDL_EVENT_JOYSTICK_AXIS_MOTION || event->type >= SDL_EVENT_FINGER_DOWN)
            ImGui_ImplSDL3_ProcessEvent(event);
        return 0;
    }
}

/* Hold the mouse (hidden, relative motion) while the free camera flies, and
 * put the pointer back where the drag began. */
struct grab_call {
    bool want, ok;
    float x, y;
};
static void mouse_grab(void* arg)
{
    grab_call* g = (grab_call*)arg;
    g->ok = SDL_SetWindowRelativeMouseMode(overlay_window, g->want);
    if (!g->want)
        SDL_WarpMouseInWindow(overlay_window, g->x, g->y);
}
static void update_relative_mouse()
{
    bool want = (!pc_editor_photo_camera() && pc_editor_flying()) || pc_cutscene_camera_flying();
    if (want == relative)
        return;
    if (want) {
        pc_window_state st;
        pc_host_window_state(&st);
        held_x = st.mouse_x, held_y = st.mouse_y;
    }
    struct grab_call grab = { want, true, held_x, held_y };
    pc_host_window_call(mouse_grab, &grab); /* (on the window thread) */
    if (!grab.ok && want)
        return; /* unsupported: fall back to absolute motion */
    relative = want;
    look_dx = look_dy = 0;
}

extern "C" void pc_ui_upscale_panel(void);
/* The Option pages' preview readout (option_peek.h), set in the Option page's own row-label typography
 * (hud_draw.cpp). */
extern "C" void pc_option_peek_draw(void);
/* The characters' rim light (actor_rim.c): settings actor_rim_*, RPC actor_rim. */
static void actor_rim_panel()
{
    ImGui::TextWrapped("The game lights a character's edge (the status screen's figure, characters in cutscenes): drawn\n"
                       "inside the body's outline, on the side and at the width the game's offset copy showed, in its colour.");
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("Strength##rim", &pc_actor_rim_strength, 0, 4, "%.2f");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings actor_rim_strength: how much of the game's colour the edge takes (1 its own).");
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("Width##rim", &pc_actor_rim_width, 0, 4, "%.2f");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings actor_rim_width: the band's width as a share of the copy's (its offset on screen).");
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("Softness##rim", &pc_actor_rim_softness, 0, 1, "%.2f");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings actor_rim_softness: the share of the width its inner edge fades over (0 hard).");
}

/* Occlusion in play (occlusion.c): its own header in the Graphics tab. */
static void occlusion_panel()
{
    /* Occlusion in play (occlusion.c): settings keys occlusion, occlusion_*; RPC occlusion. */
    bool circle = pc_gameplay_walls == PC_WALLS_CIRCLE;
    if (ImGui::Checkbox("Fade (Walls: See-through circle)##occl", &circle))
        pc_gameplay_walls = circle ? PC_WALLS_CIRCLE : PC_WALLS_CLASSIC;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings gameplay_walls circle: what stands between the camera and a subject (Ashley; in\n"
                          "battle the target, the action's actors, enemies near him) fades in a soft ellipse around\n"
                          "the subject while it hides it.");
    static const char* modes[] = { "Off", "On" };
    ImGui::SetNextItemWidth(160);
    ImGui::Combo("Silhouettes##occl", &pc_occlusion, modes, 2);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings occlusion: off | silhouette. A subject's hidden pixels in a faint tint.");
    static const char* styles[] = { "Dither", "Soft" };
    ImGui::SetNextItemWidth(160);
    ImGui::Combo("Look##occl", &pc_occlusion_style, styles, 2);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings occlusion_style: dither | soft.\n"
                          "Dither: a share of the pixels left out (a screen door). Soft: real alpha, blended in\n"
                          "the PS1's order: a subject's hidden pixels over the wall (its colour at the fade's\n"
                          "share, its tint at the silhouette's strength, both falling off to the ellipse's rim\n"
                          "over Softness), a prop drawn after a subject over it. Vulkan (OpenGL keeps the dither).");
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("Visibility kept##occl", &pc_occlusion_visibility, 0, 1, "%.2f");
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("Radius (world)##occl", &pc_occlusion_radius, 16, 400, "%.0f");
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("Aspect (h / w)##occl", &pc_occlusion_aspect, 0.5f, 3, "%.2f");
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("Softness##occl", &pc_occlusion_softness, 0.01f, 1, "%.2f");
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("Ease (s)##occl", &pc_occlusion_ease, 0, 1, "%.2f");
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("Hold (s)##occl", &pc_occlusion_hold, 0, 1, "%.2f");
    static const char* dithers[] = { "Bayer 8x8", "Noise" };
    ImGui::SetNextItemWidth(160);
    ImGui::Combo("Dither##occl", &pc_occlusion_dither, dithers, 2);
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("Dither cell (px)##occl", &pc_occlusion_dither_scale, 1, 16, "%.0f");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("occlusion_dither_scale: internal pixels one threshold of the pattern covers.");
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("Dither density##occl", &pc_occlusion_dither_density, 0, 2, "%.2f");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("occlusion_dither_density: the share of pixels a fade leaves out (and a silhouette tints) times this.");
    bool animate = pc_occlusion_dither_animate != 0;
    if (ImGui::Checkbox("Animated dither##occl", &animate))
        pc_occlusion_dither_animate = animate;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("occlusion_dither_animate: the pattern moves every game frame (off: fixed to the screen).");
    ImGui::TextUnformatted("Subjects:");
    static const char* kinds[] = { "Ashley", "Target", "Action", "Enemies near" };
    for (int k = 0; k < 4; k++) {
        bool on = (pc_occlusion_subjects >> k) & 1;
        ImGui::SameLine();
        if (ImGui::Checkbox(kinds[k], &on))
            pc_occlusion_subjects = (pc_occlusion_subjects & ~(1 << k)) | (on ? 1 << k : 0);
    }
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("Enemy range##occl", &pc_occlusion_enemy_range, 0, 2048, "%.0f");
    bool props = pc_occlusion_props != 0, cutscenes = pc_occlusion_cutscenes != 0;
    if (ImGui::Checkbox("Fade props##occl", &props))
        pc_occlusion_props = props;
    ImGui::SameLine();
    if (ImGui::Checkbox("In cutscenes##occl", &cutscenes))
        pc_occlusion_cutscenes = cutscenes;
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("Silhouette Ashley##occl", &pc_occlusion_silhouette_ashley, 0, 1, "%.2f");
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("Silhouette enemies##occl", &pc_occlusion_silhouette_enemy, 0, 1, "%.2f");
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("Silhouette rim##occl", &pc_occlusion_silhouette_rim, 0, 1, "%.2f");
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("Silhouette brightness##occl", &pc_occlusion_silhouette_brightness, 0, 4, "%.2f");
    ImGui::ColorEdit3("Tint Ashley##occl", pc_occlusion_tint_ashley, ImGuiColorEditFlags_NoInputs);
    ImGui::SameLine();
    ImGui::ColorEdit3("Tint enemies##occl", pc_occlusion_tint_enemy, ImGuiColorEditFlags_NoInputs);
    const pc_occlusion_subject* s;
    int n = pc_occlusion_subjects_get(&s);
    for (int i = 0; i < n; i++)
        ImGui::Text("slot %d%s: fade %.2f hidden %.2f rays %d/5", s[i].slot, s[i].enemy ? " (enemy)" : "",
            s[i].fade, s[i].hidden, s[i].rays_blocked);
}

#ifdef ROOD_VULKAN
/* Shader hot reload (shader_reload.cpp): its settings and state, the RPC
 * shaders' actions. */
static void shader_reload_panel()
{
    bool on = pc_shader_reload != 0;
    if (ImGui::Checkbox("Reload shaders when saved", &on))
        pc_shader_reload = on;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
    ImGui::SliderInt("Poll (ms)", &pc_shader_reload_poll_ms, 100, 5000, "%d", ImGuiSliderFlags_AlwaysClamp);
    static char reply[16384]; /* (the actions' replies: the state below says the same) */
    if (ImGui::Button("Reload all"))
        pc_shader_reload_rpc("{\"action\":\"reload\"}", reply, sizeof reply);
    ImGui::SameLine();
    if (ImGui::Button("Back to built-in"))
        pc_shader_reload_rpc("{\"action\":\"reset\"}", reply, sizeof reply);
    char summary[2048], first[512] = "";
    pc_shader_reload_summary(summary, sizeof summary);
    ImGui::TextWrapped("%s", summary);
    int errors = pc_shader_reload_errors(first, sizeof first);
    if (errors)
        ImGui::TextColored(ImVec4(1, 0.45f, 0.4f, 1), "%d error%s (the last good shader stays): %s", errors,
            errors == 1 ? "" : "s", first);
    else
        ImGui::TextDisabled("No errors");
}
/* A shader that failed to compile: its first error over the picture (the
 * game keeps the last good shader), shown with the overlay open or not. */
static void shader_error_banner()
{
    char first[512];
    int errors = pc_shader_reload_errors(first, sizeof first);
    if (!errors)
        return;
    char text[640];
    snprintf(text, sizeof text, "Shader error%s (%d): %s", errors == 1 ? "" : "s", errors, first);
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    ImVec2 size = ImGui::CalcTextSize(text);
    float pad = ImGui::GetFontSize() * 0.4f;
    ImVec2 at(pad, ImGui::GetIO().DisplaySize.y - size.y - 3 * pad);
    draw->AddRectFilled(at, ImVec2(at.x + size.x + 2 * pad, at.y + size.y + 2 * pad), IM_COL32(120, 20, 20, 220), pad);
    draw->AddText(ImVec2(at.x + pad, at.y + pad), IM_COL32(255, 235, 230, 255), text);
}
#endif

static void graphics_panel()
{
    ImGui::SliderFloat("Glowing surfaces", &pc_emissive, 0.0f, 2.0f, pc_emissive <= 0 ? "Off" : "%.2f");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("Emissive texels (window light, magic circles, lava): never darkened, they feed bloom\n"
                          "and, as lights, the ray-traced light. 0: the original picture. Details > Emissive edits them.");
    ImGui::Combo("Dust", &pc_dust, "Off\0Low\0High\0");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("Dust motes (particles: pc/docs/Particles.md) in rooms that have them: Off draws none (the\n"
                          "picture as before), Low dust_low of them, High all. Details > Atmosphere places and tunes them.");
    rood_details::kind_section("particles", "Particle settings"); /* particles_editor.cpp */
    ImGui::SliderFloat("Overlay scale", &ui_scale, 0.75f, 4.0f, "%.2fx");
    if (ImGui::IsItemDeactivatedAfterEdit())
        apply_scale();
    if (pc_hw_active) {
        int scale = pc_hw_scale_setting;
        bool match = pc_hw_scale_auto != 0;
        if (ImGui::SliderInt("Internal resolution", &scale, 1, 8, "%dx"))
            pc_hw_set_scale(scale);
        if (ImGui::Checkbox("Match window", &match)) // settings internal_resolution auto; off: back to the fixed choice (auto keeps it)
            pc_hw_set_scale(match ? 0 : pc_hw_scale_setting);
        int target_w, target_h; /* (from (0, 0) to the far corner of the frames in use) */
        pc_hw_target_size(&target_w, &target_h);
        ImGui::Text("Render target %d x %d (%dx)%s", target_w, target_h, pc_hw_scale,
            pc_hw_scale_auto ? " (match window)" : pc_hw_scale != pc_hw_scale_setting ? " (supersampling)" : "");
    } else {
#ifdef ROOD_VULKAN
        if (pc_vk_on())
            ImGui::TextDisabled("Hardware renderer off (ROOD_SCALE=0)");
        else
#endif
            ImGui::TextDisabled("Hardware rasterizer off (ROOD_SCALE=0 or no OpenGL 3.3)");
    }
    static const char* filters[] = { "Nearest", "Bilinear", "Box (texels under each pixel)" };
    ImGui::Combo("Filter", &pc_gl_filter, filters, 3); /* anti-aliasing: Lighting quality > Display */
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("How the target's colours reach window pixels (lighting stays one texel per pixel);\n"
                          "true supersampling: Lighting quality > Display > Supersampling");
    static const char* aspects[] = { "Native aspect", "Stretch to window", "Integer scale" };
    ImGui::Combo("Aspect", &pc_gl_aspect, aspects, 3);
    static const char* views[] = { "4:3", "16:9", "Auto (window)", "Custom ratio" };
    ImGui::Combo("Picture shape", &pc_view_mode, views, 4);
    if (pc_view_mode == 3) {
        ImGui::SliderFloat("Ratio (w / h)", &pc_view_ratio, 4.0f / 3.0f, 4.0f, "%.3f");
    }
    ImGui::SliderFloat("Narrowest shape", &pc_view_aspect_min, 1.3333f, 2.0f, "%.3f");
    ImGui::SliderFloat("Widest shape", &pc_view_aspect_max, 1.7778f, 4.0f, "%.3f");
    if (pc_view_n())
        ImGui::TextDisabled("Hor+: %.3f wide, the 3D view widens by %d px a side (settings view_aspect, view_aspect_min / max)", pc_view_aspect(), pc_view_margin_now());
    if (pc_hw_active) {
        bool subpixel = pc_hw_subpixel != 0;
        if (ImGui::Checkbox("Sub-pixel precision (no vertex jitter)", &subpixel))
            pc_hw_subpixel = subpixel;
        ImGui::SetNextItemWidth(120);
        ImGui::SliderInt("Images per vsync", &pc_present_rate, 0, 8, pc_present_rate ? "%d" : "match display");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Present in-betweens at fractions of a vsync (2: 120 fps, 4: 240 fps);\n"
                              "the game keeps its own rate");
        ImGui::SetNextItemWidth(120);
        ImGui::Combo("Present pacing", &pc_present_pacing, "Classic\0Display\0");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Classic: the frame loop sleeps to 59.94 Hz deadlines and the in-betweens wait\n"
                              "for fractions of a vsync. Display: the display's refresh paces the presents\n"
                              "(vsync on) and each in-between is placed by the real time it will be shown;\n"
                              "as many as the display's rate fits (images per vsync caps them). The game\n"
                              "steps at its own rate either way");
        bool filtering = pc_hw_texture_filter != 0;
        if (ImGui::Checkbox("Smooth textures (bilinear, 3D only)", &filtering))
            pc_hw_texture_filter = filtering;
        extern int pc_opacity_2d; /* project_settings.cpp */
        bool opacity = pc_opacity_2d != 0;
        if (ImGui::Checkbox("2D at an opacity as primitives", &opacity))
            pc_opacity_2d = opacity;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("A text box's text fading out is drawn as sprites at that opacity. Off: the game's own\n"
                              "frame-buffer read-back and upload (for comparisons; ROOD_OPACITY_2D overrides).");
        {
            extern int pc_menu_fade; /* project_settings.cpp */
            extern float pc_menu_fade_dip;
            static const char* fades[] = { "Original", "Plain" };
            ImGui::SetNextItemWidth(120);
            if (ImGui::Combo("Menu fade", &pc_menu_fade, fades, 2))
                pc_menu_fade = pc_menu_fade != 0;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Original: the game's cross-fade into a menu's picture, blended with the previous\n"
                                  "screen. Plain: the field dims to black, then the menu comes in from black (needs\n"
                                  "2D at an opacity, above). Settings key menu_fade.");
            if (pc_menu_fade) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(120);
                ImGui::SliderFloat("Black at", &pc_menu_fade_dip, 0.05f, 0.95f, "%.2f");
            }
        }
        {
            extern float pc_ui_glide_curve, pc_ui_glide_max;
            extern int pc_native_sphere; /* draw_items.c */
            {
                extern int pc_ui_modern_phases; /* project_settings.cpp */
                ImGui::SetNextItemWidth(120);
                if (ImGui::SliderInt("Modern UI phases", &pc_ui_modern_phases, 0, 8, pc_ui_modern_phases ? "%d" : "auto"))
                    pc_ui_modern_phases = pc_ui_modern_phases == 1 ? 2 : pc_ui_modern_phases; // (0 auto, else 2 to 8)
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Times a game field the modern menus are drawn again between two builds (auto: two for each image\n"
                                      "a vsync can show, at most 8). Settings key ui_modern_phases.");
            }
            {
                bool sphere = pc_native_sphere != 0;
                if (ImGui::Checkbox("Targeting sphere", &sphere))
                    pc_native_sphere = sphere;
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("The battle targeting sphere is a wire object built from the game's state: it turns, opens and follows the camera at the display's rate.\nOff: the game's lines, once per game frame. Settings key native_sphere.");
                ImGui::SetNextItemWidth(120);
                ImGui::Combo("Range disk", &pc_range_disk, "Classic\0Decal\0");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("The filled floor circle of the battle targeting sphere.\nClassic: the game's rows of lines, cut by the collision map's tiles (and the only one on OpenGL).\nDecal: one disk the renderer paints on the scene, clipped only by what is there. Settings key range_disk.");
                if (pc_range_disk) {
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(120);
                    ImGui::ColorEdit3("Disk colour", pc_range_disk_color, ImGuiColorEditFlags_NoInputs);
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(100);
                    ImGui::SliderFloat("Top", &pc_range_disk_top, 0.0f, 1.0f, "%.2f");
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(100);
                    ImGui::SliderFloat("Bottom", &pc_range_disk_bottom, 0.0f, 1.0f, "%.2f");
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("The disk's strength down the picture (added to the scene): the game's is 0 at the top to 0.44 at the bottom. Settings keys range_disk_top, range_disk_bottom.");
                    ImGui::SetNextItemWidth(100);
                    ImGui::SliderFloat("Rim", &pc_range_disk_rim, 0.1f, 8.0f, "%.1f px");
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(100);
                    ImGui::SliderFloat("Above plane", &pc_range_disk_above, 0.0f, 256.0f, "%.0f");
                    ImGui::SliderFloat("Below plane", &pc_range_disk_below, 64.0f, 2048.0f, "%.0f");
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(100);
                    ImGui::SliderFloat("Band fade", &pc_range_disk_soft, 1.0f, 256.0f, "%.0f");
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("Floor up to this far (world units) above the circle's plane still takes the disk, fading out over the fade; the sheet itself passes over anything lower. Settings keys range_disk_above, range_disk_below (the sheet is dropped over a deeper drop), range_disk_soft.");
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(100);
                    ImGui::SliderFloat("Up-facing", &pc_range_disk_up, 0.0f, 0.7f, "%.2f");
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("How far a surface must face up (the y of its normal) to be painted: walls and the sides of characters are not. Settings key range_disk_up.");
                }
                ImGui::SetNextItemWidth(120);
                ImGui::Combo("HUD figure", &pc_hud_figure_mode, "Auto\0Sprite\0Model\0");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Ashley's body-part figure of the battle HUD.\nSprite: the game's five limb sprites. Model: his shaded model, each part tinted by its condition (Vulkan only).\nAuto: the model with the modern menus on. Takes effect at once. Settings key hud_figure.");
                if (pc_hud_figure_mode != PC_FIGURE_SPRITE) {
                    ImGui::SetNextItemWidth(100);
                    ImGui::SliderFloat2("Pose (animation, frame)", pc_hud_figure_pose, 0.0f, 250.0f, "%.0f");
                    ImGui::SetNextItemWidth(100);
                    ImGui::SliderFloat("Turn", &pc_hud_figure_view[0], -180.0f, 180.0f, "%.0f deg");
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(100);
                    ImGui::SliderFloat("Tilt", &pc_hud_figure_view[1], -45.0f, 45.0f, "%.0f deg");
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(100);
                    ImGui::SliderFloat("Size", &pc_hud_figure_view[2], 0.5f, 1.5f, "%.2f");
                    ImGui::SetNextItemWidth(140);
                    ImGui::SliderFloat2("Offset", pc_hud_figure_offset, -16.0f, 16.0f, "%.1f px");
                    ImGui::SetNextItemWidth(140);
                    ImGui::SliderFloat3("Key (az, el, strength)", pc_hud_figure_key, -180.0f, 180.0f, "%.2f");
                    ImGui::SetNextItemWidth(140);
                    ImGui::SliderFloat3("Fill (az, el, strength)", pc_hud_figure_fill, -180.0f, 180.0f, "%.2f");
                    ImGui::ColorEdit3("Fill colour", pc_hud_figure_fill_color, ImGuiColorEditFlags_NoInputs);
                    ImGui::SetNextItemWidth(140);
                    ImGui::SliderFloat2("Rim (strength, sharpness)", pc_hud_figure_rim, 0.0f, 8.0f, "%.2f");
                    ImGui::SetNextItemWidth(100);
                    ImGui::SliderFloat("Ambient", &pc_hud_figure_ambient, 0.0f, 1.0f, "%.2f");
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(100);
                    ImGui::SliderFloat("Wrap", &pc_hud_figure_wrap, 0.0f, 1.0f, "%.2f");
                    ImGui::SetNextItemWidth(100);
                    ImGui::SliderFloat("Saturation", &pc_hud_figure_saturation, 0.0f, 2.0f, "%.2f");
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(100);
                    ImGui::SliderFloat("Brightness", &pc_hud_figure_brightness, 0.2f, 1.5f, "%.2f");
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(100);
                    ImGui::SliderFloat("Soft edge", &pc_hud_figure_edge, 0.0f, 4.0f, "%.1f px");
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(100);
                    ImGui::SliderFloat("Outline", &pc_hud_figure_outline, 0.0f, 4.0f, "%.2f game px");
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("The outline round the figure's silhouette: its width in game pixels (0 off). Settings keys hud_figure_outline, hud_figure_outline_color.");
                    ImGui::SameLine();
                    ImGui::ColorEdit3("Outline colour", pc_hud_figure_outline_color, ImGuiColorEditFlags_NoInputs);
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(100);
                    ImGui::SliderFloat("Hem", &pc_hud_figure_hem, 0.4f, 0.9f, "%.2f");
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("Settings keys hud_figure_pose, _view, _offset, _key, _fill, _fill_color, _rim, _ambient, _wrap, _saturation, _brightness, _edge, _outline, _outline_color, _hem, _bones (the limb each bone moves), _color_critical .. _color_excellent.");
                }
                extern float pc_sky_dome_scale, pc_sky_dome_lift; /* draw_items.c */
                ImGui::SetNextItemWidth(120);
                ImGui::SliderFloat("Sky dome size", &pc_sky_dome_scale, 0.25f, 4.0f, "%.2f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("The gradient sky is a dome the renderer draws about the eye: its size (1: the game's, the horizon where the game puts it).\nSettings key sky_dome_scale.");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(120);
                ImGui::SliderFloat("Sky dome lift", &pc_sky_dome_lift, -120.0f, 120.0f, "%.0f px");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Screen pixels the gradient sky is moved down (0: the game's). Settings key sky_dome_lift.");
                extern float pc_weather_density, pc_weather_size, pc_weather_brightness; /* draw_items.c */
                ImGui::SetNextItemWidth(120);
                ImGui::SliderFloat("Weather density", &pc_weather_density, 0.0f, 1.0f, "%.2f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("The share of the weather's sparkles the renderer draws (1: all, as the game did). Settings key weather_density.");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(120);
                ImGui::SliderFloat("Weather size", &pc_weather_size, 0.5f, 4.0f, "%.2f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("The size of each sparkle (1: the game's). Settings key weather_size.");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(120);
                ImGui::SliderFloat("Weather brightness", &pc_weather_brightness, 0.0f, 2.0f, "%.2f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("The sparkles' brightness (1: the game's). Settings key weather_brightness.");
                extern float pc_effect_brightness; /* draw_items.c (prim_native.inc) */
                ImGui::SetNextItemWidth(120);
                ImGui::SliderFloat("Effect brightness", &pc_effect_brightness, 0.0f, 2.0f, "%.2f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("The colour of the spells' and abilities' rings, grids, trails and surfaces, drawn as primitives (1: as the game built them). Settings key effect_brightness.");
                extern int pc_effect_hidden_by_surfaces; /* effect_native.c */
                bool effects_hidden = pc_effect_hidden_by_surfaces != 0;
                if (ImGui::Checkbox("Effects hidden by surfaces", &effects_hidden))
                    pc_effect_hidden_by_surfaces = effects_hidden ? 1 : 0;
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Rings, grids, trails and surfaces of spells hidden behind nearer walls and floors (off: the game's, which drew them over everything its table put them before). Settings key effect_hidden_by_surfaces.");
                extern float pc_weather_box_size, pc_weather_box_density, pc_weather_box_fade; /* draw_items.c */
                ImGui::SetNextItemWidth(120);
                ImGui::SliderFloat("Weather box size", &pc_weather_box_size, 2048.0f, 32768.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("The box of rain, snow and streaks about a free camera (photo mode, the editor): its edge in world units. Settings key weather_box_size.");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(120);
                ImGui::SliderFloat("Weather box density", &pc_weather_box_density, 0.0f, 4.0f, "%.2f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("The box's density per volume as a multiple of the game's at the game's camera (1: the same). Settings key weather_box_density.");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(120);
                ImGui::SliderFloat("Weather box fade", &pc_weather_box_fade, 1.0f, 60.0f, "%.0f frames");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Frames the game's particles take to give way to the box's when a free camera starts, and back. Settings key weather_box_fade.");
                extern int pc_bubble_shadow_dx, pc_bubble_shadow_dy, pc_bubble_shadow_color, pc_bubble_outline_color, pc_bubble_outline_width; /* draw_items.c */
                ImGui::SetNextItemWidth(120);
                ImGui::SliderInt("Bubble shadow x", &pc_bubble_shadow_dx, -12, 12, "%d px");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("How far the talk bubbles' shadows lie to the right of the bubble (2: the game's). Settings key bubble_shadow_dx.");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(120);
                ImGui::SliderInt("Bubble shadow y", &pc_bubble_shadow_dy, -12, 12, "%d px");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("How far the talk bubbles' shadows lie below the bubble (2: the game's). Settings key bubble_shadow_dy.");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(120);
                ImGui::SliderInt("Bubble outline width", &pc_bubble_outline_width, 1, 6, "%d px");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("The width of the lines round the talk bubbles' shadows (1: the game's lines). Settings key bubble_outline_width.");
                for (int* colour : { &pc_bubble_shadow_color, &pc_bubble_outline_color }) {
                    float rgb[3] = { (float)((*colour >> 16) & 255) / 255.0f, (float)((*colour >> 8) & 255) / 255.0f, (float)(*colour & 255) / 255.0f };
                    ImGui::SetNextItemWidth(120);
                    if (ImGui::ColorEdit3(colour == &pc_bubble_shadow_color ? "Bubble shadow" : "Bubble outline", rgb, ImGuiColorEditFlags_NoInputs))
                        *colour = (int)(rgb[0] * 255.0f + 0.5f) << 16 | (int)(rgb[1] * 255.0f + 0.5f) << 8 | (int)(rgb[2] * 255.0f + 0.5f);
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip(colour == &pc_bubble_shadow_color ? "The talk bubbles' shadow colour (black: the game's). Settings key bubble_shadow_color."
                                                                            : "The colour of the lines round the talk bubbles' shadows (black: the game's). Settings key bubble_outline_color.");
                    ImGui::SameLine();
                }
                ImGui::NewLine();
                ImGui::SetNextItemWidth(120);
                ImGui::SliderFloat("Hand glide curve", &pc_ui_glide_curve, 1.0f, 4.0f, "%.1f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("The exponent of the glide's ease-out (1 linear). Settings key ui_glide_curve.");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(120);
                ImGui::SliderFloat("Farthest glide", &pc_ui_glide_max, 0.0f, 320.0f, "%.0f px");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("A hand that moves farther than this in a game frame jumps. Settings key ui_glide_max.");
            }
        }
        {
            extern int pc_load_screen; /* project_settings.cpp */
            extern float pc_load_screen_delay;
            static const char* screens[] = { "Auto", "Always" };
            ImGui::SetNextItemWidth(120);
            ImGui::Combo("NOW LOADING", &pc_load_screen, screens, 2);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Auto: a load finishes as soon as its work is done and the picture appears only when it\n"
                                  "takes longer than the delay. Always: the original picture and waits.\n"
                                  "Settings key load_screen.");
            if (pc_load_screen == 0) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(100);
                ImGui::SliderFloat("Delay (s)", &pc_load_screen_delay, 0.0f, 5.0f, "%.2f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("How long a load runs before the picture shows. Settings key load_screen_delay.");
            }
        }
        {
            extern int pc_pause_unfocused; /* project_settings.cpp */
            bool pause_unfocused = pc_pause_unfocused != 0;
            if (ImGui::Checkbox("Pause when unfocused", &pause_unfocused))
                pc_pause_unfocused = pause_unfocused;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("The game stands still, its sound stopped, while its window does not have the focus.\n"
                                  "Settings key pause_unfocused. Test windows (ROOD_WINDOW_NOFOCUS) never pause.");
        }
        {
            bool watch = pc_watch_files_setting != 0;
            if (ImGui::Checkbox("Reload edited files", &watch))
                pc_watch_files_setting = watch;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Files edited outside the game (lighting, materials, emissive, plugins, the UI theme) reload live.\n"
                                  "Off: only while this overlay or the editor is open (each look is slow on Windows).\n"
                                  "Settings key watch_files; ROOD_WATCH_FILES=1/0 stands in for it.");
        }
        {
            extern int pc_title_menu_panel, pc_title_menu_feather; /* project_settings.cpp */
            bool soft = pc_title_menu_panel != 0;
            if (ImGui::Checkbox("Title menu: dim panel", &soft))
                pc_title_menu_panel = soft;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Behind the title menu's labels: the original's darker panel (on, soft) or the plain backdrop (off, clear).\n"
                                  "Read when the menu comes in. Settings key title_menu_panel.");
            ImGui::SetNextItemWidth(120);
            ImGui::SliderInt("Title menu: panel feather (px)", &pc_title_menu_feather, 0, 64);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("How far the dim panel's edges fade into the backdrop, in game pixels. Settings key title_menu_feather.");
        }
        ImGui::Checkbox("Log disc reads", &pc_disc_log_reads);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Log each asset read to stderr. Settings key disc_log_reads.");
        {
            extern int pc_movie_filter; /* project_settings.cpp */
            static const char* filters[] = { "Nearest", "Bilinear" };
            ImGui::SetNextItemWidth(120);
            ImGui::Combo("Intro movie filter", &pc_movie_filter, filters, 2);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("How the intro movie's 320x224 picture is sampled. Nearest: the original's hard pixels.\nSettings key movie_filter.");
        }
        {
            static const char* scales[] = { "Fit", "Fill" };
            ImGui::SetNextItemWidth(120);
            extern int pc_movie_scale;
            ImGui::Combo("Intro movie scaling", &pc_movie_scale, scales, 2);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Fit keeps the movie's picture in view. Fill crops the movie to the game view.\nSettings key movie_scale.");
        }
        if (ImGui::TreeNode("Text boxes' band (INFORMATION, CAUTION, scene messages)")) {
            extern float pc_info_box_feather_min, pc_info_box_feather_max, pc_info_box_alpha_near, pc_info_box_alpha_far, pc_info_box_cover, /* project_settings.cpp */
                pc_info_box_inset, pc_info_box_body_indent, pc_info_box_header_dy, pc_info_box_body_dy;
            ImGui::SliderFloat("Feather, least", &pc_info_box_feather_min, 1.0f, 48.0f, "%.1f lines");
            ImGui::SliderFloat("Feather, greatest", &pc_info_box_feather_max, 1.0f, 48.0f, "%.1f lines");
            ImGui::SliderFloat("Opacity at the near end", &pc_info_box_alpha_near, 0.0f, 1.0f, "%.2f");
            ImGui::SliderFloat("Opacity at the far end", &pc_info_box_alpha_far, 0.0f, 1.0f, "%.2f");
            ImGui::SliderFloat("Header inset", &pc_info_box_inset, 0.0f, 64.0f, "%.1f px");
            ImGui::SliderFloat("Body indent", &pc_info_box_body_indent, 0.0f, 64.0f, "%.1f px");
            ImGui::SliderFloat("Header height", &pc_info_box_header_dy, -32.0f, 16.0f, "%.1f px");
            ImGui::SliderFloat("Text height", &pc_info_box_body_dy, -16.0f, 32.0f, "%.1f px");
            ImGui::SliderFloat("Coverage past the sides", &pc_info_box_cover, 0.0f, 512.0f, "%.0f px");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("One layout for the band, its fading edge and the header, in game pixels (the viewport's height / 240):\n"
                                  "settings keys info_box_feather_min, info_box_feather_max, info_box_alpha_near, info_box_alpha_far,\n"
                                  "info_box_inset, info_box_body_indent, info_box_header_dy, info_box_body_dy, info_box_cover.");
            ImGui::TreePop();
        }
        extern int pc_menu_slide; /* gpu_hw.c */
        extern float pc_menu_end_fade, pc_menu_end_fade_length; /* gpu_hw.c */
        ImGui::SliderFloat("Option preview: dim fade", &pc_ui_preview_fade, 0.0f, 2.0f, "%.2f s");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Holding Square on an Option row that offers a preview fades the room's own menu dim (the game scales\n"
                              "its palettes down while a menu is open) out over this long, and back in on release. 0: at once.\n"
                              "Settings key ui_preview_fade; RPC settings {apply: \"ui_preview_fade 0.5\"}.");
        ImGui::SliderFloat("Option preview: label height", &pc_option_peek_classic_cap, 4.0f, 16.0f, "%.1f px");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The classic look's preview readout (the row's name and value in the menu font): its capitals'\n"
                              "height in PS1 pixels until ui_text has measured the game's own menu capitals (and with\n"
                              "ui_text original). Settings key ui_preview_label_cap.");
        ImGui::SliderFloat("Option preview: label margin", &pc_option_peek_classic_margin, 0.0f, 60.0f, "%.0f px");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The readout's baseline above the picture's bottom, in the game's pixels.\n"
                              "Settings key ui_preview_label_margin.");
        {
            float rgb[3] = { pc_option_peek_classic_rgb[0] / 255.0f, pc_option_peek_classic_rgb[1] / 255.0f,
                pc_option_peek_classic_rgb[2] / 255.0f };
            if (ImGui::ColorEdit3("Option preview: label colour", rgb, ImGuiColorEditFlags_NoInputs))
                for (int c = 0; c < 3; c++)
                    pc_option_peek_classic_rgb[c] = (int)(rgb[c] * 255.0f + 0.5f);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("The readout's colour (the game's menu text). Settings key ui_preview_label_color.");
        }
        ImGui::SliderFloat("Menu list end rows: fade", &pc_menu_end_fade, 0.0f, 1.0f, "%.2f");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The top and bottom row of a menu list that goes on fade out toward the list's edge: the row is drawn\n"
                              "whole and its opacity runs down it, no bands. 0: the game's own twelve stepped lines (the classic look).\n"
                              "Settings key menu_end_fade; RPC settings {apply: \"menu_end_fade 0.5\"}.");
        ImGui::SliderFloat("Menu list end rows: fade length", &pc_menu_end_fade_length, 4.0f, 48.0f, "%.0f lines");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The lines (of 240) over which the end row fades out; the row is 12 high, so past 12 it does not\n"
                              "reach nothing. Settings key menu_end_fade_length.");
        if (pc_view_n()) {
            bool slide = pc_menu_slide != 0;
            if (ImGui::Checkbox("16:9: menus slide in from the view's edges", &slide))
                pc_menu_slide = slide;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("A menu screen's label, rows and picture slide in from the screen's edges. On: they travel in from the\n"
                                  "16:9 view's own edge. Off: the original's clip, so they appear from the 4:3 screen's edge.\n"
                                  "Settings key menu_slide.");
            bool owner = pc_screen_owner != 0;
            if (ImGui::Checkbox("Fullscreen artwork mattes", &owner))
                pc_screen_owner = owner;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Fill the sides when fullscreen artwork declares a matte.");
            if (pc_screen_owner) {
                ImGui::SameLine();
                float fill[3] = { pc_screen_owner_fill[0] / 255.0f, pc_screen_owner_fill[1] / 255.0f, pc_screen_owner_fill[2] / 255.0f };
                if (ImGui::ColorEdit3("##screen_owner_fill", fill, ImGuiColorEditFlags_NoInputs)) {
                    for (int c = 0; c < 3; c++)
                        pc_screen_owner_fill[c] = (int)(fill[c] * 255.0f + 0.5f);
                }
            }
        }
        bool perspective = pc_hw_perspective != 0;
        if (ImGui::Checkbox("Perspective-correct textures", &perspective))
            pc_hw_perspective = perspective;
        {
            /* Cutaway walls in gameplay: the choice (gameplay_walls) and wall pieces (gameplay_walls.c). */
            static const char* walls[] = { "Classic", "Cut whole walls", "Fade whole walls", "Hole around Ashley",
                "See-through circle" };
            ImGui::SetNextItemWidth(160);
            ImGui::Combo("Walls##walls", &pc_gameplay_walls, walls, PC_WALLS_MODES);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings gameplay_walls: classic | cut | fade | hole | circle. Classic: the game's own\n"
                                  "cutaway at the angle below. Cut / fade: wall pieces in the way are cut or fade whole\n"
                                  "(the sliders below). Hole: the Hole around Ashley. Circle: occlusion's fade.");
            ImGui::SetNextItemWidth(120);
            ImGui::SliderFloat("Cutaway angle##walls", &pc_gameplay_walls_angle, 0, 45, "%.1f deg");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings gameplay_walls_angle: how near head-on the camera must look at a wall\n"
                                  "the game cuts away before it is cut when near the line to Ashley. 45: the game's\n"
                                  "own arcs; smaller keeps such a wall until the camera looks nearer straight at it;\n"
                                  "0: only walls hiding Ashley go. A wall is cut only while it is in the way, and\n"
                                  "whole (its ledges, frames and top with it).");
            ImGui::SetNextItemWidth(120);
            ImGui::SliderFloat("Clearance around Ashley##walls", &pc_gameplay_walls_radius, 0, 256, "%.0f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings gameplay_walls_radius: world units around Ashley's body (and the battle\n"
                                  "target, the enemies near him) a wall in front of him must keep clear of to stay.");
            ImGui::SetNextItemWidth(120);
            ImGui::SliderFloat("Near the camera##walls", &pc_gameplay_walls_near, 0, 1024, "%.0f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings gameplay_walls_near: world units from the camera. A wall the angle keeps\n"
                                  "is cut too while a part of it this near covers Ashley or the screen's middle\n"
                                  "(zoomed in: a wall top or beam over the view). 0: off.");
            ImGui::SetNextItemWidth(120);
            ImGui::SliderFloat("Play space radius##walls", &pc_gameplay_walls_play_radius, 0, 2048, "%.0f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings gameplay_walls_play_radius: world units around Ashley's feet. The floor\n"
                                  "within it is the play space; a wall the game cuts that hides a share of it\n"
                                  "(below) is cut even when it does not cover Ashley. 0: off.");
            ImGui::SetNextItemWidth(120);
            ImGui::SliderFloat("Play space share##walls", &pc_gameplay_walls_play_share, 0, 0.5f, "%.2f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings gameplay_walls_play_share: the share of the play space in view a wall\n"
                                  "the game cuts may hide and stay. Smaller cuts more eagerly.");
            ImGui::SetNextItemWidth(120);
            ImGui::SliderFloat("Mount distance##walls", &pc_gameplay_walls_mount_distance, 0, 128, "%.0f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings gameplay_walls_mount_distance: world units. A small piece (a lantern, saws\n"
                                  "on a rack) this near a larger wall, standing on nothing, hangs on it and goes with it:\n"
                                  "cut or faded with its piece, or gone while a never-cut wall looks away.");
            ImGui::SetNextItemWidth(120);
            ImGui::SliderFloat("Mount size##walls", &pc_gameplay_walls_mount_size, 0, 1024, "%.0f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings gameplay_walls_mount_size: world units, the largest a mount may be across.\n"
                                  "0: nothing hangs on walls.");
            ImGui::SetNextItemWidth(120);
            ImGui::SliderFloat("Mount gap##walls", &pc_gameplay_walls_mount_gap, 0, 64, "%.0f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings gameplay_walls_mount_gap: world units. A piece with a surface this near\n"
                                  "below its lowest points stands on it (furniture) and is never a mount.");
            ImGui::SetNextItemWidth(120);
            ImGui::SliderInt("Outside shade##walls", &pc_gameplay_walls_outside_shade, 0, 64);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings gameplay_walls_outside_shade: a wall the game cuts but which stays (out of\n"
                                  "the way) never draws its outside: polygons whose vertex colours are all this dark\n"
                                  "or darker (the rooms bake the outside at 12..15). It shows its inside instead.");
            ImGui::SetNextItemWidth(120);
            ImGui::SliderInt("Fade out (frames)##walls", &pc_gameplay_walls_fade_out, 1, 30);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings gameplay_walls_fade_out: game frames a wall takes to fade out\n"
                                  "when it gets in the way.");
            ImGui::SetNextItemWidth(120);
            ImGui::SliderInt("Fade in (frames)##walls", &pc_gameplay_walls_fade_in, 1, 30);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings gameplay_walls_fade_in: game frames a wall takes to come back.");
            ImGui::SetNextItemWidth(120);
            ImGui::SliderInt("Clear before back (frames)##walls", &pc_gameplay_walls_clear, 1, 60);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings gameplay_walls_clear: game frames a wall must stay clear of a\n"
                                  "slightly wider region before it stops counting as in the way (no flicker).");
            /* See-through cut walls (gameplay_walls fade, gameplay_walls_see_*; Vulkan). */
            if (pc_gameplay_walls == PC_WALLS_FADE) {
                ImGui::SetNextItemWidth(120);
                ImGui::SliderFloat("Window radius##walls", &pc_gameplay_walls_see_radius, 0, 512, "%.0f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Settings gameplay_walls_see_radius: world units around Ashley's body (feet to\n"
                                      "head) at his distance; the window keeps that size on the screen.");
                ImGui::SetNextItemWidth(120);
                ImGui::SliderFloat("Window edge##walls", &pc_gameplay_walls_see_softness, 0.01f, 1, "%.2f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Settings gameplay_walls_see_softness: the share of the radius the edge fades over.");
                ImGui::SetNextItemWidth(120);
                ImGui::SliderFloat("Wall opacity##walls", &pc_gameplay_walls_see_opacity, 0, 1, "%.2f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Settings gameplay_walls_see_opacity: the wall in the window's middle (0 a hole).");
                ImGui::SetNextItemWidth(120);
                ImGui::SliderFloat("Whole wall opacity##walls", &pc_gameplay_walls_see_whole, 0, 1, "%.2f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Settings gameplay_walls_see_whole: a wall in the way fades whole to this\n"
                                      "(the window around Ashley goes further, to the opacity above). 1: only the window.");
                static const char* looks[] = { "Soft", "Dither" };
                int look = pc_gameplay_walls_see_style ? 1 : 0;
                ImGui::SetNextItemWidth(120);
                if (ImGui::Combo("Window look##walls", &look, looks, 2))
                    pc_gameplay_walls_see_style = look;
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Settings gameplay_walls_see_style: soft (blended, lit as what is beneath) or\n"
                                      "dither (a share of the wall's pixels kept, exact G-buffer).");
                if (pc_gameplay_walls_see_style) {
                    ImGui::SetNextItemWidth(120);
                    ImGui::SliderFloat("Dither cell##walls", &pc_gameplay_walls_see_dither_scale, 1, 16, "%.0f px");
                    bool noise = pc_gameplay_walls_see_dither_noise != 0;
                    if (ImGui::Checkbox("Noise dither##walls", &noise))
                        pc_gameplay_walls_see_dither_noise = noise;
                }
                bool enemies = pc_gameplay_walls_see_enemies != 0;
                if (ImGui::Checkbox("Enemy windows##walls", &enemies))
                    pc_gameplay_walls_see_enemies = enemies;
            }
        }
        /* Seeing Ashley through walls (see_player.c: settings see_player, see_player_*; RPC graphics and see_player;
         * Lua rood.settings). */
        if (ImGui::TreeNode("Hole around Ashley")) {
            static const char* modes[] = { "Off", "Auto (cameras that ask)" };
            ImGui::SetNextItemWidth(160);
            ImGui::Combo("Other cameras##hole", &pc_see_player, modes, 2);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings see_player: off | auto. Room surfaces in a tube from the eye to Ashley's\n"
                                  "chest, nearer than him and above the floor he stands on, are cut with a soft edge:\n"
                                  "with every camera while Walls is Hole around Ashley (gameplay_walls hole); auto: also\n"
                                  "while a camera that asks for it draws the view (the third-person camera). Vulkan;\n"
                                  "never in events or photo mode.");
            ImGui::SetNextItemWidth(160);
            ImGui::SliderFloat("Radius##hole", &pc_see_player_radius, 0, 400, "%.0f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings see_player_radius: the tube's radius at his chest, world units (Ashley is about 150 tall).");
            ImGui::SetNextItemWidth(160);
            ImGui::SliderFloat("Taper##hole", &pc_see_player_taper, 0, 1, "%.2f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings see_player_taper: how the tube narrows toward the eye; 0 a cylinder,\n"
                                  "1 a cone from the eye (the same circle on the screen however near the surface).");
            ImGui::SetNextItemWidth(160);
            ImGui::SliderFloat("Behind by##hole", &pc_see_player_behind, -300, 300, "%.0f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings see_player_behind: world units his chest must stand behind a surface's plane\n"
                                  "for it to be cut (a wall he leans on, the floor, a side beside him stay).");
            ImGui::SetNextItemWidth(160);
            ImGui::SliderFloat("Edge softness##hole", &pc_see_player_softness, 0.01f, 1, "%.2f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings see_player_softness: the share of the radius the edge fades over (the cut's\n"
                                  "end in front of him fades over the same length).");
            ImGui::SetNextItemWidth(160);
            ImGui::SliderFloat("Opacity##hole", &pc_see_player_opacity, 0, 1, "%.2f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings see_player_opacity: what is left of a cut surface in the middle (0 a hole).");
            static const char* looks[] = { "Soft", "Dither" };
            int look = pc_see_player_style ? 1 : 0;
            ImGui::SetNextItemWidth(160);
            if (ImGui::Combo("Edge look##hole", &look, looks, 2))
                pc_see_player_style = look;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings see_player_style: soft (the cut surface blended back over what it hid toward\n"
                                  "the edge, lit as what is beneath) or dither (a share of its pixels kept).");
            ImGui::SetNextItemWidth(160);
            ImGui::SliderFloat("Aim height##hole", &pc_see_player_height, 0, 300, "%.0f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings see_player_height: the tube's far end above his feet, world units (his chest).");
            ImGui::SetNextItemWidth(160);
            ImGui::SliderFloat("Floor cutoff##hole", &pc_see_player_floor, -200, 300, "%.0f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings see_player_floor: nothing lower than this above his feet is cut (the floor he\n"
                                  "stands on and anything lower stays), world units.");
            ImGui::SetNextItemWidth(160);
            ImGui::SliderFloat("Stops before him##hole", &pc_see_player_stop, -200, 400, "%.0f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings see_player_stop: the cut ends this far in front of his chest along the tube,\n"
                                  "world units (what stands at or behind him stays).");
            if (pc_see_player_style) {
                ImGui::SetNextItemWidth(160);
                ImGui::SliderFloat("Dither cell##hole", &pc_see_player_dither_scale, 1, 16, "%.0f px");
                bool noise = pc_see_player_dither_noise != 0;
                if (ImGui::Checkbox("Noise dither##hole", &noise))
                    pc_see_player_dither_noise = noise;
            }
            ImGui::TreePop();
        }
        bool order = pc_native_actor_order != 0;
        if (ImGui::Checkbox("PS1 order within a model", &order))
            pc_native_actor_order = order;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("A character's own polygons paint over each other in the PS1's order (as the\n"
                              "game looks: hair over scalp, coat over body); off: depth-tested per pixel.\n"
                              "Against the room and other models depth is exact either way.");
        bool depth = pc_gl_show_depth != 0;
        if (ImGui::Checkbox("Show depth buffer", &depth))
            pc_gl_show_depth = depth;
    }
    pc_ui_upscale_panel(); /* 2D / UI (ui_upscale_panel.cpp) */
}

extern "C" {
int pc_lights_room(int* z, int* r);
void pc_lights_mark_dirty(void);
void pc_lights_save(void);
void pc_lights_reload(void);
const char* pc_lights_status(void);
int* pc_lights_gizmo_operation(void);
bool* pc_lights_show(void);
bool* pc_atmosphere_show_volumes(void); /* atmosphere.cpp: Show > Fog volumes */
void pc_lights_outliner(const char* filter);
void pc_lights_global_settings(void);
extern int pc_lights_snap;
extern int pc_lights_gizmo_space;
extern float pc_lights_snap_move, pc_lights_snap_angle;
bool pc_room_settings_page(const char* page);
bool pc_environment_page(void); /* environment.cpp: the room's sun and sky */
void pc_lights_glows_outliner(const char* filter);
bool pc_lights_glow_details(void);
bool* pc_lights_probe_mode(void);
void pc_lights_inspector(void);
extern int pc_gl_inset[4], pc_gl_view[4], pc_gl_view_mode;
void pc_settings_load(void);
void pc_settings_save(void);
void pc_settings_poll(void);
const char* pc_settings_status(void);
void pc_lights_poll(void);
void pc_lights_packs_poll(void);
void pc_particles_assets_poll(void); /* particles.cpp */
void pc_fog_presets_poll(void); /* atmosphere.cpp */
void pc_lighting_file_menu(void);
}
#include "room_warp.h"
extern bool pc_room_browser_open;
extern "C" bool pc_studio_open; /* studio.cpp */
extern "C" void pc_studio_window(void);
extern "C" void pc_studio_overlay(void); /* studio.cpp: the texel locator over the picture (editor shown or not) */
#include "material_editor.h" /* the Material review window, the Materials panel and the preview */
extern "C" void pc_lights_viewport(void);
extern "C" {
extern int pc_glow_shadows;
extern int pc_gl_compute, pc_rt_shadows, pc_baked_shadows, pc_shadow_samples, pc_gi_enabled, pc_gi_debug, pc_gi_bounces, pc_gi_rays, pc_gi_denoise;
extern int pc_fog_steps;
extern float pc_fog_density, pc_fog_anisotropy, pc_fog_glow;
extern float pc_shadow_history, pc_light_size, pc_gi_strength, pc_gi_resolution, pc_gi_baked_bounce, pc_emitter_light, pc_emitter_radius, pc_contact_radius,
    pc_baked_ambient;
/* Vulkan path tracer only (vk_rt.inc). */
extern float pc_shadow_motion_history __attribute__((weak)), pc_haze_history __attribute__((weak));
extern int pc_vk_active __attribute__((weak));
int pc_gi_denoiser_active(void) __attribute__((weak));
int vk_nrd_built(void) __attribute__((weak));
extern int pc_nrd_glow __attribute__((weak)), pc_nrd_max_frames __attribute__((weak));
}
/* Graphics > Controls: the right-stick camera (camera_stick.c). */
static void camera_stick_panel()
{
    bool on = pc_camera_stick != 0;
    if (ImGui::Checkbox("Right stick turns and zooms the camera", &on))
        pc_camera_stick = on;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Stick left/right turns around Ashley, up/down zooms; L1/R1 still turn 45 degrees.\n"
                          "Keyboard: J/L turn, I/K zoom, O resets");
    if (!pc_camera_stick)
        return;
    ImGui::Indent();
    ImGui::SliderFloat("Turn speed", &pc_camera_stick_speed, 30, PC_CAMERA_STICK_SPEED_MOST, "%.0f deg/s");
    ImGui::SliderFloat("Dead zone", &pc_camera_stick_deadzone, 0, 0.5f, "%.2f");
    ImGui::SliderFloat("Response curve", &pc_camera_stick_curve, 1, 3, "%.1f");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("1: linear; higher: finer control near the centre");
    bool invert_x = pc_camera_stick_invert_x != 0, invert_y = pc_camera_stick_invert_y != 0;
    if (ImGui::Checkbox("Invert turn", &invert_x))
        pc_camera_stick_invert_x = invert_x;
    ImGui::SameLine();
    if (ImGui::Checkbox("Invert zoom", &invert_y))
        pc_camera_stick_invert_y = invert_y;
    bool zoom = pc_camera_stick_zoom != 0;
    if (ImGui::Checkbox("Stick up/down zooms", &zoom))
        pc_camera_stick_zoom = zoom;
    if (pc_camera_stick_zoom) {
        ImGui::SliderFloat("Zoom speed", &pc_camera_stick_zoom_speed, 0.25f, PC_CAMERA_STICK_ZOOM_SPEED_MOST, "%.2f");
        ImGui::DragFloatRange2("Zoom range", &pc_camera_stick_zoom_min, &pc_camera_stick_zoom_max, 0.01f, 0.3f, PC_CAMERA_STICK_ZOOM_MOST,
            "in %.2fx", "out %.2fx");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Times the game's own distance; zooming out also stops at the room's size");
        ImGui::SliderFloat("Pitch with zoom", &pc_camera_stick_zoom_pitch, 0, 15, "%.1f deg");
        bool collision = pc_camera_stick_collision != 0;
        if (ImGui::Checkbox("Stop before walls when zoomed out", &collision))
            pc_camera_stick_collision = collision;
    }
    bool r3 = pc_camera_stick_r3 != 0;
    if (ImGui::Checkbox("R3 resets the camera", &r3))
        pc_camera_stick_r3 = r3;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Back to the game's 45-degree turn and distance.\nOff: R3 is the game's (first-person view, "
                          "like Start)");
    ImGui::SliderFloat("Reset when idle", &pc_camera_stick_idle_reset, 0, 30,
        pc_camera_stick_idle_reset > 0 ? "after %.0f s" : "off");
    bool keys = pc_camera_stick_keys != 0;
    if (ImGui::Checkbox("Keyboard J/L/I/K/O", &keys))
        pc_camera_stick_keys = keys;
    if (ImGui::TreeNode("During actions")) {
        /* The free view during attacks, spells, items and the enemies' actions (camera_stick.c). */
        ImGui::SliderFloat("Release", &pc_camera_stick_action_release, 0, 2, "%.2f s");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("How long the view eases back to the game's camera when the field does not take it over\n"
                              "(a cutscene, a menu, the loot after a fight)");
        ImGui::Combo("Action camera", &pc_action_camera, "Stays put\0Original\0");
        if (pc_action_camera == PC_ACTION_CAMERA_STAYS) {
            ImGui::SliderFloat("Margin", &pc_action_camera_margin, 0, 0.3f, "%.2f of the picture");
            ImGui::SliderFloat("Smallest body", &pc_action_camera_size, 0, 0.4f, "%.2f of the height");
            ImGui::SliderFloat("Move time", &pc_action_camera_ease, 0, 2, "%.2f s");
            ImGui::SliderFloat("Room about a body", &pc_action_camera_room, 0, PC_ACTION_CAMERA_ROOM_MOST, "%.0f units");
            bool effects = pc_action_camera_effects != 0;
            if (ImGui::Checkbox("Effects' own shots", &effects))
                pc_action_camera_effects = effects;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Ward, Eureka, Mark Trap and Bloody Sin move the camera themselves");
        }
        ImGui::TreePop();
    }
    if (ImGui::TreeNode("In menus")) {
        /* camera_stick_menus: a checkbox per context (camera_stick.h). */
        static const char* const contexts[] = { "command", "magic", "arts", "abilities", "loot", "chest",
            "shortcut", "message", "items", "status", "equip", "map", "data", "options", "score", "manual", "setup",
            "storage" };
        std::string list;
        bool changed = false;
        for (const char* c : contexts) {
            bool listed = pc_camera_stick_menu_listed(c) != 0;
            changed |= ImGui::Checkbox(c, &listed);
            if (listed)
                list += (list.empty() ? "" : " ") + std::string(c);
        }
        if (changed)
            pc_camera_stick_menus_set(list.c_str());
        if (ImGui::Button("Default menus"))
            pc_camera_stick_menus_set(pc_camera_stick_menus_default);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The menus that leave the scene in view; not the full-screen ones (items, status,\n"
                              "map, data, options, score, manual, setup, storage)");
        ImGui::TreePop();
    }
    if (ImGui::Button("Reset camera"))
        pc_camera_stick_reset();
    ImGui::Unindent();
}

extern "C" int pc_qol_map_invert, pc_qol_fp_invert_y, pc_hud_label_opaque; /* project_settings.cpp */
/* Graphics > Controls: the map screen's panning and the first-person view's
 * up/down (the game reads them; off by default). */
static void look_panel()
{
    ImGui::Separator();
    bool map = pc_qol_map_invert != 0;
    if (ImGui::Checkbox("Invert map panning", &map))
        pc_qol_map_invert = map;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The map screen pans the other way on both axes (D-pad, left stick, arrow keys).");
    bool fp = pc_qol_fp_invert_y != 0;
    if (ImGui::Checkbox("Invert first-person up/down", &fp))
        pc_qol_fp_invert_y = fp;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("In the first-person view (Start) up looks down and down looks up, on the D-pad and the\n"
                          "right stick. The right stick always looks around there; left/right are not inverted.");
    bool label = pc_hud_label_opaque != 0;
    if (ImGui::Checkbox("Opaque stat bar labels (HP, MP, RISK)", &label))
        pc_hud_label_opaque = label;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The battle stat bars' label is drawn solid, like its digits. Off: the original's\n"
                          "semi-transparent sprite, whose outline blends with the field.");
}

extern "C" int pc_rumble_strength, pc_analog_move, pc_analog_dead_zone, pc_analog_run, pc_audio_latency_ms, pc_analog_pace,
    pc_analog_curve, pc_analog_min_speed, pc_analog_anim_rate, pc_analog_hysteresis, pc_enemy_free_angle, pc_anim_blend, pc_sound_autopan_quirk; /* project_settings.cpp */
extern "C" bool pc_xa_replace, pc_sample_replace; /* project_settings.cpp */

static void sound_banks_panel()
{
    if (!ImGui::CollapsingHeader("SPU sample banks"))
        return;
    pc_sound_bank_view view;
    pc_sound_bank_get_view(&view);
    if (ImGui::BeginTable("spu-banks", 6, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Kind");
        ImGui::TableSetupColumn("SPU bytes");
        ImGui::TableSetupColumn("Size");
        ImGui::TableSetupColumn("Instruments");
        ImGui::TableSetupColumn("Asset");
        ImGui::TableSetupColumn("WAV overrides");
        ImGui::TableHeadersRow();
        for (unsigned i = 0; i < view.bank_count; ++i) {
            const auto& bank = view.banks[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(bank.kind);
            ImGui::TableNextColumn();
            ImGui::Text("%05X–%05X", bank.address, bank.address + bank.size);
            ImGui::TableNextColumn();
            ImGui::Text("%u", bank.size);
            ImGui::TableNextColumn();
            ImGui::Text("%u–%u", bank.first_instrument, bank.first_instrument + bank.instrument_count);
            ImGui::TableNextColumn();
            if (bank.asset)
                ImGui::TextUnformatted(bank.asset);
            else
                ImGui::Text("AKAO %d", bank.akao_id);
            ImGui::TableNextColumn();
            std::string overrides;
            for (unsigned j = 0; j < bank.instrument_count; ++j) {
                if (bank.override_bits[j / 8] & (1u << (j % 8))) {
                    if (!overrides.empty())
                        overrides += ", ";
                    overrides += std::to_string(bank.declared_first + j);
                }
            }
            if (!overrides.empty())
                ImGui::TextWrapped("%s", overrides.c_str());
        }
        ImGui::EndTable();
    }
    ImGui::TextDisabled("Range ends are exclusive.");
    ImGui::TextUnformatted("Free SPU RAM");
    for (unsigned i = 0; i < view.free_count; ++i) {
        const auto& range = view.free_ranges[i];
        ImGui::BulletText("%05X–%05X (%u bytes)", range.address, range.end, range.end - range.address);
    }
    if (!view.free_count)
        ImGui::TextDisabled("No free ranges");
}

/* Graphics > Controls: analog movement (analog_move.c; off by default) and the gamepad's rumble. */
static void analog_panel()
{
    ImGui::Separator();
    bool analog = pc_analog_move != 0;
    if (ImGui::Checkbox("Analog movement (left stick)", &analog))
        pc_analog_move = analog;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Ashley walks and runs at any angle by the left stick, instead of the D-pad's eight\n"
                          "directions. Off: the original. The D-pad and the keyboard always work as before.");
    ImGui::BeginDisabled(!analog);
    ImGui::SliderInt("Analog dead zone %", &pc_analog_dead_zone, 0, 60);
    bool pace = pc_analog_pace != 0;
    if (ImGui::Checkbox("Speed by pressure", &pace))
        pc_analog_pace = pace;
    ImGui::SliderInt("Analog run from % (two paces)", &pc_analog_run, 10, 100);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Two paces only: the stick travel at which he runs; below it he walks (the pace R2 held gives).");
    ImGui::SliderInt("Pressure curve %", &pc_analog_curve, 25, 400);
    ImGui::SliderInt("Slowest speed %", &pc_analog_min_speed, 0, 50);
    ImGui::SliderInt("Stride follows speed %", &pc_analog_anim_rate, 0, 100);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("How much the stride's playback follows his speed (0: the original's fixed rate).");
    ImGui::SliderInt("Stride pose blend %", &pc_anim_blend, 0, 100);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("His slowed stride is drawn between its animation ticks, so the feet move on every image at a\n"
                          "light push (draw only; game state is the same). 0: the original's stepped poses.");
    ImGui::SliderInt("Interaction hold (degrees)", &pc_analog_hysteresis, 0, 44);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Past the diagonal, the facing must turn this far before a chest, door or block picks the other side.");
    ImGui::EndDisabled();
    bool enemies = pc_enemy_free_angle != 0;
    if (ImGui::Checkbox("Enemies: exact free-angle steps", &enemies))
        pc_enemy_free_angle = enemies;
    ImGui::SliderInt("Rumble strength %", &pc_rumble_strength, 0, 100);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The gamepad's motors, scaled from what the game asks for (its own Vibration option\n"
                          "still decides whether it asks). 0: no rumble.");
    ImGui::SliderInt("Audio latency (ms)", &pc_audio_latency_ms, 10, 500);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("How far ahead the audio thread keeps the sound queued for the audio device. More rides out a\n"
                          "stall on a loaded machine and delays what you hear by as much. (No audio device: unused.)");
    ImGui::Checkbox("Use XA replacement WAVs", &pc_xa_replace);
    ImGui::Checkbox("Use sample replacement WAVs on bank load", &pc_sample_replace);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Use audio/ENDING.XA.wav or audio/TITLE.STR.wav from a user plugin folder.\n"
                          "Takes effect when a stream starts or a state is loaded.");
    bool autopan = pc_sound_autopan_quirk != 0;
    if (ImGui::Checkbox("Original auto-pan quirk", &autopan))
        pc_sound_autopan_quirk = autopan;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Five tracks (MUSIC047, 147, 159, 169, 172) ask for auto-pan wave types the original's table does not\n"
                          "have, and it plays a few bytes of its own code as the wave. On: the same, as it sounds on the\n"
                          "original. Off: a flat wave, no pan movement. Takes effect when a note next starts its auto-pan.");
}

extern "C" int pc_qol_confirm_cross, pc_qol_field_cross_attack, pc_shortcut_menu; /* project_settings.cpp */
/* Graphics > Controls: Circle and Cross exchanged where the game confirms or
 * attacks (button_roles.c; off by default), and how the shortcut menu opens. */
static void button_roles_panel()
{
    ImGui::Separator();
    bool confirm = pc_qol_confirm_cross != 0;
    if (ImGui::Checkbox("Cross confirms, Circle cancels (menus)", &confirm))
        pc_qol_confirm_cross = confirm;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("From eremtsov's QoL mod. Menus, dialogues, the title, saving and loading, shops and\n"
                          "targeting confirm with Cross and cancel with Circle. Field actions, the L2 shortcuts,\n"
                          "the first-person view and the ability lists keep their buttons.");
    bool field = pc_qol_field_cross_attack != 0;
    if (ImGui::Checkbox("Cross attacks, Circle interacts (field)", &field))
        pc_qol_field_cross_attack = field;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("From eremtsov's QoL mod. In the field Cross draws the weapon and attacks (and confirms\n"
                          "the target); Circle talks, opens and sheathes. Chain and defense abilities keep\n"
                          "Circle, Triangle and Square.");
    static const char* const shortcut_menu[] = { "Hold", "Tap" };
    ImGui::Combo("Shortcut menu (L2)", &pc_shortcut_menu, shortcut_menu, 2);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings shortcut_menu. Hold (the game's own): the L2 shortcut menu shows while L2 is held.\n"
                          "Tap: L2 opens it and it stays open; L2 again, a chosen shortcut, or Cross with nothing on\n"
                          "its slot closes it. While it is open, R2 held counts as L2 + R2 (weapon slots).");
}

extern "C" int pc_qol_weapon_slots; /* project_settings.cpp; weapon_slots.c */
/* project_settings.cpp: the weapon slots' name time and their labels' and hint's places (weapon_slots.c). */
extern "C" int pc_qol_weapon_slots_name_ticks, pc_qol_weapon_slots_label[8][4], pc_qol_weapon_slots_hint[2];
extern "C" float pc_qol_weapon_slots_text_cap, pc_qol_weapon_slots_text_dy; /* hud/hud_draw.cpp */
extern "C" int pc_qol_weapon_slots_color[4][3];
extern "C" int pc_skip_intro;       /* project_settings.cpp; boot_runtime.c */
extern "C" int pc_qol_skip_charging, pc_qol_skip_charging_who; /* project_settings.cpp; charge_skip.c */
extern "C" float pc_qol_skip_charging_name;                     /* project_settings.cpp; charge_skip.inc */
extern "C" float pc_qol_skip_charging_hold_mine, pc_qol_skip_charging_hold_enemy; /* project_settings.cpp; charge_skip.inc */
extern "C" int pc_container_capacity; /* project_settings.cpp; ui/container_caps.c */
extern "C" int pc_ctr_cap(int category); /* ui/container_caps.c */
extern "C" int pc_list_page_step;       /* project_settings.cpp; list_paging.h */
/* Graphics > Gameplay: optional gameplay changes, all off by default. */
extern "C" int pc_difficulty_base_percent, pc_difficulty_clear_percent;
extern "C" int pc_difficulty_active_base, pc_difficulty_active_clear, pc_difficulty_active_completions;
static void gameplay_panel()
{
    if (pc_save_safe && ImGui::TreeNode("Save safety")) { /* save_safe.c, read only */
        int now, field;
        char report[1024];
        pc_save_safe(&now);
        pc_save_safe_field(&field);
        ImGui::Text("Now: %s   The field: %s", pc_save_reason_code(now), pc_save_reason_code(field));
        if (pc_save_safe_json(report, sizeof report) >= 0)
            ImGui::TextWrapped("%s", report);
        ImGui::TreePop();
    }
    ImGui::SliderInt("Storage container capacity", &pc_container_capacity, 1, 999);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings container_capacity: how many items of each category the storage container holds.\n"
                          "Not above what the menus' buffers hold yet (weapons %d, gems %d, misc %d now).",
            pc_ctr_cap(0), pc_ctr_cap(5), pc_ctr_cap(6));
    ImGui::SliderInt("List paging (L1 / R1 rows)", &pc_list_page_step, 0, 30);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings list_page_step: L1 / R1 move a list's cursor this many rows, stopping at its ends\n"
                          "(0 off). Items and Storage then change their category with L2 / R2.");
    ImGui::SeparatorText("Enemy difficulty");
    ImGui::InputInt("Base increase (%)", &pc_difficulty_base_percent, 0, 0);
    ImGui::InputInt("Additional increase per completion (%)", &pc_difficulty_clear_percent, 0, 0);
    pc_difficulty_base_percent = std::clamp(pc_difficulty_base_percent, 0, 10000);
    pc_difficulty_clear_percent = std::clamp(pc_difficulty_clear_percent, 0, 10000);
    ImGui::Text("Active: +%d%% (%d completed games)",
        pc_difficulty_active_base + pc_difficulty_active_clear * pc_difficulty_active_completions,
        pc_difficulty_active_completions);
    ImGui::TextWrapped("Whole percentages, 0 to 10000; 0 leaves stats unchanged. Applies to HP, MP, STR, INT, AGL and limb HP. Ashley and Merlose are excluded. Existing stat caps apply; limbs keep their original percentage of maximum HP.");
    if (pc_difficulty_base_percent != pc_difficulty_active_base ||
        pc_difficulty_clear_percent != pc_difficulty_active_clear)
        ImGui::TextWrapped("Change pending: load a save or enter a new scene to apply it safely. Save settings to keep these values.");
    ImGui::Separator();
    bool slots = pc_qol_weapon_slots != 0;
    if (ImGui::Checkbox("Weapon slots (L2 + R2 quick swap)", &slots))
        pc_qol_weapon_slots = slots;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("From eremtsov's QoL mod. Hold L2 + R2: the shortcut overlay shows 8 weapon slots;\n"
                          "Circle/Triangle/Square/Cross or Up/Down/Right/Left equips that slot's weapon and shield.\n"
                          "Select: assign mode (the next slot button stores the equipped weapon there);\n"
                          "Start: the equipped shield into every one-handed slot; R2 + Select: store / remove.\n"
                          "Slots are saved in the same bytes as the mod, so memory cards stay interchangeable.");
    if (pc_qol_weapon_slots && ImGui::TreeNode("Weapon slots: look")) {
        ImGui::SliderInt("Name shown (ticks)", &pc_qol_weapon_slots_name_ticks, 1, 600);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Settings qol_weapon_slots_name_ticks: how long a swapped weapon's name stays in the\n"
                              "information bar, in game ticks (60 a second; 150: about 2.5 s).");
        static const char* const names[8] = { "Circle label", "Triangle label", "Square label", "Cross label",
            "Up label", "Left label", "Right label", "Down label" };
        for (int i = 0; i < 8; i++) {
            ImGui::DragInt4(names[i], pc_qol_weapon_slots_label[i], 0.25f, 0, 320);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings qol_weapon_slots_label%d: the label's text x, y and its bullet's x, y\n"
                                  "(PS1 pixels, the overlay slid in).",
                    i);
        }
        ImGui::DragInt2("Hint line", pc_qol_weapon_slots_hint, 0.25f, 0, 320);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Settings qol_weapon_slots_hint: x, y of the line under the overlay (what Select does).");
        ImGui::DragFloat("Text cap height", &pc_qol_weapon_slots_text_cap, 0.05f, 3.0f, 14.0f, "%.2f");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Settings qol_weapon_slots_text_cap: with ui_text font the names and the hint are set in the\n"
                              "labels style (ui_text_labels_*); this is their capitals' height in PS1 pixels at its size 1.");
        ImGui::DragFloat("Text down", &pc_qol_weapon_slots_text_dy, 0.05f, -10.0f, 20.0f, "%.2f");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Settings qol_weapon_slots_text_dy: PS1 pixels the text sits below the game's glyph row.");
        static const char* const colors[4] = { "White", "Yellow (equipped)", "Orange (assign)", "Dim (hint)" };
        for (int i = 0; i < 4; i++) {
            float c[3] = { pc_qol_weapon_slots_color[i][0] / 255.0f, pc_qol_weapon_slots_color[i][1] / 255.0f,
                pc_qol_weapon_slots_color[i][2] / 255.0f };
            if (ImGui::ColorEdit3(colors[i], c, ImGuiColorEditFlags_NoInputs))
                for (int k = 0; k < 3; k++)
                    pc_qol_weapon_slots_color[i][k] = (int)(c[k] * 255.0f + 0.5f);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Settings qol_weapon_slots_color%d: red green blue of the lettering (ui_text font).", i);
        }
        ImGui::TreePop();
    }
    ImGui::Combo("Battle charging", &pc_qol_skip_charging, "Off\0Skip\0");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings qol_skip_charging. Skips the hold of a spell's, an item's or a Break Art's wind-up\n"
                          "(the caster powering up): the camera's move to the caster and the name window play as\n"
                          "always, then the release starts as soon as its effect has loaded, the frames until then\n"
                          "are not shown. Nothing runs faster, and the action's outcome (damage, MP, items,\n"
                          "statuses) is the original's.");
    ImGui::Combo("Skip whose charging", &pc_qol_skip_charging_who, "Mine (Ashley's)\0All (enemies' too)\0");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings qol_skip_charging_who: only Ashley's actions, or every actor's.");
    ImGui::SliderFloat("Skipped charging: name shown", &pc_qol_skip_charging_name, 0.0f, 2.0f, "%.2f s");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings qol_skip_charging_name: the action's name window (Information option on) stays\n"
                          "up past a skipped wind-up's release until it has been shown this long, never longer than\n"
                          "the original's 2 s. 0 closes it at the release.");
    ImGui::BeginDisabled(!pc_qol_skip_charging);
    ImGui::SliderFloat("Skipped charging: my wind-up", &pc_qol_skip_charging_hold_mine, 0.0f, 1.5f, "%.2f s");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Settings qol_skip_charging_hold_mine: how much of Ashley's own wind-up hold still plays,\n"
                          "shown and at normal speed, from the camera's arrival before the skip takes the rest.\n"
                          "0 skips it all; never longer than the original's own hold.");
    ImGui::SliderFloat("Skipped charging: enemy wind-up", &pc_qol_skip_charging_hold_enemy, 0.0f, 1.5f, "%.2f s");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Settings qol_skip_charging_hold_enemy: the same for the enemies' spells and arts\n"
                          "(Skip whose charging: All). A beat to see the action coming before its release, where a\n"
                          "defence press counts (too early: FAST! / TOO FAST!). Never longer than the original's.");
    ImGui::EndDisabled();
    bool skip = pc_skip_intro != 0;
    if (ImGui::Checkbox("Skip intro (from the next start)", &skip))
        pc_skip_intro = skip;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Start at the title without the publisher and developer logos and the opening movie\n"
                          "(settings skip_intro). Later titles, such as after the idle demo, play as the original.");
    bool travel = pc_qol_fast_travel != 0;
    if (ImGui::Checkbox("Fast travel (from the first Circle of Magic)", &travel))
        pc_qol_fast_travel = travel;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings qol_fast_travel. The game's own Teleportation between the Circles found, offered\n"
                          "once the prologue is over. Its cost applies after the game's own unlock (the Lich) too;\n"
                          "off, the game's own spell is the stock game's.");
    ImGui::Combo("Travel cost", &pc_qol_fast_travel_cost, "Free\0Flat\0Scaled\0Game\0");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings qol_fast_travel_cost, before and after the game's own unlock: free, a flat MP\n"
                          "(qol_fast_travel_flat), the game's cost scaled (qol_fast_travel_scale) or the game's.");
    if (pc_qol_fast_travel_cost == PC_FT_COST_FLAT)
        ImGui::SliderInt("Flat cost (MP)", &pc_qol_fast_travel_flat, 0, 99);
    if (pc_qol_fast_travel_cost == PC_FT_COST_SCALED)
        ImGui::SliderFloat("Cost scale", &pc_qol_fast_travel_scale, 0.1f, 1.0f, "x%.2f");
    bool prompt = pc_qol_fast_travel_prompt != 0;
    if (ImGui::Checkbox("Travel prompt", &prompt))
        pc_qol_fast_travel_prompt = prompt;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings qol_fast_travel_prompt. The Travel button and \"TRAVEL\" over the game picture on a\n"
                          "Circle of Magic, with the modern UI (System > Interface; the classic look has none).");
    ImGui::Combo("Prompt anchor", &pc_qol_fast_travel_prompt_anchor,
        "Top left\0Top\0Top right\0Left\0Centre\0Right\0Bottom left\0Bottom\0Bottom right\0");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings qol_fast_travel_prompt_anchor (0-8): where in the game picture the prompt goes;\n"
                          "the prompt's same corner or edge sits there.");
    ImGui::SliderFloat("Prompt offset x", &pc_qol_fast_travel_prompt_offset_x, -0.5f, 0.5f, "%.3f");
    ImGui::SliderFloat("Prompt offset y", &pc_qol_fast_travel_prompt_offset_y, -0.5f, 0.5f, "%.3f");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings qol_fast_travel_prompt_offset_x / _y: from the anchor, in fractions of the game\n"
                          "picture's width and height (+ right and down).");
    ImGui::SliderFloat("Prompt size", &pc_qol_fast_travel_prompt_scale, 0.5f, 2.0f);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings qol_fast_travel_prompt_scale: x qol_fast_travel_prompt_size.");
    ImGui::SliderFloat("Prompt hold (s)", &pc_qol_fast_travel_prompt_seconds, 0.02f, 1.0f, "%.2f s");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings qol_fast_travel_prompt_seconds: how long the prompt stays after the field last offered\n"
                          "travel, in game seconds (a field frame is 2 or 3 fields; more in a heavy room).");
    // the prompt's look (settings; drawn like the HUD's words: ui_text_labels_font)
    bool backdrop = pc_qol_fast_travel_prompt_backdrop != 0;
    if (ImGui::Checkbox("Prompt backdrop", &backdrop))
        pc_qol_fast_travel_prompt_backdrop = backdrop;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings qol_fast_travel_prompt_backdrop: on the menus' hint plate; off (default): over the\n"
                          "picture like the HUD's own words, outlined.");
    ImGui::SliderFloat("Prompt text size", &pc_qol_fast_travel_prompt_size, 8.0f, 48.0f, "%.1f");
    ImGui::SliderFloat("Prompt outline", &pc_qol_fast_travel_prompt_stroke, 0.0f, 8.0f, "%.2f");
    ImGui::SliderFloat("Prompt stretch", &pc_qol_fast_travel_prompt_stretch, 0.0f, 2.0f,
        pc_qol_fast_travel_prompt_stretch > 0 ? "%.2f" : "the HUD labels'");
    ImGui::ColorEdit4("Prompt colour", pc_qol_fast_travel_prompt_color);
    ImGui::ColorEdit4("Prompt outline colour", pc_qol_fast_travel_prompt_stroke_color);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings qol_fast_travel_prompt_size, _stroke (layout units, 720 high), _stretch,\n"
                          "_color, _stroke_color (r g b a, 0..1).");
    ImGui::SliderFloat("Prompt icon size", &pc_ui_prompt_icon, 0.5f, 3.0f, "x%.2f");
    ImGui::SliderFloat("Prompt gap", &pc_ui_prompt_gap, 0.0f, 30.0f, "%.1f");
    ImGui::SliderFloat("Prompt tracking", &pc_ui_prompt_tracking, -0.1f, 0.5f, "%.3f");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Settings ui_prompt_icon (x the text size), ui_prompt_gap, ui_prompt_tracking (em): the\n"
                          "Travel prompt's and the menus' button hints'.");
}

extern "C" void pc_memory_card_set_path(int slot, const char* path); /* memory_card.c */
extern "C" const char* pc_memory_card_path_setting(int slot);
extern "C" void pc_memory_card_describe(int slot, char* out, unsigned size);
extern "C" int pc_save_export_card(int slot, const char* path, char* msg, unsigned size);
extern "C" int pc_save_import_card(int slot, const char* path, char* msg, unsigned size);
#include "save_picture.h"
extern "C" int pc_file_cue_extra_ms, pc_file_cue_max_ms; /* main.c: the file screens' beat after the select sound */
/* File > Memory cards...: import or export emulator saves. */
static bool show_memory_cards;
static void memory_cards_panel()
{
    static char edit[2][512], export_to[2][512], note[2][400];
    static bool editing[2];
    ImGui::TextWrapped("Game saves are versioned JSON files. Import adds saves from a legacy card. "
                       "Export writes a new card image for an emulator.");
    for (int slot = 0; slot < 2; slot++) {
        ImGui::PushID(slot);
        ImGui::SeparatorText(slot ? "Slot 2" : "Slot 1");
        char info[700];
        pc_memory_card_describe(slot, info, sizeof info);
        ImGui::TextWrapped("%s", info);
        if (!editing[slot])
            snprintf(edit[slot], sizeof edit[slot], "%s", pc_memory_card_path_setting(slot));
        ImGui::SetNextItemWidth(-ImGui::GetFontSize() * 9);
        if (ImGui::InputTextWithHint("##path", slot ? "pc/save/card2.mcd" : "pc/save/card1.mcd", edit[slot],
                sizeof edit[slot]))
            editing[slot] = true;
        ImGui::SameLine();
        if (ImGui::Button("Set import source")) {
            pc_memory_card_set_path(slot, edit[slot]);
            editing[slot] = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Default")) {
            pc_memory_card_set_path(slot, "");
            editing[slot] = false;
        }
        const char* from = *edit[slot] ? edit[slot] : slot ? "pc/save/card2.mcd" : "pc/save/card1.mcd";
        ImGui::SetNextItemWidth(-ImGui::GetFontSize() * 9);
        ImGui::InputTextWithHint("##export", slot ? "pc/save/export2.mcd" : "pc/save/export1.mcd", export_to[slot],
            sizeof export_to[slot]);
        ImGui::SameLine();
        if (ImGui::Button("Export")) {
            const char* to = *export_to[slot] ? export_to[slot] : slot ? "pc/save/export2.mcd" : "pc/save/export1.mcd";
            pc_save_export_card(slot, to, note[slot], sizeof note[slot]);
        }
        if (ImGui::Button("Import the card above")) {
            pc_save_import_card(slot, from, note[slot], sizeof note[slot]);
            editing[slot] = false;
        }
        if (*note[slot])
            ImGui::TextWrapped("%s", note[slot]);
        ImGui::PopID();
    }
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("The import source applies when the game next opens a file menu.");
    ImGui::PopStyleColor();
    ImGui::SeparatorText("Load and save sounds");
    {
        ImGui::SliderInt("Beat after the select sound (ms)", &pc_file_cue_extra_ms, 0, 1000);
        ImGui::SliderInt("Longest wait (ms)", &pc_file_cue_max_ms, 0, 5000);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Settings file_cue_extra_ms, file_cue_max_ms. A chosen file is loaded or saved once the select\n"
                              "sound has ended and the beat has passed, so the done sound is heard on its own.");
    }
    ImGui::SeparatorText("Save pictures");
    {
        bool on = pc_save_picture != 0, ashley = pc_save_picture_ashley != 0;
        if (ImGui::Checkbox("Keep a picture of the room with each save", &on))
            pc_save_picture = on;
        if (ImGui::Checkbox("Show Ashley in it", &ashley))
            pc_save_picture_ashley = ashley;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Settings save_picture, save_picture_ashley. Enemies and characters, the save point, the HUD\n"
                              "and the menu are always left out.");
        ImGui::SliderInt2("Stored size (w, h)", pc_save_picture_size, 64, 4096);
        ImGui::SliderInt("Frames drawn before the capture", &pc_save_picture_settle, 0, 30);
        ImGui::SliderInt("Capture frames allowed", &pc_save_picture_hold, 1, 600);
        ImGui::SliderInt("Still menu frames before it", &pc_save_picture_still_frames, 1, 30);
        ImGui::SliderInt("Wait for the still menu (frames)", &pc_save_picture_still_wait, 1, 600);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The capture starts once the menu's view (its fade covering the field) has stood still this many game\n"
                              "frames in a row, or when the wait runs out. Settings save_picture_still_frames, save_picture_still_wait.");
        ImGui::SliderFloat("Save point light radius", &pc_save_picture_light_radius, 64.0f, 2048.0f, "%.0f");
        ImGui::SliderFloat("Save point light removed", &pc_save_picture_light_strength, 0.0f, 1.0f, "%.2f");
        ImGui::SliderFloat("Zoom", &pc_save_picture_zoom, 0.25f, 4.0f, "x%.2f");
        ImGui::SliderFloat("Shift across", &pc_save_picture_dx, -1.0f, 1.0f, "%.2f");
        ImGui::SliderFloat("Shift down", &pc_save_picture_dy, -1.0f, 1.0f, "%.2f");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Settings save_picture_size, _hold, _light_radius, _light_strength, _zoom, _dx, _dy.");
        /* The camera each save location's picture is taken from (pc/assets/save_pictures/cameras.json; RPC save_picture_view). */
        static int location = 1;
        static char note[160];
        ImGui::SliderInt("Save location", &location, 1, 35);
        int zr[2] = { 0, 0 };
        float position[3] = {}, target[3] = {};
        float zoom = 1;
        pc_save_picture_view_get(location, &zr[0], &zr[1], position, target, &zoom);
        bool edited = false;
        edited |= ImGui::DragInt2("Room (zone, room)", zr, 0.2f, 0, 63);
        edited |= ImGui::DragFloat3("Camera position", position, 4.0f, -32768.0f, 32768.0f, "%.0f");
        edited |= ImGui::DragFloat3("Camera target", target, 4.0f, -32768.0f, 32768.0f, "%.0f");
        edited |= ImGui::DragFloat("Lens (2: half as wide)", &zoom, 0.01f, 0.25f, 8.0f, "x%.2f");
        if (edited)
            pc_save_picture_view_set(location, zr[0], zr[1], position, target, zoom);
        bool held = pc_save_picture_preview_get() != 0;
        if (ImGui::Checkbox("Look through it (the room's picture, as saved)", &held))
            pc_save_picture_preview_set(held, location);
        ImGui::SameLine();
        if (ImGui::Button("Write the cameras"))
            pc_save_picture_view_write(note, sizeof note);
        if (*note)
            ImGui::TextWrapped("%s", note);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("World units, y down. A location without a camera is pictured from the player's.");
    }
    if (ImGui::Button("Save settings"))
        pc_settings_save();
}

static void memory_cards_window()
{
    if (!show_memory_cards)
        return;
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_FirstUseEver,
        ImVec2(0.5f, 0.5f));
    /* Fixed width; the height follows the content (a long path adds lines). */
    float width = ImGui::GetFontSize() * 40;
    ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0), ImVec2(width, io.DisplaySize.y));
    rood_shell::dock_tool_window("Memory cards");
    if (ImGui::Begin("Memory cards", &show_memory_cards,
            ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize))
        memory_cards_panel();
    ImGui::End();
}

extern "C" void pc_post_panel(void); /* post_profile.cpp */
static void post_panel() { pc_post_panel(); }

static void game_panel()
{
    ImGui::SeparatorText("Game");
    if (!pc_dev_state) {
        ImGui::TextDisabled("Game state needs the battle build");
        return;
    }
    struct pc_dev_state s;
    memset(&s, 0, sizeof s);
    pc_dev_state(&s);
    ImGui::Text("Zone %d  room %d  start state %d", s.zone, s.room, s.start_state);
    ImGui::Text("Music %d (slot %d)", s.music_id, s.music_slot);
    ImGui::Text("HP %d/%d  MP %d/%d  Risk %d", s.hp, s.max_hp, s.mp, s.max_mp, s.risk);
    if (s.has_player)
        ImGui::Text("Ashley x %d  y %d  z %d  facing %d", s.x, s.y, s.z, s.facing);
    else
        ImGui::TextDisabled("No player actor");
}

static void render_panel()
{
    ImGui::SeparatorText("Native rendering");
    render_stats st;
    render_stats_get(&st);
    ImGui::Text("Native: %d lists, %d instances, %d triangles", st.lists, st.instances, st.native_triangles);
    ImGui::Text("Meshes: %d (%d polygons)", st.meshes, st.mesh_polygons);
    ImGui::Text("Native objects: %d lists, %d triangles; %d built", st.object_instances, st.object_triangles,
        st.object_meshes_built);
    ImGui::Text("Translucent: %d markers, %d polygons native", st.translucent_markers, st.translucent_polygons);
    ImGui::Text("Room blocks: %d layered lists (%d instances)", st.layered_lists, st.layered_instances);
    ImGui::Text("Drop shadows: %d markers, %d polygons native", st.shadow_markers, st.shadow_polygons);
    ImGui::Text("Particles: %d markers, %d sprites native", st.effect_markers, st.effect_polygons);
    ImGui::Text("Shadow/particle packet triangles: %d drawn, %d left to native", st.legacy_effect_triangles,
        st.skipped_effect_triangles);
    ImGui::Text("Other 3D packet triangles: %d", st.legacy_other_triangles);
    bool occlusion = pc_native_occlusion != 0;
    if (ImGui::Checkbox("Native surfaces hide packets behind them", &occlusion))
        pc_native_occlusion = occlusion;
    bool room_order = pc_native_room_order != 0;
    if (ImGui::Checkbox("PS1 order for coplanar room surfaces", &room_order))
        pc_native_room_order = room_order;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Room polygons lying on other room polygons (documents on a table, a notice on\n"
                          "a wall, a rug on the floor) paint in the PS1's ordering-table order instead of\n"
                          "z-fighting; occlusion stays per pixel beyond a small slack. Off: plain depth test.");
    bool snap = pc_vertex_snap != 0;
    if (ImGui::Checkbox("PS1 vertex snapping", &snap))
        pc_vertex_snap = snap;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("On: positions are floored to whole view units and the camera and room groups keep the\n"
                          "game's whole-unit arithmetic (the PS1's wobble of characters, rooms and the camera while\n"
                          "they move). Off: smooth, sub-unit positions end to end (vertex_snap in the settings).");
    extern float pc_native_actor_window;
    ImGui::SliderFloat("Characters in PS1 order near walls (GTE units)", &pc_native_actor_window, 0.0f, 256.0f, "%.0f");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("A character just behind a room surface (a leg behind a door's plane as it\n"
                          "stands in the doorway) shows where the PS1 painted it after that surface,\n"
                          "up to this far behind it; further, depth decides. 0: depth alone.");
    extern int pc_room_texture_lod;
    bool lod = pc_room_texture_lod != 0;
    if (ImGui::Checkbox("PS1 half-size textures in the distance", &lod))
        pc_room_texture_lod = lod;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The PS1 draws far room polygons with a half-size copy of their texture (the\n"
                          "page before). Off (default): always the full texture, crisp at any distance.");
}

static void control_panel(double frame_ms)
{
    ImGui::SeparatorText("Run control");
    bool paused = pc_rpc_is_paused();
    if (ImGui::Button(paused ? "Resume" : "Pause"))
        pc_rpc_set_paused(!paused);
    ImGui::SameLine();
    if (ImGui::Button("Step 1"))
        pc_rpc_request_step(1);
    ImGui::SameLine();
    if (ImGui::Button("Step 30"))
        pc_rpc_request_step(30);
    ImGui::Text("vsync %u  battle frame %u", pc_vsync_count(), pc_battle_frame_count());
    ImGui::Text("Present interval %.2f ms", frame_ms);
}

/* ---- the editor: menu bar, toolbar over the viewport, outliner and
 * details docked on the right; the game image fits the space left. ---- */

static void show_toggle(const char* label, int* value);
static void save_area()
{
    pc_lights_save();
}

/* Edit: Undo "<action>", Redo "<action>", Delete, and the history (click an
 * entry to go back or forward to just after it). */
static void edit_menu()
{
    const char* undo = pc_undo_name(0);
    const char* redo = pc_undo_name(1);
    char label[200];
    snprintf(label, sizeof label, undo ? "Undo %s" : "Undo", undo);
    if (ImGui::MenuItem(label, "Ctrl+Z", false, undo != nullptr))
        pc_undo_undo();
    snprintf(label, sizeof label, redo ? "Redo %s" : "Redo", redo);
    if (ImGui::MenuItem(label, "Ctrl+Y", false, redo != nullptr))
        pc_undo_redo();
    ImGui::Separator();
    bool any = !rood_selection::empty();
    if (ImGui::MenuItem("Copy", "Ctrl+C", false, any))
        rood_scene::copy_selection();
    if (ImGui::MenuItem("Paste", "Ctrl+V"))
        rood_scene::paste_clipboard();
    if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, any))
        rood_scene::duplicate_selection();
    if (ImGui::MenuItem("Delete", "Delete", false, any))
        rood_scene::delete_selection();
    rood_library::save_menu_item();
    ImGui::Separator();
    if (ImGui::MenuItem("Hide selection", "H", false, any))
        rood_scene::hide_selection();
    if (ImGui::MenuItem("Hide unselected", "Shift+H", false, any))
        rood_scene::isolate_selection();
    if (ImGui::MenuItem("Show all", "Ctrl+H", false, rood_selection::any_hidden()))
        rood_scene::unhide_all();
    int current, count = pc_undo_history(&current);
    if (ImGui::BeginMenu("Undo history", count > 0)) {
        if (ImGui::MenuItem("(the room as loaded)", nullptr, current == 0))
            pc_undo_jump(0);
        for (int i = 0; i < count; i++) {
            ImGui::PushID(i);
            bool undone = i >= current;
            if (undone)
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
            if (ImGui::MenuItem(pc_undo_entry(i), nullptr, i == current - 1))
                pc_undo_jump(i + 1);
            if (undone)
                ImGui::PopStyleColor();
            ImGui::PopID();
        }
        ImGui::EndMenu();
    }
    ImGui::TextDisabled("History: this room visit, %d steps kept", PC_UNDO_LIMIT);
}

/* File > Quit to title / Quit to desktop (quit_options.h): the question is this window's own modal (the menus'
 * are the System page's and the classic Option screen's); where nothing can be lost it quits at once. */
static int quit_menu_pick, quit_menu_ask;

static void quit_modal()
{
    if (quit_menu_pick) {
        if (pc_quit_needs_confirm(quit_menu_pick)) {
            quit_menu_ask = quit_menu_pick;
            ImGui::OpenPopup("Quit?");
        } else
            pc_quit_now(quit_menu_pick);
        quit_menu_pick = 0;
    }
    if (ImGui::BeginPopupModal("Quit?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(quit_menu_ask == PC_QUIT_TITLE ? "Quit to title?" : "Quit to desktop?");
        ImGui::TextUnformatted(pc_quit_prompt_text());
        ImGui::Separator();
        if (ImGui::Button("Yes", ImVec2(90, 0))) {
            int to = quit_menu_ask;
            ImGui::CloseCurrentPopup();
            pc_quit_now(to);
        }
        ImGui::SameLine();
        if (ImGui::Button("No", ImVec2(90, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
        if (ImGui::IsWindowAppearing())
            ImGui::SetKeyboardFocusHere(-1); /* No has the focus */
        ImGui::EndPopup();
    }
}

static void menu_bar(float* height)
{
    if (!ImGui::BeginMainMenuBar())
        return;
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("Save area", "Ctrl+S"))
            save_area();
        if (ImGui::MenuItem("Reload area"))
            pc_lights_reload();
        pc_lighting_file_menu(); /* Promote to pack (lighting_editor.cpp) */
        ImGui::Separator();
        if (ImGui::MenuItem("Save settings", "Ctrl+Shift+S"))
            pc_settings_save();
        if (ImGui::MenuItem("Reload settings"))
            pc_settings_load();
        ImGui::Separator();
        ImGui::MenuItem("Memory cards...", nullptr, &show_memory_cards);
        ImGui::Separator();
        if (ImGui::MenuItem("Quit to title"))
            quit_menu_pick = PC_QUIT_TITLE;
        if (ImGui::MenuItem("Quit to desktop"))
            quit_menu_pick = PC_QUIT_DESKTOP;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        edit_menu();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        ImGui::MenuItem("Lights and glows", nullptr, pc_lights_show());
    ImGui::MenuItem("Fog volumes", nullptr, pc_atmosphere_show_volumes());
    ImGui::MenuItem("Emitters", nullptr, rood_particles::emitters_shown_flag());
        show_toggle("Room wireframe", &pc_overlay_wire);
        show_toggle("Room points", &pc_overlay_points);
        show_toggle("Character wireframe", &pc_overlay_actor_wire);
        rood_inspect::view_mode_menu(); /* the design's view modes by name (editor_inspect.h) */
        ImGui::Separator();
        bool free_camera = pc_editor_active();
        if (ImGui::MenuItem("Free camera", "F2 / RMB", free_camera))
            pc_editor_toggle();
        ImGui::SliderFloat("UI scale", &ui_scale, 0.75f, 4.0f, "%.2fx");
        if (ImGui::IsItemDeactivatedAfterEdit())
            apply_scale();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Window")) {
        if (ImGui::MenuItem("Game"))
            rood_shell::focus_window("Game");
        if (ImGui::MenuItem("Outliner"))
            outliner_tab_request = 0, rood_shell::focus_window("Outliner");
        if (ImGui::MenuItem("Library", "Shift+1", place_tab_shown || !rood_library::docked()))
            outliner_tab_request = 1, rood_shell::focus_window(rood_library::docked() ? "Outliner" : "Library##floating");
        if (ImGui::MenuItem("Details"))
            rood_shell::focus_window("Details");
        ImGui::Separator();
        ImGui::MenuItem("Room Browser", "Ctrl+R", &pc_room_browser_open);
        if (!pc_lua_dev_replaced("material_review")) /* else the Lua window (rood.material_review) */
            ImGui::MenuItem("Material review", nullptr, &pc_material_review_open);
        if (!pc_lua_dev_replaced("materials")) /* else the Lua window (rood.materials, when on) */
            ImGui::MenuItem("Materials", nullptr, &pc_material_instances_open);
        ImGui::MenuItem("Material preview", nullptr, &pc_material_preview_open);
        ImGui::MenuItem("Cutscene", cutscene::replay_key_name().c_str(), &cutscene::window_open);
        ImGui::MenuItem("Studio", nullptr, &pc_studio_open);
        pc_lua_console_menu_item();
        pc_lua_dev_menu_items(); /* plugins' tool windows (rood.dev.window) */
        ImGui::MenuItem("Keyboard shortcuts", nullptr, &show_help);
        ImGui::Separator();
        if (ImGui::MenuItem("Command palette...", "Ctrl+Shift+P"))
            rood_shell::palette_open(true);
        if (ImGui::MenuItem("Reset layout"))
            rood_shell::reset_layout();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
            ImGui::SetTooltip("Outliner and Library left, Game centre, Details right, the tool windows tabbed below\n"
                              "(proportions: Details > Graphics > Editor shell)");
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) {
        ImGui::MenuItem("Keyboard shortcuts", nullptr, &show_help);
        ImGui::EndMenu();
    }
    ImGui::Separator();
    bool paused = pc_rpc_is_paused();
    if (ImGui::Button(paused || pc_editor_active() ? "Play" : "Pause")) {
        if (pc_editor_active())
            pc_editor_toggle(); /* back to the game camera, running */
        else
            pc_rpc_set_paused(!paused);
    }
    if (ImGui::Button("Step"))
        pc_rpc_request_step(1);
    int z, r;
    bool dirty = pc_lights_room(&z, &r);
    ImGui::TextDisabled("|  zone %d room %d%s  |  %s", z, r, dirty ? " (unsaved)" : "",
        paused ? (pc_editor_active() ? "Free camera, simulation paused" : "Simulation paused")
               : (pc_editor_active() ? "Free camera, playing" : "Playing"));
    *height = ImGui::GetWindowSize().y;
    ImGui::EndMainMenuBar();
    quit_modal();
}

/* Seeing into rooms from the free camera (room_editor.h): the game's own
 * cutaway walls for the free camera's direction, the black shells left out,
 * and the cutaway between the eye and the focus. */
static void room_view_controls()
{
    bool walls = pc_editor_game_cutaway, shells = pc_editor_hide_masks, cut = pc_editor_cutaway;
    if (ImGui::Checkbox("Cutaway walls", &walls))
        pc_editor_game_cutaway = walls;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Leave out the walls facing the camera, as the game does for its own camera");
    if (ImGui::Checkbox("Hide black shells", &shells))
        pc_editor_hide_masks = shells;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Leave out the black wall tops and outsides that mask the void around a room");
    if (ImGui::Checkbox("Cut to focus (C)", &cut))
        pc_editor_cutaway = cut;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Ghost the room surfaces between the camera and the selected light or glow (else Ashley)\n"
                          "when they hide it: drawn faint, with their edges, so the room stays in view");
    if (!pc_editor_cutaway)
        ImGui::BeginDisabled();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
    ImGui::SliderFloat("Radius", &pc_editor_cutaway_radius, 32, 2048, "%.0f", ImGuiSliderFlags_Logarithmic);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
    ImGui::SliderFloat("Ghost opacity", &pc_editor_cutaway_opacity, 0, 0.9f, "%.2f");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("How much of a cut surface still shows (dithered, edges kept); 0 cuts it away entirely");
    bool automatic = pc_editor_cutaway_auto != 0;
    if (ImGui::Checkbox("Only when the focus is hidden", &automatic))
        pc_editor_cutaway_auto = automatic;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Cut only while room surfaces hide the focus from the camera (a ray from the eye);\n"
                          "off: always cut what stands between them");
    if (!pc_editor_cutaway)
        ImGui::EndDisabled();
    if (!pc_editor_active())
        ImGui::TextDisabled("Applies to the free camera (RMB in the view or F2).");
    ImGui::Separator();
    bool whole = pc_photo_full_room != 0;
    if (ImGui::Checkbox("Photo camera sees the whole room", &whole))
        pc_photo_full_room = whole; /* (RPC photo full_room also redraws a held moment) */
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The photo mode's and the cutscene player's free camera: every group the room has\n"
                          "(no cutaway walls, no cut to focus; the black shells left out). Off: the rules above");
}

/* Outliner: the room's groups, with per-group visibility in the free
 * camera's view. */
static void room_groups_outliner(const char* filter)
{
    static pc_room_group_info groups[4096];
    int count = pc_room_editor_groups(groups, 4096);
    if (!count) {
        ImGui::TextDisabled("No room geometry");
        return;
    }
    if (ImGui::SmallButton("Show all"))
        pc_room_editor_set_hidden(-1, 0);
    ImGui::SameLine();
    ImGui::TextDisabled("free camera only");
    for (int i = 0; i < count; i++) {
        const pc_room_group_info& g = groups[i];
        char label[96];
        snprintf(label, sizeof label, "Group %d%s%s%s  (%d polys, %08x)", i, g.black ? " black shell" : "",
            g.cutaway ? " [cut]" : "", g.game_hidden ? " [room hides]" : "", g.polygons, g.flags);
        if (filter && *filter && !strstr(label, filter))
            continue;
        ImGui::PushID(i);
        bool visible = !g.hidden;
        if (ImGui::Checkbox("##visible", &visible))
            pc_room_editor_set_hidden(i, !visible);
        ImGui::SameLine();
        bool dim = g.hidden || g.game_hidden || g.cutaway || (g.black && pc_editor_hide_masks);
        if (dim)
            ImGui::TextDisabled("%s", label);
        else
            ImGui::TextUnformatted(label);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("at %d %d %d", g.position[0], g.position[1], g.position[2]);
        ImGui::PopID();
    }
}

/* ---- the toolbar: one compact row (wrapping when the view is narrow) ---- */

/* Put the next item on this row when `width` more pixels fit, else start a
 * new row. */
static void flow(float width)
{
    float spacing = ImGui::GetStyle().ItemSpacing.x;
    float right = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x;
    if (ImGui::GetItemRectMax().x + spacing + width <= right)
        ImGui::SameLine();
}
static float button_width(const char* label)
{
    return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2;
}
/* A gap between groups of tools. */
static void group_gap(float next_width)
{
    float spacing = ImGui::GetStyle().ItemSpacing.x, gap = ImGui::GetFontSize() * 0.9f;
    float right = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x;
    if (ImGui::GetItemRectMax().x + spacing + gap + next_width <= right)
        ImGui::SameLine(0, spacing + gap);
}
/* A button that shows an on/off state (highlighted when on). */
static bool toggle_button(const char* label, bool on, const char* tooltip)
{
    if (on) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    }
    bool clicked = ImGui::Button(label);
    if (on)
        ImGui::PopStyleColor(2);
    if (tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("%s", tooltip);
    return clicked;
}
static void toggle_int(const char* label, int* value, const char* tooltip)
{
    flow(button_width(label));
    if (toggle_button(label, *value != 0, tooltip))
        *value = !*value;
}

/* Snap settings (the arrow next to the snap toggles). */
static void snap_popup()
{
    ImGui::SeparatorText("Grid");
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
    ImGui::DragFloat("Move step", &pc_lights_snap_move, 1, 1, 512, "%.0f u");
    /* Quick choices, powers of two as Unreal's grid sizes. */
    static const float moves[] = { 1, 2, 4, 8, 16, 32, 64, 128 };
    for (int i = 0; i < 8; i++) {
        char label[32];
        snprintf(label, sizeof label, "%g", moves[i]);
        if (i)
            ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
        if (toggle_button(label, pc_lights_snap_move == moves[i], nullptr))
            pc_lights_snap_move = moves[i];
    }
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
    ImGui::DragFloat("Rotation step", &pc_lights_snap_angle, 1, 1, 90, "%.1f deg");
    static const float angles[] = { 1, 5, 10, 15, 22.5f, 30, 45, 90 };
    for (int i = 0; i < 8; i++) {
        char label[32];
        snprintf(label, sizeof label, "%g##angle", angles[i]);
        if (i)
            ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
        if (toggle_button(label, pc_lights_snap_angle == angles[i], nullptr))
            pc_lights_snap_angle = angles[i];
    }
    ImGui::SeparatorText("Points and edges");
    bool mid = pc_snap_midpoint != 0;
    if (ImGui::Checkbox("Edge midpoints", &mid))
        pc_snap_midpoint = mid;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Edge snapping prefers an edge's midpoint near the cursor");
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
    ImGui::SliderFloat("Search radius", &pc_snap_radius, 4, 48, "%.0f px");
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
    ImGui::SliderFloat("Highlight radius", &pc_snap_highlight, 8, 512, "%.0f u", ImGuiSliderFlags_Logarithmic);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Points this close to the snapped one light up, brighter the nearer they are");
    bool show = pc_overlay_snap_show != 0;
    if (ImGui::Checkbox("Show points and edges while snapping", &show))
        pc_overlay_snap_show = show;
    ImGui::SeparatorText("Surface");
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
    ImGui::DragFloat("Offset along normal", &pc_snap_offset, 1, 0, 1024, "%.0f u");
    ImGui::TextDisabled("Hold V while dragging: toggle point snapping.\nHold Ctrl while dragging: invert grid snapping.");
}

static void show_toggle(const char* label, int* value)
{
    bool on = *value != 0;
    if (ImGui::MenuItem(label, nullptr, &on))
        *value = on;
}
/* The Show dropdown: what the viewport draws over the picture. */
static void show_popup()
{
    ImGui::MenuItem("Lights and glows", nullptr, pc_lights_show());
    ImGui::MenuItem("Fog volumes", nullptr, pc_atmosphere_show_volumes());
    ImGui::MenuItem("Emitters", nullptr, rood_particles::emitters_shown_flag());
    show_toggle("Room wireframe", &pc_overlay_wire);
    show_toggle("Room points", &pc_overlay_points);
    show_toggle("Character wireframe", &pc_overlay_actor_wire);
    ImGui::Separator();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
    ImGui::SliderFloat("Hidden lines", &pc_overlay_occluded, 0, 1, "%.2f");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Opacity of edges and points behind other surfaces (0 hides them)");
}

static void toolbar(float x, float y, float w, float* height)
{
    ImGui::SetNextWindowPos(ImVec2(x, y));
    ImGui::SetNextWindowSize(ImVec2(w, 0));
    ImGui::Begin("##toolbar", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove
            | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings
            | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoDocking);
    float em = ImGui::GetFontSize();
    /* Undo and redo (curved arrows, as Unreal's toolbar). */
    for (int redo = 0; redo < 2; redo++) {
        const char* name = pc_undo_name(redo);
        if (redo)
            ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::BeginDisabled(name == nullptr);
        float side = ImGui::GetFrameHeight();
        bool clicked = ImGui::Button(redo ? "##redo" : "##undo", ImVec2(side, side));
        ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
        ImU32 col = ImGui::GetColorU32(ImGuiCol_Text);
        ImDrawList* d = ImGui::GetWindowDrawList();
        ImVec2 c((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f + side * 0.08f);
        float r = side * 0.26f, s = redo ? 1.0f : -1.0f;
        /* An arc over the top, ending in an arrowhead pointing down-out. */
        d->PathArcTo(c, r, 3.14159265f * (redo ? 1.05f : -0.05f), 3.14159265f * (redo ? 2.0f : -1.0f), 12);
        d->PathStroke(col, 0, side * 0.09f);
        ImVec2 tip(c.x + s * r, c.y + side * 0.06f);
        d->AddTriangleFilled(ImVec2(tip.x - side * 0.14f, tip.y - side * 0.06f), ImVec2(tip.x + side * 0.14f, tip.y - side * 0.06f),
            ImVec2(tip.x, tip.y + side * 0.14f), col);
        ImGui::EndDisabled();
        if (clicked)
            redo ? pc_undo_redo() : pc_undo_undo();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
            if (name)
                ImGui::SetTooltip(redo ? "Redo %s (Ctrl+Y)" : "Undo %s (Ctrl+Z)", name);
            else
                ImGui::SetTooltip(redo ? "Nothing to redo" : "Nothing to undo");
        }
    }
    /* Place: UE's quick add (a menu of lights and actors, placed at the
     * view's centre); the Library drags them anywhere. */
    group_gap(button_width("+ Place"));
    if (toggle_button("+ Place", place_tab_shown, "Add a light or light actor at the view's centre;\n"
                                                  "or drag one from the Library (beside the Outliner)"))
        ImGui::OpenPopup("place menu");
    if (ImGui::BeginPopup("place menu")) {
        if (ImGui::MenuItem("Open the Library (drag into the view)"))
            outliner_tab_request = 1;
        pc_lights_place_menu();
        ImGui::Separator();
        if (ImGui::MenuItem("Rect light on a window..."))
            rood_fit::arm(rood_selection::Ref());
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
            ImGui::SetTooltip("Click a window pane in the view: a rect light its size, in front of it, facing out");
        if (ImGui::BeginMenu("Fit to window options")) {
            rood_fit::options();
            ImGui::EndMenu();
        }
        ImGui::EndPopup();
    }
    /* Rooms: the Room Browser (go to any room to light it). */
    flow(button_width("Rooms"));
    if (toggle_button("Rooms", pc_room_browser_open, "Room Browser (Ctrl+R): every zone and room; go to one to light it"))
        pc_room_browser_open = !pc_room_browser_open;
    /* Light fixture: click a lantern, candle or torch (room polygons or its
     * glow) to give it a light; the arrow lights every fixture in the room. */
    bool* fixture = pc_lights_fixture_mode();
    flow(button_width("Light fixture"));
    if (toggle_button("Light fixture", *fixture, "Light fixture tool (L lights the one under the cursor):\n"
                                                 "click a lantern, candle or torch to put a light at its flame"))
        *fixture = !*fixture;
    flow(ImGui::GetFrameHeight());
    if (ImGui::ArrowButton("##fixturemenu", ImGuiDir_Down))
        ImGui::OpenPopup("fixture menu");
    if (ImGui::BeginPopup("fixture menu")) {
        if (ImGui::MenuItem("Light all fixtures in room..."))
            pc_lights_light_all_fixtures();
        ImGui::EndPopup();
    }
    /* Transform. */
    int* op = pc_lights_gizmo_operation();
    group_gap(button_width("Move"));
    if (toggle_button("Move", *op == 0, "Move tool (W)"))
        *op = 0;
    flow(button_width("Rotate"));
    if (toggle_button("Rotate", *op == 1, "Rotate tool (E): aims spot and rect lights"))
        *op = 1;
    flow(button_width("Scale"));
    if (toggle_button("Scale", *op == 2,
            "Scale tool (R): a light's reach (point, spot) or size and reach (rect), a light actor's size (its lights\n"
            "and their radii with it), a fog volume's size. Never brightness."))
        *op = 2;
    flow(button_width("Local"));
    if (toggle_button(pc_lights_gizmo_space ? "Local" : "World", pc_lights_gizmo_space != 0,
            "Move and rotate along the world's axes or the object's own (scale is always the object's)"))
        pc_lights_gizmo_space = !pc_lights_gizmo_space;
    /* Snapping. */
    group_gap(button_width("Grid"));
    if (toggle_button("Grid", pc_lights_snap != 0, "Snap moves and rotations to the grid (Ctrl while dragging inverts)"))
        pc_lights_snap = !pc_lights_snap;
    flow(em * 3.2f);
    ImGui::SetNextItemWidth(em * 3.2f);
    ImGui::DragFloat("##snapmove", &pc_lights_snap_move, 1, 1, 512, "%.0f");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("Grid step (world units); rotation step in the snap settings");
    toggle_int("Point", &pc_snap_point, "Snap to room points (vertices) near the cursor\nHold V while dragging to toggle");
    toggle_int("Edge", &pc_snap_edge, "Snap to the nearest point on a room edge (midpoints: snap settings)");
    toggle_int("Surface", &pc_snap_surface, "Drag along room surfaces, held off them along the normal");
    flow(ImGui::GetFrameHeight());
    if (ImGui::ArrowButton("##snapsettings", ImGuiDir_Down))
        ImGui::OpenPopup("snap settings");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("Snap settings");
    if (ImGui::BeginPopup("snap settings")) {
        snap_popup();
        ImGui::EndPopup();
    }
    /* View mode (0-5, the present shader's view_mode), then the path
     * tracer's buffers and depth, and the baked shadow (view_mode 11). */
    group_gap(em * 9);
    ImGui::SetNextItemWidth(em * 9);
    int show = pc_gl_show_depth ? 9 : pc_gi_debug ? 5 + pc_gi_debug : pc_gl_view_mode == 11 ? 10 : pc_gl_view_mode;
    if (ImGui::Combo("##view", &show,
            "Lit\0Unlit\0Lighting only\0Base colour (textures)\0Vertex colours\0World normals\0"
            "Indirect light\0Shadow visibility\0Baked light visibility\0Depth\0Baked shadow\0")) {
        pc_gl_view_mode = show <= 5 ? show : show == 10 ? 11 : 0;
        pc_gi_debug = show >= 6 && show <= 8 ? show - 5 : 0;
        pc_gl_show_depth = show == 9;
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("View mode");
    float show_width = button_width("Show") + ImGui::GetFrameHeight();
    flow(show_width);
    ImGui::SetNextItemWidth(show_width);
    if (ImGui::BeginCombo("##show", "Show", ImGuiComboFlags_HeightLarge)) {
        show_popup();
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("Lights, room wireframe and points, character wireframe");
    float rooms_width = button_width("See into rooms") + ImGui::GetFrameHeight();
    flow(rooms_width);
    ImGui::SetNextItemWidth(rooms_width);
    if (ImGui::BeginCombo("##rooms", "See into rooms", ImGuiComboFlags_HeightLarge)) {
        room_view_controls();
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("Free camera: cutaway walls, black shells, cut to focus");
    /* Lighting quality: Original / Low / Medium / High / Ultra / Custom
     * (every setting: Details > Graphics > Lighting quality). */
    group_gap(ImGui::CalcTextSize("Lighting").x + ImGui::GetStyle().ItemSpacing.x + em * 6.5f);
    pc_lighting_toolbar();
    group_gap(button_width("Inspect"));
    if (toggle_button("Inspect", *pc_lights_probe_mode(), "Inspect (I): click the view to probe a surface"))
        *pc_lights_probe_mode() = !*pc_lights_probe_mode();
    flow(button_width("?"));
    if (ImGui::Button("?"))
        show_help = !show_help;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("Keyboard shortcuts (Help menu)");
    *height = ImGui::GetWindowSize().y;
    ImGui::End();
}

/* Help > Keyboard shortcuts: every binding, searchable. */
static void help_window()
{
    if (!show_help)
        return;
    static const char* const shortcuts[][3] = {
        { "Editor", "Esc / F1", "Open or close the editor" },
        { "Editor", "F2", "Free camera on or off (opens the editor)" },
        { "Editor", "Ctrl+S", "Save area (this room's lights and settings: your user layer)" },
        { "Editor", "Ctrl+R", "Room Browser: every zone and room; go to one" },
        { "Editor", "Ctrl+Z", "Undo (Edit menu: the action's name; the history covers this room visit)" },
        { "Editor", "Ctrl+Y / Ctrl+Shift+Z", "Redo" },
        { "Editor", "Delete / Backspace", "Delete the selection (lights, light actors, fog volumes)" },
        { "Editor", "Ctrl+C / Ctrl+V", "Copy the selection / paste it where it was copied (lighting items as text)" },
        { "Editor", "Ctrl+D", "Duplicate the selection (64 units along x; the copies are selected)" },
        { "Editor", "H / Shift+H / Ctrl+H", "Hide the selection / hide everything else / show everything (editor only)" },
        { "Details", "Middle-drag (number)", "Value ladder: up/down picks steps of 10, 1, 0.1, 0.01; left/right adds them; Esc cancels" },
        { "Details", "Reset arrow", "Back to the default, or the preset's or prefab's value" },
        { "Details", "Lock", "Keep Details on its object while you select others" },
        { "Fields", "Click (number)", "Type a value (a drag scrubs it); sliders: double-click or Ctrl+click" },
        { "Fields", "Enter / Tab", "Commit the value / commit and move to the next field" },
        { "Fields", "Esc (typing)", "Cancel the edit (the editor stays open); no shortcut fires while typing" },
        { "Editor", "Ctrl+Shift+S", "Save settings (pc/user/settings.cfg)" },
        { "Editor", "Ctrl+Shift+P", "Command palette: every command by name (panels, tools, menu items, plugins'); Enter runs" },
        { "Editor", "Drag a panel's tab", "Dock it beside or over another panel, or float it; Window > Reset layout puts the default back" },
        { "Camera", "RMB drag", "Look (starts the free camera from the game camera)" },
        { "Camera", "RMB + W A S D", "Fly" },
        { "Camera", "RMB + Q / E", "Fly down / up" },
        { "Camera", "RMB + Shift", "Fly faster" },
        { "Camera", "RMB + wheel", "Flight speed" },
        { "Camera", "Alt + LMB drag", "Orbit" },
        { "Camera", "MMB drag", "Pan" },
        { "Camera", "F", "Frame the selection (a light, actor, glow or fog volume)" },
        { "Select", "Click", "Select a light, light actor (its icon or any of its lights), glow or fog volume (inside its outline)" },
        { "Select", "Shift+click / Ctrl+click", "Add to the selection / add or take out (the view and the Outliner)" },
        { "Select", "Drag on empty space", "Box select lights, light actors and fog volumes (Shift adds, Ctrl toggles); it may start in a fog volume" },
        { "Lights", "Shift+click (empty)", "Move the selected light or actor to the surface (or the snapped point or edge)" },
        { "Lights", "Ctrl+click (empty)", "Add the Library item (a point light by default) at the surface (or the snapped point or edge); in an unselected fog volume too" },
        { "Lights", "Ctrl+click (a glow)", "Place the Library item at the surface there (a selected glow is taken out of the selection instead)" },
        { "Lights", "Alt + drag gizmo", "Duplicate the light or actor (the copy stays behind)" },
        { "Fixtures", "L", "Light the fixture under the cursor (lantern, candle, torch: room polygons or its glow)" },
        { "Fixtures", "Click (Light fixture tool)", "Light the clicked fixture: an actor at its flame, its polygons casting no shadow from it" },
        { "Fixtures", "Light fixture > Light all", "Lights for every flame in the room, to review and add" },
        { "Place", "Drag from the Library", "Place a light, light actor, fixture or fog volume on the surface where it is dropped (snapping as set; a preview follows)" },
        { "Place", "Esc (dragging)", "Cancel the drag (dropping off the view cancels too)" },
        { "Place", "Double-click in the Library", "Place at the surface under the view's centre" },
        { "Place", "Shift+1", "Show the Library (List / Grid, Pop out / Dock on its toolbar; the star: a favourite)" },
        { "Tools", "W", "Move tool" },
        { "Tools", "E", "Rotate tool (aim spot and rect lights, turn actors)" },
        { "Tools", "R", "Scale tool: a light's reach or size, a light actor's size (its lights and radii with it), a fog volume's size; never brightness" },
        { "Tools", "World / Local (toolbar)", "Move and rotate along the world's axes or the object's own; scale is always the object's" },
        { "Tools", "I", "Inspect: click the view to probe a surface" },
        { "Handles", "Drag the ring", "The selected light's or sun's intensity: doubles every 100 pixels to the right" },
        { "Handles", "Drag a dot", "Radius, range, cone, inner cone, a rect's edges (Alt: both edges), barn doors" },
        { "Tools", "Fit to window (a rect light's Details, + Place)", "Click a window pane: the rect light takes its size and sits in front of it, facing out; Esc cancels" },
        { "Handles", "A fog volume's ring / dot / swatch", "Density (doubles every 100 pixels to the right), the soft edge (the inner outline: drag out for a harder edge), its colour" },
        { "Handles", "Ctrl / Shift while dragging", "Fine steps / round values; the value shows by the pointer; Esc puts it back" },
        { "Handles", "Ring's top dot", "A point light's shadows on or off" },
        { "Handles", "Swatch", "The colour popover: Kelvin and tint, a hue wheel, the room's palette, recent colours, eyedropper, Hex / RGB" },
        { "Handles", "Spot's crosshair, then a click", "Aim the spot at the clicked surface (Esc stops)" },
        { "Handles", "Sun: drag its disc", "Its direction across the sky dome (azimuth and elevation)" },
        { "View", "C", "Cut to focus on or off: surfaces hiding the selection (else Ashley) are drawn as ghosts" },
        { "Snapping", "V (hold)", "Toggle point snapping while dragging; shows the snap target under the cursor" },
        { "Snapping", "Ctrl (hold, dragging)", "Invert grid snapping" },
    };
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_FirstUseEver,
        ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 46, ImGui::GetFontSize() * 30), ImGuiCond_FirstUseEver);
    rood_shell::dock_tool_window("Keyboard shortcuts");
    if (!ImGui::Begin("Keyboard shortcuts", &show_help, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return;
    }
    static ImGuiTextFilter filter;
    if (ImGui::IsWindowAppearing())
        ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputTextWithHint("##filter", "Search shortcuts (keys or actions)", filter.InputBuf,
            IM_ARRAYSIZE(filter.InputBuf)))
        filter.Build();
    if (ImGui::BeginTable("shortcuts", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupColumn("Context", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 5);
        ImGui::TableSetupColumn("Keys", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 11);
        ImGui::TableSetupColumn("Action");
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableHeadersRow();
        for (const auto& row : shortcuts) {
            char line[256];
            snprintf(line, sizeof line, "%s %s %s", row[0], row[1], row[2]);
            if (!filter.PassFilter(line))
                continue;
            ImGui::TableNextRow();
            for (int c = 0; c < 3; c++) {
                ImGui::TableNextColumn();
                if (c == 0)
                    ImGui::TextDisabled("%s", row[c]);
                else
                    ImGui::TextWrapped("%s", row[c]);
            }
        }
        ImGui::EndTable();
    }
    ImGui::End();
}

static void outliner(float x, float y, float w, float h)
{
    (void)x, (void)y, (void)w, (void)h; /* a docked panel now (editor_shell.cpp): the layout places it */
    ImGui::Begin("Outliner", nullptr, ImGuiWindowFlags_NoCollapse);
    /* The Outliner and the Library (UE's Place Actors, with every kind of thing to place). */
    place_tab_shown = false;
    if (ImGui::BeginTabBar("outliner tabs")) {
        ImGuiTabItemFlags outliner_flags = outliner_tab_request == 0 ? ImGuiTabItemFlags_SetSelected : 0;
        ImGuiTabItemFlags place_flags = outliner_tab_request == 1 ? ImGuiTabItemFlags_SetSelected : 0;
        outliner_tab_request = -1;
        if (ImGui::BeginTabItem("Outliner", nullptr, outliner_flags)) {
            static char filter[64];
            ImGui::SetNextItemWidth(-1);
            if (focus_search_request) {
                focus_search_request = false;
                ImGui::SetKeyboardFocusHere();
            }
            ImGui::InputTextWithHint("##search", "Search", filter, sizeof filter);
            ImGui::BeginChild("##outliner rows");
            /* A selection made elsewhere opens its section (its row is then
             * scrolled to: editor_scene.cpp row_drawn). */
            if (rood_scene::scroll_due(rood_selection::KIND_LIGHT, rood_selection::KIND_ACTOR))
                ImGui::SetNextItemOpen(true);
            if (ImGui::TreeNodeEx("Lights and actors (this room)", ImGuiTreeNodeFlags_DefaultOpen)) {
                pc_lights_outliner(filter);
                ImGui::TreePop();
            }
            if (pc_gl_compute || (&pc_vk_active && pc_vk_active)) {
                if (rood_scene::scroll_due(rood_selection::KIND_GLOW))
                    ImGui::SetNextItemOpen(true);
                if (ImGui::TreeNodeEx("Glows (from the game)", ImGuiTreeNodeFlags_DefaultOpen)) {
                    pc_lights_glows_outliner(filter);
                    ImGui::TreePop();
                }
            }
            if (rood_scene::scroll_due(rood_selection::KIND_VOLUME))
                ImGui::SetNextItemOpen(true);
            if (ImGui::TreeNodeEx("Fog volumes (this room)", ImGuiTreeNodeFlags_DefaultOpen)) {
                rood_atmo::outliner(filter);
                ImGui::TreePop();
            }
            if (rood_scene::scroll_due(rood_selection::KIND_EMITTER))
                ImGui::SetNextItemOpen(true);
            if (ImGui::TreeNodeEx("Emitters (this room)", ImGuiTreeNodeFlags_DefaultOpen)) {
                rood_particles::outliner(filter);
                ImGui::TreePop();
            }
            if (rood_scene::scroll_due(rood_selection::KIND_SURFACE, rood_selection::KIND_MODEL))
                ImGui::SetNextItemOpen(true);
            if (ImGui::TreeNodeEx("Surfaces and models (this room)", ImGuiTreeNodeFlags_DefaultOpen)) {
                rood_inspect::outliner(filter);
                ImGui::TreePop();
            }
            if (ImGui::TreeNodeEx("Room groups")) {
                room_groups_outliner(filter);
                ImGui::TreePop();
            }
            /* Right-click: the selection's menu (as Edit's). */
            if (ImGui::BeginPopupContextWindow("outliner menu")) {
                bool any = !rood_selection::empty();
                if (ImGui::MenuItem("Copy", "Ctrl+C", false, any))
                    rood_scene::copy_selection();
                if (ImGui::MenuItem("Paste", "Ctrl+V"))
                    rood_scene::paste_clipboard();
                if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, any))
                    rood_scene::duplicate_selection();
                if (ImGui::MenuItem("Delete", "Delete", false, any))
                    rood_scene::delete_selection();
                ImGui::Separator();
                rood_library::save_menu_item();
                ImGui::EndPopup();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        /* The Library (editor_library.cpp): this tab, or its own window when popped out. */
        if (rood_library::docked() && ImGui::BeginTabItem("Library", nullptr, place_flags)) {
            place_tab_shown = true;
            rood_library::panel();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

static void details(float x, float y, float w, float h, double frame_ms)
{
    (void)x, (void)y, (void)w, (void)h; /* a docked panel now (editor_shell.cpp) */
    ImGui::Begin("Details", nullptr, ImGuiWindowFlags_NoCollapse);
    ImGui::PushItemWidth(-ImGui::GetFontSize() * 13);
    ImGuiTabItemFlags select[TAB_COUNT] = {};
    /* Selection follows you: a new selection shows in Details, unless Details
     * is locked or the change came from Details itself or from undo. */
    static unsigned seen_serial;
    if (rood_selection::serial() != seen_serial) {
        seen_serial = rood_selection::serial();
        rood_selection::Source s = rood_selection::last_source();
        if (!rood_selection::empty() && !rood_selection::locked() && s != rood_selection::FROM_DETAILS
            && s != rood_selection::FROM_UNDO)
            details_tab_request = TAB_DETAILS;
    }
    if (details_tab_request >= 0)
        select[details_tab_request] = ImGuiTabItemFlags_SetSelected;
    details_tab_request = -1;
    if (ImGui::BeginTabBar("details")) {
        if (ImGui::BeginTabItem("Details", nullptr, select[TAB_DETAILS])) {
            details_tab_shown = TAB_DETAILS;
            rood_details::draw();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Lighting", nullptr, select[TAB_LIGHTING])) {
            details_tab_shown = TAB_LIGHTING;
            ImGui::SeparatorText("This room");
            if (pc_room_settings_page("Lighting"))
                pc_lights_mark_dirty();
            if (ImGui::TreeNodeEx("Game glows by kind", 0)) {
                ImGui::TextDisabled("Fixtures and magic glows are also listed one by one in the Outliner;\n"
                                    "effects (attacks, spells, sparks) only as a kind.");
                if (pc_room_settings_page("Glows"))
                    pc_lights_mark_dirty();
                ImGui::TreePop();
            }
            if (ImGui::TreeNodeEx("Key light", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::TextDisabled("A soft directional light that shows the maps' relief (Graphics > Lighting quality\n"
                                    "> Materials: key_light, key_light_strength). Rooms open to the sky have their own defaults.");
                if (pc_room_settings_page("Key light"))
                    pc_lights_mark_dirty();
                ImGui::TreePop();
            }
            ImGui::TextDisabled("Highlighted values override the project default for this room.");
            if (ImGui::Button("Save area"))
                save_area();
            ImGui::SameLine();
            if (ImGui::Button("Reload area"))
                pc_lights_reload();
            ImGui::TextWrapped("%s", pc_lights_status());
            ImGui::SeparatorText("All rooms");
            pc_lights_global_settings();
            if (pc_hw_active) {
                ImGui::SeparatorText("Quality");
                pc_lighting_toolbar();
                ImGui::TextDisabled("Every setting: Graphics tab > Lighting quality");
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Inspector", nullptr, select[TAB_INSPECTOR])) {
            details_tab_shown = TAB_INSPECTOR;
            pc_lights_inspector();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Atmosphere", nullptr, select[TAB_ATMOSPHERE])) {
            details_tab_shown = TAB_ATMOSPHERE;
            pc_environment_page(); /* marks the room dirty itself */
            ImGui::SeparatorText("Haze (this room)");
            if (pc_room_settings_page("Atmosphere"))
                pc_lights_mark_dirty();
            if (ImGui::Button("Save area"))
                save_area();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Post-processing", nullptr, select[TAB_POST])) {
            details_tab_shown = TAB_POST;
            post_panel();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Graphics", nullptr, select[TAB_GRAPHICS])) {
            details_tab_shown = TAB_GRAPHICS;
            if (ImGui::Button("Save settings"))
                pc_settings_save();
            ImGui::SameLine();
            if (ImGui::Button("Reload settings"))
                pc_settings_load();
            ImGui::TextWrapped("%s", pc_settings_status());
            if (pc_hw_active && ImGui::CollapsingHeader("Lighting quality", ImGuiTreeNodeFlags_DefaultOpen))
                pc_lighting_panel();
            if (ImGui::CollapsingHeader("Display and rendering", ImGuiTreeNodeFlags_DefaultOpen))
                graphics_panel();
            if (pc_hw_active && ImGui::CollapsingHeader("Occlusion (see-through walls)"))
                occlusion_panel();
            if (pc_hw_active && ImGui::CollapsingHeader("Rim light (characters)"))
                actor_rim_panel();
#ifdef ROOD_VULKAN
            if (pc_vk_on() && ImGui::CollapsingHeader("Shader hot reload"))
                shader_reload_panel();
#endif
            rood_details::kind_section("menu_model_light", "Menu model light"); /* ui/menu_light_kind.cpp */
            if (ImGui::CollapsingHeader("Editor shell"))
                rood_shell::settings_panel();
            if (ImGui::CollapsingHeader("Controls")) {
                camera_stick_panel();
                look_panel();
                analog_panel();
                sound_banks_panel();
                button_roles_panel();
            }
            if (ImGui::CollapsingHeader("Gameplay"))
                gameplay_panel();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Emissive", nullptr, select[TAB_EMISSIVE])) {
            details_tab_shown = TAB_EMISSIVE;
            pc_emissive_panel(); /* emissive_editor.cpp: glowing textures */
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Material", nullptr, select[TAB_MATERIAL])) {
            details_tab_shown = TAB_MATERIAL;
            pc_material_panel(); /* material_editor.cpp: roughness, specular, metal */
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Diagnostics", nullptr, select[TAB_DIAGNOSTICS])) {
            details_tab_shown = TAB_DIAGNOSTICS;
            if (pc_hw_active)
                pc_editor_panel();
            if (pc_hw_active)
                render_panel();
            game_panel();
            control_panel(frame_ms);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::PopItemWidth();
    ImGui::End();
}

/* The editor's shortcuts that work wherever the pointer is (the Outliner
 * too): save, undo / redo, delete, hide, copy / paste / duplicate. */
static void editor_shortcuts()
{
    ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
        if (io.KeyShift)
            pc_settings_save();
        else
            save_area();
    }
    /* The Material review's window, when it has the keyboard, takes Ctrl+Z
     * (its decisions' undo) and H (its highlight). */
    bool review = pc_material_review_keys() || pc_lua_dev_keys(); /* or a Lua tool window's (keys = true) */
    /* The command palette: Ctrl+Shift+P (editor_shell.cpp). */
    if (io.KeyCtrl && io.KeyShift && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_P, false))
        rood_shell::palette_toggle();
    /* Undo: Ctrl+Z; redo: Ctrl+Y or Ctrl+Shift+Z (held: repeats). */
    if (io.KeyCtrl && !io.KeyAlt && !review) {
        if (ImGui::IsKeyPressed(ImGuiKey_Z, true))
            io.KeyShift ? pc_undo_redo() : pc_undo_undo();
        else if (ImGui::IsKeyPressed(ImGuiKey_Y, true))
            pc_undo_redo();
    }
    /* Delete (or Backspace) deletes the selection, wherever the pointer is
     * (the Outliner too), as long as nothing is being typed. */
    if (!io.KeyCtrl && !io.KeyAlt
        && (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)))
        rood_scene::delete_selection();
    /* Hiding, wherever the pointer is (editor state, never saved in the room):
     * H the selection, Shift+H everything else, Ctrl+H shows everything. */
    if (!io.KeyAlt && !review && ImGui::IsKeyPressed(ImGuiKey_H, false)) {
        if (io.KeyCtrl)
            rood_scene::unhide_all();
        else if (io.KeyShift)
            rood_scene::isolate_selection();
        else
            rood_scene::hide_selection();
    }
    /* Copy, paste (where it was copied), duplicate (64 units along x). */
    if (io.KeyCtrl && !io.KeyAlt && !io.KeyShift) {
        if (ImGui::IsKeyPressed(ImGuiKey_C, false))
            rood_scene::copy_selection();
        if (ImGui::IsKeyPressed(ImGuiKey_V, false))
            rood_scene::paste_clipboard();
        if (ImGui::IsKeyPressed(ImGuiKey_D, false))
            rood_scene::duplicate_selection();
    }
}

/* Editor shortcuts. None fires while a field is being typed in (a number,
 * a name, a search: the keys are its text, Escape cancels it, Ctrl+Z is its
 * own undo) or while the camera flies; the view's tools only with the
 * pointer over the view. */
static void viewport_keys()
{
    ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || ImGui::IsAnyItemActive()) /* typing, or a slider or button held */
        return;
    /* Flying the camera (right mouse held in the view): the keys are WASD/QE
     * and their modifiers, never editor shortcuts (Ctrl+D would duplicate). */
    bool flying = (!pc_editor_photo_camera() && pc_editor_flying()) || pc_cutscene_camera_flying();
    if (!flying)
        editor_shortcuts();
    if (io.WantCaptureMouse)
        return;
    /* Right mouse in the game view: fly from the game camera (as in UE);
     * the free camera stays until Play. */
    float mx = io.MousePos.x, my = io.MousePos.y;
    /* The modern menus over the game picture have the pointer there. */
    bool in_view = mx >= pc_gl_view[0] && my >= pc_gl_view[1] && mx < pc_gl_view[0] + pc_gl_view[2]
        && my < pc_gl_view[1] + pc_gl_view[3] && !pc_ui_shell_wants_mouse();
    if (!pc_editor_active() && in_view && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && pc_hw_active)
        pc_editor_toggle();
    if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) /* WASD fly, not shortcuts */
        return;
    if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_W, false))
        *pc_lights_gizmo_operation() = 0;
    if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_E, false))
        *pc_lights_gizmo_operation() = 1;
    if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_R, false)) /* Ctrl+R is the Room Browser */
        *pc_lights_gizmo_operation() = 2;
    if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_I, false))
        *pc_lights_probe_mode() = !*pc_lights_probe_mode();
    if (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_1, false))
        outliner_tab_request = 1;
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_R, false))
        pc_room_browser_open = !pc_room_browser_open;
    if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_L, false) && in_view)
        pc_lights_light_fixture(mx, my);
    if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C, false) && in_view)
        pc_editor_cutaway = !pc_editor_cutaway; /* See into rooms > Cut to focus */
}

/* Passes of the twice-a-second file poll below (RPC status polls.files): a
 * test that edited a file waits for the next pass instead of guessing. */
extern "C" unsigned pc_file_polls;
unsigned pc_file_polls;

// Draw the overlay over the presented frame (call before swapping buffers).
/* photo.cpp (rood.ui.hide, rood.post format): the overlay and the HUD hidden for a clean frame (given
 * back when the plugin lets go), and the format's bars over the picture. */
extern "C" int pc_photo_hide_overlay(void) __attribute__((weak));
extern "C" int pc_photo_hide_hud(void) __attribute__((weak));
extern "C" void pc_photo_format_draw(void) __attribute__((weak));

/* The Vulkan overlay, built on the game thread for the present about to be requested (present_header.c, after the header's values are
 * copied): the window's size as the last present left it, and a copy of the draw data for the renderer. */
extern "C" void pc_vk_window_size(int* w, int* h);
extern "C" void pc_vk_overlay_snapshot(void);
extern "C" void pc_vk_overlay_phases_begin(const void* menus, int count);
extern "C" void pc_vk_overlay_snapshot_phase(const void* menus, int k);
extern "C" int pc_present_modern_phases(void); /* project_settings.cpp: ui_modern_phases */
extern "C" void pc_overlay_frame(int width, int height);
/* The modern menus at the display's rate: the pictures a field the last build asked for (1: the build alone), and
 * how far (seconds) the menus' glides have already run past that build's time, which the next build's step leaves out. */
static int modern_phases = 1;
static double modern_ahead;
extern "C" void pc_overlay_build(void)
{
#ifdef ROOD_VULKAN
    int w = 0, h = 0;
    pc_vk_window_size(&w, &h);
    uint64_t cost = pc_cost_begin();
    modern_phases = 1;
    if (w > 0 && h > 0)
        pc_overlay_frame(w, h);
    pc_vk_overlay_snapshot();
    /* The menus again, visual only, at k / n of the game's field on, each a
     * picture the presenter shows for the images nearest that time (vk_overlay.cpp pc_vk_overlay_render). */
    int n = modern_phases;
    pc_vk_overlay_phases_begin(n > 1 && pc_ui_draw_phasable() ? pc_ui_draw_own_list() : nullptr, n);
    if (n > 1 && pc_ui_draw_phasable()) {
        double field = pc_window_ui_field_delta ? pc_window_ui_field_delta() : pc_clock_seconds(1);
        float step = (float)(field / n);
        for (int k = 1; k < n; k++) {
            if (!pc_ui_draw_phase(step))
                break;
            pc_vk_overlay_snapshot_phase(pc_ui_draw_own_list(), k);
            modern_ahead += step;
        }
    }
    pc_cost_end(PC_COST_OVERLAY, cost);
#endif
}
extern "C" void pc_overlay_frame(int width, int height)
{
    if (!active)
        return;
    struct HiddenOverlay { /* (visible as the player left it, after this frame) */
        bool on, saved;
        HiddenOverlay() : on(pc_photo_hide_overlay && pc_photo_hide_overlay()), saved(visible)
        {
            if (on)
                visible = false;
        }
        ~HiddenOverlay()
        {
            if (on)
                visible = saved;
        }
    } hidden_overlay;
    bool hide_hud = pc_photo_hide_hud && pc_photo_hide_hud();
    ImGuiIO& io = ImGui::GetIO();
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    double t = now.tv_sec + now.tv_nsec * 1e-9;
    double dt = last_time > 0 ? t - last_time : 1.0 / 60;
    last_time = t;
    if (applied_scale == 0.0f)
        apply_scale();
    /* Data changed on disk (settings, room files) takes effect live. */
    static double last_poll;
    if (t - last_poll > 0.5) {
        last_poll = t;
        pc_settings_poll();
        if (pc_watch_files()) { /* (watch_files: the room's lighting files, prefabs, fixtures, emitters, fog presets) */
            pc_lights_poll();
            pc_particles_assets_poll(); /* emitter assets (pc/assets/emitters) */
            pc_fog_presets_poll(); /* fog presets (pc/assets/environment/fog_presets.json, yours) */
        } else
            pc_lights_packs_poll(); /* (the lighting packs are a setting: no look at the files) */
        pc_file_polls++;
    }
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        pc_vk_overlay_new_frame();
    else
#endif
        ImGui_ImplOpenGL3_NewFrame();
    platform_frame();
    io.DeltaTime = dt > 0 ? (float)dt : 1.0f / 60;
    io.DisplaySize = ImVec2((float)width, (float)height);
    io.DisplayFramebufferScale = ImVec2(1, 1);
    ImGui::NewFrame();
    ImGuizmo::BeginFrame();
    pc_lua_frame(dt); /* every presented image, real time */
    if (clear_focus_request) { /* RPC editor_input {focus "none"} */
        clear_focus_request = false;
        ImGui::ClearActiveID();
        ImGui::SetWindowFocus(nullptr);
    }
    pc_cutscene_camera_input();
    if (pc_editor_active()) {
        if (!pc_editor_photo_camera())
            pc_editor_input();
        if (!hidden_overlay.on)
            pc_editor_grid();
    }
    update_relative_mouse();
    /* The undo history's base: the state before the panels run (only while
     * the editor shows: gameplay pays nothing; RPC edits commit themselves). */
    static bool was_visible;
    if (visible && !was_visible)
        pc_undo_rebase();
    was_visible = visible;
    if (visible) {
        rood_scene::frame(); /* the selection follows the room's objects (editor_scene.cpp) */
        pc_undo_frame_begin();
    }
    pc_room_browser_frame(); /* a warp arriving: the free camera and pause come back */
    pc_material_review_frame(); /* the Material review's preview and highlight follow its window */
    if (visible) {
        float bar = 0, tools = 0;
        menu_bar(&bar);
        toolbar(0, bar, (float)width, &tools);
        /* The workspace (editor_shell.cpp): the dock space below the toolbar; the Game panel's
         * rectangle is the picture's inset (pc_gl_inset), the Outliner and Details dock around it. */
        rood_shell::frame(bar + tools, (float)width, (float)height);
        rood_shell::game_panel();
        outliner(0, 0, 0, 0);
        details(0, 0, 0, 0, dt * 1000.0);
        rood_library::window(); /* the Library when popped out */
        if (pc_hw_active)
            pc_lights_viewport();
        viewport_keys();
        rood_colour::draw(); /* the colour popover (editor_colour.cpp) */
        rood_details::ladder_frame(); /* a value ladder being dragged (editor_details.cpp) */
        pc_lights_editor_windows();
        pc_room_browser_window();
        if (!pc_lua_dev_replaced("material_review"))
            pc_material_review_window();
        if (!pc_lua_dev_replaced("materials"))
            pc_material_instances_window(); /* material_instances.cpp: masters and instances */
        pc_material_preview_window(); /* material_preview.cpp: the shaded sphere */
        pc_cutscene_window();
        pc_studio_window(); /* studio.cpp: the model studio */
        help_window();
        memory_cards_window();
        pc_lua_console_window();
        pc_lua_dev_windows(); /* plugins' tool windows (lua_dev_tools.cpp) */
        rood_shell::palette_frame(); /* the command palette, over everything of the editor's */
        /* What the panels changed becomes a transaction (once released). */
        pc_undo_frame_end();
    } else {
        rood_shell::closed(); /* the picture fills the window (pc_gl_inset zero) */
    }
    pc_studio_overlay();
    if (pc_photo_format_draw)
        pc_photo_format_draw(); /* the photo format's bars (the background: under everything else) */
    if (!visible && !hide_hud)
        pc_fast_travel_prompt_hud(); /* (before the pass: a claimed prompt is drawn by it) */
    if (!hide_hud) {
        pc_savestate_notice_hud(); /* the save state slots' notice, the same way */
        pc_weapon_slots_text_draw();
        pc_hud_frame(); /* HUD elements plugins claim (pc/src/hud): over the picture, under the menus */
    }
    double ui_dt = pc_window_ui_present_delta ? pc_window_ui_present_delta() : 0;
    /* The menus' step is the game's vsyncs since the last build (Vulkan): a present that runs no vsync (a paused redraw, an RPC's
     * picture) steps nothing, so the menus' clock and glides are the same however often the picture was presented. */
    static unsigned menu_vsync;
    static bool menu_built;
    const unsigned vsync_now = pc_vsync_count();
    const bool menu_redraw = menu_built && vsync_now == menu_vsync;
#ifdef ROOD_VULKAN
    if (pc_vk_on() && pc_window_ui_field_delta)
        ui_dt = menu_redraw ? 0.0 : pc_window_ui_field_delta() * (menu_built ? (double)(vsync_now - menu_vsync) : 1.0);
#endif
    menu_built = true, menu_vsync = vsync_now;
    float menu_dt = (float)(ui_dt > 0 || menu_redraw ? ui_dt : dt);
    int menu_phases = 1;
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        /* The menus in a list of their own (attached below, where the background list drew them), drawn again
         * between this build and the next (pc_overlay_build); their glides ran on by modern_ahead already. A redraw draws no
         * phases (they would step the glides again) and leaves modern_ahead for the next vsync's build. */
        menu_phases = pc_present_modern_phases();
        if (!menu_redraw) {
            if (menu_phases > 1)
                menu_dt = menu_dt > (float)modern_ahead ? menu_dt - (float)modern_ahead : 0.0f;
            modern_ahead = 0;
        }
        modern_phases = menu_redraw ? 1 : menu_phases;
    }
#endif
    pc_ui_draw_frame_ex(menu_dt, menu_phases > 1); /* modern menus over the game picture */
    pc_option_peek_draw(); /* the Option pages' preview: the row and its value, small, over the live view */
    if (!hide_hud)
        pc_savestate_notice_draw(); /* the save state slots' notice, unless a plugin drew it (the HUD pass) */
    if (!visible && !hide_hud)
        pc_fast_travel_prompt_draw(); /* the Travel prompt on a Circle of Magic (not over the editor) */
    pc_hud_panels((float)dt, pc_gl_view[2], pc_gl_view[3]); /* plugins' panels (a photo mode's card): over everything but the editor's */
    shell_text_input();
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        shader_error_banner();
#endif
    ImGui::Render();
    if (menu_phases > 1)
        pc_ui_draw_attach(); /* (the menus' own list, after the background one) */
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        return; /* vk_present.c records the draw data (pc_vk_overlay_render) */
#endif
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

/* The command registry (editor_commands.h): what the menus, toolbar and shortcuts do, by name, for
 * the command palette (Ctrl+Shift+P), the Window menu and RPC editor_command. Plugins add theirs
 * with rood.dev.command. */
extern "C" bool* pc_lua_console_open_flag(void);
static void register_commands()
{
    using rood_commands::Command;
    auto add = [](const char* id, const char* title, const char* category, const char* shortcut, std::function<void()> run,
                   std::function<bool()> enabled = nullptr, std::function<bool()> checked = nullptr) {
        Command c;
        c.id = id, c.title = title, c.category = category, c.shortcut = shortcut;
        c.run = std::move(run), c.enabled = std::move(enabled), c.checked = std::move(checked);
        rood_commands::add(c);
    };
    auto flag = [](int* v) { return [v] { return *v != 0; }; };
    auto toggle_flag = [](int* v) { return [v] { *v = !*v; }; };
    rood_inspect::register_commands(); /* view.mode.<name> */
    auto bflag = [](bool* v) { return [v] { return *v; }; };
    auto toggle_bflag = [](bool* v) { return [v] { *v = !*v; }; };
    /* File */
    add("file.save_area", "Save area", "File", "Ctrl+S", [] { save_area(); });
    add("file.reload_area", "Reload area", "File", "", [] { pc_lights_reload(); });
    add("file.save_settings", "Save settings", "File", "Ctrl+Shift+S", [] { pc_settings_save(); });
    add("file.reload_settings", "Reload settings", "File", "", [] { pc_settings_load(); });
    add("file.quit_title", "Quit to title", "File", "", [] { quit_menu_pick = PC_QUIT_TITLE; });
    add("file.quit_desktop", "Quit to desktop", "File", "", [] { quit_menu_pick = PC_QUIT_DESKTOP; });
    /* Edit */
    add("edit.undo", "Undo", "Edit", "Ctrl+Z", [] { pc_undo_undo(); }, [] { return pc_undo_name(0) != nullptr; });
    add("edit.redo", "Redo", "Edit", "Ctrl+Y", [] { pc_undo_redo(); }, [] { return pc_undo_name(1) != nullptr; });
    auto any = [] { return !rood_selection::empty(); };
    add("edit.copy", "Copy", "Edit", "Ctrl+C", [] { rood_scene::copy_selection(); }, any);
    add("edit.paste", "Paste", "Edit", "Ctrl+V", [] { rood_scene::paste_clipboard(); });
    add("edit.duplicate", "Duplicate", "Edit", "Ctrl+D", [] { rood_scene::duplicate_selection(); }, any);
    add("edit.delete", "Delete", "Edit", "Delete", [] { rood_scene::delete_selection(); }, any);
    add("edit.hide", "Hide the selection", "Edit", "H", [] { rood_scene::hide_selection(); }, any);
    add("edit.isolate", "Hide everything else", "Edit", "Shift+H", [] { rood_scene::isolate_selection(); }, any);
    add("edit.unhide_all", "Show everything", "Edit", "Ctrl+H", [] { rood_scene::unhide_all(); });
    /* View */
    add("view.lights", "Lights and glows", "View", "", toggle_bflag(pc_lights_show()), nullptr, bflag(pc_lights_show()));
    add("view.fog_volumes", "Fog volumes", "View", "", toggle_bflag(pc_atmosphere_show_volumes()), nullptr,
        bflag(pc_atmosphere_show_volumes()));
    add("view.emitters", "Emitters", "View", "", toggle_bflag(rood_particles::emitters_shown_flag()), nullptr,
        bflag(rood_particles::emitters_shown_flag()));
    add("view.room_wireframe", "Room wireframe", "View", "", toggle_flag(&pc_overlay_wire), nullptr, flag(&pc_overlay_wire));
    add("view.room_points", "Room points", "View", "", toggle_flag(&pc_overlay_points), nullptr, flag(&pc_overlay_points));
    add("view.character_wireframe", "Character wireframe", "View", "", toggle_flag(&pc_overlay_actor_wire), nullptr,
        flag(&pc_overlay_actor_wire));
    add("view.free_camera", "Free camera", "View", "F2", [] { pc_editor_toggle(); }, nullptr, [] { return pc_editor_active() != 0; });
    add("view.cut_to_focus", "Cut to focus", "View", "C", toggle_flag(&pc_editor_cutaway), nullptr, flag(&pc_editor_cutaway));
    add("view.play_pause", "Play / Pause", "View", "", [] {
        if (pc_editor_active())
            pc_editor_toggle();
        else
            pc_rpc_set_paused(!pc_rpc_is_paused());
    });
    add("view.step", "Step one frame", "View", "", [] { pc_rpc_request_step(1); });
    static const char* const modes[] = { "Lit", "Unlit", "Lighting only", "Base colour (textures)", "Vertex colours",
        "World normals", "Indirect light", "Shadow visibility", "Baked light visibility", "Depth", "Baked shadow" };
    for (int i = 0; i < 11; i++) {
        char id[48], title[64];
        snprintf(id, sizeof id, "view.mode.%d", i);
        snprintf(title, sizeof title, "View mode: %s", modes[i]);
        add(id, title, "View", "", [i] {
            pc_gl_view_mode = i <= 5 ? i : i == 10 ? 11 : 0;
            pc_gi_debug = i >= 6 && i <= 8 ? i - 5 : 0;
            pc_gl_show_depth = i == 9;
        }, nullptr, [i] {
            int show = pc_gl_show_depth ? 9 : pc_gi_debug ? 5 + pc_gi_debug : pc_gl_view_mode == 11 ? 10 : pc_gl_view_mode;
            return show == i;
        });
    }
    /* Window */
    add("window.outliner", "Outliner", "Window", "", [] { outliner_tab_request = 0; rood_shell::focus_window("Outliner"); });
    add("window.library", "Library", "Window", "Shift+1", [] {
        outliner_tab_request = 1;
        rood_shell::focus_window(rood_library::docked() ? "Outliner" : "Library##floating");
    });
    add("window.details", "Details", "Window", "", [] { rood_shell::focus_window("Details"); });
    for (int i = 0; i < TAB_COUNT; i++) {
        static const char* const titles[TAB_COUNT] = { "Details", "Lighting", "Inspector", "Atmosphere", "Post-processing",
            "Graphics", "Emissive", "Material", "Diagnostics" };
        char id[48], title[64];
        snprintf(id, sizeof id, "window.details.%s", details_tabs[i]);
        snprintf(title, sizeof title, "Details: %s tab", titles[i]);
        add(id, title, "Window", "", [i] { details_tab_request = i; rood_shell::focus_window("Details"); });
    }
    add("window.room_browser", "Room Browser", "Window", "Ctrl+R", [] {
        pc_room_browser_open = !pc_room_browser_open;
        if (pc_room_browser_open)
            rood_shell::focus_window("Room Browser");
    }, nullptr, bflag(&pc_room_browser_open));
    add("window.studio", "Studio", "Window", "", [] {
        pc_studio_open = !pc_studio_open;
        if (pc_studio_open)
            rood_shell::focus_window("Studio");
    }, nullptr, bflag(&pc_studio_open));
    add("window.material_review", "Material review", "Window", "", [] {
        pc_material_review_open = !pc_material_review_open;
        if (pc_material_review_open)
            rood_shell::focus_window("Material review");
    }, [] { return !pc_lua_dev_replaced("material_review"); }, bflag(&pc_material_review_open));
    add("window.materials", "Materials", "Window", "", [] {
        pc_material_instances_open = !pc_material_instances_open;
        if (pc_material_instances_open)
            rood_shell::focus_window("Materials");
    }, [] { return !pc_lua_dev_replaced("materials"); }, bflag(&pc_material_instances_open));
    add("window.material_preview", "Material preview", "Window", "", [] {
        pc_material_preview_open = !pc_material_preview_open;
        if (pc_material_preview_open)
            rood_shell::focus_window("Material preview");
    }, nullptr, bflag(&pc_material_preview_open));
    add("window.cutscene", "Cutscene", "Window", "", [] {
        cutscene::window_open = !cutscene::window_open;
        if (cutscene::window_open)
            rood_shell::focus_window("Cutscene");
    }, nullptr, bflag(&cutscene::window_open));
    add("window.lua_console", "Lua console", "Window", "", [] {
        bool* open = pc_lua_console_open_flag();
        *open = !*open;
        if (*open)
            rood_shell::focus_window("Lua console");
    }, nullptr, [] { return *pc_lua_console_open_flag(); });
    add("window.keyboard_shortcuts", "Keyboard shortcuts", "Window", "", [] {
        show_help = !show_help;
        if (show_help)
            rood_shell::focus_window("Keyboard shortcuts");
    }, nullptr, bflag(&show_help));
    add("window.memory_cards", "Memory cards", "Window", "", [] {
        show_memory_cards = !show_memory_cards;
        if (show_memory_cards)
            rood_shell::focus_window("Memory cards");
    }, nullptr, bflag(&show_memory_cards));
    /* Tools (the toolbar) */
    int* op = pc_lights_gizmo_operation();
    add("tool.move", "Move tool", "Tools", "W", [op] { *op = 0; }, nullptr, [op] { return *op == 0; });
    add("tool.rotate", "Rotate tool", "Tools", "E", [op] { *op = 1; }, nullptr, [op] { return *op == 1; });
    add("tool.scale", "Scale tool", "Tools", "R", [op] { *op = 2; }, nullptr, [op] { return *op == 2; });
    add("tool.local_space", "Local / World space", "Tools", "", toggle_flag(&pc_lights_gizmo_space), nullptr,
        flag(&pc_lights_gizmo_space));
    add("tool.inspect", "Inspect (probe a surface)", "Tools", "I", toggle_bflag(pc_lights_probe_mode()), nullptr,
        bflag(pc_lights_probe_mode()));
    add("tool.light_fixture", "Light fixture tool", "Tools", "", toggle_bflag(pc_lights_fixture_mode()), nullptr,
        bflag(pc_lights_fixture_mode()));
    add("tool.light_all_fixtures", "Light all fixtures in room...", "Tools", "", [] { pc_lights_light_all_fixtures(); });
    add("tool.fit_rect_to_window", "Rect light on a window...", "Tools", "", [] { rood_fit::arm(rood_selection::Ref()); });
    add("tool.snap_grid", "Snap to grid", "Tools", "", toggle_flag(&pc_lights_snap), nullptr, flag(&pc_lights_snap));
    add("tool.snap_point", "Snap to room points", "Tools", "", toggle_flag(&pc_snap_point), nullptr, flag(&pc_snap_point));
    add("tool.snap_edge", "Snap to room edges", "Tools", "", toggle_flag(&pc_snap_edge), nullptr, flag(&pc_snap_edge));
    add("tool.snap_surface", "Snap to surfaces", "Tools", "", toggle_flag(&pc_snap_surface), nullptr, flag(&pc_snap_surface));
    /* Help */
    add("help.shortcuts", "Keyboard shortcuts", "Help", "", [] { show_help = true; rood_shell::focus_window("Keyboard shortcuts"); });
}

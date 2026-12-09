// The photo mode foundation, the host side (photo.h; pc/docs/Extensions.md "Photo mode
// foundation"; the Lua side: pc/src/lua/lua_api_photo.cpp and lua_photo_*.cpp): the pause and its
// renders, the RPC, what the parts share (photo_internal.h); the capabilities' own parts are
// photo_camera.cpp, photo_ui.cpp, photo_capture.cpp and photo_input.cpp.
//
// The game is held at a vsync boundary. Camera and layer changes redraw
// the displayed scene, and release restores the original presentation.
#include "photo.h"
#include "studio.h"

#include "photo_internal.h"
#include "photo_view.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <string>
#include <vector>

#include "hud/game_query.h"

extern "C" {
void pc_audio_frame(void) __attribute__((weak));               /* audio_libspu.c: a vsync's sound */
void pc_audio_output_duck(float gain) __attribute__((weak));   /* audio_output.c */
int pc_audio_device_clocked(void) __attribute__((weak));       /* audio_output.c: the audio thread runs the sound */
void pc_audio_pause(int on) __attribute__((weak));
unsigned pc_vsync_count(void);
unsigned pc_battle_frame_count(void) __attribute__((weak));
extern "C" void pc_hwc_resync(void) __attribute__((weak)); /* hw_cmd.c: the renderer rebuilt from the game's VRAM (a request) */
int pc_hw_photo_mark(void) __attribute__((weak));
int pc_hw_photo_prepare(int require_scene) __attribute__((weak));
int pc_hw_photo_restore(void) __attribute__((weak));
void pc_hw_photo_drop(void) __attribute__((weak));
extern int pc_hw_active __attribute__((weak));
extern int pc_game_phase __attribute__((weak)); /* boot_runtime.c: 1 title, 2 attract demo */
extern unsigned int vs_battle_screenTransitionStep __attribute__((weak));
extern int vs_battle_screenTransitionAlpha __attribute__((weak));
extern int vs_battle_screenTransitionSpeed __attribute__((weak));
int pc_hw_photo_has_displayed_room(void) __attribute__((weak));
int pc_memory_card_busy(void) __attribute__((weak));                      /* memory_card.c: a card file open */
int pc_ui_data_visible(void) __attribute__((weak));                       /* the modern save screen */
}

namespace {
enum Phase { RUNNING, ASKED, HELD };
const char* const PHASES[] = { "running", "asked", "held" };
Phase phase = RUNNING;
std::vector<std::string> pausers;
bool redraw_wanted;  /* a render asked for */
bool restore_wanted; /* camera finish restores the presentation even if another owner still pauses */
bool studio_presented;
bool view_captured;
unsigned held_vsync, renders;
double last_render_ms;
std::string last_error;

/* ---- the sound while held (pc_photo_pause_audio) ---- */
struct AudioWish {
    std::string owner;
    int mode;
    float gain;
};
std::vector<AudioWish> audio_wishes;
double audio_next;          /* when the next sound vsync is due (0: not started) */
unsigned audio_vsyncs;      /* sound vsyncs run while held (RPC photo) */
constexpr double SOUND_VSYNC = 1001.0 / 60000.0;
int audio_mode(float* gain)
{
    int mode = PC_PHOTO_AUDIO_KEEP;
    *gain = 1;
    for (const std::string& o : pausers) {
        int m = PC_PHOTO_AUDIO_STOP;
        float g = 1;
        for (const AudioWish& w : audio_wishes)
            if (w.owner == o)
                m = w.mode, g = w.gain;
        mode = std::min(mode, m);
        if (m == PC_PHOTO_AUDIO_DUCK)
            *gain = std::min(*gain, g);
    }
    if (mode != PC_PHOTO_AUDIO_DUCK)
        *gain = 1;
    return pausers.empty() ? PC_PHOTO_AUDIO_STOP : mode;
}
/* The audio device has its own clock. Otherwise keep the held game's
 * sound running at its normal rate when a pause owner requests it. */
void audio_pump()
{
    float gain;
    int mode = audio_mode(&gain);
    if (pc_audio_output_duck)
        pc_audio_output_duck(mode == PC_PHOTO_AUDIO_DUCK ? gain : 1);
    if (pc_audio_device_clocked && pc_audio_device_clocked()) {
        pc_audio_pause(mode == PC_PHOTO_AUDIO_STOP);
        return;
    }
    double now = photo::now_seconds();
    if (mode == PC_PHOTO_AUDIO_STOP || !pc_audio_frame) {
        audio_next = 0;
        return;
    }
    if (audio_next == 0 || now - audio_next > 0.25)
        audio_next = now;
    for (int n = 0; n < 8 && now >= audio_next; n++) {
        pc_audio_frame();
        audio_next += SOUND_VSYNC;
        ++audio_vsyncs;
    }
}

bool studio_hold()
{
    return photo::contains(pausers, "studio");
}

/* What makes holding the game unsafe now ("" none). */
std::string unsafe()
{
    if (pc_memory_card_busy && pc_memory_card_busy())
        return "memory card I/O in progress";
    if (pc_ui_data_visible && pc_ui_data_visible())
        return "the save screen is open (memory card I/O)";
    if (&pc_game_phase && pc_game_phase != 0)
        return ""; /* the title, an attract demo: nothing loads under a hold */
    pc_game_query q;
    memset(&q, 0, sizeof q);
    if (pc_game_query_fill) {
        pc_game_query_fill(&q);
        if (!q.field)
            return "loading (no room)";
    }
    if (&vs_battle_screenTransitionStep && vs_battle_screenTransitionStep != 0) {
        // At the first outgoing fade step the game has drawn at alpha zero.
        // The renderer can still hold the whole displayed room at this boundary.
        // Later steps may have covered the room or begun swapping its assets.
        const auto step = vs_battle_screenTransitionStep;
        if ((step != 1 && step != 2) || !&vs_battle_screenTransitionAlpha
            || !&vs_battle_screenTransitionSpeed || vs_battle_screenTransitionSpeed <= 0
            || vs_battle_screenTransitionAlpha > vs_battle_screenTransitionSpeed
            || !pc_hw_photo_has_displayed_room || !pc_hw_photo_has_displayed_room())
            return "a room transition without a complete pre-transition presentation";
    }
    return "";
}

/* ---- notices: what was taken back from an owner without its asking ---- */
struct Notice {
    std::string owner, what, reason;
};
std::deque<Notice> notices;
} // namespace

/* ------------------------------------------------------------ what the parts share */

std::vector<photo::Part>& photo::parts()
{
    static auto* list = new std::vector<Part>();
    return *list;
}
double photo::now_seconds()
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}
void photo::copy_out(char* out, int size, const std::string& text)
{
    if (out && size > 0)
        snprintf(out, (size_t)size, "%s", text.c_str());
}
bool photo::contains(const std::vector<std::string>& v, const std::string& s)
{
    return std::find(v.begin(), v.end(), s) != v.end();
}
void photo::notify(const std::string& owner, const char* what, const char* reason)
{
    if (notices.size() < 64)
        notices.push_back({ owner, what, reason });
    fprintf(stderr, "[photo] %s: %s released (%s)\n", owner.c_str(), what, reason);
}
bool photo::json_int(const char* json, const char* key, int* out)
{
    std::string quoted = std::string("\"") + key + "\"";
    const char* p = json ? strstr(json, quoted.c_str()) : nullptr;
    if (!p || !(p = strchr(p + quoted.size(), ':')))
        return false;
    *out = atoi(p + 1);
    return true;
}
std::string photo::json_quote(const std::string& s)
{
    std::string out = "\"";
    for (char c : s)
        out += c == '"' || c == '\\' ? '\'' : c;
    return out + "\"";
}
bool photo::paused() { return phase != RUNNING; }
bool photo::settled() { return phase == RUNNING || (phase == HELD && !redraw_wanted && !restore_wanted); }
unsigned photo::game_frames() { return pc_battle_frame_count ? pc_battle_frame_count() : 0; }

using photo::contains;
using photo::copy_out;
using photo::now_seconds;

/* ------------------------------------------------------------ the poll (dev_rpc.c) */

extern "C" int pc_photo_holding(void) { return phase == HELD; }
extern "C" int pc_photo_restoring(void) { return restore_wanted; }
extern "C" const char* pc_photo_last_error(void) { return last_error.c_str(); }

extern "C" int pc_photo_prepare_view(void)
{
    if (restore_wanted)
        return 0;
    if (!pc_hw_photo_prepare || !pc_hw_photo_prepare(!studio_hold()))
        return 0;
    return 1;
}

extern "C" void pc_photo_restore_view(void)
{
    restore_wanted = true;
    redraw_wanted = false;
}

extern "C" void pc_photo_state_replaced(void)
{
    char owner[256];
    bool had_camera = pc_photo_camera_owner(owner, sizeof owner) != 0;
    if (had_camera) {
        pc_photo_camera_finish(owner);
        photo::notify(owner, "camera", "the game's state was replaced");
    }
    if (studio_hold())
        pc_photo_release("studio");
    restore_wanted = studio_presented = false;
    view_captured = false;
    // Called after guest memory changes, before hardware resync. Numeric vsync
    // equality is not identity: seeking to another mark at M also invalidates
    // the old image. Preserve other plugins' holds, but never restore that image.
    if (pc_hw_photo_drop)
        pc_hw_photo_drop();
    redraw_wanted = !pausers.empty() && (had_camera || redraw_wanted);
    held_vsync = pc_vsync_count();
    audio_next = 0;
}

static void redraw_failed()
{
    char owner[256];
    if (pc_photo_camera_owner(owner, sizeof owner)) {
        pc_photo_camera_finish(owner);
        photo::notify(owner, "camera", last_error.c_str());
    }
    redraw_wanted = false;
    if (!view_captured) {
        // No borrowed image was drawn: undo ownership, not the original picture.
        restore_wanted = false;
        if (pc_hw_photo_drop)
            pc_hw_photo_drop();
    }
}

extern "C" void pc_photo_poll(void)
{
    if (phase == ASKED) {
        if (pausers.empty()) {
            phase = RUNNING;
            restore_wanted = redraw_wanted = false;
            view_captured = false;
            if (pc_hw_photo_drop)
                pc_hw_photo_drop();
            return;
        }
        if (!unsafe().empty())
            return;
        phase = HELD;
        held_vsync = pc_vsync_count();
        audio_next = 0;
        audio_vsyncs = 0;
        fprintf(stderr, "[photo] held at vsync %u (%s)\n", held_vsync, pausers.front().c_str());
    }
    if (phase != HELD)
        return;
    if (pc_vsync_count() != held_vsync) {
        /* Another state replaced the held one (a save state loaded, the RPC's rewind): held there now. */
        fprintf(stderr, "[photo] the game's state was replaced (vsync %u, held %u): held there\n", pc_vsync_count(),
            held_vsync);
        pc_photo_state_replaced();
    }
    // The game is held at M, but its last presentation may be M-1. Restore
    // that renderer checkpoint rather than running M again with no camera
    // override (which produces a different camera and picture).
    const bool redraw_layers = restore_wanted && !pausers.empty() && pc_photo_ui_hidden();
    if (redraw_layers && !studio_presented) {
        restore_wanted = false;
        redraw_wanted = true;
    }
    if (restore_wanted || (pausers.empty() && view_captured)) {
        if (view_captured) {
            double started = now_seconds();
            if (!pc_hw_photo_restore || !pc_hw_photo_restore()) {
                last_error = "cannot restore the original presentation: renderer configuration changed";
                fprintf(stderr, "[photo] %s\n", last_error.c_str());
                if (pc_hwc_resync)
                    pc_hwc_resync();
            } else {
                // Compatibility: renders counts completed presentation updates,
                // including a restore (zero simulated game vsyncs).
                ++renders;
                last_render_ms = (now_seconds() - started) * 1000;
            }
        }
        if (pc_hw_photo_drop)
            pc_hw_photo_drop();
        view_captured = false;
        restore_wanted = studio_presented = false;
        redraw_wanted = redraw_layers;
    }
    if (pausers.empty() && !redraw_wanted) {
        phase = RUNNING;
        redraw_wanted = false;
        audio_next = 0;
        if (pc_audio_pause)
            pc_audio_pause(0);
        if (pc_audio_output_duck)
            pc_audio_output_duck(1);
        view_captured = false;
        if (pc_hw_photo_drop)
            pc_hw_photo_drop();
        fprintf(stderr, "[photo] resumed at vsync %u\n", pc_vsync_count());
        return;
    }
    audio_pump();
    for (const photo::Part& p : photo::parts())
        if (p.idle && !redraw_wanted)
            p.idle();
    if (!redraw_wanted)
        return;
    redraw_wanted = false;
    if (!(&pc_hw_active && pc_hw_active)) {
        last_error = "a render needs the hardware renderer";
        redraw_failed();
        return;
    }
    char camera[128];
    if (!view_captured) {
        if (!pc_hw_photo_mark || !pc_hw_photo_mark()) {
            last_error = "cannot keep the presented image";
            redraw_failed();
            return;
        }
        view_captured = true;
    }
    double started = now_seconds();
    photo_view view = {};
    const bool studio = studio_hold();
    if (!studio && pc_photo_camera_owner(camera, sizeof camera)) {
        if (!pc_editor_photo_view(&view)) {
            last_error = "cannot prepare the moved view";
            redraw_failed();
            return;
        }
    } else
        view.hidden_layers = pc_photo_ui_hidden();
    if (!(studio ? pc_studio_held_present() : pc_hw_photo_present(&view))) {
        last_error = "cannot draw the retained scene";
        if (studio)
            pc_photo_release("studio");
        redraw_failed();
        return;
    }
    studio_presented = studio;
    last_error.clear();
    last_render_ms = (now_seconds() - started) * 1000;
    ++renders;
}

extern "C" int pc_photo_rpc(const char* params, char* out, int size)
{
    for (const photo::Part& p : photo::parts())
        if (p.params)
            p.params(params);
    float audio_gain_now;
    std::string owners;
    for (const std::string& o : pausers)
        owners += (owners.empty() ? "" : ",") + photo::json_quote(o);
    char head[512];
    snprintf(head, sizeof head,
        "{\"phase\":\"%s\",\"owners\":[%s],\"held_vsync\":%u,\"renders\":%u,\"last_render_ms\":%.2f,"
        "\"audio_vsyncs\":%u,\"audio\":%d,\"redraw_wanted\":%s,\"error\":%s",
        PHASES[phase], owners.c_str(), held_vsync, renders, last_render_ms,
        audio_vsyncs, audio_mode(&audio_gain_now), redraw_wanted ? "true" : "false",
        photo::json_quote(last_error).c_str());
    std::string reply = head;
    for (const photo::Part& p : photo::parts())
        if (p.json)
            p.json(reply);
    reply += "}";
    if ((int)reply.size() >= size)
        return -1;
    memcpy(out, reply.c_str(), reply.size() + 1);
    return 0;
}

/* ------------------------------------------------------------ pause */

extern "C" int pc_photo_pause(const char* owner, char* why, int size)
{
    if (contains(pausers, owner))
        return 0;
    if (phase == RUNNING) {
        std::string reason = unsafe();
        if (!reason.empty()) {
            copy_out(why, size, "cannot pause now: " + reason);
            return -1;
        }
        phase = ASKED;
    }
    pausers.push_back(owner);
    return 0;
}
extern "C" void pc_photo_resume(const char* owner)
{
    pc_photo_pause_audio(owner, PC_PHOTO_AUDIO_STOP, 1);
    pausers.erase(std::remove(pausers.begin(), pausers.end(), owner), pausers.end());
    if (pausers.empty() && phase == ASKED) {
        phase = RUNNING;
        restore_wanted = redraw_wanted = false;
        view_captured = false;
        if (pc_hw_photo_drop)
            pc_hw_photo_drop();
    }
}
extern "C" void pc_photo_pause_audio(const char* owner, int mode, float gain)
{
    audio_wishes.erase(std::remove_if(audio_wishes.begin(), audio_wishes.end(),
                           [&](const AudioWish& w) { return w.owner == owner; }),
        audio_wishes.end());
    if (mode != PC_PHOTO_AUDIO_STOP)
        audio_wishes.push_back({ owner, mode, std::max(0.0f, std::min(1.0f, gain)) });
}
extern "C" int pc_photo_paused(void) { return phase != RUNNING; }
extern "C" void pc_photo_redraw(void)
{
    if (phase == ASKED || phase == HELD)
        redraw_wanted = true;
}

/* ------------------------------------------------------------ everything an owner holds */

extern "C" void pc_photo_release(const char* owner)
{
    std::string o = owner;
    for (const photo::Part& p : photo::parts())
        p.release(o);
    pc_photo_resume(owner);
}
extern "C" void pc_photo_release_all(void)
{
    std::vector<std::string> owners = pausers;
    for (const photo::Part& p : photo::parts())
        p.owners(owners);
    std::sort(owners.begin(), owners.end());
    owners.erase(std::unique(owners.begin(), owners.end()), owners.end());
    for (const std::string& o : owners) {
        photo::notify(o, "everything", "released by the safety (Escape, Start) or an engine reload");
        pc_photo_release(o.c_str());
    }
}
extern "C" void pc_photo_engine_unload(void)
{
    pc_photo_release_all();
    if (view_captured && pc_hw_photo_restore)
        pc_hw_photo_restore();
    if (pc_hw_photo_drop)
        pc_hw_photo_drop();
    restore_wanted = false;
    view_captured = false;
    for (const photo::Part& p : photo::parts())
        p.reset();
    phase = RUNNING;
    pausers.clear();
    audio_wishes.clear();
    audio_next = 0;
    if (pc_audio_output_duck)
        pc_audio_output_duck(1);
    redraw_wanted = false;
}

/* Lua (lua_api_photo.cpp): what was taken back without the owner asking. */
extern "C" int pc_photo_notice_next(char* owner, int owner_size, char* what, int what_size, char* reason,
    int reason_size)
{
    if (notices.empty())
        return 0;
    copy_out(owner, owner_size, notices.front().owner);
    copy_out(what, what_size, notices.front().what);
    copy_out(reason, reason_size, notices.front().reason);
    notices.pop_front();
    return 1;
}

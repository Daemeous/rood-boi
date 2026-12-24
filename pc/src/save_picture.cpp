// The picture a save keeps of its room (save_picture.h). Taken as the Data screen opens at a save point: the field is
// still on screen then, and its camera is the player's. The capture is drawn offscreen at save_picture_size, whatever the
// window (the presents of those few frames go to an image of their own and none reaches the window, which keeps the
// picture it showed), from the camera the data gives its save location (save_picture_cameras.json: the room and the camera's
// position and target; the original's picture of the place is a stored image, this is a view of the same place), with the HUD, the game's 2D layer (menus too), the save point and its light, and the characters left
// out; it is cropped to the framing (settings) and kept as a PNG beside the save. The file screens draw it in each row's
// picture box at the display's resolution (a 64 x 32 copy is the fallback where the renderer cannot).
#include "save_picture.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "game_save_io.h"
#include "hud/game_query.h"
#include "hw_calls.h"
#include "light_prefabs.h"
#include "photo.h"
#include "png_io.h"

extern "C" void pc_room_savelight(int off, float radius, float strength);
extern "C" {
int pc_save_picture = 1;
int pc_save_picture_ashley = 0;
int pc_save_picture_size[2] = { 1280, 640 };
int pc_save_picture_hold = 120;
int pc_save_picture_settle = 3; /* frames the hidden room draws before the capture is taken */
int pc_save_picture_still_frames = 2; /* (two: the still image drawn in the first is presented before the capture's frames go offscreen) */
int pc_save_picture_still_wait = 120;
float pc_save_picture_zoom = 1.0f;
float pc_save_picture_dx = 0.0f, pc_save_picture_dy = 0.0f;
float pc_save_picture_light_radius = 320.0f, pc_save_picture_light_strength = 1.0f;
int pc_save_picture_vram[2] = { 640, 0 };
}

namespace {
int tail; /* presents still drawn offscreen after the capture: the hidden room's last frames (the hide and the light come back a frame or two late) */
const char* const owner = "save_picture";
enum State { Idle, Armed, Waiting, Done };
struct Pending {
    State state = Idle;
    int location = 0;
    int still = 0; /* (Armed) game frames in a row the menu's view has stood still */
    int frames = 0;
    bool have = false, requested = false;
    bool drew = false; /* the capture's frames went offscreen (Waiting): its tail follows */
    int width = 0, height = 0;
    std::vector<unsigned char> png;
    std::vector<unsigned char> rgb; /* the stored picture, for the row copy */
} pending;
std::map<int, std::vector<uint16_t>> rows; /* by slot * 256 + file */

/* ---- the cameras: one per save location (the save point's id, point + 1) ---- */
struct View {
    int zone = -1, room = -1; /* the room it looks at */
    float position[3] = {}, target[3] = {}; /* world units, y down */
    float zoom = 1;                         /* the lens: 2 is half as wide a view (the crop of the capture) */
};
std::map<int, View> views;
bool views_loaded;
std::string views_status;
std::map<int, int> told; /* the locations without a camera already named in the log */
bool view_active;         /* the capture (or the preview) draws from `view` */
View view;
bool preview;
const char* const preview_owner = "save_picture_preview";

const char* views_path()
{
    const char* e = getenv("ROOD_SAVE_PICTURE_CAMERAS");
    return e && *e ? e : "pc/assets/save_pictures/cameras.json";
}

bool read_vec3(const prefab::Json* j, float* out)
{
    if (!j || j->type != prefab::Json::Array || j->items.size() != 3)
        return false;
    for (int k = 0; k < 3; ++k) {
        if (j->items[k].type != prefab::Json::Number)
            return false;
        out[k] = (float)j->items[k].number;
    }
    return true;
}

void views_load()
{
    views_loaded = true;
    views.clear();
    views_status.clear();
    FILE* f = fopen(views_path(), "rb");
    if (!f) {
        views_status = std::string("no camera table at ") + views_path();
        fprintf(stderr, "[save] %s: saves are pictured from the player's camera\n", views_status.c_str());
        return;
    }
    std::string text;
    char buffer[4096];
    size_t n;
    while ((n = fread(buffer, 1, sizeof buffer, f)) > 0)
        text.append(buffer, n);
    fclose(f);
    prefab::Json doc;
    std::string error;
    if (!prefab::json_parse(text.c_str(), doc, &error)) {
        views_status = "the camera table: " + error;
        fprintf(stderr, "[save] %s\n", views_status.c_str());
        return;
    }
    const prefab::Json* list = doc.get("locations");
    if (!list || list->type != prefab::Json::Object) {
        views_status = "the camera table has no \"locations\"";
        return;
    }
    for (const auto& entry : list->members) {
        char* end = nullptr;
        long id = strtol(entry.first.c_str(), &end, 10);
        const prefab::Json& j = entry.second;
        View v;
        const prefab::Json* room = j.get("room");
        if (!end || *end || id < 1 || id > 63 || !room || room->type != prefab::Json::Array || room->items.size() != 2
            || !read_vec3(j.get("position"), v.position) || !read_vec3(j.get("target"), v.target)) {
            fprintf(stderr, "[save] camera table: location \"%s\" is not {room: [zone, room], position, target}\n",
                entry.first.c_str());
            continue;
        }
        v.zone = (int)room->items[0].number, v.room = (int)room->items[1].number;
        if (const prefab::Json* z = j.get("zoom"))
            if (z->type == prefab::Json::Number)
                v.zoom = std::min(8.0f, std::max(0.25f, (float)z->number));
        views[(int)id] = v;
    }
}

std::string vec3_text(const float* v)
{
    return "[" + prefab::json_write(prefab::Json::num(v[0])) + ", " + prefab::json_write(prefab::Json::num(v[1])) + ", "
        + prefab::json_write(prefab::Json::num(v[2])) + "]";
}

bool views_write(std::string* error)
{
    prefab::Json doc = prefab::Json::object();
    FILE* f = fopen(views_path(), "rb");
    std::string about;
    if (f) { /* (keeps the file's own explanation) */
        std::string text;
        char buffer[4096];
        size_t n;
        while ((n = fread(buffer, 1, sizeof buffer, f)) > 0)
            text.append(buffer, n);
        fclose(f);
        prefab::Json old;
        if (prefab::json_parse(text.c_str(), old) && old.get("about"))
            doc.set("about", *old.get("about"));
    }
    prefab::Json list = prefab::Json::object();
    for (const auto& kv : views) {
        prefab::Json v = prefab::Json::object();
        prefab::Json room = prefab::Json::array();
        room.items.push_back(prefab::Json::num(kv.second.zone));
        room.items.push_back(prefab::Json::num(kv.second.room));
        v.set("room", room);
        for (int which = 0; which < 2; ++which) {
            prefab::Json a = prefab::Json::array();
            for (int k = 0; k < 3; ++k)
                a.items.push_back(prefab::Json::num(std::round((which ? kv.second.target : kv.second.position)[k] * 10) / 10));
            v.set(which ? "target" : "position", a);
        }
        v.set("zoom", prefab::Json::num(std::round(kv.second.zoom * 100) / 100));
        list.set(std::to_string(kv.first).c_str(), v);
    }
    doc.set("locations", list);
    f = fopen(views_path(), "wb");
    if (!f) {
        *error = std::string("cannot write ") + views_path();
        return false;
    }
    std::string text = prefab::json_write(doc) + "\n";
    fwrite(text.data(), 1, text.size(), f);
    fclose(f);
    return true;
}

/* The camera for a capture at this location: its entry, when the live room is the one it names. */
bool view_for(int location, View* out)
{
    if (!views_loaded)
        views_load();
    auto it = views.find(location);
    if (it == views.end()) {
        if (!told[location]++)
            fprintf(stderr, "[save] no camera for save location %d: its picture is taken from the player's camera\n", location);
        return false;
    }
    pc_game_query q;
    memset(&q, 0, sizeof q);
    if (pc_game_query_fill)
        pc_game_query_fill(&q);
    if (q.field && (q.zone != it->second.zone || q.room != it->second.room)) {
        if (!told[location]++)
            fprintf(stderr, "[save] the camera of save location %d is for room %d/%d, not %d/%d: the player's camera\n",
                location, it->second.zone, it->second.room, q.zone, q.room);
        return false;
    }
    *out = it->second;
    return true;
}

/* The crop of the view and its scaling to w x h: each destination pixel the average of the source pixels it covers. */
void resample(const unsigned char* src, int sw, int sh, int sstride, int channels, double cx, double cy, double cw, double ch,
    int dw, int dh, unsigned char* dst)
{
    for (int y = 0; y < dh; ++y) {
        double y0 = cy + ch * y / dh, y1 = cy + ch * (y + 1) / dh;
        if (y1 - y0 < 1) {
            double mid = (y0 + y1) / 2;
            y0 = mid - 0.5, y1 = mid + 0.5;
        }
        for (int x = 0; x < dw; ++x) {
            double x0 = cx + cw * x / dw, x1 = cx + cw * (x + 1) / dw;
            if (x1 - x0 < 1) {
                double mid = (x0 + x1) / 2;
                x0 = mid - 0.5, x1 = mid + 0.5;
            }
            double sum[3] = { 0, 0, 0 }, weight = 0;
            for (int sy = (int)std::floor(y0); sy < (int)std::ceil(y1); ++sy) {
                int ry = std::min(std::max(sy, 0), sh - 1);
                double wy = std::min<double>(sy + 1, y1) - std::max<double>(sy, y0);
                for (int sx = (int)std::floor(x0); sx < (int)std::ceil(x1); ++sx) {
                    int rx = std::min(std::max(sx, 0), sw - 1);
                    double w = wy * (std::min<double>(sx + 1, x1) - std::max<double>(sx, x0));
                    const unsigned char* p = src + (size_t)ry * sstride + (size_t)rx * channels;
                    sum[0] += w * p[0], sum[1] += w * p[1], sum[2] += w * p[2];
                    weight += w;
                }
            }
            unsigned char* o = dst + ((size_t)y * dw + x) * 3;
            for (int c = 0; c < 3; ++c)
                o[c] = (unsigned char)std::min(255.0, std::max(0.0, weight > 0 ? sum[c] / weight + 0.5 : 0.0));
        }
    }
}

bool encode_png(const unsigned char* rgb, int w, int h, std::vector<unsigned char>* out)
{
    SDL_Surface* s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGB24, const_cast<unsigned char*>(rgb), w * 3);
    if (!s)
        return false;
    SDL_IOStream* io = SDL_IOFromDynamicMem();
    bool ok = io && SDL_SavePNG_IO(s, io, false);
    if (ok) {
        const void* data = SDL_GetPointerProperty(SDL_GetIOProperties(io), SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, nullptr);
        Sint64 size = SDL_GetIOSize(io);
        ok = data && size > 0;
        if (ok)
            out->assign(static_cast<const unsigned char*>(data), static_cast<const unsigned char*>(data) + size);
    }
    if (io)
        SDL_CloseIO(io);
    SDL_DestroySurface(s);
    return ok;
}

/* The captured view: framed, scaled to the stored size, kept. */
void on_frame(void*, const unsigned char* rgba, int w, int h)
{
    int width = std::min(4096, std::max(64, pc_save_picture_size[0]));
    int height = std::min(4096, std::max(32, pc_save_picture_size[1]));
    double aspect = (double)width / height;
    double zoom = std::min(8.0, std::max(0.25, (double)pc_save_picture_zoom * (view_active ? view.zoom : 1.0)));
    double cw = std::min<double>(w, h * aspect) / zoom, ch = cw / aspect;
    double dx = std::min(1.0, std::max(-1.0, (double)pc_save_picture_dx));
    double dy = std::min(1.0, std::max(-1.0, (double)pc_save_picture_dy));
    double cx = (w - cw) / 2 * (1 + dx), cy = (h - ch) / 2 * (1 + dy);
    pending.rgb.assign((size_t)width * height * 3, 0);
    resample(rgba, w, h, w * 4, 4, cx, cy, cw, ch, width, height, pending.rgb.data());
    pending.have = encode_png(pending.rgb.data(), width, height, &pending.png);
    pending.width = width, pending.height = height;
    if (!pending.have)
        fprintf(stderr, "[save] could not encode the room's picture\n");
}

void to_row(const unsigned char* rgb, int w, int h, uint16_t* out)
{
    unsigned char small[PC_SAVE_PICTURE_W * PC_SAVE_PICTURE_H * 3];
    resample(rgb, w, h, w * 3, 3, 0, 0, w, h, PC_SAVE_PICTURE_W, PC_SAVE_PICTURE_H, small);
    for (int i = 0; i < PC_SAVE_PICTURE_W * PC_SAVE_PICTURE_H; ++i)
        out[i] = 0x8000 | (small[i * 3] >> 3) | (small[i * 3 + 1] >> 3) << 5 | (small[i * 3 + 2] >> 3) << 10;
}
} // namespace

/* The capture's game frames draw the hidden room from the location's camera, and the window shows the image it showed last meanwhile
 * (vk_present.c present_kept). So they start once the menu's view stands still (MAINMENU 58EC.c pc_mainmenu_still: the fade held at its
 * step that covers the field, black with the default plain fade, and nothing of the menu moving) and that still image has been drawn:
 * the wait is a little more black, and nothing that moves on screen stops. The original took no picture, so where it is taken is
 * ours to place. */
extern "C" int pc_mainmenu_still(void) __attribute__((weak));
static void start(void)
{
    int location = pending.location;
    pending.frames = 0;
    /* ROOD_SAVE_PICTURE_REFERENCE=1 (tests: save_picture_smoke's run without the picture): the wait for the still menu as with it, and
     * no capture (the save keeps none), so its presented frames are the ones a capture's run must match. */
    const char* reference = getenv("ROOD_SAVE_PICTURE_REFERENCE");
    if (reference && *reference == '1') {
        pending.state = Done;
        return;
    }
    int flags = PC_PHOTO_HIDE_HUD | PC_PHOTO_HIDE_GAME2D | PC_PHOTO_HIDE_OVERLAY | PC_PHOTO_HIDE_SAVEPOINTS
        | PC_PHOTO_HIDE_OTHERS | (pc_save_picture_ashley ? 0 : PC_PHOTO_HIDE_ASHLEY);
    pc_photo_ui_hide(owner, flags);
    view_active = view_for(location, &view);
    pc_room_savelight(1, pc_save_picture_light_radius, pc_save_picture_light_strength); /* (the save point's own light; the capture only) */
    pending.requested = false;
    pending.drew = true;
    pending.state = Waiting; /* (the capture is asked for once the hidden room has drawn: pc_save_picture_poll) */
}

/* A capture is drawn by the Vulkan presenter into a window's frames (boot_window.c): with the GL presenter or no window, none is taken,
 * and nothing waits for one. */
extern "C" int pc_window_vulkan_frames(void) __attribute__((weak));
extern "C" int pc_save_picture_wanted(void) { return pc_save_picture && pc_window_vulkan_frames && pc_window_vulkan_frames(); }

extern "C" int pc_save_picture_tail_frames(void) { return pending.drew ? std::max(1, pc_save_picture_settle + 1) : 0; }

extern "C" void pc_save_picture_begin(int location)
{
    pending.have = false;
    pending.png.clear();
    pending.rgb.clear();
    pending.frames = pending.still = 0;
    pending.drew = false;
    pending.state = Done;
    if (!pc_save_picture_wanted())
        return;
    pending.location = location;
    pending.state = Armed;
}

extern "C" int pc_save_picture_poll(void)
{
    if (pending.state == Armed) {
        /* Not still within the wait (a menu that never stands still): taken now, as it was before the wait. */
        pending.still = !pc_mainmenu_still || pc_mainmenu_still() ? pending.still + 1 : 0;
        if (pending.still >= std::max(1, pc_save_picture_still_frames) || ++pending.frames > std::max(1, pc_save_picture_still_wait))
            start();
        return 0;
    }
    if (pending.state != Waiting)
        return 1;
    if (!pending.requested && pending.frames >= std::max(0, pc_save_picture_settle)) {
        char why[160] = "";
        pending.requested = pc_photo_capture_frame(owner, on_frame, nullptr, why, sizeof why) > 0;
        if (!pending.requested) {
            fprintf(stderr, "[save] no picture of the room: %s\n", why);
            pending.frames = std::max(1, pc_save_picture_hold);
        }
    }
    if (pending.have || ++pending.frames > std::max(1, pc_save_picture_hold)) {
        if (!pending.have)
            fprintf(stderr, "[save] the room's picture was not taken in %d frames: saving without it\n", pending.frames - 1);
        pc_photo_release(owner);
        pc_room_savelight(0, 0, 0);
        tail = std::max(1, pc_save_picture_settle + 1);
        pending.state = Done;
    }
    return pending.state != Waiting;
}

/* The size of the image the presents draw into while the capture waits (the window's is not the picture's): its width is the stored
 * width and its height tall enough that the view holds the frame at that width, so the frame is read back unscaled. */
extern "C" int pc_save_picture_offscreen(int* w, int* h)
{
    if (pending.state != Waiting && tail <= 0) {
        if (!preview)
            view_active = false;
        return 0;
    }
    if (pending.state != Waiting)
        --tail;
    int width = std::min(4096, std::max(64, pc_save_picture_size[0]));
    int height = std::min(4096, std::max(32, pc_save_picture_size[1]));
    double zoom = std::min(8.0, std::max(0.25, (double)pc_save_picture_zoom * (view_active ? view.zoom : 1.0)));
    /* (a narrower lens crops the render: it is drawn larger so the stored picture keeps its detail) */
    double need = std::max(1.0, (16.0 / 9.0) / ((double)width / height)) * std::max(1.0, zoom > 1 ? zoom : 1.0 / zoom);
    *w = std::min(8192, (int)std::ceil(width * need));
    *h = *w;
    return 1;
}

extern "C" int pc_save_picture_ready(void) { return pending.have; }

extern "C" void pc_save_picture_clear(void)
{
    if (pending.state == Waiting) {
        pc_photo_release(owner);
        pc_room_savelight(0, 0, 0);
    }
    if (!preview)
        view_active = false;
    pending = Pending();
}

extern "C" void pc_save_picture_restored(void)
{
    pc_save_picture_clear();
    tail = 0;
}

extern "C" void pc_save_picture_cache_clear(void)
{
    rows.clear();
    for (int cell = 0; cell < PC_SAVE_PICTURE_CELLS; ++cell)
        pc_hw_picture_set(cell, nullptr, 0, 0);
}

/* What the picture file was before the commit, to put back when the save's JSON then fails to write. */
static struct { int slot = -1, file = 0; bool had = false; std::vector<unsigned char> png; } previous;

extern "C" void pc_save_picture_revert(void)
{
    if (previous.slot < 0)
        return;
    pc_native_save_picture_write(previous.slot, previous.file, previous.had ? previous.png.data() : nullptr,
        previous.had ? previous.png.size() : 0);
    rows.erase(previous.slot * 256 + previous.file);
    previous.slot = -1;
}

extern "C" int pc_save_picture_commit(int slot, int file, unsigned short* width, unsigned short* height)
{
    rows.erase(slot * 256 + file);
    previous.slot = -1;
    if (pc_native_save_can_write(slot)) {
        unsigned char* bytes = nullptr;
        size_t size = 0;
        previous.had = pc_native_save_picture_read(slot, file, &bytes, &size) == 0;
        previous.png.clear();
        if (previous.had)
            previous.png.assign(bytes, bytes + size);
        free(bytes);
        previous.slot = slot, previous.file = file;
    }
    if (!pending.have) {
        pc_native_save_picture_write(slot, file, nullptr, 0);
        return 0;
    }
    if (pc_native_save_picture_write(slot, file, pending.png.data(), pending.png.size())) {
        fprintf(stderr, "[save] could not write the picture of save %d\n", file);
        return 0;
    }
    *width = (unsigned short)pending.width, *height = (unsigned short)pending.height;
    return 1;
}

extern "C" int pc_save_picture_row(int slot, int file, unsigned short* out)
{
    auto it = rows.find(slot * 256 + file);
    if (it == rows.end()) {
        std::vector<uint16_t> pixels;
        unsigned char* bytes = nullptr;
        size_t size = 0;
        if (pc_native_save_picture_read(slot, file, &bytes, &size) == 0) {
            std::string png(reinterpret_cast<char*>(bytes), size);
            free(bytes);
            std::vector<uint8_t> rgba;
            int w = 0, h = 0;
            std::string error;
            if (pngio::decode_rgba(png, &w, &h, &rgba, &error) && w > 0 && h > 0) {
                std::vector<unsigned char> rgb((size_t)w * h * 3);
                for (size_t i = 0; i < (size_t)w * h; ++i)
                    memcpy(&rgb[i * 3], &rgba[i * 4], 3);
                pixels.resize(PC_SAVE_PICTURE_W * PC_SAVE_PICTURE_H);
                to_row(rgb.data(), w, h, pixels.data());
            } else {
                fprintf(stderr, "[save] picture of save %d: %s\n", file, error.c_str());
            }
        }
        it = rows.emplace(slot * 256 + file, std::move(pixels)).first;
    }
    if (it->second.empty())
        return 0;
    memcpy(out, it->second.data(), PC_SAVE_PICTURE_W * PC_SAVE_PICTURE_H * sizeof(uint16_t));
    return 1;
}

/* The picture at full size and colour into the cell's layer of the renderer's host pictures (hw_calls.h pc_hw_picture_set). */
extern "C" int pc_save_picture_show(int cell, int slot, int file)
{
    unsigned char* bytes = nullptr;
    size_t size = 0;
    if (pc_native_save_picture_read(slot, file, &bytes, &size) != 0)
        return 0;
    std::string png(reinterpret_cast<char*>(bytes), size);
    free(bytes);
    std::vector<uint8_t> rgba;
    int w = 0, h = 0;
    std::string error;
    if (!pngio::decode_rgba(png, &w, &h, &rgba, &error) || w <= 0 || h <= 0)
        return 0;
    pc_hw_picture_set(cell, rgba.data(), w, h);
    return 1;
}

extern "C" int pc_save_picture_show_pending(int cell)
{
    if (!pending.have)
        return 0;
    std::vector<unsigned char> rgba((size_t)pending.width * pending.height * 4, 255);
    for (size_t i = 0; i < (size_t)pending.width * pending.height; ++i)
        memcpy(&rgba[i * 4], &pending.rgb[i * 3], 3);
    pc_hw_picture_set(cell, rgba.data(), pending.width, pending.height);
    return 1;
}

extern "C" void pc_save_picture_hide(int cell) { pc_hw_picture_set(cell, nullptr, 0, 0); }

extern "C" int pc_save_picture_pending_row(unsigned short* out)
{
    if (!pending.have)
        return 0;
    to_row(pending.rgb.data(), pending.width, pending.height, out);
    return 1;
}

extern "C" void pc_save_picture_cell(int cell, int* xy, int* page, int* u, int* v)
{
    int x = std::min(960, std::max(0, pc_save_picture_vram[0]));
    int y = std::min(512 - 96, std::max(0, pc_save_picture_vram[1]));
    int column = cell & 1, band = cell >> 1;
    *xy = (x + column * PC_SAVE_PICTURE_W) | (y + band * PC_SAVE_PICTURE_H) << 16;
    *page = ((x / 64 + column) & 15) | (((y + band * PC_SAVE_PICTURE_H) / 256) << 4);
    *u = 0;
    *v = (y + band * PC_SAVE_PICTURE_H) % 256;
}

/* BATTLE func_8007ACB0 (the game's view matrix): the camera the capture draws from, in place of the game's (world units << 12). */
float game_position[3], game_target[3]; /* the game's own camera at its last view matrix (the follow camera the originals were taken from) */
extern "C" int pc_save_picture_camera(int* position, int* look_at)
{
    for (int k = 0; k < 3; ++k) {
        game_position[k] = position[k] / 4096.0f;
        game_target[k] = look_at[k] / 4096.0f;
    }
    if (!view_active)
        return 0;
    for (int k = 0; k < 3; ++k) {
        position[k] = (int)std::lround(view.position[k] * 4096.0);
        look_at[k] = (int)std::lround(view.target[k] * 4096.0);
    }
    return 1;
}

/* The camera yaw in the game's angles (BATTLE scene_submit.zig: the walls the camera cuts away are chosen from it): the capture's own, so
 * the picture does not depend on where the player's camera looked. 1 while a capture's camera is in force. */
extern "C" int pc_save_picture_yaw(int* vy)
{
    if (!view_active)
        return 0;
    double fx = view.target[0] - view.position[0], fz = view.target[2] - view.position[2];
    if (std::fabs(fx) + std::fabs(fz) < 1e-3)
        return 0;
    *vy = (int)std::lround(std::atan2(-fx, -fz) * 4096.0 / (2 * 3.14159265358979323846)) & 0xfff;
    return 1;
}

/* RPC save_picture_view (dev_rpc.c). */
extern "C" int pc_save_picture_rpc(const char* params, char* out, int size)
{
    prefab::Json in;
    std::string error;
    out[0] = 0;
    if (!prefab::json_parse(params, in, &error)) {
        snprintf(out, size, "%s", error.c_str());
        return -1;
    }
    if (!views_loaded)
        views_load();
    if (const prefab::Json* r = in.get("reload"))
        if (r->type == prefab::Json::Bool && r->boolean)
            views_load(), told.clear();
    const prefab::Json* loc = in.get("location");
    int location = loc && loc->type == prefab::Json::Number ? (int)loc->number : 0;
    View v;
    bool have = false;
    if (location > 0) {
        auto it = views.find(location);
        if (it != views.end())
            v = it->second, have = true;
    }
    bool set = false;
    if (read_vec3(in.get("position"), v.position))
        set = true;
    if (read_vec3(in.get("target"), v.target))
        set = true;
    if (const prefab::Json* z = in.get("zoom"))
        if (z->type == prefab::Json::Number)
            v.zoom = std::min(8.0f, std::max(0.25f, (float)z->number)), set = true;
    if (const prefab::Json* room = in.get("room"))
        if (room->type == prefab::Json::Array && room->items.size() == 2)
            v.zone = (int)room->items[0].number, v.room = (int)room->items[1].number, set = true;
    if (set && location > 0)
        views[location] = v, have = true;
    if (const prefab::Json* w = in.get("write"))
        if (w->type == prefab::Json::Bool && w->boolean && !views_write(&error)) {
            snprintf(out, size, "%s", error.c_str());
            return -1;
        }
    if (const prefab::Json* p = in.get("preview")) {
        bool want = p->type == prefab::Json::Bool && p->boolean;
        if (want) {
            if (!have && !set) {
                snprintf(out, size, "preview needs a location with a camera, or position and target");
                return -1;
            }
            view = v;
            view_active = preview = true;
            pc_photo_ui_hide(preview_owner, PC_PHOTO_HIDE_HUD | PC_PHOTO_HIDE_GAME2D | PC_PHOTO_HIDE_OVERLAY
                    | PC_PHOTO_HIDE_SAVEPOINTS | PC_PHOTO_HIDE_OTHERS | (pc_save_picture_ashley ? 0 : PC_PHOTO_HIDE_ASHLEY));
            pc_room_savelight(1, pc_save_picture_light_radius, pc_save_picture_light_strength);
        } else if (preview) {
            preview = view_active = false;
            pc_photo_ui_hide(preview_owner, 0);
            pc_room_savelight(0, 0, 0);
        }
    }
    std::string text = "{\"preview\":" + std::string(preview ? "true" : "false") + ",\"count\":" + std::to_string(views.size())
        + ",\"status\":" + prefab::json_quote(views_status) + ",\"path\":" + prefab::json_quote(views_path());
    text += ",\"game_position\":" + vec3_text(game_position) + ",\"game_target\":" + vec3_text(game_target);
    if (have)
        text += ",\"location\":" + std::to_string(location) + ",\"room\":[" + std::to_string(v.zone) + "," + std::to_string(v.room)
            + "],\"zoom\":" + std::to_string(v.zoom) + ",\"position\":" + vec3_text(v.position) + ",\"target\":" + vec3_text(v.target);
    text += "}";
    snprintf(out, size, "%s", text.c_str());
    return 0;
}

/* The table, for the developer panel: the entry for a location (0: none), set or read. */
extern "C" int pc_save_picture_view_get(int location, int* zone, int* room, float position[3], float target[3], float* zoom)
{
    if (!views_loaded)
        views_load();
    auto it = views.find(location);
    if (it == views.end())
        return 0;
    *zone = it->second.zone, *room = it->second.room;
    memcpy(position, it->second.position, sizeof it->second.position);
    memcpy(target, it->second.target, sizeof it->second.target);
    *zoom = it->second.zoom;
    return 1;
}

/* The developer panel's edits of a location's camera (the same table the RPC sets), its preview and its file. */
extern "C" void pc_save_picture_view_set(int location, int zone, int room, const float position[3], const float target[3], float zoom)
{
    if (!views_loaded)
        views_load();
    View v;
    v.zone = zone, v.room = room;
    memcpy(v.position, position, sizeof v.position);
    memcpy(v.target, target, sizeof v.target);
    v.zoom = std::min(8.0f, std::max(0.25f, zoom));
    views[location] = v;
    if (preview)
        view = v;
}

extern "C" int pc_save_picture_preview_get(void) { return preview; }

extern "C" void pc_save_picture_preview_set(int on, int location)
{
    char out[256];
    std::string args = on ? "{\"preview\":true,\"location\":" + std::to_string(location) + "}" : "{\"preview\":false}";
    pc_save_picture_rpc(args.c_str(), out, sizeof out);
}

extern "C" int pc_save_picture_view_write(char* why, int size)
{
    std::string error;
    bool ok = views_write(&error);
    snprintf(why, size, "%s", ok ? "" : error.c_str());
    return ok;
}

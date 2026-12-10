// The picture a save keeps of its room (save_picture.h). Taken as the Data screen opens at a save point: the field is
// still on screen then, and its camera is the player's. The capture is drawn offscreen at save_picture_size, whatever the
// window (the presents of those few frames go to an image of their own and none reaches the window, which keeps the
// picture it showed), with the HUD, the game's 2D layer (menus too), the save point and its light, and the characters left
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
#include "hw_calls.h"
#include "photo.h"
#include "png_io.h"

extern "C" void pc_room_savelight(int off, float radius, float strength);
extern "C" {
int pc_save_picture = 1;
int pc_save_picture_ashley = 0;
int pc_save_picture_size[2] = { 1280, 640 };
int pc_save_picture_hold = 120;
int pc_save_picture_settle = 3; /* frames the hidden room draws before the capture is taken */
float pc_save_picture_zoom = 1.0f;
float pc_save_picture_dx = 0.0f, pc_save_picture_dy = 0.0f;
float pc_save_picture_light_radius = 320.0f, pc_save_picture_light_strength = 1.0f;
int pc_save_picture_vram[2] = { 640, 0 };
}

namespace {
int tail; /* presents still drawn offscreen after the capture: the hidden room's last frames (the hide and the light come back a frame or two late) */
const char* const owner = "save_picture";
enum State { Idle, Waiting, Done };
struct Pending {
    State state = Idle;
    int frames = 0;
    bool have = false, requested = false;
    int width = 0, height = 0;
    std::vector<unsigned char> png;
    std::vector<unsigned char> rgb; /* the stored picture, for the row copy */
} pending;
std::map<int, std::vector<uint16_t>> rows; /* by slot * 256 + file */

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
    double zoom = std::min(4.0, std::max(0.25, (double)pc_save_picture_zoom));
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

extern "C" void pc_save_picture_begin(void)
{
    pending.have = false;
    pending.png.clear();
    pending.rgb.clear();
    pending.frames = 0;
    pending.state = Done;
    if (!pc_save_picture)
        return;
    int flags = PC_PHOTO_HIDE_HUD | PC_PHOTO_HIDE_GAME2D | PC_PHOTO_HIDE_OVERLAY | PC_PHOTO_HIDE_SAVEPOINTS
        | PC_PHOTO_HIDE_OTHERS | (pc_save_picture_ashley ? 0 : PC_PHOTO_HIDE_ASHLEY);
    pc_photo_ui_hide(owner, flags);
    pc_room_savelight(1, pc_save_picture_light_radius, pc_save_picture_light_strength); /* (the save point's own light; the capture only) */
    pending.requested = false;
    pending.state = Waiting; /* (the capture is asked for once the hidden room has drawn: pc_save_picture_poll) */
}

extern "C" int pc_save_picture_poll(void)
{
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
    if (pending.state != Waiting && tail <= 0)
        return 0;
    if (pending.state != Waiting)
        --tail;
    int width = std::min(4096, std::max(64, pc_save_picture_size[0]));
    int height = std::min(4096, std::max(32, pc_save_picture_size[1]));
    double need = std::max(1.0, (16.0 / 9.0) / ((double)width / height)) * std::max(1.0, (double)pc_save_picture_zoom > 1 ? 1.0 : 1.0 / pc_save_picture_zoom);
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
    pending = Pending();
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

// Modern menus, the Map frame's native map (map_frame.h's geometry): the
// rooms MENU5 shows, drawn by the shell in the cut-out on the modern ground,
// from the very view MENU5 projects them with (4D8.c _pcPublishMap), at the
// window's resolution instead of the game's 320 x 240.
//
//   - Rooms: _renderRoom's triangles and quads (filled), the outline's edges
//     (a core line over a glow, as the game's line and its four neighbours)
//     and the thin lines, in its colours (the selected room green, the
//     others blue) faded toward black by the depth cue (its DPCS with a
//     black far colour), back to front as its ordering table draws them; a
//     room the game's draw leaves out (a vertex outside its depth range) is
//     left out here too.
//   - Markers: the game's meanings (map_frame.h PC_UI_MAP_MARK_*): the door
//     cross, the door Ashley came by (magenta, pulsing), an exit to another
//     area (cyan, its EXIT tag and the area's name), a locked door (the
//     padlock, Locked or Unlockable, and the door's name), a marked spot
//     (yellow) with all its tags side by side where the game cycles them
//     (WORKSHOP, SAVE, Container; Ashley's mark in the room she is in).
//   - Labels: the door and area names on plates beside their markers (the
//     game stacks them in a column; hidden with the game's: Select, or the
//     commands state 5).
//   - Motion: between two game frames the camera and the vertices are a
//     straight line between the last two sets (interp_ui_map; between_t).
//   - Look: the grid, line widths and glow, marker, ring and label sizes and
//     the plates' alphas are theme.json's "map" block (ui_theme.h MapLook).
//
// Game screen to layout: x = W/2 + 3 (sx - 160), y = 3 sy (the Map frame's
// mapping, ui_map_draw.cpp), with the projection's x unnarrowed (square in
// 4:3 and 16:9 alike).
#include "ui/ui_draw_internal.h"
#include "ui/map_frame.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C" const pc_ui_map_geometry* pc_ui_map_geometry_state(void) __attribute__((weak)); // map_bridge.c (battle builds)
extern "C" const pc_ui_map_geometry* pc_ui_map_geometry_previous(void) __attribute__((weak));
extern "C" int pc_present_map_on(void) __attribute__((weak)); // project_settings.cpp: interp_ui && interp_ui_map
extern "C" unsigned pc_vsync_count(void) __attribute__((weak));

namespace uidraw {

// The published geometry, or null (no battle bridge linked: the studio).
const pc_ui_map_geometry* map_geometry() { return pc_ui_map_geometry_state ? pc_ui_map_geometry_state() : nullptr; }

// The last draw (RPC ui_menu "map"."native", for tests): when, where (layout
// units), the set's serial and what was drawn of it, the markers drawn.
namespace {
struct NativeStats {
    unsigned vsync = 0;
    bool ever = false;
    float rect[4] = {0, 0, 0, 0};
    int serial = 0, rooms = 0, rooms_drawn = 0, faces = 0, lines = 0, labels = 0;
    double between = -1; // the moment drawn between the last two sets (0..1), or -1: the last set's own
    unsigned projected = 0, reused = 0; // draws that projected the set, draws that reused the last projection
    struct Mark {
        int room, kind, tags;
        float x, y;
        std::string label;
    };
    std::vector<Mark> marks;
} stats;

std::string json_escape(const std::string& s)
{
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\')
            o += '\\';
        if ((unsigned char)c >= 0x20)
            o += c;
    }
    return o;
}
} // namespace

void map_native_json(std::string& out)
{
    unsigned now = pc_vsync_count ? pc_vsync_count() : 0;
    char buf[256];
    std::snprintf(buf, sizeof buf,
        ",\"native\":{\"drawn\":%s,\"rect\":[%g,%g,%g,%g],\"serial\":%d,\"rooms\":%d,\"rooms_drawn\":%d,\"faces\":%d,"
        "\"lines\":%d,\"labels\":%d,\"between\":%.3f,\"projected\":%u,\"reused\":%u,\"marks\":[",
        stats.ever && now - stats.vsync <= 2 ? "true" : "false", stats.rect[0], stats.rect[1], stats.rect[2],
        stats.rect[3], stats.serial, stats.rooms, stats.rooms_drawn, stats.faces, stats.lines, stats.labels, stats.between,
        stats.projected, stats.reused);
    out += buf;
    for (size_t i = 0; i < stats.marks.size(); ++i) {
        const NativeStats::Mark& m = stats.marks[i];
        std::snprintf(buf, sizeof buf, "%s{\"room\":%d,\"kind\":%d,\"tags\":%d,\"x\":%.1f,\"y\":%.1f,\"label\":\"",
            i ? "," : "", m.room, m.kind, m.tags, m.x, m.y);
        out += buf;
        out += json_escape(m.label) + "\"}";
    }
    out += "]}";
}

// The map's tags (map_frame.h PC_UI_MAP_TAG_*): the words of MENU5's icon
// sprites (4D8.c _iconRects, MAPBG) and the exit's (icon 0).
const char* map_tag_word(int tag);
const char* map_exit_word();
const char* map_lock_word(int open);

namespace {

const float PI = 3.14159265f;

unsigned rgba(int r, int g, int b, float a = 1)
{
    int A = (int)std::lround(std::clamp(a, 0.0f, 1.0f) * 255);
    return ((unsigned)A << 24) | ((unsigned)b << 16) | ((unsigned)g << 8) | (unsigned)r;
}

// The colour faded toward black by the depth cue (fog = 1 - IR0 / 4096).
unsigned dim(int r, int g, int b, float fog, float a)
{
    return rgba((int)(r * fog), (int)(g * fog), (int)(b * fog), a);
}

struct Projected {
    float x, y; // layout units
    int otz;
    float fog;
};

// The camera a set was projected with (or one between two sets').
struct View {
    double rot[3][3], t[3], ofx, ofy, h, dqa, dqb;
};

View view_of(const pc_ui_map_geometry& g)
{
    View v;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j)
            v.rot[i][j] = g.rot[i][j];
        v.t[i] = g.t[i];
    }
    v.ofx = g.ofx, v.ofy = g.ofy, v.h = g.h, v.dqa = g.dqa, v.dqb = g.dqb;
    return v;
}

// GTE RTPS as _renderRoom runs it (gte_value.cpp): MAC = R V / 4096 + T, SZ the
// saturated depth, H / SZ the unsigned divide's saturation, IR0 the depth cue.
Projected project(const View& g, const double* v, float W)
{
    double m[3];
    for (int i = 0; i < 3; ++i)
        m[i] = std::floor((g.rot[i][0] * v[0] + g.rot[i][1] * v[1] + g.rot[i][2] * v[2]) / 4096.0) + g.t[i];
    double sz = std::clamp(m[2], 0.0, 65535.0);
    double q = sz * 2 > g.h ? g.h / sz : 0x1FFFF / 65536.0;
    double ir1 = std::clamp(m[0], -32768.0, 32767.0), ir2 = std::clamp(m[1], -32768.0, 32767.0);
    double sx = g.ofx / 65536.0 + ir1 * q, sy = g.ofy / 65536.0 + ir2 * q;
    double mac0 = q * 65536.0 * g.dqa + g.dqb;
    double ir0 = std::clamp(std::floor(mac0 / 4096.0), 0.0, 4096.0);
    Projected p;
    p.x = W * 0.5f + 3.0f * (float)(sx - 160.0);
    p.y = 3.0f * (float)sy;
    p.otz = (int)sz >> 2;
    p.fog = 1.0f - (float)(ir0 / 4096.0);
    return p;
}

// A line as a quad with a colour at each end (ImDrawList lines are one colour).
void line_g(ImDrawList* dl, ImVec2 a, ImVec2 b, unsigned ca, unsigned cb, float width)
{
    float dx = b.x - a.x, dy = b.y - a.y, len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-3f)
        return;
    float nx = -dy / len * width * 0.5f, ny = dx / len * width * 0.5f;
    ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(6, 4);
    ImDrawIdx i0 = (ImDrawIdx)dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(ImVec2(a.x + nx, a.y + ny), uv, ca);
    dl->PrimWriteVtx(ImVec2(b.x + nx, b.y + ny), uv, cb);
    dl->PrimWriteVtx(ImVec2(b.x - nx, b.y - ny), uv, cb);
    dl->PrimWriteVtx(ImVec2(a.x - nx, a.y - ny), uv, ca);
    dl->PrimWriteIdx(i0), dl->PrimWriteIdx((ImDrawIdx)(i0 + 1)), dl->PrimWriteIdx((ImDrawIdx)(i0 + 2));
    dl->PrimWriteIdx(i0), dl->PrimWriteIdx((ImDrawIdx)(i0 + 2)), dl->PrimWriteIdx((ImDrawIdx)(i0 + 3));
}

// A shaded polygon (3 or 4 corners around it).
void poly_g(ImDrawList* dl, const ImVec2* p, const unsigned* c, int n)
{
    ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(n == 4 ? 6 : 3, n);
    ImDrawIdx i0 = (ImDrawIdx)dl->_VtxCurrentIdx;
    for (int i = 0; i < n; ++i)
        dl->PrimWriteVtx(p[i], uv, c[i]);
    dl->PrimWriteIdx(i0), dl->PrimWriteIdx((ImDrawIdx)(i0 + 1)), dl->PrimWriteIdx((ImDrawIdx)(i0 + 2));
    if (n == 4)
        dl->PrimWriteIdx(i0), dl->PrimWriteIdx((ImDrawIdx)(i0 + 2)), dl->PrimWriteIdx((ImDrawIdx)(i0 + 3));
}

struct Prim {
    int depth;
    int kind;  // 0 face, 1 edge, 2 thin line
    int index; // into faces or lines
};

// The last projection (draw_map_native): the projected vertices, the rooms
// drawn and the primitives back to front, for the set `serial` at that framing.
struct Projection {
    bool valid = false;
    int serial = -1, rooms_drawn = 0;
    float W = 0, dx = 0, dy = 0;
    std::vector<Projected> pv;
    std::vector<char> room_on;
    std::vector<Prim> prims;
} proj;

// Two sets that project to the same picture: the same camera and the same vertices.
bool same_picture(const pc_ui_map_geometry& a, const pc_ui_map_geometry& b)
{
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j)
            if (a.rot[i][j] != b.rot[i][j])
                return false;
        if (a.t[i] != b.t[i])
            return false;
    }
    if (a.ofx != b.ofx || a.ofy != b.ofy || a.h != b.h || a.dqa != b.dqa || a.dqb != b.dqb
        || a.vertex_count != b.vertex_count)
        return false;
    return a.vertex_count <= 0 || std::memcmp(a.vertices, b.vertices, sizeof a.vertices[0] * (size_t)a.vertex_count) == 0;
}

// The padlock (the game's picture: a gold lock; "Unlockable", Ashley holds
// its key: the key beside it).
void padlock_icon(const Frame& f, float cx, float cy, bool key, unsigned body, unsigned shackle, unsigned key_col)
{
    f.dl->PathArcTo(f.p(cx, cy - 1), f.s(4.5f), PI, 2 * PI, 12);
    f.dl->PathStroke(shackle, 0, f.s(2));
    f.dl->AddRectFilled(f.p(cx - 7, cy - 1), f.p(cx + 7, cy + 9), body, f.s(2));
    f.dl->AddCircleFilled(f.p(cx, cy + 3.5f), f.s(1.6f), rgba(0, 0, 0, 0.6f));
    if (key) {
        float kx = cx + 9, ky = cy + 6;
        f.dl->AddCircle(f.p(kx, ky), f.s(2.6f), key_col, 12, f.s(1.6f));
        f.dl->AddLine(f.p(kx + 2.6f, ky), f.p(kx + 10, ky), key_col, f.s(1.6f));
        f.dl->AddLine(f.p(kx + 8, ky), f.p(kx + 8, ky + 3), key_col, f.s(1.6f));
        f.dl->AddLine(f.p(kx + 10, ky), f.p(kx + 10, ky + 3), key_col, f.s(1.6f));
    }
}

// Between two game frames (interp_ui_map, as the classic map's presenter,
// rood.classic M.at.map_rooms): the native picture is drawn from the camera
// and the room vertices a straight line between the last two published sets,
// at the moment of this image between their arrivals (one game frame behind,
// as the presenter's). Nothing in between for sets that are not the same
// rooms, a jump (epoch: a snap to a room, the scale) or a step past what the
// pad makes in a frame. With interp_ui_modern the menus are drawn again for
// the images between two builds (phase_ahead), so this runs at the display's rate.
struct Between {
    int serial = -1;
    double seen = 0, interval = 1.0 / 30;
} between;

double clock_now()
{
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// t in [0, 1] from prev to g, or -1: g alone.
double between_t(const pc_ui_map_geometry& g, const pc_ui_map_geometry* prev)
{
    double now = clock_now() + phase_ahead(); // (a visual pass: the image's time, ui_draw.cpp)
    if (g.serial != between.serial && !visual_pass()) {
        double gap = now - between.seen;
        between.interval = between.serial == g.serial - 1 && gap > 1.0 / 240 && gap < 0.25 ? gap : 1.0 / 30;
        between.serial = g.serial, between.seen = now;
    }
    if (!prev || !(pc_present_map_on && pc_present_map_on()))
        return -1;
    if (prev->epoch != g.epoch || prev->room != g.room || prev->is_current_scene != g.is_current_scene
        || prev->room_count != g.room_count || prev->vertex_count != g.vertex_count)
        return -1;
    for (int r = 0; r < g.room_count; ++r)
        if (prev->rooms[r].room != g.rooms[r].room || prev->rooms[r].vertex_count != g.rooms[r].vertex_count)
            return -1;
    // a step past a game frame's: about 45 degrees of turn (rotation entries in 4096ths) or a long move
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j)
            if (std::abs(prev->rot[i][j] - g.rot[i][j]) > 3000)
                return -1;
        if (std::abs(prev->t[i] - g.t[i]) > 4096)
            return -1;
    }
    if (std::abs(prev->ofx - g.ofx) > (128 << 16) || std::abs(prev->ofy - g.ofy) > (128 << 16))
        return -1;
    double t = (now - between.seen) / between.interval;
    return t >= 1 ? -1 : std::max(t, 0.0);
}

} // namespace

// The tag words: what MENU5's word sprites say (4D8.c _iconRects 0..3: EXIT,
// WORKSHOP, SAVE, Container; the padlock's lower sprites: Locked,
// Unlockable), read in its texture page.
const char* map_tag_word(int tag)
{
    switch (tag) {
    case PC_UI_MAP_TAG_ASHLEY: return "Ashley";
    case PC_UI_MAP_TAG_ICON1: return "Workshop";
    case PC_UI_MAP_TAG_ICON2: return "Save";
    case PC_UI_MAP_TAG_ICON3: return "Container";
    }
    return "";
}
const char* map_exit_word() { return "Exit"; }
const char* map_lock_word(int unlockable) { return unlockable ? "Unlockable" : "Locked"; }

// The colours of the markers (4D8.c _renderRoom), for the legend too.
unsigned map_marker_colour(int which, float a)
{
    switch (which) {
    case PC_UI_MAP_MARK_DOOR: return rgba(192, 192, 192, a);
    case PC_UI_MAP_MARK_EXIT: return rgba(0, 192, 192, a);
    case PC_UI_MAP_MARK_ENTERED: return rgba(255, 0, 128, a);
    case PC_UI_MAP_MARK_SPOT: return rgba(160, 160, 0, a);
    }
    return rgba(255, 255, 255, a);
}

// A tag as a pill (its word, small capitals) centred at cx with its bottom at
// y; returns its width. Ashley's is her mark: a gold dot in a ring.
float map_tag_pill(const Frame& f, const ui::Theme& t, int tag, float x, float y, bool draw, float a)
{
    if (tag == PC_UI_MAP_TAG_ASHLEY) {
        float w = 16;
        if (draw) {
            float cx = x + w * 0.5f, cy = y - 8;
            f.dl->AddCircleFilled(f.p(cx, cy), f.s(7.5f), fade(t.panel, 0.92f * a), 20);
            f.dl->AddCircle(f.p(cx, cy), f.s(7.5f), fade(t.gold, a), 20, f.s(1.4f));
            f.dl->AddCircleFilled(f.p(cx, cy), f.s(3.5f), fade(t.accent, a), 16);
        }
        return w;
    }
    std::string word = upper(tag < 0 ? map_exit_word() : map_tag_word(tag));
    float ts = t.map.tag_size, tw = measure(f, fonts.label, ts, word.c_str(), 0.2f), w = tw + 10;
    if (draw) {
        unsigned edge = tag < 0 ? map_marker_colour(PC_UI_MAP_MARK_EXIT, a) : map_marker_colour(PC_UI_MAP_MARK_SPOT, a);
        float h = ts + 6;
        f.dl->AddRectFilled(f.p(x, y - h), f.p(x + w, y), fade(t.panel, t.map.plate_alpha * a), f.s(3));
        f.dl->AddRect(f.p(x, y - h), f.p(x + w, y), edge, f.s(3), 0, f.s(1));
        text(f, fonts.label, ts, x + 5, y - h + 2, fade(t.bone, a), word.c_str(), 0.2f);
    }
    return w;
}

void map_padlock(const Frame& f, const ui::Theme& t, float cx, float cy, bool unlockable, float a)
{
    padlock_icon(f, cx, cy, unlockable, fade(t.gold, a), fade(t.bone, a), fade(t.bone, a));
}

// The native map in the layout rectangle (x0, y0) - (x1, y1): the ground, the
// rooms, the markers and (labels) the names. Returns 0 when there is nothing
// to draw (no published set). (dx, dy) moves the picture from the game's
// framing (layout units: the Map frame centres it in its cut-out).
int draw_map_native(const Frame& f, const ui::Theme& t, float x0, float y0, float x1, float y1, float a, bool labels,
    double time, float dx, float dy)
{
    const pc_ui_map_geometry* gp = map_geometry();
    if (!gp || !gp->valid)
        return 0;
    const pc_ui_map_geometry& g = *gp;
    const ui::MapLook& L = t.map;
    ImDrawList* dl = f.dl;
    stats.vsync = pc_vsync_count ? pc_vsync_count() : 0;
    stats.ever = true;
    stats.rect[0] = x0, stats.rect[1] = y0, stats.rect[2] = x1, stats.rect[3] = y1;
    stats.serial = g.serial, stats.rooms = g.room_count;
    stats.rooms_drawn = stats.faces = stats.lines = stats.labels = 0;
    stats.marks.clear();
    ImVec2 c0 = f.p(x0, y0), c1 = f.p(x1, y1);
    c0 = ImVec2(std::floor(c0.x), std::floor(c0.y)), c1 = ImVec2(std::ceil(c1.x), std::ceil(c1.y));
    dl->PushClipRect(c0, c1, true);

    // the ground: the theme's, opaque, with a faint survey grid
    dl->AddRectFilled(c0, c1, t.ground | 0xFF000000u);
    {
        unsigned grid = fade(t.rule, L.grid_alpha * a);
        float step = L.grid_step, cx = f.W * 0.5f, cy = 3.0f * 136;
        for (float x = cx - std::ceil((cx - x0) / step) * step; x <= x1; x += step)
            dl->AddLine(f.p(x, y0), f.p(x, y1), grid, 1.0f);
        for (float y = cy - std::ceil((cy - y0) / step) * step; y <= y1; y += step)
            dl->AddLine(f.p(x0, y), f.p(x1, y), grid, 1.0f);
    }

    // the camera and the vertices: this set's, or between the last two
    const pc_ui_map_geometry* prev = pc_ui_map_geometry_previous ? pc_ui_map_geometry_previous() : nullptr;
    double bt = between_t(g, prev);
    View view = view_of(g);
    if (bt >= 0) {
        View a = view_of(*prev);
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j)
                view.rot[i][j] = a.rot[i][j] + (view.rot[i][j] - a.rot[i][j]) * bt;
            view.t[i] = a.t[i] + (view.t[i] - a.t[i]) * bt;
        }
        view.ofx = a.ofx + (view.ofx - a.ofx) * bt, view.ofy = a.ofy + (view.ofy - a.ofy) * bt;
    }

    // The same picture as the last set's: a still map (the camera and the rooms
    // unchanged between the two sets) has nothing to move between them.
    if (bt >= 0 && same_picture(*prev, g))
        bt = -1;
    stats.between = bt;

    // The projection and the drawing order: kept while the map is still (the
    // same set, nothing in between, the same framing), so the images between
    // two game frames (interp_ui_modern) draw them again without redoing them.
    bool reuse = bt < 0 && proj.valid && proj.serial == g.serial && proj.W == f.W && proj.dx == dx && proj.dy == dy;
    std::vector<Projected>& pv = proj.pv;
    std::vector<char>& room_on = proj.room_on;
    std::vector<Prim>& prims = proj.prims;
    if (!reuse) {
        // project every vertex; a room with a vertex outside the game's depth
        // range is not drawn (_renderRoom returns before its first packet)
        pv.assign((size_t)g.vertex_count, Projected{});
        room_on.assign((size_t)g.room_count, 1);
        proj.rooms_drawn = 0;
        for (int r = 0; r < g.room_count; ++r) {
            const pc_ui_map_geo_room& gr = g.rooms[r];
            for (int i = 0; i < gr.vertex_count; ++i) {
                Projected& p = pv[(size_t)(gr.vertex_first + i)];
                const short* vb = g.vertices[gr.vertex_first + i];
                double v[3] = { (double)vb[0], (double)vb[1], (double)vb[2] };
                if (bt >= 0) {
                    const short* va = prev->vertices[gr.vertex_first + i];
                    for (int k = 0; k < 3; ++k)
                        v[k] = va[k] + (v[k] - va[k]) * bt;
                }
                p = project(view, v, f.W);
                p.x += dx, p.y += dy;
                if ((unsigned)(p.otz - 0x40) >= 0x7BFu)
                    room_on[(size_t)r] = 0;
            }
            proj.rooms_drawn += room_on[(size_t)r];
        }

        // back to front: the ordering table's slots by depth (the faces' deepest
        // corner; a line one slot nearer than its deepest end)
        prims.clear();
        prims.reserve((size_t)(g.face_count + g.line_count));
        for (int i = 0; i < g.face_count; ++i) {
            const pc_ui_map_geo_face& fc = g.faces[i];
            if (!room_on[(size_t)fc.room])
                continue;
            int d = 0;
            for (int k = 0; k < fc.count; ++k)
                d = std::max(d, pv[fc.v[k]].otz);
            prims.push_back({d, 0, i});
        }
        for (int r = 0; r < g.room_count; ++r) {
            if (!room_on[(size_t)r])
                continue;
            const pc_ui_map_geo_room& gr = g.rooms[r];
            for (int i = 0; i < gr.edge_count; ++i) {
                const pc_ui_map_geo_line& l = g.lines[gr.edge_first + i];
                prims.push_back({std::max(pv[l.a].otz, pv[l.b].otz) - 1, 1, gr.edge_first + i});
            }
            for (int i = 0; i < gr.line_count; ++i) {
                const pc_ui_map_geo_line& l = g.lines[gr.line_first + i];
                prims.push_back({std::max(pv[l.a].otz, pv[l.b].otz) - 1, 2, gr.line_first + i});
            }
        }
        std::stable_sort(prims.begin(), prims.end(), [](const Prim& p, const Prim& q) {
            return p.depth != q.depth ? p.depth > q.depth : p.kind < q.kind;
        });
        proj.valid = bt < 0, proj.serial = g.serial, proj.W = f.W, proj.dx = dx, proj.dy = dy;
    }
    stats.rooms_drawn = proj.rooms_drawn;
    ++(reuse ? stats.reused : stats.projected);

    for (const Prim& pr : prims) {
        if (pr.kind == 0) {
            const pc_ui_map_geo_face& fc = g.faces[pr.index];
            bool sel = g.rooms[fc.room].room == g.room;
            int r = 0, gg = sel ? 0x80 : 0x40, b = sel ? 0x40 : 0x80;
            ImVec2 p[4];
            unsigned c[4];
            for (int k = 0; k < fc.count; ++k) {
                const Projected& v = pv[fc.v[k]];
                p[k] = f.p(v.x, v.y);
                c[k] = dim(r, gg, b, v.fog, a);
            }
            poly_g(dl, p, c, fc.count);
            ++stats.faces;
            continue;
        }
        const pc_ui_map_geo_line& l = g.lines[pr.index];
        ++stats.lines;
        bool sel = g.rooms[l.room].room == g.room;
        const Projected &pa = pv[l.a], &pb = pv[l.b];
        ImVec2 A = f.p(pa.x, pa.y), B = f.p(pb.x, pb.y);
        if (pr.kind == 1) {
            // the outline: the game's four neighbour lines (additive, a quarter)
            // as a soft glow, then its core line (the selected room's green)
            if (L.glow_width > 0 && L.glow_alpha > 0)
                line_g(dl, A, B, dim(0, 0x80, 0xFF, pa.fog, L.glow_alpha * a), dim(0, 0x80, 0xFF, pb.fog, L.glow_alpha * a),
                    f.s(L.glow_width));
            int cr = 0, cg = sel ? 0xFF : 0x80, cb = sel ? 0x80 : 0xFF;
            if (L.outline_width > 0)
                line_g(dl, A, B, dim(cr, cg, cb, pa.fog, a), dim(cr, cg, cb, pb.fog, a), std::max(1.0f, f.s(L.outline_width)));
        } else {
            int cg = sel ? 0xFF : 0x40;
            if (L.line_width > 0 && L.line_alpha > 0)
                line_g(dl, A, B, dim(0, cg, 0x80, pa.fog, L.line_alpha * a), dim(0, cg, 0x80, pb.fog, L.line_alpha * a),
                    std::max(1.0f, f.s(L.line_width)));
        }
    }

    // the markers, in three passes so none covers another's words: the
    // crosses (a dark rim to read on the rooms; the way in pulsing where the
    // game blinks it), then above each its tags side by side (the game cycles
    // them every 32 frames) or a locked door's padlock and word, then (labels)
    // the door and area names beside their markers
    bool blink = std::fmod(time, 1.0) < 0.5;
    float pulse = 0.5f + 0.5f * std::cos((float)std::fmod(time, 1.0) * 2 * PI);
    struct Shown {
        const pc_ui_map_geo_mark* mk;
        float x, y;
    };
    std::vector<Shown> shown;
    for (int i = 0; i < g.mark_count; ++i) {
        const pc_ui_map_geo_mark& mk = g.marks[i];
        int r = -1;
        for (int k = 0; k < g.room_count; ++k)
            if (g.rooms[k].room == mk.room)
                r = k;
        if (r < 0 || !room_on[(size_t)r])
            continue;
        const Projected& p = pv[(size_t)mk.vertex];
        shown.push_back({&mk, p.x, p.y});
        int bits = 0;
        for (int k = 0; k < mk.tag_count; ++k)
            bits |= 1 << mk.tags[k];
        stats.marks.push_back({mk.room, mk.kind, bits, p.x, p.y, mk.label});
    }
    for (const Shown& s : shown) {
        const pc_ui_map_geo_mark& mk = *s.mk;
        float x = s.x, y = s.y;
        if (mk.kind & PC_UI_MAP_MARK_LOCK) {
            dl->AddCircleFilled(f.p(x, y), f.s(L.lock_dot + 0.8f), rgba(0, 0, 0, 0.7f * a), 10);
            dl->AddCircleFilled(f.p(x, y), f.s(L.lock_dot), fade(t.gold, a), 10);
            continue;
        }
        unsigned col;
        if (mk.kind & PC_UI_MAP_MARK_SPOT)
            col = map_marker_colour(PC_UI_MAP_MARK_SPOT, a);
        else if (mk.kind & PC_UI_MAP_MARK_ENTERED)
            col = map_marker_colour(PC_UI_MAP_MARK_ENTERED, a);
        else if (mk.kind & PC_UI_MAP_MARK_EXIT)
            col = map_marker_colour(PC_UI_MAP_MARK_EXIT, a);
        else
            col = map_marker_colour(PC_UI_MAP_MARK_DOOR, a);
        if (mk.kind & PC_UI_MAP_MARK_ENTERED) {
            dl->AddCircle(f.p(x, y), f.s(L.ring_size + L.ring_grow * (1 - pulse)),
                map_marker_colour(PC_UI_MAP_MARK_ENTERED, a * (0.35f + 0.65f * pulse)), 24, f.s(L.ring_width));
            if (!(mk.kind & PC_UI_MAP_MARK_SPOT) && !blink)
                col = map_marker_colour(PC_UI_MAP_MARK_ENTERED, a * 0.55f);
        }
        unsigned rim = rgba(0, 0, 0, 0.7f * a);
        float rr = L.cross_size, cw = L.cross_width;
        dl->AddLine(f.p(x - rr - 1, y), f.p(x + rr + 1, y), rim, f.s(cw + 2));
        dl->AddLine(f.p(x, y - rr - 1), f.p(x, y + rr + 1), rim, f.s(cw + 2));
        dl->AddLine(f.p(x - rr, y), f.p(x + rr, y), col, f.s(cw));
        dl->AddLine(f.p(x, y - rr), f.p(x, y + rr), col, f.s(cw));
    }
    for (const Shown& s : shown) {
        const pc_ui_map_geo_mark& mk = *s.mk;
        float x = s.x, y = s.y;
        if (mk.kind & PC_UI_MAP_MARK_LOCK) {
            // the padlock above, its word under it (the game's two sprites)
            std::string word = upper(map_lock_word(mk.lock_open));
            float ts = L.tag_size, tw = measure(f, fonts.label, ts, word.c_str(), 0.2f), h = ts + 5;
            map_padlock(f, t, x, y - 20 - h, mk.lock_open != 0, a);
            dl->AddRectFilled(f.p(x - tw * 0.5f - 5, y - 7 - h), f.p(x + tw * 0.5f + 5, y - 7),
                fade(t.panel, L.plate_alpha * a), f.s(3));
            text(f, fonts.label, ts, x - tw * 0.5f, y - 5 - h, fade(t.gold, a), word.c_str(), 0.2f);
            continue;
        }
        int tags[6], n = 0;
        if (mk.kind & PC_UI_MAP_MARK_EXIT)
            tags[n++] = -1;
        for (int k = 0; k < mk.tag_count && n < 6; ++k) {
            bool dup = false;
            for (int j = 0; j < n; ++j)
                dup |= tags[j] == mk.tags[k];
            if (!dup)
                tags[n++] = mk.tags[k];
        }
        if (n > 0) {
            float w = 0;
            for (int k = 0; k < n; ++k)
                w += map_tag_pill(f, t, tags[k], 0, 0, false, a) + (k ? 3 : 0);
            float tx = x - w * 0.5f;
            for (int k = 0; k < n; ++k)
                tx += map_tag_pill(f, t, tags[k], tx, y - 10, true, a) + 3;
        }
    }

    // the names: a plate beside the marker (below and to the right, else to
    // the left), moved down past the plates already placed, inside the
    // picture; a short leader from the marker
    if (labels) {
        float size = L.label_size;
        std::vector<ImVec4> placed;
        auto clash = [&](float a0, float b0, float a1, float b1) {
            for (const ImVec4& q : placed)
                if (a0 < q.z && a1 > q.x && b0 < q.w && b1 > q.y)
                    return true;
            return false;
        };
        for (const Shown& s : shown) {
            const pc_ui_map_geo_mark& mk = *s.mk;
            bool lock = (mk.kind & PC_UI_MAP_MARK_LOCK) != 0;
            if (!mk.label[0] || !(lock || (mk.kind & PC_UI_MAP_MARK_EXIT)))
                continue;
            float tw = measure(f, fonts.name, size, mk.label), w = tw + 16, h = size + 10;
            float bx = s.x + 18, by = s.y + 8;
            if (bx + w > x1 - 6)
                bx = s.x - 18 - w;
            bx = std::clamp(bx, x0 + 6, std::max(x0 + 6, x1 - 6 - w));
            for (int tries = 0; tries < 8 && clash(bx, by, bx + w, by + h); ++tries)
                by += h + 4;
            by = std::clamp(by, y0 + 6, std::max(y0 + 6, y1 - 6 - h));
            placed.push_back(ImVec4(bx, by, bx + w, by + h));
            unsigned edge = lock ? fade(t.gold, a) : map_marker_colour(PC_UI_MAP_MARK_EXIT, a);
            float ex = bx > s.x ? bx : bx + w, ey = by + h * 0.5f;
            dl->AddLine(f.p(s.x, s.y), f.p(ex, ey), fade(t.ash, 0.7f * a), f.s(1));
            dl->AddRectFilled(f.p(bx, by), f.p(bx + w, by + h), fade(t.panel, L.label_plate_alpha * a), f.s(3));
            dl->AddRectFilled(f.p(bx, by), f.p(bx + 2, by + h), edge);
            text(f, fonts.name, size, bx + 9, by + 4, fade(t.bone, a), mk.label);
            ++stats.labels;
        }
    }

    dl->PopClipRect();
    return 1;
}

} // namespace uidraw

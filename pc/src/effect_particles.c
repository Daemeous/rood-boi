/* Native adaptation of the retained gte-macros/s5.c decompilation candidate
 * for BATTLE/6E644.s. Preserves original packet layout and GTE stages, but is
 * not a matching decompilation claim. Uses an explicit host argument instead
 * of the original wrapper's implicit MIPS argument-register forwarding. */
#include "common.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/6E644.h"
#include "pc/src/game/SLUS_010.40/main.h"
#include "pc/src/gte_value.h"
#include <inline_c.h>
extern void pc_unimplemented(const char*);
typedef struct func_800D6E44_t {
    struct func_800D6E44_t* previous;
    struct func_800D6E44_t* next;
    short unk8;
    short unkA;
    int x;
    int y;
    int z;
    int dx;
    int dy;
    int dz;
    int unk24[3];
    int unk30[3];
    func_800D6CF_t sprite;
    int flags;
    union {
        u_int value;
        struct {
            u_int scale : 8;
            u_int depthMode : 4;
            u_int unk60_12 : 4;
            u_int unk62 : 16;
        } bits;
    } drawSettings;
    short unk64[2];
    short lifetime;
    u_char matrixIndex;
    u_char unk6B;
    u_char endEvent;
    u_char tickEvent;
    char unk6E[2];
    int unk70;
    func_800D2904_curves curves;
} func_800D6E44_t;

/* A host view of the game's particle node (func_800D2904_t, 5BF94.h): the two views must agree on every target. */
_Static_assert(__builtin_offsetof(func_800D6E44_t, sprite) == __builtin_offsetof(func_800D2904_t, sprite)
                   && __builtin_offsetof(func_800D6E44_t, curves)
                          == __builtin_offsetof(func_800D2904_t, colorCurves)
                   && sizeof(func_800D6E44_t) == sizeof(func_800D2904_t),
               "particle view != func_800D2904_t");

extern u_char vs_core_mathArcTangentTable[516];
/* Native particles (effect_native.c; absent in unit probes). */
extern void pc_particles_native_begin(void) __attribute__((weak));
extern int pc_particles_native_takes(int tiles, int bucket, int layered, int sz) __attribute__((weak));
extern void pc_particles_native_node(int tiles, const int* page_clut, const int* rgb, const int* xy, const int* uv,
    const int view[3], int sz, unsigned xy_centre, int bucket, const void* node, int age, unsigned source, const unsigned light[5], const short corners[][4][2]) __attribute__((weak));
extern void pc_particles_native_items(unsigned* start, unsigned* end, const int view[3], int layer, const void* node,
    int age) __attribute__((weak));
extern unsigned* pc_particles_native_end(unsigned* packet, unsigned* ot) __attribute__((weak));

void vs_effects_drawAnimatedSpriteParticles(void* head);

/* The Lua effect primitives (rood.effects; draw_items.c prim_native.inc) as this frame's items, projected through the battle camera: called at the start of
 * the frame's particle pass (pc_particles_native_end), where the packet cursor and the battle table are at hand. Returns the cursor past the markers. */
extern unsigned* pc_prim_lua_flush(unsigned* packet, unsigned* ot, const void* view, int near_clip) __attribute__((weak));
unsigned* vs_effects_primLuaFlush(unsigned* packet, unsigned* ot)
{
    if (!pc_prim_lua_flush)
        return packet;
    vs_gte_view view = vs_gte_view_of(&vs_view.viewMatrix, vs_gte_screen_current());
    return pc_prim_lua_flush(packet, ot, &view, vs_main_nearClip);
}


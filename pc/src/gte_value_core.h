/* The GTE's maths as values: plain types and the one entry point.
 *
 * A call takes a view (rotation, translation and projection parameters) and a
 * vector and returns what the GTE would have left in its registers, with the
 * GTE's own fixed-point rounding, clamping and FLAG bits (the arithmetic is
 * PsyCross's, pc/third_party/psycross/src/gte). It runs on a private register
 * set: the game's registers are neither read nor changed. The typed wrappers
 * (MATRIX, SVECTOR, VECTOR) are in gte_value.h. */
#ifndef ROOD_GTE_VALUE_CORE_H
#define ROOD_GTE_VALUE_CORE_H

#ifdef __cplusplus
extern "C" {
#endif

/* The projection: OFX and OFY as the registers hold them (16.16), H, and the
 * depth cue's DQA and DQB. */
typedef struct {
    int ofx, ofy, h, dqa, dqb;
    int zsf3, zsf4; /* the depth averages' scale (AVSZ3, AVSZ4) */
} vs_gte_screen;

/* Rotation, translation, projection. */
typedef struct {
    short rot[3][3];
    int t[3];
    vs_gte_screen screen;
} vs_gte_view;

/* The registers an operation writes; the others are zero.
 *   project:   sxy (SXY2 as stored by gte_stsxy), sx, sy, sz (SZ3), otz (SZ3 >> 2,
 *              as gte_stszotz stores it), ir0 (depth cue), ir, mac, flag.
 *   transform, rotate: ir (gte_stsv), mac (gte_stlvnl), flag. */
typedef struct {
    int sxy;
    short sx, sy;
    unsigned sz, otz;
    short ir0, ir[3];
    int mac[4];
    unsigned flag;
} vs_gte_result;

enum { VS_GTE_RTPS = 0x0180001, VS_GTE_RTV0TR = 0x0480012, VS_GTE_RTV0 = 0x0486012 };

/* Runs GTE operation `op` on vector v (three shorts); `caller` is the code
 * address the projection log attributes the work to. */
vs_gte_result vs_gte_run(int op, const vs_gte_view* view, const short v[3], const void* caller);

/* RotAverage4: v0..v2 by RTPT, v3 by RTPS, then AVSZ4. The registers a call leaves, as the libgte routine stores them:
 * sxy[0..3] (SXY2 after each), ir0 (the last), flag (the two operations' flags ORed), otz (the average of the four depths). */
typedef struct {
    int sxy[4];
    short ir0;
    unsigned flag;
    unsigned otz;
} vs_gte_result4;

vs_gte_result4 vs_gte_run4(const vs_gte_view* view, const short v[4][3], const void* caller);

/* Operations on plain values, with the registers' own arithmetic, saturation and flags:
 *   nclip: the sign of the screen triangle's area (MAC0) from three SXY words.
 *   avsz3: the average of three depths scaled by zsf3 (OTZ, the low 16 bits as MFC2 reads it).
 *   op0:   the outer product of the rotation's diagonal (the raw CTC2 values for R11, R22, R33) and IR (the raw MTC2
 *          values), MAC1..3 into mac. */
int vs_gte_nclip(unsigned sxy0, unsigned sxy1, unsigned sxy2);
unsigned vs_gte_avsz3(int zsf3, unsigned sz1, unsigned sz2, unsigned sz3);
/* MVMVA with the light matrix and the background colour (sf 1, mx 1, v 0, cv 1, lm 0): llm are the raw CTC2 values of
 * registers 8..12, bk those of 13..15, v the vector (three shorts); IR1..3 into ir. */
void vs_gte_light_transform(const unsigned llm[5], const unsigned bk[3], const short v[3], short ir[3]);
unsigned vs_gte_dpcs(unsigned far_color, unsigned rgbc, unsigned ir0);
void vs_gte_op0(unsigned r11, unsigned r22, unsigned r33, unsigned ir1, unsigned ir2, unsigned ir3, int mac[3]);

/* ApplyMatrixLV: the long vector v0 (VECTOR) rotated by the matrix m (MATRIX) into v1 (VECTOR; may be v0), on registers of
 * its own. */
void vs_gte_apply_matrix_lv(void* m, void* v0, void* v1);

/* A register context of its own, for code that works the coprocessor's registers directly (loads, one operation, reads
 * back) as scratch: each use makes one with vs_gte_ctx_init, so no state is shared between uses or threads. The calls
 * are the instructions' (MTC2, CTC2, MFC2, CFC2, COP2) on the context's registers. */
typedef struct {
    unsigned char opaque[1024] __attribute__((aligned(16)));
} vs_gte_ctx;
void vs_gte_ctx_init(vs_gte_ctx* ctx);
void vs_gte_mtc2(vs_gte_ctx* ctx, int reg, unsigned value);
void vs_gte_ctc2(vs_gte_ctx* ctx, int reg, unsigned value);
unsigned vs_gte_mfc2(vs_gte_ctx* ctx, int reg);
unsigned vs_gte_cfc2(vs_gte_ctx* ctx, int reg);
void vs_gte_cop2(vs_gte_ctx* ctx, int op);

/* The projection the game has set so far (SetGeomOffset, SetGeomScreen): the
 * one piece of GTE state left global, until the camera holds it. _current is
 * the one the view is drawn with (its distance through a host view's lens,
 * camera_stick.h pc_camera_lens_h); _game the game's own, as it set it. */
vs_gte_screen vs_gte_screen_current(void);
vs_gte_screen vs_gte_screen_game(void);
void vs_gte_reset_projection(void);
/* Set the camera's projection origin in whole pixels. */
void vs_gte_set_projection_origin(int x, int y);
void vs_gte_set_projection_distance(int distance);
void vs_gte_set_near_depth_cue(int near, int projection);

#ifdef __cplusplus
}
#endif
#endif

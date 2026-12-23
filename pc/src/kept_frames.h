#ifndef ROOD_KEPT_FRAMES_H
#define ROOD_KEPT_FRAMES_H
/* Which kept game-frame picture a copy of the other frame buffer reads (gpu_hw.c keep_frame, replay_frame; MENU5's afterimage): the
 * pictures are kept by recording, a slot each, and a copy in the recording after `seq` reads recording `seq`'s own. A frame the renderer
 * did not keep (no copy in it, not valid, its opening not matching, ...) leaves a gap the copy after it reads from the live capture, as the
 * game drew it, never an older slot: that would be another screen's or another effect's picture, or the picture the renderer happened to
 * keep. The one exception is a frame cut by the renderer itself (the recordings forgotten mid-frame: a new scale, the text atlas starting
 * afresh), which is not recorded whole and so never kept: the frame right after it reads the newest of the two before it. Pure, for its test
 * (pc/tests/kept_frames_test.c). */
#include <stdint.h>

typedef struct pc_kept_frame {
    uint32_t seq;
    int rect[4]; /* x, y, w, h (VRAM pixels) */
    int valid;
} pc_kept_frame;

/* The slot (of `count`) a copy in the recording after `seq` reads over texels r (x0, y0, x1, y1, exclusive) and the part of r it holds (out);
 * -1: none (the live capture). `cut`: the recording the renderer cut last, `cut_valid` whether there is one. */
static inline int pc_kept_frame_pick(const pc_kept_frame* kept, int count, uint32_t seq, uint32_t cut, int cut_valid, const int16_t* r,
    int* out)
{
    const uint32_t reach = cut_valid && cut == seq ? 2 : 0;
    int best = -1;
    for (int i = 0; i < count; ++i) {
        const int* p = kept[i].rect;
        const uint32_t back = seq - kept[i].seq;
        if (!kept[i].valid || back > reach || (best >= 0 && back >= seq - kept[best].seq)
            || !(r[0] < p[0] + p[2] && p[0] < r[2] && r[1] < p[1] + p[3] && p[1] < r[3]))
            continue;
        best = i;
    }
    if (best >= 0) {
        const int* p = kept[best].rect;
        out[0] = r[0] > p[0] ? r[0] : p[0], out[1] = r[1] > p[1] ? r[1] : p[1];
        out[2] = r[2] < p[0] + p[2] ? r[2] : p[0] + p[2], out[3] = r[3] < p[1] + p[3] ? r[3] : p[1] + p[3];
    }
    return best;
}
#endif

/* The kept pictures' rules (pc/src/kept_frames.h): a copy reads the recording just before its own; after a frame the renderer did not keep
 * it reads the live capture, never an older slot; only right after a frame the renderer cut does it read the newest of the two before. */
#include "kept_frames.h"

#include <assert.h>
#include <stdio.h>

static const int16_t whole[4] = { 0, 0, 320, 240 };

static void slots(pc_kept_frame* k, uint32_t a, uint32_t b, uint32_t c)
{
    const uint32_t seq[3] = { a, b, c };
    for (int i = 0; i < 3; ++i)
        k[i] = (pc_kept_frame){ seq[i], { 0, 0, 320, 240 }, seq[i] != 0 };
}

static void test_reads_the_frame_before(void)
{
    pc_kept_frame k[3];
    int out[4];
    slots(k, 10, 11, 12);
    assert(pc_kept_frame_pick(k, 3, 12, 0, 0, whole, out) == 2);
    assert(out[0] == 0 && out[1] == 0 && out[2] == 320 && out[3] == 240);
    assert(pc_kept_frame_pick(k, 3, 11, 0, 0, whole, out) == 1);
}

/* A copy frame (10), a plain frame the renderer did not keep (11), a copy frame (12): 12's copy reads the live capture of 11, not 10. */
static void test_a_gap_reads_the_live_capture(void)
{
    pc_kept_frame k[3];
    int out[4];
    slots(k, 9, 10, 0);
    assert(pc_kept_frame_pick(k, 3, 11, 0, 0, whole, out) == -1);
    /* (a cut long ago, or of another recording, changes nothing) */
    assert(pc_kept_frame_pick(k, 3, 11, 7, 1, whole, out) == -1);
    assert(pc_kept_frame_pick(k, 3, 11, 10, 1, whole, out) == -1);
}

/* Frame 11 cut by a new scale: 12 reads 10's picture; two cuts in a row (11 and 12): 13 reads 10's. Never three back. */
static void test_a_cut_reads_the_frame_before_it(void)
{
    pc_kept_frame k[3];
    int out[4];
    slots(k, 9, 10, 0);
    assert(pc_kept_frame_pick(k, 3, 11, 11, 1, whole, out) == 1);
    assert(pc_kept_frame_pick(k, 3, 12, 12, 1, whole, out) == 1);
    assert(pc_kept_frame_pick(k, 3, 13, 13, 1, whole, out) == -1);
}

static void test_the_part_outside_is_not_read(void)
{
    pc_kept_frame k[3];
    int out[4];
    slots(k, 0, 0, 5);
    k[2].rect[0] = 320; /* (the other buffer) */
    assert(pc_kept_frame_pick(k, 3, 5, 0, 0, whole, out) == -1);
    const int16_t straddle[4] = { 300, 10, 400, 20 };
    assert(pc_kept_frame_pick(k, 3, 5, 0, 0, straddle, out) == 2);
    assert(out[0] == 320 && out[1] == 10 && out[2] == 400 && out[3] == 20);
}

int main(void)
{
    test_reads_the_frame_before();
    test_a_gap_reads_the_live_capture();
    test_a_cut_reads_the_frame_before_it();
    test_the_part_outside_is_not_read();
    puts("kept_frames: ok");
    return 0;
}

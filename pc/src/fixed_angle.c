#include "fixed_angle.h"

/* Shared with the remaining SDK consumers in PsyCross. */
extern short rcossin_tbl[8192];
extern short ratan_tbl[1025];

static unsigned magnitude(int value)
{
    return value < 0 ? 0u - (unsigned)value : (unsigned)value;
}

int vs_core_mathSineQ12(int angle)
{
    const int value = rcossin_tbl[(magnitude(angle) & 4095u) * 2];
    return angle < 0 ? -value : value;
}

int vs_core_mathCosineQ12(int angle)
{
    return rcossin_tbl[(magnitude(angle) & 4095u) * 2 + 1];
}

int vs_core_mathAtan2Angle(int y, int x)
{
    const unsigned ax = magnitude(x), ay = magnitude(y);
    if (!(ax | ay))
        return 0;
    const int swap_axes = ay >= ax;
    const unsigned near = swap_axes ? ax : ay;
    const unsigned far = swap_axes ? ay : ax;
    /* Keep the wide-input approximation used when Q10 scaling would overflow. */
    const unsigned ratio = near < (1u << 21) ? (near << 10) / far : near / (far >> 10);
    int angle = ratan_tbl[ratio];
    if (swap_axes)
        angle = 1024 - angle;
    if (x < 0)
        angle = 2048 - angle;
    return y < 0 ? -angle : angle;
}

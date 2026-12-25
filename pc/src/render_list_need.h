/* The draw lists' array sizing rules (render.c "the lists' arrays, by kind"), as pure functions: what a kind needs of an array after one
 * of its lists ends, what a set's array is fitted to when a list of the kind takes it, and what a list grows an array to while filled.
 * render.c keeps the state; pc/tests/render_list_need_test.c drives these rules alone.
 *
 * Each kind keeps a need per array: the most its lists that use the array have used lately. The need follows a smaller use by
 * 1/LIST_NEED_DECAY of the gap per such list, kept in 1/LIST_NEED_ONE entries, so the fall is exponential, not one entry a list: a room's
 * larger lists keep their size across the room, and a smaller room's lists shrink the sets within a few hundred lists. A list that does
 * not use the array leaves its need as it is (blended actors' translucent sequences among opaque actors' none: the need follows the
 * blended ones). The array is no longer needed (need 0: freed as sets are fitted) once LIST_UNUSED_LISTS lists of the kind in a row have
 * not used it, so a kind whose lists use it some of the time keeps it.
 *
 * A set taken for a list is fitted to its kind's need: an array whose need is 0 is freed, one under the need is grown to it plus the
 * slack (so the list does not grow while filled), one over LIST_SHRINK times that is cut to it. A list that outgrows an array grows it to
 * its use plus the slack, by at least a quarter each time (geometric while filled one entry at a time), not twice: a set is then cut only
 * when its kind's need has fallen to under half of what grew it. Engine internals, not settings: memory against reallocation, measured
 * with render_list_memory_smoke and checked with render_list_need_test. */
#ifndef ROOD_RENDER_LIST_NEED_H
#define ROOD_RENDER_LIST_NEED_H

enum {
    LIST_NEED_DECAY = 64, /* lists using the array for the need to come down about 1/e of the way to a smaller use (exponential, per list) */
    LIST_NEED_ONE = 1024, /* the need's fixed point: one entry */
    LIST_UNUSED_LISTS = 64, /* lists of the kind in a row without a use of an array before it is no longer needed */
    LIST_SLACK_DIV = 4, /* a fitted array holds the need plus a quarter */
    LIST_SHRINK = 2, /* an array is cut when it holds more than twice its fitted size */
};

/* A list of the kind ended having used `used` entries of the array: its need (1/LIST_NEED_ONE entries) and its run of lists without a use. */
static inline void list_need_update(long long* need, int* unused, int used)
{
    if (used) {
        long long use = (long long)used * LIST_NEED_ONE;
        *need = use >= *need ? use : *need - (*need - use) / LIST_NEED_DECAY;
    }
    *unused = used ? 0 : *unused < LIST_UNUSED_LISTS ? *unused + 1 : LIST_UNUSED_LISTS;
    if (*unused >= LIST_UNUSED_LISTS)
        *need = 0;
}
/* The need in entries (rounded up). */
static inline int list_need_entries(long long need)
{
    return (int)((need + LIST_NEED_ONE - 1) / LIST_NEED_ONE);
}
/* The capacity an array of `capacity` entries is fitted to for a list whose kind needs `need` entries (the same: left alone; 0: freed). */
static inline int list_fit_capacity(int capacity, int need)
{
    if (!need)
        return 0;
    int fitted = need + (need + LIST_SLACK_DIV - 1) / LIST_SLACK_DIV;
    return capacity < need || capacity > LIST_SHRINK * fitted ? fitted : capacity;
}
/* The capacity a list grows an array of `capacity` entries to when it needs `minimum`. */
static inline int list_grow_capacity(int capacity, int minimum)
{
    int grown = minimum + (minimum + LIST_SLACK_DIV - 1) / LIST_SLACK_DIV;
    int step = capacity + (capacity + LIST_SLACK_DIV - 1) / LIST_SLACK_DIV;
    if (grown < step)
        grown = step;
    return grown < 4 ? 4 : grown;
}

#endif

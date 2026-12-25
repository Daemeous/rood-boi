/* The draw lists' array sizing rules (pc/src/render_list_need.h), driven alone: a kind's lists pass through a ring of slots, each list
 * retiring the slot's last (its use updates the kind's need), taking that slot's set fitted to the need, then filling it (growing it
 * past its capacity). Every resize, growth and free is an event.
 *
 * - a few small users among many lists that do not use the array (blended actors' 3-entry translucent sequences among opaque actors):
 *   once settled the need holds at their use, every set holds it, and there are no events;
 * - users of several sizes among non-users: the need holds at the largest, no events once settled;
 * - a kind that stops using an array: its need holds for LIST_UNUSED_LISTS - 1 lists without a use, is 0 at the LIST_UNUSED_LISTS-th, and
 *   the next fit frees the array;
 * - the fit and the growth: a set within [need, LIST_SHRINK x fitted] is left alone, a list filled one entry at a time grows
 *   geometrically.
 * A decay that falls one entry a list (or follows the lists that do not use the array) frees the small users' arrays between them. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "render_list_need.h"

static int failures;
#define CHECK(ok, ...) do { if (!(ok)) { ++failures; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } \
                            else { printf("ok:   "); printf(__VA_ARGS__); printf("\n"); } } while (0)

enum { RING = 64, MAX_LISTS = 20000 };
typedef struct {
    long long need;
    int unused;
    int capacity[RING], last_use[RING];
    int begun;
    long events, frees;
} ring;

/* One list of the kind begins in the next slot and uses `use` entries. */
static void list(ring* r, int use)
{
    int slot = r->begun % RING;
    if (r->begun >= RING)
        list_need_update(&r->need, &r->unused, r->last_use[slot]);
    int fitted = list_fit_capacity(r->capacity[slot], list_need_entries(r->need));
    if (fitted != r->capacity[slot]) {
        ++r->events;
        r->frees += !fitted;
        r->capacity[slot] = fitted;
    }
    while (use > r->capacity[slot]) {
        r->capacity[slot] = list_grow_capacity(r->capacity[slot], use);
        ++r->events;
    }
    r->last_use[slot] = use;
    ++r->begun;
}

static void small_users(void)
{
    ring r;
    memset(&r, 0, sizeof r);
    for (int i = 0; i < 4000; ++i) /* (settling) */
        list(&r, i % 9 == 0 ? 3 : 0);
    long events = r.events, frees = r.frees;
    int smallest = 1 << 30;
    for (int i = 4000; i < 12000; ++i) {
        list(&r, i % 9 == 0 ? 3 : 0);
        for (int s = 0; s < RING; ++s)
            smallest = r.capacity[s] < smallest ? r.capacity[s] : smallest;
    }
    CHECK(list_need_entries(r.need) == 3, "3-entry users 1 list in 9: the need holds at 3 (%d)", list_need_entries(r.need));
    CHECK(smallest >= 3, "3-entry users 1 list in 9: every set holds at least 3 entries throughout (smallest %d)", smallest);
    CHECK(r.events == events && r.frees == frees, "3-entry users 1 list in 9: no resizes or frees once settled (%ld, %ld frees)",
          r.events - events, r.frees - frees);
}

static void mixed_sizes(void)
{
    static const int uses[] = { 20, 0, 0, 0, 37, 0, 0, 25, 0, 0, 0, 0, 40, 0, 31, 0, 0 };
    const int n = (int)(sizeof uses / sizeof uses[0]);
    ring r;
    memset(&r, 0, sizeof r);
    for (int i = 0; i < 4000; ++i)
        list(&r, uses[i % n]);
    long events = r.events;
    for (int i = 4000; i < 12000; ++i)
        list(&r, uses[i % n]);
    int need = list_need_entries(r.need);
    CHECK(need >= 36 && need <= 40, "users of 20 to 40 entries among non-users: the need holds near the largest (%d)", need);
    CHECK(r.events == events, "users of 20 to 40 entries among non-users: no resizes or frees once settled (%ld)", r.events - events);
}

static void stops(void)
{
    long long need = 0;
    int unused = 0;
    for (int i = 0; i < 1000; ++i)
        list_need_update(&need, &unused, 5);
    int held = 0;
    for (int i = 1; i < LIST_UNUSED_LISTS; ++i) {
        list_need_update(&need, &unused, 0);
        held += list_need_entries(need) == 5;
    }
    CHECK(held == LIST_UNUSED_LISTS - 1, "a kind that stops: the need holds at 5 for %d lists without a use (%d did)",
          LIST_UNUSED_LISTS - 1, held);
    list_need_update(&need, &unused, 0);
    CHECK(need == 0, "a kind that stops: the need is 0 at the %dth list without a use (%d)", LIST_UNUSED_LISTS, list_need_entries(need));
    CHECK(list_fit_capacity(7, list_need_entries(need)) == 0, "...and the next fit frees the array");
    list_need_update(&need, &unused, 2);
    CHECK(list_need_entries(need) == 2 && unused == 0, "a use again: the need is the use (%d), the run starts over", list_need_entries(need));

    ring r; /* (through the ring: the frees come after the last use's list has left it, and not before) */
    memset(&r, 0, sizeof r);
    for (int i = 0; i < 2000; ++i)
        list(&r, 5);
    long frees = r.frees;
    int first_free = -1;
    for (int i = 0; i < 2000 && first_free < 0; ++i) {
        list(&r, 0);
        if (r.frees > frees)
            first_free = i;
    }
    CHECK(first_free == RING + LIST_UNUSED_LISTS - 1, "a kind that stops, through a ring of %d: the first free at its %dth list without a "
          "use (want %d)", RING, first_free, RING + LIST_UNUSED_LISTS - 1);
}

static void sizing(void)
{
    CHECK(list_fit_capacity(10, 8) == 10, "a set between the need and twice the fitted size is left alone");
    CHECK(list_fit_capacity(6, 8) == 10, "a set under the need is grown to it plus the slack (10)");
    CHECK(list_fit_capacity(21, 8) == 10 && list_fit_capacity(20, 8) == 20, "a set over twice the fitted size is cut to it");
    int capacity = 0, grows = 0;
    for (int use = 1; use <= 10000; ++use)
        if (use > capacity)
            capacity = list_grow_capacity(capacity, use), ++grows;
    CHECK(grows <= 40, "a list filled one entry at a time to 10000 grows %d times (geometric)", grows);
}

int main(void)
{
    small_users();
    mixed_sizes();
    stops();
    sizing();
    printf("render_list_need_test: %s\n", failures ? "FAIL" : "ok");
    return failures ? 1 : 0;
}

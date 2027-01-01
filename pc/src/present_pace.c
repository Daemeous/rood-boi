/* The images' places in time (present_pace.h). */
#include <math.h>
#include <string.h>
#include "present_pace.h"

static const double WHOLE = 0.02;        /* a cap this near a whole number of refreshes is one (239.76 Hz over 59.94 * 2) */
static const double READY_UP = 4, READY_DOWN = 64; /* pc_pace ready: the part of the way it goes */
static const double READY_OVER = 8e5; /* at most so much over the usual (ns): later than that, a picture misses its refresh rather than all of them the player's hand */
static const int JUDGED = 48;            /* images per verdict on the machine */
static const int LATE_MOST = 8;          /* late ones among them that are not chance */
static const double STEPS = 128, LONGEST = 1.5; /* the kept refresh: averaged over so many pictures, at most so many of the reported one */
static const double PULL = 8;              /* the grid goes this part of the way to where a picture was seen */
static const double ROOM_FIRST = 1.5e6, ROOM_LEAST = 5e5, ROOM_STEP = 1e5; /* pc_pace room (ns): wider after a picture that missed its refresh, narrower slowly */
static const double FREE = 1.0 / 32;        /* refreshes left free, a field */
static const double SOON = 0.25;           /* seen within this part of a refresh is at once */
static const double FOLLOWS = 0.9, LEADS = 0.6; /* pc_pace soon over the first: the display follows; under the second: no more */
static const int BEHIND_FOR = 12, BEHIND_MOST = 2;
static const double NO_WAIT = 0.25;         /* a wait for less of a refresh is the call's own time, on a busy machine */
static const double BUSY = 2.0 / 3;        /* the most of the time that goes into drawing images: the rest is the game's own records' */
static const double BUSY_CARD = 0.8;       /* the same for the graphics card */
static const double TRY_FIRST = 5e9, TRY_MOST = 80e9; /* the faster rate is tried again after so long (ns), twice as long after each failure */

pc_pace_plan pc_pace_plan_for(double refresh_ns, double field_ns, int cap)
{
    double refreshes = field_ns / refresh_ns; /* a field */
    if (refreshes < 1 + WHOLE)
        return (pc_pace_plan) { 0, 1 };
    if (cap <= 0 || cap >= refreshes * (1 - WHOLE))
        return (pc_pace_plan) { 1, 0 };
    double step = refreshes / cap, whole = floor(step + 0.5);
    if (fabs(step - whole) < WHOLE * whole)
        return (pc_pace_plan) { (int)whole, 0 };
    return (pc_pace_plan) { 0, cap };
}

/* How much later than half-way between two refreshes a picture can be presented and still be seen at the next. */
static double spare(const pc_pace* p) { return p->tells && !p->follows ? fmax(p->refresh_ns / 2 - p->room, 0) : 0; }
static pc_pace_plan plan_now(const pc_pace* p)
{
    pc_pace_plan plan = pc_pace_plan_for(p->refresh_ns, p->field_ns, p->cap);
    if (p->follows && plan.every > 1) /* (no refreshes to count: even places in the field) */
        plan = (pc_pace_plan) { 0, p->cap };
    if (!p->slower)
        return plan;
    if (plan.every) { /* fewer images, still evenly spaced, while that leaves one a field */
        plan.every += p->slower;
        const double images = p->field_ns / (plan.every * p->refresh_ns);
        if (!p->tells && images >= 1) /* (nothing to count refreshes by: as many every field) */
            return (pc_pace_plan) { 0, (int)floor(images + WHOLE) };
        if (plan.every * p->refresh_ns <= p->field_ns * (1 + WHOLE))
            return plan;
        return (pc_pace_plan) { 0, 1 };
    }
    plan.images = plan.images - p->slower < 1 ? 1 : plan.images - p->slower;
    return plan;
}
static double images_now(const pc_pace* p) /* a field */
{
    pc_pace_plan plan = plan_now(p);
    return plan.every ? p->field_ns / (plan.every * p->refresh_ns) : plan.images;
}
/* Drawing at this rate takes more than the renderer or the graphics card has. */
static int busy(const pc_pace* p)
{
    double images = images_now(p);
    return p->cost > 2 * p->refresh_ns || p->cost * images > BUSY * p->field_ns || p->card * images > BUSY_CARD * p->field_ns || (!p->apart && images > 1 + WHOLE && p->card + p->cost > BUSY_CARD * p->field_ns / images) /* (one queue: an image is drawn between two presents) */;
}
static int slowest(const pc_pace* p) { pc_pace_plan plan = plan_now(p); return !plan.every && plan.images == 1; }

static void count_images(pc_pace* p)
{
    const pc_pace_plan plan = plan_now(p);
    if (!plan.images)
        p->owed += p->field_ns / (plan.every * p->refresh_ns) - (plan.every == 1 ? FREE : 0);
    p->count = plan.images ? plan.images : (int)floor(p->owed + WHOLE);
    p->count = p->count < 1 ? 1 : p->count;
    p->owed = plan.images ? 0 : fmin(p->owed - p->count, 1);
}
void pc_pace_field(pc_pace* p, long long start, long long done, long long now, double refresh_hz, long long field_ns, int cap, int follow)
{
    double said_ns = refresh_hz > 1 ? 1e9 / refresh_hz : (double)field_ns;
    if (said_ns != p->said_ns || cap != p->cap || (double)field_ns != p->field_ns) {
        const int showing = p->showing, apart = p->apart, tells = p->tells;
        memset(p, 0, sizeof *p);
        p->showing = showing, p->apart = apart, p->tells = tells, p->room = ROOM_FIRST;
        p->said_ns = p->refresh_ns = said_ns, p->field_ns = (double)field_ns, p->cap = cap;
        p->grid = (double)now, p->try_after = TRY_FIRST, p->slot = -1;
    }
    double want = 0;
    if (follow && p->field_ns / p->refresh_ns >= 1 + WHOLE) {
        /* (a picture reaches the window when the card is done with it) */
        if (!p->ready)
            p->ready = p->usual = (double)(done - start) + p->card;
        /* (presented later than its time by this much, it is still seen at its refresh) */
        want = fmin(p->ready, p->usual + READY_OVER) - spare(p);
        want = want > 1.5 * p->field_ns ? 1.5 * p->field_ns : want;
    } else
        p->lag = 0;
    p->lag += (want - p->lag) / 8;
    p->start = (double)start + p->lag, p->images = 0, p->moved = 0;
    if (!p->apart && p->slower && slowest(p)) /* (the last picture goes to the card before the image drawn now, which would hold it up) */
        for (int i = 0; i < p->queued; i++)
            p->queue[(p->head + i) % PC_PACE_QUEUE].at = p->queue[(p->head + i) % PC_PACE_QUEUE].at < now ? p->queue[(p->head + i) % PC_PACE_QUEUE].at : now;
    if (p->slower && busy(p) && !slowest(p)) /* (the kept refresh moved, and with it what this many steps leave) */
        ++p->slower, ++p->slowed, p->try_at = (double)now + p->try_after;
    if (p->slower && (double)now >= p->try_at) {
        --p->slower;
        if (busy(p)) { /* (no need to try) */
            ++p->slower, p->try_at = (double)now + p->try_after;
            count_images(p);
            return;
        }
        p->window = p->late = 0, p->trying = 1;
        p->try_at = (double)now + p->try_after; /* (failed before then: twice as long, judge) */
    }
    count_images(p);
}

static double grid_from(const pc_pace* p, double t) { return p->grid + ceil((t - p->grid) / p->refresh_ns) * p->refresh_ns; }

void pc_pace_drawn(pc_pace* p, long long at, long long took_ns, long long now_ns)
{
    double now = (double)now_ns, took = (double)took_ns;
    p->cost += (took - p->cost) / 16;
    p->late += now > (double)at + p->refresh_ns / 2;
    if (++p->window < JUDGED && p->late < LATE_MOST)
        return;
    if ((p->late >= LATE_MOST || busy(p)) && !slowest(p)) {
        if (p->trying)
            p->try_after = now < p->try_at ? p->try_after * 2 : TRY_FIRST;
        p->try_after = p->try_after > TRY_MOST ? TRY_MOST : p->try_after;
        ++p->slower, p->trying = 0;
        ++p->slowed, p->slowed_late += p->late >= LATE_MOST;
        p->try_at = now + p->try_after;
    }
    p->window = p->late = 0;
}
int pc_pace_slot(const pc_pace* p)
{
    unsigned used = (p->slot >= 0 ? 1u << p->slot : 0) | (p->showing ? 1u << (p->showing - 1) : 0);
    for (int i = 0; i < p->queued; i++)
        used |= 1u << p->queue[(p->head + i) % PC_PACE_QUEUE].slot;
    for (int s = 0; s < PC_PACE_SLOTS; s++)
        if (!(used >> s & 1))
            return s;
    return -1;
}
void pc_pace_push(pc_pace* p, struct pc_pace_show show)
{
    if (p->queued == PC_PACE_QUEUE)
        p->head = (p->head + 1) % PC_PACE_QUEUE, --p->queued;
    p->queue[(p->head + p->queued++) % PC_PACE_QUEUE] = show;
}
int pc_pace_next(pc_pace* p, long long now, struct pc_pace_show* show, long long* next)
{
    *next = 0;
    while (p->queued) {
        struct pc_pace_show* e = &p->queue[p->head];
        if (!e->first && e->at - (long long)(p->refresh_ns / 2) > now) {
            *next = e->at - (long long)(p->refresh_ns / 2);
            return 0;
        }
        struct pc_pace_show* after = &p->queue[(p->head + 1) % PC_PACE_QUEUE];
        const int gone = p->queued > 1 && (after->at <= now || (double)now > (double)e->at + p->refresh_ns / 2);
        if (!gone)
            *show = *e, p->showing = e->slot + 1;
        else
            after->first |= e->first, after->from = e->from, ++p->left_out;
        p->head = (p->head + 1) % PC_PACE_QUEUE, --p->queued;
        if (!gone)
            return 1;
    }
    return 0;
}

int pc_pace_image(pc_pace* p, long long now_ns, long long* at, float* phase)
{
    pc_pace_plan plan = plan_now(p);
    double now = (double)now_ns, half = p->refresh_ns / 2, end = p->start + p->field_ns;
    const int field_rate = p->field_ns / p->refresh_ns < 1 + WHOLE; /* the display's: one a field, as soon as the frame is ready, for the refresh it ends at */
    if (field_rate || (p->slower && slowest(p))) { /* (no time for more: one a field, always at the same place in it) */
        *at = (long long)(p->start + (field_rate ? 0 : spare(p))), *phase = field_rate ? 0.999f : 0;
        p->last = p->shown = p->start;
        return !p->images++;
    }
    if (!p->tells || (p->follows && plan.images)) { /* (a display that follows is ready when the picture is) */
        if (p->images >= p->count)
            return 0;
        *phase = (float)p->images / (float)p->count;
        p->last = p->shown = p->start + p->images++ * p->field_ns / p->count;
        *at = (long long)p->last;
        return 1;
    }
    for (;;) {
        double from = p->last + half > p->start ? p->last + half : p->start, due = grid_from(p, from);
        if (now > due + half)
            due = grid_from(p, now - half); /* its refresh is past: the next, and the steps go on from there */
        p->grid = due; /* (counted from the last refresh used: the kept refresh changes) */
        if (due >= end) {
            if (p->images)
                return 0;
            due = end - 1; /* (a field shows its frame, however late) */
        }
        const double parts = plan.every ? p->field_ns / (plan.every * p->refresh_ns) : 0;
        /* A cap's steps start with the field where they go into it: further on than the next refresh, the player's hand would wait for the rhythm. */
        if (!p->images && plan.every > 1 && parts > 0.9 && fabs(parts - floor(parts + 0.5)) < WHOLE * parts
            && p->shown + plan.every * p->refresh_ns > fmax(p->start, now - half) + 1.15 * p->refresh_ns)
            p->shown = due - plan.every * p->refresh_ns;
        double wanted = plan.every ? p->shown + plan.every * p->refresh_ns - half : p->start + p->images * p->field_ns / plan.images;
        p->last = due;
        if ((due < wanted || (plan.images && p->images >= plan.images)) && (p->images || due + p->refresh_ns < end))
            continue; /* a refresh the cap leaves out */
        p->shown = due, ++p->images;
        *at = (long long)due;
        double place = (due - p->start) / p->field_ns;
        *phase = (float)(place < 0 ? 0 : place > 0.999 ? 0.999 : place);
        return 1;
    }
}

static void move(pc_pace* p, double by)
{
    p->grid += by, p->last += by, p->shown += by, p->moved += by;
    for (int i = 0; i < p->queued; i++)
        p->queue[(p->head + i) % PC_PACE_QUEUE].at += (long long)by;
}
static void keep_refresh(pc_pace* p, double longer)
{
    const double most = p->said_ns * (LONGEST - 1);
    p->longer += (longer - p->longer) / STEPS;
    p->longer = p->longer > most ? most : p->longer < -most / 2 ? -most / 2 : p->longer;
    p->refresh_ns = p->said_ns + p->longer;
}
void pc_pace_ready(pc_pace* p, const struct pc_pace_show* show, long long drawn, long long rest_ns)
{
    const double before = p->ready, took = (double)((drawn > show->given ? drawn : show->given) + rest_ns - show->from) - p->ready;
    if (show->first && (drawn || took < 0 || (double)show->given > (double)show->at - p->refresh_ns / 2)) /* (else only known to be ready by then) */
        p->ready += took / (took > 0 ? READY_UP : READY_DOWN), p->usual += (took + before - p->usual) / 32;
}
void pc_pace_shown(pc_pace* p, long long waited_ns)
{
    p->showing = 0;
    if (p->tells)
        return;
    /* (the window's queue was full: pictures wait in it, and the display is slower than it says, or was late) */
    const double early = (double)waited_ns < NO_WAIT * p->refresh_ns ? 0 : fmin((double)waited_ns, p->refresh_ns) + p->refresh_ns;
    if (early > 0)
        ++p->full, p->owed -= 2; /* (two refreshes without one empty it) */
    keep_refresh(p, 0.8 * (p->refresh_ns - p->said_ns + early));
}
void pc_pace_seen(pc_pace* p, long long at, long long presented, long long seen_ns)
{
    const double seen = (double)seen_ns, aimed = (double)at + p->refresh_ns / 2;
    const double steps = floor((seen - aimed) / p->refresh_ns + 0.5); /* refreshes after the one it was for */
    const double step = seen - p->seen, whole = floor(step / p->refresh_ns + 0.5);
    p->soon += ((seen - (double)presented < SOON * p->refresh_ns) - p->soon) / 16;
    p->follows = p->soon > (p->follows ? LEADS : FOLLOWS);
    if (p->follows) { /* (moving the grid to where it was seen would move that, too) */
        keep_refresh(p, 0);
        p->seen = seen, p->behind = p->behind_for = 0;
        return;
    }
    if (p->seen && whole >= 1 && whole <= 4)
        keep_refresh(p, step / whole - p->said_ns);
    p->seen = seen;
    const double before = aimed - (double)presented; /* presented so long before its refresh */
    const int in_time = before >= p->room;
    /* In time, and still seen so many refreshes later each time: the way to the display takes them. */
    if (in_time && (int)steps != p->behind) {
        if (++p->behind_for >= BEHIND_FOR)
            p->behind = steps < 0 ? 0 : steps > BEHIND_MOST ? BEHIND_MOST : (int)steps, p->behind_for = 0;
    } else if (in_time && p->behind_for)
        --p->behind_for;
    if (before < p->refresh_ns / 2 - ROOM_STEP && in_time && (int)steps > p->behind) /* (later than usual, and the room was not enough) */
        p->room = fmin(p->room + ROOM_STEP, p->refresh_ns / 2);
    else
        p->room -= (p->room - ROOM_LEAST) / 512;
    move(p, (seen - aimed - steps * p->refresh_ns) / PULL);
}
void pc_pace_card(pc_pace* p, long long took_ns) { p->card += ((double)took_ns - p->card) / 16; }

/* Display pacing's schedule (present_pace.c) against a made display and machine: a queue of images the display takes one from at each
 * refresh (FIFO), a present that is asked for again while the queue is full, a game whose work ends some way into its field, an image that costs time.
 * What counts is what a player sees: the refreshes each image is shown at, and the game's time in it. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "present_pace.h"

enum { MOST = 60000, QUEUE = 3 };
static const double FIELD = 1e9 / 59.94;
static int failures;
static unsigned seed;
static double zero_at; /* where the display's refreshes lie against the game's fields (of a refresh) */
static double chance(void) { seed = seed * 1664525u + 1013904223u; return (double)(seed >> 8) / (double)(1 << 24); }

typedef struct {
    double images_a_second, uneven; /* the share of images whose step (refreshes) is not the usual one */
    double drift;                   /* the most the game's time in an image is off its time on the display, from image to image (ms, 95 %) */
    int usual;                      /* the usual step */
    double delay;                   /* a field's first image is seen so much later than drawn and presented at once, on average (ms) */
    double behind, held;            /* the longest a field waited for the renderer, and a field's drawing held it (ms) */
} seen;
static int order(const void* a, const void* b) { double d = *(const double*)a - *(const double*)b; return (d > 0) - (d < 0); }

static double at[MOST], game[MOST], now, vblank, zero; /* now: the renderer's */
static double card_free, card_done[PC_PACE_SLOTS];     /* when the graphics card is done with what it was given; with each picture */
static double show_now;                                /* the thread that shows the pictures: its own time, and it waits for the display */
static long long refresh[MOST], last;                  /* the refresh the last queued image is shown at */
static int n;
static double stalls; /* the chance that the display misses a refresh, each image */
static int tells;      /* the display says when a picture was seen */
static int follows;    /* it shows a picture at once, if its last is a refresh old (a variable refresh rate) */
static int compositor; /* the refreshes the way to the display takes of its own */
static const double LATCH = 0.4e6; /* a picture presented later than this before a refresh is seen at the next one */
static double on_display[MOST], direct[MOST]; /* a field's first image: from its work's end to the display, and what it takes drawn and presented at once */
static double ready_at[8192], direct_at[8192];
static int shown_fields;
static struct { long long at, presented; double seen; } flying[PC_PACE_QUEUE];
static int in_flight;
static double last_seen;
static void land(pc_pace* p)
{
    show_now = fmax(show_now, flying[0].seen);
    pc_pace_seen(p, flying[0].at, flying[0].presented, (long long)flying[0].seen);
    for (int i = 1; i < in_flight; i++)
        flying[i - 1] = flying[i];
    --in_flight;
}
static void show_until(pc_pace* p, double t, int counts)
{
    struct pc_pace_show show;
    long long next;
    while (show_now < t) {
        if (in_flight && (in_flight > p->behind || flying[0].seen <= t)) {
            if (flying[0].seen > t && in_flight <= p->behind)
                return;
            land(p);
            continue;
        }
        if (!pc_pace_next(p, (long long)show_now, &show, &next)) {
            show_now = next && (double)next < t ? fmax(show_now, (double)next) : t;
            continue;
        }
        const double done = p->apart ? card_done[show.slot] : card_free;
        const int wait = done > show_now + 0.05e6;
        show_now = fmax(show_now + 0.05e6, done);
        pc_pace_ready(p, &show, wait ? (long long)done : 0, 50000);
        show_now = fmax(show_now, (double)show.at);
        const double presented = show_now;
        long long vb = (long long)ceil((show_now + LATCH - zero) / vblank) + compositor;
        double waited = 0;
        if (last - vb >= QUEUE - 1) { /* full: until the display has taken one */
            double free_at = zero + (double)(last - QUEUE + 1) * vblank;
            waited = free_at - show_now, show_now = free_at, vb = last - QUEUE + 2;
        }
        last = vb > last ? vb : last + 1;
        if (stalls > 0 && chance() < stalls)
            zero += vblank;
        double seen_at = zero + (double)last * vblank;
        if (follows) {
            seen_at = fmax(presented + 0.3e6, last_seen + vblank);
            last = (long long)floor((seen_at - zero) / vblank + 0.5);
        }
        last_seen = seen_at;
        if (counts && n < MOST)
            at[n] = seen_at, refresh[n] = last, game[n] = (double)show.field * FIELD + show.phase * FIELD, ++n;
        if (counts && show.first && shown_fields < MOST)
            on_display[shown_fields] = seen_at - ready_at[show.field % 8192], direct[shown_fields++] = direct_at[show.field % 8192] - ready_at[show.field % 8192];
        pc_pace_shown(p, (long long)waited + 50000);
        if (tells)
            flying[in_flight].at = show.at, flying[in_flight].presented = (long long)presented, flying[in_flight++].seen = seen_at;
    }
}
static int apart = 1; /* the pictures' way to the window is not behind the card's other work */
static double card; /* an image's time on the graphics card (ms), which holds two at most: the third is waited for */
/* `said`: the rate the display reports, `real`: its own. `work`: the game's part of a field (ms), up to `jitter` more. `cost`: an image (ms). */
static seen play(double said, double real, int cap, double work, double jitter, double cost, int seconds)
{
    pc_pace p = { 0 };
    seed = 1;
    double behind = 0, held = 0;
    now = 1e12, vblank = 1e9 / real, zero = 1e12 + zero_at * vblank, last = 0, n = 0, card_free = 0, show_now = now, p.apart = apart, p.tells = tells, in_flight = 0, shown_fields = 0, last_seen = 0;
    double before = 0; /* when the card is done with the image before the last */
    int fields = (int)(seconds * 59.94);
    for (int f = 0; f < fields; f++) {
        double start = 1e12 + f * FIELD, ready = start + (work + jitter * chance()) * 1e6;
        show_until(&p, fmax(now, ready), f > fields / 3);
        if (f > fields / 3) /* (once the rate the machine keeps up with is found) */
            behind = fmax(behind, now - ready);
        now = fmax(now, ready);
        pc_pace_field(&p, (long long)start, (long long)(ready + p.cost), (long long)now, said, (long long)FIELD, cap, 1);
        show_until(&p, now + 0.1e6, f > fields / 3); /* (woken: what was moved up to now goes to the card before the image drawn next) */
        struct { long long at; float phase; } plan[PC_PACE_QUEUE];
        ready_at[f % 8192] = ready;
        int planned = 0;
        const double from = now;
        while (planned < PC_PACE_QUEUE && pc_pace_image(&p, (long long)(from + p.cost), &plan[planned].at, &plan[planned].phase))
            ++planned;
        for (int i = 0; i < planned; i++) {
            if (!apart) /* (one queue: an image is drawn once the one before it is presented) */
                for (; p.queued; now += 0.05e6)
                    show_until(&p, now + 0.05e6, f > fields / 3);
            long long due = plan[i].at + (long long)p.moved;
            const int slot = pc_pace_slot(&p);
            const double took = (cost + 0.2 * chance()) * 1e6;
            now += took;
            const double given = now;
            now = fmax(now, before);
            before = card_free, card_free = card_done[slot] = fmax(card_free, given) + card * 1e6;
            if (!i)
                direct_at[f % 8192] = follows ? given + card * 1e6 + 0.3e6 : zero + (ceil((given + card * 1e6 + LATCH - zero) / vblank) + compositor) * vblank;
            show_until(&p, now, f > fields / 3);
            due = plan[i].at + (long long)p.moved;
            pc_pace_card(&p, (long long)(card * 1e6));
            pc_pace_drawn(&p, due, (long long)(now - given + took), (long long)now);
            p.slot = slot;
            pc_pace_push(&p, (struct pc_pace_show) { due, p.slot, !i, (long long)start, (long long)now, f, plan[i].phase });
        }
        if (f > fields / 3)
            held = fmax(held, now - from);
    }
    if (getenv("PACE_SAY"))
        printf("      lag %.2f ready %.2f room %.2f behind %d (%d) kept %.3f left out %u slower %d\n", p.lag / 1e6, p.ready / 1e6, p.room / 1e6, p.behind, p.behind_for, p.refresh_ns / 1e6, p.left_out, p.slower);
    int steps[64] = { 0 }, usual = 0, same = 0;
    static double off[MOST];
    for (int i = 1; i < n; i++) {
        long long step = refresh[i] - refresh[i - 1];
        ++steps[step < 63 ? step : 63];
        off[i - 1] = fabs((game[i] - game[i - 1]) - (at[i] - at[i - 1])) / 1e6;
    }
    for (int i = 0; i < 64; i++)
        if (steps[i] > steps[usual])
            usual = i;
    same = steps[usual];
    qsort(off, (size_t)(n - 1), sizeof *off, order);
    double delay = 0;
    for (int i = 0; i < shown_fields; i++)
        delay += (on_display[i] - direct[i]) / 1e6 / shown_fields;
    return (seen) { (double)(n - 1) / ((at[n - 1] - at[0]) / 1e9), 1 - (double)same / (n - 1), off[(n - 1) * 95 / 100], usual, delay, behind / 1e6, held / 1e6 };
}
static void expect(const char* what, seen s, double rate, int usual, double uneven, double drift)
{
    if (!tells && rate > 61) /* (two refreshes a second are left free, and the images' places are the field's, not the display's) */
        rate -= rate > 130 || usual == 1 ? 2 : 0, uneven = fmax(uneven, 0.03), drift = fmax(drift, FIELD / 2e6 / (rate / 59.94));
    else if (!tells)
        uneven = fmax(uneven, 0.03);
    /* (steps that do not go into the field put a field's first image anywhere between two of them) */
    const double steps = rate / 59.94, most_delay = (apart ? 1.5 : vblank / 1e6 + 0.1) + (tells ? 0 : vblank / 4e6 + (strstr(what, "218") ? vblank / 1e6 : 0)) /* (it shows less than it says, and only a full queue tells) */ /* (one queue: a field's first image may wait for the last one's present) */ + (follows ? vblank / 2e6 : 0) + (stalls > 0 ? 9 : 0) /* (a refresh late once, and the pictures after it too until one is left out) */
        + (s.usual > 1 && fabs(steps - floor(steps + 0.5)) > 0.03 ? FIELD / 1e6 / steps / 2 : 0);
    int ok = fabs(s.images_a_second - rate) < rate * (stalls > 0 ? 0.04 : 0.02) && s.usual == usual && s.uneven <= uneven && s.drift <= drift && s.behind < 6 && s.delay <= most_delay;
    printf("%s%s: %.1f images a second, %d refreshes apart but for %.2f %%, the game's time off by %.2f ms at most, %.2f ms later than at once, %.1f ms behind, held %.1f ms\n", ok ? "ok:   " : "FAIL: ",
        what, s.images_a_second, s.usual, s.uneven * 100, s.drift, s.delay, s.behind, s.held);
    failures += !ok;
}
static void plan(double hz, int cap, int every, int images)
{
    pc_pace_plan got = pc_pace_plan_for(1e9 / hz, FIELD, cap);
    int ok = got.every == every && got.images == images;
    printf("%s%.2f Hz, at most %d a field: every %d, or %d a field\n", ok ? "ok:   " : "FAIL: ", hz, cap, got.every, got.images);
    failures += !ok;
}

static void displays(void)
{
    /* a machine that keeps up: the game's work 1 to 3 ms, an image 1 ms */
    expect("240 Hz, match", play(240, 240, 0, 1, 2, 1, 30), 240, 1, 0.005, 0.6);
    expect("144 Hz, match", play(144, 144, 0, 1, 2, 1, 30), 144, 1, 0.005, 0.6);
    expect("120 Hz, match", play(120, 120, 0, 1, 2, 1, 30), 120, 1, 0.005, 0.6);
    expect("240 Hz that is 239.8, match", play(240, 239.8, 0, 1, 2, 1, 30), 239.8, 1, 0.01, 1.0);
    expect("240 Hz that is 240.2, match", play(240, 240.2, 0, 1, 2, 1, 30), 240, 1, 0.01, 0.6);
    expect("240 Hz that is 218, match", play(240, 218, 0, 1, 2, 1, 90), 218, 1, 0.02, 0.6);
    expect("240 Hz, 120", play(240, 240, 2, 1, 2, 1, 30), 120, 2, 0.01, 0.6);
    expect("240 Hz, 60", play(240, 240, 1, 1, 2, 1, 30), 60, 4, 0.015, 0.6);
    expect("120 Hz, 60", play(120, 120, 1, 1, 2, 1, 30), 60, 2, 0.01, 0.6);
    /* a display faster than it says that misses a refresh now and then: it still takes them all */
    stalls = 0.1;
    expect("144 Hz that is 165 but misses one in ten, match", play(144, 165, 0, 1, 2, 1, 60), tells ? 149 : 134, 1, tells ? 0.01 : 0.25, 7.0);
    stalls = 0;
    /* a display that follows the pictures, up to its own rate: evenly spaced in time, and seen at once */
    follows = tells;
    if (follows) {
        expect("up to 165 Hz, match 144", play(144, 165, 0, 1, 2, 1, 30), 144, 1, 1, 0.6);
        expect("up to 165 Hz, 120 of 144", play(144, 165, 2, 1, 2, 1, 30), 120, 1, 1, 0.6);
        expect("up to 165 Hz, 60 of 144", play(144, 165, 1, 1, 2, 1, 30), 60, 3, 1, 0.6);
        expect("up to 240 Hz, 120", play(240, 250, 2, 1, 2, 1, 30), 120, 2, 1, 0.6);
    }
    follows = 0;
    /* 120 on 144 Hz: 1 1 1 1 2 refreshes; 60: 2 or 3 */
    expect("144 Hz, 120", play(144, 144, 2, 1, 2, 1, 30), 120, 1, 0.25, 7.0);
    expect("144 Hz, 60", play(144, 144, 1, 1, 2, 1, 30), 60, 2, 0.45, 7.0);
    /* a machine that does not: fewer images, still even */
    expect("240 Hz, match, 6 ms an image", play(240, 240, 0, 1, 2, 6, 60), tells ? 80 : 60, tells ? 3 : 4, 0.05, 1.0);
    expect("240 Hz, match, 10 ms an image", play(240, 240, 0, 1, 2, 10, 60), 60, 4, 0.1, 1.0);
    expect("144 Hz, match, 9 ms an image", play(144, 144, 0, 1, 2, 9, 60), tells ? 72 : 60, 2, tells ? 0.05 : 0.45, tells ? 1.0 : 4.2);
    seen s = play(240, 240, 0, 1, 2, 14, 60);
    expect("240 Hz, match, 14 ms an image", s, 60, 4, 0.1, 1.0);
    /* a graphics card that does not: what it has left to draw holds up the pictures due meanwhile, too */
    static const struct { double said, ms, rate; int usual; double own_rate; int own_usual; } cards[] = { { 240, 1.5, 240, 1, 240, 1 },
        { 240, 3, 120, 2, 240, 1 }, { 240, 6, 120, 2, 120, 2 }, { 240, 11, 60, 4, 60, 4 }, { 240, 15, 60, 4, 60, 4 }, { 144, 3, 144, 1, 144, 1 },
        { 144, 6, 72, 2, 72, 2 }, { 144, 13, 60, 2, 60, 2 }, { 120, 4, 120, 1, 120, 1 }, { 120, 12, 60, 2, 60, 2 } };
    for (unsigned i = 0; i < 2 * (sizeof cards / sizeof *cards); i++) {
        char what[96];
        const int c = (int)(i / 2);
        double rate = i & 1 ? cards[c].own_rate : cards[c].rate;
        rate = !tells && rate == 72 ? 60 : rate; /* (as many every field) */
        const int uneven = cards[c].said == 144 && rate == 60;
        card = cards[c].ms, apart = i & 1;
        snprintf(what, sizeof what, "%.0f Hz, match, %.1f ms an image on the card%s", cards[c].said, card, apart ? "" : ", one queue");
        expect(what, play(cards[c].said, cards[c].said, 0, 1, 2, 0.5, 60), rate, apart ? cards[c].own_usual : cards[c].usual,
            uneven ? 0.45 : 0.1, uneven || card >= 11 ? 4.2 : 1.5);
        /* (60 on 144 Hz: two refreshes or three, one time in the game. A card busy most of the time: one image in twelve a refresh off) */
    }
    apart = 1;
    card = 0;
}

int main(void)
{
    plan(240, 0, 1, 0), plan(239.76, 2, 2, 0), plan(240, 1, 4, 0), plan(240, 3, 0, 3), plan(144, 1, 0, 1), plan(144, 2, 0, 2);
    plan(144, 3, 1, 0), plan(120, 1, 2, 0), plan(120, 4, 1, 0), plan(60, 0, 0, 1), plan(59.94, 4, 0, 1), plan(30, 0, 0, 1), plan(90, 1, 0, 1);
    for (zero_at = 0.0625; zero_at < 1; zero_at += 0.125) {
        printf("the display's refreshes %.2f of one off the game's fields\n", zero_at);
        for (tells = 1; tells >= 0; tells--) {
            printf(tells ? "  a display that tells\n" : "  one that does not\n");
            displays();
        }
    }
    printf("%s\n", failures ? "present_pace_probe: failed" : "present_pace_probe: ok");
    return failures != 0;
}

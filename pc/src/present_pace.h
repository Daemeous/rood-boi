/* When a field's images are shown (display pacing, boot_window.c present_display_images): the display's refreshes the images take, how a
 * cap (settings present_rate) spreads over them, and what happens on a display or a machine that does not keep up. No calls and no clock
 * of its own: every time is given, so pc/tests/present_pace_probe.c plays any display against it. */
#ifndef PC_PRESENT_PACE_H
#define PC_PRESENT_PACE_H
typedef struct {
    int every;  /* an image every so many refreshes, counted from the last image (evenly spaced whatever the game's field) */
    int images; /* every 0: this many a field, each at the first refresh from its even place in the field on */
} pc_pace_plan;
/* `cap`: the most images a field (0: no cap). A cap that goes into the refresh evenly (120 on 240 Hz) takes every so many refreshes. One
 * that does not (120 on 144 Hz) keeps its rate, its steps one refresh longer or shorter. A cap the display does not reach is none. A display at the
 * field's own rate (60 Hz) shows one image a field. */
pc_pace_plan pc_pace_plan_for(double refresh_ns, double field_ns, int cap);

/* The real display. Its refreshes are a grid, and pictures are presented half-way between two of them, one at a time: none waits behind another, for that
 * would be time between the player's hand and the picture. Where the driver says when a picture was seen (`tells`), the grid follows that. Where it does not,
 * nobody knows where the refreshes are: a field's images go to evenly spaced places in the field, the first as soon as it is ready, as many as there are
 * refreshes but for one left free now and then, so that what waits in the window's queue runs off. */
enum { PC_PACE_QUEUE = 64, PC_PACE_SLOTS = 16 };
typedef struct {
    double said_ns;              /* the refresh the display reports */
    double refresh_ns, field_ns; /* the one it keeps (longer when a compositor shows the window more slowly); the game's field */
    double longer; /* the kept refresh over the reported one, averaged */
    int tells;     /* the display says when a picture was seen: pc_pace_seen (the caller's) */
    double room;   /* how long before a refresh a picture has to be presented to be seen at it */
    double ready;  /* a field's first picture is ready so long after the field's start (nearly all of them: up at once, down slowly) */
    double usual;  /* and on average: what is rarely so late is not waited for */
    int behind, behind_for; /* the refreshes the way to the display takes of its own (a compositor's), and for how many pictures it has looked otherwise */
    double seen;   /* when the last picture was seen */
    double soon;   /* the share of the last pictures seen at once */
    int count;     /* the images of this field, where they are not counted in refreshes; `owed`: the part of one left over, less those the queue was full for */
    double owed;
    int follows;   /* nearly all, whenever they were presented: the display follows the pictures (a variable refresh rate), and the grid is the reported rate's */
    int cap;
    double grid;   /* a time to present at: half-way between two refreshes */
    double last;   /* the refresh the last present was for */
    double shown;  /* the refresh the last new image was for */
    int images;    /* new images of this field so far */
    double lag;    /* the images run this far behind the field, so the field's first is not late when the game's work is done */
    double start;  /* this field's start, the lag in it */
    int slower;    /* the machine does not keep up: 0, or how many steps of images are left out, evenly */
    int window, late;          /* images judged since the last change of `slower`, and the late ones */
    double cost, card;         /* what drawing one took lately, averaged: the thread's time, and the graphics card's */
    int trying;                /* the faster rate is being tried again */
    unsigned full;     /* presents the window's queue was full for (a display that does not tell) */
    unsigned left_out; /* pictures drawn and not shown: a later one was there */
    unsigned slowed, slowed_late; /* how often images were left out, and how often of those for late ones */
    double try_at, try_after;  /* when to try it, and when it has held; how long to wait after the next failure */
    /* The pictures drawn and not shown yet, in order: a field's are all drawn when it begins, so the renderer is free for the game between them. */
    struct pc_pace_show {
        long long at;
        int slot;        /* the picture (the caller's) */
        int first;       /* a field's first image */
        long long from;  /* the field's start */
        long long given; /* when the drawing thread was done with it */
        long long field; /* the caller's */
        float phase;
    } queue[PC_PACE_QUEUE];
    int head, queued;
    int showing;         /* the slot + 1 of the picture on its way to the window */
    int apart;           /* the pictures' way to the window is their own, not behind what the graphics card has to draw (the caller's) */
    int slot;            /* the picture drawn last */
    double moved;        /* the grid was moved this far since the field began */
} pc_pace;
/* A field begins: its start, when the game was done with it, the time now, the display, the cap; `follow`: the images may run behind the
 * field (a renderer thread of their own).
 * (Then what pc_pace_next has is shown, before anything is drawn.) */
void pc_pace_field(pc_pace* p, long long start, long long done, long long now, double refresh_hz, long long field_ns, int cap, int follow);
/* The field's next image, asked for until 0 before the first is drawn: the time to present it at, and its place in the field (0 up to 1). */
int pc_pace_image(pc_pace* p, long long now, long long* at, float* phase);
/* A picture no queued present shows and that is not the last drawn; -1: none (draw nothing). */
int pc_pace_slot(const pc_pace* p);
/* An image was drawn: the time it was for, how long it took, the time now. */
void pc_pace_drawn(pc_pace* p, long long at, long long took_ns, long long now);
/* What an image took on the graphics card (known a little later). */
void pc_pace_card(pc_pace* p, long long took_ns);
void pc_pace_push(pc_pace* p, struct pc_pace_show show);
/* The picture to make ready now, half a refresh before its time `at` (a field's first: as soon as the one before it is on its way), taken from the queue; 0: none, and `next` is when (0: the queue is empty). One that comes late is shown at once; when its refresh is
 * gone and a later one is there, it is left out, so that the later one is not late for it. Its slot is kept from pc_pace_slot until pc_pace_shown. */
int pc_pace_next(pc_pace* p, long long now, struct pc_pace_show* show, long long* next);
/* It was made ready (and is presented no sooner than `at`): when the graphics card was done with its drawing (0: before it was asked), and how long the rest took. */
void pc_pace_ready(pc_pace* p, const struct pc_pace_show* show, long long drawn, long long rest_ns);
/* It was presented; the wait for the display it took. */
void pc_pace_shown(pc_pace* p, long long waited_ns);
/* (tells) A picture due at `at` was presented at `presented`, no more than `behind` others before it, and seen at `seen`. */
void pc_pace_seen(pc_pace* p, long long at, long long presented, long long seen);
#endif

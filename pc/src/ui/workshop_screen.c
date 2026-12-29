/* The workshop screen a plugin may take over (workshop_screen.h). */
#include "common.h"
#include "../../../pc/src/game/SLUS_010.40/main.h"
#include "workshop_screen.h"
#include "../button_prompt_ids.h"
#include "../pad_input.h"
#include <stddef.h>

#include <string.h>

/* The Lua host's provider (lua_api_menu_ext.cpp), asked for at each use and never kept: a copy would be a pointer into the
 * engine library that a save state and an engine reload would have to mend. NULL without the Lua host. */
const pc_ws_provider* pc_ws_host_provider(void) __attribute__((weak));
static const pc_ws_provider* host(void) { return pc_ws_host_provider ? pc_ws_host_provider() : NULL; }
static int opened;
static int buttons_off; /* the game's own list (the sort list) has the pad: the plugin sees no edges meanwhile */
static unsigned clicked; /* PAD bits of the footer prompts clicked since the last tick */
static unsigned last_frame = ~0u; /* the vsync of the last tick: one tick a frame, whichever path asked */
extern unsigned pc_vsync_count(void); /* boot_runtime.c */

/* The modern hand-off's frame and the plugin's prompts (workshop_screen.h). */
extern unsigned pc_presents; /* gl_present.c: images presented so far */
static float frame_v[6];
static unsigned frame_at; /* pc_presents + 1 when the frame was recorded; 0: none */
static int prompt_n, crumb_n;
static int prompt_b0[PC_WS_PROMPTS], prompt_b1[PC_WS_PROMPTS];
static char prompt_verb[PC_WS_PROMPTS][32], crumb_text[PC_WS_CRUMBS][32];

static void copy31(char* out, const char* s)
{
    size_t n = 0;
    while (s && s[n] && n < 31)
        ++n;
    /* never cut inside a UTF-8 sequence */
    if (s && s[n] && n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80)
        while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80)
            --n;
    if (n)
        memcpy(out, s, n);
    out[n] = 0;
}

void pc_ws_modern_frame(float ox, float oy, float k, float W, float H, float top)
{
    frame_v[0] = ox, frame_v[1] = oy, frame_v[2] = k, frame_v[3] = W, frame_v[4] = H, frame_v[5] = top;
    frame_at = pc_presents + 1;
}

int pc_ws_modern_frame_get(float out[6])
{
    if (!frame_at || pc_presents + 1 - frame_at > 2)
        return 0;
    memcpy(out, frame_v, sizeof frame_v);
    return 1;
}

void pc_ws_prompts_set(int n, const int* b0, const int* b1, const char* const* verbs, int crumbs, const char* const* crumb)
{
    int i;
    prompt_n = n < 0 ? 0 : n > PC_WS_PROMPTS ? PC_WS_PROMPTS : n;
    for (i = 0; i < prompt_n; ++i) {
        prompt_b0[i] = b0[i];
        prompt_b1[i] = b1 ? b1[i] : -1;
        copy31(prompt_verb[i], verbs[i]);
    }
    crumb_n = crumbs < 0 ? 0 : crumbs > PC_WS_CRUMBS ? PC_WS_CRUMBS : crumbs;
    for (i = 0; i < crumb_n; ++i)
        copy31(crumb_text[i], crumb[i]);
}

int pc_ws_prompts_get(int i, int* b0, int* b1, const char** verb)
{
    if (i < 0 || i >= prompt_n)
        return 0;
    *b0 = prompt_b0[i], *b1 = prompt_b1[i], *verb = prompt_verb[i];
    return 1;
}

const char* pc_ws_crumb_get(int i) { return i >= 0 && i < crumb_n ? crumb_text[i] : NULL; }


void pc_ws_buttons(int on) { buttons_off = !on; }

int pc_ws_screen_held(void) { return host() && host()->held && host()->tick && host()->held(); }

int pc_ws_screen_open(void) { return opened; }

void pc_ws_screen_close(void)
{
    if (!opened)
        return;
    opened = 0;
    buttons_off = 0;
    clicked = 0;
    frame_at = 0;
    prompt_n = crumb_n = 0;
    if (host() && host()->close)
        host()->close();
}

/* The pad's pressed edges as the plugin's button names (button_prompt_ids.h), in this order (Triangle leaves the menu, so the plugin
 * never sees it). pc_ws_screen_press takes a prompt's id, its PAD bit's index (pad_input.h). */
static const char* const NAMES[] = { PC_PROMPT_NAMES };
static const unsigned char PRESS_ORDER[] = { PC_PROMPT_UP, PC_PROMPT_DOWN, PC_PROMPT_LEFT, PC_PROMPT_RIGHT, PC_PROMPT_CROSS,
    PC_PROMPT_CIRCLE, PC_PROMPT_SQUARE, PC_PROMPT_L1, PC_PROMPT_R1, PC_PROMPT_L2, PC_PROMPT_R2, PC_PROMPT_START, PC_PROMPT_SELECT };

void pc_ws_screen_press(int prompt)
{
    if (opened && !buttons_off && prompt >= 0 && prompt < 16)
        clicked |= 1u << prompt; /* (the tick passes on PAD's buttons only) */
}

int pc_ws_screen_tick(int look)
{
    unsigned pressed = (unsigned)vs_main_buttonsPressed.all;
    size_t i;
    int result;

    if (!pc_ws_screen_held()) { /* no screen, or the plugin went away while it was open */
        pc_ws_screen_close();
        return PC_WS_BACK;
    }
    if (opened && pc_vsync_count() == last_frame) /* the same frame again (a back and a tick both asked): the edges were fed */
        return PC_WS_RUNNING;
    last_frame = pc_vsync_count();
    if (!opened) {
        opened = 1;
        if (host()->open)
            host()->open(look);
    }
    pressed |= clicked;
    clicked = 0;
    if (host()->button && !buttons_off)
        for (i = 0; i < sizeof PRESS_ORDER; ++i)
            if (pressed & 1u << PRESS_ORDER[i])
                host()->button(NAMES[PRESS_ORDER[i]]);
    result = host()->tick();
    if (result != PC_WS_BACK && result != PC_WS_CLASSIC)
        return PC_WS_RUNNING;
    return result;
}

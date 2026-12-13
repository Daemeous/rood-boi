/* The workshop screen a plugin may take over (workshop_screen.h). */
#include "common.h"
#include "../../../pc/src/game/SLUS_010.40/main.h"
#include "workshop_screen.h"
#include <libetc.h>
#include <stddef.h>

static const pc_ws_provider* host;
static int opened;
static int buttons_off; /* the game's own list (the sort list) has the pad: the plugin sees no edges meanwhile */
static unsigned last_frame = ~0u; /* the vsync of the last tick: one tick a frame, whichever path asked */
extern unsigned pc_vsync_count(void); /* boot_runtime.c */

void pc_ws_set_provider(const pc_ws_provider* p) { host = p; }

void pc_ws_buttons(int on) { buttons_off = !on; }

int pc_ws_screen_held(void) { return host && host->held && host->tick && host->held(); }

int pc_ws_screen_open(void) { return opened; }

void pc_ws_screen_close(void)
{
    if (!opened)
        return;
    opened = 0;
    buttons_off = 0;
    if (host && host->close)
        host->close();
}

/* The pad's pressed edges as the plugin's button names (Triangle leaves the menu, so the plugin never sees it). */
static const struct {
    unsigned bit;
    const char* name;
} PAD[] = {
    { PADLup, "up" }, { PADLdown, "down" }, { PADLleft, "left" }, { PADLright, "right" },
    { PADRdown, "cross" }, { PADRright, "circle" }, { PADRleft, "square" },
    { PADL1, "l1" }, { PADR1, "r1" }, { PADL2, "l2" }, { PADR2, "r2" },
    { PADstart, "start" }, { PADselect, "select" },
};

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
        if (host->open)
            host->open(look);
    }
    if (host->button && !buttons_off)
        for (i = 0; i < sizeof PAD / sizeof PAD[0]; ++i)
            if (pressed & PAD[i].bit)
                host->button(PAD[i].name);
    result = host->tick();
    if (result != PC_WS_BACK && result != PC_WS_CLASSIC)
        return PC_WS_RUNNING;
    return result;
}

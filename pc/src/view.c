/* The viewport record's live value (view.h). V0: from the widescreen setting (4:3 or 16:9). */
#include "view.h"
extern int pc_gte_widescreen;
int pc_view_live; /* the present header's copy (present_header.c fills it) */
int pc_view_margin_now(void) { return pc_view_margin(pc_view_n()); } /* (the Zig game's read: psx.viewMargin) */
int pc_view_n(void) { return pc_gte_widescreen ? 250000 : 0; }

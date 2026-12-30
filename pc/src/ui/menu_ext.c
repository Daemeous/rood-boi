/* Plugin rows in the bag's menus and the loot (menu_ext.h). */
#include <stddef.h>


#include "menu_ext.h"

/* The Lua host's provider (lua_api_menu_ext.cpp), asked for at each use and never kept: a copy would be a pointer into the
 * engine library that a save state and an engine reload would have to mend. NULL without the Lua host. */
const pc_ext_provider* pc_ext_host_provider(void) __attribute__((weak));
static const pc_ext_provider* host(void) { return pc_ext_host_provider ? pc_ext_host_provider() : NULL; }


int pc_ext_defs(int surface, pc_ext_def* out, int max)
{
    int cap = surface == PC_EXT_ORGANIZE ? PC_EXT_ORGANIZE_MAX : surface == PC_EXT_DATA_SAVE ? PC_EXT_DATA_SAVE_MAX : PC_EXT_MAX;
    int n;

    if (!host() || !host()->defs)
        return 0;
    n = host()->defs(surface, out, max < cap ? max : cap);
    return n < 0 ? 0 : n;
}

int pc_ext_state(int surface, const char* id, const void* loot, int category, int index, pc_ext_status* out)
{
    pc_ext_ref ref;

    ref.category = category;
    ref.index = index;
    out->enabled = 0;
    out->reason[0] = 0;
    return host() && host()->state ? host()->state(surface, id, loot, ref, out) : 0;
}

int pc_ext_run(int surface, const char* id, const void* loot, int category, int index)
{
    pc_ext_ref ref;

    ref.category = category;
    ref.index = index;
    return host() && host()->run ? host()->run(surface, id, loot, ref) : 0;
}

int pc_ext_take_all_ask(const void* loot, const pc_ext_ref* left, int count, char* question, int size)
{
    question[0] = 0;
    return host() && host()->take_all_ask && count > 0 ? host()->take_all_ask(loot, left, count, question, size) : 0;
}

void pc_ext_take_all_apply(const void* loot, const pc_ext_ref* left, int count, unsigned char* stored)
{
    int k;

    for (k = 0; k < count; ++k)
        stored[k] = 0;
    if (host() && host()->take_all_apply)
        host()->take_all_apply(loot, left, count, stored);
}

int pc_ext_place(const char* after, const char* const* core_ids, int count)
{
    int k;

    for (k = 0; after && after[0] && k < count; ++k) {
        const char* a = after;
        const char* b = core_ids[k];

        while (*a && *a == *b)
            ++a, ++b;
        if (*a == 0 && *b == 0)
            return k + 1;
    }
    return count;
}

/* Save safety's rules (pc/src/save_safe_rules.c) without the game: each condition alone gives its own reason, the earlier one
 * wins, and room state is refused by what a save records. */
#include "save_safe.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(cond, ...)                            \
    do {                                            \
        if (!(cond)) {                              \
            fprintf(stderr, "FAIL %d: ", __LINE__); \
            fprintf(stderr, __VA_ARGS__);           \
            fputc('\n', stderr);                    \
            ++failures;                             \
        }                                           \
    } while (0)

#define FIELD(name, reason) { offsetof(pc_save_state, name), reason, #name }
static const struct {
    size_t at;
    int reason;
    const char* name;
} fields[] = { FIELD(no_room, PC_SAVE_NO_ROOM), FIELD(warped, PC_SAVE_WARPED), FIELD(event, PC_SAVE_EVENT),
    FIELD(game_over, PC_SAVE_GAME_OVER), FIELD(disabled, PC_SAVE_DISABLED), FIELD(menu, PC_SAVE_MENU),
    FIELD(time_attack, PC_SAVE_TIME_ATTACK), FIELD(timer, PC_SAVE_TIMER), FIELD(hostiles, PC_SAVE_HOSTILE),
    FIELD(falling, PC_SAVE_FALLING), FIELD(climbing, PC_SAVE_CLIMBING), FIELD(carrying, PC_SAVE_CARRYING),
    FIELD(on_crate, PC_SAVE_ON_CRATE), FIELD(trap, PC_SAVE_TRAP), FIELD(busy, PC_SAVE_BUSY) };
enum { FIELDS = sizeof fields / sizeof *fields };

static void set(pc_save_state* s, int i) { *(int*)((char*)s + fields[i].at) = 1; }
static int kinds(unsigned present, unsigned supported)
{
    pc_save_state s = { 0 };
    s.kinds = present, s.supported = supported;
    return pc_save_rule(&s);
}

int main(void)
{
    const pc_save_state clear = { 0 };
    CHECK(pc_save_rule(&clear) == PC_SAVE_OK, "nothing in the way: %s", pc_save_reason_code(pc_save_rule(&clear)));
    CHECK(FIELDS * sizeof(int) + 2 * sizeof(unsigned) == sizeof(pc_save_state), "a field of pc_save_state is not tested here");
    for (int i = 0; i < FIELDS; ++i) {
        pc_save_state s = { 0 };
        set(&s, i);
        CHECK(pc_save_rule(&s) == fields[i].reason, "%s alone: %s", fields[i].name, pc_save_reason_code(pc_save_rule(&s)));
        s.kinds = PC_ROOM_KIND_CRATES | PC_ROOM_KIND_DROPS;
        CHECK(pc_save_rule(&s) == fields[i].reason, "%s before the room's state", fields[i].name);
        for (int j = i + 1; j < FIELDS; ++j) {
            pc_save_state two = { 0 };
            set(&two, i), set(&two, j);
            CHECK(pc_save_rule(&two) == fields[i].reason, "%s before %s", fields[i].name, fields[j].name);
        }
    }
    for (unsigned kind = 1; kind < PC_ROOM_KIND_DROPS; kind <<= 1) {
        CHECK(kinds(kind, 0) == PC_SAVE_ROOM_STATE, "%s not recorded", pc_room_kind_name(kind));
        CHECK(kinds(kind, ~kind) == PC_SAVE_ROOM_STATE, "%s not recorded, the others are", pc_room_kind_name(kind));
        CHECK(kinds(kind, kind) == PC_SAVE_OK, "%s recorded", pc_room_kind_name(kind));
        CHECK(*pc_room_kind_name(kind), "kind %u has a name", kind);
    }
    CHECK(kinds(PC_ROOM_KIND_DROPS, ~0u) == PC_SAVE_DROPS, "drops are never recorded");
    CHECK(kinds(PC_ROOM_KIND_DROPS | PC_ROOM_KIND_CRATES, 0) == PC_SAVE_DROPS, "drops before the rest of the room");
    for (int i = 0; i < PC_SAVE_REASONS; ++i) {
        CHECK(*pc_save_reason_code(i), "reason %d has a code", i);
        for (int j = 0; j < i; ++j)
            CHECK(strcmp(pc_save_reason_code(i), pc_save_reason_code(j)), "reasons %d and %d share a code", i, j);
    }
    CHECK(!*pc_save_reason_code(-1) && !*pc_save_reason_code(PC_SAVE_REASONS), "no code out of range");
    if (!failures)
        puts("save_safe_probe: all ok");
    return failures != 0;
}

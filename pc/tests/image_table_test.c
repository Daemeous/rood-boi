/* The image table's rules (pc/src/image_table.h): a write takes the name given for its rectangle and words, whenever it is made; a write
 * no one named counts; a write or a fill that covers an image whole replaces it, in part counts a partial overwrite; a copy counts into the
 * images it lands in. */
#include "image_table.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static void test_named_write(void)
{
    uint16_t words[16 * 4];
    for (int i = 0; i < 16 * 4; i++)
        words[i] = (uint16_t)i;
    pc_image_table_reset();
    pc_image_name(640, 0, 16, 4, words, PC_IMAGE_TEXTURE, "test.sheet");
    pc_image_table_write(640, 0, 16, 4, words, 1);
    pc_image_kind kind;
    assert(!strcmp(pc_image_owner_at(650, 3, &kind), "test.sheet") && kind == PC_IMAGE_TEXTURE);
    assert(!pc_image_owner_at(656, 0, NULL));
    pc_image_table_stats s;
    pc_image_table_stats_get(&s);
    assert(s.writes == 1 && s.named == 1 && s.unnamed == 0 && s.images == 1);
}

static void test_held_write_keeps_its_name(void)
{
    uint16_t a[16], b[16];
    for (int i = 0; i < 16; i++)
        a[i] = (uint16_t)i, b[i] = (uint16_t)(100 + i);
    pc_image_table_reset();
    pc_image_name(768, 224, 16, 1, a, PC_IMAGE_PALETTE, "test.held");   /* named, held back (not written yet) */
    pc_image_name(768, 225, 16, 1, b, PC_IMAGE_PALETTE, "test.other");
    pc_image_table_write(768, 225, 16, 1, b, 1);
    uint16_t copy[16];
    memcpy(copy, a, sizeof copy); /* (written later from another buffer with the same words) */
    pc_image_table_write(768, 224, 16, 1, copy, 2);
    assert(!strcmp(pc_image_owner_at(768, 224, NULL), "test.held"));
    assert(!strcmp(pc_image_owner_at(770, 225, NULL), "test.other"));
    copy[3] ^= 1; /* other words at the same place: not the named write */
    pc_image_table_write(768, 224, 16, 1, copy, 3);
    pc_image_table_stats s;
    pc_image_table_stats_get(&s);
    assert(s.unnamed == 1 && !pc_image_owner_at(768, 224, NULL));
}

static void test_cover_and_copy(void)
{
    static uint16_t words[64 * 64];
    pc_image_table_reset();
    pc_image_name(0, 0, 32, 32, words, PC_IMAGE_TEXTURE, "test.small");
    pc_image_table_write(0, 0, 32, 32, words, 1);
    pc_image_name(32, 0, 32, 32, words, PC_IMAGE_TEXTURE, "test.right");
    pc_image_table_write(32, 0, 32, 32, words, 1);
    pc_image_table_copy(0, 0, 40, 8, 4, 4);
    pc_image_table_copy(0, 0, 500, 300, 4, 4);
    pc_image_name(0, 0, 40, 40, words, PC_IMAGE_TEXTURE, "test.big"); /* covers test.small whole, test.right in part */
    pc_image_table_write(0, 0, 40, 40, words, 2);
    pc_image_table_stats s;
    pc_image_table_stats_get(&s);
    assert(s.images == 2 && s.copies == 2 && s.unowned_copies == 1);
    assert(!strcmp(pc_image_owner_at(5, 5, NULL), "test.big"));
    assert(!strcmp(pc_image_owner_at(60, 5, NULL), "test.right"));
    char json[4096];
    pc_image_table_json(json, sizeof json, 0);
    assert(strstr(json, "\"name\":\"test.right\",\"kind\":\"texture\",\"rect\":[32,0,32,32]") && strstr(json, "\"copies\":1,\"over\":1"));
    pc_image_table_json(json, sizeof json, 1); /* (the counters start again, the images stay, no longer fresh) */
    pc_image_table_stats_get(&s);
    assert(s.images == 2 && s.copies == 0 && s.writes == 0);
    pc_image_table_json(json, sizeof json, 0);
    assert(strstr(json, "\"fresh\":false") && !strstr(json, "\"fresh\":true"));
    pc_image_table_fill(0, 0, 64, 64);
    pc_image_table_stats_get(&s);
    assert(s.images == 0 && s.fills == 1);
}

int main(void)
{
    test_named_write();
    test_held_write_keeps_its_name();
    test_cover_and_copy();
    puts("image_table_test: ok");
    return 0;
}

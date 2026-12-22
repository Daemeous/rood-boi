/* Native model decoders: see native_model.h. Pure data: no game headers, no guest memory. */
#include "native_model.h"
#include "../model_key.h"
#include "../image_table.h" /* the image table: the model textures and palettes named (T5) */
#include "../gte_value_core.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned u32_at(const uint8_t* p)
{
    unsigned v;
    memcpy(&v, p, 4);
    return v;
}
static unsigned u16_at(const uint8_t* p) { return p[0] | (unsigned)p[1] << 8; }
static int fail(char* err, size_t size, const char* what)
{
    if (err && size)
        snprintf(err, size, "%s", what);
    return -1;
}

/* The records' size in words, walked as actor_native.c record_words does (0: the records disagree with their kind). */
unsigned pc_nm_record_words(const uint32_t* r, const int counts[3], int kind, unsigned limit)
{
    unsigned at = 0;
    for (int section = 0; section < 3; section++)
        for (int face = 0; face < counts[section]; face++) {
            int quad;
            unsigned words;
            if (kind == PC_NM_FLAT) {
                if (at + 1 > limit)
                    return 0;
                quad = section == 1 || (section == 2 && (r[at] & 255) == 0x2c);
                words = quad ? 5 : 4;
                if (section == 2 && ((r[at] >> 8) & 255) != words * 4)
                    return 0;
            } else {
                if (at + 4 > limit)
                    return 0;
                quad = section == 1 || (section == 2 && (r[at + 2] >> 24) == 0x3c);
                words = quad ? 8 : 6;
                if (section == 2 && (r[at + 3] >> 24) != words * 4)
                    return 0;
            }
            at += words;
            if (at > limit)
                return 0;
        }
    return at;
}

/* The model block (an SHP's model, a WEP's offsets block) into `out`. */
static int decode_model(const uint8_t* model, size_t size, int bones, const uint8_t head[8], int armatures, pc_nm_model* out, char* err,
    size_t err_size)
{
    if (size < 0x40)
        return fail(err, err_size, "model block too small");
    memcpy(out->object_head, head, 8);
    memcpy(out->model_head, model, sizeof out->model_head);
    out->bones = bones;
    out->groups = head[1];
    out->counts[0] = (int)u16_at(head + 2), out->counts[1] = (int)u16_at(head + 4), out->counts[2] = (int)u16_at(head + 6);
    unsigned groups_at = u32_at(model + 0x34), vertices_at = u32_at(model + 0x38), records_at = u32_at(model + 0x3c);
    if (!out->groups || groups_at > size || groups_at + 4u * (unsigned)out->groups > size)
        return fail(err, err_size, "vertex groups outside the model");
    out->group_words = malloc(4u * (unsigned)out->groups);
    memcpy(out->group_words, model + groups_at, 4u * (unsigned)out->groups);
    out->vertices = (int)(out->group_words[out->groups - 1] >> 16);
    if (!out->vertices || out->vertices > 768 || vertices_at > size || vertices_at + 8u * (unsigned)out->vertices > size)
        return fail(err, err_size, "vertices outside the model");
    out->vertex = malloc(8u * (unsigned)out->vertices);
    memcpy(out->vertex, model + vertices_at, 8u * (unsigned)out->vertices);
    out->bone_of = malloc((size_t)out->vertices);
    unsigned cursor = 0;
    for (int g = 0; g < out->groups; g++) {
        unsigned end = out->group_words[g] >> 16, bone = out->group_words[g] & 0xffff;
        if (end < cursor || end > (unsigned)out->vertices || bone >= RENDER_MAX_BONES)
            return fail(err, err_size, "vertex groups out of order");
        for (; cursor < end; cursor++)
            out->bone_of[cursor] = (uint8_t)bone;
    }
    if (records_at > size)
        return fail(err, err_size, "records outside the model");
    unsigned room = (unsigned)((size - records_at) / 4);
    uint32_t* words = malloc((room ? room : 1) * 4u);
    memcpy(words, model + records_at, (size_t)room * 4);
    /* the layout: the loader takes it from the texture block's flags (a shared texture: from the model it shares); here the layout
     * whose records all name vertices of the model (flat records are offsets in their words 1 and 2, coloured ones in words 0 and 1) */
    int kind = -1;
    for (int k = 0; k < 2 && kind < 0; k++) {
        unsigned used = pc_nm_record_words(words, out->counts, k, room);
        if (!used)
            continue;
        int valid = 1;
        unsigned at = 0;
        for (int section = 0; section < 3 && valid; section++)
            for (int face = 0; face < out->counts[section] && valid; face++) {
                int quad;
                unsigned w, offs[4];
                if (k == 0) {
                    quad = section == 1 || (section == 2 && (words[at] & 255) == 0x2c);
                    w = quad ? 5 : 4;
                    offs[0] = words[at + 1] & 0xffff, offs[1] = words[at + 1] >> 16, offs[2] = words[at + 2] & 0xffff, offs[3] = words[at + 2] >> 16;
                } else {
                    quad = section == 1 || (section == 2 && (words[at + 2] >> 24) == 0x3c);
                    w = quad ? 8 : 6;
                    offs[0] = words[at] & 0xffff, offs[1] = words[at] >> 16, offs[2] = words[at + 1] & 0xffff, offs[3] = words[at + 1] >> 16;
                }
                for (int c = 0; c < (quad ? 4 : 3); c++)
                    if ((offs[c] & 3) || (offs[c] >> 2) >= (unsigned)out->vertices)
                        valid = 0;
                at += w;
            }
        if (valid)
            kind = k, out->record_words = used;
    }
    if (kind < 0) {
        free(words);
        return fail(err, err_size, "records fit neither the flat nor the coloured layout");
    }
    out->kind = kind;
    out->records = words;
    if (armatures) {
        if (0x40 + 16u * (unsigned)bones > size)
            return fail(err, err_size, "armatures outside the model");
        out->bone = calloc((size_t)bones, sizeof *out->bone);
        for (int i = 0; i < bones; i++) {
            const uint8_t* a = model + 0x40 + 16 * i;
            memcpy(out->bone[i].raw, a, 16);
            out->bone[i].length = (int16_t)u16_at(a); /* (the game reads it as a u_short and stores the negation in a short: signed) */
            out->bone[i].parent = a[4];
            out->bone[i].kind = a[8];
            out->bone[i].lock = a[12];
        }
    }
    return 0;
}

void pc_nm_shp_layout(const unsigned char* file, pc_nm_shp_parts* out)
{
    out->n_bones = (int)u32_at(file + 4);
    out->n_quads = (int)u32_at(file + 8);
    out->overlays = file + 0xC;
    out->model_size = (int)u32_at(file + 0xF4);
    out->model = file + 0xF8;
    out->seq = out->model + (unsigned)out->model_size;
    unsigned seq_length = u32_at(out->seq + 4);
    const unsigned char* block = out->seq + 8 + seq_length;
    out->texture_block_size = (int)u32_at(block);
    const unsigned char* body = block + 4;
    if (out->texture_block_size == 4) {
        out->shared_model_id = (int)u32_at(body);
        out->flags = 0, out->width = out->height = 0, out->clut_count = 0;
        out->cluts = out->texture = body;
    } else {
        out->shared_model_id = 0;
        out->flags = body[0];
        out->width = body[1] * 2, out->height = body[2] * 2;
        out->clut_count = body[3];
        out->cluts = body + 4;
        out->texture = out->cluts + (size_t)out->clut_count * 4;
    }
}

static pc_nm_zud_part zud_part(const unsigned char* base, int index)
{
    const unsigned char* word = base + 8 + 8 * index;
    pc_nm_zud_part part = { (void*)(base + u32_at(word)), (int)u32_at(word + 4) };
    return part;
}

void pc_nm_zud_decode(pc_nm_zud* out, const void* file)
{
    const unsigned char* base = file;
    out->characterId = base[0], out->weapon = base[1], out->weaponCategory = base[2], out->weaponMaterial = base[3];
    out->shield = base[4], out->shieldMaterial = base[5], out->defaultMaterial = base[6];
    out->shp = zud_part(base, 0), out->weaponWep = zud_part(base, 1), out->shieldWep = zud_part(base, 2);
    out->commonSeq = zud_part(base, 3), out->battleSeq = zud_part(base, 4);
}

int pc_nm_shp_decode(const uint8_t* file, size_t size, pc_nm_model* out, char* err, size_t err_size)
{
    memset(out, 0, sizeof *out);
    out->shared_model = -1;
    if (size < 0x100)
        return fail(err, err_size, "SHP too small");
    int model_size = (int)u32_at(file + 0xF4);
    if (model_size < 0x40 || (size_t)model_size + 0xF8 + 8 > size)
        return fail(err, err_size, "SHP model size");
    const uint8_t* model = file + 0xF8;
    if (decode_model(model, (size_t)model_size, file[4], file + 4, 1, out, err, err_size)) {
        pc_nm_free(out);
        return -1;
    }
    memcpy(out->overlays, file + 0xC, sizeof out->overlays);
    pc_nm_shp_parts lay;
    pc_nm_shp_layout(file, &lay);
    unsigned seq_length = u32_at(lay.seq + 4);
    if ((size_t)(lay.seq - file) + 8 + seq_length + 4 > size) {
        pc_nm_free(out);
        return fail(err, err_size, "SHP sequence block");
    }
    out->sequence = malloc(seq_length ? seq_length : 1);
    memcpy(out->sequence, lay.seq + 8, seq_length);
    out->sequence_size = seq_length;
    out->sequence_head = lay.seq[0];
    if (lay.texture_block_size == 4) {
        out->shared_model = lay.shared_model_id;
        return 0;
    }
    const uint8_t* body = lay.cluts - 4;
    if ((size_t)(body - file) + 4 > size) {
        pc_nm_free(out);
        return fail(err, err_size, "SHP texture block");
    }
    out->eight_bit = lay.flags & 1;
    out->texture_width = lay.width;
    out->texture_height = lay.height;
    out->colours = lay.clut_count;
    size_t palette_bytes = (size_t)out->colours * 4, texel_bytes = (size_t)out->texture_width * (size_t)out->texture_height;
    if ((size_t)(body - file) + 4 + palette_bytes + texel_bytes > size) {
        pc_nm_free(out);
        return fail(err, err_size, "SHP texture past the file");
    }
    out->palette = malloc(palette_bytes ? palette_bytes : 2);
    memcpy(out->palette, lay.cluts, palette_bytes);
    out->texels = malloc(texel_bytes ? texel_bytes : 1);
    memcpy(out->texels, lay.texture, texel_bytes);
    out->has_texture = 1;
    return 0;
}

void pc_nm_wep_layout(const uint8_t* file, pc_nm_wep_parts* out)
{
    out->n_bones = (int)u32_at(file + 4);
    out->n_quads = (int)u32_at(file + 8);
    out->offsets_size = u32_at(file + 0xC);
    out->offsets = file + 0x10;
    const uint8_t* after = file + 0x10 + out->offsets_size;
    out->tex_width = (unsigned)after[5] * 2u;
    out->palette_size = after[7];
    out->first_palette_bytes = out->palette_size == 96 ? 64 : 32;
    out->palette_bytes = out->palette_size == 96 ? 128 : 64;
    out->palette_first = after + 8;
    out->palettes = out->palette_first + out->first_palette_bytes;
    out->texture = out->palettes + 7 * (size_t)out->palette_bytes;
    out->bone_info = out->texture + (size_t)out->tex_width * 32;
}

int pc_nm_wep_decode(const uint8_t* file, size_t size, pc_nm_model* out, char* err, size_t err_size)
{
    memset(out, 0, sizeof *out);
    out->shared_model = -1;
    out->wep = 1;
    if (size < 0x40)
        return fail(err, err_size, "WEP too small");
    unsigned offsets_size = u32_at(file + 0xC);
    if (offsets_size < 0x40 || 0x10 + (size_t)offsets_size + 8 > size)
        return fail(err, err_size, "WEP offsets size");
    if (decode_model(file + 0x10, offsets_size, file[4], file + 4, 1, out, err, err_size)) {
        pc_nm_free(out);
        return -1;
    }
    pc_nm_wep_parts lay;
    pc_nm_wep_layout(file, &lay);
    out->texture_width = (int)lay.tex_width;
    out->texture_height = 32;
    out->eight_bit = 1;
    out->wep_first_palette_bytes = lay.first_palette_bytes;
    out->wep_palette_bytes = lay.palette_bytes;
    out->palettes_wep = 7;
    size_t need = (size_t)(lay.bone_info - file) + 8u * (unsigned)out->bones;
    if (need > size) {
        pc_nm_free(out);
        return fail(err, err_size, "WEP palettes and texture past the file");
    }
    out->colours = (int)(lay.first_palette_bytes / 2);
    out->palette = malloc(lay.first_palette_bytes);
    memcpy(out->palette, lay.palette_first, lay.first_palette_bytes);
    out->wep_palettes = malloc(7 * (size_t)lay.palette_bytes);
    memcpy(out->wep_palettes, lay.palettes, 7 * (size_t)lay.palette_bytes);
    out->texels = malloc((size_t)lay.tex_width * 32);
    memcpy(out->texels, lay.texture, (size_t)lay.tex_width * 32);
    out->bone_info = malloc(8u * (unsigned)(out->bones ? out->bones : 1));
    memcpy(out->bone_info, lay.bone_info, 8u * (unsigned)out->bones);
    out->has_texture = 1;
    return 0;
}

unsigned pc_nm_wep_size(const unsigned char* file)
{
    pc_nm_wep_parts lay;
    pc_nm_wep_layout(file, &lay);
    unsigned model_end = 0x10 + lay.offsets_size + 8, parts_end = (unsigned)(lay.bone_info - file) + 8u * (unsigned)lay.n_bones;
    return parts_end > model_end ? parts_end : model_end;
}

unsigned pc_nm_shp_size(const unsigned char* file)
{
    pc_nm_shp_parts lay;
    pc_nm_shp_layout(file, &lay);
    unsigned end = 0xF8 + (unsigned)lay.model_size + 8, seq_end = (unsigned)(lay.seq - file) + 8 + u32_at(lay.seq + 4) + 4;
    if (seq_end > end)
        end = seq_end;
    if (lay.texture_block_size != 4) {
        unsigned texture_end = (unsigned)(lay.cluts - 4 - file) + 4 + (unsigned)lay.clut_count * 4 + (unsigned)lay.width * (unsigned)lay.height;
        if (texture_end > end)
            end = texture_end;
    }
    return end;
}

int pc_nm_wep_load_texture(const unsigned char* file, int slot, void* first, void* others, int stride)
{
    pc_nm_model m;
    char err[160];
    if (pc_nm_wep_decode(file, pc_nm_wep_size(file), &m, err, sizeof err))
        return -1;
    pc_nm_texture texture;
    if (!pc_nm_texture_at(&texture, PC_NM_TEXTURE_WEAPON, slot, m.texture_width, m.texture_height)) {
        pc_nm_free(&m);
        return -1;
    }
    memcpy(first, m.palette, m.wep_first_palette_bytes);
    for (int i = 0; i < 7; i++)
        memcpy((unsigned char*)others + (size_t)i * (size_t)stride, m.wep_palettes + (size_t)i * m.wep_palette_bytes, m.wep_palette_bytes);
    pc_nm_texture_upload(&texture, m.texels);
    pc_nm_free(&m);
    return 0;
}

int pc_nm_shp_load_texture(const unsigned char* file, int slot, void* cluts)
{
    pc_nm_model m;
    char err[160];
    if (pc_nm_shp_decode(file, pc_nm_shp_size(file), &m, err, sizeof err) || !m.has_texture)
        return -1;
    pc_nm_texture texture;
    if (!pc_nm_texture_at(&texture, PC_NM_TEXTURE_ACTOR, slot, m.texture_width, m.texture_height)) {
        pc_nm_free(&m);
        return -1;
    }
    memcpy(cluts, m.palette, (size_t)m.colours * 4);
    pc_nm_texture_upload(&texture, m.texels);
    pc_nm_free(&m);
    return 0;
}

void pc_nm_free(pc_nm_model* m)
{
    free(m->group_words), free(m->vertex), free(m->bone_of), free(m->records), free(m->bone);
    free(m->palette), free(m->texels), free(m->sequence), free(m->bone_info), free(m->wep_palettes);
    memset(m, 0, sizeof *m);
}

/* (declared before use below) */
static uint32_t* fixed_records(const pc_nm_model* m, int u_add, int v_add);
uint64_t pc_nm_content_key(const pc_nm_model* m, int u_add, int v_add)
{
    unsigned short counts[3] = { (unsigned short)m->counts[0], (unsigned short)m->counts[1], (unsigned short)m->counts[2] };
    uint32_t* records = fixed_records(m, u_add, v_add);
    pc_nm_weapon_pose pose;
    uint64_t key = pc_model_content_key(m->kind + (m->grouped ? 2 : 0), m->object_head, m->group_words, (unsigned)m->groups, &m->vertex[0][0],
        (unsigned)m->vertices, m->model_head, records, counts, pc_nm_weapon_pose_of(m, &pose) >= 0 ? u_add : 0); /* (a weapon's slot column is not its) */
    free(records);
    return key;
}

/* The records' texture coordinates with a texture slot's columns and rows added (the loaders' fix-up), in place. `counts`: triangles, quads, others. */
static void fix_words(uint32_t* r, const int counts[3], int kind, int u_add, int v_add)
{
    unsigned at = 0;
    for (int section = 0; section < 3; section++)
        for (int face = 0; face < counts[section]; face++) {
            int quad;
            unsigned words;
            int lane_word[4], lane_half[4], lanes;
            if (kind == PC_NM_FLAT) {
                quad = section == 1 || (section == 2 && (r[at] & 255) == 0x2c);
                words = quad ? 5 : 4;
                lane_word[0] = 3, lane_half[0] = 0, lane_word[1] = 3, lane_half[1] = 1;
                if (quad)
                    lane_word[2] = 4, lane_half[2] = 0, lane_word[3] = 4, lane_half[3] = 1, lanes = 4;
                else
                    lane_word[2] = 2, lane_half[2] = 1, lanes = 3;
            } else {
                quad = section == 1 || (section == 2 && (r[at + 2] >> 24) == 0x3c);
                words = quad ? 8 : 6;
                int base = quad ? 6 : 5;
                lane_word[0] = base, lane_half[0] = 0, lane_word[1] = base, lane_half[1] = 1;
                if (quad)
                    lane_word[2] = 7, lane_half[2] = 0, lane_word[3] = 7, lane_half[3] = 1, lanes = 4;
                else
                    lane_word[2] = 1, lane_half[2] = 1, lanes = 3;
            }
            for (int k = 0; k < lanes; k++) {
                unsigned shift = lane_half[k] ? 16 : 0;
                uint32_t* w = &r[at + (unsigned)lane_word[k]];
                unsigned lane = (*w >> shift) & 0xffff;
                unsigned u = ((lane & 255) + (unsigned)u_add) & 255, v = ((lane >> 8) + (unsigned)v_add) & 255;
                *w = (*w & ~(0xffffu << shift)) | ((u | v << 8) << shift);
            }
            at += words;
        }
}

/* vs_actors_textureSlotOrigins (x in 64-pixel pages, y in 256-line pages) and vs_actors_textureSlotRowOffsets (64-line steps): the 24 actor slots as the game's data has them. */
static const signed char actor_origin[24][3] = { { 0, 1, 2 }, { 0, 1, 3 }, { 2, 1, 2 }, { 2, 1, 3 }, { 10, 0, 0 }, { 10, 0, 1 }, { 10, 0, 2 }, { 10, 0, 3 }, { 11, 0, 0 }, { 11, 0, 1 },
    { 11, 0, 2 }, { 11, 0, 3 }, { 13, 1, 0 }, { 13, 1, 1 }, { 13, 1, 2 }, { 13, 1, 3 }, { 14, 1, 0 }, { 14, 1, 1 }, { 14, 1, 2 }, { 14, 1, 3 }, { 15, 1, 0 }, { 15, 1, 1 },
    { 15, 1, 2 }, { 15, 1, 3 } };

int pc_nm_actor_texture_slot(int slot, pc_nm_texture_slot* out)
{
    if (slot < 0 || slot >= 24)
        return 0;
    out->page_x = actor_origin[slot][0] << 6;
    out->page_y = actor_origin[slot][1] << 8;
    out->u_add = 0;
    out->v_add = actor_origin[slot][2] << 6;
    out->x = out->page_x;
    out->y = out->page_y + out->v_add;
    return 1;
}

int pc_nm_weapon_texture_slot(int slot, pc_nm_texture_slot* out)
{
    if (slot < 0 || slot >= 20)
        return 0;
    out->page_x = (slot / 2) * 64;
    out->page_y = 0;
    out->x = out->page_x + (slot & 1) * 32;
    out->y = 0xE0;
    out->u_add = (slot & 1) * 64;
    out->v_add = 0xE0;
    return 1;
}

int pc_nm_actor_palette_row(int index, int which) { return (which ? 246 : 228) + index; }

int pc_nm_actor_slots_find(const unsigned char* refs, int stride, int n, int lo, int hi)
{
#define REF(k) refs[(k) * stride]
    int i;
    switch (n) {
    case 1:
    case 2:
        for (i = lo; i < hi; i += n)
            if (!REF(i))
                break;
        return i == hi ? -1 : i;
    case 3:
    case 4:
        for (i = lo; i < hi; i++) {
            int j = 0;
            while (j < n && !REF(i + j))
                j++;
            if (j == n)
                return i;
            if (((i + n) & 3) == 0)
                i += n - 1;
        }
        return -1;
    case 8:
        for (i = lo; i < hi; i++)
            if (REF(i))
                break;
        return i == hi ? lo : -1;
    default:
        return 0;
    }
#undef REF
}

int pc_nm_weapon_slots_take(unsigned char* refs, int stride, int wide)
{
    for (int i = 0; i < 20; i += wide ? 2 : 1)
        if (!refs[i * stride] && (!wide || !refs[(i + 1) * stride])) {
            refs[i * stride] = 1;
            if (wide)
                refs[(i + 1) * stride] = 1;
            return i;
        }
    return -1;
}

/* The host's own VRAM transfer (boot_sdk.c: what LoadImage does, and the studio's executable has it too). */
extern void pc_vram_transfer(int x, int y, int w, int h, void* data, int to_vram);
/* The classic layer's recorder (classic_parity.c): inside an open range a LoadImage is recorded and may be held back (1: not done now); the game's loaders ran through it, so these
 * uploads do too. Weak: the studio's executable has no classic layer. */
extern int pc_classic_immediate_load(int x, int y, int w, int h, const void* pixels) __attribute__((weak));
static void load_image(int x, int y, int w, int h, void* data)
{
    if (pc_classic_immediate_load && pc_classic_immediate_load(x, y, w, h, data))
        return;
    pc_vram_transfer(x, y, w, h, data, 1);
}

int pc_nm_texture_at(pc_nm_texture* t, int kind, int slot, int width, int rows)
{
    int ok = kind == PC_NM_TEXTURE_WEAPON ? pc_nm_weapon_texture_slot(slot, &t->place) : pc_nm_actor_texture_slot(slot, &t->place);
    t->kind = kind, t->slot = slot, t->words = width / 2, t->rows = rows;
    return ok;
}

void pc_nm_texture_upload(const pc_nm_texture* t, const void* texels)
{
    pc_image_name((short)t->place.x, (short)t->place.y, (short)t->words, (short)t->rows, texels, PC_IMAGE_TEXTURE,
        t->kind == PC_NM_TEXTURE_WEAPON ? "weapon.texture" : "model.texture");
    load_image((short)t->place.x, (short)t->place.y, (short)t->words, (short)t->rows, (void*)texels);
}

void pc_nm_palette_upload(int x, int y, int words, const void* colours)
{
    pc_image_name((short)x, (short)y, (short)words, 1, colours, PC_IMAGE_PALETTE, "model.palette");
    load_image((short)x, (short)y, (short)words, 1, (void*)colours);
}

void pc_nm_actor_palette_clut(int index, int which, int* slot, int* offset)
{
    *slot = pc_nm_actor_palette_row(index, which) - 224;
    *offset = 0;
}

void pc_nm_weapon_palette_clut(int slot, int* clut_slot, int* offset)
{
    int x, y;
    pc_nm_weapon_palette_at(slot, &x, &y);
    *clut_slot = y - 224;
    *offset = x - 768;
}

void pc_nm_weapon_palette_at(int slot, int* x, int* y)
{
    *x = 928 + (slot & 1) * 48;
    *y = 228 + (slot >> 1);
}

void pc_nm_fix_records(void* records, int triangles, int quads, int others, int kind, int u_add, int v_add)
{
    int counts[3] = { triangles, quads, others };
    fix_words(records, counts, kind, u_add, v_add);
}

static uint32_t* fixed_records(const pc_nm_model* m, int u_add, int v_add)
{
    uint32_t* r = malloc((m->record_words ? m->record_words : 1) * 4u);
    memcpy(r, m->records, (size_t)m->record_words * 4);
    fix_words(r, m->counts, m->kind, u_add, v_add);
    return r;
}

unsigned pc_nm_mesh_hash(const pc_nm_model* m, int u_add, int v_add)
{
    uint32_t* r = fixed_records(m, u_add, v_add);
    unsigned hash = (2166136261u ^ (unsigned)(m->kind + (m->grouped ? 2 : 0))) * 16777619u;
    const unsigned* head = (const unsigned*)(const void*)m->object_head;
    for (int i = 0; i < 2; i++)
        hash = (hash ^ head[i]) * 16777619u;
    for (int i = 0; i < m->groups; i++)
        hash = (hash ^ m->group_words[i]) * 16777619u;
    const unsigned* v = (const unsigned*)(const void*)m->vertex;
    for (int i = 0; i < m->vertices * 2; i++)
        hash = (hash ^ v[i]) * 16777619u;
    for (unsigned i = 0; i < m->record_words; i++)
        hash = (hash ^ r[i]) * 16777619u;
    if (m->grouped) {
        hash = (hash ^ m->group_mask) * 16777619u;
        for (int i = 0; i < 12; i++)
            hash = (hash ^ m->model_head[i]) * 16777619u;
    }
    free(r);
    return hash;
}

/* The grouped builders' material groups (vs_render_drawModelFlatPolygonsWithOverrides next_group, vs_render_drawModelGouraudPolygonsWithOverrides actor_blend_group): per section up to eight counts read
 * from the model (alternate CLUT when the mask bit for the group is set), then the remainder of the section with the model's CLUT. vs_render_drawModelFlatPolygonsWithOverrides skips an empty section's eight
 * counts, vs_render_drawModelGouraudPolygonsWithOverrides does not. Writes 1 per record that takes the alternate CLUT; returns 0 when the counts disagree with the sections. */
static int group_cluts(const pc_nm_view* m, uint8_t* alternate)
{
    const uint16_t* counts = m->group_counts;
    unsigned record = 0;
    for (int section = 0; section < 3; section++) {
        unsigned total = (unsigned)m->counts[section];
        if (!total) {
            if (m->kind == 2 && section < 2)
                counts += 8;
            continue;
        }
        int counter = 9, sum = 0;
        unsigned done = 0;
        while (--counter >= 0) {
            int count, alt = 0;
            if (!counter) {
                count = (int)total - sum;
                if (!count)
                    break;
            } else {
                count = section < 2 ? *(const int16_t*)counts : *counts;
                ++counts;
                sum += count;
                if (!count)
                    continue;
                alt = (int)((m->mask >> (counter - 1)) & 1);
            }
            if (count < 0 || done + (unsigned)count > total)
                return 0;
            memset(alternate + record + done, alt, (size_t)count);
            done += (unsigned)count;
        }
        if (done != total)
            return 0;
        record += total;
    }
    return 1;
}

int pc_nm_view_polygons(const pc_nm_view* m, int u_add, int v_add, render_polygon** out, pc_nm_sort** sort_out, int* semi_out)
{
    const int coloured = m->kind == 1 || m->kind == 3, grouped = m->kind >= 2;
    unsigned total = (unsigned)(m->counts[0] + m->counts[1] + m->counts[2]);
    render_polygon* polygons = calloc(total ? total : 1, sizeof *polygons);
    pc_nm_sort* sort = calloc(total ? total : 1, sizeof *sort);
    uint8_t* alternate = calloc(total ? total : 1, 1);
    uint32_t* fixed = NULL;
    const uint32_t* records = m->records;
    if (u_add || v_add) {
        unsigned words = pc_nm_record_words(m->records, m->counts, coloured, ~0u);
        fixed = malloc((words ? words : 1) * 4u);
        memcpy(fixed, m->records, (size_t)words * 4);
        fix_words(fixed, m->counts, coloured ? PC_NM_COLOURED : PC_NM_FLAT, u_add, v_add);
        records = fixed;
    }
    int count = 0, semi = 0, ok = polygons && sort && alternate;
    if (ok && grouped)
        ok = group_cluts(m, alternate);
    const unsigned* r = records;
    unsigned record = 0;
    for (int section = 0; section < 3 && ok; section++)
        for (int face = 0; face < m->counts[section] && ok; face++, record++) {
            render_polygon* p = &polygons[count];
            unsigned offsets[4], uv[4], colours[4] = { 0, 0, 0, 0 }, flags = 0, code;
            int quad, split = 0;
            if (!coloured) {
                quad = section == 1 || (section == 2 && (r[0] & 255) == 0x2c);
                if (section == 2)
                    flags = r[0] >> 16;
                offsets[0] = r[1] & 0xffff, offsets[1] = r[1] >> 16, offsets[2] = r[2] & 0xffff, offsets[3] = r[2] >> 16;
                uv[0] = r[3] & 0xffff, uv[1] = r[3] >> 16, uv[2] = quad ? r[4] & 0xffff : r[2] >> 16, uv[3] = quad ? r[4] >> 16 : 0;
                split = section == 2 && (flags & 3) == 3;
                if (split && !quad)
                    ok = 0;
                code = quad ? 0x2c : 0x24;
                for (int k = 0; k < 4; k++)
                    colours[k] = 0x808080; /* replaced by the model's colour */
                r += quad ? 5 : 4;
            } else {
                quad = section == 1 || (section == 2 && (r[2] >> 24) == 0x3c);
                if (section == 2)
                    flags = r[4] >> 24;
                offsets[0] = r[0] & 0xffff, offsets[1] = r[0] >> 16, offsets[2] = r[1] & 0xffff, offsets[3] = r[1] >> 16;
                for (int k = 0; k < (quad ? 4 : 3); k++)
                    colours[k] = r[2 + k];
                unsigned uv01 = r[quad ? 6 : 5], uv23 = quad ? r[7] : r[1] >> 16;
                uv[0] = uv01 & 0xffff, uv[1] = uv01 >> 16, uv[2] = uv23 & 0xffff, uv[3] = uv23 >> 16;
                code = r[2] >> 24;
                r += quad ? 8 : 6;
            }
            /* Record flag 16: semi-transparent with the record's blend bits (the coloured grouped builder keeps neither: only the code's own bit). */
            unsigned page_bits = flags & 0x60;
            if (m->kind == 3)
                page_bits = 0;
            else if (flags & 16)
                code |= 2;
            memset(&sort[count], 0, sizeof sort[count]);
            for (int k = 0; k < (quad ? 4 : 3) && ok; k++) {
                unsigned offset = offsets[k];
                if ((offset & 3) || (offset >> 2) >= (unsigned)m->vertices) {
                    ok = 0;
                    break;
                }
                unsigned v = offset >> 2;
                const int16_t* xyz = m->vertex + v * 4;
                p->position[k][0] = xyz[0], p->position[k][1] = xyz[1], p->position[k][2] = xyz[2];
                p->bone[k] = m->bone_of[v];
                sort[count].vertex[k] = (uint16_t)v;
                p->uv[k][0] = (uint8_t)(uv[k] & 0xff), p->uv[k][1] = (uint8_t)((uv[k] >> 8) & 0xff);
                p->rgb[k][0] = (uint8_t)(colours[k] & 0xff), p->rgb[k][1] = (uint8_t)((colours[k] >> 8) & 0xff);
                p->rgb[k][2] = (uint8_t)((colours[k] >> 16) & 0xff);
            }
            p->tpage = (uint16_t)page_bits; /* the model's page is the instance's */
            p->clut = alternate[record] ? 0x480 : 0; /* added to the instance's CLUT */
            p->code = (uint8_t)code;
            p->flags = (uint8_t)((quad ? RENDER_POLY_QUAD : 0) | (split ? RENDER_POLY_SPLIT : 0) | (!split && (flags & 1) ? RENDER_POLY_DOUBLE_SIDED : 0));
            p->bias = (uint8_t)(split ? 4 : section == 2 ? ((flags >> 2) & 3) * 4 : 0);
            sort[count].quad = (uint8_t)quad;
            sort[count].semi = (code & 2) != 0;
            sort[count].twosided = (uint8_t)((flags & 1) != 0);
            sort[count].offset = (int8_t)(section == 2 && !split ? (int)((flags >> 2) & 3) * 4 - 5 : -1);
            sort[count].bias = (int8_t)(section == 2 && !split ? (int)((flags >> 2) & 3) * 4 : 0);
            semi += (code & 2) != 0;
            ++count;
        }
    free(alternate);
    free(fixed);
    if (!ok) {
        free(polygons);
        free(sort);
        return -1;
    }
    *out = polygons;
    if (sort_out)
        *sort_out = sort;
    else
        free(sort);
    if (semi_out)
        *semi_out = semi;
    return count;
}

int pc_nm_polygons(const pc_nm_model* m, int u_add, int v_add, render_polygon** out)
{
    pc_nm_view view = { m->kind + (m->grouped ? 2 : 0), { m->counts[0], m->counts[1], m->counts[2] }, m->vertices, &m->vertex[0][0], m->records, m->bone_of,
        (const uint16_t*)(const void*)m->model_head, m->group_mask };
    return pc_nm_view_polygons(&view, u_add, v_add, out, NULL, NULL);
}

void pc_nm_euler(int ax, int ay, int az, float r[3][3])
{
    const float k = 6.28318530718f / 4096.0f;
    float sx = sinf((float)(ax & 0xfff) * k), cx = cosf((float)(ax & 0xfff) * k);
    float sy = sinf((float)(ay & 0xfff) * k), cy = cosf((float)(ay & 0xfff) * k);
    float sz = sinf((float)(az & 0xfff) * k), cz = cosf((float)(az & 0xfff) * k);
    r[0][0] = cz * cy, r[0][1] = cz * sy * sx - sz * cx, r[0][2] = cz * sy * cx + sz * sx;
    r[1][0] = sz * cy, r[1][1] = sz * sy * sx + cz * cx, r[1][2] = sz * sy * cx - cz * sx;
    r[2][0] = -sy, r[2][1] = cy * sx, r[2][2] = cy * cx;
}

void pc_nm_pose_read(const pc_nm_actor_pose* state, pc_nm_pose* pose)
{
    pc_nm_pose_zero(NULL, pose);
    for (int i = 0; i < state->bones && i < RENDER_MAX_BONES; i++)
        for (int k = 0; k < 3; k++) {
            pose->rot[i][k] = (int16_t)(state->turns[i][k] >> 1);
            pose->scale[i][k] = state->scale_keys[i][k];
        }
    pose->actor_scale = (float)state->actor_scale / 4096.0f;
    pose->rotation_x = state->rotation_x, pose->facing = state->facing, pose->rotation_z = state->rotation_z;
}

void pc_nm_pose_zero(const pc_nm_model* m, pc_nm_pose* pose)
{
    (void)m;
    memset(pose, 0, sizeof *pose);
    pose->actor_scale = 1820.0f / 4096.0f;
    for (int i = 0; i < RENDER_MAX_BONES; i++)
        pose->scale[i][0] = pose->scale[i][1] = pose->scale[i][2] = 64;
}

static unsigned be16(const uint8_t* p) { return (unsigned)p[0] << 8 | p[1]; }

/* A bone's own turn and scale keys of a pose, whether it came from the player or from pc_nm_pose_mix. */
static void pose_turn(const pc_nm_pose* p, int i, float r[3][3])
{
    if (p->mixed)
        memcpy(r, p->mix_turn[i], sizeof(float[3][3]));
    else if (i == 0)
        pc_nm_euler(p->rot[0][0] + p->rotation_x, p->rot[0][1] + p->facing, p->rot[0][2] + p->rotation_z, r);
    else
        pc_nm_euler(p->rot[i][0], p->rot[i][1], p->rot[i][2], r);
}

/* The scale each bone's matrix carries (the chain's, 64 = 1): whole numbers, truncated as the game's integer arithmetic does, unless the pose is mixed (its mix_scale is that, mixed). */
static void chain_scale(const pc_nm_model* m, const pc_nm_pose* p, int bones, float s[][3])
{
    if (p->mixed) {
        memcpy(s, p->mix_scale, sizeof(float[3]) * (size_t)bones);
        return;
    }
    for (int k = 0; k < 3; k++)
        s[0][k] = p->scale[0][k];
    for (int i = 1; i < bones; i++) {
        int parent = m->bone[i].parent;
        int keys_unit = p->scale[i][0] == 64 && p->scale[i][1] == 64 && p->scale[i][2] == 64;
        for (int k = 0; k < 3; k++)
            s[i][k] = p->locked[i] ? 64 : keys_unit ? s[parent][k] : (float)((int)s[parent][k] * p->scale[i][k] / 64);
    }
}

int pc_nm_pose_transforms(const pc_nm_model* m, const pc_nm_pose* pose, render_transform* out)
{
    if (!m->bone || m->bones <= 0 || m->bones > RENDER_MAX_BONES)
        return -1;
    float unscaled[RENDER_MAX_BONES][3][3]; /* what the children turn from (vs_actors_modelRenderContext.boneMatrices) */
    float scale[RENDER_MAX_BONES][3];
    for (int i = 1; i < m->bones; i++)
        if (m->bone[i].parent >= i)
            return -1;
    chain_scale(m, pose, m->bones, scale);
    pose_turn(pose, 0, unscaled[0]);
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++)
            unscaled[0][a][b] *= pose->actor_scale;
    for (int a = 0; a < 3; a++) {
        out[0].translation[a] = pose->position[a] + (float)pose->offset[a] * pose->actor_scale; /* (the game scales the root's offset with the actor: 1820 of 4096) */
        for (int b = 0; b < 3; b++)
            out[0].rotation[a][b] = unscaled[0][a][b] * scale[0][b] / 64.0f;
    }
    for (int i = 1; i < m->bones; i++) {
        int parent = m->bone[i].parent;
        if (pose->locked[i]) { /* held: where it was, whatever its parents do */
            memcpy(unscaled[i], pose->lock_rotation[i], sizeof unscaled[i]);
            memcpy(out[i].rotation, pose->lock_rotation[i], sizeof out[i].rotation);
            for (int a = 0; a < 3; a++)
                out[i].translation[a] = pose->lock_place[i][a] + pose->position[a];
            continue;
        }
        float own[3][3];
        pose_turn(pose, i, own);
        float length = (float)m->bone[parent].length;
        const render_transform* p = &out[parent];
        for (int a = 0; a < 3; a++) {
            out[i].translation[a] = p->translation[a] - p->rotation[a][0] * length;
            for (int b = 0; b < 3; b++)
                unscaled[i][a][b] = unscaled[parent][a][0] * own[0][b] + unscaled[parent][a][1] * own[1][b] + unscaled[parent][a][2] * own[2][b];
        }
        for (int a = 0; a < 3; a++)
            for (int b = 0; b < 3; b++)
                out[i].rotation[a][b] = unscaled[i][a][b] * scale[i][b] / 64.0f;
    }
    return m->bones;
}

/* quaternions (w, x, y, z) of rotations given as matrices (the columns the matrix's images of the axes: r[row][column]) */
static void mix_to_quat(const float r[3][3], float q[4])
{
    float tr = r[0][0] + r[1][1] + r[2][2];
    if (tr > 0) {
        float s = sqrtf(tr + 1) * 2;
        q[0] = s / 4, q[1] = (r[2][1] - r[1][2]) / s, q[2] = (r[0][2] - r[2][0]) / s, q[3] = (r[1][0] - r[0][1]) / s;
    } else if (r[0][0] > r[1][1] && r[0][0] > r[2][2]) {
        float s = sqrtf(1 + r[0][0] - r[1][1] - r[2][2]) * 2;
        q[0] = (r[2][1] - r[1][2]) / s, q[1] = s / 4, q[2] = (r[0][1] + r[1][0]) / s, q[3] = (r[0][2] + r[2][0]) / s;
    } else if (r[1][1] > r[2][2]) {
        float s = sqrtf(1 + r[1][1] - r[0][0] - r[2][2]) * 2;
        q[0] = (r[0][2] - r[2][0]) / s, q[1] = (r[0][1] + r[1][0]) / s, q[2] = s / 4, q[3] = (r[1][2] + r[2][1]) / s;
    } else {
        float s = sqrtf(1 + r[2][2] - r[0][0] - r[1][1]) * 2;
        q[0] = (r[1][0] - r[0][1]) / s, q[1] = (r[0][2] + r[2][0]) / s, q[2] = (r[1][2] + r[2][1]) / s, q[3] = s / 4;
    }
}

static void mix_from_quat(const float q[4], float r[3][3])
{
    float w = q[0], x = q[1], y = q[2], z = q[3];
    r[0][0] = 1 - 2 * (y * y + z * z), r[0][1] = 2 * (x * y - w * z), r[0][2] = 2 * (x * z + w * y);
    r[1][0] = 2 * (x * y + w * z), r[1][1] = 1 - 2 * (x * x + z * z), r[1][2] = 2 * (y * z - w * x);
    r[2][0] = 2 * (x * z - w * y), r[2][1] = 2 * (y * z + w * x), r[2][2] = 1 - 2 * (x * x + y * y);
}

static void mix_slerp(const float qa[4], const float qb_in[4], float t, float out[4])
{
    float qb[4] = { qb_in[0], qb_in[1], qb_in[2], qb_in[3] };
    float dot = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3];
    if (dot < 0) { /* the shorter way round */
        dot = -dot;
        for (int k = 0; k < 4; k++)
            qb[k] = -qb[k];
    }
    float wa, wb;
    if (dot > 0.9995f) { /* nearly the same: the chord, renormalised below */
        wa = 1 - t, wb = t;
    } else {
        float theta = acosf(dot), s = sinf(theta);
        wa = sinf((1 - t) * theta) / s, wb = sinf(t * theta) / s;
    }
    float n = 0;
    for (int k = 0; k < 4; k++)
        out[k] = wa * qa[k] + wb * qb[k], n += out[k] * out[k];
    n = 1 / sqrtf(n);
    for (int k = 0; k < 4; k++)
        out[k] *= n;
}

/* a turn that may carry scale in its columns: the rotation of the columns' directions slerped, their lengths linear */
static void mix_matrix(const float a[3][3], const float b[3][3], float t, float out[3][3])
{
    float na[3], nb[3], ua[3][3], ub[3][3];
    for (int c = 0; c < 3; c++) {
        na[c] = sqrtf(a[0][c] * a[0][c] + a[1][c] * a[1][c] + a[2][c] * a[2][c]);
        nb[c] = sqrtf(b[0][c] * b[0][c] + b[1][c] * b[1][c] + b[2][c] * b[2][c]);
        for (int r = 0; r < 3; r++)
            ua[r][c] = na[c] > 1e-6f ? a[r][c] / na[c] : (r == c), ub[r][c] = nb[c] > 1e-6f ? b[r][c] / nb[c] : (r == c);
    }
    float qa[4], qb[4], q[4], u[3][3];
    mix_to_quat(ua, qa), mix_to_quat(ub, qb), mix_slerp(qa, qb, t, q), mix_from_quat(q, u);
    for (int c = 0; c < 3; c++)
        for (int r = 0; r < 3; r++)
            out[r][c] = u[r][c] * (na[c] + (nb[c] - na[c]) * t);
}

void pc_nm_pose_mix(const pc_nm_model* m, const pc_nm_pose* a, const pc_nm_pose* b, float t, pc_nm_pose* out)
{
    if (!(t > 0)) {
        *out = *a;
        return;
    }
    if (!(t < 1)) {
        *out = *b;
        return;
    }
    const pc_nm_pose* near = t < 0.5f ? a : b;
    int bones = m->bones > 0 && m->bones < RENDER_MAX_BONES ? m->bones : RENDER_MAX_BONES;
    *out = *near;
    float ca[RENDER_MAX_BONES][3], cb[RENDER_MAX_BONES][3];
    chain_scale(m, a, bones, ca), chain_scale(m, b, bones, cb);
    out->mixed = 1;
    for (int k = 0; k < 3; k++) {
        out->position[k] = a->position[k] + (b->position[k] - a->position[k]) * t;
        out->offset[k] = (int16_t)lrintf((float)a->offset[k] + (float)(b->offset[k] - a->offset[k]) * t);
    }
    out->actor_scale = a->actor_scale + (b->actor_scale - a->actor_scale) * t;
    for (int i = 0; i < bones; i++) {
        float ta[3][3], tb[3][3];
        pose_turn(a, i, ta), pose_turn(b, i, tb);
        mix_matrix(ta, tb, t, out->mix_turn[i]);
        for (int k = 0; k < 3; k++)
            out->mix_scale[i][k] = ca[i][k] + (cb[i][k] - ca[i][k]) * t;
        if (a->locked[i] && b->locked[i]) {
            mix_matrix(a->lock_rotation[i], b->lock_rotation[i], t, out->lock_rotation[i]);
            for (int k = 0; k < 3; k++)
                out->lock_place[i][k] = a->lock_place[i][k] + (b->lock_place[i][k] - a->lock_place[i][k]) * t;
        }
    }
}

int pc_nm_find_bone(const pc_nm_model* m, int code)
{
    for (int i = 0; m->bone && i < m->bones; i++)
        if (m->bone[i].raw[6] == code)
            return i;
    return -1;
}

int pc_nm_weapon_pose_of(const pc_nm_model* w, pc_nm_weapon_pose* pose)
{
    memset(pose, 0, sizeof *pose);
    if (!w->wep || !w->bone || !w->bone_info || w->bones <= 0 || w->bones > PC_NM_WEAPON_BONES)
        return -1;
    pose->bones = w->bones;
    pose->scale = 64;
    for (int i = 0; i < w->bones; i++) {
        const uint8_t* b = w->bone_info + 8 * i;
        for (int k = 0; k < 3; k++)
            pose->turns[i][k] = (int16_t)u16_at(b + 2 * k);
        int parent = w->bone[i].parent;
        pose->parent[i] = parent;
        pose->parent_length[i] = i && parent >= 0 && parent < w->bones ? w->bone[parent].length : 0;
    }
    return w->bones;
}

int pc_nm_weapon_transforms(const pc_nm_weapon_pose* pose, const render_transform* hand, render_transform* out)
{
    if (pose->bones <= 0 || pose->bones > PC_NM_WEAPON_BONES)
        return -1;
    out[0] = *hand;
    float rot[PC_NM_WEAPON_BONES][3][3]; /* what the children turn from: the hand's matrix (scaled), then each bone's */
    memcpy(rot[0], hand->rotation, sizeof rot[0]);
    if (pose->scale != 64)
        for (int a = 0; a < 3; a++)
            for (int c = 0; c < 3; c++)
                rot[0][a][c] *= (float)pose->scale / 64.0f;
    memcpy(out[0].rotation, rot[0], sizeof rot[0]);
    for (int i = 1; i < pose->bones; i++) {
        int parent = pose->parent[i];
        if (parent < 0 || parent >= i)
            return -1;
        float own[3][3];
        pc_nm_euler(pose->turns[i][0], pose->turns[i][1], pose->turns[i][2], own);
        float length = (float)pose->parent_length[i];
        for (int a = 0; a < 3; a++) {
            out[i].translation[a] = out[parent].translation[a] - rot[parent][a][0] * length;
            for (int c = 0; c < 3; c++)
                rot[i][a][c] = rot[parent][a][0] * own[0][c] + rot[parent][a][1] * own[1][c] + rot[parent][a][2] * own[2][c];
        }
        memcpy(out[i].rotation, rot[i], sizeof rot[i]);
    }
    return pose->bones;
}

/* ---- sequences ---- */

int pc_nm_table_from_block(const uint8_t* block, size_t size, pc_nm_table* out)
{
    if (size < 8)
        return -1;
    unsigned length = u32_at(block + 4);
    if (length > size - 8)
        length = (unsigned)(size - 8);
    out->bytes = block + 8, out->size = length, out->count = block[0], out->bones = (int)u16_at(block + 2);
    return length >= 8 ? 0 : -1;
}

static int base_table(const pc_nm_model* m, pc_nm_table* t)
{
    if (!m->sequence)
        return -1;
    t->bytes = m->sequence, t->size = m->sequence_size, t->count = m->sequence_head, t->bones = 0;
    return 0;
}

int pc_nm_find_animation(const pc_nm_model* m, const pc_nm_table* common, const pc_nm_table* battle, int id, pc_nm_table* table, int* index)
{
    const pc_nm_table* t = NULL;
    pc_nm_table own;
    int idx;
    if (id == 0) {
        if (base_table(m, &own))
            return -1;
        t = &own, idx = 0;
    } else if (id < 100) {
        t = common, idx = id;
    } else if (id < 0xCA) {
        t = battle, idx = id - 100;
    } else
        return -1;
    if (!t || !t->bytes || (id && idx >= t->count) || t->size < 8 || (t->bones && t->bones != m->bones))
        return -1;
    unsigned index_at = u32_at(t->bytes + 4);
    if (index_at + (unsigned)idx >= t->size)
        return -1;
    int record = t->bytes[index_at + (unsigned)idx];
    if (record == 0xff)
        return -1;
    unsigned stride = (unsigned)m->bones * 4 + 10;
    if (8 + stride * (unsigned)(record + 1) > t->size)
        return -1;
    *table = *t;
    *index = record;
    return 0;
}

int pc_nm_list_animations(const pc_nm_model* m, const pc_nm_table* common, const pc_nm_table* battle, int* ids, int max)
{
    int n = 0;
    for (int id = 0; id < 0xCA && n < max; id++) {
        pc_nm_table t;
        int idx;
        if (id != 0 && id < 100 && (!common || id >= common->count))
            continue;
        if (id >= 100 && (!battle || id - 100 >= battle->count))
            continue;
        if (pc_nm_find_animation(m, common, battle, id, &t, &idx) == 0)
            ids[n++] = id;
    }
    return n;
}

/* One track: the first vector and the packets of frame deltas after it (vs_actors_decodeAnimationTrack, a frame at a time; pc_nm_track in the header). */
typedef pc_nm_track track_t;

static int s16_at(const track_t* t, unsigned at) { return at + 1 < t->length ? (int)(int8_t)t->stream[at] << 8 | t->stream[at + 1] : 0; }

const unsigned char* pc_nm_table_data(const unsigned char* table) { return table + u32_at(table); }

void pc_nm_initial_vector(const unsigned char* at, short out[3])
{
    for (int k = 0; k < 3; k++)
        out[k] = (short)(((at[2 * k] << 8) | at[2 * k + 1]) * 2);
}

/* Apply frame `frame`'s step: read packets until the delta covers it, then add it (`rotation`: the turns keep 13 bits). */
void pc_nm_track_step(track_t* t, int frame, int rotation)
{
    if (!t->live || t->ended)
        return;
    while (t->next < frame) {
        if (t->pos >= t->length) {
            t->ended = 1;
            return;
        }
        int flags = t->stream[t->pos];
        if (flags == 0) {
            t->ended = 1;
            return;
        }
        int count, packed;
        if (flags & 0xE0) {
            count = flags & 0x1F;
            if (count == 0x1F)
                t->next += 0x20 + (t->pos + 1 < t->length ? t->stream[t->pos + 1] : 0), t->pos += 2;
            else
                t->next += count + 1, t->pos += 1;
        } else {
            count = flags & 3;
            if (count == 3)
                t->next += 4 + (t->pos + 1 < t->length ? t->stream[t->pos + 1] : 0), t->pos += 2;
            else
                t->next += count + 1, t->pos += 1;
            flags <<= 3;
            count = s16_at(t, t->pos);
            t->pos += 2;
            packed = count;
            count >>= 3;
            int skip_z = 0;
            if (packed & 4) {
                t->delta[0] = (int16_t)count;
                flags &= 0x60;
                if (packed & 3)
                    count = s16_at(t, t->pos), t->pos += 2;
            }
            if (packed & 2) {
                t->delta[1] = (int16_t)count;
                flags &= 0xA0;
                if (packed & 1)
                    count = s16_at(t, t->pos), t->pos += 2;
                else
                    skip_z = 1;
            }
            if (!skip_z && (packed & 1)) {
                t->delta[2] = (int16_t)count;
                flags &= 0xC0;
            }
        }
        for (int k = 0; k < 3; k++)
            if (flags & (0x80 >> k)) {
                t->delta[k] = (int8_t)(t->pos < t->length ? t->stream[t->pos] : 0);
                t->pos += 1;
            }
    }
    for (int k = 0; k < 3; k++) {
        t->val[k] = (int16_t)(t->val[k] + t->delta[k]);
        if (rotation)
            t->val[k] &= 0x1FFF;
    }
}

struct pc_nm_anim {
    const pc_nm_model* m;
    const uint8_t *table, *header, *initial;
    unsigned size, data_at;
    int bones, frames, flags, time;
    track_t bone[RENDER_MAX_BONES], scale[RENDER_MAX_BONES], root;
    int scale_live[RENDER_MAX_BONES];
    uint8_t scale_plain[RENDER_MAX_BONES][3];
    pc_nm_table source;
    int record, no_locks;
    int world_set, sim_dirty;
    pc_nm_world world;
    struct pc_nm_sim* sim; /* pc_nm_anim_play's state */
    struct {
        int frame, bone, hold;
    } hold[64]; /* the animation's pose-lock events, in order */
    int holds;
};

static void track_open(track_t* t, const pc_nm_anim* a, unsigned own_offset, unsigned initial_offset, int start, int live, int halve)
{
    memset(t, 0, sizeof *t);
    unsigned at = a->data_at + own_offset;
    t->stream = at < a->size ? a->table + at : a->table + a->size;
    t->length = at < a->size ? a->size - at : 0;
    t->pos = (unsigned)start;
    t->live = live;
    unsigned from = a->data_at + initial_offset;
    if (from + 6 <= a->size)
        for (int k = 0; k < 3; k++) {
            int v = (int)be16(a->table + from + 2 * (unsigned)k);
            t->val[k] = (int16_t)(halve ? v : v * 2);
        }
}

static void anim_reset(pc_nm_anim* a)
{
    int keyed = a->header[2] == 0xff;
    int n = a->bones;
    a->time = 0;
    track_open(&a->root, a, u16_at(a->header + 6), u16_at(a->initial + 6), keyed ? 6 : 0, 1, 0);
    for (int i = 0; i < n; i++)
        track_open(&a->bone[i], a, u16_at(a->header + 10 + 2 * i), u16_at(a->initial + 10 + 2 * i), keyed ? 6 : 0, 1, 0);
    for (int i = 0; i < n; i++) {
        memset(&a->scale[i], 0, sizeof a->scale[i]);
        a->scale_live[i] = 0;
        a->scale_plain[i][0] = a->scale_plain[i][1] = a->scale_plain[i][2] = 64;
        if (!(a->flags & 1))
            continue;
        unsigned own = u16_at(a->header + 10 + 2 * (n + i)), first = u16_at(a->initial + 10 + 2 * (n + i));
        const uint8_t* d = a->table + a->data_at + first;
        if (a->data_at + first + 8 > a->size)
            continue;
        if (d[0] == 0xfe && d[1] == 1) {
            /* the keys as a vector after two marker bytes: big-endian, the value itself */
            track_open(&a->scale[i], a, own, first + 2, keyed ? 8 : 0, (a->flags & 2) != 0, 1);
            a->scale_live[i] = 1;
        } else {
            a->scale_plain[i][0] = d[0], a->scale_plain[i][1] = d[1], a->scale_plain[i][2] = d[2];
            if (a->flags & 2) {
                /* a plain key is still a track when the record says its keys move (flag 2): the game steps the bone's stream whatever its first bytes are, the stream's
                 * position past the three bytes when the animation starts at its beginning */
                track_open(&a->scale[i], a, own, first, keyed ? 3 : 0, 1, 1);
                for (int k = 0; k < 3; k++)
                    a->scale[i].val[k] = d[k];
                a->scale_live[i] = 1;
            }
        }
    }
}

/* The animation event script: how many bytes each command takes (vs_actors_animationEventLengths, the game's table; the commands themselves are the game's
 * business: sounds, effects, texture changes. Here only the bone holds, 56 releasing and 57 holding bone `arg`, are read). */
static const uint8_t event_length[65] = { 1, 1, 1, 1, 2, 3, 2, 2, 3, 2, 2, 1, 2, 1, 2, 2, 0, 0, 0, 2, 2, 2, 3, 1, 1, 1, 2, 2, 2, 1, 5, 5, 1, 1, 1, 1, 3, 3, 3, 5, 4, 5, 5, 0, 4, 0, 0, 3, 3, 3, 5, 4, 4, 6, 4, 2, 2, 2, 1, 1, 2, 1, 1, 1, 1 };

static void read_holds(pc_nm_anim* a)
{
    unsigned at = a->data_at + u16_at(a->header + 4);
    if (!u16_at(a->header + 4) || at >= a->size)
        return;
    int frame;
    if (a->table[at] == 0xff) {
        frame = a->table[at + 1] + 0xff;
        at += 2;
    } else
        frame = a->table[at++];
    for (int n = 0; n < 400 && at < a->size; n++) {
        int op = a->table[at];
        if (op == 0 || op >= (int)sizeof event_length || event_length[op] == 0)
            break;
        if ((op == 56 || op == 57) && a->holds < 64 && at + 1 < a->size) {
            a->hold[a->holds].frame = frame, a->hold[a->holds].bone = a->table[at + 1], a->hold[a->holds].hold = op == 57;
            a->holds++;
        }
        at += event_length[op];
        if (at >= a->size)
            break;
        if (a->table[at] == 0xff) {
            frame = a->table[at + 1] + 0xff;
            at += 2;
        } else
            frame = a->table[at++];
    }
}

int pc_nm_anim_events(const pc_nm_anim* a, pc_nm_event* out, int max)
{
    unsigned at = a->data_at + u16_at(a->header + 4);
    int n = 0;
    if (!u16_at(a->header + 4) || at >= a->size)
        return 0;
    int frame;
    if (a->table[at] == 0xff) {
        frame = a->table[at + 1] + 0xff;
        at += 2;
    } else
        frame = a->table[at++];
    while (n < max && at < a->size) {
        int op = a->table[at];
        if (op == 0 || op >= (int)sizeof event_length || event_length[op] == 0)
            break;
        out[n].frame = frame, out[n].op = op, out[n].length = event_length[op];
        memset(out[n].arg, 0, sizeof out[n].arg);
        for (int k = 1; k < event_length[op] && k <= 6 && at + (unsigned)k < a->size; k++)
            out[n].arg[k - 1] = a->table[at + (unsigned)k];
        n++;
        at += event_length[op];
        if (at >= a->size)
            break;
        if (a->table[at] == 0xff) {
            frame = a->table[at + 1] + 0xff;
            at += 2;
        } else
            frame = a->table[at++];
    }
    return n;
}

pc_nm_anim* pc_nm_anim_open(const pc_nm_model* m, const pc_nm_table* table, int index)
{
    unsigned stride = (unsigned)m->bones * 4 + 10, at = 8 + stride * (unsigned)index;
    if (!m->bone || m->bones > RENDER_MAX_BONES || at + stride > table->size || table->size < 8)
        return NULL;
    pc_nm_anim* a = calloc(1, sizeof *a);
    a->m = m, a->table = table->bytes, a->size = table->size, a->data_at = u32_at(table->bytes);
    a->bones = m->bones, a->header = table->bytes + at, a->initial = a->header;
    a->frames = (int)u16_at(a->header);
    a->flags = a->header[3];
    if (a->header[2] != 0xff) { /* a pose that is another record's first vectors */
        unsigned other = 8 + stride * a->header[2];
        if (other + stride > table->size) {
            free(a);
            return NULL;
        }
        a->initial = table->bytes + other;
    }
    if (a->data_at > table->size) {
        free(a);
        return NULL;
    }
    a->source = *table, a->record = index;
    read_holds(a);
    anim_reset(a);
    return a;
}

int pc_nm_anim_frames(const pc_nm_anim* a) { return a->frames; }

/* The bones held by pose-lock events (vs_actors_setActorBonePoseLock): `since[b]` the frame counter the event held bone b at (-1: free); each stays where it stood then,
 * the pose of the frame the event fires in (the game, played live, fits that best). */
static void lock_bones(pc_nm_anim* a, pc_nm_pose* pose, const int since[RENDER_MAX_BONES])
{
    for (int b = 0; b < a->bones; b++) {
        if (since[b] < 0)
            continue;
        pc_nm_anim* before = pc_nm_anim_open(a->m, &a->source, a->record);
        if (!before)
            continue;
        before->no_locks = 1;
        pc_nm_pose p0;
        pc_nm_anim_pose(before, since[b] > 1 ? since[b] : 1, &p0);
        render_transform at[RENDER_MAX_BONES];
        if (pc_nm_pose_transforms(a->m, &p0, at) > b) {
            pose->locked[b] = 1;
            memcpy(pose->lock_rotation[b], at[b].rotation, sizeof pose->lock_rotation[b]);
            memcpy(pose->lock_place[b], at[b].translation, sizeof pose->lock_place[b]);
        }
        pc_nm_anim_close(before);
    }
}

void pc_nm_anim_pose(pc_nm_anim* a, int time, pc_nm_pose* pose)
{
    a->sim_dirty = 1; /* (the tracks move on: a play in progress is over) */
    if (time < a->time)
        anim_reset(a);
    /* the actor's frame counter is `time`: frames 1 .. time - 1 have been decoded */
    for (int frame = a->time > 1 ? a->time : 1; frame <= time - 1; frame++) {
        pc_nm_track_step(&a->root, frame, 0);
        for (int i = 0; i < a->bones; i++) {
            pc_nm_track_step(&a->bone[i], frame, 1);
            if (a->scale_live[i])
                pc_nm_track_step(&a->scale[i], frame, 0);
        }
    }
    if (time > a->time)
        a->time = time;
    pc_nm_pose_zero(a->m, pose);
    for (int k = 0; k < 3; k++)
        pose->offset[k] = (int16_t)(a->root.val[k] >> 1);
    for (int i = 0; i < a->bones && i < RENDER_MAX_BONES; i++) {
        for (int k = 0; k < 3; k++) {
            pose->rot[i][k] = (int16_t)(a->bone[i].val[k] >> 1);
            pose->scale[i][k] = a->scale_live[i] ? (uint16_t)a->scale[i].val[k] : a->scale_plain[i][k];
        }
        if (!(a->flags & 1))
            pose->scale[i][0] = pose->scale[i][1] = pose->scale[i][2] = 64;
    }
    /* the bones the events hold at this time: each where it stood when the event ran */
    if (a->no_locks || !a->holds)
        return;
    int since[RENDER_MAX_BONES];
    for (int b = 0; b < RENDER_MAX_BONES; b++)
        since[b] = -1;
    for (int b = 0; b < a->bones; b++)
        for (int e = 0; e < a->holds; e++)
            if (a->hold[e].bone == b && a->hold[e].frame <= time)
                since[b] = a->hold[e].hold ? a->hold[e].frame : -1;
    lock_bones(a, pose, since);
}

/* ---- the handover between animations: vs_actors_playActorAnimation and the blend of the old pose into the new (vs_actors_updateActorAnimationBlend) ---- */

/* One track over the frames an update decodes (vs_actors_decodeAnimationTrack): a stream that ends stops the track's frames there, the values the frames before it gave stay and the
 * position and frame it had when the call began are what is kept (the call returns before it stores them): a later call reads from there again. */
static void track_run(pc_nm_track* t, int first, int last, int rotation)
{
    if (!t->live)
        return;
    unsigned pos = t->pos;
    int next = t->next;
    t->ended = 0;
    for (int f = first; f <= last; f++) {
        pc_nm_track_step(t, f, rotation);
        if (t->ended) {
            t->pos = pos, t->next = next, t->ended = 0;
            return;
        }
    }
}

/* The actor's blended pose as the game keeps it (the pose block's vectors, doubled turns and scale keys, 4 halves each; the root's offset). */
typedef struct {
    int16_t turns[RENDER_MAX_BONES][4], scale[RENDER_MAX_BONES][4], root[4];
} blend_t;

/* vs_actors_alignPoseRotationBranches: the blended turns taken round a turn when the new pose is a tile away in x and z. */
static void blend_align(blend_t* dst, const blend_t* src, int count)
{
    for (int i = 0; i < count; i++) {
        int x = src->turns[i][0] - dst->turns[i][0];
        if (x >= 4096)
            x -= 8192;
        else if (x < -4096)
            x += 8192;
        x = x >= 0 ? x : -x;
        int z = src->turns[i][2] - dst->turns[i][2];
        if (z >= 4096)
            z -= 8192;
        else if (z < -4096)
            z += 8192;
        z = z >= 0 ? z : -z;
        if (x + z >= 4096) {
            dst->turns[i][0] = (int16_t)((dst->turns[i][0] + 4096) % 8192);
            dst->turns[i][2] = (int16_t)((dst->turns[i][2] + 4096) % 8192);
            dst->turns[i][1] = (int16_t)((4096 - dst->turns[i][1]) % 8192);
        }
    }
}

/* One vector toward its source by the GTE's GPF (the weight in IR0: Q12), as blend_vector in game/battle/pc/blend_animation_records.zig does it, on the same register
 * emulation (vs_gte_ctx: the call's own registers: IR3 stays what the last vector left when a rotation's z delta is zero): the delta of a rotation wrapped to half a turn, the
 * first half unsigned when `unsigned_x`, the stores only where the original makes them (the third as a whole word over the third half and the pad). */
static void blend_vector(vs_gte_ctx* ctx, int16_t* dst, const int16_t* src, int rotation, int unsigned_x)
{
    int base[3] = { unsigned_x ? (uint16_t)dst[0] : dst[0], dst[1], dst[2] };
    int delta[3] = { (unsigned_x ? (uint16_t)src[0] : src[0]) - base[0], src[1] - base[1], src[2] - base[2] };
    for (int i = 0; i < 3; i++) {
        if (rotation) {
            if (delta[i] >= 4096)
                delta[i] -= 8192;
            else if (delta[i] < -4096)
                delta[i] += 8192;
        }
        if (i != 2 || !rotation || delta[i] != 0)
            vs_gte_mtc2(ctx, 9 + i, (unsigned)delta[i]);
    }
    vs_gte_cop2(ctx, 0x0198003D); /* gte_gpf12 */
    if ((delta[0] | delta[1] | delta[2]) == 0)
        return;
    int dx = (int)vs_gte_mfc2(ctx, 25), dy = (int)vs_gte_mfc2(ctx, 26), dz = (int)vs_gte_mfc2(ctx, 27);
    if ((dx | dy) != 0) {
        dst[0] = (int16_t)(base[0] + dx);
        dst[1] = (int16_t)(base[1] + dy);
    }
    if (dz != 0) {
        int32_t word = base[2] + dz;
        dst[2] = (int16_t)(word & 0xffff);
        dst[3] = (int16_t)(word >> 16);
    }
}

/* vs_actors_blendActorPose (game/battle/pc/blend_animation_records.zig): `src` into `dst` by `step` of `duration`. */
static void blend_pose(blend_t* dst, const blend_t* src, int count, int step, int duration)
{
    if (step == duration) {
        *dst = *src;
        return;
    }
    if (step == (int)((unsigned)duration >> 1)) { /* vs_actors_blendActorPoseHalfway */
        for (int k = 0; k < 3; k++)
            dst->root[k] = (int16_t)((src->root[k] + dst->root[k]) >> 1);
        for (int i = 0; i < count; i++) {
            for (int k = 0; k < 3; k++) {
                int x = src->turns[i][k] - dst->turns[i][k];
                if (x >= 4096)
                    x -= 8192;
                else if (x < -4096)
                    x += 8192;
                dst->turns[i][k] = (int16_t)(dst->turns[i][k] + (x >> 1));
                dst->scale[i][k] = (int16_t)((src->scale[i][k] + dst->scale[i][k]) >> 1);
            }
        }
        return;
    }
    int dividend = (int)((unsigned)step << 12);
    int weight = duration != 0 ? dividend / duration : (dividend < 0 ? 1 : -1); /* (`div $zero` on the R3000) */
    vs_gte_ctx ctx;
    vs_gte_ctx_init(&ctx);
    vs_gte_mtc2(&ctx, 8, (unsigned)weight);
    blend_vector(&ctx, dst->root, src->root, 0, 0);
    for (int i = 0; i < count; i++) {
        blend_vector(&ctx, dst->turns[i], src->turns[i], 1, 0);
        blend_vector(&ctx, dst->scale[i], src->scale[i], 0, 1);
    }
}

/* The animation number the game plays for `animation` (vs_actors_playActorAnimation's mapping by the actor's stance and weapon), and its table and record; 0 when there is none. */
static int map_animation(const pc_nm_anim* cur, const pc_nm_world* w, int animation, pc_nm_table* table, int* index)
{
    int anim = animation;
    if (anim < 100) {
        if (w->stance_a5) {
            if (anim == 1 || anim == 6)
                anim = 8;
        } else if (w->stance_a0_3) {
            if (anim == 1)
                anim = w->stance_a6 ? 35 : 48;
        } else if (w->stance_a6) {
            if (anim == 1)
                anim = 31;
            else if (anim == 13)
                anim = 32;
        }
        if (w->weapon_drawn)
            anim += 100;
    }
    for (;;) {
        if (pc_nm_find_animation(cur->m, w->common, w->battle, anim, table, index) == 0)
            return anim ? anim : -1; /* (-1: animation 0, the model's own) */
        if (anim == 0)
            return 0;
        anim = 0;
    }
}

int pc_nm_map_animation(const pc_nm_model* m, const pc_nm_world* w, int number, pc_nm_table* table, int* index)
{
    pc_nm_anim shell;
    memset(&shell, 0, sizeof shell);
    shell.m = m;
    return map_animation(&shell, w, number, table, index);
}

void pc_nm_anim_world(pc_nm_anim* a, const pc_nm_world* w)
{
    a->world_set = w != NULL;
    if (w)
        a->world = *w;
}

static void blend_from(blend_t* b, const pc_nm_anim* a)
{
    memset(b, 0, sizeof *b);
    for (int k = 0; k < 3; k++)
        b->root[k] = a->root.val[k];
    for (int i = 0; i < a->bones && i < RENDER_MAX_BONES; i++)
        for (int k = 0; k < 3; k++) {
            b->turns[i][k] = a->bone[i].val[k];
            b->scale[i][k] = (int16_t)(!(a->flags & 1) ? 64 : a->scale_live[i] ? (uint16_t)a->scale[i].val[k] : a->scale_plain[i][k]);
        }
}

/* The play's state (what the game keeps of the actor's animation between updates), kept in the animation and stepped forward: a later call for more steps continues from it;
 * one for fewer, or after a choice changed (the world, the holds), plays from the start again. */
struct pc_nm_sim {
    pc_nm_anim* cur; /* the animation playing: `a`, or one opened for a handover (owned) */
    pc_nm_event ev[400];
    int count, frame, wait, e, stopped, due, id, bstep, bdur, quick;
    blend_t blend;
    int since[RENDER_MAX_BONES];
    int consumed, prev_consumed, updates;
    pc_nm_world world;
    int world_set, no_locks;
};

static void sim_free(pc_nm_anim* a)
{
    if (!a->sim)
        return;
    if (a->sim->cur != a)
        free(a->sim->cur);
    free(a->sim);
    a->sim = NULL;
}

static void sim_start(pc_nm_anim* a)
{
    sim_free(a);
    struct pc_nm_sim* m = calloc(1, sizeof *m);
    a->sim = m;
    m->cur = a;
    m->count = pc_nm_anim_events(a, m->ev, 400);
    anim_reset(a);
    a->time = 0;
    m->world_set = a->world_set, m->world = a->world, m->no_locks = a->no_locks;
    m->frame = 0, m->wait = 0, m->e = 0, m->stopped = 0, m->due = m->count ? m->ev[0].frame : 0xffff, m->id = m->world_set ? m->world.animation : 0;
    m->bstep = m->bdur = m->quick = 0;
    blend_from(&m->blend, a);
    for (int b = 0; b < RENDER_MAX_BONES; b++)
        m->since[b] = -1;
    m->consumed = 0, m->prev_consumed = -1, m->updates = 0;
}

/* An update of the actor (vs_actors_updateActorAnimationBlend): `fps` frames of the animation (framesPerStep: the pace flag's one or two, doubled on the slow tick), then the blend. */
static void sim_update(pc_nm_anim* a, struct pc_nm_sim* m)
{
    const int world = m->world_set;
    const pc_nm_world* w = &m->world;
    pc_nm_anim* cur = m->cur;
    pc_nm_event* ev = m->ev;
    int frame = m->frame, wait = m->wait, e = m->e, due = m->due, count = m->count, id = m->id, quick = m->quick, bstep = m->bstep, bdur = m->bdur;
    int fps = (quick + 1) * (world && w->tickspeed == 4 ? 2 : 1);
    int first = frame, reached_end = 0, consumed = m->consumed;
    blend_t now;
    for (int it = 0; it < fps; it++) {
        int ran_first = 1;
        if (due == frame) { /* the commands due on this frame (vs_actors_runAnimationEvents, mode 0) */
            for (;;) {
                int op = e < count ? ev[e].op : -1, reload = 0;
                if (op == 1) {
                    anim_reset(cur);
                    cur->time = 0;
                    e = 0, due = count ? ev[0].frame : 0xffff, wait = 0;
                    reload = 1;
                } else if (op == 55) {
                    if (wait == 0)
                        wait = ev[e].arg[0];
                    else if (--wait == 0)
                        goto consumed;
                    frame -= 1;
                    break; /* the command stays: it runs again next step */
                } else if (op == 56 || op == 57) {
                    m->since[ev[e].arg[0] % RENDER_MAX_BONES] = op == 57 ? frame : -1;
                } else if (op == 61 || op == 62) {
                    quick = op == 62; /* fastAnimation */
                } else if (op == 2 || (op >= 19 && op <= 24)) {
                    /* another animation (vs_actors_playActorAnimation): the number, and the blend over the frames after it */
                    int number = 0, blendframes = 0, go = 1;
                    if (op == 2) {
                        go = !world || w->action_done; /* vs_effects_queueActionImpactEffects: the action's hits are done */
                        number = 1, blendframes = ran_first ? 0 : ev[e].frame; /* (the function-wide `arg`: the stamp of the command, 0 when it is the first run) */
                    } else if (op == 19 || op == 20)
                        number = op == 19 ? 13 : 1, blendframes = ev[e].arg[0];
                    else if (op == 21)
                        number = ev[e].arg[0];
                    else if (op == 22)
                        number = ev[e].arg[0], blendframes = ev[e].arg[1];
                    else {
                        number = op == 23 ? id - 1 : id + 1;
                        if (number >= 100)
                            number -= 100;
                    }
                    if (!go)
                        goto consumed;
                    pc_nm_table table;
                    int index, mapped = 0;
                    if (!world) {
                        m->stopped = 1; /* no world to play on: the play ends here */
                        break;
                    }
                    if (number == 0) { /* animation 0 asked for: the call returns at once (nothing started, nothing cleared), the command's reload still takes the counter back to 0 */
                        reload = 1;
                        goto consumed;
                    }
                    if ((mapped = map_animation(cur, w, number, &table, &index)) == 0) {
                        m->stopped = 1; /* not even the model's own animation 0 */
                        break;
                    }
                    id = mapped < 0 ? 0 : mapped;
                    quick = 0; /* (playActorAnimation clears fastAnimation and the pose locks first of all, started or not) */
                    for (int b = 0; b < RENDER_MAX_BONES; b++)
                        m->since[b] = -1;
                    if (!w->event_playback && table.bytes == cur->source.bytes && index == cur->record) { /* the same table and record as the last start (animationTableToken, vs_actors_lastResolvedSequenceIndex), outside an event's playback: the game starts nothing; the command's reload still takes the counter back to 0 */
                        reload = 1;
                        goto consumed;
                    }
                    pc_nm_anim* next = pc_nm_anim_open(cur->m, &table, index);
                    if (!next) {
                        m->stopped = 1;
                        break;
                    }
                    next->no_locks = cur->no_locks;
                    if (cur != a)
                        free(cur);
                    m->cur = cur = next;
                    count = m->count = pc_nm_anim_events(cur, ev, 400);
                    e = 0, due = count ? ev[0].frame : 0xffff, wait = 0;
                    if (w->collision_radius >= 0x80)
                        blendframes *= 2; /* a large actor's blends take twice the frames (the actor's collisionRadius, as playActorAnimation reads it) */
                    bdur = blendframes >= 2 ? blendframes : 0, bstep = bdur ? 1 : 0;
                    reload = 1;
                } else if (op < 0) {
                    due = 0xffff;
                    break;
                }
            consumed:
                ran_first = 0;
                if (reload) {
                    frame = 0;
                } else {
                    e++;
                    due = e < count ? ev[e].frame : 0xffff;
                }
                if (frame < due)
                    break;
            }
        }
        if (m->stopped)
            break;
        if (frame >= cur->frames) {
            frame -= 1;
            reached_end = 1;
        }
        frame += 1;
        consumed++;
    }
    m->frame = frame, m->wait = wait, m->e = e, m->due = due, m->id = id, m->quick = quick;
    if (m->stopped) { /* (the frames of this update the play did not reach are not played) */
        m->prev_consumed = m->consumed;
        m->consumed = 0x7fffffff;
        return;
    }
    if (frame != 1 && !reached_end) {
        int last = frame - 1;
        if (wait == 0) {
            if (last < first)
                first = 1;
            if (first == 0)
                first = 1;
            track_run(&cur->root, first, last, 0);
            for (int i = 0; i < cur->bones; i++) {
                track_run(&cur->bone[i], first, last, 1);
                if (cur->scale_live[i])
                    track_run(&cur->scale[i], first, last, 0);
            }
        }
    }
    /* the actor's blend: the new pose into the one shown while a blend runs, else it is the pose */
    blend_from(&now, cur);
    if (bdur) {
        int copy = 0;
        if (bstep == 1)
            blend_align(&m->blend, &now, cur->bones);
        if (fps != 1) { /* a frame step of more than one: the blend moves by it */
            bstep = (bstep + 0xff + fps) & 0xff;
            if (bstep >= bdur)
                bstep = bdur = 0, copy = 1;
        }
        if (copy)
            m->blend = now;
        else {
            blend_pose(&m->blend, &now, cur->bones, bstep, bdur);
            if (++bstep >= bdur)
                bstep = bdur = 0;
        }
    } else
        m->blend = now;
    m->bstep = bstep, m->bdur = bdur;
    m->prev_consumed = m->consumed;
    m->consumed = consumed;
    m->updates++;
}

void pc_nm_anim_play(pc_nm_anim* a, int steps, pc_nm_pose* pose, int* frame_out, int* animation_out)
{
    struct pc_nm_sim* m = a->sim;
    /* from the start again when time goes backwards, or a choice changed (the world, the holds), or the tracks were moved by pc_nm_anim_pose */
    if (!m || a->sim_dirty || steps <= m->prev_consumed || m->world_set != a->world_set || m->no_locks != a->no_locks || (a->world_set && memcmp(&m->world, &a->world, sizeof m->world))) {
        sim_start(a);
        m = a->sim;
        a->sim_dirty = 0;
    }
    while (m->consumed < steps && !m->stopped)
        sim_update(a, m);
    pc_nm_anim* cur = m->cur;
    pc_nm_pose_zero(a->m, pose);
    blend_t blend = m->blend;
    if (m->updates == 0)
        blend_from(&blend, cur);
    for (int k = 0; k < 3; k++)
        pose->offset[k] = (int16_t)(blend.root[k] >> 1);
    for (int i = 0; i < cur->bones && i < RENDER_MAX_BONES; i++)
        for (int k = 0; k < 3; k++) {
            pose->rot[i][k] = (int16_t)(blend.turns[i][k] >> 1);
            pose->scale[i][k] = (uint16_t)blend.scale[i][k];
        }
    if (!cur->no_locks)
        lock_bones(cur, pose, m->since);
    if (frame_out)
        *frame_out = m->frame;
    if (animation_out)
        *animation_out = m->id;
    a->time = 0x7fffffff; /* (a seek by pc_nm_anim_pose starts over) */
}

void pc_nm_anim_close(pc_nm_anim* a)
{
    sim_free(a);
    free(a);
}
void pc_nm_anim_holds(pc_nm_anim* a, int on) { a->no_locks = !on; }

int pc_nm_pose_rest(const pc_nm_model* m, pc_nm_pose* pose)
{
    pc_nm_pose_zero(m, pose);
    pc_nm_table table;
    int index;
    if (pc_nm_find_animation(m, NULL, NULL, 0, &table, &index))
        return -1;
    pc_nm_anim* a = pc_nm_anim_open(m, &table, index);
    if (!a)
        return -1;
    pc_nm_anim_pose(a, 1, pose);
    pc_nm_anim_close(a);
    return 0;
}

void pc_nm_seq_block_at(const unsigned char* at, pc_nm_seq_block* out)
{
    out->head = at[0];
    out->bones = (unsigned short)u16_at(at + 2);
    out->size = (int)u32_at(at + 4);
    out->data = at + 8;
}

void pc_nm_seq_shared_at(const unsigned char* at, pc_nm_seq_shared* out)
{
    out->count = (int)u32_at(at);
    out->base = at;
}
unsigned short pc_nm_seq_shared_id(const pc_nm_seq_shared* set, int i) { return (unsigned short)u16_at(set->base + 4 + (unsigned)i * 4); }
unsigned short pc_nm_seq_shared_key(const pc_nm_seq_shared* set, int i) { return (unsigned short)u16_at(set->base + 4 + ((unsigned)set->count + (unsigned)i) * 4); }
unsigned pc_nm_seq_shared_offset(const pc_nm_seq_shared* set, int i) { return u32_at(set->base + 4 + (2u * (unsigned)set->count + (unsigned)i) * 4); }
const unsigned char* pc_nm_seq_shared_streams(const pc_nm_seq_shared* set) { return set->base + 4 + 12u * (unsigned)set->count; }

int pc_nm_table_record(const unsigned char* table, int bones, int idx, int* record)
{
    const unsigned char* index = table + u32_at(table + 4);
    int r = index[idx];
    *record = r;
    return r == 0xff ? -1 : 8 + (bones * 4 + 10) * r;
}

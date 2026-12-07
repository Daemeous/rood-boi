#ifndef WINDOW_ART_H
#define WINDOW_ART_H

#include <stddef.h>
#include <stdint.h>
#include <math.h>

struct window_rect { float x, y, w, h; };

enum { WINDOW_ART_POINTS = 96, WINDOW_ART_FACES = 96 };

struct window_art_point {
    int16_t x, y; /* 1/256 of the box */
};

struct window_art_face {
    uint8_t point[4]; /* fourth is 255 for a triangle */
};

struct window_art {
    struct window_art_point point[WINDOW_ART_POINTS];
    struct window_art_face face[WINDOW_ART_FACES];
    uint8_t outline[WINDOW_ART_POINTS];
    size_t point_count, face_count, outline_count, body_count;
};

static inline unsigned window_flip(unsigned value, unsigned flip)
{
    const unsigned mask[] = { 0, 0xff00, 0xff, 0xffff };
    return value ^ mask[flip & 3];
}

static inline unsigned window_xy(const uint8_t* vertex, unsigned i, unsigned flip)
{
    return window_flip(vertex[2 * i] | ((unsigned)vertex[2 * i + 1] << 8), flip);
}

static inline int window_signed_byte(unsigned value)
{
    return (int)(value & 127) - (int)(value & 128);
}

/* Decode vs_event_textBoxFrameStyles art. The renderer can hold this
 * normalized topology independently of the game's temporary draw buffers. */
static inline int window_art_decode(struct window_art* art, const uint8_t* bytes,
    size_t size, unsigned tail, unsigned flip)
{
    if (size < 4)
        return 0;
    const unsigned total = bytes[0], parts = bytes[1], outline = bytes[2];
    const size_t header = 4 * (parts + 1);
    if (outline < 3 || outline > total || total > WINDOW_ART_POINTS
        || header + 2 * total > size)
        return 0;
    if (tail > parts)
        tail = 0;
    const uint8_t* vertex = bytes + header;
    const uint8_t* part = bytes + 4 * tail;
    unsigned join = tail ? part[0] : outline;
    unsigned rejoin = tail ? part[1] : outline;
    unsigned tail_first = 0, tail_count = tail ? part[2] : 0;
    if (tail) {
        for (unsigned i = 0; i < tail; ++i)
            tail_first += bytes[4 * i + 2];
        if (join >= rejoin || rejoin >= outline || tail_first < outline
            || tail_first + tail_count > total)
            return 0;
    }
    const unsigned anchor = tail ? window_xy(vertex, join, flip) : 0;
    art->point_count = tail ? total : outline;
    art->body_count = outline;
    art->outline_count = art->face_count = 0;
    for (unsigned i = 0; i < art->point_count; ++i) {
        const unsigned v = window_xy(vertex, i, flip);
        int x = (int)(v & 255), y = (int)(v >> 8);
        if (i >= outline) {
            x = (int)(anchor & 255) + window_signed_byte(v & 255);
            y = (int)(anchor >> 8) + window_signed_byte(v >> 8);
        }
        art->point[i] = (struct window_art_point){ x, y };
    }
    for (unsigned i = 0; i < outline; ++i) {
        art->outline[art->outline_count++] = i;
        if (i == join) {
            for (unsigned j = 0; j < tail_count; ++j)
                art->outline[art->outline_count++] = tail_first + j;
            i = rejoin - 1;
        }
    }
    size_t cursor = header + 2 * total;
    for (unsigned i = 0; i <= parts; ++i) {
        const unsigned count = bytes[4 * i + 3];
        if (cursor + 4 * count > size)
            return 0;
        if (i == 0 || i == tail) {
            if (art->face_count + count > WINDOW_ART_FACES)
                return 0;
            for (unsigned j = 0; j < count; ++j) {
                struct window_art_face* face = &art->face[art->face_count++];
                for (unsigned k = 0; k < 4; ++k) {
                    const unsigned p = bytes[cursor + 4 * j + k];
                    if (p >= art->point_count && (k != 3 || p != 255))
                        return 0;
                    face->point[k] = p;
                }
            }
        }
        cursor += 4 * count;
    }
    return 1;
}

static inline struct window_rect window_art_point_at(struct window_rect box,
    struct window_art_point point, int whole)
{
    float dx = point.x * box.w / 256.0f, dy = point.y * box.h / 256.0f;
    if (whole) {
        dx = floorf(point.x * floorf(box.w) / 256.0f);
        dy = floorf(point.y * floorf(box.h) / 256.0f);
        box.x = floorf(box.x);
        box.y = floorf(box.y);
    }
    return (struct window_rect){ box.x + dx, box.y + dy, 0, 0 };
}

#endif

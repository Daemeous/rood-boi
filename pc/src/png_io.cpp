// PNG, without SDL (png_io.h): this port's one PNG codec.
#include "png_io.h"

#include <stdlib.h>
#include <string.h>
#include <algorithm>

namespace pngio {

namespace {

uint32_t crc_table[256];
bool crc_ready;
uint32_t crc32_of(const uint8_t* p, size_t n)
{
    if (!crc_ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++)
                c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            crc_table[i] = c;
        }
        crc_ready = true;
    }
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < n; i++)
        c = crc_table[(c ^ p[i]) & 255] ^ (c >> 8);
    return c ^ 0xffffffffu;
}
void put32(std::string& s, uint32_t v)
{
    s += (char)(v >> 24), s += (char)(v >> 16), s += (char)(v >> 8), s += (char)v;
}
void put_chunk(std::string& out, const char* type, const std::string& data)
{
    put32(out, (uint32_t)data.size());
    std::string body = std::string(type, 4) + data;
    out += body;
    put32(out, crc32_of((const uint8_t*)body.data(), body.size()));
}

/* ---- inflate (RFC 1951) ---- */
struct Bits {
    const uint8_t* p;
    size_t n, at = 0;
    uint32_t buf = 0;
    int count = 0;
    bool bad = false;
    int bit()
    {
        if (count == 0) {
            if (at >= n)
                return bad = true, 0;
            buf = p[at++], count = 8;
        }
        int b = buf & 1;
        buf >>= 1, count--;
        return b;
    }
    uint32_t bits(int k)
    {
        uint32_t v = 0;
        for (int i = 0; i < k; i++)
            v |= (uint32_t)bit() << i;
        return v;
    }
};
struct Huffman {
    uint16_t count[16] = {}, symbol[320] = {};
    void build(const uint8_t* lengths, int n)
    {
        memset(count, 0, sizeof count);
        for (int i = 0; i < n; i++)
            count[lengths[i]]++;
        count[0] = 0;
        uint16_t offs[16] = {};
        for (int i = 1; i < 16; i++)
            offs[i] = offs[i - 1] + count[i - 1];
        for (int i = 0; i < n; i++)
            if (lengths[i])
                symbol[offs[lengths[i]]++] = (uint16_t)i;
    }
    int decode(Bits& b) const
    {
        int code = 0, first = 0, index = 0;
        for (int len = 1; len < 16; len++) {
            code |= b.bit();
            int c = count[len];
            if (code - c < first)
                return symbol[index + (code - first)];
            index += c, first += c, first <<= 1, code <<= 1;
            if (b.bad)
                return -1;
        }
        return -1;
    }
};
bool inflate(const uint8_t* in, size_t n, std::string& out)
{
    static const uint16_t len_base[] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
    static const uint8_t len_extra[] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
    static const uint16_t dist_base[] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
    static const uint8_t dist_extra[] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
    if (n < 2)
        return false;
    Bits b{ in + 2, n - 2 }; /* past the zlib header */
    int last;
    do {
        last = b.bit();
        uint32_t type = b.bits(2);
        if (b.bad)
            return false;
        if (type == 0) {
            b.count = 0;
            if (b.at + 4 > b.n)
                return false;
            uint32_t len = b.p[b.at] | b.p[b.at + 1] << 8;
            b.at += 4;
            if (b.at + len > b.n)
                return false;
            out.append((const char*)b.p + b.at, len);
            b.at += len;
        } else if (type == 1 || type == 2) {
            Huffman lit, dist;
            uint8_t lengths[320] = {};
            if (type == 1) {
                int i = 0;
                for (; i < 144; i++)
                    lengths[i] = 8;
                for (; i < 256; i++)
                    lengths[i] = 9;
                for (; i < 280; i++)
                    lengths[i] = 7;
                for (; i < 288; i++)
                    lengths[i] = 8;
                lit.build(lengths, 288);
                uint8_t d[30];
                memset(d, 5, sizeof d);
                dist.build(d, 30);
            } else {
                static const uint8_t order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
                int nlen = (int)b.bits(5) + 257, ndist = (int)b.bits(5) + 1, ncode = (int)b.bits(4) + 4;
                if (nlen > 286 || ndist > 30)
                    return false;
                uint8_t cl[19] = {};
                for (int i = 0; i < ncode; i++)
                    cl[order[i]] = (uint8_t)b.bits(3);
                Huffman code;
                code.build(cl, 19);
                int i = 0;
                while (i < nlen + ndist) {
                    int sym = code.decode(b);
                    if (sym < 0)
                        return false;
                    if (sym < 16)
                        lengths[i++] = (uint8_t)sym;
                    else {
                        int rep, val = 0;
                        if (sym == 16) {
                            if (i == 0)
                                return false;
                            val = lengths[i - 1], rep = 3 + (int)b.bits(2);
                        } else if (sym == 17)
                            rep = 3 + (int)b.bits(3);
                        else
                            rep = 11 + (int)b.bits(7);
                        if (i + rep > nlen + ndist)
                            return false;
                        while (rep--)
                            lengths[i++] = (uint8_t)val;
                    }
                }
                lit.build(lengths, nlen);
                dist.build(lengths + nlen, ndist);
            }
            for (;;) {
                int sym = lit.decode(b);
                if (sym < 0)
                    return false;
                if (sym < 256)
                    out += (char)sym;
                else if (sym == 256)
                    break;
                else {
                    sym -= 257;
                    if (sym >= 29)
                        return false;
                    int len = len_base[sym] + (int)b.bits(len_extra[sym]);
                    int ds = dist.decode(b);
                    if (ds < 0 || ds >= 30)
                        return false;
                    size_t d = dist_base[ds] + b.bits(dist_extra[ds]);
                    if (d > out.size())
                        return false;
                    for (int i = 0; i < len; i++)
                        out += out[out.size() - d];
                }
                if (b.bad)
                    return false;
            }
        } else
            return false;
    } while (!last);
    return true;
}

uint32_t get32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

} // namespace

bool encode(int w, int h, int channels, const uint8_t* data, std::string* png_out)
{
    if (w <= 0 || h <= 0 || (channels != 1 && channels != 3 && channels != 4) || !data)
        return false;
    std::string raw;
    for (int y = 0; y < h; y++) {
        raw += '\0'; /* filter: none */
        raw.append((const char*)data + (size_t)y * w * channels, (size_t)w * channels);
    }
    std::string z;
    z += (char)0x78, z += (char)0x01;
    size_t at = 0;
    do {
        size_t n = std::min<size_t>(65535, raw.size() - at);
        z += (char)(at + n == raw.size() ? 1 : 0);
        z += (char)(n & 255), z += (char)(n >> 8), z += (char)(~n & 255), z += (char)((~n >> 8) & 255);
        z.append(raw, at, n);
        at += n;
    } while (at < raw.size());
    uint32_t a = 1, b = 0;
    for (unsigned char c : raw)
        a = (a + c) % 65521, b = (b + a) % 65521;
    put32(z, b << 16 | a);
    std::string png = "\x89PNG\r\n\x1a\n";
    std::string ihdr;
    put32(ihdr, (uint32_t)w);
    put32(ihdr, (uint32_t)h);
    ihdr += (char)8, ihdr += (char)(channels == 1 ? 0 : channels == 3 ? 2 : 6), ihdr += (char)0, ihdr += (char)0, ihdr += (char)0;
    put_chunk(png, "IHDR", ihdr);
    put_chunk(png, "IDAT", z);
    put_chunk(png, "IEND", "");
    *png_out = std::move(png);
    return true;
}

bool decode_rgba(const std::string& file, int* w_out, int* h_out, std::vector<uint8_t>* rgba, std::string* error)
{
    std::string scratch;
    std::string& err = error ? *error : scratch;
    auto fail = [&](const char* why) { return err = why, false; };
    const uint8_t* p = (const uint8_t*)file.data();
    size_t n = file.size();
    if (n < 8 || memcmp(p, "\x89PNG\r\n\x1a\n", 8))
        return fail("not a PNG");
    int w = 0, h = 0, type = -1, depth = 0;
    std::string idat;
    std::vector<uint8_t> palette, trns;
    for (size_t at = 8; at + 12 <= n;) {
        uint32_t len = get32(p + at);
        if (at + 12 + (size_t)len > n)
            return fail("truncated PNG");
        const uint8_t* d = p + at + 8;
        if (!memcmp(p + at + 4, "IHDR", 4) && len >= 13) {
            w = (int)get32(d), h = (int)get32(d + 4), depth = d[8], type = d[9];
            if (d[12] != 0)
                return fail("interlaced PNG");
        } else if (!memcmp(p + at + 4, "PLTE", 4))
            palette.assign(d, d + len);
        else if (!memcmp(p + at + 4, "tRNS", 4))
            trns.assign(d, d + len);
        else if (!memcmp(p + at + 4, "IDAT", 4))
            idat.append((const char*)d, len);
        else if (!memcmp(p + at + 4, "IEND", 4))
            break;
        at += 12 + len;
    }
    int src = type == 0 ? 1 : type == 2 ? 3 : type == 3 ? 1 : type == 4 ? 2 : type == 6 ? 4 : 0;
    bool depth_ok = depth == 8 || depth == 16 || (type != 2 && type != 4 && type != 6 && (depth == 1 || depth == 2 || depth == 4));
    if (!src || !depth_ok || w <= 0 || h <= 0 || w > 16384 || h > 16384 || (type == 3 && palette.empty()))
        return fail("unsupported PNG");
    size_t bits = (size_t)src * depth, stride = ((size_t)w * bits + 7) / 8, bpp = std::max<size_t>(1, bits / 8);
    std::string raw;
    if (!inflate((const uint8_t*)idat.data(), idat.size(), raw) || raw.size() < (size_t)h * (1 + stride))
        return fail("bad PNG data");
    std::vector<uint8_t> px(stride * h);
    for (int y = 0; y < h; y++) {
        int f = (uint8_t)raw[y * (stride + 1)];
        const uint8_t* line = (const uint8_t*)raw.data() + y * (stride + 1) + 1;
        uint8_t* row = px.data() + y * stride;
        const uint8_t* up = y ? row - stride : nullptr;
        for (size_t i = 0; i < stride; i++) {
            int a = i >= bpp ? row[i - bpp] : 0, b = up ? up[i] : 0, c = up && i >= bpp ? up[i - bpp] : 0;
            int v = line[i];
            switch (f) {
            case 0: break;
            case 1: v += a; break;
            case 2: v += b; break;
            case 3: v += (a + b) / 2; break;
            case 4: {
                int pa = abs(b - c), pb = abs(a - c), pc = abs(a + b - 2 * c);
                v += pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
                break;
            }
            default: return fail("bad PNG filter");
            }
            row[i] = (uint8_t)v;
        }
    }
    rgba->assign((size_t)w * h * 4, 255);
    /* One sample of a pixel, 0..255 (16-bit: the high byte; fewer bits: scaled up), or the raw index for a palette. */
    auto sample = [&](const uint8_t* row, int x, int k) -> int {
        size_t index = (size_t)x * src + k;
        if (depth == 8)
            return row[index];
        if (depth == 16)
            return row[index * 2];
        size_t bit = index * depth;
        int v = (row[bit / 8] >> (8 - depth - bit % 8)) & ((1 << depth) - 1);
        return type == 3 ? v : v * 255 / ((1 << depth) - 1);
    };
    for (int y = 0; y < h; y++) {
        const uint8_t* row = px.data() + y * stride;
        for (int x = 0; x < w; x++) {
            uint8_t* o = &(*rgba)[((size_t)y * w + x) * 4];
            if (type == 3) {
                size_t i = (size_t)sample(row, x, 0);
                if (i * 3 + 2 >= palette.size())
                    return fail("bad PNG palette index");
                o[0] = palette[i * 3], o[1] = palette[i * 3 + 1], o[2] = palette[i * 3 + 2];
                o[3] = i < trns.size() ? trns[i] : 255;
            } else if (type == 0 || type == 4) {
                o[0] = o[1] = o[2] = (uint8_t)sample(row, x, 0);
                if (type == 4)
                    o[3] = (uint8_t)sample(row, x, 1);
            } else {
                for (int c = 0; c < 3; c++)
                    o[c] = (uint8_t)sample(row, x, c);
                if (type == 6)
                    o[3] = (uint8_t)sample(row, x, 3);
            }
        }
    }
    *w_out = w, *h_out = h;
    return true;
}

} // namespace pngio

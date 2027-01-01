/* Minimal JSON reading, enough for flat request objects: the RPC's (dev_rpc.c) and its transport's (rpc_transport.c: a TCP
 * connection's auth). */
#ifndef ROOD_RPC_JSON_H
#define ROOD_RPC_JSON_H
#include <stddef.h>
#include <string.h>

static inline const char* skip(const char* p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        ++p;
    return p;
}
/* Return the end of the JSON value starting at p, or NULL if malformed. */
static inline const char* value_end(const char* p)
{
    p = skip(p);
    if (*p == '"') {
        for (++p; *p && *p != '"'; ++p)
            if (*p == '\\' && p[1])
                ++p;
        return *p == '"' ? p + 1 : NULL;
    }
    if (*p == '{' || *p == '[') {
        char open = *p, close = open == '{' ? '}' : ']';
        int depth = 0;
        for (; *p; ++p) {
            if (*p == '"') {
                p = value_end(p);
                if (!p)
                    return NULL;
                --p;
            } else if (*p == open)
                ++depth;
            else if (*p == close && --depth == 0)
                return p + 1;
        }
        return NULL;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\n')
        ++p;
    return p;
}
/* Find key in the object starting at obj; returns the value start or NULL. */
static inline const char* member(const char* obj, const char* key)
{
    const char* p = skip(obj);
    if (*p != '{')
        return NULL;
    p = skip(p + 1);
    size_t key_len = strlen(key);
    while (*p == '"') {
        const char* name = p + 1;
        const char* name_end = value_end(p);
        if (!name_end)
            return NULL;
        p = skip(name_end);
        if (*p != ':')
            return NULL;
        const char* value = skip(p + 1);
        if ((size_t)(name_end - 1 - name) == key_len && !strncmp(name, key, key_len))
            return value;
        p = value_end(value);
        if (!p)
            return NULL;
        p = skip(p);
        if (*p == ',')
            p = skip(p + 1);
    }
    return NULL;
}
/* A JSON string's text (its escapes read: \n, \t, \r, \b, \f, \u00XX and the escaped character itself; \u past 0x7f: '?'). */
static inline int string_value(const char* v, char* out, size_t size)
{
    if (!v || *v != '"')
        return 0;
    size_t n = 0;
    for (++v; *v && *v != '"' && n + 1 < size; ++v) {
        char c = *v;
        if (c == '\\' && v[1]) {
            c = *++v;
            if (c == 'n' || c == 't' || c == 'r' || c == 'b' || c == 'f')
                c = c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'b' ? '\b' : '\f';
            else if (c == 'u') {
                unsigned code = 0;
                int k = 0;
                for (; k < 4 && v[1]; k++) {
                    const char h = *++v;
                    code = code << 4 | (unsigned)(h >= '0' && h <= '9' ? h - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10 : h >= 'A' && h <= 'F' ? h - 'A' + 10 : 0);
                }
                if (code >= 0xD800 && code < 0xDC00 && v[1] == '\\' && v[2] == 'u') { /* the pair's second half */
                    unsigned low = 0;
                    for (v += 2, k = 0; k < 4 && v[1]; k++) {
                        const char h = *++v;
                        low = low << 4 | (unsigned)(h >= '0' && h <= '9' ? h - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10 : h >= 'A' && h <= 'F' ? h - 'A' + 10 : 0);
                    }
                    code = 0x10000 + ((code - 0xD800) << 10) + ((low - 0xDC00) & 0x3FF);
                }
                if (code >= 0x80) { /* UTF-8, whole or not at all */
                    const int more = code < 0x800 ? 1 : code < 0x10000 ? 2 : 3;
                    if (n + (size_t)more + 1 >= size)
                        break;
                    out[n++] = (char)((more == 1 ? 0xC0 : more == 2 ? 0xE0 : 0xF0) | code >> (6 * more));
                    for (k = more - 1; k > 0; k--)
                        out[n++] = (char)(0x80 | (code >> (6 * k) & 0x3F));
                    code = 0x80 | (code & 0x3F);
                }
                c = (char)code;
            }
        }
        out[n++] = c;
    }
    out[n] = 0;
    return 1;
}
/* A string as JSON string contents (quotes, backslashes - Windows paths -, control characters escaped) into out (cut short to
 * fit: 6 bytes a character at most, and the 0). Any thread. */
static inline const char* json_escape(char* out, size_t size, const char* text)
{
    static const char hex[] = "0123456789abcdef";
    size_t used = 0;
    for (; text && *text && used + 7 < size; text++) {
        const unsigned char c = (unsigned char)*text;
        if (c == '"' || c == '\\')
            out[used++] = '\\', out[used++] = (char)c;
        else if (c < 0x20)
            out[used++] = '\\', out[used++] = 'u', out[used++] = '0', out[used++] = '0', out[used++] = hex[c >> 4], out[used++] = hex[c & 15];
        else
            out[used++] = (char)c;
    }
    if (size)
        out[used] = 0;
    return out;
}

#endif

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
static inline int string_value(const char* v, char* out, size_t size)
{
    if (!v || *v != '"')
        return 0;
    size_t n = 0;
    for (++v; *v && *v != '"' && n + 1 < size; ++v)
        out[n++] = *v == '\\' && v[1] ? *++v : *v;
    out[n] = 0;
    return 1;
}

#endif

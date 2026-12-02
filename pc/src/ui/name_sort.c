/* "By name" sort (name_sort.h). */
#include "name_sort.h"
#include <stdlib.h>
#include <string.h>

enum { KEY = 64 };

const char* pc_sort_name_label(void) { return "Name"; }
const char* pc_sort_name_label_classic(void) { return "NAME"; }
const char* pc_sort_category_label_classic(void) { return "CATEGORY"; }
const char* pc_sort_name_help(void) { return "Sorts A to Z by name."; }

/* The name folded for comparing: ASCII and the Latin-1 capitals (C3 80..9E, but
 * not the multiplication sign C3 97) to lower case; the rest as it is. */
static void fold(char* out, const char* in)
{
    int i = 0;
    for (; in && in[i] && i < KEY - 1; ++i) {
        unsigned char c = (unsigned char)in[i];
        if (c >= 'A' && c <= 'Z')
            c += 32;
        else if (i > 0 && (unsigned char)in[i - 1] == 0xC3 && c >= 0x80 && c <= 0x9E && c != 0x97)
            c += 32;
        out[i] = (char)c;
    }
    out[i] = 0;
}

/* Stable merge sort of order[] by keys (src and tmp: n entries each). */
static void merge_sort(int* order, int* tmp, int n, const char* keys)
{
    int w;
    for (w = 1; w < n; w *= 2) {
        int lo;
        for (lo = 0; lo < n; lo += 2 * w) {
            int mid = lo + w < n ? lo + w : n, hi = lo + 2 * w < n ? lo + 2 * w : n;
            int a = lo, b = mid, k = lo;
            while (a < mid && b < hi) {
                /* the left run wins ties: equal names keep their order */
                if (strcmp(keys + (size_t)order[b] * KEY, keys + (size_t)order[a] * KEY) < 0)
                    tmp[k++] = order[b++];
                else
                    tmp[k++] = order[a++];
            }
            while (a < mid)
                tmp[k++] = order[a++];
            while (b < hi)
                tmp[k++] = order[b++];
        }
        memcpy(order, tmp, (size_t)n * sizeof *order);
    }
}

int pc_name_sort(int* ids, int n, pc_name_key_fn key, void* user)
{
    char* keys;
    int *order, *tmp, i;
    if (n < 2)
        return 1;
    keys = malloc((size_t)n * KEY);
    order = malloc((size_t)n * sizeof *order);
    tmp = malloc((size_t)n * sizeof *tmp);
    if (!keys || !order || !tmp) {
        free(keys);
        free(order);
        free(tmp);
        return 0;
    }
    for (i = 0; i < n; ++i) {
        char raw[KEY * 2];
        raw[0] = 0;
        if (key)
            key(user, ids[i], raw, sizeof raw);
        raw[sizeof raw - 1] = 0;
        fold(keys + (size_t)i * KEY, raw);
        order[i] = i;
    }
    merge_sort(order, tmp, n, keys);
    for (i = 0; i < n; ++i)
        tmp[i] = ids[order[i]];
    memcpy(ids, tmp, (size_t)n * sizeof *ids);
    free(keys);
    free(order);
    free(tmp);
    return 1;
}

#define LIST_SORT(NAME, T)                                                                                    \
    int NAME(T* list, int cap, pc_name_key_fn key, void* user)                                                \
    {                                                                                                         \
        int *ids = malloc((size_t)(cap > 0 ? cap : 1) * sizeof *ids), n = 0, i, ok;                           \
        if (!ids)                                                                                             \
            return 0;                                                                                         \
        for (i = 0; i < cap; ++i)                                                                             \
            if (list[i])                                                                                      \
                ids[n++] = list[i];                                                                           \
        ok = pc_name_sort(ids, n, key, user);                                                                 \
        if (ok) {                                                                                             \
            for (i = 0; i < cap; ++i)                                                                         \
                list[i] = (T)(i < n ? ids[i] : 0);                                                            \
        }                                                                                                     \
        free(ids);                                                                                            \
        return ok;                                                                                            \
    }
LIST_SORT(pc_name_sort_u8, unsigned char)
LIST_SORT(pc_name_sort_u16, unsigned short)

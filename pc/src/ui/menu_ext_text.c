/* The plugins' words in the game's text encoding (menu_ext.h). */
#include "common.h"
#include "menu_ext.h"
#include "vs_encode.h"

static unsigned short label_buf[PC_EXT_MAX][24], help_buf[PC_EXT_MAX][64], question_buf[96];

char* pc_ext_classic_label(int slot, const char* label, int indent)
{
    char upper[40];
    unsigned char* out = (unsigned char*)label_buf[slot % PC_EXT_MAX];
    int i;

    for (i = 0; label[i] && i < (int)sizeof upper - 1; ++i)
        upper[i] = label[i] >= 'a' && label[i] <= 'z' ? (char)(label[i] - 'a' + 'A') : label[i];
    upper[i] = 0;
    if (indent) {
        out[0] = 0xFA;
        out[1] = 0x10;
    }
    vs_encode(upper, out + (indent ? 2 : 0), (int)sizeof label_buf[0] - (indent ? 2 : 0), NULL);
    return (char*)out;
}

char* pc_ext_classic_help(int slot, const char* text)
{
    unsigned char* out = (unsigned char*)help_buf[slot % PC_EXT_MAX];

    vs_encode(text, out, (int)sizeof help_buf[0], NULL);
    return (char*)out;
}

char* pc_ext_classic_question(const char* text)
{
    unsigned char* out = (unsigned char*)question_buf;
    char line[64];
    int n = 0, i;

    /* one line a line of the information box: the game's text breaks with its newline code, which the box does not add itself */
    for (;;) {
        for (i = 0; text[i] && text[i] != '\n' && i < (int)sizeof line - 1; ++i)
            line[i] = text[i];
        line[i] = 0;
        n += vs_encode(line, out + n, (int)sizeof question_buf - n, NULL);
        text += i;
        if (*text != '\n')
            break;
        out[n - 1] = 0xE8; /* the terminator vs_encode ended the line with becomes the newline */
        ++text;
    }
    return (char*)out;
}

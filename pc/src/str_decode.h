#ifndef PC_STR_DECODE_H
#define PC_STR_DECODE_H

#include <stdint.h>

void pc_str_build_vlc_table(uint16_t* table);
int pc_str_decode_vlc(const uint32_t* bs, uint32_t* buf, const uint16_t* table);
void pc_str_decode_picture(const uint32_t* codes, int width, int height, unsigned char* rgb);

#endif

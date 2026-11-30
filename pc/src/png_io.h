// PNG without SDL: this port's one PNG codec (the material maps, the stack file, the studio's tools).
// encode: 8-bit grey (1 channel), RGB (3) or RGBA (4), deflate in stored blocks (the images are small).
// decode_rgba: any non-interlaced PNG (grey, RGB, palette, grey+alpha, RGBA; 1 to 16 bits) as 8-bit RGBA; an interlaced one is refused.
#ifndef ROOD_PNG_IO_H
#define ROOD_PNG_IO_H
#include <stdint.h>
#include <string>
#include <vector>

namespace pngio {
bool encode(int w, int h, int channels, const uint8_t* data, std::string* png);
bool decode_rgba(const std::string& file, int* w, int* h, std::vector<uint8_t>* rgba, std::string* error);
} // namespace pngio
#endif

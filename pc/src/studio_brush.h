// The studio's brushes in texel space (pc/docs/plans/2026-11-29-material-layers-design.md, 5.2): the round dab on a texture page and the
// fill of a UV island. Pure arithmetic with no studio state, so a test can try it alone.
#pragma once
#include <stdint.h>
#include <utility>
#include <vector>

namespace studio_brush {

struct Texel {
    int x, y, cover; // the texel and its coverage 0..255
};

/* A round dab on a 256 x 256 page, centred at (u, v) in texels (a texel's centre is at x + 0.5), `size` texels across. `hardness` 0..1: the
 * share of the radius that is full strength, the rest falls off smoothly to zero at the rim; `flow` 0..1 scales the whole dab. The texel under
 * the centre is always in it, so size 1 is one texel (255 at hardness 1, flow 1). Texels outside the page are left out. */
std::vector<Texel> dab_2d(float u, float v, float size, float hardness, float flow);

/* A triangle of a model's polygons on one page, its corners' texture coordinates in texels. */
struct UvTri {
    uint8_t uv[3][2];
};

/* The texels of the UV island that holds texel (x, y): the triangles whose corners share edges (two equal corners) with a chain of triangles
 * from the one under the texel, rasterised (a texel belongs to a triangle when its centre is inside or on its edge). Empty when no triangle
 * is at the texel; the texel itself is always in a non-empty answer. Sorted by row, then column. */
std::vector<std::pair<int, int>> island(const std::vector<UvTri>& tris, int x, int y);

} // namespace studio_brush

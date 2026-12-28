/* The GPU's line packets (GP0 0x40-0x5F), layouts as PsyQ LINE_F/G2/3/4 (libgpu.h): each segment is handed to the renderer
 * (pc_hwc_line); nothing is drawn here. */
static void line_segment(uint32_t a, uint32_t b, unsigned ca, unsigned cb, int semi, uint64_t order)
{
    const int draw_x = area_now()->offset[0], draw_y = draw_area.offset[1]; /* (the line in the drawing area's frame's units) */
    int x0 = (int32_t)(a << 21) >> 21, y0 = (int32_t)(a << 5) >> 21;
    int x1 = (int32_t)(b << 21) >> 21, y1 = (int32_t)(b << 5) >> 21;
    int dx = x1 - x0, dy = y1 - y0;
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    if (ax >= 1024 || ay >= 512)
        return;
    area_note_drawn((x0 < x1 ? x0 : x1) + draw_x, (y0 < y1 ? y0 : y1) + draw_y, (x0 > x1 ? x0 : x1) + draw_x, (y0 > y1 ? y0 : y1) + draw_y);
    pc_hwc_set_2d(1); /* (a line that reaches the renderer is 2D: what 3D draws is native) */
    {
        const int ends[2][2] = { { x0, y0 }, { x1, y1 } };
        if (narrowed_2d(ends, 2))
            pc_hwc_set_narrowed();
    }
    /* Widescreen: a line standing for the whole screen's width (the event film's scanlines) draws over the full view, as a
     * polygon or rectangle that wide does (pc_hw_set_bounds decides; a line is never extended, only covered). */
    pc_hwc_set_bounds((x0 < x1 ? x0 : x1) + draw_x, (y0 < y1 ? y0 : y1) + draw_y, (x0 > x1 ? x0 : x1) + draw_x + 1,
        (y0 > y1 ? y0 : y1) + draw_y + 1, 0x40u | (semi ? 2u : 0u), tpage,
        NULL, area_now(), order);
    pc_hwc_line(x0 + draw_x, y0 + draw_y, x1 + draw_x, y1 + draw_y, ca, cb, semi, tpage, area_now(),
        mask_set, &pc_frame_screen_effect && pc_frame_screen_effect ? &pc_frame_screen_effect[0][0] : NULL);
}
/* A line draw item (PC_ITEM_LINE: draw_items.c draw_one, `it` as placed there) drawn from its fields, as line_command draws the one segment
 * its packet holds (B9 S5): its ends in the GPU's 11-bit signed coordinates, its first colour with the command byte (as the packet's first
 * word), its second the first's when it is flat, in a 2D order of its own. */
static void line_draw(const pc_item* it)
{
    const unsigned code = (it->flags & PC_ITEM_SHADED ? 0x50u : 0x40u) | (it->flags & PC_ITEM_SEMI ? 2u : 0u);
    uint32_t end[2], color[2];
    for (int k = 0; k < 2; k++) {
        end[k] = (uint16_t)it->x[k] | (uint32_t)(uint16_t)it->y[k] << 16;
        color[k] = (uint32_t)it->rgb[k][0] | (uint32_t)it->rgb[k][1] << 8 | (uint32_t)it->rgb[k][2] << 16;
    }
    color[0] |= code << 24;
    line_segment(end[0], end[1], color[0], it->flags & PC_ITEM_SHADED ? color[1] : color[0], code & 2, pc_hwc_next_2d_order());
}
static unsigned line_command(uint32_t* p, unsigned n)
{
    unsigned code = p[0] >> 24;
    int gouraud = (code & 16) != 0, polyline = (code & 8) != 0;
    unsigned used = 2, color = p[0];
    if (n < (gouraud ? 4u : 3u))
        pc_unimplemented("truncated line packet");
    unsigned xy = p[1];
    const uint64_t order = pc_hwc_next_2d_order();
    for (;;) {
        unsigned next_color = color;
        if (used >= n)
            pc_unimplemented("unterminated polyline packet");
        if (polyline && (p[used] & 0xf000f000) == 0x50005000)
            return used + 1;
        if (gouraud)
            next_color = p[used++];
        if (used >= n)
            pc_unimplemented("truncated Gouraud line vertex");
        unsigned next_xy = p[used++];
        line_segment(xy, next_xy, color, next_color, code & 2, order);
        xy = next_xy;
        color = next_color;
        if (!polyline)
            return used;
    }
}

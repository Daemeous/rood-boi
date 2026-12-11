/* The battle range disk as a presenter's decal (range_disk.c). */
#ifndef ROOD_RANGE_DISK_H
#define ROOD_RANGE_DISK_H
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float origin[3]; /* the circle's centre, world units (y down) */
    float m[4];      /* its axes: (x, z) - origin = [m0 m1; m2 m3] (cos, sin) */
} pc_range_disk_record;

/* What a present reads (the header's copy): this game frame's circle, the one before it, and the look. */
typedef struct {
    int on, previous_on;
    pc_range_disk_record current, before;
    float color[3], top, bottom, rim, above, below, soft, up;
} pc_range_disk_header;

/* Settings (project_settings.cpp range_disk, range_disk_color_r/g/b, _top, _bottom, _rim, _above, _soft, _up). */
extern int pc_range_disk;
extern float pc_range_disk_color[3], pc_range_disk_top, pc_range_disk_bottom, pc_range_disk_rim, pc_range_disk_above, pc_range_disk_below,
    pc_range_disk_soft, pc_range_disk_up;

/* Whether the decal draws the disk now (the setting, the hardware renderer on Vulkan). */
int pc_range_disk_native(void);
/* The game's draw of the area map screen hands over the circle (centre x, y, z; its axes ax az / bx bz). Returns 1 when the decal takes it
 * (the game then makes no lines), 0 when the game's lines are drawn. */
int pc_range_disk_publish(int x, int y, int z, int ax, int az, int bx, int bz);
/* The present header's copy (game thread). */
void pc_range_disk_frame(pc_range_disk_header* out);
/* The presenter's: the circle at blend t as a centre, the axes' inverse (row-major 2 x 2) and the mean radius. */
int pc_range_disk_blend(const pc_range_disk_header* h, float t, float origin[3], float inverse[4], float* radius);
#ifdef __cplusplus
}
#endif
#endif

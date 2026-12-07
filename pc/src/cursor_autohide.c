/* The mouse cursor hides while the gamepad is the last device used (cursor_autohide.h). */
#include "cursor_autohide.h"

#include <math.h>
#include <stdio.h>

int pc_cursor_autohide = PC_CURSOR_CONTROLLER;
int pc_cursor_motion_px = 4;
int pc_cursor_pad_axis = 16000;

static int last_device = PC_CURSOR_DEVICE_NONE;
static int mouse_known;
static float mouse_x, mouse_y;

void pc_cursor_note_pad(int axis_value)
{
    if (axis_value < 0)
        axis_value = -axis_value;
    if (axis_value == 0 || axis_value >= pc_cursor_pad_axis)
        last_device = PC_CURSOR_DEVICE_PAD;
}
void pc_cursor_note_key(void) { last_device = PC_CURSOR_DEVICE_KEYBOARD; }
void pc_cursor_note_mouse(float x, float y, int moved_only)
{
    float dx = x - mouse_x, dy = y - mouse_y;
    int counts = !moved_only || !mouse_known || fabsf(dx) + fabsf(dy) >= (float)pc_cursor_motion_px;
    if (counts)
        last_device = PC_CURSOR_DEVICE_MOUSE;
    if (counts || !mouse_known) { /* small jitter does not move the reference: slow drift adds up */
        mouse_x = x, mouse_y = y;
        mouse_known = 1;
    }
}
int pc_cursor_hidden_wanted(int overlay_open)
{
    return pc_cursor_autohide == PC_CURSOR_CONTROLLER && last_device == PC_CURSOR_DEVICE_PAD && !overlay_open;
}
int pc_cursor_last_device(void) { return last_device; }
int pc_cursor_json(char* out, int size, int hidden_now)
{
    static const char* const names[] = {"none", "pad", "mouse", "keyboard"};
    return snprintf(out, size,
        "{\"autohide\":\"%s\",\"last_device\":\"%s\",\"hidden\":%s,\"motion_px\":%d,\"pad_axis\":%d}",
        pc_cursor_autohide == PC_CURSOR_CONTROLLER ? "controller" : "off", names[last_device],
        hidden_now ? "true" : "false", pc_cursor_motion_px, pc_cursor_pad_axis);
}

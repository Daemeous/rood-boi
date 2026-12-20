/* Several gamepads at once (boot_gamepad.c): two SDL virtual gamepads are open, and the one pressed last
 * drives the PS1 pad; losing the active one leaves none until another is pressed. */
#include "boot_controller.h"
#include "button_prompts.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while(0)

int pc_rumble_strength = 100;
static int prompts_family = -1; /* the button prompts' device (boot_gamepad.c calls it; the game's is button_prompts.c) */
void pc_button_prompts_device(int family, int variant) { (void)variant, prompts_family = family; }
extern void pc_controller_shutdown(void);

typedef struct {
    SDL_JoystickID id;
    SDL_Joystick* joystick;
} Pad;

static void attach(Pad* pad, const char* name)
{
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = name;
    pad->id = SDL_AttachVirtualJoystick(&desc);
    pad->joystick = pad->id ? SDL_OpenJoystick(pad->id) : NULL;
    if (pad->joystick) { /* a trigger at rest is the axis' minimum */
        SDL_SetJoystickVirtualAxis(pad->joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);
        SDL_SetJoystickVirtualAxis(pad->joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768);
    }
}

/* What boot_window.c does each frame. */
static unsigned frame(void)
{
    SDL_Event event;
    SDL_Delay(5);
    while (SDL_PollEvent(&event))
        pc_controller_event(&event);
    pc_controller_poll();
    return pc_controller_buttons();
}

static void button(Pad* pad, SDL_GamepadButton which, int down) { SDL_SetJoystickVirtualButton(pad->joystick, which, down); }

int main(void)
{
    setenv("ROOD_CONTROLLER", "multi-pad probe", 1); /* only the probe's pads, never a real one */
    setenv("SDL_VIDEO_DRIVER", "dummy", 1);
    if (!SDL_Init(0)) {
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    pc_controller_init();
    Pad a, b;
    attach(&a, "multi-pad probe A");
    attach(&b, "multi-pad probe B");
    CHECK(a.joystick && b.joystick);
    CHECK(frame() == 0);
    CHECK(SDL_GetGamepadFromID(a.id) && SDL_GetGamepadFromID(b.id)); /* both are open */
    /* A (the first) is active and idle; B is pressed: B's input arrives. */
    button(&b, SDL_GAMEPAD_BUTTON_EAST, 1);
    CHECK(frame() == (1u << 5));
    /* A is pressed while B is still held: A is the active pad now, B's hold is not read. */
    button(&a, SDL_GAMEPAD_BUTTON_SOUTH, 1);
    CHECK(frame() == (1u << 6));
    button(&a, SDL_GAMEPAD_BUTTON_SOUTH, 0);
    CHECK(frame() == 0);
    button(&b, SDL_GAMEPAD_BUTTON_EAST, 0);
    /* A stick moved past the threshold also takes over. */
    SDL_SetJoystickVirtualAxis(b.joystick, SDL_GAMEPAD_AXIS_LEFTX, -32767);
    CHECK(frame() == (1u << 15));
    SDL_SetJoystickVirtualAxis(b.joystick, SDL_GAMEPAD_AXIS_LEFTX, 0);
    CHECK(frame() == 0);
    /* A is held, then B pressed: B is active, A's hold is not read. Unplugging B leaves no active pad. */
    button(&a, SDL_GAMEPAD_BUTTON_EAST, 1);
    CHECK(frame() == (1u << 5));
    button(&b, SDL_GAMEPAD_BUTTON_WEST, 1);
    CHECK(frame() == (1u << 7)); /* B pressed last */
    SDL_CloseJoystick(b.joystick);
    SDL_DetachVirtualJoystick(b.id);
    CHECK(frame() == 0 && !SDL_GetGamepadFromID(b.id) && SDL_GetGamepadFromID(a.id));
    button(&a, SDL_GAMEPAD_BUTTON_NORTH, 1); /* a press takes over, and its held button is read with it */
    CHECK(frame() == ((1u << 5) | (1u << 4)));
    /* A pad plugged in later is open, and active once pressed. */
    Pad c;
    attach(&c, "multi-pad probe C");
    CHECK(c.joystick && frame() == ((1u << 5) | (1u << 4)) && SDL_GetGamepadFromID(c.id));
    button(&c, SDL_GAMEPAD_BUTTON_START, 1);
    CHECK(frame() == (1u << 11));
    /* The button prompts follow the pad pressed, also the one already active after the keyboard was used. */
    CHECK(prompts_family == PC_PROMPTS_XBOX);
    pc_button_prompts_device(PC_PROMPTS_KEYBOARD, 0); /* what boot_window.c does on a key press */
    button(&c, SDL_GAMEPAD_BUTTON_START, 0);
    CHECK(frame() == 0 && prompts_family == PC_PROMPTS_KEYBOARD);
    button(&c, SDL_GAMEPAD_BUTTON_START, 1);
    CHECK(frame() == (1u << 11) && prompts_family == PC_PROMPTS_XBOX);
    pc_controller_shutdown();
    SDL_CloseJoystick(a.joystick);
    SDL_DetachVirtualJoystick(a.id);
    SDL_CloseJoystick(c.joystick);
    SDL_DetachVirtualJoystick(c.id);
    SDL_Quit();
    puts("PASS: every gamepad open; the last pressed or moved drives the PS1 pad; hotplug in and out");
    return 0;
}

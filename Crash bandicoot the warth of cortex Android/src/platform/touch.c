/* On-screen controls: finger events drive an SDL virtual gamepad, so the game's own input code is unchanged. */
#include <SDL3/SDL.h>

/* x, y: fraction of the window; r: fraction of its height */
static const struct { float x, y, r; int button; } pad_buttons[] = {
    { 0.86f, 0.84f, 0.09f, SDL_GAMEPAD_BUTTON_SOUTH },  { 0.79f, 0.68f, 0.09f, SDL_GAMEPAD_BUTTON_WEST },
    { 0.93f, 0.68f, 0.09f, SDL_GAMEPAD_BUTTON_EAST },   { 0.86f, 0.52f, 0.09f, SDL_GAMEPAD_BUTTON_NORTH },
    { 0.92f, 0.12f, 0.07f, SDL_GAMEPAD_BUTTON_START },  { 0.08f, 0.12f, 0.08f, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER },
    { 0.74f, 0.12f, 0.08f, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER },
};

static SDL_Joystick *pad;
static struct { SDL_FingerID id; int used, button; float x, y; } fingers[10];

static bool touch_event(void *userdata, SDL_Event *e)
{
    (void)userdata;
    Uint32 t = e->type;
    if (t != SDL_EVENT_FINGER_DOWN && t != SDL_EVENT_FINGER_MOTION && t != SDL_EVENT_FINGER_UP &&
        t != SDL_EVENT_FINGER_CANCELED) {
        return true;
    }
    int w = 16, h = 9;
    SDL_Window *win = SDL_GetWindowFromID(e->tfinger.windowID);
    if (win) SDL_GetWindowSize(win, &w, &h);

    int slot = -1, free_slot = -1;
    for (int i = 0; i < 10; i++) {
        if (fingers[i].used && fingers[i].id == e->tfinger.fingerID) slot = i;
        else if (!fingers[i].used && free_slot < 0) free_slot = i;
    }
    if (t == SDL_EVENT_FINGER_DOWN && free_slot >= 0) {
        slot = free_slot;
        fingers[slot].used = 1;
        fingers[slot].id = e->tfinger.fingerID;
        fingers[slot].x = e->tfinger.x;
        fingers[slot].y = e->tfinger.y;
        fingers[slot].button = -2; /* nothing */
        if (e->tfinger.x < 0.45f && e->tfinger.y > 0.3f) fingers[slot].button = -1; /* stick */
        for (int i = 0; i < (int)SDL_arraysize(pad_buttons); i++) {
            float dx = (e->tfinger.x - pad_buttons[i].x) * w, dy = (e->tfinger.y - pad_buttons[i].y) * h;
            if (SDL_sqrtf(dx * dx + dy * dy) <= pad_buttons[i].r * h) {
                fingers[slot].button = pad_buttons[i].button;
                SDL_SetJoystickVirtualButton(pad, pad_buttons[i].button, true);
            }
        }
    }
    if (slot < 0) return true;

    bool up = t == SDL_EVENT_FINGER_UP || t == SDL_EVENT_FINGER_CANCELED;
    if (fingers[slot].button == -1) { /* stick: drag from where the finger landed */
        float reach = 0.15f * h;
        float sx = up ? 0 : SDL_clamp((e->tfinger.x - fingers[slot].x) * w / reach, -1.0f, 1.0f);
        float sy = up ? 0 : SDL_clamp((e->tfinger.y - fingers[slot].y) * h / reach, -1.0f, 1.0f);
        SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_LEFTX, (Sint16)(sx * 32767));
        SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_LEFTY, (Sint16)(sy * 32767));
    } else if (up && fingers[slot].button >= 0) {
        SDL_SetJoystickVirtualButton(pad, fingers[slot].button, false);
    }
    if (up) fingers[slot].used = 0;
    return true;
}

void nw_touch_init(void)
{
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "Touch controls";
    SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    pad = id ? SDL_OpenJoystick(id) : NULL;
    if (!pad) {
        SDL_Log("touch controls: %s", SDL_GetError());
        return;
    }
    /* triggers rest at the bottom of their range */
    SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
    SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
    SDL_AddEventWatch(touch_event, NULL);
}

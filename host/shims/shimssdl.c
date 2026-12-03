#include <stdint.h>

#include "log.h"
#include "shims.h"

#define FN(mach_name, host_fn) {mach_name, (void *)(host_fn)}

static int sdl_logged;

static int sdl_init(uint32_t flags)
{
    if (!sdl_logged) {
        fastfive_log("[shim] SDL_Init(0x%x) -> 0 (joysticks only, through SDL3)\n", flags);
        sdl_logged = 1;
    }
    fastfive_joy_init(flags);
    return 0;
}

static int sdl_init_subsystem(uint32_t flags) { fastfive_joy_init(flags); return 0; }
static void sdl_quit_subsystem(uint32_t flags) { fastfive_joy_quit(flags); }

const host_symbol fastfive_host_symbols_sdl[] = {
    FN("_SDL_Init", sdl_init),
    FN("_SDL_InitSubSystem", sdl_init_subsystem),
    FN("_SDL_QuitSubSystem", sdl_quit_subsystem),
    FN("_SDL_JoystickOpen", fastfive_joy_open),
    FN("_SDL_JoystickOpened", fastfive_joy_opened),
    FN("_SDL_JoystickClose", fastfive_joy_close),

    FN("_SDL_JoystickUpdate", fastfive_joy_update),
    FN("_SDL_JoystickGetAxis", fastfive_joy_axis),
    FN("_SDL_JoystickGetButton", fastfive_joy_button),
    FN("_SDL_JoystickGetHat", fastfive_joy_hat),
    FN("_SDL_JoystickNumAxes", fastfive_joy_num_axes),
    FN("_SDL_JoystickNumButtons", fastfive_joy_num_buttons),
    FN("_SDL_JoystickNumHats", fastfive_joy_num_hats),

    {NULL, NULL},
};

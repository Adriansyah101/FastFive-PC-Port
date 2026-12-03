#include "fastfive.h"
#include "game.h"
#include "log.h"

#ifdef _WIN32
#define PORT_ "Win32"
#define SEP_ "\\"
#define FTELL_ "Answer the game's ftell from a kept file position instead of a Windows call."
#define FSEEK_ "Serve seeks inside the read part of a file from a 64 KB buffer, as the Mac's C library does (needs FAST_FTELL)."
#define MEMMOVE_ "instead of Windows' slow backward copy."
#define ARROW_ "the Windows arrow"
#define LOG_ "1 = write cache\\FastFive.log, and cache\\FastFive.dmp after a crash, for bug reports. They stay on this computer; your Windows user folder, this folder and the game's appear in them as %USERPROFILE%, %EXE% and %APP%. 0 = no log and no crash dump."
#define DPI_ "1 = draw at the screen's real pixels on every monitor, at any Windows display scale; 0 = Windows enlarges the window by the display scale (blurred, and the game sees a smaller screen). Takes effect at the next start."
#else
#define PORT_ "Linux"
#define SEP_ "/"
#define FTELL_ "Windows only: Linux's C library keeps the file position itself, as the Mac's does."
#define FSEEK_ "Windows only: Linux's C library serves a seek inside what it has read itself, as the Mac's does."
#define MEMMOVE_ "with the same code as on Windows."
#define ARROW_ "the system's arrow"
#define LOG_ "1 = write cache/FastFive.log, and cache/FastFive.dmp after a crash, for bug reports. They stay on this computer; your home folder, this folder and the game's appear in them as $HOME, %EXE% and %APP%. 0 = no log and no crash dump."
#define DPI_ "Windows only: on Linux the desktop scales the window itself."
#endif

#define LIVE_ " Also in the game under Options > GamePatch, where a change applies at once."
#define VIDEO_ " Also in the game under Options > Video Menu, where a change applies at once."

static const fastfive_setting settings[] = {
    {"ORIGINAL_MAC_EXPERIENCE", "Preset", "0", "1 = the game as on the Mac: FRAME_RATE, SWAP_INTERVAL, HIGH_FPS_PHYSICS, NO_FAKE_SHIFT, HIDE_ONLINE_MENUS, SPEEDOMETER, MODERN_PAD_CONTROLS, MSAA, ANISOTROPIC_FILTERING, BACKGROUND_THROTTLE, MULTIPLAYER, MULTIPLAYER_CASH, NO_INTRO, SHOW_CURSOR and the pad's intro skip take the Mac's values, whatever this file says. Speed-ups and PC fixes stay on. Also in the game under Options > GamePatch, where a change applies at once (NO_INTRO and SHOW_CURSOR at the next start)."},
    {"SCREEN_WIDTH", "Display", "",  "The window's width before the game sets its resolution (blank = 1280). The game keeps its own resolution and full-screen choice in profile1.sav; Alt+Enter switches between full screen and a window."},
    {"SCREEN_HEIGHT", "Display", "",  "The window's height before the game sets its resolution (blank = 720)."},
    {"DPI_AWARE",     "Display", "1", DPI_},
    {"FRAME_RATE",    "Timing",  "60", "Frames per second, 30 to 240; 0 = the monitor's refresh rate (kept in 30-240). Needs HIGH_FPS_PHYSICS; without it the game stays at 30." VIDEO_},
    {"SWAP_INTERVAL", "Timing",  "",  "Vsync: 1 = each frame waits for the monitor's refresh, 0 = off; blank = 0 while the port paces the frames at FRAME_RATE." VIDEO_},
    {"PRECISE_WAIT",  "Timing",  "1", "1 = the frame pacer sleeps on a high-resolution timer until just before each frame is due; 0 = it spins through the last 1-1.5 ms (more CPU, same frame times). Takes effect at the next start."},
    {"BACKGROUND_THROTTLE", "Timing", "1", "1 = behind another window draw at most BACKGROUND_FPS frames a second, and minimized at most MINIMIZED_FPS without showing them; 0 = the full rate always." LIVE_},
    {"BACKGROUND_FPS", "Timing",  "30", "Frames a second behind another window with BACKGROUND_THROTTLE, 1-60."},
    {"MINIMIZED_FPS", "Timing",  "10", "Frames a second while minimized with BACKGROUND_THROTTLE, 1-60."},
    {"HIGH_FPS_PHYSICS", "Timing", "1", "1 = no 30 frames/s limit: menus and races run at FRAME_RATE, and physics, timers, camera, sound and effects written for 33 ms frames keep the speed they have at 30. 0 = the game's own limit. Measured at 60, 90, 120, 144 and 240 frames/s. The old name FPS_UNLOCK is still read." LIVE_},
    {"GPU_PROFILE",   "Graphics", "auto", "The GPU type for MSAA=auto and ANISOTROPIC_FILTERING=auto: auto = detected at each start (Windows: Direct3D 11's unified-memory report; Linux: the GPU's PCI slot and name), integrated or discrete = that one. The log names the GPU and the profile. The Video Menu shows the GPU's name only."},
    {"MSAA",          "Graphics", "auto", "Anti-aliasing of the race's 3D picture: auto = 2 on an integrated GPU, 4 on a discrete one (GPU_PROFILE); 0 = off (as on the Mac), 2, 4 or 8 (capped at what the GPU supports)." VIDEO_},
    {"ANISOTROPIC_FILTERING", "Graphics", "auto", "Texture filtering: auto = 4 on an integrated GPU, 16 on a discrete one (GPU_PROFILE); 2, 4, 8 or 16 (capped at what the GPU supports) = at least that anisotropic level, with trilinear filtering; 0 = only what the game asks for (as on the Mac)." VIDEO_},
    {"HIDE_ONLINE_MENUS", "Game", "1", "1 = hide More games! and Gameloft LIVE! in the main menu (their servers are gone; both only say there is no connection); 0 = both shown, as on the Mac." LIVE_},
    {"NO_FAKE_SHIFT", "Game",    "1", "1 = no scripted gear-change sound and body jolt in top gear: on a flat road the engine sound follows the real rpm and stays below the rev-limiter sound. The limiter plays with nitro, after more than 0.25 s in the air, and past the flat top speed on downhills steeper than 4 %. 0 = the game's own: a shift sound and jolt every 6-7 s at full speed." LIVE_},
    {"SPEEDOMETER",   "Game",    "1", "Speed and gear at the bottom-right of the screen while driving in a race: 0 = off (as on the Mac), 1 = km/h, 2 = mph. The gear (R, N, 1-6) sits on the drag race's gear disc; in a drag race only the speed is added, as the game shows the gear itself." LIVE_},
    {"MODERN_PAD_CONTROLS", "Input", "1", "1 = a gamepad works in every menu (d-pad or left stick: next button, right stick: pointer, A/Cross: click, B/Circle: back) and races use RT/R2 gas, LT/L2 brake, A/Cross nitro, X/Square gear down, B/Circle gear up, Y/Triangle camera, LB/L1 look back, RB/R1 Rewind, Start pause. 0 = the game's own pad layout (Options > Controls), as on the Mac." LIVE_},
    {"MULTIPLAYER",   "Multiplayer", "1", "1 = LAN Racing on the local network, and Online Racing in rooms of 2-10 players on the LOBBY_URL server (Lobbies page: public rooms, private rooms by code), connected by STUN and UDP hole punching with no port forwarding. It uses the local network, a STUN server, LOBBY_URL and the room's players. 0 = no LAN or Online play and no multiplayer traffic (also under ORIGINAL_MAC_EXPERIENCE)."},
    {FASTFIVE_LOBBY_KEY, "Multiplayer", FASTFIVE_LOBBY_DEFAULT, "The rooms server for Online Racing (a Cloudflare Worker, see cloud/fastfive-rooms in the source). The default is the port's public server. Blank = the default again at the next start."},
    {"MULTIPLAYER_CASH", "Multiplayer", "1", "1 = an Online or LAN race pays in-game money at the finish, by the single-player rule: the race's points plus 10000, 6000 or 4000 for 1st, 2nd or 3rd place (a quarter of that in a drag race). 0 = no money, as on the Mac."},
    {"PLAYER_NAME",   "Multiplayer", "Player", "Your name in the room list and the lobby. Up to 16 letters, digits, spaces, '-', '_'. Also in the game on the Lobbies page: Name (Enter saves, Esc cancels)."},
    {"FAST_FTELL",    "Fixes",   "1", FTELL_},
    {"FAST_FSEEK",    "Fixes",   "1", FSEEK_},
    {"FAST_MEMMOVE",  "Fixes",   "1", "Do the game's overlapping backward memory moves with SSE2, as the Mac's C library does, " MEMMOVE_},
    {"STATIC_VBO",    "Fixes",   "1", "Keep models that never change in GPU buffers instead of sending them on every draw (a model the game changes goes back to the game's own path)."},
    {"FAST_PVRTC",    "Fixes",   "1", "Decode PVRTC textures with the port's decoder on up to 8 threads instead of the game's single-threaded one; the pixels are the same."},
    {"FAST_LOAD",     "Fixes",   "1", "No 60 frames/s limit on the load screens, so loads end sooner; everything else keeps the limit."},
    {"STREAM_VBO",    "Fixes",   "1", "Copy vertices the game draws from its own memory (about 16 draws a frame in a race) into a GPU buffer first. Under NVIDIA's threaded optimization those draws cost about a sixth of the frame rate. The picture is the same."},
    {"FILE_MISS_CACHE", "Fixes", "1", "Remember which files are not in FastFive.app and list each of its folders once, so the game's thousands of searches for missing files skip the disk; the same files are found."},
    {"SHADER_CACHE",  "Fixes",   "1", "Keep compiled shaders in savegame" SEP_ "shadercache.bin and load them at the next start. The file starts over after a driver update; deleting it is safe. The picture is the same. Also in the game under Options > GamePatch, where a change takes effect at the next shader the game builds."},
    {"NO_AUDIO",     "Audio",   "0", "1 = no sound at all."},
    {"AUDIO_FRAMES",  "Audio",   "",  "Frames per audio render call, 32-4096 (blank = 256)."},
    {"NO_INTRO",      "Startup", "0", "1 = skip the intro movie."},
    {"SHOW_CURSOR",   "Input",   "0", "1 = keep " ARROW_ " visible even when the game draws its own cursor."},
    {"LOG",           "Log",     "1", LOG_},
    {"SPIKE_MS",      "Log",     "0", "0 = off; a number of ms = log every frame that takes longer, with what took the time (at most 10 lines a second). For bug reports about stutter."},
#if FASTFIVE_DEV
    {"GL_TRACE",      "Diagnostics", "0", "Per-frame draw counts."},
    {"INPUT_TRACE",   "Diagnostics", "0", "Mouse, key and window-message trace."},
    {"FOPEN_TRACE",   "Diagnostics", "0", "Log every file the game opens."},
    {"VBO_TRACE",     "Diagnostics", "0", "What STATIC_VBO did with the buffers of each place in the game, every 600 frames."},
#endif
};

static const fastfive_preset_value mac_preset[] = {
    {"FAST_FTELL", "1"}, {"FAST_FSEEK", "1"}, {"FAST_MEMMOVE", "1"}, {"STATIC_VBO", "1"}, {"FAST_PVRTC", "1"}, {"FAST_LOAD", "1"},
    {"STREAM_VBO", "1"}, {"PRECISE_WAIT", "1"}, {"FILE_MISS_CACHE", "1"}, {"SHADER_CACHE", "1"},
    {"BACKGROUND_THROTTLE", "0"}, {"MULTIPLAYER", "0"}, {"MULTIPLAYER_CASH", "0"}, {"SPEEDOMETER", "0"}, {"MODERN_PAD_CONTROLS", "0"},
    {"FRAME_MS", NULL}, {"FRAME_RATE", NULL}, {"SWAP_INTERVAL", NULL}, {"NO_INTRO", "0"}, {"SHOW_CURSOR", "0"},
    {"HIGH_FPS_PHYSICS", "0"}, {"NO_FAKE_SHIFT", "0"}, {"HIDE_ONLINE_MENUS", "0"}, {"MSAA", "0"}, {"ANISOTROPIC_FILTERING", "0"},
};

static const fastfive_alias aliases[] = {
    {"FPS_UNLOCK", "HIGH_FPS_PHYSICS"},
};

const fastfive_settings_table fastfive_game_settings = {
    settings, sizeof settings / sizeof *settings,
    "; FastFive " PORT_ " port settings.  An environment variable FASTFIVE_<KEY> overrides a key.\n",
    mac_preset, sizeof mac_preset / sizeof *mac_preset,
    "[config] ORIGINAL_MAC_EXPERIENCE=1: no NO_INTRO, SHOW_CURSOR, FRAME_RATE, SWAP_INTERVAL, HIGH_FPS_PHYSICS, NO_FAKE_SHIFT, HIDE_ONLINE_MENUS, SPEEDOMETER, MODERN_PAD_CONTROLS, MSAA, ANISOTROPIC_FILTERING, BACKGROUND_THROTTLE, MULTIPLAYER, MULTIPLAYER_CASH or pad skip of the intro; "
    "FAST_FTELL, FAST_FSEEK, FAST_MEMMOVE, STATIC_VBO, FAST_PVRTC, FAST_LOAD, STREAM_VBO, PRECISE_WAIT, FILE_MISS_CACHE and SHADER_CACHE on\n",
    aliases, sizeof aliases / sizeof *aliases,
};

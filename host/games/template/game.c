#include "game.h"

static const fastfive_setting settings[] = {
    {"SCREEN_WIDTH",  "Display", "",  "The window's width before the game sets its resolution (blank = 1280)."},
    {"SCREEN_HEIGHT", "Display", "",  "The window's height before the game sets its resolution (blank = 720)."},
    {"FRAME_MS",      "Timing",  "",  "Frame period in ms (blank = 16.667, 60 frames/s; 0 = uncapped)."},
    {"LOG",           "Log",     "1", "1 = write what the host does to the log in the cache folder, and a crash dump next to it after a crash (folders appear as %USERPROFILE%, %EXE% and %APP%); 0 = neither."},
};

static const fastfive_preset_value preset[] = {
    {"FRAME_MS", NULL},
};

const fastfive_settings_table fastfive_game_settings = {
    settings, sizeof settings / sizeof *settings,
    "; Settings.  An environment variable FASTFIVE_<KEY> overrides a key.\n",
    preset, sizeof preset / sizeof *preset,
    "[config] ORIGINAL_MAC_EXPERIENCE=1\n",
    NULL, 0,
};

void fastfive_game_start(int argc, char **argv, const char *exe_dir) { (void)argc; (void)argv; (void)exe_dir; }
void fastfive_game_before_run(void) {}
void fastfive_apply_gamepatch(void) {}
void fastfive_game_between_frames(void) {}
int fastfive_game_pace_free(int early) { (void)early; return 0; }
void fastfive_game_after_present(void) {}
const char *fastfive_game_state_name(void) { return 0; }
void fastfive_game_setting_changed(const char *key) { (void)key; }

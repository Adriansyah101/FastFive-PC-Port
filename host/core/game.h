#ifndef FASTFIVE_GAME_H
#define FASTFIVE_GAME_H

#include <stddef.h>

typedef struct { const char *name, *section, *def, *help; } fastfive_setting;
typedef struct { const char *name, *val; } fastfive_preset_value;
typedef struct { const char *old_name, *name; } fastfive_alias;
typedef struct {
    const fastfive_setting *list;
    size_t n;
    const char *header;
    const fastfive_preset_value *preset;
    size_t npreset;
    const char *preset_log;
    const fastfive_alias *alias;
    size_t nalias;
} fastfive_settings_table;
extern const fastfive_settings_table fastfive_game_settings;

void fastfive_game_start(int argc, char **argv, const char *exe_dir);

void fastfive_game_before_run(void);

void fastfive_apply_gamepatch(void);

void fastfive_game_between_frames(void);

int fastfive_game_pace_free(int early);

void fastfive_game_after_present(void);

const char *fastfive_game_state_name(void);

void fastfive_game_setting_changed(const char *key);

#endif

#ifndef FASTFIVE_FASTFIVE_H
#define FASTFIVE_FASTFIVE_H

#define FASTFIVE_VERSION       "1.0.0"
#define FASTFIVE_REPO          "Adriansyah101/FastFive-PC-Port"

#define FASTFIVE_LOBBY_KEY     "LOBBY_URL"
#define FASTFIVE_LOBBY_DEFAULT "https://fastfive-rooms.adriansyah101.workers.dev"

void fastfive_high_fps_physics_tick(void);
void fastfive_high_fps_physics_reload(void);
int fastfive_high_fps_physics_active(void);
void fastfive_gamepatch_install(void);
void fastfive_update_start(int argc, char **argv, const char *exe_dir);
void fastfive_update_before_run(void);
void fastfive_update_between_frames(const char *state_name, int loading);
void fastfive_vbostatic_install(void);
void fastfive_vbostatic_frame(void);
void fastfive_pvrtc_install(void);
void fastfive_speedometer_install(void);
void fastfive_speedometer_reload(void);
void fastfive_padnav_between_frames(void *state, const char *name);
void fastfive_padnav_install(void);
void fastfive_padnav_reload(void);
void fastfive_padnav_point_at(const void *widget);
void fastfive_padnav_point_at_arrow(const void *arrow, int is_left);

#endif

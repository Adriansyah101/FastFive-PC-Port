#pragma once

enum { FASTFIVE_GPU_UNKNOWN, FASTFIVE_GPU_INTEGRATED, FASTFIVE_GPU_DISCRETE };

int fastfive_gpu_profile(const char *vendor, const char *renderer);
const char *fastfive_gpu_profile_name(int kind);
const char *fastfive_gpu_name(void);

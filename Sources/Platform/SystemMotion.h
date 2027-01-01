#pragma once
#include <SDL3/SDL.h>

// 系统是否要求减少动画：macOS 的“减弱动态效果”，Windows 的“动画效果”已关闭。Linux 没有统一的设置，总是 false。
// 每次都读取现在的设置。用 SDL_SetHint("ORIELUI_REDUCE_MOTION", "1") 或同名的环境变量代替系统的设置。
bool system_prefers_reduced_motion(void);

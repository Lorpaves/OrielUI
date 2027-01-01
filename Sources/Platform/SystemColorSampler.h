#pragma once
#include <SDL3/SDL.h>

// 从屏幕上的任何地方取一种颜色，与 NSColorSampler 相同。macOS 使用系统的放大镜，Windows 取点击处的颜色，Linux 不支持。
bool system_color_sampler_is_available(void);
// 点击之后在主线程中调用一次 done，按 Esc 取消时 color 为 NULL。正在使用，或者不支持时返回 false，不会调用 done。
bool system_color_sampler_show(void (*done)(void *context, const SDL_Color *color), void *context);

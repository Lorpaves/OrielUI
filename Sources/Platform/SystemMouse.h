#pragma once
#include <SDL3/SDL.h>

// 窗口没有激活时在 location 处点击，是否也交给视图。location 以窗口的左上角为原点，逻辑单位。
typedef bool (SDLCALL *SystemFirstMouseHandler)(SDL_Window *window, SDL_FPoint location);

// 窗口没有激活时的第一次点击，可以重复调用。应用自己设置了 SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH 时以它为准。
// macOS 由 handler 决定，返回 false 时只激活窗口。Linux 和 Windows 按系统的习惯总是同时交给视图，不调用 handler。
void system_mouse_attach(SDL_Window *window, SystemFirstMouseHandler handler);
// 松开后多久没有再次按下就不算双击，纳秒，与 NSEvent 的 doubleClickInterval 相同。
Uint64 system_mouse_get_double_click_interval(void);

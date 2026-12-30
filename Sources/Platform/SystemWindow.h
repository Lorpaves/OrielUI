#pragma once
#import <AppKit/AppKit.h>
#include <SDL3/SDL.h>

// 只供 Platform 中的 .m 使用。

// 读取系统事件时，由系统的窗口找到 SDL 的窗口，不是 SDL 创建的返回 0。
SDL_WindowID system_window_get_id(NSWindow *window);
// 事件在窗口中的位置，左上角为原点。
SDL_FPoint system_window_get_location(NSEvent *event);
// 菜单和拖动自己取走按键，SDL 不知道这期间按下或松开了哪些修饰键，结束之后调用。
void system_window_sync_modifiers(void);

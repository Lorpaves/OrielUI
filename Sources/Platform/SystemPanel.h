#pragma once
#include <SDL3/SDL.h>

// 放到同一层的最前面，不改变接收键盘的窗口，与 orderFront: 相同。window 已经用 SDL_ShowWindow 显示。
// macOS 上 SDL 显示不激活的窗口时，会放在键盘窗口的后面，没有键盘窗口时则不显示。Wayland 由系统决定。
void system_panel_order_front(SDL_Window *window);
// 创建工具面板之后调用，去掉最小化的按钮，与 NSPanel 的工具面板相同。其他系统本来就没有。
void system_panel_attach(SDL_Window *window);
// 点击 location 处时，是否需要键盘，如输入框。location 以窗口的左上角为原点，逻辑单位。
typedef bool (*SystemPanelNeedsKeyHandler)(SDL_Window *window, SDL_FPoint location);
// 点击时只有 handler 返回 true 才接收键盘，与 NSPanel 的 becomesKeyOnlyIfNeeded 相同，NULL 为恢复。只有 macOS 支持，其他系统点击之后总是接收。
void system_panel_set_needs_key_handler(SDL_Window *window, SystemPanelNeedsKeyHandler handler);
// 应用是否正在使用，与 NSApplication 的 isActive 相同。
bool system_panel_application_is_active(void);

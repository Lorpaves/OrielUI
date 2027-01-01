#pragma once
#include <SDL3/SDL.h>

// 附在 parent 上面的表单，与 NSWindow 的 beginSheet: 相同，从窗口的上方出现，带有系统的动画，等动画结束才返回。只有 macOS 有。
// 返回 false 时没有显示，由调用者当作普通的模态窗口。sheet 还没有用 SDL_ShowWindow 显示过。
bool system_sheet_begin(SDL_Window *parent, SDL_Window *sheet);
// 收起表单并隐藏窗口，等动画结束才返回。不是用 system_sheet_begin 显示的返回 false。
bool system_sheet_end(SDL_Window *sheet);
// 上面是否有表单，包括系统的提示框和文件面板。
bool system_sheet_is_attached(SDL_Window *parent);
// parent 即将关闭，收起上面全部由系统显示的表单，它们的回调得到“取消”。
void system_sheet_cancel(SDL_Window *parent);

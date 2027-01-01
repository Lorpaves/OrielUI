#pragma once
#include <SDL3/SDL.h>

// 把内容延伸到标题栏下面，让自己画的工具栏与标题栏合为一体，与 NSWindow 的 unified 样式相同。只有 macOS 支持。

// location 处是否为工具栏的空白，以窗口内容的左上角为原点，逻辑单位。在空白处按下时拖动窗口，双击时缩放或最小化，由系统设置决定。
typedef bool (*SystemToolbarBlankHandler)(SDL_Window *window, SDL_FPoint location);
// 标题由工具栏自己画。内容的大小不变，原来标题栏的部分让出来，所以窗口变矮。已经设置过时只检查有没有被改掉，可以反复调用。不支持时返回 false。
bool system_toolbar_attach(SDL_Window *window, SystemToolbarBlankHandler handler);
void system_toolbar_detach(SDL_Window *window);
float system_toolbar_get_leading_inset(SDL_Window *window); // 左上角的三个按钮占多宽，全屏时为 0

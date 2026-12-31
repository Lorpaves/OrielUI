#pragma once
#include <SDL3/SDL.h>

// 弹出的小窗口的圆角和阴影，由系统裁剪和绘制：SDL 的 GPU 接口不能创建透明的窗口，自己画不出圆角外面的部分。
// 显示之前调用，dark 为内容是否为深色。返回实际的圆角，可能与 radius 不同。返回 0 时窗口仍然是直角，需要自己画边框。
// macOS 与 radius 相同；Windows 11 总是 8，更早的没有；Linux 没有。
float system_popup_set_corner_radius(SDL_Window *window, float radius, bool dark);

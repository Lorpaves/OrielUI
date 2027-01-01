#pragma once
#include <SDL3/SDL.h>

// 弹出的小窗口的圆角和阴影，由系统裁剪和绘制：SDL 的 GPU 接口不能创建透明的窗口，自己画不出圆角外面的部分。
// 显示之前调用，dark 为内容是否为深色。返回实际的圆角，可能与 radius 不同。返回 0 时窗口仍然是直角，需要自己画边框。
// macOS 与 radius 相同；Windows 11 总是 8，更早的没有；Linux 没有。
float system_popup_set_corner_radius(SDL_Window *window, float radius, bool dark);

// 任意形状的小窗口，如带箭头的弹出框，阴影按这个形状。坐标为逻辑单位，从窗口的左上角开始，y 轴向下。
// 窗口的大小改变之后需要再次调用。只有 macOS 支持，其他系统返回 false。
typedef struct SystemPathElement {
	enum { SYSTEM_PATH_MOVE, SYSTEM_PATH_LINE, SYSTEM_PATH_CURVE } verb;
	SDL_FPoint points[3]; // 曲线依次为两个控制点和终点，其他只有第一个
} SystemPathElement;

bool system_popup_supports_shape(void);
bool system_popup_set_shape(SDL_Window *window, const SystemPathElement *elements, int count, bool dark);
// 以 center 为中心缩放小窗口的内容、形状和阴影，不改变窗口的大小，超出窗口的部分看不见。1 为恢复原样。
// 与上面相同，只有 macOS 支持，其他系统什么也不做。
void system_popup_set_scale(SDL_Window *window, float scale, SDL_FPoint center);
// 之后的点击交给下面的窗口，用于正在关闭的小窗口。只有 macOS 支持。
void system_popup_ignore_mouse(SDL_Window *window);
// SDL 只把按键转给小窗口，它还不是系统的键盘窗口，这时有的输入法不能使用。只用于 macOS，应用没有激活时什么也不做。
void system_popup_make_key(SDL_Window *window);

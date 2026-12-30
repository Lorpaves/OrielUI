// SDL 的 GPU 接口不能创建透明的窗口，Linux 和 Windows 总是使用不透明的颜色。
#include "SystemBackdrop.h"

bool system_backdrop_is_available(SDL_Window *window) {
	(void)window;
	return false;
}

void system_backdrop_update(SDL_Window *window, const SystemBackdrop *backdrops, int count) {
	(void)window;
	(void)backdrops;
	(void)count;
}

#pragma once
#include <SDL3/SDL.h>

// 系统设置“外观”中液态玻璃的滑块，0 最透明，1 接近毛玻璃。没有这个设置的系统总是 0。
// 用户修改后立即生效，并发送 SDL_EVENT_SYSTEM_THEME_CHANGED，让休眠的主循环重新绘制。需要在主线程调用。
float system_glass_get_tint_amount(void);

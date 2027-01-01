#pragma once
#include <SDL3/SDL.h>

// 没有打开窗口时点击程序坞中的图标，或者再次打开正在运行的应用。只有 macOS 有，其他系统会启动另一个进程。
// 在 SDL_PumpEvents 中调用 handler，可以重复设置，NULL 表示由系统处理。
void system_application_set_reopen_handler(void (*handler)(void));
// 系统的提示音，如没有找到时，与 NSBeep 相同。Linux 上没有声音，使用虚拟的视频驱动时也没有。
void system_application_beep(void);

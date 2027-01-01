#pragma once
#include <SDL3/SDL.h>

// 系统的提示框。macOS 为 NSAlert，Windows 为任务对话框，Linux 没有，由 Controls/Alert 自己画。
typedef enum SystemAlertStyle {
	SYSTEM_ALERT_WARNING,
	SYSTEM_ALERT_INFORMATIONAL,
	SYSTEM_ALERT_CRITICAL
} SystemAlertStyle;

typedef struct SystemAlertButton {
	const char *title;
	bool is_cancel, is_destructive;
} SystemAlertButton;

typedef struct SystemAlert {
	const char *title, *message; // message 没有时为 NULL
	const SystemAlertButton *buttons; // 第一个为默认按钮
	int button_count;
	const char *suppression; // 复选框的标题，NULL 为没有，空字符串为系统的“不再询问”
	SystemAlertStyle style;
	void (*tick)(void);      // 提示框自己处理事件时，每次屏幕刷新大约调用一次，需要在这里更新和绘制
	void (*completion)(void *context, int button, bool suppressed); // 正在处理系统的事件，不能在这里执行应用的代码。没有按按钮时 button 为 -1
	void *context;           // 也用来区分不同的提示框
} SystemAlert;

// 显示在 parent 上面，parent 为 NULL 时为单独的窗口。字符串只在调用期间使用。返回之前 completion 可能已经调用。
// 没有系统的提示框时返回 false，不调用 completion。
bool system_alert_show(SDL_Window *parent, const SystemAlert *alert);
void system_alert_close(const void *context); // 由应用关闭，completion 得到 -1

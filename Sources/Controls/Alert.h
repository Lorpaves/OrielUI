#pragma once
#include "View/Window.h"

// 提示框，用法与 NSAlert 相同。macOS 和 Windows 使用系统的，Linux 上自己画。
//
//	static void SDLCALL remove_item(Alert *alert, int button, void *context) { if (button == 0) ...; }
//
//	Alert *alert = alert_create("确定要删除“会议记录”吗？", "此操作无法撤销。");
//	alert_add_button(alert, "删除", ALERT_BUTTON_DESTRUCTIVE);
//	alert_add_button(alert, "取消", ALERT_BUTTON_CANCEL);
//	alert_show(alert, window, remove_item, item, NULL);
//	alert_release(alert); // 显示时自己会多持有一份
//
// 里面需要自己的控件时，用 window_begin_sheet。
typedef struct Alert Alert;

// 与 NSAlert.Style 相同。
typedef enum AlertStyle {
	ALERT_STYLE_WARNING,       // 默认
	ALERT_STYLE_INFORMATIONAL,
	ALERT_STYLE_CRITICAL       // 有严重的后果，图标上有警告的标志
} AlertStyle;

typedef enum AlertButtonRole {
	ALERT_BUTTON_NORMAL,
	ALERT_BUTTON_CANCEL,     // 按 Esc 等于点它
	ALERT_BUTTON_DESTRUCTIVE // 会造成损失，按回车不会执行，与 hasDestructiveAction 相同
} AlertButtonRole;

enum { ALERT_CLOSED = -1 }; // 没有按按钮就关闭了，如下面的窗口被关闭

Alert *alert_create(const char *title, const char *message); // 复制字符串，message 可以为 NULL
Alert *alert_retain(Alert *alert);
void alert_release(Alert *alert);
// 以下在显示之前修改。
void alert_set_style(Alert *alert, AlertStyle style);
// 第一个按钮为默认按钮，按回车等于点它。返回编号，从 0 开始，失败时为 -1。没有添加时有一个“好”。
// 位置由系统决定：两个按钮时第一个在右边，更多时从上往下排列，“取消”在最下面。
int alert_add_button(Alert *alert, const char *title, AlertButtonRole role);
// 在按钮上面显示一个复选框，与 showsSuppressionButton 相同。title 为 NULL 时为“不再询问”。
void alert_set_shows_suppression(Alert *alert, const char *title);
bool alert_is_suppressed(const Alert *alert); // 是否选中，关闭之后读取

// 回到主循环之后显示在 window 上面，window 为 NULL 时为单独的窗口，关闭之前整个应用不响应其他操作。window 上已经有表单时，附在表单上。
// 关闭之后，在主循环中调用一次 completion，button 为按下的编号或者 ALERT_CLOSED，再调用 destroy_context。
// 里面可以再次显示，也可以打开别的。正在显示时再次调用返回 false，不使用 context。
bool alert_show(Alert *alert, Window *window, void (SDLCALL *completion)(Alert *alert, int button, void *context), void *context, void (SDLCALL *destroy_context)(void *context));
void alert_close(Alert *alert); // 由应用关闭，completion 得到 ALERT_CLOSED
bool alert_is_shown(const Alert *alert);

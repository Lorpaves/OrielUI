#pragma once
#include <SDL3/SDL.h>

// 剪贴板中的富文本，补充 SDL 做不到的部分：macOS 上程序退出之后仍然可以粘贴，Windows 上使用系统规定的格式。
// 都以 0 结尾，没有的为 NULL。测试使用虚拟的视频驱动时只在程序内部有效，不会改变系统剪贴板。
typedef struct SystemClipboardContent {
	const char *text, *html, *rtf;
} SystemClipboardContent;

bool system_clipboard_set(const SystemClipboardContent *content);
bool system_clipboard_has_rich_text(void);
// 用 SDL_free 释放，没有时返回 NULL。
char *system_clipboard_copy_html(size_t *length);
char *system_clipboard_copy_rtf(size_t *length);

// 正在查找的文字，所有输入框共用。macOS 上与其他应用共用，与 NSPasteboardNameFind 相同，在一个应用中按 Command-E，可以在另一个中按 Command-G。
void system_clipboard_set_find_string(const char *text);
const char *system_clipboard_get_find_string(void); // 没有时为空，下次调用之前有效

// 由各平台实现，不支持时返回 false 或 NULL，改用 SDL。
bool system_clipboard_write_find_string(const char *text);
char *system_clipboard_read_find_string(void);
bool system_clipboard_write(const SystemClipboardContent *content);
char *system_clipboard_read(bool rtf, size_t *length, bool *supported);

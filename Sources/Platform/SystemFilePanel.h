#pragma once
#include <SDL3/SDL.h>

// 系统的打开和保存文件的窗口。macOS 为 NSOpenPanel 和 NSSavePanel，Windows 和 Linux 由 SDL 打开。
typedef struct SystemFileType {
	const char *name;       // 如“图片”
	const char *extensions; // 用分号隔开，如 "png;jpg"，"*" 为全部
} SystemFileType;

typedef struct SystemFilePanel {
	bool saves, chooses_directories, chooses_files, allows_multiple;
	bool shows_hidden_files, creates_directories; // 只有 macOS 支持
	const char *title, *prompt;      // prompt 为确定按钮的标题。没有时为 NULL，以下都一样
	const char *message;             // 显示在上面的说明，只有 macOS 支持
	const char *directory, *file_name;
	const SystemFileType *types;
	int type_count;
	void (*tick)(void);              // 与 SystemAlert 相同
	// 取消时 count 为 0，打不开时为 -1，原因见 SDL_GetError。可能在其他线程，不能在这里执行应用的代码。paths 只在调用期间有效。
	void (*completion)(void *context, const char *const *paths, int count);
	void *context;                   // 也用来区分不同的窗口
} SystemFilePanel;

// 显示在 parent 上面，parent 为 NULL 时为单独的窗口。总会调用一次 completion，返回之前可能已经调用。
// panel 和其中的内容在 completion 调用之前需要一直有效。
void system_file_panel_show(SDL_Window *parent, const SystemFilePanel *panel);
void system_file_panel_close(const void *context); // 由应用关闭，只有 macOS 支持

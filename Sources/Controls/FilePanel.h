#pragma once
#include "View/Window.h"

// 选择文件的窗口，用法与 NSOpenPanel 和 NSSavePanel 相同，三个平台都使用系统的。
//
//	static void SDLCALL open_images(FilePanel *panel, const char *const *paths, int count, void *context) { for (int i = 0; i < count; i++) ...; }
//
//	FilePanel *panel = file_panel_create(FILE_PANEL_OPEN);
//	file_panel_add_type(panel, "图片", "png;jpg;heic");
//	panel->allows_multiple_selection = true;
//	file_panel_show(panel, window, open_images, NULL, NULL);
//	file_panel_release(panel); // 显示时自己会多持有一份
typedef struct FilePanel FilePanel;

typedef enum FilePanelType {
	FILE_PANEL_OPEN, // 选择已经有的文件或者文件夹
	FILE_PANEL_SAVE  // 选择保存到哪里，已经有同名的文件时，由系统询问是否替换
} FilePanelType;

struct FilePanel {
	FilePanelType type; // 只读
	// 以下在显示之前修改，只用于 FILE_PANEL_OPEN。
	bool can_choose_files;       // 默认开启
	bool can_choose_directories; // 默认关闭。Windows 和 Linux 不能同时选择文件和文件夹，都开启时只能选择文件
	bool allows_multiple_selection; // 默认关闭
	// 以下只有 macOS 支持。
	bool can_create_directories; // 默认开启
	bool shows_hidden_files;     // 默认关闭

	// 以下由 FilePanel 管理。
	char *title, *message, *prompt, *directory, *file_name;
	struct FilePanelRequest *request; // 正在显示时才有
	struct SystemFileType *types;
	int type_count;
	int references;
};

FilePanel *file_panel_create(FilePanelType type);
FilePanel *file_panel_retain(FilePanel *panel);
void file_panel_release(FilePanel *panel);

// 以下都会复制字符串，NULL 为系统默认的。
void file_panel_set_title(FilePanel *panel, const char *title);         // 附在窗口上时 macOS 不显示标题
void file_panel_set_message(FilePanel *panel, const char *message);     // 显示在上面的说明，只有 macOS 支持
void file_panel_set_prompt(FilePanel *panel, const char *prompt);       // 确定按钮的标题，如“导入”
void file_panel_set_directory(FilePanel *panel, const char *directory); // 一开始显示的文件夹，默认为上次的
void file_panel_set_file_name(FilePanel *panel, const char *file_name); // 保存时默认的文件名，包括扩展名
// 可以选择哪些文件，用分号隔开扩展名，"*" 为全部。没有添加时不限制。保存时添加几种，用户可以选择保存为哪一种，由路径的扩展名得知。
bool file_panel_add_type(FilePanel *panel, const char *name, const char *extensions);

// 显示在 window 上面，window 为 NULL 时为单独的窗口。window 上已经有表单时，附在表单上。
// 关闭之后，在主循环中调用一次 completion，再调用 destroy_context。取消时 count 为 0，打不开时为 -1，原因见 SDL_GetError。paths 只在调用期间有效。
// 正在显示时再次调用返回 false，不使用 context。
bool file_panel_show(FilePanel *panel, Window *window, void (SDLCALL *completion)(FilePanel *panel, const char *const *paths, int count, void *context), void *context, void (SDLCALL *destroy_context)(void *context));
void file_panel_close(FilePanel *panel); // 由应用关闭，等于取消，只有 macOS 支持
static inline bool file_panel_is_shown(const FilePanel *panel) { return panel && panel->request; }

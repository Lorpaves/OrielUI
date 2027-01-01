#pragma once
#include "View/View.h"

typedef struct PathControl PathControl;

// 路径栏，用法与 NSPathControl 相同，显示一层层的位置，点击其中一层可以跳过去。尺寸与 macOS 27 一致，三个平台都一样。
//
//	PathControl *path = path_control_create();
//	path_control_set_path(path, "/Users/me/Documents");
//	path->on_select = open_folder; // 里面用 path_control_copy_path(path, index) 得到到这一层为止的路径
//
// 不是文件时用 path_control_add_item 一层层添加。放不下时，中间的几层先缩短名称，直到只剩图标，最后一层最后才缩短。
struct PathControl {
	View base;
	int item_count;    // 只读
	bool enabled;      // 默认开启
	void (SDLCALL *on_select)(PathControl *control, int index); // 点击第 index 层，里面可以增删，也可以释放控件自己
	void (SDLCALL *on_double_click)(PathControl *control, int index);

	// 以下由 PathControl 管理。
	struct PathItem *items;
	bool has_root; // 路径以 / 开头
	int pressed;   // 按住的一层，没有时为 -1
};

PathControl *path_control_create(void);
static inline View *path_control_as_view(PathControl *control) { return control ? &control->base : NULL; }
// 按 / 分开（Windows 上还有反斜杠），代替原来的全部。没有图标，用 path_control_set_image 添加。
bool path_control_set_path(PathControl *control, const char *path);
char *path_control_copy_path(const PathControl *control, int index); // 从第一层到 index，用 SDL_free 释放
// 添加到最后，复制 title。image 为 16×16 的图标，可以是 Shape 或 Image，由控件持有，可以为 NULL。
bool path_control_add_item(PathControl *control, const char *title, View *image);
void path_control_set_image(PathControl *control, int index, View *image);
const char *path_control_get_title(const PathControl *control, int index); // 超出范围时为 NULL
void path_control_remove_all_items(PathControl *control);

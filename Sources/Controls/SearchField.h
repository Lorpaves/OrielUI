#pragma once
#include "Menu.h"
#include "TextField.h"

typedef struct SearchField SearchField;

// 搜索框，用法与 NSSearchField 相同，外观和操作与 macOS 27 一致，三个平台都一样。内容和提示使用其中的 field。
//
//	static void SDLCALL search_files(SearchField *search) { filter_files(search->field.text); } // 为空时显示全部
//
//	SearchField *search = search_field_create();
//	search->on_search = search_files;
//	view_add_subview(toolbar, search_field_as_view(search));
//	view_release(search_field_as_view(search));
//
// 停止输入后自动搜索：1 个字等 0.5 秒，每多一个字少 0.1 秒，最短 0.2 秒。按回车、清空或者不再输入时立即搜索。
// 有内容时右边显示清除按钮，点它或者按 Esc 清空。
struct SearchField {
	union {
		View base;
		TextField field; // 内容改变时仍然可以使用 on_change。大小用 search_field_set_control_size 修改
	};
	// 应该搜索 field.text，为空表示已经清空。里面可以增删视图，也可以释放搜索框自己。
	void (SDLCALL *on_search)(SearchField *search);
	bool sends_whole_search_string;       // 只在按回车和清空时搜索，默认关闭
	bool sends_search_string_immediately; // 每次输入都立即搜索，默认关闭

	// 最近的搜索，用 search_field_set_shows_recents 打开后，点放大镜弹出菜单。按回车时记下来，最新的在最前面。
	// 需要下次打开应用时还在的，由应用保存 recents，再用 search_field_set_recents 恢复。
	// 弹出菜单之前调用，可以在最近的搜索上面加上自己的选项，与 searchMenuTemplate 相同。
	void (SDLCALL *menu_needs_update)(SearchField *search, Menu *menu);
	int maximum_recents; // 默认 10，最多 254
	char **recents;      // 只读
	int recent_count;    // 只读

	// 以下由 SearchField 管理。
	Menu *recents_menu;  // 没有打开时为 NULL
	bool waiting;        // 停止输入之后，等待搜索
	Uint64 search_time;  // 到这时搜索，0 表示刚刚改变
	int pressed_part;    // 从放大镜或清除按钮上按下，还没有松开
	bool inside;         // 指针仍在它上面
	struct PathCache *lens_cache, *clear_cache;
};

SearchField *search_field_create(void);
static inline View *search_field_as_view(SearchField *control) { return control ? &control->base : NULL; }
bool search_field_init(SearchField *search);
void search_field_deinit(SearchField *search);
void search_field_set_control_size(SearchField *search, ControlSize size);
void search_field_set_shows_recents(SearchField *search, bool shows);
// 换成 recents，会复制一份，超过 maximum_recents 的不要。为空时全部清除。
void search_field_set_recents(SearchField *search, const char *const *recents, int count);

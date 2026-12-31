#pragma once
#include "Label.h"
#include "View/View.h"

// 分组框，把一组相关的内容框在一起，标题在上面，用法与 NSBox 相同，外观与 macOS 27 一致，三个平台都一样。
//
//	Box *box = box_create("通知");
//	view_add_subview(box_get_content_view(box), button_as_view(sound));
//	view_add_subview(form, box_as_view(box));
//	view_release(box_as_view(box));
//
// 大小默认跟随内容，用 view_set_sizing_rules 让它占满可用的宽度或高度，内容会一起变大。
// 分隔线用 box_create_separator，与 boxType 为 separator 时相同：竖着排列的容器中是横线，横着排列的容器中是竖线。
typedef struct Box {
	View base;
	Label title;
	View *content;        // 只读，用 box_set_content_view 更换
	Size content_margins; // 内容到边框的距离，与 contentViewMargins 相同，默认为 5，用 box_set_content_margins 修改
	bool is_separator;
} Box;

Box *box_create(const char *title); // title 可以为 NULL，会复制一份
Box *box_create_separator(void);
static inline View *box_as_view(Box *box) { return box ? &box->base : NULL; }
bool box_init(Box *box, const char *title);
void box_init_separator(Box *box);

bool box_set_title(Box *box, const char *title); // NULL 或者空字符串时没有标题
const char *box_get_title(const Box *box);       // 返回借用的标题
// 返回借用的内容视图，把内容添加到里面。默认竖着排列，间隔 8。分隔线没有，返回 NULL。
View *box_get_content_view(const Box *box);
void box_set_content_view(Box *box, View *content); // 持有新内容并释放旧内容
void box_set_content_margins(Box *box, float horizontal, float vertical);

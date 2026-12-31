#pragma once
#include "Label.h"
#include "View/View.h"

typedef struct Disclosure Disclosure;

// 折叠，点箭头展开或收起下面的内容，如“更多选项”。箭头与 NSButton 的 bezelStyle 为 disclosure 时相同，排列与 SwiftUI 的 DisclosureGroup 相同，三个平台都一样。
//
//	Disclosure *more = disclosure_create("更多选项");
//	view_add_subview(disclosure_get_content_view(more), button_as_view(wrap));
//	view_add_subview(form, disclosure_as_view(more));
//	view_release(disclosure_as_view(more));
//
// 鼠标只有点在箭头上才有反应，与系统相同；手指点标题也可以。为第一响应者时，按空格切换。默认只在系统打开“键盘导航”后才能用 Tab 切换到。
struct Disclosure {
	View base;
	View header; // 箭头和标题所在的一行
	Label label;
	View *content;  // 只读，收起时不在视图树中，由 Disclosure 持有
	bool expanded;  // 只读，用 disclosure_set_expanded 修改
	bool enabled;   // 用 disclosure_set_enabled 修改，默认开启。关闭后箭头变淡，不再响应点击和按键
	bool animates;  // 用户点击时带动画，默认关闭，与系统相同
	void (SDLCALL *on_change)(Disclosure *disclosure); // 用户展开或收起之后调用。里面可以增删视图，也可以释放自己

	// 以下由 Disclosure 管理。
	bool tracking, pressed; // 从箭头上按下还没有松开，以及指针仍在它上面
	struct PathCache *arrow_caches[2];
};

Disclosure *disclosure_create(const char *title); // title 可以为 NULL，会复制一份
static inline View *disclosure_as_view(Disclosure *disclosure) { return disclosure ? &disclosure->base : NULL; }
bool disclosure_init(Disclosure *disclosure, const char *title);
void disclosure_deinit(Disclosure *disclosure);

bool disclosure_set_title(Disclosure *disclosure, const char *title);
const char *disclosure_get_title(const Disclosure *disclosure); // 返回借用的标题
// 返回借用的内容视图，把内容添加到里面，收起时也可以。默认竖着排列，间隔 8，左边与标题对齐。
View *disclosure_get_content_view(const Disclosure *disclosure);
// 立即展开或收起，不调用 on_change。放在 animation_begin 和 animation_end 之间时带动画。
void disclosure_set_expanded(Disclosure *disclosure, bool expanded);
void disclosure_set_enabled(Disclosure *disclosure, bool enabled);

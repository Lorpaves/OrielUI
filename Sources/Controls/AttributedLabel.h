#pragma once
#include "Text/AttributedText.h"
#include "Text/Font.h"
#include "Text/TextLayout.h"
#include "View/View.h"

// 显示富文本，可以点击其中的链接和附件。没有指定样式的部分使用这里的字体和颜色。
// 只有一种样式的文字用 Label。
//
//	AttributedText *text = attributed_text_create_markdown("**粗体** 和 [链接](https://…)");
//	View *view = attributed_label_as_view(attributed_label_create(text));
//	view_add_subview(root, view);
//	view_release(view);
typedef struct AttributedLabel {
	View base;
	AttributedText *text; // 借用，修改后重新 view_layout 和 view_draw。其中的视图附件会成为子视图
	TTF_Font *font;       // 用 attributed_label_set_font 设置
	SDL_Color text_color;
	SDL_Color link_color; // 没有指定颜色的链接，默认与系统相同
	int max_lines;        // 0 表示不限制，超出时最后一行以省略号结尾
	float line_spacing;

	// 点击链接时调用。没有设置时，用浏览器等默认程序打开。
	void (SDLCALL *on_link)(AttributedLabel *label, const char *link);
	void *userdata; // 供 on_link 使用

	float shown_size, shown_weight; // 动画途中显示的字号和粗细，由动画填写
	TextLayout *layout;    // 测量结果的缓存
	const TextLine *lines; // 由 layout 持有
	int line_nums;
	float text_height;
	struct AttachmentPlacement *placements; // 已经成为子视图的附件，顺序与文字相同
	int placement_count;
	Size placed_size;      // 确定附件的位置时，文字区域的大小
	struct ClickArea *areas; // 最近一次绘制时，每个可以点击的链接和附件的位置
	int area_count, area_capacity;
	size_t pressed;          // 按下的是哪一个，0 表示没有
} AttributedLabel;

AttributedLabel *attributed_label_create(AttributedText *text);
static inline View *attributed_label_as_view(AttributedLabel *control) { return control ? &control->base : NULL; }
void attributed_label_init(AttributedLabel *label, AttributedText *text);
// 默认为 16pt 常规体，修改后需要重新 view_layout。
bool attributed_label_set_font(AttributedLabel *label, float size, FontWeight weight);
// 释放分行数据，不释放 text 和 AttributedLabel 本身。
void attributed_label_deinit(AttributedLabel *label);

// 放不下全部文字时返回 true，附件也被裁剪。
bool attributed_label_clips_attachments(const AttributedLabel *label);

#pragma once
#include "Text/TextLayout.h"
#include "View.h"

// 绘制已经分行的文字，由 Label 和 AttributedLabel 使用。
typedef struct TextBlock {
	const char *text;
	const AttributedText *attributed; // 不是富文本时为 NULL
	TextLayout *layout;
	const TextLine *lines; // 由 layout 持有
	int line_count;
	float height;          // 全部行的高度
	TTF_Font *font;        // 没有指定字体的部分使用
	SDL_Color color, link_color;
	const Gradient *gradient;  // 代替 color，相对于 view 的大小。没有时为 NULL
	SDL_FRect gradient_area;   // 由 TextDraw.c 填写
	float shown_size, shown_weight; // 动画途中显示的字号和粗细，由动画填写
	// 每画完一段调用一次，rect 相对于视图的左上角。可以为 NULL。
	void (*on_run)(void *context, const TextRun *run, SDL_FRect rect);
	// offset 处的字单独使用的颜色，没有时返回 false。offset 为在 layout 的文字中的位置。可以为 NULL。
	bool (*get_color)(void *context, size_t offset, SDL_Color *color);
	// 修改链接的样子，只有颜色、背景和线有效。可以为 NULL。
	void (*style_link)(void *context, size_t offset, TextStyle *style);
	void *context;
	bool limits_range;       // 只画 shown_range 中的字，其他的留空，用于拖动文字的预览图
	StringRange shown_range; // 在 layout 的文字中的位置
} TextBlock;

// 动画改变字号的途中，文字缩放的比例。
float text_block_get_scale(const TextBlock *block, const View *view);
// 画在 view 的内边距以内，按 view 的 alignment 对齐。
bool text_block_draw(const TextBlock *block, const View *view, ViewDrawContext *ctx);

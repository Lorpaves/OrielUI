#pragma once
#include "Text/Font.h"
#include "Text/TextLayout.h"
#include "View/View.h"
#include <SDL3_ttf/SDL_ttf.h>

// 显示一种样式的文字。需要多种样式、链接，或在文字中间插入视图时，使用 AttributedLabel。
typedef struct Label {
	View base;

	TTF_Font *font; // 一般用 label_set_font 设置。也可以借用自己打开的字体，但不会自动带上中文和 emoji
	SDL_Color text_color;
	// 渐变，设置后代替 text_color，彩色的 emoji 不受影响。借用，需要复制时用 label_set_text_gradient 设置。start 和 end 相对于视图的大小。
	const Gradient *text_gradient;
	float shown_size, shown_weight; // 动画途中显示的字号和粗细，由动画填写

	int max_lines; // set zero to multiline. 超出时最后一行以省略号结尾
	TextLayout *layout; // 测量结果的缓存
	const TextLine *lines; // 由 layout 持有
	int line_nums;
	float line_spacing;
	float text_height;
	char *storage; // 内部文字，只通过 label_get_text 和 label_set_text 访问
} Label;

// 初始化和后续赋值都会复制 UTF-8 字符串，可以为 NULL。
Label *label_create(const char *text);
bool label_init(Label *label, const char *text);
static inline View *label_as_view(Label *label) { return label ? &label->base : NULL; }

// 复制 UTF-8 字符串并标记布局，NULL 表示清空。复制失败时返回 false，保留原来的文字。
bool label_set_text(Label *label, const char *text);
const char *label_get_text(const Label *label); // 返回借用的文字，修改或释放 Label 后不再有效

// 设置字号和粗细，中文和 emoji 会一起变化。默认为 16pt 常规体，修改后需要重新 view_layout。
bool label_set_font(Label *label, float size, FontWeight weight);
void label_set_text_color(Label *label, SDL_Color text_color);
void label_set_max_lines(Label *label, int max_lines);
void label_set_line_spacing(Label *label, float line_spacing);
void label_set_text_gradient(Label *label, const Gradient *gradient); // 复制渐变，NULL 表示使用 text_color

// 释放复制的文字和分行数据，不释放共享字体和 Label 本身。
void label_deinit(Label *label);
void label_wrap_lines(Label* label, float width);

float label_get_min_width(Label *label);

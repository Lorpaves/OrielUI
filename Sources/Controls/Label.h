#pragma  once
#include "Text/Font.h"
#include "Text/TextLayout.h"
#include "View/View.h"
#include <SDL3_ttf/SDL_ttf.h>

typedef struct Label Label ;

// 显示一种样式的文字。需要多种样式、链接，或在文字中间插入视图时，使用 AttributedLabel。
typedef struct Label {
	View base;
	char *text; // 借用 UTF-8 字符串，修改后重新 view_layout 和 view_draw

	TTF_Font *font; // 一般用 label_set_font 设置。也可以借用自己打开的字体，但不会自动带上中文和 emoji
	SDL_Color text_color;
	// 渐变，设置后代替 text_color，彩色的 emoji 不受影响。借用，start 和 end 相对于视图的大小。
	const Gradient *text_gradient;
	float shown_size, shown_weight; // 动画途中显示的字号和粗细，由动画填写

	int max_lines; // set zero to multiline. 超出时最后一行以省略号结尾
	TextLayout *layout; // 测量结果的缓存
	const TextLine *lines; // 由 layout 持有
	int line_nums;
	float line_spacing;
	float text_height;

} Label ;


Label *label_create(char *text);
void label_init(Label *label, char *text);

// 设置字号和粗细，中文和 emoji 会一起变化。默认为 16pt 常规体，修改后需要重新 view_layout。
bool label_set_font(Label *label, float size, FontWeight weight);

// 释放分行数据，不释放外部字符串、共享字体和 Label 本身。
void label_deinit(Label *label);
void label_wrap_lines(Label* label, float width);

float label_get_min_width(Label *label);

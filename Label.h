#pragma  once
#include "AttributedText.h"
#include "Font.h"
#include "TextLayout.h"
#include "View.h"
#include <SDL3_ttf/SDL_ttf.h>

typedef struct Label Label ;

typedef struct Label {
	View base;
	char *text; // 借用 UTF-8 字符串，修改后重新 view_layout 和 view_draw
	AttributedText *attributed; // 富文本，借用，修改后同样需要重新布局。设置后代替 text

	TTF_Font *font; // 一般用 label_set_font 设置。也可以借用自己打开的字体，但不会自动带上中文和 emoji
	SDL_Color text_color;
	float shown_size, shown_weight; // 动画途中显示的字号和粗细，由动画填写

	int max_lines; // set zero to multiline. 超出时最后一行以省略号结尾
	TextLayout *layout; // 测量结果的缓存
	const TextLine *lines; // 由 layout 持有
	int line_nums;
	float line_spacing;
	float text_height;

	// 点击富文本中的链接时调用。没有设置时，用浏览器等默认程序打开。
	void SDLCALL (*on_link)(Label *label, const char *link);
	void *userdata; // 供 on_link 使用
	SDL_Color link_color; // 没有指定颜色的链接，默认与系统相同
	struct LabelLink *links; // 最近一次绘制时，每个链接的位置
	int link_count, link_capacity;
	size_t pressed_link, clicked_link; // 链接的编号，0 表示没有

} Label ;


Label *label_create(char *text);
void label_init(Label *label, char *text);

// 设置字号和粗细，中文和 emoji 会一起变化。默认为 16pt 常规体，修改后需要重新 view_layout。
bool label_set_font(Label *label, float size, FontWeight weight);

// 释放分行数据，不释放外部字符串、共享字体和 Label 本身。
void label_deinit(Label *label);
void label_wrap_lines(Label* label, float width);

float label_get_min_width(Label *label);

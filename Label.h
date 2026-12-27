#pragma  once
#include "Font.h"
#include "View.h"
#include <SDL3_ttf/SDL_ttf.h>

typedef struct Label Label ;

typedef struct TextLine {
	float width;
	size_t start_index;
	size_t length;      // 原始 UTF-8 字节数，包括行尾空白
	size_t draw_length; // 不绘制换行符和行尾空白
	float y;           // 相对于文字块顶部的偏移
	float ascent;      // 行顶到基线的距离，混排时取各字体中最大的
} TextLine ;

typedef struct Label {
	View base;
	char *text; // 借用 UTF-8 字符串，修改后重新 view_layout 和 view_draw

	TTF_Font *font; // 一般用 label_set_font 设置。也可以借用自己打开的字体，但不会自动带上中文和 emoji
	SDL_Color text_color;

	int max_lines; // set zero to multiline.
	TextLine *lines;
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

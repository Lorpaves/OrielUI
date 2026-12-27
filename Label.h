#pragma  once
#include "View.h"
#include <SDL3_ttf/SDL_ttf.h>

typedef struct Label Label ;

typedef struct TextLine {
	float width;
	size_t start_index;
	size_t length;      // 原始 UTF-8 字节数，包括行尾空白
	size_t draw_length; // 不绘制换行符和行尾空白
	float y;           // 相对于文字块顶部的偏移
} TextLine ;

typedef struct Label {
	View base;
	char *text; // 借用 UTF-8 字符串，修改后重新 view_layout 和 view_draw

	TTF_Font *font;
	SDL_Color text_color;

	int max_lines; // set zero to multiline.
	TextLine *lines;
	int line_nums;
	float line_spacing;
	float text_height;

} Label ;


Label *label_create(char *text);
void label_init(Label *label, char *text);

// 释放分行数据，不释放外部字符串、共享字体和 Label 本身。
void label_deinit(Label *label);
void label_wrap_lines(Label* label, float width);

float label_get_min_width(Label *label);

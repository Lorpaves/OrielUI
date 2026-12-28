#pragma once
#include "Font.h"
#include <SDL3/SDL.h>

// 富文本：一段文字，以及其中每一部分的样式，用法与 macOS 的 AttributedString 相同。
// 设置给 Label 的 attributed 后显示，没有设置的属性沿用 Label 的字体和颜色。
//
//	AttributedText *text = attributed_text_create("合计 128 元");
//	attributed_text_add(text, attributed_text_find(text, "128"),
//		(TextStyle){TEXT_WEIGHT | TEXT_COLOR, .weight = FONT_WEIGHT_BOLD, .color = {255, 59, 48, 255}});
typedef struct AttributedText AttributedText;

// 在文字中的范围，以 UTF-8 字节为单位。超出末尾的部分会忽略。
typedef struct TextRange {
	size_t start, length;
} TextRange;

#define TEXT_RANGE_ALL ((TextRange){0, SIZE_MAX})

// TextStyle 中设置了哪些属性，用 | 组合。
typedef enum TextAttribute {
	TEXT_SIZE = 1 << 0,
	TEXT_WEIGHT = 1 << 1,
	TEXT_ITALIC = 1 << 2,
	TEXT_MONOSPACED = 1 << 3,
	TEXT_TRACKING = 1 << 4,
	TEXT_COLOR = 1 << 5,
	TEXT_BACKGROUND = 1 << 6,
	TEXT_UNDERLINE = 1 << 7,
	TEXT_STRIKETHROUGH = 1 << 8,
	TEXT_LINE_COLOR = 1 << 9,
	TEXT_BASELINE_OFFSET = 1 << 10,
	TEXT_LINK = 1 << 11
} TextAttribute;

typedef enum TextLineStyle {
	TEXT_LINE_NONE,
	TEXT_LINE_SINGLE,
	TEXT_LINE_THICK,
	TEXT_LINE_DOUBLE
} TextLineStyle;

typedef struct TextStyle {
	Uint32 attributes; // TextAttribute 的组合，只有其中包含的属性才有效
	float size;
	FontWeight weight;
	bool italic;     // 中文没有斜体，与系统一致保持直立
	bool monospaced; // 等宽，适合代码
	float tracking;  // 每个字后面增加的距离
	SDL_Color color, background;
	TextLineStyle underline, strikethrough;
	SDL_Color line_color;  // 下划线和删除线的颜色，默认与文字相同
	float baseline_offset; // 向上移动的距离，用于上标，负数为下标
	const char *link;      // 点击后打开的地址，会复制一份。默认显示为带下划线的蓝色
} TextStyle;

typedef enum TextAlignment {
	TEXT_ALIGN_NATURAL, // 由 Label 的 alignment_x 决定
	TEXT_ALIGN_LEFT,
	TEXT_ALIGN_CENTER,
	TEXT_ALIGN_RIGHT
} TextAlignment;

// 段落样式，段落以换行符分隔。
typedef struct ParagraphStyle {
	TextAlignment alignment;
	float line_spacing;      // 行与行之间增加的距离，0 表示沿用 Label 的设置
	float spacing;           // 与下一段之间增加的距离
	float first_line_indent; // 第一行左侧的缩进
	float indent;            // 其余各行左侧的缩进
	float tail_indent;       // 右侧的缩进
} ParagraphStyle;

// string 会复制一份。
AttributedText *attributed_text_create(const char *string);
// 解析行内的 Markdown：**粗体**、*斜体*、~~删除线~~、`代码`、[链接](地址)，用反斜杠表示符号本身。
AttributedText *attributed_text_create_markdown(const char *markdown);
void attributed_text_destroy(AttributedText *text);

const char *attributed_text_get_string(const AttributedText *text);
// 第一次出现 string 的范围，没有时长度为 0，对它设置样式没有效果。
TextRange attributed_text_find(const AttributedText *text, const char *string);

// 设置 range 中的样式，style 中没有包含的属性保持不变。内存不足时返回 false。
bool attributed_text_add(AttributedText *text, TextRange range, TextStyle style);
// 设置 range 所在的每个段落。
bool attributed_text_set_paragraph(AttributedText *text, TextRange range, ParagraphStyle style);

// 在末尾添加，返回新内容的范围。段落样式与前面的内容相同。
TextRange attributed_text_append(AttributedText *text, const char *string, TextStyle style);
// 在末尾添加一张图片，像一个字一样参与排版，底边位于基线，用 style 的 baseline_offset 上下移动。
// 与调用者共用 surface，双方都可以随时 SDL_DestroySurface。
TextRange attributed_text_append_image(AttributedText *text, SDL_Surface *surface, float width, float height, TextStyle style);

// 以下由 TextLayout 和 Label 使用。
typedef struct TextStyleRun {
	size_t start; // 到下一段的 start 为止
	TextStyle style;
	ParagraphStyle paragraph;
	SDL_Surface *image; // 不为 NULL 时，这一段是一张图片
	float image_width, image_height;
} TextStyleRun;

const TextStyleRun *attributed_text_get_runs(const AttributedText *text, int *count);
// 每次修改后都不同，不同的对象也不会相同。
Uint32 attributed_text_get_version(const AttributedText *text);

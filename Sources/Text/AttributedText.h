#pragma once
#include "Font.h"
#include <SDL3/SDL.h>

// 富文本：一段文字，以及其中每一部分的样式，用法与 macOS 的 AttributedString 相同。
// 用 AttributedLabel 显示，没有设置的属性沿用它的字体和颜色。
//
//	AttributedText *text = attributed_text_create("合计 128 元");
//	attributed_text_add(text, attributed_text_find(text, "128"),
//		(TextStyle){TEXT_WEIGHT | TEXT_COLOR, .weight = FONT_WEIGHT_BOLD, .color = {255, 59, 48, 255}});
typedef struct AttributedText AttributedText;
typedef struct View View;
typedef struct AttributedLabel AttributedLabel;

// 在文字中的范围，以 UTF-8 字节为单位。超出末尾的部分会忽略。
typedef struct TextRange {
	size_t start, length;
} TextRange;

#define TEXT_RANGE_ALL ((TextRange){0, SIZE_MAX})
static inline TextRange text_range_all(void) { return TEXT_RANGE_ALL; }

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
	TEXT_ALIGN_NATURAL, // 由 AttributedLabel 的 alignment_x 决定
	TEXT_ALIGN_LEFT,
	TEXT_ALIGN_CENTER,
	TEXT_ALIGN_RIGHT
} TextAlignment;

// 段落样式，段落以换行符分隔。
typedef struct ParagraphStyle {
	TextAlignment alignment;
	float line_spacing;      // 行与行之间增加的距离，0 表示沿用 AttributedLabel 的设置
	float spacing;           // 与下一段之间增加的距离
	float first_line_indent; // 第一行左侧的缩进
	float indent;            // 其余各行左侧的缩进
	float tail_indent;       // 右侧的缩进
} ParagraphStyle;

typedef enum TextAttachmentAlignment {
	TEXT_ATTACHMENT_BASELINE, // 底边位于基线，与 NSTextAttachment 相同
	TEXT_ATTACHMENT_CENTER    // 与旁边的文字上下居中，适合按钮和标签
} TextAttachmentAlignment;

// 附件：插在文字中间的一个视图或一张图片，像一个字一样参与排版和换行，用法与 NSTextAttachment 相近。
// 用 TextStyle 的 baseline_offset 上下移动。
//
//	Button *button = button_create("重试");
//	attributed_text_append_attachment(text, (TextAttachment){
//		.view = &button->base, .alignment = TEXT_ATTACHMENT_CENTER
//	}, (TextStyle){0});
typedef struct TextAttachment TextAttachment;
struct TextAttachment {
	// 文字只借用 view。布局后 AttributedLabel 像普通父视图一样持有它；首次布局前必须由调用者保活。
	// 大小由视图自己决定：SIZING_RULE_GROW 占满一行，超出一行时缩小到最小宽度为止。
	// 同一个视图只能使用一次。单独释放它之前，先用 attributed_text_remove 从文字中去掉。
	View *view;
	// 没有 view 时显示图片。双方共用 surface，都可以随时 SDL_DestroySurface。
	SDL_Surface *image;
	float width, height; // 图片显示的大小，省略一项时保持比例，都省略时等于像素大小
	TextAttachmentAlignment alignment;
	// 点击附件时调用，range 为它在文字中的位置，里面可以修改文字。视图自己处理了的点击（如按钮）不会再调用。
	void (SDLCALL *on_click)(AttributedLabel *label, const TextAttachment *attachment, TextRange range);
	void *userdata; // 供 on_click 使用
};

// string 会复制一份。
AttributedText *attributed_text_create(const char *string);
// 解析行内的 Markdown：**粗体**、*斜体*、~~删除线~~、`代码`、[链接](地址)，用反斜杠表示符号本身。
AttributedText *attributed_text_create_markdown(const char *markdown);
// 多持有一份引用，之后多调用一次 attributed_text_destroy。返回 text。
AttributedText *attributed_text_retain(AttributedText *text);
void attributed_text_destroy(AttributedText *text); // 归还一份引用，最后一份归还时释放

const char *attributed_text_get_string(const AttributedText *text);
// 第一次出现 string 的范围，没有时长度为 0，对它设置样式没有效果。
TextRange attributed_text_find(const AttributedText *text, const char *string);

// 设置 range 中的样式，style 中没有包含的属性保持不变。内存不足时返回 false。
bool attributed_text_add(AttributedText *text, TextRange range, TextStyle style);
// 设置 range 所在的每个段落。
bool attributed_text_set_paragraph(AttributedText *text, TextRange range, ParagraphStyle style);

// 在末尾添加，返回新内容的范围。段落样式与前面的内容相同。
TextRange attributed_text_append(AttributedText *text, const char *string, TextStyle style);
// 在末尾添加一个附件，它在文字中是一个字符 U+FFFC。
TextRange attributed_text_append_attachment(AttributedText *text, TextAttachment attachment, TextStyle style);
// 把 range 中的文字换成附件，沿用原来的样式，返回附件的范围。range 为空时没有效果。
// 配合 attributed_text_find，可以把附件放到 Markdown 的中间。
TextRange attributed_text_replace_with_attachment(AttributedText *text, TextRange range, TextAttachment attachment);
// view 所在的位置，没有时长度为 0。
TextRange attributed_text_find_view(const AttributedText *text, const View *view);
// 删除文字和附件。其中的视图在下次布局时从 AttributedLabel 中移除，但不会释放。
bool attributed_text_remove(AttributedText *text, TextRange range);

// 以下由 TextLayout 和 AttributedLabel 使用。
typedef struct TextStyleRun {
	size_t start; // 到下一段的 start 为止
	TextStyle style;
	ParagraphStyle paragraph;
	TextAttachment attachment; // 其中有 view 或 image 时，这一段是一个附件
} TextStyleRun;

static inline bool text_style_is_link(const TextStyle *style) {
	return style->attributes & TEXT_LINK && style->link;
}

static inline bool text_run_is_attachment(const TextStyleRun *run) {
	return run->attachment.view || run->attachment.image;
}

const TextStyleRun *attributed_text_get_runs(const AttributedText *text, int *count);
// 每次修改后都不同，不同的对象也不会相同。
Uint32 attributed_text_get_version(const AttributedText *text);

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
typedef struct TextTableCell TextTableCell;

// 在文字中的范围，以 UTF-8 字节为单位。超出末尾的部分会忽略。
typedef struct StringRange {
	size_t start, length;
} StringRange;

#define STRING_RANGE_ALL ((StringRange){0, SIZE_MAX})
static inline StringRange string_range_all(void) { return STRING_RANGE_ALL; }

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
	TEXT_LINK = 1 << 11,
	TEXT_LANGUAGE = 1 << 12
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
	const char *language;  // 文字的语言，如 "en"、"de-AT"，会复制一份，与 languageIdentifier 相同。只用于断字，没有指定时为系统的语言
} TextStyle;

typedef enum TextAlignment {
	TEXT_ALIGN_NATURAL, // 由 AttributedLabel 的 alignment_x 决定
	TEXT_ALIGN_LEFT,
	TEXT_ALIGN_CENTER,
	TEXT_ALIGN_RIGHT,
	TEXT_ALIGN_JUSTIFIED // 两端对齐：拉开空格，没有空格时拉开每个字，最后一行除外。与 NSTextAlignmentJustified 相同
} TextAlignment;

// 制表位，与 NSTextTab 相同。居中和靠右时，后面的文字以 location 为中点或末尾。
typedef struct TextTab {
	float location; // 从段落的左边算起
	TextAlignment alignment;
} TextTab;

// 列表的标记，与 NSTextList 的 markerFormat 相同。
typedef enum TextListMarker {
	TEXT_LIST_NONE,
	TEXT_LIST_DISC,        // •
	TEXT_LIST_CIRCLE,      // ◦
	TEXT_LIST_SQUARE,      // ▪
	TEXT_LIST_HYPHEN,      // ⁃
	TEXT_LIST_DECIMAL,     // 1.
	TEXT_LIST_LOWER_ALPHA, // a.
	TEXT_LIST_UPPER_ALPHA,
	TEXT_LIST_LOWER_ROMAN, // i.
	TEXT_LIST_UPPER_ROMAN
} TextListMarker;

enum { TEXT_TAB_COUNT = 6 };

// 段落样式，段落以换行符分隔，与 NSParagraphStyle 相同。
typedef struct ParagraphStyle {
	TextAlignment alignment;
	float line_spacing;      // 行与行之间增加的距离，0 表示沿用 AttributedLabel 或 TextView 的设置
	float spacing;           // 与下一段之间增加的距离
	float spacing_before;    // 与上一段之间增加的距离，第一段也有。AttributedLabel 不使用
	float first_line_indent; // 第一行左侧的缩进
	float indent;            // 其余各行左侧的缩进
	float tail_indent;       // 右侧的缩进
	// 行高，0 表示没有限制。line_height_multiple 为默认行高的多少倍。增加的部分在文字上面。
	float min_line_height, max_line_height, line_height_multiple;
	TextTab tabs[TEXT_TAB_COUNT]; // 从左到右，之后的按 tab_interval 排列
	int tab_count;
	float tab_interval;      // 0 表示默认的 28
	// 单词放不下时从中间断开，在行尾加上连字符，与 hyphenationFactor 相同。不断开时这一行的宽度不到整行的这个比例时才断开，
	// 1 为尽量断开，0 为沿用 TextView 的设置，负数为不断开。中文等没有断字的规则。软连字符 U+00AD 总是可以断开。
	float hyphenation_factor;
	// 列表中的一项，标记画在文字的左边，不属于文字，也不能选中。每深一级多缩进一些。只有 TextView 显示。
	TextListMarker list_marker;
	int list_level; // 从 0 开始
	int list_start; // 第一项的编号，0 表示从 1 开始
	// 所在的表格中的一格，没有时为 NULL，见 TextTable.h。文字多持有一份引用。
	const TextTableCell *cell;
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
	void (SDLCALL *on_click)(AttributedLabel *label, const TextAttachment *attachment, StringRange range);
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
size_t attributed_text_get_length(const AttributedText *text);
// 复制 range 中的内容。图片附件共用，视图附件不能同时在两处，在复制出来的一份中只是借用，不能再显示。
AttributedText *attributed_text_copy(const AttributedText *text, StringRange range);
// offset 处的样式，在末尾时为最后一个字的。effective 不为 NULL 时为样式相同的范围。
TextStyle attributed_text_get_style(const AttributedText *text, size_t offset, StringRange *effective);
ParagraphStyle attributed_text_get_paragraph(const AttributedText *text, size_t offset);
// offset 处的附件，没有时返回 NULL。修改文字之后不再有效。
const TextAttachment *attributed_text_get_attachment(const AttributedText *text, size_t offset);
bool text_style_equals(const TextStyle *a, const TextStyle *b);
void text_style_merge(TextStyle *target, const TextStyle *source); // 用 source 中有的属性代替 target 的
bool paragraph_style_equals(const ParagraphStyle *a, const ParagraphStyle *b);
// 第一次出现 string 的范围，没有时长度为 0，对它设置样式没有效果。
StringRange attributed_text_find(const AttributedText *text, const char *string);

// 设置 range 中的样式，style 中没有包含的属性保持不变。内存不足时返回 false。
bool attributed_text_add(AttributedText *text, StringRange range, TextStyle style);
// 换成 style，之前的样式全部去掉。
bool attributed_text_set_style(AttributedText *text, StringRange range, TextStyle style);
// 去掉 attributes 中的属性，为 TextAttribute 的组合。
bool attributed_text_remove_attributes(AttributedText *text, StringRange range, Uint32 attributes);
// 设置 range 所在的每个段落。
bool attributed_text_set_paragraph(AttributedText *text, StringRange range, ParagraphStyle style);

// 把 range 中的内容换成 replacement，连同它的样式和附件，replacement 可以为 NULL。
bool attributed_text_replace(AttributedText *text, StringRange range, const AttributedText *replacement);
// 换成 string 的前 length 个字节，使用 style，段落样式与原处相同。
bool attributed_text_replace_string(AttributedText *text, StringRange range, const char *string, size_t length, TextStyle style);
// 在末尾添加，返回新内容的范围。段落样式与前面的内容相同，但是不会进入前面的表格。
StringRange attributed_text_append(AttributedText *text, const char *string, TextStyle style);
// 在末尾添加一个附件，它在文字中是一个字符 U+FFFC。
StringRange attributed_text_append_attachment(AttributedText *text, TextAttachment attachment, TextStyle style);
// 把 range 中的文字换成附件，沿用原来的样式，返回附件的范围。range 为空时没有效果。
// 配合 attributed_text_find，可以把附件放到 Markdown 的中间。
StringRange attributed_text_replace_with_attachment(AttributedText *text, StringRange range, TextAttachment attachment);
// view 所在的位置，没有时长度为 0。
StringRange attributed_text_find_view(const AttributedText *text, const View *view);
// 删除文字和附件。其中的视图在下次布局时从 AttributedLabel 中移除，但不会释放。
bool attributed_text_remove(AttributedText *text, StringRange range);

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

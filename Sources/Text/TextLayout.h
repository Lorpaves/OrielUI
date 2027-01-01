#pragma once
#include "AttributedText.h"
#include "Font.h"
#include <SDL3_ttf/SDL_textengine.h>

// 两端对齐时需要拉开几处，空格和字母拉开的距离不同。
typedef struct TextGaps {
	int spaces, letters;
} TextGaps;

typedef struct TextLine {
	float width;        // 包括省略号，两端对齐时为整行的宽度
	float natural_width; // 没有拉开时的宽度
	TextGaps gaps;      // 两端对齐时需要拉开几处，其他时候都为 0
	float gap_size;     // 这时的字号
	size_t start_index;
	size_t length;      // 原始 UTF-8 字节数，包括行尾空白
	size_t draw_length; // 不绘制换行符和行尾空白
	float y, height;    // 相对于文字块顶部的偏移，以及行高
	float ascent;       // 行顶到基线的距离，混排时取各字体中最大的
	bool ellipsis;      // 后面还有内容没有显示，在末尾绘制省略号
	bool hyphen;        // 单词从中间断开，在末尾绘制连字符，同样包括在 width 中
	float indent, tail_indent; // 左右两侧的缩进
	TextAlignment alignment;
	bool right_to_left; // 所在的段落从右向左，由第一个有方向的字决定
} TextLine;

// 这一行怎样对齐，0 为左侧，1 为右侧。natural 为没有指定时使用的数值，从右向左的段落改为靠右，与 NSTextAlignmentNatural 相同。
static inline float text_line_get_alignment(const TextLine *line, float natural) {
	switch (line->alignment) {
		case TEXT_ALIGN_LEFT: return 0;
		case TEXT_ALIGN_CENTER: return 0.5f;
		case TEXT_ALIGN_RIGHT: return 1;
		case TEXT_ALIGN_JUSTIFIED: return line->right_to_left ? 1 : 0;
		default: return line->right_to_left ? SDL_max(natural, 1 - natural) : natural;
	}
}

// 文字只测量一次，记录每个字的位置，之后换行只需要加减法。
typedef struct TextLayout TextLayout;

typedef struct TextSpan {
	float left, right;
} TextSpan;

// 放不下时怎样换行，与 NSLineBreakMode 相同。截断由 max_lines 决定。
typedef enum TextLineBreakMode {
	TEXT_BREAK_WORD,      // 在单词之间
	TEXT_BREAK_CHARACTER, // 在任何两个字之间
	TEXT_BREAK_NONE       // 不换行
} TextLineBreakMode;

typedef struct TextWrapOptions {
	float width;
	int max_lines;        // 0 表示不限制
	float line_spacing;
	TextLineBreakMode break_mode;
	float indent;         // 全部行再向右缩进的距离，如列表
	float hyphenation_factor; // 段落没有指定时使用
	// 环绕其他内容时，填写 [y, y + height) 这一排可以使用的几段，从左到右，返回段数。没有可以使用的时返回 0，继续向下。
	// 一排有几段时，它们的 y 相同。没有设置时使用整个宽度。
	int (*get_segments)(void *context, float y, float height, TextSpan *segments, int max);
	// 能否在 offset 之前自动换行，没有设置时都可以。
	bool (*should_break)(void *context, size_t offset);
	void *context;
	Uint64 version;       // 以上两个的结果可能改变时，使用不同的数值
} TextWrapOptions;

// 视图附件现在的大小，min_width 为能缩小到的宽度。
typedef struct TextAttachmentSize {
	float width, height, min_width;
} TextAttachmentSize;

// 测量 text，attributed 不为 NULL 时测量富文本，font 用于没有指定字体的部分。
// 内容和字体都没有变化时直接返回 layout，否则重新测量。只有视图附件的大小改变时，不需要重新测量文字。layout 可以为 NULL。
// 排版不知道视图是什么，附件的大小由 measure_view 提供，没有视图附件时可以为 NULL。
// 失败时返回 NULL，并释放原来的 layout。
TextLayout *text_layout_measure(TextLayout *layout, const char *text, const AttributedText *attributed, TTF_Font *font,
	TextAttachmentSize (*measure_view)(const View *view));
// 总是重新测量 text 的前 length 个字节，用于一大段富文本中的一段。runs 从包含第一个字的一段开始，origin 为第一个字在原来的文字中的位置。
TextLayout *text_layout_measure_runs(TextLayout *layout, const char *text, size_t length, const TextStyleRun *runs, int count, size_t origin, TTF_Font *font,
	TextAttachmentSize (*measure_view)(const View *view));
bool text_layout_update_attachments(TextLayout *layout); // 重新读取视图附件的大小，返回是否改变，改变后需要重新分行
void text_layout_destroy(TextLayout *layout);

// 只按换行符分行时，最长一行的宽度。
float text_layout_get_natural_width(const TextLayout *layout);
// 最长的单词或汉字的宽度，再窄就要从单词中间断开。
float text_layout_get_min_width(TextLayout *layout);
// 按 width 分行，结果由 layout 持有，下次分行时失效。max_lines 为 0 时不限制行数。
// 超过 max_lines 时，最后一行尽量填满并以省略号结尾。
const TextLine *text_layout_wrap(TextLayout *layout, float width, int max_lines, float line_spacing, int *count, float *height);
const TextLine *text_layout_wrap_with(TextLayout *layout, const TextWrapOptions *options, int *count, float *height);

// 一种样式，以及它实际使用的字体。
typedef struct TextRunStyle {
	TextStyleRun run;
	size_t end;
	TTF_Font *font;
	FontSet *set; // 不是由 FontManager 提供的字体时为 NULL
	float raise;  // 向上移动的距离
	int line_skip;
	float width, height; // 附件的大小
	float min_width;     // 附件能缩小到的宽度
	float ascent;        // 附件顶部到基线的距离，不包括 raise
} TextRunStyle;

// 使用同一种样式、字体和方向的一段文字，或一个 emoji、一个附件。
typedef struct TextRun {
	const char *text;
	size_t length;
	TTF_Font *font;
	bool is_emoji;           // 使用 FontSet 中规定的大小，而不是字体自身的
	bool is_attachment;
	bool is_tab;             // 只占位置，没有内容
	TTF_Direction direction; // TTF_DIRECTION_INVALID 表示由 SDL_ttf 决定
	Uint8 level;             // 双向文字的层级
	const TextRunStyle *style;
	int width;               // 测量得到的宽度，视图附件按它确定位置
	TextGaps gaps;           // 两端对齐时，这一段中和它后面需要拉开几处
	float pixel_width;       // 占用的物理像素，绘制时填写
	float end_widths[2];     // 粗细变化的途中，起点和终点的排版各自占用的物理像素
	int text_count;          // 绘制时创建了几份文字，附件为 0
} TextRun;

// 把一行分成几段，按从左到右的显示顺序排列，包括省略号。结果由 layout 持有，下次调用时失效。
TextRun *text_layout_get_runs(TextLayout *layout, const TextLine *line, int *count);
static inline bool text_line_is_expanded(const TextLine *line) { return line->gaps.spaces || line->gaps.letters; }
// 两端对齐时，空格和字母各拉开多少。slack 为这一行还差多宽，size 为字号，使用同样的单位。
typedef struct TextExpansion {
	float space, letter;
} TextExpansion;
TextExpansion text_line_get_expansion(const TextLine *line, float slack, float size);
static inline float text_expansion_get_distance(TextExpansion expansion, TextGaps gaps) { return expansion.space * (float)gaps.spaces + expansion.letter * (float)gaps.letters; }
// offset 之前在它所在的行中需要拉开几处，只用于两端对齐的行。
TextGaps text_layout_get_gaps(const TextLayout *layout, size_t offset);
// attributed 在测量之后又修改过时返回 false。
bool text_layout_matches(const TextLayout *layout, const AttributedText *attributed);

// 以下用于单行的输入框，文字中不能有换行符。offset 为字节位置，x 从最左边的文字算起。
// 没有内容的一行，使用 style 和 paragraph 时的高度，ascent 为基线的位置。
float text_layout_get_empty_height(TTF_Font *font, const TextStyle *style, const ParagraphStyle *paragraph, float *ascent);

// 精确的总宽度，text_layout_get_natural_width 只有整数。
float text_layout_get_width(TextLayout *layout);
// 光标位于 offset 时的横坐标。
float text_layout_get_x(TextLayout *layout, size_t offset);
// 离 x 最近的光标位置。
size_t text_layout_get_offset(TextLayout *layout, float x);
// 向前或向后移动一个字，emoji 和带音符的字母算一个字。
size_t text_layout_step(const TextLayout *layout, size_t offset, bool backward);
// [start, end) 占据的范围，左右方向混排时可能分成几段。返回段数，不超过 max。
int text_layout_get_spans(TextLayout *layout, size_t start, size_t end, TextSpan *spans, int max);

const char *text_layout_get_text(const TextLayout *layout); // 测量时的文字

// 以下用于已经分行的文字，line 为 text_layout_wrap 返回的第几行，x 从这一行最左边的文字算起，不包括缩进和对齐。
// offset 所在的行。正好在自动换行的位置时，upstream 为真表示上一行的末尾，否则为下一行的开头。
int text_layout_get_line_index(const TextLayout *layout, size_t offset, bool upstream);
float text_layout_get_line_x(TextLayout *layout, int line, size_t offset); // offset 不在这一行时为它的开头或末尾
size_t text_layout_get_line_offset(TextLayout *layout, int line, float x);
bool text_layout_starts_right_to_left(const TextLayout *layout); // 第一段从右向左
bool text_layout_is_right_to_left(const TextLayout *layout, size_t offset); // offset 处的字，在末尾时为最后一个
int text_layout_get_line_spans(TextLayout *layout, int line, size_t start, size_t end, TextSpan *spans, int max);

// 只有 FontManager 提供的字体带 emoji，其他字体返回 NULL。
const FontSet *text_get_emoji_set(const TTF_Font *font);

// 有笔画高出字体的标称高度时（如越南文 ế），SDL_ttf 会把整段文字下移。返回移动的像素，用来还原基线。
static inline int text_get_shift(const TTF_Text *text) {
	return text->internal->num_clusters ? text->internal->clusters[0].rect.y : 0;
}

#pragma once
#include "ScrollView.h"
#include "Text/Font.h"
#include "Text/TextSelection.h"
#include "Text/TextTable.h"

typedef struct TextView TextView;

// 一边输入一边替换的内容，用 | 组合，与 NSTextView 的 automaticQuoteSubstitutionEnabled 等相同。结束一个词，或者停下来之后替换，
// 单独算一步，撤销之后不会再换。macOS 使用系统的规则和文本替换；其他系统没有文本替换和自动纠正。
typedef enum TextSubstitution {
	TEXT_SUBSTITUTE_NONE = 0,
	TEXT_SUBSTITUTE_QUOTES = 1 << 0,       // " 和 ' 换成弯引号
	TEXT_SUBSTITUTE_DASHES = 1 << 1,       // -- 换成破折号
	TEXT_SUBSTITUTE_REPLACEMENTS = 1 << 2, // 系统设置中的文本替换，如 omw
	TEXT_SUBSTITUTE_LINKS = 1 << 3,        // 网址和邮箱变成链接
	TEXT_SUBSTITUTE_CORRECTIONS = 1 << 4   // 纠正常见的拼写错误
} TextSubstitution;

// 多行输入框，用法与 UITextView 和 NSTextView 相同，自己可以滚动。默认外观、选择和键盘操作与 macOS 的一致，
// 支持输入法、复制粘贴、撤销和富文本，很长的文字也可以使用。
//
//	TextView *notes = text_view_create("第一行\n第二行");
//	text_view_set_placeholder(notes, "写点什么");
//	notes->on_change = save_notes; // 里面用 text_view_get_text 读取
//
// 富文本：内容为 AttributedText，可以有多种字体和颜色、链接、列表、图片和视图。
//
//	AttributedText *text = attributed_text_create_markdown("**重点** 和 [链接](https://…)");
//	text_view_set_attributed_text(notes, text);
//	attributed_text_destroy(text);
//	notes->allows_editing_attributes = true; // 可以用 Command-B、I、U 修改样式，粘贴时保留样式
//	text_view_add_style(notes, (TextStyle){TEXT_COLOR, .color = red}); // 修改选中的部分，没有选中时用于接着输入的内容
//
// 结构与 TextKit 2 相同，需要时可以直接使用：内容在 TextContentStorage 中，由 TextLayoutManager 排版，TextSelection.h 计算选择。
//
// 默认占满可用的空间，没有边框，需要时修改 base 的 border 和 corner_radius。base.padding 为文字到边缘的距离，
// base.alignment_x 为没有指定对齐的段落怎样对齐，0 靠左，1 靠右。
// 高度跟随内容时（如聊天的输入框），设置 sizing_rule_vertical 为 SIZING_RULE_FIT 和 max_height，超过之后才滚动。
struct TextView {
	union {
		View base;
		ScrollView scroll;
	};
	View content; // 显示文字，随内容滚动，其中的视图附件是它的子视图

	SDL_Color text_color, link_color, placeholder_color; // 没有指定颜色的文字和链接使用
	SDL_Color caret_color, selection_color; // 默认透明，表示跟随系统的强调色
	bool editable;     // 默认开启。关闭后仍然可以选择和拷贝
	bool selectable;   // 默认开启。关闭后也不能编辑
	bool inserts_tabs; // 按 Tab 输入制表符，默认开启，与 NSTextView 相同，这时用 Ctrl-Tab 切换到下一个控件。关闭后 Tab 用来切换
	bool checks_spelling;           // 一边输入一边检查拼写，拼错的词下面有红色的点，右键菜单中有建议。用 text_view_set_checks_spelling 修改，默认关闭
	bool checks_grammar;            // 检查拼写时也检查语法，下面为绿色的点，只有 macOS 支持。用 text_view_set_checks_grammar 修改
	Uint32 substitutions;           // TextSubstitution 的组合，用 text_view_set_substitutions 修改，默认都关闭。用户可以在右键菜单中改变
	bool allows_editing_attributes; // 用户可以修改样式，与 UITextView 的同名属性相同，默认关闭，这时粘贴的内容使用光标处的样式

	// 以下回调里可以增删视图，也可以销毁输入框自己。
	void (SDLCALL *on_change)(TextView *view);           // 用户改变了内容或样式，输入法确定之后才调用
	void (SDLCALL *on_selection_change)(TextView *view); // 用户移动了光标，或者改变了选中的范围
	// 用户将要把 [start, end) 换成 text，返回 false 时不改变，与 textView:shouldChangeTextInRange:replacementText: 相同。
	// 按回车发送：text 为 "\n" 并且没有按住 Shift（SDL_GetModState）时发送，再返回 false。
	bool (SDLCALL *should_change)(TextView *view, size_t start, size_t end, const char *text);
	void (SDLCALL *on_link)(TextView *view, const char *link); // 点击链接，没有设置时用浏览器等默认程序打开
	// 点击图片附件，返回 false 时与点击文字相同。视图附件自己响应点击。
	bool (SDLCALL *on_attachment)(TextView *view, const TextAttachment *attachment, StringRange range);

	// 以下由 TextView 管理。
	TextContentStorage *storage;
	TextLayoutManager *manager;
	struct TextHistory *history;
	TextSelection *selections; // 从前到后，互相不重叠，至少有一处
	int selection_count, primary; // primary 为正在操作的一处
	TextStyle typing_style;    // 接着输入的内容使用的样式
	bool has_typing_style;     // 由应用或用户指定，移动光标之前有效
	bool wraps_lines;          // 用 text_view_set_wraps_lines 修改

	char *placeholder_storage;
	struct TextLayout *placeholder_layout;
	bool changed, selection_changed;
	size_t mark_start, mark_length;     // 正在组字的范围
	size_t clause_start, clause_length; // 其中正在选字的范围
	AttributedText *marked_over;        // 组字之前选中的内容，由它代替
	TextSelection marked_selection;
	bool reveals_caret, restores_top;   // 下次绘制之前滚动到光标，或者保持最上面的文字不动
	size_t top_offset;
	float top_distance;

	bool selecting, pending, scrolls_bar, moved;
	TextSelection pressed;              // 按下时选中的，拖动时始终包括它
	TextSelection *kept;                // 按住 Command 增加选择时，之前的几处
	int kept_count;
	SDL_FPoint pointer, press_point;
	bool selects_columns;
	bool may_drag;        // 按在选中的文字上，移动之后才知道是拖动还是重新选择
	Uint64 press_time;
	struct ColumnResize *resize; // 正在拖动表格的列宽，没有时为 NULL
	struct FindBar *find_bar;    // 由 find_bar_create 设置，没有时为 NULL
	struct TextSpelling *spelling; // 没有检查拼写时为 NULL
	bool reveals_range;          // 下次绘制之前滚动到 revealed_range
	StringRange revealed_range;
	bool shows_drop;      // 正在拖到这里，drop_place 为放下的位置
	TextSelection drop_place;
	Uint64 scroll_time;
	struct TextViewAttachment *attachments;
	int attachment_count;
	Uint32 attachment_version;

	StringRange typed;    // 刚刚输入、还没有检查是否需要替换的部分
	Uint64 typed_time;    // 什么时候检查，0 为下次更新时重新计时，1 为立即

	Uint64 blink_start;
	float caret_alpha;
	SDL_WindowID window;
};

// text 为初始内容，可以为 NULL。
TextView *text_view_create(const char *text);
// 显示 storage 中的内容，几个视图可以使用同一份，修改之后一起更新。撤销记录各自独立，所以只在其中一个里编辑。
TextView *text_view_create_with_storage(TextContentStorage *storage);
static inline View *text_view_as_view(TextView *control) { return control ? &control->base : NULL; }
bool text_view_init(TextView *view, const char *text);
static inline TextContentStorage *text_view_get_storage(const TextView *view) { return view->storage; }
// 设置它的 delegate 之后需要 view_set_needs_display。容器的宽度跟随视图，其他属性用 text_layout_manager_set_container 修改，如环绕的区域。
static inline TextLayoutManager *text_view_get_layout_manager(const TextView *view) { return view->manager; }

// MARK: ---内容---
// 替换全部内容，光标移到开头，清空撤销记录，不会调用 on_change。会复制一份，其中的 \r\n 换成 \n。
bool text_view_set_text(TextView *view, const char *text);
bool text_view_set_attributed_text(TextView *view, const AttributedText *text); // 复制样式和图片，视图附件由输入框像子视图一样持有
// 现在的内容，不会为 NULL，修改之后不再有效。正在组字时包括未确定的文字。
const char *text_view_get_text(const TextView *view);
const AttributedText *text_view_get_attributed_text(const TextView *view);
size_t text_view_get_length(const TextView *view);
// 把选中的内容换成 text，光标移到它后面，可以撤销，如插入表情。不询问 should_change，也不会调用 on_change。
bool text_view_insert_text(TextView *view, const char *text);
bool text_view_insert_attributed_text(TextView *view, const AttributedText *text); // 如插入图片
// 与用户修改相同：把几处都换成 text，每一处使用原来第一个字的样式，只需要撤销一次。先询问 should_change，之后调用 on_change。
// ranges 从前到后排列，互相不重叠。不能编辑，或者应用不允许时返回 false。
bool text_view_replace_ranges(TextView *view, const StringRange *ranges, int count, const char *text);
bool text_view_replace_ranges_with_texts(TextView *view, const StringRange *ranges, int count, const char *const *texts); // 每一处换成不同的文字，texts 有 count 项

// MARK: ---选择---
// 选中 [start, end)，光标位于 end。以字节为单位，超出范围时停在末尾。不会滚动。
void text_view_select(TextView *view, size_t start, size_t end);
void text_view_get_selection(const TextView *view, size_t *start, size_t *end); // 有几处时为正在操作的一处
// 同时选中几处，与 selectedRanges 相同。用户按住 Command 点击或拖动增加一处，按住 Option 拖动选择矩形。
bool text_view_set_selections(TextView *view, const TextSelection *selections, int count);
const TextSelection *text_view_get_selections(const TextView *view, int *count);
void text_view_scroll_to_selection(TextView *view); // 让光标显示出来
void text_view_scroll_range_to_visible(TextView *view, StringRange range); // 不能完整显示时，滚动到正中间

// MARK: ---样式---
// 以下修改选中的部分，可以撤销，不会调用 on_change。没有选中时用于接着输入的内容。
void text_view_add_style(TextView *view, TextStyle style);
void text_view_remove_attributes(TextView *view, Uint32 attributes); // TextAttribute 的组合
// 选中的部分全部有 style 中的属性，并且数值相同，用来显示工具栏的状态。没有选中时为接着输入的内容。
bool text_view_has_style(const TextView *view, TextStyle style);
TextStyle text_view_get_typing_style(const TextView *view);
// 修改选中的每一段。
void text_view_set_paragraph_style(TextView *view, ParagraphStyle style);
ParagraphStyle text_view_get_paragraph_style(const TextView *view); // 光标所在的一段
// 选中的每一段变为列表，TEXT_LIST_NONE 为取消。在列表中回车得到新的一项，没有内容时结束列表，在开头按 Tab 和 Shift-Tab 改变级别。
void text_view_set_list(TextView *view, TextListMarker marker);

// MARK: ---表格---
// 在光标处插入表格，可以撤销，光标移到第一格。在格子中时放在这一格里面，最多 TEXT_TABLE_DEPTH_LIMIT 层。
// 用户按 Tab 和 Shift-Tab 切换格子，拖动格子的右边界改变列宽，删除几格的内容时保留格子。
bool text_view_insert_table(TextView *view, int row_count, int column_count);
bool text_view_edit_table(TextView *view, TextTableEdit edit); // 修改光标所在的表格，如增加一行，选中几格时一起处理。没有效果时返回 false
bool text_view_set_cell_style(TextView *view, TextTableCellStyle style); // 选中的格子
const TextTableCell *text_view_get_cell(const TextView *view);           // 光标所在的格子，没有时返回 NULL

void text_view_set_font(TextView *view, float size, FontWeight weight); // 没有指定字体的部分使用，默认为 13 号常规体
void text_view_set_line_spacing(TextView *view, float line_spacing);    // 两行之间增加的距离，默认为 0
// 单词放不下时从中间断开，1 为尽量断开，默认为 0，不断开。文字的语言与系统不同时，用 TextStyle 的 language 指定。
void text_view_set_hyphenation_factor(TextView *view, float factor);
void text_view_set_wraps_lines(TextView *view, bool wraps_lines);       // 关闭后不自动换行，可以横向滚动，适合代码。默认开启
// 使用系统的词典，自动判断语言，与 continuousSpellCheckingEnabled 相同。Linux 上需要安装 Enchant，没有时不起作用。
void text_view_set_checks_spelling(TextView *view, bool checks_spelling);
void text_view_set_checks_grammar(TextView *view, bool checks_grammar); // 打开检查拼写之后才起作用
void text_view_set_substitutions(TextView *view, Uint32 substitutions); // 适合写文章，代码等不要打开
void text_view_set_editable(TextView *view, bool editable);
void text_view_set_selectable(TextView *view, bool selectable);
void text_view_set_text_color(TextView *view, SDL_Color text_color);
void text_view_set_link_color(TextView *view, SDL_Color link_color);
void text_view_set_caret_color(TextView *view, SDL_Color caret_color); // a 为 0 时跟随系统的强调色，selection_color 也一样
void text_view_set_selection_color(TextView *view, SDL_Color selection_color);
bool text_view_set_placeholder(TextView *view, const char *text); // 没有内容时显示的提示，会复制，NULL 为清空
static inline const char *text_view_get_placeholder(const TextView *view) { return view->placeholder_storage; }

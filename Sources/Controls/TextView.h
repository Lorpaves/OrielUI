#pragma once
#include "ScrollView.h"
#include "Text/Font.h"

typedef struct TextView TextView;

// 多行输入框，用法与 UITextView 和 NSTextView 相同，自己可以滚动。默认外观、选择和键盘操作与 macOS 的一致，
// 支持输入法、复制粘贴和撤销。只有一种字体和颜色，很长的文字也可以使用。
//
//	TextView *notes = text_view_create("第一行\n第二行");
//	text_view_set_placeholder(notes, "写点什么");
//	notes->on_change = save_notes; // 里面用 text_view_get_text 读取
//
// 默认占满可用的空间，没有边框，需要时修改 base 的 border 和 corner_radius。base.padding 为文字到边缘的距离，
// base.alignment_x 为文字的对齐，0 靠左，1 靠右。
// 高度跟随内容时（如聊天的输入框），设置 sizing_rule_vertical 为 SIZING_RULE_FIT 和 max_height，超过之后才滚动。
struct TextView {
	union {
		View base;
		ScrollView scroll;
	};
	View content; // 显示文字，随内容滚动

	SDL_Color text_color, placeholder_color;
	SDL_Color caret_color, selection_color; // 默认透明，表示跟随系统的强调色
	bool editable;     // 默认开启。关闭后仍然可以选择和拷贝
	bool selectable;   // 默认开启。关闭后也不能编辑
	bool inserts_tabs; // 按 Tab 输入制表符，默认开启，与 NSTextView 相同，这时用 Ctrl-Tab 切换到下一个控件。关闭后 Tab 用来切换

	// 以下回调里可以增删视图，也可以销毁输入框自己。
	void (SDLCALL *on_change)(TextView *view);           // 用户改变了内容，输入法确定之后才调用
	void (SDLCALL *on_selection_change)(TextView *view); // 用户移动了光标，或者改变了选中的范围
	// 用户将要把 [start, end) 换成 text，返回 false 时不改变，与 textView:shouldChangeTextInRange:replacementText: 相同。
	// 按回车发送：text 为 "\n" 并且没有按住 Shift（SDL_GetModState）时发送，再返回 false。
	bool (SDLCALL *should_change)(TextView *view, size_t start, size_t end, const char *text);

	// 以下由 TextView 管理。
	struct TextDocument *document;
	char *placeholder_storage;
	struct TextLayout *placeholder_layout;
	size_t caret, anchor;               // 以字节为单位，两者相同时没有选中
	size_t reported_caret, reported_anchor;
	bool upstream;                      // 光标在自动换行的位置时，显示在上一行的末尾
	bool has_goal, changed;
	float goal_x;                       // 连续上下移动时保持的横坐标
	size_t mark_start, mark_length;     // 正在组字的范围
	size_t clause_start, clause_length; // 其中正在选字的范围
	char *marked_over;                  // 组字之前选中的文字，由它代替
	size_t marked_caret, marked_anchor;
	bool reveals_caret, restores_top;   // 下次绘制之前滚动到光标，或者保持最上面的文字不动
	size_t top_offset;
	float top_distance;

	bool selecting, pending, scrolls_bar;
	int clicks;
	size_t unit_start, unit_end;        // 双击或三击选中的范围，拖动时始终包括它
	SDL_FPoint pointer;
	Uint64 scroll_time;

	Uint64 blink_start;
	float caret_alpha;
	SDL_WindowID window;
};

// text 为初始内容，可以为 NULL。
TextView *text_view_create(const char *text);
static inline View *text_view_as_view(TextView *control) { return control ? &control->base : NULL; }
bool text_view_init(TextView *view, const char *text);

// 替换全部内容，光标移到开头，清空撤销记录，不会调用 on_change。会复制一份，其中的 \r\n 换成 \n。
bool text_view_set_text(TextView *view, const char *text);
// 现在的内容，不会为 NULL，修改之后不再有效。正在组字时包括未确定的文字。
const char *text_view_get_text(const TextView *view);
size_t text_view_get_length(const TextView *view);
// 把选中的内容换成 text，光标移到它后面，可以撤销，如插入表情。不询问 should_change，也不会调用 on_change。
bool text_view_insert_text(TextView *view, const char *text);

// 选中 [start, end)，光标位于 end。以字节为单位，超出范围时停在末尾。不会滚动。
void text_view_select(TextView *view, size_t start, size_t end);
void text_view_get_selection(const TextView *view, size_t *start, size_t *end);
void text_view_scroll_to_selection(TextView *view); // 让光标显示出来

void text_view_set_font(TextView *view, float size, FontWeight weight); // 默认为 13 号常规体
void text_view_set_line_spacing(TextView *view, float line_spacing);    // 两行之间增加的距离，默认为 0
void text_view_set_editable(TextView *view, bool editable);
void text_view_set_selectable(TextView *view, bool selectable);
void text_view_set_text_color(TextView *view, SDL_Color text_color);
void text_view_set_caret_color(TextView *view, SDL_Color caret_color); // a 为 0 时跟随系统的强调色，selection_color 也一样
void text_view_set_selection_color(TextView *view, SDL_Color selection_color);
bool text_view_set_placeholder(TextView *view, const char *text); // 没有内容时显示的提示，会复制，NULL 为清空
static inline const char *text_view_get_placeholder(const TextView *view) { return view->placeholder_storage; }

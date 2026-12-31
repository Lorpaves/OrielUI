#pragma once
#include "Control.h"
#include "Label.h"
#include "View/View.h"

typedef struct TextField TextField;

// 在输入框的基础上实现新的控件时重写的方法，由 SearchField、ComboBox 和 SecureTextField 使用，都可以省略。
// 里面可以销毁输入框。应用使用下面的 on_change 和 on_submit。
typedef struct TextFieldBehavior {
	bool hides_text; // 每个字显示为一个圆点，不能拷贝和剪切，也不能按词选择和移动
	void (SDLCALL *text_did_change)(TextField *field); // 用户改变内容之后，在 on_change 之前调用
	bool (SDLCALL *did_submit)(TextField *field);      // 按下回车，在 on_submit 之前调用。返回 true 时不再触发默认按钮
} TextFieldBehavior;

// 单行输入框。默认外观、光标和键盘操作与 macOS 的输入框一致，支持输入法、复制粘贴和撤销。
// 大小、背景、圆角修改 base，默认占满可用的宽度。文字颜色用 text_field_set_text_color，字体用 label_set_font 修改 label，它只用来绘制，text 由输入框管理。
// 点击或按 Tab 后开始输入，也可以用 view_become_first_responder 主动设置。
// 右键菜单默认为剪切、拷贝、粘贴和全选，设置 base.menu 后使用自己的。
typedef struct TextField {
	View base;
	Label label;
	const char *text;  // 当前内容，不会为 NULL，用 text_field_set_text 修改。正在组字时包括未确定的文字
	char *placeholder_storage; // 由 text_field_set_placeholder 管理
	SDL_Color placeholder_color, border_color; // 边框画在边缘之外，宽 1
	SDL_Color caret_color, selection_color;    // 默认透明，表示跟随系统的强调色
	bool enabled;      // 默认开启
	ControlSize control_size; // 用 text_field_set_control_size 修改

	// 以下回调里可以增删视图，也可以释放输入框自己。
	void (SDLCALL *on_change)(TextField *field); // 用户改变了内容，输入法确定之后才调用
	// 按下回车。没有设置时，回车用来触发默认按钮。之后与 NSTextField 相同，全选文字，可以继续输入，
	// 除非其中换到了另一个视图，如 view_become_first_responder(&next->base)。
	void (SDLCALL *on_submit)(TextField *field);
	void *userdata;    // 供回调使用

	// 光标和选中范围，以字节为单位。anchor 为开始选择的位置，两者相同时没有选中。
	size_t length, capacity, caret, anchor;
	size_t mark_start, mark_length;     // 正在组字的范围
	size_t clause_start, clause_length; // 其中正在选字的范围
	float scroll;          // 内容比输入框长时，向左移动的距离
	bool shows_start;      // 全选之后从头显示，直到移动光标

	bool selecting;        // 正在用鼠标或手指选择
	bool pending;          // 手指按下，还不知道是点击、选择还是滚动
	bool keeps_selection;  // 这次成为第一响应者时不全选
	int clicks;            // 双击按词选择，三击全选
	size_t word_start, word_end; // 双击选中的词，拖动时始终包括它
	float pointer_x;
	Uint64 scroll_time;    // 拖到边缘之外时，下一次移动的时间

	Uint64 blink_start;    // 光标从这时开始闪烁
	float caret_alpha;
	SDL_WindowID window;   // 最近一次绘制所在的窗口
	struct TextHistory *history; // 撤销记录
	const TextFieldBehavior *behavior; // 普通的输入框为 NULL
} TextField;

// text 为初始内容，会复制一份，可以为 NULL。
TextField *text_field_create(const char *text);
static inline View *text_field_as_view(TextField *control) { return control ? &control->base : NULL; }
bool text_field_init(TextField *field, const char *text);
void text_field_deinit(TextField *field);

// 替换全部内容，光标移到末尾，清空撤销记录。不会调用 on_change。
bool text_field_set_text(TextField *field, const char *text);
// 复制没有内容时显示的提示。传 NULL 清空。
bool text_field_set_placeholder(TextField *field, const char *text);
static inline const char *text_field_get_placeholder(const TextField *field) { return field->placeholder_storage; }
// 与 NSTextField 相同，CONTROL_SIZE_LARGE 和 CONTROL_SIZE_EXTRA_LARGE 只有圆角更大。同时改变字号、最小高度和圆角。
void text_field_set_control_size(TextField *field, ControlSize size);
void text_field_set_enabled(TextField *field, bool enabled);
void text_field_set_text_color(TextField *field, SDL_Color text_color);
void text_field_set_placeholder_color(TextField *field, SDL_Color placeholder_color);
void text_field_set_border_color(TextField *field, SDL_Color border_color);
void text_field_set_caret_color(TextField *field, SDL_Color caret_color); // a 为 0 时跟随系统的强调色，selection_color 也一样
void text_field_set_selection_color(TextField *field, SDL_Color selection_color);
// 选中 [start, end)，光标位于 end。以字节为单位，超出范围时停在末尾。
void text_field_select(TextField *field, size_t start, size_t end);

// MARK: ---实现新的控件---
// 第一个成员为 TextField，复制以下两项再替换其中的方法，见 view_class_inherit，并设置 behavior。
extern const ViewClass text_field_class;
extern const ViewResponder text_field_responder;
// 调用 method，里面可能销毁 field。返回它是否仍然存在，method 可以为 NULL。
bool text_field_perform(TextField *field, void (SDLCALL *method)(TextField *field));
// 把 suffix 接在末尾并选中，继续输入时会替换它，用于自动补全。与之前的输入算作一步，不会调用 on_change。
bool text_field_append_completion(TextField *field, const char *suffix);

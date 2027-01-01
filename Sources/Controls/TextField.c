#include "TextField.h"
#include "ControlText.h"
#include "TextEditing.h"
#include "Platform/SystemSearch.h"
#include "Graphics/Renderer.h"
#include "Platform/SystemFocus.h"
#include "View/Cursor.h"
#include <float.h>
#include <stdlib.h>

// 以下从 macOS 27 的 NSTextField 和 NSSecureTextField 的图层和字体中读取。
typedef struct Metrics {
	float height, corner_radius, font_size;
	float dot_advance, dot_size; // 密码的圆点
} Metrics;

static const Metrics metrics[CONTROL_SIZE_COUNT] = {
	[CONTROL_SIZE_REGULAR] = {24, 6, 13, 8.11f, 5.54f}, [CONTROL_SIZE_SMALL] = {22, 5, 11, 6.99f, 4.68f}, [CONTROL_SIZE_MINI] = {19, 4, 9, 5.84f, 3.83f},
	[CONTROL_SIZE_LARGE] = {24, 7, 13, 8.11f, 5.54f}, [CONTROL_SIZE_EXTRA_LARGE] = {24, 9, 13, 8.11f, 5.54f}
};

#define PADDING_X 6.0f
#define PADDING_Y 4.0f

#define MIN_WIDTH 40.0f       // 以下按观感选取
#define DEFAULT_WIDTH 160.0f
#define DISABLED_OPACITY 0.3f
#define SCROLL_INTERVAL SDL_MS_TO_NS(30) // 拖到边缘之外时，每隔多久移动一个字

// MARK: ---History---
enum { HISTORY_LIMIT = 100 };

typedef enum EditKind { EDIT_NONE, EDIT_TYPE, EDIT_DELETE, EDIT_OTHER } EditKind;

typedef struct Snapshot {
	char *text;
	size_t caret, anchor;
} Snapshot;

typedef struct SnapshotStack {
	Snapshot items[HISTORY_LIMIT];
	int count;
} SnapshotStack;

typedef struct TextHistory {
	SnapshotStack undo, redo;
	EditKind last; // 连续输入或连续删除合并为一步
} TextHistory;

static void clear_stack(SnapshotStack *stack) {
	while (stack->count) SDL_free(stack->items[--stack->count].text);
}

static bool push_snapshot(SnapshotStack *stack, const TextField *field) {
	char *text = SDL_strdup(field->text);
	if (!text) return false;
	if (stack->count == HISTORY_LIMIT) {
		SDL_free(stack->items[0].text);
		SDL_memmove(stack->items, stack->items + 1, (HISTORY_LIMIT - 1) * sizeof(Snapshot));
		stack->count--;
	}
	stack->items[stack->count++] = (Snapshot){text, field->caret, field->anchor};
	return true;
}

// 在修改之前调用。
static void record(TextField *field, EditKind kind) {
	if (!field->history) field->history = SDL_calloc(1, sizeof(TextHistory));
	TextHistory *history = field->history;
	if (!history || (kind != EDIT_OTHER && kind == history->last)) return;
	push_snapshot(&history->undo, field);
	clear_stack(&history->redo);
	history->last = kind;
}

// 移动光标之后，接着输入的内容算作新的一步。
static void end_step(TextField *field) {
	if (field->history) field->history->last = EDIT_NONE;
}

// 组字取消后内容没有变化，去掉开始时的记录。
static void drop_unchanged(TextField *field) {
	SnapshotStack *undo = field->history ? &field->history->undo : NULL;
	if (undo && undo->count && SDL_strcmp(undo->items[undo->count - 1].text, field->text) == 0)
		SDL_free(undo->items[--undo->count].text);
}

static void destroy_history(TextField *field) {
	if (!field->history) return;
	clear_stack(&field->history->undo);
	clear_stack(&field->history->redo);
	SDL_free(field->history);
	field->history = NULL;
}

// MARK: ---Layout---
// 没有内容时显示提示，此时返回 NULL。
static TextLayout *get_layout(TextField *field) {
	if (!label_set_text(&field->label, field->length ? field->text : field->placeholder_storage)) return NULL;
	label_wrap_lines(&field->label, 1e6f);
	return field->length ? field->label.layout : NULL;
}

static float get_line_height(const TextField *field) {
	return field->label.font ? (float)TTF_GetFontLineSkip(field->label.font) : 0;
}

static bool hides_text(const TextField *field) {
	return field->behavior && field->behavior->hides_text;
}

// 自己改过字号时，圆点按比例变化。
static float get_dot_scale(const TextField *field) {
	return field->label.font ? TTF_GetFontSize(field->label.font) / metrics[field->control_size].font_size : 1;
}

static float get_dot_advance(const TextField *field) {
	return metrics[field->control_size].dot_advance * get_dot_scale(field);
}

// offset 之前有几个字。
static int count_characters(const TextLayout *layout, size_t offset) {
	int count = 0;
	for (size_t at = 0, next; at < offset; at = next, count++) {
		next = text_layout_step(layout, at, false);
		if (next <= at) break;
	}
	return count;
}

// 以下与 TextLayout 中的方法相同，显示为圆点时每个字的宽度都相同，看不出是什么字。
static float get_text_x(const TextField *field, TextLayout *layout, size_t offset) {
	return hides_text(field) ? (float)count_characters(layout, offset) * get_dot_advance(field) : text_layout_get_x(layout, offset);
}

static float get_text_width(const TextField *field, TextLayout *layout) {
	return hides_text(field) ? get_text_x(field, layout, field->length) : text_layout_get_width(layout);
}

static size_t get_text_offset(const TextField *field, TextLayout *layout, float x) {
	if (!hides_text(field)) return text_layout_get_offset(layout, x);
	size_t offset = 0;
	for (int index = (int)SDL_floorf(x / get_dot_advance(field) + 0.5f); index > 0 && offset < field->length; index--) offset = text_layout_step(layout, offset, false);
	return offset;
}

static int get_text_spans(const TextField *field, TextLayout *layout, size_t start, size_t end, TextSpan *spans, int max) {
	if (!hides_text(field)) return text_layout_get_spans(layout, start, end, spans, max);
	if (max < 1 || start >= end) return 0;
	spans[0] = (TextSpan){get_text_x(field, layout, start), get_text_x(field, layout, end)};
	return 1;
}

static float get_visible_width(const TextField *field) {
	return SDL_max(0, field->base.width - field->base.padding.left - field->base.padding.right);
}

// 内容开头的横坐标，与 base.x 使用同一坐标。
static float get_origin(TextField *field, TextLayout *layout) {
	float extra = get_visible_width(field) - (layout ? get_text_width(field, layout) : 0);
	const bool right_to_left = layout && !hides_text(field) && text_layout_starts_right_to_left(layout);
	float aligned = extra > 0 ? extra * (right_to_left ? SDL_max(field->base.alignment_x, 1 - field->base.alignment_x) : field->base.alignment_x) : 0; // 从右向左的文字靠右
	return field->base.x + field->base.padding.left + aligned - field->scroll;
}

// 滚动最短的距离，让光标可见。内容变短后不在末尾留空。
static void reveal_caret(TextField *field) {
	TextLayout *layout = get_layout(field);
	float visible = get_visible_width(field), width = layout ? get_text_width(field, layout) : 0;
	if (!field->base.is_first_responder || width <= visible || field->shows_start) {
		// 显示开头，从右向左时在右边。
		field->scroll = layout && width > visible && !hides_text(field) && text_layout_starts_right_to_left(layout) ? width - visible : 0;
		return;
	}
	float x = get_text_x(field, layout, field->caret);
	field->scroll = SDL_clamp(field->scroll, x - visible, x);
	field->scroll = SDL_clamp(field->scroll, 0, width - visible);
}

static size_t get_offset_at(TextField *field, float x) {
	TextLayout *layout = get_layout(field);
	return layout ? get_text_offset(field, layout, x - get_origin(field, layout)) : 0;
}

// 使用标准的字号时，高度与字体无关，在不同的系统上都相同。
static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)width;
	(void)height;
	const TextField *field = TO_VIEW(view, TextField);
	bool enlarged = get_dot_scale(field) > 1;
	return (Size){.width = DEFAULT_WIDTH, .height = enlarged ? get_line_height(field) : view->min_height - view->padding.top - view->padding.bottom};
}

static float SDLCALL get_min_width(View *view) {
	(void)view;
	return MIN_WIDTH;
}

// MARK: ---Word---
static TextWord find_word(const TextField *field, size_t offset, bool backward) {
	return text_find_word(field->text, field->length, offset, backward);
}

static size_t step_character(TextField *field, size_t offset, bool backward) {
	TextLayout *layout = get_layout(field);
	return layout ? text_layout_step(layout, offset, backward) : 0;
}

// 按词移动：向右停在词尾，向左停在词首。看不见内容时每次移动一个字，与 NSSecureTextField 相同。
static size_t step_word(TextField *field, size_t offset, bool backward) {
	if (hides_text(field)) return step_character(field, offset, backward);
	TextWord word = find_word(field, offset, backward);
	if (word.found) return backward ? word.start : word.end;
	return backward ? 0 : field->length;
}

// 双击选中的范围：一个词，或者词以外的一个字符。
static void find_word_at(TextField *field, size_t offset, size_t *start, size_t *end) {
	if (hides_text(field)) {
		*start = 0;
		*end = field->length;
		return;
	}
	TextWord word = find_word(field, offset, false);
	*start = offset;
	*end = step_character(field, offset, false);
	if (word.found && word.start <= offset) {
		*start = word.start;
		*end = word.end;
	} else if (*end == offset && offset) {
		// 点击在末尾之后，选中最后一个词。
		*start = step_character(field, offset, true);
		word = find_word(field, offset, true);
		if (word.found && word.end == offset) *start = word.start;
	}
}

// MARK: ---Edit---
static size_t get_start(const TextField *field) {
	return SDL_min(field->caret, field->anchor);
}

static size_t get_end(const TextField *field) {
	return SDL_max(field->caret, field->anchor);
}

static bool has_selection(const TextField *field) {
	return field->caret != field->anchor;
}

// 光标移动或内容改变后，重新从显示的状态开始闪烁。
static void reset_caret(TextField *field) {
	field->blink_start = SDL_GetTicksNS();
	field->caret_alpha = 1;
	field->shows_start = false;
	reveal_caret(field);
}

// 与 selectText: 相同，全选并从头显示。
static void select_text(TextField *field) {
	field->anchor = 0;
	field->caret = field->length;
	reset_caret(field);
	field->shows_start = true;
	reveal_caret(field);
}

static void move_caret(TextField *field, size_t offset, bool extend) {
	field->caret = offset;
	if (!extend) field->anchor = offset;
	end_step(field);
	reset_caret(field);
}

static bool reserve(TextField *field, size_t length) {
	if (length < field->capacity) return true;
	size_t capacity = SDL_max(32, SDL_max(length + 1, field->capacity * 2));
	char *text = SDL_realloc(field->capacity ? (char *)field->text : NULL, capacity);
	if (!text) return false;
	if (!field->capacity) *text = 0;
	field->text = text;
	field->capacity = capacity;
	return true;
}

// 只有一行，换行和制表符换成空格，\r\n 只算一个。返回写入的字节数，out 为 NULL 时只计算。
static size_t copy_single_line(char *out, const char *text) {
	size_t count = 0;
	for (; *text; text++) {
		if (*text == '\r' && text[1] == '\n') continue;
		char c = *text;
		if (c == '\r' || c == '\n' || c == '\t') c = ' ';
		else if ((Uint8)c < 0x20 || c == 0x7F) continue; // 其他控制符没有意义
		if (out) out[count] = c;
		count++;
	}
	return count;
}

// 把 [start, end) 换成 text，光标移到它后面。
static bool replace_range(TextField *field, size_t start, size_t end, const char *text) {
	size_t count = copy_single_line(NULL, text), length = field->length - (end - start) + count;
	if (!reserve(field, length)) return false;
	char *buffer = (char *)field->text;
	SDL_memmove(buffer + start + count, buffer + end, field->length - end + 1);
	copy_single_line(buffer + start, text);
	field->length = length;
	field->caret = field->anchor = start + count;
	return true;
}

// 正在执行回调的输入框，回调中销毁后 field 为 NULL。可以嵌套。
typedef struct FieldGuard {
	TextField *field;
	struct FieldGuard *outer;
} FieldGuard;
static FieldGuard *guards;

bool text_field_perform(TextField *field, void (SDLCALL *method)(TextField *field)) {
	FieldGuard guard = {field, guards};
	guards = &guard;
	if (method) method(field);
	guards = guard.outer;
	return guard.field != NULL;
}

// 里面可能释放 field，之后不能再使用。
static void send_change(TextField *field) {
	if (text_field_perform(field, field->behavior ? field->behavior->text_did_change : NULL) && field->on_change) field->on_change(field);
}

static bool insert_text(TextField *field, const char *text, EditKind kind) {
	if (!*text && !has_selection(field)) return false;
	record(field, has_selection(field) ? EDIT_OTHER : kind);
	bool ok = replace_range(field, get_start(field), get_end(field), text);
	if (field->history) field->history->last = kind;
	reset_caret(field);
	return ok;
}

// 没有选中时，删除光标到 offset 之间的内容。
static bool delete_to(TextField *field, size_t offset) {
	if (!has_selection(field)) {
		if (offset == field->caret) return false;
		record(field, EDIT_DELETE);
		replace_range(field, SDL_min(offset, field->caret), SDL_max(offset, field->caret), "");
	} else {
		record(field, EDIT_OTHER);
		replace_range(field, get_start(field), get_end(field), "");
	}
	reset_caret(field);
	return true;
}

static bool restore(TextField *field, bool redo) {
	TextHistory *history = field->history;
	if (!history) return false;
	SnapshotStack *from = redo ? &history->redo : &history->undo, *to = redo ? &history->undo : &history->redo;
	if (!from->count || !push_snapshot(to, field)) return false;
	Snapshot snapshot = from->items[--from->count];
	replace_range(field, 0, field->length, snapshot.text);
	field->caret = SDL_min(snapshot.caret, field->length);
	field->anchor = SDL_min(snapshot.anchor, field->length);
	SDL_free(snapshot.text);
	end_step(field);
	reset_caret(field);
	return true;
}

static bool copy_selection(const TextField *field) {
	size_t start = get_start(field);
	return has_selection(field) && text_copy_to_clipboard(field->text + start, get_end(field) - start);
}

static bool paste(TextField *field) {
	char *text = SDL_GetClipboardText();
	bool ok = text && *text && insert_text(field, text, EDIT_OTHER);
	SDL_free(text);
	return ok;
}

// 保留组字中的内容，让输入法重新开始。
static void finish_composition(TextField *field) {
	if (!field->mark_length) return;
	field->mark_length = field->clause_length = 0;
	SDL_Window *window = SDL_GetWindowFromID(field->window);
	if (window) SDL_ClearComposition(window);
}

// MARK: ---Key---
typedef struct Movement {
	bool matches;
	size_t offset;
} Movement;

// 移动光标的按键，返回新的位置。删除也使用同样的规则。
static Movement get_movement(TextField *field, SDL_Keycode key, SDL_Keymod mod) {
	bool command = mod & SDL_KMOD_GUI, word = mod & WORD_MOD;
	size_t caret = field->caret;
	switch (key) {
		case SDLK_LEFT:
		case SDLK_BACKSPACE:
			if (command) return (Movement){true, 0};
			return (Movement){true, word ? step_word(field, caret, true) : step_character(field, caret, true)};
		case SDLK_RIGHT:
		case SDLK_DELETE:
			if (command) return (Movement){true, field->length};
			return (Movement){true, word ? step_word(field, caret, false) : step_character(field, caret, false)};
		case SDLK_UP:
		case SDLK_HOME: return (Movement){true, 0};
		case SDLK_DOWN:
		case SDLK_END: return (Movement){true, field->length};
	}
#ifdef SDL_PLATFORM_APPLE
	// macOS 所有输入框都支持的 Ctrl 组合键。
	if ((mod & SDL_KMOD_CTRL) && !(mod & (SDL_KMOD_GUI | SDL_KMOD_ALT))) {
		switch (key) {
			case SDLK_A: return (Movement){true, 0};
			case SDLK_E: return (Movement){true, field->length};
			case SDLK_B:
			case SDLK_H: return (Movement){true, step_character(field, caret, true)};
			case SDLK_F:
			case SDLK_D: return (Movement){true, step_character(field, caret, false)};
			case SDLK_K: return (Movement){true, field->length};
		}
	}
#endif
	return (Movement){0};
}

static bool is_deletion(SDL_Keycode key, SDL_Keymod mod) {
	if (key == SDLK_BACKSPACE || key == SDLK_DELETE) return true;
#ifdef SDL_PLATFORM_APPLE
	return (mod & SDL_KMOD_CTRL) && (key == SDLK_H || key == SDLK_D || key == SDLK_K);
#else
	(void)mod;
	return false;
#endif
}

// 与 NSTextView 的 validateUserInterfaceItem: 相同。
// 选中的文字，用完后 SDL_free。没有选中时为 NULL。
static char *create_selected(const TextField *field) {
	return has_selection(field) ? SDL_strndup(field->text + get_start(field), get_end(field) - get_start(field)) : NULL;
}

static CommandState SDLCALL validate_command(View *view, Command command, MenuItem *item) {
	const TextField *field = TO_VIEW(view, TextField);
	if (command == COMMAND_SEARCH_WEB) {
		char *selected = hides_text(field) ? NULL : create_selected(field);
		const CommandState state = text_validate_search(selected, item);
		SDL_free(selected);
		return state;
	}
	const struct TextHistory *history = field->history;
	bool valid = false;
	switch (command) {
		case COMMAND_UNDO: valid = history && history->undo.count; break;
		case COMMAND_REDO: valid = history && history->redo.count; break;
		case COMMAND_CUT:
		case COMMAND_COPY: valid = has_selection(field) && !hides_text(field); break;
		case COMMAND_DELETE: valid = has_selection(field); break;
		case COMMAND_PASTE:
		case COMMAND_PASTE_AND_MATCH_STYLE: valid = SDL_HasClipboardText(); break;
		case COMMAND_SELECT_ALL: valid = true; break;
		default: return COMMAND_UNHANDLED;
	}
	return valid && field->enabled ? COMMAND_ENABLED : COMMAND_DISABLED;
}

static void SDLCALL perform_command(View *view, Command command) {
	TextField *field = TO_VIEW(view, TextField);
	bool changed = false;
	finish_composition(field);
	if (command == COMMAND_SEARCH_WEB) {
		char *selected = create_selected(field);
		if (selected) system_search_perform(selected);
		SDL_free(selected);
		return;
	}
	if (command == COMMAND_UNDO || command == COMMAND_REDO) changed = restore(field, command == COMMAND_REDO);
	if (command == COMMAND_COPY || command == COMMAND_CUT) copy_selection(field);
	if (command == COMMAND_CUT || command == COMMAND_DELETE) changed = delete_to(field, field->caret);
	if (command == COMMAND_PASTE || command == COMMAND_PASTE_AND_MATCH_STYLE) changed = paste(field);
	if (command == COMMAND_SELECT_ALL) text_field_select(field, 0, field->length);
	view_set_needs_display(view);
	if (changed) send_change(field);
}

// 顺序与 NSTextField 的 textDidEndEditing: 相同：先提交，没有设置时触发默认按钮。之后仍然是第一响应者时全选，继续输入。
static void submit(TextField *field, const KeyPress *press) {
	View *view = &field->base, *root = view;
	while (root->parent) root = root->parent;
	FieldGuard guard = {field, guards};
	guards = &guard;
	end_step(field);
	view_set_needs_display(view);
	bool handled = field->behavior && field->behavior->did_submit && field->behavior->did_submit(field);
	if (guard.field && field->on_submit) field->on_submit(field);
	else if (guard.field && !handled) view_perform_key_equivalent(root, press);
	guards = guard.outer;
	if (guard.field && view->is_first_responder) select_text(field);
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	TextField *field = TO_VIEW(view, TextField);
	if (!(press->modifiers & COMMAND_MOD)) cursor_set_hidden_until_mouse_moves(true); // 与 NSTextView 相同
	if (field->mark_length) return true; // 组字时按键由输入法处理
	bool changed = false;
	Movement movement = get_movement(field, press->key, press->modifiers);
	if (movement.matches && is_deletion(press->key, press->modifiers)) {
		changed = delete_to(field, movement.offset);
	} else if (movement.matches) {
		bool shift = press->modifiers & SDL_KMOD_SHIFT;
		bool plain = (press->key == SDLK_LEFT || press->key == SDLK_RIGHT) && !(press->modifiers & (WORD_MOD | SDL_KMOD_GUI));
		// 有选中时，左右键先移到选中范围的两端。
		if (!shift && plain && has_selection(field)) movement.offset = press->key == SDLK_LEFT ? get_start(field) : get_end(field);
		move_caret(field, movement.offset, shift);
	} else if (press->modifiers & COMMAND_MOD) {
		Command command = text_get_command(press);
		if (!command) return false;
		if (validate_command(view, command, NULL) == COMMAND_ENABLED) perform_command(view, command);
		return true;
	} else if (press->key == SDLK_RETURN || press->key == SDLK_KP_ENTER) {
		submit(field, press); // 之后不能再使用 field，可能已经销毁
		return true;
	} else if (press->key < SDLK_SPACE || press->key & (SDLK_SCANCODE_MASK | SDLK_EXTENDED_MASK)) {
		return false; // Tab、Esc 和功能键
	}
	// 普通字符随后以文字的形式收到，这里只是不让它们触发快捷键。
	view_set_needs_display(view);
	if (changed) send_change(field);
	return true;
}

static void SDLCALL set_marked_text(View *view, const char *text, int start, int length) {
	TextField *field = TO_VIEW(view, TextField);
	if (!field->mark_length && !*text) return;
	if (!field->mark_length) {
		record(field, EDIT_OTHER);
		replace_range(field, get_start(field), get_end(field), "");
		field->mark_start = field->caret;
	}
	size_t before = field->length - field->mark_length;
	if (!replace_range(field, field->mark_start, field->mark_start + field->mark_length, text)) return;
	field->mark_length = field->length - before;
	size_t offset = start >= 0 ? text_get_bytes(text, start) : field->mark_length;
	size_t clause = start >= 0 && length > 0 ? text_get_bytes(text + offset, length) : 0;
	field->clause_start = field->mark_start + SDL_min(offset, field->mark_length);
	field->clause_length = SDL_min(clause, field->mark_start + field->mark_length - field->clause_start);
	field->caret = field->anchor = field->clause_start + field->clause_length;
	if (!field->mark_length) drop_unchanged(field);
	reset_caret(field);
	view_set_needs_display(view);
}

static void SDLCALL insert_typed_text(View *view, const char *text) {
	TextField *field = TO_VIEW(view, TextField);
	if (field->mark_length) {
		// 组字之前已经记录，算作一步。
		replace_range(field, field->mark_start, field->mark_start + field->mark_length, text);
		field->mark_length = field->clause_length = 0;
		end_step(field);
	} else if (!insert_text(field, text, EDIT_TYPE)) {
		return;
	}
	reset_caret(field);
	view_set_needs_display(view);
	send_change(field);
}

// MARK: ---Pointer---
#define SELECT_DISTANCE 10.0f // 手指横向移动多远才开始选择

static void select_to(TextField *field, float x) {
	size_t offset = get_offset_at(field, x);
	if (field->clicks == 1) {
		field->caret = offset;
	} else if (field->clicks == 2) {
		// 按词扩大范围，始终包括最初的词。
		size_t start, end;
		find_word_at(field, offset, &start, &end);
		bool backward = offset < field->word_start;
		field->anchor = backward ? field->word_end : field->word_start;
		field->caret = backward ? start : SDL_max(offset > field->word_end ? end : 0, field->word_end);
	}
	reset_caret(field);
}

// 在 pointer_x 处开始选择。
static void begin_selecting(TextField *field, const Touch *touch) {
	View *view = &field->base;
	finish_composition(field);
	field->pending = false;
	field->selecting = true;
	field->clicks = SDL_clamp(touch->tap_count, 1, 3);
	size_t offset = get_offset_at(field, field->pointer_x);
	bool extend = view->is_first_responder && touch->modifiers & SDL_KMOD_SHIFT;
	end_step(field);
	if (field->clicks == 1) {
		field->caret = offset;
		if (!extend) field->anchor = offset;
	} else if (field->clicks == 2) {
		// 点击在字的右半边时，光标位置已经是下一个字，按点击处的字选词。
		TextLayout *layout = get_layout(field);
		if (layout && offset && get_text_x(field, layout, offset) > field->pointer_x - get_origin(field, layout))
			offset = text_layout_step(layout, offset, true);
		find_word_at(field, offset, &field->word_start, &field->word_end);
		field->anchor = field->word_start;
		field->caret = field->word_end;
	} else {
		field->anchor = 0;
		field->caret = field->length;
	}
	reset_caret(field);
	view_become_first_responder(view);
	view_set_needs_display(view);
}

static bool SDLCALL touch_began(View *view, Touch *touch) {
	TextField *field = TO_VIEW(view, TextField);
	if (!field->enabled) return true; // 仍然挡住后面的视图
	field->pointer_x = touch_get_location(touch, view).x;
	if (touch->type == TOUCH_DIRECT) field->pending = true; // 可能只是滚动，点击在离开时才算
	else begin_selecting(field, touch);
	return true;
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	TextField *field = TO_VIEW(view, TextField);
	float x = touch_get_location(touch, view).x;
	if (field->pending && SDL_fabsf(x - field->pointer_x) >= SELECT_DISTANCE) begin_selecting(field, touch);
	if (!field->selecting) return;
	field->pointer_x = x;
	select_to(field, x);
	view_set_needs_display(view);
}

static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	TextField *field = TO_VIEW(view, TextField);
	(void)touch;
	field->pending = field->selecting = false;
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	TextField *field = TO_VIEW(view, TextField);
	if (field->pending && field->enabled && touch->tap_count) begin_selecting(field, touch);
	touch_cancelled(view, touch);
}

// 横向移动用来选择文字，竖向移动时可以滚动，与 NSControl 相同。
static bool SDLCALL can_cancel_tracking(View *view, const Touch *touch, bool vertical) {
	(void)touch;
	return vertical && !TO_VIEW(view, TextField)->selecting;
}

static SDL_SystemCursor SDLCALL cursor_for_location(View *view, SDL_FPoint location) {
	(void)location;
	return TO_VIEW(view, TextField)->enabled ? SDL_SYSTEM_CURSOR_TEXT : view->cursor;
}

// MARK: ---Menu---
static bool describe_menu(View *view, SystemTextMenu *menu) {
	const TextField *field = TO_VIEW(view, TextField);
	SystemTextRange *selection = SDL_malloc(sizeof *selection);
	char *text = hides_text(field) ? NULL : SDL_strdup(field->text);
	if (!selection || (!text && !hides_text(field))) {
		SDL_free(selection);
		SDL_free(text);
		return false;
	}
	*selection = (SystemTextRange){get_start(field), get_end(field) - get_start(field)};
	*menu = (SystemTextMenu){
		.text = text, .selections = selection, .selection_count = 1, .supported = TEXT_ACTIONS, .actions = text_get_available_actions(view), .editable = field->enabled, .width = 100000, // 只有一行
		.font_size = field->label.font ? TTF_GetFontSize(field->label.font) : metrics[field->control_size].font_size
	};
	return true;
}

static void perform_action(View *view, SystemTextAction action, const SystemTextChanges *changes) {
	TextField *field = TO_VIEW(view, TextField);
	if (text_perform_action(view, action) || action != SYSTEM_TEXT_ACTION_EDIT || !field->enabled || hides_text(field)) return;
	finish_composition(field);
	end_step(field);
	record(field, EDIT_OTHER); // 几处修改只需要撤销一次
	for (int i = 0; i < changes->edit_count; i++) {
		const SystemTextEdit *edit = &changes->edits[i];
		if (edit->range.start + edit->range.length > field->length || !replace_range(field, edit->range.start, edit->range.start + edit->range.length, edit->text)) break;
	}
	if (changes->selection_count) text_field_select(field, changes->selections[0].start, changes->selections[0].start + changes->selections[0].length);
	end_step(field);
	reset_caret(field);
	view_set_needs_display(view);
	send_change(field);
}

static const TextMenuSource menu_source = {.describe = describe_menu, .perform = perform_action};

// 与系统相同：点在选中的文字上时保留选择，否则选中点击处的词，再弹出菜单。
static Menu *SDLCALL menu_for_location(View *view, SDL_FPoint location) {
	TextField *field = TO_VIEW(view, TextField);
	if (!field->enabled) return view->menu;
	finish_composition(field);
	size_t offset = get_offset_at(field, location.x);
	if (!view->is_first_responder || !has_selection(field) || offset < get_start(field) || offset > get_end(field)) {
		TextLayout *layout = get_layout(field);
		if (layout && offset && get_text_x(field, layout, offset) > location.x - get_origin(field, layout)) offset = text_layout_step(layout, offset, true);
		size_t start = offset, end = offset;
		if (field->length) find_word_at(field, offset, &start, &end);
		text_field_select(field, start, end);
	}
	field->keeps_selection = !view->is_first_responder;
	view_become_first_responder(view);
	view_set_needs_display(view);
	return view->menu ? view->menu : hides_text(field) ? text_get_secure_edit_menu(&menu_source) : text_get_edit_menu(&menu_source);
}

// 选中的文字，没有选中时为光标。
static bool SDLCALL selection_anchor_rect(View *view, SDL_FRect *rect) {
	TextField *field = TO_VIEW(view, TextField);
	TextLayout *layout = get_layout(field);
	float origin = get_origin(field, layout), height = get_line_height(field);
	float start = layout ? get_text_x(field, layout, get_start(field)) : 0, end = layout ? get_text_x(field, layout, get_end(field)) : 0;
	float left = SDL_max(origin + SDL_min(start, end), view->x), right = SDL_min(origin + SDL_max(start, end), view->x + view->width);
	float inner_height = view->height - view->padding.top - view->padding.bottom;
	*rect = (SDL_FRect){left, view->y + view->padding.top + (inner_height - height) / 2, SDL_max(0, right - left), height};
	return true;
}

// 用键盘切换过来时全选，离开后从头显示。
static void SDLCALL first_responder_changed(View *view) {
	TextField *field = TO_VIEW(view, TextField);
	finish_composition(field);
	end_step(field);
	bool selects = view->is_first_responder && !field->selecting && !field->keeps_selection;
	if (!view->is_first_responder) field->selecting = false;
	field->keeps_selection = false;
	if (selects) select_text(field);
	else reset_caret(field);
}

// MARK: ---Blink---
static bool is_window_active(const TextField *field) {
	return text_window_is_active(field->window);
}

static bool SDLCALL update(View *view, Uint64 now, Uint64 *next) {
	TextField *field = TO_VIEW(view, TextField);
	if (!view->is_first_responder || !field->enabled) return false;
	bool changed = false;
	float left = view->x + view->padding.left, right = left + get_visible_width(field);
	if (field->selecting && (field->pointer_x < left || field->pointer_x > right)) {
		// 按住并拖到边缘之外时，每次多选一个字。
		if (now >= field->scroll_time) {
			size_t before = field->caret;
			field->scroll_time = now + SCROLL_INTERVAL;
			select_to(field, SDL_clamp(field->pointer_x, left - 1, right + 1));
			if (field->caret == before && field->clicks == 1) {
				field->caret = step_character(field, field->caret, field->pointer_x < left);
				reset_caret(field);
			}
			changed = field->caret != before;
		}
		view_request_update(next, field->scroll_time);
	}
	if (!is_window_active(field) || has_selection(field)) return changed;
	Uint64 elapsed = now > field->blink_start ? SDL_NS_TO_MS(now - field->blink_start) : 0, steady;
	float alpha = text_get_caret_alpha(elapsed, &steady);
	view_request_update(next, now + SDL_MS_TO_NS(steady));
	changed |= alpha != field->caret_alpha;
	field->caret_alpha = alpha;
	return changed;
}

// MARK: ---Draw---
static bool draw_rect(ViewDrawContext *ctx, SDL_FRect rect, SDL_Color color, float radius, float opacity) {
	View box = {
		.x = rect.x, .y = rect.y, .width = rect.w, .height = rect.h, .background = background_color(color),
		.corner_radius = {radius, radius, radius, radius}, .opacity = opacity
	};
	return view_draw_background(&box, ctx);
}

enum { SPAN_COUNT = 32 };
#define TEXT_SLACK 8.0f // 绘制时多留出的宽度，放得下全部内容，不会收紧字距

static bool draw_border(const TextField *field, ViewDrawContext *ctx) {
	const View *base = &field->base;
	const CornerRadii *radii = &base->corner_radius;
	View frame = {
		.x = base->x - 1, .y = base->y - 1, .width = base->width + 2, .height = base->height + 2, .opacity = 1,
		.corner_radius = {radii->top_left + 1, radii->top_right + 1, radii->bottom_left + 1, radii->bottom_right + 1},
		.border = {.width = 1, .color = field->border_color}
	};
	return !field->border_color.a || view_draw_background(&frame, ctx);
}

// 各个系统的字体中圆点的大小不同，macOS 用的字符其他系统没有，所以直接画。
static bool draw_dots(const TextField *field, TextLayout *layout, float x, float middle, ViewDrawContext *ctx) {
	const float advance = get_dot_advance(field), size = metrics[field->control_size].dot_size * get_dot_scale(field);
	for (int i = count_characters(layout, field->length) - 1; i >= 0; i--) {
		SDL_FRect rect = {x + (float)i * advance + (advance - size) / 2, middle - size / 2, size, size};
		if (!draw_rect(ctx, rect, field->label.text_color, size / 2, 1)) return false;
	}
	return true;
}

static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	TextField *field = TO_VIEW(view, TextField);
	if (!draw_border(field, ctx)) return false;
	bool on_screen = view_is_drawing_to_screen(); // 存成图片时不包括光标和选中的背景
	if (on_screen) {
		SDL_Window *window = ctx->renderer->window;
		field->window = window ? SDL_GetWindowID(window) : 0;
		reveal_caret(field); // 宽度可能已经改变
	}
	bool focused = on_screen && view->is_first_responder && field->enabled, active = focused && is_window_active(field);
	TextLayout *layout = get_layout(field);
	float origin = get_origin(field, layout), line_height = get_line_height(field);
	float inner_height = view->height - view->padding.top - view->padding.bottom;
	float top = view->y + view->padding.top + (inner_height - line_height) / 2;

	// 光标可以超出文字的范围，两侧各多留出它的宽度。
	ViewDrawContext inner = *ctx;
	float left = view->x + ctx->offset_x + view->padding.left - CARET_WIDTH;
	float right = left + get_visible_width(field) + CARET_WIDTH * 2;
	SDL_Rect area = {.x = (int)SDL_floorf(left * ctx->scale), .y = (int)SDL_floorf((view->y + ctx->offset_y) * ctx->scale)};
	area.w = (int)SDL_ceilf(right * ctx->scale) - area.x;
	area.h = (int)SDL_ceilf((view->y + ctx->offset_y + view->height) * ctx->scale) - area.y;
	if (!field->enabled) inner.opacity *= DISABLED_OPACITY;

	FocusPreferences colors = {0};
	if (focused) colors = focus_get_preferences(ctx->dark);
	float caret_x = origin + (layout ? get_text_x(field, layout, field->caret) : 0);
	if (active) {
		float start = layout && field->mark_length ? origin + get_text_x(field, layout, field->mark_start) : caret_x;
		ctx->renderer->text_input.wanted = true;
		ctx->renderer->text_input.hidden = hides_text(field);
		ctx->renderer->text_input.area = (SDL_FRect){
			SDL_min(start, caret_x) + ctx->offset_x, top + ctx->offset_y, SDL_max(1, SDL_fabsf(caret_x - start)), line_height
		};
	}
	if (!SDL_GetRectIntersection(&ctx->clip, &area, &inner.clip)) return true;

	TextSpan spans[SPAN_COUNT];
	if (focused && layout && has_selection(field)) {
		SDL_Color color = field->selection_color.a ? field->selection_color : colors.selection_color;
		if (!active) color = COLOR_UNEMPHASIZED_SELECTION;
		int count = get_text_spans(field, layout, get_start(field), get_end(field), spans, SPAN_COUNT);
		for (int i = 0; i < count; i++) {
			SDL_FRect rect = {origin + spans[i].left, top, spans[i].right - spans[i].left, line_height};
			if (!draw_rect(&inner, rect, color, 0, 1)) return false;
		}
	}

	Label text = field->label;
	if (!layout) text.text_color = field->placeholder_color;
	const float width = text.line_nums ? text.lines[0].width : 0;
	const bool right_to_left = text.line_nums && text.lines[0].right_to_left; // 提示的方向由它自己决定
	text.base.x = (!layout && right_to_left ? view->x + view->padding.left + SDL_max(get_visible_width(field) - width, 0) : origin) - (right_to_left ? TEXT_SLACK : 0);
	text.base.y = top + (line_height - text.text_height) / 2;
	text.base.width = width + TEXT_SLACK;
	text.base.height = text.text_height;
	if (layout && hides_text(field)) {
		if (!draw_dots(field, layout, origin, top + line_height / 2, &inner)) return false;
	} else if (!text.base.view_class->draw_content(&text.base, &inner)) {
		return false;
	}

	if (layout && field->mark_length) {
		float bottom = text.base.y + text.lines[0].ascent + 2;
		int count = get_text_spans(field, layout, field->mark_start, field->mark_start + field->mark_length, spans, SPAN_COUNT);
		int clause = count < SPAN_COUNT ? get_text_spans(field, layout, field->clause_start,
			field->clause_start + field->clause_length, spans + count, SPAN_COUNT - count) : 0;
		for (int i = 0; i < count + clause; i++) { // 正在选字的部分更粗
			SDL_FRect rect = {origin + spans[i].left, bottom, spans[i].right - spans[i].left, i < count ? 1 : 2};
			if (!draw_rect(&inner, rect, text.text_color, 0, 1)) return false;
		}
	}
	if (!active || has_selection(field) || field->caret_alpha <= 0) return true;
	SDL_FRect caret = {caret_x - CARET_WIDTH / 2, top, CARET_WIDTH, line_height};
	return draw_rect(&inner, caret, field->caret_color.a ? field->caret_color : colors.caret_color, CARET_WIDTH / 2, field->caret_alpha);
}

// MARK: ---LifeCycle---
void text_field_select(TextField *field, size_t start, size_t end) {
	finish_composition(field);
	field->anchor = SDL_min(start, field->length);
	field->caret = SDL_min(end, field->length);
	end_step(field);
	reset_caret(field);
}

bool text_field_append_completion(TextField *field, const char *suffix) {
	size_t start = field->length;
	if (!*suffix || !replace_range(field, start, start, suffix)) return false;
	field->anchor = start;
	reset_caret(field);
	view_set_needs_display(&field->base);
	return true;
}

void text_field_set_control_size(TextField *field, ControlSize size) {
	const Metrics *m = &metrics[size];
	field->control_size = size;
	field->base.min_height = m->height;
	field->base.corner_radius = (CornerRadii){m->corner_radius, m->corner_radius, m->corner_radius, m->corner_radius};
	label_set_font(&field->label, m->font_size, FONT_WEIGHT_REGULAR);
	view_set_needs_layout(&field->base);
}

void text_field_set_enabled(TextField *field, bool enabled) {
	field->enabled = enabled;
	view_set_needs_display(&field->base);
}

void text_field_set_text_color(TextField *field, SDL_Color text_color) {
	field->label.text_color = text_color;
	view_set_needs_display(&field->base);
}

void text_field_set_placeholder_color(TextField *field, SDL_Color placeholder_color) {
	field->placeholder_color = placeholder_color;
	view_set_needs_display(&field->base);
}

void text_field_set_border_color(TextField *field, SDL_Color border_color) {
	field->border_color = border_color;
	view_set_needs_display(&field->base);
}

void text_field_set_caret_color(TextField *field, SDL_Color caret_color) {
	field->caret_color = caret_color;
	view_set_needs_display(&field->base);
}

void text_field_set_selection_color(TextField *field, SDL_Color selection_color) {
	field->selection_color = selection_color;
	view_set_needs_display(&field->base);
}

bool text_field_set_placeholder(TextField *field, const char *text) {
	if (!control_copy_text(&field->placeholder_storage, text)) return false;
	view_set_needs_display(&field->base);
	return true;
}

bool text_field_set_text(TextField *field, const char *text) {
	finish_composition(field);
	if (!replace_range(field, 0, field->length, text ? text : "")) return false;
	destroy_history(field);
	reset_caret(field);
	return true;
}

static void SDLCALL deinit_view(View *view) {
	text_field_deinit(TO_VIEW(view, TextField));
}

void text_field_deinit(TextField *field) {
	if (!field) return;
	text_close_edit_menu(&field->base);
	for (FieldGuard *guard = guards; guard; guard = guard->outer) {
		if (guard->field == field) guard->field = NULL;
	}
	label_deinit(&field->label);
	SDL_free(field->placeholder_storage);
	field->placeholder_storage = NULL;
	destroy_history(field);
	if (field->capacity) SDL_free((char *)field->text);
	field->text = "";
	field->length = field->capacity = field->caret = field->anchor = field->mark_length = 0;
}

static bool SDLCALL can_become_first_responder(const View *view) {
	return TO_VIEW(view, TextField)->enabled;
}

const ViewResponder text_field_responder = {
	.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_cancelled,
	.can_cancel_tracking = can_cancel_tracking,
	.accepts_first_mouse = view_always_accepts_first_mouse, .cursor_for_location = cursor_for_location, .press_began = press_began, .insert_text = insert_typed_text, .set_marked_text = set_marked_text,
	.can_become_first_responder = can_become_first_responder, .first_responder_changed = first_responder_changed, .menu_for_location = menu_for_location,
	.selection_anchor_rect = selection_anchor_rect, .validate_command = validate_command, .perform_command = perform_command
};

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	const TextField *field = TO_VIEW(view, TextField);
	element->role = ACCESSIBILITY_ROLE_TEXT_FIELD;
	element->label = text_field_get_placeholder(field);
	element->text = hides_text(field) ? NULL : field->text;
	element->enabled = field->enabled;
}

static void SDLCALL get_accessibility_selection(const View *view, size_t *start, size_t *end) {
	const TextField *field = TO_VIEW(view, TextField);
	*start = get_start(field);
	*end = get_end(field);
}

static void SDLCALL set_accessibility_selection(View *view, size_t start, size_t end) {
	TextField *field = TO_VIEW(view, TextField);
	text_field_select(field, SDL_min(start, field->length), SDL_min(end, field->length));
}

static SDL_FRect SDLCALL get_accessibility_rect(View *view, size_t start, size_t end) {
	TextField *field = TO_VIEW(view, TextField);
	TextLayout *layout = get_layout(field);
	const float origin = get_origin(field, layout), height = get_line_height(field), inner_height = view->height - view->padding.top - view->padding.bottom;
	const float from = layout ? get_text_x(field, layout, SDL_min(start, field->length)) : 0, to = layout ? get_text_x(field, layout, SDL_min(end, field->length)) : 0;
	return (SDL_FRect){origin + SDL_min(from, to), view->y + view->padding.top + (inner_height - height) / 2, SDL_fabsf(to - from), height};
}

static const AccessibilityText accessibility_text = {get_accessibility_selection, set_accessibility_selection, get_accessibility_rect};

const ViewClass text_field_class = {
	.accessibility_text = &accessibility_text,
	.fitting_size = fitting_size, .get_min_width = get_min_width,
	.draw_content = draw_content, .get_drawn_bounds = view_draws_nearby, .update = update, .get_accessibility = get_accessibility, .deinit = deinit_view
};

bool text_field_init(TextField *field, const char *text) {
	*field = (TextField){
		.enabled = true, .placeholder_color = COLOR_PLACEHOLDER_TEXT,
		.border_color = color_create_dynamic((SDL_Color){0, 0, 0, 20}, (SDL_Color){255, 255, 255, 12}), .caret_alpha = 1
	};
	View *base = &field->base;
	view_init(base);
	base->view_class = &text_field_class;
	base->responder = &text_field_responder;
	base->sizing_rule_horizontal = SIZING_RULE_GROW;
	base->padding = (EdgeInset){.top = PADDING_Y, .bottom = PADDING_Y, .left = PADDING_X, .right = PADDING_X};
	base->background = background_color(color_create_dynamic((SDL_Color){255, 255, 255, 217}, (SDL_Color){22, 22, 22, 217}));
	base->focus_rule = FOCUS_ALWAYS;
	label_init(&field->label, NULL);
	text_field_set_control_size(field, CONTROL_SIZE_REGULAR);
	field->label.text_color = COLOR_LABEL;
	field->label.max_lines = 1;
	if (reserve(field, 0)) return text_field_set_text(field, text);
	field->text = "";
	return false;
}

TextField *text_field_create(const char *text) {
	TextField *field = calloc(1, sizeof(TextField));
	if (!field) return NULL;
	if (!text_field_init(field, text)) {
		text_field_deinit(field);
		free(field);
		return NULL;
	}
	view_manage_allocation(&field->base);
	return field;
}

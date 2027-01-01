#include "TextView.h"
#include "ControlDraw.h"
#include "ControlText.h"
#include "TextDocument.h"
#include "TextEditing.h"
#include "Graphics/Renderer.h"
#include "Platform/SystemFocus.h"
#include "View/Cursor.h"
#include "View/TextDraw.h"
#include <float.h>
#include <stdlib.h>

#define PADDING 5.0f          // 与 NSTextContainer 的 lineFragmentPadding 相同
#define FONT_SIZE 13.0f
#define DEFAULT_WIDTH 200.0f
#define MIN_WIDTH 40.0f       // 与 TextField 相同
#define PAGE_OVERLAP 10.0f    // 翻页之后仍然看得见的一段，与 NSScrollView 的 verticalPageScroll 相同
#define SELECT_DISTANCE 10.0f // 手指横向移动多远才开始选择
#define SCROLL_TIME 0.05      // 拖到边缘之外时，每隔这么多秒滚动到指针的位置，与 NSTextView 相同

static TextView *to_text(const View *view) {
	return TO_VIEW(view, TextView);
}

static TextView *from_content(const View *content) {
	return (TextView *)((char *)content - offsetof(TextView, content));
}

static size_t get_start(const TextView *view) {
	return SDL_min(view->caret, view->anchor);
}

static size_t get_end(const TextView *view) {
	return SDL_max(view->caret, view->anchor);
}

static bool has_selection(const TextView *view) {
	return view->caret != view->anchor;
}

// MARK: ---回调---
// 正在执行回调的输入框，回调中销毁后 view 为 NULL。可以嵌套。
typedef struct ViewGuard {
	TextView *view;
	struct ViewGuard *outer;
} ViewGuard;
static ViewGuard *guards;

// 处理完一次输入之后调用，里面可能销毁 view，之后不能再使用。
static void finish_event(TextView *view) {
	ViewGuard guard = {view, guards};
	const bool changed = view->changed;
	guards = &guard;
	view->changed = false;
	view_set_needs_display(&view->base);
	if (changed && view->on_change) view->on_change(view);
	if (guard.view && (view->caret != view->reported_caret || view->anchor != view->reported_anchor)) {
		view->reported_caret = view->caret;
		view->reported_anchor = view->anchor;
		if (view->on_selection_change) view->on_selection_change(view);
	}
	guards = guard.outer;
}

static bool should_change(TextView *view, size_t start, size_t end, const char *text) {
	if (!view->should_change) return true;
	ViewGuard guard = {view, guards};
	guards = &guard;
	const bool allowed = view->should_change(view, start, end, text);
	guards = guard.outer;
	return guard.view && allowed;
}

// MARK: ---光标---
// 光标移动或内容改变后，重新从显示的状态开始闪烁，并滚动到它。
static void reset_caret(TextView *view) {
	view->blink_start = SDL_GetTicksNS();
	view->caret_alpha = 1;
	view->reveals_caret = true;
	view_set_needs_display(&view->base);
}

static void place_caret(TextView *view, size_t offset, bool upstream, bool extend) {
	view->caret = offset;
	view->upstream = upstream;
	view->has_goal = false;
	if (!extend) view->anchor = offset;
	text_document_end_step(view->document);
	reset_caret(view);
}

static DocumentLine get_caret_line(const TextView *view) {
	return text_document_get_line_of(view->document, view->caret, view->upstream);
}

// 与 content 的 x、y 使用同一坐标。
static SDL_FRect get_caret_rect(const TextView *view) {
	const DocumentLine line = get_caret_line(view);
	const float x = text_document_get_x(view->document, &line, view->caret);
	return (SDL_FRect){view->content.x + x - CARET_WIDTH / 2, view->content.y + line.y, CARET_WIDTH, line.height};
}

static void select_range(TextView *view, size_t start, size_t end) {
	const bool reveals = view->reveals_caret;
	place_caret(view, SDL_min(end, view->document->length), false, true);
	view->anchor = SDL_min(start, view->document->length);
	view->reveals_caret = reveals;
}

static void content_changed(TextView *view) {
	view_set_needs_layout(&view->content);
	view_set_needs_display(&view->base);
}

// MARK: ---编辑---
static void remember_change(TextView *view, size_t caret) {
	view->caret = view->anchor = caret;
	view->upstream = view->has_goal = false;
	view->changed = true;
	reset_caret(view);
	content_changed(view);
}

// 组字之前选中的文字放回去，再算作一次普通的修改，这样只需要撤销一次。
static void commit_marked(TextView *view, const char *text) {
	TextDocument *document = view->document;
	const size_t start = view->mark_start, over = view->marked_over ? SDL_strlen(view->marked_over) : 0;
	const size_t length = text_document_clean(NULL, text);
	char *clean = SDL_malloc(length + 1);
	text_document_replace(document, start, start + view->mark_length, view->marked_over, over);
	view->mark_length = view->clause_length = 0;
	if (clean && (length || over)) {
		text_document_clean(clean, text);
		text_document_edit(document, start, start + over, clean, length, TEXT_EDIT_TYPE, (TextSelection){view->marked_caret, view->marked_anchor});
	}
	SDL_free(clean);
	SDL_free(view->marked_over);
	view->marked_over = NULL;
	remember_change(view, start + length);
}

// 保留组字中的内容，让输入法重新开始。
static void finish_composition(TextView *view) {
	if (!view->mark_length) return;
	char *text = SDL_strndup(view->document->text + view->mark_start, view->mark_length);
	commit_marked(view, text ? text : "");
	SDL_free(text);
	SDL_Window *window = SDL_GetWindowFromID(view->window);
	if (window) SDL_ClearComposition(window);
}

// 把 [start, end) 换成 text，光标移到它后面。asks 为真时先询问应用，里面可能销毁 view，这时返回 false。
static bool edit_text(TextView *view, size_t start, size_t end, const char *text, TextEditKind kind, bool asks) {
	const size_t length = text_document_clean(NULL, text);
	if (!length && start == end) return false;
	char *clean = SDL_malloc(length + 1);
	if (!clean) return false;
	text_document_clean(clean, text);
	clean[length] = 0;
	bool ok = !asks || should_change(view, start, end, clean);
	ok = ok && end <= view->document->length; // 询问时应用可能改变了内容
	ok = ok && text_document_edit(view->document, start, end, clean, length, kind, (TextSelection){view->caret, view->anchor});
	SDL_free(clean);
	if (ok) remember_change(view, start + length);
	return ok;
}

static bool paste(TextView *view) {
	char *text = SDL_GetClipboardText();
	const bool ok = text && *text && edit_text(view, get_start(view), get_end(view), text, TEXT_EDIT_OTHER, true);
	SDL_free(text);
	return ok;
}

// 与 NSTextView 的 validateUserInterfaceItem: 相同。
static CommandState SDLCALL validate_command(View *base, Command command, MenuItem *item) {
	(void)item;
	const TextView *view = to_text(base);
	bool valid = false;
	switch (command) {
		case COMMAND_UNDO: valid = view->editable && view->document->undo.count; break;
		case COMMAND_REDO: valid = view->editable && view->document->redo.count; break;
		case COMMAND_CUT:
		case COMMAND_DELETE: valid = view->editable && has_selection(view); break;
		case COMMAND_COPY: valid = has_selection(view); break;
		case COMMAND_PASTE: valid = view->editable && SDL_HasClipboardText(); break;
		case COMMAND_SELECT_ALL: valid = true; break;
		default: return COMMAND_UNHANDLED;
	}
	return valid && view->selectable ? COMMAND_ENABLED : COMMAND_DISABLED;
}

static void SDLCALL perform_command(View *base, Command command) {
	TextView *view = to_text(base);
	ViewGuard guard = {view, guards};
	guards = &guard;
	finish_composition(view);
	const size_t start = get_start(view), end = get_end(view);
	switch (command) {
		case COMMAND_UNDO:
		case COMMAND_REDO: {
			TextSelection selection;
			if (!text_document_restore(view->document, command == COMMAND_REDO, &selection)) break;
			remember_change(view, selection.caret);
			view->anchor = selection.anchor;
			break;
		}
		case COMMAND_COPY: text_copy_to_clipboard(view->document->text + start, end - start); break;
		case COMMAND_CUT:
			if (text_copy_to_clipboard(view->document->text + start, end - start)) edit_text(view, start, end, "", TEXT_EDIT_OTHER, true);
			break;
		case COMMAND_DELETE: edit_text(view, start, end, "", TEXT_EDIT_OTHER, true); break;
		case COMMAND_PASTE: paste(view); break;
		case COMMAND_SELECT_ALL:
			select_range(view, 0, view->document->length);
			break;
		default: break;
	}
	guards = guard.outer;
	if (guard.view) finish_event(view);
}

// MARK: ---按键---
typedef struct Movement {
	bool matches;
	size_t offset;
	bool upstream, keeps_goal;
} Movement;

static float get_page(const TextView *view) {
	return SDL_max(view->scroll.y.viewport - PAGE_OVERLAP, text_document_get_line_height(view->document));
}

static float get_goal(TextView *view, const DocumentLine *line, size_t offset) {
	if (!view->has_goal) view->goal_x = text_document_get_x(view->document, line, offset);
	return view->goal_x;
}

static Movement stop_on_line(TextView *view, const DocumentLine *line, float x) {
	const size_t offset = text_document_get_offset(view->document, line, x);
	return (Movement){.matches = true, .offset = offset, .upstream = line->wraps && offset == line->end, .keeps_goal = true};
}

// 在第一行向上到开头，在最后一行向下到末尾。
static Movement move_line(TextView *view, size_t from, bool upstream, bool backward) {
	TextDocument *document = view->document;
	const DocumentLine line = text_document_get_line_of(document, from, upstream);
	const float x = get_goal(view, &line, from);
	DocumentLine next;
	if (!text_document_get_adjacent_line(document, &line, backward, &next)) return (Movement){.matches = true, .offset = backward ? 0 : document->length, .keeps_goal = true};
	return stop_on_line(view, &next, x);
}

static Movement move_page(TextView *view, size_t from, bool upstream, bool backward) {
	TextDocument *document = view->document;
	const DocumentLine line = text_document_get_line_of(document, from, upstream);
	const float x = get_goal(view, &line, from), y = line.y + line.height / 2 + (backward ? -get_page(view) : get_page(view));
	if (y < 0 || y >= text_document_get_height(document)) return (Movement){.matches = true, .offset = y < 0 ? 0 : document->length, .keeps_goal = true};
	const DocumentLine next = text_document_get_line_at(document, (double)y);
	return stop_on_line(view, &next, x);
}

static Movement move_to_line_edge(TextView *view, size_t from, bool upstream, bool backward) {
	const DocumentLine line = text_document_get_line_of(view->document, from, upstream);
	return (Movement){.matches = true, .offset = backward ? line.start : line.end, .upstream = !backward && line.wraps};
}

static Movement move_to_paragraph_edge(TextView *view, size_t from, bool backward) {
	TextDocument *document = view->document;
	const TextParagraph *paragraph = &document->paragraphs[text_document_find_paragraph(document, from)];
	return (Movement){.matches = true, .offset = backward ? paragraph->start : paragraph->start + paragraph->length};
}

static Movement move_to(size_t offset) {
	return (Movement){.matches = true, .offset = offset};
}

// 移动光标的按键，删除也使用同样的规则。与 StandardKeyBinding.dict 相同。
static Movement get_movement(TextView *view, const KeyPress *press) {
	TextDocument *document = view->document;
	const SDL_Keymod mod = press->modifiers;
	const bool shift = mod & SDL_KMOD_SHIFT, control = mod & SDL_KMOD_CTRL, command = mod & SDL_KMOD_GUI, option = mod & SDL_KMOD_ALT, word = mod & WORD_MOD;
	const bool deletes = press->key == SDLK_BACKSPACE || press->key == SDLK_DELETE;
	const bool backward = press->key == SDLK_LEFT || press->key == SDLK_UP || press->key == SDLK_HOME || press->key == SDLK_PAGEUP || press->key == SDLK_BACKSPACE;
	// 有选中并且没有按住 Shift 时，从选中范围的两端开始。
	const bool collapses = has_selection(view) && !shift && !deletes;
	const size_t from = collapses ? (backward ? get_start(view) : get_end(view)) : view->caret;
	const bool upstream = view->upstream && from == view->caret;
#ifdef SDL_PLATFORM_APPLE
	const bool line_edge = command || control, paragraph_edge = option, document_edge = command;
#else
	const bool line_edge = false, paragraph_edge = control, document_edge = false;
	(void)command, (void)option;
#endif
	switch (press->key) {
		case SDLK_LEFT:
		case SDLK_RIGHT:
			if (word) return move_to(text_document_step_word(document, from, backward));
			if (line_edge) return move_to_line_edge(view, from, upstream, backward);
			return move_to(collapses ? from : text_document_step(document, from, backward));
		case SDLK_BACKSPACE:
			if (word) return move_to(text_document_step_word(document, from, true));
			if (command) return move_to_line_edge(view, from, upstream, true);
			return move_to(text_document_step(document, from, true));
		case SDLK_DELETE:
			if (word) return move_to(text_document_step_word(document, from, false));
			return move_to(text_document_step(document, from, false));
		case SDLK_UP:
		case SDLK_DOWN:
			if (document_edge) return move_to(backward ? 0 : document->length);
			if (paragraph_edge) return move_to_paragraph_edge(view, text_document_step(document, from, backward), backward);
#ifdef SDL_PLATFORM_APPLE
			if (control) return (Movement){0};
#endif
			return move_line(view, from, upstream, backward);
#ifdef SDL_PLATFORM_APPLE
		case SDLK_HOME:
		case SDLK_END: return shift ? move_to(backward ? 0 : document->length) : (Movement){0};
		case SDLK_PAGEUP:
		case SDLK_PAGEDOWN: return shift || option ? move_page(view, from, upstream, backward) : (Movement){0};
#else
		case SDLK_HOME:
		case SDLK_END: return control ? move_to(backward ? 0 : document->length) : move_to_line_edge(view, from, upstream, backward);
		case SDLK_PAGEUP:
		case SDLK_PAGEDOWN: return move_page(view, from, upstream, backward);
#endif
		default: break;
	}
#ifdef SDL_PLATFORM_APPLE
	if (!control || command || option) return (Movement){0};
	const size_t first = has_selection(view) && !shift ? get_start(view) : view->caret, last = has_selection(view) && !shift ? get_end(view) : view->caret;
	switch (press->key) {
		case SDLK_A: return move_to_paragraph_edge(view, first, true);
		case SDLK_E: return move_to_paragraph_edge(view, last, false);
		case SDLK_B: return move_to(has_selection(view) && !shift ? first : text_document_step(document, first, true));
		case SDLK_F: return move_to(has_selection(view) && !shift ? last : text_document_step(document, last, false));
		case SDLK_P: return move_line(view, first, view->upstream, true);
		case SDLK_N: return move_line(view, last, view->upstream, false);
		case SDLK_V: return move_page(view, last, view->upstream, false);
		case SDLK_H: return move_to(text_document_step(document, view->caret, true));
		case SDLK_D: return move_to(text_document_step(document, view->caret, false));
		case SDLK_K: { // 在段落末尾时删除换行符
			const Movement end = move_to_paragraph_edge(view, view->caret, false);
			return end.offset == view->caret ? move_to(text_document_step(document, view->caret, false)) : end;
		}
		default: break;
	}
#endif
	return (Movement){0};
}

static bool is_deletion(const KeyPress *press) {
	if (press->key == SDLK_BACKSPACE || press->key == SDLK_DELETE) return true;
#ifdef SDL_PLATFORM_APPLE
	return press->modifiers & SDL_KMOD_CTRL && (press->key == SDLK_H || press->key == SDLK_D || press->key == SDLK_K);
#else
	return false;
#endif
}

// 正在滚动时从将要停下的位置算起，连续按几次时不会少。
static void scroll_by(TextView *view, float distance) {
	const ScrollAxis *axis = &view->scroll.y;
	const double from = (axis->animating ? axis->target : axis->position) / (double)view->scroll.magnification.value;
	scroll_view_scroll_to_animated(&view->scroll, scroll_view_get_offset(&view->scroll).x, (float)(from + (double)distance));
}

// 只滚动，不移动光标。
static bool scroll_by_key(TextView *view, const KeyPress *press) {
	const float content = (float)view->scroll.y.content, page = get_page(view);
	const bool backward = press->key == SDLK_UP || press->key == SDLK_HOME || press->key == SDLK_PAGEUP;
	switch (press->key) {
		case SDLK_HOME:
		case SDLK_END: scroll_by(view, backward ? -content : content); return true;
		case SDLK_PAGEUP:
		case SDLK_PAGEDOWN: scroll_by(view, backward ? -page : page); return true;
		case SDLK_UP:
		case SDLK_DOWN:
			if (press->modifiers & SDL_KMOD_CTRL) scroll_by(view, backward ? -page : page);
			else if (!view->editable) scroll_by(view, text_document_get_line_height(view->document) * (backward ? -1 : 1));
			else return false;
			return true;
		default: return false;
	}
}

#ifdef SDL_PLATFORM_APPLE
static char *killed; // Ctrl-K 删除的内容，由 Ctrl-Y 放回，所有输入框共用

// macOS 所有多行输入框都支持的 Ctrl 组合键，返回是否已经处理。
static bool perform_control_key(TextView *view, const KeyPress *press) {
	TextDocument *document = view->document;
	if (!(press->modifiers & SDL_KMOD_CTRL) || press->modifiers & (SDL_KMOD_GUI | SDL_KMOD_ALT)) return false;
	const size_t caret = view->caret;
	switch (press->key) {
		case SDLK_Y:
			if (killed) edit_text(view, get_start(view), get_end(view), killed, TEXT_EDIT_OTHER, true);
			return true;
		case SDLK_O: { // 在光标后面换行
			ViewGuard guard = {view, guards};
			guards = &guard;
			const size_t start = get_start(view);
			if (edit_text(view, start, get_end(view), "\n", TEXT_EDIT_OTHER, true)) view->caret = view->anchor = start;
			guards = guard.outer;
			return true;
		}
		case SDLK_T: { // 交换光标两边的字，在段落末尾时为前面两个
			if (has_selection(view)) return true;
			const size_t last = move_to_paragraph_edge(view, caret, false).offset, middle = caret == last ? text_document_step(document, caret, true) : caret;
			const size_t first = text_document_step(document, middle, true), end = text_document_step(document, middle, false);
			if (first >= middle || end <= middle || end > last || document->text[first] == '\n') return true;
			char *swapped = SDL_malloc(end - first + 1);
			if (!swapped) return true;
			SDL_memcpy(swapped, document->text + middle, end - middle);
			SDL_memcpy(swapped + end - middle, document->text + first, middle - first);
			swapped[end - first] = 0;
			edit_text(view, first, end, swapped, TEXT_EDIT_OTHER, true);
			SDL_free(swapped);
			return true;
		}
		case SDLK_L: { // 光标移到看得见的范围的正中
			const SDL_FRect rect = get_caret_rect(view);
			scroll_by(view, rect.y + rect.h / 2 - view->base.y - scroll_view_get_offset(&view->scroll).y - view->scroll.y.viewport / 2);
			return true;
		}
		default: return false;
	}
}
#endif

static View *get_root(View *view) {
	while (view->parent) view = view->parent;
	return view;
}

static void delete_by_key(TextView *view, const KeyPress *press, size_t offset) {
	size_t start = get_start(view), end = get_end(view);
	TextEditKind kind = TEXT_EDIT_OTHER;
	if (!has_selection(view)) {
		start = SDL_min(offset, view->caret);
		end = SDL_max(offset, view->caret);
		kind = TEXT_EDIT_DELETE;
	}
#ifdef SDL_PLATFORM_APPLE
	if (press->key == SDLK_K && end > start) {
		SDL_free(killed);
		killed = SDL_strndup(view->document->text + start, end - start);
	}
#else
	(void)press;
#endif
	edit_text(view, start, end, "", kind, true);
}

static bool SDLCALL press_began(View *base, const KeyPress *press) {
	TextView *view = to_text(base);
	const SDL_Keymod mod = press->modifiers;
	if (!(mod & COMMAND_MOD)) cursor_set_hidden_until_mouse_moves(true); // 与 NSTextView 相同
	if (view->mark_length) return true; // 组字时按键由输入法处理
	if (press->key == SDLK_TAB) {
		const bool switches = mod & SDL_KMOD_CTRL;
		if (switches) return view_focus_next(get_root(base), mod & SDL_KMOD_SHIFT);
		if (!view->editable || !view->inserts_tabs || mod & SDL_KMOD_GUI) return false;
	}
	ViewGuard guard = {view, guards};
	guards = &guard;
	bool handled = true;
	const Movement movement = get_movement(view, press);
	if (movement.matches && is_deletion(press)) {
		if (view->editable) delete_by_key(view, press, movement.offset);
	} else if (movement.matches && (view->editable || mod & SDL_KMOD_SHIFT)) {
		const bool had_goal = view->has_goal;
		place_caret(view, movement.offset, movement.upstream, mod & SDL_KMOD_SHIFT);
		view->has_goal = movement.keeps_goal || (had_goal && movement.keeps_goal);
	} else if (scroll_by_key(view, press)) {
		// 已经滚动
#ifdef SDL_PLATFORM_APPLE
	} else if (view->editable && perform_control_key(view, press)) {
		// 已经处理
#endif
	} else if (mod & COMMAND_MOD) {
		const Command command = text_get_command(press);
		handled = command != COMMAND_NONE;
		if (handled && validate_command(base, command, NULL) == COMMAND_ENABLED) perform_command(base, command);
	} else if (!view->editable) {
		handled = false;
	} else if (press->key == SDLK_TAB) {
		if (!(mod & SDL_KMOD_SHIFT)) edit_text(view, get_start(view), get_end(view), "\t", TEXT_EDIT_TYPE, true);
	} else if (press->key == SDLK_RETURN || press->key == SDLK_KP_ENTER) {
		edit_text(view, get_start(view), get_end(view), "\n", TEXT_EDIT_TYPE, true);
	} else if (press->key < SDLK_SPACE || press->key & (SDLK_SCANCODE_MASK | SDLK_EXTENDED_MASK)) {
		handled = false; // Esc 和功能键
	}
	// 普通字符随后以文字的形式收到，这里只是不让它们触发快捷键。
	guards = guard.outer;
	if (guard.view && handled) finish_event(view);
	return handled;
}

// MARK: ---输入法---
static void SDLCALL set_marked_text(View *base, const char *text, int start, int length) {
	TextView *view = to_text(base);
	TextDocument *document = view->document;
	if (!view->editable || (!view->mark_length && !*text)) return;
	if (!*text) { // 取消
		commit_marked(view, "");
		finish_event(view);
		return;
	}
	if (!view->mark_length) {
		const size_t from = get_start(view), to = get_end(view);
		view->marked_over = SDL_strndup(document->text + from, to - from);
		view->marked_caret = view->caret;
		view->marked_anchor = view->anchor;
		view->mark_start = from;
		if (!text_document_replace(document, from, to, "", 0)) return;
	}
	const size_t count = text_document_clean(NULL, text);
	char *clean = SDL_malloc(count + 1);
	if (!clean) return;
	text_document_clean(clean, text);
	clean[count] = 0;
	const bool ok = text_document_replace(document, view->mark_start, view->mark_start + view->mark_length, clean, count);
	if (ok) {
		view->mark_length = count;
		const size_t offset = start >= 0 ? SDL_min(text_get_bytes(clean, start), count) : count;
		view->clause_start = view->mark_start + offset;
		view->clause_length = start >= 0 && length > 0 ? SDL_min(text_get_bytes(clean + offset, length), count - offset) : 0;
		view->caret = view->anchor = view->clause_start + view->clause_length;
		view->upstream = view->has_goal = false;
		reset_caret(view);
		content_changed(view);
	}
	SDL_free(clean);
}

static void SDLCALL insert_typed_text(View *base, const char *text) {
	TextView *view = to_text(base);
	if (!view->editable) return;
	ViewGuard guard = {view, guards};
	guards = &guard;
	if (view->mark_length) commit_marked(view, text);
	else edit_text(view, get_start(view), get_end(view), text, TEXT_EDIT_TYPE, true);
	guards = guard.outer;
	if (guard.view) finish_event(view);
}

// MARK: ---指针---
// 离 point 最近的光标位置。point 与 content 的 x、y 使用同一坐标。
static size_t get_offset_at(TextView *view, SDL_FPoint point, bool *upstream, DocumentLine *line) {
	TextDocument *document = view->document;
	const float x = point.x - view->content.x, y = point.y - view->content.y;
	*upstream = false;
	*line = text_document_get_line_at(document, (double)SDL_max(y, 0));
	if (y < 0) return 0;
	if (y >= text_document_get_height(document)) return document->length; // 最后一行下面，与 NSTextView 相同
	const size_t offset = text_document_get_offset(document, line, x);
	*upstream = line->wraps && offset == line->end;
	return offset;
}

// 点在字的右半边时，光标的位置已经是下一个字，按指针下面的字选词。
static size_t get_character_at(TextView *view, SDL_FPoint point) {
	bool upstream;
	DocumentLine line;
	const size_t offset = get_offset_at(view, point, &upstream, &line);
	if (offset > line.start && offset <= line.end && text_document_get_x(view->document, &line, offset) > point.x - view->content.x) return text_document_step(view->document, offset, true);
	return offset;
}

// 双击为一个词，三击为一段，包括换行符。
static TextSelection get_unit(TextView *view, size_t offset) {
	TextDocument *document = view->document;
	if (view->clicks == 2) return text_document_get_word(document, offset);
	const TextParagraph *paragraph = &document->paragraphs[text_document_find_paragraph(document, offset)];
	return (TextSelection){.anchor = paragraph->start, .caret = SDL_min(paragraph->start + paragraph->length + 1, document->length)};
}

static SDL_FPoint get_content_point(const TextView *view) {
	return view_convert_from_root(&view->content, view_convert_to_root(&view->base, view->pointer));
}

static void select_to_pointer(TextView *view) {
	const SDL_FPoint point = get_content_point(view);
	if (view->clicks == 1) {
		DocumentLine line;
		view->caret = get_offset_at(view, point, &view->upstream, &line);
	} else {
		// 按词或按段扩大范围，始终包括最初的。
		const size_t offset = get_character_at(view, point);
		const TextSelection unit = get_unit(view, offset);
		const bool backward = offset < view->unit_start;
		view->anchor = backward ? view->unit_end : view->unit_start;
		view->caret = backward ? unit.anchor : SDL_max(offset >= view->unit_end ? unit.caret : 0, view->unit_end);
		view->upstream = false;
	}
	view->has_goal = false;
}

static void begin_selecting(TextView *view, const Touch *touch) {
	View *base = &view->base;
	finish_composition(view);
	view->pending = false;
	view->selecting = true;
	view->scroll_time = 0;
	view->clicks = SDL_clamp(touch->tap_count, 1, 3);
	const bool extend = base->is_first_responder && touch->modifiers & SDL_KMOD_SHIFT && view->clicks == 1;
	if (view->clicks == 1) {
		select_to_pointer(view);
		if (!extend) view->anchor = view->caret;
	} else {
		const TextSelection unit = get_unit(view, get_character_at(view, get_content_point(view)));
		view->anchor = view->unit_start = unit.anchor;
		view->caret = view->unit_end = unit.caret;
		view->upstream = view->has_goal = false;
	}
	text_document_end_step(view->document);
	view_become_first_responder(base);
	reset_caret(view);
	view->reveals_caret = view->clicks == 1; // 选中很长的一段时不滚动到末尾
}

static bool SDLCALL touch_began(View *base, Touch *touch) {
	TextView *view = to_text(base);
	view->scrolls_bar = scroll_view_responder.touch_began(base, touch);
	if (view->scrolls_bar || !view->selectable) return true;
	view->pointer = touch_get_location(touch, base);
	if (touch->type == TOUCH_DIRECT) {
		view->pending = true; // 可能只是滚动，点击在离开时才算
		return true;
	}
	begin_selecting(view, touch);
	finish_event(view);
	return true;
}

static void SDLCALL touch_moved(View *base, Touch *touch) {
	TextView *view = to_text(base);
	if (view->scrolls_bar) {
		scroll_view_responder.touch_moved(base, touch);
		return;
	}
	const SDL_FPoint point = touch_get_location(touch, base);
	if (view->pending && SDL_fabsf(point.x - view->pointer.x) >= SELECT_DISTANCE) begin_selecting(view, touch);
	if (!view->selecting) return;
	view->pointer = point;
	select_to_pointer(view);
	reset_caret(view);
	view->reveals_caret = false; // 到边缘之外时由 update 滚动
	finish_event(view);
}

static void SDLCALL touch_cancelled(View *base, Touch *touch) {
	TextView *view = to_text(base);
	if (view->scrolls_bar) scroll_view_responder.touch_cancelled(base, touch);
	view->pending = view->selecting = view->scrolls_bar = false;
}

static void SDLCALL touch_ended(View *base, Touch *touch) {
	TextView *view = to_text(base);
	if (view->scrolls_bar) {
		scroll_view_responder.touch_ended(base, touch);
		view->scrolls_bar = false;
		return;
	}
	const bool tapped = view->pending && touch->tap_count;
	if (tapped) begin_selecting(view, touch);
	touch_cancelled(base, touch);
	if (tapped) finish_event(view);
}

// 横向移动用来选择文字，竖向移动时可以滚动，与 TextField 相同。
static bool SDLCALL can_cancel_tracking(View *base, const Touch *touch, bool vertical) {
	const TextView *view = to_text(base);
	return scroll_view_responder.can_cancel_tracking(base, touch, vertical) && vertical && !view->selecting;
}

static SDL_SystemCursor SDLCALL cursor_for_location(View *base, SDL_FPoint location) {
	const TextView *view = to_text(base);
	const bool on_bar = scroll_view_responder.accepts_first_mouse(base, location);
	return view->selectable && !on_bar ? SDL_SYSTEM_CURSOR_TEXT : base->cursor;
}

// 与系统相同：点在选中的文字上时保留选择，否则选中点击处的词，再弹出菜单。
static Menu *SDLCALL menu_for_location(View *base, SDL_FPoint location) {
	TextView *view = to_text(base);
	if (!view->selectable) return base->menu;
	finish_composition(view);
	view->pointer = location;
	const size_t offset = get_character_at(view, get_content_point(view));
	if (!has_selection(view) || offset < get_start(view) || offset >= get_end(view)) {
		const TextSelection word = text_document_get_word(view->document, offset);
		select_range(view, word.anchor, word.caret);
	}
	view_become_first_responder(base);
	ViewGuard guard = {view, guards};
	guards = &guard;
	finish_event(view);
	guards = guard.outer;
	return !guard.view ? NULL : base->menu ? base->menu : text_get_edit_menu();
}

// 选中的第一行，没有选中时为光标。
static bool SDLCALL selection_anchor_rect(View *base, SDL_FRect *rect) {
	TextView *view = to_text(base);
	TextDocument *document = view->document;
	const size_t start = get_start(view), end = get_end(view);
	const DocumentLine line = text_document_get_line_of(document, start, view->upstream && !has_selection(view));
	const float left = text_document_get_x(document, &line, start), right = text_document_get_x(document, &line, SDL_min(end, line.end));
	const SDL_FPoint corner = view_convert_from_root(base, view_convert_to_root(&view->content, (SDL_FPoint){view->content.x + SDL_min(left, right), view->content.y + line.y}));
	const float top = SDL_clamp(corner.y, base->y, base->y + base->height);
	*rect = (SDL_FRect){corner.x, top, SDL_fabsf(right - left), SDL_max(0, SDL_min(corner.y + line.height, base->y + base->height) - top)};
	return true;
}

static void SDLCALL first_responder_changed(View *base) {
	TextView *view = to_text(base);
	finish_composition(view);
	text_document_end_step(view->document);
	if (!base->is_first_responder) view->selecting = false;
	const bool reveals = view->reveals_caret;
	reset_caret(view);
	view->reveals_caret = reveals;
	if (view->changed) finish_event(view);
}

static bool SDLCALL can_become_first_responder(const View *base) {
	return to_text(base)->selectable;
}

// MARK: ---滚动---
static void update_content_size(TextView *view) {
	const EdgeInset *padding = &view->base.padding;
	view->content.height = text_document_get_height(view->document);
	scroll_view_set_content(&view->scroll, view->scroll.magnification.content.x, view->content.height + padding->top + padding->bottom);
	view_set_needs_layout(&view->content);
}

// 看得见的范围，相对于第一行。
static void get_visible_range(const TextView *view, double *top, double *bottom) {
	*top = (double)(scroll_view_get_offset(&view->scroll).y + view->base.y - view->content.y);
	*bottom = *top + (double)SDL_max(view->scroll.y.viewport, 1);
}

// 滚动最短的距离，让光标显示出来。第一行和最后一行时连同边距一起显示。
static void reveal_caret(TextView *view) {
	const SDL_FRect rect = get_caret_rect(view);
	const float viewport = view->scroll.y.viewport, height = text_document_get_height(view->document);
	const bool first = rect.y <= view->content.y, last = rect.y + rect.h >= view->content.y + height - 0.5f;
	const float top = first ? 0 : rect.y - view->base.y, bottom = rect.y + rect.h - view->base.y + (last ? view->base.padding.bottom : 0);
	const SDL_FPoint offset = scroll_view_get_offset(&view->scroll);
	const float y = top < offset.y || rect.h > viewport ? top : SDL_max(offset.y, bottom - viewport);
	if (y != offset.y) scroll_view_scroll_to(&view->scroll, offset.x, y);
}

// 排版看得见的部分。高度改变时，已经看得见的文字不动。
static void SDLCALL prepare_draw(View *base) {
	TextView *view = to_text(base);
	TextDocument *document = view->document;
	double top, bottom, shift;
	if (view->restores_top) { // 宽度改变之后，最上面仍然是原来的文字
		const DocumentLine line = text_document_get_line_of(document, SDL_min(view->top_offset, document->length), false);
		scroll_view_scroll_to(&view->scroll, 0, view->content.y - base->y + line.y + view->top_distance);
		view->restores_top = false;
	}
	for (int pass = 0; pass < 4; pass++) {
		if (view->reveals_caret) reveal_caret(view);
		get_visible_range(view, &top, &bottom);
		const float height = view->content.height;
		const bool changed = text_document_measure_range(document, top, bottom, &shift);
		if (!changed && height == text_document_get_height(document)) break;
		if (shift != 0) scroll_view_shift(&view->scroll, shift);
		update_content_size(view);
	}
	view->reveals_caret = false;
	get_visible_range(view, &top, &bottom);
	text_document_trim(document, top, bottom);
	const DocumentLine line = text_document_get_line_at(document, SDL_max(top, 0));
	view->top_offset = line.start;
	view->top_distance = (float)top - line.y;
}

static Size SDLCALL fitting_size(View *content, float width, float height) {
	(void)height;
	TextView *view = from_content(content);
	TextDocument *document = view->document;
	document->alignment = view->base.alignment_x;
	if (width == FLT_MAX) return (Size){.width = DEFAULT_WIDTH};
	if (document->width > 0 && document->width != width && view->top_offset) view->restores_top = true;
	text_document_set_width(document, width);
	text_document_measure_short(document);
	return (Size){.width = width, .height = text_document_get_height(document)};
}

static float SDLCALL get_min_width(View *content) {
	(void)content;
	return MIN_WIDTH;
}

// MARK: ---更新---
static bool SDLCALL update(View *base, Uint64 now, Uint64 *next) {
	TextView *view = to_text(base);
	bool changed = scroll_view_class.update(base, now, next);
	const float above = base->y - view->pointer.y, below = view->pointer.y - base->y - view->scroll.y.viewport;
	if (view->selecting && (above > 0 || below > 0)) { // 拖到边缘之外，离得越远滚动得越快
		const SDL_FPoint offset = scroll_view_get_offset(&view->scroll);
		const double elapsed = view->scroll_time ? SDL_min((double)(now - view->scroll_time) / SDL_NS_PER_SECOND, SCROLL_TIME) : 0;
		const float distance = (float)((double)(above > 0 ? -above : below) * elapsed / SCROLL_TIME);
		view->scroll_time = now;
		if (distance != 0 && scroll_view_scroll_to(&view->scroll, offset.x, offset.y + distance)) {
			select_to_pointer(view);
			changed = true;
		}
		view_request_update(next, now);
	} else {
		view->scroll_time = 0;
	}
	if (!base->is_first_responder || !view->editable || has_selection(view) || !text_window_is_active(view->window)) return changed;
	const Uint64 elapsed = now > view->blink_start ? SDL_NS_TO_MS(now - view->blink_start) : 0;
	Uint64 steady;
	const float alpha = text_get_caret_alpha(elapsed, &steady);
	view_request_update(next, now + SDL_MS_TO_NS(steady));
	changed |= alpha != view->caret_alpha;
	view->caret_alpha = alpha;
	return changed;
}

// MARK: ---绘制---
enum { SPAN_COUNT = 32 };

static bool draw_lines(const TextView *view, TextLayout *layout, const TextLine *lines, int count, float top, float height, SDL_Color color, ViewDrawContext *ctx) {
	const TextDocument *document = view->document;
	const View box = {
		.x = view->content.x, .y = top, .width = document->width, .height = height, .opacity = 1, .alignment_x = view->base.alignment_x, .view_class = view->content.view_class
	};
	const TextBlock block = {
		.text = text_layout_get_text(layout), .layout = layout, .lines = lines, .line_count = count, .height = height, .font = document->font, .color = color,
		.shown_size = document->font ? TTF_GetFontSize(document->font) : 0, .shown_weight = font_get_weight(document->font)
	};
	return text_block_draw(&block, &box, ctx);
}

// 这一行中选中的部分。后面还有选中的内容时，一直到右边缘和下一行，与 NSTextView 相同。
static bool draw_selection(const TextView *view, const DocumentLine *line, SDL_Color color, ViewDrawContext *ctx) {
	TextDocument *document = view->document;
	const size_t start = get_start(view), end = get_end(view);
	if (start > line->end || end < line->start || (start == line->end && line->wraps) || (end == line->start && line->index > 0)) return true;
	const View *content = &view->content;
	const float top = content->y + line->y;
	if (end > line->end) {
		const float left = start <= line->start ? 0 : text_document_get_x(document, line, start);
		return control_draw_shape((SDL_FRect){content->x + left, top, document->width - left, line->height + document->line_spacing}, 0, color, ctx);
	}
	TextSpan spans[SPAN_COUNT];
	const int count = text_document_get_spans(document, line, start, end, spans, SPAN_COUNT);
	for (int i = 0; i < count; i++) {
		if (!control_draw_shape((SDL_FRect){content->x + spans[i].left, top, spans[i].right - spans[i].left, line->height}, 0, color, ctx)) return false;
	}
	return true;
}

// 组字中的文字下面的线，正在选字的部分更粗。
static bool draw_mark(const TextView *view, const DocumentLine *line, float ascent, ViewDrawContext *ctx) {
	TextSpan spans[SPAN_COUNT];
	const size_t starts[] = {view->mark_start, view->clause_start}, lengths[] = {view->mark_length, view->clause_length};
	for (int k = 0; k < 2; k++) {
		const int count = text_document_get_spans(view->document, line, starts[k], starts[k] + lengths[k], spans, SPAN_COUNT);
		for (int i = 0; i < count; i++) {
			const SDL_FRect rect = {view->content.x + spans[i].left, view->content.y + line->y + ascent + 2, spans[i].right - spans[i].left, k ? 2 : 1};
			if (!control_draw_shape(rect, 0, view->text_color, ctx)) return false;
		}
	}
	return true;
}

static bool draw_placeholder(TextView *view, ViewDrawContext *ctx) {
	TextDocument *document = view->document;
	if (document->length || !view->placeholder_storage || !*view->placeholder_storage || !document->font) return true;
	int count;
	float height;
	view->placeholder_layout = text_layout_measure(view->placeholder_layout, view->placeholder_storage, NULL, document->font, NULL);
	if (!view->placeholder_layout) return true;
	const TextLine *lines = text_layout_wrap(view->placeholder_layout, document->width, 0, document->line_spacing, &count, &height);
	return draw_lines(view, view->placeholder_layout, lines, count, view->content.y, height, view->placeholder_color, ctx);
}

// 只画看得见的行。
static bool SDLCALL draw_content(const View *content, ViewDrawContext *ctx) {
	TextView *view = from_content(content);
	TextDocument *document = view->document;
	document->alignment = view->base.alignment_x;
	const bool on_screen = view_is_drawing_to_screen(); // 存成图片时不包括光标和选中的背景
	if (on_screen) {
		SDL_Window *window = ctx->renderer->window;
		view->window = window ? SDL_GetWindowID(window) : 0;
	}
	const bool focused = on_screen && view->base.is_first_responder && view->selectable, active = focused && text_window_is_active(view->window);
	FocusPreferences colors = {0};
	if (focused) colors = focus_get_preferences(ctx->dark);
	const double top = (double)((float)ctx->clip.y / ctx->scale - ctx->offset_y - content->y), bottom = top + (double)((float)ctx->clip.h / ctx->scale);
	const int first = text_document_find_paragraph_at(document, top);

	if (on_screen && view->selectable && has_selection(view)) {
		const SDL_Color color = !active ? COLOR_UNEMPHASIZED_SELECTION : view->selection_color.a ? view->selection_color : colors.selection_color;
		DocumentLine line = text_document_get_line_at(document, SDL_max(top, 0));
		do {
			if (!draw_selection(view, &line, color, ctx)) return false;
		} while (text_document_get_adjacent_line(document, &line, false, &line) && (double)line.y < bottom);
	}
	if (!draw_placeholder(view, ctx)) return false;
	for (int i = first; i < document->count; i++) {
		const TextLine *lines;
		int count, from = 0, to;
		TextLayout *layout = text_document_get_layout(document, i, &lines, &count);
		const DocumentLine start = text_document_get_line(document, i, 0);
		const double y = (double)start.y;
		if (y >= bottom) break;
		if (!layout) continue;
		while (from + 1 < count && y + (double)lines[from + 1].y <= top) from++;
		for (to = from + 1; to < count && y + (double)lines[to].y < bottom;) to++;
		// 裁剪只看整块的高度，所以从段落的开头算起。
		const float height = document->paragraphs[i].height - document->line_spacing;
		if (!draw_lines(view, layout, lines + from, to - from, content->y + start.y, height, view->text_color, ctx)) return false;
		for (int k = from; view->mark_length && k < to; k++) {
			const DocumentLine line = text_document_get_line(document, i, k);
			if (!draw_mark(view, &line, lines[k].ascent, ctx)) return false;
		}
	}
	if (!active || !view->editable) return true;
	const SDL_FRect caret = get_caret_rect(view);
	SDL_FRect area = caret;
	if (view->mark_length) { // 候选框对齐组字的开头
		const DocumentLine line = text_document_get_line_of(document, view->mark_start, false);
		const float x = content->x + text_document_get_x(document, &line, view->mark_start);
		area = (SDL_FRect){x, content->y + line.y, SDL_max(1, caret.y == content->y + line.y ? caret.x - x : 1), line.height};
	}
	ctx->renderer->text_input.wanted = true;
	ctx->renderer->text_input.hidden = false;
	ctx->renderer->text_input.area = (SDL_FRect){area.x + ctx->offset_x, area.y + ctx->offset_y, area.w, area.h};
	if (has_selection(view) || view->caret_alpha <= 0) return true;
	SDL_Color color = view->caret_color.a ? view->caret_color : colors.caret_color;
	color.a = (Uint8)SDL_lroundf((float)color.a * view->caret_alpha);
	return control_draw_shape(caret, CARET_WIDTH / 2, color, ctx);
}

// MARK: ---属性---
const char *text_view_get_text(const TextView *view) {
	return view->document->text;
}

size_t text_view_get_length(const TextView *view) {
	return view->document->length;
}

bool text_view_set_text(TextView *view, const char *text) {
	TextDocument *document = view->document;
	text = text ? text : "";
	SDL_free(view->marked_over);
	view->marked_over = NULL;
	view->mark_length = view->clause_length = 0;
	const size_t length = text_document_clean(NULL, text);
	char *clean = SDL_malloc(length + 1);
	if (!clean) return false;
	text_document_clean(clean, text);
	const bool ok = text_document_replace(document, 0, document->length, clean, length);
	SDL_free(clean);
	if (!ok) return false;
	text_document_clear_history(document);
	view->caret = view->anchor = view->reported_caret = view->reported_anchor = view->top_offset = 0;
	view->upstream = view->has_goal = view->restores_top = false;
	reset_caret(view);
	content_changed(view);
	return true;
}

bool text_view_insert_text(TextView *view, const char *text) {
	finish_composition(view);
	const bool ok = edit_text(view, get_start(view), get_end(view), text, TEXT_EDIT_OTHER, false);
	view->changed = false;
	view->reported_caret = view->reported_anchor = view->caret;
	return ok;
}

void text_view_select(TextView *view, size_t start, size_t end) {
	finish_composition(view);
	select_range(view, start, end);
	view->reported_caret = view->caret;
	view->reported_anchor = view->anchor;
}

void text_view_get_selection(const TextView *view, size_t *start, size_t *end) {
	if (start) *start = get_start(view);
	if (end) *end = get_end(view);
}

void text_view_scroll_to_selection(TextView *view) {
	view->reveals_caret = true;
	view_set_needs_display(&view->base);
}

void text_view_set_font(TextView *view, float size, FontWeight weight) {
	TTF_Font *font = font_manager_get_font(size, weight);
	if (!font) return;
	text_document_set_font(view->document, font);
	content_changed(view);
}

void text_view_set_line_spacing(TextView *view, float line_spacing) {
	text_document_set_line_spacing(view->document, line_spacing);
	content_changed(view);
}

void text_view_set_editable(TextView *view, bool editable) {
	finish_composition(view);
	view->editable = editable;
	view_set_needs_display(&view->base);
}

void text_view_set_selectable(TextView *view, bool selectable) {
	view->selectable = selectable;
	if (!selectable) text_view_set_editable(view, false);
	view_set_needs_display(&view->base);
}

void text_view_set_text_color(TextView *view, SDL_Color text_color) {
	view->text_color = text_color;
	view_set_needs_display(&view->base);
}

void text_view_set_caret_color(TextView *view, SDL_Color caret_color) {
	view->caret_color = caret_color;
	view_set_needs_display(&view->base);
}

void text_view_set_selection_color(TextView *view, SDL_Color selection_color) {
	view->selection_color = selection_color;
	view_set_needs_display(&view->base);
}

bool text_view_set_placeholder(TextView *view, const char *text) {
	if (!control_copy_text(&view->placeholder_storage, text)) return false;
	view_set_needs_display(&view->base);
	return true;
}

// MARK: ---LifeCycle---
static void SDLCALL deinit_view(View *base) {
	TextView *view = to_text(base);
	text_close_edit_menu(base);
	for (ViewGuard *guard = guards; guard; guard = guard->outer) {
		if (guard->view == view) guard->view = NULL;
	}
	if (view->document) {
		text_document_deinit(view->document);
		SDL_free(view->document);
		view->document = NULL;
	}
	text_layout_destroy(view->placeholder_layout);
	view->placeholder_layout = NULL;
	SDL_free(view->placeholder_storage);
	SDL_free(view->marked_over);
	view->placeholder_storage = view->marked_over = NULL;
}

static void SDLCALL get_accessibility(const View *base, AccessibilityElement *element) {
	const TextView *view = to_text(base);
	element->role = ACCESSIBILITY_ROLE_TEXT_AREA;
	element->label = view->placeholder_storage;
	element->text = text_view_get_text(view);
	element->enabled = view->editable;
}

static const ViewClass content_class = {.fitting_size = fitting_size, .get_min_width = get_min_width, .draw_content = draw_content, .get_drawn_bounds = view_draws_nearby};

static const ViewClass *get_class(void) {
	static ViewClass view_class;
	if (view_class.draw_above) return &view_class;
	view_class = view_class_inherit(&scroll_view_class);
	view_class.prepare_draw = prepare_draw;
	view_class.update = update;
	view_class.get_accessibility = get_accessibility;
	view_class.deinit = deinit_view;
	return &view_class;
}

static const ViewResponder *get_responder(void) {
	static ViewResponder responder;
	if (responder.touch_began) return &responder;
	responder = scroll_view_responder;
	responder.touch_began = touch_began;
	responder.touch_moved = touch_moved;
	responder.touch_ended = touch_ended;
	responder.touch_cancelled = touch_cancelled;
	responder.can_cancel_tracking = can_cancel_tracking;
	responder.accepts_first_mouse = view_always_accepts_first_mouse;
	responder.cursor_for_location = cursor_for_location;
	responder.press_began = press_began;
	responder.insert_text = insert_typed_text;
	responder.set_marked_text = set_marked_text;
	responder.can_become_first_responder = can_become_first_responder;
	responder.first_responder_changed = first_responder_changed;
	responder.menu_for_location = menu_for_location;
	responder.selection_anchor_rect = selection_anchor_rect;
	responder.validate_command = validate_command;
	responder.perform_command = perform_command;
	return &responder;
}

bool text_view_init(TextView *view, const char *text) {
	*view = (TextView){0};
	scroll_view_init(&view->scroll);
	View *base = &view->base, *content = &view->content;
	base->view_class = get_class();
	base->responder = get_responder();
	base->focus_rule = FOCUS_ALWAYS;
	base->shows_focus_ring = false; // 与 NSTextView 相同
	base->padding = (EdgeInset){.left = PADDING, .right = PADDING};
	base->background = background_color(color_create_dynamic((SDL_Color){255, 255, 255, 255}, (SDL_Color){30, 30, 30, 255})); // textBackgroundColor
	view_init(content);
	content->view_class = &content_class;
	content->sizing_rule_horizontal = SIZING_RULE_GROW;
	view_add_subview(base, content);
	view->text_color = COLOR_TEXT;
	view->placeholder_color = COLOR_PLACEHOLDER_TEXT;
	view->editable = view->selectable = view->inserts_tabs = true;
	view->caret_alpha = 1;
	view->document = SDL_calloc(1, sizeof *view->document);
	if (!view->document || !text_document_init(view->document, font_manager_get_font(FONT_SIZE, FONT_WEIGHT_REGULAR))) return false;
	view->scroll.line_scroll = text_document_get_line_height(view->document);
	return text_view_set_text(view, text);
}

TextView *text_view_create(const char *text) {
	TextView *view = calloc(1, sizeof *view);
	if (!view) return NULL;
	if (!text_view_init(view, text)) {
		view_destroy(&view->base);
		free(view);
		return NULL;
	}
	view_manage_allocation(&view->base);
	return view;
}

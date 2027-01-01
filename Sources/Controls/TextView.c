#include "TextView.h"
#include "ControlDraw.h"
#include "ControlText.h"
#include "FindBar.h"
#include "TextEditing.h"
#include "Platform/SystemApplication.h"
#include "Platform/SystemSearch.h"
#include "TextHistory.h"
#include "TextSpelling.h"
#include "TextSubstitution.h"
#include "ColorPanel.h"
#include "Foundation/utils.h"
#include "Graphics/Renderer.h"
#include "Platform/SystemClipboard.h"
#include "Platform/SystemFocus.h"
#include "Text/TextFormats.h"
#include "View/Cursor.h"
#include "View/Dragging.h"
#include "View/TextDraw.h"
#include "View/TextLayoutDraw.h"
#include <float.h>
#include <stdlib.h>

#define PADDING 5.0f          // 与 NSTextContainer 的 lineFragmentPadding 相同
#define FONT_SIZE 13.0f
#define DEFAULT_WIDTH 200.0f
#define MIN_WIDTH 40.0f       // 与 TextField 相同
#define PAGE_OVERLAP 10.0f    // 翻页之后仍然看得见的一段，与 NSScrollView 的 verticalPageScroll 相同
#define SELECT_DISTANCE 10.0f // 手指横向移动多远才开始选择
#define RESIZE_DISTANCE 1.1f  // 离格子的边界这么近时可以拖动列宽，与 NSTextView 相同
#define CLICK_DISTANCE 3.0f   // 移动更远之后不算点击链接
#define DRAG_DELAY SDL_MS_TO_NS(150) // 在选中的文字上按住这么久之后，移动时拖动它，之前移动为重新选择，与 NSDragAndDropTextDelay 相同
#define SCROLL_TIME 0.05      // 拖到边缘之外时，每隔这么多秒滚动到指针的位置，与 NSTextView 相同
enum { COLUMN_LIMIT = 1000 };

// 已经成为子视图的视图附件。
typedef struct TextViewAttachment {
	View *view; // 可能已经销毁，只与现在的子视图比较
	size_t offset;
	float width, height; // 上次排版时的大小
} TextViewAttachment;

static TextView *to_text(const View *view) {
	return TO_VIEW(view, TextView);
}

static TextView *from_content(const View *content) {
	return (TextView *)((char *)content - offsetof(TextView, content));
}

static TextSelection *get_primary(const TextView *view) {
	return &view->selections[view->primary];
}

static size_t get_length(const TextView *view) {
	return text_content_storage_get_length(view->storage);
}

static bool has_selection(const TextView *view) {
	for (int i = 0; i < view->selection_count; i++) {
		if (!text_selection_is_empty(&view->selections[i])) return true;
	}
	return false;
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
	if (guard.view && view->selection_changed) {
		view->selection_changed = false;
		if (view->on_selection_change) view->on_selection_change(view);
	}
	guards = guard.outer;
}

static bool should_change(TextView *view, StringRange range, const char *text) {
	if (!view->should_change) return true;
	ViewGuard guard = {view, guards};
	guards = &guard;
	const bool allowed = view->should_change(view, range.start, range.start + range.length, text);
	guards = guard.outer;
	return guard.view && allowed;
}

// MARK: ---选择---
// 光标移动或内容改变后，重新从显示的状态开始闪烁，并滚动到它。
static void reset_caret(TextView *view) {
	view->blink_start = SDL_GetTicksNS();
	view->caret_alpha = 1;
	view->reveals_caret = true;
	view_set_needs_display(&view->base);
}

static int SDLCALL compare_selections(const void *a, const void *b) {
	const size_t left = text_selection_get_start(a), right = text_selection_get_start(b);
	return left < right ? -1 : left > right;
}

// 换成 selections，primary 为其中正在操作的一处。排好顺序，重叠的合并为一处。
static bool set_selections(TextView *view, const TextSelection *selections, int count, int primary) {
	TextSelection *copy = count ? SDL_malloc((size_t)count * sizeof *copy) : NULL;
	if (!copy) return false;
	const size_t length = get_length(view);
	for (int i = 0; i < count; i++) {
		copy[i] = selections[i];
		copy[i].anchor = SDL_min(copy[i].anchor, length);
		copy[i].caret = SDL_min(copy[i].caret, length);
	}
	const TextSelection main = copy[SDL_clamp(primary, 0, count - 1)];
	SDL_qsort(copy, (size_t)count, sizeof *copy, compare_selections);
	int kept = 0;
	for (int i = 1; i < count; i++) {
		TextSelection *last = &copy[kept];
		const size_t start = text_selection_get_start(&copy[i]), end = text_selection_get_end(&copy[i]), last_end = text_selection_get_end(last);
		const bool touches = start < last_end || (start == last_end && (text_selection_is_empty(last) || text_selection_is_empty(&copy[i])));
		if (!touches) {
			copy[++kept] = copy[i];
			continue;
		}
		const size_t first = text_selection_get_start(last), farthest = SDL_max(end, last_end);
		const bool backward = last->caret < last->anchor || copy[i].caret < copy[i].anchor;
		last->anchor = backward ? farthest : first;
		last->caret = backward ? first : farthest;
	}
	count = kept + 1;
	bool same = count == view->selection_count;
	for (int i = 0; same && i < count; i++) same = copy[i].anchor == view->selections[i].anchor && copy[i].caret == view->selections[i].caret;
	view->selection_changed |= !same;
	SDL_free(view->selections);
	view->selections = copy;
	view->selection_count = count;
	view->primary = 0;
	for (int i = 0; i < count; i++) {
		if (text_selection_get_start(&copy[i]) <= main.caret && main.caret <= text_selection_get_end(&copy[i])) view->primary = i;
	}
	return true;
}

// 移动光标之后，接着输入的内容算作新的一步，并使用那里的样式。
static void move_selections(TextView *view, const TextSelection *selections, int count, int primary) {
	set_selections(view, selections, count, primary);
	view->has_typing_style = false;
	text_history_end_step(view->history);
	reset_caret(view);
}

static void move_selection(TextView *view, TextSelection selection) {
	move_selections(view, &selection, 1, 0);
}

static void place_caret(TextView *view, size_t offset) {
	move_selection(view, (TextSelection){.anchor = offset, .caret = offset});
}

// 与 content 的 x、y 使用同一坐标。
static SDL_FRect get_caret_rect(const TextView *view, const TextSelection *selection) {
	const TextLineFragment line = text_layout_manager_get_line_for(view->manager, selection->caret, selection->upstream);
	const float x = text_layout_manager_get_x(view->manager, &line, selection->caret);
	return (SDL_FRect){view->content.x + x - CARET_WIDTH / 2, view->content.y + line.y, CARET_WIDTH, line.height};
}

// 内容改变之后调用，包括应用直接修改 storage，以及使用同一份内容的其他视图。
// 拖动时直接修改表格的列宽，只重新排版，松开时恢复原来的，再换成新的表格，这样只需要撤销一次。
typedef struct ColumnResize {
	TextTable *table; // 持有一份引用
	size_t offset;    // 表格中的一处
	int edge;         // 第几条边界，它左右两列改变，最右边的只改变最后一列
	float start;      // 按下的位置
	float edges[TEXT_TABLE_COLUMN_LIMIT + 1];
	float widths[TEXT_TABLE_COLUMN_LIMIT]; // 原来的
	bool is_fraction[TEXT_TABLE_COLUMN_LIMIT];
	bool changed;
} ColumnResize;

static void did_edit(void *owner, StringRange old, StringRange new) {
	TextView *view = owner;
	const size_t old_end = old.start + old.length;
	for (int i = 0; i < view->selection_count; i++) {
		size_t *const offsets[] = {&view->selections[i].anchor, &view->selections[i].caret};
		for (int k = 0; k < 2; k++) {
			if (*offsets[k] >= old_end) *offsets[k] = *offsets[k] - old.length + new.length;
			else if (*offsets[k] > old.start) *offsets[k] = new.start + SDL_min(*offsets[k] - old.start, new.length);
		}
	}
	size_t *const places[] = {&view->top_offset, view->resize ? &view->resize->offset : NULL};
	for (int i = 0; i < 2; i++) if (places[i] && *places[i] >= old_end) *places[i] = *places[i] - old.length + new.length;
	if (view->find_bar) find_bar_note_change(view->find_bar);
	if (view->spelling) text_spelling_note_edit(view->spelling, view->storage, old, new);
	view_set_needs_layout(&view->content);
	view_set_needs_display(&view->base);
}

// 后台测量了一部分，下次绘制之前更新滚动条。
static void did_layout(void *owner) {
	view_set_needs_display(&((TextView *)owner)->base);
}

// MARK: ---样式---
// 光标处的样式。在一段的开头时为后面的字的，链接不会延续。
static TextStyle get_style_at(const TextView *view, size_t offset) {
	const bool first = text_content_storage_is_paragraph_start(view->storage, offset);
	TextStyle style = text_content_storage_get_style(view->storage, first ? offset : offset - 1, NULL);
	if (style.attributes & TEXT_LINK) style.attributes &= ~(Uint32)(TEXT_LINK | TEXT_UNDERLINE);
	return style;
}

TextStyle text_view_get_typing_style(const TextView *view) {
	if (view->has_typing_style) return view->typing_style;
	const TextSelection *selection = get_primary(view);
	if (text_selection_is_empty(selection)) return get_style_at(view, selection->caret);
	return text_content_storage_get_style(view->storage, text_selection_get_start(selection), NULL);
}

static AttributedText *create_piece(const char *text, size_t length, TextStyle style, ParagraphStyle paragraph) {
	AttributedText *piece = attributed_text_create(NULL);
	if (!piece || !length) return piece;
	if (attributed_text_replace_string(piece, (StringRange){0}, text, length, style) && attributed_text_set_paragraph(piece, STRING_RANGE_ALL, paragraph)) return piece;
	attributed_text_destroy(piece);
	return NULL;
}

// MARK: ---编辑---
// offset 所在的一段在表格的哪一格，不在表格中时返回 NULL。
static const TextTableCell *get_cell(const TextView *view, size_t offset) {
	if (!text_layout_manager_has_tables(view->manager)) return NULL;
	return text_layout_manager_get_fragment_for(view->manager, offset).cell;
}

// offset 前后连续的几段，都在 table 中。table 为 NULL 时都在同一格中，不包括里面的表格。
static StringRange get_table_range(const TextView *view, size_t offset, const TextTable *table) {
	const TextLayoutFragment fragment = text_layout_manager_get_fragment_for(view->manager, offset);
	const int count = text_layout_manager_get_fragment_count(view->manager);
	size_t bounds[2] = {fragment.range.start, fragment.range.start + fragment.range.length + 1};
	for (int side = 0; side < 2; side++) {
		const int step = side ? 1 : -1;
		for (int i = fragment.index + step; i >= 0 && i < count; i += step) {
			const TextLayoutFragment other = text_layout_manager_get_fragment(view->manager, i);
			if (table ? !text_table_cell_get_ancestor(other.cell, table) : other.cell != fragment.cell) break;
			bounds[side] = other.range.start + (side ? other.range.length + 1 : 0);
		}
	}
	return (StringRange){bounds[0], SDL_min(bounds[1], get_length(view)) - bounds[0]};
}

// range 超过 offset 所在的整个 table，或者选中了全部内容，这时连表格一起删除。
static bool covers_table(const TextView *view, StringRange range, size_t offset, const TextTable *table) {
	const StringRange whole = get_table_range(view, offset, table);
	const size_t end = range.start + range.length;
	return range.start <= whole.start && end >= whole.start + whole.length && (range.length > whole.length || range.length == get_length(view));
}

// 两段在不同的格子里时，隔开它们的表格，有几层时为最外面的。
static const TextTable *find_separator(const TextTableCell *cell, const TextTableCell *next) {
	const TextTable *table = NULL;
	for (const TextTableCell *at = cell; at; at = text_table_get_container(at->table)) if (!text_table_cell_contains(at, next)) table = at->table;
	if (table) return table;
	for (; next && next != cell; next = text_table_get_container(next->table)) table = next->table;
	return table;
}

// 同时包含两处的格子，没有时返回 NULL。
static const TextTableCell *find_common_cell(const TextTableCell *cell, const TextTableCell *other) {
	while (cell && !text_table_cell_contains(cell, other)) cell = text_table_get_container(cell->table);
	return cell;
}

// 删除 range 时需要留下的换行符：每一格最后一个，以及文字与表格之间的一个。这样只清空格子，不会破坏表格，与 NSTextView 相同。
// inserts 为真时还会放进其他文字。结果用 SDL_free 释放，没有时返回 NULL。
static size_t *find_kept_breaks(const TextView *view, StringRange range, bool inserts, int *count) {
	size_t *kept = NULL;
	const size_t end = range.start + range.length;
	const TextTable *table = NULL;
	bool removes_table = false;
	*count = 0;
	if (!range.length || !text_layout_manager_has_tables(view->manager)) return NULL;
	const int fragment_count = text_layout_manager_get_fragment_count(view->manager);
	for (int i = text_layout_manager_get_fragment_for(view->manager, range.start).index; i + 1 < fragment_count; i++) {
		const TextLayoutFragment fragment = text_layout_manager_get_fragment(view->manager, i), next = text_layout_manager_get_fragment(view->manager, i + 1);
		const size_t newline = fragment.range.start + fragment.range.length;
		if (newline >= end) break;
		if (fragment.cell == next.cell) continue;
		const TextTable *separator = find_separator(fragment.cell, next.cell);
		const bool outside = !text_table_cell_get_ancestor(fragment.cell, separator);
		if (separator != table) {
			table = separator;
			removes_table = covers_table(view, range, outside ? next.range.start : fragment.range.start, table);
		}
		if (removes_table || (!inserts && outside && fragment.range.start >= range.start)) continue;
		size_t *grown = SDL_realloc(kept, (size_t)(*count + 1) * sizeof *grown);
		if (!grown) break;
		kept = grown;
		kept[(*count)++] = newline;
	}
	return kept;
}

// \r\n 和 \r 换成 \n，去掉其他没有意义的控制符。返回写入的字节数，out 为 NULL 时只计算。
static size_t clean_text(char *out, const char *text) {
	size_t count = 0;
	for (; *text; text++) {
		char c = *text;
		if (c == '\r' && text[1] == '\n') continue;
		if (c == '\r') c = '\n';
		else if (((Uint8)c < 0x20 && c != '\n' && c != '\t') || c == 0x7F) continue;
		if (out) out[count] = c;
		count++;
	}
	return count;
}

static char *create_clean(const char *text, size_t *length) {
	*length = clean_text(NULL, text);
	char *clean = SDL_malloc(*length + 1);
	if (!clean) return NULL;
	clean_text(clean, text);
	clean[*length] = 0;
	return clean;
}

static void note_change(TextView *view) {
	view->changed = true;
	reset_caret(view);
}

// 把 range 换成 inserted，持有它，光标由调用者移动。
static bool edit_range(TextView *view, StringRange range, AttributedText *inserted, TextEditKind kind) {
	const bool ok = text_history_edit(view->history, range, inserted, kind, view->selections, view->selection_count);
	if (ok) note_change(view);
	return ok;
}

// 准备放进 offset 处的富文本。放进格子里时，其中的表格成为嵌套的表格，与 NSTextView 相同。表格放在一段的中间时先换行。
static AttributedText *create_rich_piece(const TextView *view, const AttributedText *rich, size_t offset, const ParagraphStyle *paragraph) {
	AttributedText *piece = attributed_text_copy(rich, STRING_RANGE_ALL);
	const size_t length = piece ? attributed_text_get_length(piece) : 0;
	if (!length || !attributed_text_move_tables(piece, NULL, paragraph->cell)) {
		attributed_text_destroy(piece);
		return NULL;
	}
	const bool starts_table = attributed_text_get_paragraph(piece, 0).cell != paragraph->cell;
	// 只有最后一格的一部分时补上换行，后面的文字才不会并进格子。
	if (attributed_text_get_paragraph(piece, length - 1).cell != paragraph->cell && attributed_text_get_string(piece)[length - 1] != '\n') attributed_text_append(piece, "\n", (TextStyle){0});
	if (starts_table && !text_content_storage_is_paragraph_start(view->storage, offset)) {
		AttributedText *newline = create_piece("\n", 1, (TextStyle){0}, *paragraph);
		if (newline) attributed_text_replace(piece, (StringRange){0}, newline);
		attributed_text_destroy(newline);
	}
	return piece;
}

// 依次把 ranges 换成 text，光标移到它们后面。rich 不为 NULL 时使用它的样式。asks 为真时先询问应用，里面可能销毁 view，这时返回 false。
static bool replace_ranges(TextView *view, const StringRange *ranges, int count, const char *text, const AttributedText *rich, TextEditKind kind, bool asks) {
	size_t length;
	char *clean = create_clean(rich ? attributed_text_get_string(rich) : text, &length);
	TextSelection *carets = SDL_malloc((size_t)count * sizeof *carets);
	TextSelection *before = SDL_malloc((size_t)view->selection_count * sizeof *before);
	bool ok = clean && carets && before, changed = false;
	if (ok) SDL_memcpy(before, view->selections, (size_t)view->selection_count * sizeof *before);
	const int before_count = view->selection_count, primary = SDL_min(view->primary, count - 1);
	const TextStyle style = ok ? text_view_get_typing_style(view) : (TextStyle){0};
	for (int i = 0; ok && asks && i < count; i++) ok = should_change(view, ranges[i], clean);
	bool replaces = false;
	for (int i = 0; i < count; i++) replaces |= ranges[i].length > 0;
	const bool groups = ok && (count > 1 || (replaces && text_layout_manager_has_tables(view->manager))); // 几格分几次修改
	if (groups) text_history_begin_group(view->history);
	size_t shift = 0; // 前面几处增加的长度，可能为负
	for (int i = 0; ok && i < count; i++) {
		const StringRange range = {ranges[i].start + shift, ranges[i].length};
		carets[i] = (TextSelection){.anchor = range.start, .caret = range.start};
		if (!range.length && !length) continue;
		ok = range.start + range.length <= get_length(view); // 询问时应用可能改变了内容
		if (!ok) break;
		ParagraphStyle paragraph = text_content_storage_get_paragraph_style(view->storage, text_content_storage_is_paragraph_start(view->storage, range.start) ? range.start : range.start - 1);
		while (paragraph.cell && range.length && covers_table(view, range, range.start, paragraph.cell->table)) paragraph.cell = text_table_get_container(paragraph.cell->table);
		AttributedText *piece = !length ? NULL : rich ? create_rich_piece(view, rich, range.start, &paragraph) : create_piece(clean, length, style, paragraph);
		const size_t added = piece ? attributed_text_get_length(piece) : 0;
		if (length && !piece) break;
		int kept_count;
		size_t *kept = find_kept_breaks(view, range, piece != NULL, &kept_count), end = range.start + range.length;
		const size_t first_kept = kept_count ? kept[0] : 0;
		for (int k = kept_count; ok && k >= 0; k--) { // 从后往前，留下的换行符把范围分成几部分
			const size_t from = k ? kept[k - 1] + 1 : range.start;
			if (end > from || (!k && piece)) ok = text_history_edit(view->history, (StringRange){from, end - from}, k ? NULL : piece, kind, before, before_count);
			else if (!k) attributed_text_destroy(piece);
			changed |= ok;
			end = k ? kept[k - 1] : 0;
		}
		SDL_free(kept);
		// 从一格的末尾开始删除时，光标到下一格，与 NSTextView 相同。
		carets[i].anchor = carets[i].caret = range.start + added + (!added && kept_count && first_kept == range.start);
		shift += added + (size_t)kept_count - range.length;
	}
	if (groups) text_history_end_group(view->history);
	if (changed) {
		const bool keeps = view->has_typing_style;
		set_selections(view, carets, count, primary);
		view->has_typing_style = keeps && kind == TEXT_EDIT_TYPE;
		view->selection_changed = true; // 光标已经随内容移动
		note_change(view);
	}
	SDL_free(before);
	SDL_free(carets);
	SDL_free(clean);
	return changed;
}

static bool replace_selections(TextView *view, const char *text, const AttributedText *rich, TextEditKind kind, bool asks) {
	StringRange *ranges = SDL_malloc((size_t)view->selection_count * sizeof *ranges);
	for (int i = 0; ranges && i < view->selection_count; i++) ranges[i] = text_selection_get_range(&view->selections[i]);
	const bool ok = ranges && replace_ranges(view, ranges, view->selection_count, text, rich, kind, asks);
	SDL_free(ranges);
	return ok;
}

// 组字之前选中的内容放回去，再算作一次普通的修改，这样只需要撤销一次。
static void commit_marked(TextView *view, const char *text) {
	const size_t over = view->marked_over ? attributed_text_get_length(view->marked_over) : 0;
	const StringRange marked = {view->mark_start, view->mark_length}, original = {view->mark_start, over};
	text_content_storage_replace(view->storage, marked, view->marked_over);
	attributed_text_destroy(view->marked_over);
	view->marked_over = NULL;
	view->mark_length = view->clause_length = 0;
	const bool keeps = view->has_typing_style;
	set_selections(view, &view->marked_selection, 1, 0);
	view->has_typing_style = keeps;
	if (*text || over) replace_ranges(view, &original, 1, text, NULL, TEXT_EDIT_TYPE, false);
	else place_caret(view, view->mark_start);
}

// 保留组字中的内容，让输入法重新开始。
static void finish_composition(TextView *view) {
	if (!view->mark_length) return;
	const TextSlice slice = text_content_storage_get_slice(view->storage, view->mark_start);
	char *text = SDL_strndup(slice.string + (view->mark_start - slice.origin), view->mark_length);
	commit_marked(view, text ? text : "");
	SDL_free(text);
	SDL_Window *window = SDL_GetWindowFromID(view->window);
	if (window) SDL_ClearComposition(window);
}

// MARK: ---修改样式---
// 依次修改选中的每一处，添加 style，再去掉 removed 中的属性。没有选中时用于接着输入的内容。
static void change_style(TextView *view, TextStyle style, Uint32 removed) {
	finish_composition(view);
	if (!has_selection(view)) {
		TextStyle typing = text_view_get_typing_style(view);
		text_style_merge(&typing, &style);
		typing.attributes &= ~(removed | TEXT_LINK);
		view->typing_style = typing;
		view->has_typing_style = true;
		text_history_end_step(view->history);
		return;
	}
	text_history_begin_group(view->history);
	for (int i = 0; i < view->selection_count; i++) {
		const StringRange range = text_selection_get_range(&view->selections[i]);
		AttributedText *piece = range.length ? text_content_storage_copy(view->storage, range) : NULL;
		if (!piece) continue;
		attributed_text_add(piece, STRING_RANGE_ALL, style);
		attributed_text_remove_attributes(piece, STRING_RANGE_ALL, removed);
		edit_range(view, range, piece, TEXT_EDIT_OTHER);
	}
	text_history_end_group(view->history);
	view->reveals_caret = false;
}

void text_view_add_style(TextView *view, TextStyle style) {
	change_style(view, style, 0);
	view->changed = false;
}

void text_view_remove_attributes(TextView *view, Uint32 attributes) {
	change_style(view, (TextStyle){0}, attributes);
	view->changed = false;
}

static bool includes_style(const TextStyle *style, const TextStyle *wanted) {
	TextStyle part = *style;
	part.attributes &= wanted->attributes;
	return text_style_equals(&part, wanted);
}

bool text_view_has_style(const TextView *view, TextStyle style) {
	if (!has_selection(view)) {
		const TextStyle typing = text_view_get_typing_style(view);
		return includes_style(&typing, &style);
	}
	for (int i = 0; i < view->selection_count; i++) {
		const size_t end = text_selection_get_end(&view->selections[i]);
		for (size_t at = text_selection_get_start(&view->selections[i]); at < end;) {
			StringRange effective;
			const TextStyle found = text_content_storage_get_style(view->storage, at, &effective);
			if (!includes_style(&found, &style)) return false;
			at = effective.start + effective.length;
		}
	}
	return true;
}

static void toggle_style(TextView *view, TextStyle style) {
	if (text_view_has_style(view, style)) change_style(view, (TextStyle){0}, style.attributes);
	else change_style(view, style, 0);
}

// 依次修改选中的每一段。
static void change_paragraphs(TextView *view, void (*change)(ParagraphStyle *style, const void *value), const void *value) {
	finish_composition(view);
	size_t next = 0; // 之前的已经修改
	bool started = false;
	text_history_begin_group(view->history);
	for (int i = 0; i < view->selection_count; i++) {
		const size_t start = text_selection_get_start(&view->selections[i]), end = text_selection_get_end(&view->selections[i]);
		TextElement element = text_content_storage_get_paragraph(view->storage, start);
		while (true) {
			const size_t from = element.range.start, length = element.range.length;
			if (!started || from >= next) {
				ParagraphStyle style = text_content_storage_get_paragraph_style(view->storage, from);
				change(&style, value);
				if (length) {
					AttributedText *piece = text_content_storage_copy(view->storage, element.range);
					if (piece) attributed_text_set_paragraph(piece, (StringRange){0, length}, style);
					edit_range(view, element.range, piece, TEXT_EDIT_OTHER);
				} else if (text_history_set_last_paragraph(view->history, style, view->selections, view->selection_count)) {
					note_change(view);
				}
				next = from + length;
				started = true;
			}
			const bool last = length == element.content_range.length; // 没有换行符
			if (last || from + length >= SDL_max(end, start + 1)) break;
			element = text_content_storage_get_paragraph(view->storage, from + length);
		}
	}
	text_history_end_group(view->history);
	view->reveals_caret = false;
}

// 所在的格子不变，由表格的函数修改。
static void replace_paragraph(ParagraphStyle *style, const void *value) {
	const TextTableCell *cell = style->cell;
	*style = *(const ParagraphStyle *)value;
	style->cell = cell;
}

static void replace_list(ParagraphStyle *style, const void *value) {
	style->list_marker = *(const TextListMarker *)value;
	if (!style->list_marker) style->list_level = style->list_start = 0;
}

// 减少到最外面一级之后结束列表。
static void change_level(ParagraphStyle *style, const void *value) {
	const int level = style->list_level + *(const int *)value;
	if (level < 0) replace_list(style, &(TextListMarker){TEXT_LIST_NONE});
	else style->list_level = SDL_min(level, 8);
}

void text_view_set_paragraph_style(TextView *view, ParagraphStyle style) {
	change_paragraphs(view, replace_paragraph, &style);
	view->changed = false;
}

void text_view_set_list(TextView *view, TextListMarker marker) {
	change_paragraphs(view, replace_list, &marker);
	view->changed = false;
}

ParagraphStyle text_view_get_paragraph_style(const TextView *view) {
	const TextElement element = text_content_storage_get_paragraph(view->storage, get_primary(view)->caret);
	return text_content_storage_get_paragraph_style(view->storage, element.range.start);
}

// 光标在列表中一项的开头时返回真，element 为这一项。
static bool is_at_item_start(const TextView *view, TextElement *element) {
	const TextSelection *selection = get_primary(view);
	*element = text_content_storage_get_paragraph(view->storage, selection->caret);
	return view->selection_count == 1 && text_selection_is_empty(selection) && selection->caret == element->range.start && text_view_get_paragraph_style(view).list_marker;
}

// MARK: ---命令---
static AttributedText *copied;  // 最近一次拷贝的富文本，剪贴板中的文字没有改变时，粘贴它
static AttributedText *killed;  // Ctrl-K 删除的内容，由 Ctrl-Y 放回，所有输入框共用

// 选中的全部内容，几处之间换行。keeps_views 为假时不包括视图附件。
static AttributedText *copy_selections(const TextView *view, bool keeps_views) {
	AttributedText *result = attributed_text_create(NULL);
	for (int i = 0; result && i < view->selection_count; i++) {
		const StringRange range = text_selection_get_range(&view->selections[i]);
		AttributedText *piece = range.length ? text_content_storage_copy(view->storage, range) : NULL;
		if (!piece) continue;
		// 只是一格中的一部分时，不包括这一格，里面的表格仍然是表格。
		if (text_layout_manager_has_tables(view->manager)) attributed_text_move_tables(piece, find_common_cell(get_cell(view, range.start), get_cell(view, range.start + range.length)), NULL);
		if (attributed_text_get_length(result)) attributed_text_append(result, "\n", (TextStyle){0});
		attributed_text_replace(result, (StringRange){attributed_text_get_length(result), 0}, piece);
		attributed_text_destroy(piece);
	}
	int count;
	const TextStyleRun *runs = result ? attributed_text_get_runs(result, &count) : NULL;
	for (int i = 0; runs && i < count; i++) {
		if (keeps_views || !runs[i].attachment.view) continue;
		attributed_text_remove(result, (StringRange){runs[i].start, 1});
		runs = attributed_text_get_runs(result, &count);
		i = -1;
	}
	return result;
}

static bool is_plain(const AttributedText *text) {
	int count;
	const TextStyleRun *runs = attributed_text_get_runs(text, &count);
	const ParagraphStyle plain = {0};
	for (int i = 0; i < count; i++) {
		if (runs[i].style.attributes || text_run_is_attachment(&runs[i]) || !paragraph_style_equals(&runs[i].paragraph, &plain)) return false;
	}
	return true;
}

// 有样式时同时放进 RTF 和 HTML，其他应用也可以粘贴。
static bool copy(const TextView *view) {
	AttributedText *text = copy_selections(view, false);
	if (!text) return false;
	const bool plain = is_plain(text);
	char *html = plain ? NULL : attributed_text_copy_html(text, NULL), *rtf = plain ? NULL : attributed_text_copy_rtf(text, NULL);
	const bool ok = system_clipboard_set(&(SystemClipboardContent){attributed_text_get_string(text), html, rtf});
	SDL_free(html);
	SDL_free(rtf);
	if (!ok) {
		attributed_text_destroy(text);
		return false;
	}
	attributed_text_destroy(copied);
	copied = text;
	return true;
}

// 其他应用拷贝的富文本，与 NSTextView 相同，先使用 RTF。没有时返回 NULL。
static AttributedText *parse_rich_text(const char *rtf, const char *html) {
	AttributedText *text = rtf ? attributed_text_create_rtf(rtf, SDL_strlen(rtf)) : NULL;
	if (text && attributed_text_get_length(text)) return text;
	attributed_text_destroy(text);
	text = html ? attributed_text_create_html(html, SDL_strlen(html)) : NULL;
	if (text && attributed_text_get_length(text)) return text;
	attributed_text_destroy(text);
	return NULL;
}

static AttributedText *read_rich_text(void) {
	size_t length = 0;
	char *rtf = system_clipboard_copy_rtf(&length), *html = system_clipboard_copy_html(&length);
	AttributedText *text = parse_rich_text(rtf, html);
	SDL_free(rtf);
	SDL_free(html);
	return text;
}

// 图片比一行宽时缩小。
static void fit_images(const TextView *view, AttributedText *text) {
	const float limit = text_layout_manager_get_container(view->manager).width;
	int count;
	for (int i = 0; limit > 0 && attributed_text_get_runs(text, &count) && i < count; i++) {
		const TextStyleRun run = attributed_text_get_runs(text, &count)[i];
		TextAttachment attachment = run.attachment;
		if (!attachment.image || attachment.width <= limit) continue;
		attachment.height *= limit / attachment.width;
		attachment.width = limit;
		attachment.image->refcount++; // 替换时会释放原来的
		attributed_text_replace_with_attachment(text, (StringRange){run.start, 1}, attachment);
		SDL_DestroySurface(attachment.image);
	}
}

static bool paste(TextView *view, bool matches_style) {
	char *text = SDL_GetClipboardText();
	AttributedText *rich = NULL;
	if (view->allows_editing_attributes && !matches_style) {
		const bool ours = text && *text && copied && SDL_strcmp(text, attributed_text_get_string(copied)) == 0;
		rich = ours ? attributed_text_copy(copied, STRING_RANGE_ALL) : read_rich_text();
		if (rich) fit_images(view, rich);
	}
	const bool ok = (rich || (text && *text)) && replace_selections(view, text, rich, TEXT_EDIT_OTHER, true);
	attributed_text_destroy(rich);
	SDL_free(text);
	return ok;
}

// 与 NSTextView 的 validateUserInterfaceItem: 相同。
// 第一处选中的开头，足够判断和显示，很长时不需要全部复制。用完后 SDL_free。
static char *create_selected_start(const TextView *view) {
	enum { LIMIT = 1024 };
	for (int i = 0; i < view->selection_count; i++) {
		const StringRange range = text_selection_get_range(&view->selections[i]);
		if (!range.length) continue;
		const TextSlice slice = text_content_storage_get_slice(view->storage, range.start);
		const char *text = slice.string + range.start - slice.origin;
		size_t length = SDL_strnlen(text, SDL_min(range.length, LIMIT));
		while (length && ((unsigned char)text[length] & 0xC0) == 0x80) length--; // 不在一个字的中间截断
		return SDL_strndup(text, length);
	}
	return NULL;
}

static CommandState SDLCALL validate_command(View *base, Command command, MenuItem *item) {
	const TextView *view = to_text(base);
	if (command == COMMAND_SEARCH_WEB) {
		char *selected = view->selectable ? create_selected_start(view) : NULL;
		const CommandState state = text_validate_search(selected, item);
		SDL_free(selected);
		return state;
	}
	bool valid = false;
	switch (command) {
		case COMMAND_UNDO: valid = view->editable && view->history->undo.count; break;
		case COMMAND_REDO: valid = view->editable && view->history->redo.count; break;
		case COMMAND_CUT:
		case COMMAND_DELETE: valid = view->editable && has_selection(view); break;
		case COMMAND_COPY: valid = has_selection(view); break;
		case COMMAND_PASTE: valid = view->editable && (SDL_HasClipboardText() || (view->allows_editing_attributes && system_clipboard_has_rich_text())); break;
		case COMMAND_PASTE_AND_MATCH_STYLE: valid = view->editable && SDL_HasClipboardText(); break;
		case COMMAND_SELECT_ALL: valid = true; break;
		case COMMAND_BOLD:
		case COMMAND_ITALIC:
		case COMMAND_UNDERLINE: valid = view->editable && view->allows_editing_attributes; break;
		default: return view->find_bar ? find_bar_validate_command(view->find_bar, command) : COMMAND_UNHANDLED;
	}
	return valid && view->selectable ? COMMAND_ENABLED : COMMAND_DISABLED;
}

static void SDLCALL perform_command(View *base, Command command) {
	TextView *view = to_text(base);
	if (view->find_bar && find_bar_validate_command(view->find_bar, command) != COMMAND_UNHANDLED) {
		finish_composition(view);
		find_bar_perform_command(view->find_bar, command);
		return;
	}
	ViewGuard guard = {view, guards};
	guards = &guard;
	finish_composition(view);
	switch (command) {
		case COMMAND_UNDO:
		case COMMAND_REDO: {
			TextSelection *selections;
			int count;
			if (!text_history_restore(view->history, command == COMMAND_REDO, &selections, &count)) break;
			if (count) move_selections(view, selections, count, count - 1);
			SDL_free(selections);
			view->selection_changed = true;
			note_change(view);
			break;
		}
		case COMMAND_COPY: copy(view); break;
		case COMMAND_CUT:
			if (copy(view)) replace_selections(view, "", NULL, TEXT_EDIT_OTHER, true);
			break;
		case COMMAND_DELETE: replace_selections(view, "", NULL, TEXT_EDIT_OTHER, true); break;
		case COMMAND_PASTE: paste(view, false); break;
		case COMMAND_PASTE_AND_MATCH_STYLE: paste(view, true); break;
		case COMMAND_SELECT_ALL: {
			const bool reveals = view->reveals_caret;
			move_selection(view, (TextSelection){.caret = get_length(view)});
			view->reveals_caret = reveals;
			break;
		}
		case COMMAND_BOLD: toggle_style(view, (TextStyle){TEXT_WEIGHT, .weight = FONT_WEIGHT_BOLD}); break;
		case COMMAND_ITALIC: toggle_style(view, (TextStyle){TEXT_ITALIC, .italic = true}); break;
		case COMMAND_UNDERLINE: toggle_style(view, (TextStyle){TEXT_UNDERLINE, .underline = TEXT_LINE_SINGLE}); break;
		case COMMAND_SEARCH_WEB: {
			AttributedText *selected = copy_selections(view, false);
			if (selected) system_search_perform(attributed_text_get_string(selected));
			attributed_text_destroy(selected);
			break;
		}
		default: break;
	}
	guards = guard.outer;
	if (guard.view) finish_event(view);
}

// MARK: ---按键---
// 一次按键怎样移动光标，删除也使用同样的规则。与 StandardKeyBinding.dict 相同。
typedef struct KeyMovement {
	bool matches, pages;
	TextDirection direction;
	TextDestination destination;
} KeyMovement;

static KeyMovement create_movement(TextDirection direction, TextDestination destination) {
	return (KeyMovement){.matches = true, .direction = direction, .destination = destination};
}

static KeyMovement get_movement(const KeyPress *press) {
	const SDL_Keymod mod = press->modifiers;
	const bool shift = mod & SDL_KMOD_SHIFT, control = mod & SDL_KMOD_CTRL, command = mod & SDL_KMOD_GUI, option = mod & SDL_KMOD_ALT, word = mod & WORD_MOD;
	const SDL_Keycode key = press->key;
	const bool backward = key == SDLK_UP || key == SDLK_HOME || key == SDLK_PAGEUP;
	const TextDirection vertical = backward ? TEXT_DIRECTION_UP : TEXT_DIRECTION_DOWN, forward = backward ? TEXT_DIRECTION_BACKWARD : TEXT_DIRECTION_FORWARD;
	switch (key) {
		case SDLK_LEFT:
		case SDLK_RIGHT: {
			const TextDirection side = key == SDLK_LEFT ? TEXT_DIRECTION_LEFT : TEXT_DIRECTION_RIGHT;
#ifdef SDL_PLATFORM_APPLE
			if (!word && (command || control)) return create_movement(side, TEXT_DESTINATION_LINE);
#endif
			return create_movement(side, word ? TEXT_DESTINATION_WORD : TEXT_DESTINATION_CHARACTER);
		}
		case SDLK_BACKSPACE: return create_movement(TEXT_DIRECTION_BACKWARD, word ? TEXT_DESTINATION_WORD : command ? TEXT_DESTINATION_LINE : TEXT_DESTINATION_CHARACTER);
		case SDLK_DELETE: return create_movement(TEXT_DIRECTION_FORWARD, word ? TEXT_DESTINATION_WORD : TEXT_DESTINATION_CHARACTER);
#ifdef SDL_PLATFORM_APPLE
		case SDLK_UP:
		case SDLK_DOWN:
			if (command) return create_movement(vertical, TEXT_DESTINATION_DOCUMENT);
			if (option) return create_movement(vertical, TEXT_DESTINATION_PARAGRAPH);
			return control ? (KeyMovement){0} : create_movement(vertical, TEXT_DESTINATION_CHARACTER);
		case SDLK_HOME:
		case SDLK_END: return shift ? create_movement(forward, TEXT_DESTINATION_DOCUMENT) : (KeyMovement){0};
		case SDLK_PAGEUP:
		case SDLK_PAGEDOWN: return shift || option ? (KeyMovement){.matches = true, .pages = true, .direction = vertical} : (KeyMovement){0};
#else
		case SDLK_UP:
		case SDLK_DOWN: return create_movement(vertical, control ? TEXT_DESTINATION_PARAGRAPH : TEXT_DESTINATION_CHARACTER);
		case SDLK_HOME:
		case SDLK_END: return create_movement(forward, control ? TEXT_DESTINATION_DOCUMENT : TEXT_DESTINATION_LINE);
		case SDLK_PAGEUP:
		case SDLK_PAGEDOWN: return (KeyMovement){.matches = true, .pages = true, .direction = vertical};
#endif
		default: break;
	}
#ifdef SDL_PLATFORM_APPLE
	if (!control || command || option) return (KeyMovement){0};
	switch (key) {
		case SDLK_A: return create_movement(TEXT_DIRECTION_BACKWARD, TEXT_DESTINATION_PARAGRAPH);
		case SDLK_E:
		case SDLK_K: return create_movement(TEXT_DIRECTION_FORWARD, TEXT_DESTINATION_PARAGRAPH);
		case SDLK_B:
		case SDLK_H: return create_movement(TEXT_DIRECTION_BACKWARD, TEXT_DESTINATION_CHARACTER);
		case SDLK_F:
		case SDLK_D: return create_movement(TEXT_DIRECTION_FORWARD, TEXT_DESTINATION_CHARACTER);
		case SDLK_P: return create_movement(TEXT_DIRECTION_UP, TEXT_DESTINATION_CHARACTER);
		case SDLK_N: return create_movement(TEXT_DIRECTION_DOWN, TEXT_DESTINATION_CHARACTER);
		case SDLK_V: return (KeyMovement){.matches = true, .pages = true, .direction = TEXT_DIRECTION_DOWN};
		default: break;
	}
#else
	(void)shift, (void)option;
#endif
	return (KeyMovement){0};
}

static bool is_deletion(const KeyPress *press) {
	if (press->key == SDLK_BACKSPACE || press->key == SDLK_DELETE) return true;
#ifdef SDL_PLATFORM_APPLE
	return press->modifiers & SDL_KMOD_CTRL && (press->key == SDLK_H || press->key == SDLK_D || press->key == SDLK_K);
#else
	return false;
#endif
}

static float get_line_height(const TextView *view) {
	TTF_Font *font = text_layout_manager_get_font(view->manager);
	return font ? (float)TTF_GetFontLineSkip(font) : 16;
}

static float get_page(const TextView *view) {
	return SDL_max(view->scroll.y.viewport - PAGE_OVERLAP, get_line_height(view));
}

static void move_by_key(TextView *view, KeyMovement movement, bool extending) {
	TextSelection *moved = SDL_malloc((size_t)view->selection_count * sizeof *moved);
	if (!moved) return;
	for (int i = 0; i < view->selection_count; i++) {
		moved[i] = movement.pages ? text_selection_move_page(view->manager, view->selections[i], movement.direction == TEXT_DIRECTION_UP, get_page(view), extending)
			: text_selection_move(view->manager, view->selections[i], movement.direction, movement.destination, extending);
	}
	move_selections(view, moved, view->selection_count, view->primary);
	SDL_free(moved);
}

// 没有选中时，最多删除到格子的边缘。紧挨着表格的空段落可以删除。
static StringRange limit_deletion(const TextView *view, StringRange range, bool backward) {
	int count;
	size_t *kept = find_kept_breaks(view, range, false, &count);
	if (!count) return range;
	const size_t end = range.start + range.length;
	StringRange result = backward ? (StringRange){kept[count - 1] + 1, end - kept[count - 1] - 1} : (StringRange){range.start, kept[0] - range.start};
	SDL_free(kept);
	const TextElement element = text_content_storage_get_paragraph(view->storage, end);
	if (backward && !result.length && !element.content_range.length && element.range.length && !get_cell(view, end)) return element.range;
	return result;
}

static void delete_by_key(TextView *view, const KeyPress *press, KeyMovement movement) {
	TextElement item;
	StringRange *ranges = SDL_malloc((size_t)view->selection_count * sizeof *ranges);
	const bool kills = press->key == SDLK_K, selected = has_selection(view);
	if (!ranges) return;
	if (movement.direction == TEXT_DIRECTION_BACKWARD && is_at_item_start(view, &item)) { // 在一项的开头退格，先去掉标记
		SDL_free(ranges);
		change_paragraphs(view, change_level, &(int){-1});
		return;
	}
	const bool decomposes = press->key == SDLK_BACKSPACE && press->modifiers & SDL_KMOD_CTRL && movement.destination == TEXT_DESTINATION_CHARACTER;
	for (int i = 0; i < view->selection_count; i++) {
		ranges[i] = text_selection_get_deletion_range(view->manager, view->selections[i], movement.direction, movement.destination, decomposes);
		// Ctrl-K 在段落末尾时删除换行符。
		if (kills && !ranges[i].length) ranges[i] = text_selection_get_deletion_range(view->manager, view->selections[i], TEXT_DIRECTION_FORWARD, TEXT_DESTINATION_CHARACTER, false);
		if (!selected) ranges[i] = limit_deletion(view, ranges[i], movement.direction == TEXT_DIRECTION_BACKWARD);
		if (i && ranges[i].start < ranges[i - 1].start + ranges[i - 1].length) ranges[i] = (StringRange){ranges[i - 1].start + ranges[i - 1].length, 0};
	}
	if (kills && ranges[0].length) {
		attributed_text_destroy(killed);
		killed = text_content_storage_copy(view->storage, ranges[0]);
	}
	replace_ranges(view, ranges, view->selection_count, "", NULL, selected ? TEXT_EDIT_OTHER : TEXT_EDIT_DELETE, true);
	SDL_free(ranges);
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
			else if (!view->editable) scroll_by(view, get_line_height(view) * (backward ? -1 : 1));
			else return false;
			return true;
		default: return false;
	}
}

#ifdef SDL_PLATFORM_APPLE
// 交换光标两边的字，在段落末尾时为前面两个。
static void transpose(TextView *view) {
	const TextSelection *selection = get_primary(view);
	const TextElement element = text_content_storage_get_paragraph(view->storage, selection->caret);
	const size_t last = element.content_range.start + element.content_range.length;
	const size_t middle = selection->caret == last ? text_layout_manager_step(view->manager, last, true) : selection->caret;
	const size_t first = text_layout_manager_step(view->manager, middle, true), end = text_layout_manager_step(view->manager, middle, false);
	if (!text_selection_is_empty(selection) || first < element.range.start || first >= middle || end <= middle || end > last) return;
	AttributedText *piece = text_content_storage_copy(view->storage, (StringRange){middle, end - middle}), *other = text_content_storage_copy(view->storage, (StringRange){first, middle - first});
	if (piece && other) {
		attributed_text_replace(piece, (StringRange){end - middle, 0}, other);
		if (should_change(view, (StringRange){first, end - first}, attributed_text_get_string(piece))) replace_ranges(view, &(StringRange){first, end - first}, 1, NULL, piece, TEXT_EDIT_OTHER, false);
	}
	attributed_text_destroy(piece);
	attributed_text_destroy(other);
}

// macOS 所有多行输入框都支持的 Ctrl 组合键，返回是否已经处理。
static bool perform_control_key(TextView *view, const KeyPress *press) {
	if (!(press->modifiers & SDL_KMOD_CTRL) || press->modifiers & (SDL_KMOD_GUI | SDL_KMOD_ALT)) return false;
	switch (press->key) {
		case SDLK_Y:
			if (killed) replace_selections(view, attributed_text_get_string(killed), view->allows_editing_attributes ? killed : NULL, TEXT_EDIT_OTHER, true);
			return true;
		case SDLK_O: { // 在光标后面换行
			ViewGuard guard = {view, guards};
			guards = &guard;
			const size_t start = text_selection_get_start(get_primary(view));
			if (replace_selections(view, "\n", NULL, TEXT_EDIT_OTHER, true)) place_caret(view, start);
			guards = guard.outer;
			return true;
		}
		case SDLK_T: transpose(view); return true;
		case SDLK_L: { // 光标移到看得见的范围的正中
			const SDL_FRect rect = get_caret_rect(view, get_primary(view));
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

// 记下刚刚输入的部分。空白和换行结束一个词，立即检查，否则停下来之后再检查。
static void note_typed(TextView *view, const char *text) {
	const size_t length = SDL_strlen(text), caret = get_primary(view)->caret;
	if (!view->substitutions || view->selection_count != 1 || !length || caret < length) return;
	const size_t start = caret - length;
	const bool continues = view->typed.length && view->typed.start + view->typed.length == start;
	view->typed = continues ? (StringRange){view->typed.start, view->typed.length + length} : (StringRange){start, length};
	view->typed_time = (unsigned char)text[length - 1] <= ' ';
}

static void press_return(TextView *view) {
	TextElement item;
	if (is_at_item_start(view, &item) && !item.content_range.length) change_paragraphs(view, change_level, &(int){-1}); // 没有内容的一项，结束这一级
	else if (replace_selections(view, "\n", NULL, TEXT_EDIT_TYPE, true)) note_typed(view, "\n");
}

static void press_tab(TextView *view, bool backward) {
	TextElement item;
	const size_t caret = get_primary(view)->caret;
	if (get_cell(view, caret)) { // 到下一格的开头或上一格的末尾，与 NSTextView 相同
		const StringRange cell = get_table_range(view, caret, NULL);
		if (backward && !cell.start) return;
		place_caret(view, backward ? cell.start - 1 : cell.start + cell.length);
		return;
	}
	const bool nests = text_view_get_paragraph_style(view).list_marker && (backward || has_selection(view) || is_at_item_start(view, &item));
	if (nests) change_paragraphs(view, change_level, &(int){backward ? -1 : 1});
	else if (!backward) replace_selections(view, "\t", NULL, TEXT_EDIT_TYPE, true);
}

static Command get_command(const TextView *view, const KeyPress *press) {
	const Command command = text_get_command(press);
	if (command || !view->allows_editing_attributes) return command;
	return press->key == SDLK_B ? COMMAND_BOLD : press->key == SDLK_I ? COMMAND_ITALIC : press->key == SDLK_U ? COMMAND_UNDERLINE : COMMAND_NONE;
}

static bool SDLCALL press_began(View *base, const KeyPress *press) {
	TextView *view = to_text(base);
	const SDL_Keymod mod = press->modifiers;
	if (!(mod & COMMAND_MOD)) cursor_set_hidden_until_mouse_moves(true); // 与 NSTextView 相同
	if (view->mark_length) return true; // 组字时按键由输入法处理
	if (press->key == SDLK_TAB) {
		if (mod & SDL_KMOD_CTRL) return view_focus_next(get_root(base), mod & SDL_KMOD_SHIFT);
		if (!view->editable || !view->inserts_tabs || mod & SDL_KMOD_GUI) return false;
	}
	const Command finding = view->find_bar ? find_bar_get_command(press) : COMMAND_NONE;
	if (finding) {
		if (validate_command(base, finding, NULL) == COMMAND_ENABLED) perform_command(base, finding);
		return true;
	}
	ViewGuard guard = {view, guards};
	guards = &guard;
	bool handled = true;
	const KeyMovement movement = get_movement(press);
	if (movement.matches && is_deletion(press)) {
		if (view->editable) delete_by_key(view, press, movement);
	} else if (movement.matches && (view->editable || mod & SDL_KMOD_SHIFT)) {
		move_by_key(view, movement, mod & SDL_KMOD_SHIFT);
	} else if (scroll_by_key(view, press)) {
		// 已经滚动
#ifdef SDL_PLATFORM_APPLE
	} else if (view->editable && perform_control_key(view, press)) {
		// 已经处理
#endif
	} else if (mod & COMMAND_MOD) {
		const Command command = get_command(view, press);
		handled = command != COMMAND_NONE;
		if (handled && validate_command(base, command, NULL) == COMMAND_ENABLED) perform_command(base, command);
	} else if (!view->editable) {
		handled = false;
	} else if (press->key == SDLK_TAB) {
		press_tab(view, mod & SDL_KMOD_SHIFT);
	} else if (press->key == SDLK_RETURN || press->key == SDLK_KP_ENTER) {
		press_return(view);
	} else if (press->key == SDLK_ESCAPE && view->selection_count > 1) {
		move_selection(view, *get_primary(view)); // 只留下一处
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
	if (!view->editable || (!view->mark_length && !*text)) return;
	if (!*text) { // 取消
		commit_marked(view, "");
		finish_event(view);
		return;
	}
	const TextStyle style = text_view_get_typing_style(view);
	if (!view->mark_length) {
		view->marked_selection = *get_primary(view);
		const StringRange range = text_selection_get_range(&view->marked_selection);
		const bool keeps = view->has_typing_style;
		set_selections(view, &view->marked_selection, 1, 0); // 有几处时只留下一处
		view->has_typing_style = keeps;
		view->marked_over = range.length ? text_content_storage_copy(view->storage, range) : NULL;
		view->mark_start = range.start;
		if (range.length && !text_content_storage_replace(view->storage, range, NULL)) return;
	}
	size_t count;
	char *clean = create_clean(text, &count);
	if (!clean) return;
	if (text_content_storage_replace_string(view->storage, (StringRange){view->mark_start, view->mark_length}, clean, count, style)) {
		view->mark_length = count;
		const size_t offset = start >= 0 ? SDL_min(text_get_bytes(clean, start), count) : count;
		view->clause_start = view->mark_start + offset;
		view->clause_length = start >= 0 && length > 0 ? SDL_min(text_get_bytes(clean + offset, length), count - offset) : 0;
		const size_t caret = view->clause_start + view->clause_length;
		set_selections(view, &(TextSelection){.anchor = caret, .caret = caret}, 1, 0);
		view->selection_changed = false;
		reset_caret(view);
	}
	SDL_free(clean);
}

static void SDLCALL insert_typed_text(View *base, const char *text) {
	TextView *view = to_text(base);
	if (!view->editable) return;
	ViewGuard guard = {view, guards};
	guards = &guard;
	bool typed = view->mark_length;
	if (view->mark_length) commit_marked(view, text);
	else typed = replace_selections(view, text, NULL, TEXT_EDIT_TYPE, true);
	if (guard.view && typed) note_typed(view, text);
	guards = guard.outer;
	if (guard.view) finish_event(view);
}

// MARK: ---指针---
// point 与 base 的 x、y 使用同一坐标，返回相对于容器的。
static SDL_FPoint get_container_point(const TextView *view, SDL_FPoint point) {
	const View *content = &view->content;
	point = view_convert_from_root(content, view_convert_to_root(&view->base, point));
	return (SDL_FPoint){point.x - content->x, point.y - content->y};
}

// point 处正好有字时返回它的位置，否则返回 -1。
static Sint64 find_character(const TextView *view, SDL_FPoint point) {
	const TextLineFragment line = text_layout_manager_get_line_at(view->manager, point);
	if (point.y < line.y || point.y >= line.y + line.height) return -1;
	const size_t offset = text_selection_get_character_at(view->manager, point), next = text_layout_manager_step(view->manager, offset, false);
	TextSpan span;
	if (!text_layout_manager_get_spans(view->manager, &line, offset, next, &span, 1) || point.x < span.left || point.x >= span.right) return -1;
	return (Sint64)offset;
}

static const char *find_link(const TextView *view, SDL_FPoint point) {
	const Sint64 offset = find_character(view, point);
	if (offset < 0) return NULL;
	const TextStyle style = text_content_storage_get_style(view->storage, (size_t)offset, NULL);
	return text_style_is_link(&style) ? style.link : NULL;
}

// 按住 Command 时保留之前的几处。
static void select_with_kept(TextView *view, const TextSelection *selections, int count) {
	TextSelection *all = SDL_malloc((size_t)(view->kept_count + count) * sizeof *all);
	if (!all) return;
	if (view->kept_count) SDL_memcpy(all, view->kept, (size_t)view->kept_count * sizeof *all);
	SDL_memcpy(all + view->kept_count, selections, (size_t)count * sizeof *all);
	move_selections(view, all, view->kept_count + count, view->kept_count + count - 1);
	SDL_free(all);
}

static void select_to_pointer(TextView *view) {
	const SDL_FPoint point = get_container_point(view, view->pointer);
	if (!view->selects_columns) {
		const TextSelection selection = text_selection_extend_to_point(view->manager, view->pressed, point);
		select_with_kept(view, &selection, 1);
		return;
	}
	TextSelection *columns = SDL_malloc(COLUMN_LIMIT * sizeof *columns);
	const int count = columns ? text_selection_get_columns(view->manager, view->press_point, point, columns, COLUMN_LIMIT) : 0;
	if (count) select_with_kept(view, columns, count);
	SDL_free(columns);
}

// MARK: ---拖动文字---
// 拖动时的预览图，只有选中的文字，没有底色。
typedef struct DragPreview {
	View base;
	const TextView *text;
} DragPreview;

static bool SDLCALL draw_preview(const View *base, ViewDrawContext *ctx) {
	const TextView *view = ((const DragPreview *)(const void *)base)->text;
	for (int i = 0; i < view->selection_count; i++) {
		const StringRange range = text_selection_get_range(&view->selections[i]);
		if (range.length && !text_layout_manager_draw_range(view->manager, range, (SDL_FPoint){view->content.x, view->content.y}, view->text_color, view->link_color, ctx)) return false;
	}
	return true;
}

static bool SDLCALL join_segment(void *context, StringRange range, SDL_FRect rect, float baseline) {
	(void)range, (void)baseline;
	SDL_FRect *bounds = context;
	if (rect.w <= 0) return true;
	if (bounds->w <= 0) *bounds = rect;
	else SDL_GetRectUnionFloat(bounds, &rect, bounds);
	return true;
}

// 看得见的选中文字占据的范围，相对于容器。
static SDL_FRect get_selected_bounds(const TextView *view) {
	StringRange visible = text_layout_manager_get_viewport_range(view->manager);
	if (!visible.length) visible = (StringRange){0, get_length(view)}; // 还没有显示过
	SDL_FRect bounds = {0};
	for (int i = 0; i < view->selection_count; i++) {
		const size_t start = SDL_max(text_selection_get_start(&view->selections[i]), visible.start), end = SDL_min(text_selection_get_end(&view->selections[i]), visible.start + visible.length);
		if (start < end) text_layout_manager_enumerate_segments(view->manager, (StringRange){start, end - start}, TEXT_SEGMENT_STANDARD, join_segment, &bounds);
	}
	return bounds;
}

// 拖到其他地方时为复制，在自己里面为移动，按住 Option 时为复制。移动在放下时完成，见 perform_drop。
static bool begin_dragging_text(TextView *view) {
	static const ViewClass preview_class = {.draw_content = draw_preview};
	static const DraggingSource source = {.within_application = DRAG_OPERATION_COPY | DRAG_OPERATION_GENERIC, .outside_application = DRAG_OPERATION_COPY};
	AttributedText *text = copy_selections(view, false);
	const View *content = &view->content;
	SDL_FRect bounds = get_selected_bounds(view);
	if (!text || bounds.w <= 0) {
		attributed_text_destroy(text);
		return false;
	}
	bounds.x += content->x;
	bounds.y += content->y;
	DragPreview preview = {.text = view};
	view_init(&preview.base);
	preview.base.view_class = &preview_class;
	preview.base.sizing_rule_horizontal = preview.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	preview.base.width = bounds.w;
	preview.base.height = bounds.h;
	preview.base.x = bounds.x;
	preview.base.y = bounds.y;
	const bool plain = is_plain(text);
	char *html = plain ? NULL : attributed_text_copy_html(text, NULL), *rtf = plain ? NULL : attributed_text_copy_rtf(text, NULL);
	const SDL_FPoint origin = view_convert_from_root(&view->base, view_convert_to_root(content, (SDL_FPoint){bounds.x, bounds.y}));
	DraggingItem item = {
		.text = attributed_text_get_string(text), .html = html, .rtf = rtf, .image = view_create_dragging_image(&preview.base), .frame = {origin.x, origin.y, bounds.w, bounds.h}
	};
	const bool began = view_begin_dragging_session(&view->base, &item, 1, &source);
	SDL_DestroySurface(item.image);
	SDL_free(html);
	SDL_free(rtf);
	attributed_text_destroy(text);
	view_destroy(&preview.base);
	return began;
}

// 在选中的文字上，这里按下时可能是拖动。
static bool is_on_selection(const TextView *view, SDL_FPoint point) {
	const Sint64 offset = find_character(view, point);
	for (int i = 0; offset >= 0 && i < view->selection_count; i++) {
		if ((size_t)offset >= text_selection_get_start(&view->selections[i]) && (size_t)offset < text_selection_get_end(&view->selections[i])) return true;
	}
	return false;
}

// MARK: ---拖动列宽---
// point 在哪一条可以拖动的边界上，没有时返回 false。有几层表格时先找最里面的。
static bool find_column_edge(const TextView *view, SDL_FPoint point, ColumnResize *resize) {
	if (!view->editable || !view->selectable || !text_layout_manager_has_tables(view->manager)) return false;
	TextCellBox boxes[TEXT_TABLE_DEPTH_LIMIT];
	const TextLineFragment line = text_layout_manager_get_line_at(view->manager, point);
	for (int i = text_layout_manager_get_cells(view->manager, line.fragment, boxes) - 1; i >= 0; i--) {
		const SDL_FRect *frame = &boxes[i].frame;
		const TextTableCell *cell = boxes[i].cell;
		const bool right = SDL_fabsf(point.x - frame->x - frame->w) <= RESIZE_DISTANCE, left = SDL_fabsf(point.x - frame->x) <= RESIZE_DISTANCE && cell->column;
		if ((!right && !left) || point.y < frame->y || point.y >= frame->y + frame->h) continue;
		*resize = (ColumnResize){.table = cell->table, .offset = line.start, .edge = right ? cell->column + cell->column_span : cell->column, .start = point.x};
		return text_layout_manager_get_column_edges(view->manager, line.fragment, cell->table, resize->edges);
	}
	return false;
}

// 正在拖动的表格现在的范围，已经不在时长度为 0。
static StringRange get_resized_range(const TextView *view) {
	const ColumnResize *resize = view->resize;
	const size_t offset = SDL_min(resize->offset, get_length(view));
	return text_table_cell_get_ancestor(get_cell(view, offset), resize->table) ? get_table_range(view, offset, resize->table) : (StringRange){0};
}

static void update_columns(TextView *view) {
	const StringRange range = get_resized_range(view);
	if (range.length) text_layout_manager_invalidate_layout(view->manager, (StringRange){range.start, range.length - 1});
	view_set_needs_layout(&view->content);
	view_set_needs_display(&view->base);
}

// 先询问应用，里面可能销毁 view。
static void begin_resizing(TextView *view, const ColumnResize *found) {
	view->resize = SDL_malloc(sizeof *view->resize);
	if (!view->resize) return;
	*view->resize = *found;
	text_table_retain(found->table);
	for (int i = 0; i < text_table_get_column_count(found->table); i++) view->resize->widths[i] = text_table_get_column_width(found->table, i, &view->resize->is_fraction[i]);
	finish_composition(view);
	const StringRange range = get_resized_range(view);
	AttributedText *text = range.length ? text_content_storage_copy(view->storage, range) : NULL;
	ViewGuard guard = {view, guards};
	guards = &guard;
	const bool allowed = text && should_change(view, range, attributed_text_get_string(text));
	guards = guard.outer;
	attributed_text_destroy(text);
	if (!guard.view || allowed) return;
	text_table_release(view->resize->table);
	SDL_free(view->resize);
	view->resize = NULL;
}

// 离前后的边界至少 1，其他列不变。
static void resize_column(TextView *view, float x) {
	ColumnResize *resize = view->resize;
	const int count = text_table_get_column_count(resize->table), edge = resize->edge;
	float edges[TEXT_TABLE_COLUMN_LIMIT + 1];
	SDL_memcpy(edges, resize->edges, sizeof edges);
	edges[edge] += x - resize->start;
	if (edge < count) edges[edge] = SDL_min(edges[edge], edges[edge + 1] - 1);
	edges[edge] = SDL_max(edges[edge], edges[edge - 1] + 1);
	if (!resize->changed && edges[edge] == resize->edges[edge]) return;
	resize->changed = true;
	for (int i = 0; i < count; i++) text_table_set_column_width(resize->table, i, edges[i + 1] - edges[i], false);
	update_columns(view);
}

static void end_resizing(TextView *view, bool commits) {
	ColumnResize *resize = view->resize;
	const StringRange range = get_resized_range(view);
	float widths[TEXT_TABLE_COLUMN_LIMIT];
	for (int i = 0; i < text_table_get_column_count(resize->table); i++) {
		widths[i] = text_table_get_column_width(resize->table, i, NULL);
		text_table_set_column_width(resize->table, i, resize->widths[i], resize->is_fraction[i]);
	}
	if (resize->changed) update_columns(view);
	AttributedText *text = commits && resize->changed && range.length ? text_content_storage_copy(view->storage, range) : NULL;
	AttributedText *table = text ? text_table_create_resized(text, resize->table, widths) : NULL;
	attributed_text_destroy(text);
	if (table) {
		text_history_end_step(view->history);
		edit_range(view, range, table, TEXT_EDIT_OTHER);
		text_history_end_step(view->history);
		view->reveals_caret = false;
	}
	text_table_release(resize->table);
	SDL_free(resize);
	view->resize = NULL;
}

// MARK: ---点击和拖动---
static void begin_selecting(TextView *view, const Touch *touch) {
	static const TextGranularity granularities[] = {TEXT_GRANULARITY_CHARACTER, TEXT_GRANULARITY_WORD, TEXT_GRANULARITY_PARAGRAPH};
	View *base = &view->base;
	const int clicks = SDL_clamp(touch->tap_count, 1, 3);
	const bool extends = base->is_first_responder && touch->modifiers & SDL_KMOD_SHIFT && clicks == 1;
	finish_composition(view);
	view->pending = false;
	view->selecting = true;
	view->scroll_time = 0;
	view->press_point = get_container_point(view, view->pointer);
	view->selects_columns = touch->modifiers & SDL_KMOD_ALT && clicks == 1 && !extends;
	view->kept_count = 0;
	if (touch->modifiers & COMMAND_MOD && base->is_first_responder && !extends) { // 双击时，第一次点击已经增加了一处
		SDL_free(view->kept);
		const int count = view->selection_count - (clicks > 1);
		view->kept = count > 0 ? SDL_malloc((size_t)count * sizeof *view->kept) : NULL;
		for (int i = 0; view->kept && i < view->selection_count; i++) {
			if (clicks == 1 || i != view->primary) view->kept[view->kept_count++] = view->selections[i];
		}
	}
	const size_t anchor = get_primary(view)->anchor;
	view->pressed = text_selection_at_point(view->manager, view->press_point, granularities[clicks - 1]);
	TextSelection selection = view->pressed;
	if (extends) {
		view->pressed = (TextSelection){.anchor = anchor, .caret = anchor};
		selection = text_selection_extend_to_point(view->manager, view->pressed, view->press_point);
	}
	select_with_kept(view, &selection, 1);
	view_become_first_responder(base);
	reset_caret(view);
	view->reveals_caret = clicks == 1; // 选中很长的一段时不滚动到末尾
}

static bool SDLCALL touch_began(View *base, Touch *touch) {
	TextView *view = to_text(base);
	view->scrolls_bar = scroll_view_responder.touch_began(base, touch);
	view->moved = false;
	view->pointer = touch_get_location(touch, base);
	if (view->scrolls_bar) return true;
	if (!view->selectable || touch->type == TOUCH_DIRECT) {
		view->press_point = get_container_point(view, view->pointer);
		view->pending = view->selectable; // 手指可能只是滚动，点击在离开时才算
		return true;
	}
	view->press_point = get_container_point(view, view->pointer);
	if (view->find_bar) find_bar_end_searching(view->find_bar, false); // 之后按点击的位置选择
	ColumnResize edge;
	if (find_column_edge(view, view->press_point, &edge)) {
		begin_resizing(view, &edge);
		return true;
	}
	const bool plain_click = touch->tap_count <= 1 && !(touch->modifiers & (SDL_KMOD_SHIFT | COMMAND_MOD));
	if (plain_click && is_on_selection(view, view->press_point)) { // 松开时才算点击
		view->may_drag = true;
		view->press_time = SDL_GetTicksNS();
		view_become_first_responder(base);
		view_set_needs_display(base); // 到时间之后改变指针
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
	const SDL_FPoint point = touch_get_location(touch, base), start = get_container_point(view, point);
	if (view->resize) {
		resize_column(view, start.x);
		return;
	}
	view->moved |= SDL_fabsf(start.x - view->press_point.x) > CLICK_DISTANCE || SDL_fabsf(start.y - view->press_point.y) > CLICK_DISTANCE;
	if (view->may_drag && view->moved) {
		view->may_drag = false;
		if (SDL_GetTicksNS() - view->press_time >= DRAG_DELAY && begin_dragging_text(view)) return; // 里面可能已经改变
		begin_selecting(view, touch);
	}
	if (view->pending && SDL_fabsf(point.x - view->pointer.x) >= SELECT_DISTANCE) begin_selecting(view, touch);
	if (!view->selecting) return;
	view->pointer = point;
	select_to_pointer(view);
	view->reveals_caret = false; // 到边缘之外时由 update 滚动
	finish_event(view);
}

static void SDLCALL touch_cancelled(View *base, Touch *touch) {
	TextView *view = to_text(base);
	if (view->scrolls_bar) scroll_view_responder.touch_cancelled(base, touch);
	if (view->resize) end_resizing(view, false);
	view->pending = view->selecting = view->scrolls_bar = view->may_drag = false;
	view->kept_count = 0;
}

// 点击链接和图片，返回 view 是否仍然存在。
static bool open_at(TextView *view, SDL_FPoint point) {
	const Sint64 offset = find_character(view, point);
	if (offset < 0) return true;
	ViewGuard guard = {view, guards};
	guards = &guard;
	const TextAttachment *attachment = text_content_storage_get_attachment(view->storage, (size_t)offset);
	bool handled = false;
	if (attachment && view->on_attachment) {
		const TextAttachment copied_attachment = *attachment; // 里面可能会修改文字
		handled = view->on_attachment(view, &copied_attachment, (StringRange){(size_t)offset, text_layout_manager_step(view->manager, (size_t)offset, false) - (size_t)offset});
	}
	char *link = guard.view && !handled && find_link(view, point) ? SDL_strdup(find_link(view, point)) : NULL;
	if (link && view->on_link) view->on_link(view, link);
	else if (link) SDL_OpenURL(link);
	SDL_free(link);
	guards = guard.outer;
	return guard.view != NULL;
}

static void SDLCALL touch_ended(View *base, Touch *touch) {
	TextView *view = to_text(base);
	if (view->scrolls_bar) {
		scroll_view_responder.touch_ended(base, touch);
		view->scrolls_bar = false;
		return;
	}
	if (view->resize) {
		end_resizing(view, true);
		finish_event(view);
		return;
	}
	const bool tapped = (view->pending && touch->tap_count) || view->may_drag, clicked = !view->moved && touch->tap_count == 1 && !(touch->modifiers & (SDL_KMOD_SHIFT | COMMAND_MOD | SDL_KMOD_ALT));
	if (tapped) begin_selecting(view, touch);
	touch_cancelled(base, touch);
	if (clicked && !open_at(view, view->press_point)) return;
	if (tapped) finish_event(view);
}

// 横向移动用来选择文字，竖向移动时可以滚动，与 TextField 相同。
static bool SDLCALL can_cancel_tracking(View *base, const Touch *touch, bool vertical) {
	const TextView *view = to_text(base);
	return scroll_view_responder.can_cancel_tracking(base, touch, vertical) && vertical && !view->selecting;
}

static SDL_SystemCursor SDLCALL cursor_for_location(View *base, SDL_FPoint location) {
	const TextView *view = to_text(base);
	if (scroll_view_responder.accepts_first_mouse(base, location)) return base->cursor;
	if (view->may_drag && SDL_GetTicksNS() - view->press_time >= DRAG_DELAY) return SDL_SYSTEM_CURSOR_DEFAULT; // 可以拖动了
	if (view->resize || (!view->selecting && find_column_edge(view, get_container_point(view, location), &(ColumnResize){0}))) return SDL_SYSTEM_CURSOR_EW_RESIZE;
	if (find_link(view, get_container_point(view, location))) return SDL_SYSTEM_CURSOR_POINTER;
	return view->selectable ? SDL_SYSTEM_CURSOR_TEXT : base->cursor;
}

// MARK: ---拼写---
static const TextMenuSource menu_source; // 在后面
#define SPELLING_PERIOD 4.0f // 每隔 4 一个直径为 3 的圆点，从 drawSpellingUnderlineForGlyphRange: 中读取
#define SPELLING_SIZE 3.0f

// 正在显示的拼写菜单，所有输入框共用。
static struct {
	Menu *menu;
	TextView *view; // 销毁时清空
	StringRange range;
} spelling_menu;

static char *copy_word(const TextView *view, StringRange range) {
	AttributedText *text = text_content_storage_copy(view->storage, range);
	char *word = text ? SDL_strdup(attributed_text_get_string(text)) : NULL;
	attributed_text_destroy(text);
	return word;
}

static void SDLCALL choose_guess(MenuItem *item) {
	if (spelling_menu.view) text_view_replace_ranges(spelling_menu.view, &spelling_menu.range, 1, menu_item_get_title(item));
}

static void dismiss_word(bool learns) {
	TextView *view = spelling_menu.view;
	char *word = view && view->spelling ? copy_word(view, spelling_menu.range) : NULL;
	if (!word) return;
	if (learns) text_spelling_learn(view->spelling, word);
	else text_spelling_ignore(view->spelling, word);
	SDL_free(word);
	view_set_needs_display(&view->base);
}

static void SDLCALL ignore_spelling(MenuItem *item) {
	(void)item;
	dismiss_word(false);
}

static void SDLCALL learn_spelling(MenuItem *item) {
	(void)item;
	dismiss_word(true);
}

// 依次为建议、忽略和学习，再接上平时的菜单。顺序与 NSTextView 相同。
static Menu *create_spelling_menu(TextView *view, StringRange range) {
	const bool chinese = prefers_chinese();
	char *word = copy_word(view, range);
	const TextStyle style = text_content_storage_get_style(view->storage, range.start, NULL);
	int count = 0;
	char **guesses = word ? text_spelling_copy_guesses(view->spelling, word, style.attributes & TEXT_LANGUAGE ? style.language : NULL, &count) : NULL;
	if (!spelling_menu.menu) spelling_menu.menu = menu_create();
	Menu *menu = spelling_menu.menu;
	spelling_menu.view = view;
	spelling_menu.range = range;
	if (menu) menu_remove_all_items(menu);
	for (int i = 0; i < count; i++) {
		if (menu && guesses[i]) menu_add_item(menu, guesses[i], choose_guess, 0);
		SDL_free(guesses[i]);
	}
	SDL_free(guesses);
	SDL_free(word);
	if (!menu) return NULL;
	MenuItem *none = count ? NULL : menu_add_item(menu, chinese ? "未找到猜测的内容" : "No Guesses Found", NULL, 0);
	if (none) none->enabled = false;
	menu_add_separator(menu);
	menu_add_item(menu, chinese ? "忽略拼写" : "Ignore Spelling", ignore_spelling, 0);
	menu_add_item(menu, chinese ? "学习拼写" : "Learn Spelling", learn_spelling, 0);
	menu_add_separator(menu);
	text_add_edit_items(menu);
	menu->text_source = &menu_source;
	return menu;
}

typedef struct SpellingDraw {
	const TextView *view;
	ViewDrawContext *ctx;
	SDL_Color color;
	bool failed;
} SpellingDraw;

// 点在行的底部，下面放不下时紧挨着基线。宽度取 4 的整数倍。
static bool SDLCALL draw_dots(void *context, StringRange range, SDL_FRect rect, float baseline) {
	(void)range;
	SpellingDraw *draw = context;
	const View *content = &draw->view->content;
	const float left = SDL_ceilf(content->x + rect.x), length = SDL_floorf(content->x + rect.x + rect.w) - left, top = SDL_ceilf(content->y + baseline);
	const float space = SDL_floorf(content->y + rect.y + rect.h) - top, y = top + SDL_max(space - SPELLING_SIZE, 0);
	for (float x = 0; x < length && !draw->failed; x += SPELLING_PERIOD) draw->failed = !control_draw_shape((SDL_FRect){left + x, y, SPELLING_SIZE, SPELLING_SIZE}, SPELLING_SIZE / 2, draw->color, draw->ctx);
	return !draw->failed;
}

static bool draw_marks(const TextView *view, const StringRange *ranges, int count, SDL_Color color, ViewDrawContext *ctx) {
	const StringRange visible = text_layout_manager_get_viewport_range(view->manager);
	SpellingDraw draw = {.view = view, .ctx = ctx, .color = color};
	for (int i = SDL_max(text_search_get_index(ranges, count, visible.start) - 1, 0); i < count && ranges[i].start <= visible.start + visible.length && !draw.failed; i++) {
		text_layout_manager_enumerate_segments(view->manager, ranges[i], TEXT_SEGMENT_STANDARD, draw_dots, &draw);
	}
	return !draw.failed;
}

static bool draw_spelling(const TextView *view, ViewDrawContext *ctx) {
	int count, grammar_count;
	const StringRange *words = text_spelling_get_words(view->spelling, &count), *grammar = text_spelling_get_grammar(view->spelling, &grammar_count);
	// 依次为 textSpellingIndicatorColor 和 textGrammarIndicatorColor。
	return draw_marks(view, grammar, grammar_count, ctx->dark ? (SDL_Color){50, 215, 75, 216} : (SDL_Color){25, 175, 50, 191}, ctx) &&
		draw_marks(view, words, count, ctx->dark ? (SDL_Color){255, 140, 140, 216} : (SDL_Color){255, 59, 48, 191}, ctx);
}

void text_view_set_checks_spelling(TextView *view, bool checks_spelling) {
	view->checks_spelling = checks_spelling;
	if (checks_spelling && !view->spelling) view->spelling = text_spelling_create();
	if (view->spelling) text_spelling_set_checks_grammar(view->spelling, view->checks_grammar);
	if (!checks_spelling) {
		text_spelling_destroy(view->spelling);
		view->spelling = NULL;
	}
	view_set_needs_display(&view->base);
}

void text_view_set_checks_grammar(TextView *view, bool checks_grammar) {
	view->checks_grammar = checks_grammar;
	if (view->spelling) text_spelling_set_checks_grammar(view->spelling, checks_grammar);
	view_set_needs_display(&view->base);
}

void text_view_set_substitutions(TextView *view, Uint32 substitutions) {
	view->substitutions = substitutions;
	view->typed.length = 0;
}

// 与系统相同：点在选中的文字上时保留选择，否则选中点击处的词，再弹出菜单。
static Menu *SDLCALL menu_for_location(View *base, SDL_FPoint location) {
	TextView *view = to_text(base);
	if (!view->selectable) return base->menu;
	finish_composition(view);
	const SDL_FPoint point = get_container_point(view, location);
	const size_t offset = text_selection_get_character_at(view->manager, point);
	bool inside = false;
	for (int i = 0; i < view->selection_count; i++) inside |= text_selection_get_start(&view->selections[i]) <= offset && offset < text_selection_get_end(&view->selections[i]);
	if (!inside) {
		const bool reveals = view->reveals_caret;
		move_selection(view, text_selection_at_point(view->manager, point, TEXT_GRANULARITY_WORD));
		view->reveals_caret = reveals;
	}
	view_become_first_responder(base);
	ViewGuard guard = {view, guards};
	guards = &guard;
	finish_event(view);
	guards = guard.outer;
	if (!guard.view) return NULL;
	if (base->menu) return base->menu;
	const StringRange word = view->spelling && view->editable ? text_spelling_get_word_at(view->spelling, offset) : (StringRange){0};
	spelling_menu.view = NULL;
	return word.length ? create_spelling_menu(view, word) : text_get_edit_menu(&menu_source);
}

// MARK: ---接收拖放---
// 放在 offset 时怎样处理。不能放进正在拖动的文字里面，移动时也不能放在它的两边。
static DragOperation get_drop_operation(const TextView *view, const DraggingInfo *info, size_t offset) {
	const bool own = info->source == &view->base, moves = own && info->source_operations & DRAG_OPERATION_GENERIC;
	if (!view->editable) return DRAG_OPERATION_NONE;
	for (int i = 0; own && i < view->selection_count; i++) {
		const size_t start = text_selection_get_start(&view->selections[i]), end = text_selection_get_end(&view->selections[i]);
		if (moves ? offset >= start && offset <= end : offset > start && offset < end) return DRAG_OPERATION_NONE;
	}
	if (moves) return DRAG_OPERATION_GENERIC;
	return info->source_operations & DRAG_OPERATION_COPY ? DRAG_OPERATION_COPY : info->source_operations & DRAG_OPERATION_GENERIC;
}

static DragOperation SDLCALL update_drop(View *base, const DraggingInfo *info) {
	TextView *view = to_text(base);
	const SDL_FPoint point = get_container_point(view, dragging_info_get_location(info, base));
	const TextSelection place = text_selection_at_point(view->manager, point, TEXT_GRANULARITY_CHARACTER);
	const DragOperation operation = get_drop_operation(view, info, place.caret);
	if (operation != DRAG_OPERATION_NONE != view->shows_drop || place.caret != view->drop_place.caret) view_set_needs_display(base);
	view->shows_drop = operation != DRAG_OPERATION_NONE;
	view->drop_place = place;
	return operation;
}

static void SDLCALL end_drop(View *base, const DraggingInfo *info) {
	(void)info;
	to_text(base)->shows_drop = false;
	view_set_needs_display(base);
}

// 放下的内容，可以有样式时返回富文本，否则为文字。
static AttributedText *create_dropped(const TextView *view, const DraggingInfo *info) {
	AttributedText *result = attributed_text_create(NULL);
	for (int i = 0; result && i < info->item_count; i++) {
		const DraggingItem *item = &info->items[i];
		AttributedText *piece = view->allows_editing_attributes ? parse_rich_text(item->rtf, item->html) : NULL;
		const char *text = item->text ? item->text : item->url ? item->url : item->file;
		if (!piece && text) piece = create_piece(text, SDL_strlen(text), view->allows_editing_attributes ? get_style_at(view, view->drop_place.caret) : (TextStyle){0}, (ParagraphStyle){0});
		if (!piece) continue;
		if (attributed_text_get_length(result)) attributed_text_append(result, "\n", (TextStyle){0});
		attributed_text_replace(result, (StringRange){attributed_text_get_length(result), 0}, piece);
		attributed_text_destroy(piece);
	}
	if (result && attributed_text_get_length(result)) return result;
	attributed_text_destroy(result);
	return NULL;
}

// 放下之后选中它。移动时先放到新的位置，再去掉原来的，只需要撤销一次。
static bool drop_text(TextView *view, const DraggingInfo *info, size_t offset, bool moves) {
	const int count = view->selection_count;
	const bool rich = moves || view->allows_editing_attributes;
	AttributedText *text = info->source == &view->base ? copy_selections(view, moves) : create_dropped(view, info);
	StringRange *old = moves ? SDL_malloc((size_t)count * sizeof *old) : NULL;
	if (!text || (moves && !old)) {
		attributed_text_destroy(text);
		SDL_free(old);
		return false;
	}
	for (int i = 0; old && i < count; i++) old[i] = text_selection_get_range(&view->selections[i]);
	const size_t before = get_length(view);
	text_history_end_step(view->history);
	text_history_begin_group(view->history);
	bool ok = replace_ranges(view, &(StringRange){offset, 0}, 1, rich ? NULL : attributed_text_get_string(text), rich ? text : NULL, TEXT_EDIT_OTHER, true);
	size_t added = ok ? get_length(view) - before : 0, start = offset;
	if (ok && moves) {
		size_t removed = 0;
		for (int i = 0; i < count; i++) {
			if (old[i].start >= offset) old[i].start += added;
			else removed += old[i].length;
		}
		const size_t length = get_length(view);
		ok = replace_ranges(view, old, count, "", NULL, TEXT_EDIT_OTHER, true);
		if (ok) {
			start = offset - SDL_min(removed, offset);
			if (length - get_length(view) < removed) start = offset - SDL_min(length - get_length(view), offset); // 表格的换行符留下了
		}
	}
	if (view->history) text_history_end_group(view->history);
	if (ok) move_selection(view, (TextSelection){.anchor = start, .caret = start + added});
	attributed_text_destroy(text);
	SDL_free(old);
	return ok;
}

static bool SDLCALL perform_drop(View *base, const DraggingInfo *info) {
	TextView *view = to_text(base);
	const DragOperation operation = update_drop(base, info);
	view->shows_drop = false;
	if (!operation) return false;
	finish_composition(view);
	ViewGuard guard = {view, guards};
	guards = &guard;
	const bool ok = drop_text(view, info, view->drop_place.caret, operation == DRAG_OPERATION_GENERIC && info->source == base);
	guards = guard.outer;
	if (!guard.view) return ok;
	if (ok) view_become_first_responder(base);
	finish_event(view);
	return ok;
}

// 选中的第一行，没有选中时为光标。
static bool SDLCALL selection_anchor_rect(View *base, SDL_FRect *rect) {
	TextView *view = to_text(base);
	const TextSelection *selection = get_primary(view);
	const size_t start = text_selection_get_start(selection), end = text_selection_get_end(selection);
	const TextLineFragment line = text_layout_manager_get_line_for(view->manager, start, selection->upstream && start == end);
	const float left = text_layout_manager_get_x(view->manager, &line, start), right = text_layout_manager_get_x(view->manager, &line, SDL_min(end, line.end));
	const SDL_FPoint corner = view_convert_from_root(base, view_convert_to_root(&view->content, (SDL_FPoint){view->content.x + SDL_min(left, right), view->content.y + line.y}));
	const float top = SDL_clamp(corner.y, base->y, base->y + base->height);
	*rect = (SDL_FRect){corner.x, top, SDL_fabsf(right - left), SDL_max(0, SDL_min(corner.y + line.height, base->y + base->height) - top)};
	return true;
}

static void SDLCALL first_responder_changed(View *base) {
	TextView *view = to_text(base);
	finish_composition(view);
	text_history_end_step(view->history);
	if (!base->is_first_responder) view->selecting = false;
	const bool reveals = view->reveals_caret;
	reset_caret(view);
	view->reveals_caret = reveals;
	if (view->changed) finish_event(view);
}

static bool SDLCALL can_become_first_responder(const View *base) {
	return to_text(base)->selectable;
}

// MARK: ---附件---
static TextAttachmentSize measure_view(const View *view) {
	return (TextAttachmentSize){view->width, view->height, SDL_min(view->actual_min_width, view->width)};
}

static bool is_attached(const TextView *view, const View *child) {
	for (int i = 0; i < view->attachment_count; i++) {
		if (view->attachments[i].view == child) return true;
	}
	return false;
}

// 让子视图与内容中的视图附件一致，顺序也相同，Tab 键按这个顺序切换。
static void update_subviews(TextView *view) {
	View *content = &view->content;
	if (text_content_storage_has_source(view->storage)) return; // 不支持视图附件
	const AttributedText *text = text_content_storage_get_text(view->storage);
	if (attributed_text_get_version(text) == view->attachment_version) return;
	view->attachment_version = attributed_text_get_version(text);
	int count, views = 0;
	const TextStyleRun *runs = attributed_text_get_runs(text, &count);
	for (int i = 0; i < count; i++) views += runs[i].attachment.view != NULL;
	if (!views && !view->attachment_count) return;
	TextViewAttachment *attachments = views ? SDL_calloc((size_t)views, sizeof *attachments) : NULL;
	if (views && !attachments) return;
	views = 0;
	for (int i = 0; i < count; i++) {
		if (runs[i].attachment.view) attachments[views++] = (TextViewAttachment){.view = runs[i].attachment.view, .offset = runs[i].start};
	}
	TextViewAttachment *old = view->attachments;
	const int old_count = view->attachment_count;
	for (View *child = content->first_child, *next; child; child = next) {
		next = child->next_sibling;
		bool listed = !is_attached(view, child);
		for (int i = 0; !listed && i < views; i++) listed = attachments[i].view == child;
		if (!listed) view_remove_from_superview(child);
	}
	for (int i = 0; i < views; i++) {
		for (int k = 0; k < old_count; k++) {
			if (old[k].view == attachments[i].view) attachments[i].width = old[k].width, attachments[i].height = old[k].height;
		}
		if (attachments[i].view->parent == content && (i == 0 || attachments[i].view->prev_sibling == attachments[i - 1].view)) continue;
		view_add_subview(content, attachments[i].view);
		attachments[i].view->follows_parent = true; // 换行时跟随文字，直接到位
	}
	SDL_free(old);
	view->attachments = attachments;
	view->attachment_count = views;
}

// 太宽时缩小到一行以内，大小改变时重新排版所在的段落。
static void size_attachments(TextView *view) {
	const float width = text_layout_manager_get_container(view->manager).width;
	for (int i = 0; i < view->attachment_count; i++) {
		TextViewAttachment *attachment = &view->attachments[i];
		View *child = attachment->view;
		if (child->parent != &view->content) continue;
		const bool grows = child->sizing_rule_horizontal == SIZING_RULE_GROW;
		if (width > 0 && (grows || child->width > width)) child->width = SDL_max(child->actual_min_width, grows && child->max_width > 0 ? SDL_min(width, child->max_width) : width);
		if (child->width == attachment->width && child->height == attachment->height) continue;
		attachment->width = child->width;
		attachment->height = child->height;
		text_layout_manager_invalidate_layout(view->manager, (StringRange){attachment->offset, 1});
	}
}

// 只放置看得见的，其他的不显示。
static void place_attachments(TextView *view) {
	const StringRange visible = text_layout_manager_get_viewport_range(view->manager);
	for (int i = 0; i < view->attachment_count; i++) {
		const TextViewAttachment *attachment = &view->attachments[i];
		View *child = attachment->view;
		SDL_FRect rect;
		if (child->parent != &view->content) continue;
		child->omitted = attachment->offset < visible.start || attachment->offset > visible.start + visible.length || !text_layout_manager_get_attachment_rect(view->manager, attachment->offset, &rect);
		if (child->omitted) continue;
		rect = (SDL_FRect){view->content.x + rect.x, view->content.y + rect.y, child->width, child->height};
		if (child->x != rect.x || child->y != rect.y || !child->internal.layout.valid) view_layout_in(child, rect);
	}
}

static bool SDLCALL layout_content(View *content, LayoutStep step) {
	TextView *view = from_content(content);
	if (step == LAYOUT_PREPARE) update_subviews(view);
	if (!view->attachment_count) return false;
	if (step == LAYOUT_WIDTH) size_attachments(view);
	return true; // 位置在 prepare_draw 中确定
}

// MARK: ---滚动---
static void update_content_size(TextView *view) {
	const EdgeInset *padding = &view->base.padding;
	const SDL_FPoint size = text_layout_manager_get_usage_size(view->manager);
	view->content.height = size.y;
	scroll_view_set_content(&view->scroll, view->scroll.magnification.content.x, view->content.height + padding->top + padding->bottom);
	view_set_needs_layout(&view->content);
}

// 看得见的范围，相对于第一行。
static void get_visible_range(const TextView *view, double *top, double *bottom) {
	*top = (double)(scroll_view_get_offset(&view->scroll).y + view->base.y - view->content.y);
	*bottom = *top + (double)SDL_max(view->scroll.y.viewport, 1);
}

// 滚动最短的距离。start 和 end 相对于滚动的内容。
static float reveal(float offset, float viewport, float start, float end) {
	if (start < offset || end - start > viewport) return start;
	return SDL_max(offset, end - viewport);
}

// 让光标显示出来。第一行和最后一行时连同边距一起显示。
static void reveal_caret(TextView *view) {
	const SDL_FRect rect = get_caret_rect(view, get_primary(view));
	const View *base = &view->base, *content = &view->content;
	const float height = text_layout_manager_get_usage_size(view->manager).y;
	const bool first = rect.y <= content->y, last = rect.y + rect.h >= content->y + height - 0.5f;
	const SDL_FPoint offset = scroll_view_get_offset(&view->scroll);
	const float y = reveal(offset.y, view->scroll.y.viewport, first ? 0 : rect.y - base->y, rect.y + rect.h - base->y + (last ? base->padding.bottom : 0));
	float x = offset.x;
	if (!view->wraps_lines) x = reveal(offset.x, view->scroll.x.viewport, rect.x <= content->x ? 0 : rect.x - base->x - PADDING, rect.x + rect.w - base->x + PADDING);
	if (y != offset.y || x != offset.x) scroll_view_scroll_to(&view->scroll, x, y);
}

// 排版看得见的部分。高度改变时，已经看得见的文字不动。
// 已经能完整看见时不滚动，否则放到正中间，与 scrollRangeToVisible: 相同。
static void reveal_range(TextView *view) {
	const size_t start = SDL_min(view->revealed_range.start, get_length(view));
	const TextLineFragment line = text_layout_manager_get_line_for(view->manager, start, false);
	const SDL_FPoint offset = scroll_view_get_offset(&view->scroll);
	const float top = view->content.y + line.y - view->base.y, viewport = view->scroll.y.viewport;
	float x = offset.x, y = offset.y;
	if (top < y || top + line.height > y + viewport) y = SDL_max(top + line.height / 2 - viewport / 2, 0);
	if (!view->wraps_lines) {
		const float left = view->content.x - view->base.x + text_layout_manager_get_x(view->manager, &line, start);
		const float right = view->content.x - view->base.x + text_layout_manager_get_x(view->manager, &line, SDL_clamp(start + view->revealed_range.length, start, line.end));
		x = reveal(x, view->scroll.x.viewport, left <= view->scroll.x.viewport - PADDING ? 0 : left - PADDING, right + PADDING);
	}
	if (x != offset.x || y != offset.y) scroll_view_scroll_to(&view->scroll, x, y);
}

static void SDLCALL prepare_draw(View *base) {
	TextView *view = to_text(base);
	TextLayoutManager *manager = view->manager;
	double top, bottom, shift;
	if (view->restores_top) { // 宽度改变之后，最上面仍然是原来的文字
		const TextLineFragment line = text_layout_manager_get_line_for(manager, SDL_min(view->top_offset, get_length(view)), false);
		scroll_view_scroll_to(&view->scroll, 0, view->content.y - base->y + line.y + view->top_distance);
		view->restores_top = false;
	}
	for (int pass = 0; pass < 4; pass++) {
		if (view->reveals_caret) reveal_caret(view);
		if (view->reveals_range) reveal_range(view);
		get_visible_range(view, &top, &bottom);
		const float height = view->content.height;
		const bool changed = text_layout_manager_layout_viewport(manager, top, bottom, &shift);
		if (!changed && height == text_layout_manager_get_usage_size(manager).y) break;
		if (shift != 0) scroll_view_shift(&view->scroll, shift);
		update_content_size(view);
	}
	view->reveals_caret = view->reveals_range = false;
	get_visible_range(view, &top, &bottom);
	const TextLineFragment line = text_layout_manager_get_line_at(manager, (SDL_FPoint){0, (float)SDL_max(top, 0)});
	view->top_offset = line.start;
	view->top_distance = (float)top - line.y;
	place_attachments(view);
}

static Size SDLCALL fitting_size(View *content, float width, float height) {
	(void)height;
	TextView *view = from_content(content);
	TextLayoutManager *manager = view->manager;
	text_layout_manager_set_alignment(manager, view->base.alignment_x);
	if (width == FLT_MAX) return (Size){.width = view->wraps_lines ? DEFAULT_WIDTH : text_layout_manager_get_usage_size(manager).x + CARET_WIDTH};
	TextContainer container = text_layout_manager_get_container(manager);
	const float wanted = view->wraps_lines ? width : 0;
	if (container.width > 0 && container.width != wanted && view->top_offset) view->restores_top = true;
	container.width = wanted;
	text_layout_manager_set_container(manager, container);
	text_layout_manager_ensure_short_layout(manager);
	return (Size){.width = width, .height = text_layout_manager_get_usage_size(manager).y};
}

static float SDLCALL get_min_width(View *content) {
	(void)content;
	return MIN_WIDTH;
}

// MARK: ---更新---
#define SUBSTITUTE_DELAY SDL_MS_TO_NS(300) // 停止输入之后多久替换，与检查拼写相同
static void SDLCALL substitute(View *base);

static bool SDLCALL update(View *base, Uint64 now, Uint64 *next) {
	TextView *view = to_text(base);
	bool changed = scroll_view_class.update(base, now, next);
	const float above = base->y - view->pointer.y, below = view->pointer.y - base->y - view->scroll.y.viewport;
	const float before = view->wraps_lines ? 0 : base->x - view->pointer.x, after = view->wraps_lines ? 0 : view->pointer.x - base->x - view->scroll.x.viewport;
	if (view->selecting && (above > 0 || below > 0 || before > 0 || after > 0)) { // 拖到边缘之外，离得越远滚动得越快
		const SDL_FPoint offset = scroll_view_get_offset(&view->scroll);
		const double elapsed = view->scroll_time ? SDL_min((double)(now - view->scroll_time) / SDL_NS_PER_SECOND, SCROLL_TIME) : 0;
		const float part = (float)(elapsed / SCROLL_TIME), y = (above > 0 ? -above : SDL_max(below, 0)) * part, x = (before > 0 ? -before : SDL_max(after, 0)) * part;
		view->scroll_time = now;
		if ((y != 0 || x != 0) && scroll_view_scroll_to(&view->scroll, offset.x + x, offset.y + y)) {
			select_to_pointer(view);
			view->reveals_caret = false;
			changed = true;
		}
		view_request_update(next, now);
	} else {
		view->scroll_time = 0;
	}
	if (view->find_bar) changed |= find_bar_update(view->find_bar, now, next);
	if (view->spelling && view->editable && !view->mark_length) {
		const bool typing = base->is_first_responder && text_selection_is_empty(get_primary(view));
		changed |= text_spelling_update(view->spelling, view->storage, text_layout_manager_get_viewport_range(view->manager), typing ? get_primary(view)->caret : SIZE_MAX, now, next);
	}
	if (view->typed.length && !view->mark_length) {
		if (!view->typed_time) view->typed_time = now + SUBSTITUTE_DELAY;
		if (now >= view->typed_time) view_perform_after_update(base, substitute);
		else view_request_update(next, view->typed_time);
	}
	if (view->may_drag && now < view->press_time + DRAG_DELAY) view_request_update(next, view->press_time + DRAG_DELAY);
	if (!base->is_first_responder || !view->editable || !text_window_is_active(view->window)) return changed;
	bool shows_caret = false;
	for (int i = 0; i < view->selection_count; i++) shows_caret |= text_selection_is_empty(&view->selections[i]);
	if (!shows_caret) return changed;
	const Uint64 elapsed = now > view->blink_start ? SDL_NS_TO_MS(now - view->blink_start) : 0;
	Uint64 steady;
	const float alpha = text_get_caret_alpha(elapsed, &steady);
	view_request_update(next, now + SDL_MS_TO_NS(steady));
	changed |= alpha != view->caret_alpha;
	view->caret_alpha = alpha;
	return changed;
}

// MARK: ---绘制---
typedef struct SegmentDraw {
	const TextView *view;
	ViewDrawContext *ctx;
	SDL_Color color;
	float thickness; // 0 为选中的底色，否则为组字的下划线
	bool failed;
} SegmentDraw;

static bool SDLCALL draw_segment(void *context, StringRange range, SDL_FRect rect, float baseline) {
	(void)range;
	SegmentDraw *draw = context;
	rect.x += draw->view->content.x;
	rect.y += draw->view->content.y;
	if (draw->thickness > 0) rect = (SDL_FRect){rect.x, draw->view->content.y + baseline + 2, rect.w, draw->thickness};
	draw->failed = !control_draw_shape(rect, 0, draw->color, draw->ctx);
	return !draw->failed;
}

// 只处理看得见的部分，选中全部内容时不会变慢。
static bool draw_selections(const TextView *view, StringRange visible, SDL_Color color, ViewDrawContext *ctx) {
	SegmentDraw draw = {.view = view, .ctx = ctx, .color = color};
	for (int i = 0; i < view->selection_count && !draw.failed; i++) {
		const size_t start = SDL_max(text_selection_get_start(&view->selections[i]), visible.start);
		const size_t end = SDL_min(text_selection_get_end(&view->selections[i]), visible.start + visible.length + 1);
		if (start < end) text_layout_manager_enumerate_segments(view->manager, (StringRange){start, end - start}, TEXT_SEGMENT_SELECTION, draw_segment, &draw);
	}
	return !draw.failed;
}

// 组字中的文字下面的线，正在选字的部分更粗。
static bool draw_mark(const TextView *view, ViewDrawContext *ctx) {
	SegmentDraw draw = {.view = view, .ctx = ctx, .color = view->text_color, .thickness = 1};
	text_layout_manager_enumerate_segments(view->manager, (StringRange){view->mark_start, view->mark_length}, TEXT_SEGMENT_STANDARD, draw_segment, &draw);
	draw.thickness = 2;
	if (view->clause_length && !draw.failed) text_layout_manager_enumerate_segments(view->manager, (StringRange){view->clause_start, view->clause_length}, TEXT_SEGMENT_STANDARD, draw_segment, &draw);
	return !draw.failed;
}

static bool draw_placeholder(TextView *view, ViewDrawContext *ctx) {
	TTF_Font *font = text_layout_manager_get_font(view->manager);
	if (get_length(view) || !view->placeholder_storage || !*view->placeholder_storage || !font) return true;
	int count;
	float height;
	view->placeholder_layout = text_layout_measure(view->placeholder_layout, view->placeholder_storage, NULL, font, NULL);
	if (!view->placeholder_layout) return true;
	const View box = {
		.x = view->content.x, .y = view->content.y, .width = view->content.width, .height = view->content.height, .opacity = 1,
		.alignment_x = view->base.alignment_x, .view_class = view->content.view_class
	};
	const TextLine *lines = text_layout_wrap(view->placeholder_layout, box.width, 0, text_layout_manager_get_line_spacing(view->manager), &count, &height);
	View area = box;
	area.height = height;
	const TextBlock block = {
		.text = view->placeholder_storage, .layout = view->placeholder_layout, .lines = lines, .line_count = count, .height = height, .font = font,
		.color = view->placeholder_color, .shown_size = TTF_GetFontSize(font), .shown_weight = font_get_weight(font)
	};
	return text_block_draw(&block, &area, ctx);
}

static bool draw_carets(const TextView *view, SDL_Color color, ViewDrawContext *ctx) {
	color.a = (Uint8)SDL_lroundf((float)color.a * view->caret_alpha);
	for (int i = 0; i < view->selection_count && color.a; i++) {
		if (!text_selection_is_empty(&view->selections[i])) continue;
		if (!control_draw_shape(get_caret_rect(view, &view->selections[i]), CARET_WIDTH / 2, color, ctx)) return false;
	}
	return true;
}

static bool SDLCALL draw_content(const View *content, ViewDrawContext *ctx) {
	TextView *view = from_content(content);
	TextLayoutManager *manager = view->manager;
	const SDL_FPoint origin = {content->x, content->y};
	const bool on_screen = view_is_drawing_to_screen(); // 存成图片时不包括光标和选中的背景
	text_layout_manager_set_alignment(manager, view->base.alignment_x);
	if (on_screen) {
		SDL_Window *window = ctx->renderer->window;
		view->window = window ? SDL_GetWindowID(window) : 0;
	}
	const bool focused = on_screen && view->base.is_first_responder && view->selectable, active = focused && text_window_is_active(view->window);
	FocusPreferences colors = {0};
	if (focused) colors = focus_get_preferences(ctx->dark);
	if (!text_layout_manager_draw_tables(manager, origin, ctx)) return false; // 在选中的底色下面
	if (on_screen && view->selectable && has_selection(view)) {
		const SDL_Color color = !active ? COLOR_UNEMPHASIZED_SELECTION : view->selection_color.a ? view->selection_color : colors.selection_color;
		if (!draw_selections(view, text_layout_manager_get_viewport_range(manager), color, ctx)) return false;
	}
	if (!draw_placeholder(view, ctx) || !text_layout_manager_draw_text(manager, origin, view->text_color, view->link_color, ctx)) return false;
	if (on_screen && view->spelling && !draw_spelling(view, ctx)) return false;
	if (view->mark_length && !draw_mark(view, ctx)) return false;
	if (on_screen && view->find_bar && !find_bar_draw(view->find_bar, ctx)) return false;
	if (on_screen && view->shows_drop) { // 放下的位置，不闪烁
		const SDL_Color color = view->caret_color.a ? view->caret_color : focus_get_preferences(ctx->dark).caret_color;
		if (!control_draw_shape(get_caret_rect(view, &view->drop_place), CARET_WIDTH / 2, color, ctx)) return false;
	}
	if (!active || !view->editable) return true;
	const SDL_FRect caret = get_caret_rect(view, get_primary(view));
	SDL_FRect area = caret;
	if (view->mark_length) { // 候选框对齐组字的开头
		const TextLineFragment line = text_layout_manager_get_line_for(manager, view->mark_start, false);
		const float x = content->x + text_layout_manager_get_x(manager, &line, view->mark_start), y = content->y + line.y;
		area = (SDL_FRect){x, y, SDL_max(1, caret.y == y ? caret.x - x : 1), line.height};
	}
	ctx->renderer->text_input.wanted = true;
	ctx->renderer->text_input.hidden = false;
	ctx->renderer->text_input.area = (SDL_FRect){area.x + ctx->offset_x, area.y + ctx->offset_y, area.w, area.h};
	return view->caret_alpha <= 0 || draw_carets(view, view->caret_color.a ? view->caret_color : colors.caret_color, ctx);
}

// MARK: ---内容---
const char *text_view_get_text(const TextView *view) {
	return text_content_storage_get_string(view->storage);
}

const AttributedText *text_view_get_attributed_text(const TextView *view) {
	return text_content_storage_get_text(view->storage);
}

size_t text_view_get_length(const TextView *view) {
	return get_length(view);
}

bool text_view_set_attributed_text(TextView *view, const AttributedText *text) {
	attributed_text_destroy(view->marked_over);
	view->marked_over = NULL;
	view->mark_length = view->clause_length = 0;
	if (!text_content_storage_set_text(view->storage, text)) return false;
	text_history_clear(view->history);
	move_selection(view, (TextSelection){0});
	view->top_offset = 0;
	view->restores_top = view->selection_changed = false;
	return true;
}

bool text_view_set_text(TextView *view, const char *text) {
	size_t length;
	char *clean = create_clean(text ? text : "", &length);
	AttributedText *plain = clean ? attributed_text_create(clean) : NULL;
	const bool ok = plain && text_view_set_attributed_text(view, plain);
	attributed_text_destroy(plain);
	SDL_free(clean);
	return ok;
}

static bool insert(TextView *view, const char *text, const AttributedText *rich) {
	finish_composition(view);
	const bool ok = replace_selections(view, text, rich, TEXT_EDIT_OTHER, false);
	view->changed = view->selection_changed = false;
	return ok;
}

bool text_view_insert_text(TextView *view, const char *text) {
	return insert(view, text, NULL);
}

bool text_view_insert_attributed_text(TextView *view, const AttributedText *text) {
	return insert(view, NULL, text);
}

#define SEPARATE_LIMIT 100 // 更多时合成一次修改，与 NSTextFinder 相同，否则每一处都要移动后面的全部文字

static AttributedText *create_like(const TextView *view, size_t offset, const char *text, size_t length) {
	const TextElement element = text_content_storage_get_paragraph(view->storage, offset);
	return create_piece(text, length, text_content_storage_get_style(view->storage, offset, NULL), text_content_storage_get_paragraph_style(view->storage, element.range.start));
}

// 从第一处到最后一处换好之后的内容，中间的不变。
static AttributedText *create_replaced(const TextView *view, const StringRange *ranges, int count, char *const *texts, int text_count) {
	AttributedText *result = attributed_text_create(NULL);
	size_t at = ranges[0].start;
	for (int i = 0; result && i < count; i++) {
		const char *text = texts[i % text_count];
		const size_t length = SDL_strlen(text);
		AttributedText *pieces[] = {
			ranges[i].start > at ? text_content_storage_copy(view->storage, (StringRange){at, ranges[i].start - at}) : NULL,
			length ? create_like(view, ranges[i].start, text, length) : NULL
		};
		for (int k = 0; k < 2; k++) {
			if (pieces[k]) attributed_text_replace(result, (StringRange){attributed_text_get_length(result), 0}, pieces[k]);
			attributed_text_destroy(pieces[k]);
		}
		at = ranges[i].start + ranges[i].length;
	}
	return result;
}

// 有 text_count 段文字，依次用在每一处，为 1 时每一处都相同。
static bool replace_each(TextView *view, const StringRange *ranges, int count, const char *const *texts, int text_count) {
	char **clean = view->editable && count > 0 ? SDL_calloc((size_t)text_count, sizeof *clean) : NULL;
	if (!clean) return false;
	bool ok = true;
	for (int i = 0; ok && i < text_count; i++) {
		size_t length;
		ok = (clean[i] = create_clean(texts[i], &length));
	}
	const size_t end = ranges[count - 1].start + ranges[count - 1].length;
	ViewGuard guard = {view, guards};
	guards = &guard;
	if (ok) finish_composition(view);
	for (int i = 0; ok && i < count; i++) ok = should_change(view, ranges[i], clean[i % text_count]) && guard.view;
	ok = ok && end <= get_length(view); // 询问时应用可能改变了内容
	guards = guard.outer;
	if (ok) {
		text_history_end_step(view->history);
		text_history_begin_group(view->history);
		if (count > SEPARATE_LIMIT) edit_range(view, (StringRange){ranges[0].start, end - ranges[0].start}, create_replaced(view, ranges, count, clean, text_count), TEXT_EDIT_OTHER);
		else for (int i = count - 1; i >= 0; i--) {
			const char *text = clean[i % text_count];
			edit_range(view, ranges[i], *text ? create_like(view, ranges[i].start, text, SDL_strlen(text)) : NULL, TEXT_EDIT_OTHER);
		}
		text_history_end_group(view->history);
		view->reveals_caret = false;
		view->selection_changed = true;
	}
	for (int i = 0; i < text_count; i++) SDL_free(clean[i]);
	SDL_free(clean);
	if (ok) finish_event(view);
	return ok;
}

bool text_view_replace_ranges(TextView *view, const StringRange *ranges, int count, const char *text) {
	return replace_each(view, ranges, count, &text, 1);
}

bool text_view_replace_ranges_with_texts(TextView *view, const StringRange *ranges, int count, const char *const *texts) {
	return replace_each(view, ranges, count, texts, count);
}

// MARK: ---系统的右键菜单---
#define SPELLING_ACTIONS (1u << SYSTEM_TEXT_ACTION_IGNORE_SPELLING | 1u << SYSTEM_TEXT_ACTION_LEARN_SPELLING)
static void add_menu_states(const TextView *view, SystemTextMenu *menu);
static struct { TextView *view; size_t start; } text_menu; // 交给系统的文字从哪里开始，view 销毁时清空

// 选中的部分所在的段落，转换大小写会扩大到整个词。没有选中时为全部，用来共享和朗读。
static bool describe_menu(View *base, SystemTextMenu *menu) {
	TextView *view = to_text(base);
	const TextSelection *primary = get_primary(view);
	StringRange range = {0, get_length(view)};
	if (has_selection(view)) {
		const StringRange last = text_selection_get_range(&view->selections[view->selection_count - 1]);
		range.start = text_content_storage_get_paragraph(view->storage, text_selection_get_start(&view->selections[0])).range.start;
		const StringRange paragraph = text_content_storage_get_paragraph(view->storage, last.start + last.length).range;
		range.length = paragraph.start + paragraph.length - range.start;
	}
	AttributedText *text = text_content_storage_copy(view->storage, range);
	SystemTextRange *selections = SDL_malloc((size_t)view->selection_count * sizeof *selections);
	char *string = text ? SDL_strdup(attributed_text_get_string(text)) : NULL;
	attributed_text_destroy(text);
	if (!selections || !string) {
		SDL_free(selections);
		SDL_free(string);
		return false;
	}
	for (int i = 0; i < view->selection_count; i++) {
		const StringRange selected = text_selection_get_range(&view->selections[i]);
		selections[i] = (SystemTextRange){selected.start - range.start, selected.length};
	}
	const TextStyle style = text_content_storage_get_style(view->storage, text_selection_get_start(primary), NULL);
	const bool misspelled = spelling_menu.view == view && view->spelling;
	*menu = (SystemTextMenu){
		.text = string, .selections = selections, .selection_count = view->selection_count, .editable = view->editable, .rich = view->allows_editing_attributes && view->editable,
		.misspelled = misspelled, .spelling_document = view->spelling ? text_spelling_get_document(view->spelling) : 0, .width = view->content.width,
		.font_size = style.attributes & TEXT_SIZE ? style.size : TTF_GetFontSize(text_layout_manager_get_font(view->manager)),
		.supported = misspelled ? SPELLING_ACTIONS : 0, .actions = text_get_available_actions(base) | (misspelled ? SPELLING_ACTIONS : 0)
	};
	add_menu_states(view, menu);
	text_menu.view = view;
	text_menu.start = range.start;
	return true;
}

// 字数不变时，如转换大小写，每个字保留原来的样式，附件和段落也不变。否则使用开头的样式。
static AttributedText *create_converted(const TextView *view, StringRange range, const char *text, size_t length) {
	AttributedText *piece = text_content_storage_copy(view->storage, range);
	const char *old = piece ? attributed_text_get_string(piece) : NULL;
	if (!old || attributed_text_get_length(piece) != range.length || SDL_utf8strlen(old) != SDL_utf8strlen(text)) {
		attributed_text_destroy(piece);
		return create_like(view, range.start, text, length);
	}
	// 从后往前，每次换掉样式相同、没有换行的一段中不同的部分。
	size_t old_end = range.length, new_end = length;
	while (old_end) {
		old = attributed_text_get_string(piece);
		StringRange run;
		const TextStyle style = attributed_text_get_style(piece, old_end - 1, &run);
		size_t old_start = old_end, new_start = new_end;
		bool same = true;
		while (old_start > run.start && !(old_start < old_end && (old[old_start - 1] == '\n' || old[old_start] == '\n'))) {
			const size_t old_last = old_start, new_last = new_start;
			do old_start--; while (old_start && ((unsigned char)old[old_start] & 0xC0) == 0x80);
			do new_start--; while (new_start && ((unsigned char)text[new_start] & 0xC0) == 0x80);
			same &= old_last - old_start == new_last - new_start && SDL_memcmp(old + old_start, text + new_start, old_last - old_start) == 0;
		}
		if (!same) attributed_text_replace_string(piece, (StringRange){old_start, old_end - old_start}, text + new_start, new_end - new_start, style);
		old_end = old_start;
		new_end = new_start;
	}
	return piece;
}

static void apply_changes(TextView *view, const SystemTextChanges *changes) {
	const size_t start = text_menu.start;
	TextSelection *selections = SDL_calloc((size_t)SDL_max(changes->selection_count, 1), sizeof *selections);
	size_t length = get_length(view);
	bool ok = view->editable && selections;
	ViewGuard guard = {view, guards};
	guards = &guard;
	if (ok) finish_composition(view);
	for (int i = 0; ok && i < changes->edit_count; i++) {
		const StringRange range = {start + changes->edits[i].range.start, changes->edits[i].range.length};
		ok = range.start + range.length <= length && should_change(view, range, changes->edits[i].text);
		length += SDL_strlen(changes->edits[i].text) - range.length;
	}
	guards = guard.outer;
	if (ok) {
		text_history_end_step(view->history);
		text_history_begin_group(view->history);
		for (int i = 0; i < changes->edit_count; i++) {
			const StringRange range = {start + changes->edits[i].range.start, changes->edits[i].range.length};
			size_t added;
			char *clean = create_clean(changes->edits[i].text, &added);
			if (clean && range.start + range.length <= get_length(view)) edit_range(view, range, added ? create_converted(view, range, clean, added) : NULL, TEXT_EDIT_OTHER);
			SDL_free(clean);
		}
		text_history_end_group(view->history);
		for (int i = 0; i < changes->selection_count; i++) {
			const size_t first = SDL_min(start + changes->selections[i].start, get_length(view));
			selections[i] = (TextSelection){.anchor = first, .caret = SDL_min(first + changes->selections[i].length, get_length(view))};
		}
		if (changes->selection_count) move_selections(view, selections, changes->selection_count, 0);
		view->selection_changed = true;
	}
	SDL_free(selections);
	if (ok) finish_event(view);
}

// 替换刚刚输入的部分，每一处单独算一步，可以撤销。光标已经离开时不再替换。
static void SDLCALL substitute(View *base) {
	enum { LIMIT = 16 * 1024 }; // 更长的段落不检查
	TextView *view = to_text(base);
	const StringRange typed = view->typed;
	const size_t end = typed.start + typed.length;
	view->typed = (StringRange){0};
	view->typed_time = 0;
	if (!typed.length || !view->editable || view->mark_length || has_selection(view) || get_primary(view)->caret != end || end > get_length(view)) return;
	const size_t start = text_content_storage_get_paragraph(view->storage, typed.start).range.start;
	const StringRange last = text_content_storage_get_paragraph(view->storage, end).range;
	AttributedText *text = last.start + last.length - start <= LIMIT ? text_content_storage_copy(view->storage, (StringRange){start, last.start + last.length - start}) : NULL;
	if (!text) return;
	SystemTextCheck *checks;
	const char *string = attributed_text_get_string(text);
	const int count = text_substitution_find(string, attributed_text_get_length(text), typed.start - start, end - start, view->substitutions, view->spelling ? text_spelling_get_document(view->spelling) : 0, &checks);
	bool changed = false, ok = true;
	ViewGuard guard = {view, guards};
	guards = &guard;
	for (int i = count - 1; i >= 0 && ok; i--) { // 从后往前，前面的位置不变
		const SystemTextCheck *check = &checks[i];
		const StringRange range = {start + check->start, check->length};
		if (check->type == SYSTEM_TEXT_CHECK_CORRECTIONS && range.start + range.length == end) continue; // 这个词还没有输入完
		const bool is_link = check->type == SYSTEM_TEXT_CHECK_LINKS;
		if (is_link && text_content_storage_get_style(view->storage, range.start, NULL).attributes & TEXT_LINK) continue;
		ok = is_link || should_change(view, range, check->text);
		if (!guard.view || range.start + range.length > get_length(view)) break;
		if (!ok) {
			ok = true;
			continue;
		}
		AttributedText *piece = is_link ? text_content_storage_copy(view->storage, range) : create_like(view, range.start, check->text, SDL_strlen(check->text));
		if (is_link && piece) attributed_text_add(piece, STRING_RANGE_ALL, (TextStyle){TEXT_LINK, .link = check->text});
		text_history_end_step(view->history);
		changed |= piece && edit_range(view, range, piece, TEXT_EDIT_OTHER);
		text_history_end_step(view->history);
	}
	guards = guard.outer;
	text_substitution_free(checks, count);
	attributed_text_destroy(text);
	if (!guard.view || !changed) return;
	view->selection_changed = true;
	finish_event(view);
}

static void find_misspelled(TextView *view) {
	AttributedText *text = text_content_storage_copy(view->storage, (StringRange){0, get_length(view)});
	SystemSpellingRange word;
	const size_t from = text_selection_get_end(get_primary(view));
	if (text && system_spelling_find_next(attributed_text_get_string(text), attributed_text_get_length(text), from, view->spelling ? text_spelling_get_document(view->spelling) : 0, &word)) {
		text_view_select(view, word.start, word.start + word.length);
		text_view_scroll_range_to_visible(view, (StringRange){word.start, word.length});
		view->selection_changed = true;
		finish_event(view);
	} else {
		system_application_beep();
	}
	attributed_text_destroy(text);
}

// 修改样式之后通知应用，与按快捷键相同。
static void apply_style(TextView *view, TextStyle style, Uint32 removed) {
	change_style(view, style, removed);
	finish_event(view);
}

// 文字为这种颜色，背景为同一种颜色的 15%，与 NSTextView 的高亮标记相同。已经有同样的高亮时去掉。
static void toggle_highlight(TextView *view, SystemTextAction action) {
	static const SystemColor colors[] = {SYSTEM_COLOR_ACCENT, SYSTEM_COLOR_PURPLE, SYSTEM_COLOR_PINK, SYSTEM_COLOR_ORANGE, SYSTEM_COLOR_MINT, SYSTEM_COLOR_BLUE};
	const SDL_Color color = color_resolve(color_system(colors[action - SYSTEM_TEXT_ACTION_HIGHLIGHT_ACCENT]), view_is_dark(&view->base));
	const TextStyle style = {TEXT_COLOR | TEXT_BACKGROUND, .color = color, .background = {color.r, color.g, color.b, 38}};
	if (text_view_has_style(view, style)) apply_style(view, (TextStyle){0}, TEXT_COLOR | TEXT_BACKGROUND);
	else apply_style(view, style, 0);
}

static void SDLCALL pick_color(SDL_Color color, void *context) {
	TextView *view = context;
	if (view->editable) apply_style(view, (TextStyle){TEXT_COLOR, .color = color}, 0);
}

static void show_colors(TextView *view) {
	const TextStyle style = has_selection(view) ? text_content_storage_get_style(view->storage, text_selection_get_start(get_primary(view)), NULL) : text_view_get_typing_style(view);
	const ColorPanelClient client = {.color = color_resolve(style.attributes & TEXT_COLOR ? style.color : view->text_color, view_is_dark(&view->base)), .on_change = pick_color, .context = view};
	color_panel_show(&client);
}

static const struct { SystemTextAction action; Uint32 substitution; } toggles[] = {
	{SYSTEM_TEXT_ACTION_TOGGLE_QUOTES, TEXT_SUBSTITUTE_QUOTES}, {SYSTEM_TEXT_ACTION_TOGGLE_DASHES, TEXT_SUBSTITUTE_DASHES}, {SYSTEM_TEXT_ACTION_TOGGLE_LINKS, TEXT_SUBSTITUTE_LINKS},
	{SYSTEM_TEXT_ACTION_TOGGLE_REPLACEMENTS, TEXT_SUBSTITUTE_REPLACEMENTS}, {SYSTEM_TEXT_ACTION_TOGGLE_CORRECTIONS, TEXT_SUBSTITUTE_CORRECTIONS}
};

static void add_menu_states(const TextView *view, SystemTextMenu *menu) {
	menu->supported |= TEXT_ACTIONS;
	if (!view->editable) return;
	Uint32 extra = 1u << SYSTEM_TEXT_ACTION_TOGGLE_SPELLING | 1u << SYSTEM_TEXT_ACTION_TOGGLE_GRAMMAR | 1u << SYSTEM_TEXT_ACTION_CHECK_SPELLING;
	for (size_t i = 0; i < SDL_arraysize(toggles); i++) {
		extra |= 1u << toggles[i].action;
		if (view->substitutions & toggles[i].substitution) menu->checked |= 1u << toggles[i].action;
	}
	if (view->checks_spelling) menu->checked |= 1u << SYSTEM_TEXT_ACTION_TOGGLE_SPELLING;
	if (view->checks_grammar) menu->checked |= 1u << SYSTEM_TEXT_ACTION_TOGGLE_GRAMMAR;
	if (view->allows_editing_attributes) {
		for (Uint32 action = SYSTEM_TEXT_ACTION_BOLD; action <= SYSTEM_TEXT_ACTION_SHOW_COLORS; action++) extra |= 1u << action;
		if (text_view_has_style(view, (TextStyle){TEXT_WEIGHT, .weight = FONT_WEIGHT_BOLD})) menu->checked |= 1u << SYSTEM_TEXT_ACTION_BOLD;
		if (text_view_has_style(view, (TextStyle){TEXT_ITALIC, .italic = true})) menu->checked |= 1u << SYSTEM_TEXT_ACTION_ITALIC;
		if (text_view_has_style(view, (TextStyle){TEXT_UNDERLINE, .underline = TEXT_LINE_SINGLE})) menu->checked |= 1u << SYSTEM_TEXT_ACTION_UNDERLINE;
	}
	menu->supported |= extra;
	menu->actions |= extra;
}

static void perform_action(View *base, SystemTextAction action, const SystemTextChanges *changes) {
	TextView *view = to_text(base);
	if (text_perform_action(base, action)) return;
	if (action == SYSTEM_TEXT_ACTION_IGNORE_SPELLING || action == SYSTEM_TEXT_ACTION_LEARN_SPELLING) {
		dismiss_word(action == SYSTEM_TEXT_ACTION_LEARN_SPELLING);
		return;
	}
	if (!view->editable) return;
	for (size_t i = 0; i < SDL_arraysize(toggles); i++) if (action == toggles[i].action) text_view_set_substitutions(view, view->substitutions ^ toggles[i].substitution);
	if (action >= SYSTEM_TEXT_ACTION_HIGHLIGHT_ACCENT && action <= SYSTEM_TEXT_ACTION_HIGHLIGHT_BLUE) {
		toggle_highlight(view, action);
		return;
	}
	const CommandState enabled = COMMAND_ENABLED;
	switch (action) {
		case SYSTEM_TEXT_ACTION_TOGGLE_SPELLING: text_view_set_checks_spelling(view, !view->checks_spelling); break;
		case SYSTEM_TEXT_ACTION_TOGGLE_GRAMMAR:
			text_view_set_checks_grammar(view, !view->checks_grammar);
			if (view->checks_grammar && !view->checks_spelling) text_view_set_checks_spelling(view, true); // 语法和拼写一起检查
			break;
		case SYSTEM_TEXT_ACTION_CHECK_SPELLING: find_misspelled(view); break;
		case SYSTEM_TEXT_ACTION_BOLD: if (validate_command(base, COMMAND_BOLD, NULL) == enabled) perform_command(base, COMMAND_BOLD); break;
		case SYSTEM_TEXT_ACTION_ITALIC: if (validate_command(base, COMMAND_ITALIC, NULL) == enabled) perform_command(base, COMMAND_ITALIC); break;
		case SYSTEM_TEXT_ACTION_UNDERLINE: if (validate_command(base, COMMAND_UNDERLINE, NULL) == enabled) perform_command(base, COMMAND_UNDERLINE); break;
		case SYSTEM_TEXT_ACTION_SHOW_COLORS: show_colors(view); break;
		case SYSTEM_TEXT_ACTION_EDIT: if (text_menu.view == view) apply_changes(view, changes); break;
		default: break;
	}
}

static const TextMenuSource menu_source = {.describe = describe_menu, .perform = perform_action};

// MARK: ---表格---
const TextTableCell *text_view_get_cell(const TextView *view) {
	return get_cell(view, get_primary(view)->caret);
}

bool text_view_insert_table(TextView *view, int row_count, int column_count) {
	const size_t start = text_selection_get_start(get_primary(view));
	if (row_count <= 0 || column_count <= 0 || text_table_cell_get_depth(get_cell(view, start)) >= TEXT_TABLE_DEPTH_LIMIT) return SDL_SetError("Can't insert a table here");
	AttributedText *table = text_table_create_blank(row_count, column_count);
	finish_composition(view);
	const bool first = text_content_storage_is_paragraph_start(view->storage, start);
	const bool ok = table && replace_selections(view, NULL, table, TEXT_EDIT_OTHER, false);
	attributed_text_destroy(table);
	if (ok) place_caret(view, start + !first);
	view->changed = view->selection_changed = false;
	return ok;
}

// 选中的第一格和最后一格，在同一个表格中。有几层时为同时包含两处的最里面一层。
static bool get_selected_cells(const TextView *view, const TextTableCell **first, const TextTableCell **last) {
	const TextSelection *selection = get_primary(view);
	const size_t start = text_selection_get_start(selection), end = text_selection_get_end(selection);
	*first = get_cell(view, start);
	*last = get_cell(view, end > start ? text_layout_manager_step(view->manager, end, true) : end);
	for (const TextTableCell *cell = *first; cell; cell = text_table_get_container(cell->table)) {
		const TextTableCell *other = text_table_cell_get_ancestor(*last, cell->table);
		if (!other) continue;
		*first = cell;
		*last = other;
		return true;
	}
	*last = *first;
	return *first != NULL;
}

// 整个表格换成 table，持有它。container 为表格外面的一格，没有时为 NULL。
static bool replace_table(TextView *view, StringRange range, AttributedText *table, const TextTableCell *container, size_t focus) {
	if (!table) return false;
	if (!attributed_text_get_length(table)) {
		attributed_text_destroy(table);
		table = NULL;
		// 外面的一格没有其他段落接在后面时，留下一段空的，否则会与下一格连在一起。
		const size_t end = range.start + range.length;
		if (container && (end >= get_length(view) || !text_table_cell_contains(container, get_cell(view, end)))) table = create_piece("\n", 1, (TextStyle){0}, (ParagraphStyle){.cell = container});
	}
	text_history_end_step(view->history);
	const bool ok = edit_range(view, range, table, TEXT_EDIT_OTHER);
	if (ok) place_caret(view, range.start + focus);
	view->changed = view->selection_changed = false;
	return ok;
}

bool text_view_edit_table(TextView *view, TextTableEdit edit) {
	const TextTableCell *first, *last;
	finish_composition(view);
	if (!get_selected_cells(view, &first, &last)) return false;
	const StringRange range = get_table_range(view, text_selection_get_start(get_primary(view)), first->table);
	AttributedText *text = text_content_storage_copy(view->storage, range);
	size_t focus = 0;
	AttributedText *table = text ? text_table_create_edited(text, edit, first, last, &focus) : NULL;
	attributed_text_destroy(text);
	return replace_table(view, range, table, text_table_get_container(first->table), focus);
}

bool text_view_set_cell_style(TextView *view, TextTableCellStyle style) {
	const TextTableCell *first, *last;
	finish_composition(view);
	if (!get_selected_cells(view, &first, &last)) return false;
	const size_t start = text_selection_get_start(get_primary(view));
	const StringRange range = get_table_range(view, start, first->table);
	AttributedText *text = text_content_storage_copy(view->storage, range);
	AttributedText *table = text ? text_table_create_restyled(text, style, first, last) : NULL;
	attributed_text_destroy(text);
	return replace_table(view, range, table, NULL, start - range.start);
}

// MARK: ---选择---
bool text_view_set_selections(TextView *view, const TextSelection *selections, int count) {
	if (count <= 0) return false;
	finish_composition(view);
	const bool reveals = view->reveals_caret;
	move_selections(view, selections, count, count - 1);
	view->reveals_caret = reveals;
	view->selection_changed = false;
	return true;
}

void text_view_select(TextView *view, size_t start, size_t end) {
	text_view_set_selections(view, &(TextSelection){.anchor = start, .caret = end}, 1);
}

const TextSelection *text_view_get_selections(const TextView *view, int *count) {
	*count = view->selection_count;
	return view->selections;
}

void text_view_get_selection(const TextView *view, size_t *start, size_t *end) {
	if (start) *start = text_selection_get_start(get_primary(view));
	if (end) *end = text_selection_get_end(get_primary(view));
}

void text_view_scroll_range_to_visible(TextView *view, StringRange range) {
	view->revealed_range = range;
	view->reveals_range = true;
	view->reveals_caret = false;
	view_set_needs_display(&view->base);
}

void text_view_scroll_to_selection(TextView *view) {
	view->reveals_caret = true;
	view_set_needs_display(&view->base);
}

// MARK: ---属性---
void text_view_set_font(TextView *view, float size, FontWeight weight) {
	TTF_Font *font = font_manager_get_font(size, weight);
	if (!font) return;
	text_layout_manager_set_font(view->manager, font);
	view_set_needs_layout(&view->content);
}

void text_view_set_line_spacing(TextView *view, float line_spacing) {
	text_layout_manager_set_line_spacing(view->manager, line_spacing);
	view_set_needs_layout(&view->content);
}

void text_view_set_hyphenation_factor(TextView *view, float factor) {
	text_layout_manager_set_hyphenation_factor(view->manager, factor);
	view_set_needs_layout(&view->content);
}

void text_view_set_wraps_lines(TextView *view, bool wraps_lines) {
	view->wraps_lines = wraps_lines;
	view->scroll.horizontal = !wraps_lines;
	view_set_needs_layout(&view->content);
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

void text_view_set_link_color(TextView *view, SDL_Color link_color) {
	view->link_color = link_color;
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
	if (text_menu.view == view) text_menu.view = NULL;
	color_panel_end(view);
	if (spelling_menu.view == view) {
		if (spelling_menu.menu->is_open) menu_cancel_tracking();
		spelling_menu.view = NULL;
	}
	text_spelling_destroy(view->spelling);
	view->spelling = NULL;
	if (view->find_bar) find_bar_detach(view->find_bar);
	for (ViewGuard *guard = guards; guard; guard = guard->outer) {
		if (guard->view == view) guard->view = NULL;
	}
	if (view->manager) text_layout_manager_set_observer(view->manager, NULL, NULL, NULL);
	if (view->history) text_history_deinit(view->history);
	SDL_free(view->history);
	text_layout_manager_release(view->manager);
	text_content_storage_release(view->storage);
	attributed_text_destroy(view->marked_over);
	text_layout_destroy(view->placeholder_layout);
	SDL_free(view->placeholder_storage);
	SDL_free(view->selections);
	if (view->resize) text_table_release(view->resize->table);
	SDL_free(view->resize);
	SDL_free(view->kept);
	SDL_free(view->attachments);
	view->history = NULL;
	view->manager = NULL;
	view->storage = NULL;
	view->marked_over = NULL;
	view->placeholder_layout = NULL;
	view->placeholder_storage = NULL;
	view->selections = view->kept = NULL;
	view->resize = NULL;
	view->attachments = NULL;
	view->attachment_count = view->selection_count = 0;
}

static void SDLCALL get_accessibility(const View *base, AccessibilityElement *element) {
	const TextView *view = to_text(base);
	element->role = ACCESSIBILITY_ROLE_TEXT_AREA;
	element->label = view->placeholder_storage;
	// 自定义的来源可能很长，只提供光标所在的一段。
	element->text = text_content_storage_has_source(view->storage) ? text_content_storage_get_slice(view->storage, get_primary(view)->caret).string : text_content_storage_get_string(view->storage);
	element->enabled = view->editable || view->selectable;
	element->read_only = !view->editable;
}

static void SDLCALL get_accessibility_selection(const View *base, size_t *start, size_t *end) {
	text_view_get_selection(to_text(base), start, end);
}

static void SDLCALL set_accessibility_selection(View *base, size_t start, size_t end) {
	TextView *view = to_text(base);
	text_view_select(view, SDL_min(start, get_length(view)), SDL_min(end, get_length(view)));
	text_view_scroll_range_to_visible(view, (StringRange){SDL_min(start, get_length(view)), 0});
}

static SDL_FRect SDLCALL get_accessibility_rect(View *base, size_t start, size_t end) {
	TextView *view = to_text(base);
	start = SDL_min(start, get_length(view));
	const TextLineFragment line = text_layout_manager_get_line_for(view->manager, start, false);
	const float left = text_layout_manager_get_x(view->manager, &line, start), right = text_layout_manager_get_x(view->manager, &line, SDL_clamp(end, start, line.end));
	const SDL_FPoint corner = view_convert_from_root(base, view_convert_to_root(&view->content, (SDL_FPoint){view->content.x + SDL_min(left, right), view->content.y + line.y}));
	return (SDL_FRect){corner.x, corner.y, SDL_fabsf(right - left), line.height};
}

static const AccessibilityText accessibility_text = {get_accessibility_selection, set_accessibility_selection, get_accessibility_rect};

static const ViewClass content_class = {
	.fitting_size = fitting_size, .get_min_width = get_min_width, .layout_subviews = layout_content, .draw_content = draw_content, .get_drawn_bounds = view_draws_nearby
};

static const ViewClass *get_class(void) {
	static ViewClass view_class;
	if (view_class.draw_above) return &view_class;
	view_class = view_class_inherit(&scroll_view_class);
	view_class.prepare_draw = prepare_draw;
	view_class.update = update;
	view_class.get_accessibility = get_accessibility;
	view_class.accessibility_text = &accessibility_text;
	view_class.deinit = deinit_view;
	return &view_class;
}

static const ViewResponder *get_responder(void) {
	static const DraggingDestination destination = {
		.types = DRAG_TYPE_TEXT | DRAG_TYPE_URL | DRAG_TYPE_FILE, .entered = update_drop, .updated = update_drop, .exited = end_drop, .ended = end_drop, .perform = perform_drop
	};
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
	responder.dragging_destination = &destination;
	responder.validate_command = validate_command;
	responder.perform_command = perform_command;
	return &responder;
}

static bool init_view(TextView *view, TextContentStorage *storage) {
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
	view->link_color = COLOR_LINK;
	view->placeholder_color = COLOR_PLACEHOLDER_TEXT;
	view->editable = view->selectable = view->inserts_tabs = view->wraps_lines = true;
	view->caret_alpha = 1;
	view->selections = SDL_calloc(1, sizeof *view->selections);
	view->history = SDL_calloc(1, sizeof *view->history);
	view->storage = storage ? text_content_storage_retain(storage) : text_content_storage_create();
	view->manager = view->storage ? text_layout_manager_create(view->storage, font_manager_get_font(FONT_SIZE, FONT_WEIGHT_REGULAR)) : NULL;
	if (!view->selections || !view->history || !view->manager) return false;
	view->selection_count = 1;
	view->history->storage = view->storage;
	text_layout_manager_set_attachment_measurer(view->manager, measure_view);
	text_layout_manager_set_observer(view->manager, did_edit, did_layout, view);
	text_layout_manager_set_background_layout(view->manager, !text_content_storage_has_source(view->storage));
	view->scroll.line_scroll = get_line_height(view);
	return true;
}

bool text_view_init(TextView *view, const char *text) {
	return init_view(view, NULL) && text_view_set_text(view, text);
}

static TextView *create(TextContentStorage *storage, const char *text) {
	TextView *view = calloc(1, sizeof *view);
	if (!view) return NULL;
	if (!(storage ? init_view(view, storage) : text_view_init(view, text))) {
		view_destroy(&view->base);
		free(view);
		return NULL;
	}
	view_manage_allocation(&view->base);
	return view;
}

TextView *text_view_create(const char *text) {
	return create(NULL, text);
}

TextView *text_view_create_with_storage(TextContentStorage *storage) {
	return create(storage, NULL);
}

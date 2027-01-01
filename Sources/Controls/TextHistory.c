#include "TextHistory.h"
#include "Text/TextTable.h"
#include "View/View.h"

#define HISTORY_LIMIT 1000

// 去掉的视图附件不再是子视图，在这里持有，撤销时才能放回去。
static void hold_views(const AttributedText *text, bool holds) {
	int count = 0;
	const TextStyleRun *runs = text ? attributed_text_get_runs(text, &count) : NULL;
	for (int i = 0; i < count; i++) {
		if (!runs[i].attachment.view) continue;
		if (holds) view_retain(runs[i].attachment.view);
		else view_release(runs[i].attachment.view);
	}
}

static void set_last(TextEdit *edit, int index, ParagraphStyle style) {
	text_table_cell_retain(style.cell);
	text_table_cell_release(edit->last[index].cell);
	edit->last[index] = style;
}

static void free_edit(TextEdit *edit) {
	for (int i = 0; i < 2; i++) text_table_cell_release(edit->last[i].cell);
	hold_views(edit->removed, false);
	hold_views(edit->inserted, false);
	attributed_text_destroy(edit->removed);
	attributed_text_destroy(edit->inserted);
	SDL_free(edit->before);
}

static void clear_stack(TextEditStack *stack) {
	while (stack->count) free_edit(&stack->items[--stack->count]);
}

static bool push_edit(TextEditStack *stack, TextEdit edit) {
	if (stack->count == HISTORY_LIMIT) {
		free_edit(&stack->items[0]);
		SDL_memmove(stack->items, stack->items + 1, (size_t)(--stack->count) * sizeof edit);
	}
	if (stack->count == stack->capacity) {
		const int capacity = SDL_max(16, stack->capacity * 2);
		TextEdit *items = SDL_realloc(stack->items, (size_t)capacity * sizeof edit);
		if (!items) return false;
		stack->items = items;
		stack->capacity = capacity;
	}
	stack->items[stack->count++] = edit;
	return true;
}

void text_history_clear(TextHistory *history) {
	clear_stack(&history->undo);
	clear_stack(&history->redo);
	history->last = TEXT_EDIT_NONE;
}

void text_history_deinit(TextHistory *history) {
	text_history_clear(history);
	SDL_free(history->undo.items);
	SDL_free(history->redo.items);
	*history = (TextHistory){0};
}

void text_history_end_step(TextHistory *history) {
	history->last = TEXT_EDIT_NONE;
}

void text_history_begin_group(TextHistory *history) {
	if (!history->grouping++) history->group++;
}

void text_history_end_group(TextHistory *history) {
	history->grouping--;
}

static ParagraphStyle get_last(const TextHistory *history) {
	return text_content_storage_get_paragraph_style(history->storage, text_content_storage_get_length(history->storage));
}

static bool ends_empty(const TextHistory *history) {
	return text_content_storage_is_paragraph_start(history->storage, text_content_storage_get_length(history->storage));
}

// 接在上一步后面时合并，返回是否已经合并。
static bool merge(TextHistory *history, StringRange range, const AttributedText *removed, const AttributedText *inserted, TextEditKind kind) {
	TextEdit *edit = history->undo.count && history->last == kind && !history->grouping ? &history->undo.items[history->undo.count - 1] : NULL;
	if (!edit) return false;
	const size_t added = edit->inserted ? attributed_text_get_length(edit->inserted) : 0, end = range.start + range.length;
	if (kind == TEXT_EDIT_TYPE && !range.length && range.start == edit->start + added && edit->inserted) return attributed_text_replace(edit->inserted, (StringRange){added, 0}, inserted);
	if (kind != TEXT_EDIT_DELETE || inserted || added || !edit->removed || (end != edit->start && range.start != edit->start)) return false;
	const size_t at = end == edit->start ? 0 : attributed_text_get_length(edit->removed);
	if (!attributed_text_replace(edit->removed, (StringRange){at, 0}, removed)) return false;
	hold_views(removed, true);
	edit->start = range.start;
	return true;
}

static TextEdit create_edit(const TextHistory *history, size_t start, AttributedText *removed, AttributedText *inserted, const TextSelection *selections, int count) {
	TextEdit edit = {.start = start, .removed = removed, .inserted = inserted, .group = history->group};
	set_last(&edit, 0, get_last(history));
	edit.before = SDL_malloc((size_t)SDL_max(count, 1) * sizeof *selections);
	if (edit.before) {
		SDL_memcpy(edit.before, selections, (size_t)count * sizeof *selections);
		edit.before_count = count;
	}
	hold_views(removed, true);
	hold_views(inserted, true);
	return edit;
}

bool text_history_edit(TextHistory *history, StringRange range, AttributedText *inserted, TextEditKind kind, const TextSelection *selections, int count) {
	AttributedText *removed = range.length ? text_content_storage_copy(history->storage, range) : NULL;
	if (range.length && !removed) {
		attributed_text_destroy(inserted);
		return false;
	}
	const ParagraphStyle last = get_last(history);
	text_table_cell_retain(last.cell); // 替换之后可能释放
	hold_views(removed, true); // 换掉之后视图附件仍然存在
	const bool ok = text_content_storage_replace(history->storage, range, inserted);
	if (!ok) { // 如来源是只读的
		text_table_cell_release(last.cell);
		hold_views(removed, false);
		attributed_text_destroy(removed);
		attributed_text_destroy(inserted);
		return false;
	}
	if (merge(history, range, removed, inserted, kind)) {
		hold_views(removed, false);
		attributed_text_destroy(removed);
		attributed_text_destroy(inserted);
		set_last(&history->undo.items[history->undo.count - 1], 1, get_last(history));
	} else {
		if (!history->grouping) history->group++;
		TextEdit edit = create_edit(history, range.start, removed, inserted, selections, count);
		hold_views(removed, false); // 由 edit 持有
		set_last(&edit, 0, last);
		set_last(&edit, 1, get_last(history));
		if (!push_edit(&history->undo, edit)) free_edit(&edit);
	}
	text_table_cell_release(last.cell);
	clear_stack(&history->redo);
	history->last = kind;
	return true;
}

bool text_history_set_last_paragraph(TextHistory *history, ParagraphStyle style, const TextSelection *selections, int count) {
	const size_t length = text_content_storage_get_length(history->storage);
	if (!history->grouping) history->group++;
	TextEdit edit = create_edit(history, length, NULL, NULL, selections, count);
	const bool ok = text_content_storage_set_paragraph(history->storage, (StringRange){length, 0}, style);
	set_last(&edit, 1, get_last(history));
	if (!ok || !push_edit(&history->undo, edit)) free_edit(&edit);
	clear_stack(&history->redo);
	history->last = TEXT_EDIT_OTHER;
	return ok;
}

bool text_history_restore(TextHistory *history, bool redo, TextSelection **selections, int *count) {
	TextEditStack *from = redo ? &history->redo : &history->undo, *to = redo ? &history->undo : &history->redo;
	if (!from->count) return false;
	const int group = from->items[from->count - 1].group;
	*selections = NULL;
	*count = 0;
	while (from->count && from->items[from->count - 1].group == group) {
		TextEdit edit = from->items[--from->count];
		const AttributedText *old = redo ? edit.removed : edit.inserted, *new = redo ? edit.inserted : edit.removed;
		const size_t length = new ? attributed_text_get_length(new) : 0;
		text_content_storage_replace(history->storage, (StringRange){edit.start, old ? attributed_text_get_length(old) : 0}, new);
		if (ends_empty(history)) text_content_storage_set_paragraph(history->storage, (StringRange){text_content_storage_get_length(history->storage), 0}, edit.last[redo]);
		SDL_free(*selections);
		*count = redo ? 1 : edit.before_count;
		*selections = SDL_malloc((size_t)SDL_max(*count, 1) * sizeof **selections);
		if (!*selections) *count = 0;
		else if (redo) **selections = (TextSelection){.anchor = edit.start + length, .caret = edit.start + length};
		else SDL_memcpy(*selections, edit.before, (size_t)*count * sizeof **selections);
		if (!push_edit(to, edit)) free_edit(&edit);
	}
	history->last = TEXT_EDIT_NONE;
	return true;
}

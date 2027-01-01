#include "TextDocument.h"
#include "TextEditing.h"
#include <string.h>

#define SHORT_LENGTH (64 * 1024)      // 不超过这么多字节时总是全部排版，约 10 毫秒
#define KEPT_LENGTH (512 * 1024)      // 最多保留多少字节的排版结果
#define HISTORY_LIMIT 1000

// MARK: ---段落---
static void release_layout(TextDocument *document, TextParagraph *paragraph) {
	if (!paragraph->layout) return;
	text_layout_destroy(paragraph->layout);
	paragraph->layout = NULL;
	document->laid_out -= SDL_min(document->laid_out, paragraph->length);
}

static void place(TextDocument *document) {
	for (int i = document->placed; i < document->count; i++) {
		TextParagraph *paragraph = &document->paragraphs[i];
		const TextParagraph *previous = i ? paragraph - 1 : NULL;
		paragraph->start = previous ? previous->start + previous->length + 1 : 0;
		paragraph->y = previous ? previous->y + (double)previous->height : 0;
	}
	document->placed = document->count;
	const TextParagraph *last = &document->paragraphs[document->count - 1];
	document->height = last->y + (double)last->height;
}

// 平均每个字节约为半个字号宽。
static float estimate_height(const TextDocument *document, size_t length) {
	const float size = document->font ? TTF_GetFontSize(document->font) : 13;
	const float lines = document->width > 0 ? SDL_ceilf((float)length * size * 0.5f / document->width) : 1;
	return SDL_max(lines, 1) * (text_document_get_line_height(document) + document->line_spacing);
}

static void invalidate(TextDocument *document, bool changes_text) {
	for (int i = 0; i < document->count; i++) {
		TextParagraph *paragraph = &document->paragraphs[i];
		paragraph->measured = false;
		paragraph->stale |= changes_text;
		if (!paragraph->layout) paragraph->height = estimate_height(document, paragraph->length);
	}
	document->placed = 0;
}

int text_document_find_paragraph(TextDocument *document, size_t offset) {
	place(document);
	int start = 0, end = document->count - 1; // 最后一个开头不在 offset 之后的段落
	while (start < end) {
		const int middle = (start + end + 1) / 2;
		if (document->paragraphs[middle].start <= offset) start = middle;
		else end = middle - 1;
	}
	return start;
}

int text_document_find_paragraph_at(TextDocument *document, double y) {
	place(document);
	int start = 0, end = document->count - 1;
	while (start < end) {
		const int middle = (start + end + 1) / 2;
		if (document->paragraphs[middle].y <= y) start = middle;
		else end = middle - 1;
	}
	return start;
}

// MARK: ---修改---
size_t text_document_clean(char *out, const char *text) {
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

static bool reserve(TextDocument *document, size_t length, int paragraphs) {
	if (length >= document->capacity) {
		const size_t capacity = SDL_max(64, SDL_max(length + 1, document->capacity * 2));
		char *text = SDL_realloc(document->text, capacity);
		if (!text) return false;
		if (!document->capacity) *text = 0;
		document->text = text;
		document->capacity = capacity;
	}
	if (paragraphs > document->paragraph_capacity) {
		const int capacity = SDL_max(16, SDL_max(paragraphs, document->paragraph_capacity * 2));
		TextParagraph *items = SDL_realloc(document->paragraphs, (size_t)capacity * sizeof *items);
		if (!items) return false;
		document->paragraphs = items;
		document->paragraph_capacity = capacity;
	}
	return true;
}

static size_t find_break(const TextDocument *document, size_t start) {
	const char *found = memchr(document->text + start, '\n', document->length - start);
	return found ? (size_t)(found - document->text) : document->length;
}

bool text_document_replace(TextDocument *document, size_t start, size_t end, const char *text, size_t length) {
	const size_t total = document->length - (end - start) + length;
	const int first = text_document_find_paragraph(document, start), last = text_document_find_paragraph(document, end), removed = last - first;
	int breaks = 0;
	for (size_t i = 0; i < length; i++) breaks += text[i] == '\n';
	if (!reserve(document, total, document->count + breaks - removed)) return false;

	TextParagraph *paragraph = &document->paragraphs[first];
	document->laid_out -= paragraph->layout ? SDL_min(document->laid_out, paragraph->length) : 0;
	for (int i = 1; i <= removed; i++) release_layout(document, paragraph + i);
	SDL_memmove(document->text + start + length, document->text + end, document->length - end + 1);
	if (length) SDL_memcpy(document->text + start, text, length);
	document->length = total;

	SDL_memmove(paragraph + 1 + breaks, paragraph + 1 + removed, (size_t)(document->count - last - 1) * sizeof *paragraph);
	document->count += breaks - removed;
	size_t at = paragraph->start;
	for (int i = 0; i <= breaks; i++) {
		if (i) paragraph[i] = (TextParagraph){0};
		paragraph[i].start = at;
		paragraph[i].length = find_break(document, at) - at;
		paragraph[i].measured = false;
		paragraph[i].stale = true;
		if (!paragraph[i].layout) paragraph[i].height = estimate_height(document, paragraph[i].length);
		at += paragraph[i].length + 1;
	}
	document->laid_out += paragraph->layout ? paragraph->length : 0;
	document->placed = SDL_min(document->placed, first + 1);
	return true;
}

static void free_edit(TextEdit *edit) {
	SDL_free(edit->removed);
	SDL_free(edit->inserted);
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

static char *copy_bytes(const char *text, size_t length) {
	char *copy = SDL_malloc(length + 1);
	if (!copy) return NULL;
	if (length) SDL_memcpy(copy, text, length);
	copy[length] = 0;
	return copy;
}

// 把 added 接在 *text 的前面或后面。
static bool join(char **text, size_t *length, const char *added, size_t count, bool front) {
	char *joined = SDL_realloc(*text, *length + count + 1);
	if (!joined) return false;
	if (front) SDL_memmove(joined + count, joined, *length);
	SDL_memcpy(front ? joined : joined + *length, added, count);
	*text = joined;
	*length += count;
	joined[*length] = 0;
	return true;
}

// 接在上一步后面时合并，返回是否已经合并。
static bool merge(TextDocument *document, size_t start, size_t end, const char *text, size_t length, TextEditKind kind) {
	TextEdit *edit = document->undo.count && document->last == kind ? &document->undo.items[document->undo.count - 1] : NULL;
	if (!edit) return false;
	if (kind == TEXT_EDIT_TYPE && start == end && start == edit->start + edit->inserted_length) return join(&edit->inserted, &edit->inserted_length, text, length, false);
	if (kind != TEXT_EDIT_DELETE || length || edit->inserted_length || (end != edit->start && start != edit->start)) return false;
	const bool backward = end == edit->start;
	if (!join(&edit->removed, &edit->removed_length, document->text + start, end - start, backward)) return false;
	edit->start = start;
	return true;
}

bool text_document_edit(TextDocument *document, size_t start, size_t end, const char *text, size_t length, TextEditKind kind, TextSelection before) {
	if (!merge(document, start, end, text, length, kind)) {
		TextEdit edit = {
			.start = start, .removed = copy_bytes(document->text + start, end - start), .inserted = copy_bytes(text, length),
			.removed_length = end - start, .inserted_length = length, .before = before
		};
		if (!edit.removed || !edit.inserted || !push_edit(&document->undo, edit)) {
			free_edit(&edit);
			return false;
		}
	}
	clear_stack(&document->redo);
	document->last = kind;
	return text_document_replace(document, start, end, text, length);
}

bool text_document_restore(TextDocument *document, bool redo, TextSelection *selection) {
	TextEditStack *from = redo ? &document->redo : &document->undo, *to = redo ? &document->undo : &document->redo;
	if (!from->count) return false;
	const TextEdit edit = from->items[from->count - 1];
	const size_t old = redo ? edit.removed_length : edit.inserted_length;
	if (!text_document_replace(document, edit.start, edit.start + old, redo ? edit.inserted : edit.removed, redo ? edit.inserted_length : edit.removed_length)) return false;
	from->count--;
	if (!push_edit(to, edit)) free_edit(&(TextEdit){.removed = edit.removed, .inserted = edit.inserted});
	const size_t caret = edit.start + edit.inserted_length;
	*selection = redo ? (TextSelection){caret, caret} : edit.before;
	document->last = TEXT_EDIT_NONE;
	return true;
}

void text_document_end_step(TextDocument *document) {
	document->last = TEXT_EDIT_NONE;
}

void text_document_clear_history(TextDocument *document) {
	clear_stack(&document->undo);
	clear_stack(&document->redo);
	document->last = TEXT_EDIT_NONE;
}

// MARK: ---排版---
float text_document_get_line_height(const TextDocument *document) {
	return document->font ? (float)TTF_GetFontLineSkip(document->font) : 16;
}

void text_document_set_font(TextDocument *document, TTF_Font *font) {
	if (document->font == font) return;
	document->font = font;
	invalidate(document, true);
}

void text_document_set_width(TextDocument *document, float width) {
	if (document->width == width) return;
	document->width = width;
	invalidate(document, false);
}

void text_document_set_line_spacing(TextDocument *document, float line_spacing) {
	if (document->line_spacing == line_spacing) return;
	document->line_spacing = line_spacing;
	invalidate(document, false);
}

float text_document_get_height(TextDocument *document) {
	place(document);
	return (float)(document->height - (double)document->line_spacing);
}

TextLayout *text_document_get_layout(TextDocument *document, int index, const TextLine **lines, int *count) {
	TextParagraph *paragraph = &document->paragraphs[index];
	float height = text_document_get_line_height(document);
	*lines = NULL;
	*count = 0;
	const Uint32 generation = document->font ? TTF_GetFontGeneration(document->font) : 0;
	if (generation != document->font_generation) { // 增加了后备字体等
		document->font_generation = generation;
		for (int i = 0; i < document->count; i++) document->paragraphs[i].stale = true;
	}
	if (!paragraph->length) {
		release_layout(document, paragraph);
	} else if (document->font && (paragraph->stale || !paragraph->layout)) {
		place(document);
		char *end = document->text + paragraph->start + paragraph->length, saved = *end;
		document->laid_out += paragraph->layout ? 0 : paragraph->length;
		*end = 0;
		paragraph->layout = text_layout_measure(paragraph->layout, document->text + paragraph->start, NULL, document->font, NULL);
		*end = saved;
	}
	paragraph->stale = false;
	if (paragraph->layout) *lines = text_layout_wrap(paragraph->layout, document->width, 0, document->line_spacing, count, &height);
	height += document->line_spacing;
	if (!paragraph->measured || paragraph->height != height) {
		if (paragraph->height != height) document->placed = SDL_min(document->placed, index + 1);
		paragraph->height = height;
		paragraph->measured = true;
	}
	return paragraph->layout;
}

static void measure(TextDocument *document, int index) {
	const TextLine *lines;
	int count;
	if (!document->paragraphs[index].measured) text_document_get_layout(document, index, &lines, &count);
}

void text_document_measure_short(TextDocument *document) {
	for (int i = 0; document->length <= SHORT_LENGTH && i < document->count; i++) measure(document, i);
}

bool text_document_measure_range(TextDocument *document, double top, double bottom, double *shift) {
	*shift = 0;
	const int first = text_document_find_paragraph_at(document, top);
	const double before = document->height;
	int known = first; // 已经排版过的第一段，它在屏幕上不移动
	while (known < document->count && !document->paragraphs[known].measured && document->paragraphs[known].y < bottom) known++;
	const bool anchors = known < document->count && document->paragraphs[known].y < bottom;
	const double y = anchors ? document->paragraphs[known].y : 0;
	for (int i = first; i < document->count; i++) {
		place(document);
		if (document->paragraphs[i].y >= bottom) break;
		measure(document, i);
	}
	place(document);
	if (anchors) *shift = document->paragraphs[known].y - y;
	return document->height != before || *shift != 0;
}

void text_document_trim(TextDocument *document, double top, double bottom) {
	if (document->laid_out <= KEPT_LENGTH) return;
	const int first = text_document_find_paragraph_at(document, top) - 50, last = text_document_find_paragraph_at(document, bottom) + 50;
	for (int i = 0; i < document->count; i++) {
		if (i < first || i > last) release_layout(document, &document->paragraphs[i]);
	}
}

// MARK: ---位置---
DocumentLine text_document_get_line(TextDocument *document, int index, int line_index) {
	const TextLine *lines;
	int count;
	text_document_get_layout(document, index, &lines, &count);
	place(document);
	const TextParagraph *paragraph = &document->paragraphs[index];
	DocumentLine line = {
		.paragraph = index, .start = paragraph->start, .end = paragraph->start + paragraph->length,
		.y = (float)paragraph->y, .height = paragraph->height - document->line_spacing
	};
	if (count) {
		line.index = SDL_clamp(line_index, 0, count - 1);
		const TextLine *found = &lines[line.index];
		line.wraps = line.index + 1 < count;
		line.start = paragraph->start + found->start_index;
		line.end = line.start + found->length;
		line.y += found->y;
		line.height = (line.wraps ? found[1].y : paragraph->height) - found->y - document->line_spacing;
		line.width = found->width;
	}
	line.x = SDL_max(0, document->width - line.width) * document->alignment;
	return line;
}

DocumentLine text_document_get_line_of(TextDocument *document, size_t offset, bool upstream) {
	const TextLine *lines;
	int count;
	const int paragraph = text_document_find_paragraph(document, offset);
	const TextLayout *layout = text_document_get_layout(document, paragraph, &lines, &count);
	place(document);
	return text_document_get_line(document, paragraph, layout ? text_layout_get_line_index(layout, offset - document->paragraphs[paragraph].start, upstream) : 0);
}

DocumentLine text_document_get_line_at(TextDocument *document, double y) {
	const TextLine *lines;
	int count, index = 0;
	const int paragraph = text_document_find_paragraph_at(document, y);
	text_document_get_layout(document, paragraph, &lines, &count);
	place(document);
	const double inside = y - document->paragraphs[paragraph].y;
	while (index + 1 < count && (double)lines[index + 1].y <= inside) index++;
	return text_document_get_line(document, paragraph, index);
}

bool text_document_get_adjacent_line(TextDocument *document, const DocumentLine *line, bool backward, DocumentLine *result) {
	if (backward ? line->index > 0 : line->wraps) {
		*result = text_document_get_line(document, line->paragraph, line->index + (backward ? -1 : 1));
		return true;
	}
	const int paragraph = line->paragraph + (backward ? -1 : 1);
	if (paragraph < 0 || paragraph >= document->count) return false;
	*result = text_document_get_line(document, paragraph, backward ? SDL_MAX_SINT32 : 0);
	return true;
}

// 行尾的空白可能超出右边，光标停在边缘。
float text_document_get_x(TextDocument *document, const DocumentLine *line, size_t offset) {
	const TextLine *lines;
	int count;
	TextLayout *layout = text_document_get_layout(document, line->paragraph, &lines, &count);
	if (!layout) return line->x;
	return SDL_clamp(line->x + text_layout_get_line_x(layout, line->index, offset - document->paragraphs[line->paragraph].start), 0, document->width);
}

size_t text_document_get_offset(TextDocument *document, const DocumentLine *line, float x) {
	const TextLine *lines;
	int count;
	TextLayout *layout = text_document_get_layout(document, line->paragraph, &lines, &count);
	return layout ? document->paragraphs[line->paragraph].start + text_layout_get_line_offset(layout, line->index, x - line->x) : line->start;
}

int text_document_get_spans(TextDocument *document, const DocumentLine *line, size_t start, size_t end, TextSpan *spans, int max) {
	const TextLine *lines;
	int count;
	TextLayout *layout = text_document_get_layout(document, line->paragraph, &lines, &count);
	start = SDL_max(start, line->start);
	end = SDL_min(end, line->end);
	if (!layout || start >= end) return 0;
	const size_t origin = document->paragraphs[line->paragraph].start;
	count = text_layout_get_line_spans(layout, line->index, start - origin, end - origin, spans, max);
	for (int i = 0; i < count; i++) {
		spans[i].left = SDL_clamp(spans[i].left + line->x, 0, document->width);
		spans[i].right = SDL_clamp(spans[i].right + line->x, 0, document->width);
	}
	return count;
}

size_t text_document_step(TextDocument *document, size_t offset, bool backward) {
	const TextLine *lines;
	int count;
	const int index = text_document_find_paragraph(document, offset);
	const TextParagraph *paragraph = &document->paragraphs[index];
	const size_t inside = offset - paragraph->start;
	if (backward && !inside) return offset ? offset - 1 : 0;
	if (!backward && inside >= paragraph->length) return SDL_min(offset + 1, document->length);
	const TextLayout *layout = text_document_get_layout(document, index, &lines, &count);
	place(document);
	return layout ? document->paragraphs[index].start + text_layout_step(layout, inside, backward) : offset;
}

static TextWord find_word(const TextDocument *document, const TextParagraph *paragraph, size_t offset, bool backward) {
	TextWord word = text_find_word(document->text + paragraph->start, paragraph->length, offset - paragraph->start, backward);
	word.start += paragraph->start;
	word.end += paragraph->start;
	return word;
}

// 向右停在词尾，向左停在词首。
size_t text_document_step_word(TextDocument *document, size_t offset, bool backward) {
	for (int i = text_document_find_paragraph(document, offset); i >= 0 && i < document->count; i += backward ? -1 : 1) {
		const TextParagraph *paragraph = &document->paragraphs[i];
		const TextWord word = find_word(document, paragraph, SDL_clamp(offset, paragraph->start, paragraph->start + paragraph->length), backward);
		if (word.found) return backward ? word.start : word.end;
	}
	return backward ? 0 : document->length;
}

TextSelection text_document_get_word(TextDocument *document, size_t offset) {
	const TextParagraph *paragraph = &document->paragraphs[text_document_find_paragraph(document, offset)];
	const size_t start = paragraph->start, end = start + paragraph->length;
	if (!paragraph->length) return (TextSelection){offset, offset};
	TextWord word = find_word(document, paragraph, offset, false);
	if (word.found && word.start <= offset) return (TextSelection){word.end, word.start};
	if (offset < end) return (TextSelection){text_document_step(document, offset, false), offset};
	// 点击在末尾之后，选中最后一个词。
	word = find_word(document, paragraph, offset, true);
	return (TextSelection){offset, word.found && word.end == offset ? word.start : text_document_step(document, offset, true)};
}

// MARK: ---LifeCycle---
bool text_document_init(TextDocument *document, TTF_Font *font) {
	*document = (TextDocument){.font = font};
	if (!reserve(document, 0, 1)) {
		text_document_deinit(document);
		return false;
	}
	document->paragraphs[0] = (TextParagraph){.height = text_document_get_line_height(document)};
	document->count = 1;
	return true;
}

void text_document_deinit(TextDocument *document) {
	for (int i = 0; i < document->count; i++) text_layout_destroy(document->paragraphs[i].layout);
	text_document_clear_history(document);
	SDL_free(document->undo.items);
	SDL_free(document->redo.items);
	SDL_free(document->paragraphs);
	SDL_free(document->text);
	*document = (TextDocument){0};
}

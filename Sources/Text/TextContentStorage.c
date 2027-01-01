#include "TextContentStorage.h"
#include "TextLayoutManager.h"
#include "Foundation/CallbackContext.h"
#include <string.h>

enum { CACHED_COUNT = 32 }; // 自定义来源中最近读取过的段落

typedef struct CachedParagraph {
	StringRange range;
	AttributedText *text;
	bool last;
} CachedParagraph;

struct TextContentStorage {
	AttributedText *text; // 使用自定义的来源时，为上次拼成的全部内容，可以为 NULL
	TextContentSource source;
	CallbackContext *source_context;
	CachedParagraph cache[CACHED_COUNT];
	int next_cached;
	size_t length;
	TextLayoutManager **managers;
	int manager_count, manager_capacity;
	TextContentStorageDelegate delegate;
	CallbackContext *context;
	int editing;
	bool edited;
	size_t start, old_end, new_end; // 一次事务中改变的范围，分别为修改之前和之后的位置
	int references;
};

// MARK: ---通知---
// 把 [start, end) 换成了 length 个字节，与之前的修改合并。
static void note_edit(TextContentStorage *storage, size_t start, size_t end, size_t length) {
	if (!storage->edited) {
		storage->start = start;
		storage->old_end = storage->new_end = end;
	}
	storage->start = SDL_min(storage->start, start);
	if (end > storage->new_end) {
		storage->old_end += end - storage->new_end;
		storage->new_end = end;
	}
	storage->new_end = storage->new_end - (end - start) + length;
	storage->edited = true;
}

static void finish_editing(TextContentStorage *storage) {
	if (storage->editing || !storage->edited) return;
	const StringRange old = {storage->start, storage->old_end - storage->start}, new = {storage->start, storage->new_end - storage->start};
	storage->edited = false;
	for (int i = 0; i < storage->manager_count; i++) text_layout_manager_process_edit(storage->managers[i], old, new);
	if (!storage->delegate.did_edit) return;
	CallbackContext *context = callback_context_retain(storage->context);
	storage->delegate.did_edit(storage, old, new);
	callback_context_release(context);
}

void text_content_storage_begin_editing(TextContentStorage *storage) {
	storage->editing++;
}

void text_content_storage_end_editing(TextContentStorage *storage) {
	if (storage->editing > 0) storage->editing--;
	finish_editing(storage);
}

// offset 在一个字的中间，不是它的开头。
static bool is_inside_character(const TextContentStorage *storage, size_t offset) {
	if (!offset || offset >= text_content_storage_get_length(storage)) return false;
	const TextSlice slice = text_content_storage_get_slice(storage, offset);
	return ((Uint8)slice.string[offset - slice.origin] & 0xC0) == 0x80;
}

// 去掉超出末尾的部分，并调整到完整的字，与 AttributedText 修改时相同，这样通知的范围才正确。
static StringRange clamp_range(const TextContentStorage *storage, StringRange range) {
	const size_t length = text_content_storage_get_length(storage);
	size_t start = SDL_min(range.start, length), end = start + SDL_min(range.length, length - start);
	while (is_inside_character(storage, start)) start--;
	while (is_inside_character(storage, end)) end++;
	return (StringRange){start, end - start};
}

void text_content_storage_invalidate(TextContentStorage *storage, StringRange range) {
	range = clamp_range(storage, range);
	note_edit(storage, range.start, range.start + range.length, range.length);
	finish_editing(storage);
}

// MARK: ---自定义来源---
bool text_content_storage_has_source(const TextContentStorage *storage) {
	return storage->source.get_length != NULL;
}

static void *get_source_context(const TextContentStorage *storage) {
	return callback_context_get_value(storage->source_context);
}

// 去掉 start 之后读取过的段落。
static void clear_cache(TextContentStorage *storage, size_t start) {
	for (int i = 0; i < CACHED_COUNT; i++) {
		CachedParagraph *cached = &storage->cache[i];
		if (!cached->text || cached->range.start + cached->range.length < start) continue;
		attributed_text_destroy(cached->text);
		*cached = (CachedParagraph){0};
	}
	attributed_text_destroy(storage->text);
	storage->text = NULL;
}

// 长度不对时不使用，避免位置错乱，显示为空格。
static AttributedText *copy_paragraph(const TextContentStorage *storage, StringRange range) {
	AttributedText *text = storage->source.copy_paragraph(get_source_context(storage), range);
	if (text && attributed_text_get_length(text) == range.length) return text;
	attributed_text_destroy(text);
	text = NULL;
	char *blank = SDL_malloc(range.length + 1);
	if (blank) {
		SDL_memset(blank, ' ', range.length);
		blank[range.length] = 0;
		text = attributed_text_create(blank);
	}
	SDL_free(blank);
	return text;
}

// 最后一段没有换行符。全部内容以换行符结尾时，最后还有没有内容的一段。
static bool is_last(const TextContentStorage *storage, StringRange range) {
	return range.start + range.length >= storage->length && storage->source.get_paragraph(get_source_context(storage), storage->length).start == range.start;
}

static const CachedParagraph *read_paragraph(const TextContentStorage *storage, size_t offset) {
	TextContentStorage *changed = (TextContentStorage *)storage;
	for (int i = 0; i < CACHED_COUNT; i++) {
		const CachedParagraph *cached = &storage->cache[i];
		const size_t end = cached->range.start + cached->range.length;
		if (cached->text && offset >= cached->range.start && (offset < end || (offset == end && cached->last))) return cached;
	}
	CachedParagraph *cached = &changed->cache[storage->next_cached];
	const StringRange range = storage->source.get_paragraph(get_source_context(storage), SDL_min(offset, storage->length));
	AttributedText *text = copy_paragraph(storage, range);
	if (!text) return NULL;
	changed->next_cached = (storage->next_cached + 1) % CACHED_COUNT;
	attributed_text_destroy(cached->text);
	*cached = (CachedParagraph){range, text, is_last(storage, range)};
	return cached;
}

void text_content_storage_source_did_change(TextContentStorage *storage, StringRange old, StringRange new) {
	clear_cache(storage, old.start);
	storage->length = storage->source.get_length(get_source_context(storage));
	note_edit(storage, old.start, old.start + old.length, new.length);
	finish_editing(storage);
}

// 依次拼接每一段中属于 range 的部分。
static AttributedText *join_paragraphs(const TextContentStorage *storage, StringRange range) {
	AttributedText *result = attributed_text_create(NULL);
	const size_t end = range.start + range.length;
	for (size_t at = range.start; result && at < end;) {
		const CachedParagraph *paragraph = read_paragraph(storage, at);
		if (!paragraph) break;
		const size_t last = SDL_min(paragraph->range.start + paragraph->range.length, end);
		AttributedText *piece = attributed_text_copy(paragraph->text, (StringRange){at - paragraph->range.start, last - at});
		const bool ok = piece && attributed_text_replace(result, (StringRange){attributed_text_get_length(result), 0}, piece);
		attributed_text_destroy(piece);
		if (!ok || last <= at) break;
		at = last;
	}
	if (result && attributed_text_get_length(result) == range.length) return result;
	attributed_text_destroy(result);
	return NULL;
}

// MARK: ---内容---
const AttributedText *text_content_storage_get_text(const TextContentStorage *storage) {
	TextContentStorage *changed = (TextContentStorage *)storage;
	if (!storage->text) changed->text = join_paragraphs(storage, (StringRange){0, storage->length});
	if (!storage->text) changed->text = attributed_text_create(NULL);
	return storage->text;
}

const char *text_content_storage_get_string(const TextContentStorage *storage) {
	return attributed_text_get_string(text_content_storage_get_text(storage));
}

size_t text_content_storage_get_length(const TextContentStorage *storage) {
	return text_content_storage_has_source(storage) ? storage->length : attributed_text_get_length(storage->text);
}

TextSlice text_content_storage_get_slice(const TextContentStorage *storage, size_t offset) {
	const CachedParagraph *cached = text_content_storage_has_source(storage) ? read_paragraph(storage, offset) : NULL;
	const AttributedText *text = cached ? cached->text : text_content_storage_get_text(storage);
	return (TextSlice){text, attributed_text_get_string(text), cached ? cached->range.start : 0};
}

AttributedText *text_content_storage_copy(const TextContentStorage *storage, StringRange range) {
	range = clamp_range(storage, range);
	return text_content_storage_has_source(storage) ? join_paragraphs(storage, range) : attributed_text_copy(storage->text, range);
}

TextStyle text_content_storage_get_style(const TextContentStorage *storage, size_t offset, StringRange *effective) {
	const bool after = offset && offset >= storage->length && text_content_storage_has_source(storage); // 末尾时为最后一个字的
	const TextSlice slice = text_content_storage_get_slice(storage, after ? storage->length - 1 : offset);
	const TextStyle style = attributed_text_get_style(slice.text, offset - slice.origin, effective);
	if (effective) effective->start += slice.origin;
	return style;
}

ParagraphStyle text_content_storage_get_paragraph_style(const TextContentStorage *storage, size_t offset) {
	const TextSlice slice = text_content_storage_get_slice(storage, offset);
	return attributed_text_get_paragraph(slice.text, offset - slice.origin);
}

const TextAttachment *text_content_storage_get_attachment(const TextContentStorage *storage, size_t offset) {
	const TextSlice slice = text_content_storage_get_slice(storage, offset);
	return attributed_text_get_attachment(slice.text, offset - slice.origin);
}

static bool finish(TextContentStorage *storage, bool ok, StringRange range, size_t length) {
	if (!ok) return false;
	note_edit(storage, range.start, range.start + range.length, length);
	finish_editing(storage);
	return true;
}

// 由来源修改。
static bool replace_source(TextContentStorage *storage, StringRange range, const AttributedText *replacement) {
	if (!storage->source.replace) return SDL_SetError("Text content source is read-only");
	const size_t length = replacement ? attributed_text_get_length(replacement) : 0;
	const bool ok = storage->source.replace(get_source_context(storage), range, replacement);
	clear_cache(storage, range.start);
	storage->length = storage->source.get_length(get_source_context(storage));
	return finish(storage, ok, range, length);
}

// 取出来修改样式，再放回去。
static bool restyle_source(TextContentStorage *storage, StringRange range, const TextStyle *added, const TextStyle *replaced, const ParagraphStyle *paragraph, Uint32 removed) {
	AttributedText *piece = text_content_storage_copy(storage, range);
	bool ok = piece != NULL;
	if (ok && added) ok = attributed_text_add(piece, STRING_RANGE_ALL, *added);
	if (ok && replaced) ok = attributed_text_set_style(piece, STRING_RANGE_ALL, *replaced);
	if (ok && paragraph) ok = attributed_text_set_paragraph(piece, STRING_RANGE_ALL, *paragraph);
	if (ok && removed) ok = attributed_text_remove_attributes(piece, STRING_RANGE_ALL, removed);
	ok = ok && replace_source(storage, range, piece);
	attributed_text_destroy(piece);
	return ok;
}

bool text_content_storage_replace(TextContentStorage *storage, StringRange range, const AttributedText *replacement) {
	range = clamp_range(storage, range);
	if (text_content_storage_has_source(storage)) return replace_source(storage, range, replacement);
	const size_t length = replacement ? attributed_text_get_length(replacement) : 0;
	return finish(storage, attributed_text_replace(storage->text, range, replacement), range, length);
}

bool text_content_storage_set_text(TextContentStorage *storage, const AttributedText *text) {
	return text_content_storage_replace(storage, STRING_RANGE_ALL, text);
}

bool text_content_storage_replace_string(TextContentStorage *storage, StringRange range, const char *string, size_t length, TextStyle style) {
	range = clamp_range(storage, range);
	if (!text_content_storage_has_source(storage)) return finish(storage, attributed_text_replace_string(storage->text, range, string, length, style), range, length);
	const bool first = text_content_storage_is_paragraph_start(storage, range.start);
	AttributedText *piece = attributed_text_create(NULL);
	const bool ok = piece && attributed_text_replace_string(piece, (StringRange){0}, string, length, style) &&
		attributed_text_set_paragraph(piece, STRING_RANGE_ALL, text_content_storage_get_paragraph_style(storage, first ? range.start : range.start - 1)) && replace_source(storage, range, piece);
	attributed_text_destroy(piece);
	return ok;
}

bool text_content_storage_add_style(TextContentStorage *storage, StringRange range, TextStyle style) {
	range = clamp_range(storage, range);
	if (text_content_storage_has_source(storage)) return restyle_source(storage, range, &style, NULL, NULL, 0);
	return finish(storage, attributed_text_add(storage->text, range, style), range, range.length);
}

bool text_content_storage_set_style(TextContentStorage *storage, StringRange range, TextStyle style) {
	range = clamp_range(storage, range);
	if (text_content_storage_has_source(storage)) return restyle_source(storage, range, NULL, &style, NULL, 0);
	return finish(storage, attributed_text_set_style(storage->text, range, style), range, range.length);
}

bool text_content_storage_remove_attributes(TextContentStorage *storage, StringRange range, Uint32 attributes) {
	range = clamp_range(storage, range);
	if (text_content_storage_has_source(storage)) return restyle_source(storage, range, NULL, NULL, NULL, attributes);
	return finish(storage, attributed_text_remove_attributes(storage->text, range, attributes), range, range.length);
}

// 列表中后面几项的编号不影响排版，不需要通知。
bool text_content_storage_set_paragraph(TextContentStorage *storage, StringRange range, ParagraphStyle style) {
	range = clamp_range(storage, range);
	if (!text_content_storage_has_source(storage)) return finish(storage, attributed_text_set_paragraph(storage->text, range, style), range, range.length);
	const TextElement first = text_content_storage_get_paragraph(storage, range.start), last = text_content_storage_get_paragraph(storage, range.start + SDL_max(range.length, 1) - 1);
	return restyle_source(storage, (StringRange){first.range.start, last.range.start + last.range.length - first.range.start}, NULL, NULL, &style, 0);
}

// MARK: ---段落---
static TextElement get_element(const TextContentStorage *storage, size_t start) {
	const char *string = text_content_storage_get_string(storage);
	const size_t length = text_content_storage_get_length(storage);
	const char *found = memchr(string + start, '\n', length - start);
	const size_t end = found ? (size_t)(found - string) : length;
	return (TextElement){.range = {start, end - start + (found != NULL)}, .content_range = {start, end - start}};
}

static size_t find_start(const TextContentStorage *storage, size_t offset) {
	const char *string = text_content_storage_get_string(storage);
	while (offset && string[offset - 1] != '\n') offset--;
	return offset;
}

TextElement text_content_storage_get_paragraph(const TextContentStorage *storage, size_t offset) {
	offset = SDL_min(offset, text_content_storage_get_length(storage));
	if (!text_content_storage_has_source(storage)) return get_element(storage, find_start(storage, offset));
	const StringRange range = storage->source.get_paragraph(get_source_context(storage), offset);
	return (TextElement){.range = range, .content_range = {range.start, range.length - !is_last(storage, range)}};
}

bool text_content_storage_is_paragraph_start(const TextContentStorage *storage, size_t offset) {
	return !offset || text_content_storage_get_paragraph(storage, offset).range.start == offset;
}

void text_content_storage_enumerate_paragraphs(const TextContentStorage *storage, size_t offset, bool reverse,
	bool (SDLCALL *body)(void *context, const TextElement *paragraph), void *context) {
	TextElement element = text_content_storage_get_paragraph(storage, offset);
	while (body(context, &element)) {
		const size_t end = element.range.start + element.range.length;
		if (reverse ? !element.range.start : element.range.length == element.content_range.length) break; // 最后一段没有换行符
		element = text_content_storage_get_paragraph(storage, reverse ? element.range.start - 1 : end);
	}
}

// MARK: ---LifeCycle---
bool text_content_storage_add_layout_manager(TextContentStorage *storage, TextLayoutManager *manager) {
	if (storage->manager_count == storage->manager_capacity) {
		const int capacity = SDL_max(2, storage->manager_capacity * 2);
		TextLayoutManager **managers = SDL_realloc(storage->managers, (size_t)capacity * sizeof *managers);
		if (!managers) return false;
		storage->managers = managers;
		storage->manager_capacity = capacity;
	}
	storage->managers[storage->manager_count++] = manager;
	return true;
}

void text_content_storage_remove_layout_manager(TextContentStorage *storage, TextLayoutManager *manager) {
	for (int i = 0; i < storage->manager_count; i++) {
		if (storage->managers[i] != manager) continue;
		storage->managers[i] = storage->managers[--storage->manager_count];
		return;
	}
}

const TextContentStorageDelegate *text_content_storage_get_delegate(const TextContentStorage *storage) {
	return &storage->delegate;
}

void text_content_storage_set_delegate(TextContentStorage *storage, const TextContentStorageDelegate *delegate) {
	storage->delegate = delegate ? *delegate : (TextContentStorageDelegate){0};
	text_content_storage_invalidate(storage, STRING_RANGE_ALL);
}

void text_content_storage_set_context(TextContentStorage *storage, void *context, void (SDLCALL *destroy_context)(void *context)) {
	callback_context_replace(&storage->context, context, destroy_context);
}

void *text_content_storage_get_context(const TextContentStorage *storage) {
	return storage ? callback_context_get_value(storage->context) : NULL;
}

TextContentStorage *text_content_storage_create(void) {
	TextContentStorage *storage = SDL_calloc(1, sizeof *storage);
	if (!storage) return NULL;
	storage->references = 1;
	storage->text = attributed_text_create(NULL);
	if (storage->text) return storage;
	SDL_free(storage);
	return NULL;
}

TextContentStorage *text_content_storage_create_with_source(const TextContentSource *source, void *context, void (SDLCALL *destroy_context)(void *context)) {
	TextContentStorage *storage = SDL_calloc(1, sizeof *storage);
	if (!storage) return NULL;
	storage->references = 1;
	storage->source = *source;
	callback_context_replace(&storage->source_context, context, destroy_context);
	storage->length = source->get_length(context);
	return storage;
}

TextContentStorage *text_content_storage_retain(TextContentStorage *storage) {
	if (storage) storage->references++;
	return storage;
}

void text_content_storage_release(TextContentStorage *storage) {
	if (!storage || --storage->references > 0) return;
	callback_context_replace(&storage->context, NULL, NULL);
	clear_cache(storage, 0);
	callback_context_replace(&storage->source_context, NULL, NULL);
	SDL_free(storage->managers);
	SDL_free(storage);
}

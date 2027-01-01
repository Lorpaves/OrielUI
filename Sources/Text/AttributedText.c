#include "AttributedText.h"
#include "TextTable.h"

static const char ATTACHMENT_CHARACTER[] = "\xEF\xBF\xBC"; // U+FFFC，占据附件的位置

struct AttributedText {
	char *string;
	size_t length, capacity;
	TextStyleRun *runs; // 依次覆盖全部文字
	int run_count, run_capacity;
	char **links; // 样式中的地址和语言指向这里
	int link_count;
	// 最后一段没有内容时，没有字可以保存它的样式。has_last 为假时与前一段相同。
	ParagraphStyle last;
	bool has_last;
	Uint32 version;
	int references; // attributed_text_retain 的次数
};

// MARK: ---Storage---
static void mark_changed(AttributedText *text) {
	static Uint32 last_version;
	text->version = ++last_version;
}

// 保证还能再增加 length 个字节。
static bool reserve_bytes(AttributedText *text, size_t length) {
	if (text->length + length + 1 <= text->capacity) return true;
	size_t capacity = SDL_max(64, SDL_max(text->length + length + 1, text->capacity * 2));
	char *buffer = SDL_realloc(text->string, capacity);
	if (!buffer) return false;
	text->string = buffer;
	text->capacity = capacity;
	return true;
}

static bool append_bytes(AttributedText *text, const char *string, size_t length) {
	if (!reserve_bytes(text, length)) return false;
	SDL_memcpy(text->string + text->length, string, length);
	text->length += length;
	text->string[text->length] = 0;
	return true;
}

// 每一段样式各持有一份格子的引用。
static void set_run_paragraph(TextStyleRun *run, ParagraphStyle style) {
	text_table_cell_retain(style.cell);
	text_table_cell_release(run->paragraph.cell);
	run->paragraph = style;
}

// 末尾空段落的样式。
static void set_last(AttributedText *text, const ParagraphStyle *style) {
	if (style) text_table_cell_retain(style->cell);
	if (text->has_last) text_table_cell_release(text->last.cell);
	text->has_last = style != NULL;
	if (style) text->last = *style;
}

static bool insert_run(AttributedText *text, int index, TextStyleRun run) {
	if (text->run_count == text->run_capacity) {
		int capacity = text->run_capacity ? text->run_capacity * 2 : 8;
		TextStyleRun *runs = SDL_realloc(text->runs, (size_t)capacity * sizeof *runs);
		if (!runs) return false;
		text->runs = runs;
		text->run_capacity = capacity;
	}
	SDL_memmove(text->runs + index + 1, text->runs + index, (size_t)(text->run_count - index) * sizeof run);
	text->runs[index] = run;
	text->run_count++;
	text_table_cell_retain(run.paragraph.cell);
	return true;
}

// offset 在哪一段，在末尾时为最后一段。没有内容时返回 -1。
static int find_run(const AttributedText *text, size_t offset) {
	int start = 0, end = text->run_count - 1;
	while (start < end) {
		const int middle = (start + end + 1) / 2;
		if (text->runs[middle].start <= offset) start = middle;
		else end = middle - 1;
	}
	return end < 0 ? -1 : start;
}

// 让 offset 成为一段的开头，返回这一段的编号，-1 表示内存不足。offset 在末尾时返回段数。
static int split_at(AttributedText *text, size_t offset) {
	if (offset >= text->length) return text->run_count;
	const int index = find_run(text, offset);
	if (text->runs[index].start == offset) return index;
	TextStyleRun run = text->runs[index];
	run.start = offset;
	return insert_run(text, index + 1, run) ? index + 1 : -1;
}

// 复制 link，相同的地址只保存一份。
static const char *store_link(AttributedText *text, const char *link) {
	for (int i = 0; i < text->link_count; i++) {
		if (SDL_strcmp(text->links[i], link) == 0) return text->links[i];
	}
	char **links = SDL_realloc(text->links, (size_t)(text->link_count + 1) * sizeof *links);
	if (!links) return NULL;
	text->links = links;
	links[text->link_count] = SDL_strdup(link);
	return links[text->link_count] ? links[text->link_count++] : NULL;
}

// MARK: ---Style---
void text_style_merge(TextStyle *target, const TextStyle *source) {
	Uint32 attributes = source->attributes;
	if (attributes & TEXT_SIZE) target->size = source->size;
	if (attributes & TEXT_WEIGHT) target->weight = source->weight;
	if (attributes & TEXT_ITALIC) target->italic = source->italic;
	if (attributes & TEXT_MONOSPACED) target->monospaced = source->monospaced;
	if (attributes & TEXT_TRACKING) target->tracking = source->tracking;
	if (attributes & TEXT_COLOR) target->color = source->color;
	if (attributes & TEXT_BACKGROUND) target->background = source->background;
	if (attributes & TEXT_UNDERLINE) target->underline = source->underline;
	if (attributes & TEXT_STRIKETHROUGH) target->strikethrough = source->strikethrough;
	if (attributes & TEXT_LINE_COLOR) target->line_color = source->line_color;
	if (attributes & TEXT_BASELINE_OFFSET) target->baseline_offset = source->baseline_offset;
	if (attributes & TEXT_LINK) target->link = source->link;
	if (attributes & TEXT_LANGUAGE) target->language = source->language;
	target->attributes |= attributes;
}

static bool equals(SDL_Color a, SDL_Color b) {
	return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

static bool string_equals(const char *a, const char *b) {
	return a == b || (a && b && SDL_strcmp(a, b) == 0);
}

// 只比较设置了的属性。
bool text_style_equals(const TextStyle *a, const TextStyle *b) {
	const Uint32 set = a->attributes;
	return set == b->attributes && (!(set & TEXT_SIZE) || a->size == b->size) && (!(set & TEXT_WEIGHT) || a->weight == b->weight) &&
		(!(set & TEXT_ITALIC) || a->italic == b->italic) && (!(set & TEXT_MONOSPACED) || a->monospaced == b->monospaced) &&
		(!(set & TEXT_TRACKING) || a->tracking == b->tracking) && (!(set & TEXT_COLOR) || equals(a->color, b->color)) &&
		(!(set & TEXT_BACKGROUND) || equals(a->background, b->background)) && (!(set & TEXT_UNDERLINE) || a->underline == b->underline) &&
		(!(set & TEXT_STRIKETHROUGH) || a->strikethrough == b->strikethrough) && (!(set & TEXT_LINE_COLOR) || equals(a->line_color, b->line_color)) &&
		(!(set & TEXT_BASELINE_OFFSET) || a->baseline_offset == b->baseline_offset) && (!(set & TEXT_LINK) || string_equals(a->link, b->link)) &&
		(!(set & TEXT_LANGUAGE) || string_equals(a->language, b->language));
}

bool paragraph_style_equals(const ParagraphStyle *a, const ParagraphStyle *b) {
	for (int i = 0; i < a->tab_count && a->tab_count == b->tab_count; i++) {
		if (a->tabs[i].location != b->tabs[i].location || a->tabs[i].alignment != b->tabs[i].alignment) return false;
	}
	return a->alignment == b->alignment && a->line_spacing == b->line_spacing && a->spacing == b->spacing && a->spacing_before == b->spacing_before &&
		a->first_line_indent == b->first_line_indent && a->indent == b->indent && a->tail_indent == b->tail_indent &&
		a->min_line_height == b->min_line_height && a->max_line_height == b->max_line_height && a->line_height_multiple == b->line_height_multiple &&
		a->tab_count == b->tab_count && a->tab_interval == b->tab_interval && a->hyphenation_factor == b->hyphenation_factor &&
		a->cell == b->cell && a->list_marker == b->list_marker && a->list_level == b->list_level && a->list_start == b->list_start;
}

// 与前一段的样式相同时合并，否则逐字输入时会越来越碎。
static void join_at(AttributedText *text, int index) {
	if (index <= 0 || index >= text->run_count) return;
	const TextStyleRun *run = &text->runs[index], *previous = run - 1;
	if (text_run_is_attachment(run) || text_run_is_attachment(previous) || !text_style_equals(&run->style, &previous->style) ||
		!paragraph_style_equals(&run->paragraph, &previous->paragraph)) return;
	text_table_cell_release(run->paragraph.cell);
	SDL_memmove(text->runs + index, text->runs + index + 1, (size_t)(--text->run_count - index) * sizeof *text->runs);
}

static void join_range(AttributedText *text, int first, int last) {
	for (int i = last; i >= first; i--) join_at(text, i);
}

static bool prepare_style(AttributedText *text, TextStyle *style) {
	const bool has_link = style->attributes & TEXT_LINK && style->link, has_language = style->attributes & TEXT_LANGUAGE && style->language;
	if (has_link) style->link = store_link(text, style->link);
	if (has_language) style->language = store_link(text, style->language);
	return (!has_link || style->link) && (!has_language || style->language);
}

// 把范围调整到完整的字符。
static void get_bounds(const AttributedText *text, StringRange range, size_t *start, size_t *end) {
	*start = SDL_min(range.start, text->length);
	*end = range.length > text->length - *start ? text->length : *start + range.length;
	while (*start && ((Uint8)text->string[*start] & 0xC0) == 0x80) --*start;
	while (*end < text->length && ((Uint8)text->string[*end] & 0xC0) == 0x80) ++*end;
}

// 依次修改 range 中的每一段。
static bool change_style(AttributedText *text, StringRange range, TextStyle style, bool replaces, Uint32 removed) {
	size_t start, end;
	get_bounds(text, range, &start, &end);
	if (start >= end) return true;
	int first = split_at(text, start), last = first < 0 ? -1 : split_at(text, end);
	if (last < 0 || !prepare_style(text, &style)) return false;
	for (int i = first; i < last; i++) {
		TextStyle *target = &text->runs[i].style;
		if (replaces) *target = style;
		else text_style_merge(target, &style);
		target->attributes &= ~removed;
	}
	join_range(text, first, last);
	mark_changed(text);
	return true;
}

bool attributed_text_add(AttributedText *text, StringRange range, TextStyle style) {
	return change_style(text, range, style, false, 0);
}

bool attributed_text_set_style(AttributedText *text, StringRange range, TextStyle style) {
	return change_style(text, range, style, true, 0);
}

bool attributed_text_remove_attributes(AttributedText *text, StringRange range, Uint32 attributes) {
	return change_style(text, range, (TextStyle){0}, false, attributes);
}

static bool ends_empty(const AttributedText *text) {
	return !text->length || text->string[text->length - 1] == '\n';
}

bool attributed_text_set_paragraph(AttributedText *text, StringRange range, ParagraphStyle style) {
	size_t start, end;
	get_bounds(text, range, &start, &end);
	if (ends_empty(text) && (start == text->length || range.length > text->length - start)) { // 包括末尾的空段落
		set_last(text, &style);
		mark_changed(text);
		if (start == text->length) return true;
	}
	while (start && text->string[start - 1] != '\n') start--;
	while (end < text->length && (end == 0 || text->string[end - 1] != '\n')) end++;
	if (start >= end) return true;
	int first = split_at(text, start), last = first < 0 ? -1 : split_at(text, end);
	if (last < 0) return false;
	for (int i = first; i < last; i++) set_run_paragraph(&text->runs[i], style);
	join_range(text, first, last);
	mark_changed(text);
	return true;
}

TextStyle attributed_text_get_style(const AttributedText *text, size_t offset, StringRange *effective) {
	const int index = find_run(text, offset);
	if (effective) *effective = (StringRange){0};
	if (index < 0) return (TextStyle){0};
	const size_t start = text->runs[index].start, end = index + 1 < text->run_count ? text->runs[index + 1].start : text->length;
	if (effective) *effective = (StringRange){start, end - start};
	return text->runs[index].style;
}

ParagraphStyle attributed_text_get_paragraph(const AttributedText *text, size_t offset) {
	const bool after = offset >= text->length && ends_empty(text);
	if (after && text->has_last) return text->last;
	const int index = find_run(text, offset);
	ParagraphStyle style = index < 0 ? (ParagraphStyle){0} : text->runs[index].paragraph;
	if (after) style.cell = NULL; // 表格后面的一段
	return style;
}

const TextAttachment *attributed_text_get_attachment(const AttributedText *text, size_t offset) {
	const int index = offset < text->length ? find_run(text, offset) : -1;
	return index >= 0 && text_run_is_attachment(&text->runs[index]) ? &text->runs[index].attachment : NULL;
}

// MARK: ---Append---
static bool append_run(AttributedText *text, const char *string, size_t length, TextStyleRun run) {
	if (!length) return true;
	if (!prepare_style(text, &run.style)) return false;
	run.start = text->length;
	if (text->run_count) run.paragraph = text->runs[text->run_count - 1].paragraph;
	if (ends_empty(text)) run.paragraph.cell = NULL;
	// 先保证两者都有空间，失败时不会只添加一半。
	if (!insert_run(text, text->run_count, run)) return false;
	if (!append_bytes(text, string, length)) {
		text_table_cell_release(text->runs[--text->run_count].paragraph.cell);
		return false;
	}
	mark_changed(text);
	return true;
}

StringRange attributed_text_append(AttributedText *text, const char *string, TextStyle style) {
	size_t start = text->length;
	bool ok = append_run(text, string, SDL_strlen(string), (TextStyleRun){.style = style});
	return (StringRange){start, ok ? text->length - start : 0};
}

StringRange attributed_text_find(const AttributedText *text, const char *string) {
	const char *found = *string ? SDL_strstr(text->string, string) : NULL;
	return found ? (StringRange){(size_t)(found - text->string), SDL_strlen(string)} : (StringRange){0};
}

// MARK: ---Table---
// 正在移动的表格。每一层记下最近一格换成了哪一格，同一格的文字中间隔着表格时仍然是同一格。
typedef struct TableMove {
	const TextTableCell *from, *to;
	const TextTableCell *old[TEXT_TABLE_DEPTH_LIMIT]; // 原来的可能随着替换释放，多持有一份
	TextTableCell *new[TEXT_TABLE_DEPTH_LIMIT];
	bool failed;
} TableMove;

static void forget_cells(TableMove *move, int level) {
	for (; level < TEXT_TABLE_DEPTH_LIMIT; level++) {
		text_table_cell_release(move->old[level]);
		text_table_cell_release(move->new[level]);
		move->old[level] = move->new[level] = NULL;
	}
}

static const TextTableCell *move_cell(TableMove *move, const TextTableCell *cell) {
	const TextTableCell *path[TEXT_TABLE_DEPTH_LIMIT], *result = move->to;
	int count = 0;
	for (; cell && cell != move->from; cell = text_table_get_container(cell->table)) path[count++] = cell;
	if (cell != move->from) return move->to; // 原来在 from 外面
	for (int level = 0; level < count && !move->failed && text_table_cell_get_depth(result) < TEXT_TABLE_DEPTH_LIMIT; level++) {
		const TextTableCell *old = path[count - 1 - level], *last = move->old[level];
		if (old != last) {
			TextTable *table = last && last->table == old->table ? text_table_retain(move->new[level]->table) : text_table_create_copy(old->table, result);
			TextTableCell *created = table ? text_table_cell_create(table, old->row, old->column, old->row_span, old->column_span, old->style) : NULL;
			text_table_release(table);
			text_table_cell_retain(old);
			forget_cells(move, level);
			move->old[level] = old;
			move->new[level] = created;
			move->failed = !created;
		}
		result = move->new[level];
	}
	return result;
}

bool attributed_text_move_tables(AttributedText *text, const TextTableCell *from, const TextTableCell *to) {
	TableMove move = {.from = from, .to = to};
	text_table_cell_retain(from);
	for (int i = 0; !move.failed && i < text->run_count; i++) {
		ParagraphStyle style = text->runs[i].paragraph;
		style.cell = move_cell(&move, style.cell);
		if (!move.failed) set_run_paragraph(&text->runs[i], style);
	}
	if (!move.failed && text->has_last) {
		ParagraphStyle style = text->last;
		style.cell = move_cell(&move, style.cell);
		if (!move.failed) set_last(text, &style);
	}
	forget_cells(&move, 0);
	text_table_cell_release(from);
	if (text->run_count > 1) join_range(text, 1, text->run_count - 1);
	mark_changed(text);
	return !move.failed;
}

// MARK: ---Attachment---
StringRange attributed_text_find_view(const AttributedText *text, const View *view) {
	for (int i = 0; view && i < text->run_count; i++) {
		if (text->runs[i].attachment.view == view) return (StringRange){text->runs[i].start, sizeof ATTACHMENT_CHARACTER - 1};
	}
	return (StringRange){0};
}

// 检查附件，填写图片的大小。
static bool prepare_attachment(const AttributedText *text, TextAttachment *attachment) {
	SDL_Surface *image = attachment->image;
	if (attachment->view) {
		attachment->image = NULL;
		return !attributed_text_find_view(text, attachment->view).length || SDL_SetError("View is already in the text");
	}
	if (!image) return SDL_SetError("Attachment needs a view or an image");
	float width = attachment->width, height = attachment->height;
	if (width <= 0) attachment->width = height > 0 && image->h ? height * (float)image->w / (float)image->h : (float)image->w;
	if (height <= 0) attachment->height = width > 0 && image->w ? width * (float)image->h / (float)image->w : (float)image->h;
	return true;
}

StringRange attributed_text_append_attachment(AttributedText *text, TextAttachment attachment, TextStyle style) {
	size_t start = text->length;
	if (!prepare_attachment(text, &attachment) || !append_run(text, ATTACHMENT_CHARACTER, sizeof ATTACHMENT_CHARACTER - 1,
			(TextStyleRun){.style = style, .attachment = attachment})) return (StringRange){start, 0};
	if (attachment.image) attachment.image->refcount++;
	return (StringRange){start, text->length - start};
}

// 把 [start, end) 换成 string，runs 依次为它的样式，start 从 string 的开头算起。失败时没有改变。
static bool replace_range(AttributedText *text, size_t start, size_t end, const char *string, size_t length, const TextStyleRun *runs, int count) {
	TextStyleRun *added = count ? SDL_malloc((size_t)count * sizeof *added) : NULL;
	bool ok = !count || added;
	for (int i = 0; ok && i < count; i++) {
		added[i] = runs[i];
		ok = prepare_style(text, &added[i].style);
	}
	const int first = ok ? split_at(text, start) : -1;
	int last = first < 0 ? -1 : split_at(text, end);
	if (last >= 0 && text->run_capacity < text->run_count + count) { // 先保证有空间
		const int capacity = SDL_max(text->run_count + count, text->run_capacity * 2);
		TextStyleRun *grown = SDL_realloc(text->runs, (size_t)capacity * sizeof *grown);
		if (grown) {
			text->runs = grown;
			text->run_capacity = capacity;
		} else {
			last = -1;
		}
	}
	if (last < 0 || !reserve_bytes(text, length)) {
		SDL_free(added);
		return false;
	}
	if (end == text->length) set_last(text, NULL);
	for (int i = 0; i < count; i++) text_table_cell_retain(added[i].paragraph.cell);
	for (int i = first; i < last; i++) {
		SDL_DestroySurface(text->runs[i].attachment.image);
		text_table_cell_release(text->runs[i].paragraph.cell);
	}
	SDL_memmove(text->runs + first + count, text->runs + last, (size_t)(text->run_count - last) * sizeof *text->runs);
	text->run_count += count - (last - first);
	for (int i = 0; i < count; i++) {
		if (added[i].attachment.image) added[i].attachment.image->refcount++;
		added[i].start += start;
		text->runs[first + i] = added[i];
	}
	SDL_free(added);
	for (int i = first + count; i < text->run_count; i++) text->runs[i].start = text->runs[i].start - (end - start) + length;
	SDL_memmove(text->string + start + length, text->string + end, text->length - end + 1);
	if (length) SDL_memcpy(text->string + start, string, length);
	for (size_t i = start; i < start + length; i++) { // 中间不能有结束符，否则后面的文字无法读取
		if (!text->string[i]) text->string[i] = ' ';
	}
	text->length = text->length - (end - start) + length;
	join_range(text, first, first + count);
	mark_changed(text);
	return true;
}

bool attributed_text_replace(AttributedText *text, StringRange range, const AttributedText *replacement) {
	size_t start, end;
	get_bounds(text, range, &start, &end);
	return replacement ? replace_range(text, start, end, replacement->string, replacement->length, replacement->runs, replacement->run_count)
		: replace_range(text, start, end, NULL, 0, NULL, 0);
}

// 段落样式取同一段中的字，开头的换行符属于上一段。
static ParagraphStyle get_nearby_paragraph(const AttributedText *text, size_t offset) {
	const bool first = !offset || text->string[offset - 1] == '\n';
	return attributed_text_get_paragraph(text, first ? offset : offset - 1);
}

bool attributed_text_replace_string(AttributedText *text, StringRange range, const char *string, size_t length, TextStyle style) {
	size_t start, end;
	get_bounds(text, range, &start, &end);
	const TextStyleRun run = {.style = style, .paragraph = get_nearby_paragraph(text, start)};
	return replace_range(text, start, end, string, length, &run, length > 0);
}

AttributedText *attributed_text_copy(const AttributedText *text, StringRange range) {
	size_t start, end;
	AttributedText *copy = attributed_text_create(NULL);
	get_bounds(text, range, &start, &end);
	if (!copy || start >= end) return copy;
	const int first = find_run(text, start), last = find_run(text, end - 1);
	TextStyleRun *runs = SDL_malloc((size_t)(last - first + 1) * sizeof *runs);
	for (int i = first; runs && i <= last; i++) {
		runs[i - first] = text->runs[i];
		runs[i - first].start = SDL_max(text->runs[i].start, start) - start;
	}
	const bool ok = runs && replace_range(copy, 0, 0, text->string + start, end - start, runs, last - first + 1);
	SDL_free(runs);
	if (ok) return copy;
	attributed_text_destroy(copy);
	return NULL;
}

StringRange attributed_text_replace_with_attachment(AttributedText *text, StringRange range, TextAttachment attachment) {
	size_t start, end;
	get_bounds(text, range, &start, &end);
	if (start >= end || !prepare_attachment(text, &attachment)) return (StringRange){start, 0};
	TextStyleRun run = text->runs[find_run(text, start)];
	run.start = 0;
	run.attachment = attachment;
	const size_t length = sizeof ATTACHMENT_CHARACTER - 1;
	return (StringRange){start, replace_range(text, start, end, ATTACHMENT_CHARACTER, length, &run, 1) ? length : 0};
}

bool attributed_text_remove(AttributedText *text, StringRange range) {
	size_t start, end;
	get_bounds(text, range, &start, &end);
	return start >= end || replace_range(text, start, end, NULL, 0, NULL, 0);
}

// MARK: ---Markdown---
static bool is_escapable(char c) {
	return c && SDL_strchr("\\`*_{}[]()#+-.!~>|", c);
}

// 从 p 开始查找 marker，跳过转义的符号。
static const char *find_marker(const char *p, const char *end, const char *marker) {
	size_t length = SDL_strlen(marker);
	for (; p + length <= end; p++) {
		if (*p == '\\' && p + 1 < end) p++;
		else if (SDL_strncmp(p, marker, length) == 0) return p;
	}
	return NULL;
}

static bool is_word(char c) {
	return SDL_isalnum((Uint8)c) || (Uint8)c >= 0x80;
}

// 依次处理每个符号，成对出现时递归处理中间的内容。
static bool parse_markdown(AttributedText *text, const char *p, const char *end, TextStyle style) {
	static const struct { const char *marker; Uint32 attributes; } markers[] = {
		{"***", TEXT_WEIGHT | TEXT_ITALIC}, {"___", TEXT_WEIGHT | TEXT_ITALIC}, {"**", TEXT_WEIGHT}, {"__", TEXT_WEIGHT},
		{"~~", TEXT_STRIKETHROUGH}, {"*", TEXT_ITALIC}, {"_", TEXT_ITALIC}, {"`", TEXT_MONOSPACED}
	};
	const char *plain = p, *begin = p; // 尚未添加的普通文字
	#define FLUSH() append_run(text, plain, (size_t)(p - plain), (TextStyleRun){.style = style})
	while (p < end) {
		if (*p == '\\' && p + 1 < end && is_escapable(p[1])) {
			if (!FLUSH()) return false;
			plain = p + 1;
			p += 2;
			continue;
		}
		if (*p == '[') {
			const char *close = find_marker(p + 1, end, "]("), *last = close ? find_marker(close + 2, end, ")") : NULL;
			if (last) {
				if (!FLUSH()) return false;
				char *link = SDL_strndup(close + 2, (size_t)(last - close - 2));
				TextStyle inner = style;
				if (link) text_style_merge(&inner, &(TextStyle){.attributes = TEXT_LINK, .link = store_link(text, link)});
				SDL_free(link);
				if (!link || !inner.link || !parse_markdown(text, p + 1, close, inner)) return false;
				p = plain = last + 1;
				continue;
			}
		}
		bool matched = false;
		for (size_t i = 0; i < SDL_arraysize(markers) && !matched; i++) {
			const char *marker = markers[i].marker;
			size_t length = SDL_strlen(marker);
			if ((size_t)(end - p) <= length || SDL_strncmp(p, marker, length) != 0) continue;
			const char *close = find_marker(p + length, end, marker);
			// 紧接着空格的星号不是标记，单词中间的下划线也不是。
			if (!close || close == p + length || p[length] == ' ' || close[-1] == ' ') continue;
			if (*marker == '_' && ((p > begin && is_word(p[-1])) || (close + length < end && is_word(close[length])))) continue;
			if (!FLUSH()) return false;
			TextStyle inner = style;
			text_style_merge(&inner, &(TextStyle){
				.attributes = markers[i].attributes, .weight = FONT_WEIGHT_BOLD, .italic = true,
				.strikethrough = TEXT_LINE_SINGLE, .monospaced = true
			});
			// 代码中的符号保持原样。
			bool ok = *marker == '`' ? append_run(text, p + 1, (size_t)(close - p - 1), (TextStyleRun){.style = inner})
				: parse_markdown(text, p + length, close, inner);
			if (!ok) return false;
			p = plain = close + length;
			matched = true;
		}
		if (!matched) p++;
	}
	return FLUSH();
	#undef FLUSH
}

// MARK: ---LifeCycle---
AttributedText *attributed_text_retain(AttributedText *text) {
	if (text) text->references++;
	return text;
}

void attributed_text_destroy(AttributedText *text) {
	if (!text) return;
	if (text->references) {
		text->references--;
		return;
	}
	for (int i = 0; i < text->run_count; i++) {
		SDL_DestroySurface(text->runs[i].attachment.image);
		text_table_cell_release(text->runs[i].paragraph.cell);
	}
	set_last(text, NULL);
	for (int i = 0; i < text->link_count; i++) SDL_free(text->links[i]);
	SDL_free(text->links);
	SDL_free(text->runs);
	SDL_free(text->string);
	SDL_free(text);
}

static AttributedText *create_empty(void) {
	AttributedText *text = SDL_calloc(1, sizeof *text);
	if (text && append_bytes(text, "", 0)) {
		mark_changed(text);
		return text;
	}
	attributed_text_destroy(text);
	return NULL;
}

AttributedText *attributed_text_create(const char *string) {
	AttributedText *text = create_empty();
	if (!text || !string || append_run(text, string, SDL_strlen(string), (TextStyleRun){0})) return text;
	attributed_text_destroy(text);
	return NULL;
}

AttributedText *attributed_text_create_markdown(const char *markdown) {
	AttributedText *text = create_empty();
	if (!text || !markdown || parse_markdown(text, markdown, markdown + SDL_strlen(markdown), (TextStyle){0})) return text;
	attributed_text_destroy(text);
	return NULL;
}

size_t attributed_text_get_length(const AttributedText *text) {
	return text->length;
}

const char *attributed_text_get_string(const AttributedText *text) {
	return text->string;
}

const TextStyleRun *attributed_text_get_runs(const AttributedText *text, int *count) {
	*count = text->run_count;
	return text->runs;
}

Uint32 attributed_text_get_version(const AttributedText *text) {
	return text->version;
}

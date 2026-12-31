#include "AttributedText.h"

static const char ATTACHMENT_CHARACTER[] = "\xEF\xBF\xBC"; // U+FFFC，占据附件的位置

struct AttributedText {
	char *string;
	size_t length, capacity;
	TextStyleRun *runs; // 依次覆盖全部文字
	int run_count, run_capacity;
	char **links; // 样式中的地址指向这里
	int link_count;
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
	return true;
}

// 让 offset 成为一段的开头，返回这一段的编号，-1 表示内存不足。offset 在末尾时返回段数。
static int split_at(AttributedText *text, size_t offset) {
	if (offset >= text->length) return text->run_count;
	int index = 0;
	while (index + 1 < text->run_count && text->runs[index + 1].start <= offset) index++;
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
static void merge_style(TextStyle *target, const TextStyle *source) {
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
	target->attributes |= attributes;
}

static bool prepare_style(AttributedText *text, TextStyle *style) {
	if (!(style->attributes & TEXT_LINK) || !style->link) return true;
	style->link = store_link(text, style->link);
	return style->link != NULL;
}

// 把范围调整到完整的字符。
static void get_bounds(const AttributedText *text, TextRange range, size_t *start, size_t *end) {
	*start = SDL_min(range.start, text->length);
	*end = range.length > text->length - *start ? text->length : *start + range.length;
	while (*start && ((Uint8)text->string[*start] & 0xC0) == 0x80) --*start;
	while (*end < text->length && ((Uint8)text->string[*end] & 0xC0) == 0x80) ++*end;
}

bool attributed_text_add(AttributedText *text, TextRange range, TextStyle style) {
	size_t start, end;
	get_bounds(text, range, &start, &end);
	if (start >= end) return true;
	int first = split_at(text, start), last = first < 0 ? -1 : split_at(text, end);
	if (last < 0 || !prepare_style(text, &style)) return false;
	for (int i = first; i < last; i++) merge_style(&text->runs[i].style, &style);
	mark_changed(text);
	return true;
}

bool attributed_text_set_paragraph(AttributedText *text, TextRange range, ParagraphStyle style) {
	size_t start, end;
	get_bounds(text, range, &start, &end);
	while (start && text->string[start - 1] != '\n') start--;
	while (end < text->length && (end == 0 || text->string[end - 1] != '\n')) end++;
	if (start >= end) return true;
	int first = split_at(text, start), last = first < 0 ? -1 : split_at(text, end);
	if (last < 0) return false;
	for (int i = first; i < last; i++) text->runs[i].paragraph = style;
	mark_changed(text);
	return true;
}

// MARK: ---Append---
static bool append_run(AttributedText *text, const char *string, size_t length, TextStyleRun run) {
	if (!length) return true;
	if (!prepare_style(text, &run.style)) return false;
	run.start = text->length;
	if (text->run_count) run.paragraph = text->runs[text->run_count - 1].paragraph;
	// 先保证两者都有空间，失败时不会只添加一半。
	if (!insert_run(text, text->run_count, run)) return false;
	if (!append_bytes(text, string, length)) {
		text->run_count--;
		return false;
	}
	mark_changed(text);
	return true;
}

TextRange attributed_text_append(AttributedText *text, const char *string, TextStyle style) {
	size_t start = text->length;
	bool ok = append_run(text, string, SDL_strlen(string), (TextStyleRun){.style = style});
	return (TextRange){start, ok ? text->length - start : 0};
}

TextRange attributed_text_find(const AttributedText *text, const char *string) {
	const char *found = *string ? SDL_strstr(text->string, string) : NULL;
	return found ? (TextRange){(size_t)(found - text->string), SDL_strlen(string)} : (TextRange){0};
}

// MARK: ---Attachment---
TextRange attributed_text_find_view(const AttributedText *text, const View *view) {
	for (int i = 0; view && i < text->run_count; i++) {
		if (text->runs[i].attachment.view == view) return (TextRange){text->runs[i].start, sizeof ATTACHMENT_CHARACTER - 1};
	}
	return (TextRange){0};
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

TextRange attributed_text_append_attachment(AttributedText *text, TextAttachment attachment, TextStyle style) {
	size_t start = text->length;
	if (!prepare_attachment(text, &attachment) || !append_run(text, ATTACHMENT_CHARACTER, sizeof ATTACHMENT_CHARACTER - 1,
			(TextStyleRun){.style = style, .attachment = attachment})) return (TextRange){start, 0};
	if (attachment.image) attachment.image->refcount++;
	return (TextRange){start, text->length - start};
}

// 删除 [start, end)，attachment 不为 NULL 时在原处放一个附件。
static bool replace_range(AttributedText *text, size_t start, size_t end, const TextAttachment *attachment) {
	size_t added = attachment ? sizeof ATTACHMENT_CHARACTER - 1 : 0, removed = end - start;
	int first = split_at(text, start), last = first < 0 ? -1 : split_at(text, end);
	if (last < 0 || !reserve_bytes(text, added)) return false;
	if (attachment) {
		TextStyleRun run = text->runs[first];
		run.attachment = *attachment;
		if (!insert_run(text, first, run)) return false;
		if (attachment->image) attachment->image->refcount++;
		first++;
		last++;
	}
	for (int i = first; i < last; i++) SDL_DestroySurface(text->runs[i].attachment.image);
	SDL_memmove(text->runs + first, text->runs + last, (size_t)(text->run_count - last) * sizeof *text->runs);
	text->run_count -= last - first;
	for (int i = first; i < text->run_count; i++) text->runs[i].start = text->runs[i].start - removed + added;
	SDL_memmove(text->string + start + added, text->string + end, text->length - end + 1);
	SDL_memcpy(text->string + start, ATTACHMENT_CHARACTER, added);
	text->length = text->length - removed + added;
	mark_changed(text);
	return true;
}

TextRange attributed_text_replace_with_attachment(AttributedText *text, TextRange range, TextAttachment attachment) {
	size_t start, end;
	get_bounds(text, range, &start, &end);
	if (start >= end || !prepare_attachment(text, &attachment) || !replace_range(text, start, end, &attachment))
		return (TextRange){start, 0};
	return (TextRange){start, sizeof ATTACHMENT_CHARACTER - 1};
}

bool attributed_text_remove(AttributedText *text, TextRange range) {
	size_t start, end;
	get_bounds(text, range, &start, &end);
	return start >= end || replace_range(text, start, end, NULL);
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
				if (link) merge_style(&inner, &(TextStyle){.attributes = TEXT_LINK, .link = store_link(text, link)});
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
			merge_style(&inner, &(TextStyle){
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
	for (int i = 0; i < text->run_count; i++) SDL_DestroySurface(text->runs[i].attachment.image);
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

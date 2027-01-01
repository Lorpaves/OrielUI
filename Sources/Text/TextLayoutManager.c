#include "TextLayoutManager.h"
#include "TextLayoutWorker.h"
#include "Foundation/CallbackContext.h"
#include <float.h>

#define SHORT_LENGTH (64 * 1024)   // 不超过这么多字节时总是全部排版，约 10 毫秒
#define KEPT_LENGTH (512 * 1024)   // 最多保留多少字节的排版结果
#define UNLIMITED_WIDTH 1e7f
#define JOB_LENGTH (64 * 1024)     // 后台一次测量多少字节，完成之后更新一次高度
#define JOB_COUNT 2000             // 一次最多多少段
#define MIN_COLUMN_WIDTH 24.0f     // 表格中没有指定宽度的列
#define UNLIMITED_COLUMN_WIDTH 160.0f // 不换行时，表格每一列的宽度
#define MIN_SEGMENT_WIDTH 20.0f    // 环绕时，更窄的地方不放文字

// 表格中的一段在哪里。几行由跨行的格子连在一起时为一组，同一组的段落 y 相同，所以 y 总是依次增大。
// 格子里还有表格时，外面的每一层也各有一份，一组以最外面的表格为准。
typedef struct CellPlace {
	const TextTableCell *cell; // 由内容持有
	struct CellPlace *outer;   // 外面一层，没有时为 NULL
	int depth;      // 最外面为 1
	bool first;     // 这一格的第一段
	bool draws_right, draws_bottom; // 相邻两格共用边框时，只由最右和最下的画
	SDL_FRect rect; // 整格，相对于容器的左边距和 y
	float content;  // 一格中的内容有多高，只有第一段有
	// 以下只有最里面一层有。
	int lead;       // 在同一组中是第几段
	float x, width; // 文字的范围，从容器的左边距算起
	float offset;   // 从 y 到这一段顶部的距离
	float extent;   // 一组一共多高，只有最后一段有，其他为 0
} CellPlace;

typedef struct Paragraph {
	size_t start, length; // 不包括换行符
	double y;
	CellPlace *place;     // 不在表格中时为 NULL
	float height, top, bottom; // height 包括上下的边距
	int first_line, line_count; // 之前一共有几行，只在限制行数时使用
	bool measured;  // height 是否准确
	bool stale;     // 内容改变之后还没有重新测量
	bool hidden;    // 折叠，或者超出了行数
	bool validated; // 渲染属性已经更新
	TextLayout *layout;     // 没有排版，或者没有内容时为 NULL
	AttributedText *shown;  // 代替原来内容的
} Paragraph;

struct TextLayoutManager {
	TextContentStorage *storage;
	TextContainer container;
	SDL_FRect *exclusions;
	float exclusion_bottom;
	Uint32 exclusion_version;
	TextLayoutManagerDelegate delegate;
	CallbackContext *context;
	TextAttachmentSize (*measure_view)(const View *view);

	Paragraph *paragraphs; // 至少有一段
	int count, capacity;
	int cell_count;   // 多少段在表格中
	int indexed;      // 前多少段的 start 是准确的
	int placed;       // 前多少段的 y 是准确的，不超过 indexed
	double height;
	size_t laid_out;  // 已经排版的有多少字节

	TTF_Font *font;
	Uint32 font_generation;
	float line_spacing, alignment, hyphenation_factor;
	AttributedText *rendering; // 与内容一样长，没有设置过时为 NULL
	StringRange viewport;
	void (*did_edit)(void *owner, StringRange old_range, StringRange new_range);
	void *owner;

	bool background; // 在后台测量看不见的段落
	bool complete;   // 没有需要后台测量的段落
	TextLayoutJob *job;      // 正在测量的
	TextLayoutJob *finished; // 已经完成，下次排版看得见的部分时使用，这样可以让看得见的文字不动
	void (*did_layout)(void *owner);
	int references;
};

// MARK: ---段落---
static size_t get_length(const TextLayoutManager *manager) {
	return text_content_storage_get_length(manager->storage);
}

// 第 depth 层的格子，没有那么深时返回 NULL。
static CellPlace *get_level(const Paragraph *paragraph, int depth) {
	CellPlace *place = paragraph->place;
	while (place && place->depth > depth) place = place->outer;
	return place && place->depth == depth ? place : NULL;
}

static const TextTable *get_table(const Paragraph *paragraph, int depth) {
	const CellPlace *place = get_level(paragraph, depth);
	return place ? place->cell->table : NULL;
}

static void free_place(CellPlace *place) {
	while (place) {
		CellPlace *outer = place->outer;
		SDL_free(place);
		place = outer;
	}
}

static CellPlace *create_place(const TextTableCell *cell) {
	CellPlace *first = NULL, **next = &first;
	for (int depth = text_table_cell_get_depth(cell); cell; cell = text_table_get_container(cell->table), depth--) {
		CellPlace *place = SDL_calloc(1, sizeof *place);
		if (!place) {
			free_place(first);
			return NULL;
		}
		place->cell = cell;
		place->depth = depth;
		place->width = MIN_COLUMN_WIDTH;
		*next = place;
		next = &place->outer;
	}
	return first;
}

static float get_offset(const Paragraph *paragraph) {
	return paragraph->place ? paragraph->place->offset : 0;
}

static void release_layout(TextLayoutManager *manager, Paragraph *paragraph) {
	attributed_text_destroy(paragraph->shown);
	paragraph->shown = NULL;
	if (!paragraph->layout) return;
	text_layout_destroy(paragraph->layout);
	paragraph->layout = NULL;
	manager->laid_out -= SDL_min(manager->laid_out, paragraph->length);
}

static float get_layout_width(const TextLayoutManager *manager) {
	const TextContainer *container = &manager->container;
	return container->width > 0 ? SDL_max(container->width - container->line_fragment_padding * 2, 0) : UNLIMITED_WIDTH;
}

static float get_line_height(const TextLayoutManager *manager) {
	return manager->font ? (float)TTF_GetFontLineSkip(manager->font) : 16;
}

static float get_paragraph_width(const TextLayoutManager *manager, const Paragraph *paragraph) {
	return paragraph->place ? paragraph->place->width : get_layout_width(manager);
}

// 平均每个字节约为半个字号宽。
static float estimate_height(const TextLayoutManager *manager, const Paragraph *paragraph) {
	if (paragraph->hidden) return 0;
	const float size = manager->font ? TTF_GetFontSize(manager->font) : 13, width = get_paragraph_width(manager, paragraph);
	const float lines = width > 0 ? SDL_ceilf((float)paragraph->length * size * 0.5f / width) : 1;
	return SDL_max(lines, 1) * (get_line_height(manager) + manager->line_spacing);
}

// 后面的位置取决于前面的排版结果，不能只排版看得见的。
static bool is_sequential(const TextLayoutManager *manager, const Paragraph *paragraph) {
	return manager->container.max_lines > 0 || (manager->container.exclusion_count && !paragraph->place && paragraph->y < (double)manager->exclusion_bottom);
}

// MARK: ---表格---
static float get_border(const TextTableCell *cell) {
	return SDL_max(cell->style.border_width, 0);
}

// 相邻两格共用边框时，右边和下边的由旁边一格留出。
static float get_trailing_inset(const TextTableCell *cell) {
	return SDL_max(cell->style.padding, 0) + (text_table_collapses_borders(cell->table) ? 0 : get_border(cell));
}

// 每一列的左边，最后还有右边缘。没有指定宽度的平分剩下的。
static void get_column_edges(const TextTable *table, float available, float *edges) {
	const int count = text_table_get_column_count(table);
	float used = 0;
	int automatic = 0;
	edges[0] = 0;
	for (int i = 0; i < count; i++) {
		bool is_fraction;
		const float width = text_table_get_column_width(table, i, &is_fraction);
		edges[i + 1] = is_fraction ? available * width : width;
		used += edges[i + 1];
		automatic += width <= 0;
	}
	for (int i = 1; i <= count; i++) {
		if (edges[i] <= 0) edges[i] = SDL_max((available - used) / (float)automatic, MIN_COLUMN_WIDTH);
		edges[i] += edges[i - 1];
	}
	for (int i = 1; i <= count; i++) edges[i] = SDL_roundf(edges[i]); // 边框才清晰
}

// 里面的内容整个移动，depth 为外面的格子在第几层。
static void shift_places(Paragraph *paragraphs, int first, int end, int depth, float distance) {
	for (int i = first; i < end; i++) {
		paragraphs[i].place->offset += distance;
		for (CellPlace *place = paragraphs[i].place; place && place->depth > depth; place = place->outer) place->rect.y += distance;
	}
}

// 排列从 first 开始的几行，由跨行的格子连在一起，不超过 limit。depth 为在第几层表格，left 和 available 为可以使用的宽度，从 y 为 0 的地方开始。
// 返回下一组的第一段，height 为一共多高。只使用每一段现在的高度，可能是估计的。
static int place_rows(TextLayoutManager *manager, int first, int limit, int depth, float left, float available, float *height) {
	Paragraph *paragraphs = manager->paragraphs;
	const TextTable *table = get_table(&paragraphs[first], depth);
	const int top = get_level(&paragraphs[first], depth)->cell->row;
	int end = first, bottom = top + 1;
	float edges[TEXT_TABLE_COLUMN_LIMIT + 1], fixed[16], *rows = fixed;
	get_column_edges(table, available, edges);
	for (; end < limit && get_table(&paragraphs[end], depth) == table; end++) { // 行数不对时各自成为一组
		const TextTableCell *cell = get_level(&paragraphs[end], depth)->cell;
		if (cell->row < top || cell->row >= bottom) break;
		bottom = SDL_max(bottom, cell->row + cell->row_span);
	}
	const int row_count = bottom - top;
	if (row_count > (int)SDL_arraysize(fixed)) rows = SDL_malloc((size_t)row_count * sizeof *rows);
	if (!rows) rows = fixed;
	const int known = rows == fixed ? SDL_min(row_count, (int)SDL_arraysize(fixed)) : row_count;
	for (int i = 0; i < known; i++) rows[i] = 0;
	// 先排列每一格里面的。
	for (int i = first, next; i < end; i = next) {
		const TextTableCell *cell = get_level(&paragraphs[i], depth)->cell;
		const float inset = SDL_max(cell->style.padding, 0) + get_border(cell), width = edges[cell->column + cell->column_span] - edges[cell->column];
		const float x = left + edges[cell->column], inner = SDL_max(width - inset - get_trailing_inset(cell), 1);
		float content = 0;
		for (next = i; next < end && get_level(&paragraphs[next], depth)->cell == cell;) {
			Paragraph *paragraph = &paragraphs[next];
			if (paragraph->place->depth > depth) { // 里面的表格
				const int start = next;
				float extent;
				next = place_rows(manager, start, end, depth + 1, x + inset, inner, &extent);
				shift_places(paragraphs, start, next, depth, content);
				content += extent;
				continue;
			}
			paragraph->place->x = x + inset;
			paragraph->place->width = inner;
			paragraph->place->offset = content;
			if (!paragraph->measured && !paragraph->layout) paragraph->height = estimate_height(manager, paragraph);
			content += paragraph->height;
			next++;
		}
		for (int k = i; k < next; k++) {
			CellPlace *place = get_level(&paragraphs[k], depth);
			place->first = k == i;
			place->rect = (SDL_FRect){x, 0, width, 0};
			place->content = content;
		}
	}
	// 先处理只占一行的，跨行的不够高时加在最后一行。
	for (int spans = 0; spans < 2; spans++) {
		for (int i = first; i < end; i++) {
			const CellPlace *place = get_level(&paragraphs[i], depth);
			const TextTableCell *cell = place->cell;
			if (!place->first || (cell->row_span > 1) != spans) continue;
			float needed = SDL_max(cell->style.padding, 0) + get_border(cell) + get_trailing_inset(cell) + place->content;
			const int row = SDL_min(cell->row - top, known - 1), last = SDL_min(row + cell->row_span, known) - 1;
			for (int k = row; k < last; k++) needed -= rows[k];
			rows[last] = SDL_max(rows[last], needed);
		}
	}
	const bool ends_table = end == limit || get_table(&paragraphs[end], depth) != table;
	float total = 0;
	for (int i = 0; i < known; i++) total += rows[i];
	for (int i = first, next; i < end; i = next) {
		const CellPlace *start = get_level(&paragraphs[i], depth);
		const TextTableCell *cell = start->cell;
		const int row = SDL_min(cell->row - top, known - 1), last = SDL_min(row + cell->row_span, known);
		float y = 0, tall = 0;
		for (int k = 0; k < row; k++) y += rows[k];
		for (int k = row; k < last; k++) tall += rows[k];
		const float inset = SDL_max(cell->style.padding, 0) + get_border(cell), space = SDL_max(tall - inset - get_trailing_inset(cell) - start->content, 0);
		const float offset = y + inset + (cell->style.alignment == TEXT_VERTICAL_TOP ? 0 : cell->style.alignment == TEXT_VERTICAL_MIDDLE ? SDL_floorf(space / 2) : space);
		for (next = i; next < end && get_level(&paragraphs[next], depth)->cell == cell; next++) {
			CellPlace *place = get_level(&paragraphs[next], depth);
			place->rect.y = y;
			place->rect.h = tall;
			place->draws_right = cell->column + cell->column_span == text_table_get_column_count(table);
			place->draws_bottom = ends_table && last == known;
		}
		shift_places(paragraphs, i, next, depth, offset);
	}
	*height = total + (ends_table && text_table_collapses_borders(table) ? get_border(get_level(&paragraphs[end - 1], depth)->cell) : 0);
	if (rows != fixed) SDL_free(rows);
	return end;
}

// 最外面的表格可以使用的宽度。
static float get_table_width(const TextLayoutManager *manager, const TextTable *table) {
	return manager->container.width > 0 ? get_layout_width(manager) : (float)text_table_get_column_count(table) * UNLIMITED_COLUMN_WIDTH;
}

// 排列从 first 开始的一组，返回下一组的第一段。
static int place_group(TextLayoutManager *manager, int first) {
	float height;
	const int end = place_rows(manager, first, manager->count, 1, 0, get_table_width(manager, get_table(&manager->paragraphs[first], 1)), &height);
	for (int i = first; i < end; i++) {
		CellPlace *place = manager->paragraphs[i].place;
		place->lead = i - first;
		place->extent = i + 1 == end ? height : 0;
	}
	return end;
}

static void place_starts(TextLayoutManager *manager, int limit) {
	for (; manager->indexed < SDL_min(limit, manager->count); manager->indexed++) {
		Paragraph *paragraph = &manager->paragraphs[manager->indexed];
		paragraph->start = manager->indexed ? paragraph[-1].start + paragraph[-1].length + 1 : 0;
	}
}

// 第 index 段的高度改变之后，它后面的需要重新计算。表格中的一组一起计算。
static void note_height(TextLayoutManager *manager, int index) {
	const CellPlace *place = manager->paragraphs[index].place;
	manager->placed = SDL_min(manager->placed, place ? index - place->lead : index + 1);
}

// 计算前 limit 段的位置。逐段排版时只计算用到的，否则每次高度改变都要重新计算后面的全部。
static void place_until(TextLayoutManager *manager, int limit) {
	place_starts(manager, limit);
	while (manager->placed < SDL_min(limit, manager->count)) {
		const int index = manager->placed;
		Paragraph *paragraph = &manager->paragraphs[index];
		const Paragraph *previous = index ? paragraph - 1 : NULL;
		const double y = previous ? previous->y + (double)(previous->place ? previous->place->extent : previous->height) : 0;
		const int end = paragraph->place ? place_group(manager, index) : index + 1;
		place_starts(manager, end);
		for (int i = index; i < end; i++) manager->paragraphs[i].y = y;
		manager->placed = end;
		bool changed = false;
		for (int i = index; i < end; i++) {
			paragraph = &manager->paragraphs[i];
			paragraph->first_line = i ? paragraph[-1].first_line + paragraph[-1].line_count : 0;
			if (!is_sequential(manager, paragraph)) continue;
			const TextLine *lines;
			int count;
			text_layout_manager_get_layout(manager, i, &lines, &count);
			changed |= manager->placed < end;
			manager->placed = end;
		}
		if (changed && paragraph->place) place_group(manager, index);
	}
}

static void place(TextLayoutManager *manager) {
	place_until(manager, manager->count);
	const Paragraph *last = &manager->paragraphs[manager->count - 1];
	manager->height = last->y + (double)(last->place ? last->place->extent : last->height);
}

static int find_paragraph(TextLayoutManager *manager, size_t offset) {
	place_starts(manager, manager->count);
	int start = 0, end = manager->count - 1; // 最后一个开头不在 offset 之后的段落
	while (start < end) {
		const int middle = (start + end + 1) / 2;
		if (manager->paragraphs[middle].start <= offset) start = middle;
		else end = middle - 1;
	}
	return start;
}

// 与 index 最近的没有折叠的段落，没有时返回 -1。
static int skip_hidden(const TextLayoutManager *manager, int index, bool backward) {
	while (index >= 0 && index < manager->count && manager->paragraphs[index].hidden) index += backward ? -1 : 1;
	return index >= 0 && index < manager->count ? index : -1;
}

// 在表格中时为一组的最后一段。
static int find_paragraph_at(TextLayoutManager *manager, double y) {
	place(manager);
	int start = 0, end = manager->count - 1;
	while (start < end) {
		const int middle = (start + end + 1) / 2;
		if (manager->paragraphs[middle].y <= y) start = middle;
		else end = middle - 1;
	}
	const int above = skip_hidden(manager, start, true), below = above < 0 ? skip_hidden(manager, start, false) : above;
	return SDL_max(below, 0);
}

// 还没有排列的段落不知道在哪一组，返回它自己。
static int get_group_start(const TextLayoutManager *manager, int index) {
	const CellPlace *place = index < manager->placed ? manager->paragraphs[index].place : NULL;
	return place ? index - place->lead : index;
}

// MARK: ---后台---
// 第 first 到 last 段换成了 count 段，正在后台测量的不再使用，后面的编号随着移动。
static void shift_job(TextLayoutJob *job, int first, int last, int count) {
	bool used = false;
	for (int i = 0; job && i < job->item_count; i++) {
		int *index = &job->items[i].index;
		if (*index > last) *index += count - (last - first + 1);
		else if (*index >= first) *index = -1;
		used |= *index >= 0;
	}
	if (job && !used) SDL_SetAtomicInt(&job->cancelled, 1);
}

static void note_stale(TextLayoutManager *manager, int first, int last, int count) {
	shift_job(manager->job, first, last, count);
	shift_job(manager->finished, first, last, count);
	manager->complete = false;
}

static void invalidate(TextLayoutManager *manager, int first, int last, bool changes_text) {
	note_stale(manager, first, last, last - first + 1);
	for (int i = first; i <= last; i++) {
		Paragraph *paragraph = &manager->paragraphs[i];
		paragraph->measured = false;
		paragraph->stale |= changes_text;
		if (!paragraph->layout) paragraph->height = estimate_height(manager, paragraph);
	}
	manager->placed = SDL_min(manager->placed, get_group_start(manager, first));
}

static bool reserve(TextLayoutManager *manager, int count) {
	if (count <= manager->capacity) return true;
	const int capacity = SDL_max(16, SDL_max(count, manager->capacity * 2));
	Paragraph *paragraphs = SDL_realloc(manager->paragraphs, (size_t)capacity * sizeof *paragraphs);
	if (!paragraphs) return false;
	manager->paragraphs = paragraphs;
	manager->capacity = capacity;
	return true;
}

static bool is_folded(const TextLayoutManager *manager, const Paragraph *paragraph) {
	const TextContentStorageDelegate *delegate = text_content_storage_get_delegate(manager->storage);
	return delegate->should_enumerate_paragraph && !delegate->should_enumerate_paragraph(manager->storage, (StringRange){paragraph->start, paragraph->length});
}

static void set_cell(TextLayoutManager *manager, Paragraph *paragraph, const TextTableCell *cell) {
	const bool had = paragraph->place;
	free_place(paragraph->place);
	paragraph->place = create_place(cell);
	manager->cell_count += (paragraph->place != NULL) - had;
}

// 渲染属性只需要长度相同，自定义来源的文字用空格代替。
static AttributedText *create_blank(size_t length) {
	char *blank = SDL_malloc(length + 1);
	if (!blank) return NULL;
	SDL_memset(blank, ' ', length);
	blank[length] = 0;
	AttributedText *text = attributed_text_create(blank);
	SDL_free(blank);
	return text;
}

static void replace_rendering(TextLayoutManager *manager, StringRange old, StringRange new) {
	if (!manager->rendering) return;
	if (!text_content_storage_has_source(manager->storage)) {
		attributed_text_replace_string(manager->rendering, old, text_content_storage_get_string(manager->storage) + new.start, new.length, (TextStyle){0});
		return;
	}
	AttributedText *blank = create_blank(new.length);
	attributed_text_replace(manager->rendering, old, blank);
	attributed_text_destroy(blank);
}

void text_layout_manager_process_edit(TextLayoutManager *manager, StringRange old, StringRange new) {
	const size_t new_end = new.start + new.length;
	const int first = find_paragraph(manager, old.start), last = find_paragraph(manager, old.start + old.length), removed = last - first;
	const bool has_tables = !text_content_storage_has_source(manager->storage); // 自定义的来源不支持表格，不需要读取每一段的样式
	// 跨行的格子改变时，与上面一组可能连在一起。
	int group = get_group_start(manager, first);
	if (group && manager->paragraphs[group - 1].place) group = get_group_start(manager, group - 1);
	int breaks = 0;
	for (size_t at = new.start; at < new_end;) { // 每一个换行符之后有新的一段
		const TextElement element = text_content_storage_get_paragraph(manager->storage, at);
		at = element.range.start + element.range.length;
		if (element.range.length == element.content_range.length || at > new_end) break;
		breaks++;
	}
	if (!reserve(manager, manager->count + SDL_max(breaks - removed, 0))) return;

	Paragraph *paragraph = &manager->paragraphs[first];
	manager->laid_out -= paragraph->layout ? SDL_min(manager->laid_out, paragraph->length) : 0;
	for (int i = 1; i <= removed; i++) {
		release_layout(manager, paragraph + i);
		set_cell(manager, paragraph + i, NULL);
	}
	SDL_memmove(paragraph + 1 + breaks, paragraph + 1 + removed, (size_t)(manager->count - last - 1) * sizeof *paragraph);
	manager->count += breaks - removed;
	size_t at = paragraph->start;
	for (int i = 0; i <= breaks; i++) {
		if (i) paragraph[i] = (Paragraph){0};
		paragraph[i].start = at;
		paragraph[i].length = text_content_storage_get_paragraph(manager->storage, at).content_range.length;
		paragraph[i].measured = paragraph[i].validated = false;
		paragraph[i].stale = true;
		paragraph[i].hidden = is_folded(manager, &paragraph[i]);
		set_cell(manager, &paragraph[i], has_tables ? text_content_storage_get_paragraph_style(manager->storage, at).cell : NULL);
		if (!paragraph[i].layout || paragraph[i].hidden) paragraph[i].height = estimate_height(manager, &paragraph[i]);
		at += paragraph[i].length + 1;
	}
	manager->laid_out += paragraph->layout ? paragraph->length : 0;
	manager->placed = SDL_min(manager->placed, group);
	manager->indexed = SDL_min(manager->indexed, first);
	note_stale(manager, first, last, breaks + 1);
	replace_rendering(manager, old, new);
	if (manager->did_edit) manager->did_edit(manager->owner, old, new);
}

void text_layout_manager_set_observer(TextLayoutManager *manager, void (*did_edit)(void *owner, StringRange old_range, StringRange new_range), void (*did_layout)(void *owner), void *owner) {
	manager->did_edit = did_edit;
	manager->did_layout = did_layout;
	manager->owner = owner;
}

// MARK: ---排版---
// 去掉环绕的区域之后，[y, y + height) 这一排可以使用的几段。
typedef struct SegmentQuery {
	const TextLayoutManager *manager;
	const Paragraph *paragraph;
} SegmentQuery;

static int get_segments(void *context, float y, float height, TextSpan *segments, int max) {
	const SegmentQuery *query = context;
	const TextLayoutManager *manager = query->manager;
	const float top = (float)query->paragraph->y + query->paragraph->top + y, padding = manager->container.line_fragment_padding, width = get_layout_width(manager);
	int count = 1;
	segments[0] = (TextSpan){0, width};
	for (int i = 0; i < manager->container.exclusion_count; i++) {
		const SDL_FRect *rect = &manager->exclusions[i];
		if (rect->y >= top + height || rect->y + rect->h <= top) continue;
		const float left = rect->x - padding, right = rect->x + rect->w - padding;
		for (int k = 0; k < count; k++) {
			TextSpan *segment = &segments[k];
			if (right <= segment->left || left >= segment->right) continue;
			const TextSpan after = {right, segment->right};
			segment->right = left;
			if (segment->right - segment->left < MIN_SEGMENT_WIDTH) {
				SDL_memmove(segment, segment + 1, (size_t)(--count - k) * sizeof *segment);
				k--;
			}
			if (after.right - after.left >= MIN_SEGMENT_WIDTH && count < max) {
				SDL_memmove(segments + k + 2, segments + k + 1, (size_t)(count - k - 1) * sizeof *segment);
				segments[++k] = after;
				count++;
			}
		}
	}
	return count;
}

static bool should_break(void *context, size_t offset) {
	const SegmentQuery *query = context;
	TextLayoutManager *manager = (TextLayoutManager *)query->manager;
	return manager->delegate.should_break_line(manager, query->paragraph->start + offset);
}

ParagraphStyle text_layout_manager_get_paragraph_style(const TextLayoutManager *manager, int index) {
	return text_content_storage_get_paragraph_style(manager->storage, manager->paragraphs[index].start);
}

// 没有指定缩进的列表，每一级缩进同样的距离。
static float get_list_indent(const ParagraphStyle *style) {
	return style->list_marker && style->indent == 0 && style->first_line_indent == 0 ? TEXT_LIST_INDENT * (float)(style->list_level + 1) : 0;
}

static const TextStyleRun *find_runs(const AttributedText *text, size_t start, size_t end, int *count) {
	int total;
	const TextStyleRun *runs = attributed_text_get_runs(text, &total);
	int first = 0, last = total - 1;
	while (first < last) {
		const int middle = (first + last + 1) / 2;
		if (runs[middle].start <= start) first = middle;
		else last = middle - 1;
	}
	for (*count = 0; first + *count < total && runs[first + *count].start < end;) ++*count;
	return runs + first;
}

// 代替 [start, end) 显示的内容，没有时返回 NULL。
static AttributedText *create_shown(const TextLayoutManager *manager, size_t start, size_t end) {
	const TextContentStorageDelegate *delegate = text_content_storage_get_delegate(manager->storage);
	AttributedText *shown = delegate->paragraph_for_range ? delegate->paragraph_for_range(manager->storage, (StringRange){start, end - start}) : NULL;
	if (!shown || attributed_text_get_length(shown) == end - start) return shown;
	attributed_text_destroy(shown);
	return NULL;
}

static void measure_text(TextLayoutManager *manager, Paragraph *paragraph) {
	const size_t start = paragraph->start, end = start + paragraph->length;
	const TextSlice slice = text_content_storage_get_slice(manager->storage, start);
	AttributedText *shown = create_shown(manager, start, end);
	int count;
	const size_t inside = start - slice.origin;
	const TextStyleRun *runs = shown ? attributed_text_get_runs(shown, &count) : find_runs(slice.text, inside, end - slice.origin, &count);
	const char *string = shown ? attributed_text_get_string(shown) : slice.string + inside;
	manager->laid_out += paragraph->layout ? 0 : paragraph->length;
	paragraph->layout = text_layout_measure_runs(paragraph->layout, string, end - start, runs, count, shown ? 0 : inside, manager->font, manager->measure_view);
	// 自定义来源的段落随时可能释放，在这里多持有一份。
	if (!shown && text_content_storage_has_source(manager->storage)) shown = attributed_text_retain((AttributedText *)slice.text);
	attributed_text_destroy(paragraph->shown);
	paragraph->shown = shown; // 排版的结果借用其中的链接和图片
}

static float get_spacing(const TextLayoutManager *manager, const ParagraphStyle *style) {
	return style->line_spacing > 0 ? style->line_spacing : manager->line_spacing;
}

// 没有环绕的区域和行数限制时怎样分行。
static TextWrapOptions create_options(const TextLayoutManager *manager, const Paragraph *paragraph, const ParagraphStyle *style) {
	return (TextWrapOptions){
		.width = get_paragraph_width(manager, paragraph), .line_spacing = get_spacing(manager, style),
		.break_mode = manager->container.width > 0 || paragraph->place ? manager->container.line_break_mode : TEXT_BREAK_NONE,
		.indent = get_list_indent(style), .hyphenation_factor = manager->hyphenation_factor
	};
}

// 重新排版需要的部分。没有内容时返回 NULL。lines 由返回值持有。
TextLayout *text_layout_manager_get_layout(TextLayoutManager *manager, int index, const TextLine **lines, int *count) {
	*lines = NULL;
	*count = 0;
	place_until(manager, index + 1);
	Paragraph *paragraph = &manager->paragraphs[index];
	const int max_lines = manager->container.max_lines, left = max_lines - paragraph->first_line;
	const bool exceeds = max_lines > 0 && left <= 0;
	if (paragraph->hidden || exceeds || !manager->font) {
		release_layout(manager, paragraph);
		if (paragraph->height != 0) note_height(manager, index);
		paragraph->height = paragraph->top = paragraph->bottom = 0;
		paragraph->line_count = 0;
		paragraph->measured = true;
		return NULL;
	}
	const Uint32 generation = TTF_GetFontGeneration(manager->font);
	if (generation != manager->font_generation) { // 增加了后备字体等
		manager->font_generation = generation;
		for (int i = 0; i < manager->count; i++) manager->paragraphs[i].stale = true;
	}
	const ParagraphStyle style = text_layout_manager_get_paragraph_style(manager, index);
	float height = 0;
	paragraph->top = style.spacing_before;
	paragraph->bottom = style.spacing + get_spacing(manager, &style);
	if (!paragraph->length) {
		const TextStyle own = text_content_storage_get_style(manager->storage, paragraph->start, NULL);
		float ascent;
		release_layout(manager, paragraph);
		height = text_layout_get_empty_height(manager->font, &own, &style, &ascent);
	} else {
		if (paragraph->stale || !paragraph->layout) measure_text(manager, paragraph);
		if (!paragraph->layout) return NULL;
		SegmentQuery query = {manager, paragraph};
		const bool wraps = manager->container.width > 0, surrounds = wraps && !paragraph->place && manager->container.exclusion_count && paragraph->y < (double)manager->exclusion_bottom;
		const float y = (float)paragraph->y;
		Uint32 bits;
		SDL_memcpy(&bits, &y, sizeof bits);
		TextWrapOptions options = create_options(manager, paragraph, &style);
		options.max_lines = max_lines > 0 ? left : 0;
		options.get_segments = surrounds ? get_segments : NULL;
		options.should_break = manager->delegate.should_break_line ? should_break : NULL;
		options.context = &query;
		options.version = surrounds ? (Uint64)manager->exclusion_version << 32 | bits : 0;
		*lines = text_layout_wrap_with(paragraph->layout, &options, count, &height);
	}
	paragraph->stale = false;
	const int line_count = SDL_max(*count, 1);
	height += paragraph->top + paragraph->bottom;
	if (!paragraph->measured || paragraph->height != height || paragraph->line_count != line_count) {
		if (paragraph->height != height || paragraph->line_count != line_count) note_height(manager, index);
		paragraph->height = height;
		paragraph->line_count = line_count;
		paragraph->measured = true;
	}
	return paragraph->layout;
}

static void measure(TextLayoutManager *manager, int index) {
	const TextLine *lines;
	int count;
	if (!manager->paragraphs[index].measured) text_layout_manager_get_layout(manager, index, &lines, &count);
}

// MARK: ---后台排版---
// 排版需要在主线程询问应用，或者依赖前面的结果时，不能在后台进行。
static bool can_measure_in_background(const TextLayoutManager *manager) {
	return manager->background && !manager->complete && !manager->job && !manager->finished && manager->font && font_manager_find_set(manager->font) &&
		!manager->delegate.should_break_line && manager->container.max_lines <= 0;
}

static const char *store_language(TextLayoutJob *job, const char *language) {
	for (int i = 0; i < job->language_count; i++) {
		if (SDL_strcmp(job->languages[i], language) == 0) return job->languages[i];
	}
	char **languages = SDL_realloc(job->languages, (size_t)(job->language_count + 1) * sizeof *languages), *copy = SDL_strdup(language);
	if (languages) job->languages = languages;
	if (!languages || !copy) {
		SDL_free(copy);
		return NULL;
	}
	return languages[job->language_count++] = copy;
}

typedef struct JobCapacity {
	size_t text;
	int runs;
} JobCapacity;

// 复制第 index 段的内容和样式，之后修改不受影响。
static bool add_job_item(TextLayoutManager *manager, TextLayoutJob *job, JobCapacity *capacity, int index) {
	const Paragraph *paragraph = &manager->paragraphs[index];
	const size_t start = paragraph->start, end = start + paragraph->length;
	const TextSlice slice = text_content_storage_get_slice(manager->storage, start);
	AttributedText *shown = create_shown(manager, start, end);
	const TextLayoutJobItem *previous = job->item_count ? &job->items[job->item_count - 1] : NULL;
	TextLayoutJobItem item = {.index = index, .start = previous ? previous->start + previous->length : 0, .length = paragraph->length, .first_run = previous ? previous->first_run + previous->run_count : 0};
	const size_t origin = shown ? 0 : start - slice.origin;
	const TextStyleRun *runs = shown ? attributed_text_get_runs(shown, &item.run_count) : find_runs(slice.text, origin, end - slice.origin, &item.run_count);
	if (item.start + item.length > capacity->text) {
		const size_t size = SDL_max(item.start + item.length, capacity->text * 2);
		char *text = SDL_realloc(job->text, size);
		if (text) job->text = text, capacity->text = size;
	}
	if (item.first_run + item.run_count > capacity->runs) {
		const int count = SDL_max(item.first_run + item.run_count, capacity->runs * 2);
		TextStyleRun *grown = SDL_realloc(job->runs, (size_t)count * sizeof *grown);
		if (grown) job->runs = grown, capacity->runs = count;
	}
	const bool ok = item.start + item.length <= capacity->text && item.first_run + item.run_count <= capacity->runs;
	if (ok) SDL_memcpy(job->text + item.start, (shown ? attributed_text_get_string(shown) : slice.string) + origin, item.length);
	for (int i = 0; ok && i < item.run_count; i++) {
		TextStyleRun *run = &job->runs[item.first_run + i];
		*run = runs[i];
		run->start = runs[i].start > origin ? runs[i].start - origin : 0;
		run->style.attributes &= ~(Uint32)TEXT_LINK;
		run->style.link = NULL;
		if (run->style.attributes & TEXT_LANGUAGE && run->style.language) run->style.language = store_language(job, run->style.language);
		if (!run->attachment.view || !manager->measure_view) continue;
		const TextAttachmentSize size = manager->measure_view(run->attachment.view);
		run->attachment.width = size.width;
		run->attachment.height = size.height;
	}
	attributed_text_destroy(shown);
	if (!ok) return false;
	const ParagraphStyle style = text_layout_manager_get_paragraph_style(manager, index);
	item.options = create_options(manager, paragraph, &style);
	job->items[job->item_count++] = item;
	return true;
}

// 第 index 段需要时加入 job，返回是否继续。
static bool collect(TextLayoutManager *manager, TextLayoutJob *job, JobCapacity *capacity, int index) {
	const Paragraph *paragraph = &manager->paragraphs[index];
	if (paragraph->measured || paragraph->hidden || is_sequential(manager, paragraph)) return true;
	if (!paragraph->length) measure(manager, index); // 很快，不需要在后台
	else if (!add_job_item(manager, job, capacity, index)) return false;
	return job->item_count < JOB_COUNT && (!job->item_count || job->items[job->item_count - 1].start + job->items[job->item_count - 1].length < JOB_LENGTH);
}

static void use_results(TextLayoutManager *manager, const TextLayoutJob *job) {
	place(manager); // 途中修改过内容时，段落的位置还没有更新
	int first = manager->placed;
	for (int i = 0; i < job->item_count; i++) {
		const TextLayoutJobItem *item = &job->items[i];
		Paragraph *paragraph = item->index >= 0 && item->height > 0 ? &manager->paragraphs[item->index] : NULL;
		if (!paragraph || paragraph->measured) continue;
		const ParagraphStyle style = text_layout_manager_get_paragraph_style(manager, item->index);
		paragraph->top = style.spacing_before;
		paragraph->bottom = style.spacing + get_spacing(manager, &style);
		paragraph->height = item->height + paragraph->top + paragraph->bottom;
		paragraph->line_count = SDL_max(item->line_count, 1);
		paragraph->measured = true;
		first = SDL_min(first, paragraph->place ? item->index - paragraph->place->lead : item->index + 1);
	}
	manager->placed = first;
}

static void begin_background(TextLayoutManager *manager);

static void finish_background(TextLayoutManager *manager) {
	TextLayoutJob *job = manager->finished;
	manager->finished = NULL;
	if (job) use_results(manager, job);
	text_layout_job_destroy(job);
}

static void deliver(TextLayoutJob *job) {
	TextLayoutManager *manager = job->manager;
	if (manager) manager->job = NULL;
	if (!manager || SDL_GetAtomicInt(&job->cancelled)) {
		text_layout_job_destroy(job);
		if (manager && manager->did_layout) manager->did_layout(manager->owner); // 内容改变了，重新开始
		return;
	}
	manager->finished = job;
	if (manager->did_layout) {
		manager->did_layout(manager->owner);
		return;
	}
	finish_background(manager);
	begin_background(manager);
}

// 从看得见的部分往后，再到开头。
static void begin_background(TextLayoutManager *manager) {
	if (!can_measure_in_background(manager)) return;
	TextLayoutJob *job = SDL_calloc(1, sizeof *job);
	JobCapacity capacity = {0};
	if (!job) return;
	job->items = SDL_malloc(JOB_COUNT * sizeof *job->items);
	job->manager = manager;
	job->font = font_manager_find_set(manager->font)->spec;
	const int from = find_paragraph(manager, manager->viewport.start + manager->viewport.length);
	place(manager); // 确定每一格的宽度
	bool continues = job->items != NULL;
	for (int i = from; continues && i < manager->count; i++) continues = collect(manager, job, &capacity, i);
	for (int i = 0; continues && i < from; i++) continues = collect(manager, job, &capacity, i);
	manager->complete = continues && !job->item_count;
	if (job->item_count) {
		manager->job = job;
		if (text_layout_worker_submit(job, deliver)) return;
		manager->job = NULL;
	}
	text_layout_job_destroy(job);
	if (manager->complete && manager->delegate.layout_did_complete) manager->delegate.layout_did_complete(manager);
}

void text_layout_manager_set_background_layout(TextLayoutManager *manager, bool enabled) {
	manager->background = enabled;
	begin_background(manager);
}

bool text_layout_manager_get_background_layout(const TextLayoutManager *manager) {
	return manager->background;
}

bool text_layout_manager_is_complete(const TextLayoutManager *manager) {
	for (int i = 0; i < manager->count; i++) {
		if (!manager->paragraphs[i].measured && !manager->paragraphs[i].hidden) return false;
	}
	return true;
}

void text_layout_manager_finish_background_layout(TextLayoutManager *manager) {
	do {
		if (manager->job) text_layout_worker_wait(manager->job);
		finish_background(manager);
		begin_background(manager);
	} while (manager->job);
}

// 最后一段下面的边距不算在内。
static float get_total_height(TextLayoutManager *manager) {
	place(manager);
	const int last = skip_hidden(manager, manager->count - 1, true);
	if (last < 0) return 0;
	const Paragraph *paragraph = &manager->paragraphs[last];
	return (float)(manager->height - (double)(paragraph->place ? 0 : paragraph->measured ? paragraph->bottom : manager->line_spacing));
}

SDL_FPoint text_layout_manager_get_usage_size(TextLayoutManager *manager) {
	const float height = get_total_height(manager), padding = manager->container.line_fragment_padding * 2;
	if (manager->container.width > 0) return (SDL_FPoint){manager->container.width, height};
	float width = 0;
	for (int i = 0; i < manager->count; i++) { // 不换行时取最长的一行，没有排版过的按长度估计
		const Paragraph *paragraph = &manager->paragraphs[i];
		if (paragraph->hidden) continue;
		const CellPlace *cell = get_level(paragraph, 1);
		if (cell) width = SDL_max(width, cell->rect.x + cell->rect.w);
		else width = SDL_max(width, paragraph->layout ? text_layout_get_natural_width(paragraph->layout) : (float)paragraph->length * TTF_GetFontSize(manager->font) * 0.5f);
	}
	return (SDL_FPoint){width + padding, height};
}

void text_layout_manager_ensure_layout(TextLayoutManager *manager, StringRange range) {
	const size_t length = get_length(manager), start = SDL_min(range.start, length), end = start + SDL_min(range.length, length - start);
	for (int i = find_paragraph(manager, start); i < manager->count; i++) {
		place_until(manager, i + 1);
		if (manager->paragraphs[i].start > end) break;
		measure(manager, i);
	}
}

void text_layout_manager_ensure_layout_for_bounds(TextLayoutManager *manager, SDL_FRect bounds) {
	for (int i = get_group_start(manager, find_paragraph_at(manager, (double)bounds.y)); i < manager->count; i++) {
		place_until(manager, i + 1);
		if (manager->paragraphs[i].y >= (double)(bounds.y + bounds.h)) break;
		measure(manager, i);
	}
}

void text_layout_manager_ensure_short_layout(TextLayoutManager *manager) {
	if (get_length(manager) <= SHORT_LENGTH) text_layout_manager_ensure_layout(manager, STRING_RANGE_ALL);
}

void text_layout_manager_invalidate_layout(TextLayoutManager *manager, StringRange range) {
	const size_t length = get_length(manager), start = SDL_min(range.start, length), end = start + SDL_min(range.length, length - start);
	invalidate(manager, find_paragraph(manager, start), find_paragraph(manager, end), true);
}

static SDL_FRect get_cell_frame(const TextLayoutManager *manager, const Paragraph *paragraph, const CellPlace *place) {
	if (!place) return (SDL_FRect){0};
	return (SDL_FRect){manager->container.line_fragment_padding + place->rect.x, (float)paragraph->y + place->rect.y, place->rect.w, place->rect.h};
}

static TextLayoutFragment get_fragment(const TextLayoutManager *manager, int index) {
	const Paragraph *paragraph = &manager->paragraphs[index];
	const ParagraphStyle style = text_layout_manager_get_paragraph_style(manager, index);
	const CellPlace *place = paragraph->place;
	const float padding = manager->container.line_fragment_padding;
	return (TextLayoutFragment){
		.index = index, .range = {paragraph->start, paragraph->length},
		.state = paragraph->hidden ? TEXT_FRAGMENT_NONE : !paragraph->measured ? TEXT_FRAGMENT_ESTIMATED
			: paragraph->layout || !paragraph->length ? TEXT_FRAGMENT_AVAILABLE : TEXT_FRAGMENT_CALCULATED,
		.frame = {place ? padding + place->x : 0, (float)paragraph->y + get_offset(paragraph), place ? place->width : manager->container.width, paragraph->height},
		.cell = place ? place->cell : NULL, .cell_frame = get_cell_frame(manager, paragraph, place), .outer_cell_frame = get_cell_frame(manager, paragraph, get_level(paragraph, 1)),
		.top_margin = paragraph->top, .bottom_margin = paragraph->bottom, .leading_padding = get_list_indent(&style)
	};
}

bool text_layout_manager_layout_viewport(TextLayoutManager *manager, double top, double bottom, double *shift) {
	CallbackContext *context = callback_context_retain(manager->context);
	if (manager->delegate.viewport_will_layout) manager->delegate.viewport_will_layout(manager);
	*shift = 0;
	int first = get_group_start(manager, find_paragraph_at(manager, top));
	const double before = manager->height;
	int known = first; // 已经排版过的第一段，它在屏幕上不移动
	while (known < manager->count && !manager->paragraphs[known].measured && manager->paragraphs[known].y < bottom) known++;
	const bool anchors = known < manager->count && manager->paragraphs[known].y < bottom;
	const double y = anchors ? manager->paragraphs[known].y : 0;
	if (manager->finished) { // 上面的高度改变时，看得见的文字不动
		finish_background(manager);
		place(manager);
		const double moved = anchors ? manager->paragraphs[known].y - y : 0;
		top += moved;
		bottom += moved;
		first = get_group_start(manager, find_paragraph_at(manager, top));
	}
	int last = first;
	for (int i = first; i < manager->count; i++) {
		place_until(manager, i + 1);
		if (manager->paragraphs[i].y >= bottom) break;
		measure(manager, i);
		last = i;
	}
	place(manager);
	if (anchors) *shift = manager->paragraphs[known].y - y;
	const size_t start = manager->paragraphs[first].start;
	manager->viewport = (StringRange){start, manager->paragraphs[last].start + manager->paragraphs[last].length - start};
	for (int i = first; manager->delegate.viewport_configure_fragment && i <= last; i++) {
		const TextLayoutFragment fragment = get_fragment(manager, i);
		if (fragment.state) manager->delegate.viewport_configure_fragment(manager, &fragment);
	}
	for (int i = 0; manager->laid_out > KEPT_LENGTH && i < manager->count; i++) { // 排版过的文字太多时，释放离得较远的
		if (i < first - 50 || i > last + 50) release_layout(manager, &manager->paragraphs[i]);
	}
	begin_background(manager);
	if (manager->delegate.viewport_did_layout) manager->delegate.viewport_did_layout(manager);
	callback_context_release(context);
	return manager->height != before || *shift != 0;
}

StringRange text_layout_manager_get_viewport_range(const TextLayoutManager *manager) {
	return manager->viewport;
}

float text_layout_manager_relocate_viewport(TextLayoutManager *manager, size_t offset) {
	return text_layout_manager_get_line_for(manager, offset, false).y;
}

// MARK: ---段落和行---
int text_layout_manager_get_fragment_count(const TextLayoutManager *manager) {
	return manager->count;
}

TextLayoutFragment text_layout_manager_get_fragment(TextLayoutManager *manager, int index) {
	place(manager);
	return get_fragment(manager, SDL_clamp(index, 0, manager->count - 1));
}

TextLayoutFragment text_layout_manager_get_fragment_for(TextLayoutManager *manager, size_t offset) {
	return get_fragment(manager, find_paragraph(manager, offset));
}

TextLayoutFragment text_layout_manager_get_fragment_at(TextLayoutManager *manager, float y) {
	return get_fragment(manager, get_group_start(manager, find_paragraph_at(manager, (double)y)));
}

bool text_layout_manager_has_tables(const TextLayoutManager *manager) {
	return manager->cell_count > 0;
}

bool text_layout_manager_is_row_start(const TextLayoutManager *manager, int index) {
	const CellPlace *place = manager->paragraphs[index].place;
	return !place || !place->lead;
}

bool text_layout_manager_get_column_edges(TextLayoutManager *manager, int index, const TextTable *table, float *edges) {
	place_until(manager, index + 1);
	const CellPlace *place = manager->paragraphs[index].place;
	while (place && place->cell->table != table) place = place->outer;
	if (!place) return false;
	const CellPlace *outer = place->outer;
	const TextTableCell *cell = outer ? outer->cell : NULL;
	get_column_edges(table, cell ? SDL_max(outer->rect.w - SDL_max(cell->style.padding, 0) - get_border(cell) - get_trailing_inset(cell), 1) : get_table_width(manager, table), edges);
	const float left = manager->container.line_fragment_padding + place->rect.x - edges[place->cell->column];
	for (int i = text_table_get_column_count(table); i >= 0; i--) edges[i] += left;
	return true;
}

int text_layout_manager_get_cells(const TextLayoutManager *manager, int index, TextCellBox *boxes) {
	const Paragraph *paragraph = &manager->paragraphs[index];
	const int depth = paragraph->place ? paragraph->place->depth : 0;
	for (const CellPlace *place = paragraph->place; place; place = place->outer) {
		boxes[place->depth - 1] = (TextCellBox){place->cell, get_cell_frame(manager, paragraph, place), place->first, place->draws_right, place->draws_bottom};
	}
	return depth;
}

void text_layout_manager_enumerate_fragments(TextLayoutManager *manager, size_t offset, Uint32 options,
	bool (SDLCALL *body)(void *context, const TextLayoutFragment *fragment), void *context) {
	const bool reverse = options & TEXT_ENUMERATION_REVERSE;
	for (int i = find_paragraph(manager, offset); i >= 0 && i < manager->count; i += reverse ? -1 : 1) {
		if (options & TEXT_ENUMERATION_ENSURES_LAYOUT) measure(manager, i);
		place_until(manager, i + 1);
		const TextLayoutFragment fragment = get_fragment(manager, i);
		if (fragment.state && !body(context, &fragment)) return;
	}
}

int text_layout_manager_get_line_count(TextLayoutManager *manager, int fragment) {
	const TextLine *lines;
	int count;
	text_layout_manager_get_layout(manager, fragment, &lines, &count);
	return manager->paragraphs[fragment].line_count;
}

TextLineFragment text_layout_manager_get_line(TextLayoutManager *manager, int index, int line_index) {
	const TextLine *lines;
	int count;
	text_layout_manager_get_layout(manager, index, &lines, &count);
	place(manager);
	const Paragraph *paragraph = &manager->paragraphs[index];
	const ParagraphStyle style = text_layout_manager_get_paragraph_style(manager, index);
	const float padding = manager->container.line_fragment_padding + (paragraph->place ? paragraph->place->x : 0), width = get_paragraph_width(manager, paragraph);
	TextLineFragment result = {
		.fragment = index, .start = paragraph->start, .end = paragraph->start + paragraph->length,
		.y = (float)paragraph->y + get_offset(paragraph) + paragraph->top, .height = paragraph->height - paragraph->top - paragraph->bottom
	};
	TextLine empty = {.indent = get_list_indent(&style) + style.first_line_indent, .tail_indent = style.tail_indent, .alignment = style.alignment};
	const TextLine *line = &empty;
	if (count) {
		result.index = SDL_clamp(line_index, 0, count - 1);
		line = &lines[result.index];
		result.wraps = result.index + 1 < count;
		result.start = paragraph->start + line->start_index;
		result.end = result.start + line->length;
		result.y += line->y;
		result.height = line->height;
		result.width = line->width;
		result.right_to_left = line->right_to_left;
		result.ascent = line->ascent;
	} else {
		const TextStyle own = text_content_storage_get_style(manager->storage, paragraph->start, NULL);
		if (manager->font) text_layout_get_empty_height(manager->font, &own, &style, &result.ascent);
	}
	const float space = SDL_max(0, width - line->indent - line->tail_indent - line->width);
	result.left = padding + line->indent;
	result.right = padding + width - line->tail_indent;
	result.x = result.left + (manager->container.width > 0 || paragraph->place ? space * text_line_get_alignment(line, manager->alignment) : 0);
	return result;
}

TextLineFragment text_layout_manager_get_line_for(TextLayoutManager *manager, size_t offset, bool upstream) {
	const TextLine *lines;
	int count;
	const int index = find_paragraph(manager, offset);
	const TextLayout *layout = text_layout_manager_get_layout(manager, index, &lines, &count);
	return text_layout_manager_get_line(manager, index, layout ? text_layout_get_line_index(layout, offset - manager->paragraphs[index].start, upstream) : 0);
}

static float get_distance(float value, float start, float length) {
	return value < start ? start - value : SDL_max(value - start - length, 0);
}

// 一组表格中离 point 最近的一段。先找到所在的格子，再找其中的一段，遇到里面的表格时继续往里找。
static int find_paragraph_in_group(const TextLayoutManager *manager, int last, SDL_FPoint point) {
	const Paragraph *paragraphs = manager->paragraphs;
	const float x = point.x - manager->container.line_fragment_padding, y = (float)((double)point.y - paragraphs[last].y);
	int first = get_group_start(manager, last), end = last + 1;
	for (int depth = 1;; depth++) {
		const TextTableCell *cell = NULL;
		float distance = FLT_MAX;
		for (int i = first; i < end; i++) {
			const CellPlace *place = get_level(&paragraphs[i], depth);
			const float away = get_distance(x, place->rect.x, place->rect.w) + get_distance(y, place->rect.y, place->rect.h);
			if (paragraphs[i].hidden || away >= distance) continue;
			cell = place->cell;
			distance = away;
		}
		int best = last;
		distance = FLT_MAX;
		for (int i = first; i < end; i++) {
			if (paragraphs[i].hidden || get_level(&paragraphs[i], depth)->cell != cell) continue;
			const CellPlace *inner = get_level(&paragraphs[i], depth + 1);
			const float away = inner ? get_distance(y, inner->rect.y, inner->rect.h) : get_distance(y, paragraphs[i].place->offset, paragraphs[i].height);
			if (away >= distance) continue;
			best = i;
			distance = away;
		}
		const TextTable *table = get_table(&paragraphs[best], depth + 1);
		if (!table) return best;
		const int lower = first, upper = end;
		for (first = best; first > lower && get_table(&paragraphs[first - 1], depth + 1) == table;) first--;
		for (end = best + 1; end < upper && get_table(&paragraphs[end], depth + 1) == table;) end++;
	}
}

TextLineFragment text_layout_manager_get_line_at(TextLayoutManager *manager, SDL_FPoint point) {
	const TextLine *lines;
	int count, index = 0, paragraph = find_paragraph_at(manager, (double)point.y);
	for (int i = get_group_start(manager, paragraph); manager->paragraphs[paragraph].place && i <= paragraph; i++) measure(manager, i); // 一组的高度准确之后才能确定
	place(manager);
	if (manager->paragraphs[paragraph].place) paragraph = find_paragraph_in_group(manager, paragraph, point);
	text_layout_manager_get_layout(manager, paragraph, &lines, &count);
	place(manager);
	const float inside = (float)((double)point.y - manager->paragraphs[paragraph].y) - get_offset(&manager->paragraphs[paragraph]) - manager->paragraphs[paragraph].top;
	while (index + 1 < count && (lines[index + 1].y <= inside || lines[index + 1].y == lines[index].y)) index++;
	// 同一排有几段时，取离得最近的。
	int best = index;
	float distance = FLT_MAX;
	for (int i = index; i >= 0 && count && lines[i].y == lines[index].y; i--) {
		const TextLineFragment line = text_layout_manager_get_line(manager, paragraph, i);
		const float away = point.x < line.left ? line.left - point.x : point.x > line.right ? point.x - line.right : 0;
		if (away < distance) best = i, distance = away;
	}
	return text_layout_manager_get_line(manager, paragraph, best);
}

bool text_layout_manager_get_adjacent_line(TextLayoutManager *manager, const TextLineFragment *line, bool backward, TextLineFragment *result) {
	if (backward ? line->index > 0 : line->wraps) {
		*result = text_layout_manager_get_line(manager, line->fragment, line->index + (backward ? -1 : 1));
		return true;
	}
	const int index = skip_hidden(manager, line->fragment + (backward ? -1 : 1), backward);
	if (index < 0) return false;
	*result = text_layout_manager_get_line(manager, index, backward ? SDL_MAX_SINT32 : 0);
	return true;
}

bool text_layout_manager_get_vertical_line(TextLayoutManager *manager, const TextLineFragment *line, float x, bool backward, TextLineFragment *result) {
	TextLineFragment next = *line;
	const CellPlace *own = manager->paragraphs[line->fragment].place, *other;
	do { // 文字环绕时，同一排的几段算作一行
		if (!text_layout_manager_get_adjacent_line(manager, &next, backward, &next)) return false;
		other = manager->paragraphs[next.fragment].place;
		if ((own ? own->cell : NULL) != (other ? other->cell : NULL)) break;
	} while (next.y == line->y);
	const TextTableCell *cell = own ? own->cell : NULL, *next_cell = other ? other->cell : NULL;
	if (cell && cell == next_cell) {
		*result = next;
		return true;
	}
	if (!cell && !next_cell) {
		const TextLineFragment nearest = text_layout_manager_get_line_at(manager, (SDL_FPoint){x, next.y + 0.5f});
		*result = nearest.y == next.y ? nearest : next;
		return true;
	}
	// 从外面进入表格时，到最近的一行格子。
	if (!cell || text_table_cell_contains(cell, next_cell)) {
		const SDL_FRect rect = get_level(&manager->paragraphs[next.fragment], own ? own->depth + 1 : 1)->rect;
		const float top = (float)manager->paragraphs[next.fragment].y + rect.y;
		*result = text_layout_manager_get_line_at(manager, (SDL_FPoint){x, backward ? top + rect.h - 1 : top + 1});
		return true;
	}
	// 离开这一格时，到它上面或下面的一格，没有时到表格外面。
	for (; own; own = own->outer) {
		const float top = (float)manager->paragraphs[line->fragment].y + own->rect.y, target = backward ? top - 1 : top + own->rect.h + 1;
		if (target < 0 || target >= get_total_height(manager)) return false;
		*result = text_layout_manager_get_line_at(manager, (SDL_FPoint){x, target});
		const CellPlace *reached = manager->paragraphs[result->fragment].place;
		if (!text_table_cell_contains(own->cell, reached ? reached->cell : NULL)) return true;
	}
	return false;
}

// MARK: ---位置---
static TextLayout *get_line_layout(TextLayoutManager *manager, const TextLineFragment *line) {
	const TextLine *lines;
	int count;
	return text_layout_manager_get_layout(manager, line->fragment, &lines, &count);
}

// 行尾的空白可能超出右边，光标停在边缘。
float text_layout_manager_get_x(TextLayoutManager *manager, const TextLineFragment *line, size_t offset) {
	TextLayout *layout = get_line_layout(manager, line);
	if (!layout) return line->x;
	const float x = line->x + text_layout_get_line_x(layout, line->index, offset - manager->paragraphs[line->fragment].start);
	return SDL_clamp(x, line->left, SDL_max(line->left, line->right));
}

size_t text_layout_manager_get_offset(TextLayoutManager *manager, const TextLineFragment *line, float x) {
	TextLayout *layout = get_line_layout(manager, line);
	return layout ? manager->paragraphs[line->fragment].start + text_layout_get_line_offset(layout, line->index, x - line->x) : line->start;
}

int text_layout_manager_get_spans(TextLayoutManager *manager, const TextLineFragment *line, size_t start, size_t end, TextSpan *spans, int max) {
	TextLayout *layout = get_line_layout(manager, line);
	start = SDL_max(start, line->start);
	end = SDL_min(end, line->end);
	if (!layout || start >= end) return 0;
	const size_t origin = manager->paragraphs[line->fragment].start;
	const int count = text_layout_get_line_spans(layout, line->index, start - origin, end - origin, spans, max);
	for (int i = 0; i < count; i++) {
		spans[i].left = SDL_clamp(spans[i].left + line->x, line->left, SDL_max(line->left, line->right));
		spans[i].right = SDL_clamp(spans[i].right + line->x, line->left, SDL_max(line->left, line->right));
	}
	return count;
}

enum { SPAN_COUNT = 32 };

void text_layout_manager_enumerate_segments(TextLayoutManager *manager, StringRange range, TextSegmentType type,
	bool (SDLCALL *body)(void *context, StringRange range, SDL_FRect rect, float baseline), void *context) {
	const size_t end = range.start + range.length;
	TextLineFragment line = text_layout_manager_get_line_for(manager, range.start, false);
	if (!range.length) {
		body(context, range, (SDL_FRect){text_layout_manager_get_x(manager, &line, range.start), line.y, 0, line.height}, line.y + line.ascent);
		return;
	}
	do {
		const size_t from = SDL_max(range.start, line.start), to = SDL_min(end, line.end);
		const float baseline = line.y + line.ascent;
		if (type == TEXT_SEGMENT_SELECTION && end > line.end) {
			// 后面还有内容时一直到边缘，从右向左时为左边缘。
			const bool whole = range.start <= line.start;
			const float first = whole ? line.left : text_layout_manager_get_x(manager, &line, range.start);
			const float left = line.right_to_left ? line.left : first, right = line.right_to_left && !whole ? first : line.right;
			const float bottom = line.wraps ? line.y + line.height : (float)manager->paragraphs[line.fragment].y + get_offset(&manager->paragraphs[line.fragment]) + manager->paragraphs[line.fragment].height;
			if (!body(context, (StringRange){from, line.end - SDL_min(from, line.end)}, (SDL_FRect){left, line.y, SDL_max(right - left, 0), bottom - line.y}, baseline)) return;
			continue;
		}
		TextSpan spans[SPAN_COUNT];
		const int count = text_layout_manager_get_spans(manager, &line, from, to, spans, SPAN_COUNT);
		const float descent = manager->font ? (float)-TTF_GetFontDescent(manager->font) : 0, top = type == TEXT_SEGMENT_HIGHLIGHT && manager->font ? baseline - (float)TTF_GetFontAscent(manager->font) : line.y;
		const float bottom = type == TEXT_SEGMENT_HIGHLIGHT ? baseline + descent : line.y + line.height;
		for (int i = 0; i < count; i++) {
			if (!body(context, (StringRange){from, to - from}, (SDL_FRect){spans[i].left, top, spans[i].right - spans[i].left, bottom - top}, baseline)) return;
		}
	} while (text_layout_manager_get_adjacent_line(manager, &line, false, &line) && line.start < end);
}

bool text_layout_manager_get_attachment_rect(TextLayoutManager *manager, size_t offset, SDL_FRect *rect) {
	if (!text_content_storage_get_attachment(manager->storage, offset)) return false;
	const TextLineFragment line = text_layout_manager_get_line_for(manager, offset, false);
	TextLayout *layout = get_line_layout(manager, &line);
	const TextLine *lines;
	int count, run_count;
	text_layout_manager_get_layout(manager, line.fragment, &lines, &count);
	const TextRun *runs = layout && count ? text_layout_get_runs(layout, &lines[line.index], &run_count) : NULL;
	const size_t inside = offset - manager->paragraphs[line.fragment].start;
	const TextLine *shown = count ? &lines[line.index] : NULL;
	const TextExpansion expansion = shown ? text_line_get_expansion(shown, shown->width - shown->natural_width, shown->gap_size) : (TextExpansion){0};
	float x = line.x;
	for (int i = 0; runs && i < run_count; x += (float)runs[i].width + text_expansion_get_distance(expansion, runs[i].gaps), i++) {
		const TextRunStyle *style = runs[i].style;
		if (!runs[i].is_attachment || style->run.start != inside) continue;
		*rect = (SDL_FRect){x, line.y + line.ascent - style->raise - style->ascent, style->width, style->height};
		return true;
	}
	return false;
}

size_t text_layout_manager_step(TextLayoutManager *manager, size_t offset, bool backward) {
	const TextLine *lines;
	int count;
	const int index = find_paragraph(manager, offset);
	const Paragraph *paragraph = &manager->paragraphs[index];
	const size_t inside = offset - paragraph->start;
	if (backward ? !inside : inside >= paragraph->length) {
		const int next = skip_hidden(manager, index + (backward ? -1 : 1), backward);
		if (next < 0) return offset;
		return manager->paragraphs[next].start + (backward ? manager->paragraphs[next].length : 0);
	}
	const TextLayout *layout = text_layout_manager_get_layout(manager, index, &lines, &count);
	return layout ? manager->paragraphs[index].start + text_layout_step(layout, inside, backward) : offset;
}

bool text_layout_manager_is_right_to_left(TextLayoutManager *manager, size_t offset) {
	const TextLine *lines;
	int count;
	const int index = find_paragraph(manager, offset);
	const TextLayout *layout = text_layout_manager_get_layout(manager, index, &lines, &count);
	return layout && text_layout_is_right_to_left(layout, offset - manager->paragraphs[index].start);
}

int text_layout_manager_get_list_number(const TextLayoutManager *manager, int index) {
	const ParagraphStyle style = text_layout_manager_get_paragraph_style(manager, index);
	int number = 1;
	for (int i = index - 1; i >= 0; i--) { // 越过更深的几级，到上一级或者其他列表为止
		const ParagraphStyle previous = text_layout_manager_get_paragraph_style(manager, i);
		if (!previous.list_marker || previous.list_level < style.list_level) break;
		if (previous.list_level > style.list_level) continue;
		if (previous.list_marker != style.list_marker || previous.list_start != style.list_start) break;
		number++;
	}
	return number + SDL_max(style.list_start - 1, 0);
}

// MARK: ---渲染属性---
static bool prepare_rendering(TextLayoutManager *manager) {
	if (!manager->rendering) manager->rendering = text_content_storage_has_source(manager->storage) ? create_blank(get_length(manager)) : attributed_text_create(text_content_storage_get_string(manager->storage));
	return manager->rendering != NULL;
}

bool text_layout_manager_set_rendering(TextLayoutManager *manager, StringRange range, TextStyle style) {
	return prepare_rendering(manager) && attributed_text_set_style(manager->rendering, range, style);
}

bool text_layout_manager_add_rendering(TextLayoutManager *manager, StringRange range, TextStyle style) {
	return prepare_rendering(manager) && attributed_text_add(manager->rendering, range, style);
}

bool text_layout_manager_remove_rendering(TextLayoutManager *manager, StringRange range, Uint32 attributes) {
	return !manager->rendering || attributed_text_remove_attributes(manager->rendering, range, attributes);
}

void text_layout_manager_invalidate_rendering(TextLayoutManager *manager, StringRange range) {
	const size_t length = get_length(manager), start = SDL_min(range.start, length), end = start + SDL_min(range.length, length - start);
	if (manager->rendering) attributed_text_set_style(manager->rendering, range, (TextStyle){0});
	for (int i = find_paragraph(manager, start); i < manager->count && manager->paragraphs[i].start <= end; i++) manager->paragraphs[i].validated = false;
}

TextStyle text_layout_manager_get_rendering(const TextLayoutManager *manager, size_t offset, StringRange *effective) {
	if (manager->rendering) return attributed_text_get_style(manager->rendering, offset, effective);
	if (effective) *effective = (StringRange){0, get_length(manager)};
	return (TextStyle){0};
}

bool text_layout_manager_has_rendering(const TextLayoutManager *manager) {
	return manager->rendering != NULL;
}

void text_layout_manager_validate_rendering(TextLayoutManager *manager, int index) {
	Paragraph *paragraph = &manager->paragraphs[index];
	if (paragraph->validated || !manager->delegate.validate_rendering) return;
	paragraph->validated = true;
	const TextLayoutFragment fragment = get_fragment(manager, index);
	manager->delegate.validate_rendering(manager, &fragment);
}

// MARK: ---属性---
TextContentStorage *text_layout_manager_get_storage(const TextLayoutManager *manager) {
	return manager->storage;
}

void text_layout_manager_set_storage(TextLayoutManager *manager, TextContentStorage *storage) {
	const size_t before = get_length(manager);
	if (storage == manager->storage || !text_content_storage_add_layout_manager(storage, manager)) return;
	text_content_storage_retain(storage);
	text_content_storage_remove_layout_manager(manager->storage, manager);
	text_content_storage_release(manager->storage);
	manager->storage = storage;
	text_layout_manager_process_edit(manager, (StringRange){0, before}, (StringRange){0, text_content_storage_get_length(storage)});
}

TextContainer text_layout_manager_get_container(const TextLayoutManager *manager) {
	return manager->container;
}

static bool equals_container(const TextContainer *a, const TextContainer *b) {
	return a->width == b->width && a->line_fragment_padding == b->line_fragment_padding && a->max_lines == b->max_lines && a->line_break_mode == b->line_break_mode &&
		a->exclusion_count == b->exclusion_count && (a->exclusion_rects == b->exclusion_rects ||
		SDL_memcmp(a->exclusion_rects, b->exclusion_rects, (size_t)a->exclusion_count * sizeof *a->exclusion_rects) == 0);
}

bool text_layout_manager_set_container(TextLayoutManager *manager, TextContainer container) {
	if (equals_container(&manager->container, &container)) return true;
	if (container.exclusion_rects != manager->exclusions || container.exclusion_count != manager->container.exclusion_count) {
		const size_t size = (size_t)container.exclusion_count * sizeof *container.exclusion_rects;
		SDL_FRect *rects = size ? SDL_malloc(size) : NULL;
		if (size && !rects) return false;
		if (size) SDL_memcpy(rects, container.exclusion_rects, size);
		SDL_free(manager->exclusions);
		manager->exclusions = rects;
		manager->exclusion_version++;
		manager->exclusion_bottom = 0;
		for (int i = 0; i < container.exclusion_count; i++) manager->exclusion_bottom = SDL_max(manager->exclusion_bottom, rects[i].y + rects[i].h);
	}
	manager->container = container;
	manager->container.exclusion_rects = manager->exclusions;
	invalidate(manager, 0, manager->count - 1, false);
	return true;
}

void text_layout_manager_set_font(TextLayoutManager *manager, TTF_Font *font) {
	if (manager->font == font) return;
	manager->font = font;
	invalidate(manager, 0, manager->count - 1, true);
}

TTF_Font *text_layout_manager_get_font(const TextLayoutManager *manager) {
	return manager->font;
}

void text_layout_manager_set_line_spacing(TextLayoutManager *manager, float line_spacing) {
	if (manager->line_spacing == line_spacing) return;
	manager->line_spacing = line_spacing;
	invalidate(manager, 0, manager->count - 1, false);
}

float text_layout_manager_get_line_spacing(const TextLayoutManager *manager) {
	return manager->line_spacing;
}

void text_layout_manager_set_hyphenation_factor(TextLayoutManager *manager, float factor) {
	if (manager->hyphenation_factor == factor) return;
	manager->hyphenation_factor = factor;
	invalidate(manager, 0, manager->count - 1, false);
}

float text_layout_manager_get_hyphenation_factor(const TextLayoutManager *manager) {
	return manager->hyphenation_factor;
}

void text_layout_manager_set_alignment(TextLayoutManager *manager, float alignment) {
	manager->alignment = alignment;
}

float text_layout_manager_get_alignment(const TextLayoutManager *manager) {
	return manager->alignment;
}

void text_layout_manager_set_attachment_measurer(TextLayoutManager *manager, TextAttachmentSize (*measure_view)(const View *view)) {
	manager->measure_view = measure_view;
	invalidate(manager, 0, manager->count - 1, true);
}

void text_layout_manager_set_delegate(TextLayoutManager *manager, const TextLayoutManagerDelegate *delegate) {
	manager->delegate = delegate ? *delegate : (TextLayoutManagerDelegate){0};
	invalidate(manager, 0, manager->count - 1, true);
	text_layout_manager_invalidate_rendering(manager, STRING_RANGE_ALL);
}

const TextLayoutManagerDelegate *text_layout_manager_get_delegate(const TextLayoutManager *manager) {
	return &manager->delegate;
}

void text_layout_manager_set_context(TextLayoutManager *manager, void *context, void (SDLCALL *destroy_context)(void *context)) {
	callback_context_replace(&manager->context, context, destroy_context);
}

void *text_layout_manager_get_context(const TextLayoutManager *manager) {
	return manager ? callback_context_get_value(manager->context) : NULL;
}

// MARK: ---LifeCycle---
TextLayoutManager *text_layout_manager_create(TextContentStorage *storage, TTF_Font *font) {
	TextLayoutManager *manager = SDL_calloc(1, sizeof *manager);
	if (!manager || !reserve(manager, 1) || !text_content_storage_add_layout_manager(storage, manager)) {
		if (manager) SDL_free(manager->paragraphs);
		SDL_free(manager);
		return NULL;
	}
	manager->references = 1;
	manager->storage = text_content_storage_retain(storage);
	manager->font = font;
	manager->paragraphs[0] = (Paragraph){.stale = true};
	manager->count = 1;
	text_layout_manager_process_edit(manager, (StringRange){0}, (StringRange){0, text_content_storage_get_length(storage)});
	return manager;
}

TextLayoutManager *text_layout_manager_retain(TextLayoutManager *manager) {
	if (manager) manager->references++;
	return manager;
}

void text_layout_manager_release(TextLayoutManager *manager) {
	if (!manager || --manager->references > 0) return;
	text_content_storage_remove_layout_manager(manager->storage, manager);
	if (manager->job) { // 完成之后由 deliver 释放
		manager->job->manager = NULL;
		SDL_SetAtomicInt(&manager->job->cancelled, 1);
	}
	text_layout_job_destroy(manager->finished);
	for (int i = 0; i < manager->count; i++) {
		release_layout(manager, &manager->paragraphs[i]);
		free_place(manager->paragraphs[i].place);
	}
	text_content_storage_release(manager->storage);
	callback_context_replace(&manager->context, NULL, NULL);
	attributed_text_destroy(manager->rendering);
	SDL_free(manager->exclusions);
	SDL_free(manager->paragraphs);
	SDL_free(manager);
}

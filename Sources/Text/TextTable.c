#include "TextTable.h"

typedef struct TextTableColumn {
	float width; // 0 表示没有设置
	bool is_fraction;
} TextTableColumn;

struct TextTable {
	TextTableColumn columns[TEXT_TABLE_COLUMN_LIMIT];
	int column_count;
	bool collapses_borders;
	const TextTableCell *container;
	int references;
};

// MARK: ---表格---
TextTable *text_table_create(int column_count) {
	TextTable *table = SDL_calloc(1, sizeof *table);
	if (!table) return NULL;
	table->column_count = SDL_clamp(column_count, 1, TEXT_TABLE_COLUMN_LIMIT);
	table->collapses_borders = true;
	table->references = 1;
	return table;
}

TextTable *text_table_retain(TextTable *table) {
	if (table) table->references++;
	return table;
}

void text_table_release(TextTable *table) {
	if (!table || --table->references > 0) return;
	text_table_cell_release(table->container);
	SDL_free(table);
}

bool text_table_set_container(TextTable *table, const TextTableCell *container) {
	if (text_table_cell_get_depth(container) >= TEXT_TABLE_DEPTH_LIMIT) return SDL_SetError("Tables are nested too deeply");
	text_table_cell_retain(container);
	text_table_cell_release(table->container);
	table->container = container;
	return true;
}

TextTable *text_table_create_copy(const TextTable *table, const TextTableCell *container) {
	TextTable *copy = text_table_create(table->column_count);
	if (!copy) return NULL;
	SDL_memcpy(copy->columns, table->columns, sizeof copy->columns);
	copy->collapses_borders = table->collapses_borders;
	if (text_table_set_container(copy, container)) return copy;
	text_table_release(copy);
	return NULL;
}

const TextTableCell *text_table_get_container(const TextTable *table) {
	return table->container;
}

int text_table_cell_get_depth(const TextTableCell *cell) {
	int depth = 0;
	for (; cell; cell = cell->table->container) depth++;
	return depth;
}

const TextTableCell *text_table_cell_get_ancestor(const TextTableCell *cell, const TextTable *table) {
	while (cell && cell->table != table) cell = cell->table->container;
	return cell;
}

bool text_table_cell_contains(const TextTableCell *cell, const TextTableCell *other) {
	return cell && text_table_cell_get_ancestor(other, cell->table) == cell;
}

int text_table_get_column_count(const TextTable *table) {
	return table->column_count;
}

void text_table_set_column_width(TextTable *table, int column, float width, bool is_fraction) {
	if (column >= 0 && column < table->column_count) table->columns[column] = (TextTableColumn){SDL_max(width, 0), is_fraction};
}

float text_table_get_column_width(const TextTable *table, int column, bool *is_fraction) {
	const TextTableColumn found = column >= 0 && column < table->column_count ? table->columns[column] : (TextTableColumn){0};
	if (is_fraction) *is_fraction = found.is_fraction;
	return found.width;
}

void text_table_set_collapses_borders(TextTable *table, bool collapses) {
	table->collapses_borders = collapses;
}

bool text_table_collapses_borders(const TextTable *table) {
	return table->collapses_borders;
}

// MARK: ---格子---
TextTableCellStyle text_table_default_style(void) {
	return (TextTableCellStyle){.border_color = {142, 142, 147, 255}, .border_width = 1, .padding = 4};
}

TextTableCell *text_table_cell_create(TextTable *table, int row, int column, int row_span, int column_span, TextTableCellStyle style) {
	TextTableCell *cell = SDL_calloc(1, sizeof *cell);
	if (!cell) return NULL;
	cell->table = text_table_retain(table);
	cell->row = SDL_max(row, 0);
	cell->column = SDL_clamp(column, 0, table->column_count - 1);
	cell->row_span = SDL_clamp(row_span, 1, TEXT_TABLE_SPAN_LIMIT);
	cell->column_span = SDL_clamp(column_span, 1, table->column_count - cell->column);
	cell->style = style;
	cell->references = 1;
	return cell;
}

TextTableCell *text_table_cell_retain(const TextTableCell *cell) {
	TextTableCell *changed = (TextTableCell *)cell;
	if (changed) changed->references++;
	return changed;
}

void text_table_cell_release(const TextTableCell *cell) {
	TextTableCell *changed = (TextTableCell *)cell;
	if (!changed || --changed->references > 0) return;
	text_table_release(changed->table);
	SDL_free(changed);
}

static bool has_content_in(const AttributedText *text, const TextTableCell *cell) {
	int count;
	const TextStyleRun *runs = attributed_text_get_runs(text, &count);
	for (int i = 0; i < count; i++) if (text_table_cell_contains(cell, runs[i].paragraph.cell)) return true;
	return false;
}

bool attributed_text_append_cell(AttributedText *text, const TextTableCell *cell, const AttributedText *content) {
	const size_t length = attributed_text_get_length(text);
	if (length && attributed_text_get_string(text)[length - 1] != '\n' && !attributed_text_append(text, "\n", (TextStyle){0}).length) return false;
	AttributedText *piece = content ? attributed_text_copy(content, STRING_RANGE_ALL) : attributed_text_create(NULL);
	TextStyle style = piece ? attributed_text_get_style(piece, SIZE_MAX, NULL) : (TextStyle){0};
	style.attributes &= TEXT_SIZE | TEXT_WEIGHT | TEXT_MONOSPACED; // 换行符只影响行高
	// 最后是表格时，加上的是它后面的一段，可以放光标。
	const bool ok = piece && attributed_text_append(piece, "\n", style).length &&
		attributed_text_move_tables(piece, has_content_in(piece, cell) ? cell : NULL, cell) && attributed_text_replace(text, (StringRange){attributed_text_get_length(text), 0}, piece);
	attributed_text_destroy(piece);
	return ok;
}

// MARK: ---编辑---
// 拆开的一格，修改之后再合成表格。
typedef struct TableCell {
	AttributedText *content; // 不包括最后的换行符
	int row, column, row_span, column_span;
	TextTableCellStyle style;
	bool removed, focused;
} TableCell;

typedef struct TableParts {
	TableCell *cells;
	int count, capacity;
	TextTable *table; // 原来的
	TextTableColumn columns[TEXT_TABLE_COLUMN_LIMIT];
	int row_count, column_count;
} TableParts;

static void free_parts(TableParts *parts) {
	for (int i = 0; i < parts->count; i++) attributed_text_destroy(parts->cells[i].content);
	SDL_free(parts->cells);
	text_table_release(parts->table);
}

static TableCell *add_part(TableParts *parts, TableCell cell) {
	if (parts->count == parts->capacity) {
		const int capacity = SDL_max(16, parts->capacity * 2);
		TableCell *cells = SDL_realloc(parts->cells, (size_t)capacity * sizeof *cells);
		if (!cells) {
			attributed_text_destroy(cell.content);
			return NULL;
		}
		parts->cells = cells;
		parts->capacity = capacity;
	}
	parts->cells[parts->count] = cell;
	return &parts->cells[parts->count++];
}

// 每一格的内容移到表格外面，里面的表格仍然是表格。focused 可以为 NULL。
static bool split_table(const AttributedText *text, const TextTable *table, const TextTableCell *focused, TableParts *parts) {
	const size_t length = attributed_text_get_length(text);
	const char *string = attributed_text_get_string(text);
	if (!length) return false;
	parts->table = text_table_retain((TextTable *)table);
	SDL_memcpy(parts->columns, table->columns, sizeof parts->columns);
	parts->column_count = table->column_count;
	for (size_t start = 0; start < length;) {
		size_t end = start;
		const TextTableCell *cell = text_table_cell_get_ancestor(attributed_text_get_paragraph(text, start).cell, table);
		while (end < length && text_table_cell_get_ancestor(attributed_text_get_paragraph(text, end).cell, table) == cell) { // 一格可能有几段
			while (end < length && string[end] != '\n') end++;
			end += end < length;
		}
		if (!cell || end == start) return false;
		AttributedText *content = attributed_text_copy(text, (StringRange){start, end - start - 1});
		if (content && !attributed_text_move_tables(content, cell, NULL)) {
			attributed_text_destroy(content);
			return false;
		}
		if (!content || !add_part(parts, (TableCell){content, cell->row, cell->column, cell->row_span, cell->column_span, cell->style, .focused = cell == focused})) return false;
		parts->row_count = SDL_max(parts->row_count, cell->row + cell->row_span);
		start = end;
	}
	return true;
}

static int SDLCALL compare_cells(const void *a, const void *b) {
	const TableCell *left = a, *right = b;
	return left->row != right->row ? left->row - right->row : left->column - right->column;
}

static AttributedText *join_table(TableParts *parts, size_t *focus) {
	AttributedText *text = attributed_text_create(NULL);
	TextTable *table = text_table_create_copy(parts->table, parts->table->container);
	bool ok = text && table, found = false;
	if (table) {
		SDL_memcpy(table->columns, parts->columns, sizeof table->columns);
		table->column_count = SDL_max(parts->column_count, 1);
	}
	if (parts->count) SDL_qsort(parts->cells, (size_t)parts->count, sizeof *parts->cells, compare_cells);
	if (focus) *focus = 0;
	for (int i = 0; ok && i < parts->count; i++) {
		const TableCell *part = &parts->cells[i];
		if (part->removed || parts->column_count <= 0) continue;
		if (focus && part->focused && !found) *focus = attributed_text_get_length(text);
		found |= part->focused;
		TextTableCell *cell = text_table_cell_create(table, part->row, part->column, part->row_span, part->column_span, part->style);
		ok = cell && attributed_text_append_cell(text, cell, part->content);
		text_table_cell_release(cell);
	}
	text_table_release(table);
	if (ok) return text;
	attributed_text_destroy(text);
	return NULL;
}

// 每个方向的操作相同，用 is_row 区分。
static int *get_position(TableCell *cell, bool is_row) { return is_row ? &cell->row : &cell->column; }
static int *get_span(TableCell *cell, bool is_row) { return is_row ? &cell->row_span : &cell->column_span; }

// 在 at 之前增加一行或一列。跨过它的格子变大，其余位置为空的格子，样式与旁边的相同。
static bool insert_line(TableParts *parts, bool is_row, int at, int nearby) {
	const int across = is_row ? parts->column_count : parts->row_count, old_count = parts->count;
	if (!is_row && parts->column_count == TEXT_TABLE_COLUMN_LIMIT) return false;
	bool covered[TEXT_TABLE_COLUMN_LIMIT] = {false}, *used = across <= TEXT_TABLE_COLUMN_LIMIT ? covered : SDL_calloc((size_t)across, sizeof *used);
	TextTableCellStyle style = text_table_default_style(), *styles = SDL_malloc((size_t)across * sizeof *styles);
	bool ok = used && styles;
	for (int i = 0; ok && i < across; i++) styles[i] = style;
	for (int i = 0; ok && i < old_count; i++) {
		TableCell *cell = &parts->cells[i];
		const int start = *get_position(cell, is_row), end = start + *get_span(cell, is_row), side = *get_position(cell, !is_row), side_span = *get_span(cell, !is_row);
		for (int k = side; k < SDL_min(side + side_span, across); k++) {
			if (start < at && at < end) used[k] = true;
			if (start <= nearby && nearby < end) styles[k] = cell->style;
		}
		if (start < at && at < end) ++*get_span(cell, is_row);
		else if (start >= at) ++*get_position(cell, is_row);
	}
	for (int k = 0; ok && k < across; k++) {
		if (used[k]) continue;
		TableCell cell = {.row_span = 1, .column_span = 1, .style = styles[k], .content = attributed_text_create(NULL)};
		*get_position(&cell, is_row) = at;
		*get_position(&cell, !is_row) = k;
		cell.focused = false;
		ok = cell.content && add_part(parts, cell);
	}
	if (ok && is_row) {
		parts->row_count++;
	} else if (ok) {
		SDL_memmove(parts->columns + at + 1, parts->columns + at, (size_t)(parts->column_count - at) * sizeof *parts->columns);
		parts->columns[at] = (TextTableColumn){0};
		parts->column_count++;
	}
	if (used != covered) SDL_free(used);
	SDL_free(styles);
	return ok;
}

static void remove_line(TableParts *parts, bool is_row, int at) {
	for (int i = 0; i < parts->count; i++) {
		TableCell *cell = &parts->cells[i];
		int *start = get_position(cell, is_row), *span = get_span(cell, is_row);
		if (*start > at) --*start;
		else if (*start + *span > at && --*span == 0) cell->removed = true;
	}
	if (is_row) {
		parts->row_count--;
		return;
	}
	SDL_memmove(parts->columns + at, parts->columns + at + 1, (size_t)(parts->column_count - at - 1) * sizeof *parts->columns);
	parts->column_count--;
}

typedef struct CellArea {
	int top, left, bottom, right; // 不包括 bottom 和 right
} CellArea;

static CellArea get_area(const TextTableCell *first, const TextTableCell *last) {
	return (CellArea){
		SDL_min(first->row, last->row), SDL_min(first->column, last->column),
		SDL_max(first->row + first->row_span, last->row + last->row_span), SDL_max(first->column + first->column_span, last->column + last->column_span)
	};
}

static bool is_in_area(const TableCell *cell, const CellArea *area) {
	return cell->row < area->bottom && cell->row + cell->row_span > area->top && cell->column < area->right && cell->column + cell->column_span > area->left;
}

static bool merge_cells(TableParts *parts, const CellArea *area) {
	TableCell *target = NULL;
	int count = 0;
	for (int i = 0; i < parts->count; i++) {
		const TableCell *cell = &parts->cells[i];
		if (!is_in_area(cell, area)) continue;
		count++;
		if (cell->row < area->top || cell->column < area->left || cell->row + cell->row_span > area->bottom || cell->column + cell->column_span > area->right) return false;
	}
	for (int i = 0; count > 1 && i < parts->count; i++) {
		TableCell *cell = &parts->cells[i];
		if (!is_in_area(cell, area)) continue;
		if (!target) {
			target = cell;
			continue;
		}
		cell->removed = true;
		if (!attributed_text_get_length(cell->content)) continue;
		if (attributed_text_get_length(target->content)) attributed_text_append(target->content, "\n", (TextStyle){0});
		attributed_text_replace(target->content, (StringRange){attributed_text_get_length(target->content), 0}, cell->content);
	}
	if (!target) return false;
	target->row = area->top;
	target->column = area->left;
	target->row_span = area->bottom - area->top;
	target->column_span = area->right - area->left;
	for (int i = 0; i < parts->count; i++) parts->cells[i].focused = &parts->cells[i] == target;
	return true;
}

static bool split_cell(TableParts *parts) {
	int index = 0;
	while (index < parts->count && !parts->cells[index].focused) index++;
	if (index == parts->count) return false;
	const TableCell cell = parts->cells[index];
	if (cell.row_span == 1 && cell.column_span == 1) return false;
	parts->cells[index].row_span = parts->cells[index].column_span = 1;
	for (int i = 1; i < cell.row_span * cell.column_span; i++) {
		const TableCell part = {.content = attributed_text_create(NULL), .row = cell.row + i / cell.column_span, .column = cell.column + i % cell.column_span, .row_span = 1, .column_span = 1, .style = cell.style};
		if (!part.content || !add_part(parts, part)) return false;
	}
	return true;
}

// 删除之后，光标到同一位置附近的一格。
static void focus_nearest(TableParts *parts, int row, int column) {
	TableCell *best = NULL;
	int distance = 0;
	for (int i = 0; i < parts->count; i++) {
		TableCell *cell = &parts->cells[i];
		if (cell->removed) continue;
		const int away = SDL_abs(cell->row - row) * TEXT_TABLE_COLUMN_LIMIT + SDL_abs(cell->column - column);
		if (best && away >= distance) continue;
		best = cell;
		distance = away;
	}
	for (int i = 0; i < parts->count; i++) parts->cells[i].focused = &parts->cells[i] == best;
}

AttributedText *text_table_create_edited(const AttributedText *text, TextTableEdit edit, const TextTableCell *first, const TextTableCell *last, size_t *focus) {
	TableParts parts = {0};
	AttributedText *result = NULL;
	const CellArea area = get_area(first, last);
	bool ok = split_table(text, first->table, first, &parts);
	*focus = 0;
	if (ok) switch (edit) {
		case TEXT_TABLE_INSERT_ROW_ABOVE: ok = insert_line(&parts, true, area.top, area.top); break;
		case TEXT_TABLE_INSERT_ROW_BELOW: ok = insert_line(&parts, true, area.bottom, area.bottom - 1); break;
		case TEXT_TABLE_INSERT_COLUMN_BEFORE: ok = insert_line(&parts, false, area.left, area.left); break;
		case TEXT_TABLE_INSERT_COLUMN_AFTER: ok = insert_line(&parts, false, area.right, area.right - 1); break;
		case TEXT_TABLE_REMOVE_ROWS:
			for (int i = area.bottom - 1; i >= area.top; i--) remove_line(&parts, true, i);
			focus_nearest(&parts, area.top, area.left);
			break;
		case TEXT_TABLE_REMOVE_COLUMNS:
			for (int i = area.right - 1; i >= area.left; i--) remove_line(&parts, false, i);
			focus_nearest(&parts, area.top, area.left);
			break;
		case TEXT_TABLE_MERGE_CELLS: ok = merge_cells(&parts, &area); break;
		case TEXT_TABLE_SPLIT_CELL: ok = split_cell(&parts); break;
		case TEXT_TABLE_REMOVE: parts.column_count = 0; break;
	}
	if (ok) result = join_table(&parts, focus);
	free_parts(&parts);
	return result;
}

AttributedText *text_table_create_restyled(const AttributedText *text, TextTableCellStyle style, const TextTableCell *first, const TextTableCell *last) {
	TableParts parts = {0};
	const CellArea area = get_area(first, last);
	const bool ok = split_table(text, first->table, first, &parts);
	for (int i = 0; ok && i < parts.count; i++) {
		if (is_in_area(&parts.cells[i], &area)) parts.cells[i].style = style;
	}
	AttributedText *result = ok ? join_table(&parts, NULL) : NULL;
	free_parts(&parts);
	return result;
}

AttributedText *text_table_create_resized(const AttributedText *text, const TextTable *table, const float *widths) {
	TableParts parts = {0};
	const bool ok = split_table(text, table, NULL, &parts);
	for (int i = 0; ok && i < parts.column_count; i++) parts.columns[i] = (TextTableColumn){SDL_max(widths[i], 1), false};
	AttributedText *result = ok ? join_table(&parts, NULL) : NULL;
	free_parts(&parts);
	return result;
}

AttributedText *text_table_create_blank(int row_count, int column_count) {
	AttributedText *text = attributed_text_create(NULL);
	TextTable *table = text_table_create(column_count);
	bool ok = text && table;
	for (int i = 0; ok && i < row_count * table->column_count; i++) {
		TextTableCell *cell = text_table_cell_create(table, i / table->column_count, i % table->column_count, 1, 1, text_table_default_style());
		ok = cell && attributed_text_append_cell(text, cell, NULL);
		text_table_cell_release(cell);
	}
	text_table_release(table);
	if (ok) return text;
	attributed_text_destroy(text);
	return NULL;
}

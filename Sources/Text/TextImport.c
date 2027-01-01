#include "TextImport.h"
#include <SDL3_image/SDL_image.h>

enum { IMAGE_LIMIT = 64 * 1024 * 1024 };

// MARK: ---读取---
bool text_importer_init(TextImporter *importer) {
	*importer = (TextImporter){.text = attributed_text_create(NULL)};
	importer->target = importer->text;
	return importer->text != NULL;
}

bool text_importer_is_empty(const TextImporter *importer) {
	return attributed_text_get_length(importer->target) == importer->start;
}

void text_importer_add(TextImporter *importer, const char *string, size_t length, TextStyle style) {
	if (!length) return;
	const size_t end = attributed_text_get_length(importer->target);
	attributed_text_replace_string(importer->target, (StringRange){end, 0}, string, length, style);
	importer->ends_with_table = false;
}

void text_importer_add_image(TextImporter *importer, const void *data, size_t size, float width, float height, TextStyle style) {
	SDL_Surface *image = size && size < IMAGE_LIMIT ? IMG_Load_IO(SDL_IOFromConstMem(data, size), true) : NULL;
	if (!image) return;
	attributed_text_append_attachment(importer->target, (TextAttachment){.image = image, .width = width, .height = height}, style);
	importer->ends_with_table = false;
	SDL_DestroySurface(image);
}

static void apply_paragraph(TextImporter *importer) {
	const size_t end = attributed_text_get_length(importer->target);
	attributed_text_set_paragraph(importer->target, (StringRange){importer->start, end - importer->start}, importer->paragraph);
}

void text_importer_end_paragraph(TextImporter *importer, TextStyle style) {
	if (!text_importer_is_empty(importer)) style = attributed_text_get_style(importer->target, attributed_text_get_length(importer->target), NULL);
	style.attributes &= TEXT_SIZE | TEXT_WEIGHT | TEXT_MONOSPACED; // 换行符只影响行高
	text_importer_add(importer, "\n", 1, style);
	apply_paragraph(importer);
	importer->start = attributed_text_get_length(importer->target);
}

static ImportedTable *get_table(TextImporter *importer) {
	return importer->depth ? &importer->tables[importer->depth - 1] : NULL;
}

bool text_importer_begin_table(TextImporter *importer) {
	if (importer->depth == TEXT_TABLE_DEPTH_LIMIT) return false;
	importer->tables[importer->depth++] = (ImportedTable){0};
	return true;
}

bool text_importer_has_open_cell(const TextImporter *importer) {
	return importer->depth && importer->tables[importer->depth - 1].open.content;
}

void text_importer_begin_cell(TextImporter *importer, int row, int column, int row_span, int column_span, TextTableCellStyle style) {
	ImportedTable *table = get_table(importer);
	AttributedText *content = table && !table->open.content ? attributed_text_create(NULL) : NULL;
	if (!content) return;
	table->open = (ImportedCell){content, row, column, row_span, column_span, style};
	table->outer = importer->target;
	table->outer_start = importer->start;
	table->outer_paragraph = importer->paragraph;
	importer->target = content;
	importer->start = 0;
	importer->paragraph = (ParagraphStyle){0};
	importer->ends_with_table = false;
}

// 去掉末尾的一个换行符。
static void trim_newline(AttributedText *text) {
	const size_t length = attributed_text_get_length(text);
	if (length && attributed_text_get_string(text)[length - 1] == '\n') attributed_text_remove(text, (StringRange){length - 1, 1});
}

void text_importer_add_cell(TextImporter *importer, AttributedText *content, int row, int column, int row_span, int column_span, TextTableCellStyle style) {
	ImportedTable *table = get_table(importer);
	if (table && table->count == table->capacity) {
		const int capacity = SDL_max(16, table->capacity * 2);
		ImportedCell *cells = SDL_realloc(table->cells, (size_t)capacity * sizeof *cells);
		if (cells) {
			table->cells = cells;
			table->capacity = capacity;
		}
	}
	if (table && table->count < table->capacity) table->cells[table->count++] = (ImportedCell){content, row, column, row_span, column_span, style};
	else attributed_text_destroy(content);
}

AttributedText *text_importer_take_cell(TextImporter *importer) {
	if (!text_importer_has_open_cell(importer)) return NULL;
	ImportedTable *table = get_table(importer);
	AttributedText *content = table->open.content;
	if (text_importer_is_empty(importer)) trim_newline(content);
	else apply_paragraph(importer);
	table->open.content = NULL;
	importer->target = table->outer;
	importer->start = table->outer_start;
	importer->paragraph = table->outer_paragraph;
	return content;
}

void text_importer_end_cell(TextImporter *importer) {
	AttributedText *content = text_importer_take_cell(importer);
	if (!content) return;
	const ImportedCell *cell = &get_table(importer)->open;
	text_importer_add_cell(importer, content, cell->row, cell->column, cell->row_span, cell->column_span, cell->style);
}

void text_importer_end_table(TextImporter *importer, const float *fractions, int column_count) {
	text_importer_end_cell(importer);
	ImportedTable *parts = get_table(importer);
	if (!parts) return;
	int columns = 0;
	for (int i = 0; i < parts->count; i++) columns = SDL_max(columns, parts->cells[i].column + parts->cells[i].column_span);
	TextTable *table = columns ? text_table_create(columns) : NULL;
	if (table && !text_importer_is_empty(importer)) text_importer_end_paragraph(importer, (TextStyle){0});
	for (int i = 0; table && fractions && column_count == columns && i < columns; i++) text_table_set_column_width(table, i, fractions[i], true);
	for (int i = 0; i < parts->count; i++) {
		ImportedCell *part = &parts->cells[i];
		TextTableCell *cell = table && part->column < TEXT_TABLE_COLUMN_LIMIT ? text_table_cell_create(table, part->row, part->column, part->row_span, part->column_span, part->style) : NULL;
		if (cell) attributed_text_append_cell(importer->target, cell, part->content);
		text_table_cell_release(cell);
		attributed_text_destroy(part->content);
	}
	if (table) importer->ends_with_table = true;
	SDL_free(parts->cells);
	importer->depth--;
	importer->start = attributed_text_get_length(importer->target);
	text_table_release(table);
}

AttributedText *text_importer_finish(TextImporter *importer) {
	while (importer->depth) text_importer_end_table(importer, NULL, 0);
	if (!text_importer_is_empty(importer)) apply_paragraph(importer);
	else if (!importer->ends_with_table) trim_newline(importer->text);
	return importer->text;
}

// MARK: ---写出---
static bool reserve(TextBuffer *buffer, size_t length) {
	if (buffer->failed) return false;
	if (buffer->length + length + 1 <= buffer->capacity) return true;
	const size_t capacity = SDL_max(1024, SDL_max(buffer->length + length + 1, buffer->capacity * 2));
	char *data = SDL_realloc(buffer->data, capacity);
	if (!data) {
		buffer->failed = true;
		return false;
	}
	buffer->data = data;
	buffer->capacity = capacity;
	return true;
}

void text_buffer_add(TextBuffer *buffer, const char *string, size_t length) {
	if (!reserve(buffer, length)) return;
	SDL_memcpy(buffer->data + buffer->length, string, length);
	buffer->length += length;
	buffer->data[buffer->length] = 0;
}

void text_buffer_print(TextBuffer *buffer, const char *format, ...) {
	va_list arguments;
	char *string = NULL;
	va_start(arguments, format);
	const int length = SDL_vasprintf(&string, format, arguments);
	va_end(arguments);
	if (length >= 0 && string) text_buffer_add(buffer, string, (size_t)length);
	else buffer->failed = true;
	SDL_free(string);
}

char *text_buffer_finish(TextBuffer *buffer, size_t *length) {
	text_buffer_add(buffer, "", 0);
	if (length) *length = buffer->failed ? 0 : buffer->length;
	if (!buffer->failed) return buffer->data;
	SDL_free(buffer->data);
	return NULL;
}

bool text_exporter_next(TextExporter *exporter, ExportedParagraph *paragraph) {
	const size_t length = attributed_text_get_length(exporter->text), start = exporter->next;
	const char *string = attributed_text_get_string(exporter->text), *found;
	if (exporter->finished || (start == length && start)) { // 末尾的换行符后面没有内容
		const bool empty_last = !exporter->finished && start == length && !attributed_text_get_paragraph(exporter->text, start - 1).cell;
		exporter->finished = true;
		if (!empty_last) return false;
	}
	found = SDL_strchr(string + start, '\n');
	const size_t end = found ? (size_t)(found - string) : length;
	const ParagraphStyle style = attributed_text_get_paragraph(exporter->text, start);
	*paragraph = (ExportedParagraph){.start = start, .length = end - start, .style = style, .last = !found};
	if (start) paragraph->previous_cell = attributed_text_get_paragraph(exporter->text, start - 1).cell;
	if (found && end + 1 < length) paragraph->next_cell = attributed_text_get_paragraph(exporter->text, end + 1).cell;
	const int count = (int)SDL_arraysize(exporter->numbers), level = SDL_clamp(style.list_level, 0, count - 1);
	for (int i = style.list_marker ? level + 1 : 0; i < count; i++) exporter->markers[i] = TEXT_LIST_NONE;
	if (style.list_marker) {
		if (exporter->markers[level] == style.list_marker) exporter->numbers[level]++;
		else exporter->numbers[level] = SDL_max(style.list_start, 1);
		exporter->markers[level] = style.list_marker;
		paragraph->number = exporter->numbers[level];
	}
	exporter->finished |= !found;
	exporter->next = end + 1;
	return true;
}

void *text_export_png(SDL_Surface *image, size_t *size) {
	SDL_Surface *plain = SDL_ConvertSurface(image, SDL_PIXELFORMAT_RGBA32);
	SDL_IOStream *stream = plain ? SDL_IOFromDynamicMem() : NULL;
	void *data = NULL;
	if (stream && IMG_SavePNG_IO(plain, stream, false)) {
		*size = (size_t)SDL_GetIOSize(stream);
		SDL_PropertiesID props = SDL_GetIOProperties(stream);
		data = SDL_GetPointerProperty(props, SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, NULL);
		SDL_SetPointerProperty(props, SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, NULL); // 由调用者释放
	}
	if (stream) SDL_CloseIO(stream);
	SDL_DestroySurface(plain);
	return data;
}

bool text_color_is_default(SDL_Color color) {
	return color.r < 0x30 && color.g < 0x30 && color.b < 0x40;
}

bool text_font_is_monospaced(const char *name) {
	static const char *const names[] = {"mono", "menlo", "monaco", "courier", "consol", "fira code", "cascadia", "source code", "fixed", "terminal", "jetbrains", "hack"};
	for (size_t i = 0; i < SDL_arraysize(names); i++) {
		if (SDL_strcasestr(name, names[i])) return true;
	}
	return false;
}

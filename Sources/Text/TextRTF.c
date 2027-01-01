#include "TextFormats.h"
#include "TextImport.h"
#include "Platform/SystemText.h"
#include <string.h>

#define TWIPS 20.0f // 1 点为 20 twip
enum { DEPTH_LIMIT = 200, FONT_LIMIT = 512, COLOR_LIMIT = 1024, LIST_LIMIT = 256, LEVEL_COUNT = 9, CELL_LIMIT = TEXT_TABLE_COLUMN_LIMIT };

// 现在的文字属于哪一部分，不认识的部分都跳过。
typedef enum RtfDestination {
	RTF_TEXT,
	RTF_SKIP,
	RTF_FONTS,
	RTF_COLORS,
	RTF_LISTS,
	RTF_LEVEL_TEXT,
	RTF_OVERRIDES,
	RTF_FIELD,       // 整个域
	RTF_INSTRUCTION, // 域的指令，如链接的地址
	RTF_PICTURE
} RtfDestination;

typedef struct RtfParagraph {
	TextAlignment alignment;
	float left, first, right, before, after, line_multiple, line_height; // 点
	int list, level; // list 为 \ls 的编号，0 表示不是列表
	int depth; // 在第几层表格中，不在时为 0
} RtfParagraph;

typedef struct RtfState {
	RtfDestination destination;
	TextStyle style;
	RtfParagraph paragraph;
	int font, skip_count; // skip_count 为 \uc，每个 \u 后面有几个备选的字符
	bool hidden;
} RtfState;

typedef struct RtfFont {
	int id, charset;
	bool monospaced, bold, italic;
	char name[64];
} RtfFont;

typedef struct RtfList {
	int id, level_count;
	TextListMarker markers[LEVEL_COUNT];
	int starts[LEVEL_COUNT];
} RtfList;

typedef struct RtfCell {
	float right; // \cellx
	SDL_Color background;
	TextVerticalAlignment alignment;
	bool begins_rows, continues_rows, begins_columns, continues_columns; // 跨行和跨列
	bool has_border;
} RtfCell;

typedef struct RtfRow {
	RtfCell cells[CELL_LIMIT];
	int count;
	AttributedText *contents[CELL_LIMIT];
} RtfRow;

// 一层表格，一行结束时才知道格子的位置。
typedef struct RtfTable {
	RtfCell definition[CELL_LIMIT]; // 正在定义的一行
	int definition_count;
	RtfRow *rows;
	int row_count;
	AttributedText *pending[CELL_LIMIT]; // 这一行已经收到的格子
	int pending_count;
} RtfTable;

typedef struct RtfReader {
	const char *p, *end;
	TextImporter importer;
	RtfState stack[DEPTH_LIMIT];
	int depth, ignored_depth;
	RtfFont fonts[FONT_LIMIT];
	int font_count, default_font, codepage;
	SDL_Color colors[COLOR_LIMIT];
	int color_count;
	bool color_known;
	RtfList lists[LIST_LIMIT];
	int list_count;
	struct { int list_id, number; } overrides[LIST_LIMIT];
	int override_count;
	TextBuffer bytes; // \'hh 依次给出的字节，按编码一起转换
	Uint32 surrogate;
	int skipping; // 还需要跳过几个备选的字符
	TextBuffer instruction, picture;
	bool picture_known;
	float picture_width, picture_height;
	int picture_scale_x, picture_scale_y;
	char *links[1024];
	int link_count;
	RtfTable tables[TEXT_TABLE_DEPTH_LIMIT]; // 打开了几层与 importer.depth 相同
	RtfCell current; // 正在定义的一格
} RtfReader;

static RtfState *get_state(RtfReader *reader) {
	return &reader->stack[reader->depth];
}

// MARK: ---字符---
static int get_codepage(const RtfReader *reader) {
	static const struct { int charset, codepage; } charsets[] = {{77, 10000}, {128, 932}, {129, 949}, {134, 936}, {136, 950}, {161, 1253}, {162, 1254}, {177, 1255}, {178, 1256}, {186, 1257}, {204, 1251}, {222, 874}, {238, 1250}};
	int codepage = reader->codepage;
	const int font = reader->stack[reader->depth].font;
	for (int i = 0; i < reader->font_count; i++) {
		if (reader->fonts[i].id != font) continue;
		for (size_t k = 0; k < SDL_arraysize(charsets); k++) if (charsets[k].charset == reader->fonts[i].charset) codepage = charsets[k].codepage;
		if (reader->fonts[i].charset == 0) codepage = 1252;
	}
	return codepage ? codepage : 1252;
}

static void begin_content(RtfReader *reader); // 准备写入文字，进入或离开表格

static void add_text(RtfReader *reader, const char *string, size_t length) {
	const RtfState *state = get_state(reader);
	if (state->destination == RTF_INSTRUCTION) {
		text_buffer_add(&reader->instruction, string, length);
		return;
	}
	if (state->destination != RTF_TEXT || state->hidden || !length) return;
	begin_content(reader);
	text_importer_add(&reader->importer, string, length, state->style);
}

static void flush_bytes(RtfReader *reader) {
	if (!reader->bytes.length) return;
	char *text = system_text_decode(reader->bytes.data, reader->bytes.length, get_codepage(reader));
	if (!text) text = SDL_iconv_string("UTF-8", "ISO-8859-1", reader->bytes.data, reader->bytes.length + 1); // 系统没有这种编码
	reader->bytes.length = 0;
	if (text) add_text(reader, text, SDL_strlen(text));
	SDL_free(text);
}

static void add_codepoint(RtfReader *reader, Uint32 value) {
	char letters[5];
	flush_bytes(reader);
	if (value >= 0xD800 && value < 0xDC00) {
		reader->surrogate = value;
		return;
	}
	if (value >= 0xDC00 && value < 0xE000) {
		if (!reader->surrogate) return;
		value = 0x10000 + ((reader->surrogate - 0xD800) << 10) + (value - 0xDC00);
	}
	reader->surrogate = 0;
	if (!value) return;
	add_text(reader, letters, (size_t)(SDL_UCS4ToUTF8(value, letters) - letters));
}

// MARK: ---段落和表格---
static const RtfList *find_list(const RtfReader *reader, int number) {
	for (int i = 0; number && i < reader->override_count; i++) {
		if (reader->overrides[i].number != number) continue;
		for (int k = 0; k < reader->list_count; k++) if (reader->lists[k].id == reader->overrides[i].list_id) return &reader->lists[k];
	}
	return NULL;
}

static void update_paragraph(RtfReader *reader) {
	const RtfParagraph *own = &get_state(reader)->paragraph;
	ParagraphStyle *style = &reader->importer.paragraph;
	*style = (ParagraphStyle){.alignment = own->alignment, .spacing_before = own->before, .spacing = own->after, .tail_indent = own->right, .line_height_multiple = own->line_multiple, .min_line_height = own->line_height};
	const RtfList *list = find_list(reader, own->list);
	const int level = SDL_clamp(own->level, 0, LEVEL_COUNT - 1);
	if (list && list->markers[level]) { // 缩进使用这里默认的
		style->list_marker = list->markers[level];
		style->list_level = level;
		style->list_start = list->starts[level];
		return;
	}
	style->indent = SDL_max(own->left, 0);
	style->first_line_indent = SDL_max(own->left + own->first, 0);
}

static void close_table(RtfReader *reader);

// 进入或离开表格，打开这一段所在的格子。
static void begin_content(RtfReader *reader) {
	TextImporter *importer = &reader->importer;
	const int depth = get_state(reader)->paragraph.depth;
	while (importer->depth > depth) close_table(reader);
	while (importer->depth < depth || (depth && !text_importer_has_open_cell(importer))) {
		if (!importer->depth || text_importer_has_open_cell(importer)) text_importer_begin_table(importer);
		text_importer_begin_cell(importer, 0, 0, 1, 1, text_table_default_style());
		if (!text_importer_has_open_cell(importer)) break;
	}
	update_paragraph(reader);
}

static void end_paragraph(RtfReader *reader) {
	flush_bytes(reader);
	if (get_state(reader)->destination != RTF_TEXT) return;
	begin_content(reader);
	text_importer_end_paragraph(&reader->importer, get_state(reader)->style);
}

static void collect_cell(RtfReader *reader) {
	RtfTable *table = &reader->tables[reader->importer.depth - 1];
	AttributedText *content = text_importer_take_cell(&reader->importer);
	if (table->pending_count < CELL_LIMIT) table->pending[table->pending_count++] = content;
	else attributed_text_destroy(content);
}

static void end_cell(RtfReader *reader, int depth) {
	flush_bytes(reader);
	RtfParagraph *paragraph = &get_state(reader)->paragraph;
	if (get_state(reader)->destination != RTF_TEXT) return;
	const bool has_paragraph = paragraph->depth == depth;
	paragraph->depth = depth;
	begin_content(reader);
	// 里面的表格后面还有一个空的段落。
	if (has_paragraph && reader->importer.ends_with_table && text_importer_is_empty(&reader->importer)) text_importer_end_paragraph(&reader->importer, get_state(reader)->style);
	if (text_importer_has_open_cell(&reader->importer)) collect_cell(reader);
}

static void add_row(RtfTable *table) {
	RtfRow *rows = table->pending_count ? SDL_realloc(table->rows, (size_t)(table->row_count + 1) * sizeof *rows) : NULL;
	if (rows) {
		table->rows = rows;
		RtfRow *row = &rows[table->row_count++];
		*row = (RtfRow){.count = table->definition_count};
		SDL_memcpy(row->cells, table->definition, sizeof row->cells);
		for (int i = 0; i < CELL_LIMIT; i++) row->contents[i] = i < table->pending_count ? table->pending[i] : NULL;
		for (int i = row->count; i < table->pending_count; i++) { // 没有定义宽度
			row->cells[i] = (RtfCell){.right = (i ? row->cells[i - 1].right : 0) + 100, .has_border = true};
			row->count++;
		}
	} else {
		for (int i = 0; i < table->pending_count; i++) attributed_text_destroy(table->pending[i]);
	}
	table->pending_count = 0;
}

static void end_row(RtfReader *reader, int depth) {
	while (reader->importer.depth > depth) close_table(reader);
	if (reader->importer.depth == depth) add_row(&reader->tables[depth - 1]);
}

static int SDLCALL compare_edges(const void *a, const void *b) {
	const float left = *(const float *)a, right = *(const float *)b;
	return left < right ? -1 : left > right;
}

static int find_column(const float *edges, int count, float edge) {
	int best = 0;
	for (int i = 1; i <= count; i++) if (SDL_fabsf(edges[i] - edge) < SDL_fabsf(edges[best] - edge)) best = i;
	return best;
}

// 结束最里面一层表格，放进外面一层打开的格子。各行右边缘的位置可能不同，合在一起得到全部的列。
static void close_table(RtfReader *reader) {
	RtfTable *table = &reader->tables[reader->importer.depth - 1];
	if (text_importer_has_open_cell(&reader->importer)) collect_cell(reader); // 没有正常结束
	if (table->pending_count) add_row(table);
	float *all = SDL_malloc((size_t)SDL_max(table->row_count, 1) * CELL_LIMIT * sizeof *all), edges[CELL_LIMIT + 1] = {0}, fractions[CELL_LIMIT];
	int total = 0, count = 0;
	for (int i = 0; all && i < table->row_count; i++) for (int k = 0; k < table->rows[i].count; k++) all[total++] = table->rows[i].cells[k].right;
	if (total) SDL_qsort(all, (size_t)total, sizeof *all, compare_edges);
	for (int i = 0; i < total && count < CELL_LIMIT; i++) if (all[i] - edges[count] > 2) edges[++count] = all[i];
	SDL_free(all);
	for (int i = 0; i < count; i++) fractions[i] = (edges[i + 1] - edges[i]) / edges[count];
	for (int i = 0; i < table->row_count; i++) {
		RtfRow *row = &table->rows[i];
		int column = 0;
		for (int k = 0; k < row->count; k++) {
			const RtfCell *cell = &row->cells[k];
			int last = k; // 与右边的合并
			while (cell->begins_columns && last + 1 < row->count && row->cells[last + 1].continues_columns) last++;
			const int end = SDL_max(find_column(edges, count, row->cells[last].right), column + 1);
			int rows = 1;
			while (cell->begins_rows && i + rows < table->row_count) { // 下面同一列的格子标明继续
				const RtfRow *below = &table->rows[i + rows];
				bool continues = false;
				for (int m = 0; m < below->count; m++) continues |= below->cells[m].continues_rows && SDL_fabsf(below->cells[m].right - row->cells[last].right) < 2;
				if (!continues) break;
				rows++;
			}
			if (!cell->continues_rows && column < count) {
				TextTableCellStyle style = text_table_default_style();
				style.background = cell->background;
				style.alignment = cell->alignment;
				if (!cell->has_border) style.border_width = 0;
				text_importer_add_cell(&reader->importer, attributed_text_retain(row->contents[k]), i, column, rows, SDL_min(end, count) - column, style);
			}
			column = end;
			k = last;
		}
	}
	for (int i = 0; i < table->row_count; i++) for (int k = 0; k < CELL_LIMIT; k++) attributed_text_destroy(table->rows[i].contents[k]);
	SDL_free(table->rows);
	table->rows = NULL;
	table->row_count = 0;
	text_importer_end_table(&reader->importer, fractions, count);
}

// MARK: ---链接和图片---
static void begin_result(RtfReader *reader) {
	// HYPERLINK "https://…" \l "位置"
	const char *found = reader->instruction.data && reader->instruction.length ? SDL_strcasestr(reader->instruction.data, "HYPERLINK") : NULL;
	const char *open = found ? SDL_strchr(found, '"') : NULL, *close = open ? SDL_strchr(open + 1, '"') : NULL;
	if (!close || close == open + 1 || reader->link_count == (int)SDL_arraysize(reader->links)) return;
	char *link = SDL_strndup(open + 1, (size_t)(close - open - 1));
	if (!link) return;
	reader->links[reader->link_count++] = link;
	TextStyle *style = &get_state(reader)->style;
	style->attributes |= TEXT_LINK;
	style->link = link;
}

static void end_picture(RtfReader *reader) {
	Uint8 *data = reader->picture_known && reader->picture.length ? SDL_malloc(reader->picture.length / 2 + 1) : NULL;
	size_t size = 0;
	int high = -1;
	for (size_t i = 0; data && i < reader->picture.length; i++) {
		const char c = reader->picture.data[i];
		const int digit = c >= '0' && c <= '9' ? c - '0' : SDL_isxdigit((Uint8)c) ? SDL_tolower((Uint8)c) - 'a' + 10 : -1;
		if (digit < 0) continue;
		if (high >= 0) data[size++] = (Uint8)(high << 4 | digit);
		high = high >= 0 ? -1 : digit;
	}
	if (size) {
		RtfState *state = get_state(reader);
		state->destination = RTF_TEXT;
		begin_content(reader);
		text_importer_add_image(&reader->importer, data, size, reader->picture_width * (float)reader->picture_scale_x / 100, reader->picture_height * (float)reader->picture_scale_y / 100, state->style);
	}
	SDL_free(data);
	reader->picture.length = 0;
}

// MARK: ---字体、颜色和列表---
static void set_font(RtfReader *reader, int id) {
	RtfState *state = get_state(reader);
	state->font = id;
	for (int i = 0; i < reader->font_count; i++) {
		if (reader->fonts[i].id != id) continue;
		state->style.monospaced = reader->fonts[i].monospaced;
		if (reader->fonts[i].monospaced) state->style.attributes |= TEXT_MONOSPACED;
		else state->style.attributes &= ~(Uint32)TEXT_MONOSPACED;
		return;
	}
}

static void end_font(RtfReader *reader) {
	if (!reader->font_count) return;
	RtfFont *font = &reader->fonts[reader->font_count - 1];
	font->monospaced |= text_font_is_monospaced(font->name);
}

static void set_color(RtfReader *reader, int index, bool background) {
	TextStyle *style = &get_state(reader)->style;
	const Uint32 attribute = background ? TEXT_BACKGROUND : TEXT_COLOR;
	const SDL_Color color = index > 0 && index < reader->color_count ? reader->colors[index] : (SDL_Color){0};
	const bool plain = background ? color.r > 0xFA && color.g > 0xFA && color.b > 0xFA : text_color_is_default(color);
	style->attributes &= ~attribute;
	if (!color.a || plain) return;
	style->attributes |= attribute;
	if (background) style->background = color;
	else style->color = color;
}

static TextListMarker get_marker(int format) {
	static const TextListMarker markers[] = {TEXT_LIST_DECIMAL, TEXT_LIST_UPPER_ROMAN, TEXT_LIST_LOWER_ROMAN, TEXT_LIST_UPPER_ALPHA, TEXT_LIST_LOWER_ALPHA};
	return format >= 0 && format < 5 ? markers[format] : format == 23 ? TEXT_LIST_DISC : format == 255 ? TEXT_LIST_NONE : TEXT_LIST_DECIMAL;
}

static RtfList *get_list(RtfReader *reader) {
	return reader->list_count ? &reader->lists[reader->list_count - 1] : NULL;
}

// 项目符号的样子由 \leveltext 中的字决定。
static void set_bullet(RtfReader *reader, Uint32 value) {
	RtfList *list = get_list(reader);
	TextListMarker *marker = list && list->level_count ? &list->markers[list->level_count - 1] : NULL;
	if (!marker || *marker != TEXT_LIST_DISC) return;
	if (value == 0x25E6 || value == 'o') *marker = TEXT_LIST_CIRCLE;
	else if (value == 0x25AA || value == 0x25A0 || value == 0xF0A7) *marker = TEXT_LIST_SQUARE;
	else if (value == 0x2043 || value == '-') *marker = TEXT_LIST_HYPHEN;
}

// MARK: ---控制字---
// 整个组都属于另一部分。返回是否认识。
static bool begin_destination(RtfReader *reader, const char *word) {
	static const struct { const char *word; RtfDestination destination; } words[] = {
		{"fonttbl", RTF_FONTS}, {"colortbl", RTF_COLORS}, {"listtable", RTF_LISTS}, {"leveltext", RTF_LEVEL_TEXT}, {"listoverridetable", RTF_OVERRIDES}, {"field", RTF_TEXT}, {"fldinst", RTF_INSTRUCTION}, {"fldrslt", RTF_TEXT}, {"pict", RTF_PICTURE}, {"nesttableprops", RTF_TEXT}, {"nonesttables", RTF_SKIP},
		{"stylesheet", RTF_SKIP}, {"info", RTF_SKIP}, {"header", RTF_SKIP}, {"footer", RTF_SKIP}, {"headerl", RTF_SKIP}, {"headerr", RTF_SKIP}, {"headerf", RTF_SKIP}, {"footerl", RTF_SKIP}, {"footerr", RTF_SKIP}, {"footerf", RTF_SKIP},
		{"listtext", RTF_SKIP}, {"pntext", RTF_SKIP}, {"nonshppict", RTF_SKIP}, {"footnote", RTF_SKIP}, {"annotation", RTF_SKIP}, {"xe", RTF_SKIP}, {"tc", RTF_SKIP}, {"levelnumbers", RTF_SKIP}, {"listname", RTF_SKIP}, {"fontemb", RTF_SKIP}, {"falt", RTF_SKIP},
		{"object", RTF_SKIP}, {"filetbl", RTF_SKIP}, {"revtbl", RTF_SKIP}, {"themedata", RTF_SKIP}, {"colorschememapping", RTF_SKIP}, {"datastore", RTF_SKIP}, {"latentstyles", RTF_SKIP}, {"NeXTGraphic", RTF_SKIP}
	};
	RtfState *state = get_state(reader);
	if (SDL_strcmp(word, "shppict") == 0) return true;
	for (size_t i = 0; i < SDL_arraysize(words); i++) {
		if (SDL_strcmp(word, words[i].word) != 0) continue;
		if (state->destination == RTF_SKIP) return true;
		state->destination = words[i].destination;
		if (state->destination == RTF_INSTRUCTION) reader->instruction.length = 0;
		if (SDL_strcmp(word, "fldrslt") == 0) begin_result(reader);
		if (state->destination == RTF_PICTURE) {
			reader->picture.length = 0;
			reader->picture_known = false;
			reader->picture_width = reader->picture_height = 0;
			reader->picture_scale_x = reader->picture_scale_y = 100;
		}
		return true;
	}
	return false;
}

static bool perform_table_word(RtfReader *reader, const char *word, int value, bool has_value) {
	#define IS(text) (SDL_strcmp(word, text) == 0)
	RtfCell *cell = &reader->current;
	RtfParagraph *paragraph = &get_state(reader)->paragraph;
	RtfTable *table = &reader->tables[SDL_max(paragraph->depth, 1) - 1];
	if (IS("trowd")) {
		table->definition_count = 0;
		*cell = (RtfCell){0};
	} else if (IS("cellx")) {
		cell->right = (float)value / TWIPS;
		if (table->definition_count < CELL_LIMIT) table->definition[table->definition_count++] = *cell;
		*cell = (RtfCell){0};
	} else if (IS("clcbpat")) cell->background = value > 0 && value < reader->color_count ? reader->colors[value] : (SDL_Color){0};
	else if (IS("clvertalc")) cell->alignment = TEXT_VERTICAL_MIDDLE;
	else if (IS("clvertalb")) cell->alignment = TEXT_VERTICAL_BOTTOM;
	else if (IS("clvmgf")) cell->begins_rows = true;
	else if (IS("clvmrg")) cell->continues_rows = true;
	else if (IS("clmgf")) cell->begins_columns = true;
	else if (IS("clmrg")) cell->continues_columns = true;
	else if (SDL_strncmp(word, "clbrdr", 6) == 0) cell->has_border = true;
	else if (IS("brdrnil") || IS("brdrnone")) cell->has_border = false;
	else if (IS("intbl")) paragraph->depth = SDL_max(paragraph->depth, 1);
	else if (IS("itap")) paragraph->depth = has_value ? SDL_clamp(value, 0, TEXT_TABLE_DEPTH_LIMIT) : 0;
	else if (IS("cell")) end_cell(reader, 1);
	else if (IS("nestcell")) end_cell(reader, SDL_max(paragraph->depth, 2));
	else if (IS("row")) end_row(reader, 1);
	else if (IS("nestrow")) end_row(reader, SDL_max(paragraph->depth, 2));
	else return false;
	return true;
}

static void perform_word(RtfReader *reader, const char *word, int value, bool has_value) {
	RtfState *state = get_state(reader);
	RtfParagraph *paragraph = &state->paragraph;
	TextStyle *style = &state->style;
	const bool on = !has_value || value != 0;
	if (IS("uc")) state->skip_count = SDL_clamp(value, 0, 10);
	else if (IS("ansicpg")) reader->codepage = value;
	else if (IS("mac")) reader->codepage = 10000;
	else if (IS("bin")) { // 二进制的图片，不支持
		reader->p += SDL_min((size_t)SDL_max(value, 0), (size_t)(reader->end - reader->p));
	} else if (state->destination == RTF_FONTS) {
		if (IS("f") && reader->font_count < FONT_LIMIT) {
			end_font(reader);
			reader->fonts[reader->font_count++] = (RtfFont){.id = value, .charset = 1};
		} else if (reader->font_count && IS("fcharset")) reader->fonts[reader->font_count - 1].charset = value;
		else if (reader->font_count && IS("fmodern")) reader->fonts[reader->font_count - 1].monospaced = true;
	} else if (state->destination == RTF_COLORS) {
		SDL_Color *color = &reader->colors[SDL_min(reader->color_count, COLOR_LIMIT - 1)];
		if (IS("red")) color->r = (Uint8)value;
		else if (IS("green")) color->g = (Uint8)value;
		else if (IS("blue")) color->b = (Uint8)value;
		reader->color_known = true;
	} else if (state->destination == RTF_LISTS) {
		RtfList *list = get_list(reader);
		if (IS("list") && reader->list_count < LIST_LIMIT) reader->lists[reader->list_count++] = (RtfList){0};
		else if (list && IS("listlevel") && list->level_count < LEVEL_COUNT) list->level_count++;
		else if (list && list->level_count && (IS("levelnfc") || IS("levelnfcn"))) list->markers[list->level_count - 1] = get_marker(value);
		else if (list && list->level_count && IS("levelstartat")) list->starts[list->level_count - 1] = value > 1 ? value : 0;
		else if (list && IS("listid")) list->id = value;
	} else if (state->destination == RTF_LEVEL_TEXT) {
		if (IS("u")) set_bullet(reader, (Uint32)(value < 0 ? value + 65536 : value));
	} else if (state->destination == RTF_OVERRIDES) {
		if (IS("listoverride") && reader->override_count < LIST_LIMIT) reader->overrides[reader->override_count++].number = 0;
		else if (reader->override_count && IS("listid")) reader->overrides[reader->override_count - 1].list_id = value;
		else if (reader->override_count && IS("ls")) reader->overrides[reader->override_count - 1].number = value;
	} else if (state->destination == RTF_PICTURE) {
		if (IS("pngblip") || IS("jpegblip")) reader->picture_known = true;
		else if (IS("picwgoal")) reader->picture_width = (float)value / TWIPS;
		else if (IS("pichgoal")) reader->picture_height = (float)value / TWIPS;
		else if (IS("picscalex")) reader->picture_scale_x = SDL_clamp(value, 1, 1000);
		else if (IS("picscaley")) reader->picture_scale_y = SDL_clamp(value, 1, 1000);
	} else if (IS("u")) {
		add_codepoint(reader, (Uint32)(value < 0 ? value + 65536 : value));
		reader->skipping = state->skip_count;
	} else if (state->destination == RTF_SKIP) return;
	else if (perform_table_word(reader, word, value, has_value)) return;
	else if (IS("par") || IS("line") || IS("sect") || IS("page") || IS("column")) end_paragraph(reader);
	else if (IS("tab")) add_text(reader, "\t", 1);
	else if (IS("emdash")) add_codepoint(reader, 0x2014);
	else if (IS("endash")) add_codepoint(reader, 0x2013);
	else if (IS("lquote")) add_codepoint(reader, 0x2018);
	else if (IS("rquote")) add_codepoint(reader, 0x2019);
	else if (IS("ldblquote")) add_codepoint(reader, 0x201C);
	else if (IS("rdblquote")) add_codepoint(reader, 0x201D);
	else if (IS("bullet")) add_codepoint(reader, 0x2022);
	else if (IS("emspace")) add_codepoint(reader, 0x2003);
	else if (IS("enspace")) add_codepoint(reader, 0x2002);
	else if (IS("plain")) {
		const Uint32 kept = style->attributes & TEXT_LINK;
		*style = (TextStyle){.attributes = kept, .link = style->link};
		set_font(reader, reader->default_font);
	} else if (IS("f")) set_font(reader, value);
	else if (IS("deff")) reader->default_font = value;
	else if (IS("fs")) {
		style->attributes |= TEXT_SIZE;
		style->size = SDL_clamp((float)value / 2, 1, 500);
	} else if (IS("b")) {
		style->weight = FONT_WEIGHT_BOLD;
		style->attributes = on ? style->attributes | TEXT_WEIGHT : style->attributes & ~(Uint32)TEXT_WEIGHT;
	} else if (IS("i")) {
		style->italic = true;
		style->attributes = on ? style->attributes | TEXT_ITALIC : style->attributes & ~(Uint32)TEXT_ITALIC;
	} else if (IS("ul") || IS("uld") || IS("uldash") || IS("ulw") || IS("uldb") || IS("ulth")) {
		style->underline = IS("uldb") ? TEXT_LINE_DOUBLE : IS("ulth") ? TEXT_LINE_THICK : TEXT_LINE_SINGLE;
		style->attributes = on ? style->attributes | TEXT_UNDERLINE : style->attributes & ~(Uint32)TEXT_UNDERLINE;
	} else if (IS("ulnone")) style->attributes &= ~(Uint32)TEXT_UNDERLINE;
	else if (IS("strike") || IS("striked")) {
		style->strikethrough = IS("striked") ? TEXT_LINE_DOUBLE : TEXT_LINE_SINGLE;
		style->attributes = on ? style->attributes | TEXT_STRIKETHROUGH : style->attributes & ~(Uint32)TEXT_STRIKETHROUGH;
	} else if (IS("super") || IS("sub") || IS("nosupersub")) {
		const float size = style->attributes & TEXT_SIZE ? style->size : 12;
		style->baseline_offset = IS("super") ? size * 0.35f : size * -0.15f;
		style->attributes = IS("nosupersub") ? style->attributes & ~(Uint32)TEXT_BASELINE_OFFSET : style->attributes | TEXT_BASELINE_OFFSET;
	} else if (IS("up") || IS("dn")) {
		style->baseline_offset = (float)value / (IS("up") ? 2 : -2);
		style->attributes = value ? style->attributes | TEXT_BASELINE_OFFSET : style->attributes & ~(Uint32)TEXT_BASELINE_OFFSET;
	} else if (IS("cf")) set_color(reader, value, false);
	else if (IS("cb") || IS("highlight") || IS("chcbpat")) set_color(reader, value, true);
	else if (IS("v")) state->hidden = on;
	else if (IS("pard")) *paragraph = (RtfParagraph){0};
	else if (IS("ql")) paragraph->alignment = TEXT_ALIGN_NATURAL;
	else if (IS("qc")) paragraph->alignment = TEXT_ALIGN_CENTER;
	else if (IS("qr")) paragraph->alignment = TEXT_ALIGN_RIGHT;
	else if (IS("qj")) paragraph->alignment = TEXT_ALIGN_JUSTIFIED;
	else if (IS("li") || IS("lin")) paragraph->left = (float)value / TWIPS;
	else if (IS("ri") || IS("rin")) paragraph->right = (float)value / TWIPS;
	else if (IS("fi")) paragraph->first = (float)value / TWIPS;
	else if (IS("sb")) paragraph->before = (float)value / TWIPS;
	else if (IS("sa")) paragraph->after = (float)value / TWIPS;
	else if (IS("sl")) paragraph->line_height = (float)SDL_abs(value) / TWIPS;
	else if (IS("slmult")) {
		if (value && paragraph->line_height > 0) paragraph->line_multiple = paragraph->line_height / 12, paragraph->line_height = 0; // 240 为单倍
		if (paragraph->line_multiple == 1) paragraph->line_multiple = 0;
	} else if (IS("ls")) paragraph->list = value;
	else if (IS("ilvl")) paragraph->level = value;
	#undef IS
}

// MARK: ---读取---
static void read_control(RtfReader *reader, bool optional) {
	const char *p = reader->p, *end = reader->end;
	if (p == end) return;
	RtfState *state = get_state(reader);
	if (!SDL_isalpha((Uint8)*p)) {
		const char c = *p++;
		reader->p = p;
		if (c == '\'') {
			if (end - p < 2) return;
			const char hex[3] = {p[0], p[1], 0};
			reader->p += 2;
			if (reader->skipping > 0) {
				reader->skipping--;
				return;
			}
			const char byte = (char)SDL_strtol(hex, NULL, 16);
			if (byte && (state->destination == RTF_TEXT || state->destination == RTF_INSTRUCTION)) text_buffer_add(&reader->bytes, &byte, 1);
			return;
		}
		if (c == '*') {
			if (reader->p < end && *reader->p == '\\') {
				reader->p++;
				read_control(reader, true);
			}
			return;
		}
		if (c == '\n' || c == '\r') end_paragraph(reader);
		else if (reader->skipping > 0) reader->skipping--;
		else if (c == '~') add_codepoint(reader, 0xA0);
		else if (c == '-') add_codepoint(reader, 0xAD);
		else if (c == '_') add_codepoint(reader, 0x2011);
		else if (c == '\\' || c == '{' || c == '}') {
			flush_bytes(reader);
			add_text(reader, &c, 1);
		}
		return;
	}
	char word[32];
	size_t length = 0;
	while (p < end && SDL_isalpha((Uint8)*p)) {
		if (length + 1 < sizeof word) word[length++] = *p;
		p++;
	}
	word[length] = 0;
	const bool negative = p + 1 < end && *p == '-' && SDL_isdigit((Uint8)p[1]);
	p += negative;
	const bool has_value = p < end && SDL_isdigit((Uint8)*p);
	int value = 0;
	for (; p < end && SDL_isdigit((Uint8)*p); p++) value = value < 100000000 ? value * 10 + (*p - '0') : value;
	if (p < end && *p == ' ') p++; // 分隔用的空格
	reader->p = p;
	if (SDL_strcmp(word, "u") != 0) reader->skipping = 0;
	flush_bytes(reader);
	if (begin_destination(reader, word)) return;
	if (optional) state->destination = RTF_SKIP; // 不认识的 \* 整个跳过
	else perform_word(reader, word, negative ? -value : value, has_value);
}

static void read_plain(RtfReader *reader) {
	const char *start = reader->p;
	RtfState *state = get_state(reader);
	while (reader->p < reader->end && !SDL_strchr("\\{}\r\n", *reader->p)) reader->p++;
	size_t length = (size_t)(reader->p - start);
	if (!length) { // 文件中的 0
		reader->p++;
		return;
	}
	const size_t skipped = SDL_min((size_t)SDL_max(reader->skipping, 0), length);
	reader->skipping = 0;
	start += skipped;
	length -= skipped;
	if (!length) return;
	flush_bytes(reader);
	switch (state->destination) {
		case RTF_FONTS: {
			RtfFont *font = reader->font_count ? &reader->fonts[reader->font_count - 1] : NULL;
			if (font && *start != ';') SDL_strlcat(font->name, start, SDL_min(SDL_strlen(font->name) + length + 1, sizeof font->name));
			break;
		}
		case RTF_COLORS:
			for (size_t i = 0; i < length; i++) {
				if (start[i] != ';') continue;
				if (reader->color_count < COLOR_LIMIT) reader->colors[reader->color_count++].a = reader->color_known ? 255 : 0; // 没有写数值的为默认颜色
				reader->color_known = false;
			}
			break;
		case RTF_PICTURE: text_buffer_add(&reader->picture, start, length); break;
		case RTF_LEVEL_TEXT: set_bullet(reader, (Uint8)*start); break;
		default: {
			bool ascii = true;
			for (size_t i = 0; i < length; i++) ascii &= (Uint8)start[i] < 0x80 && start[i];
			if (ascii) add_text(reader, start, length);
			else for (size_t i = 0; i < length; i++) if (start[i]) text_buffer_add(&reader->bytes, start + i, 1);
			break;
		}
	}
}

static void begin_group(RtfReader *reader) {
	flush_bytes(reader);
	if (reader->depth + 1 == DEPTH_LIMIT) {
		reader->ignored_depth++;
		return;
	}
	reader->stack[reader->depth + 1] = reader->stack[reader->depth];
	reader->depth++;
}

static void end_group(RtfReader *reader) {
	flush_bytes(reader);
	reader->skipping = 0;
	if (reader->ignored_depth) {
		reader->ignored_depth--;
		return;
	}
	if (!reader->depth) return;
	const RtfDestination ended = get_state(reader)->destination, outer = reader->stack[reader->depth - 1].destination;
	if (ended == RTF_PICTURE && outer != RTF_PICTURE) end_picture(reader);
	if (ended == RTF_FONTS && outer != RTF_FONTS) {
		end_font(reader);
		reader->depth--;
		set_font(reader, reader->default_font);
		return;
	}
	const RtfParagraph paragraph = get_state(reader)->paragraph;
	reader->depth--;
	if (ended == RTF_TEXT && outer == RTF_TEXT && !text_importer_is_empty(&reader->importer)) get_state(reader)->paragraph.depth = paragraph.depth;
}

AttributedText *attributed_text_create_rtf(const char *rtf, size_t length) {
	while (length && (*rtf == ' ' || *rtf == '\n' || *rtf == '\r')) rtf++, length--;
	if (length < 6 || SDL_strncmp(rtf, "{\\rtf", 5) != 0) {
		SDL_SetError("Not an RTF document");
		return NULL;
	}
	RtfReader *reader = SDL_calloc(1, sizeof *reader);
	if (!reader || !text_importer_init(&reader->importer)) {
		SDL_free(reader);
		return NULL;
	}
	reader->p = rtf;
	reader->end = rtf + length;
	reader->stack[0].skip_count = 1;
	while (reader->p < reader->end) {
		const char c = *reader->p;
		if (c == '{') begin_group(reader), reader->p++;
		else if (c == '}') end_group(reader), reader->p++;
		else if (c == '\\') reader->p++, read_control(reader, false);
		else if (c == '\r' || c == '\n') reader->p++;
		else read_plain(reader);
	}
	flush_bytes(reader);
	reader->depth = 0;
	reader->stack[0].destination = RTF_TEXT;
	while (reader->importer.depth) close_table(reader);
	AttributedText *text = text_importer_finish(&reader->importer);
	for (int i = 0; i < reader->link_count; i++) SDL_free(reader->links[i]);
	SDL_free(reader->bytes.data);
	SDL_free(reader->instruction.data);
	SDL_free(reader->picture.data);
	SDL_free(reader);
	return text;
}

// MARK: ---写出---
// 一行的格子。跨行的格子在下面几行中也要写出，标明继续。
typedef struct RowCell {
	const TextTableCell *cell;
	bool continues;
} RowCell;

typedef struct RowState {
	RowCell cells[CELL_LIMIT];
	int count, next;
} RowState;

typedef struct RtfWriter {
	TextBuffer buffer;
	const AttributedText *text;
	SDL_Color *colors;
	int color_count;
	RowState rows[TEXT_TABLE_DEPTH_LIMIT]; // 每一层表格正在写出的一行
} RtfWriter;

static int get_color_index(RtfWriter *writer, SDL_Color color) {
	for (int i = 0; i < writer->color_count; i++) {
		const SDL_Color *known = &writer->colors[i];
		if (known->r == color.r && known->g == color.g && known->b == color.b) return i + 1;
	}
	SDL_Color *colors = SDL_realloc(writer->colors, (size_t)(writer->color_count + 1) * sizeof *colors);
	if (!colors) return 0;
	writer->colors = colors;
	colors[writer->color_count++] = color;
	return writer->color_count;
}

static void write_string(TextBuffer *buffer, const char *string, size_t length) {
	while (length) {
		const Uint32 cp = SDL_StepUTF8(&string, &length);
		if (cp == '\\' || cp == '{' || cp == '}') text_buffer_print(buffer, "\\%c", (int)cp);
		else if (cp == '\t') text_buffer_print(buffer, "\\tab ");
		else if (cp < 0x80) text_buffer_add(buffer, &(char){(char)cp}, 1);
		else if (cp < 0x10000) text_buffer_print(buffer, "\\u%d ", cp > 0x7FFF ? (int)cp - 65536 : (int)cp);
		else text_buffer_print(buffer, "\\u%d \\u%d ", (int)(0xD800 + ((cp - 0x10000) >> 10)) - 65536, (int)(0xDC00 + ((cp - 0x10000) & 0x3FF)) - 65536);
	}
}

static void write_image(RtfWriter *writer, const TextAttachment *attachment) {
	static const char digits[] = "0123456789abcdef";
	size_t size = 0;
	Uint8 *data = text_export_png(attachment->image, &size);
	if (data) {
		text_buffer_print(&writer->buffer, "{\\*\\shppict{\\pict\\pngblip\\picw%d\\pich%d\\picwgoal%d\\pichgoal%d ", attachment->image->w, attachment->image->h, (int)(attachment->width * TWIPS), (int)(attachment->height * TWIPS));
		for (size_t i = 0; i < size; i++) text_buffer_add(&writer->buffer, (char[]){digits[data[i] >> 4], digits[data[i] & 15]}, 2);
		text_buffer_print(&writer->buffer, "}}");
	}
	SDL_free(data);
}

static void write_run(RtfWriter *writer, const TextStyleRun *run, size_t start, size_t length) {
	TextBuffer *buffer = &writer->buffer;
	const TextStyle *style = &run->style;
	const Uint32 set = style->attributes;
	if (run->attachment.view) return;
	const bool has_link = text_style_is_link(style);
	if (has_link) {
		text_buffer_print(buffer, "{\\field{\\*\\fldinst{HYPERLINK \"");
		for (const char *p = style->link; *p;) { // 地址用引号括起来，里面的引号需要转义
			const size_t length = strcspn(p, "\"");
			write_string(buffer, p, length);
			if (p[length]) text_buffer_print(buffer, "%%22");
			p += length + (p[length] != 0);
		}
		text_buffer_print(buffer, "\"}}{\\fldrslt ");
	}
	text_buffer_print(buffer, "{\\f%d\\fs%d", set & TEXT_MONOSPACED && style->monospaced ? 1 : 0, (int)SDL_lroundf((set & TEXT_SIZE ? style->size : 13) * 2));
	if (set & TEXT_WEIGHT && style->weight == FONT_WEIGHT_BOLD) text_buffer_print(buffer, "\\b");
	if (set & TEXT_ITALIC && style->italic) text_buffer_print(buffer, "\\i");
	if (set & TEXT_UNDERLINE && style->underline) text_buffer_print(buffer, style->underline == TEXT_LINE_DOUBLE ? "\\uldb" : style->underline == TEXT_LINE_THICK ? "\\ulth" : "\\ul");
	if (set & TEXT_STRIKETHROUGH && style->strikethrough) text_buffer_print(buffer, "\\strike");
	if (set & TEXT_COLOR) text_buffer_print(buffer, "\\cf%d", get_color_index(writer, style->color));
	if (set & TEXT_BACKGROUND) text_buffer_print(buffer, "\\cb%d\\highlight%d", get_color_index(writer, style->background), get_color_index(writer, style->background));
	if (set & TEXT_BASELINE_OFFSET && style->baseline_offset != 0) text_buffer_print(buffer, "\\%s%d", style->baseline_offset > 0 ? "up" : "dn", (int)SDL_lroundf(SDL_fabsf(style->baseline_offset) * 2));
	text_buffer_print(buffer, " ");
	if (run->attachment.image) write_image(writer, &run->attachment);
	else write_string(buffer, attributed_text_get_string(writer->text) + start, length);
	text_buffer_print(buffer, "}");
	if (has_link) text_buffer_print(buffer, "}}");
}

static void write_runs(RtfWriter *writer, size_t start, size_t length) {
	int count;
	const TextStyleRun *runs = attributed_text_get_runs(writer->text, &count);
	const size_t end = start + length;
	for (int i = 0; i < count && runs[i].start < end; i++) {
		const size_t stop = i + 1 < count ? runs[i + 1].start : attributed_text_get_length(writer->text);
		if (stop > start) write_run(writer, &runs[i], SDL_max(runs[i].start, start), SDL_min(stop, end) - SDL_max(runs[i].start, start));
	}
}

// 每种标记各有一个列表，\ls 的编号就是 TextListMarker。
static void write_lists(TextBuffer *buffer) {
	static const struct { int format; const char *symbol; } markers[] = {
		[TEXT_LIST_DISC] = {23, "\\u8226 "}, [TEXT_LIST_CIRCLE] = {23, "\\u9702 "}, [TEXT_LIST_SQUARE] = {23, "\\u9642 "}, [TEXT_LIST_HYPHEN] = {23, "\\u8259 "},
		[TEXT_LIST_DECIMAL] = {0, NULL}, [TEXT_LIST_LOWER_ALPHA] = {4, NULL}, [TEXT_LIST_UPPER_ALPHA] = {3, NULL}, [TEXT_LIST_LOWER_ROMAN] = {2, NULL}, [TEXT_LIST_UPPER_ROMAN] = {1, NULL}
	};
	text_buffer_print(buffer, "{\\*\\listtable");
	for (int i = TEXT_LIST_DISC; i <= TEXT_LIST_UPPER_ROMAN; i++) {
		text_buffer_print(buffer, "{\\list\\listtemplateid%d\\listhybrid", i);
		for (int level = 0; level < LEVEL_COUNT; level++) {
			text_buffer_print(buffer, "{\\listlevel\\levelnfc%d\\levelnfcn%d\\leveljc0\\leveljcn0\\levelfollow0\\levelstartat1{\\leveltext", markers[i].format, markers[i].format);
			if (markers[i].symbol) text_buffer_print(buffer, "\\'01%s;}{\\levelnumbers;}", markers[i].symbol);
			else text_buffer_print(buffer, "\\'02\\'%02x.;}{\\levelnumbers\\'01;}", level);
			text_buffer_print(buffer, "\\fi-360\\li%d\\lin%d}", 720 * (level + 1), 720 * (level + 1));
		}
		text_buffer_print(buffer, "{\\listname ;}\\listid%d}", i);
	}
	text_buffer_print(buffer, "}{\\*\\listoverridetable");
	for (int i = TEXT_LIST_DISC; i <= TEXT_LIST_UPPER_ROMAN; i++) text_buffer_print(buffer, "{\\listoverride\\listid%d\\listoverridecount0\\ls%d}", i, i);
	text_buffer_print(buffer, "}\n");
}

// start 在 cell 中，找到同一行的全部格子。
static void collect_row(const RtfWriter *writer, size_t start, const TextTableCell *cell, RowState *row) {
	const TextTableCell *found[CELL_LIMIT] = {NULL}, *other;
	const char *string = attributed_text_get_string(writer->text);
	const size_t length = attributed_text_get_length(writer->text);
	while (start && text_table_cell_get_ancestor(attributed_text_get_paragraph(writer->text, start - 1).cell, cell->table)) { // 到表格的开头
		start--;
		while (start && string[start - 1] != '\n') start--;
	}
	while (start < length && (other = text_table_cell_get_ancestor(attributed_text_get_paragraph(writer->text, start).cell, cell->table)) && other->row <= cell->row) {
		if (other->row + other->row_span > cell->row) found[other->column] = other;
		const char *next = SDL_strchr(string + start, '\n');
		start = next ? (size_t)(next - string) + 1 : length;
	}
	*row = (RowState){0};
	for (int i = 0; i < CELL_LIMIT; i++) if (found[i]) row->cells[row->count++] = (RowCell){found[i], found[i]->row < cell->row};
}

static void write_row_definition(RtfWriter *writer, const RowCell *cells, int count) {
	TextBuffer *buffer = &writer->buffer;
	const TextTable *table = cells[0].cell->table;
	const int columns = text_table_get_column_count(table);
	float widths[CELL_LIMIT], used = 0;
	int automatic = 0;
	for (int i = 0; i < columns; i++) {
		bool is_fraction;
		const float width = text_table_get_column_width(table, i, &is_fraction);
		widths[i] = is_fraction ? width * 9000 : width * TWIPS; // 总宽约为一页
		used += widths[i];
		automatic += width <= 0;
	}
	for (int i = 0; i < columns; i++) if (widths[i] <= 0) widths[i] = SDL_max((9000 - used) / (float)automatic, 600);
	text_buffer_print(buffer, "\\trowd\\trgaph80\\trleft0");
	for (int i = 0; i < count; i++) {
		const TextTableCell *cell = cells[i].cell;
		float right = 0;
		for (int k = 0; k < cell->column + cell->column_span; k++) right += widths[k];
		if (cells[i].continues) text_buffer_print(buffer, "\\clvmrg");
		else if (cell->row_span > 1) text_buffer_print(buffer, "\\clvmgf");
		text_buffer_print(buffer, cell->style.alignment == TEXT_VERTICAL_TOP ? "\\clvertalt" : cell->style.alignment == TEXT_VERTICAL_MIDDLE ? "\\clvertalc" : "\\clvertalb");
		if (cell->style.background.a) text_buffer_print(buffer, "\\clcbpat%d", get_color_index(writer, cell->style.background));
		static const char sides[] = "tlbr";
		for (int k = 0; cell->style.border_width > 0 && k < 4; k++) {
			text_buffer_print(buffer, "\\clbrdr%c\\brdrs\\brdrw%d\\brdrcf%d", sides[k], (int)(cell->style.border_width * TWIPS), get_color_index(writer, cell->style.border_color));
		}
		text_buffer_print(buffer, "\\cellx%d", (int)right);
	}
	text_buffer_print(buffer, "\n");
}

static void write_paragraph_style(RtfWriter *writer, const ParagraphStyle *style) {
	TextBuffer *buffer = &writer->buffer;
	text_buffer_print(buffer, style->cell ? "\\pard\\intbl\\itap%d" : "\\pard", text_table_cell_get_depth(style->cell));
	if (style->alignment == TEXT_ALIGN_CENTER) text_buffer_print(buffer, "\\qc");
	if (style->alignment == TEXT_ALIGN_RIGHT) text_buffer_print(buffer, "\\qr");
	if (style->alignment == TEXT_ALIGN_JUSTIFIED) text_buffer_print(buffer, "\\qj");
	if (style->spacing_before > 0) text_buffer_print(buffer, "\\sb%d", (int)(style->spacing_before * TWIPS));
	if (style->spacing > 0) text_buffer_print(buffer, "\\sa%d", (int)(style->spacing * TWIPS));
	if (style->line_height_multiple > 0) text_buffer_print(buffer, "\\sl%d\\slmult1", (int)SDL_lroundf(style->line_height_multiple * 240));
	else if (style->min_line_height > 0) text_buffer_print(buffer, "\\sl%d\\slmult0", (int)(style->min_line_height * TWIPS));
	if (style->tail_indent > 0) text_buffer_print(buffer, "\\ri%d", (int)(style->tail_indent * TWIPS));
	if (style->list_marker) text_buffer_print(buffer, "\\li%d\\fi-360\\ls%d\\ilvl%d", 720 * (style->list_level + 1), style->list_marker, SDL_min(style->list_level, LEVEL_COUNT - 1));
	else if (style->indent > 0 || style->first_line_indent > 0) text_buffer_print(buffer, "\\li%d\\fi%d", (int)(style->indent * TWIPS), (int)((style->first_line_indent - style->indent) * TWIPS));
	text_buffer_print(buffer, " ");
}

// 不认识列表的应用显示这里的文字。
static void write_list_text(RtfWriter *writer, const ExportedParagraph *paragraph) {
	static const char *const symbols[] = {"", "\\u8226 ", "\\u9702 ", "\\u9642 ", "\\u8259 "};
	const TextListMarker marker = paragraph->style.list_marker;
	if (!marker) return;
	text_buffer_print(&writer->buffer, "{\\listtext\\tab ");
	if (marker <= TEXT_LIST_HYPHEN) text_buffer_print(&writer->buffer, "%s", symbols[marker]);
	else if (marker == TEXT_LIST_LOWER_ALPHA || marker == TEXT_LIST_UPPER_ALPHA) text_buffer_print(&writer->buffer, "%c.", (marker == TEXT_LIST_LOWER_ALPHA ? 'a' : 'A') + (paragraph->number - 1) % 26);
	else text_buffer_print(&writer->buffer, "%d.", paragraph->number);
	text_buffer_print(&writer->buffer, "\\tab }");
}

static void write_continued(RtfWriter *writer, int depth) {
	RowState *row = &writer->rows[depth - 1];
	for (; row->next < row->count && row->cells[row->next].continues; row->next++) text_buffer_print(&writer->buffer, "\\pard\\intbl\\itap%d\\%s\n", depth, depth > 1 ? "nestcell" : "cell");
}

static void begin_cell(RtfWriter *writer, size_t start, const TextTableCell *cell, int depth) {
	RowState *row = &writer->rows[depth - 1];
	if (row->next == row->count) {
		collect_row(writer, start, cell, row);
		if (depth == 1) write_row_definition(writer, row->cells, row->count);
	}
	write_continued(writer, depth);
}

// 里面的表格一行结束之后才写出定义，与 Word 相同。
static void finish_cell(RtfWriter *writer, int depth) {
	RowState *row = &writer->rows[depth - 1];
	text_buffer_print(&writer->buffer, depth > 1 ? "\\nestcell\n" : "\\cell\n");
	row->next++;
	write_continued(writer, depth);
	if (row->next < row->count) return;
	if (depth > 1) {
		text_buffer_print(&writer->buffer, "{\\*\\nesttableprops");
		write_row_definition(writer, row->cells, row->count);
	}
	text_buffer_print(&writer->buffer, depth > 1 ? "\\nestrow}\n" : "\\row\n");
}

char *attributed_text_copy_rtf(const AttributedText *text, size_t *length) {
	RtfWriter writer = {.text = text};
	TextExporter exporter = {.text = text};
	ExportedParagraph paragraph;
	while (text_exporter_next(&exporter, &paragraph)) {
		const TextTableCell *cells[TEXT_TABLE_DEPTH_LIMIT], *cell = paragraph.style.cell; // 由外到内
		const int depth = text_table_cell_get_depth(cell);
		for (int i = depth - 1; i >= 0; i--, cell = text_table_get_container(cell->table)) cells[i] = cell;
		for (int i = 0; i < depth; i++) {
			if (text_table_cell_get_ancestor(paragraph.previous_cell, cells[i]->table) != cells[i]) begin_cell(&writer, paragraph.start, cells[i], i + 1);
		}
		write_paragraph_style(&writer, &paragraph.style);
		write_list_text(&writer, &paragraph);
		write_runs(&writer, paragraph.start, paragraph.length);
		bool finished = false;
		for (int i = depth - 1; i >= 0; i--) {
			if (text_table_cell_get_ancestor(paragraph.next_cell, cells[i]->table) == cells[i]) break;
			finish_cell(&writer, i + 1);
			finished = true;
		}
		if (!finished && !paragraph.last) text_buffer_print(&writer.buffer, "\\par\n");
	}
	// 颜色在前面，写完之后才知道用了哪些。
	TextBuffer result = {0};
	text_buffer_print(&result, "{\\rtf1\\ansi\\ansicpg1252\\deff0\\uc0{\\fonttbl{\\f0\\fswiss\\fcharset0 Helvetica;}{\\f1\\fmodern\\fcharset0 %s;}}\n{\\colortbl;",
#ifdef SDL_PLATFORM_APPLE
		"Menlo-Regular"
#else
		"Courier New"
#endif
	);
	for (int i = 0; i < writer.color_count; i++) text_buffer_print(&result, "\\red%d\\green%d\\blue%d;", writer.colors[i].r, writer.colors[i].g, writer.colors[i].b);
	text_buffer_print(&result, "}\n");
	write_lists(&result);
	if (writer.buffer.data) text_buffer_add(&result, writer.buffer.data, writer.buffer.length);
	text_buffer_print(&result, "}");
	result.failed |= writer.buffer.failed;
	SDL_free(writer.buffer.data);
	SDL_free(writer.colors);
	return text_buffer_finish(&result, length);
}

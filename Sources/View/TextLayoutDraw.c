#include "TextLayoutDraw.h"
#include "TextDraw.h"
#include "ViewClass.h"

#define UNDERLINE_OFFSET 2.0f // 渲染属性的下划线到基线的距离

typedef struct FragmentDraw {
	TextLayoutManager *manager;
	size_t start; // 这一段在全文中的位置
	SDL_FPoint origin;
	SDL_Color color;
	ViewDrawContext *ctx;
	TextStyle style;
	const StringRange *limit; // 只画其中的字，在全文中的位置。为 NULL 时不限制
	bool failed;
} FragmentDraw;

static bool draw_rect(SDL_FRect rect, SDL_Color color, ViewDrawContext *ctx) {
	const View shape = {.x = rect.x, .y = rect.y, .width = rect.w, .height = rect.h, .background = background_color(color), .opacity = 1};
	return view_draw_background(&shape, ctx);
}

// MARK: ---渲染属性---
static bool get_color(void *context, size_t offset, SDL_Color *color) {
	const FragmentDraw *draw = context;
	const TextStyle style = text_layout_manager_get_rendering(draw->manager, draw->start + offset, NULL);
	*color = style.color;
	return style.attributes & TEXT_COLOR;
}

static bool SDLCALL draw_background(void *context, StringRange range, SDL_FRect rect, float baseline) {
	(void)range, (void)baseline;
	FragmentDraw *draw = context;
	rect.x += draw->origin.x;
	rect.y += draw->origin.y;
	draw->failed = !draw_rect(rect, draw->style.background, draw->ctx);
	return !draw->failed;
}

static bool draw_line(FragmentDraw *draw, TextLineStyle style, SDL_FRect rect, float y, float thickness) {
	const SDL_Color color = draw->style.attributes & TEXT_LINE_COLOR ? draw->style.line_color : draw->style.attributes & TEXT_COLOR ? draw->style.color : draw->color;
	if (style == TEXT_LINE_NONE) return true;
	if (style == TEXT_LINE_THICK) thickness *= 2;
	rect = (SDL_FRect){rect.x + draw->origin.x, y + draw->origin.y, rect.w, thickness};
	if (!draw_rect(rect, color, draw->ctx)) return false;
	rect.y += thickness * 2;
	return style != TEXT_LINE_DOUBLE || draw_rect(rect, color, draw->ctx);
}

static bool SDLCALL draw_lines(void *context, StringRange range, SDL_FRect rect, float baseline) {
	(void)range;
	FragmentDraw *draw = context;
	const TextStyle *style = &draw->style;
	TTF_Font *font = text_layout_manager_get_font(draw->manager);
	const float size = font ? TTF_GetFontSize(font) : 13;
	if (style->attributes & TEXT_UNDERLINE) draw->failed |= !draw_line(draw, style->underline, rect, baseline + UNDERLINE_OFFSET, 1);
	if (style->attributes & TEXT_STRIKETHROUGH) draw->failed |= !draw_line(draw, style->strikethrough, rect, baseline - size * 0.26f, 1);
	return !draw->failed;
}

// 依次处理这一段中设置了 attributes 的部分。
static bool draw_rendering(FragmentDraw *draw, StringRange range, Uint32 attributes, bool (SDLCALL *body)(void *, StringRange, SDL_FRect, float)) {
	const size_t end = range.start + range.length;
	for (size_t at = range.start; at < end;) {
		StringRange effective;
		draw->style = text_layout_manager_get_rendering(draw->manager, at, &effective);
		const size_t stop = SDL_min(effective.start + effective.length, end);
		if (stop <= at) break;
		if (draw->style.attributes & attributes) text_layout_manager_enumerate_segments(draw->manager, (StringRange){at, stop - at}, TEXT_SEGMENT_STANDARD, body, draw);
		if (draw->failed) return false;
		at = stop;
	}
	return true;
}

static void style_link(void *context, size_t offset, TextStyle *style) {
	const FragmentDraw *draw = context;
	const char *link = style->link;
	text_layout_manager_get_delegate(draw->manager)->style_link(draw->manager, link, draw->start + offset, style);
	style->link = link;
}

// MARK: ---列表---
static void write_roman(char *text, size_t size, int number, bool upper) {
	static const struct { int value; const char *letters; } parts[] = {
		{1000, "m"}, {900, "cm"}, {500, "d"}, {400, "cd"}, {100, "c"}, {90, "xc"}, {50, "l"}, {40, "xl"}, {10, "x"}, {9, "ix"}, {5, "v"}, {4, "iv"}, {1, "i"}
	};
	*text = 0;
	for (size_t i = 0; i < SDL_arraysize(parts); i++) {
		for (; number >= parts[i].value; number -= parts[i].value) SDL_strlcat(text, parts[i].letters, size);
	}
	for (char *p = text; upper && *p; p++) *p = (char)SDL_toupper(*p);
	SDL_strlcat(text, ".", size);
}

// 超过 26 项时为 aa、ab，与系统相同。
static void write_letters(char *text, size_t size, int number, char first) {
	char letters[8], *p = letters + sizeof letters - 1;
	*p = 0;
	for (; number > 0 && p > letters; number = (number - 1) / 26) *--p = (char)(first + (number - 1) % 26);
	SDL_snprintf(text, size, "%s.", p);
}

static void write_marker(char *text, size_t size, TextListMarker marker, int number) {
	static const char *const symbols[] = {[TEXT_LIST_NONE] = "", [TEXT_LIST_DISC] = "•", [TEXT_LIST_CIRCLE] = "◦", [TEXT_LIST_SQUARE] = "▪", [TEXT_LIST_HYPHEN] = "⁃"};
	if (marker <= TEXT_LIST_HYPHEN) SDL_strlcpy(text, symbols[marker], size);
	else if (marker == TEXT_LIST_DECIMAL) SDL_snprintf(text, size, "%d.", number);
	else if (marker <= TEXT_LIST_UPPER_ALPHA) write_letters(text, size, number, marker == TEXT_LIST_LOWER_ALPHA ? 'a' : 'A');
	else write_roman(text, size, SDL_min(number, 3999), marker == TEXT_LIST_UPPER_ROMAN);
}

static bool draw_block(TextLayout *layout, const TextLine *lines, int count, SDL_FRect rect, TTF_Font *font, float alignment, SDL_Color color, FragmentDraw *draw, SDL_Color link_color) {
	static const ViewClass plain;
	const View box = {.x = rect.x, .y = rect.y, .width = rect.w, .height = rect.h, .opacity = 1, .alignment_x = alignment, .view_class = &plain};
	TextBlock block = {
		.text = text_layout_get_text(layout), .layout = layout, .lines = lines, .line_count = count, .height = rect.h, .font = font,
		.color = color, .link_color = link_color, .shown_size = TTF_GetFontSize(font), .shown_weight = font_get_weight(font), .context = draw
	};
	if (text_layout_manager_has_rendering(draw->manager)) block.get_color = get_color;
	if (text_layout_manager_get_delegate(draw->manager)->style_link) block.style_link = style_link;
	if (draw->limit) {
		const size_t start = SDL_max(draw->limit->start, draw->start), end = SDL_max(draw->limit->start + draw->limit->length, start);
		block.limits_range = true;
		block.shown_range = (StringRange){start - draw->start, end - start};
	}
	return text_block_draw(&block, &box, draw->ctx);
}

// 标记使用第一个字的字体，基线与第一行相同。
static bool draw_marker(FragmentDraw *draw, int index, TextLayout *text, const TextLine *text_lines) {
	TextLayoutManager *manager = draw->manager;
	const ParagraphStyle style = text_layout_manager_get_paragraph_style(manager, index);
	if (!style.list_marker) return true;
	const TextLineFragment line = text_layout_manager_get_line(manager, index, 0);
	TTF_Font *font = text_layout_manager_get_font(manager);
	char marker[32];
	int count = 0;
	float height;
	const TextRun *runs = text && text_lines ? text_layout_get_runs(text, text_lines, &count) : NULL;
	if (runs && count && !runs[0].is_attachment) font = runs[0].style->font;
	write_marker(marker, sizeof marker, style.list_marker, text_layout_manager_get_list_number(manager, index));
	const size_t length = SDL_strlen(marker);
	if (line.right_to_left && style.list_marker >= TEXT_LIST_DECIMAL) {
		SDL_memmove(marker + 1, marker, length);
		marker[0] = '.';
		marker[length] = 0;
	}
	TextLayout *layout = text_layout_measure(NULL, marker, NULL, font, NULL);
	if (!layout) return false;
	const TextLine *lines = text_layout_wrap(layout, 1000, 0, 0, &count, &height);
	// 从右向左时在文字的右边，编号的点在左边。
	const float x = line.right_to_left ? line.right + TEXT_LIST_INDENT - TEXT_LIST_MARKER - lines[0].width : line.left - TEXT_LIST_INDENT + TEXT_LIST_MARKER;
	const SDL_FRect rect = {draw->origin.x + x, draw->origin.y + line.y + line.ascent - lines[0].ascent, 1000, height};
	static const ViewClass view_class;
	const View box = {.x = rect.x, .y = rect.y, .width = rect.w, .height = rect.h, .opacity = 1, .view_class = &view_class};
	const TextBlock block = {
		.text = marker, .layout = layout, .lines = lines, .line_count = count, .height = height, .font = font, .color = draw->color,
		.shown_size = TTF_GetFontSize(font), .shown_weight = font_get_weight(font)
	};
	const bool ok = text_block_draw(&block, &box, draw->ctx);
	text_layout_destroy(layout);
	return ok;
}

// MARK: ---表格---
static bool draw_cell(const TextCellBox *box, SDL_FPoint origin, ViewDrawContext *ctx) {
	const bool draws_right = box->draws_right, draws_bottom = box->draws_bottom;
	const TextTableCellStyle *style = &box->cell->style;
	const bool collapses = text_table_collapses_borders(box->cell->table);
	const float border = SDL_max(style->border_width, 0), extra = collapses ? border : 0, x = origin.x + box->frame.x, y = origin.y + box->frame.y;
	const float width = box->frame.w + (draws_right ? extra : 0), height = box->frame.h + (draws_bottom ? extra : 0);
	if (style->background.a && !draw_rect((SDL_FRect){x, y, width, height}, style->background, ctx)) return false;
	if (border <= 0 || !style->border_color.a) return true;
	// 右边和下边与旁边的一格共用时，由旁边的画。
	return draw_rect((SDL_FRect){x, y, width, border}, style->border_color, ctx) && draw_rect((SDL_FRect){x, y + border, border, height - border}, style->border_color, ctx) &&
		((collapses && !draws_right) || draw_rect((SDL_FRect){x + width - border, y + border, border, height - border}, style->border_color, ctx)) &&
		((collapses && !draws_bottom) || draw_rect((SDL_FRect){x + border, y + height - border, width - border - (!collapses || draws_right ? border : 0), border}, style->border_color, ctx));
}

// 依次处理看得见的每一段。
static bool draw_visible(TextLayoutManager *manager, SDL_FPoint origin, ViewDrawContext *ctx, bool (*body)(void *context, int index), void *context) {
	const float top = (float)ctx->clip.y / ctx->scale - ctx->offset_y - origin.y, bottom = top + (float)ctx->clip.h / ctx->scale;
	const int count = text_layout_manager_get_fragment_count(manager);
	for (int i = text_layout_manager_get_fragment_at(manager, top).index; i < count; i++) {
		const TextLayoutFragment fragment = text_layout_manager_get_fragment(manager, i);
		const SDL_FRect *frame = fragment.cell ? &fragment.outer_cell_frame : &fragment.frame;
		if (frame->y >= bottom && text_layout_manager_is_row_start(manager, i)) break;
		if (fragment.cell && (frame->y >= bottom || frame->y + frame->h < top)) continue;
		if (!body(context, i)) return false;
	}
	return true;
}

typedef struct VisibleDraw {
	TextLayoutManager *manager;
	SDL_FPoint origin;
	SDL_Color color, link_color;
	ViewDrawContext *ctx;
} VisibleDraw;

// 外面的格子先画，里面的在它上面。
static bool draw_visible_cells(void *context, int index) {
	const VisibleDraw *draw = context;
	TextCellBox boxes[TEXT_TABLE_DEPTH_LIMIT];
	const int count = text_layout_manager_get_cells(draw->manager, index, boxes);
	for (int i = 0; i < count; i++) if (boxes[i].is_first && !draw_cell(&boxes[i], draw->origin, draw->ctx)) return false;
	return true;
}

bool text_layout_manager_draw_tables(TextLayoutManager *manager, SDL_FPoint origin, ViewDrawContext *ctx) {
	VisibleDraw draw = {.manager = manager, .origin = origin, .ctx = ctx};
	return !text_layout_manager_has_tables(manager) || draw_visible(manager, origin, ctx, draw_visible_cells, &draw);
}

// MARK: ---段落---
static bool draw_fragment(TextLayoutManager *manager, int index, SDL_FPoint origin, SDL_Color color, SDL_Color link_color, const StringRange *limit, ViewDrawContext *ctx) {
	const TextLayoutManagerDelegate *delegate = text_layout_manager_get_delegate(manager);
	const TextLine *lines;
	int count, first = 0, last;
	TextLayout *layout = text_layout_manager_get_layout(manager, index, &lines, &count);
	text_layout_manager_validate_rendering(manager, index);
	const TextLayoutFragment fragment = text_layout_manager_get_fragment(manager, index);
	if (!fragment.state) return true;
	FragmentDraw draw = {.manager = manager, .start = fragment.range.start, .origin = origin, .color = color, .limit = limit, .ctx = ctx};
	const bool renders = text_layout_manager_has_rendering(manager) && layout && !limit;
	if (!limit && delegate->draw_fragment && !delegate->draw_fragment(manager, &fragment, origin, true, ctx)) return false;
	if (renders && !draw_rendering(&draw, fragment.range, TEXT_BACKGROUND, draw_background)) return false;
	if (!limit && !draw_marker(&draw, index, layout, lines)) return false;
	if (layout) {
		// 只画看得见的行。裁剪只看整块的高度，所以从段落的开头算起。
		const TextLineFragment line = text_layout_manager_get_line(manager, index, 0);
		const TextContainer container = text_layout_manager_get_container(manager);
		const float y = origin.y + line.y - lines[0].y, top = (float)ctx->clip.y / ctx->scale - ctx->offset_y - y, bottom = top + (float)ctx->clip.h / ctx->scale;
		while (first + 1 < count && lines[first].y + lines[first].height <= top) first++;
		for (last = first + 1; last < count && lines[last].y < bottom;) last++;
		const float width = fragment.cell ? fragment.frame.w : container.width > 0 ? container.width - container.line_fragment_padding * 2 : 1e7f, height = lines[count - 1].y + lines[count - 1].height;
		const float alignment = container.width > 0 || fragment.cell ? text_layout_manager_get_alignment(manager) : 0;
		if (!draw_block(layout, lines + first, last - first, (SDL_FRect){origin.x + (fragment.cell ? fragment.frame.x : container.line_fragment_padding), y, width, height}, text_layout_manager_get_font(manager), alignment, color, &draw, link_color)) return false;
	}
	if (renders && !draw_rendering(&draw, fragment.range, TEXT_UNDERLINE | TEXT_STRIKETHROUGH, draw_lines)) return false;
	return limit || !delegate->draw_fragment || delegate->draw_fragment(manager, &fragment, origin, false, ctx);
}

bool text_layout_manager_draw_fragment(TextLayoutManager *manager, int index, SDL_FPoint origin, SDL_Color color, SDL_Color link_color, ViewDrawContext *ctx) {
	return draw_fragment(manager, index, origin, color, link_color, NULL, ctx);
}

bool text_layout_manager_draw_range(TextLayoutManager *manager, StringRange range, SDL_FPoint origin, SDL_Color color, SDL_Color link_color, ViewDrawContext *ctx) {
	const int count = text_layout_manager_get_fragment_count(manager);
	for (int i = text_layout_manager_get_fragment_for(manager, range.start).index; i < count; i++) {
		if (text_layout_manager_get_fragment(manager, i).range.start >= range.start + range.length) break;
		if (!draw_fragment(manager, i, origin, color, link_color, &range, ctx)) return false;
	}
	return true;
}

static bool draw_visible_fragment(void *context, int index) {
	const VisibleDraw *draw = context;
	return text_layout_manager_draw_fragment(draw->manager, index, draw->origin, draw->color, draw->link_color, draw->ctx);
}

bool text_layout_manager_draw_text(TextLayoutManager *manager, SDL_FPoint origin, SDL_Color color, SDL_Color link_color, ViewDrawContext *ctx) {
	VisibleDraw draw = {manager, origin, color, link_color, ctx};
	return draw_visible(manager, origin, ctx, draw_visible_fragment, &draw);
}

bool text_layout_manager_draw(TextLayoutManager *manager, SDL_FPoint origin, SDL_Color color, SDL_Color link_color, ViewDrawContext *ctx) {
	return text_layout_manager_draw_tables(manager, origin, ctx) && text_layout_manager_draw_text(manager, origin, color, link_color, ctx);
}

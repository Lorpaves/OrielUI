#include "BrowserView.h"
#include "ControlDraw.h"
#include "Label.h"
#include "ScrollView.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSBrowser 中读取。
#define SEPARATOR_WIDTH 1.0f
#define ARROW_WIDTH 16.0f
#define ICON_SIZE 16.0f
#define ICON_GAP 6.0f
#define DEFAULT_COLUMN_WIDTH 140.0f

typedef struct BrowserColumn {
	BrowserView *browser;
	ColumnTableView *table;
	View *separator; // 左边的线，第一栏没有
	void *item;      // 显示谁的子项，第一栏为 NULL
} BrowserColumn;

// 一行：图标、名称和箭头。
typedef struct BrowserCell {
	View base;
	Label label;
	View *image;
	bool has_arrow;
	struct PathCache *arrow_cache;
} BrowserCell;

static const int column_key; // 用地址作为键，由表格找到它是哪一栏

static BrowserView *to_browser(const View *view) {
	return TO_VIEW(view, BrowserView);
}

static BrowserColumn *get_column(const ColumnTableView *table) {
	return view_get_associated_object(&table->base, &column_key);
}

static int get_index(const BrowserColumn *column) {
	const BrowserView *browser = column->browser;
	for (int i = 0; i < browser->column_count; i++) if (browser->columns[i] == column) return i;
	return -1;
}

static bool is_leaf(BrowserView *browser, void *item) {
	return browser->is_leaf ? browser->is_leaf(browser, item) : browser->child_count(browser, item) <= 0;
}

// MARK: ---一行---
static bool SDLCALL layout_cell(View *view, LayoutStep step) {
	BrowserCell *cell = TO_VIEW(view, BrowserCell);
	if (step != LAYOUT_POSITION) return true;
	const float left = cell->image ? ICON_SIZE + ICON_GAP : 0, width = SDL_max(view->width - left - (cell->has_arrow ? ARROW_WIDTH : 0), 0);
	if (cell->image) view_layout_in(cell->image, (SDL_FRect){view->x, view->y + (view->height - ICON_SIZE) / 2, ICON_SIZE, ICON_SIZE});
	view_layout_in(&cell->label.base, (SDL_FRect){view->x + left, view->y, width, -1});
	view_layout_in(&cell->label.base, (SDL_FRect){view->x + left, view->y + (view->height - cell->label.base.height) / 2, width, cell->label.base.height});
	return true;
}

static Size SDLCALL fitting_cell(View *view, float width, float height) {
	(void)width;
	(void)height;
	BrowserCell *cell = TO_VIEW(view, BrowserCell);
	view_fit_width(&cell->label.base);
	view_fit_height(&cell->label.base);
	return (Size){cell->label.base.width + (cell->image ? ICON_SIZE + ICON_GAP : 0) + (cell->has_arrow ? ARROW_WIDTH : 0), SDL_max(cell->label.base.height, ICON_SIZE)};
}

static bool SDLCALL draw_cell(const View *view, ViewDrawContext *ctx) {
	static ControlSymbol arrow = {.data = "M1 1L5 5L1 9", .size = {6, 10}, .stroke = 1.4f};
	BrowserCell *cell = TO_VIEW(view, BrowserCell);
	if (!cell->has_arrow) return true;
	return control_draw_symbol(&arrow, (SDL_FRect){view->x + view->width - 8, view->y + (view->height - 10) / 2, 6, 10}, ctx->label_color.a ? ctx->label_color : COLOR_SECONDARY_LABEL, &cell->arrow_cache, ctx);
}

static void SDLCALL deinit_cell(View *view) {
	BrowserCell *cell = TO_VIEW(view, BrowserCell);
	label_deinit(&cell->label);
	control_clear_symbol(&cell->arrow_cache);
}

static const ViewClass cell_class = {.layout_subviews = layout_cell, .fitting_size = fitting_cell, .draw_content = draw_cell, .get_drawn_bounds = view_draws_nearby, .deinit = deinit_cell};

static BrowserCell *create_cell(void) {
	BrowserCell *cell = calloc(1, sizeof *cell);
	if (!cell) return NULL;
	view_init(&cell->base);
	view_manage_allocation(&cell->base);
	cell->base.view_class = &cell_class;
	cell->base.sizing_rule_horizontal = SIZING_RULE_GROW;
	label_init(&cell->label, NULL);
	label_set_font(&cell->label, 13, FONT_WEIGHT_REGULAR);
	label_set_text_color(&cell->label, COLOR_LABEL);
	cell->label.max_lines = 1;
	view_add_subview(&cell->base, &cell->label.base);
	return cell;
}

static View *SDLCALL get_cell(ColumnTableView *table, int row, int index, View *reused) {
	(void)index;
	const BrowserColumn *column = get_column(table);
	BrowserView *browser = column->browser;
	BrowserCell *cell = reused ? TO_VIEW(reused, BrowserCell) : create_cell();
	if (!cell) return NULL;
	void *item = browser->child_at(browser, column->item, row);
	label_set_text(&cell->label, browser->title_for_item ? browser->title_for_item(browser, item) : NULL);
	cell->has_arrow = !is_leaf(browser, item);
	if (cell->image) view_remove_from_superview(cell->image);
	cell->image = browser->image_for_item ? browser->image_for_item(browser, item) : NULL;
	if (cell->image) {
		view_add_subview(&cell->base, cell->image);
		view_release(cell->image); // 由这一行持有
	}
	view_set_needs_layout(&cell->base);
	return &cell->base;
}

// MARK: ---栏---
static int SDLCALL get_row_count(ColumnTableView *table) {
	const BrowserColumn *column = get_column(table);
	BrowserView *browser = column->browser;
	return browser->child_count ? browser->child_count(browser, column->item) : 0;
}

static void remove_columns(BrowserView *browser, int from) {
	while (browser->column_count > from) {
		BrowserColumn *column = browser->columns[--browser->column_count];
		if (column->separator) view_destroy(column->separator);
		view_destroy(&column->table->base);
		free(column);
	}
	view_set_needs_layout(&browser->base);
}

static void SDLCALL select_row(ColumnTableView *table, int row);

static void SDLCALL double_click_row(ColumnTableView *table, int row) {
	const BrowserColumn *column = get_column(table);
	BrowserView *browser = column->browser;
	if (browser->on_double_click) browser->on_double_click(browser, browser->child_at(browser, column->item, row));
}

static bool add_column(BrowserView *browser, void *item) {
	BrowserColumn **grown = SDL_realloc(browser->columns, (size_t)(browser->column_count + 1) * sizeof *grown), *column = calloc(1, sizeof *column);
	if (grown) browser->columns = grown;
	ColumnTableView *table = grown && column ? column_table_view_create() : NULL;
	if (!table) {
		free(column);
		return false;
	}
	*column = (BrowserColumn){.browser = browser, .table = table, .item = item, .separator = browser->column_count ? view_create() : NULL};
	View *parent = scroll_view_as_view(browser->scroll), *base = &table->base;
	if (column->separator) {
		column->separator->sizing_rule_horizontal = SIZING_RULE_FIXED;
		column->separator->sizing_rule_vertical = SIZING_RULE_GROW;
		column->separator->width = SEPARATOR_WIDTH;
		column->separator->background = background_color(COLOR_SEPARATOR);
		view_add_subview(parent, column->separator);
		view_release(column->separator);
	}
	view_set_associated_object(base, &column_key, column, NULL);
	column_table_view_set_shows_header(table, false);
	column_table_view_add_column(table, NULL, 1); // 只有一列，自动占满
	table->row_count = get_row_count;
	table->view_for_cell = get_cell;
	table->on_select = select_row;
	table->on_double_click = double_click_row;
	base->sizing_rule_horizontal = SIZING_RULE_FIXED;
	base->width = browser->column_width;
	browser->columns[browser->column_count++] = column;
	view_add_subview(parent, base);
	view_release(base);
	browser->reveals_last = true;
	view_set_needs_layout(&browser->base);
	return true;
}

// 选中之后显示下一栏。
static void *open_row(BrowserColumn *column, int row) {
	BrowserView *browser = column->browser;
	void *item = row >= 0 ? browser->child_at(browser, column->item, row) : NULL;
	remove_columns(browser, get_index(column) + 1);
	if (item && !is_leaf(browser, item)) add_column(browser, item);
	return item;
}

static void SDLCALL select_row(ColumnTableView *table, int row) {
	(void)row;
	BrowserColumn *column = get_column(table);
	BrowserView *browser = column->browser;
	open_row(column, table->rows.selected_row);
	if (browser->on_select) browser->on_select(browser, browser_view_get_selected_item(browser));
}

// MARK: ---排列---
// 平分全部宽度，每一栏至少 column_width。
static bool SDLCALL layout_subviews(View *view, LayoutStep step) {
	BrowserView *browser = to_browser(view);
	if (step != LAYOUT_POSITION) return true;
	const EdgeInset insets = view_get_content_insets(view);
	const float available = SDL_max(view->width - insets.left - insets.right, 0);
	const int shown = SDL_max((int)((available + SEPARATOR_WIDTH) / (browser->column_width + SEPARATOR_WIDTH)), 1);
	const float width = SDL_floorf((available - SEPARATOR_WIDTH * (float)(shown - 1)) / (float)shown);
	for (int i = 0; i < browser->column_count; i++) browser->columns[i]->table->base.width = width;
	view_layout_in(scroll_view_as_view(browser->scroll), (SDL_FRect){view->x + insets.left, view->y + insets.top, available, SDL_max(view->height - insets.top - insets.bottom, 0)});
	if (browser->reveals_last) scroll_view_scroll_to(browser->scroll, 1e9f, 0); // 会限制在末尾
	browser->reveals_last = false;
	return true;
}

// MARK: ---键盘---
static int find_focused(const BrowserView *browser) {
	for (int i = 0; i < browser->column_count; i++) if (browser->columns[i]->table->rows.base.is_first_responder) return i;
	return -1;
}

// 列表自己处理上下方向键，左右方向键传到这里。
static bool SDLCALL press_began(View *view, const KeyPress *press) {
	BrowserView *browser = to_browser(view);
	const int focused = find_focused(browser);
	if (focused < 0 || (press->key != SDLK_LEFT && press->key != SDLK_RIGHT) || press->modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
	const int target = focused + (press->key == SDLK_RIGHT ? 1 : -1);
	if (target < 0 || target >= browser->column_count) return true;
	BrowserColumn *column = browser->columns[target];
	TableView *rows = &column->table->rows;
	if (press->key == SDLK_RIGHT) {
		if (!browser->child_count(browser, column->item)) return true;
		table_view_select(rows, 0);
		open_row(column, 0);
	} else {
		remove_columns(browser, focused + 1);
		table_view_select(&browser->columns[focused]->table->rows, -1);
	}
	view_become_first_responder(&rows->base);
	view_set_needs_display(view);
	if (browser->on_select) browser->on_select(browser, browser_view_get_selected_item(browser)); // 里面可能释放 browser
	return true;
}

static const ViewResponder responder = {.press_began = press_began};

// MARK: ---内容---
void browser_view_reload(BrowserView *browser) {
	remove_columns(browser, 0);
	add_column(browser, NULL);
	browser->reveals_last = false;
}

void browser_view_reload_column(BrowserView *browser, int index) {
	if (index < 0 || index >= browser->column_count) return;
	remove_columns(browser, index + 1);
	TableView *rows = &browser->columns[index]->table->rows;
	table_view_select(rows, -1);
	table_view_reload(rows);
	view_set_needs_display(&browser->base);
}

void *browser_view_get_item(const BrowserView *browser, int index) {
	if (index < 0 || index >= browser->column_count) return NULL;
	const BrowserColumn *column = browser->columns[index];
	const int row = column->table->rows.selected_row;
	return row >= 0 ? browser->child_at((BrowserView *)browser, column->item, row) : NULL;
}

void *browser_view_get_selected_item(const BrowserView *browser) {
	for (int i = browser->column_count - 1; i >= 0; i--) {
		void *item = browser_view_get_item(browser, i);
		if (item) return item;
	}
	return NULL;
}

bool browser_view_select_path(BrowserView *browser, void *const *items, int count) {
	if (!browser->column_count) browser_view_reload(browser);
	for (int i = 0; i < count; i++) {
		if (i >= browser->column_count) return false;
		BrowserColumn *column = browser->columns[i];
		const int rows = browser->child_count(browser, column->item);
		int row = 0;
		while (row < rows && browser->child_at(browser, column->item, row) != items[i]) row++;
		if (row == rows) return false;
		table_view_select(&column->table->rows, row);
		table_view_reveal_row(&column->table->rows, row);
		open_row(column, row);
	}
	view_set_needs_display(&browser->base);
	return true;
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	(void)view;
	element->role = ACCESSIBILITY_ROLE_GROUP;
}

static void SDLCALL deinit_browser(View *view) { // 子视图已经销毁
	BrowserView *browser = to_browser(view);
	for (int i = 0; i < browser->column_count; i++) free(browser->columns[i]);
	SDL_free(browser->columns);
	browser->columns = NULL;
	browser->column_count = 0;
}

static const ViewClass browser_class = {.layout_subviews = layout_subviews, .get_accessibility = get_accessibility, .deinit = deinit_browser};

BrowserView *browser_view_create(void) {
	BrowserView *browser = calloc(1, sizeof *browser);
	if (!browser) return NULL;
	View *base = &browser->base;
	view_init(base);
	view_manage_allocation(base);
	base->view_class = &browser_class;
	base->responder = &responder;
	base->sizing_rule_horizontal = base->sizing_rule_vertical = SIZING_RULE_GROW;
	browser->column_width = DEFAULT_COLUMN_WIDTH;
	browser->scroll = scroll_view_create();
	if (!browser->scroll) {
		view_release(base);
		return NULL;
	}
	View *scroll = scroll_view_as_view(browser->scroll);
	scroll->axis = AXIS_HORIZONTAL;
	scroll->sizing_rule_horizontal = scroll->sizing_rule_vertical = SIZING_RULE_GROW;
	scroll_view_set_axes(browser->scroll, true, false);
	view_add_subview(base, scroll);
	view_release(scroll);
	return browser;
}

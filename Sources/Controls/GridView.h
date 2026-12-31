#pragma once
#include "Foundation/StringPool.h"
#include "GridLayout.h"
#include "ScrollView.h"
#include "View/Dragging.h"

// 网格，用法与 UICollectionView 和 UICollectionViewCompositionalLayout 相同。只创建看得见的项，滚出去的留下来重复使用。
// 布局的写法见 GridLayout.h。
//
//	static const GridItem photo = {.width = GRID_FRACTIONAL_WIDTH(1 / 3.0f), .height = GRID_FRACTIONAL_HEIGHT(1), .content_insets = {1, 1, 1, 1}};
//	static const GridGroup row = {
//		.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_FRACTIONAL_WIDTH(1 / 3.0f), .axis = AXIS_HORIZONTAL, .subitems = {&photo}
//	};
//	static const GridSection photos = {.group = &row};
//
//	static int SDLCALL get_item_count(GridView *grid, int section) { return 10000; }
//
//	static View *SDLCALL get_cell(GridView *grid, GridPath path) {
//		Image *image = (Image *)grid_view_dequeue(grid, "photo"); // 优先使用滚出去的项
//		if (!image) image = image_create(NULL);
//		image->surface = thumbnails[path.item]; // 重复使用的项还留着之前的内容，每一项都要设置
//		return &image->base;
//	}
//
//	grid_view_init(&grid);
//	grid.layout = &photos;
//	grid.item_count = get_item_count;
//	grid.cell_for_item = get_cell;
//	view_add_subview(root, &grid.base);
//
// 整体纵向滚动，分区可以各自横向滚动（见 orthogonal_scrolling）。分区之间的距离用 base.spacing，四周的距离用 base.padding。
typedef struct GridView GridView;

// 与 NSIndexPath 相同，没有时两项都为 -1。
typedef struct GridPath {
	int section, item;
} GridPath;

#define GRID_PATH(section_index, item_index) ((GridPath){(section_index), (item_index)})
#define GRID_PATH_NONE GRID_PATH(-1, -1)
static inline GridPath grid_path(int section, int item) { return GRID_PATH(section, item); }
static inline GridPath grid_path_none(void) { return GRID_PATH_NONE; }

// 与 NSCollectionViewDropOperation 相同。
typedef enum GridDropOperation {
	GRID_DROP_ON,    // 放到这一项上，这一项显示为选中
	GRID_DROP_BEFORE // 插到这一项前面，显示一条线。为项数时插到分区的最后
} GridDropOperation;

// 拖动排序和拖放，方法与 UICollectionViewDataSource 和 NSCollectionViewDelegate 相同，用法见 TableView 的 TableDragging。
typedef struct GridDragging {
	// 设置后可以拖动排序，也可以移到其他分区。松开后调用，这时把数据中的 from 移到 to（先取出再放入），不需要再通知网格。
	void (SDLCALL *move_item)(GridView *grid, GridPath from, GridPath to);
	bool (SDLCALL *can_move_item)(GridView *grid, GridPath path); // 默认都可以
	// 限制能放的位置，如不能移到其他分区。proposed 为松开后 path 将在哪里，返回允许的位置。
	GridPath (SDLCALL *target_path)(GridView *grid, GridPath path, GridPath proposed);

	// 设置后可以拖到其他视图和应用。填写 item 的 text、url 或 file，返回 false 时不能拖动这一项。
	bool (SDLCALL *item_for_path)(GridView *grid, GridPath path, DraggingItem *item);
	DragOperation within_application, outside_application; // 允许的操作
	// 放到其他地方，或者取消之后调用。paths 从前到后。operation 为 DRAG_OPERATION_MOVE 时应该移除它们。
	void (SDLCALL *ended)(GridView *grid, const GridPath *paths, int count, DragOperation operation);

	// 接收其他地方的内容。拖动排序不需要设置。
	DragTypes types;
	DragOperation (SDLCALL *validate_drop)(GridView *grid, const DraggingInfo *info, GridPath *path, GridDropOperation *drop);
	bool (SDLCALL *accept_drop)(GridView *grid, const DraggingInfo *info, GridPath path, GridDropOperation drop);
} GridDragging;

struct GridView {
	union {
		View base;
		ScrollView scroll;
	};

	// 数据改变后调用 grid_view_reload。
	int (SDLCALL *section_count)(GridView *grid); // 没有设置时为 1
	int (SDLCALL *item_count)(GridView *grid, int section);
	// 返回显示的视图，大小由布局决定。返回后由网格持有，销毁网格时用 view_destroy 销毁。里面不能再调用 grid_view_reload。
	View *(SDLCALL *cell_for_item)(GridView *grid, GridPath path);
	const GridSection *layout; // 全部分区共用的布局。直接修改时为借用，用 grid_view_set_layout 设置时会复制
	// 每个分区的布局不同，或者需要跟随宽度改变列数时设置，代替 layout。container 为可以使用的大小，宽度改变后会重新调用。
	// 返回的指针需要一直有效，不能指向局部变量，可以用 grid_section_copy 复制后保存。
	const GridSection *(SDLCALL *layout_for_section)(GridView *grid, int section, Size container);
	// 布局中设置了 header、footer 或 has_background 时需要提供，同样可以重复使用。
	View *(SDLCALL *header_for_section)(GridView *grid, int section);
	View *(SDLCALL *footer_for_section)(GridView *grid, int section);
	View *(SDLCALL *background_for_section)(GridView *grid, int section);
	void *userdata;

	// 点击或用方向键选择。选中的颜色画在项的下面，比项大一圈，所以项不透明时也能看到。
	bool allows_selection; // 默认开启
	// 可以选择多项，默认关闭。操作与 TableView 相同。
	bool allows_multiple_selection;
	GridPath selected_path; // 没有时为 GRID_PATH_NONE，用 grid_view_select 修改。选择了多项时为其中一项
	void (SDLCALL *on_select)(GridView *grid, GridPath path); // 用户改变选择后调用，再次点击同一项时也会调用
	GridPath clicked_path; // 设置 base.menu 后，右键点击的项，点在空白处时为 GRID_PATH_NONE。见 TableView 的 clicked_row
	SDL_Color selected_color;
	float selected_corner_radius, selected_outset; // selected_outset 为比项大多少

	const GridDragging *dragging; // 拖动排序和拖放，默认为 NULL。直接修改时为借用，用 grid_view_set_dragging 设置时会复制

	Uint32 item_transition; // 在动画中插入和删除时的效果，ViewTransition 的组合，默认淡入淡出并缩放

	// 以下由 GridView 管理。
	bool loaded; // 项数有效
	Size container;
	struct GridSectionState *sections;
	int count; // 分区数
	double content_height;
	struct GridCell *cells;
	int cell_count, cell_capacity;
	struct GridScroller **scrollers; // 横向滚动的分区
	int scroller_count;
	struct GridElement *wanted; // 需要显示的内容，每次重新计算
	int wanted_count, wanted_capacity;
	StringPool identifiers; // grid_view_dequeue 用过的名称
	const char *requested; // 正在询问的内容最近一次 grid_view_dequeue 的名称
	const struct GridElement *showing;
	GridPath anchor_path, lead_path; // 按住 Shift 时，从 anchor_path 选择到 lead_path
	struct { GridPath path; bool top; } pending; // 正在滚动到的项，自动尺寸改变后需要重新计算位置
	struct GridChange *change; // 正在插入、删除和移动
	struct GridDrag *drag;     // 正在按下、拖动或接收拖放，没有用过时为 NULL
};

GridView *grid_view_create(void);
static inline View *grid_view_as_view(GridView *control) { return control ? &control->base : NULL; }
void grid_view_init(GridView *grid);

// 在 cell_for_item、header_for_section 等函数中调用，返回一个可以重复使用的视图，没有时返回 NULL，需要新建一个。
// identifier 用来区分不同样式的视图，会复制一份。种类应该是固定的几个，不要每一项都不同。不调用它时，滚出去的视图会直接销毁。
View *grid_view_dequeue(GridView *grid, const char *identifier);

// 复制整个布局，包括其中的组和项，之后调用 grid_view_invalidate_layout。传入 NULL 时清除。
void grid_view_set_layout(GridView *grid, const GridSection *layout);
// 复制整份 dragging，传入 NULL 时清除。
void grid_view_set_dragging(GridView *grid, const GridDragging *dragging);
void grid_view_set_selected_style(GridView *grid, SDL_Color color, float corner_radius, float outset); // 选中的项的背景，outset 为比项大多少

// 重新读取项数、布局和内容，之后需要重新 view_draw。滚动的位置不变。
void grid_view_reload(GridView *grid);
// 只重新读取一项的内容，大小由内容决定时重新计算。放在 animation_begin 和 animation_end 之间时带动画。
void grid_view_reload_item(GridView *grid, GridPath path);
// 修改了 GridSection 等描述，或者改为另一种布局之后调用，不重新读取内容。放在 animation_begin 和 animation_end 之间时，
// 每一项平滑地移动到新的位置，相当于 setCollectionViewLayout:animated:。
void grid_view_invalidate_layout(GridView *grid);

// 插入或删除项：先修改数据，再调用一次，path 为第一项的位置。放在 animation_begin 和 animation_end 之间时带动画。
// 每次修改数据后都要立即调用，否则项数对不上，会改为重新读取全部内容。增删分区时使用 grid_view_reload。
void grid_view_insert_items(GridView *grid, GridPath path, int count);
void grid_view_remove_items(GridView *grid, GridPath path, int count);
// 把 from 移到 to，与 moveItemAtIndexPath:toIndexPath: 相同：先修改数据（取出再放入），再调用。放在动画中时平滑地移动，保留选择。
void grid_view_move_item(GridView *grid, GridPath from, GridPath to);

// 只选中一项，GRID_PATH_NONE 表示全部取消。不会调用 on_select，也不会滚动。返回 true 时需要重新 view_draw。
bool grid_view_select(GridView *grid, GridPath path);
// 选择多项，需要先打开 allows_multiple_selection。
bool grid_view_set_selected(GridView *grid, GridPath path, bool selected); // 不影响其他项
bool grid_view_select_all(GridView *grid);
bool grid_view_is_selected(const GridView *grid, GridPath path);
int grid_view_get_selected_count(const GridView *grid);
// path 之后的下一个选中的项，没有时返回 GRID_PATH_NONE。从 GRID_PATH_NONE 开始可以遍历全部，用 path.item >= 0 判断。
GridPath grid_view_next_selected(const GridView *grid, GridPath path);

// 平滑滚动最短的距离，让这一项完整显示，包括横向滚动的分区。
void grid_view_reveal_item(GridView *grid, GridPath path);
// 立即滚动，让这一项显示在最上面。返回位置是否有变化。
bool grid_view_scroll_to_item(GridView *grid, GridPath path);

// 横向滚动的分区使用的 ScrollView，用来读取滚动的位置，如显示页码。没有显示时返回 NULL。
ScrollView *grid_view_get_scroll_view(const GridView *grid, int section);

// 正在显示的项，不在屏幕上时返回 NULL。
View *grid_view_get_cell(const GridView *grid, GridPath path);
// view 在哪一项中，不在任何一项时返回 GRID_PATH_NONE。用于项里的按钮被点击时。
GridPath grid_view_get_path(const GridView *grid, const View *view);
// 这一项的位置，与 grid 的子视图的 x、y 使用同一坐标，不包括横向滚动。不需要正在显示。
SDL_FRect grid_view_get_item_frame(GridView *grid, GridPath path);

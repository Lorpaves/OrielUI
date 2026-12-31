#pragma once
#include "View/View.h"

// 网格的布局，用法与 UICollectionViewCompositionalLayout 相同，由小到大依次组合：
//
//	项（item）→ 组（group，横排或竖排，可以嵌套）→ 分区（section，重复同一种组）→ GridView
//
//	// 每行三个正方形的照片
//	static const GridItem photo = {.width = GRID_FRACTIONAL_WIDTH(1 / 3.0f), .height = GRID_FRACTIONAL_HEIGHT(1), .content_insets = {2, 2, 2, 2}};
//	static const GridGroup row = {
//		.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_FRACTIONAL_WIDTH(1 / 3.0f), .axis = AXIS_HORIZONTAL, .subitems = {&photo}
//	};
//	static const GridSection photos = {.group = &row, .content_insets = {.left = 16, .right = 16}};
//
// 都是普通的结构体，可以由多个分区和 GridView 共用。直接赋给 grid.layout 时为借用，显示期间需要一直有效，一般声明为 static。
// 在运行时生成的用 grid_view_set_layout 设置，会复制一份。
// 修改之后调用 grid_view_invalidate_layout。

// MARK: ---尺寸---
typedef enum GridDimensionType {
	GRID_DIMENSION_ABSOLUTE,
	GRID_DIMENSION_FRACTIONAL_WIDTH,
	GRID_DIMENSION_FRACTIONAL_HEIGHT,
	GRID_DIMENSION_ESTIMATED
} GridDimensionType;

// 与 NSCollectionLayoutDimension 相同。
typedef struct GridDimension {
	GridDimensionType type;
	float value;
} GridDimension;

// 用在初始化中。赋值时写成 item.width = (GridDimension)GRID_ABSOLUTE(100)。
#define GRID_ABSOLUTE(points) {GRID_DIMENSION_ABSOLUTE, (points)}
// 外层宽度或高度的几分之几。外层为所在的组，不包括它的 content_insets。最外面的组相对于 GridView 的大小，
// 宽度不包括分区左右的 content_insets。横向滚动的分区中相反，宽度为整个 GridView，高度不包括上下的 content_insets。
// 用另一个方向的比例可以得到固定的宽高比，如正方形的项宽和高都为 GRID_FRACTIONAL_WIDTH(0.5f)。
#define GRID_FRACTIONAL_WIDTH(fraction) {GRID_DIMENSION_FRACTIONAL_WIDTH, (fraction)}
#define GRID_FRACTIONAL_HEIGHT(fraction) {GRID_DIMENSION_FRACTIONAL_HEIGHT, (fraction)}
// 由内容决定。points 为显示之前的估计，越接近实际，滚动条的位置越准。这个方向的 content_insets 不起作用，改用间距。
#define GRID_ESTIMATED(points) {GRID_DIMENSION_ESTIMATED, (points)}
// 与以上几个宏相同，用于赋值和其他语言。
static inline GridDimension grid_absolute(float points) { return (GridDimension)GRID_ABSOLUTE(points); }
static inline GridDimension grid_fractional_width(float fraction) { return (GridDimension)GRID_FRACTIONAL_WIDTH(fraction); }
static inline GridDimension grid_fractional_height(float fraction) { return (GridDimension)GRID_FRACTIONAL_HEIGHT(fraction); }
static inline GridDimension grid_estimated(float points) { return (GridDimension)GRID_ESTIMATED(points); }

// 与 NSCollectionLayoutSpacing 相同。flexible 为真时平分剩余的空间，value 为计算一排放几个时至少留出的距离。
typedef struct GridSpacing {
	float value;
	bool flexible;
} GridSpacing;

typedef struct GridEdgeSpacing {
	GridSpacing top, bottom, left, right;
} GridEdgeSpacing;

// MARK: ---项和组---
enum { GRID_MAX_SUBITEMS = 8 };

typedef struct GridItem GridItem;
typedef GridItem GridGroup; // 设置了 subitems 的就是组

struct GridItem {
	GridDimension width, height;
	EdgeInset content_insets; // 在自己的范围以内留出的空白，不影响其他项的位置
	GridEdgeSpacing edge_spacing; // 在自己的范围以外留出的空白

	// 以下只用于组。
	Direction axis; // 子项排列的方向
	// 按顺序放置，放得下时从头重复，直到放满为止。组在 axis 方向上为 GRID_ESTIMATED 时只放一遍。
	const GridItem *subitems[GRID_MAX_SUBITEMS];
	// 设置后，把第一个子项放 count 次，在 axis 方向上平分空间，不使用子项这个方向的尺寸。
	int count;
	GridSpacing interitem_spacing; // 子项之间
};

// MARK: ---分区---
// 与 UICollectionLayoutSectionOrthogonalScrollingBehavior 相同，分区里的组横向排列、单独滚动。
typedef enum GridOrthogonalScrolling {
	GRID_ORTHOGONAL_NONE,
	GRID_ORTHOGONAL_CONTINUOUS,
	GRID_ORTHOGONAL_CONTINUOUS_GROUP_LEADING_BOUNDARY, // 停下时，左侧与某一组对齐
	GRID_ORTHOGONAL_PAGING,                // 每次滚动一页
	GRID_ORTHOGONAL_GROUP_PAGING,          // 每次滚动一组
	GRID_ORTHOGONAL_GROUP_PAGING_CENTERED  // 每次滚动一组，停下时居中
} GridOrthogonalScrolling;

// 分区的标题和页脚。height 为 0 时没有，宽度与内容相同，位于 content_insets 的上面和下面。
typedef struct GridBoundaryItem {
	GridDimension height; // 比例相对于标题自己的宽度和 GridView 的高度
	bool pins_to_visible_bounds; // 滚动时停在顶部或底部，直到这个分区离开。需要不透明的背景
} GridBoundaryItem;

typedef struct GridSection {
	const GridGroup *group;
	float inter_group_spacing;
	EdgeInset content_insets;
	GridOrthogonalScrolling orthogonal_scrolling;
	GridBoundaryItem header, footer;
	// 分区的背景视图，由 GridView 的 background_for_section 提供，画在所有内容的下面，包括标题和页脚。
	bool has_background;
	EdgeInset background_insets;
} GridSection;

// 复制 section 和其中的全部组和项，之后与原来的无关，用 grid_section_destroy 释放。section 为 NULL 或者内存不足时返回 NULL。
GridSection *grid_section_copy(const GridSection *section);
void grid_section_destroy(GridSection *section);

// MARK: ---计算---
// 以下由 GridView 使用。
typedef struct GridGroupFrame {
	int first;    // 第一项
	double start; // 滚动方向上的位置，相对于第一组
	float length, cross_length; // 滚动方向和另一个方向上的长度
} GridGroupFrame;

typedef struct GridSlot {
	SDL_FRect frame; // 相对于所在的组
	bool estimated_width, estimated_height; // 由内容决定
} GridSlot;

// 一个分区的计算结果，位置都相对于分区的左上角。
typedef struct GridSectionLayout {
	GridSection section; // 副本，之后修改描述不影响已经算好的位置
	int count; // 项数
	Size container;
	double height; // 包括标题、页脚和 content_insets
	SDL_FRect header, footer, background; // 没有时高度为 0
	float header_height, footer_height;   // 由内容决定时实际的高度，还不知道时为负数
	SDL_FPoint origin;     // 第一组的位置
	double content_length; // 全部的组在滚动方向上的总长度，不包括 content_insets

	// 没有由内容决定的项时，每一组都相同，只保存一组的位置，数量再多也不占内存。
	bool uniform;
	int group_count;
	int capacity;      // 每组的项数
	float last_length; // 最后一组可能放不满
	GridGroupFrame *groups;
	GridSlot *slots;
	Size *sizes;     // 每一项实际或上次的大小，不知道时为负数
	int dirty_first, dirty_last; // 大小改变了的项，没有时 dirty_last 小于 dirty_first
	bool boundary_changed;
	int group_capacity;
} GridSectionLayout;

// 准备显示 count 项。keeps 表示宽度改变等情况下，把之前量过的大小作为新的估计。内存不足或描述有误时返回 false，不显示任何项。
bool grid_layout_init(GridSectionLayout *layout, const GridSection *section, int count, Size container, bool keeps);
void grid_layout_deinit(GridSectionLayout *layout);
bool grid_layout_copy(GridSectionLayout *copy, const GridSectionLayout *layout);
// 把 item 开始的 removed 项换成 inserted 项，保留其他项的大小。
bool grid_layout_change(GridSectionLayout *layout, int item, int removed, int inserted);
// 记录 item 实际的大小，有变化时返回 true，之后需要调用 grid_layout_update。
bool grid_layout_set_size(GridSectionLayout *layout, int item, Size size);
bool grid_layout_set_boundary_height(GridSectionLayout *layout, bool footer, float height); // 标题或页脚的高度由内容决定时使用
bool grid_layout_needs_update(const GridSectionLayout *layout);
bool grid_layout_update(GridSectionLayout *layout);

GridSlot grid_layout_get_slot(const GridSectionLayout *layout, int item); // 位置相对于分区
int grid_layout_get_group(const GridSectionLayout *layout, int item);     // 第几组
GridGroupFrame grid_layout_get_group_frame(const GridSectionLayout *layout, int group);
int grid_layout_find_group(const GridSectionLayout *layout, double start); // start 处的组，超出时为第一组或最后一组
// 与 [start, end] 相交的组中的全部项，前后各多 extra 组，start 相对于第一组。没有时 last 小于 first。
void grid_layout_find_items(const GridSectionLayout *layout, double start, double end, int extra, int *first, int *last);

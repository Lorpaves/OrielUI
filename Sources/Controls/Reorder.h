#pragma once
#include <SDL3/SDL.h>

// 手指按住这么久之后再移动才是拖动，之前是滚动，与 NSTableView 相同。TableView 和 GridView 使用。
#define TOUCH_DRAG_TIME SDL_MS_TO_NS(150)

// 拖动排序时，显示的位置与数据的位置之间的换算，由 TableView 和 GridView 共用，只有计算。
// 途中只改变显示的位置，松开之后应用才修改数据，所以需要换算。拖动的几项连在一起，显示在 gap 开始的位置；
// 刚刚开始，或者拖到外面时，还在各自原来的位置，这时两种位置相同。

// 第几个分区的第几项。表格只有一个分区。
typedef struct ReorderPath {
	int section, item;
} ReorderPath;

typedef struct Reorder {
	ReorderPath *dragged; // 拖动的项在数据中的位置，从前到后
	int count;
	bool gathered;        // 已经连在一起
	ReorderPath gap;      // 它们显示在哪里，即前面有几项没有拖动的
	ReorderPath crossed;  // 刚刚越过的项在数据中的位置，指针离开它之前不再越回去。没有时 section 为 -1
} Reorder;

// paths 会复制并排序。内存不足时返回 NULL。用 SDL_free 释放。
Reorder *reorder_create(const ReorderPath *paths, int count);
bool reorder_is_dragged(const Reorder *reorder, ReorderPath source); // source 为数据中的位置
bool reorder_is_gap(const Reorder *reorder, ReorderPath shown);      // shown 为显示的位置，这里是拖动的项
ReorderPath reorder_get_source(const Reorder *reorder, ReorderPath shown);
ReorderPath reorder_get_shown(const Reorder *reorder, ReorderPath source);
ReorderPath reorder_get_place(const Reorder *reorder, ReorderPath source); // source 处的缺口，即它前面有几项没有拖动的

// 指针在 shown 处的项上时，拖动的项应该移到哪里。返回 false 时保持不动。
bool reorder_cross(Reorder *reorder, ReorderPath shown, ReorderPath *gap);
void reorder_leave(Reorder *reorder); // 指针不在任何一项上，或者在缺口中

// 松开后依次移动数据：第 index 次把 from 移到 to，先取出再放入。全部移动之后，数据的顺序与显示的相同。
// 都相对于前面几次移动之后的数据。
void reorder_get_move(const Reorder *reorder, int index, ReorderPath *from, ReorderPath *to);

#pragma once
#include "Platform/SystemDrag.h"
#include "Responder.h"

// 拖放，与 NSView 相同。内容的种类、DragOperation 和 DraggingItem 见 Platform/SystemDrag.h。
//
// 拖出：按住移动时，用 view_begin_dragging_session 开始，没有给出预览图时使用 view 现在的样子。
//
//	static void SDLCALL drag_card(GestureRecognizer *pan) {
//		if (pan->state != GESTURE_BEGAN) return;
//		static const DraggingSource source = {.within_application = DRAG_OPERATION_MOVE, .outside_application = DRAG_OPERATION_COPY};
//		view_begin_dragging_session(pan->view, &(DraggingItem){.file = "/path/photo.png"}, 1, &source);
//	}
//	view_add_pan_gesture(card, drag_card);
//
// 接收：写一份 DraggingDestination，放在 ViewResponder 中。
//
//	static DragOperation SDLCALL entered(View *view, const DraggingInfo *info) { … 高亮 … return DRAG_OPERATION_COPY; }
//	static bool SDLCALL perform(View *view, const DraggingInfo *info) { … info->items[0].file … return true; }
//	static const DraggingDestination destination = {.types = DRAG_TYPE_FILE, .entered = entered, .exited = exited, .perform = perform};
//	static const ViewResponder responder = {.dragging_destination = &destination};
//	box->responder = &responder;
//
// 拖到其他应用只支持 macOS。从其他应用拖进来，各个系统都可以，Windows 和 Linux 在松开之前不知道内容，也不能拒绝。
// 停在 ScrollView 的边缘附近时会自动滚动。

// 与 NSDraggingInfo 相同，只在回调中有效。
typedef struct DraggingInfo {
	SDL_FPoint location;  // 窗口中的位置，用 dragging_info_get_location 换算到视图中
	DragOperation source_operations; // 来源允许的操作。按住 Option 时只有复制，Control 为链接，Command 为 DRAG_OPERATION_GENERIC；其他系统上 Ctrl 为复制，Shift 为移动
	DragTypes types;      // 有哪几种内容
	const DraggingItem *items; // 内容，与 draggingPasteboard 相同。从其他应用拖进来时，只能在 perform 中读取，其他时候为 NULL
	int item_count;
	View *source;         // 从哪个视图拖出来，与 draggingSource 相同。来自其他应用，或者已经销毁时为 NULL
} DraggingInfo;

// 与 view 的 x、y 使用同一坐标。
SDL_FPoint dragging_info_get_location(const DraggingInfo *info, const View *view);

// 与 NSDraggingDestination 相同，都可以省略。只有 types 相符的内容才会收到，由指针下面最里面的一个接收。
typedef struct DraggingDestination {
	DragTypes types; // 与 registerForDraggedTypes: 相同
	// 设置后代替 types，由每个视图自己决定，如没有打开拖放的 TableView 不接收。这时 info 的 location 无效。
	bool (SDLCALL *accepts)(const View *view, const DraggingInfo *info);
	// 返回松开后要做的操作，必须是 source_operations 中的，DRAG_OPERATION_NONE 表示不接受。没有 updated 时沿用 entered 的结果。
	DragOperation (SDLCALL *entered)(View *view, const DraggingInfo *info);
	DragOperation (SDLCALL *updated)(View *view, const DraggingInfo *info); // 移动，停住不动时也会定时调用
	void (SDLCALL *exited)(View *view, const DraggingInfo *info);
	bool (SDLCALL *perform)(View *view, const DraggingInfo *info); // 松开，与 performDragOperation: 相同，返回是否完成
	void (SDLCALL *ended)(View *view, const DraggingInfo *info);   // 在这个视图上结束，无论是否完成。适合取消高亮
} DraggingDestination;

// 与 NSDraggingSource 相同。
typedef struct DraggingSource {
	DragOperation within_application, outside_application; // 允许的操作。outside_application 为 0 时不能拖出窗口
	bool ignores_modifier_keys; // 按住 Option 等键时，允许的操作不变
	// 结束，operation 为完成的操作，DRAG_OPERATION_NONE 为取消，这时预览图已经回到原来的位置。DRAG_OPERATION_MOVE 时应该移除原来的内容。
	void (SDLCALL *ended)(View *view, SDL_FPoint location, DragOperation operation);
} DraggingSource;

// 在 perform 中调用，预览图滑到 frames 的位置之后再消失，与 animatesToDestination 相同。之后才调用双方的 ended，
// 所以可以先隐藏刚刚放下的内容，在 ended 中显示。frames 为窗口中的位置，每一项一个。从窗口以外拖回来或来自其他应用时没有作用，立即结束。
void dragging_animate_to(const SDL_FRect *frames, int count);

// view 现在的样子，用作 DraggingItem 的 image，用 SDL_DestroySurface 释放。没有按住时返回 NULL。
SDL_Surface *view_create_dragging_image(View *view);

// 在按住时调用，如 touch_moved 或拖动手势的 GESTURE_BEGAN 中，之后 view 不再收到移动和松开。
// items 会复制一份，其中的 frame 与 view 的 x、y 使用同一坐标，宽度为 0 时使用整个 view，为负数时没有预览图。没有按住时返回 false。
bool view_begin_dragging_session(View *view, const DraggingItem *items, int count, const DraggingSource *source);

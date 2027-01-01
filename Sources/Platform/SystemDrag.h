#pragma once
#include <SDL3/SDL.h>

// 与其他应用之间的拖放。由 View/Dragging.c 使用，应用使用 View/Dragging.h。

// 与 NSDragOperation 相同，可以组合。
typedef Uint32 DragOperation;
enum {
	DRAG_OPERATION_NONE = 0,
	DRAG_OPERATION_COPY = 1,
	DRAG_OPERATION_LINK = 2,
	DRAG_OPERATION_GENERIC = 4, // 由接收的一方决定
	DRAG_OPERATION_MOVE = 16,
	DRAG_OPERATION_DELETE = 32, // 如拖到废纸篓
	DRAG_OPERATION_EVERY = 0xffff
};

// 内容的种类，可以组合。
typedef Uint32 DragTypes;
enum {
	DRAG_TYPE_TEXT = 1,
	DRAG_TYPE_URL = 2,  // 网址
	DRAG_TYPE_FILE = 4, // 文件和文件夹
	DRAG_TYPE_PRIVATE = 8, // 没有提供以上内容，只能放到同一个应用中，由 DraggingInfo 的 source 判断
	DRAG_TYPE_COLOR = 16
};

// 拖动的一项，与 NSDraggingItem 相同。同一项可以同时提供几种内容，由接收的一方选择，不提供的为 NULL。
typedef struct DraggingItem {
	const char *text;
	const char *url;
	const char *file;   // 完整的路径
	const char *html, *rtf; // 同样的文字带样式的写法，见 Text/TextFormats.h，属于 DRAG_TYPE_TEXT
	const SDL_Color *color; // sRGB，与 NSPasteboardTypeColor 相同
	SDL_Surface *image; // 预览图
	SDL_FRect frame;    // 预览图的位置
} DraggingItem;

typedef enum SystemDragPhase {
	SYSTEM_DRAG_UPDATED, // 在窗口上移动，停住时也会重复发送。返回接受的操作
	SYSTEM_DRAG_EXITED,
	SYSTEM_DRAG_PERFORM, // 松开。返回完成的操作
	SYSTEM_DRAG_TICK,    // system_drag_begin 之后，每次屏幕刷新大约一次。这时主循环停在 SDL_PumpEvents 中，需要在这里更新和绘制
	SYSTEM_DRAG_ENDED    // system_drag_begin 开始的拖动已经结束，operation 为对方完成的操作
} SystemDragPhase;

typedef struct SystemDragEvent {
	SystemDragPhase phase;
	SDL_FPoint location;     // 在窗口中的位置，左上角为原点
	DragOperation operation; // 来源允许的操作
	const DraggingItem *items; // 没有预览图。只在 SYSTEM_DRAG_PERFORM 时读取，其他时候为 NULL
	int item_count;
	DragTypes types;
	bool local;              // 由 system_drag_begin 开始，不一定是从这个窗口
} SystemDragEvent;

#define SYSTEM_DRAG_IGNORED SDL_MAX_UINT32 // 窗口中没有接收拖放的视图，仍由 SDL 发送 SDL_EVENT_DROP_FILE 等事件

typedef DragOperation (*SystemDragHandler)(SDL_Window *window, const SystemDragEvent *event);

// 接收从其他应用拖进来的内容，可以重复调用。返回 false 时系统不支持，使用 SDL_EVENT_DROP_FILE 等事件。
bool system_drag_attach(SDL_Window *window, SystemDragHandler handler);
// 开始系统的拖动，可以放到其他应用中。在按住左键时调用，之前需要 system_drag_attach。
// frame 以窗口的左上角为原点。返回 false 时系统不支持。
bool system_drag_begin(SDL_Window *window, const DraggingItem *items, int count, SDL_FPoint location,
	DragOperation within_application, DragOperation outside_application, bool ignores_modifier_keys);
// 指针旁边带有加号、箭头等标记，没有时返回 NULL，用 SDL_DestroyCursor 释放。
SDL_Cursor *system_drag_create_cursor(DragOperation operation);

#import <AppKit/AppKit.h>
#include "SystemSheet.h"

// 使用其他视频驱动时为 nil。
static NSWindow *get_window(SDL_Window *window) {
	return (__bridge NSWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL);
}

bool system_sheet_begin(SDL_Window *parent, SDL_Window *sheet) {
	@autoreleasepool {
		NSWindow *window = get_window(parent), *attached = get_window(sheet);
		if (!window || !attached || !window.visible) return false;
		[window beginSheet:attached completionHandler:nil]; // SDL 由 visible 属性得知已经显示
		return true;
	}
}

bool system_sheet_end(SDL_Window *sheet) {
	@autoreleasepool {
		NSWindow *attached = get_window(sheet), *window = attached.sheetParent;
		if (!window) return false;
		[window endSheet:attached];
		return true;
	}
}

bool system_sheet_is_attached(SDL_Window *parent) {
	return get_window(parent).attachedSheet != nil;
}

void system_sheet_cancel(SDL_Window *parent) {
	@autoreleasepool {
		NSWindow *window = get_window(parent);
		for (NSWindow *sheet in window.sheets.copy) [window endSheet:sheet returnCode:NSModalResponseStop];
	}
}

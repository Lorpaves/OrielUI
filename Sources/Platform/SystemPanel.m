#import <objc/runtime.h>
#import "SystemWindow.h"
#include "SystemPanel.h"

static NSWindow *get_window(SDL_Window *window) {
	return (__bridge NSWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL);
}

void system_panel_order_front(SDL_Window *window) {
	@autoreleasepool {
		[get_window(window) orderFront:nil];
	}
}

void system_panel_attach(SDL_Window *window) {
	@autoreleasepool {
		NSWindow *panel = get_window(window);
		NSView *content = panel.contentView;
		NSResponder *next = content.nextResponder;
		panel.styleMask &= ~NSWindowStyleMaskMiniaturizable;
		if (content.nextResponder != next) content.nextResponder = next; // 改变样式时会被 AppKit 换掉，SDL 用它接收事件
	}
}

// MARK: ---需要时才接收键盘---
static const char handler_key;
static BOOL (*original)(NSWindow *self, SEL selector); // SDL 自己的方法

// 正在处理对这个窗口的点击时，由点到的视图决定。点标题栏时不需要。其他时候照常，如由应用指定它接收。
static BOOL can_become_key(NSWindow *self, SEL selector) {
	if (!original(self, selector)) return NO;
	const SystemPanelNeedsKeyHandler handler = (SystemPanelNeedsKeyHandler)((NSValue *)objc_getAssociatedObject(self, &handler_key)).pointerValue;
	NSEvent *event = NSApp.currentEvent;
	const bool clicks = event.type == NSEventTypeLeftMouseDown || event.type == NSEventTypeRightMouseDown || event.type == NSEventTypeOtherMouseDown;
	if (!handler || self.keyWindow || !clicks || event.window != self) return YES;
	SDL_Window *window = SDL_GetWindowFromID(system_window_get_id(self));
	const SDL_FPoint location = system_window_get_location(event);
	return window && location.y >= 0 && handler(window, location);
}

void system_panel_set_needs_key_handler(SDL_Window *window, SystemPanelNeedsKeyHandler handler) {
	@autoreleasepool {
		NSWindow *panel = get_window(window);
		const SEL selector = @selector(canBecomeKeyWindow);
		const Class type = panel.class; // 不是 KVO 创建的子类
		const Method method = type ? class_getInstanceMethod(type, selector) : NULL;
		if (!method || method == class_getInstanceMethod(NSWindow.class, selector)) return; // 不是 SDL 的窗口
		objc_setAssociatedObject(panel, &handler_key, handler ? [NSValue valueWithPointer:(const void *)handler] : nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		if (original) return;
		original = (BOOL (*)(NSWindow *, SEL))method_getImplementation(method);
		class_replaceMethod(type, selector, (IMP)can_become_key, method_getTypeEncoding(method));
	}
}

bool system_panel_application_is_active(void) {
	const char *driver = SDL_GetCurrentVideoDriver();
	return driver && SDL_strcmp(driver, "cocoa") == 0 ? NSApp.active : SDL_GetKeyboardFocus() != NULL;
}

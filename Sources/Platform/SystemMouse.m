#import <objc/runtime.h>
#import "SystemWindow.h"
#include "SystemMouse.h"

static SystemFirstMouseHandler first_mouse_handler;
static BOOL (*original)(NSView *self, SEL selector, NSEvent *event); // SDL 自己的方法，所有点击都使用同一个设置

static BOOL accepts_first_mouse(NSView *self, SEL selector, NSEvent *event) {
	bool chosen = SDL_GetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH) || SDL_GetHint("SDL_MAC_MOUSE_FOCUS_CLICKTHROUGH");
	SDL_Window *window = SDL_GetWindowFromID(system_window_get_id(self.window));
	if (chosen || !window || !event) return original(self, selector, event);
	return first_mouse_handler(window, system_window_get_location(event));
}

void system_mouse_attach(SDL_Window *window, SystemFirstMouseHandler handler) {
	first_mouse_handler = handler;
	if (original || !handler) return;
	@autoreleasepool {
		NSWindow *owner = (__bridge NSWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL);
		Class type = [owner.contentView class];
		SEL selector = @selector(acceptsFirstMouse:);
		Method method = class_getInstanceMethod(type, selector);
		if (!method || method == class_getInstanceMethod(NSView.class, selector)) return; // 不是 SDL 的视图，不改变所有的 NSView
		original = (BOOL (*)(NSView *, SEL, NSEvent *))method_getImplementation(method);
		class_replaceMethod(type, selector, (IMP)accepts_first_mouse, method_getTypeEncoding(method));
	}
}

Uint64 system_mouse_get_double_click_interval(void) {
	return (Uint64)(NSEvent.doubleClickInterval * SDL_NS_PER_SECOND);
}

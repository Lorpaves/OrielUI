#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include "SystemToolbar.h"
#include "SystemWindow.h"

#define BUTTONS_GAP 13.0 // 最右边的按钮到标题的区域，从 macOS 27 的 NSToolbarTitleView 中读取

static const char handler_key;
static BOOL (*original)(NSView *self, SEL selector); // SDL 自己的方法

// 使用其他视频驱动时为 nil。
static NSWindow *get_window(SDL_Window *window) {
	return (__bridge NSWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL);
}

static SystemToolbarBlankHandler get_handler(NSWindow *window) {
	return (SystemToolbarBlankHandler)((NSValue *)objc_getAssociatedObject(window, &handler_key)).pointerValue;
}

// 标题栏的范围内，默认在哪里按下都会拖动窗口，点不到工具栏的按钮。改为由下面的监听决定。
static BOOL can_move_window(NSView *self, SEL selector) {
	return get_handler(self.window) ? NO : original(self, selector);
}

static void perform_double_click(NSWindow *window) {
	NSString *action = [NSUserDefaults.standardUserDefaults stringForKey:@"AppleActionOnDoubleClick"];
	if ([action isEqualToString:@"None"]) return;
	if ([action isEqualToString:@"Minimize"]) [window performMiniaturize:nil];
	else [window performZoom:nil];
}

static void install(NSWindow *window) {
	if (original) return;
	const SEL selector = @selector(mouseDownCanMoveWindow);
	const Class type = [window.contentView class];
	const Method method = class_getInstanceMethod(type, selector);
	if (!method || method == class_getInstanceMethod(NSView.class, selector)) return; // 不是 SDL 的视图
	original = (BOOL (*)(NSView *, SEL))method_getImplementation(method);
	class_replaceMethod(type, selector, (IMP)can_move_window, method_getTypeEncoding(method));
	static id monitor; // 一直保留
	monitor = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskLeftMouseDown handler:^NSEvent *(NSEvent *event) {
		const SystemToolbarBlankHandler handler = event.window.attachedSheet ? NULL : get_handler(event.window);
		SDL_Window *handle = handler ? SDL_GetWindowFromID(system_window_get_id(event.window)) : NULL;
		if (!handle || event.modifierFlags & NSEventModifierFlagControl || !handler(handle, system_window_get_location(event))) return event;
		if (event.clickCount == 2) perform_double_click(event.window);
		else [event.window performWindowDragWithEvent:event];
		return nil;
	}];
}

bool system_toolbar_attach(SDL_Window *handle, SystemToolbarBlankHandler handler) {
	@autoreleasepool {
		NSWindow *window = get_window(handle);
		if (!window || !(window.styleMask & NSWindowStyleMaskTitled)) return false;
		if (window.styleMask & NSWindowStyleMaskFullSizeContentView && window.toolbar && get_handler(window)) return true;
		install(window);
		objc_setAssociatedObject(window, &handler_key, [NSValue valueWithPointer:(const void *)handler], OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		NSResponder *next = window.contentView.nextResponder;
		const NSSize size = window.contentView.frame.size;
		const CGFloat top = NSMaxY(window.frame);
		window.titleVisibility = NSWindowTitleHidden;
		window.titlebarAppearsTransparent = YES;
		if (!window.toolbar) { // 空的工具栏让标题栏变高，三个按钮移到正确的位置
			window.toolbar = [[NSToolbar alloc] initWithIdentifier:@"OrielUIToolbar"];
			window.toolbar.allowsUserCustomization = NO;
			window.toolbar.displayMode = NSToolbarDisplayModeIconOnly; // 否则会为文字留出地方
		}
		window.toolbarStyle = NSWindowToolbarStyleUnified;
		window.styleMask |= NSWindowStyleMaskFullSizeContentView;
		if (window.contentView.nextResponder != next) window.contentView.nextResponder = next; // 改变样式时会被 AppKit 换掉，SDL 用它接收事件
		if (!(window.styleMask & NSWindowStyleMaskFullScreen)) [window setFrame:NSMakeRect(window.frame.origin.x, top - size.height, size.width, size.height) display:NO];
		return true;
	}
}

void system_toolbar_detach(SDL_Window *handle) {
	@autoreleasepool {
		NSWindow *window = get_window(handle);
		if (!window || !get_handler(window)) return;
		objc_setAssociatedObject(window, &handler_key, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		NSResponder *next = window.contentView.nextResponder;
		const NSSize size = window.contentView.frame.size;
		const CGFloat top = NSMaxY(window.frame);
		window.toolbar = nil;
		window.titleVisibility = NSWindowTitleVisible;
		window.titlebarAppearsTransparent = NO;
		window.styleMask &= ~NSWindowStyleMaskFullSizeContentView;
		if (window.contentView.nextResponder != next) window.contentView.nextResponder = next;
		NSRect frame = [window frameRectForContentRect:NSMakeRect(window.frame.origin.x, 0, size.width, size.height)];
		frame.origin.y = top - frame.size.height;
		if (!(window.styleMask & NSWindowStyleMaskFullScreen)) [window setFrame:frame display:NO];
	}
}

float system_toolbar_get_leading_inset(SDL_Window *handle) {
	NSWindow *window = get_window(handle);
	NSButton *last = [window standardWindowButton:NSWindowZoomButton];
	if (!last || last.hidden || window.styleMask & NSWindowStyleMaskFullScreen) return 0;
	return (float)(NSMaxX([last convertRect:last.bounds toView:nil]) + BUTTONS_GAP);
}

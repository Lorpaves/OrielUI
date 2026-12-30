#import "SystemWindow.h"

SDL_WindowID system_window_get_id(NSWindow *window) {
	SDL_WindowID id = 0;
	SDL_Window **windows = window ? SDL_GetWindows(NULL) : NULL;
	for (int i = 0; windows && windows[i] && !id; i++) {
		void *pointer = SDL_GetPointerProperty(SDL_GetWindowProperties(windows[i]), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL);
		if (pointer == (__bridge void *)window) id = SDL_GetWindowID(windows[i]);
	}
	SDL_free(windows);
	return id;
}

SDL_FPoint system_window_get_location(NSEvent *event) {
	NSView *content = event.window.contentView;
	NSPoint point = [content convertPoint:event.locationInWindow fromView:nil];
	return (SDL_FPoint){(float)point.x, (float)(content.bounds.size.height - point.y)};
}

void system_window_sync_modifiers(void) {
	NSEvent *event = [NSEvent keyEventWithType:NSEventTypeFlagsChanged location:NSZeroPoint modifierFlags:NSEvent.modifierFlags
		timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:0 context:nil characters:@"" charactersIgnoringModifiers:@"" isARepeat:NO keyCode:0];
	if (event) [NSApp sendEvent:event]; // SDL 会比较每个修饰键，没有变化时什么也不做
}

#import <AppKit/AppKit.h>
#include "SystemApplication.h"

static void (*reopen_handler)(void);

@interface OrielUIReopener : NSObject
@end

@implementation OrielUIReopener
- (void)reopen:(NSAppleEventDescriptor *)event reply:(NSAppleEventDescriptor *)reply {
	if (reopen_handler) reopen_handler();
}
@end

// SDL 没有实现 applicationShouldHandleReopen:hasVisibleWindows:，直接接收系统发送的事件。
void system_application_set_reopen_handler(void (*handler)(void)) {
	static OrielUIReopener *reopener;
	reopen_handler = handler;
	@autoreleasepool {
		NSAppleEventManager *manager = NSAppleEventManager.sharedAppleEventManager;
		if (!reopener) reopener = [OrielUIReopener new];
		if (handler) [manager setEventHandler:reopener andSelector:@selector(reopen:reply:) forEventClass:kCoreEventClass andEventID:kAEReopenApplication];
		else [manager removeEventHandlerForEventClass:kCoreEventClass andEventID:kAEReopenApplication];
	}
}

void system_application_beep(void) {
	const char *driver = SDL_GetCurrentVideoDriver();
	if (driver && SDL_strcmp(driver, "cocoa") == 0) NSBeep();
}

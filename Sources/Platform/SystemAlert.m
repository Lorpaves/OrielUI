#import <AppKit/AppKit.h>
#include "SystemAlert.h"

#define FRAME_INTERVAL (1.0 / 60)

static NSMutableDictionary<NSValue *, NSAlert *> *alerts; // 正在显示的，由 context 找到

static NSWindow *get_window(SDL_Window *window) {
	return window ? (__bridge NSWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL) : nil;
}

static NSAlert *create_alert(const SystemAlert *alert) {
	NSAlert *created = [NSAlert new];
	created.messageText = @(alert->title);
	created.informativeText = alert->message ? @(alert->message) : @"";
	created.alertStyle = alert->style == SYSTEM_ALERT_CRITICAL ? NSAlertStyleCritical : alert->style == SYSTEM_ALERT_INFORMATIONAL ? NSAlertStyleInformational : NSAlertStyleWarning;
	for (int i = 0; i < alert->button_count; i++) {
		NSButton *button = [created addButtonWithTitle:@(alert->buttons[i].title)];
		if (alert->buttons[i].is_destructive) button.hasDestructiveAction = YES;
		if (alert->buttons[i].is_cancel) button.keyEquivalent = @"\e"; // 系统只认得标题为“取消”的
	}
	if (alert->suppression) {
		created.showsSuppressionButton = YES;
		if (*alert->suppression) created.suppressionButton.title = @(alert->suppression);
	}
	return created;
}

static int get_button(NSModalResponse response, int count) {
	const NSInteger index = response - NSAlertFirstButtonReturn;
	return index >= 0 && index < count ? (int)index : -1;
}

bool system_alert_show(SDL_Window *parent, const SystemAlert *info) {
	const char *driver = SDL_GetCurrentVideoDriver();
	if (!driver || SDL_strcmp(driver, "cocoa") != 0) return false;
	@autoreleasepool {
		if (!alerts) alerts = [NSMutableDictionary new];
		const SystemAlert values = *info;
		NSValue *key = [NSValue valueWithPointer:info->context];
		NSAlert *alert = create_alert(info);
		NSWindow *window = get_window(parent);
		void (^finish)(NSModalResponse) = ^(NSModalResponse response) {
			NSAlert *closed = alerts[key];
			const bool suppressed = values.suppression && closed.suppressionButton.state == NSControlStateValueOn;
			[alerts removeObjectForKey:key];
			values.completion(values.context, get_button(response, values.button_count), suppressed);
		};
		alerts[key] = alert;
		if (window.visible) {
			[alert beginSheetModalForWindow:window completionHandler:finish];
			return true;
		}
		// 一直停在这里，直到关闭。
		NSTimer *timer = [NSTimer timerWithTimeInterval:FRAME_INTERVAL repeats:YES block:^(NSTimer *fired) {
			values.tick();
		}];
		if (values.tick) [NSRunLoop.mainRunLoop addTimer:timer forMode:NSModalPanelRunLoopMode];
		finish([alert runModal]);
		[timer invalidate];
		return true;
	}
}

void system_alert_close(const void *context) {
	@autoreleasepool {
		NSAlert *alert = alerts[[NSValue valueWithPointer:context]];
		NSWindow *parent = alert.window.sheetParent;
		if (parent) [parent endSheet:alert.window returnCode:NSModalResponseStop];
		else if (alert && NSApp.modalWindow == alert.window) [NSApp stopModalWithCode:NSModalResponseStop];
	}
}

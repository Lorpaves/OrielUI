#include "SystemClipboard.h"
#import <AppKit/AppKit.h>

// SDL 一次放进几种格式时，要用到时才提供数据，程序退出后就没有了，所以在这里直接写入。
bool system_clipboard_write(const SystemClipboardContent *content) {
	const char *driver = SDL_GetCurrentVideoDriver();
	if (!driver || SDL_strcmp(driver, "cocoa") != 0) return false;
	@autoreleasepool {
		NSPasteboardItem *item = [[NSPasteboardItem alloc] init];
		if (content->rtf) [item setData:[NSData dataWithBytes:content->rtf length:SDL_strlen(content->rtf)] forType:NSPasteboardTypeRTF];
		if (content->html) [item setData:[NSData dataWithBytes:content->html length:SDL_strlen(content->html)] forType:NSPasteboardTypeHTML];
		if (content->text) [item setString:@(content->text) forType:NSPasteboardTypeString];
		NSPasteboard *pasteboard = [NSPasteboard generalPasteboard];
		[pasteboard clearContents];
		return [pasteboard writeObjects:@[item]];
	}
}

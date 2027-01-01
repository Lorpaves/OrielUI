#include "SystemClipboard.h"
#import <AppKit/AppKit.h>

static bool is_cocoa(void) {
	const char *driver = SDL_GetCurrentVideoDriver();
	return driver && SDL_strcmp(driver, "cocoa") == 0;
}

// 测试时设置环境变量 ORIELUI_SYSTEM_FIND=0，不与其他应用共用。
static bool shares_find_string(void) {
	const char *value = SDL_getenv("ORIELUI_SYSTEM_FIND");
	return is_cocoa() && !(value && SDL_strcmp(value, "0") == 0);
}

bool system_clipboard_write_find_string(const char *text) {
	if (!shares_find_string()) return false;
	@autoreleasepool {
		NSPasteboard *pasteboard = [NSPasteboard pasteboardWithName:NSPasteboardNameFind];
		[pasteboard clearContents];
		return [pasteboard setString:@(text) forType:NSPasteboardTypeString];
	}
}

char *system_clipboard_read_find_string(void) {
	if (!shares_find_string()) return NULL;
	@autoreleasepool {
		const char *text = [[NSPasteboard pasteboardWithName:NSPasteboardNameFind] stringForType:NSPasteboardTypeString].UTF8String;
		return text ? SDL_strdup(text) : NULL;
	}
}

// SDL 一次放进几种格式时，要用到时才提供数据，程序退出后就没有了，所以在这里直接写入。
bool system_clipboard_write(const SystemClipboardContent *content) {
	if (!is_cocoa()) return false;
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

#import <AppKit/AppKit.h>
#include "SystemTextService.h"

// 翻译没有公开的接口，只出现在 NSTextView 的右键菜单中。用一个看不见的得到这一项，再由系统自己弹出，不直接使用私有的框架。
// 系统改变了做法时找不到，菜单中就没有“翻译”。
@interface CViewServiceText : NSTextView
@end

@implementation CViewServiceText
- (NSView *)hitTest:(NSPoint)point {
	(void)point;
	return nil;
}

- (BOOL)acceptsFirstResponder {
	return NO;
}
@end

static CViewServiceText *create_text(NSString *string, NSRect frame, CGFloat size) {
	CViewServiceText *view = [[CViewServiceText alloc] initWithFrame:frame];
	view.editable = NO;
	view.drawsBackground = NO;
	view.verticallyResizable = NO;
	view.textContainerInset = NSZeroSize;
	view.textContainer.lineFragmentPadding = 0;
	view.string = string;
	view.font = [NSFont systemFontOfSize:size];
	view.textColor = NSColor.clearColor;
	view.selectedTextAttributes = @{};
	[view setSelectedRange:NSMakeRange(0, string.length)];
	return view;
}

static NSMenuItem *find_translate_item(NSTextView *view) {
	const NSPoint point = [view convertPoint:NSMakePoint(1, MIN(4, view.bounds.size.height / 2)) toView:nil]; // 在文字上
	NSEvent *event = [NSEvent mouseEventWithType:NSEventTypeRightMouseDown location:point modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
		windowNumber:view.window.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1];
	for (NSMenuItem *item in [view menuForEvent:event].itemArray) {
		if (item.target && [NSStringFromClass([item.target class]) containsString:@"Translate"]) return item;
	}
	return nil;
}

static bool can_translate(NSString *string) {
	static NSString *last; // 同一段文字不重复查找，每次要几毫秒
	static bool found;
	if (![last isEqualToString:string]) {
		last = string;
		found = find_translate_item(create_text(string, NSMakeRect(0, 0, 300, 20), 13)) != nil;
	}
	return found;
}

bool system_text_service_is_available(SystemTextService service, const char *text) {
	if (!NSApp || !text || !*text) return service == SYSTEM_TEXT_SEARCH && text && *text;
	if (service != SYSTEM_TEXT_TRANSLATE) return true;
	@autoreleasepool {
		NSString *string = [NSString stringWithUTF8String:text];
		return string && can_translate(string);
	}
}

const char *system_text_service_get_search_provider(void) {
	static char name[64];
	@autoreleasepool {
		NSDictionary *services = [NSUserDefaults.standardUserDefaults dictionaryForKey:@"NSPreferredWebServices"], *search = services[@"NSWebServicesProviderWebSearch"];
		NSString *found = [search isKindOfClass:NSDictionary.class] ? search[@"NSDefaultDisplayName"] : nil;
		if (![found isKindOfClass:NSString.class] || ![found getCString:name maxLength:sizeof name encoding:NSUTF8StringEncoding]) SDL_strlcpy(name, "Google", sizeof name); // 没有改过设置
	}
	return name;
}

static void look_up(NSView *content, NSString *string, NSRect frame, CGFloat size) {
	NSFont *font = [NSFont systemFontOfSize:size];
	NSAttributedString *text = [[NSAttributedString alloc] initWithString:string attributes:@{NSFontAttributeName: font, NSForegroundColorAttributeName: NSColor.labelColor}];
	const CGFloat space = frame.size.height - font.ascender + font.descender;
	[content showDefinitionForAttributedString:text atPoint:NSMakePoint(frame.origin.x, NSMinY(frame) + space / 2 - font.descender)]; // 基线的开头
}

static void translate(NSView *content, NSString *string, NSRect frame, CGFloat size) {
	static CViewServiceText *shown; // 弹出的内容依附于它
	static id observer;
	[shown removeFromSuperview];
	frame.size.width = ceil(frame.size.width) + 2; // 字体不完全相同，窄一点就会换行
	shown = create_text(string, frame, size);
	[content addSubview:shown];
	NSMenuItem *item = find_translate_item(shown);
	if (!observer) {
		observer = [NSNotificationCenter.defaultCenter addObserverForName:NSPopoverDidCloseNotification object:nil queue:nil usingBlock:^(NSNotification *notification) {
			(void)notification;
			[shown removeFromSuperview];
			shown = nil;
		}];
	}
	if (item) [NSApp sendAction:item.action to:item.target from:item];
}

static void share(NSView *content, NSString *string, NSRect frame) {
	static NSSharingServicePicker *picker; // 显示时需要一直持有
	picker = [[NSSharingServicePicker alloc] initWithItems:@[string]];
	[picker showRelativeToRect:frame ofView:content preferredEdge:NSRectEdgeMaxY];
}

void system_text_service_perform(SystemTextService service, SDL_Window *window, const char *text, SDL_FRect rect, float font_size) {
	@autoreleasepool {
		NSWindow *owner = (__bridge NSWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL);
		NSView *content = owner.contentView;
		NSString *string = [NSString stringWithUTF8String:text];
		if (!content || !string.length) return;
		const NSRect frame = NSMakeRect(rect.x, content.bounds.size.height - rect.y - rect.h, rect.w, rect.h);
		switch (service) {
			case SYSTEM_TEXT_LOOK_UP: look_up(content, string, frame, font_size); break;
			case SYSTEM_TEXT_TRANSLATE: translate(content, string, frame, font_size); break;
			case SYSTEM_TEXT_SHARE: share(content, string, frame); break;
			case SYSTEM_TEXT_SEARCH: { // 与 NSTextView 相同，不改变系统的剪贴板
				NSPasteboard *board = [NSPasteboard pasteboardWithUniqueName];
				[board declareTypes:@[NSPasteboardTypeString] owner:nil];
				[board setString:string forType:NSPasteboardTypeString];
				NSPerformService(@"Search With %WebSearchProvider@", board);
				dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 60 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
					[board releaseGlobally];
				});
				break;
			}
		}
	}
}

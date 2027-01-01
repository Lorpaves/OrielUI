#import <AppKit/AppKit.h>
#include "SystemSearch.h"

const char *system_search_get_provider(void) {
	static char name[64];
	@autoreleasepool {
		NSDictionary *services = [NSUserDefaults.standardUserDefaults dictionaryForKey:@"NSPreferredWebServices"], *search = services[@"NSWebServicesProviderWebSearch"];
		NSString *found = [search isKindOfClass:NSDictionary.class] ? search[@"NSDefaultDisplayName"] : nil;
		if (![found isKindOfClass:NSString.class] || ![found getCString:name maxLength:sizeof name encoding:NSUTF8StringEncoding]) SDL_strlcpy(name, "Google", sizeof name); // 没有改过设置
	}
	return name;
}

void system_search_perform(const char *text) {
	@autoreleasepool {
		NSString *string = [NSString stringWithUTF8String:text];
		if (!string.length) return;
		NSPasteboard *board = [NSPasteboard pasteboardWithUniqueName]; // 不改变系统的剪贴板
		[board declareTypes:@[NSPasteboardTypeString] owner:nil];
		[board setString:string forType:NSPasteboardTypeString];
		NSPerformService(@"Search With %WebSearchProvider@", board);
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 60 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
			[board releaseGlobally];
		});
	}
}

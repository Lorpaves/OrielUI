#import <Foundation/Foundation.h>
#include "SystemGlass.h"

static NSString *const tint_key = @"NSGlassTintAmount"; // AppKit 也从这里读取
static float tint_amount;

static void read_tint_amount(void) {
	tint_amount = SDL_clamp([NSUserDefaults.standardUserDefaults floatForKey:tint_key], 0.0f, 1.0f);
}

@interface OrielUIGlassObserver : NSObject
@end

@implementation OrielUIGlassObserver
- (void)observeValueForKeyPath:(NSString *)path ofObject:(id)object change:(NSDictionary *)change context:(void *)context {
	float before = tint_amount;
	read_tint_amount();
	if (tint_amount == before) return;
	SDL_Event event = {.type = SDL_EVENT_SYSTEM_THEME_CHANGED};
	SDL_PushEvent(&event);
}
@end

float system_glass_get_tint_amount(void) {
	static OrielUIGlassObserver *observer;
	if (!observer) {
		@autoreleasepool {
			observer = [OrielUIGlassObserver new];
			[NSUserDefaults.standardUserDefaults addObserver:observer forKeyPath:tint_key options:0 context:NULL];
			read_tint_amount();
		}
	}
	return tint_amount;
}

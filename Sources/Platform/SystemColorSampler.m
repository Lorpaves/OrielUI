#import <AppKit/AppKit.h>
#include "SystemColorSampler.h"

static NSColorSampler *sampler; // 正在使用的

bool system_color_sampler_is_available(void) {
	const char *driver = SDL_GetCurrentVideoDriver();
	return driver && SDL_strcmp(driver, "cocoa") == 0;
}

bool system_color_sampler_show(void (*done)(void *context, const SDL_Color *color), void *context) {
	if (sampler || !system_color_sampler_is_available()) return false;
	@autoreleasepool {
		sampler = [NSColorSampler new];
		[sampler showSamplerWithSelectionHandler:^(NSColor *selected) {
			NSColor *found = [selected colorUsingColorSpace:NSColorSpace.sRGBColorSpace];
			sampler = nil;
			if (!found) {
				done(context, NULL);
				return;
			}
			const CGFloat parts[] = {found.redComponent, found.greenComponent, found.blueComponent};
			Uint8 bytes[3];
			for (int i = 0; i < 3; i++) bytes[i] = (Uint8)lround(SDL_clamp(parts[i], 0, 1) * 255);
			done(context, &(SDL_Color){bytes[0], bytes[1], bytes[2], 255});
		}];
		return true;
	}
}

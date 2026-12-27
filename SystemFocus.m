#import <AppKit/AppKit.h>
#include "SystemFocus.h"

static Uint8 to_byte(CGFloat value) {
	return (Uint8)SDL_lround(SDL_clamp(value, 0.0, 1.0) * 255);
}

static SDL_Color to_color(NSColor *color) {
	color = [color colorUsingColorSpace:NSColorSpace.sRGBColorSpace];
	return (SDL_Color){
		to_byte(color.redComponent), to_byte(color.greenComponent), to_byte(color.blueComponent), to_byte(color.alphaComponent)
	};
}

FocusPreferences focus_get_preferences(void) {
	@autoreleasepool {
		__block FocusPreferences result = {.keyboard_navigation = NSApplication.sharedApplication.fullKeyboardAccessEnabled};
		[[NSAppearance appearanceNamed:NSAppearanceNameAqua] performAsCurrentDrawingAppearance:^{
			result.ring_color = to_color(NSColor.keyboardFocusIndicatorColor);
			result.caret_color = to_color(NSColor.textInsertionPointColor);
			result.selection_color = to_color(NSColor.selectedTextBackgroundColor);
		}];
		return result;
	}
}

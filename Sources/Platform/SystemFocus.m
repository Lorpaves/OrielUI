#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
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

FocusPreferences focus_get_preferences(bool dark) {
	@autoreleasepool {
		__block FocusPreferences result = {.keyboard_navigation = NSApplication.sharedApplication.fullKeyboardAccessEnabled};
		[[NSAppearance appearanceNamed:dark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua] performAsCurrentDrawingAppearance:^{
			result.ring_color = to_color(NSColor.keyboardFocusIndicatorColor);
			result.caret_color = to_color(NSColor.textInsertionPointColor);
			result.selection_color = to_color(NSColor.selectedTextBackgroundColor);
			result.accent_color = to_color(NSColor.controlAccentColor);
			result.selected_content_color = to_color(NSColor.selectedContentBackgroundColor);
		}];
		return result;
	}
}

// 系统按次数记录，打开和关闭需要成对。
void focus_set_secure_input(bool secure) {
	static bool enabled;
	if (secure == enabled) return;
	if ((secure ? EnableSecureEventInput() : DisableSecureEventInput()) == noErr) enabled = secure;
}

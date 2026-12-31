#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include "SystemPopup.h"

float system_popup_set_corner_radius(SDL_Window *window, float radius, bool dark) {
	@autoreleasepool {
		NSWindow *popup = (__bridge NSWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL);
		popup.contentView.wantsLayer = YES; // 显示之前还没有图层
		CALayer *layer = popup.contentView.layer;
		if (!layer) return 0;
		popup.appearance = [NSAppearance appearanceNamed:dark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua]; // 决定边缘的颜色
		popup.opaque = NO;
		popup.backgroundColor = NSColor.clearColor;
		popup.hasShadow = YES; // 按裁剪后的形状
		layer.cornerRadius = radius;
		layer.cornerCurve = kCACornerCurveContinuous;
		layer.masksToBounds = YES;
		return radius;
	}
}

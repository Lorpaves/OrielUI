#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include "SystemPopup.h"

static NSWindow *get_window(SDL_Window *window) {
	return (__bridge NSWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL);
}

// 返回裁剪内容的图层，失败时为 nil。
static CALayer *prepare(NSWindow *popup, bool dark) {
	popup.contentView.wantsLayer = YES; // 显示之前还没有图层
	popup.appearance = [NSAppearance appearanceNamed:dark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua]; // 决定边缘的颜色
	popup.opaque = NO;
	popup.backgroundColor = NSColor.clearColor;
	popup.hasShadow = YES; // 按裁剪后的形状
	return popup.contentView.layer;
}

float system_popup_set_corner_radius(SDL_Window *window, float radius, bool dark) {
	@autoreleasepool {
		CALayer *layer = prepare(get_window(window), dark);
		if (!layer) return 0;
		layer.cornerRadius = radius;
		layer.cornerCurve = kCACornerCurveContinuous;
		layer.masksToBounds = YES;
		return radius;
	}
}

bool system_popup_supports_shape(void) {
	return true;
}

bool system_popup_set_shape(SDL_Window *window, const SystemPathElement *elements, int count, bool dark) {
	@autoreleasepool {
		NSWindow *popup = get_window(window);
		CALayer *layer = prepare(popup, dark);
		if (!layer) return false;
		const CGFloat height = layer.bounds.size.height;
		CGMutablePathRef path = CGPathCreateMutable();
		for (int i = 0; i < count; i++) {
			const SDL_FPoint *p = elements[i].points;
			if (elements[i].verb == SYSTEM_PATH_MOVE) CGPathMoveToPoint(path, NULL, p[0].x, height - p[0].y);
			else if (elements[i].verb == SYSTEM_PATH_LINE) CGPathAddLineToPoint(path, NULL, p[0].x, height - p[0].y);
			else CGPathAddCurveToPoint(path, NULL, p[0].x, height - p[0].y, p[1].x, height - p[1].y, p[2].x, height - p[2].y);
		}
		CGPathCloseSubpath(path);
		CAShapeLayer *mask = [CAShapeLayer layer];
		mask.path = path;
		CGPathRelease(path);
		[CATransaction begin];
		CATransaction.disableActions = YES;
		layer.mask = mask;
		[CATransaction commit];
		[popup invalidateShadow];
		return true;
	}
}

void system_popup_set_scale(SDL_Window *window, float scale, SDL_FPoint center) {
	@autoreleasepool {
		NSWindow *popup = get_window(window);
		CALayer *layer = popup.contentView.layer.superlayer; // 视图自己的 transform 会被 AppKit 改回去
		if (!layer) return;
		const CGSize size = layer.bounds.size;
		const CGFloat x = center.x - size.width * layer.anchorPoint.x, y = size.height * (1 - layer.anchorPoint.y) - center.y;
		const CATransform3D transform = CATransform3DMakeTranslation(x * (1 - scale), y * (1 - scale), 0);
		[CATransaction begin];
		CATransaction.disableActions = YES;
		layer.sublayerTransform = CATransform3DScale(transform, scale, scale, 1);
		[CATransaction commit];
		[popup invalidateShadow];
	}
}

void system_popup_ignore_mouse(SDL_Window *window) {
	get_window(window).ignoresMouseEvents = YES;
}

void system_popup_make_key(SDL_Window *window) {
	if (NSApp.active) [get_window(window) makeKeyWindow];
}

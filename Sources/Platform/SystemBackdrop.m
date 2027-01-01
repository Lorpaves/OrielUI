#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/runtime.h>
#include "SystemBackdrop.h"

// 每个窗口的最底层都有一个只负责取景的 CABackdropLayer，AppKit 用它一次取得窗口后面的画面。
// 我们的图层加入同一组，取得的就是窗口后面的内容，而不是窗口自己的底色，系统的标题栏和阴影也不受影响。
// CABackdropLayer、CAFilter 和 CAChameleonLayer 没有公开，所以都按名称查找，找不到时视为不支持。
@interface NSObject (OrielUIFilter)
+ (id)filterWithType:(NSString *)type;
@end

static id create_filter(NSString *type, NSDictionary<NSString *, id> *values) {
	id filter = [NSClassFromString(@"CAFilter") filterWithType:type];
	for (NSString *key in values) [filter setValue:values[key] forKey:key];
	return filter;
}

static CGColorRef create_color(SDL_FColor color) CF_RETURNS_RETAINED;
static CGColorRef create_color(SDL_FColor color) {
	CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceExtendedSRGB);
	CGColorRef result = CGColorCreate(space, (CGFloat[]){color.r, color.g, color.b, color.a});
	CGColorSpaceRelease(space);
	return result;
}

static NSWindow *get_window(SDL_Window *window) {
	return (__bridge NSWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL);
}

// 窗口最底层负责取景的图层，窗口显示之后才有。
static CALayer *find_capture(NSWindow *window) {
	Class backdrop = NSClassFromString(@"CABackdropLayer");
	CALayer *top = window.contentView.layer;
	while (top.superlayer) top = top.superlayer;
	for (CALayer *layer in backdrop ? top.sublayers : nil) {
		if (![layer isKindOfClass:backdrop] || ![layer respondsToSelector:NSSelectorFromString(@"groupNamespace")]) continue;
		if ([[layer valueForKey:@"captureOnly"] boolValue] && [[layer valueForKey:@"windowServerAware"] boolValue]) return layer;
	}
	return nil;
}

// MARK: ---一块毛玻璃---
// 提交的画面要排队，会比图层晚几帧才显示。移动时图层盖住最近几帧经过的范围，多出来的部分被窗口的内容挡住，看不见。
enum { TRAIL_COUNT = 4 };

@interface OrielUIBackdropItem : NSObject
@property(nonatomic, readonly) CALayer *layer;
@property(nonatomic, readonly) bool settled;
- (void)moveTo:(CGRect)target;
- (void)settle;
@end

@implementation OrielUIBackdropItem {
	CALayer *_capture, *_fill, *_tone, *_wallpaper;
	SystemBackdrop _values;
	CGRect _trail[TRAIL_COUNT]; // 从新到旧，还没有时为空
	bool _ready;
}

- (instancetype)initWithCapture:(CALayer *)source {
	if (!(self = [super init])) return nil;
	_layer = [CALayer layer];
	_layer.zPosition = -1; // 在 Metal 图层的下面
	_layer.autoresizingMask = kCALayerMinYMargin; // 缩放窗口时与内容一样贴住顶边
	_capture = [NSClassFromString(@"CABackdropLayer") layer];
	for (NSString *key in @[@"windowServerAware", @"groupName", @"groupNamespace", @"scale"]) [_capture setValue:[source valueForKey:key] forKey:key];
	_fill = [CALayer layer];
	_tone = [CALayer layer];
	_wallpaper = [NSClassFromString(@"CAChameleonLayer") layer];
	for (CALayer *part in [NSArray arrayWithObjects:_capture, _fill, _tone, _wallpaper, nil]) { // 没有 _wallpaper 时到此为止
		part.autoresizingMask = kCALayerWidthSizable | kCALayerHeightSizable;
		[_layer addSublayer:part];
	}
	return self;
}

- (void)moveTo:(CGRect)target {
	CGRect shown = target;
	for (int i = 0; i < TRAIL_COUNT && !CGRectIsEmpty(_trail[i]); i++) shown = CGRectUnion(shown, _trail[i]);
	SDL_memmove(_trail + 1, _trail, sizeof _trail - sizeof _trail[0]);
	_trail[0] = target;
	_layer.frame = shown;
}

- (bool)settled {
	return CGRectEqualToRect(_layer.frame, _trail[0]);
}

- (void)settle {
	SDL_memset(_trail + 1, 0, sizeof _trail - sizeof _trail[0]);
	_layer.frame = _trail[0];
}

- (void)setValues:(const SystemBackdrop *)values {
	SystemBackdrop next = *values;
	next.frame = (SDL_FRect){0};
	if (_ready && SDL_memcmp(&_values, &next, sizeof next) == 0) return;
	_values = next;
	_ready = true;
	_capture.hidden = next.blur <= 0;
	if (next.blur > 0) {
		NSMutableArray *filters = [NSMutableArray arrayWithObjects:create_filter(@"sdrNormalize", @{}),
			create_filter(@"gaussianBlur", @{@"inputRadius": @(next.blur), @"inputNormalizeEdges": @YES}), nil];
		if (next.saturation != 1) [filters addObject:create_filter(@"colorSaturate", @{@"inputAmount": @(next.saturation)})];
		_capture.filters = filters;
	}
	CGColorRef color = create_color(next.tint);
	_fill.backgroundColor = color;
	CGColorRelease(color);
	bool darkens = next.brightest < 1, lightens = next.darkest > 0;
	float tone = darkens ? next.brightest : next.darkest;
	_tone.hidden = !darkens && !lightens;
	_tone.compositingFilter = _tone.hidden ? nil : create_filter(darkens ? @"darkenBlendMode" : @"lightenBlendMode", @{});
	color = create_color((SDL_FColor){tone, tone, tone, 1});
	_tone.backgroundColor = color;
	CGColorRelease(color);
	_wallpaper.hidden = next.wallpaper <= 0;
	_wallpaper.opacity = next.wallpaper;
}
@end

// MARK: ---一个窗口---
@interface OrielUIBackdrops : NSObject
@end

@implementation OrielUIBackdrops {
	__weak NSWindow *_window;
	NSMutableArray<OrielUIBackdropItem *> *_items;
	CALayer *_base; // 铺满窗口的颜色，图层还没有跟上时不会露出黑色
	NSUInteger _count; // 正在使用的，其余的等画面换掉之后再移除
	Uint64 _generation;
}

- (instancetype)initWithWindow:(NSWindow *)window {
	if (!(self = [super init])) return nil;
	_window = window;
	_items = [NSMutableArray array];
	return self;
}

- (CAMetalLayer *)metalLayer {
	for (NSView *view in _window.contentView.subviews) {
		if ([view.layer isKindOfClass:CAMetalLayer.class]) return (CAMetalLayer *)view.layer;
	}
	return nil;
}

- (void)update:(const SystemBackdrop *)backdrops count:(NSUInteger)count {
	if (!count && !_items.count) return;
	NSView *content = _window.contentView;
	CALayer *source = count ? find_capture(_window) : nil;
	if (!source) count = 0;
	[CATransaction begin];
	CATransaction.disableActions = YES;
	if (count) {
		self.metalLayer.opaque = NO;
		if (!_base) {
			_base = [CALayer layer];
			_base.zPosition = -2;
			_base.autoresizingMask = kCALayerWidthSizable | kCALayerHeightSizable;
		}
		if (!_base.superlayer) [content.layer addSublayer:_base];
		_base.frame = content.bounds;
		CGColorRef color = create_color((SDL_FColor){backdrops[0].tint.r, backdrops[0].tint.g, backdrops[0].tint.b, 1});
		_base.backgroundColor = color;
		CGColorRelease(color);
	}
	for (NSUInteger i = 0; i < count; i++) {
		const SDL_FRect *frame = &backdrops[i].frame;
		if (i == _items.count) {
			[_items addObject:[[OrielUIBackdropItem alloc] initWithCapture:source]];
			[content.layer addSublayer:_items[i].layer];
		} else if (i >= _count) {
			[_items[i] settle]; // 上次用完之后还没有移除，不需要盖住原来的位置
		}
		[_items[i] moveTo:CGRectMake(frame->x, content.bounds.size.height - frame->y - frame->h, frame->w, frame->h)];
		[_items[i] setValues:&backdrops[i]];
	}
	[CATransaction commit];
	bool settled = _count == count && count == _items.count;
	for (NSUInteger i = 0; settled && i < count; i++) settled = _items[i].settled;
	_count = count;
	Uint64 generation = ++_generation;
	if (settled) return;
	__weak OrielUIBackdrops *weak = self;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 100 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
		[weak settle:generation];
	});
}

// 新的画面已经显示，去掉多余的部分。
- (void)settle:(Uint64)generation {
	if (generation != _generation) return;
	[CATransaction begin];
	CATransaction.disableActions = YES;
	while (_items.count > _count) {
		[_items.lastObject.layer removeFromSuperlayer];
		[_items removeLastObject];
	}
	for (OrielUIBackdropItem *item in _items) [item settle];
	if (!_count) {
		[_base removeFromSuperlayer];
		self.metalLayer.opaque = YES;
	}
	[CATransaction commit];
}
@end

// MARK: ---Public---
@interface OrielUITransparencyObserver : NSObject
@end

@implementation OrielUITransparencyObserver
- (void)settingsChanged:(NSNotification *)notification {
	SDL_Event event = {.type = SDL_EVENT_SYSTEM_THEME_CHANGED};
	SDL_PushEvent(&event);
}
@end

bool system_backdrop_is_available(SDL_Window *window) {
	@autoreleasepool {
		static OrielUITransparencyObserver *observer;
		if (!observer) {
			observer = [OrielUITransparencyObserver new];
			[NSWorkspace.sharedWorkspace.notificationCenter addObserver:observer selector:@selector(settingsChanged:)
				name:NSWorkspaceAccessibilityDisplayOptionsDidChangeNotification object:nil];
		}
		if (!window || !NSClassFromString(@"CAFilter") || NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceTransparency) return false;
		return find_capture(get_window(window)) != nil;
	}
}

void system_backdrop_update(SDL_Window *window, const SystemBackdrop *backdrops, int count) {
	static const char key;
	@autoreleasepool {
		NSWindow *owner = window ? get_window(window) : nil;
		if (!owner) return;
		OrielUIBackdrops *state = objc_getAssociatedObject(owner, &key);
		if (!state) {
			if (count <= 0) return;
			state = [[OrielUIBackdrops alloc] initWithWindow:owner];
			objc_setAssociatedObject(owner, &key, state, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		}
		[state update:backdrops count:(NSUInteger)SDL_max(count, 0)];
	}
}

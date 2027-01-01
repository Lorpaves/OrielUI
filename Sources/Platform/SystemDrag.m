#import <objc/runtime.h>
#import "SystemWindow.h"
#include "SystemDrag.h"

// 盖住整个窗口、看不见也不响应鼠标的视图，只用来接收拖放和开始拖动。
// 放在 SDL 的 Metal 视图下面，系统仍然能找到它，而且比窗口自己优先。
@interface OrielUIDragView : NSView <NSDraggingSource>
@property(nonatomic) SDL_WindowID windowID;
@property(nonatomic) SystemDragHandler handler;
@property(nonatomic) DragOperation withinApplication, outsideApplication;
@property(nonatomic) BOOL ignoresModifierKeys;
@end

// 没有文字、网址和文件的内容，只能放到自己的其他窗口中。每一项至少需要一种类型，否则系统会抛出异常。
static NSPasteboardType const private_type = @"orielui.private-item";

static DragTypes get_types(NSPasteboard *pasteboard) {
	DragTypes types = 0;
	if ([pasteboard availableTypeFromArray:@[NSPasteboardTypeFileURL]]) types |= DRAG_TYPE_FILE;
	if ([pasteboard availableTypeFromArray:@[NSPasteboardTypeURL]]) types |= DRAG_TYPE_URL;
	if ([pasteboard availableTypeFromArray:@[NSPasteboardTypeString, NSPasteboardTypeRTF, NSPasteboardTypeHTML]]) types |= DRAG_TYPE_TEXT;
	if ([pasteboard availableTypeFromArray:@[NSPasteboardTypeColor]]) types |= DRAG_TYPE_COLOR;
	return types;
}

static const char *read_string(NSPasteboardItem *item, NSPasteboardType type) {
	return [item stringForType:type].UTF8String; // 在 autoreleasepool 结束之前有效
}

// RTF 不一定是 UTF-8，按原样读取。
static const char *read_bytes(NSPasteboardItem *item, NSPasteboardType type) {
	NSData *data = [item dataForType:type];
	if (!data.length) return NULL;
	NSMutableData *copy = [NSMutableData dataWithData:data];
	[copy appendBytes:"" length:1];
	CFAutorelease(CFBridgingRetain(copy)); // 在 autoreleasepool 结束之前有效
	return copy.bytes;
}

static bool read_color(NSPasteboardItem *item, SDL_Color *color) {
	NSData *data = [item dataForType:NSPasteboardTypeColor];
	NSColor *found = data ? [[[NSColor alloc] initWithPasteboardPropertyList:data ofType:NSPasteboardTypeColor] colorUsingColorSpace:NSColorSpace.sRGBColorSpace] : nil;
	if (!found) return false;
	const CGFloat parts[] = {found.redComponent, found.greenComponent, found.blueComponent, found.alphaComponent};
	Uint8 bytes[4];
	for (int i = 0; i < 4; i++) bytes[i] = (Uint8)lround(SDL_clamp(parts[i], 0, 1) * 255);
	*color = (SDL_Color){bytes[0], bytes[1], bytes[2], bytes[3]};
	return true;
}

// 从自己的窗口拖出，包括其他窗口。
static bool is_own(id<NSDraggingInfo> info) {
	return [info.draggingSource isKindOfClass:OrielUIDragView.class];
}

@implementation OrielUIDragView {
	NSTimer *_timer;
	__weak NSDraggingSession *_session;
	bool _ignored; // 这次拖动交给 SDL
}

- (NSView *)hitTest:(NSPoint)point {
	return nil;
}

- (SDL_FPoint)convertToWindow:(NSPoint)point {
	return (SDL_FPoint){(float)point.x, (float)(self.bounds.size.height - point.y)};
}

- (DragOperation)send:(SystemDragEvent)event {
	SDL_Window *window = SDL_GetWindowFromID(_windowID);
	return window && _handler ? _handler(window, &event) : SYSTEM_DRAG_IGNORED;
}

- (SystemDragEvent)createEvent:(SystemDragPhase)phase info:(id<NSDraggingInfo>)info {
	return (SystemDragEvent){
		.phase = phase, .location = [self convertToWindow:info.draggingLocation], .operation = (DragOperation)info.draggingSourceOperationMask & DRAG_OPERATION_EVERY,
		.types = get_types(info.draggingPasteboard), .local = is_own(info)
	};
}

// MARK: ---接收---
- (BOOL)wantsPeriodicDraggingUpdates {
	return YES;
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)info {
	DragOperation operation = [self send:[self createEvent:SYSTEM_DRAG_UPDATED info:info]];
	_ignored = operation == SYSTEM_DRAG_IGNORED;
	return _ignored ? [(id<NSDraggingDestination>)self.window draggingEntered:info] : operation;
}

- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)info {
	if (_ignored) return [(id<NSDraggingDestination>)self.window draggingUpdated:info];
	DragOperation operation = [self send:[self createEvent:SYSTEM_DRAG_UPDATED info:info]];
	return operation == SYSTEM_DRAG_IGNORED ? NSDragOperationNone : operation;
}

- (void)draggingExited:(id<NSDraggingInfo>)info {
	if (_ignored) [(id<NSDraggingDestination>)self.window draggingExited:info];
	else [self send:(SystemDragEvent){.phase = SYSTEM_DRAG_EXITED, .local = is_own(info)}];
}

- (BOOL)prepareForDragOperation:(id<NSDraggingInfo>)info {
	return YES;
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)info {
	if (_ignored) return [(id<NSDraggingDestination>)self.window performDragOperation:info];
	@autoreleasepool {
		NSArray<NSPasteboardItem *> *sources = info.draggingPasteboard.pasteboardItems;
		DraggingItem *items = SDL_calloc(SDL_max(sources.count, 1), sizeof *items);
		SDL_Color *colors = SDL_calloc(SDL_max(sources.count, 1), sizeof *colors);
		if (!items || !colors) {
			SDL_free(items);
			SDL_free(colors);
			return NO;
		}
		for (NSUInteger i = 0; i < sources.count; i++) {
			NSString *file = [sources[i] stringForType:NSPasteboardTypeFileURL];
			items[i] = (DraggingItem){.text = read_string(sources[i], NSPasteboardTypeString), .url = read_string(sources[i], NSPasteboardTypeURL),
				.html = read_bytes(sources[i], NSPasteboardTypeHTML), .rtf = read_bytes(sources[i], NSPasteboardTypeRTF)};
			if (read_color(sources[i], &colors[i])) items[i].color = &colors[i];
			if (file) items[i].file = [NSURL URLWithString:file].path.UTF8String; // 有的来源给出的是文件的编号，path 会换算成路径
		}
		SystemDragEvent event = [self createEvent:SYSTEM_DRAG_PERFORM info:info];
		event.items = items;
		event.item_count = (int)sources.count;
		DragOperation operation = [self send:event];
		SDL_free(items);
		SDL_free(colors);
		return operation != DRAG_OPERATION_NONE && operation != SYSTEM_DRAG_IGNORED;
	}
}

// MARK: ---来源---
static NSImage *create_image(SDL_Surface *surface, NSSize size) {
	SDL_Surface *pixels = surface ? SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32) : NULL;
	if (!pixels) return [[NSImage alloc] initWithSize:size];
	NSBitmapImageRep *bitmap = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:pixels->w pixelsHigh:pixels->h bitsPerSample:8
		samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSCalibratedRGBColorSpace bitmapFormat:NSBitmapFormatAlphaNonpremultiplied
		bytesPerRow:pixels->w * 4 bitsPerPixel:32];
	for (int y = 0; bitmap && y < pixels->h; y++) SDL_memcpy(bitmap.bitmapData + y * bitmap.bytesPerRow, (Uint8 *)pixels->pixels + y * pixels->pitch, (size_t)pixels->w * 4);
	SDL_DestroySurface(pixels);
	bitmap = [bitmap bitmapImageRepByRetaggingWithColorSpace:NSColorSpace.sRGBColorSpace];
	NSImage *image = [[NSImage alloc] initWithSize:size];
	if (bitmap) [image addRepresentation:bitmap];
	bitmap.size = size;
	return image;
}

- (BOOL)begin:(const DraggingItem *)items count:(int)count location:(SDL_FPoint)location {
	NSMutableArray<NSDraggingItem *> *dragged = [NSMutableArray array];
	CGFloat height = self.bounds.size.height;
	for (int i = 0; i < count; i++) {
		NSPasteboardItem *data = [NSPasteboardItem new];
		if (items[i].file) [data setString:[NSURL fileURLWithPath:@(items[i].file)].absoluteString forType:NSPasteboardTypeFileURL];
		if (items[i].url) [data setString:@(items[i].url) forType:NSPasteboardTypeURL];
		if (items[i].color) {
			const SDL_Color *color = items[i].color;
			id encoded = [[NSColor colorWithSRGBRed:color->r / 255.0 green:color->g / 255.0 blue:color->b / 255.0 alpha:color->a / 255.0] pasteboardPropertyListForType:NSPasteboardTypeColor];
			if ([encoded isKindOfClass:NSData.class]) [data setData:encoded forType:NSPasteboardTypeColor];
		}
		if (items[i].rtf) [data setData:[NSData dataWithBytes:items[i].rtf length:SDL_strlen(items[i].rtf)] forType:NSPasteboardTypeRTF];
		if (items[i].html) [data setData:[NSData dataWithBytes:items[i].html length:SDL_strlen(items[i].html)] forType:NSPasteboardTypeHTML];
		if (items[i].text) [data setString:@(items[i].text) forType:NSPasteboardTypeString];
		else if (items[i].url) [data setString:@(items[i].url) forType:NSPasteboardTypeString]; // 可以拖到只接收文字的地方
		if (!data.types.count) [data setString:@"" forType:private_type];
		NSDraggingItem *item = [[NSDraggingItem alloc] initWithPasteboardWriter:data];
		const SDL_FRect *frame = &items[i].frame;
		NSRect rect = NSMakeRect(frame->x, height - frame->y - frame->h, SDL_max(frame->w, 1), SDL_max(frame->h, 1));
		[item setDraggingFrame:rect contents:create_image(items[i].image, rect.size)];
		[dragged addObject:item];
	}
	if (!dragged.count) return NO;
	NSEvent *event = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDragged location:NSMakePoint(location.x, height - location.y)
		modifierFlags:NSEvent.modifierFlags timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:self.window.windowNumber
		context:nil eventNumber:0 clickCount:1 pressure:1];
	NSDraggingSession *session = [self beginDraggingSessionWithItems:dragged event:event source:self];
	if (!session) return NO;
	session.draggingFormation = NSDraggingFormationNone;
	_session = session;
	__weak OrielUIDragView *weak = self;
	_timer = [NSTimer timerWithTimeInterval:1.0 / 60 repeats:YES block:^(NSTimer *timer) {
		OrielUIDragView *view = weak;
		if (view) [view send:(SystemDragEvent){.phase = SYSTEM_DRAG_TICK, .local = true}];
		else [timer invalidate];
	}];
	[NSRunLoop.mainRunLoop addTimer:_timer forMode:NSRunLoopCommonModes];
	return YES;
}

- (NSDragOperation)draggingSession:(NSDraggingSession *)session sourceOperationMaskForDraggingContext:(NSDraggingContext)context {
	return context == NSDraggingContextOutsideApplication ? _outsideApplication : _withinApplication;
}

- (BOOL)ignoreModifierKeysForDraggingSession:(NSDraggingSession *)session {
	return _ignoresModifierKeys;
}

- (void)draggingSession:(NSDraggingSession *)session endedAtPoint:(NSPoint)point operation:(NSDragOperation)operation {
	[_timer invalidate];
	_timer = nil;
	NSPoint location = [self.window convertPointFromScreen:point];
	// 松开的事件已经被系统的拖动取走，补发一次，否则 SDL 一直认为左键按着。
	NSEvent *event = [NSEvent mouseEventWithType:NSEventTypeLeftMouseUp location:location modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
		windowNumber:self.window.windowNumber context:nil eventNumber:0 clickCount:1 pressure:0];
	if (event) [NSApp postEvent:event atStart:NO];
	system_window_sync_modifiers();
	[self send:(SystemDragEvent){
		.phase = SYSTEM_DRAG_ENDED, .location = [self convertToWindow:location], .operation = (DragOperation)operation & DRAG_OPERATION_EVERY, .local = true
	}];
}
@end

// Core Graphics 画出的是预乘 Alpha，SDL_Surface 约定为非预乘。
static void unpremultiply(SDL_Surface *surface) {
	for (int y = 0; y < surface->h; y++) {
		Uint8 *pixel = (Uint8 *)surface->pixels + y * surface->pitch;
		for (int x = 0; x < surface->w; x++, pixel += 4) {
			for (int i = 0; pixel[3] && i < 3; i++) pixel[i] = (Uint8)SDL_min(255, (pixel[i] * 255 + pixel[3] / 2) / pixel[3]);
		}
	}
}

// MARK: ---Public---
static OrielUIDragView *find_view(SDL_Window *window, bool creates) {
	static const char key;
	NSWindow *owner = (__bridge NSWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL);
	if (!owner) return nil;
	OrielUIDragView *view = objc_getAssociatedObject(owner, &key);
	if (view || !creates) return view;
	view = [[OrielUIDragView alloc] initWithFrame:owner.contentView.bounds];
	view.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
	view.windowID = SDL_GetWindowID(window);
	[view registerForDraggedTypes:@[NSPasteboardTypeFileURL, NSPasteboardTypeURL, NSPasteboardTypeString, NSPasteboardTypeRTF, NSPasteboardTypeHTML, NSPasteboardTypeColor, private_type]];
	[owner.contentView addSubview:view positioned:NSWindowBelow relativeTo:nil];
	objc_setAssociatedObject(owner, &key, view, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	return view;
}

bool system_drag_attach(SDL_Window *window, SystemDragHandler handler) {
	@autoreleasepool {
		OrielUIDragView *view = window ? find_view(window, true) : nil;
		view.handler = handler;
		return view != nil;
	}
}

bool system_drag_begin(SDL_Window *window, const DraggingItem *items, int count, SDL_FPoint location,
		DragOperation within_application, DragOperation outside_application, bool ignores_modifier_keys) {
	@autoreleasepool {
		OrielUIDragView *view = window ? find_view(window, false) : nil;
		if (!view) return false;
		view.withinApplication = within_application;
		view.outsideApplication = outside_application;
		view.ignoresModifierKeys = ignores_modifier_keys;
		return [view begin:items count:count location:location];
	}
}

SDL_Cursor *system_drag_create_cursor(DragOperation operation) {
	@autoreleasepool {
		NSCursor *cursor = operation & DRAG_OPERATION_COPY ? NSCursor.dragCopyCursor : operation & DRAG_OPERATION_LINK ? NSCursor.dragLinkCursor : nil;
		if (!cursor) return NULL;
		NSSize size = cursor.image.size;
		// 与 SDL 相同，先是 1 倍的图片，再加上高分屏使用的。
		SDL_Surface *surfaces[2] = {0};
		for (int i = 0; i < 2; i++) {
			int width = (int)size.width * (i + 1), height = (int)size.height * (i + 1);
			surfaces[i] = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
			if (!surfaces[i]) continue;
			SDL_ClearSurface(surfaces[i], 0, 0, 0, 0);
			CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
			CGContextRef context = CGBitmapContextCreate(surfaces[i]->pixels, (size_t)width, (size_t)height, 8, (size_t)surfaces[i]->pitch, space, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
			CGColorSpaceRelease(space);
			if (!context) continue;
			NSGraphicsContext *saved = NSGraphicsContext.currentContext;
			NSGraphicsContext.currentContext = [NSGraphicsContext graphicsContextWithCGContext:context flipped:NO];
			[cursor.image drawInRect:NSMakeRect(0, 0, width, height)];
			NSGraphicsContext.currentContext = saved;
			CGContextRelease(context);
			unpremultiply(surfaces[i]);
		}
		if (surfaces[0] && surfaces[1]) SDL_AddSurfaceAlternateImage(surfaces[0], surfaces[1]);
		SDL_Cursor *result = surfaces[0] ? SDL_CreateColorCursor(surfaces[0], (int)cursor.hotSpot.x, (int)cursor.hotSpot.y) : NULL;
		SDL_DestroySurface(surfaces[0]);
		SDL_DestroySurface(surfaces[1]);
		return result;
	}
}

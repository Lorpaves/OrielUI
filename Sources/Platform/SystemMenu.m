#include "SystemMenu.h"
#import "SystemTextMenuInternal.h"
#import "SystemWindow.h"
#import <objc/runtime.h>

@class OrielUIMenu;

static const SystemMenuSource *source;
static OrielUIMenu *bar;
static NSMenu *popup; // 没有时为 nil，OrielUIMenu 或者系统为文字准备的
static bool checking; // SDL 的窗口也会收到这次按键
static bool cancelled; // 弹出的菜单已经取消，之后的选择不算

// 与 NSMenu 使用的字符相同。
static NSString *get_key(SDL_Keycode key) {
	unichar character = 0;
	switch (key) {
		case SDLK_KP_ENTER: character = NSEnterCharacter; break;
		case SDLK_DELETE: character = NSDeleteFunctionKey; break;
		case SDLK_INSERT: character = NSInsertFunctionKey; break;
		case SDLK_UP: character = NSUpArrowFunctionKey; break;
		case SDLK_DOWN: character = NSDownArrowFunctionKey; break;
		case SDLK_LEFT: character = NSLeftArrowFunctionKey; break;
		case SDLK_RIGHT: character = NSRightArrowFunctionKey; break;
		case SDLK_HOME: character = NSHomeFunctionKey; break;
		case SDLK_END: character = NSEndFunctionKey; break;
		case SDLK_PAGEUP: character = NSPageUpFunctionKey; break;
		case SDLK_PAGEDOWN: character = NSPageDownFunctionKey; break;
		default:
			if (key >= SDLK_F1 && key <= SDLK_F12) character = (unichar)(NSF1FunctionKey + (key - SDLK_F1));
			else if (key >= SDLK_F13 && key <= SDLK_F24) character = (unichar)(NSF13FunctionKey + (key - SDLK_F13));
			else if (key <= 0xffff) character = (unichar)key;
	}
	return character ? [NSString stringWithCharacters:&character length:1] : @"";
}

static NSEventModifierFlags get_modifiers(SDL_Keymod modifiers) {
	return (modifiers & SDL_KMOD_CTRL ? NSEventModifierFlagControl : 0) | (modifiers & SDL_KMOD_ALT ? NSEventModifierFlagOption : 0) |
		(modifiers & SDL_KMOD_SHIFT ? NSEventModifierFlagShift : 0) | (modifiers & SDL_KMOD_GUI ? NSEventModifierFlagCommand : 0);
}

@interface OrielUIMenu : NSMenu <NSMenuDelegate>
- (instancetype)initWithSource:(const void *)menu inBar:(bool)inBar;
- (void)reload;
@end

@implementation OrielUIMenu {
	const void *_source; // NULL 为最上面一级
	bool _inBar;
	NSArray<NSMenuItem *> *_items; // 由 source 创建的，其余的由系统添加
}

- (instancetype)initWithSource:(const void *)menu inBar:(bool)inBar {
	self = [super initWithTitle:@""];
	if (!self) return nil;
	_source = menu;
	_inBar = inBar;
	_items = @[];
	self.autoenablesItems = NO;
	self.delegate = self;
	return self;
}

- (NSMenuItem *)createItem:(const SystemMenuItem *)info {
	if (info->is_separator) return [NSMenuItem separatorItem];
	NSMenuItem *item = [[NSMenuItem alloc] initWithTitle:@"" action:NULL keyEquivalent:@""];
	if (@available(macOS 12, *)) item.allowsAutomaticKeyEquivalentLocalization = NO; // 与 menu_perform_key_equivalent 判断的一致
	if (!info->submenu) {
		item.action = @selector(chooseItem:);
		item.target = self;
	} else if (info->role == MENU_ROLE_SERVICES) {
		if (_inBar) item.submenu = NSApp.servicesMenu = [[NSMenu alloc] initWithTitle:@""];
	} else {
		OrielUIMenu *submenu = [[OrielUIMenu alloc] initWithSource:info->submenu inBar:_inBar];
		if (_inBar && info->role == MENU_ROLE_WINDOWS) NSApp.windowsMenu = submenu;
		if (_inBar && info->role == MENU_ROLE_HELP) NSApp.helpMenu = submenu;
		item.submenu = submenu;
		[submenu reload];
	}
	return item;
}

static void set_properties(NSMenuItem *item, const SystemMenuItem *info) {
	item.hidden = info->hidden;
	if (info->is_separator) return;
	item.title = (info->title ? [NSString stringWithUTF8String:info->title] : nil) ?: @"";
	item.submenu.title = item.title; // 菜单栏中显示的是它
	item.enabled = info->enabled;
	item.state = info->state > 0 ? NSControlStateValueOn : info->state < 0 ? NSControlStateValueMixed : NSControlStateValueOff;
	item.representedObject = [NSValue valueWithPointer:info->item];
	item.keyEquivalent = info->submenu ? @"" : get_key(info->key_equivalent);
	item.keyEquivalentModifierMask = get_modifiers(info->modifiers);
}

- (bool)canReuse:(NSMenuItem *)item for:(const SystemMenuItem *)info {
	if (item.isSeparatorItem || info->is_separator) return item.isSeparatorItem && info->is_separator;
	if (info->role == MENU_ROLE_SERVICES) return _inBar ? item.submenu && item.submenu == NSApp.servicesMenu : !item.submenu;
	const void *submenu = [item.submenu isKindOfClass:OrielUIMenu.class] ? ((OrielUIMenu *)item.submenu)->_source : NULL;
	return submenu == info->submenu && !item.submenu == !info->submenu;
}

// 结构没有变化时只修改原来的项，系统添加的内容仍留在原来的位置。
- (void)reload {
	SystemMenuItem info;
	bool same = true;
	NSUInteger count = 0;
	for (; source->get_item(_source, (int)count, &info); count++) same = same && count < _items.count && [self canReuse:_items[count] for:&info];
	if (!same || count != _items.count) {
		for (NSMenuItem *item in _items) if (item.menu == self) [self removeItem:item];
		NSMutableArray *items = [NSMutableArray new];
		for (NSUInteger i = 0; i < count && source->get_item(_source, (int)i, &info); i++) {
			NSMenuItem *item = [self createItem:&info];
			[self insertItem:item atIndex:(NSInteger)i];
			[items addObject:item];
		}
		_items = items;
	}
	NSMenuItem *line = nil; // 前面一个显示的是分隔线
	bool empty = true;
	for (NSUInteger i = 0; i < _items.count && source->get_item(_source, (int)i, &info); i++) {
		NSMenuItem *item = _items[i];
		if (info.role == MENU_ROLE_SERVICES && !_inBar) info.hidden = true; // “服务”只能在菜单栏中
		if (info.is_separator && (empty || line)) info.hidden = true; // 中间的项都隐藏了
		set_properties(item, &info);
		if (info.hidden) continue;
		line = info.is_separator ? item : nil;
		empty = false;
	}
	line.hidden = YES;
}

- (NSMenuItem *)findItem:(const void *)target {
	for (NSMenuItem *item in _items) if (((NSValue *)item.representedObject).pointerValue == target) return item;
	return nil;
}

- (void)menuNeedsUpdate:(NSMenu *)menu {
	(void)menu;
	source->update(_source);
	[self reload];
}

- (BOOL)performKeyEquivalent:(NSEvent *)event {
	if (self != bar) return [super performKeyEquivalent:event];
	checking = SDL_GetKeyboardFocus() != NULL;
	if (checking && event.isARepeat) return NO; // 每次闪烁约 50 毫秒，按住不放时会来不及
	BOOL performed = [super performKeyEquivalent:event];
	checking = false;
	return performed;
}

// SDL 会把同一次按键发送给窗口，视图可能优先处理，所以这里不执行。在系统设置中自定义的快捷键只有系统知道。
- (void)chooseItem:(NSMenuItem *)item {
	if (checking && !item.userKeyEquivalent.length) return;
	if (!_inBar && cancelled) return;
	source->choose(((NSValue *)item.representedObject).pointerValue);
}

@end

// 菜单打开时，SDL_PumpEvents 直到关闭才返回，计时器仍会触发。
static void follow_tracking(void) {
	static bool followed;
	if (followed) return;
	followed = true;
	static NSTimer *timer;
	NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
	[center addObserverForName:NSMenuDidBeginTrackingNotification object:nil queue:nil usingBlock:^(NSNotification *notification) {
		id menu = notification.object;
		if (!menu || (menu != bar && menu != popup)) return;
		if (menu == bar) source->begin_tracking();
		[timer invalidate];
		timer = [NSTimer timerWithTimeInterval:1.0 / 60 repeats:YES block:^(NSTimer *fired) {
			(void)fired;
			source->tick();
		}];
		[NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
	}];
	[center addObserverForName:NSMenuDidEndTrackingNotification object:nil queue:nil usingBlock:^(NSNotification *notification) {
		[timer invalidate];
		timer = nil;
		if (bar && notification.object == bar) system_window_sync_modifiers();
	}];
}

bool system_menu_show(const SystemMenuSource *new_source) {
	static NSMenu *original, *original_services, *original_windows, *original_help;
	if (!NSApp) return false;
	@autoreleasepool {
		if (new_source) {
			if (!bar) {
				original = NSApp.mainMenu;
				original_services = NSApp.servicesMenu;
				original_windows = NSApp.windowsMenu;
				original_help = NSApp.helpMenu;
			}
			source = new_source;
			follow_tracking();
			bar = [[OrielUIMenu alloc] initWithSource:NULL inBar:true];
			[bar reload];
			NSApp.mainMenu = bar;
		} else if (bar) {
			bar = nil;
			NSApp.mainMenu = original;
			NSApp.servicesMenu = original_services;
			// 系统每次都会在末尾重新添加分隔线和窗口，先去掉上一次的。
			for (NSMenuItem *last; (last = original_windows.itemArray.lastObject) && (last.isSeparatorItem || last.action == @selector(makeKeyAndOrderFront:));)
				[original_windows removeItem:last];
			NSApp.windowsMenu = original_windows;
			NSApp.helpMenu = original_help;
			original = original_services = original_windows = original_help = nil;
		}
	}
	return bar;
}

// MARK: ---弹出---
// 松开鼠标的事件已经被菜单取走，补发一次，否则 SDL 一直认为还按着，下一次按下时没有反应。
static void release_button(NSView *view, bool right) {
	CGEventRef pointer = CGEventCreate(NULL);
	// NSEvent 自己创建的事件，buttonNumber 总是 0，右键会被当成左键。
	CGEventRef released = CGEventCreateMouseEvent(NULL, right ? kCGEventRightMouseUp : kCGEventLeftMouseUp, pointer ? CGEventGetLocation(pointer) : CGPointZero,
		right ? kCGMouseButtonRight : kCGMouseButtonLeft);
	NSEvent *event = released ? [NSEvent eventWithCGEvent:released] : nil;
	if (event && right) [view rightMouseUp:event];
	else if (event) [view mouseUp:event];
	if (released) CFRelease(released);
	if (pointer) CFRelease(pointer);
}

static void release_buttons(NSView *view) {
	SDL_MouseButtonFlags held = SDL_GetMouseState(NULL, NULL);
	NSUInteger pressed = NSEvent.pressedMouseButtons;
	if (held & SDL_BUTTON_LMASK && !(pressed & 1)) release_button(view, false);
	if (held & SDL_BUTTON_RMASK && !(pressed & 2)) release_button(view, true);
}

// 按键同样被菜单取走，如按住 Control 点击，在菜单中才松开。
static void release_keys(void) {
	SDL_ResetKeyboard();
	system_window_sync_modifiers(); // 仍然按着的
}

// 直到菜单关闭才返回。
static void open_popup(NSMenu *menu, NSView *owner, NSWindow *window, SystemMenuPlacement placement) {
	if (menu != popup) return; // 已经取消
	NSView *view = window.contentView;
	NSPoint location = {placement.point.x, view.bounds.size.height - placement.point.y};
	OrielUIMenu *own = [menu isKindOfClass:OrielUIMenu.class] ? (OrielUIMenu *)menu : nil;
	[own reload];
	if (!menu.numberOfItems) {
		// 没有内容时不弹出
	} else if (placement.is_context) {
		NSEvent *event = [NSEvent mouseEventWithType:NSEventTypeRightMouseDown location:[view convertPoint:location toView:nil] modifierFlags:NSEvent.modifierFlags
			timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:window.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1];
		if (event) [NSMenu popUpContextMenu:menu withEvent:event forView:owner];
	} else {
		menu.minimumWidth = placement.minimum_width;
		[menu popUpMenuPositioningItem:placement.item ? [own findItem:placement.item] : nil atLocation:location inView:view];
	}
	release_buttons(view);
	release_keys();
	if (menu != popup) return;
	popup = nil;
	source->close();
}

bool system_menu_can_position_item(void) {
	return true;
}

bool system_menu_pop_up(const SystemMenuSource *new_source, SDL_Window *window, const void *menu, const SystemMenuPlacement *placement) {
	NSWindow *owner = (__bridge NSWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL);
	if (!owner) return false;
	@autoreleasepool {
		system_menu_cancel();
		source = new_source;
		cancelled = false;
		follow_tracking();
		NSView *view = owner.contentView;
		NSMenu *created = placement->text ? system_text_menu_create(placement->text, owner, new_source->choose_text, &view) : nil;
		if (!created) created = [[OrielUIMenu alloc] initWithSource:menu inBar:false];
		popup = created;
		created.appearance = [NSAppearance appearanceNamed:placement->dark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua];
		const SystemMenuPlacement copy = *placement;
		// 现在正在处理事件，回到 SDL_PumpEvents 中再打开。
		CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopDefaultMode, ^{
			@autoreleasepool {
				open_popup(created, view, owner, copy);
			}
		});
		CFRunLoopWakeUp(CFRunLoopGetMain());
	}
	return true;
}

void system_menu_cancel(void) {
	NSMenu *menu = popup;
	popup = nil;
	cancelled = true;
	[menu cancelTracking];
}

void system_application_perform(SystemApplicationAction action) {
	@autoreleasepool {
		switch (action) {
			case SYSTEM_APPLICATION_HIDE: [NSApp hide:nil]; break;
			case SYSTEM_APPLICATION_HIDE_OTHERS: [NSApp hideOtherApplications:nil]; break;
			case SYSTEM_APPLICATION_UNHIDE_ALL: [NSApp unhideAllApplications:nil]; break;
			case SYSTEM_APPLICATION_SHOW_ABOUT_PANEL: [NSApp orderFrontStandardAboutPanel:nil]; break;
			case SYSTEM_APPLICATION_ARRANGE_IN_FRONT: [NSApp arrangeInFront:nil]; break;
		}
	}
}

bool system_application_get_name(char *name, size_t size) {
	@autoreleasepool {
		NSDictionary *info = NSBundle.mainBundle.localizedInfoDictionary, *plain = NSBundle.mainBundle.infoDictionary;
		NSString *found = info[@"CFBundleDisplayName"] ?: plain[@"CFBundleDisplayName"] ?: info[@"CFBundleName"] ?: plain[@"CFBundleName"] ?: NSProcessInfo.processInfo.processName;
		return [found isKindOfClass:NSString.class] && [found getCString:name maxLength:size encoding:NSUTF8StringEncoding];
	}
}

// MARK: ---键盘---
static Uint64 menu_key_time; // 最近一次打开右键菜单的按键，SDL 的时间

// 系统认出快捷键之后调用。SDL 已经把这次按键放进队列，记下它的时间，轮到它时再处理。
static void context_menu_key_down(id self, SEL selector, NSEvent *event) {
	(void)self;
	(void)selector;
	(void)event;
	SDL_Event events[64];
	int count = SDL_PeepEvents(events, SDL_arraysize(events), SDL_PEEKEVENT, SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_DOWN);
	if (count > 0) menu_key_time = events[count - 1].key.timestamp;
}

void system_menu_attach_key(SDL_Window *window) {
	NSWindow *owner = (__bridge NSWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL);
	if (!owner) return;
	// 没有正在输入的文字时，第一响应者是窗口自己。只改变 SDL 的类，已经添加过时什么也不做。
	Class types[] = {[owner class], [owner.contentView class]}, plain[] = {NSWindow.class, NSView.class};
	SEL selector = NSSelectorFromString(@"contextMenuKeyDown:"); // macOS 15 开始才有
	for (int i = 0; i < 2; i++) {
		if (types[i] && types[i] != plain[i]) class_addMethod(types[i], selector, (IMP)context_menu_key_down, "v@:@");
	}
}

bool system_menu_is_key(const SDL_KeyboardEvent *key) {
	return key->type == SDL_EVENT_KEY_DOWN && menu_key_time && key->timestamp == menu_key_time;
}

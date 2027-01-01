#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include "SystemAccessibility.h"

static const SystemAccessibilitySource *source;
static bool active; // 读取过内容

@interface OrielUIAccessibilityElement : NSAccessibilityElement
@property(nonatomic) const void *node; // 销毁之后为 NULL
@end

static NSMapTable<id, OrielUIAccessibilityElement *> *elements; // 由 node 找到，相同的元素始终是同一个对象

static NSWindow *get_window(SDL_Window *window) {
	return window ? (__bridge NSWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL) : nil;
}

static OrielUIAccessibilityElement *get_element(const void *node) {
	if (!node) return nil;
	if (!elements) elements = [NSMapTable strongToStrongObjectsMapTable];
	NSValue *key = [NSValue valueWithPointer:node];
	OrielUIAccessibilityElement *element = [elements objectForKey:key];
	if (element) return element;
	element = [OrielUIAccessibilityElement new];
	element.node = node;
	[elements setObject:element forKey:key];
	return element;
}

static NSArray *get_children(SDL_Window *window, const void *node) {
	enum { INITIAL = 64 };
	const void *initial[INITIAL], **nodes = initial;
	active = true;
	int count = source->get_children(window, node, nodes, INITIAL);
	if (count > INITIAL) {
		nodes = SDL_malloc((size_t)count * sizeof *nodes);
		count = nodes ? SDL_min(source->get_children(window, node, nodes, count), count) : 0;
	}
	NSMutableArray *children = [NSMutableArray arrayWithCapacity:(NSUInteger)count];
	for (int i = 0; i < count; i++) [children addObject:get_element(nodes[i])];
	if (nodes != initial) SDL_free(nodes);
	return children;
}

// 窗口中的位置换算到屏幕，左下角为原点。
static NSRect to_screen(SDL_Window *handle, SDL_FRect rect) {
	NSWindow *window = get_window(handle);
	NSView *content = window.contentView;
	const NSRect local = NSMakeRect(rect.x, content.bounds.size.height - rect.y - rect.h, rect.w, rect.h);
	return [window convertRectToScreen:[content convertRect:local toView:nil]];
}

// MARK: ---角色---
typedef struct Kind { NSAccessibilityRole role; NSAccessibilitySubrole subrole; } Kind;

static Kind get_kind(AccessibilityRole role) {
	switch (role) {
		case ACCESSIBILITY_ROLE_BUTTON: return (Kind){NSAccessibilityButtonRole, nil};
		case ACCESSIBILITY_ROLE_CHECK_BOX: return (Kind){NSAccessibilityCheckBoxRole, nil};
		case ACCESSIBILITY_ROLE_RADIO_BUTTON: return (Kind){NSAccessibilityRadioButtonRole, nil};
		case ACCESSIBILITY_ROLE_SWITCH: return (Kind){NSAccessibilityCheckBoxRole, NSAccessibilitySwitchSubrole};
		case ACCESSIBILITY_ROLE_SLIDER: return (Kind){NSAccessibilitySliderRole, nil};
		case ACCESSIBILITY_ROLE_PROGRESS_INDICATOR: return (Kind){NSAccessibilityProgressIndicatorRole, nil};
		case ACCESSIBILITY_ROLE_BUSY_INDICATOR: return (Kind){NSAccessibilityBusyIndicatorRole, nil};
		case ACCESSIBILITY_ROLE_POP_UP_BUTTON: return (Kind){NSAccessibilityPopUpButtonRole, nil};
		case ACCESSIBILITY_ROLE_MENU_BUTTON: return (Kind){NSAccessibilityMenuButtonRole, nil};
		case ACCESSIBILITY_ROLE_RADIO_GROUP: return (Kind){NSAccessibilityRadioGroupRole, nil};
		case ACCESSIBILITY_ROLE_STEPPER: return (Kind){NSAccessibilityIncrementorRole, nil};
		case ACCESSIBILITY_ROLE_TEXT_FIELD:
		case ACCESSIBILITY_ROLE_DATE_FIELD: return (Kind){NSAccessibilityTextFieldRole, nil};
		case ACCESSIBILITY_ROLE_TEXT_AREA: return (Kind){NSAccessibilityTextAreaRole, nil};
		case ACCESSIBILITY_ROLE_SEARCH_FIELD: return (Kind){NSAccessibilityTextFieldRole, NSAccessibilitySearchFieldSubrole};
		case ACCESSIBILITY_ROLE_SECURE_TEXT_FIELD: return (Kind){NSAccessibilityTextFieldRole, NSAccessibilitySecureTextFieldSubrole};
		case ACCESSIBILITY_ROLE_COMBO_BOX: return (Kind){NSAccessibilityComboBoxRole, nil};
		case ACCESSIBILITY_ROLE_TAB_GROUP: return (Kind){NSAccessibilityTabGroupRole, nil};
		case ACCESSIBILITY_ROLE_TAB: return (Kind){NSAccessibilityRadioButtonRole, NSAccessibilityTabButtonSubrole};
		case ACCESSIBILITY_ROLE_DISCLOSURE_TRIANGLE: return (Kind){NSAccessibilityDisclosureTriangleRole, nil};
		case ACCESSIBILITY_ROLE_SPLIT_GROUP: return (Kind){NSAccessibilitySplitGroupRole, nil};
		case ACCESSIBILITY_ROLE_COLOR_WELL: return (Kind){NSAccessibilityColorWellRole, nil};
		case ACCESSIBILITY_ROLE_TABLE: return (Kind){NSAccessibilityTableRole, nil};
		case ACCESSIBILITY_ROLE_OUTLINE: return (Kind){NSAccessibilityOutlineRole, nil};
		case ACCESSIBILITY_ROLE_ROW: return (Kind){NSAccessibilityRowRole, NSAccessibilityTableRowSubrole};
		case ACCESSIBILITY_ROLE_STATIC_TEXT: return (Kind){NSAccessibilityStaticTextRole, nil};
		case ACCESSIBILITY_ROLE_IMAGE: return (Kind){NSAccessibilityImageRole, nil};
		case ACCESSIBILITY_ROLE_TOOLBAR: return (Kind){NSAccessibilityToolbarRole, nil};
		case ACCESSIBILITY_ROLE_MENU_ITEM: return (Kind){NSAccessibilityMenuItemRole, nil};
		default: return (Kind){NSAccessibilityGroupRole, nil};
	}
}

static NSString *create_string(const char *text) {
	NSString *string = text ? [NSString stringWithUTF8String:text] : nil;
	return string ? string : @"";
}

// MARK: ---文字---
static NSUInteger get_index(const char *text, size_t offset) {
	NSString *part = [[NSString alloc] initWithBytes:text length:SDL_min(offset, SDL_strlen(text)) encoding:NSUTF8StringEncoding];
	return part.length;
}

static size_t get_offset(NSString *string, NSUInteger index) {
	return [[string substringToIndex:SDL_min(index, string.length)] lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
}

// MARK: ---元素---
@implementation OrielUIAccessibilityElement
- (SystemAccessibilityNode)describe {
	SystemAccessibilityNode description = {0};
	active = true;
	if (_node) source->describe(_node, &description);
	return description;
}

- (BOOL)isAccessibilityElement { return _node != NULL; }
- (NSAccessibilityRole)accessibilityRole { return get_kind([self describe].role).role; }
- (NSAccessibilitySubrole)accessibilitySubrole { return get_kind([self describe].role).subrole; }
- (NSString *)accessibilityRoleDescription { return NSAccessibilityRoleDescription(self.accessibilityRole, self.accessibilitySubrole); }
- (BOOL)isAccessibilityEnabled { return [self describe].enabled; }
- (BOOL)isAccessibilitySelected { return [self describe].selected; }

- (NSString *)accessibilityLabel {
	const SystemAccessibilityNode node = [self describe];
	// 这几种的 label 是内容，在 accessibilityValue 中。
	const bool is_value = node.role == ACCESSIBILITY_ROLE_STATIC_TEXT || node.role == ACCESSIBILITY_ROLE_POP_UP_BUTTON || node.role == ACCESSIBILITY_ROLE_RADIO_GROUP || node.role == ACCESSIBILITY_ROLE_TAB_GROUP;
	return is_value || !node.label ? nil : create_string(node.label);
}

- (NSString *)accessibilityHelp {
	const SystemAccessibilityNode node = [self describe];
	return node.help && (!node.label || SDL_strcmp(node.help, node.label) != 0) ? create_string(node.help) : nil;
}

- (id)accessibilityValue {
	const SystemAccessibilityNode node = [self describe];
	switch (node.role) {
		case ACCESSIBILITY_ROLE_STATIC_TEXT:
		case ACCESSIBILITY_ROLE_POP_UP_BUTTON:
		case ACCESSIBILITY_ROLE_RADIO_GROUP: return create_string(node.label);
		case ACCESSIBILITY_ROLE_TEXT_FIELD:
		case ACCESSIBILITY_ROLE_TEXT_AREA:
		case ACCESSIBILITY_ROLE_SEARCH_FIELD:
		case ACCESSIBILITY_ROLE_SECURE_TEXT_FIELD:
		case ACCESSIBILITY_ROLE_COMBO_BOX:
		case ACCESSIBILITY_ROLE_DATE_FIELD: return create_string(node.text);
		case ACCESSIBILITY_ROLE_CHECK_BOX:
		case ACCESSIBILITY_ROLE_RADIO_BUTTON:
		case ACCESSIBILITY_ROLE_SWITCH:
		case ACCESSIBILITY_ROLE_TAB:
		case ACCESSIBILITY_ROLE_DISCLOSURE_TRIANGLE:
		case ACCESSIBILITY_ROLE_SLIDER:
		case ACCESSIBILITY_ROLE_STEPPER:
		case ACCESSIBILITY_ROLE_PROGRESS_INDICATOR: return @(node.value);
		case ACCESSIBILITY_ROLE_COLOR_WELL: {
			const Uint32 color = (Uint32)node.value;
			return [NSString stringWithFormat:@"rgb %.2f %.2f %.2f 1", (color >> 16 & 255) / 255.0, (color >> 8 & 255) / 255.0, (color & 255) / 255.0];
		}
		default: return nil;
	}
}

- (id)accessibilityMinValue { return @([self describe].min_value); }
- (id)accessibilityMaxValue { return @([self describe].max_value); }

- (void)setAccessibilityValue:(id)value {
	if (_node && [value isKindOfClass:NSString.class]) source->set_text(_node, [value UTF8String]);
}

- (NSRect)accessibilityFrame {
	return _node ? to_screen(source->get_window(_node), [self describe].frame) : NSZeroRect;
}

// MARK: 树
- (id)accessibilityWindow { return _node ? get_window(source->get_window(_node)) : nil; }
- (id)accessibilityTopLevelUIElement { return self.accessibilityWindow; }

- (id)accessibilityParent {
	const void *parent = _node ? source->get_parent(_node) : NULL;
	return parent ? get_element(parent) : self.accessibilityWindow;
}

- (NSArray *)accessibilityChildren { return _node ? get_children(source->get_window(_node), _node) : @[]; }

- (NSArray *)rowsSelected:(BOOL)selected {
	NSMutableArray *rows = [NSMutableArray new];
	for (OrielUIAccessibilityElement *child in self.accessibilityChildren) {
		const SystemAccessibilityNode node = [child describe];
		if (node.role == ACCESSIBILITY_ROLE_ROW && (!selected || node.selected)) [rows addObject:child];
	}
	return rows;
}

- (NSArray *)accessibilityRows { return [self rowsSelected:NO]; } // 只有正在显示的
- (NSArray *)accessibilityVisibleRows { return [self rowsSelected:NO]; }
- (NSArray *)accessibilitySelectedRows { return [self rowsSelected:YES]; }
- (NSInteger)accessibilityRowCount { return (NSInteger)[self describe].max_value; }
- (NSInteger)accessibilityIndex { return (NSInteger)[self describe].value; }

// MARK: 键盘和操作
- (BOOL)isAccessibilityFocused { return [self describe].focused; }
- (void)setAccessibilityFocused:(BOOL)focused { if (_node && focused) source->set_focused(_node); }

- (BOOL)perform:(SystemAccessibilityAction)action {
	if (!_node || ![self describe].enabled) return NO;
	source->perform(_node, action);
	return YES;
}

- (BOOL)accessibilityPerformPress { return [self perform:SYSTEM_ACCESSIBILITY_PRESS]; }
- (BOOL)accessibilityPerformIncrement { return [self perform:SYSTEM_ACCESSIBILITY_INCREMENT]; }
- (BOOL)accessibilityPerformDecrement { return [self perform:SYSTEM_ACCESSIBILITY_DECREMENT]; }
- (BOOL)accessibilityPerformShowMenu { return [self perform:SYSTEM_ACCESSIBILITY_SHOW_MENU]; }

// 只列出这种控件有的属性和操作。
- (BOOL)isAccessibilitySelectorAllowed:(SEL)selector {
	const SystemAccessibilityNode node = [self describe];
	const AccessibilityRole role = node.role;
	const bool adjusts = role == ACCESSIBILITY_ROLE_SLIDER || role == ACCESSIBILITY_ROLE_STEPPER, has_rows = role == ACCESSIBILITY_ROLE_TABLE || role == ACCESSIBILITY_ROLE_OUTLINE;
	const bool is_plain = role == ACCESSIBILITY_ROLE_STATIC_TEXT || role == ACCESSIBILITY_ROLE_IMAGE || role == ACCESSIBILITY_ROLE_GROUP || role == ACCESSIBILITY_ROLE_TOOLBAR || role == ACCESSIBILITY_ROLE_RADIO_GROUP || role == ACCESSIBILITY_ROLE_TAB_GROUP || role == ACCESSIBILITY_ROLE_CALENDAR || role == ACCESSIBILITY_ROLE_SPLIT_GROUP || has_rows;
	if (selector == @selector(accessibilityPerformIncrement) || selector == @selector(accessibilityPerformDecrement)) return adjusts;
	if (selector == @selector(accessibilityMinValue) || selector == @selector(accessibilityMaxValue)) return adjusts || role == ACCESSIBILITY_ROLE_PROGRESS_INDICATOR;
	if (selector == @selector(accessibilityPerformPress)) return !is_plain && !adjusts && !node.has_text && role != ACCESSIBILITY_ROLE_PROGRESS_INDICATOR;
	if (selector == @selector(accessibilityRows) || selector == @selector(accessibilityVisibleRows) || selector == @selector(accessibilitySelectedRows) || selector == @selector(accessibilityRowCount)) return has_rows;
	if (selector == @selector(accessibilityIndex)) return role == ACCESSIBILITY_ROLE_ROW;
	if (selector == @selector(isAccessibilitySelected)) return role == ACCESSIBILITY_ROLE_ROW || role == ACCESSIBILITY_ROLE_BUTTON;
	if (selector == @selector(setAccessibilityValue:)) return node.has_text && node.enabled && !node.read_only;
	if (selector == @selector(setAccessibilityFocused:)) return node.focusable;
	const SEL text_selectors[] = {
		@selector(accessibilityNumberOfCharacters), @selector(accessibilitySelectedText), @selector(accessibilitySelectedTextRange), @selector(setAccessibilitySelectedTextRange:), @selector(accessibilityVisibleCharacterRange),
		@selector(accessibilityStringForRange:), @selector(accessibilityFrameForRange:), @selector(accessibilityInsertionPointLineNumber), @selector(accessibilityLineForIndex:), @selector(accessibilityRangeForLine:),
		@selector(accessibilityAttributedStringForRange:)
	};
	for (size_t i = 0; i < SDL_arraysize(text_selectors); i++) if (selector == text_selectors[i]) return node.has_text;
	return [super isAccessibilitySelectorAllowed:selector];
}

// MARK: 文字
- (NSString *)string { return create_string([self describe].text); }
- (NSInteger)accessibilityNumberOfCharacters { return (NSInteger)[self string].length; }
- (NSRange)accessibilityVisibleCharacterRange { return NSMakeRange(0, [self string].length); }

- (NSRange)accessibilitySelectedTextRange {
	const SystemAccessibilityNode node = [self describe];
	if (!node.has_text) return NSMakeRange(0, 0);
	const NSUInteger start = get_index(node.text, node.selection_start);
	return NSMakeRange(start, get_index(node.text, node.selection_end) - start);
}

- (void)setAccessibilitySelectedTextRange:(NSRange)range {
	NSString *string = [self string];
	if (_node) source->set_selection(_node, get_offset(string, range.location), get_offset(string, NSMaxRange(range)));
}

- (NSString *)accessibilitySelectedText { return [self accessibilityStringForRange:self.accessibilitySelectedTextRange]; }

- (NSString *)accessibilityStringForRange:(NSRange)range {
	NSString *string = [self string];
	return NSMaxRange(range) <= string.length ? [string substringWithRange:range] : nil;
}

- (NSAttributedString *)accessibilityAttributedStringForRange:(NSRange)range {
	NSString *string = [self accessibilityStringForRange:range];
	return string ? [[NSAttributedString alloc] initWithString:string] : nil;
}

- (NSRect)accessibilityFrameForRange:(NSRange)range {
	NSString *string = [self string];
	if (!_node) return NSZeroRect;
	return to_screen(source->get_window(_node), source->get_range_rect(_node, get_offset(string, range.location), get_offset(string, NSMaxRange(range))));
}

// 按换行符分行，自动换行的算作同一行。
- (NSInteger)accessibilityLineForIndex:(NSInteger)index {
	NSString *string = [self string];
	const NSUInteger end = SDL_min((NSUInteger)index, string.length);
	NSInteger line = 0;
	for (NSUInteger i = 0; i < end; i++) line += [string characterAtIndex:i] == '\n';
	return line;
}

- (NSInteger)accessibilityInsertionPointLineNumber { return [self accessibilityLineForIndex:(NSInteger)self.accessibilitySelectedTextRange.location]; }

- (NSRange)accessibilityRangeForLine:(NSInteger)line {
	NSString *string = [self string];
	NSUInteger start = 0;
	for (; line > 0 && start < string.length; line--) start = NSMaxRange([string lineRangeForRange:NSMakeRange(start, 0)]);
	return start <= string.length ? [string lineRangeForRange:NSMakeRange(start, 0)] : NSMakeRange(NSNotFound, 0);
}
@end

// MARK: ---窗口---
// SDL 的内容视图和窗口，改为提供我们的元素。
static NSArray *view_children(NSView *self, SEL selector) {
	(void)selector;
	SDL_Window *window = (__bridge SDL_Window *)objc_getAssociatedObject(self, &active);
	return window ? get_children(window, NULL) : @[];
}

static BOOL is_element(NSView *self, SEL selector) {
	(void)self;
	(void)selector;
	return NO; // 里面的元素直接属于窗口
}

static id view_hit_test_element(NSView *self, SEL selector, NSPoint point) {
	(void)selector;
	SDL_Window *window = (__bridge SDL_Window *)objc_getAssociatedObject(self, &active);
	const NSPoint local = [self convertPoint:[self.window convertPointFromScreen:point] fromView:nil];
	active = true;
	const void *node = window ? source->hit_test(window, (SDL_FPoint){(float)local.x, (float)(self.bounds.size.height - local.y)}) : NULL;
	return node ? get_element(node) : self.window;
}

static id (*original_focused)(NSWindow *self, SEL selector);

static id window_focused(NSWindow *self, SEL selector) {
	SDL_Window *window = (__bridge SDL_Window *)objc_getAssociatedObject(self.contentView, &active);
	active = true;
	const void *node = window ? source->get_focused(window) : NULL;
	return node ? get_element(node) : window ? self : original_focused(self, selector);
}

static void replace(Class type, SEL selector, IMP method) {
	class_replaceMethod(type, selector, method, method_getTypeEncoding(class_getInstanceMethod(type, selector)));
}

void system_accessibility_attach(SDL_Window *handle, const SystemAccessibilitySource *provider) {
	@autoreleasepool {
		NSWindow *window = get_window(handle);
		NSView *content = window.contentView;
		if (!content) return;
		source = provider;
		objc_setAssociatedObject(content, &active, (__bridge id)handle, OBJC_ASSOCIATION_ASSIGN);
		if (original_focused) return;
		const Class view_type = content.class, window_type = window.class;
		if (view_type == NSView.class || window_type == NSWindow.class) return; // 不是 SDL 的，不改变所有的视图
		original_focused = (id (*)(NSWindow *, SEL))[window methodForSelector:@selector(accessibilityFocusedUIElement)];
		replace(view_type, @selector(accessibilityChildren), (IMP)view_children);
		replace(view_type, @selector(isAccessibilityElement), (IMP)is_element);
		replace(view_type, @selector(accessibilityHitTest:), (IMP)view_hit_test_element);
		replace(window_type, @selector(accessibilityFocusedUIElement), (IMP)window_focused);
	}
}

bool system_accessibility_is_active(void) {
	return active;
}

void system_accessibility_notify(SDL_Window *handle, const void *node, SystemAccessibilityChange change) {
	@autoreleasepool {
		id element = node ? get_element(node) : get_window(handle);
		if (!element) return;
		switch (change) {
			case SYSTEM_ACCESSIBILITY_FOCUS: NSAccessibilityPostNotification(element, NSAccessibilityFocusedUIElementChangedNotification); break;
			case SYSTEM_ACCESSIBILITY_VALUE: NSAccessibilityPostNotification(element, NSAccessibilityValueChangedNotification); break;
			case SYSTEM_ACCESSIBILITY_SELECTION: NSAccessibilityPostNotification(element, NSAccessibilitySelectedTextChangedNotification); break;
			case SYSTEM_ACCESSIBILITY_LAYOUT: NSAccessibilityPostNotification(element, NSAccessibilityLayoutChangedNotification); break;
		}
	}
}

void system_accessibility_forget(const void *node) {
	if (!elements.count) return;
	@autoreleasepool {
		NSValue *key = [NSValue valueWithPointer:node];
		OrielUIAccessibilityElement *element = [elements objectForKey:key];
		if (!element) return;
		element.node = NULL;
		[elements removeObjectForKey:key];
		NSAccessibilityPostNotification(element, NSAccessibilityUIElementDestroyedNotification);
	}
}

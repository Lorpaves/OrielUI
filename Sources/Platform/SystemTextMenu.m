#import "SystemTextMenuInternal.h"

#define BLANK_WIDTH 100.0 // 右边留出的空白，点在这里时不会选中词

// 完全透明的输入框，位置和内容与正在使用的相同，系统根据它准备菜单，弹出的内容也指着它。不响应点击，也不接收键盘。
// 修改先记下来，回到主循环之后再由真正的输入框执行。
@interface CViewMenuText : NSTextView
@property(nonatomic) NSInteger document;
@property(nonatomic) void (*choose)(SystemTextAction action);
@property(nonatomic, strong) NSMutableArray<NSDictionary *> *edits;
@end

// 剪切、拷贝等由真正的输入框执行。
@interface CViewMenuTarget : NSObject <NSMenuItemValidation>
@property(nonatomic) void (*choose)(SystemTextAction action);
@property(nonatomic) Uint32 actions;
@property(nonatomic) bool checksSpelling;
@end

static CViewMenuText *shown; // 弹出的内容、朗读和服务在菜单关闭之后还需要它，保留到下一次
static CViewMenuTarget *target;

static size_t get_bytes(NSString *string, NSRange range) {
	return [[string substringWithRange:range] lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
}

static SystemTextRange get_range(NSString *string, NSRange range) {
	return (SystemTextRange){get_bytes(string, NSMakeRange(0, range.location)), get_bytes(string, range)};
}

@implementation CViewMenuText
- (NSView *)hitTest:(NSPoint)point {
	(void)point;
	return nil;
}

- (BOOL)acceptsFirstResponder {
	return NO;
}

- (BOOL)isAccessibilityElement {
	return NO;
}

- (NSInteger)spellCheckerDocumentTag {
	return self.document;
}

- (BOOL)shouldChangeTextInRanges:(NSArray<NSValue *> *)ranges replacementStrings:(NSArray<NSString *> *)strings {
	if (![super shouldChangeTextInRanges:ranges replacementStrings:strings]) return NO;
	for (NSUInteger i = ranges.count; i-- > 0 && strings.count == ranges.count;) { // 从后往前，前面的位置不变
		const SystemTextRange range = get_range(self.string, ranges[i].rangeValue);
		[self.edits addObject:@{@"start": @(range.start), @"length": @(range.length), @"text": strings[i]}];
	}
	return YES;
}

- (void)didChangeText {
	[super didChangeText];
	if (self.edits.count && self.choose) self.choose(SYSTEM_TEXT_ACTION_EDIT);
}
@end

@implementation CViewMenuTarget
static SystemTextAction find_action(SEL selector) {
	NSString *name = NSStringFromSelector(selector);
	if (selector == @selector(cut:)) return SYSTEM_TEXT_ACTION_CUT;
	if (selector == @selector(copy:)) return SYSTEM_TEXT_ACTION_COPY;
	if (selector == @selector(paste:)) return SYSTEM_TEXT_ACTION_PASTE;
	if (selector == @selector(pasteAsPlainText:)) return SYSTEM_TEXT_ACTION_PASTE_AND_MATCH_STYLE;
	if (selector == @selector(delete:)) return SYSTEM_TEXT_ACTION_DELETE;
	if (selector == @selector(selectAll:)) return SYSTEM_TEXT_ACTION_SELECT_ALL;
	if (selector == @selector(toggleContinuousSpellChecking:)) return SYSTEM_TEXT_ACTION_TOGGLE_SPELLING;
	if ([name containsString:@"ignoreSpelling"]) return SYSTEM_TEXT_ACTION_IGNORE_SPELLING;
	if ([name containsString:@"learnSpelling"]) return SYSTEM_TEXT_ACTION_LEARN_SPELLING;
	return SYSTEM_TEXT_ACTION_EDIT; // 不是以上几项
}

- (void)performItem:(NSMenuItem *)item {
	self.choose((SystemTextAction)item.tag);
}

- (BOOL)validateMenuItem:(NSMenuItem *)item {
	if (item.tag == SYSTEM_TEXT_ACTION_TOGGLE_SPELLING) item.state = self.checksSpelling ? NSControlStateValueOn : NSControlStateValueOff;
	return self.actions >> item.tag & 1;
}
@end

// MARK: ---菜单---
static bool contains(NSMenu *menu, SEL action) {
	for (NSMenuItem *item in menu.itemArray) if (item.action == action || contains(item.submenu, action)) return true;
	return false;
}

// 指定由谁执行。没有指定时系统会从第一响应者开始找，找不到看不见的输入框。
static void set_targets(NSMenu *menu, NSTextView *view) {
	for (NSMenuItem *item in menu.itemArray) {
		if (item.submenu) {
			set_targets(item.submenu, view);
			continue;
		}
		if (item.target || !item.action) continue;
		const SystemTextAction action = find_action(item.action);
		item.target = action == SYSTEM_TEXT_ACTION_EDIT ? view : target;
		if (action == SYSTEM_TEXT_ACTION_EDIT) continue;
		item.action = @selector(performItem:);
		item.tag = action;
	}
}

// 去掉现在没有作用的：字体需要系统的字体面板，“替换”要在输入时生效，拼写只有一边输入一边检查。
static void remove_unsupported(NSMenu *menu, const SystemTextMenu *info) {
	for (NSMenuItem *item in menu.itemArray.copy) {
		NSMenu *submenu = item.submenu;
		if (!submenu) continue;
		const bool spelling = contains(submenu, @selector(toggleContinuousSpellChecking:));
		if (spelling) {
			for (NSMenuItem *child in submenu.itemArray.copy) if (child.action != @selector(toggleContinuousSpellChecking:)) [submenu removeItem:child];
		}
		if ((spelling && !info->can_check_spelling) || contains(submenu, @selector(toggleAutomaticQuoteSubstitution:)) || contains(submenu, @selector(changeLayoutOrientation:)) ||
			contains(submenu, @selector(orderFrontFontPanel:))) [menu removeItem:item];
	}
	bool line = true; // 开头、末尾和连着的分隔线
	for (NSMenuItem *item in menu.itemArray.copy) {
		if (item.separatorItem && line) [menu removeItem:item];
		else if (!item.hidden) line = item.separatorItem;
	}
	if (menu.itemArray.lastObject.separatorItem) [menu removeItem:menu.itemArray.lastObject];
}

static NSMenu *get_menu(NSTextView *view, NSPoint point) {
	NSEvent *event = [NSEvent mouseEventWithType:NSEventTypeRightMouseDown location:[view convertPoint:point toView:nil] modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
		windowNumber:view.window.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1];
	return [view menuForEvent:event];
}

// 密码框的菜单，只放入同样多的占位字符。
static NSMenu *create_secure(NSView *content, const SystemTextMenu *info, NSView **view) {
	static NSTextView *editor;
	[editor removeFromSuperview];
	editor = [[NSSecureTextFieldCell new] fieldEditorForView:content];
	if (!editor) return nil;
	editor.frame = NSMakeRect(info->rect.x, content.bounds.size.height - info->rect.y - info->rect.h, MAX(info->rect.w, 20), info->rect.h);
	editor.alphaValue = 0;
	editor.string = @"*";
	[editor setSelectedRange:NSMakeRange(0, 1)];
	[content addSubview:editor];
	NSMenu *menu = get_menu(editor, NSMakePoint(2, editor.bounds.size.height / 2));
	[editor removeFromSuperview]; // 里面没有别的需要它的功能
	*view = content;
	return menu;
}

NSMenu *system_text_menu_create(const SystemTextMenu *info, NSWindow *window, void (*choose)(SystemTextAction action), NSView **view) {
	NSView *content = window.contentView;
	NSMenu *menu;
	[shown removeFromSuperview];
	shown = nil;
	target = [CViewMenuTarget new];
	target.choose = choose;
	target.actions = info->actions;
	target.checksSpelling = info->checks_spelling;
	if (!info->text) {
		menu = create_secure(content, info, view);
	} else {
		NSString *string = [NSString stringWithUTF8String:info->text];
		if (!string || !info->selection_count) return nil;
		const CGFloat width = MAX(info->width, 50);
		CViewMenuText *text = [[CViewMenuText alloc] initWithFrame:NSMakeRect(0, 0, width + BLANK_WIDTH, info->rect.h)];
		text.verticallyResizable = text.horizontallyResizable = NO;
		text.textContainer.widthTracksTextView = NO;
		text.textContainer.size = NSMakeSize(width, CGFLOAT_MAX);
		text.textContainer.lineFragmentPadding = 0;
		text.textContainerInset = NSZeroSize;
		text.richText = text.drawsBackground = text.allowsUndo = NO;
		text.editable = info->editable;
		text.alphaValue = 0;
		text.string = string;
		text.font = [NSFont systemFontOfSize:info->font_size];
		text.textColor = NSColor.labelColor; // 查询时会把这些文字画在上面
		text.document = info->spelling_document;
		text.edits = [NSMutableArray new];
		text.choose = choose;
		NSMutableArray<NSValue *> *ranges = [NSMutableArray new];
		size_t bytes = 0;
		NSUInteger at = 0; // 前面的已经换算过
		for (int i = 0; i < info->selection_count; i++) {
			NSUInteger places[2];
			for (int k = 0; k < 2; k++) {
				const size_t end = info->selections[i].start + (k ? info->selections[i].length : 0);
				at += [[NSString alloc] initWithBytes:info->text + bytes length:end - bytes encoding:NSUTF8StringEncoding].length;
				bytes = end;
				places[k] = at;
			}
			[ranges addObject:[NSValue valueWithRange:NSMakeRange(places[0], places[1] - places[0])]];
		}
		text.selectedRanges = ranges;
		[content addSubview:text];
		const NSRange first = ranges.firstObject.rangeValue;
		NSRect rect = [text convertRect:[window convertRectFromScreen:[text firstRectForCharacterRange:first actualRange:NULL]] fromView:nil];
		// 让选中的文字对准屏幕上的位置。NSTextView 的 y 轴向下。
		[text setFrameOrigin:NSMakePoint(info->rect.x - rect.origin.x, content.bounds.size.height - info->rect.y - info->rect.h)];
		[text setFrameSize:NSMakeSize(width + BLANK_WIDTH, NSMaxY(rect) + 1)];
		[text setFrameOrigin:NSMakePoint(text.frame.origin.x, content.bounds.size.height - info->rect.y - info->rect.h - 1)];
		if (info->misspelled) [text setSpellingState:NSSpellingStateSpellingFlag range:first];
		menu = get_menu(text, first.length ? NSMakePoint(NSMinX(rect) + MIN(2, rect.size.width / 2), NSMidY(rect)) : NSMakePoint(width + BLANK_WIDTH / 2, NSMidY(rect)));
		shown = text;
		*view = text;
	}
	remove_unsupported(menu, info);
	set_targets(menu, shown);
	return menu.numberOfItems ? menu : nil;
}

bool system_text_menu_is_available(void) {
	return true;
}

// MARK: ---修改---
SystemTextChanges system_text_menu_take_changes(void) {
	SystemTextChanges changes = {0};
	@autoreleasepool {
		NSArray<NSDictionary *> *edits = shown.edits;
		NSArray<NSValue *> *ranges = shown.selectedRanges;
		if (!edits.count) return changes;
		changes.edits = SDL_calloc(edits.count, sizeof *changes.edits);
		changes.selections = SDL_calloc(ranges.count, sizeof *changes.selections);
		for (NSDictionary *edit in edits) {
			char *text = changes.edits ? SDL_strdup([edit[@"text"] UTF8String]) : NULL;
			if (!text) break;
			changes.edits[changes.edit_count++] = (SystemTextEdit){{[edit[@"start"] unsignedLongValue], [edit[@"length"] unsignedLongValue]}, text};
		}
		for (NSValue *range in ranges) if (changes.selections) changes.selections[changes.selection_count++] = get_range(shown.string, range.rangeValue);
		shown.edits = [NSMutableArray new];
	}
	return changes;
}

void system_text_changes_destroy(SystemTextChanges *changes) {
	for (int i = 0; i < changes->edit_count; i++) SDL_free(changes->edits[i].text);
	SDL_free(changes->edits);
	SDL_free(changes->selections);
	*changes = (SystemTextChanges){0};
}

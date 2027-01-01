#import "SystemTextMenuInternal.h"

#define BLANK_WIDTH 100.0 // 右边留出的空白，点在这里时不会选中词

// 完全透明的输入框，位置和内容与正在使用的相同，系统根据它准备菜单，弹出的内容也指着它。不响应点击，也不接收键盘。
// 修改先记下来，回到主循环之后再由真正的输入框执行。
@interface OrielUIMenuText : NSTextView
@property(nonatomic) NSInteger document;
@property(nonatomic) void (*choose)(SystemTextAction action);
@property(nonatomic, strong) NSMutableArray<NSDictionary *> *edits;
@end

// 剪切、拷贝等由真正的输入框执行。
@interface OrielUIMenuTarget : NSObject <NSMenuItemValidation>
@property(nonatomic) void (*choose)(SystemTextAction action);
@property(nonatomic) Uint32 actions, checked;
@end

static OrielUIMenuText *shown; // 弹出的内容、朗读和服务在菜单关闭之后还需要它，保留到下一次
static OrielUIMenuTarget *target;

static size_t get_bytes(NSString *string, NSRange range) {
	return [[string substringWithRange:range] lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
}

static SystemTextRange get_range(NSString *string, NSRange range) {
	return (SystemTextRange){get_bytes(string, NSMakeRange(0, range.location)), get_bytes(string, range)};
}

@implementation OrielUIMenuText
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

@implementation OrielUIMenuTarget
static SystemTextAction find_highlight(id scheme) {
	static NSString *const names[] = {@"Default", @"Purple", @"Pink", @"Orange", @"Mint", @"Blue"};
	for (int i = 0; i < 6 && [scheme isKindOfClass:NSString.class]; i++) if ([scheme hasSuffix:names[i]]) return SYSTEM_TEXT_ACTION_HIGHLIGHT_ACCENT + i;
	return SYSTEM_TEXT_ACTION_EDIT;
}

// 由真正的输入框执行的，其他的返回 SYSTEM_TEXT_ACTION_EDIT。
static SystemTextAction find_action(NSMenuItem *item) {
	static const struct { const char *selector; SystemTextAction action; } pairs[] = {
		{"cut:", SYSTEM_TEXT_ACTION_CUT}, {"copy:", SYSTEM_TEXT_ACTION_COPY}, {"paste:", SYSTEM_TEXT_ACTION_PASTE}, {"pasteAsPlainText:", SYSTEM_TEXT_ACTION_PASTE_AND_MATCH_STYLE},
		{"delete:", SYSTEM_TEXT_ACTION_DELETE}, {"selectAll:", SYSTEM_TEXT_ACTION_SELECT_ALL}, {"checkSpelling:", SYSTEM_TEXT_ACTION_CHECK_SPELLING},
		{"toggleContinuousSpellChecking:", SYSTEM_TEXT_ACTION_TOGGLE_SPELLING}, {"toggleGrammarChecking:", SYSTEM_TEXT_ACTION_TOGGLE_GRAMMAR},
		{"toggleAutomaticSpellingCorrection:", SYSTEM_TEXT_ACTION_TOGGLE_CORRECTIONS}, {"toggleAutomaticQuoteSubstitution:", SYSTEM_TEXT_ACTION_TOGGLE_QUOTES},
		{"toggleAutomaticDashSubstitution:", SYSTEM_TEXT_ACTION_TOGGLE_DASHES}, {"toggleAutomaticLinkDetection:", SYSTEM_TEXT_ACTION_TOGGLE_LINKS},
		{"toggleAutomaticTextReplacement:", SYSTEM_TEXT_ACTION_TOGGLE_REPLACEMENTS}, {"underline:", SYSTEM_TEXT_ACTION_UNDERLINE}, {"orderFrontColorPanel:", SYSTEM_TEXT_ACTION_SHOW_COLORS}
	};
	const char *name = item.action ? sel_getName(item.action) : "";
	for (size_t i = 0; i < SDL_arraysize(pairs); i++) if (SDL_strcmp(name, pairs[i].selector) == 0) return pairs[i].action;
	if (SDL_strstr(name, "ignoreSpelling")) return SYSTEM_TEXT_ACTION_IGNORE_SPELLING;
	if (SDL_strstr(name, "learnSpelling")) return SYSTEM_TEXT_ACTION_LEARN_SPELLING;
	if (SDL_strcmp(name, "addFontTrait:") == 0 || SDL_strcmp(name, "removeFontTrait:") == 0) return item.tag & (NSItalicFontMask | NSUnitalicFontMask) ? SYSTEM_TEXT_ACTION_ITALIC : SYSTEM_TEXT_ACTION_BOLD;
	if (SDL_strcmp(name, "highlight:") == 0 && !item.submenu) return find_highlight(item.representedObject);
	return SYSTEM_TEXT_ACTION_EDIT;
}

- (void)performItem:(NSMenuItem *)item {
	self.choose((SystemTextAction)item.tag);
}

- (BOOL)validateMenuItem:(NSMenuItem *)item {
	item.state = self.checked >> item.tag & 1 ? NSControlStateValueOn : NSControlStateValueOff;
	return self.actions >> item.tag & 1;
}
@end

// MARK: ---菜单---
static bool contains(NSMenu *menu, SEL action) {
	for (NSMenuItem *item in menu.itemArray) if (item.action == action || contains(item.submenu, action)) return true;
	return false;
}

// 系统已经把“高亮标记”和里面的几项设为不能使用，之后改不回来，换成标题和图标相同的新菜单项。
static void replace_highlight(NSMenuItem *old) {
	NSMenu *submenu = [[NSMenu alloc] initWithTitle:old.title];
	for (NSMenuItem *item in old.submenu.itemArray) {
		const SystemTextAction action = find_action(item);
		if (item.separatorItem) [submenu addItem:[NSMenuItem separatorItem]];
		if (action == SYSTEM_TEXT_ACTION_EDIT) continue;
		NSMenuItem *added = [submenu addItemWithTitle:item.title action:@selector(performItem:) keyEquivalent:@""];
		added.image = item.image;
		added.target = target;
		added.tag = action;
	}
	NSMenuItem *created = [[NSMenuItem alloc] initWithTitle:old.title action:NULL keyEquivalent:@""];
	created.image = old.image;
	created.submenu = submenu;
	NSMenu *menu = old.menu;
	const NSInteger index = [menu indexOfItem:old];
	[menu removeItem:old];
	[menu insertItem:created atIndex:index];
}

// 指定由谁执行。没有指定时系统会从第一响应者开始找，找不到看不见的输入框。
static void set_targets(NSMenu *menu, NSTextView *view) {
	for (NSMenuItem *item in menu.itemArray.copy) {
		if (item.submenu) {
			if (SDL_strcmp(item.action ? sel_getName(item.action) : "", "highlight:") == 0) replace_highlight(item);
			else set_targets(item.submenu, view);
			continue;
		}
		const SystemTextAction action = find_action(item);
		if (action == SYSTEM_TEXT_ACTION_EDIT) {
			if (!item.target && item.action) item.target = view;
			continue;
		}
		item.target = target;
		item.action = @selector(performItem:);
		item.tag = action;
	}
}

static void remove_separators(NSMenu *menu) {
	bool line = true; // 开头、末尾和连着的
	for (NSMenuItem *item in menu.itemArray.copy) {
		if (item.separatorItem && line) [menu removeItem:item];
		else if (!item.hidden) line = item.separatorItem;
	}
	if (menu.itemArray.lastObject.separatorItem) [menu removeItem:menu.itemArray.lastObject];
}

// 字体、拼写和替换中只留下能用的，如系统的字体面板和“显示替换”要操作第一响应者，没有作用。“替换引号”等修改选中的文字，由系统执行。
static void keep_supported(NSMenu *menu, const SystemTextMenu *info) {
	for (NSMenuItem *item in menu.itemArray.copy) {
		if (item.separatorItem) continue;
		if (item.submenu) {
			keep_supported(item.submenu, info);
			if (!item.submenu.numberOfItems) [menu removeItem:item];
			continue;
		}
		const SystemTextAction action = find_action(item);
		const bool replaces = info->editable && (item.action == @selector(replaceQuotesInSelection:) || item.action == @selector(replaceDashesInSelection:) || item.action == @selector(replaceTextInSelection:));
		if (!(action == SYSTEM_TEXT_ACTION_EDIT ? replaces : info->supported >> action & 1)) [menu removeItem:item];
	}
	remove_separators(menu);
}

// 有的子菜单在打开之前由系统重新生成，先生成好，之后不再改变，否则会盖掉这里的修改。
static void settle(NSMenu *menu) {
	[menu update];
	menu.delegate = nil;
	for (NSMenuItem *item in menu.itemArray) if (item.submenu) settle(item.submenu);
}

static void remove_unsupported(NSMenu *menu, const SystemTextMenu *info) {
	for (NSMenuItem *item in menu.itemArray.copy) {
		NSMenu *submenu = item.submenu;
		if (!submenu || !(contains(submenu, @selector(toggleContinuousSpellChecking:)) || contains(submenu, @selector(toggleAutomaticQuoteSubstitution:)) ||
			contains(submenu, @selector(changeLayoutOrientation:)) || contains(submenu, @selector(orderFrontFontPanel:)))) continue;
		settle(submenu);
		keep_supported(submenu, info);
		if (!submenu.numberOfItems) [menu removeItem:item];
	}
	remove_separators(menu);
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
	target = [OrielUIMenuTarget new];
	target.choose = choose;
	target.actions = info->actions;
	target.checked = info->checked;
	if (!info->text) {
		menu = create_secure(content, info, view);
	} else {
		NSString *string = [NSString stringWithUTF8String:info->text];
		if (!string || !info->selection_count) return nil;
		const CGFloat width = MAX(info->width, 50);
		OrielUIMenuText *text = [[OrielUIMenuText alloc] initWithFrame:NSMakeRect(0, 0, width + BLANK_WIDTH, info->rect.h)];
		text.verticallyResizable = text.horizontallyResizable = NO;
		text.textContainer.widthTracksTextView = NO;
		text.textContainer.size = NSMakeSize(width, CGFLOAT_MAX);
		text.textContainer.lineFragmentPadding = 0;
		text.textContainerInset = NSZeroSize;
		text.richText = info->rich;
		text.drawsBackground = text.allowsUndo = NO;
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

#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include "SystemFilePanel.h"

#define FRAME_INTERVAL (1.0 / 60)

static NSMutableDictionary<NSValue *, NSSavePanel *> *panels; // 正在显示的，由 context 找到

static NSWindow *get_window(SDL_Window *window) {
	return window ? (__bridge NSWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL) : nil;
}

// 有一种为全部时返回空的数组，表示不限制。
static NSArray<UTType *> *get_types(const SystemFilePanel *panel) {
	NSMutableArray<UTType *> *types = [NSMutableArray new];
	for (int i = 0; i < panel->type_count; i++) {
		for (NSString *extension in [@(panel->types[i].extensions) componentsSeparatedByString:@";"]) {
			if ([extension isEqualToString:@"*"]) return @[];
			UTType *type = [UTType typeWithFilenameExtension:extension];
			if (type && ![types containsObject:type]) [types addObject:type];
		}
	}
	return types;
}

static NSSavePanel *create_panel(const SystemFilePanel *info) {
	NSSavePanel *panel = info->saves ? [NSSavePanel savePanel] : [NSOpenPanel openPanel];
	if (info->title) panel.title = @(info->title);
	if (info->prompt) panel.prompt = @(info->prompt);
	if (info->message) panel.message = @(info->message);
	if (info->directory) panel.directoryURL = [NSURL fileURLWithPath:@(info->directory) isDirectory:YES];
	if (info->saves && info->file_name) panel.nameFieldStringValue = @(info->file_name);
	panel.showsHiddenFiles = info->shows_hidden_files;
	panel.canCreateDirectories = info->creates_directories;
	NSArray<UTType *> *types = get_types(info);
	if (types.count) panel.allowedContentTypes = types;
	if (info->saves) {
		if (@available(macOS 15, *)) panel.showsContentTypes = types.count > 1; // 可以选择保存为哪一种
		return panel;
	}
	NSOpenPanel *open = (NSOpenPanel *)panel;
	open.canChooseFiles = info->chooses_files;
	open.canChooseDirectories = info->chooses_directories;
	open.allowsMultipleSelection = info->allows_multiple;
	return panel;
}

static void finish(NSSavePanel *panel, NSModalResponse response, const SystemFilePanel *info) {
	NSArray<NSURL *> *urls = response != NSModalResponseOK ? @[] : info->saves ? @[panel.URL] : ((NSOpenPanel *)panel).URLs;
	const char **paths = SDL_calloc(urls.count + 1, sizeof *paths);
	int count = 0;
	for (NSURL *url in urls) if (paths) paths[count++] = url.fileSystemRepresentation;
	info->completion(info->context, paths, paths ? count : -1);
	SDL_free(paths);
}

void system_file_panel_show(SDL_Window *parent, const SystemFilePanel *info) {
	const char *driver = SDL_GetCurrentVideoDriver();
	if (!driver || SDL_strcmp(driver, "cocoa") != 0) {
		SDL_SetError("No file dialogs");
		info->completion(info->context, NULL, -1);
		return;
	}
	@autoreleasepool {
		if (!panels) panels = [NSMutableDictionary new];
		NSSavePanel *panel = create_panel(info);
		NSWindow *window = get_window(parent);
		NSValue *key = [NSValue valueWithPointer:info->context];
		panels[key] = panel;
		if (window.visible) {
			[panel beginSheetModalForWindow:window completionHandler:^(NSModalResponse response) {
				NSSavePanel *closed = panels[key];
				[panels removeObjectForKey:key];
				finish(closed, response, info);
			}];
			return;
		}
		// 一直停在这里，直到关闭。
		void (*tick)(void) = info->tick;
		NSTimer *timer = [NSTimer timerWithTimeInterval:FRAME_INTERVAL repeats:YES block:^(NSTimer *fired) {
			tick();
		}];
		if (tick) [NSRunLoop.mainRunLoop addTimer:timer forMode:NSModalPanelRunLoopMode];
		const NSModalResponse response = [panel runModal];
		[timer invalidate];
		[panels removeObjectForKey:key];
		finish(panel, response, info);
	}
}

void system_file_panel_close(const void *context) {
	@autoreleasepool {
		[panels[[NSValue valueWithPointer:context]] cancel:nil];
	}
}

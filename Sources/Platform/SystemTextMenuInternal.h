#pragma once
#import <AppKit/AppKit.h>
#include "SystemTextMenu.h"

// 只由 SystemMenu.m 使用。返回 nil 时没有菜单。view 为弹出菜单的视图，choose 在选择之后调用。
NSMenu *system_text_menu_create(const SystemTextMenu *info, NSWindow *window, void (*choose)(SystemTextAction action), NSView **view);

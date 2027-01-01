#pragma once
#include <SDL3/SDL.h>

// 选择颜色的窗口，整个应用共用一个，与 NSColorPanel 的 sharedColorPanel 相同，里面为 ColorPicker。
//
//	static void SDLCALL change_text_color(SDL_Color color, void *context) { set_text_color(context, color); }
//
//	const ColorPanelClient client = {.color = text_color, .on_change = change_text_color, .context = document};
//	color_panel_show(&client);
//
// 一般使用 ColorWell，由它打开。
typedef struct ColorPanelClient {
	SDL_Color color;  // 打开时显示的颜色
	bool shows_alpha; // 是否可以选择不透明度
	void (SDLCALL *on_change)(SDL_Color color, void *context); // 用户每次改变之后调用
	void (SDLCALL *did_end)(void *context); // 面板关闭，或者换成了其他的使用者。之后不再使用 context
	void *context;
} ColorPanelClient;

// 复制 client，显示在最前面。之前的使用者收到 did_end。没有可用的窗口时返回 false。
bool color_panel_show(const ColorPanelClient *client);
void color_panel_close(void);
bool color_panel_is_shown(void);
void *color_panel_get_context(void);          // 现在的使用者的 context，没有时为 NULL
void color_panel_set_color(SDL_Color color);  // 改变显示的颜色，不调用 on_change
void color_panel_end(const void *context);    // context 的使用者不再使用，如即将销毁。面板仍然显示，不调用 did_end

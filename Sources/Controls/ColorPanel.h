#pragma once
#include <SDL3/SDL.h>

// 选择颜色的窗口，整个应用共用一个，与 NSColorPanel 的 sharedColorPanel 相同。上面为 ColorPicker，下面依次为当前的颜色、吸管和收藏，
// 把颜色拖进格子里收藏。吸管用来取屏幕上任何地方的颜色，Linux 上没有。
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

// 收藏的颜色，最多 76 种，a 为 0 时是空的。只在内存中，需要下次打开应用时还在的，由应用在 on_change 中保存，启动时恢复。
void color_panel_set_favorites(const SDL_Color *colors, int count); // 不调用 on_change
const SDL_Color *color_panel_get_favorites(int *count);
void color_panel_set_favorites_handler(void (SDLCALL *on_change)(void *context), void *context);
// 加上应用自己的颜色和图片，面板还没有打开过时会先创建。没有可用的窗口时为 NULL。
struct ColorPicker *color_panel_get_picker(void);

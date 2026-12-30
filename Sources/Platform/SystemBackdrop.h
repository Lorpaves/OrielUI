#pragma once
#include <SDL3/SDL.h>

// 透出窗口后面的桌面和其他窗口。应用读不到它们的内容，由系统的窗口服务取景和模糊，
// 放在窗口内容的下面，所以只有内容透明的地方才看得见。依次为：模糊、提高饱和度、盖上颜色、限制亮度、加上壁纸的颜色。
typedef struct SystemBackdrop {
	SDL_FRect frame; // 在窗口中的位置，逻辑单位，左上角为原点
	float blur;      // 模糊的标准差，0 表示不透出后面，只有下面的颜色
	float saturation;
	SDL_FColor tint;
	float darkest, brightest;
	float wallpaper; // 壁纸的颜色占多少，0–1
} SystemBackdrop;

// 现在能不能透出后面。只支持 macOS：SDL 的 GPU 接口不能创建透明的窗口，其他系统总是返回 false。
// 用户打开了“减少透明度”，或者窗口还没有显示时也返回 false。设置改变后会发送 SDL_EVENT_SYSTEM_THEME_CHANGED。
bool system_backdrop_is_available(SDL_Window *window);
// 换成新的一组，排在后面的在上面。count 为 0 时全部移除。每次提交画面之前调用，需要在主线程。
void system_backdrop_update(SDL_Window *window, const SystemBackdrop *backdrops, int count);

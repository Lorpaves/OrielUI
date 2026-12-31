#pragma once
#include <SDL3/SDL.h>

// 毛玻璃的材质，依次为：模糊后面的画面、提高饱和度、盖上一层颜色、限制亮度。
// 用作 View 的背景，可以使用 material_get 提供的，也可以自己填写。
typedef struct Material {
	float blur;       // 模糊的标准差，逻辑单位
	float saturation; // 饱和度，1 为不变
	SDL_FColor tint;  // 盖在上面的颜色，a 为不透明度
	float darkest, brightest; // 每个颜色分量的范围，0–1

	// 以下只在透出桌面时使用，见 background_material_behind_window。
	float wallpaper; // 桌面壁纸的颜色占多少，0–1
	struct { SDL_FColor color; float wallpaper; } inactive; // 窗口没有激活时不透出桌面。color.a 为 0 时使用不透明的 tint，以下相同
	SDL_FColor opaque; // 看不到桌面时使用，如不支持的系统，或者用户打开了“减少透明度”
} Material;

// 与 macOS 的 NSVisualEffectView 中相同名称的材质一致，数值从它的图层中读取。
// 只模糊窗口里的内容时，没有办法得到壁纸的颜色，所以不包括 wallpaper。
typedef enum MaterialKind {
	MATERIAL_MENU,       // 菜单
	MATERIAL_POPOVER,    // 弹出的面板
	MATERIAL_SIDEBAR,    // 侧边栏，最不透明
	MATERIAL_HEADER,     // 表格等的标题行，不改变饱和度
	MATERIAL_TITLEBAR,   // 标题栏和工具栏，不改变饱和度
	MATERIAL_HUD,        // 悬浮的控制面板，最透明
	MATERIAL_FULLSCREEN, // 盖住整个窗口的界面
	MATERIAL_KIND_COUNT
} MaterialKind;

const Material *material_get(MaterialKind kind, bool dark);
// 随视图的外观变化，与 NSVisualEffectView 相同。只能用作背景，需要数值时使用 material_resolve。
const Material *material_get_dynamic(MaterialKind kind);
// 由以上两个函数返回，一直有效，不需要复制。
bool material_is_builtin(const Material *material);
// 换成实际的材质，不是动态的时原样返回。
const Material *material_resolve(const Material *material, bool dark);

#pragma once
#include <SDL3/SDL.h>

// 毛玻璃的材质，依次为：模糊后面的画面、提高饱和度、盖上一层颜色、限制亮度。
// 用于 View 的 background_material，可以使用 material_get 提供的，也可以自己填写。
typedef struct Material {
	float blur;       // 模糊的标准差，逻辑单位
	float saturation; // 饱和度，1 为不变
	SDL_FColor tint;  // 盖在上面的颜色，a 为不透明度
	float darkest, brightest; // 每个颜色分量的范围，0–1
} Material;

// 与 macOS 的 NSVisualEffectView 中相同名称的材质一致，数值由实测得到。
// 系统还会加上 5% 的桌面壁纸颜色，没有公开的方法可以得到，所以不包括。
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
// 随视图的外观变化，与 NSVisualEffectView 相同。只能用于 background_material，需要数值时使用 material_resolve。
const Material *material_get_dynamic(MaterialKind kind);
// 换成实际的材质，不是动态的时原样返回。
const Material *material_resolve(const Material *material, bool dark);

// 从 sRGB 换到 P3，毛玻璃和液态玻璃都在 P3 中计算颜色。
SDL_FColor color_to_p3(SDL_FColor color);

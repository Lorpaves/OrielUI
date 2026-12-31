#include "Material.h"

const Material *material_get(MaterialKind kind, bool dark) {
	// 依次为 blur、saturation、tint、darkest、brightest、wallpaper、inactive 和 opaque，每种材质先浅色后深色。
	static const Material materials[MATERIAL_KIND_COUNT][2] = {
		[MATERIAL_MENU] = {
			{30, 2.1f, {0.9646f, 0.9648f, 0.9646f, 0.72f}, 0, 0.93f, 0.05f, {{0.9412f, 0.9412f, 0.9412f, 1}, 0.05f}, {0.9255f, 0.9255f, 0.9255f, 1}},
			{30, 2.2f, {0.1569f, 0.1569f, 0.1569f, 0.7f}, 0.125f, 1, 0.05f, {{0.1569f, 0.1569f, 0.1569f, 1}, 0.1f}, {0.1961f, 0.1961f, 0.1961f, 1}}
		},
		[MATERIAL_POPOVER] = {
			{30, 2, {0.9646f, 0.9648f, 0.9646f, 0.6f}, 0, 0.945f, 0.05f, {{0.9412f, 0.9412f, 0.9412f, 1}, 0.05f}, {0.9176f, 0.9176f, 0.9176f, 1}},
			{30, 2, {0.1569f, 0.1569f, 0.1569f, 0.6f}, 0.11f, 1, 0.05f, {{0.1569f, 0.1569f, 0.1569f, 1}, 0.1f}, {0.1725f, 0.1725f, 0.1725f, 1}}
		},
		[MATERIAL_SIDEBAR] = {
			{30, 2.2f, {0.9647f, 0.9647f, 0.9647f, 0.84f}, 0, 0.915f, 0.05f, {{0.9412f, 0.9412f, 0.9412f, 1}, 0.05f}, {0.9647f, 0.9647f, 0.9647f, 1}},
			{30, 2.4f, {0.1569f, 0.1569f, 0.1569f, 0.8f}, 0.14f, 1, 0.05f, {{0.1569f, 0.1569f, 0.1569f, 1}, 0.1f}, {0.2196f, 0.2196f, 0.2196f, 1}}
		},
		[MATERIAL_HEADER] = {
			{30, 1, {1, 1, 1, 0.8f}, 0, 1, 0, {{1, 1, 1, 1}, 0}, {1, 1, 1, 1}},
			{30, 1, {0.1176f, 0.1176f, 0.1176f, 0.8f}, 0, 1, 0.08f, {{0.1176f, 0.1176f, 0.1176f, 1}, 0.1f}, {0.1176f, 0.1176f, 0.1176f, 1}}
		},
		[MATERIAL_TITLEBAR] = {
			{30, 1, {0.9922f, 0.9922f, 0.9922f, 0.8f}, 0, 1, 0.05f, {{0.9412f, 0.9412f, 0.9412f, 1}, 0.05f}, {1, 1, 1, 1}},
			{30, 1, {0.2353f, 0.2353f, 0.2353f, 0.8f}, 0, 1, 0.05f, {{0.1569f, 0.1569f, 0.1569f, 1}, 0.1f}, {0.149f, 0.149f, 0.149f, 1}}
		},
		[MATERIAL_HUD] = {
			{30, 1.9f, {0.9646f, 0.9648f, 0.9646f, 0.48f}, 0, 0.96f, 0.05f, {{0.9412f, 0.9412f, 0.9412f, 1}, 0.05f}, {0.8941f, 0.8941f, 0.8941f, 1}},
			{30, 1.6f, {0.1569f, 0.1569f, 0.1569f, 0.4f}, 0.08f, 1, 0.05f, {{0.1569f, 0.1569f, 0.1569f, 1}, 0.05f}, {0.149f, 0.149f, 0.149f, 1}}
		},
		[MATERIAL_FULLSCREEN] = {
			{30, 1.9f, {0.9646f, 0.9648f, 0.9646f, 0.48f}, 0, 0.96f, 0.05f, {{0.9412f, 0.9412f, 0.9412f, 1}, 0.05f}, {0.8941f, 0.8941f, 0.8941f, 1}},
			{30, 1.8f, {0.1569f, 0.1569f, 0.1569f, 0.5f}, 0.095f, 1, 0.05f, {{0.1569f, 0.1569f, 0.1569f, 1}, 0.1f}, {0.149f, 0.149f, 0.149f, 1}}
		}
	};
	if ((int)kind < 0 || kind >= MATERIAL_KIND_COUNT) kind = MATERIAL_MENU;
	return &materials[kind][dark];
}

static const Material dynamic_materials[MATERIAL_KIND_COUNT]; // 只使用地址

const Material *material_get_dynamic(MaterialKind kind) {
	return &dynamic_materials[(int)kind < 0 || kind >= MATERIAL_KIND_COUNT ? MATERIAL_MENU : kind];
}

bool material_is_builtin(const Material *material) {
	for (int i = 0; i < MATERIAL_KIND_COUNT; i++) {
		if (material == &dynamic_materials[i] || material == material_get((MaterialKind)i, false) || material == material_get((MaterialKind)i, true)) return true;
	}
	return false;
}

const Material *material_resolve(const Material *material, bool dark) {
	for (int i = 0; i < MATERIAL_KIND_COUNT; i++) {
		if (material == &dynamic_materials[i]) return material_get((MaterialKind)i, dark);
	}
	return material;
}

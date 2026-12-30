#include "Material.h"

const Material *material_get(MaterialKind kind, bool dark) {
	static const Material materials[MATERIAL_KIND_COUNT][2] = {
		[MATERIAL_MENU] = {
			{30, 2.1f, {0.965f, 0.965f, 0.965f, 0.72f}, 0, 0.93f},
			{30, 2.2f, {0.157f, 0.157f, 0.157f, 0.7f}, 0.125f, 1}
		},
		[MATERIAL_POPOVER] = {
			{30, 2, {0.965f, 0.965f, 0.965f, 0.6f}, 0, 0.945f},
			{30, 2, {0.157f, 0.157f, 0.157f, 0.6f}, 0.11f, 1}
		},
		[MATERIAL_SIDEBAR] = {
			{30, 2.2f, {0.965f, 0.965f, 0.965f, 0.84f}, 0, 0.915f},
			{30, 2.4f, {0.157f, 0.157f, 0.157f, 0.8f}, 0.14f, 1}
		},
		[MATERIAL_HEADER] = {
			{30, 1, {1, 1, 1, 0.8f}, 0, 1},
			{30, 1, {0.118f, 0.118f, 0.118f, 0.8f}, 0, 1}
		},
		[MATERIAL_TITLEBAR] = {
			{30, 1, {0.992f, 0.992f, 0.992f, 0.8f}, 0, 1},
			{30, 1, {0.235f, 0.235f, 0.235f, 0.8f}, 0, 1}
		},
		[MATERIAL_HUD] = {
			{30, 1.9f, {0.965f, 0.965f, 0.965f, 0.48f}, 0, 0.96f},
			{30, 1.6f, {0.157f, 0.157f, 0.157f, 0.4f}, 0.08f, 1}
		},
		[MATERIAL_FULLSCREEN] = {
			{30, 1.9f, {0.965f, 0.965f, 0.965f, 0.48f}, 0, 0.96f},
			{30, 1.8f, {0.157f, 0.157f, 0.157f, 0.5f}, 0.095f, 1}
		}
	};
	if ((int)kind < 0 || kind >= MATERIAL_KIND_COUNT) kind = MATERIAL_MENU;
	return &materials[kind][dark];
}

static const Material dynamic_materials[MATERIAL_KIND_COUNT]; // 只使用地址

const Material *material_get_dynamic(MaterialKind kind) {
	return &dynamic_materials[(int)kind < 0 || kind >= MATERIAL_KIND_COUNT ? MATERIAL_MENU : kind];
}

const Material *material_resolve(const Material *material, bool dark) {
	for (int i = 0; i < MATERIAL_KIND_COUNT; i++) {
		if (material == &dynamic_materials[i]) return material_get((MaterialKind)i, dark);
	}
	return material;
}

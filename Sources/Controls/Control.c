#include "Control.h"
#include "Graphics/SystemColor.h"

// 以下从 macOS 27 的 NSButton 和 NSSwitch 的图层读取，浅色时为黑色，深色时为白色。
#define FILL_OPACITY (25 / 255.0f)        // 没有打开时的底色，打开和按下时也各加一层
#define UNACCENTED_OPACITY (12 / 255.0f)  // 打开但是没有强调色时，再加一层
#define SELECTED_OPACITY 0.03f            // 选中的一段没有强调色时，再加一层
#define ACCENT_OPACITY 0.75f              // 最上面再盖一层强调色
#define DISABLED_OPACITY 0.5f             // 关闭后每一层的不透明度

// 已经乘以不透明度的颜色。
typedef struct Layer {
	float r, g, b, a;
} Layer;

static Layer mix(Layer from, Layer to, float amount) {
	return (Layer){
		from.r + (to.r - from.r) * amount, from.g + (to.g - from.g) * amount, from.b + (to.b - from.b) * amount, from.a + (to.a - from.a) * amount
	};
}

static Layer add_layer(Layer below, SDL_FColor color, float opacity) {
	return mix(below, (Layer){color.r, color.g, color.b, 1}, opacity);
}

static SDL_Color flatten(Layer layer) {
	if (layer.a <= 0) return (SDL_Color){0};
	return (SDL_Color){
		(Uint8)SDL_lroundf(layer.r / layer.a * 255), (Uint8)SDL_lroundf(layer.g / layer.a * 255), (Uint8)SDL_lroundf(layer.b / layer.a * 255),
		(Uint8)SDL_lroundf(layer.a * 255)
	};
}

SDL_Color control_get_selected_color(float pressed, bool active, bool dark) {
	if (active) return control_get_fill_color((ControlFill){.on = 1, .pressed = pressed, .accented = true, .enabled = true}, dark);
	const float level = dark;
	const SDL_FColor gray = {level, level, level, 1};
	Layer result = add_layer(add_layer((Layer){0}, gray, FILL_OPACITY), gray, SELECTED_OPACITY);
	return flatten(add_layer(result, gray, FILL_OPACITY * pressed));
}

SDL_Color control_get_fill_color(ControlFill fill, bool dark) {
	const float level = dark;
	const SDL_FColor gray = {level, level, level, 1}, accent = color_get_components(fill.tint_color.a ? fill.tint_color : COLOR_ACCENT, dark);
	float opacity = fill.enabled ? 1 : DISABLED_OPACITY;
	Layer off = add_layer((Layer){0}, gray, FILL_OPACITY * opacity), on;
	if (fill.accented) {
		on = add_layer((Layer){0}, accent, opacity);
		on = add_layer(on, gray, FILL_OPACITY * opacity);
		on = add_layer(on, accent, ACCENT_OPACITY * opacity);
	} else {
		on = add_layer(off, gray, UNACCENTED_OPACITY * opacity);
	}
	Layer result = add_layer(mix(off, on, SDL_clamp(fill.on, 0.0f, 1.0f)), gray, FILL_OPACITY * SDL_clamp(fill.pressed, 0.0f, 1.0f));
	return flatten(result);
}

SDL_Color control_get_mark_color(ControlFill fill, bool dark) {
	if (!fill.enabled) return color_resolve(COLOR_TERTIARY_LABEL, dark);
	if (!fill.accented) return color_resolve(COLOR_LABEL, dark);
	Uint8 level = color_get_luminance(color_resolve(COLOR_ACCENT, dark)) > 0.5f ? 0 : 255;
	return (SDL_Color){level, level, level, 255};
}

#include "../Renderer.h"
#include "../View.h"
#include "../Label.h"
#include "../Image.h"
#include "../Font.h"
#include <SDL3/SDL.h>

// 生成一张渐变图，避免 demo 依赖外部素材。
static SDL_Surface *create_gradient(int size) {
	SDL_Surface *surface = SDL_CreateSurface(size, size, SDL_PIXELFORMAT_RGBA32);
	if (!surface) return NULL;
	for (int y = 0; y < size; y++) {
		for (int x = 0; x < size; x++)
			SDL_WriteSurfacePixel(surface, x, y, 255, (Uint8)(200 - 140 * y / size), (Uint8)(60 + 180 * x / size), 255);
	}
	return surface;
}

int render_demo(void) {
	if (!SDL_Init(SDL_INIT_VIDEO)) {
		SDL_Log("%s", SDL_GetError());
		return 1;
	}
	int result = 1;
	SDL_Window *window = SDL_CreateWindow("c_view  |  Space: shadows", 480, 300,
		SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
	Renderer *r = renderer_create();
	Label title = {0}, status = {0};
	Image avatar = {0};
	if (!window || !r || !font_manager_init() || !renderer_init(r, window)) goto done;

	// Root → Card → Tile。两个不透明的父节点都应能看到子节点的阴影。
	View root = {0}, card = {0}, header = {0}, tile = {0};
	view_init(&root);
	view_init(&header);
	view_init(&card);
	view_init(&tile);
	root.sizing_rule_horizontal = root.sizing_rule_vertical = SIZING_RULE_FIXED;
	root.alignment_x = root.alignment_y = 0.5f;
	root.background_color = (SDL_Color){217, 228, 244, 255};

	card.sizing_rule_horizontal = card.sizing_rule_vertical = SIZING_RULE_FIXED;
	card.width = 240;
	card.height = 140;
	card.alignment_x = card.alignment_y = 0.5f;
	card.spacing = 16;
	card.background_color = (SDL_Color){31, 102, 230, 255};
	card.border = (Border){.width = 3, .color = {255, 255, 255, 255}};
	card.shadow = (Shadow){.color = {10, 23, 51, 128}, .radius = 24, .offset_y = 12, .opacity = 1};

	tile.sizing_rule_horizontal = tile.sizing_rule_vertical = SIZING_RULE_FIXED;
	tile.width = 128;
	tile.height = 44;
	tile.alignment_x = tile.alignment_y = 0.5f;
	tile.background_color = (SDL_Color){255, 255, 255, 255};
	tile.shadow = (Shadow){.color = {5, 19, 75, 180}, .radius = 12, .offset_y = 6, .opacity = 1};
	card.corner_radius = (CornerRadii){24, 24, 24, 24};
	tile.corner_radius = (CornerRadii){14, 14, 14, 14};
	header.alignment_y = 0.5f;
	header.spacing = 10;
	header.axis = AXIS_HORIZONTAL;
	image_init(&avatar, NULL);
	avatar.surface = create_gradient(128);
	if (!avatar.surface) goto done;
	avatar.base.sizing_rule_horizontal = avatar.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	avatar.base.width = avatar.base.height = 32;
	avatar.base.corner_radius = (CornerRadii){10, 10, 10, 10};
	avatar.base.border = (Border){.width = 2, .color = {255, 255, 255, 255}};
	label_init(&title, "你好，Metal 😀");
	title.text_color = (SDL_Color){255, 255, 255, 255};
	label_init(&status, "Shadows on");
	status.text_color = (SDL_Color){22, 74, 165, 255};
	view_add_subview(&root, &card);
	view_add_subview(&card, &header);
	view_add_subview(&header, &avatar.base);
	view_add_subview(&header, &title.base);
	view_add_subview(&card, &tile);
	view_add_subview(&tile, &status.base);

	bool layout_dirty = true;
	for (;;) {
		SDL_Event e;
		while (SDL_PollEvent(&e)) {
			if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED ||
			    (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE)) {
				result = 0;
				goto done;
			}
			if (e.type == SDL_EVENT_WINDOW_RESIZED || e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
				layout_dirty = true;
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_SPACE) {
				card.shadow.opacity = tile.shadow.opacity = card.shadow.opacity > 0 ? 0 : 1;
				status.text = card.shadow.opacity > 0 ? "Shadows on" : "Shadows off";
				layout_dirty = true;
			}
		}
		if (layout_dirty) {
			int w, h;
			// 布局使用逻辑尺寸，Retina 只增加渲染像素密度。
			if (!SDL_GetWindowSize(window, &w, &h)) goto done;
			root.width = (float)w;
			root.height = (float)h;
			view_layout(&root);
			if (!view_draw(&root, r)) goto done;
			layout_dirty = false;
		} else if (!view_redraw(r)) {
			goto done;
		}
		if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) SDL_Delay(50);
	}
done:
	if (result) SDL_Log("Render demo failed: %s", SDL_GetError());
	renderer_destory(r);
	image_deinit(&avatar);
	label_deinit(&title);
	label_deinit(&status);
	font_manager_deinit();
	if (window) SDL_DestroyWindow(window);
	SDL_Quit();
	return result;
}

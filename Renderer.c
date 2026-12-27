#include "Renderer.h"
#include "Font.h"
#include <SDL3/SDL.h>
#include <stddef.h>
#include <stdint.h>

_Static_assert(sizeof(TextVertex) == 32 && offsetof(TextVertex, color) == 16, "TextVertex layout");
_Static_assert(sizeof(ViewInstance) == 80, "ViewIn stride");
_Static_assert(sizeof(ShadowInstance) == 96, "ViewShadowIn stride");
_Static_assert(offsetof(ShadowInstance, offset) == 24, "offset");
_Static_assert(offsetof(ShadowInstance, color) == 32, "color");
_Static_assert(offsetof(ShadowInstance, corner_radius) == 64, "corner_radius");
_Static_assert(sizeof(ClipMask) == 48 && offsetof(ClipMask, inset) == 32, "ClipMask layout");

typedef struct {
	SDL_GPUGraphicsPipeline *view;
	SDL_GPUGraphicsPipeline *shadow;
	SDL_GPUGraphicsPipeline *text;
	SDL_GPUGraphicsPipeline *image;
} UIPiplines;

static SDL_GPUShader *create_shader(
	SDL_GPUDevice *device,
	const Uint8 *code,
	size_t size,
	const char *entry_point,
	SDL_GPUShaderStage stage, Uint32 samplers
) {

	SDL_GPUShaderCreateInfo info = {0};
	info.code = code;
	info.code_size = size;
	info.entrypoint = entry_point;
	info.format = SDL_GPU_SHADERFORMAT_MSL;
	info.stage = stage;
	info.num_samplers = samplers;

	// 顶点阶段为 ScreenUniform，片段阶段为 ClipUniform。
	info.num_uniform_buffers = 1;
	if (stage == SDL_GPU_SHADERSTAGE_VERTEX) info.num_storage_buffers = 1;
	return SDL_CreateGPUShader(device, &info);
}

static inline SDL_GPUGraphicsPipeline *make_ui_pipline(
	SDL_GPUDevice *device,
	SDL_GPUTextureFormat format,
	const Uint8 *src, size_t size,
	const char *vs_name, const char *fs_name, Uint32 samplers
) {
	SDL_GPUShader *vs = create_shader(device, src, size, vs_name, SDL_GPU_SHADERSTAGE_VERTEX, 0);
	if (!vs) return NULL;

	SDL_GPUShader *fs = create_shader(device, src, size, fs_name, SDL_GPU_SHADERSTAGE_FRAGMENT, samplers);
	if (!fs) {
		SDL_ReleaseGPUShader(device, vs);
		return NULL;
	}

	SDL_GPUColorTargetDescription target = {0};
	target.format = format;
	target.blend_state.enable_blend = true;
	target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
	target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
	target.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
	target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
	target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
	target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;

	SDL_GPUGraphicsPipelineCreateInfo p = {0};
	p.vertex_shader = vs;
	p.fragment_shader = fs;
	p.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	p.target_info.num_color_targets = 1;
	p.target_info.color_target_descriptions = &target;

	SDL_GPUGraphicsPipeline *pipline = SDL_CreateGPUGraphicsPipeline(device, &p);
	SDL_ReleaseGPUShader(device, vs);
	SDL_ReleaseGPUShader(device, fs);
	return pipline;
}

static bool load_ui(
	SDL_GPUDevice *device,
	SDL_Window *window,
	const char* path,
	UIPiplines *piplines
) {
	size_t size = 0;

	Uint8 *code = SDL_LoadFile(path, &size);

	if (!code) {
		SDL_Log("Load shader failed: %s", SDL_GetError());
		return false;
	}

	SDL_GPUTextureFormat format = SDL_GetGPUSwapchainTextureFormat(
			device, 
			window
	);

	if (format == SDL_GPU_TEXTUREFORMAT_INVALID) {
		SDL_free(code);
		return false;
	}

	piplines->view = make_ui_pipline(device, format, code, size, "vs_view", "fs_view", 0);
	if (!piplines->view) goto fail;
	piplines->shadow = make_ui_pipline(device, format, code, size, "vs_view_shadow", "fs_view_shadow", 0);
	if (!piplines->shadow) goto fail;
	piplines->text = make_ui_pipline(device, format, code, size, "vs_text", "fs_text", 1);
	if (!piplines->text) goto fail;
	piplines->image = make_ui_pipline(device, format, code, size, "vs_text", "fs_image", 1);
	if (!piplines->image) goto fail;
	SDL_free(code);
	return true;

fail:
	SDL_free(code);
	if (piplines->text) SDL_ReleaseGPUGraphicsPipeline(device, piplines->text);
	if (piplines->shadow) SDL_ReleaseGPUGraphicsPipeline(device, piplines->shadow);
	if (piplines->view) SDL_ReleaseGPUGraphicsPipeline(device, piplines->view);
	return false;
}

Renderer *renderer_create(void) {
	return SDL_calloc(1, sizeof(Renderer));
}

#ifndef VIEW_SHADER_PATH
#define VIEW_SHADER_PATH "./shaders/view_shader_mac.metal"
#endif

// 先创建全部新资源，全部成功后才替换旧资源。
static bool ensure_capacity(Renderer *r, Uint32 views, Uint32 shadows, Uint32 vertices) {
	if (views <= r->view_capacity && shadows <= r->shadow_capacity &&
	    vertices <= r->text_capacity) return true;

	Uint64 nv = r->view_capacity ? r->view_capacity : 1024;
	Uint64 ns = r->shadow_capacity ? r->shadow_capacity : 1024;
	Uint64 nt = r->text_capacity ? r->text_capacity : 1024;
	while (nt < vertices) nt *= 2;
	while (nv < views) nv *= 2;
	while (ns < shadows) ns *= 2;
	Uint64 vb = nv * sizeof(ViewInstance);
	Uint64 sb = ns * sizeof(ShadowInstance);
	Uint64 tb = nt * sizeof(TextVertex);
	if (vb + sb + tb > UINT32_MAX) return SDL_SetError("UI upload exceeds SDL buffer size");

	SDL_GPUBuffer *view = NULL, *shadow = NULL, *text = NULL;
	SDL_GPUBufferCreateInfo info = {.usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ};
	if (nv != r->view_capacity) {
		info.size = (Uint32)vb;
		view = SDL_CreateGPUBuffer(r->device, &info);
		if (!view) goto fail;
	}
	if (ns != r->shadow_capacity) {
		info.size = (Uint32)sb;
		shadow = SDL_CreateGPUBuffer(r->device, &info);
		if (!shadow) goto fail;
	}
	if (nt != r->text_capacity) {
		info.size = (Uint32)tb;
		text = SDL_CreateGPUBuffer(r->device, &info);
		if (!text) goto fail;
	}
	SDL_GPUTransferBufferCreateInfo upload = {
		.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
		.size = (Uint32)(vb + sb + tb)
	};
	SDL_GPUTransferBuffer *transfer = SDL_CreateGPUTransferBuffer(r->device, &upload);
	if (!transfer) goto fail;

	if (view) {
		if (r->view_buffer) SDL_ReleaseGPUBuffer(r->device, r->view_buffer);
		r->view_buffer = view;
		r->view_capacity = (Uint32)nv;
		r->view_dirty = true;
	}
	if (shadow) {
		if (r->shadow_buffer) SDL_ReleaseGPUBuffer(r->device, r->shadow_buffer);
		r->shadow_buffer = shadow;
		r->shadow_capacity = (Uint32)ns;
		r->shadow_dirty = true;
	}
	if (text) {
		if (r->text_buffer) SDL_ReleaseGPUBuffer(r->device, r->text_buffer);
		r->text_buffer = text;
		r->text_capacity = (Uint32)nt;
		r->text_dirty = true;
	}
	if (r->transfer_buffer) SDL_ReleaseGPUTransferBuffer(r->device, r->transfer_buffer);
	r->transfer_buffer = transfer;
	return true;

fail:
	if (view) SDL_ReleaseGPUBuffer(r->device, view);
	if (shadow) SDL_ReleaseGPUBuffer(r->device, shadow);
	if (text) SDL_ReleaseGPUBuffer(r->device, text);
	return false;
}

bool renderer_init(Renderer *renderer, SDL_Window *window) {
	if (!window || !renderer) {
		return SDL_SetError("Can not initialize renderer, window or renderer is NULL");
	}

	// 1. create gpu device
	renderer->device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_MSL, true, NULL);
	if (!renderer->device) {
		return false;
	}

	// 2. bind the gpu deivce to the window
	if (!SDL_ClaimWindowForGPUDevice(renderer->device, window)) {
		goto fail;
	}
	renderer->window = window;

	UIPiplines piplines = {0};

	// 3. load shader and create gpu pipline
	if (!load_ui(
			renderer->device, 
			renderer->window, 
			VIEW_SHADER_PATH,
			&piplines
		)) {
		goto fail;
	}

	renderer->view_pipline = piplines.view;
	renderer->shadow_pipline = piplines.shadow;
	renderer->text_pipeline = piplines.text;
	renderer->image_pipeline = piplines.image;

	SDL_GPUSamplerCreateInfo sampler = {
		.min_filter = SDL_GPU_FILTER_LINEAR,
		.mag_filter = SDL_GPU_FILTER_LINEAR,
		.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
		.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE
	};
	renderer->text_sampler = SDL_CreateGPUSampler(renderer->device, &sampler);
	if (!renderer->text_sampler) goto fail;
	// 大图缩小显示时在各级 mipmap 之间插值，避免锯齿和闪烁。
	sampler.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
	sampler.max_lod = 32.0f;
	renderer->image_sampler = SDL_CreateGPUSampler(renderer->device, &sampler);
	if (!renderer->image_sampler) goto fail;

	if (!TTF_Init()) goto fail;
	renderer->text_engine = TTF_CreateGPUTextEngine(renderer->device);
	if (!renderer->text_engine) {
		TTF_Quit();
		goto fail;
	}

	// 初始化和后续扩容共用同一条路径。
	if (!ensure_capacity(renderer, 1024, 1024, 1024)) goto fail;
	return true;

fail:
	SDL_Log("Renderer init failed: %s", SDL_GetError());
	renderer_deinit(renderer);
	return false;
}

// 逻辑字号用于排版，高密度屏幕另存一份放大后的字体，避免改变共享字体的度量。
typedef struct RenderFont {
	SDL_PropertiesID source;
	Uint32 generation;
	float scale;
	TTF_Font *font, *fallbacks[FONT_FALLBACK_COUNT];
	bool used;
	struct RenderFont *next;
} RenderFont;

static void close_font(RenderFont *entry) {
	TTF_CloseFont(entry->font);
	for (int i = 0; i < FONT_FALLBACK_COUNT; i++) TTF_CloseFont(entry->fallbacks[i]);
	SDL_free(entry);
}

static void clear_text_lines(RenderList *list) {
	for (Uint32 i = 0; i < list->line_count; i++)
		TTF_DestroyText(list->lines[i]);
	list->line_count = list->vertex_count = 0;
}

static void release_unused_fonts(Renderer *r, bool all) {
	RenderFont **link = &r->fonts;
	while (*link) {
		RenderFont *entry = *link;
		if (!all && entry->used) {
			entry->used = false;
			link = &entry->next;
		} else {
			*link = entry->next;
			close_font(entry);
		}
	}
}

TTF_Font *renderer_get_font(Renderer *r, TTF_Font *source, float scale) {
	if (scale == 1.0f) return source;
	SDL_PropertiesID id = TTF_GetFontProperties(source);
	if (!id) return NULL;
	Uint32 generation = TTF_GetFontGeneration(source);
	for (RenderFont *entry = r->fonts; entry; entry = entry->next) {
		if (entry->source == id && entry->generation == generation && entry->scale == scale) {
			entry->used = true;
			return entry->font;
		}
	}

	RenderFont *entry = SDL_calloc(1, sizeof *entry);
	if (!entry) return NULL;
	float size = TTF_GetFontSize(source) * scale;
	entry->font = TTF_CopyFont(source);
	if (!entry->font || !TTF_SetFontSize(entry->font, size)) goto fail;
	if (font_manager && source == font_manager->base_font) {
		TTF_ClearFallbackFonts(entry->font);
		for (int i = 0; i < FONT_FALLBACK_COUNT; i++) {
			if (!font_manager->fallbacks[i]) continue;
			entry->fallbacks[i] = TTF_CopyFont(font_manager->fallbacks[i]);
			if (!entry->fallbacks[i] || !font_set_size(entry->fallbacks[i], size) ||
			    !TTF_AddFallbackFont(entry->font, entry->fallbacks[i])) goto fail;
		}
	}
	entry->source = id;
	entry->generation = generation;
	entry->scale = scale;
	entry->used = true;
	entry->next = r->fonts;
	r->fonts = entry;
	return entry->font;

fail:
	close_font(entry);
	return NULL;
}

// 按 surface 的属性 ID 缓存。ID 不会重复，释放后重用同一地址也不会误取旧纹理。
typedef struct RenderImage {
	SDL_PropertiesID source;
	SDL_GPUTexture *texture;
	bool used;
	struct RenderImage *next;
} RenderImage;

static void release_unused_images(Renderer *r, bool all) {
	RenderImage **link = &r->images;
	while (*link) {
		RenderImage *entry = *link;
		if (!all && entry->used) {
			entry->used = false;
			link = &entry->next;
		} else {
			*link = entry->next;
			SDL_ReleaseGPUTexture(r->device, entry->texture);
			SDL_free(entry);
		}
	}
}

static SDL_GPUTexture *upload_texture(SDL_GPUDevice *device, SDL_Surface *surface) {
	SDL_GPUTexture *texture = NULL;
	SDL_GPUTransferBuffer *transfer = NULL;
	bool ok = false;

	// 预乘 Alpha，避免缩放时透明像素的颜色渗到边缘。fs_image 采样后再还原。
	SDL_Surface *pixels = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
	if (!pixels || !SDL_PremultiplySurfaceAlpha(pixels, false)) goto done;

	Uint32 w = (Uint32)pixels->w, h = (Uint32)pixels->h;
	Uint32 size = (Uint32)pixels->pitch * h;
	SDL_GPUTextureCreateInfo info = {
		.type = SDL_GPU_TEXTURETYPE_2D,
		.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
		.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, // 生成 mipmap 需要
		.width = w, .height = h, .layer_count_or_depth = 1,
		.num_levels = (Uint32)SDL_MostSignificantBitIndex32(SDL_max(w, h)) + 1
	};
	texture = SDL_CreateGPUTexture(device, &info);
	if (!texture) goto done;
	transfer = SDL_CreateGPUTransferBuffer(device, &(SDL_GPUTransferBufferCreateInfo){
		.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = size
	});
	if (!transfer) goto done;
	void *data = SDL_MapGPUTransferBuffer(device, transfer, false);
	if (!data) goto done;
	SDL_memcpy(data, pixels->pixels, size);
	SDL_UnmapGPUTransferBuffer(device, transfer);

	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
	if (!cmd) goto done;
	SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
	if (!copy) {
		SDL_CancelGPUCommandBuffer(cmd);
		goto done;
	}
	SDL_GPUTextureTransferInfo src = {
		.transfer_buffer = transfer, .pixels_per_row = (Uint32)pixels->pitch / 4, .rows_per_layer = h
	};
	SDL_GPUTextureRegion dst = {.texture = texture, .w = w, .h = h, .d = 1};
	SDL_UploadToGPUTexture(copy, &src, &dst, false);
	SDL_EndGPUCopyPass(copy);
	if (info.num_levels > 1) SDL_GenerateMipmapsForGPUTexture(cmd, texture);
	ok = SDL_SubmitGPUCommandBuffer(cmd);

done:
	if (transfer) SDL_ReleaseGPUTransferBuffer(device, transfer);
	if (!ok && texture) SDL_ReleaseGPUTexture(device, texture);
	SDL_DestroySurface(pixels);
	return ok ? texture : NULL;
}

SDL_GPUTexture *renderer_get_texture(Renderer *r, SDL_Surface *surface) {
	SDL_PropertiesID id = SDL_GetSurfaceProperties(surface);
	if (!id) return NULL;
	for (RenderImage *entry = r->images; entry; entry = entry->next) {
		if (entry->source == id) {
			entry->used = true;
			return entry->texture;
		}
	}
	if (!r->device) {
		SDL_SetError("Image needs a GPU device");
		return NULL;
	}

	RenderImage *entry = SDL_calloc(1, sizeof *entry);
	if (!entry) return NULL;
	entry->texture = upload_texture(r->device, surface);
	if (!entry->texture) {
		SDL_free(entry);
		return NULL;
	}
	entry->source = id;
	entry->used = true;
	entry->next = r->images;
	r->images = entry;
	return entry->texture;
}

void renderer_deinit(Renderer *renderer) {
	if (!renderer) return;

	clear_text_lines(&renderer->list);
	SDL_free(renderer->list.lines);
	SDL_free(renderer->list.vertices);
	release_unused_fonts(renderer, true);
	release_unused_images(renderer, true);
	if (renderer->text_engine) {
		TTF_DestroyGPUTextEngine(renderer->text_engine);
		TTF_Quit();
	}
	SDL_free(renderer->list.views);
	SDL_free(renderer->list.shadows);
	SDL_free(renderer->list.commands);
	SDL_free(renderer->list.clips);

	SDL_GPUDevice *device = renderer->device;

	if (renderer->transfer_buffer) {
		SDL_ReleaseGPUTransferBuffer(device, renderer->transfer_buffer);
	}

	if (renderer->text_sampler) SDL_ReleaseGPUSampler(device, renderer->text_sampler);
	if (renderer->image_sampler) SDL_ReleaseGPUSampler(device, renderer->image_sampler);
	if (renderer->image_pipeline) SDL_ReleaseGPUGraphicsPipeline(device, renderer->image_pipeline);
	if (renderer->text_pipeline) SDL_ReleaseGPUGraphicsPipeline(device, renderer->text_pipeline);
	if (renderer->text_buffer) SDL_ReleaseGPUBuffer(device, renderer->text_buffer);

	if (renderer->view_buffer)
		SDL_ReleaseGPUBuffer(device, renderer->view_buffer);

	if (renderer->shadow_buffer)
		SDL_ReleaseGPUBuffer(device, renderer->shadow_buffer);

	if (renderer->view_pipline)
		SDL_ReleaseGPUGraphicsPipeline(device, renderer->view_pipline);

	if (renderer->shadow_pipline)
		SDL_ReleaseGPUGraphicsPipeline(device, renderer->shadow_pipline);

	if (renderer->window)
		SDL_ReleaseWindowFromGPUDevice(device, renderer->window);

	if (device) SDL_DestroyGPUDevice(device);

	*renderer = (Renderer){0};
}

void renderer_destory(Renderer *renderer) {
	if (!renderer) return;

	renderer_deinit(renderer);
	SDL_free(renderer);
}

// CPU 数组和 GPU 缓冲区独立扩容。realloc 失败时原指针仍然有效。
void *render_list_reserve(void *array, Uint32 required, Uint32 *capacity, size_t stride) {
	if (!stride) {
		SDL_SetError("Invalid element size");
		return NULL;
	}
	if (required <= *capacity) return array;
	Uint64 next = *capacity ? *capacity : 32;
	while (next < required) next *= 2;
	if (next > UINT32_MAX / stride) {
		SDL_SetError("UI instance list too large");
		return NULL;
	}
	void *grown = SDL_realloc(array, next * stride);
	if (grown) *capacity = (Uint32)next;
	return grown;
}

bool render_list_append(RenderList *list, DrawCommand cmd) {
	// 只有相邻且类型相同的实例才能合成一次 draw。
	if (list->command_count) {
		DrawCommand *last = &list->commands[list->command_count - 1];
		if (last->kind == cmd.kind && last->first + last->count == cmd.first &&
		    last->texture == cmd.texture && last->mask == cmd.mask &&
		    SDL_RectsEqual(&last->clip, &cmd.clip)) {
			last->count += cmd.count;
			return true;
		}
	}
	DrawCommand *commands = render_list_reserve(list->commands, list->command_count + 1,
		&list->command_capacity, sizeof(DrawCommand));
	if (!commands) return false;
	list->commands = commands;
	list->commands[list->command_count++] = cmd;
	return true;
}

TextVertex *render_list_add_vertices(RenderList *list, Uint32 count) {
	Uint32 first = list->vertex_count;
	if (count > UINT32_MAX / sizeof(TextVertex) - first) {
		SDL_SetError("Text vertex buffer too large");
		return NULL;
	}
	TextVertex *vertices = render_list_reserve(list->vertices, first + count,
		&list->vertex_capacity, sizeof(TextVertex));
	if (!vertices) return NULL;
	list->vertices = vertices;
	list->vertex_count += count;
	return vertices + first;
}

bool render_list_add_mask(RenderList *list, ClipMask mask, Uint32 *index) {
	Uint32 depth = *index ? list->clips[*index - 1].depth + 1 : 1;
	if (depth > CLIP_MASK_MAX)
		return SDL_SetError("More than %d nested rounded clips", CLIP_MASK_MAX);
	ClipNode *clips = render_list_reserve(list->clips, list->clip_count + 1,
		&list->clip_capacity, sizeof(ClipNode));
	if (!clips) return false;
	list->clips = clips;
	clips[list->clip_count++] = (ClipNode){.mask = mask, .parent = *index, .depth = depth};
	*index = list->clip_count;
	return true;
}

void renderer_reset_list(Renderer *r) {
	RenderList *list = &r->list;
	list->view_count = list->shadow_count = list->command_count = list->clip_count = 0;
	clear_text_lines(list);
}

void renderer_finish_list(Renderer *r, bool success) {
	if (!success) renderer_reset_list(r);
	release_unused_fonts(r, false);
	release_unused_images(r, false);

	// 数组可能已经扩容，重新绑定。出错时不保留半棵树的绘制结果。
	r->views = r->list.views;
	r->shadows = r->list.shadows;
	r->view_count = r->list.view_count;
	r->shadow_count = r->list.shadow_count;
	r->view_dirty = r->shadow_dirty = r->text_dirty = true;
}

bool renderer_begin_frame(Renderer *r, RenderFrame *frame) {
	if (!frame) return SDL_SetError("Missing frame");
	*frame = (RenderFrame){0};
	if (!r || !r->device || !r->window) return SDL_SetError("Renderer not initialized");
	// 用布局的逻辑宽高计算 NDC，GPU 自动映射到交换链的实际像素。
	int w, h;
	if (!SDL_GetWindowSize(r->window, &w, &h)) return false;
	if (w <= 0 || h <= 0) return true;
	if ((r->view_count && !r->views) || (r->shadow_count && !r->shadows))
		return SDL_SetError("Missing UI instance data");
	if (!ensure_capacity(r, r->view_count, r->shadow_count, r->list.vertex_count)) return false;

	// 1. 依次写入有变化的视图、阴影和文字顶点。
	Uint32 vb = r->view_dirty ? (Uint32)(r->view_count * sizeof(ViewInstance)) : 0;
	Uint32 sb = r->shadow_dirty ? (Uint32)(r->shadow_count * sizeof(ShadowInstance)) : 0;
	Uint32 tb = r->text_dirty ? (Uint32)(r->list.vertex_count * sizeof(TextVertex)) : 0;
	if (vb || sb || tb) {
		Uint8 *data = SDL_MapGPUTransferBuffer(r->device, r->transfer_buffer, true);
		if (!data) return false;
		if (vb) SDL_memcpy(data, r->views, vb);
		if (sb) SDL_memcpy(data + vb, r->shadows, sb);
		if (tb) SDL_memcpy(data + vb + sb, r->list.vertices, tb);
		SDL_UnmapGPUTransferBuffer(r->device, r->transfer_buffer);
	}

	// 2. 获取本帧的绘制目标。窗口最小化时可能没有纹理，保留 dirty。
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(r->device);
	if (!cmd) return false;
	SDL_GPUTexture *texture = NULL;
	Uint32 pixel_w, pixel_h;
	if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, r->window, &texture, &pixel_w, &pixel_h)) {
		SDL_CancelGPUCommandBuffer(cmd);
		return false;
	}
	if (!texture || !pixel_w || !pixel_h) return SDL_SubmitGPUCommandBuffer(cmd);

	// 3. 从共享上传缓冲区复制到独立的 GPU 缓冲区。
	if (vb || sb || tb) {
		SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
		if (!copy) goto fail;
		if (vb) {
			SDL_GPUTransferBufferLocation src = {r->transfer_buffer, 0};
			SDL_GPUBufferRegion dst = {r->view_buffer, 0, vb};
			SDL_UploadToGPUBuffer(copy, &src, &dst, true);
		}
		if (sb) {
			SDL_GPUTransferBufferLocation src = {r->transfer_buffer, vb};
			SDL_GPUBufferRegion dst = {r->shadow_buffer, 0, sb};
			SDL_UploadToGPUBuffer(copy, &src, &dst, true);
		}
		if (tb) {
			SDL_GPUTransferBufferLocation src = {r->transfer_buffer, vb + sb};
			SDL_GPUBufferRegion dst = {r->text_buffer, 0, tb};
			SDL_UploadToGPUBuffer(copy, &src, &dst, true);
		}
		SDL_EndGPUCopyPass(copy);
	}

	// 4. 开始帧并清屏，返回可用的渲染通道。
	SDL_GPUColorTargetInfo target = {
		.texture = texture,
		.load_op = SDL_GPU_LOADOP_CLEAR,
		.store_op = SDL_GPU_STOREOP_STORE,
		.clear_color = {0.78f, 0.84f, 0.92f, 1.0f}
	};
	SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &target, 1, NULL);
	if (!pass) goto fail;
	*frame = (RenderFrame){
		.cmd = cmd, .pass = pass, .width = w, .height = h,
		.viewport = {0, 0, (int)pixel_w, (int)pixel_h}
	};
	return true;

fail:
	// 已经取得交换链纹理，必须提交该命令缓冲区。
	SDL_SubmitGPUCommandBuffer(cmd);
	return false;
}

bool renderer_end_frame(Renderer *r, RenderFrame *frame) {
	if (!r || !frame || !frame->pass) return SDL_SetError("No active render pass");
	SDL_EndGPURenderPass(frame->pass);
	SDL_GPUCommandBuffer *cmd = frame->cmd;
	*frame = (RenderFrame){0};
	if (!SDL_SubmitGPUCommandBuffer(cmd)) return false;
	r->view_dirty = r->shadow_dirty = r->text_dirty = false;
	return true;
}

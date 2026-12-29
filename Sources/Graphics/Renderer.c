#include "Renderer.h"
#include "Text/Font.h"
#include "Platform/FrameClock.h"
#include <SDL3/SDL.h>
#include <stddef.h>
#include <stdint.h>

_Static_assert(sizeof(TextVertex) == 32 && offsetof(TextVertex, color) == 16, "TextVertex layout");
_Static_assert(sizeof(ViewInstance) == 80, "ViewIn stride");
_Static_assert(sizeof(ShadowInstance) == 96, "ViewShadowIn stride");
_Static_assert(offsetof(ShadowInstance, offset) == 24, "offset");
_Static_assert(offsetof(ShadowInstance, color) == 32, "color");
_Static_assert(offsetof(ShadowInstance, corner_radius) == 64, "corner_radius");
_Static_assert(sizeof(GradientData) == 192 && offsetof(GradientData, colors) == 64, "GradientData layout");
_Static_assert(sizeof(ClipMask) == 48 && offsetof(ClipMask, parent) == 36, "ClipMask layout");

// MARK: ---Shader---
// 每个平台只编入用得到的格式：macOS 为 Metal，Linux 为 Vulkan，Windows 为 D3D12 和 Vulkan。
// 修改着色器时，view_shader_mac.metal 和 view_shader.hlsl 要保持一致。
#ifdef SDL_PLATFORM_APPLE
#include "view_shader_metal.h"
#endif
#if !defined(SDL_PLATFORM_APPLE) || defined(VIEW_USE_VULKAN)
#include "Shaders/view_shader_spirv.h"
#define HAS_SPIRV
#endif
#ifdef SDL_PLATFORM_WINDOWS
#include "Shaders/view_shader_dxil.h"
#define HAS_DXIL
#endif

#ifdef NDEBUG
#define GPU_DEBUG false
#else
#define GPU_DEBUG true // 检查 GPU 接口的用法是否正确，会影响性能
#endif

typedef enum {
	VS_VIEW, FS_VIEW, VS_VIEW_SHADOW, FS_VIEW_SHADOW, VS_TEXT, FS_TEXT, FS_IMAGE, VS_GROUP, FS_GROUP, FS_PRESENT,
	SHADER_NAME_COUNT
} ShaderName;

typedef struct {
	const unsigned char *code;
	size_t size;
} ShaderCode;

#define SHADER_CODES(prefix) { \
	[VS_VIEW] = {prefix##_vs_view, sizeof prefix##_vs_view}, \
	[FS_VIEW] = {prefix##_fs_view, sizeof prefix##_fs_view}, \
	[VS_VIEW_SHADOW] = {prefix##_vs_view_shadow, sizeof prefix##_vs_view_shadow}, \
	[FS_VIEW_SHADOW] = {prefix##_fs_view_shadow, sizeof prefix##_fs_view_shadow}, \
	[VS_TEXT] = {prefix##_vs_text, sizeof prefix##_vs_text}, \
	[FS_TEXT] = {prefix##_fs_text, sizeof prefix##_fs_text}, \
	[FS_IMAGE] = {prefix##_fs_image, sizeof prefix##_fs_image}, \
	[VS_GROUP] = {prefix##_vs_group, sizeof prefix##_vs_group}, \
	[FS_GROUP] = {prefix##_fs_group, sizeof prefix##_fs_group}, \
	[FS_PRESENT] = {prefix##_fs_present, sizeof prefix##_fs_present} \
}

static const SDL_GPUShaderFormat SHADER_FORMATS = 0
#ifdef SDL_PLATFORM_APPLE
	| SDL_GPU_SHADERFORMAT_MSL
#endif
#ifdef HAS_SPIRV
	| SDL_GPU_SHADERFORMAT_SPIRV
#endif
#ifdef HAS_DXIL
	| SDL_GPU_SHADERFORMAT_DXIL
#endif
;

// 填写这个设备使用的格式和对应的代码。
static bool select_shader(SDL_GPUDevice *device, ShaderName name, SDL_GPUShaderCreateInfo *info) {
	SDL_GPUShaderFormat formats = SDL_GetGPUShaderFormats(device) & SHADER_FORMATS;
	info->entrypoint = "main";
	ShaderCode code = {0};
#ifdef SDL_PLATFORM_APPLE
	// Metal 的全部函数在同一份源码里，用名称区分。
	static const char *const entry_points[SHADER_NAME_COUNT] = {
		"vs_view", "fs_view", "vs_view_shadow", "fs_view_shadow", "vs_text",
		"fs_text", "fs_image", "vs_group", "fs_group", "fs_present"
	};
	if (formats & SDL_GPU_SHADERFORMAT_MSL) {
		info->format = SDL_GPU_SHADERFORMAT_MSL;
		info->entrypoint = entry_points[name];
		code = (ShaderCode){view_shader_metal, sizeof view_shader_metal};
	}
#endif
#ifdef HAS_SPIRV
	static const ShaderCode spirv[SHADER_NAME_COUNT] = SHADER_CODES(spirv);
	if (!code.code && formats & SDL_GPU_SHADERFORMAT_SPIRV) {
		info->format = SDL_GPU_SHADERFORMAT_SPIRV;
		code = spirv[name];
	}
#endif
#ifdef HAS_DXIL
	static const ShaderCode dxil[SHADER_NAME_COUNT] = SHADER_CODES(dxil);
	if (!code.code && formats & SDL_GPU_SHADERFORMAT_DXIL) {
		info->format = SDL_GPU_SHADERFORMAT_DXIL;
		code = dxil[name];
	}
#endif
	info->code = code.code;
	info->code_size = code.size;
	return code.code || SDL_SetError("GPU device does not support any embedded shader format");
}

static SDL_GPUShader *create_shader(SDL_GPUDevice *device, ShaderName name, SDL_GPUShaderStage stage, Uint32 samplers) {
	SDL_GPUShaderCreateInfo info = {0};
	if (!select_shader(device, name, &info)) return NULL;
	info.stage = stage;
	info.num_samplers = samplers;

	// 顶点阶段为 ScreenUniform 和实例数据，片段阶段为 FrameUniform、圆角遮罩和渐变。
	info.num_uniform_buffers = 1;
	info.num_storage_buffers = stage == SDL_GPU_SHADERSTAGE_VERTEX ? 1 : 2;
	return SDL_CreateGPUShader(device, &info);
}

static inline SDL_GPUGraphicsPipeline *make_ui_pipline(
	SDL_GPUDevice *device,
	SDL_GPUTextureFormat format,
	ShaderName vertex, ShaderName fragment, Uint32 samplers, bool additive
) {
	SDL_GPUShader *vs = create_shader(device, vertex, SDL_GPU_SHADERSTAGE_VERTEX, 0);
	if (!vs) return NULL;

	SDL_GPUShader *fs = create_shader(device, fragment, SDL_GPU_SHADERSTAGE_FRAGMENT, samplers);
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
	if (additive) {
		target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
		target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
	}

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

// 为指定的输出格式创建全部管线。present 不为 NULL 时同时创建输出到窗口的管线。
static bool load_pipelines(
	SDL_GPUDevice *device, SDL_GPUTextureFormat format,
	SDL_GPUGraphicsPipeline *pipelines[DRAW_KIND_COUNT], SDL_GPUGraphicsPipeline **present
) {
	static const struct { ShaderName vertex, fragment; Uint32 samplers; } shaders[DRAW_KIND_COUNT] = {
		[DRAW_VIEW] = {VS_VIEW, FS_VIEW, 0},
		[DRAW_VIEW_ADD] = {VS_VIEW, FS_VIEW, 0},
		[DRAW_SHADOW] = {VS_VIEW_SHADOW, FS_VIEW_SHADOW, 0},
		[DRAW_TEXT] = {VS_TEXT, FS_TEXT, 1},
		[DRAW_TEXT_ADD] = {VS_TEXT, FS_TEXT, 1},
		[DRAW_IMAGE] = {VS_TEXT, FS_IMAGE, 1},
		[DRAW_IMAGE_ADD] = {VS_TEXT, FS_IMAGE, 1},
		[DRAW_GROUP] = {VS_GROUP, FS_GROUP, 1}
	};
	if (format == SDL_GPU_TEXTUREFORMAT_INVALID) return false;
	bool ok = true;
	for (int i = 0; ok && i < DRAW_KIND_COUNT; i++) {
		pipelines[i] = make_ui_pipline(device, format,
			shaders[i].vertex, shaders[i].fragment, shaders[i].samplers,
			i == DRAW_VIEW_ADD || i == DRAW_TEXT_ADD || i == DRAW_IMAGE_ADD);
		ok = pipelines[i] != NULL;
	}
	if (ok && present) {
		*present = make_ui_pipline(device, format, VS_GROUP, FS_PRESENT, 1, false);
		ok = *present != NULL;
	}
	for (int i = 0; !ok && i < DRAW_KIND_COUNT; i++) {
		if (pipelines[i]) SDL_ReleaseGPUGraphicsPipeline(device, pipelines[i]);
		pipelines[i] = NULL;
	}
	return ok;
}

Renderer *renderer_create(void) {
	return SDL_calloc(1, sizeof(Renderer));
}

// 需要上传的一类数据，以及它对应的 GPU 缓冲区。
typedef struct {
	SDL_GPUBuffer **buffer;
	Uint32 *capacity;
	bool *dirty;
	const void *data;
	Uint32 count;
	size_t stride;
} Upload;

enum { UPLOAD_COUNT = 5 };

static void get_uploads(Renderer *r, Upload uploads[UPLOAD_COUNT]) {
	const RenderList *list = &r->list;
	uploads[0] = (Upload){&r->view_buffer, &r->view_capacity, &r->view_dirty,
		r->views, r->view_count, sizeof(ViewInstance)};
	uploads[1] = (Upload){&r->shadow_buffer, &r->shadow_capacity, &r->shadow_dirty,
		r->shadows, r->shadow_count, sizeof(ShadowInstance)};
	uploads[2] = (Upload){&r->text_buffer, &r->text_capacity, &r->text_dirty,
		list->vertices, list->vertex_count, sizeof(TextVertex)};
	uploads[3] = (Upload){&r->clip_buffer, &r->clip_capacity, &r->clip_dirty,
		list->clips, list->clip_count, sizeof(ClipMask)};
	uploads[4] = (Upload){&r->gradient_buffer, &r->gradient_capacity, &r->gradient_dirty,
		list->gradients, list->gradient_count, sizeof(GradientData)};
}

// 先创建全部新资源，全部成功后才替换旧资源。
static bool ensure_capacity(Renderer *r) {
	Upload uploads[UPLOAD_COUNT];
	get_uploads(r, uploads);
	Uint64 capacities[UPLOAD_COUNT], total = 0;
	bool enough = true;
	for (int i = 0; i < UPLOAD_COUNT; i++) {
		capacities[i] = *uploads[i].capacity ? *uploads[i].capacity : 1024;
		while (capacities[i] < uploads[i].count) capacities[i] *= 2;
		total += capacities[i] * uploads[i].stride;
		if (capacities[i] != *uploads[i].capacity) enough = false;
	}
	if (enough) return true;
	if (total > UINT32_MAX) return SDL_SetError("UI upload exceeds SDL buffer size");

	SDL_GPUBuffer *buffers[UPLOAD_COUNT] = {0};
	for (int i = 0; i < UPLOAD_COUNT; i++) {
		if (capacities[i] == *uploads[i].capacity) continue;
		buffers[i] = SDL_CreateGPUBuffer(r->device, &(SDL_GPUBufferCreateInfo){
			.usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,
			.size = (Uint32)(capacities[i] * uploads[i].stride)
		});
		if (!buffers[i]) goto fail;
	}
	SDL_GPUTransferBuffer *transfer = SDL_CreateGPUTransferBuffer(r->device,
		&(SDL_GPUTransferBufferCreateInfo){
			.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = (Uint32)total
		});
	if (!transfer) goto fail;

	for (int i = 0; i < UPLOAD_COUNT; i++) {
		if (!buffers[i]) continue;
		if (*uploads[i].buffer) SDL_ReleaseGPUBuffer(r->device, *uploads[i].buffer);
		*uploads[i].buffer = buffers[i];
		*uploads[i].capacity = (Uint32)capacities[i];
		*uploads[i].dirty = true;
	}
	if (r->transfer_buffer) SDL_ReleaseGPUTransferBuffer(r->device, r->transfer_buffer);
	r->transfer_buffer = transfer;
	return true;

fail:
	for (int i = 0; i < UPLOAD_COUNT; i++) {
		if (buffers[i]) SDL_ReleaseGPUBuffer(r->device, buffers[i]);
	}
	return false;
}

static TTF_TextEngine *create_text_engine(SDL_GPUDevice *device) {
	SDL_PropertiesID props = SDL_CreateProperties();
	SDL_SetPointerProperty(props, TTF_PROP_GPU_TEXT_ENGINE_DEVICE, device);
	SDL_SetNumberProperty(props, TTF_PROP_GPU_TEXT_ENGINE_ATLAS_TEXTURE_SIZE, TEXT_ATLAS_SIZE);
	TTF_TextEngine *engine = TTF_CreateGPUTextEngineWithProperties(props);
	SDL_DestroyProperties(props);
	return engine;
}

bool renderer_init(Renderer *renderer, SDL_Window *window) {
	if (!window || !renderer) {
		return SDL_SetError("Can not initialize renderer, window or renderer is NULL");
	}

	// 1. create gpu device
	renderer->device = SDL_CreateGPUDevice(SHADER_FORMATS, GPU_DEBUG, NULL);
	if (!renderer->device) {
		return false;
	}

	// 2. bind the gpu deivce to the window
	if (!SDL_ClaimWindowForGPUDevice(renderer->device, window)) {
		goto fail;
	}
	renderer->window = window;

	// 3. load shader and create gpu pipline
	if (!load_pipelines(renderer->device, SDL_GetGPUSwapchainTextureFormat(renderer->device, window),
			renderer->pipelines[0], NULL)) {
		goto fail;
	}
	renderer->headroom = 1.0f;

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
	renderer->text_engine = create_text_engine(renderer->device);
	if (!renderer->text_engine) {
		TTF_Quit();
		goto fail;
	}

	// 初始化和后续扩容共用同一条路径。
	if (!ensure_capacity(renderer)) goto fail;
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
	float weight; // 0 表示与 source 相同
	TTF_Font *font;
	struct RenderFont *chinese; // 用作后备的中文字体，几种粗细的英文共用
	bool used;
	struct RenderFont *next;
} RenderFont;

static void close_font(RenderFont *entry) {
	TTF_CloseFont(entry->font);
	SDL_free(entry);
}

static void clear_text_lines(RenderList *list) {
	for (Uint32 i = 0; i < list->line_count; i++)
		TTF_DestroyText(list->lines[i]);
	list->line_count = list->vertex_count = 0;
}

static void release_unused_fonts(Renderer *r, bool all) {
	// 粗细变化的途中，用过的档位保留到动画结束，改变方向时不必重新打开。
	bool blending = r->blending && !all;
	r->blending = false;
	for (RenderFont *entry = r->fonts; blending && entry; entry = entry->next) {
		if (entry->weight <= 0) continue;
		entry->used = true;
		if (entry->chinese) entry->chinese->used = true;
	}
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
	if (!blending && r->blend_engine) {
		TTF_DestroyGPUTextEngine(r->blend_engine);
		r->blend_engine = NULL;
	}
}

static RenderFont *find_font(Renderer *r, TTF_Font *source, float scale, float weight) {
	SDL_PropertiesID id = TTF_GetFontProperties(source);
	Uint32 generation = TTF_GetFontGeneration(source);
	for (RenderFont *entry = r->fonts; entry; entry = entry->next) {
		if (entry->source != id || entry->generation != generation || entry->scale != scale || entry->weight != weight) continue;
		entry->used = true;
		if (entry->chinese) entry->chinese->used = true;
		return entry;
	}
	return NULL;
}

// 加入缓存，之后由 release_unused_fonts 关闭。
static void add_font(Renderer *r, RenderFont *entry, TTF_Font *source, float scale, float weight) {
	entry->source = TTF_GetFontProperties(source);
	entry->generation = TTF_GetFontGeneration(source);
	entry->scale = scale;
	entry->weight = weight;
	entry->used = true;
	entry->next = r->fonts;
	r->fonts = entry;
}

// 把中文字体作为 entry 的后备，几种粗细的英文共用一份：打开苹方需要十几毫秒和几十 MB 内存。
// 中文先加入缓存，会在使用它的英文之后关闭。
// weight 不为 0 时优先使用这种粗细，不是可变字体时仍为原来的粗细。
static bool add_chinese(Renderer *r, RenderFont *entry, const FontSet *set, float scale, float weight) {
	TTF_Font *source = set->fallbacks[0];
	if (!source) return true;
	if (weight > 0) {
		entry->chinese = find_font(r, source, scale, weight);
		RenderFont *step = entry->chinese ? NULL : SDL_calloc(1, sizeof *step);
		if (step) {
			step->font = font_set_open_weight(set, true, weight);
			if (step->font && TTF_SetFontSize(step->font, set->spec.size * scale)) {
				add_font(r, step, source, scale, weight);
				entry->chinese = step;
			} else {
				close_font(step);
			}
		}
		if (entry->chinese) return TTF_AddFallbackFont(entry->font, entry->chinese->font);
	}
	if (scale == 1) return TTF_AddFallbackFont(entry->font, source);
	entry->chinese = find_font(r, source, scale, 0);
	if (!entry->chinese) {
		RenderFont *copy = SDL_calloc(1, sizeof *copy);
		if (!copy) return false;
		copy->font = TTF_CopyFont(source);
		if (!copy->font || !TTF_SetFontSize(copy->font, set->spec.size * scale)) {
			close_font(copy);
			return false;
		}
		add_font(r, copy, source, scale, 0);
		entry->chinese = copy;
	}
	return TTF_AddFallbackFont(entry->font, entry->chinese->font);
}

// set 中英文字体的另一种粗细，不是可变字体时返回 NULL。
static RenderFont *get_step_font(Renderer *r, const FontSet *set, float scale, float weight) {
	RenderFont *entry = find_font(r, set->base, scale, weight);
	if (entry) return entry;
	entry = SDL_calloc(1, sizeof *entry);
	if (!entry) return NULL;
	entry->font = font_set_open_weight(set, false, weight);
	if (!entry->font || !TTF_SetFontSize(entry->font, set->spec.size * scale) || !add_chinese(r, entry, set, scale, weight)) {
		close_font(entry);
		return NULL;
	}
	add_font(r, entry, set->base, scale, weight);
	return entry;
}

bool renderer_get_blended_font(Renderer *r, TTF_Font *source, float scale, float weight, BlendedFont *result) {
	const FontSet *set = font_manager_find_set(source), *neighbors[2];
	if (!set) return SDL_SetError("Only system fonts can blend weights");
	if (r->device && !r->blend_engine) r->blend_engine = create_text_engine(r->device);
	if (r->device && !r->blend_engine) return false;
	r->blending = true;
	font_set_get_neighbors(set, weight, neighbors, &result->ratio);
	// 相邻两档的笔画只差零点几个像素，合成后看不出重影。档位固定，动画途中不必反复打开字体。
	const float step = 50;
	float low = SDL_max(step, SDL_floorf(weight / step) * step);
	result->step_ratio = SDL_clamp((weight - low) / step, 0.0f, 1.0f);
	bool stepped = true;
	for (int i = 0; i < 2; i++) {
		result->ends[i] = renderer_get_font(r, neighbors[i]->base, scale);
		if (!result->ends[i]) return false;
		result->weights[i] = font_get_weight(neighbors[i]->base);
		const RenderFont *entry = get_step_font(r, neighbors[i], scale, low + step * (float)i);
		result->steps[i] = entry ? entry->font : NULL;
		stepped = stepped && entry && entry->chinese && entry->chinese->weight > 0;
	}
	result->chinese_ratio = stepped ? result->step_ratio : result->ratio;
	if (!result->steps[0] || !result->steps[1]) {
		result->steps[0] = result->ends[0];
		result->steps[1] = result->ends[1];
		result->step_ratio = result->chinese_ratio = result->ratio;
	}
	return true;
}

TTF_Font *renderer_get_font(Renderer *r, TTF_Font *source, float scale) {
	if (scale == 1.0f) return source;
	if (!TTF_GetFontProperties(source)) return NULL;
	RenderFont *existing = find_font(r, source, scale, 0);
	if (existing) return existing->font;

	RenderFont *entry = SDL_calloc(1, sizeof *entry);
	if (!entry) return NULL;
	float size = TTF_GetFontSize(source) * scale;
	entry->font = TTF_CopyFont(source);
	if (!entry->font) goto fail;
	bool resized = TTF_FontIsScalable(source) ? TTF_SetFontSize(entry->font, size)
		: font_set_bitmap_height(entry->font, (float)TTF_GetFontAscent(source) * scale);
	if (!resized) goto fail;
	const FontSet *set = font_manager_find_set(source);
	if (set) {
		// emoji 由 Label 单独绘制，这里只需要中文。
		TTF_ClearFallbackFonts(entry->font);
		if (!add_chinese(r, entry, set, scale, 0)) goto fail;
	}
	add_font(r, entry, source, scale, 0);
	return entry->font;

fail:
	close_font(entry);
	return NULL;
}

// 按 surface 的属性 ID 缓存。ID 不会重复，释放后重用同一地址也不会误取旧纹理。
typedef struct RenderImage {
	SDL_PropertiesID source;
	RenderTexture texture;
	bool mask;
	bool deep;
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
			SDL_ReleaseGPUTexture(r->device, entry->texture.texture);
			SDL_free(entry);
		}
	}
}

static bool is_deep_color(SDL_PixelFormat format) {
	return SDL_ISPIXELFORMAT_FLOAT(format) || SDL_ISPIXELFORMAT_10BIT(format) ||
		(SDL_ISPIXELFORMAT_ARRAY(format) && SDL_PIXELTYPE(format) == SDL_PIXELTYPE_ARRAYU16);
}

// 转为上传用的格式并预乘 Alpha，避免缩放时透明像素的颜色渗到边缘。fs_image 采样后再还原。
// mask 为真时颜色改为白色，预乘后四个分量都等于不透明度。
static SDL_Surface *prepare_pixels(SDL_Surface *surface, bool mask) {
	if (mask) {
		SDL_Surface *pixels = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
		for (int y = 0; pixels && y < pixels->h; y++) {
			Uint8 *pixel = (Uint8 *)pixels->pixels + (size_t)y * (size_t)pixels->pitch;
			for (int x = 0; x < pixels->w; x++, pixel += 4) pixel[0] = pixel[1] = pixel[2] = pixel[3];
		}
		return pixels;
	}
	if (!is_deep_color(surface->format)) {
		SDL_Surface *pixels = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
		if (pixels && SDL_PremultiplySurfaceAlpha(pixels, false)) return pixels;
		SDL_DestroySurface(pixels);
		return NULL;
	}
	// 统一为半精度浮点，按 sRGB 曲线编码。传入原有属性以保留超过 1 的亮度。
	bool ready = surface->format == SDL_PIXELFORMAT_RGBA64_FLOAT &&
		SDL_GetSurfaceColorspace(surface) == SDL_COLORSPACE_SRGB;
	SDL_Surface *pixels = ready ? SDL_DuplicateSurface(surface) : SDL_ConvertSurfaceAndColorspace(
		surface, SDL_PIXELFORMAT_RGBA64_FLOAT, NULL, SDL_COLORSPACE_SRGB, SDL_GetSurfaceProperties(surface));
	if (!pixels) return NULL;
	for (int y = 0; y < pixels->h; y++) {
		_Float16 *pixel = (_Float16 *)((Uint8 *)pixels->pixels + (size_t)y * (size_t)pixels->pitch);
		for (int x = 0; x < pixels->w; x++, pixel += 4) {
			for (int i = 0; i < 3; i++) pixel[i] *= pixel[3];
		}
	}
	return pixels;
}

static SDL_GPUTexture *upload_texture(SDL_GPUDevice *device, SDL_Surface *surface, bool mask) {
	SDL_GPUTexture *texture = NULL;
	SDL_GPUTransferBuffer *transfer = NULL;
	bool ok = false;

	SDL_Surface *pixels = prepare_pixels(surface, mask);
	if (!pixels) goto done;

	Uint32 w = (Uint32)pixels->w, h = (Uint32)pixels->h;
	Uint32 size = (Uint32)pixels->pitch * h;
	SDL_GPUTextureCreateInfo info = {
		.type = SDL_GPU_TEXTURETYPE_2D,
		.format = pixels->format == SDL_PIXELFORMAT_RGBA64_FLOAT
			? SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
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
		.transfer_buffer = transfer, .rows_per_layer = h,
		.pixels_per_row = (Uint32)(pixels->pitch / SDL_BYTESPERPIXEL(pixels->format))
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

static RenderImage *find_image(Renderer *r, SDL_PropertiesID id, bool mask) {
	RenderImage *entry = r->images;
	while (entry && (entry->source != id || entry->mask != mask)) entry = entry->next;
	return entry;
}

void renderer_keep_texture(Renderer *r, SDL_Surface *surface) {
	for (int mask = 0; mask < 2; mask++) {
		RenderImage *entry = find_image(r, SDL_GetSurfaceProperties(surface), mask);
		if (entry) entry->used = true;
	}
}

static RenderImage *find_or_upload_image(Renderer *r, SDL_Surface *surface, bool mask) {
	SDL_PropertiesID id = SDL_GetSurfaceProperties(surface);
	if (!id) return NULL;
	RenderImage *existing = find_image(r, id, mask);
	if (existing) return existing;
	if (!r->device) {
		SDL_SetError("Image needs a GPU device");
		return NULL;
	}

	RenderImage *entry = SDL_calloc(1, sizeof *entry);
	if (!entry) return NULL;
	entry->texture.texture = upload_texture(r->device, surface, mask);
	if (!entry->texture.texture) {
		SDL_free(entry);
		return NULL;
	}
	entry->mask = mask;
	entry->deep = !mask && is_deep_color(surface->format);
	entry->texture.headroom = mask ? 1 : SDL_max(1.0f, SDL_GetFloatProperty(id, SDL_PROP_SURFACE_HDR_HEADROOM_FLOAT, 1.0f));
	entry->source = id;
	entry->next = r->images;
	r->images = entry;
	return entry;
}

bool renderer_get_texture(Renderer *r, SDL_Surface *surface, bool mask, RenderTexture *texture) {
	RenderImage *entry = find_or_upload_image(r, surface, mask);
	if (!entry) return false;
	entry->used = true;
	if (entry->deep) r->list.has_deep_color = true;
	*texture = entry->texture;
	return true;
}

// 离屏组使用的纹理。大小相同时跨帧复用，透明度动画不会反复分配。
typedef struct RenderTarget {
	SDL_GPUTexture *texture;
	int width, height;
	bool used;
	struct RenderTarget *next;
} RenderTarget;

static void release_unused_targets(Renderer *r, bool all) {
	RenderTarget **link = &r->targets;
	while (*link) {
		RenderTarget *entry = *link;
		if (!all && entry->used) {
			link = &entry->next;
		} else {
			*link = entry->next;
			SDL_ReleaseGPUTexture(r->device, entry->texture);
			SDL_free(entry);
		}
	}
}

static SDL_GPUTexture *acquire_target(Renderer *r, int width, int height) {
	for (RenderTarget *entry = r->targets; entry; entry = entry->next) {
		if (!entry->used && entry->width == width && entry->height == height) {
			entry->used = true;
			return entry->texture;
		}
	}
	RenderTarget *entry = SDL_calloc(1, sizeof *entry);
	if (!entry) return NULL;
	entry->texture = SDL_CreateGPUTexture(r->device, &(SDL_GPUTextureCreateInfo){
		.type = SDL_GPU_TEXTURETYPE_2D,
		.format = SDL_GetGPUSwapchainTextureFormat(r->device, r->window), // 与管线一致
		.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
		.width = (Uint32)width, .height = (Uint32)height,
		.layer_count_or_depth = 1, .num_levels = 1
	});
	if (!entry->texture) {
		SDL_free(entry);
		return NULL;
	}
	entry->width = width;
	entry->height = height;
	entry->used = true;
	entry->next = r->targets;
	r->targets = entry;
	return entry->texture;
}

bool renderer_prepare_groups(Renderer *r, const RenderFrame *frame) {
	const SDL_Rect *window = &frame->viewport;
	if (r->group_width != window->w || r->group_height != window->h) {
		r->group_width = window->w;
		r->group_height = window->h;
		r->groups_dirty = true;
	}
	if (!r->groups_dirty) return true;

	for (RenderTarget *entry = r->targets; entry; entry = entry->next) entry->used = false;
	for (Uint32 i = 0; i < r->list.group_count; i++) {
		RenderGroup *group = &r->list.groups[i];
		group->texture = NULL;
		// 旋转或缩放的内容已经在构建时限制在可见范围以内。
		if (group->in_transform) group->region = group->bounds;
		else if (!SDL_GetRectIntersection(&group->bounds, window, &group->region)) group->region = (SDL_Rect){0};
		if (SDL_RectEmpty(&group->region)) continue;
		group->texture = acquire_target(r, group->region.w, group->region.h);
		if (!group->texture) return false;
	}
	release_unused_targets(r, false);
	return true;
}

void renderer_deinit(Renderer *renderer) {
	if (!renderer) return;

	frame_clock_destroy(renderer->clock);
	clear_text_lines(&renderer->list);
	SDL_free(renderer->list.lines);
	SDL_free(renderer->list.vertices);
	release_unused_fonts(renderer, true);
	release_unused_images(renderer, true);
	release_unused_targets(renderer, true);
	if (renderer->text_engine) {
		TTF_DestroyGPUTextEngine(renderer->text_engine);
		TTF_Quit();
	}
	SDL_free(renderer->list.views);
	SDL_free(renderer->list.shadows);
	SDL_free(renderer->list.commands);
	SDL_free(renderer->list.clips);
	SDL_free(renderer->list.gradients);
	SDL_free(renderer->list.groups);

	SDL_GPUDevice *device = renderer->device;

	if (renderer->transfer_buffer) {
		SDL_ReleaseGPUTransferBuffer(device, renderer->transfer_buffer);
	}

	if (renderer->text_sampler) SDL_ReleaseGPUSampler(device, renderer->text_sampler);
	if (renderer->image_sampler) SDL_ReleaseGPUSampler(device, renderer->image_sampler);
	for (int i = 0; i < 2 * DRAW_KIND_COUNT; i++) {
		SDL_GPUGraphicsPipeline *pipeline = renderer->pipelines[i / DRAW_KIND_COUNT][i % DRAW_KIND_COUNT];
		if (pipeline) SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
	}
	if (renderer->present_pipeline) SDL_ReleaseGPUGraphicsPipeline(device, renderer->present_pipeline);
	if (renderer->canvas) SDL_ReleaseGPUTexture(device, renderer->canvas);
	if (renderer->text_buffer) SDL_ReleaseGPUBuffer(device, renderer->text_buffer);
	if (renderer->clip_buffer) SDL_ReleaseGPUBuffer(device, renderer->clip_buffer);
	if (renderer->gradient_buffer) SDL_ReleaseGPUBuffer(device, renderer->gradient_buffer);

	if (renderer->view_buffer)
		SDL_ReleaseGPUBuffer(device, renderer->view_buffer);

	if (renderer->shadow_buffer)
		SDL_ReleaseGPUBuffer(device, renderer->shadow_buffer);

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

// 将绘制范围计入正在构建的组，超出裁剪矩形的部分不可见，不计入。
static void extend_group(RenderList *list, SDL_Rect clip, SDL_FRect bounds) {
	if (!list->current_group) return;
	int x0 = (int)SDL_floorf(bounds.x), y0 = (int)SDL_floorf(bounds.y);
	SDL_Rect rect = {
		x0, y0,
		(int)SDL_ceilf(bounds.x + bounds.w) - x0,
		(int)SDL_ceilf(bounds.y + bounds.h) - y0
	};
	if (!SDL_GetRectIntersection(&rect, &clip, &rect)) return;
	RenderGroup *group = &list->groups[list->current_group - 1];
	SDL_Rect previous = group->bounds;
	SDL_GetRectUnion(&previous, &rect, &group->bounds);
}

bool render_list_append(RenderList *list, DrawCommand cmd, SDL_FRect bounds) {
	extend_group(list, cmd.clip, bounds);
	// 只有相邻且类型相同的实例才能合成一次 draw。
	if (list->command_count > list->merge_start && cmd.kind != DRAW_GROUP) {
		DrawCommand *last = &list->commands[list->command_count - 1];
		if (last->kind == cmd.kind && last->first + last->count == cmd.first &&
		    last->texture == cmd.texture && last->mask == cmd.mask &&
		    last->headroom == cmd.headroom &&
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
	ClipMask *clips = render_list_reserve(list->clips, list->clip_count + 1,
		&list->clip_capacity, sizeof(ClipMask));
	if (!clips) return false;
	list->clips = clips;
	mask.parent = *index;
	clips[list->clip_count++] = mask;
	*index = list->clip_count;
	return true;
}

Uint32 render_list_add_gradient(RenderList *list, const GradientData *gradient, const void *source) {
	if (list->gradient_count && list->last_gradient == source) return list->gradient_count;
	GradientData *gradients = render_list_reserve(list->gradients, list->gradient_count + 1,
		&list->gradient_capacity, sizeof(GradientData));
	if (!gradients) return 0;
	list->gradients = gradients;
	gradients[list->gradient_count++] = *gradient;
	list->last_gradient = source;
	return list->gradient_count;
}

bool render_list_begin_group(RenderList *list, RenderGroup group, SDL_Rect clip, Uint32 mask) {
	RenderGroup *groups = render_list_reserve(list->groups, list->group_count + 1,
		&list->group_capacity, sizeof(RenderGroup));
	if (!groups) return false;
	list->groups = groups;
	DrawCommand cmd = {
		.kind = DRAW_GROUP, .first = list->group_count, .count = 1, .clip = clip, .mask = mask
	};
	if (!render_list_append(list, cmd, (SDL_FRect){0})) return false;
	group.begin = group.end = list->command_count;
	group.parent = list->current_group;
	group.bounds = (SDL_Rect){0};
	group.texture = NULL;
	groups[list->group_count++] = group;
	list->current_group = list->group_count;
	return true;
}

void render_list_end_group(RenderList *list, const SDL_FRect *bounds) {
	RenderGroup *group = &list->groups[list->current_group - 1];
	group->end = list->merge_start = list->command_count;
	list->current_group = group->parent;
	// 外层组也要包含它。
	SDL_FRect own;
	SDL_RectToFRect(&group->bounds, &own);
	extend_group(list, list->commands[group->begin - 1].clip, bounds ? *bounds : own);
}

void renderer_reset_list(Renderer *r) {
	RenderList *list = &r->list;
	list->view_count = list->shadow_count = list->command_count = 0;
	list->gradient_count = 0;
	list->clip_count = list->group_count = list->current_group = list->merge_start = 0;
	list->has_deep_color = false;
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
	r->view_dirty = r->shadow_dirty = r->text_dirty = r->clip_dirty = r->gradient_dirty = r->groups_dirty = true;
}

// 根据画面内容切换输出模式，并读取屏幕当前的亮度范围。
static bool update_output(Renderer *r) {
	const SDL_GPUSwapchainComposition hdr = SDL_GPU_SWAPCHAINCOMPOSITION_HDR_EXTENDED_LINEAR;
	bool deep_color = r->list.has_deep_color && SDL_WindowSupportsGPUSwapchainComposition(r->device, r->window, hdr);
	if (deep_color != r->deep_color) {
		if (deep_color && !r->present_pipeline && !load_pipelines(r->device, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
				r->pipelines[1], &r->present_pipeline)) return false;
		if (!SDL_SetGPUSwapchainParameters(r->device, r->window,
				deep_color ? hdr : SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC)) return false;
		r->deep_color = deep_color;
		r->groups_dirty = true;
		release_unused_targets(r, true); // 格式已经改变
		if (r->canvas) SDL_ReleaseGPUTexture(r->device, r->canvas);
		r->canvas = NULL;
	}

	float headroom = 1.0f;
	if (deep_color) {
		headroom = SDL_GetFloatProperty(SDL_GetWindowProperties(r->window), SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 1.0f);
		headroom = SDL_max(headroom, 1.0f);
	}
	if (headroom != r->headroom) {
		r->headroom = headroom;
		r->groups_dirty = true; // 组内的图片需要按新的亮度范围重画
	}
	return true;
}

SDL_GPUTexture *renderer_get_canvas(Renderer *r, const RenderFrame *frame) {
	if (!r->deep_color) return frame->swapchain;
	int width = frame->viewport.w, height = frame->viewport.h;
	if (r->canvas && r->canvas_width == width && r->canvas_height == height) return r->canvas;
	if (r->canvas) SDL_ReleaseGPUTexture(r->device, r->canvas);
	r->canvas = SDL_CreateGPUTexture(r->device, &(SDL_GPUTextureCreateInfo){
		.type = SDL_GPU_TEXTURETYPE_2D,
		.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
		.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
		.width = (Uint32)width, .height = (Uint32)height,
		.layer_count_or_depth = 1, .num_levels = 1
	});
	r->canvas_width = width;
	r->canvas_height = height;
	return r->canvas;
}

bool renderer_present(Renderer *r, RenderFrame *frame) {
	if (!r->deep_color) return true;
	if (!renderer_begin_pass(frame, frame->swapchain, frame->viewport, 0, (SDL_FColor){0, 0, 0, 1})) return false;
	SDL_BindGPUGraphicsPipeline(frame->pass, r->present_pipeline);
	SDL_BindGPUVertexStorageBuffers(frame->pass, 0, &r->text_buffer, 1);
	SDL_BindGPUFragmentStorageBuffers(frame->pass, 0, (SDL_GPUBuffer *[]){r->clip_buffer, r->gradient_buffer}, 2);
	SDL_BindGPUFragmentSamplers(frame->pass, 0, &(SDL_GPUTextureSamplerBinding){r->canvas, r->text_sampler}, 1);
	SDL_DrawGPUPrimitives(frame->pass, 3, 1, 0, 0);
	renderer_end_pass(frame);
	return true;
}

bool renderer_handle_event(Renderer *r, const SDL_Event *event) {
	switch (event->type) {
		case SDL_EVENT_WINDOW_SHOWN:
		case SDL_EVENT_WINDOW_EXPOSED:
		case SDL_EVENT_WINDOW_RESTORED:
		case SDL_EVENT_WINDOW_RESIZED:
		case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
		case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
		case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
		case SDL_EVENT_WINDOW_HDR_STATE_CHANGED:
			return r && r->window && event->window.windowID == SDL_GetWindowID(r->window);
		default:
			return false;
	}
}

Uint64 renderer_wait_frame(Renderer *r, Uint64 next_update) {
	if (!r || !r->window) return SDL_GetTicksNS();
	if (r->animating) next_update = 0; // 刚开始的动画，view_update 还不知道
	r->animating = false;
	// 距离下次更新还早时先等待输入。提前约一帧醒来，再对齐到屏幕刷新。
	const Uint64 margin = SDL_MS_TO_NS(16);
	for (Uint64 now = SDL_GetTicksNS(); next_update > now && next_update - now > margin; now = SDL_GetTicksNS()) {
		// 每半秒检查一次，否则在终端按 Ctrl+C 时，要等到下一个输入才会退出。
		Uint64 remaining = SDL_NS_TO_MS(next_update - now - margin) + 1;
		if (SDL_WaitEventTimeout(NULL, (Sint32)SDL_min(remaining, (Uint64)500))) break;
	}
	if (!r->clock) r->clock = frame_clock_create();
	return frame_clock_wait(r->clock, r->window);
}

float renderer_get_scale(const Renderer *r) {
	float scale = r->window ? SDL_GetWindowDisplayScale(r->window) : 1;
	return scale > 0 ? scale : 1;
}

bool renderer_begin_frame(Renderer *r, RenderFrame *frame) {
	if (!frame) return SDL_SetError("Missing frame");
	*frame = (RenderFrame){0};
	if (!r || !r->device || !r->window) return SDL_SetError("Renderer not initialized");
	// 用布局的逻辑宽高计算 NDC，GPU 自动映射到交换链的实际像素。
	int w, h;
	if (!SDL_GetWindowSize(r->window, &w, &h)) return false;
	if (w <= 0 || h <= 0) return true;
	float density = SDL_GetWindowPixelDensity(r->window), unit = density > 0 ? renderer_get_scale(r) / density : 1;
	if ((r->view_count && !r->views) || (r->shadow_count && !r->shadows))
		return SDL_SetError("Missing UI instance data");
	if (!ensure_capacity(r) || !update_output(r)) return false;

	// 1. 依次写入有变化的数据。
	Upload uploads[UPLOAD_COUNT];
	get_uploads(r, uploads);
	Uint32 sizes[UPLOAD_COUNT], total = 0;
	for (int i = 0; i < UPLOAD_COUNT; i++) {
		sizes[i] = *uploads[i].dirty ? (Uint32)(uploads[i].count * uploads[i].stride) : 0;
		total += sizes[i];
	}
	if (total) {
		Uint8 *data = SDL_MapGPUTransferBuffer(r->device, r->transfer_buffer, true);
		if (!data) return false;
		for (int i = 0; i < UPLOAD_COUNT; i++) {
			if (sizes[i]) SDL_memcpy(data, uploads[i].data, sizes[i]);
			data += sizes[i];
		}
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
	if (total) {
		SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
		if (!copy) {
			// 已经取得交换链纹理，必须提交该命令缓冲区。
			SDL_SubmitGPUCommandBuffer(cmd);
			return false;
		}
		SDL_GPUTransferBufferLocation src = {r->transfer_buffer, 0};
		for (int i = 0; i < UPLOAD_COUNT; i++) {
			if (!sizes[i]) continue;
			SDL_GPUBufferRegion dst = {*uploads[i].buffer, 0, sizes[i]};
			SDL_UploadToGPUBuffer(copy, &src, &dst, true);
			src.offset += sizes[i];
		}
		SDL_EndGPUCopyPass(copy);
	}

	*frame = (RenderFrame){
		.cmd = cmd, .swapchain = texture, .width = (float)w / unit, .height = (float)h / unit,
		.viewport = {0, 0, (int)pixel_w, (int)pixel_h}
	};
	return true;
}

bool renderer_begin_pass(RenderFrame *frame, SDL_GPUTexture *target, SDL_Rect region, float scale, SDL_FColor clear) {
	SDL_GPUColorTargetInfo info = {
		.texture = target,
		.load_op = SDL_GPU_LOADOP_CLEAR,
		.store_op = SDL_GPU_STOREOP_STORE,
		.clear_color = clear,
		.cycle = target != frame->swapchain // 上一帧可能还在读取离屏纹理
	};
	frame->pass = SDL_BeginGPURenderPass(frame->cmd, &info, 1, NULL);
	if (!frame->pass) return false;
	frame->region = region;
	frame->unit = scale > 0 ? (SDL_FPoint){1 / scale, 1 / scale} : (SDL_FPoint){
		frame->width / (float)frame->viewport.w, frame->height / (float)frame->viewport.h
	};
	return true;
}

void renderer_end_pass(RenderFrame *frame) {
	SDL_EndGPURenderPass(frame->pass);
	frame->pass = NULL;
}

bool renderer_end_frame(Renderer *r, RenderFrame *frame, bool success) {
	if (!r || !frame || !frame->cmd) return SDL_SetError("No active frame");
	// 已经取得交换链纹理，即使绘制失败也必须提交。
	SDL_GPUCommandBuffer *cmd = frame->cmd;
	*frame = (RenderFrame){0};
	if (!SDL_SubmitGPUCommandBuffer(cmd) || !success) return false;
	r->view_dirty = r->shadow_dirty = r->text_dirty = r->clip_dirty = r->gradient_dirty = r->groups_dirty = false;
	return true;
}

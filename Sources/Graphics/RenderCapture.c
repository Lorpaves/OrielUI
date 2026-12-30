#include "RenderCapture.h"
#include "Foundation/math.h"
#include "RendererInternal.h"

enum { MAX_CAPTURE_SIZE = 16384 }; // Metal 和 D3D12 的纹理边长上限

Renderer *renderer_begin_capture(Renderer *r, int width, int height, float scale) {
	if (r->owner) r = r->owner;
	if (width <= 0 || height <= 0 || width > MAX_CAPTURE_SIZE || height > MAX_CAPTURE_SIZE) {
		SDL_SetError("Image size must be between 1 and %d pixels, got %d x %d", MAX_CAPTURE_SIZE, width, height);
		return NULL;
	}
	if (!r->device) {
		SDL_SetError("Renderer not initialized");
		return NULL;
	}
	if (!r->offscreen) {
		Renderer *offscreen = SDL_malloc(sizeof *offscreen);
		if (!offscreen) return NULL;
		if (!renderer_init_offscreen(offscreen, r)) {
			SDL_free(offscreen);
			return NULL;
		}
		r->offscreen = offscreen;
	}
	r->offscreen->output_width = width;
	r->offscreen->output_height = height;
	r->offscreen->output_scale = scale;
	return r->offscreen;
}

// 纹理中为预乘 Alpha，SDL_Surface 约定为非预乘。
static void unpremultiply(SDL_Surface *surface) {
	bool deep = surface->format == SDL_PIXELFORMAT_RGBA64_FLOAT;
	for (int y = 0; y < surface->h; y++) {
		Uint8 *row = (Uint8 *)surface->pixels + (size_t)y * (size_t)surface->pitch;
		Uint16 *half = (Uint16 *)row;
		for (int x = 0; x < surface->w; x++, row += 4, half += 4) {
			if (deep) {
				float alpha = half[3] == HALF_ONE ? 1 : half_to_float(half[3]);
				if (alpha <= 0 || alpha == 1) continue;
				for (int i = 0; i < 3; i++) half[i] = half_from_float(half_to_float(half[i]) / alpha);
			} else if (row[3] != 0 && row[3] != 255) {
				for (int i = 0; i < 3; i++) row[i] = (Uint8)SDL_min(255u, (row[i] * 255u + row[3] / 2u) / row[3]);
			}
		}
	}
}

// 从显卡读回。cmd 中已经画好 texture，之后会提交。
static SDL_Surface *read_texture(Renderer *r, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *texture, SDL_GPUTextureFormat format) {
	Uint32 width = (Uint32)r->output_width, height = (Uint32)r->output_height, stride = SDL_GPUTextureFormatTexelBlockSize(format);
	SDL_GPUTransferBuffer *buffer = SDL_CreateGPUTransferBuffer(r->device, &(SDL_GPUTransferBufferCreateInfo){
		.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = width * height * stride
	});
	SDL_GPUCopyPass *copy = buffer ? SDL_BeginGPUCopyPass(cmd) : NULL;
	if (copy) {
		SDL_DownloadFromGPUTexture(copy, &(SDL_GPUTextureRegion){.texture = texture, .w = width, .h = height, .d = 1},
			&(SDL_GPUTextureTransferInfo){.transfer_buffer = buffer});
		SDL_EndGPUCopyPass(copy);
	}
	SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
	bool ok = copy && fence && SDL_WaitForGPUFences(r->device, true, &fence, 1);
	if (fence) SDL_ReleaseGPUFence(r->device, fence);
	void *pixels = ok ? SDL_MapGPUTransferBuffer(r->device, buffer, false) : NULL;
	SDL_Surface *result = NULL;
	if (pixels) {
		SDL_Surface *raw = SDL_CreateSurfaceFrom((int)width, (int)height, SDL_GetPixelFormatFromGPUTextureFormat(format), pixels, (int)(width * stride));
		bool deep = format == RENDER_FLOAT_FORMAT;
		result = raw && deep ? SDL_DuplicateSurface(raw) : raw ? SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32) : NULL;
		SDL_DestroySurface(raw);
		SDL_UnmapGPUTransferBuffer(r->device, buffer);
	}
	if (buffer) SDL_ReleaseGPUTransferBuffer(r->device, buffer);
	return result;
}

SDL_Surface *renderer_finish_capture(Renderer *r) {
	// 有 HDR 或广色域的内容时使用浮点，图片中的数值与 image_load_file 的约定相同。
	SDL_GPUTextureFormat format = r->list.has_deep_color ? RENDER_FLOAT_FORMAT : r->shared->format;
	float headroom = 1;
	for (Uint32 i = 0; i < r->list.command_count; i++) headroom = SDL_max(headroom, r->list.commands[i].headroom);
	r->output = SDL_CreateGPUTexture(r->device, &(SDL_GPUTextureCreateInfo){
		.type = SDL_GPU_TEXTURETYPE_2D, .format = format, .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
		.width = (Uint32)r->output_width, .height = (Uint32)r->output_height, .layer_count_or_depth = 1, .num_levels = 1
	});
	SDL_Surface *surface = NULL;
	RenderFrame frame = {0};
	if (r->output && renderer_begin_frame(r, &frame) && frame.cmd) {
		if (renderer_draw_list(r, &frame)) surface = read_texture(r, frame.cmd, r->output, format);
		else renderer_end_frame(r, &frame, false);
	}
	if (surface) {
		unpremultiply(surface);
		SDL_SetSurfaceColorspace(surface, SDL_COLORSPACE_SRGB);
		if (format == RENDER_FLOAT_FORMAT) SDL_SetFloatProperty(SDL_GetSurfaceProperties(surface), SDL_PROP_SURFACE_HDR_HEADROOM_FLOAT, headroom);
	}
	if (r->output) SDL_ReleaseGPUTexture(r->device, r->output);
	r->output = NULL;
	renderer_reset_list(r);
	renderer_release_textures(r);
	return surface;
}

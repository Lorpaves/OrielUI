// Vulkan 和 D3D12 使用的着色器，与 view_shader_mac.metal 逐个对应，修改时两边要保持一致。
// 修改后运行 Sources/Graphics/Shaders/compile.sh 重新生成 view_shader_spirv.h 和 view_shader_dxil.h。
//
// 资源的编号遵循 SDL_GPU 的规定：顶点着色器的缓冲区在 space0，uniform 在 space1，
// 片段着色器的纹理和缓冲区在 space2，uniform 在 space3。
// 结构体里的 _pad 不能省略，HLSL 不会像 Metal 那样自动对齐。

struct ScreenUniform {
	float2 origin; // 当前渲染目标左上角的窗口坐标，与 View 布局使用同一单位
	float2 size;   // 当前渲染目标的逻辑尺寸
	uint first_instance; // 当前批次的起始实例或文字顶点
	uint _pad;
};

struct FrameUniform {
	float2 scale;          // 物理像素到逻辑坐标
	float2 origin;         // 当前渲染目标左上角在窗口中的位置，物理像素
	uint mask;             // 最内层遮罩
	float opacity;         // 离屏组的透明度
	float2 group_origin;   // 离屏组左上角在窗口中的位置，物理像素
	float content_headroom; // 图片最亮处是普通白色的多少倍
	float display_headroom; // 屏幕最亮能显示普通白色的多少倍
	float2 _pad;
};

struct ViewIn {
	float4 rect;           // x, y, w, h
	float4 color;          // 背景颜色 RGBA
	float4 corner_radius;  // 左上、右上、右下、左下
	float4 border_color;   // 边框颜色 RGBA
	float z;
	float border_width;
	float opacity;
	uint gradient;         // 渐变编号，从 1 开始，0 表示使用 color
};

struct ViewShadowIn {
	float4 rect;
	float blur_radius;
	float _pad0;
	float2 offset;
	float4 color;
	float opacity;
	float z;
	float2 _pad1;
	float4 corner_radius;
	float4 _pad2;
};

struct TextVertex {
	float2 pos;
	float2 uv;
	float4 color;
};

struct GradientData {
	float2 start;
	float2 end;
	uint radial;
	uint count;
	uint2 _pad;
	float positions[8];
	float4 colors[8];
};

// 圆角裁剪。直角裁剪由裁剪矩形完成，不经过着色器。
struct ClipMask {
	float4 rect;           // x, y, w, h
	float4 corner_radius;  // 左上、右上、右下、左下
	float inset;           // 从轮廓向内收缩的距离，即边框宽度
	uint parent;           // 外层遮罩，编号从 1 开始，0 表示没有
	uint2 _pad;
};

// MARK: ---Resources---
#ifdef VERTEX
cbuffer Screen : register(b0, space1) { ScreenUniform screen; };
#if defined(VS_VIEW)
StructuredBuffer<ViewIn> views : register(t0, space0);
#elif defined(VS_VIEW_SHADOW)
StructuredBuffer<ViewShadowIn> shadows : register(t0, space0);
#elif defined(VS_TEXT)
StructuredBuffer<TextVertex> vertices : register(t0, space0);
#endif
#else
cbuffer Frame : register(b0, space3) { FrameUniform frame; };
// 编号从纹理开始，接着是缓冲区。
#ifdef HAS_TEXTURE
Texture2D<float4> image : register(t0, space2);
SamplerState image_sampler : register(s0, space2);
StructuredBuffer<ClipMask> masks : register(t1, space2);
StructuredBuffer<GradientData> gradients : register(t2, space2);
#else
StructuredBuffer<ClipMask> masks : register(t0, space2);
StructuredBuffer<GradientData> gradients : register(t1, space2);
#endif
#endif

// MARK: ---Shapes---
float sd_rounded_box(float2 p, float2 half_size, float4 corner_radius) {
	float2 side = (p.x > 0.0) ? corner_radius.yz : corner_radius.xw; // x>0位于右边
	float r = (p.y > 0.0) ? side.y : side.x; // y>0位于下边
	r = clamp(r, 0.0, min(half_size.x, half_size.y)); // 限制圆角半径

	// 延长起弯区间，尽量保持原圆弧在 45° 处的位置。
	float limit = min(half_size.x, half_size.y);
	float R = min(1.42 * r, limit);
	float2 q = abs(p) - (half_size - R);

	// 直边、内部和零半径的直角仍用原来的距离公式。
	if (min(q.x, q.y) <= 0.0 || R <= 0.0) {
		return min(0.0, max(q.x, q.y)) + length(max(q, 0.0)) - R;
	}

	// 三次超椭圆：q.x³ + q.y³ = R³，与直边相接时曲率为 0。
	// 空间不足以延长时降低次数，仍经过原圆弧 45° 处的位置，半径等于边长一半时正好是半圆。
	bool cubic = 1.42 * r <= limit;
	float n = cubic ? 3.0 : -1.0 / log2(1.0 - 0.29289 * r / R);
	float2 a = cubic ? q * q : pow(q, n - 1.0);
	float L = pow(dot(a, q), 1.0 / n);

	// 用梯度长度校正轮廓附近的距离，让边框和阴影宽度更均匀。
	float g = length(a) / (cubic ? L * L : pow(L, n - 1.0));
	return (L - R) / lerp(1.0, g, smoothstep(0.0, R, L));
}

#ifndef VERTEX
// uv 为视图中的位置，(0, 0) 为左上角。pixel 用来产生抖动，消除大面积渐变中的色带。
float4 gradient_color(GradientData gradient, float2 uv, float2 pixel) {
	float2 axis = gradient.end - gradient.start;
	float t = gradient.radial
		? length((uv - gradient.start) / max(abs(axis), 0.0001))
		: dot(uv - gradient.start, axis) / max(dot(axis, axis), 0.0001);

	float4 color = gradient.colors[0];
	for (uint i = 1; i < gradient.count; i++) {
		float from = gradient.positions[i - 1], to = gradient.positions[i];
		// 两个位置相同时颜色直接切换。
		float amount = to > from ? saturate((t - from) / (to - from)) : (t >= to ? 1.0 : 0.0);
		color = lerp(color, gradient.colors[i], amount);
	}
	float noise = frac(52.9829189 * frac(dot(floor(pixel), float2(0.06711056, 0.00583715))));
	color.rgb += (noise - 0.5) / 255.0;
	return color;
}

// 扩展 sRGB：数值可以小于 0 或大于 1，曲线对称延伸。
float srgb_to_linear(float color) {
	float c = abs(color);
	return sign(color) * (c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4));
}

float3 srgb_to_linear(float3 c) {
	return float3(srgb_to_linear(c.r), srgb_to_linear(c.g), srgb_to_linear(c.b));
}

float linear_to_srgb(float color) {
	float c = abs(color);
	return sign(color) * (c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1.0 / 2.4) - 0.055);
}

float3 linear_to_srgb(float3 c) {
	return float3(linear_to_srgb(c.r), linear_to_srgb(c.g), linear_to_srgb(c.b));
}

// 图片比屏幕能显示的更亮时，平滑压缩亮部，中间调和暗部保持不变，不会直接截成一片白。
float3 tone_map(float3 color, float content, float display) {
	if (content <= display) return color;
	float3 light = srgb_to_linear(color);
	float peak = max(light.r, max(light.g, light.b));
	float knee = display * 0.6;
	if (peak <= knee) return color;
	float over = peak - knee;
	float mapped = knee + over / (1.0 + over * (1.0 / (display - knee) - 1.0 / (content - knee)));
	return linear_to_srgb(light * (mapped / peak));
}

// 返回当前像素在所有圆角区域内的覆盖率。
// 循环里不能使用 fwidth（D3D12 要求导数不在长度不定的循环中），改用固定的像素大小，
// 遮罩与像素网格平行，距离每像素变化 1 个像素，两者相同。
float clip_coverage(float2 pixel) {
	float2 p = (pixel + frame.origin) * frame.scale;
	float coverage = 1.0;
	for (uint i = frame.mask; i != 0; i = masks[i - 1].parent) {
		ClipMask mask = masks[i - 1];
		float2 half_size = mask.rect.zw * 0.5;
		float2 center = p - mask.rect.xy - half_size;
		float d = sd_rounded_box(center, half_size, mask.corner_radius) + mask.inset;
		// 与 fwidth 相同：横向和纵向相邻像素的差之和。
		float dx = sd_rounded_box(center + float2(frame.scale.x, 0.0), half_size, mask.corner_radius) + mask.inset - d;
		float dy = sd_rounded_box(center + float2(0.0, frame.scale.y), half_size, mask.corner_radius) + mask.inset - d;
		float aa = max((abs(dx) + abs(dy)) * 0.5, 0.0001);
		coverage *= 1.0 - smoothstep(-aa, aa, d);
	}
	return coverage;
}
#endif

// MARK: ---View---
struct ViewOut {
	float4 pos : SV_Position;
	float4 color : TEXCOORD0;
	float4 border_color : TEXCOORD1;
	float4 corner_radius : TEXCOORD2;
	float4 shape : TEXCOORD3; // 相对于视图中心的坐标，视图宽高的一半
	float2 border : TEXCOORD4; // 边框宽度，整体透明度
	nointerpolation uint gradient : TEXCOORD5;
};

#ifdef VS_VIEW
ViewOut main(uint vertex_idx : SV_VertexID, uint view_idx : SV_InstanceID) {
	static const float2 corners[6] = {
		float2(0, 0), float2(1, 0), float2(0, 1), float2(1, 0), float2(1, 1), float2(0, 1)
	};
	ViewIn view = views[screen.first_instance + view_idx];
	float2 size = view.rect.zw;
	float2 half_size = size * 0.5;
	// 顶点在窗口中的逻辑坐标
	float2 p = view.rect.xy + corners[vertex_idx] * size;
	float2 norm = (p - screen.origin) / screen.size;

	ViewOut result;
	result.pos = float4(2.0 * norm.x - 1.0, 1.0 - 2.0 * norm.y, view.z, 1.0);
	result.color = view.color;
	result.border_color = view.border_color;
	result.corner_radius = min(view.corner_radius, min(half_size.x, half_size.y));
	result.shape = float4((corners[vertex_idx] - 0.5) * size, half_size);
	result.border = float2(max(view.border_width, 0.0), view.opacity);
	result.gradient = view.gradient;
	return result;
}
#endif

#ifdef FS_VIEW
float4 main(ViewOut input) : SV_Target0 {
	float2 local_pos = input.shape.xy, half_size = input.shape.zw;
	float border_width = input.border.x, opacity = input.border.y;
	float coverage = clip_coverage(input.pos.xy);
	float d = sd_rounded_box(local_pos, half_size, input.corner_radius);
	float aa = max(fwidth(d) * 0.5, 0.0001);

	// don't draw anything if the pixel outside of the view
	if (d >= aa) discard;

	float outer = 1.0 - smoothstep(-aa, aa, d);
	float inner = 1.0 - smoothstep(-aa, aa, d + border_width);
	float border = outer - inner;

	float4 fill = input.color;
	if (input.gradient) {
		fill = gradient_color(gradients[input.gradient - 1], local_pos / (half_size * 2.0) + 0.5, input.pos.xy + frame.origin);
	}

	float border_alpha = input.border_color.a * border;
	float bg_alpha = fill.a * (outer - border_alpha);
	float alpha = bg_alpha + border_alpha;
	if (alpha <= 0.0 || opacity <= 0.0 || coverage <= 0.0) discard;

	float3 rgb = (fill.rgb * bg_alpha + input.border_color.rgb * border_alpha) / alpha;
	return float4(rgb, alpha * opacity * coverage);
}
#endif

// MARK: ---Shadow---
struct ViewShadowOut {
	float4 pos : SV_Position;
	float4 color : TEXCOORD0;
	float4 corner_radius : TEXCOORD1;
	float4 shape : TEXCOORD2; // 相对于视图中心的坐标，视图宽高的一半
	float2 blur : TEXCOORD3;  // 模糊半径，透明度
};

#ifdef VS_VIEW_SHADOW
ViewShadowOut main(uint vertex_idx : SV_VertexID, uint view_idx : SV_InstanceID) {
	static const float2 corners[6] = {
		float2(0, 0), float2(1, 0), float2(1, 1), float2(1, 1), float2(0, 1), float2(0, 0)
	};
	ViewShadowIn shadow = shadows[screen.first_instance + view_idx];
	float blur = shadow.blur_radius;
	float2 half_size = shadow.rect.zw * 0.5;
	float2 corner = corners[vertex_idx];
	float2 expand_origin = shadow.rect.xy + shadow.offset - blur;
	float2 expand_size = shadow.rect.zw + blur * 2.0;
	float2 ndc = (expand_origin + corner * expand_size - screen.origin) / screen.size * 2.0 - 1.0;

	ViewShadowOut result;
	result.pos = float4(ndc.x, -ndc.y, shadow.z, 1.0);
	result.color = shadow.color;
	result.corner_radius = min(shadow.corner_radius, min(half_size.x, half_size.y));
	result.shape = float4((corner - 0.5) * expand_size, half_size);
	result.blur = float2(max(blur, 1.0), shadow.opacity);
	return result;
}
#endif

#ifdef FS_VIEW_SHADOW
float4 main(ViewShadowOut input) : SV_Target0 {
	float d = sd_rounded_box(input.shape.xy, input.shape.zw, input.corner_radius);
	float alpha = 1.0 - smoothstep(-input.blur.x, input.blur.x, d);
	return float4(input.color.rgb, input.color.a * alpha * input.blur.y * clip_coverage(input.pos.xy));
}
#endif

// MARK: ---Text and Image---
struct TextOut {
	float4 pos : SV_Position;
	float2 uv : TEXCOORD0;
	float4 color : TEXCOORD1;
};

#ifdef VS_TEXT
TextOut main(uint vid : SV_VertexID) {
	TextVertex v = vertices[screen.first_instance + vid];
	float2 ndc = (v.pos - screen.origin) / screen.size * 2.0 - 1.0;
	TextOut result;
	result.pos = float4(ndc.x, -ndc.y, 0.0, 1.0);
	result.uv = v.uv;
	result.color = v.color;
	return result;
}
#endif

#ifdef FS_TEXT
float4 main(TextOut input) : SV_Target0 {
	// 普通字形的 RGB 为白色，Alpha 表示覆盖率。彩色字形保留图集原色。
	float4 color = image.Sample(image_sampler, input.uv) * input.color;
	color.a *= clip_coverage(input.pos.xy);
	return color;
}
#endif

#ifdef FS_IMAGE
float4 main(TextOut input) : SV_Target0 {
	// 纹理为预乘 Alpha，过滤后还原，以便与其他内容使用同一种混合方式。
	float4 color = image.Sample(image_sampler, input.uv);
	if (color.a > 0.0) color.rgb /= color.a;
	color.rgb = tone_map(color.rgb, frame.content_headroom, frame.display_headroom);
	color *= input.color;
	color.a *= clip_coverage(input.pos.xy);
	return color;
}
#endif

// MARK: ---Group---
// 离屏组覆盖整个视口，实际范围由裁剪矩形限定。
#ifdef VS_GROUP
float4 main(uint vid : SV_VertexID) : SV_Position {
	static const float2 corners[3] = {float2(-1, -1), float2(3, -1), float2(-1, 3)};
	return float4(corners[vid], 0.0, 1.0);
}
#endif

#ifdef FS_GROUP
float4 main(float4 pos : SV_Position) : SV_Target0 {
	// 离屏纹理与窗口像素一一对应，直接读取，不需要过滤。内容为预乘 Alpha。
	float4 color = image.Load(int3(int2(pos.xy + frame.origin - frame.group_origin), 0));
	if (color.a > 0.0) color.rgb /= color.a;
	color.a *= frame.opacity * clip_coverage(pos.xy);
	return color;
}
#endif

// 把浮点画布转换为线性亮度，输出到 HDR 窗口。
#ifdef FS_PRESENT
float4 main(float4 pos : SV_Position) : SV_Target0 {
	return float4(srgb_to_linear(image.Load(int3(int2(pos.xy), 0)).rgb), 1.0);
}
#endif

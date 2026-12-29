#include <metal_stdlib>
using namespace metal;


struct ScreenUniform {
	float2 origin; // 当前渲染目标左上角的窗口坐标，与 View 布局使用同一单位
	float2 size;   // 当前渲染目标的逻辑尺寸
	uint first_instance; // 当前批次的起始实例或文字顶点
	uint _pad;
};

struct ViewIn {
	float4 rect;           // x, y, w, h
	float4 color;          // 背景颜色 RGBA
	float4 corner_radius;  // 左上、右上、右下、左下
	float4 border_color;   // 边框颜色 RGBA

	float z;               // 深度
	float border_width;    // 边框宽度
	float opacity;         // 整体透明度
	uint gradient;         // 渐变编号，从 1 开始，0 表示使用 color
};
struct ViewOut {
	float4 pos [[position]]; // 裁剪空间坐标
	float4 color;            // 背景颜色
	float4 border_color;     // 边框颜色
	float4 corner_radius;    // 左上、右上、右下、左下

	float2 local_pos;        // 相对于视图中心的坐标
	float2 half_size;        // 视图宽高的一半

	float border_width;      // 边框宽度
	float opacity;           // 整体透明度
	uint gradient [[flat]];
};

// 渐变，坐标相对于视图大小。
struct GradientData {
	float2 start;
	float2 end;
	uint radial;
	uint count;
	uint2 _pad;
	float positions[8];
	float4 colors[8];
};
static_assert(sizeof(GradientData) == 192, "GradientData layout");

// uv 为视图中的位置，(0, 0) 为左上角。pixel 用来产生抖动，消除大面积渐变中的色带。
float4 gradient_color(const device GradientData &gradient, float2 uv, float2 pixel) {
	float2 axis = gradient.end - gradient.start;
	float t = gradient.radial
		? length((uv - gradient.start) / max(abs(axis), 0.0001))
		: dot(uv - gradient.start, axis) / max(dot(axis, axis), 0.0001);

	float4 color = gradient.colors[0];
	for (uint i = 1; i < gradient.count; i++) {
		float from = gradient.positions[i - 1], to = gradient.positions[i];
		// 两个位置相同时颜色直接切换。
		float amount = to > from ? saturate((t - from) / (to - from)) : float(t >= to);
		color = mix(color, gradient.colors[i], amount);
	}
	float noise = fract(52.9829189 * fract(dot(floor(pixel), float2(0.06711056, 0.00583715))));
	color.rgb += (noise - 0.5) / 255.0;
	return color;
}

float sd_rounded_box(float2 p, float2 half_size, float4 corner_radius) {
	float2 side = (p.x > 0.0) ? corner_radius.yz : corner_radius.xw; // x>0位于右边
	float r = (p.y > 0.0) ? side.y : side.x; // y>0位于下边
	r = clamp(r, 0.0, min(half_size.x, half_size.y)); // 限制圆角半径

	// 延长起弯区间，尽量保持原圆弧在 45° 处的位置。
	float limit = min(half_size.x, half_size.y);
	float R = min(1.42f * r, limit);
	float2 q = abs(p) - (half_size - R);

	// 直边、内部和零半径的直角仍用原来的距离公式。
	if (min(q.x, q.y) <= 0.0f || R <= 0.0f) {
		return min(0.0f, max(q.x, q.y)) + length(max(q, 0.0f)) - R;
	}

	// 三次超椭圆：q.x³ + q.y³ = R³，与直边相接时曲率为 0。
	// 空间不足以延长时降低次数，仍经过原圆弧 45° 处的位置，半径等于边长一半时正好是半圆。
	float n = 1.42f * r > limit ? -1.0f / log2(1.0f - 0.29289f * r / R) : 3.0f;
	float2 a = n == 3.0f ? q * q : pow(q, n - 1.0f);
	float L = pow(dot(a, q), 1.0f / n);

	// 用梯度长度校正轮廓附近的距离，让边框和阴影宽度更均匀。
	float g = length(a) / (n == 3.0f ? L * L : pow(L, n - 1.0f));
	return (L - R) / mix(1.0f, g, smoothstep(0.0f, R, L));
}

// 圆角裁剪。直角裁剪由裁剪矩形完成，不经过着色器。
struct ClipMask {
	float4 rect;           // x, y, w, h
	float4 corner_radius;  // 左上、右上、右下、左下
	float inset;           // 从轮廓向内收缩的距离，即边框宽度
	uint parent;           // 外层遮罩，编号从 1 开始，0 表示没有
	uint2 _pad;
};
static_assert(sizeof(ClipMask) == 48, "ClipMask layout");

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
static_assert(sizeof(FrameUniform) == 48, "FrameUniform layout");

// 扩展 sRGB：数值可以小于 0 或大于 1，曲线对称延伸。
float3 srgb_to_linear(float3 color) {
	float3 c = abs(color);
	return sign(color) * select(pow((c + 0.055) / 1.055, 2.4), c / 12.92, c <= 0.04045);
}

float3 linear_to_srgb(float3 color) {
	float3 c = abs(color);
	return sign(color) * select(1.055 * pow(c, 1.0 / 2.4) - 0.055, c * 12.92, c <= 0.0031308);
}

// 图片比屏幕能显示的更亮时，平滑压缩亮部，中间调和暗部保持不变，不会直接截成一片白。
float3 tone_map(float3 color, float content, float display) {
	if (content <= display) return color;
	float3 light = srgb_to_linear(color);
	float peak = max3(light.r, light.g, light.b);
	float knee = display * 0.6;
	if (peak <= knee) return color;
	float over = peak - knee;
	float mapped = knee + over / (1.0 + over * (1.0 / (display - knee) - 1.0 / (content - knee)));
	return linear_to_srgb(light * (mapped / peak));
}

// 返回当前像素在所有圆角区域内的覆盖率。含 fwidth，需在 discard 之前调用。
float clip_coverage(float2 pixel, constant FrameUniform &frame, const device ClipMask *masks) {
	float2 p = (pixel + frame.origin) * frame.scale;
	float coverage = 1.0;
	for (uint i = frame.mask; i != 0; i = masks[i - 1].parent) {
		ClipMask mask = masks[i - 1];
		float2 half_size = mask.rect.zw * 0.5;
		float d = sd_rounded_box(p - mask.rect.xy - half_size, half_size, mask.corner_radius) + mask.inset;
		float aa = max(fwidth(d) * 0.5, 0.0001);
		coverage *= 1.0 - smoothstep(-aa, aa, d);
	}
	return coverage;
}

// vertex shader for view geometry
vertex ViewOut vs_view(
	uint vertex_idx [[ vertex_id ]],
	uint view_idx [[ instance_id ]],
	constant ScreenUniform &screen [[ buffer(0) ]],
	const device ViewIn *views [[ buffer(1) ]]
) {
	// the rect's vertex location, two triangle
	const float2 corners[6] = {
		{0, 0}, {1, 0}, {0, 1},
		{1, 0}, {1, 1}, {0, 1}
	};
	ViewIn view = views[screen.first_instance + view_idx];
	float2 size = view.rect.zw;
	float2 half_size = size * 0.5;
	// 顶点在窗口中的逻辑坐标
	float2 p = view.rect.xy + corners[vertex_idx] * size;

	float2 norm = (p - screen.origin) / screen.size;
	float2 ndc = float2(2.0 * norm.x - 1.0, 1.0 - 2.0 * norm.y);
	ViewOut out;
	out.pos = float4(ndc, view.z, 1.0);
	out.color = view.color;
	out.local_pos = (corners[vertex_idx] - 0.5) * size;
	out.half_size = half_size;
	float l = min(half_size.x, half_size.y);
	out.corner_radius = min(view.corner_radius, l);

	out.border_color = view.border_color;
	out.border_width = max(view.border_width, 0.0);
	out.opacity = view.opacity;
	out.gradient = view.gradient;
	return out;
}
// fragment shader for view geometry
fragment float4 fs_view(
	ViewOut in [[stage_in]],
	constant FrameUniform &frame [[buffer(0)]],
	const device ClipMask *masks [[buffer(1)]],
	const device GradientData *gradients [[buffer(2)]]
) {
	float coverage = clip_coverage(in.pos.xy, frame, masks);
	float d = sd_rounded_box(in.local_pos, in.half_size, in.corner_radius);
	float aa = max(fwidth(d) * 0.5, 0.0001);
	
	// don't draw anything if the pixel outside of the view
	if (d >= aa) {
		discard_fragment();
	}

	float outer = 1.0 - smoothstep(-aa, aa, d);
	float inner = 1.0 - smoothstep(-aa, aa, d + in.border_width);
	float border = outer - inner;

	float4 fill = in.color;
	if (in.gradient) {
		fill = gradient_color(gradients[in.gradient - 1], in.local_pos / (in.half_size * 2.0) + 0.5, in.pos.xy + frame.origin);
	}

	float border_alpha = in.border_color.a * border;
	float bg_alpha = fill.a * (outer - border_alpha);

	float alpha = bg_alpha + border_alpha;

	if (alpha <= 0.0 || in.opacity <= 0.0 || coverage <= 0.0) {
		discard_fragment();
	}

	float3 rgb = (fill.rgb * bg_alpha + in.border_color.rgb * border_alpha) / alpha;
	return float4(rgb, alpha * in.opacity * coverage);
}

struct ViewShadowIn {
	float4 rect;
	float blur_radius;
	float2 offset;
	float4 color;
	float opacity; 
	float z;
	float4 corner_radius;
	float _pad;
};

struct ViewShadowOut {
	float4 pos [[position]];
	float4 color;
	float2 local_pos;
	float2 half_size;
	float4 corner_radius;
	float blur_radius;
	float opacity;
	float2 _pad;
};

vertex ViewShadowOut vs_view_shadow(
    uint vertex_idx [[vertex_id]],
    uint view_idx [[instance_id]],
    constant ScreenUniform &screen [[buffer(0)]],
    const device ViewShadowIn *shadows [[buffer(1)]]
) {
    const float2 corners[6] = {
        {0, 0}, {1, 0}, {1, 1},
        {1, 1}, {0, 1}, {0, 0}
    };

    ViewShadowIn view_shadow = shadows[screen.first_instance + view_idx];

    float blur = view_shadow.blur_radius;
    float2 half_size = view_shadow.rect.zw * 0.5;

    float2 corner = corners[vertex_idx];

    float2 expand_origin = view_shadow.rect.xy
                         + view_shadow.offset
                         - float2(blur, blur);

    float2 expand_size = view_shadow.rect.zw
                       + float2(blur * 2.0, blur * 2.0);

    float2 px = expand_origin + corner * expand_size;

    float2 ndc = (px - screen.origin) / screen.size * 2.0 - 1.0;
    ndc.y = -ndc.y;

    ViewShadowOut out;

    out.pos = float4(ndc, view_shadow.z, 1.0);
    out.color = view_shadow.color;

    out.local_pos = (corner - 0.5) * expand_size;
    out.half_size = half_size;

    out.corner_radius = min(
        view_shadow.corner_radius,
        min(half_size.x, half_size.y)
    );

    out.blur_radius = max(blur, 1.0);
    out.opacity = view_shadow.opacity;

    return out;
}

fragment float4 fs_view_shadow(
    ViewShadowOut in [[stage_in]],
    constant FrameUniform &frame [[buffer(0)]],
    const device ClipMask *masks [[buffer(1)]]
) {
    float d = sd_rounded_box(
        in.local_pos,
        in.half_size,
        in.corner_radius
    );

    float alpha = 1.0 - smoothstep(
        -in.blur_radius,
         in.blur_radius,
         d
    );

    return float4(
        in.color.rgb,
        in.color.a * alpha * in.opacity * clip_coverage(in.pos.xy, frame, masks)
    );
}

struct TextVertex {
	float2 pos;
	float2 uv;
	float4 color;
};

struct TextOut {
	float4 pos [[position]];
	float2 uv;
	float4 color;
};

vertex TextOut vs_text(
	uint vid [[vertex_id]],
	constant ScreenUniform &screen [[buffer(0)]],
	const device TextVertex *vertices [[buffer(1)]]
) {
	TextVertex v = vertices[screen.first_instance + vid];
	float2 ndc = (v.pos - screen.origin) / screen.size * 2.0f - 1.0f;
	ndc.y = -ndc.y;
	return {float4(ndc, 0.0f, 1.0f), v.uv, v.color};
}

fragment float4 fs_text(
	TextOut in [[stage_in]],
	constant FrameUniform &frame [[buffer(0)]],
	const device ClipMask *masks [[buffer(1)]],
	texture2d<float> atlas [[texture(0)]],
	sampler text_sampler [[sampler(0)]]
) {
	// 普通字形的 RGB 为白色，Alpha 表示覆盖率。彩色字形保留图集原色。
	float4 color = atlas.sample(text_sampler, in.uv) * in.color;
	color.a *= clip_coverage(in.pos.xy, frame, masks);
	return color;
}

fragment float4 fs_image(
	TextOut in [[stage_in]],
	constant FrameUniform &frame [[buffer(0)]],
	const device ClipMask *masks [[buffer(1)]],
	texture2d<float> image [[texture(0)]],
	sampler image_sampler [[sampler(0)]]
) {
	// 纹理为预乘 Alpha，过滤后还原，以便与其他内容使用同一种混合方式。
	float4 color = image.sample(image_sampler, in.uv);
	if (color.a > 0.0) color.rgb /= color.a;
	color.rgb = tone_map(color.rgb, frame.content_headroom, frame.display_headroom);
	color *= in.color;
	color.a *= clip_coverage(in.pos.xy, frame, masks);
	return color;
}

// 离屏组覆盖整个视口，实际范围由裁剪矩形限定。
vertex float4 vs_group(uint vid [[vertex_id]]) {
	const float2 corners[3] = {{-1, -1}, {3, -1}, {-1, 3}};
	return float4(corners[vid], 0.0, 1.0);
}

fragment float4 fs_group(
	float4 pos [[position]],
	constant FrameUniform &frame [[buffer(0)]],
	const device ClipMask *masks [[buffer(1)]],
	texture2d<float> group [[texture(0)]]
) {
	// 离屏纹理与窗口像素一一对应，直接读取，不需要过滤。内容为预乘 Alpha。
	float4 color = group.read(uint2(pos.xy + frame.origin - frame.group_origin));
	if (color.a > 0.0) color.rgb /= color.a;
	color.a *= frame.opacity * clip_coverage(pos.xy, frame, masks);
	return color;
}

// 把浮点画布转换为线性亮度，输出到 HDR 窗口。
fragment float4 fs_present(float4 pos [[position]], texture2d<float> canvas [[texture(0)]]) {
	return float4(srgb_to_linear(canvas.read(uint2(pos.xy)).rgb), 1.0);
}

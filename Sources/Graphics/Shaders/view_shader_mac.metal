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
	uint wide; // 颜色为 P3 的数值，插值之后再换到 sRGB
	uint _pad;
	float positions[8];
	float4 colors[8];
};
static_assert(sizeof(GradientData) == 192, "GradientData layout");

float sd_rounded_box(float2 p, float2 half_size, float4 corner_radius) {
	float2 side = (p.x > 0.0) ? corner_radius.yz : corner_radius.xw; // x>0位于右边
	float r = (p.y > 0.0) ? side.y : side.x; // y>0位于下边
	r = clamp(r, 0.0, min(half_size.x, half_size.y)); // 限制圆角半径

	// 连续圆角，与系统的 kCACornerCurveContinuous 相差不到半径的 0.4%：起弯的区间比普通圆弧长，与直边相接处没有突变。
	float limit = min(half_size.x, half_size.y);
	float R = min(1.245f * r, limit);
	float2 q = abs(p) - (half_size - R);

	// 直边、内部和零半径的直角仍用原来的距离公式。
	if (min(q.x, q.y) <= 0.0f || R <= 0.0f) {
		return min(0.0f, max(q.x, q.y)) + length(max(q, 0.0f)) - R;
	}

	// 超椭圆：q.xⁿ + q.yⁿ = Rⁿ，n 大于 2 时与直边相接处的曲率为 0。数值按 SwiftUI 的 RoundedRectangle(style: .continuous) 的曲线得到。
	// 空间不足以延长时降低次数，半径等于边长一半时正好是半圆。
	float n = 2.0f + 2.53f * (R / r - 1.0f);
	float2 a = pow(q, n - 1.0f);
	float L = pow(dot(a, q), 1.0f / n);

	// 用梯度长度校正轮廓附近的距离，让边框和阴影宽度更均匀。
	float g = length(a) / pow(L, n - 1.0f);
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
	float wide;            // 大于 0 时输出为浮点，保留 sRGB 以外的颜色
	float _pad;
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

float3 srgb_to_p3(float3 color) {
	float3 light = srgb_to_linear(color);
	return linear_to_srgb(saturate(float3(
		dot(light, float3(0.8224621, 0.1775380, 0.0)), dot(light, float3(0.0331941, 0.9668058, 0.0)),
		dot(light, float3(0.0170827, 0.0723974, 0.9105199)))));
}

float3 p3_to_srgb(float3 color, float keeps_wide) {
	float3 wide = srgb_to_linear(saturate(color));
	float3 light = float3(
		dot(wide, float3(1.2249401, -0.2249404, 0.0)), dot(wide, float3(-0.0420569, 1.0420571, 0.0)),
		dot(wide, float3(-0.0196376, -0.0786361, 1.0982735)));
	return linear_to_srgb(keeps_wide > 0.0 ? light : saturate(light));
}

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
	if (gradient.wide) color.rgb = p3_to_srgb(color.rgb, 1.0);
	float noise = fract(52.9829189 * fract(dot(floor(pixel), float2(0.06711056, 0.00583715))));
	color.rgb += (noise - 0.5) / 255.0;
	return color;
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
	float4 color = canvas.read(uint2(pos.xy)); // 预乘 Alpha，透出桌面的地方不是不透明的
	return float4(srgb_to_linear(color.rgb / max(color.a, 0.0001)), color.a);
}

struct GlassUniform {
	float4 tint;      // 盖在上面的颜色，已经换到 P3
	float saturation; // 饱和度，1 为不变
	float darkest, brightest;
	float prepares;   // 大于 0 时只把颜色换到 P3，在模糊之前使用。小于 0 时保留 sRGB 以外的颜色
};

// 毛玻璃。macOS 在屏幕的 P3 色域中模糊和调整颜色，这里相同，最后再换回 sRGB。
fragment float4 fs_glass(float4 pos [[position]], constant GlassUniform &glass [[buffer(0)]], texture2d<float> image [[texture(0)]]) {
	// 面板以外没有内容，除以 Alpha 就是只用面板以内的画面模糊的结果。
	float4 color = image.read(uint2(pos.xy));
	if (color.a > 0.0) color.rgb /= color.a;
	if (glass.prepares > 0.0) {
		float3 light = srgb_to_linear(color.rgb);
		float3 wide = float3(
			dot(light, float3(0.8224621, 0.1775380, 0.0)), dot(light, float3(0.0331941, 0.9668058, 0.0)),
			dot(light, float3(0.0170827, 0.0723974, 0.9105199)));
		return float4(linear_to_srgb(saturate(wide)), color.a);
	}
	// 依次提高饱和度、盖上颜色、限制亮度。
	float gray = dot(color.rgb, float3(0.2126, 0.7152, 0.0722));
	color.rgb = saturate(mix(float3(gray), color.rgb, glass.saturation));
	color.rgb = clamp(mix(color.rgb, glass.tint.rgb, glass.tint.a), glass.darkest, glass.brightest);
	float3 wide = srgb_to_linear(color.rgb);
	float3 light = float3(
		dot(wide, float3(1.2249401, -0.2249404, 0.0)), dot(wide, float3(-0.0420569, 1.0420571, 0.0)),
		dot(wide, float3(-0.0196376, -0.0786361, 1.0982735)));
	return float4(linear_to_srgb(glass.prepares < 0.0 ? light : saturate(light)), 1.0);
}

// 液态玻璃的参数，与 Renderer.h 中的 LiquidUniform 一致。
struct LiquidUniform {
	float4 rects[8];        // 每块玻璃的 x、y、w、h，逻辑坐标
	float4 radii[8];        // 圆角，左上、右上、右下、左下
	float4 press[8];        // 每块玻璃按下时的变化：光的中心，光的强度，整体变亮多少
	float4 tint;            // 染色，玻璃最亮的地方使用，a 为 0 时不染色
	float4 tint_low;        // 玻璃最暗的地方使用的颜色
	float4 capture;         // 取景的画面左上角的物理像素，以及 1 / 它的大小
	float count, smoothness, pixels, opacity; // 几块玻璃，相邻时融合的范围，每个逻辑单位的像素数，不透明度
	float refraction, height, blur_near, blur_far; // 折射的距离和范围，边缘和深处模糊的比例
	float depth, lighten, darken, frost;       // 多深算深处，以及三种与模糊画面混合的比例
	float black, white, saturation, dark;      // 亮度的范围，饱和度，是否为深色
	float fill, fill_opacity, frosted, highlight; // 盖上的灰色，色调的程度，高光的强度
	float lift, contrast, chroma;              // 高光怎样提亮：亮度加多少、乘多少，彩色乘多少
	float prepared;                            // 清楚的画面是否已经换到 P3
	float pressed;                             // 大于 0 时有按下的玻璃
	float thickness, damping;                  // 大块的玻璃为 1，小块为 0；亮的地方再压暗多少
	float rim_width, rim_threshold, rim_curve, rim_shade; // 外面一圈暗边：宽度，朝向左右多少时才有，过渡的快慢，压暗多少
	float _pad;
};

// 把两块玻璃连在一起。xy 为距离增加的方向，z 为到边缘的距离，里面为负数。range 为开始靠拢的距离。
// 边缘正对着时靠拢的范围最大，方向相同时为 0，所以重叠后不会比原来更大。
float3 join_glass(float3 a, float3 b, float range) {
	range *= 0.5 - 0.5 * dot(a.xy, b.xy) / max(length(a.xy) * length(b.xy), 0.0001);
	range = max(range, 0.0001);
	float difference = a.z - b.z, amount = max(range - abs(difference), 0.0) / range;
	return float3(mix(a.xy, b.xy, saturate(0.5 + 0.5 * difference / range)), min(a.z, b.z) - amount * amount * range * 0.25);
}

float3 liquid_distance(constant LiquidUniform &liquid, float2 p) {
	float3 result = float3(0.0, 0.0, 1e6);
	float tiny = 0.5 / liquid.pixels;
	for (int i = 0; i < int(liquid.count); i++) {
		float2 half_size = liquid.rects[i].zw * 0.5, q = p - liquid.rects[i].xy - half_size;
		float4 radii = liquid.radii[i];
		float3 shape = float3(
			sd_rounded_box(q + float2(tiny, 0.0), half_size, radii) - sd_rounded_box(q - float2(tiny, 0.0), half_size, radii),
			sd_rounded_box(q + float2(0.0, tiny), half_size, radii) - sd_rounded_box(q - float2(0.0, tiny), half_size, radii),
			sd_rounded_box(q, half_size, radii));
		if (i == 0) result = shape;
		else result = join_glass(result, shape, liquid.smoothness);
	}
	return result;
}

// 按下时的变化，依次为手指处的光和整体变亮多少。融合在一起的几块只改变按下的那一块，交界处平滑过渡。
float2 press_light(constant LiquidUniform &liquid, float2 p) {
	float distances[8], nearest = 1e6, total = 0.0;
	float2 sum = float2(0.0, 0.0);
	int i;
	for (i = 0; i < int(liquid.count); i++) {
		float4 rect = liquid.rects[i];
		distances[i] = sd_rounded_box(p - rect.xy - rect.zw * 0.5, rect.zw * 0.5, liquid.radii[i]);
		nearest = min(nearest, distances[i]);
	}
	for (i = 0; i < int(liquid.count); i++) {
		float away = distances[i] - nearest, weight = 1.0 / (4.0 + away * away);
		float4 press = liquid.press[i];
		sum += weight * float2(press.z * saturate(1.0 - length(p - press.xy) / 80.0), press.w);
		total += weight;
	}
	return sum / total;
}

// 液态玻璃，参数和算法与 NSGlassEffectView 一致，数值由实测得到。三张画面依次为：清楚的、略微模糊的、磨砂的。
// 清楚的一张可能还是 sRGB，其余已经换到 P3。
fragment float4 fs_liquid(
	TextOut in [[stage_in]],
	constant FrameUniform &frame [[buffer(0)]],
	constant LiquidUniform &liquid [[buffer(1)]],
	const device ClipMask *masks [[buffer(2)]],
	texture2d<float> image [[texture(0)]], texture2d<float> blurred [[texture(1)]], texture2d<float> frosted [[texture(2)]],
	sampler linear [[sampler(0)]]
) {
	float2 pixel = in.pos.xy + frame.origin;
	float2 p = pixel * frame.scale;
	float3 edge_distance = liquid_distance(liquid, p);
	float outside = edge_distance.z, sharpness = length(edge_distance.xy) * liquid.pixels; // 单独一块时为 1
	// 细颈处的距离变化得慢，换算之后边缘才和别处一样清楚。
	float border = liquid.count > 1.0 ? outside / clamp(sharpness, 0.3, 1.0) : outside;
	float coverage = saturate(0.5 - border * liquid.pixels), visible = liquid.opacity * clip_coverage(in.pos.xy, frame, masks);
	float outer = (1.0 - coverage) * saturate((liquid.rim_width - border) * liquid.pixels + 0.5);
	if (max(coverage, outer) * visible <= 0.0) discard_fragment();
	// 指向外面。细颈处两边的方向互相抵消，长度小于 1，所以几乎没有折射和高光，与系统相同。
	float2 normal = edge_distance.xy / max(length(edge_distance.xy), 0.0001) * (liquid.count > 1.0 ? min(sharpness, 1.0) : 1.0);
	float depth = max(-outside, 0.0);

	// 边缘像一圈圆形的透镜，离边缘越近，取的画面越靠里。
	float edge = 1.0 - saturate(depth / max(liquid.height, 0.0001));
	float2 moved = -normal * liquid.refraction * (1.0 - sqrt(max(1.0 - edge * edge, 0.0)));
	float2 uv = (pixel - liquid.capture.xy) * liquid.capture.zw, bent = uv + moved * liquid.pixels * liquid.capture.zw;
	float4 clear = image.sample(linear, bent), soft = blurred.sample(linear, bent), frost = frosted.sample(linear, uv);
	float3 color = clear.rgb / max(clear.a, 0.0001);
	if (liquid.prepared <= 0.0) color = srgb_to_p3(color);
	color = mix(color, soft.rgb / max(soft.a, 0.0001), mix(liquid.blur_near, liquid.blur_far, saturate(depth / liquid.depth)));
	// 模糊的画面没有折射。浅色时去掉暗的细节，深色时去掉亮的细节，文字才看得清。
	float3 plain = frost.rgb / max(frost.a, 0.0001);
	color = mix(color, max(color, plain), liquid.lighten);
	color = mix(color, min(color, plain), liquid.darken);
	color = mix(color, plain, liquid.frost);

	// 只压缩亮度的范围，彩色的部分单独改变饱和度。
	float light = dot(color, float3(0.2126, 0.7152, 0.0722)), curve = light;
	if (liquid.dark > 0.0) {
		float small = light * (0.997 - 0.3966 * light), large = light * (0.845 - light * (0.16 + 0.24 * light));
		curve = mix(small, large, liquid.thickness) * (1.0 - liquid.damping * light);
	} else if (liquid.dark == 0.0) {
		float high = max(light * 2.0 - 1.0, 0.0), small = light * (0.99 - 0.05 * light);
		float large = 0.0125 + light * 1.045 - high * high * 0.11 + liquid.frosted * liquid.frosted * 0.068 * (1.0 - light);
		curve = mix(small, large, liquid.thickness);
	}
	float strength = liquid.saturation * pow(min(curve / max(light, 0.0001), 1.0), 0.7);
	float level = mix(liquid.black, liquid.white, curve);
	color = mix((color - light) * strength + level, float3(liquid.fill), liquid.fill_opacity);
	// 染色仍然能看出后面的明暗。
	color = saturate(color);
	float shade = dot(color, float3(0.2126, 0.7152, 0.0722));
	color = saturate(mix(color, mix(liquid.tint_low.rgb, liquid.tint.rgb, shade), liquid.tint.a));

	if (liquid.pressed > 0.0) {
		float2 press = press_light(liquid, p);
		color = saturate(color + press.x * (1.0 - color) + press.y);
	}

	// 光从正上方和正下方照过来：最外面一圈很亮，再往里是淡淡的光晕，左右两侧没有。
	float angle = 1.0 - acos(saturate(abs(normal.y))) / 1.5707963;
	float halo = 1.0 - saturate(depth / 8.0), rim = saturate(saturate(1.3 - depth * 1.15) + 0.25 * halo * halo);
	float gray = dot(color, float3(0.2126, 0.7152, 0.0722));
	float3 bright = gray * liquid.contrast + (color - gray) * liquid.chroma + liquid.lift;
	color = saturate(color + (bright - color) * rim * angle * liquid.highlight);
	if (outer <= 0.0) return float4(p3_to_srgb(color, frame.wide), coverage * visible);

	// 外面一圈暗边，算法与系统的 KeyFillHighlight 相同：左右两侧的光各算一次再相加，后面越亮压暗得越少。
	float2 sides = outer * saturate((float2(normal.x, -normal.x) - liquid.rim_threshold) / (1.0 - liquid.rim_threshold));
	sides /= 1.0 + liquid.rim_curve * (1.0 - sides);
	float darkness = liquid.rim_shade * saturate(sides.x + sides.y);
	float4 beneath = image.sample(linear, uv, metal::level(0.0));
	float3 behind = beneath.rgb / max(beneath.a, 0.0001);
	if (liquid.prepared <= 0.0) behind = srgb_to_p3(behind);
	float3 mixed = mix(behind, color, coverage);
	float3 dark = mixed * (1.0 - darkness * (3.0 - 2.0 * mixed));
	// 只盖住压暗的部分，下面已经画好的阴影仍然能看到。
	float rest = (1.0 - coverage) * (1.0 - darkness * (3.0 - 2.0 * min(mixed.r, min(mixed.g, mixed.b))));
	float3 added = max(p3_to_srgb(dark, frame.wide) - p3_to_srgb(behind, frame.wide) * rest, 0.0);
	return float4(added / max(1.0 - rest, 0.0001), (1.0 - rest) * visible);
}

// 内阴影，使用 ViewIn：border_color 依次为横向、纵向的偏移和模糊的距离，画在边框以内。
fragment float4 fs_inner_shadow(
	ViewOut in [[stage_in]],
	constant FrameUniform &frame [[buffer(0)]],
	const device ClipMask *masks [[buffer(1)]]
) {
	float coverage = clip_coverage(in.pos.xy, frame, masks);
	float d = sd_rounded_box(in.local_pos, in.half_size, in.corner_radius) + in.border_width;
	float aa = max(fwidth(d) * 0.5, 0.0001), blur = max(in.border_color.z, aa);
	float hole = sd_rounded_box(in.local_pos - in.border_color.xy, in.half_size, in.corner_radius) + in.border_width;
	float alpha = smoothstep(-blur, blur, hole) * (1.0 - smoothstep(-aa, aa, d));
	return float4(in.color.rgb, in.color.a * alpha * in.opacity * coverage);
}

struct BlendUniform {
	float2 origin; // 后面的画面左上角的物理像素
	float mode;
	float _pad;
};

float blend_luma(float3 c) {
	return dot(c, float3(0.3, 0.59, 0.11));
}

float3 blend_set_luma(float3 c, float light) {
	c += light - blend_luma(c);
	float low = min(c.r, min(c.g, c.b)), high = max(c.r, max(c.g, c.b));
	if (low < 0.0) c = light + (c - light) * light / (light - low);
	if (high > 1.0) c = light + (c - light) * (1.0 - light) / (high - light);
	return c;
}

float blend_chroma(float3 c) {
	return max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
}

// 灰色没有色相，保持灰色。
float3 blend_set_chroma(float3 c, float chroma) {
	float range = blend_chroma(c);
	if (range < 0.006) return float3(0.0, 0.0, 0.0);
	return (c - min(c.r, min(c.g, c.b))) * chroma / range;
}

float3 blend_hard(float3 back, float3 front) {
	return mix(2.0 * back * front, 1.0 - 2.0 * (1.0 - back) * (1.0 - front), step(float3(0.5, 0.5, 0.5), front));
}

// mode 与 BlendMode 相同。
float3 blend_colors(int mode, float3 back, float3 front) {
	switch (mode) {
		case 1: return back * front;
		case 2: return back + front - back * front;
		case 3: return blend_hard(front, back);
		case 4: return min(back, front);
		case 5: return max(back, front);
		case 6: return min(back / max(1.0 - front, 0.0001), 1.0);
		case 7: return 1.0 - (1.0 - back) / max(front, 0.0001) - (1.0 - step(float3(0.0001, 0.0001, 0.0001), front)); // 可以小于 0，混合后再截断
		case 8: return (1.0 - 2.0 * front) * back * back + 2.0 * back * front;
		case 9: return blend_hard(back, front);
		case 10: return abs(back - front);
		case 11: return back + front - 2.0 * back * front;
		case 12: return blend_set_luma(blend_set_chroma(front, blend_chroma(back)), blend_luma(back));
		case 13: return blend_set_luma(blend_set_chroma(back, blend_chroma(front)), blend_luma(back));
		case 14: return blend_set_luma(front, blend_luma(back));
		case 15: return blend_set_luma(back, blend_luma(front));
		case 16: return back + front - 1.0;
		case 17: return back + front;
	}
	return front;
}

// 混合模式。group 为自己的内容，backdrop 为后面的画面，都与像素一一对应，为预乘 Alpha。
fragment float4 fs_blend(
	float4 pos [[position]],
	constant FrameUniform &frame [[buffer(0)]],
	constant BlendUniform &blend [[buffer(1)]],
	const device ClipMask *masks [[buffer(2)]],
	texture2d<float> group [[texture(0)]], texture2d<float> backdrop [[texture(1)]]
) {
	float4 front = group.read(uint2(pos.xy + frame.origin - frame.group_origin));
	float alpha = front.a * frame.opacity * clip_coverage(pos.xy, frame, masks);
	if (alpha <= 0.0) discard_fragment();
	front.rgb /= max(front.a, 0.0001);
	float4 back = backdrop.read(uint2(pos.xy + frame.origin - blend.origin));
	if (back.a <= 0.0) return float4(front.rgb, alpha);
	back.rgb /= back.a;
	// 系统在 P3 的数值上混合。
	float3 below = srgb_to_p3(back.rgb);
	float3 result = p3_to_srgb(mix(below, blend_colors(int(blend.mode), below, srgb_to_p3(front.rgb)), alpha), frame.wide);
	// 输出后还会按不透明度与画面混合，反推出颜色，让最后正好是 result。颜色超出范围时提高不透明度。
	float3 change = result - back.rgb;
	float3 needed = max(change / max(1.0 - back.rgb, 0.0001), -change / max(back.rgb, 0.0001));
	alpha = saturate(max(alpha, max(needed.r, max(needed.g, needed.b))));
	return float4(back.rgb + change / alpha, alpha);
}

struct FilterUniform {
	float4 rows[3]; // 依次为结果的红、绿、蓝，每行为原来的红、绿、蓝各占多少，以及增加的数值
	float opacity;
	float _pad[3];
};

// 滤镜。image 为画完的内容，可能已经模糊过，为预乘 Alpha。
fragment float4 fs_filter(
	TextOut in [[stage_in]],
	constant FilterUniform &effect [[buffer(1)]],
	texture2d<float> image [[texture(0)]],
	sampler image_sampler [[sampler(0)]]
) {
	float4 color = image.sample(image_sampler, in.uv);
	if (color.a > 0.0) color.rgb /= color.a;
	// HDR 和广色域的内容可以超出 0–1。
	float brightest = max(1.0, max(color.r, max(color.g, color.b))), darkest = min(0.0, min(color.r, min(color.g, color.b)));
	float4 source = float4(color.rgb, 1.0);
	color.rgb = clamp(float3(dot(effect.rows[0], source), dot(effect.rows[1], source), dot(effect.rows[2], source)), darkest, brightest);
	return float4(color.rgb, color.a * effect.opacity);
}

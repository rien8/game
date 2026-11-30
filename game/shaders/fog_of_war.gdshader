shader_type canvas_item;
render_mode unshaded;

// P4.2 战争迷雾材质。
//
// 迷雾底图：GDScript 生成的 192×192 RGBA Image —— RGB 为玄墨 #121417，
// A 为 0（玩家聚落可见）… 180（未见区域），Sprite2D 放大 8 倍铺满地图。
// 本 Shader 只做：纸纹 / 雾缘墨迹抖动 + 统一的 u_strength 整体浓淡（UI 可调）。
uniform vec4 u_fog_color : source_color = vec4(0.0706, 0.0784, 0.0902, 1.0);
uniform float u_strength = 1.0;
uniform vec2 u_map_size = vec2(192.0, 192.0);
uniform float u_tile_px = 8.0;

float hash21(vec2 p) {
	p = fract(p * vec2(123.34, 456.21));
	p += dot(p, p + 45.32);
	return fract(p.x * p.y);
}

float value_noise(vec2 p) {
	vec2 i = floor(p);
	vec2 f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	float a = hash21(i);
	float b = hash21(i + vec2(1.0, 0.0));
	float c = hash21(i + vec2(0.0, 1.0));
	float d = hash21(i + vec2(1.0, 1.0));
	return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

void fragment() {
	vec4 tex = texture(TEXTURE, UV);
	float alpha = tex.a * u_strength;

	vec2 px = UV * u_map_size * u_tile_px;
	float grain = value_noise(px * 1.15) - 0.5;
	float fiber = sin(px.x * 0.42 + value_noise(px * 0.11) * 6.0) * 0.012;

	// 可见区（alpha≈0）保持完全透明；雾区混入玄墨与纸纹，避免死黑。
	vec3 col = mix(u_fog_color.rgb, tex.rgb, 0.35) + vec3(grain * 0.020 + fiber);
	alpha *= 0.985 + grain * 0.10;

	COLOR = vec4(clamp(col, vec3(0.0), vec3(1.0)), clamp(alpha, 0.0, 0.86));
}

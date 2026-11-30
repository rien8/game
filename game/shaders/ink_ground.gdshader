shader_type canvas_item;
render_mode unshaded;

// P4.2 水墨大地图地面材质。
//
// 分工：
//   * 底图（TEXTURE）：GDScript 按 6 类 biome + 灵脉 / 焦土标志上色得到的 192×192
//     调色板 Image（每格 1 texel），由 Sprite2D 放大 8 倍 = 1536px 地图；
//   * 本 Shader：墨晕柔边（消除 8px 硬格）+ 宣纸颗粒 / 纤维 + 灵气（qi）与煞气
//     （blight）半透明着色。u_field_tex 也是 192×192：R=qi/100、G=blight/100、
//     B=灵脉、A=焦土。
uniform sampler2D u_field_tex : filter_linear, repeat_disable;
uniform vec2 u_map_size = vec2(192.0, 192.0);
uniform float u_tile_px = 8.0;
uniform float u_qi_strength = 0.18;
uniform float u_blight_strength = 0.34;
uniform float u_paper_strength = 1.0;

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
	vec2 texel = 1.0 / u_map_size;

	// 墨迹边界扰动：按格子坐标扭曲采样，把 8px 方块边界揉成不规则墨线。
	vec2 tile_coord = UV * u_map_size;
	float jitter_x = (value_noise(tile_coord * 0.55) - 0.5) * 0.85;
	float jitter_y = (value_noise(tile_coord * 0.55 + vec2(17.3, 5.7)) - 0.5) * 0.85;
	vec2 uv_j = (tile_coord + vec2(jitter_x, jitter_y)) / u_map_size;
	vec4 base_tex = texture(TEXTURE, uv_j);

	// 墨晕：四邻域轻微互渗，把 8px 的格子边溶成水墨晕染的边界。
	vec3 bleed = base_tex.rgb * 0.5;
	bleed += texture(TEXTURE, uv_j + vec2(texel.x * 0.7, 0.0)).rgb * 0.125;
	bleed += texture(TEXTURE, uv_j - vec2(texel.x * 0.7, 0.0)).rgb * 0.125;
	bleed += texture(TEXTURE, uv_j + vec2(0.0, texel.y * 0.7)).rgb * 0.125;
	bleed += texture(TEXTURE, uv_j - vec2(0.0, texel.y * 0.7)).rgb * 0.125;
	vec3 col = mix(base_tex.rgb, bleed, 0.45);

	// 灵气 / 煞气 / 灵脉 / 焦土着色。
	vec4 field = texture(u_field_tex, UV);
	float qi = field.r;
	float blight = field.g;
	float vein = field.b;
	float scorched = field.a;

	col = mix(col, vec3(0.306, 0.659, 0.561), qi * u_qi_strength);          // 翠玉青：灵气
	col = mix(col, vec3(0.784, 0.294, 0.192), blight * u_blight_strength * 0.55); // 朱砂：煞气
	col = mix(col, vec3(0.831, 0.706, 0.459), vein * 0.10);                 // 鎏金：灵脉
	col = mix(col, vec3(0.255, 0.157, 0.129), scorched * 0.20);             // 玄墨焦土

	// 宣纸颗粒：细 grain + 粗纸纹 + 纤维条纹。
	vec2 px = UV * u_map_size * u_tile_px;
	float fine = value_noise(px * 1.9) - 0.5;
	float coarse = value_noise(px * 0.33) - 0.5;
	float fiber = sin(px.x * 0.55 + coarse * 5.0) * 0.004;
	col += (fine * 0.030 + coarse * 0.055 + fiber) * u_paper_strength;

	// 地图边缘未装裱的宣纸暗角。
	float edge = smoothstep(0.0, 0.035, UV.x) * smoothstep(0.0, 0.035, UV.y)
		* smoothstep(0.0, 0.035, 1.0 - UV.x) * smoothstep(0.0, 0.035, 1.0 - UV.y);
	col *= mix(0.80, 1.0, edge);

	COLOR = vec4(clamp(col, vec3(0.0), vec3(1.0)), 1.0);
}

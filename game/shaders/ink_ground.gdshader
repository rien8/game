shader_type canvas_item;
render_mode unshaded;

// P4.2 水墨大地图地面材质（接入 512x512 无缝手绘水墨地表纹理）。
//
// 分工：
//   * 底图（TEXTURE）：192×192 控制图（TEXTURE_FILTER_NEAREST），每格 1 texel：
//       R = biome * 50 / 255（0 水域, 1 荒地, 2 草原, 3 富饶草地, 4 森林, 5 山脉）
//       G = scorch（0..1 煞气焦土混合权重）
//       B = moisture / tone（0..1 湿度与明暗微调）
//   * u_field_tex：192×192 场图（R=qi/100, G=blight/100, B=灵脉, A=焦土）。
//   * 本 Shader：水墨边界扰动 + 4 邻域平滑生态混合 + 512×512 无缝纹理平铺 +
//     水岸墨边 + 焦土混合 + 灵脉鎏金/灵气翠玉微光 + 宣纸颗粒与边缘暗角。
uniform sampler2D u_field_tex : filter_linear, repeat_disable;
uniform sampler2D u_tex_water : filter_linear_mipmap, repeat_enable;
uniform sampler2D u_tex_wasteland : filter_linear_mipmap, repeat_enable;
uniform sampler2D u_tex_plains : filter_linear_mipmap, repeat_enable;
uniform sampler2D u_tex_lush : filter_linear_mipmap, repeat_enable;
uniform sampler2D u_tex_blight : filter_linear_mipmap, repeat_enable;

uniform vec2 u_map_size = vec2(192.0, 192.0);
uniform float u_tile_px = 8.0;
uniform float u_tile_repeat = 24.0;
uniform float u_qi_strength = 0.12;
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

vec3 sample_biome_color(int b_id, vec2 world_uv, float moisture) {
	if (b_id == 0) {
		return texture(u_tex_water, world_uv * 1.15).rgb * 0.94;
	} else if (b_id == 1) {
		return texture(u_tex_wasteland, world_uv).rgb;
	} else if (b_id == 2) {
		return texture(u_tex_plains, world_uv).rgb;
	} else if (b_id == 3) {
		return texture(u_tex_lush, world_uv).rgb;
	} else if (b_id == 4) {
		// 森林底层：富饶草地略微压暗呈林下苔藓阴影
		return texture(u_tex_lush, world_uv * 1.05).rgb * vec3(0.70, 0.78, 0.66);
	} else {
		// 山脉底层：融合岩石黄土与深灰山脚阴影
		vec3 mcol = mix(
			texture(u_tex_wasteland, world_uv).rgb,
			texture(u_tex_plains, world_uv).rgb,
			0.35 + 0.25 * moisture
		);
		return mcol * vec3(0.62, 0.61, 0.58);
	}
}

void fragment() {
	vec2 tile_coord = UV * u_map_size;

	// 水墨边界扰动，彻底打破网格直线边缘
	float ink_jitter_x = (value_noise(tile_coord * 0.65) - 0.5) * 0.65;
	float ink_jitter_y = (value_noise(tile_coord * 0.65 + vec2(19.3, 7.1)) - 0.5) * 0.65;
	vec2 jittered = clamp(
		tile_coord + vec2(ink_jitter_x, ink_jitter_y) - vec2(0.5),
		vec2(0.0),
		u_map_size - vec2(1.001)
	);

	vec2 i0 = floor(jittered);
	vec2 f = fract(jittered);
	vec2 w_smooth = f * f * (3.0 - 2.0 * f);

	vec2 inv_sz = 1.0 / u_map_size;
	vec4 c00 = texture(TEXTURE, (i0 + vec2(0.5, 0.5)) * inv_sz);
	vec4 c10 = texture(TEXTURE, (i0 + vec2(1.5, 0.5)) * inv_sz);
	vec4 c01 = texture(TEXTURE, (i0 + vec2(0.5, 1.5)) * inv_sz);
	vec4 c11 = texture(TEXTURE, (i0 + vec2(1.5, 1.5)) * inv_sz);

	int b00 = int(round(c00.r * 255.0 / 50.0));
	int b10 = int(round(c10.r * 255.0 / 50.0));
	int b01 = int(round(c01.r * 255.0 / 50.0));
	int b11 = int(round(c11.r * 255.0 / 50.0));

	vec2 world_uv = tile_coord / u_tile_repeat;

	vec3 col00 = sample_biome_color(b00, world_uv, c00.b);
	vec3 col10 = sample_biome_color(b10, world_uv, c10.b);
	vec3 col01 = sample_biome_color(b01, world_uv, c01.b);
	vec3 col11 = sample_biome_color(b11, world_uv, c11.b);

	vec3 top = mix(col00, col10, w_smooth.x);
	vec3 bot = mix(col01, col11, w_smooth.x);
	vec3 col = mix(top, bot, w_smooth.y);

	// 水陆交界墨线岸边
	float w00 = b00 == 0 ? 1.0 : 0.0;
	float w10 = b10 == 0 ? 1.0 : 0.0;
	float w01 = b01 == 0 ? 1.0 : 0.0;
	float w11 = b11 == 0 ? 1.0 : 0.0;
	float water_w = mix(mix(w00, w10, w_smooth.x), mix(w01, w11, w_smooth.x), w_smooth.y);
	float shore = 4.0 * water_w * (1.0 - water_w);
	col *= (1.0 - shore * 0.22);

	// 煞气焦土混合（控制图 G 通道）
	float scorch = mix(mix(c00.g, c10.g, w_smooth.x), mix(c01.g, c11.g, w_smooth.x), w_smooth.y);
	if (scorch > 0.01) {
		vec3 blight_col = texture(u_tex_blight, world_uv * 1.1).rgb;
		col = mix(col, blight_col, clamp(scorch * 0.90, 0.0, 0.90));
	}

	// 宏观水墨浓淡起伏，消除大面积纹理重复感
	float macro_var = (value_noise(tile_coord * 0.08) - 0.5) * 0.055;
	col += macro_var;

	// 灵气与灵脉微光（u_field_tex: R=qi, G=blight, B=vein, A=scorched）
	vec4 field = texture(u_field_tex, UV);
	col = mix(col, vec3(0.306, 0.659, 0.561), field.r * u_qi_strength);
	col = mix(col, vec3(0.831, 0.706, 0.459), field.b * 0.14);

	// 宣纸微颗粒质感
	vec2 px = UV * u_map_size * u_tile_px;
	float fine = value_noise(px * 1.8) - 0.5;
	col += fine * 0.025 * u_paper_strength;

	// 地图边缘未装裱的宣纸暗角
	float edge = smoothstep(0.0, 0.035, UV.x) * smoothstep(0.0, 0.035, UV.y)
		* smoothstep(0.0, 0.035, 1.0 - UV.x) * smoothstep(0.0, 0.035, 1.0 - UV.y);
	col *= mix(0.84, 1.0, edge);

	COLOR = vec4(clamp(col, vec3(0.0), vec3(1.0)), 1.0);
}

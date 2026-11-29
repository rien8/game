shader_type canvas_item;

uniform sampler2D u_control_tex : filter_nearest, repeat_disable;
uniform sampler2D u_tex_water : filter_linear_mipmap, repeat_enable;
uniform sampler2D u_tex_wasteland : filter_linear_mipmap, repeat_enable;
uniform sampler2D u_tex_plains : filter_linear_mipmap, repeat_enable;
uniform sampler2D u_tex_lush : filter_linear_mipmap, repeat_enable;
uniform sampler2D u_tex_blight : filter_linear_mipmap, repeat_enable;

uniform vec2 u_map_size = vec2(128.0, 128.0);
uniform float u_tile_repeat = 24.0; // 每 N 格平铺一次 512px 无缝纹理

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

vec4 sample_biome_color(int b_id, vec2 world_uv, float moisture) {
	if (b_id == 0) {
		vec4 wcol = texture(u_tex_water, world_uv * 1.15);
		return vec4(wcol.rgb * 0.94, 1.0);
	} else if (b_id == 1) {
		return texture(u_tex_wasteland, world_uv);
	} else if (b_id == 2) {
		return texture(u_tex_plains, world_uv);
	} else if (b_id == 3) {
		return texture(u_tex_lush, world_uv);
	} else if (b_id == 4) {
		// 森林底层：富饶草地略微压暗呈林下苔藓阴影
		vec4 fcol = texture(u_tex_lush, world_uv);
		return vec4(fcol.rgb * vec3(0.76, 0.82, 0.72), 1.0);
	} else {
		// 山脉底层：融合岩石黄土与深灰山脚阴影
		vec4 mcol = mix(texture(u_tex_wasteland, world_uv), texture(u_tex_plains, world_uv), 0.35 + 0.2 * moisture);
		return vec4(mcol.rgb * vec3(0.66, 0.65, 0.62), 1.0);
	}
}

void fragment() {
	vec2 tile_coord = UV * u_map_size;
	// 水墨边界扰动，彻底打破网格直线边缘
	float ink_jitter_x = (value_noise(tile_coord * 0.65) - 0.5) * 0.65;
	float ink_jitter_y = (value_noise(tile_coord * 0.65 + vec2(19.3, 7.1)) - 0.5) * 0.65;
	vec2 jittered = clamp(tile_coord + vec2(ink_jitter_x, ink_jitter_y) - vec2(0.5), vec2(0.0), u_map_size - vec2(1.001));

	vec2 i0 = floor(jittered);
	vec2 f = fract(jittered);
	vec2 w_smooth = f * f * (3.0 - 2.0 * f);

	vec2 inv_sz = 1.0 / u_map_size;
	vec4 c00 = texture(u_control_tex, (i0 + vec2(0.5, 0.5)) * inv_sz);
	vec4 c10 = texture(u_control_tex, (i0 + vec2(1.5, 0.5)) * inv_sz);
	vec4 c01 = texture(u_control_tex, (i0 + vec2(0.5, 1.5)) * inv_sz);
	vec4 c11 = texture(u_control_tex, (i0 + vec2(1.5, 1.5)) * inv_sz);

	int b00 = int(round(c00.r * 255.0 / 50.0));
	int b10 = int(round(c10.r * 255.0 / 50.0));
	int b01 = int(round(c01.r * 255.0 / 50.0));
	int b11 = int(round(c11.r * 255.0 / 50.0));

	vec2 world_uv = tile_coord / u_tile_repeat;

	vec4 col00 = sample_biome_color(b00, world_uv, c00.b);
	vec4 col10 = sample_biome_color(b10, world_uv, c10.b);
	vec4 col01 = sample_biome_color(b01, world_uv, c01.b);
	vec4 col11 = sample_biome_color(b11, world_uv, c11.b);

	vec4 top = mix(col00, col10, w_smooth.x);
	vec4 bot = mix(col01, col11, w_smooth.x);
	vec4 base_col = mix(top, bot, w_smooth.y);

	// 煞气焦土混合（G 通道）
	float scorch = mix(mix(c00.g, c10.g, w_smooth.x), mix(c01.g, c11.g, w_smooth.x), w_smooth.y);
	if (scorch > 0.01) {
		vec4 blight_col = texture(u_tex_blight, world_uv * 1.1);
		base_col = mix(base_col, blight_col, clamp(scorch * 0.92, 0.0, 0.92));
	}

	// 宣纸微颗粒质感
	float paper = (value_noise(tile_coord * 3.5) - 0.5) * 0.035;
	COLOR = vec4(clamp(base_col.rgb + paper, vec3(0.0), vec3(1.0)), 1.0);
}

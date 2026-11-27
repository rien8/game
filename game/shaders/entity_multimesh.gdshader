shader_type canvas_item;

uniform bool use_external_texture = false;
uniform int sheet_cols_frames = 4;
uniform int sheet_rows_per_variant = 4;
uniform float anim_fps = 6.0;
uniform float total_sheet_rows = 8.0;

varying vec4 v_custom;

void vertex() {
	v_custom = INSTANCE_CUSTOM;
}

float sd_box(vec2 p, vec2 b) {
	vec2 d = abs(p) - b;
	return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0);
}

void fragment() {
	float facing_idx = floor(v_custom.r * 4.0 + 0.5);
	float anim_state = floor(v_custom.g * 4.0 + 0.5);
	float type_idx = floor(v_custom.b * 8.0 + 0.5);
	float flags = floor(v_custom.a * 16.0 + 0.5);

	if (use_external_texture) {
		float col = (anim_state < 0.5) ? 0.0 : mod(floor(TIME * anim_fps), float(sheet_cols_frames));
		float variant_offset = 0.0;
		if (abs(type_idx - 1.0) < 0.5) {
			variant_offset = float(sheet_rows_per_variant);
		} else if (abs(type_idx - 3.0) < 0.5) {
			variant_offset = float(sheet_rows_per_variant);
		} else if (abs(type_idx - 4.0) < 0.5) {
			variant_offset = float(sheet_rows_per_variant * 2);
		}
		float row = variant_offset + clamp(facing_idx, 0.0, float(sheet_rows_per_variant - 1));
		vec2 cell_size = vec2(1.0 / float(sheet_cols_frames), 1.0 / max(total_sheet_rows, 1.0));
		vec2 atlas_uv = vec2(col, row) * cell_size + UV * cell_size;
		vec4 tex_col = texture(TEXTURE, atlas_uv);
		COLOR = tex_col * COLOR;
	} else {
		vec2 p = UV * 2.0 - 1.0;
		float dist = length(p);
		float alpha = 1.0;
		vec3 base_col = COLOR.rgb;

		if (type_idx < 0.5) {
			// 男性人族：圆角方棋子
			dist = sd_box(p, vec2(0.55, 0.55)) - 0.18;
			alpha = 1.0 - smoothstep(-0.04, 0.06, dist);
		} else if (type_idx < 1.5) {
			// 女性人族：圆润棋子
			dist = length(p) - 0.72;
			alpha = 1.0 - smoothstep(-0.04, 0.06, dist);
		} else if (type_idx < 2.5) {
			// 食草异兽：柔和菱形
			dist = (abs(p.x) + abs(p.y)) * 0.72 - 0.62;
			alpha = 1.0 - smoothstep(-0.04, 0.06, dist);
		} else if (type_idx < 3.5) {
			// 掠食凶兽：尖锐六角星芒
			float hex = max(abs(p.x) * 0.866 + abs(p.y) * 0.5, abs(p.y)) - 0.72;
			dist = hex;
			alpha = 1.0 - smoothstep(-0.04, 0.06, dist);
		} else {
			// 千年老妖：暗紫核心 + 脉冲血环
			float core = length(p) - 0.62;
			float pulse = 0.86 + 0.08 * sin(TIME * 5.0);
			float ring = abs(length(p) - pulse) - 0.08;
			alpha = max(1.0 - smoothstep(-0.04, 0.06, core), 0.85 * (1.0 - smoothstep(-0.02, 0.04, ring)));
			if (core > 0.0) {
				base_col = vec3(0.95, 0.16, 0.28);
			}
			dist = core;
		}

		// 深色描边
		if (dist > -0.14 && dist < 0.06 && type_idx < 3.5) {
			base_col *= 0.35;
		}

		// 朝向高亮小尖角
		vec2 dir_vec = vec2(0.0, 1.0);
		if (abs(facing_idx - 1.0) < 0.5) {
			dir_vec = vec2(-1.0, 0.0);
		} else if (abs(facing_idx - 2.0) < 0.5) {
			dir_vec = vec2(1.0, 0.0);
		} else if (abs(facing_idx - 3.0) < 0.5) {
			dir_vec = vec2(0.0, -1.0);
		}
		if (length(p - dir_vec * 0.52) < 0.17 && alpha > 0.2) {
			base_col = mix(base_col, vec3(1.0, 0.98, 0.85), 0.85);
		}

		// 祭祀金色呼吸 / 战斗闪白
		if (abs(anim_state - 3.0) < 0.5) {
			float halo = abs(length(p) - 0.85) - 0.06;
			if (halo < 0.04) {
				base_col = vec3(1.0, 0.86, 0.30);
				alpha = max(alpha, 0.8);
			}
		} else if (abs(anim_state - 2.0) < 0.5) {
			base_col = mix(base_col, vec3(1.0), 0.25 + 0.2 * sin(TIME * 14.0));
		}

		// 特质微光（flags bit0: 御火）
		if (mod(flags, 2.0) >= 1.0 && dist < -0.25) {
			base_col = mix(base_col, vec3(1.0, 0.55, 0.15), 0.32);
		}

		COLOR = vec4(base_col, alpha * COLOR.a);
	}
}

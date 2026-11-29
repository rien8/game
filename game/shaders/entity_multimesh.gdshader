shader_type canvas_item;

uniform bool use_external_texture = false;
uniform int sheet_cols_frames = 4;
uniform int sheet_rows_per_variant = 4;
uniform float anim_fps = 6.0;
uniform float total_sheet_rows = 8.0;

varying vec4 v_custom;

void vertex() {
	v_custom = INSTANCE_CUSTOM;
	float action_type = floor(INSTANCE_CUSTOM.r * 8.0 + 0.5);
	float packed_gf = floor(INSTANCE_CUSTOM.g * 32.0 + 0.5);
	float type_idx = mod(packed_gf, 8.0);
	float phase = INSTANCE_CUSTOM.b * 6.2831853;
	float flags = floor(INSTANCE_CUSTOM.a * 16.0 + 0.5);

	// 仅非图腾柱实体执行程序化弹性颠簸
	if (flags < 15.5) {
		if (type_idx < 1.5) {
			float speed = 5.5;
			float amp = 1.0;
			if (abs(action_type - 2.0) < 0.5) {
				// Flee：高频惊慌抖动
				speed = 14.0;
				amp = 1.75;
			} else if (abs(action_type - 4.0) < 0.5) {
				// Ritual：舒缓虔诚摇曳
				speed = 3.2;
				amp = 0.65;
			} else if (abs(action_type - 5.0) < 0.5) {
				// Combat：急促战步
				speed = 10.5;
				amp = 1.35;
			} else if (abs(action_type - 1.0) < 0.5) {
				// Forage：轻快采集
				speed = 7.0;
				amp = 1.15;
			}
			VERTEX.y += sin(TIME * speed + phase) * amp;
		} else {
			float b_speed = (abs(action_type - 2.0) < 0.5) ? 9.5 : 4.8;
			VERTEX.y += sin(TIME * b_speed + phase) * 0.85;
		}
	}
}

float sd_box(vec2 p, vec2 b) {
	vec2 d = abs(p) - b;
	return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0);
}

void fragment() {
	float action_type = floor(v_custom.r * 8.0 + 0.5);
	float packed_gf = floor(v_custom.g * 32.0 + 0.5);
	float type_idx = mod(packed_gf, 8.0);
	float facing_idx = floor(packed_gf / 8.0);
	float phase = v_custom.b * 6.2831853;
	float flags = floor(v_custom.a * 16.0 + 0.5);

	if (use_external_texture) {
		float frame = mod(floor(TIME * anim_fps + phase), float(sheet_cols_frames));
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
		vec2 atlas_uv = vec2(frame, row) * cell_size + UV * cell_size;
		vec4 tex_col = texture(TEXTURE, atlas_uv);
		COLOR = tex_col * COLOR;
	} else {
		vec2 p = UV * 2.0 - 1.0;
		float dist = length(p);
		float alpha = 1.0;
		vec3 base_col = COLOR.rgb;

		if (type_idx < 0.5) {
			// 男性人族 / 图腾柱：圆角方棋子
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
			float pulse = 0.86 + 0.08 * sin(TIME * 5.0 + phase);
			float ring = abs(length(p) - pulse) - 0.08;
			alpha = max(1.0 - smoothstep(-0.04, 0.06, core), 0.85 * (1.0 - smoothstep(-0.02, 0.04, ring)));
			if (core > 0.0) {
				base_col = vec3(0.784, 0.294, 0.192); // #C84B31 印泥朱预警外环
			}
			dist = core;
		}

		// 深色描边
		if (dist > -0.14 && dist < 0.06 && type_idx < 3.5) {
			base_col *= 0.35;
		}

		// 朝向高亮小尖角（Left 已通过 Transform2D.scale.x = -1 水平翻转）
		vec2 dir_vec = vec2(0.0, 1.0);
		if (abs(facing_idx - 1.0) < 0.5 || abs(facing_idx - 2.0) < 0.5) {
			dir_vec = vec2(1.0, 0.0);
		} else if (abs(facing_idx - 3.0) < 0.5) {
			dir_vec = vec2(0.0, -1.0);
		}
		if (length(p - dir_vec * 0.52) < 0.17 && alpha > 0.2) {
			base_col = mix(base_col, vec3(1.0, 0.98, 0.85), 0.85);
		}

		// 行为微表现（人族 ActionType 0..5 / 异兽 BeastState 0..3）
		if (type_idx < 1.5) {
			if (abs(action_type - 4.0) < 0.5) {
				// Ritual：香槟金 (#D4B475) 微光呼吸环
				float halo = abs(length(p) - 0.85) - 0.06;
				if (halo < 0.04) {
					base_col = vec3(0.831, 0.706, 0.459);
					alpha = max(alpha, 0.82 * (0.75 + 0.25 * sin(TIME * 3.5 + phase)));
				}
			} else if (abs(action_type - 2.0) < 0.5) {
				// Flee：印泥朱 (#C84B31) 惊惶闪烁
				base_col = mix(base_col, vec3(0.784, 0.294, 0.192), 0.38 + 0.22 * sin(TIME * 14.0 + phase));
			} else if (abs(action_type - 5.0) < 0.5) {
				// Combat：战斗闪白
				base_col = mix(base_col, vec3(1.0), 0.25 + 0.2 * sin(TIME * 14.0 + phase));
			} else if (abs(action_type - 3.0) < 0.5) {
				// Reproduce：温润暖霞晕染
				base_col = mix(base_col, vec3(0.96, 0.68, 0.72), 0.24);
			} else if (abs(action_type - 1.0) < 0.5) {
				// Forage：青翠采集微芒
				base_col = mix(base_col, vec3(0.45, 0.88, 0.52), 0.18);
			}
		} else if (abs(action_type - 2.0) < 0.5) {
			// 异兽 Hunt：战斗闪红
			base_col = mix(base_col, vec3(0.95, 0.28, 0.22), 0.25 + 0.18 * sin(TIME * 12.0 + phase));
		}

		// 特质与神迹目睹高亮（flags bit0: 御火, bit3: 目睹神迹）
		if (flags < 15.5) {
			if (mod(flags, 2.0) >= 1.0 && dist < -0.25) {
				base_col = mix(base_col, vec3(1.0, 0.55, 0.15), 0.32);
			}
			if (mod(floor(flags / 8.0), 2.0) >= 1.0 && dist > -0.20 && dist < 0.05) {
				base_col = mix(base_col, vec3(0.831, 0.706, 0.459), 0.75);
			}
		}

		COLOR = vec4(base_col, alpha * COLOR.a);
	}
}

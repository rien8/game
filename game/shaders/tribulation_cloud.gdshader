shader_type canvas_item;
render_mode unshaded;

// P4.4 天罚「劫云」。
//
// 用法：FxLayer 在 TribulationBegun 时按事件 pos 生成一个 4×4 白贴图 Sprite2D
// （约 120~180px 的云团），本 Shader 画深紫 / 墨色噪声云；GDScript Tween 负责
// 7 秒预警期的整体旋转（root.rotation）与压暗进度 u_charge、以及中央闪烁 u_flash。
// 着色器内部只用 TIME 做云团翻滚，不产生 CPU 逐帧节点重建。
uniform vec4 u_edge_color : source_color = vec4(0.36, 0.19, 0.48, 1.0); // 深紫云缘
uniform vec4 u_dark_color : source_color = vec4(0.055, 0.035, 0.085, 1.0); // 墨色云心
uniform vec4 u_flash_color : source_color = vec4(0.82, 0.86, 1.0, 1.0); // 雷光冷白
uniform float u_alpha = 1.0;   // 整体不透明度（消散时 GDScript 用 modulate）
uniform float u_charge = 0.0;  // 0..1 预警压暗进度（Tween 驱动）
uniform float u_flash = 0.0;   // 0..1 落雷时中央闪白（Tween 驱动）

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

float fbm(vec2 p) {
	float total = 0.0;
	float amp = 0.55;
	for (int i = 0; i < 4; ++i) {
		total += amp * value_noise(p);
		p *= 2.05;
		amp *= 0.5;
	}
	return total;
}

void fragment() {
	vec2 p = UV * 2.0 - 1.0;
	float r = length(p);

	// 两层反向翻滚的噪声：外缘云团 + 内部电云。
	float n = fbm(p * 2.2 + vec2(TIME * 0.10, -TIME * 0.07));
	float n2 = fbm(p * 4.6 - vec2(TIME * 0.16, TIME * 0.11));

	// 不规则圆盘云团：噪声扰动半径边界，向外柔和消散。
	float mask = smoothstep(1.0, 0.42, r + (n - 0.5) * 0.55);
	float band = smoothstep(1.0, 0.0, abs(r - 0.58)) * 0.35;

	// 云色：紫缘 → 墨心，u_charge 越大越压暗。
	vec3 col = mix(u_edge_color.rgb, u_dark_color.rgb, clamp(0.35 + u_charge * 0.62, 0.0, 1.0));
	col *= 0.72 + n2 * 0.58;
	col += mix(u_edge_color.rgb, u_flash_color.rgb, 0.35) * band * 0.35;

	// 云内紫电：噪声脊线，随翻滚缓慢游走。
	float veins = smoothstep(0.70, 0.98, n) * smoothstep(0.98, 0.20, r);
	col += vec3(0.34, 0.22, 0.62) * veins * 0.55;

	// 云心压暗 + 中央闪烁（预警时呼吸、落雷时爆闪）。
	float center = pow(max(0.0, 1.0 - r * 1.9), 2.0);
	col = mix(col, u_dark_color.rgb * 0.55, center * (0.22 + u_charge * 0.30));
	col += u_flash_color.rgb * u_flash * center * 1.8;

	float a = mask * (0.55 + 0.30 * n2 + band * 0.4) * u_alpha;
	COLOR = vec4(clamp(col, vec3(0.0), vec3(1.0)), clamp(a, 0.0, 1.0));
}

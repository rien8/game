shader_type canvas_item;
render_mode unshaded;

// P4.4 聚灵「祥云」光晕。
//
// 用法：FxLayer 在 QiSurgeWarned 时按事件 pos 生成一个 4×4 白贴图 Sprite2D，
// 半径 = value(格) × 8px × 3.2，并把本 Shader 挂在 sprite.material 上。
// 分工：
//   * GDScript Tween 控制整体显隐（sprite.modulate:a）与 Tween 脉冲参数（u_pulse）；
//   * 本 Shader 只做「圆形祥云光晕 + 旋转云纹 + 鎏金云核」的静态/时间演化，
//     不依赖 CPU 逐帧重建节点（TIME 由渲染器提供）。
uniform vec4 u_color : source_color = vec4(0.306, 0.659, 0.561, 1.0); // 翠玉 #4EA88F
uniform vec4 u_core_color : source_color = vec4(0.831, 0.706, 0.459, 1.0); // 鎏金 #D4B475
uniform float u_alpha = 1.0;      // 整体不透明度（GDScript 用 modulate 也可控）
uniform float u_intensity = 0.55; // 爆发时调亮（0.5 预警 → 1.9 爆发）
uniform float u_pulse = 0.0;      // 0..1 闪烁脉冲（Tween 驱动）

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

// 4 层 fbm：祥云团絮。
float fbm(vec2 p) {
	float total = 0.0;
	float amp = 0.55;
	for (int i = 0; i < 4; ++i) {
		total += amp * value_noise(p);
		p *= 2.03;
		amp *= 0.5;
	}
	return total;
}

void fragment() {
	vec2 p = UV * 2.0 - 1.0;
	float r = length(p);
	float angle = atan(p.y, p.x);

	// 云絮随时间缓慢旋转漂移（GPU 端，无需 CPU 重建）。
	float n = fbm(p * 2.6 + vec2(TIME * 0.11, -TIME * 0.08));
	float swirl = 0.5 + 0.5 * sin(angle * 6.0 + r * 9.0 - TIME * 1.7);
	float cloud = smoothstep(1.0, 0.18, r) * (0.30 + n * 0.85 + swirl * 0.22);

	// 祥云外圈：两道缓慢呼吸的环。
	float ring_a = smoothstep(0.22, 0.0, abs(r - 0.58 - 0.035 * sin(TIME * 0.9)));
	float ring_b = smoothstep(0.16, 0.0, abs(r - 0.82 - 0.030 * cos(TIME * 1.3)));

	// 鎏金云核：半径小、亮度高，爆发时随 u_intensity 放大。
	float core = smoothstep(0.30, 0.0, r) * (0.55 + 0.45 * sin(TIME * 2.6));
	float pulse = 1.0 + u_pulse * 0.30;

	vec3 col = mix(u_color.rgb, u_core_color.rgb, cloud * 0.30 + core * 0.65);
	col *= 0.72 + u_intensity * 0.62;

	float a = (cloud * 0.42 + ring_a * 0.42 + ring_b * 0.30 + core * 0.68) * u_alpha * pulse;
	COLOR = vec4(col, clamp(a, 0.0, 1.0));
}

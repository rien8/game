shader_type canvas_item;

// P4.0 占位着色器（缺素材降级用，可选）。
// 不依赖任何纹理：UV 上按 8px 棋盘格用品红/黑纯色示意"此处缺素材"。
// 用法：给 CanvasItem 材质设置本 shader（或由 AssetManifest.is_placeholder(id) 判定后切换）。
uniform vec2 cells = vec2(8.0, 8.0);
uniform vec4 color_a : source_color = vec4(1.0, 0.0, 1.0, 1.0);
uniform vec4 color_b : source_color = vec4(0.0, 0.0, 0.0, 1.0);

void fragment() {
	vec2 cell = floor(UV * cells);
	float checker = mod(cell.x + cell.y, 2.0);
	COLOR = mix(color_a, color_b, step(0.5, checker));
}

shader_type canvas_item;

uniform float opacity = 0.72;

void fragment() {
	vec4 tex = texture(TEXTURE, UV);
	COLOR = vec4(tex.rgb, tex.a * opacity);
}

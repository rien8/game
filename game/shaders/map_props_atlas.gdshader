shader_type canvas_item;

// 3x3 Prop Atlas (9 kinds: 0..8)
varying flat float v_kind;
varying flat float v_flip_x;
varying vec4 v_modulate;

void vertex() {
	v_kind = INSTANCE_CUSTOM.r * 255.0;
	v_flip_x = INSTANCE_CUSTOM.g;
	v_modulate = COLOR;
}

void fragment() {
	float k = clamp(round(v_kind), 0.0, 8.0);
	float col = mod(k, 3.0);
	float row = floor(k / 3.0);

	float u_local = v_flip_x > 0.5 ? (1.0 - UV.x) : UV.x;
	// QuadMesh 2D UV.y=1 at top, 0 at bottom -> flip V so peaks point up
	float v_local = 1.0 - UV.y;
	u_local = clamp(u_local, 0.004, 0.996);
	v_local = clamp(v_local, 0.004, 0.996);

	vec2 atlas_uv = (vec2(col, row) + vec2(u_local, v_local)) / 3.0;
	vec4 tex = texture(TEXTURE, atlas_uv);
	if (tex.a < 0.04) {
		discard;
	}
	COLOR = tex * v_modulate;
}

shader_type spatial;
render_mode blend_mix, depth_draw_always, cull_back, unshaded, fog_disabled;

uniform float last_course_distance : hint_range(0.0, 80.0, 0.01) = 33.97;
uniform float bank_margin : hint_range(0.0, 0.15, 0.001) = 0.035;

void vertex() {
	// The shaded water on the same triangles must still pass the depth test.
	VERTEX -= NORMAL * 0.012;
}

void fragment() {
	float bank = min(UV.x, 1.0 - UV.x);
	if (bank < bank_margin || UV.y > last_course_distance) {
		discard;
	}
	// Preserve the framebuffer color while occluding transparent effects
	// behind the upper river and the curved approach to the drop.
	ALPHA = 0.0;
}

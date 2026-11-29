shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_back, diffuse_lambert_wrap, shadows_disabled, specular_disabled;

uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;
uniform sampler2D water_foam_fields : hint_default_white, repeat_enable, filter_linear_mipmap_anisotropic;

group_uniforms SurfaceContact;
uniform vec2 rock_radii = vec2(0.5);
uniform float flow_speed : hint_range(0.0, 5.0) = 1.5;
uniform float flow_energy : hint_range(0.0, 1.0) = 0.5;
uniform float bow_scroll_period : hint_range(0.1, 30.0) = 5.3333;
uniform float wake_scroll_period : hint_range(0.1, 30.0) = 3.3333;
uniform float phase = 0.0;
uniform float wake_length : hint_range(0.15, 6.0, 0.01) = 2.0;
uniform vec4 foam_color : source_color = vec4(0.72, 0.78, 0.74, 1.0);
uniform float contact_opacity : hint_range(0.0, 1.0, 0.01) = 0.36;
uniform float wake_opacity : hint_range(0.0, 1.0, 0.01) = 0.20;
group_uniforms;

void fragment() {
	vec2 water = UV2;
	vec2 radii = max(rock_radii, vec2(0.055));
	vec2 rock = water / radii;
	float t = TIME * smoothstep(0.0, 0.75, flow_speed);
	float sway_time = mod(t, 4.1);
	float bow_sway = 0.096 * smoothstep(0.0, 2.0667, sway_time) *
			(1.0 - smoothstep(2.0667, 4.1, sway_time));
	vec2 bow_coordinates = vec2(water.x * 0.94 + phase + 0.0935 + bow_sway,
			water.y * 0.77 - 0.1188 - t / bow_scroll_period);
	vec2 wake_coordinates = vec2(water.x * 1.31 + phase, water.y * 0.97 - 0.79 - t / wake_scroll_period);
	vec3 contact_field = texture(water_foam_fields, bow_coordinates).rgb;
	vec3 wake_field = texture(water_foam_fields, wake_coordinates).rgb;
	float contact_film = mix(contact_field.g, contact_field.r, 0.30);
	float wake_film = mix(wake_field.b, wake_field.r, 0.30);

	// The bow trace hugs only the upstream waterline. It spreads into two
	// separate wakes after passing the sides of the rock.
	float distance_to_rock = length(vec2(rock.x, rock.y + rock.x * 0.10));
	float distance_to_rim = abs(distance_to_rock - (1.04 + (contact_field.b - 0.5) * 0.12));
	float bow_width = 0.09 + 0.12 * contact_film;
	float bow_edge = min(fwidth(distance_to_rim) * 0.64, 0.11);
	float around = 1.0 - smoothstep(0.031, bow_width + bow_edge, distance_to_rim);
	float upstream = 1.0 - smoothstep(-0.41, 0.33, rock.y + abs(rock.x) * 0.15);
	float bow = contact_opacity * upstream * around * contact_film;

	float run = max(water.y - radii.y * 0.08, 0.0) / wake_length;
	float wake_center = mix(1.06, 0.84, min(run, 1.0)) + (wake_field.g - 0.5) * 0.16;
	float wake_edge = abs(abs(rock.x) - wake_center);
	float wake_width = mix(0.16, 0.36, min(run, 1.0));
	float wake = (1.0 - smoothstep(0.08, wake_width, wake_edge)) * wake_film;
	wake *= wake_opacity * smoothstep(-0.19, 0.37, rock.y) * (1.0 - smoothstep(0.24, 1.0, run));

	float boundary = smoothstep(0.0, 0.10, min(UV.x, 1.0 - UV.x)) *
			smoothstep(0.0, 0.085, UV.y) * (1.0 - smoothstep(0.80, 1.0, UV.y));
	float raw_depth = texture(scene_depth, SCREEN_UV).r;
	float contact = 1.0;
	if (raw_depth > 0.000001) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
		raw_depth = raw_depth * 2.0 - 1.0;
#endif
		vec4 ground = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, raw_depth, 1.0);
		float gap = VERTEX.z - ground.z / max(ground.w, 0.00001);
		contact = smoothstep(0.011, 0.14, gap);
	}
	float wake_weight = wake * (1.0 - bow);
	float alpha = bow + wake_weight;
	float lightness = (bow * mix(0.69, 1.0, contact_field.g) + wake_weight * mix(0.69, 1.0, wake_field.g))
			/ max(alpha, 0.0001);
	ALBEDO = foam_color.rgb * lightness;
	EMISSION = foam_color.rgb * 0.04 * EXPOSURE;
	ROUGHNESS = 0.88;
	ALPHA = alpha * boundary * contact * flow_energy * foam_color.a;
}

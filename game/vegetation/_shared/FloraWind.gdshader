shader_type spatial;
render_mode cull_disabled;

group_uniforms Wind;
uniform float plant_height : hint_range(0.01, 100.0, 0.01) = 1.0;
uniform float wind_strength : hint_range(0.0, 1.0, 0.01) = 0.35;
uniform float wind_gusts : hint_range(0.0, 1.0, 0.01) = 0.45;
uniform float wind_direction : hint_range(-180.0, 180.0, 1.0) = 0.0;
uniform float wind_speed : hint_range(0.25, 3.0, 0.01) = 1.0;
uniform float wind_flutter : hint_range(0.0, 1.0, 0.01) = 0.3;

group_uniforms Surface;
uniform sampler2D albedo_texture : source_color, hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D normal_texture : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D emission_texture : source_color, hint_default_black, filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec4 albedo_tint : source_color = vec4(1.0);
uniform vec4 emission_tint : source_color = vec4(0.0);
uniform vec2 tex_scale = vec2(1.0);
uniform vec2 tex_offset = vec2(0.0);
uniform bool tint_vertex_color = false;
uniform bool has_normal_texture = false;
uniform float alpha_cutoff : hint_range(0.0, 1.0, 0.01) = 0.0;
uniform float surface_roughness : hint_range(0.0, 1.0, 0.01) = 0.87;
uniform float surface_metallic : hint_range(0.0, 1.0, 0.01) = 0.0;
uniform float surface_specular : hint_range(0.0, 1.0, 0.01) = 0.5;
uniform float normal_strength = 1.0;
uniform float emission_energy = 0.0;
uniform bool multiply_emission_texture = false;
group_uniforms;

void vertex() {
	if (VERTEX.y > 0.0 && wind_strength > 0.0) {
		vec3 rest = VERTEX;
		float h = clamp(rest.y / max(0.01, plant_height), 0.0, 1.0);
		// The world origin shifts the phase between neighboring copies.
		float t = TIME * wind_speed + dot(MODEL_MATRIX[3].xz, vec2(0.19, 0.13));
		float angle = radians(wind_direction);
		vec2 axis = vec2(sin(angle), cos(angle));
		vec2 side = vec2(axis.y, -axis.x);
		float sway = sin(0.91 * t + 0.27 * rest.x + 0.16 * rest.z);
		float slow = sin(0.33 * t + 0.63 * rest.x - 0.29 * rest.z);
		float gust = 0.5 + 0.5 * sin(1.81 * t + 0.5 * slow + 0.60 * rest.x - 0.17 * rest.z);
		float scale = wind_strength * plant_height * h * h;
		float bend = scale * (0.055 + 0.055 * sway + 0.15 * wind_gusts * gust * gust);
		float flutter = wind_flutter * 0.024 * h * (
			sin(8.7 * t + 13.9 * rest.x + 11.3 * rest.z + 5.7 * rest.y)
			+ 0.35 * sin(13.2 * t - 7.1 * rest.x + 10.1 * rest.z));
		float lateral = scale * (0.014 * sin(1.43 * t + 0.9 * rest.x - 1.2 * rest.z) + flutter);
		vec2 displacement = axis * bend + side * lateral;
		VERTEX.xz += displacement;
		VERTEX.y -= 0.135 * bend * h;

		// Refresh the normal frame with the local slope of the dominant bend.
		vec2 shear = 2.0 * displacement / max(0.01, rest.y);
		NORMAL = normalize(vec3(NORMAL.x, NORMAL.y - dot(shear, NORMAL.xz), NORMAL.z));
		if (dot(TANGENT, TANGENT) > 0.0) {
			TANGENT.xz += shear * TANGENT.y;
			TANGENT = normalize(TANGENT);
		}
		if (dot(BINORMAL, BINORMAL) > 0.0) {
			BINORMAL.xz += shear * BINORMAL.y;
			BINORMAL = normalize(BINORMAL);
		}
	}
}

void fragment() {
	vec2 coord = UV * tex_scale + tex_offset;
	vec4 base = texture(albedo_texture, coord) * albedo_tint;
	if (tint_vertex_color) {
		base *= COLOR;
	}
	if (base.a < alpha_cutoff) {
		discard;
	}
	ALBEDO = base.rgb;
	ROUGHNESS = surface_roughness;
	METALLIC = surface_metallic;
	SPECULAR = surface_specular;
	if (has_normal_texture) {
		NORMAL_MAP = texture(normal_texture, coord).rgb;
		NORMAL_MAP_DEPTH = normal_strength;
	}
	if (emission_energy > 0.0) {
		vec3 emission_map = texture(emission_texture, coord).rgb;
		EMISSION = (multiply_emission_texture ? emission_tint.rgb * emission_map : emission_tint.rgb + emission_map) * emission_energy;
	}
}

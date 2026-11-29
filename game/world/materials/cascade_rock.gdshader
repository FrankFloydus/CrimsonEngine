shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;

uniform sampler2D rock_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rock_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform float tile_metres : hint_range(0.5, 15.0) = 1.45;
uniform float normal_strength : hint_range(0.0, 1.0) = 0.64;
uniform bool moss_layer = false;

varying vec3 surface_metres;
varying vec3 surface_normal;

vec3 model_scale(mat3 basis) {
	return max(vec3(length(basis[0]), length(basis[1]), length(basis[2])), vec3(0.0001));
}

void vertex() {
	// Scaled object space preserves texture density on stretched rocks and
	// keeps the surface anchored through a floating-origin shift.
	vec3 metres = model_scale(mat3(MODEL_MATRIX));
	surface_metres = VERTEX * metres;
	surface_normal = NORMAL / metres;
}

void fragment() {
	vec3 normal_local = normalize(surface_normal);
	vec3 weights = pow(abs(normal_local), vec3(5.0));
	weights /= weights.x + weights.y + weights.z;
	vec3 facing = mix(vec3(-1.0), vec3(1.0), step(vec3(0.0), normal_local));
	vec3 position = surface_metres / tile_metres;
	vec2 uv_x = vec2(-position.z * facing.x, position.y);
	vec2 uv_y = vec2(position.x * facing.y, -position.z);
	vec2 uv_z = vec2(position.x * facing.z, position.y);
	vec3 colour = texture(rock_albedo, uv_x).rgb * weights.x
			+ texture(rock_albedo, uv_y).rgb * weights.y
			+ texture(rock_albedo, uv_z).rgb * weights.z;
	vec2 nx = (texture(rock_normal, uv_x).xy * 2.0 - 1.0);
	vec2 ny = (texture(rock_normal, uv_y).xy * 2.0 - 1.0);
	vec2 nz = (texture(rock_normal, uv_z).xy * 2.0 - 1.0);
	vec3 perturbation = vec3(0.0, nx.y, -nx.x * facing.x) * weights.x
			+ vec3(ny.x * facing.y, 0.0, -ny.y) * weights.y
			+ vec3(nz.x * facing.z, nz.y, 0.0) * weights.z;
	mat3 model_camera = mat3(VIEW_MATRIX * MODEL_MATRIX);
	vec3 bumped = normalize(normal_local + normal_strength * perturbation);
	NORMAL = normalize(model_camera * (bumped / model_scale(model_camera)));

	vec3 stone = mix(colour, vec3(dot(colour, vec3(0.2126, 0.7152, 0.0722))), 0.58);
	float roughness = 0.72;
	if (moss_layer) {
		// Moss geometry retains a patchy mineral base and lays a subdued green
		// pigment over the upward surfaces of the existing cap.
		float texture_luma = dot(colour, vec3(0.2126, 0.7152, 0.0722));
		float moss_amount = smoothstep(-0.16, 0.80, normal_local.y) * 0.83;
		vec3 moss = mix(vec3(0.020, 0.028, 0.009), vec3(0.105, 0.127, 0.031),
				smoothstep(0.035, 0.28, texture_luma));
		stone = mix(stone, moss, moss_amount);
		roughness = mix(roughness, 0.91, moss_amount);
	}
	float damp = 1.0 - smoothstep(0.14, 0.90, surface_metres.y);
	ALBEDO = stone * mix(1.02, 0.77, damp);
	ROUGHNESS = roughness - damp * 0.11;
	SPECULAR = 0.29 + damp * 0.05;
}

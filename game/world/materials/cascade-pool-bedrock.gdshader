shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;

uniform sampler2D rock_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rock_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform float tile_metres : hint_range(0.5, 15.0) = 1.45;
uniform float normal_strength : hint_range(0.0, 1.0) = 0.64;
uniform bool moss_layer = false;
uniform sampler2D forest_floor : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D forest_soil : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec2 terrain_origin = vec2(1986.0, 3415.0);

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

float terrain_hash(vec2 p) {
	vec3 value = fract(vec3(p.x, p.y, p.x) * vec3(0.1031, 0.1030, 0.0973));
	value += dot(value, value.yzx + 33.33);
	return fract((value.x + value.y) * value.z);
}

float terrain_noise(vec2 p) {
	vec2 origin = floor(p);
	vec2 weight = fract(p);
	weight = weight * weight * (3.0 - 2.0 * weight);
	return mix(
			mix(terrain_hash(origin), terrain_hash(origin + vec2(1.0, 0.0)), weight.x),
			mix(terrain_hash(origin + vec2(0.0, 1.0)), terrain_hash(origin + vec2(1.0)), weight.x),
			weight.y);
}

vec3 sample_forest_bed(vec2 authored_xz) {
	// Match the automatic terrain's horizontal projection and two
	// existing dark surface scales around the embedded rock shelf.
	vec2 warp = vec2(
			terrain_noise(authored_xz * 0.2 + vec2(13.7, 2.1)),
			terrain_noise(authored_xz * 0.2 + vec2(43.9, 25.3))) - 0.5;
	vec2 p = authored_xz + warp * 0.92;
	vec2 field = authored_xz / 78.0;
	float broad = terrain_noise(field + vec2(14.3, 32.1));
	float detail = terrain_noise(field * 3.7 + vec2(6.2, 66.9));
	float pattern = mix(broad, detail, 0.28);
	float cover = smoothstep(0.4348, 0.6448, pattern);
	return mix(texture(forest_soil, p * 0.156).rgb, texture(forest_floor, p * 0.4).rgb, cover);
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
	float substrate = COLOR.r;
	vec3 rock = stone * mix(1.02, 0.77, damp);
	vec3 forest_bed = rock;
	if (substrate > 0.0) {
		forest_bed = sample_forest_bed(surface_metres.xz + terrain_origin);
	}
	NORMAL = normalize(mix(NORMAL, normalize(model_camera * (normal_local / model_scale(model_camera))), substrate));
	ALBEDO = mix(rock, forest_bed, substrate);
	ROUGHNESS = mix(roughness - damp * 0.11, 0.93, substrate);
	SPECULAR = mix(0.29 + damp * 0.05, 0.03, substrate);
}

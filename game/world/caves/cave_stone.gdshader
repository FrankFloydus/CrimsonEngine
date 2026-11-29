shader_type spatial;

uniform sampler2D bedrock_color : source_color, repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D bedrock_normal : hint_normal, repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D bedrock_arm : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D ground_color : source_color, repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D ground_normal : hint_normal, repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D ground_arm : repeat_enable, filter_linear_mipmap_anisotropic;

uniform float bedrock_uv_scale : hint_range(0.1, 2.0, 0.01) = 0.48;
uniform float ground_uv_scale : hint_range(0.1, 2.0, 0.01) = 0.78;
uniform float bedrock_normal_strength : hint_range(0.0, 2.0, 0.01) = 0.80;
uniform float ground_normal_strength : hint_range(0.0, 2.0, 0.01) = 0.58;

varying vec3 stone_position;
varying vec3 stone_normal;
varying vec2 stone_tint;
varying float floor_exposure;


vec3 sample_photos(sampler2D image, vec3 p, vec3 direction, vec3 weight) {
	vec2 x_uv = vec2(-direction.x * p.z, p.y);
	vec2 y_uv = vec2(p.x, -direction.y * p.z);
	vec2 z_uv = vec2(direction.z * p.x, p.y);
	return texture(image, x_uv).rgb * weight.x
		+ texture(image, y_uv).rgb * weight.y
		+ texture(image, z_uv).rgb * weight.z;
}


vec2 unpack_normal_slope(vec2 encoded) {
	vec2 xy = encoded * 2.0 - 1.0;
	float z = sqrt(max(1.0 - dot(xy, xy), 0.09));
	return xy / z;
}


vec3 sample_slopes(sampler2D image, vec3 p, vec3 direction, vec3 weight) {
	vec2 x_uv = vec2(-direction.x * p.z, p.y);
	vec2 y_uv = vec2(p.x, -direction.y * p.z);
	vec2 z_uv = vec2(direction.z * p.x, p.y);
	vec2 x_slope = unpack_normal_slope(texture(image, x_uv).rg);
	vec2 y_slope = unpack_normal_slope(texture(image, y_uv).rg);
	vec2 z_slope = unpack_normal_slope(texture(image, z_uv).rg);

	// Each OpenGL normal uses the tangent and bitangent of its signed projection.
	vec3 x_detail = vec3(0.0, x_slope.y, -direction.x * x_slope.x);
	vec3 y_detail = vec3(y_slope.x, 0.0, -direction.y * y_slope.y);
	vec3 z_detail = vec3(direction.z * z_slope.x, z_slope.y, 0.0);
	return x_detail * weight.x + y_detail * weight.y + z_detail * weight.z;
}


void vertex() {
	stone_position = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	stone_normal = MODEL_NORMAL_MATRIX * NORMAL;
	stone_tint = COLOR.gb;
	floor_exposure = COLOR.r;
}


void fragment() {
	vec3 surface_normal = normalize(stone_normal);
	vec3 direction = mix(vec3(-1.0), vec3(1.0), step(vec3(0.0), surface_normal));
	vec3 weight = pow(abs(surface_normal), vec3(4.0));
	weight /= dot(weight, vec3(1.0));
	float ground_blend = smoothstep(0.53, 0.92, surface_normal.y) * (1.0 - floor_exposure);
	vec3 rock_p = stone_position * bedrock_uv_scale;
	vec3 ground_p = stone_position * ground_uv_scale;

	vec3 rock_color = sample_photos(bedrock_color, rock_p, direction, weight);
	vec3 floor_color = sample_photos(ground_color, ground_p, direction, weight);
	vec3 rock_arm = sample_photos(bedrock_arm, rock_p, direction, weight);
	vec3 floor_arm = sample_photos(ground_arm, ground_p, direction, weight);
	vec3 packed_surface = mix(rock_arm, floor_arm, ground_blend);

	// Red carries exposure, so it must not tint dirt or the edges around stones.
	vec3 tint = vec3((stone_tint.x + stone_tint.y) * 0.5, stone_tint);
	ALBEDO = mix(rock_color, floor_color, ground_blend) * mix(vec3(1.0), tint, 0.30);
	AO = packed_surface.r;
	ROUGHNESS = clamp(packed_surface.g, 0.08, 1.0);
	METALLIC = 0.0;
	SPECULAR = 0.35;

	vec3 rock_slope = sample_slopes(bedrock_normal, rock_p, direction, weight) * bedrock_normal_strength;
	vec3 floor_slope = sample_slopes(ground_normal, ground_p, direction, weight) * ground_normal_strength;
	vec3 detail = mix(rock_slope, floor_slope, ground_blend);
	// Preserve the smooth mesh normal when the maps contain no detail.
	detail -= surface_normal * dot(detail, surface_normal);
	NORMAL = normalize(mat3(VIEW_MATRIX) * normalize(surface_normal + detail));
}

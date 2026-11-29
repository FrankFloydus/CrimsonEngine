shader_type spatial;
render_mode diffuse_lambert, specular_disabled;

#include "diffuse_gloss.gdshaderinc"

group_uniforms Surface;
uniform vec4 diffuse_color : source_color = vec4(1.0);
uniform sampler2D diffuse_map : source_color, hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;
uniform float vertex_color_strength : hint_range(0.0, 1.0, 0.01) = 1.0;
uniform float alpha_cutoff : hint_range(0.0, 1.0, 0.01) = 0.0;

group_uniforms UV;
uniform vec2 uv_scale = vec2(1.0);
uniform vec2 uv_offset = vec2(0.0);
uniform float uv_rotation : hint_range(-6.283185, 6.283185, 0.001) = 0.0;

group_uniforms Normals;
uniform sampler2D normal_map : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform float normal_strength : hint_range(0.0, 2.0, 0.01) = 1.0;
uniform int normal_mode : hint_enum("Tangent Space", "Object Space") = 0;
uniform bool normal_use_rgb = false;
uniform bool normal_flip_y = false;
uniform bool normal_from_diffuse = false;

group_uniforms Gloss;
uniform sampler2D gloss_mask : hint_default_black, filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec4 gloss_tint : source_color = vec4(1.0);
uniform float gloss_strength : hint_range(0.0, 2.0, 0.01) = 1.0;
uniform float gloss_exponent : hint_range(1.0, 128.0, 0.1) = 30.0;
uniform bool gloss_from_normal_alpha = false;

group_uniforms Reflections;
uniform samplerCube reflection_cube : source_color, filter_linear_mipmap;
uniform sampler2D reflection_mask : hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec4 reflection_tint : source_color = vec4(1.0);
uniform float reflection_strength : hint_range(0.0, 2.0, 0.01) = 0.0;
uniform bool reflection_uses_gloss_mask = false;

group_uniforms Glow;
uniform sampler2D glow_map : source_color, hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec4 glow_color : source_color = vec4(1.0);
uniform float glow_strength : hint_range(0.0, 8.0, 0.01) = 0.0;
group_uniforms;

varying vec3 direct_gloss;

vec3 diffuse_relief_normal(vec3 normal, vec3 position, vec3 color) {
	float height = dot(color, vec3(0.2126, 0.7152, 0.0722)) * 0.005;
	vec3 dx = dFdx(position);
	vec3 dy = dFdy(position);
	vec3 tangent_x = cross(dy, normal);
	vec3 tangent_y = cross(normal, dx);
	float determinant = dot(dx, tangent_x);
	vec3 gradient = dFdx(height) * tangent_x + dFdy(height) * tangent_y;
	return abs(determinant) > 0.000001
			? normalize(abs(determinant) * normal - sign(determinant) * gradient * normal_strength)
			: normal;
}

void fragment() {
	float angle_cos = cos(uv_rotation);
	float angle_sin = sin(uv_rotation);
	mat2 rotation = mat2(vec2(angle_cos, angle_sin), vec2(-angle_sin, angle_cos));
	vec2 surface_uv = rotation * (UV * uv_scale) + uv_offset;
	vec4 diffuse = texture(diffuse_map, surface_uv) * diffuse_color * mix(vec4(1.0), COLOR, vertex_color_strength);
	vec4 detail = texture(normal_map, surface_uv);
	vec3 surface_normal = detail.rgb * 2.0 - 1.0;
	if (normal_flip_y) {
		surface_normal.y = -surface_normal.y;
	}
	if (normal_from_diffuse) {
		NORMAL = diffuse_relief_normal(NORMAL, VERTEX, diffuse.rgb);
	} else if (normal_mode == 1) {
		vec3 object_normal = mat3(VIEW_MATRIX) * MODEL_NORMAL_MATRIX * surface_normal;
		NORMAL = normalize(mix(NORMAL, normalize(object_normal), normal_strength));
	} else {
		vec2 uv_orientation = mix(vec2(1.0), vec2(-1.0), lessThan(uv_scale, vec2(0.0)));
		surface_normal.xy = transpose(rotation) * surface_normal.xy * uv_orientation;
		if (!normal_use_rgb) {
			surface_normal.z = sqrt(max(0.0, 1.0 - dot(surface_normal.xy, surface_normal.xy)));
		}
		vec3 tangent_normal = TANGENT * surface_normal.x + BINORMAL * surface_normal.y + NORMAL * surface_normal.z;
		NORMAL = normalize(mix(NORMAL, tangent_normal, normal_strength));
	}
	if (diffuse.a < alpha_cutoff) {
		discard;
	}
	ALBEDO = diffuse.rgb;
	METALLIC = 0.0;
	ROUGHNESS = 1.0;
	SPECULAR = 0.0;
	float mask = gloss_from_normal_alpha ? detail.a : texture(gloss_mask, surface_uv).r;
	direct_gloss = gloss_tint.rgb * (mask * gloss_strength);
	if (glow_strength > 0.0) {
		EMISSION = diffuse.rgb * texture(glow_map, surface_uv).rgb * glow_color.rgb * glow_strength;
	}
#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
	REFLECTION_WEIGHT = vec4(0.0, 0.0, 0.0, 1.0);
	if (reflection_strength > 0.0) {
		vec3 direction = mat3(INV_VIEW_MATRIX) * reflect(-VIEW, NORMAL);
		float reflection_amount = reflection_uses_gloss_mask ? mask : texture(reflection_mask, surface_uv).r;
		REFLECTION_OVERRIDE = vec4(texture(reflection_cube, direction).rgb, 1.0);
		REFLECTION_WEIGHT.rgb = reflection_tint.rgb * (reflection_amount * reflection_strength);
	}
#endif
}

void light() {
	float light_gloss = LIGHT_IS_DIRECTIONAL ? SPECULAR_AMOUNT : SPECULAR_AMOUNT * 0.5;
	diffuse_gloss_light(NORMAL, LIGHT, VIEW, LIGHT_COLOR * (ATTENUATION / PI),
			direct_gloss * light_gloss, max(gloss_exponent, 1.0), DIFFUSE_LIGHT, SPECULAR_LIGHT);
}

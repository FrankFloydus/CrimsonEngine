// Direct lighting shared by opaque meshes and layered terrain. Godot applies
// albedo to diffuse illumination after light(), while gloss stays independent.
void diffuse_gloss_light(vec3 normal, vec3 light_direction, vec3 view_direction,
		vec3 irradiance, vec3 gloss_color, float gloss_exponent,
		inout vec3 diffuse, inout vec3 specular) {
	diffuse += irradiance * max(dot(normal, light_direction), 0.0);
	vec3 halfway = light_direction + view_direction;
	halfway *= inversesqrt(max(dot(halfway, halfway), 0.000001));
	float alignment = clamp(dot(normal, halfway), 0.0, 1.0);
	specular += irradiance * gloss_color * pow(alignment, gloss_exponent);
}

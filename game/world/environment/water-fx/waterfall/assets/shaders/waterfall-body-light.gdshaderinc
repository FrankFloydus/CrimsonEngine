void light_falling_body(vec2 metres, float down, float developed, float mip_bias,
		vec3 fields, vec3 geometric, vec3 surface, vec3 eye, vec3 up,
		inout vec3 albedo, inout vec3 fill, inout float roughness, inout float specular) {
	float pitch = 1.0 - abs(dot(geometric, up));
	float face = developed * smoothstep(0.30, 0.57, down) * smoothstep(0.16, 0.54, pitch);
	// Submerged backing owns the toe. Let its existing tone take over at
	// the strike so this surface does not paint a bright edge into the pool.
	face *= 1.0 - 0.62 * smoothstep(0.75, 0.98, down);
	vec2 course = vec2(metres.x * 0.19 + seed_phase, down * 0.86 - TIME / 8.333);
	course.x += 0.054 * sin(down * 7.1 + metres.x * 0.42);
	vec3 lanes = texture(cascade_foam_texture, course + vec2(0.23, 0.42), 0.68 + mip_bias).rgb;
	vec3 pockets = texture(cascade_detail_texture, course * vec2(0.82, 0.75) + vec2(0.35, 0.16), 1.1 + mip_bias).rgb;
	float thickness = smoothstep(0.20, 0.67, 0.35 * lanes.r + 0.65 * pockets.g);
	float flecks = smoothstep(0.49, 0.71, 0.46 * fields.x + 0.26 * fields.y + 0.28 * fields.z);
	float upper_reflection = smoothstep(-0.17, 0.57, dot(reflect(-eye, surface), up));
	float reflection_mask = mix(0.18, 0.54, smoothstep(0.24, 0.76, 0.68 * lanes.b + 0.32 * pockets.b));
	float mid_fall = smoothstep(0.40, 0.61, down) * (1.0 - smoothstep(0.77, 0.94, down));
	float soft_runs = mid_fall * (1.0 - 0.46 * thickness);
	// Broader pale runs supply diffuse body color. Finer streaks and sky
	// reflections follow different fields and keep their own contrast.
	albedo += face * (vec3(0.088, 0.101, 0.092) +
			vec3(0.248, 0.235, 0.207) * thickness + vec3(0.072, 0.078, 0.072) * flecks +
			vec3(0.092, 0.083, 0.069) * soft_runs);
	fill += face * (vec3(0.019, 0.023, 0.020) + vec3(0.081, 0.077, 0.064) * thickness +
			vec3(0.044, 0.049, 0.047) * upper_reflection * reflection_mask +
			vec3(0.083, 0.077, 0.065) * mid_fall * (0.59 + 0.41 * thickness));
	roughness = mix(roughness, mix(0.38, 0.30, reflection_mask), face * (0.51 + 0.24 * flecks));
	specular = mix(specular, mix(0.28, 0.40, reflection_mask), face * 0.62);
}

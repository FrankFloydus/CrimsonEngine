#pragma once

// The region mask uses local mesh coordinates. Projection, breakup and
// strata all use the same authored world coordinates on adjacent partitions.
constexpr const char *CRIMSON_TERRAIN_PROFILE_SHADER = R"(
uniform int terrain_profile_count = 0;
uniform int terrain_generated_count = 0;
uniform int terrain_region_count = 0;
uniform vec2 terrain_profile_origin;
uniform vec4 terrain_region_uv;
uniform sampler2DArray terrain_region_weights : filter_linear, repeat_disable;
uniform sampler2D terrain_profile_rules : filter_nearest, repeat_disable;
uniform sampler2DArray terrain_profile_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2DArray terrain_profile_surface : filter_linear_mipmap_anisotropic, repeat_enable;

vec4 profile_data(int id, int column) {
	return texelFetch(terrain_profile_rules, ivec2(column, id), 0);
}

vec4 profile_texel(sampler2DArray maps, PlaneProjection plane, float index, float distant) {
	if (distant < 0.001) {
		return textureGrad(maps, vec3(plane.uv, index), plane.dx, plane.dy);
	}
	vec4 wide = textureGrad(maps, vec3(plane.uv * 0.35 + vec2(0.31, 0.57), index), plane.dx * 0.35, plane.dy * 0.35);
	if (distant > 0.999) {
		return wide;
	}
	return mix(textureGrad(maps, vec3(plane.uv, index), plane.dx, plane.dy), wide, distant);
}

float profile_patch(float field, float amount) {
	return smoothstep(0.92, 1.08, field * 0.84 + 0.08 + amount);
}

void add_profile_surface(inout Surface sum, Projection projection, vec3 normal, int id, int column,
		float distant, float wet, float height_blend, inout float w) {
	vec4 scale = profile_data(id, column);
	vec4 tint = profile_data(id, column + 1);
	vec4 pbr = profile_data(id, column + 2);
	vec4 offset = profile_data(id, column + 3);
	vec4 extra = profile_data(id, column + 4);
	LayerProjection layers = project_layer(projection, scale.xyz, offset.xyz, vec3(max(1.0 - offset.w, step(0.00001, abs(extra.y))), extra.xy));
	vec4 color = vec4(0.0);
	vec2 maps = vec2(0.0);
	vec3 bend = vec3(0.0);
	for (int axis = 0; axis < 3; axis++) {
		float amount = projection.weights[axis];
		if (amount <= 0.001) {
			continue;
		}
		PlaneProjection plane = layers.x;
		if (axis == 1) {
			plane = layers.y;
		}
		if (axis == 2) {
			plane = layers.z;
		}
		color += profile_texel(terrain_profile_albedo, plane, scale.w, distant) * amount;
		vec4 packed_map = profile_texel(terrain_profile_surface, plane, scale.w, distant);
		maps += packed_map.ba * amount;
		vec2 n = (packed_map.rg * 2.0 - 1.0) * tint.w * amount;
		if (axis == 0) {
			bend += vec3(0.0, -n.y, -n.x * projection.direction.x);
		} else if (axis == 1) {
			bend += vec3(n.x, 0.0, -n.y * projection.direction.y);
		} else {
			bend += vec3(n.x * projection.direction.z, -n.y, 0.0);
		}
	}
	color.rgb *= tint.rgb;
	float luminosity = dot(color.rgb, LUMINANCE);
	// Relative height biases only existing overlaps. Equal heights
	// cancel after normalization, regardless of albedo or input weights.
	if (height_blend > 0.0 && w < 1.0) {
		w *= exp2(6.0 * height_blend * (color.a - 0.5));
	}
	sum.albedo += w * color.rgb * mix(vec3(1.0), vec3(0.68, 0.76, 0.81), wet);
	sum.fallback_relief += luminosity * extra.z * w;
	sum.world_normal += normalize(normal + bend - normal * dot(bend, normal)) * w;
	sum.ao += maps.y * w;
	pbr.x = max(0.045, pbr.x * maps.x - wet * 0.28);
	sum.pbr += pbr * w;
	sum.deposits += terrain_retention(profile_data(id, column + 5), normal.y) * pbr.w * w;
}

// Generation already resolved coverage, priority and falloff. Sample one
// saved surface per nonzero mask and leave the rest for the world base.
float apply_generated_paint(inout Surface result, Projection projection, vec3 normal, vec2 local_xz, float budget) {
	vec2 mask_uv = local_xz * terrain_region_uv.xy + terrain_region_uv.zw;
	projection.position.xz += terrain_profile_origin;
	float remaining = 1.0;
	for (int id = 0; id < terrain_generated_count; id++) {
		float contribution = min(remaining, textureLod(terrain_region_weights, vec3(mask_uv, float(id)), 0.0).r);
		if (contribution > 0.0) {
			float weight = budget * contribution;
			add_profile_surface(result, projection, normal, id, 0, 0.0, 0.0, 0.0, weight);
			remaining -= contribution;
		}
		if (remaining <= 0.0) {
			break;
		}
	}
	return remaining;
}

void terrain_profile_surface_at(inout Surface result, Projection projection, vec3 normal, int id, float slope, float distance_m, float coverage) {
	vec4 cliff = profile_data(id, 0);
	vec4 elevation = profile_data(id, 1);
	vec4 bank = profile_data(id, 2);
	vec4 soil = profile_data(id, 3);
	vec4 debris = profile_data(id, 4);
	vec4 bands = profile_data(id, 5);
	vec4 snow = profile_data(id, 6);
	vec4 options = profile_data(id, 7);
	int flags = int(profile_data(id, 8).x);
	vec2 field = projection.position.xz / max(1.0, cliff.z);
	float broad = ground_noise(field + vec2(14.3, 32.1));
	float fine = ground_noise(field * 3.7 + vec2(6.2, 66.9));
	float pattern = mix(broad, fine, 0.26);
	// Keep small irregularities along the edge even at landscape-scale
	// pattern sizes. Broad tint and edge position have separate noise fields.
	float jitter = 0.0;
	if (cliff.w > 0.0) {
		float edge_scale = clamp(cliff.z * 0.055, 0.5, 3.5);
		float edge = ground_noise(projection.position.xz / edge_scale + vec2(37.1, 12.7));
		jitter = (mix(fine, edge, 0.62) - 0.5) * (1.65 * cliff.w);
	}
	float grade = slope + jitter * 12.0;
	float y = projection.position.y;
	float rock = terrain_rule_weight(cliff.xy, grade);
	if (elevation.z > 0.5) {
		rock = max(rock, terrain_rule_weight(elevation.xy, y + jitter * 4.0));
	}
	float secondary = profile_patch(fine, debris.w);
	float strata = sin((y + (broad - 0.5) * bands.z) * 6.283185 / bands.y);
	secondary = mix(secondary, profile_patch(strata * 0.5 + 0.5, debris.w), bands.x);
	if ((flags & 64) == 0) {
		secondary = 0.0;
	} else if ((flags & 32) == 0) {
		secondary = 1.0;
	}
	float talus = (1.0 - smoothstep(0.0, max(0.01, debris.y), abs(grade - debris.x))) * debris.z;
	float shore = 0.0;
	if (terrain_water_enabled && bank.x > 0.0) {
		float delta = y - terrain_water_level + (fine - 0.5) * bank.z;
		shore = (1.0 - smoothstep(bank.x - bank.y, bank.x + bank.y, delta)) * (1.0 - smoothstep(bank.w, bank.w + 4.0, grade));
	}
	float cap = smoothstep(snow.x, snow.x + snow.y, y + (pattern - 0.5) * snow.z)
			* (1.0 - smoothstep(snow.w - 3.0, snow.w + 3.0, grade)) * options.w;
	float exposed_soil = max(terrain_rule_weight(vec2(soil.x, soil.x + soil.y), grade), profile_patch(fine, soil.z));
	// Composite optional rules from the top down. Empty slots never take weight.
	float weights[8];
	weights[7] = cap;
	weights[6] = rock * secondary;
	weights[5] = rock * (1.0 - secondary);
	weights[4] = talus;
	weights[3] = shore;
	weights[2] = exposed_soil;
	weights[1] = profile_patch(pattern, elevation.w);
	weights[0] = 1.0;
	float left = 1.0;
	for (int k = 7; k >= 0; k--) {
		weights[k] = (flags & (1 << k)) == 0 ? 0.0 : weights[k] * left;
		// The cliff pair shares a single coverage before consuming any lower layer.
		if (k != 6) {
			left = max(0.0, left - weights[k] - (k == 5 ? weights[6] : 0.0));
		}
	}
	float distant = options.y > 0.0 ? terrain_rule_weight(options.xy, distance_m) : 0.0;
	Surface sum = Surface(vec3(0.0), vec3(0.0), 0.0, 0.0, 0.0, vec4(0.0), vec2(0.0));
	float total = 0.0;
	for (int slot = 0; slot < 8; slot++) {
		float w = weights[slot];
		if (w <= 0.0001) {
			continue;
		}
		int column = 9 + 6 * slot;
		float wet = max(soil.w, slot == 3 ? 0.55 : 0.0);
		add_profile_surface(sum, projection, normal, id, column, distant, wet, options.z, w);
		total += w;
	}
	float factor = coverage / max(total, 0.00001);
	// A neutral midpoint keeps a light ground and a dark cliff equally
	// readable. Apply the tint before the manual paint contribution.
	float variation = clamp((pattern - 0.5) * 2.8, -1.0, 1.0);
	vec3 tone = vec3(1.0) + vec3(0.53, 0.47, 0.40) * (variation * bands.w);
	result.albedo += sum.albedo * tone * factor;
	result.world_normal += sum.world_normal * factor;
	result.fallback_relief += sum.fallback_relief * factor;
	result.ao += sum.ao * factor;
	result.pbr += sum.pbr * factor;
	result.deposits += sum.deposits * factor;
}

float apply_terrain_profiles(inout Surface result, Projection projection, vec3 normal, vec2 local_xz, float slope, float distance_m, float budget) {
	vec2 mask_uv = local_xz * terrain_region_uv.xy + terrain_region_uv.zw;
	projection.position.xz += terrain_profile_origin;
	float remaining = 1.0;
	for (int id = 0; id < terrain_profile_count; id++) {
		float contribution = remaining;
		if (id < terrain_region_count) {
			contribution = min(remaining, textureLod(terrain_region_weights, vec3(mask_uv, float(id)), 0.0).r);
		}
		if (contribution > 0.0) {
			terrain_profile_surface_at(result, projection, normal, id, slope, distance_m, budget * contribution);
			remaining -= contribution;
		}
		if (remaining <= 0.0) {
			break;
		}
	}
	return remaining;
}
)";

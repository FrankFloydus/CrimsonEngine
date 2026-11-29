
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_disabled, diffuse_burley, specular_schlick_ggx, specular_occlusion_disabled;

uniform sampler2D scene_depth : hint_depth_texture, repeat_disable, filter_nearest;
uniform sampler2D scene_color : hint_screen_texture, repeat_disable, filter_linear_mipmap;
uniform sampler2D swell_normals : hint_normal, repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D crosswind_normals : hint_normal, repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D ripple_normals : hint_normal, repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D water_flow_map : repeat_disable, filter_linear_mipmap;
uniform bool water_flow_enabled = false;
uniform float water_flow_speed = 1.0;
uniform vec2 terrain_extent = vec2(1.0);
uniform bool water_surface_river = false;
uniform vec2 water_authored_origin = vec2(0.0);
uniform float water_river_flow_speed : hint_range(0.0, 12.0, 0.05) = 0.85;
uniform bool water_river_foam_mask_enabled = false;
uniform sampler2D water_river_foam_mask : repeat_enable, filter_linear_mipmap_anisotropic;
uniform vec4 weather_water_tint = vec4(1.0);
uniform bool water_profile_enabled = false;
uniform bool water_staged_ssr_enabled = false;
uniform sampler2D water_ssr_raw : hint_default_black, repeat_disable, filter_linear;
uniform sampler2D water_ssr_filtered : hint_default_black, repeat_disable, filter_linear;
uniform vec3 water_ssr_eye;
uniform vec3 water_ssr_camera_right;
uniform vec3 water_ssr_camera_backward;
uniform vec2 water_ssr_projection_scale;
uniform vec3 water_shallow_color = vec3(0.063, 0.218, 0.174);
uniform vec3 water_deep_color = vec3(0.013, 0.086, 0.093);
uniform vec3 water_reflection_tint = vec3(0.0);
uniform vec3 water_optics_fog = vec3(0.0, 6.0, 1.0);
uniform vec4 water_optics_surface = vec4(1.0, 0.0204, 0.036, 1.0);
uniform vec4 water_optics_depth = vec4(0.0);
uniform vec4 water_optics_sun = vec4(1.0, 0.0, 1.0, 0.0);
uniform vec3 water_solar_direction = vec3(0.0);
uniform vec3 water_solar_radiance = vec3(0.0);
uniform float weather_rain_intensity = 0.0;
uniform sampler2D rain_ripple_field : repeat_disable, filter_linear;
uniform vec2 rain_field_origin;
uniform float rain_field_span = 0.0;
uniform bool wading_wakes_enabled = false;
uniform sampler2D water_wake_field : repeat_disable, filter_linear;
uniform vec2 wake_field_origin;
uniform float wake_field_span = 0.0;
uniform vec3 underwater_haze = vec3(0.023, 0.078, 0.094);
uniform bool underwater_surface_visible = false;

// Driven by the ReceivingPoolEffect marker. Strength, speed, edge softness,
// and contact-band strength are packed into the same per-surface parameter.
instance uniform vec4 pool_foam_project_x;
instance uniform vec4 pool_foam_project_z;
instance uniform vec4 pool_foam_tuning = vec4(0.0, 1.0, 0.62, 1.0);
instance uniform vec4 fall_shoulder_reflection = vec4(0.0);

varying vec2 surface_xz;
varying vec2 river_course;
varying float river_bank_coordinate;
varying float river_backing_fade;
varying vec2 river_heading;
varying vec3 river_surface_up;
varying vec2 river_rapid_flow;
varying vec2 river_impact_flow;
varying vec2 pool_foam_course;

vec3 water_to_linear(vec3 color) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	return mix(pow((max(color, vec3(0.0)) + 0.055) / 1.055, vec3(2.4)), color / 12.92, lessThanEqual(color, vec3(0.04045)));
#else
	return color;
#endif
}

vec3 water_from_linear(vec3 color) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	return mix(1.055 * pow(max(color, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055, color * 12.92, lessThanEqual(color, vec3(0.0031308)));
#else
	return color;
#endif
}

float ndc_depth(float depth) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	return depth * 2.0 - 1.0;
#else
	return depth;
#endif
}

vec3 view_position(vec2 screen_uv, float depth, mat4 inverse_projection) {
	vec4 position = inverse_projection * vec4(screen_uv * 2.0 - 1.0, ndc_depth(depth), 1.0);
	return position.xyz / position.w;
}

float ray_depth_difference(vec2 uv, float ray_z, mat4 inverse_projection, out float depth) {
	depth = textureLod(scene_depth, uv, 0.0).r;
	// Zero is the far-plane clear value in Godot's reverse-Z depth buffer.
	if (depth <= 0.0) {
		return 1.0;
	}
	vec2 view_zw = (inverse_projection * vec4(uv * 2.0 - 1.0, ndc_depth(depth), 1.0)).zw;
	return ray_z - view_zw.x / view_zw.y;
}

float reflection_depth_support(vec2 uv, float expected_z, float tolerance, mat4 inverse_projection) {
	float depth;
	float deviation = abs(ray_depth_difference(uv, expected_z, inverse_projection, depth));
	return depth > 0.0 ? 1.0 - smoothstep(0.45 * tolerance, tolerance, deviation) : 0.0;
}

vec4 trace_bank_reflection(vec3 surface, vec3 direction, vec3 water_up, float roughness, float grazing, mat4 projection, mat4 inverse_projection) {
	const float reach = 260.0;
	vec3 origin = surface + water_up * 0.065;
	vec4 clip_origin = projection * vec4(origin, 1.0);
	vec4 clip_direction = projection * vec4(direction, 0.0);
	float last_distance = 0.0;
	float last_difference = 1.0;
	float distance = 0.23;
	float step_size = 0.33;
	for (int step_index = 0; step_index < 23; step_index++) {
		vec4 clip = clip_origin + clip_direction * distance;
		if (clip.w <= 0.0 || distance > reach) {
			break;
		}
		vec2 uv = clip.xy / clip.w * 0.5 + 0.5;
		if (any(lessThanEqual(uv, vec2(0.001))) || any(greaterThanEqual(uv, vec2(0.999)))) {
			break;
		}
		float depth;
		float difference = ray_depth_difference(uv, origin.z + direction.z * distance, inverse_projection, depth);
		if (difference <= 0.0 && last_difference > 0.0) {
			float lower = last_distance;
			float upper = distance;
			// Refine the first front-to-back hit before accepting the sampled surface.
			for (int refine = 0; refine < 5; refine++) {
				float next = (lower + upper) * 0.5;
				vec4 sample_clip = clip_origin + clip_direction * next;
				vec2 sample_uv = sample_clip.xy / sample_clip.w * 0.5 + 0.5;
				float sample_depth;
				float sample_difference = ray_depth_difference(sample_uv, origin.z + direction.z * next, inverse_projection, sample_depth);
				if (sample_difference > 0.0) {
					lower = next;
				} else {
					upper = next;
					uv = sample_uv;
					depth = sample_depth;
					difference = sample_difference;
				}
			}
			vec3 hit = view_position(uv, depth, inverse_projection);
			float hit_height = dot(hit - surface, water_up);
			float thickness = clamp(0.14 + abs(hit.z) * 0.002, 0.14, 0.85);
			if (hit_height > 0.015 && -difference < thickness) {
				vec2 edge = min(uv, vec2(1.0) - uv);
				float confidence = smoothstep(0.005, 0.08, min(edge.x, edge.y));
				confidence *= 1.0 - smoothstep(reach * 0.62, reach, upper);
				confidence *= 1.0 - smoothstep(thickness * 0.35, thickness, -difference);
				float mip = roughness * roughness * 12.0;
				if (grazing > 0.0) {
					// A point hit on the depth silhouette has little support across the reflected pixel.
					vec2 texel = 1.0 / vec2(textureSize(scene_depth, 0));
					vec2 span = texel * mix(1.0, 2.0, grazing);
					float tolerance = max(thickness, abs(hit.z) * 5.0 * max(texel.x, texel.y));
					float support = 0.25 * (
							reflection_depth_support(uv + vec2(span.x, 0.0), hit.z, tolerance, inverse_projection) +
							reflection_depth_support(uv - vec2(span.x, 0.0), hit.z, tolerance, inverse_projection) +
							reflection_depth_support(uv + vec2(0.0, span.y), hit.z, tolerance, inverse_projection) +
							reflection_depth_support(uv - vec2(0.0, span.y), hit.z, tolerance, inverse_projection));
					float full_support_height = water_surface_river ? 0.10 : 0.18;
					confidence *= mix(1.0, support * smoothstep(0.015, full_support_height, hit_height), grazing);
					mip = max(mip, (water_surface_river ? 1.4 : 2.65) * grazing);
				}
				return vec4(textureLod(scene_color, uv, mip).rgb, confidence);
			}
			// Track the last coarse endpoint, not the refined hit, for the next segment.
			difference = -1.0;
		}
		last_distance = distance;
		last_difference = difference;
		distance += step_size;
		step_size = min(step_size * 1.23 + 0.10, 38.0);
	}
	return vec4(0.0);
}

void vertex() {
	// Sample wave phases in authored terrain space, independent of the floating origin.
	surface_xz = VERTEX.xz + terrain_extent * 0.5;
	river_course = vec2(CUSTOM0.x, UV.y);
	river_bank_coordinate = UV.x;
	// Ordinary reaches store only CUSTOM0.x. The waterfall underlay uses
	// the unused second channel to feather the inner edge of each strip.
	river_backing_fade = CUSTOM0.y;
	river_heading = UV2;
	river_rapid_flow = CUSTOM1.xy;
	river_impact_flow = CUSTOM2.xy;
	river_surface_up = vec3(0.0, 1.0, 0.0);
	pool_foam_course = vec2(0.0);
	if (water_surface_river) {
		vec4 river_position = MODEL_MATRIX * vec4(VERTEX, 1.0);
		surface_xz = river_position.xz + water_authored_origin;
		pool_foam_course = vec2(dot(pool_foam_project_x, river_position), dot(pool_foam_project_z, river_position));
		river_heading = (MODEL_MATRIX * vec4(UV2.x, 0.0, UV2.y, 0.0)).xz;
		river_surface_up = MODEL_NORMAL_MATRIX * NORMAL;
	}
}

vec2 sample_wave(sampler2D normal_texture, mat2 rotation, float period, vec2 scroll, vec4 flow_offsets, float flow_blend) {
	vec2 coordinates = rotation * surface_xz / period + TIME * scroll;
	vec2 normal_xy;
	if (water_flow_enabled) {
		vec2 first = texture(normal_texture, coordinates + rotation * flow_offsets.xy / period).xy;
		vec2 second = texture(normal_texture, coordinates + rotation * flow_offsets.zw / period).xy;
		normal_xy = dot(flow_offsets, flow_offsets) > 0.0 ? mix(first, second, flow_blend) : first;
	} else {
		normal_xy = texture(normal_texture, coordinates).xy;
	}
	return transpose(rotation) * (normal_xy * 2.0 - 1.0);
}

vec2 sample_river_wave(sampler2D normal_texture, vec2 course, vec2 frequency, vec2 travel, mat2 heading, vec2 offset) {
	vec2 coordinates = (heading * course - travel) * frequency + offset;
	return transpose(heading) * (texture(normal_texture, coordinates).xy * 2.0 - 1.0);
}

float river_whitewater(vec2 course, vec2 dx, vec2 dy) {
	// The broad layer breaks up into long, fast tongues. The lace drifts at a
	// different rate and pinches the edges of those tongues into small strands.
	const vec2 billow_scale = vec2(0.139, 0.083);
	const vec2 lace_scale = vec2(0.49, 0.235);
	vec2 billow_uv = course * billow_scale + vec2(0.35, 0.57);
	vec3 billow = textureGrad(water_river_foam_mask, billow_uv, dx * billow_scale, dy * billow_scale).rgb;
	vec2 lace_uv = (course + vec2((billow.g - 0.5) * 0.46, TIME * water_river_flow_speed * 0.21)) * lace_scale;
	float lace = textureGrad(water_river_foam_mask, lace_uv, dx * lace_scale, dy * lace_scale).r;
	float tongues = smoothstep(0.46, 0.76, billow.r * 0.8 + billow.b * 0.20);
	float strands = smoothstep(0.40, 0.75, lace);
	return tongues * (0.33 + 0.67 * strands) + (1.0 - tongues) * strands * 0.13;
}

float river_impact_whitewater(vec2 course, vec2 dx, vec2 dy, float distance_from_toe, float bank) {
	// The hit renews foam at the toe. Fragments keep moving on the receiving
	// river surface as they thin out and the darker water shows through.
	const vec2 churn_scale = vec2(0.34, 0.31);
	const mat2 shear = mat2(vec2(1.0, -0.28), vec2(0.24, 1.0));
	const vec2 lace_scale = vec2(0.87, 1.04);
	course.y -= TIME * max(1.05 - water_river_flow_speed, 0.0);
	vec2 churn_uv = course * churn_scale + vec2(0.23, 0.59);
	vec3 churn = water_river_foam_mask_enabled ?
			textureGrad(water_river_foam_mask, churn_uv, dx * churn_scale, dy * churn_scale).rgb :
			textureGrad(swell_normals, churn_uv, dx * churn_scale, dy * churn_scale).xyx;
	vec2 broken_course = vec2(0.43 * (churn.g - 0.5), 0.16 * TIME * water_river_flow_speed) + course;
	vec2 lace_uv = (shear * broken_course) * lace_scale + vec2(0.69, 0.16);
	vec2 lace_dx = (shear * dx) * lace_scale;
	vec2 lace_dy = (shear * dy) * lace_scale;
	vec3 lace = water_river_foam_mask_enabled ?
			textureGrad(water_river_foam_mask, lace_uv, lace_dx, lace_dy).rgb :
			textureGrad(ripple_normals, lace_uv, lace_dx, lace_dy).xyx;
	// Different parts of the curtain feed the pool unevenly. The footprint
	// changes across the river independently of the foam traveling through it.
	vec2 feed_uv = vec2(0.43 + course.x * 0.093, 0.72 - TIME * 0.023) + vec2((churn.g - 0.5) * 0.055, 0.0);
	float feed = water_river_foam_mask_enabled ?
			textureGrad(water_river_foam_mask, feed_uv, vec2(dx.x * 0.093, 0.0), vec2(dy.x * 0.093, 0.0)).b :
			churn.g;
	float lane = smoothstep(0.10, 0.79, feed * 0.74 + churn.g * 0.26);
	float displaced_toe = distance_from_toe - (0.14 + 1.02 * churn.g);
	float reach = mix(1.18, 3.54, lane);
	float core = smoothstep(-0.91, -0.12, displaced_toe) * (1.0 - smoothstep(reach * 0.27, reach, displaced_toe));
	float pockets = smoothstep(0.16, 0.72, max(churn.r, lace.b * 0.90));
	float bubbles = smoothstep(0.14, 0.68, lace.r * 0.54 + lace.b * 0.46);
	float bands = smoothstep(0.048, 0.19 + 0.064 * churn.g, bank);
	float broken_surge = core * mix(0.38, 1.0, lane) * max(pockets * (0.45 + 0.55 * bubbles),
			bubbles * smoothstep(0.22, 0.73, churn.b) * 0.64);

	float tail = smoothstep(0.33, 1.67, distance_from_toe) *
			(1.0 - smoothstep(2.24, mix(5.15, 9.1, lane), distance_from_toe));
	float fragments = smoothstep(0.24, 0.83, churn.b * 0.62 + lace.r * 0.38) * (0.12 + 0.88 * bubbles);
	return bands * max(0.80 * broken_surge, 0.37 * fragments * tail);
}

const vec2 POOL_CONTACT_OFFSET = vec2(-1.52, 0.734);

float cascade_contact_span(float across) {
	return 1.0 - smoothstep(6.9 * (1.0 - pool_foam_tuning.z * 0.55), 6.9, abs(across));
}

float cascade_wash_footprint(vec2 pool) {
	float spread = mix(3.52, 4.35, smoothstep(0.0, 4.2, pool.y));
	float reach = length(vec2((pool.x + 0.11 * pool.y) / spread, (pool.y - 1.15) / 4.05));
	return 1.0 - smoothstep(1.0 - pool_foam_tuning.z, 1.0, reach);
}

float cascade_impact_envelope(vec2 source) {
	vec2 pool = source + POOL_CONTACT_OFFSET;
	float band = smoothstep(-1.08, -0.22, pool.y) * (1.0 - smoothstep(0.88, 2.94, pool.y));
	return max(cascade_wash_footprint(vec2(source.x, pool.y)),
			band * cascade_contact_span(source.x) * min(1.0, pool_foam_tuning.w));
}

vec3 river_impact_ripple(vec2 pool_position) {
	// Each irregular section of the strike launches a short arc. Keep the
	// motion world-aligned by working in the receiving river's coordinates.
	const float source_spacing = 3.15;
	float source = floor(pool_position.x / source_spacing + 0.5);
	float phase_offset = fract(sin(source * 18.73 + 3.17) * 53.17);
	vec2 from_source = vec2(pool_position.x - source * source_spacing, max(pool_position.y + 0.30, 0.04));
	float lane = 1.0 - smoothstep(0.68, 1.56, abs(from_source.x));
	float distance_from_source = length(from_source * vec2(0.82, 1.0));
	float speed = 2.35 + 0.47 * phase_offset + 0.39 * min(water_river_flow_speed, 3.0);
	float cycle = fract((TIME - distance_from_source / speed) * (1.23 + 0.43 * phase_offset) + phase_offset);
	float packet = 1.0 - smoothstep(0.023, 0.16, abs(cycle - 0.38));
	float runout = smoothstep(-0.28, 0.12, pool_position.y) * (1.0 - smoothstep(1.15, 3.4, pool_position.y));
	float front = sin((cycle - 0.38) * 22.0) * packet * lane * runout;
	vec2 ripple_slope = normalize(from_source) * (front * 0.098);
	return vec3(ripple_slope, packet * lane * runout);
}

float filtered_water_glint(float alignment, float power, float variance) {
	float filtered_power = power / (1.0 + power * variance);
	return pow(max(alignment, 0.00001), filtered_power) * (filtered_power / power);
}

vec3 sample_water_underside(vec3 point, vec3 incident, vec3 upward_normal, vec3 up,
		vec2 screen_uv, mat4 projection, mat4 inverse_projection, float inverse_exposure) {
	// From below, incident light outside Snell's window reflects back into the water.
	const float water_ior = 1.333;
	vec3 air_ray = refract(incident, -upward_normal, water_ior);
	float facing = clamp(dot(incident, upward_normal), 0.0, 1.0);
	float reflection_weight = 1.0;
	vec3 transmitted = vec3(0.0);
	float upward_exit = dot(air_ray, up);
	if (upward_exit > 0.0) {
		float air_facing = clamp(dot(air_ray, upward_normal), 0.0, 1.0);
		float s = (water_ior * facing - air_facing) / max(water_ior * facing + air_facing, 0.001);
		float p = (facing - water_ior * air_facing) / max(facing + water_ior * air_facing, 0.001);
		reflection_weight = mix(1.0, 0.5 * (s * s + p * p), smoothstep(0.0, 0.06, upward_exit));
		float depth = textureLod(scene_depth, screen_uv, 0.0).r;
		float reach = 24.0;
		if (depth > 0.0) {
			reach = clamp(distance(point, view_position(screen_uv, depth, inverse_projection)), 0.15, 42.0);
		}
		vec4 clip = projection * vec4(point + air_ray * reach, 1.0);
		vec2 air_uv = clip.xy / max(clip.w, 0.001) * 0.5 + 0.5;
		vec2 edge = min(air_uv, vec2(1.0) - air_uv);
		float confidence = clip.w > 0.0 ? smoothstep(0.003, 0.095, min(edge.x, edge.y)) : 0.0;
		if (confidence > 0.0) {
			float shifted_depth = textureLod(scene_depth, air_uv, 0.0).r;
			if (shifted_depth > 0.0) {
				vec3 air_hit = view_position(air_uv, shifted_depth, inverse_projection);
				confidence *= smoothstep(0.0, 0.18, dot(air_hit - point, up));
			}
		}
		transmitted = textureLod(scene_color, mix(screen_uv, air_uv, confidence), 0.25).rgb;
	}

	vec3 reflected = underwater_haze / max(inverse_exposure, 0.0001);
	vec3 water_ray = reflect(incident, -upward_normal);
	if (reflection_weight > 0.06 && dot(water_ray, up) < -0.001) {
		vec4 hit = trace_bank_reflection(point, water_ray, -up, 0.23, 0.0, projection, inverse_projection);
		reflected = mix(reflected, hit.rgb, hit.a * 0.72);
	}
	return mix(transmitted, reflected, reflection_weight);
}

void fragment() {
	vec4 flow_offsets = vec4(0.0);
	float flow_blend = 0.0;
	if (water_flow_enabled && !water_surface_river) {
		// Linear RG encodes signed local X/Z velocity across the authored terrain extent.
		vec2 velocity = texture(water_flow_map, surface_xz / terrain_extent).rg * 2.0 - 1.0;
		float strength = length(velocity);
		// Both 127 and 128 must decode to still water in an 8-bit flow map.
		if (strength > 0.006) {
			const float flow_period = 4.0;
			float phase = fract(TIME / flow_period);
			vec2 travel = -velocity * (water_flow_speed * flow_period / max(1.0, strength));
			flow_offsets = vec4(travel * phase, travel * fract(phase + 0.5));
			// Crossfade the two phases while each wrapped sample has zero weight.
			flow_blend = abs(2.0 * phase - 1.0);
		}
	}
	vec2 swell;
	vec2 crosswind;
	vec2 ripples;
	vec2 wave_slope;
	vec2 river_direction = vec2(1.0, 0.0);
	mat2 course_basis = mat2(1.0);
	mat3 view_normal_matrix = mat3(VIEW_MATRIX) * MODEL_NORMAL_MATRIX;
	vec2 fast_course = vec2(river_course.x, river_rapid_flow.x - TIME * water_river_flow_speed);
	vec2 fast_dx = dFdx(fast_course);
	vec2 fast_dy = dFdy(fast_course);
	vec2 pool_course = vec2(river_course.x, river_impact_flow.x);
	// The authored cascade sets the receiving reach and transition to 2.
	// Other rivers use 1 for the existing generic surface impact.
	float impact_strength = min(river_impact_flow.y, 1.0);
	bool cascade_pool = river_impact_flow.y > 1.5 && water_river_foam_mask_enabled;
	float pool_footprint = cascade_pool && pool_foam_tuning.x > 0.0 ? cascade_impact_envelope(pool_foam_course) : 0.0;
	mat2 pool_current_frame = mat2(1.0);
	vec2 pool_current_course = vec2(0.0);
	if (cascade_pool) {
		// The fitted base current heads 6.5 degrees farther east than the placed rapids.
		// The receiving marker controls the optical blend footprint, independently of these waves.
		vec2 flow_direction = normalize((MODEL_MATRIX * vec4(0.013292, 0.0, -0.999912, 0.0)).xz);
		pool_current_frame = mat2(vec2(flow_direction.y, -flow_direction.x), flow_direction);
		pool_current_course = transpose(pool_current_frame) * surface_xz;
	}
	vec2 pool_current_dx = dFdx(pool_current_course);
	vec2 pool_current_dy = dFdy(pool_current_course);
	float rapid_weight = 0.0;
	float impact_weight = 0.0;
	vec2 impact_slope = vec2(0.0);
	float impact_ripple = 0.0;
	if (water_surface_river) {
		if (dot(river_heading, river_heading) > 0.0001) {
			river_direction = normalize(river_heading);
		}
		course_basis = mat2(vec2(river_direction.y, -river_direction.x), river_direction);
		float travel = TIME * water_river_flow_speed;
		// Both coordinates are metres. Long current waves and angled wind waves
		// keep their scale through wide pools and narrow bends.
		const mat2 wind_heading = mat2(vec2(0.94, -0.342), vec2(0.342, 0.94));
		const mat2 ripple_heading = mat2(vec2(0.792, 0.610), vec2(-0.610, 0.792));
		if (cascade_pool) {
			// Normal-map repeats and transport are fitted in metres from the receiving water record.
			const vec2 frequency = vec2(1.0 / 3.89);
			swell = pool_current_frame * sample_river_wave(swell_normals, pool_current_course, frequency,
					vec2(0.0, 0.62 * TIME), mat2(1.0), vec2(0.18, 0.37));
			crosswind = pool_current_frame * sample_river_wave(crosswind_normals, pool_current_course, frequency,
					wind_heading * vec2(0.0, 0.66 * TIME), wind_heading, vec2(0.67, 0.71));
			ripples = pool_current_frame * sample_river_wave(ripple_normals, pool_current_course, frequency,
					ripple_heading * vec2(0.0, 0.77 * TIME), ripple_heading, vec2(0.40, 0.56));
		} else {
			swell = course_basis * sample_river_wave(swell_normals, river_course, vec2(0.116, 0.040), vec2(0.0, 0.62) * travel, mat2(1.0), vec2(0.18, 0.37));
			crosswind = course_basis * sample_river_wave(crosswind_normals, river_course, vec2(0.182, 0.102), vec2(0.13, 0.84) * travel, wind_heading, vec2(0.67, 0.71));
			ripples = course_basis * sample_river_wave(ripple_normals, river_course, vec2(0.365, 0.245), vec2(-0.28, 1.12) * travel, ripple_heading, vec2(0.40, 0.56));
		}
		wave_slope = swell * 0.32 + crosswind * 0.22 + ripples * 0.17;
		rapid_weight = river_rapid_flow.y * smoothstep(0.035, 0.13, river_bank_coordinate) *
				smoothstep(0.035, 0.13, 1.0 - river_bank_coordinate) * (1.0 - smoothstep(60.0, 145.0, length(VERTEX)));
		impact_weight = impact_strength * (1.0 - smoothstep(2.1, 12.5, river_impact_flow.x)) *
				smoothstep(0.032, 0.16, min(river_bank_coordinate, 1.0 - river_bank_coordinate));
		if (cascade_pool) {
			impact_weight = min(1.0, pool_foam_tuning.x) * pool_footprint *
					smoothstep(0.032, 0.16, min(river_bank_coordinate, 1.0 - river_bank_coordinate));
		}
		if (rapid_weight > 0.005) {
			const vec2 scale = vec2(0.27, 0.170);
			if (cascade_pool) {
				vec2 current = pool_current_course - vec2(0.0, 0.83 * TIME);
				vec2 choppy = textureGrad(crosswind_normals, current * scale + vec2(0.63, 0.15), pool_current_dx * scale,
						pool_current_dy * scale).xy * 2.0 - 1.0;
				wave_slope += pool_current_frame * choppy * (mix(0.28, 0.082, impact_weight) * rapid_weight);
			} else {
				vec2 choppy = textureGrad(crosswind_normals, fast_course * scale + vec2(0.63, 0.15), fast_dx * scale, fast_dy * scale).xy * 2.0 - 1.0;
				wave_slope += course_basis * choppy * (0.28 * rapid_weight);
			}
		}
		if (impact_weight > 0.005) {
			if (cascade_pool) {
				const float frequency = 1.0 / 3.89;
				vec2 chop_uv = (pool_current_course - vec2(0.0, 0.83 * TIME)) * frequency + vec2(0.71, 0.34);
				vec2 short_chop = textureGrad(ripple_normals, chop_uv, pool_current_dx * frequency, pool_current_dy * frequency).xy * 2.0 - 1.0;
				impact_slope = pool_current_frame * (short_chop * 0.17);
				wave_slope = mix(wave_slope, impact_slope + wave_slope * 0.47, impact_weight * 0.69);
			} else {
				const mat2 skew = mat2(vec2(0.83, -0.56), vec2(0.56, 0.83));
				const vec2 scale = vec2(0.81, 0.68);
				vec2 chop_uv = (skew * fast_course) * scale + vec2(0.71, 0.34);
				vec2 short_chop = textureGrad(ripple_normals, chop_uv, (skew * fast_dx) * scale, (skew * fast_dy) * scale).xy * 2.0 - 1.0;
				vec3 pulse = river_impact_ripple(pool_course);
				impact_slope = course_basis * (transpose(skew) * short_chop * 0.24 + pulse.xy);
				impact_ripple = pulse.z;
				wave_slope = mix(wave_slope, impact_slope + wave_slope * 0.15, impact_weight * 0.79);
			}
		}
		vec3 world_up = dot(river_surface_up, river_surface_up) > 0.0001 ? normalize(river_surface_up) : vec3(0.0, 1.0, 0.0);
		vec3 world_axis = abs(world_up.x) < 0.98 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 0.0, 1.0);
		vec3 world_z = normalize(cross(world_axis, world_up));
		vec3 world_x = cross(world_up, world_z);
		view_normal_matrix = mat3(VIEW_MATRIX) * mat3(world_x, world_up, world_z);
	} else {
		swell = sample_wave(swell_normals, mat2(vec2(0.94, 0.342), vec2(-0.342, 0.94)), 24.0, vec2(-0.027, 0.014), flow_offsets, flow_blend);
		crosswind = sample_wave(crosswind_normals, mat2(vec2(0.423, 0.906), vec2(-0.906, 0.423)), 11.0, vec2(0.023, -0.058), flow_offsets, flow_blend);
		ripples = sample_wave(ripple_normals, mat2(vec2(0.669, -0.743), vec2(0.743, 0.669)), 5.3, vec2(-0.082, -0.029), flow_offsets, flow_blend);
		wave_slope = swell * 0.58 + crosswind * 0.35 + ripples * 0.23;
	}
	vec2 surface_normal = wave_slope;

	// A finer sample only contributes where the eye can resolve capillary waves.
	vec2 footprint_x = dFdx(surface_xz);
	vec2 footprint_y = dFdy(surface_xz);
	float footprint = sqrt(abs(footprint_x.x * footprint_y.y - footprint_x.y * footprint_y.x));
	float pixel_span = max(length(footprint_x), length(footprint_y));
	float rain_crest = 0.0;
	if (weather_rain_intensity > 0.0 && rain_field_span > 0.0) {
		vec2 rain_uv = (surface_xz - rain_field_origin) / rain_field_span;
		vec2 edge = min(rain_uv, vec2(1.0) - rain_uv);
		float within_field = smoothstep(0.0, 0.12, min(edge.x, edge.y));
		float rain_weight = within_field * (1.0 - smoothstep(0.028, 0.14, pixel_span));
		if (rain_weight > 0.0) {
			vec3 impact = textureLod(rain_ripple_field, rain_uv, 0.0).rgb;
			surface_normal += (impact.rg - vec2(0.5)) * (0.27 * rain_weight);
			rain_crest = impact.b * rain_weight;
		}
	} else if (water_surface_river && weather_rain_intensity > 0.0 && pixel_span < 0.13 && length(VERTEX) < 23.0) {
		// The coastal impact field only covers a single elevation. Short-lived
		// river ripples use authored coordinates so they stay put through rebases.
		vec2 p = surface_xz * 2.65;
		vec2 cell = floor(p);
		vec3 random = fract(sin(vec3(dot(cell, vec2(127.1, 311.7)),
				dot(cell, vec2(269.5, 183.3)), dot(cell, vec2(159.3, 257.9)))) * 43758.5453);
		float phase = TIME * (1.12 + random.z * 0.49) + random.x;
		float life = fract(phase);
		// Change the hit location and radius between pulses in each cell.
		vec3 event = fract(random.yzx + floor(phase) * vec3(0.618034, 0.414214, 0.732051));
		float occurrence = step(1.0 - 0.58 * weather_rain_intensity, event.z);
		vec2 offset = fract(p) - mix(vec2(0.27), vec2(0.73), event.xy);
		float distance_to_drop = length(offset);
		float crest = distance_to_drop - (0.018 + life * mix(0.14, 0.29, event.x));
		float width = 0.025 + pixel_span * 0.90;
		float ring = 1.0 - smoothstep(0.0, width, abs(crest));
		float fade = smoothstep(0.0, 0.08, life) * (1.0 - smoothstep(0.17, 0.81, life));
		fade *= (1.0 - smoothstep(0.045, 0.13, pixel_span)) * (1.0 - smoothstep(12.0, 23.0, length(VERTEX)));
		float strength = occurrence * weather_rain_intensity * fade * ring;
		surface_normal += offset / max(distance_to_drop, 0.001) * (0.13 * strength * clamp(crest / width, -1.0, 1.0));
		rain_crest = strength * 0.14;
	}
	float wake_crest = 0.0;
	if (wading_wakes_enabled && wake_field_span > 0.0) {
		vec2 wake_uv = (surface_xz - wake_field_origin) / wake_field_span;
		vec2 edge = min(wake_uv, vec2(1.0) - wake_uv);
		float weight = smoothstep(0.0, 0.035, min(edge.x, edge.y)) * (1.0 - smoothstep(0.045, 0.22, pixel_span));
		if (weight > 0.0) {
			vec3 wake = textureLod(water_wake_field, wake_uv, 0.0).rgb;
			surface_normal += (wake.rg - vec2(0.5)) * (0.32 * weight);
			wake_crest = wake.b * weight;
		}
	}
	float capillary_weight = (1.0 - smoothstep(0.007, 0.032, footprint)) *
			(1.0 - smoothstep(6.0, 17.0, length(VERTEX)));
	vec2 river_footprint_x = dFdx(river_course);
	vec2 river_footprint_y = dFdy(river_course);
	if (capillary_weight > 0.0) {
		// Explicit gradients keep anisotropic mip selection well defined inside this branch.
		if (cascade_pool) {
			const vec2 frequency = vec2(0.89, 0.74);
			vec2 uv = (pool_current_course - vec2(0.0, TIME * 0.83)) * frequency + vec2(0.43, 0.71);
			vec2 capillary = textureGrad(ripple_normals, uv, pool_current_dx * frequency, pool_current_dy * frequency).xy;
			surface_normal += pool_current_frame * (capillary * 2.0 - 1.0) * (0.24 * capillary_weight);
		} else if (water_surface_river) {
			vec2 frequency = vec2(0.89, 0.74);
			vec2 uv = (river_course - vec2(0.0, TIME * water_river_flow_speed * 1.72)) * frequency + vec2(0.43, 0.71);
			vec2 capillary = textureGrad(ripple_normals, uv, river_footprint_x * frequency, river_footprint_y * frequency).xy;
			surface_normal += course_basis * (capillary * 2.0 - 1.0) * (0.24 * capillary_weight);
		} else {
			mat2 rotation = mat2(vec2(0.966, -0.259), vec2(0.259, 0.966));
			vec2 uv = rotation * surface_xz / 0.93 + vec2(0.43, 0.71) + TIME * vec2(0.137, -0.043);
			vec2 capillary = textureGrad(ripple_normals, uv, rotation * footprint_x / 0.93, rotation * footprint_y / 0.93).xy;
			surface_normal += transpose(rotation) * (capillary * 2.0 - 1.0) * (0.30 * capillary_weight);
		}
	}

	
	vec3 up = normalize(view_normal_matrix * vec3(0.0, 1.0, 0.0));
	NORMAL = normalize(view_normal_matrix * vec3(surface_normal.x, 1.0, surface_normal.y));
	vec3 viewer = abs(PROJECTION_MATRIX[3][3]) > 0.5 ? vec3(0.0, 0.0, 1.0) : VIEW;
	if (!FRONT_FACING) {
		if (!underwater_surface_visible) {
			discard;
		}
		EMISSION = sample_water_underside(VERTEX, -viewer, NORMAL, up, SCREEN_UV, PROJECTION_MATRIX, INV_PROJECTION_MATRIX, EXPOSURE) * EXPOSURE;
		NORMAL = -NORMAL;
		ALBEDO = vec3(0.0);
		ROUGHNESS = 1.0;
		SPECULAR = 0.0;
		ALPHA = water_surface_river ? 1.0 - smoothstep(0.0, 1.0, river_backing_fade) : 1.0;
	} else {

		float depth = textureLod(scene_depth, SCREEN_UV, 0.0).r;
		vec3 bed = depth > 0.0 ? view_position(SCREEN_UV, depth, INV_PROJECTION_MATRIX) : VERTEX - up * 40.0;
		float depth_y = max(dot(VERTEX - bed, up), 0.0);
		vec4 depth_gains = vec4(1.0);
		float reflection_normal_strength = 1.0;
		float optical_path = 0.0;
		float optical_far = max(water_optics_fog.y, max(water_optics_fog.x, 0.0) + 0.001);
		if (water_profile_enabled) {
			optical_path = depth > 0.0 ? distance(VERTEX, bed) : optical_far;
			float along_view = clamp(optical_path / optical_far, 0.0, 1.0);
			float below_surface = depth > 0.0 ? clamp(depth_y / optical_far, 0.0, 1.0) : 1.0;
			depth_gains = mix(vec4(1.0), vec4(vec2(along_view), vec2(below_surface)), water_optics_depth);
			surface_normal += wave_slope * (depth_gains.z - 1.0);
			reflection_normal_strength = water_optics_surface.w;
		}
		vec3 optical_normal = normalize(view_normal_matrix * vec3(surface_normal.x, 1.0, surface_normal.y));
		NORMAL = normalize(view_normal_matrix * vec3(surface_normal.x * reflection_normal_strength, 1.0, surface_normal.y * reflection_normal_strength));

		vec2 refraction_uv = SCREEN_UV;
		if (water_profile_enabled) {
			// Displace on the surface plane in meters before projecting into the scene buffers.
			vec3 displacement = (optical_normal - up * dot(optical_normal, up)) * (water_optics_surface.z * depth_gains.y);
			vec4 clip = PROJECTION_MATRIX * vec4(VERTEX + displacement, 1.0);
			if (clip.w > 0.0) {
				vec2 shifted_uv = clip.xy / clip.w * 0.5 + 0.5;
				if (all(greaterThan(shifted_uv, vec2(0.002))) && all(lessThan(shifted_uv, vec2(0.998)))) {
					refraction_uv = shifted_uv;
				}
			}
		} else {
			refraction_uv = clamp(SCREEN_UV + (optical_normal - up).xy * (0.036 * smoothstep(0.0, 1.35, depth_y)),
					vec2(0.002), vec2(0.998));
		}

		float shifted_depth = textureLod(scene_depth, refraction_uv, 0.0).r;
		vec3 shifted_bed = shifted_depth > 0.0 ? view_position(refraction_uv, shifted_depth, INV_PROJECTION_MATRIX) : VERTEX;
		// A refracted sample has to land on an opaque surface below the water plane.
		float shift_fade = water_surface_river ? 0.26 : 0.48;
		float safe_offset = smoothstep(0.012, shift_fade, dot(VERTEX - shifted_bed, up)) *
				smoothstep(0.012, 0.53, VERTEX.z - shifted_bed.z);
		vec3 refracted_bed = mix(bed, shifted_bed, safe_offset);
		vec3 behind = vec3(0.0);
		if (depth > 0.0 || safe_offset > 0.0) {
			behind = textureLod(scene_color, mix(SCREEN_UV, refraction_uv, safe_offset), 0.0).rgb;
		}

		float normal_incidence = water_profile_enabled ? water_optics_surface.y : 0.0204;
		float facing = clamp(dot(viewer, optical_normal), 0.0, 1.0);
		float fresnel = normal_incidence + (1.0 - normal_incidence) * pow(1.0 - facing, 5.0);
		vec3 transmission;
		vec3 water_tint;
		float distant_blend = 0.0;
		float water_opacity = 1.0;
		if (water_profile_enabled) {
			// Depth tint and transmission follow the bed reached by the accepted refraction sample.
			if (depth > 0.0 || safe_offset > 0.0) {
				optical_path = clamp(distance(VERTEX, refracted_bed), 0.0, optical_far);
				if (water_surface_river) {
					// At a shallow shore, limit the grazing camera path by the
					// shorter path of light refracted through the submerged bed.
					float bed_depth = max(dot(VERTEX - refracted_bed, up), 0.0);
					float eye_height = clamp(dot(viewer, up), 0.0, 1.0);
					float inside_cosine = sqrt(1.0 - (1.0 - eye_height * eye_height) / (1.333 * 1.333));
					float shallow_path = min(optical_path, bed_depth / inside_cosine);
					optical_path = mix(shallow_path, optical_path, smoothstep(0.18, 0.78, bed_depth));
				}
			}
			float clear_fraction = clamp((optical_far - optical_path) / (optical_far - water_optics_fog.x), 0.0, 1.0);
			float transmitted = pow(clear_fraction, water_optics_fog.z);
			float optical_depth = clamp(optical_path / optical_far, 0.0, 1.0);
			water_opacity = 1.0 - transmitted;
			// The river takes its depth color from the profile and weather multiplier.
			vec3 absorption = water_surface_river ? vec3(0.0) : vec3(0.36, 0.12, 0.0);
			transmission = transmitted * (vec3(1.0) - absorption * (1.0 - clear_fraction));
			water_tint = mix(water_shallow_color, water_deep_color, optical_depth) * weather_water_tint.rgb;
			distant_blend = smoothstep(57.0, 117.0, length(VERTEX));
			fresnel *= depth_gains.x;
			if (water_surface_river) {
				fresnel *= smoothstep(0.006, 0.085, depth_y);
			} else {
				fresnel = mix(fresnel, 1.0, distant_blend);
			}
		} else {
			transmission = exp(-vec3(0.49, 0.22, 0.145) * min(distance(VERTEX, refracted_bed), 48.0));
			water_tint = mix(vec3(0.063, 0.218, 0.174), vec3(0.013, 0.086, 0.093), smoothstep(0.35, 7.0, depth_y));
		}

		// Each crest moves the shallow foam front. The smaller crosswind pattern breaks it into patches.
		float crest = clamp(swell.x * 0.56 + crosswind.y * 0.38, -0.65, 0.65);
		float shore_depth = depth_y - crest * (water_surface_river ? 0.065 : 0.16);
		float shore_span = water_surface_river ? 0.13 : 0.48;
		float shore = smoothstep(0.008, 0.042, depth_y) * (1.0 - smoothstep(shore_span * 0.25, shore_span, shore_depth));
		float lace = smoothstep(-0.12, 0.34, crosswind.y + ripples.x * 0.66 + crest * 0.38);
		float foam = 0.39 * shore * lace;
		float impact_foam = 0.0;
		if (water_surface_river) {
			// Islands, banks and protruding stones all generate a shallow
			// contact contour in scene depth. Break it with the existing
			// advected normals in river space so it reads as flowing lace.
			vec2 current_ripples = transpose(course_basis) * ripples;
			vec2 current_crosswind = transpose(course_basis) * crosswind;
			float strands = smoothstep(0.036, 0.25, current_ripples.x * 0.59 + current_crosswind.y * 0.41);
			float flow = smoothstep(0.40, 2.90, water_river_flow_speed);
			float resolved = 1.0 - smoothstep(0.10, 0.32, pixel_span);
			foam = 0.17 * flow * resolved * shore * strands;
			float supported = smoothstep(0.021, 0.19, depth_y);
			float rapid_foam = 0.0;
			// The authored receiving pool renders churn and rapids as separate passes.
			if (!cascade_pool && water_river_foam_mask_enabled && rapid_weight > 0.005) {
				float impact_runout = impact_strength * (1.0 - smoothstep(3.6, 15.0, river_impact_flow.x));
				rapid_foam = 0.66 * rapid_weight * supported * river_whitewater(fast_course, fast_dx, fast_dy) *
						(1.0 - 0.59 * impact_runout);
			}
			if (!cascade_pool && impact_strength > 0.0 && river_impact_flow.x < 9.1 && length(VERTEX) < 110.0) {
				float near_strike = 1.0 - smoothstep(1.8, 9.1, river_impact_flow.x);
				float bank = min(river_bank_coordinate, 1.0 - river_bank_coordinate);
				float aerated = river_impact_whitewater(fast_course, fast_dx, fast_dy, river_impact_flow.x, bank);
				impact_foam = aerated * impact_strength * supported * (1.0 - smoothstep(57.0, 110.0, length(VERTEX)));
				impact_foam += (1.0 - impact_foam) * (0.16 * impact_ripple * impact_weight * supported);
				rapid_foam = max(rapid_foam * (1.0 - 0.77 * near_strike), impact_foam);
			}
			foam += (1.0 - foam) * rapid_foam;
		}

		// Water tint and foam are shaded by the same lights and shadows as the shore.
		// Rain on the river disturbs the reflected light without painting bright rings onto it.
		float rain_scatter = rain_crest * (water_surface_river ? 0.18 : 1.0);
		vec3 impact_scatter = vec3(0.065, 0.088, 0.094) * (rain_scatter + wake_crest * 0.85) * (1.0 - foam);
		vec3 foam_tint = mix(vec3(0.53, 0.66, 0.62), vec3(0.65, 0.71, 0.67), smoothstep(0.035, 0.42, impact_foam));
		vec3 surface_color = mix(water_tint * (vec3(1.0) - transmission) * (1.0 - fresnel), foam_tint, foam) + impact_scatter;
		ALBEDO = water_profile_enabled ? water_from_linear(surface_color) : surface_color * weather_water_tint.rgb;
		// Broaden specular highlights only where unresolved normals would flicker.
		vec2 dx = dFdx(surface_normal);
		vec2 dy = dFdy(surface_normal);
		float base_roughness = mix(water_surface_river ? 0.082 + impact_weight * 0.075 : 0.115, 0.31, foam) +
				rain_crest * 0.05 + wake_crest * 0.035;
		float specular_variance = min(0.014, 0.32 * (dot(dx, dx) + dot(dy, dy)));
		ROUGHNESS = sqrt(base_roughness * base_roughness + specular_variance);
		SPECULAR = water_profile_enabled ? 0.0 : sqrt(normal_incidence / 0.16);

		float view_elevation = dot(viewer, up);
		float grazing = 1.0 - smoothstep(0.045, 0.45, view_elevation);
		bool staged_reflection = false;
#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
		// The source belongs to one camera. The same terrain can be drawn in another viewport.
		staged_reflection = water_profile_enabled && !water_surface_river && water_staged_ssr_enabled &&
				all(equal(textureSize(water_ssr_raw, 0), ivec2(ceil(VIEWPORT_SIZE * 0.5)))) &&
				distance(INV_VIEW_MATRIX[3].xyz, water_ssr_eye) < 0.025 &&
				dot(INV_VIEW_MATRIX[0].xyz, water_ssr_camera_right) > 0.99999 &&
				dot(INV_VIEW_MATRIX[2].xyz, water_ssr_camera_backward) > 0.99999 &&
				distance(abs(vec2(PROJECTION_MATRIX[0][0], PROJECTION_MATRIX[1][1])), water_ssr_projection_scale) < 0.001;
#endif
		// Broad waves guide shallow screen-space rays. Fine ripples still affect the lighting normal.
		vec2 broad_slope = (swell * 0.58 + crosswind * 0.14) * depth_gains.z;
		vec2 reflection_slope = mix(surface_normal, broad_slope, grazing);
		if (water_profile_enabled) {
			// A reflected bank follows the main swell without jumping with capillary detail.
			reflection_slope = (water_surface_river ? 0.44 * swell + 0.20 * crosswind + 0.075 * ripples : 0.34 * swell) * depth_gains.z;
		}
		float impact_warp = cascade_pool ? 0.21 : 0.76;
		reflection_slope = mix(reflection_slope, impact_slope * depth_gains.z, impact_weight * impact_warp);
		reflection_slope *= reflection_normal_strength;
		vec3 trace_normal = normalize(view_normal_matrix * vec3(reflection_slope.x, 1.0, reflection_slope.y));
		vec3 reflection = reflect(-viewer, trace_normal);
		vec4 screen_reflection = vec4(0.0);
		float ray_elevation = dot(reflection, up);
		float full_trace_elevation = water_surface_river ? 0.065 : 0.10;
		float reflection_weight = smoothstep(0.002, full_trace_elevation, ray_elevation) *
				smoothstep(0.015, full_trace_elevation, view_elevation);
		float trace_facing = water_profile_enabled ? max(view_elevation, 0.0) : facing;
		vec3 footprint_origin_offset = vec3(0.0);
		vec3 footprint_ray_offset = vec3(0.0);
		if (water_profile_enabled && !water_surface_river && !staged_reflection) {
			// Evaluate the reflected footprint before the per-fragment visibility tests.
			footprint_origin_offset = (dFdy(VERTEX) + dFdx(VERTEX) * 0.54) * 3.75;
			footprint_ray_offset = (dFdy(reflection) + dFdx(reflection) * 0.54) * 3.75;
		}
		if (staged_reflection) {
			// The flat-plane pass owns coverage. Animated surface normals only steer this lookup.
			vec3 plane_normal = normalize(vec3(surface_normal.x, 1.0, surface_normal.y));
			// Map east and north from the water plane into the top-left-origin texture.
			vec2 reflection_warp = vec2(plane_normal.x, -plane_normal.z) * 0.05;
			vec2 reflection_uv = clamp(SCREEN_UV + reflection_warp, vec2(0.0), vec2(1.0));
			vec4 raw_reflection = texture(water_ssr_raw, reflection_uv);
			vec4 filtered_reflection = texture(water_ssr_filtered, reflection_uv);
			screen_reflection = mix(raw_reflection, filtered_reflection, 0.30);
			screen_reflection.a = clamp(screen_reflection.a * 1.30, 0.0, 1.0) * (1.0 - distant_blend);
		} else if (trace_facing < 0.78 && reflection_weight > 0.0 && distant_blend < 1.0) {
			screen_reflection = trace_bank_reflection(VERTEX, reflection, up, ROUGHNESS, grazing, PROJECTION_MATRIX, INV_PROJECTION_MATRIX);
			if (water_profile_enabled && !water_surface_river && grazing > 0.20) {
				float footprint_length = length(footprint_origin_offset);
				float footprint_scale = min(footprint_length, 0.72) / max(footprint_length, 0.0001);
				vec3 first_direction = normalize(reflection + footprint_ray_offset * footprint_scale);
				vec3 second_direction = normalize(reflection - footprint_ray_offset * footprint_scale);
				vec4 first_hit = trace_bank_reflection(VERTEX + footprint_origin_offset * footprint_scale, first_direction, up, ROUGHNESS, grazing, PROJECTION_MATRIX, INV_PROJECTION_MATRIX);
				vec4 second_hit = trace_bank_reflection(VERTEX - footprint_origin_offset * footprint_scale, second_direction, up, ROUGHNESS, grazing, PROJECTION_MATRIX, INV_PROJECTION_MATRIX);
				float neighbor_weight = 0.34 * smoothstep(0.20, 0.45, grazing);
				float center_weight = 1.0 - 2.0 * neighbor_weight;
				// Filter coverage and premultiplied color together so a missed ray fades to the probe.
				vec3 premultiplied_color = screen_reflection.rgb * (screen_reflection.a * center_weight) +
						(first_hit.rgb * first_hit.a + second_hit.rgb * second_hit.a) * neighbor_weight;
				float coverage = screen_reflection.a * center_weight + (first_hit.a + second_hit.a) * neighbor_weight;
				screen_reflection = vec4(premultiplied_color / max(coverage, 0.00001), coverage);
			}
			screen_reflection.a *= reflection_weight * (1.0 - smoothstep(0.61, 0.78, trace_facing)) * (1.0 - distant_blend);
		}
		float transmitted_weight = (water_profile_enabled && !water_surface_river ? 1.0 : 1.0 - fresnel) * (1.0 - foam);
		if (water_profile_enabled) {
			// River reflections replace the same fraction of transmitted and body light.
			float reflected_weight = fresnel * (water_surface_river ? 1.0 : water_opacity) * (1.0 - foam);
			float reflectivity = water_optics_surface.x;
			REFLECTION_OVERRIDE = vec4(water_to_linear(screen_reflection.rgb), screen_reflection.a);
			REFLECTION_WEIGHT = vec4(vec3(reflectivity * reflected_weight), 1.0);
			vec3 reflection_color = water_reflection_tint * weather_water_tint.rgb * ((1.0 - reflectivity) * reflected_weight);
			if (fall_shoulder_reflection.w > 0.0) {
				// The curved approach still shares the river material. Its
				// shallow depth suppresses bank reflections, while the rolling
				// water continues to reflect the broad sky across that join.
				float course = river_course.y;
				float shoulder = smoothstep(fall_shoulder_reflection.x, fall_shoulder_reflection.y, course) *
						(1.0 - smoothstep(fall_shoulder_reflection.y + 0.36, fall_shoulder_reflection.z, course));
				float strip_edge = smoothstep(0.045, 0.20, min(river_bank_coordinate, 1.0 - river_bank_coordinate));
				vec3 horizon_up = normalize(mat3(VIEW_MATRIX) * vec3(0.0, 1.0, 0.0));
				float above_rock = smoothstep(-0.50, 0.67, dot(reflect(-viewer, optical_normal), horizon_up));
				float incident = pow(1.0 - clamp(dot(viewer, optical_normal), 0.0, 1.0), 2.0);
				float crest_light = shoulder * strip_edge * (0.28 + 0.52 * above_rock + 0.20 * incident) * (1.0 - foam * 0.68);
				reflection_color += vec3(0.73, 0.76, 0.71) * weather_water_tint.rgb * (crest_light * fall_shoulder_reflection.w);
			}
			vec3 solar = vec3(0.0);
			if (dot(water_solar_direction, water_solar_direction) > 0.0 && any(greaterThan(water_solar_radiance, vec3(0.0))) &&
					max(water_optics_sun.y, water_optics_sun.w) > 0.0) {
				vec3 sun = normalize(mat3(VIEW_MATRIX) * water_solar_direction);
				float above_horizon = step(0.0001, dot(up, sun));
				float direct_alignment = clamp(dot(reflect(-viewer, optical_normal), sun), 0.0, 1.0);
				float broad = filtered_water_glint(direct_alignment, water_optics_sun.x, specular_variance * 0.18) * water_optics_sun.y;
				// Small surface facets also reflect toward the real sun. Fade the sharp lobe when those facets are unresolved.
				vec3 sparkle_normal = normalize(view_normal_matrix * vec3(surface_normal.x + ripples.x * 0.10, 1.0, surface_normal.y + ripples.y * 0.10));
				float sparkle_alignment = clamp(dot(reflect(-viewer, sparkle_normal), sun), 0.0, 1.0);
				float sparkle = filtered_water_glint(sparkle_alignment, water_optics_sun.z, specular_variance * 0.42) * water_optics_sun.w;
				solar = water_solar_radiance * (broad + sparkle * (1.0 - impact_weight * 0.53)) *
						(above_horizon * depth_gains.w * water_opacity * (1.0 - foam));
			}
			vec3 transmitted_color = water_to_linear(behind) * transmission * transmitted_weight;
			EMISSION = water_from_linear((transmitted_color + reflection_color + solar) * EXPOSURE);
		} else {
			screen_reflection.a *= (1.0 - foam);
			RADIANCE = screen_reflection;
			// Screen color is already lit. Add only its transmitted portion at render exposure.
			EMISSION = behind * transmission * transmitted_weight * EXPOSURE;
		}
		// Mesh banks may end before the terrain fully intersects the surface.
		float bank_edge = min(river_bank_coordinate, 1.0 - river_bank_coordinate);
		ALPHA = water_surface_river ? smoothstep(0.0, 0.061, bank_edge) * smoothstep(0.0, 0.10, depth_y) *
				(1.0 - smoothstep(0.0, 1.0, river_backing_fade)) : 1.0;
	}
}

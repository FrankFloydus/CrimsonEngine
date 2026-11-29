// Distant rain beneath broken storm decks. Only the horizon band's pixels
// sample the field, on the same half-resolution pass as the clouds.
vec4 weather_rain_curtain(vec3 ray, vec2 bearing, float rain, float thunder, float clear_air) {
	if (rain <= 0.003 || atmospheric_depth <= 0.001 || ray.y < -0.055 || ray.y > 0.20) {
		return vec4(0.0, 0.0, 0.0, 1.0);
	}
	// A shower is a broad local volume. Sampling its depth along the sight
	// line breaks up the repeated columns from a nearly fixed azimuth sample.
	vec2 drift = scud_wind_offset * 0.11 + wind_offset * 0.17;
	vec2 field_uv = bearing * 2.85 - drift + ray.y * vec2(2.75, -1.54);
	vec3 cell = textureLod(cloud_field, vec3(field_uv, 0.37 + ray.y * 2.15), 0.0).rgb;
	float top = mix(0.095, 0.20, cell.g);
	float air_band = smoothstep(-0.055, 0.008, ray.y) * (1.0 - smoothstep(0.045, top, ray.y));
	float shower = smoothstep(0.49, 0.83, cell.r * 0.65 + cell.g * 0.35);
	float cloud_cover = smoothstep(0.18, 0.83, 1.0 - clear_air);
	float rain_opacity = shower * air_band * rain * atmospheric_depth;
	rain_opacity *= mix(0.21, 1.0, cloud_cover) * (0.06 + 0.065 * thunder);
	vec3 rain_color = mix(sky_horizon_fog, cloud_shade_color, 0.24 + thunder * 0.13);
	return vec4(rain_color * rain_opacity, 1.0 - rain_opacity);
}

float weather_bolt_noise(float key) {
	return fract(sin(key * 127.1 + lightning_bolt.x * 31.7) * 43758.5453);
}

float weather_bolt_segment(vec2 point, vec2 start, vec2 end) {
	vec2 segment = end - start;
	float t = clamp(dot(point - start, segment) / max(dot(segment, segment), 0.000001), 0.0, 1.0);
	return length(point - mix(start, end, t));
}

const float BOLT_SEGMENTS = 28.0;

float weather_bolt_band(float t, float frequency, float seed) {
	float cell = floor(t * frequency);
	float blend = fract(t * frequency);
	return mix(weather_bolt_noise(cell + seed), weather_bolt_noise(cell + seed + 1.0), blend) - 0.5;
}

vec2 weather_bolt_knot(float knot, float top, float lower, float width) {
	float t = knot / BOLT_SEGMENTS;
	float steering = (weather_bolt_noise(61.7) - 0.5) * (0.22 * t + 0.36 * t * t);
	float meander = weather_bolt_band(t, 4.0, 48.0) * 0.57;
	float irregularity = weather_bolt_band(t, 13.0, 78.0) * 0.25
			+ (weather_bolt_noise(knot + 8.3) - 0.5) * 0.11;
	float x = (steering + (meander + irregularity) * smoothstep(0.0, 0.21, t)) * width;
	return vec2(x, mix(top, lower, t));
}

float weather_channel_coverage(float distance_to_channel, float radius, float pixel_size) {
	float filter_width = pixel_size * 0.51;
	float coverage = 1.0 - smoothstep(max(0.0, radius - filter_width), radius + filter_width, distance_to_channel);
	return coverage * min(1.0, radius / max(filter_width, 0.00005));
}

// The briefly exposed channel is thinner than its light scattered by the cloud.
vec3 weather_lightning_bolt(vec3 ray, float clear_air) {
	float brightness = lightning_flash * lightning_bolt.y * atmospheric_depth;
	if (brightness <= 0.002) {
		return vec3(0.0);
	}
	float pixel_scale = clamp(fwidth(ray.x) + fwidth(ray.z), 0.00015, 0.0025);
	float horizontal_length = max(length(lightning_direction.xz), 0.01);
	vec2 forward_direction = lightning_direction.xz / horizontal_length;
	float forward = dot(ray.xz, forward_direction);
	if (forward < 0.60) {
		return vec3(0.0);
	}
	vec2 point = vec2(dot(ray.xz, vec2(-forward_direction.y, forward_direction.x)), ray.y) / forward;
	float top = max(0.14, lightning_direction.y / horizontal_length);
	float size = clamp(lightning_bolt.z, 0.0, 1.0);
	float lower = mix(top * 0.63, 0.004, size);
	float width = 0.059 + 0.070 * size;
	if (abs(point.x) > width || point.y < lower - 0.005 || point.y > top + 0.003) {
		return vec3(0.0);
	}

	float along = clamp((top - point.y) / (top - lower), 0.0, 1.0);
	float segment = min(floor(along * BOLT_SEGMENTS), BOLT_SEGMENTS - 1.0);
	float trunk = 1.0;
	for (int offset = -1; offset <= 1; offset++) {
		float index = clamp(segment + float(offset), 0.0, BOLT_SEGMENTS - 1.0);
		vec2 start = weather_bolt_knot(index, top, lower, width);
		vec2 end = weather_bolt_knot(index + 1.0, top, lower, width);
		trunk = min(trunk, weather_bolt_segment(point, start, end));
	}
	float pixel_size = pixel_scale / forward;
	float radius = mix(0.00019, 0.00041, size) * mix(1.0, 0.52, along);
	float trunk_light = weather_channel_coverage(trunk, radius, pixel_size);
	float fork_light = 0.0;
	for (int branch = 0; branch < 4; branch++) {
		float key = float(branch) * 21.0;
		float attach = 7.0 + float(branch) * 4.0 + floor(weather_bolt_noise(key + 76.0) * 3.0);
		vec2 start = weather_bolt_knot(attach, top, lower, width);
		float side = weather_bolt_noise(key + 18.0) > 0.47 ? 1.0 : -1.0;
		float divergence = width * mix(0.24, 0.54, weather_bolt_noise(key + 22.0));
		float drop = (top - lower) * mix(0.14, 0.31, weather_bolt_noise(key + 29.0));
		if (point.y > start.y + pixel_size || point.y < start.y - drop - pixel_size) {
			continue;
		}
		vec2 prior = start;
		for (int piece = 1; piece <= 6; piece++) {
			float t = float(piece) / 6.0;
			float wobble = (weather_bolt_noise(key + 59.0 + float(piece)) - 0.5) * sin(PI * t);
			vec2 next = start + vec2(side * divergence * (t * (0.62 + 0.38 * t) + wobble * 0.33), -drop * t);
			float distance_to_fork = weather_bolt_segment(point, prior, next);
			float fork = weather_channel_coverage(distance_to_fork, radius * (0.57 - 0.42 * t), pixel_size);
			fork_light = max(fork_light, fork * (1.0 - t * 0.73));
			prior = next;
		}
	}
	float halo = 1.0 - smoothstep(0.00045, 0.00245, trunk);
	float escape_from_cloud = max(clear_air * 0.34, smoothstep(0.11, 0.52, along));
	float tip = 1.0 - smoothstep(0.91, 1.0, along);
	vec3 channel_color = mix(vec3(0.79, 0.86, 1.0), lightning_tint, 0.18);
	float emitted_light = trunk_light * 3.85 + fork_light * 1.7 + halo * 0.13;
	return channel_color * emitted_light * brightness * escape_from_cloud * tip;
}

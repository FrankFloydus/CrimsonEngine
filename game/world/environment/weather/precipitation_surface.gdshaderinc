const float REFERENCE_HEIGHT = 720.0;
const float REFERENCE_UNITS_PER_METRE = 70.0;

// Diffuse hemispherical illumination, in linear light, for ice suspended in air.
uniform vec3 sky_irradiance = vec3(0.86, 0.92, 1.0);
uniform float intensity : hint_range(0.0, 1.0) = 1.0;
uniform float outdoor_exposure : hint_range(0.0, 1.0) = 1.0;
uniform vec2 appearance_profile = vec2(1.0, 0.86);
uniform bool lofted = false;
uniform bool close_soft = false;
uniform bool storm_flakes = false;
uniform vec2 spgd_half_size = vec2(0.0);
uniform float lightning_flash : hint_range(0.0, 1.0) = 0.0;
uniform vec3 lightning_direction = vec3(0.0, 1.0, 0.0);
varying float opacity;
varying float grain;
varying float pattern;
varying float pattern_variant;
varying float sparkle;
varying float defocus;
varying float aggregate;
varying float flash_light;

float soft_snow_lobe(vec2 delta, vec2 radii) {
	return 1.0 - smoothstep(0.0, 1.0, length(delta / radii));
}

void vertex() {
	vec3 center = MODEL_MATRIX[3].xyz;
	vec3 eye = INV_VIEW_MATRIX[3].xyz - center;
	float distance_m = max(0.001, length(eye));
	grain = INSTANCE_CUSTOM.x;
	pattern_variant = floor(INSTANCE_CUSTOM.w * 16.0);
	pattern = (pattern_variant + 0.5) * (TAU / 16.0);
	float age = INSTANCE_CUSTOM.z;
	float angle = INSTANCE_CUSTOM.y + age * mix(-2.5, 2.35, INSTANCE_CUSTOM.w) * appearance_profile.y;
	vec3 right = INV_VIEW_MATRIX[0].xyz;
	vec3 up = INV_VIEW_MATRIX[1].xyz;
	vec3 path = normalize(MODEL_MATRIX[1].xyz);
	vec2 projected = vec2(dot(path, right), dot(path, up));
	float sweep = COLOR.r * (1.0 - smoothstep(0.25, 0.78, grain)) * length(projected);
	float turn = atan(-projected.x, projected.y) - angle;
	if (lofted || close_soft) {
		angle += atan(sin(turn), cos(turn)) * sweep;
	}
	vec3 across = right * cos(angle) + up * sin(angle);
	vec3 along = up * cos(angle) - right * sin(angle);
	aggregate = smoothstep(0.955, 0.998, grain);
	float joined_flake = smoothstep(0.9975, 1.0, grain);
	float diameter = (0.018 + 0.026 * pow(grain, 1.7) + 0.058 * aggregate + 0.054 * joined_flake)
			* appearance_profile.x;
	if (lofted) {
		// The camera effect uses a larger, sparse flake than the SPGD snowfield.
		diameter = mix(12.0, 36.0, grain) / 70.0;
	}
	float depth = max(0.01, dot(eye, INV_VIEW_MATRIX[2].xyz));
	float angular_unit = depth * 2.0 / (abs(PROJECTION_MATRIX[1][1]) * REFERENCE_HEIGHT);
	float pixel = angular_unit * REFERENCE_HEIGHT / VIEWPORT_SIZE.y;
	float apparent_limit = angular_unit * (mix(3.6, 9.0, aggregate) + 6.0 * joined_flake);
	// Fine grains contribute partial coverage. The few joined flakes retain
	// enough projected area for their internal structure to be seen up close.
	float footprint = max(min(diameter, apparent_limit), 1.58 * pixel);
	float visibility = pow(min(1.0, diameter / footprint), 1.38);
	if (storm_flakes) {
		// Narrow the middle-distance flakes and compensate their reduced area in alpha.
		float projected_width = footprint / angular_unit;
		float midrange = smoothstep(1.58, 2.45, projected_width)
				* (1.0 - smoothstep(4.2, 6.8, projected_width)) * (1.0 - aggregate);
		float footprint_scale = 1.0 - 0.15 * midrange;
		footprint *= footprint_scale;
		visibility /= footprint_scale * footprint_scale;
	}
	float near_fade = smoothstep(0.30, 1.10, distance_m);
	defocus = 1.0 - smoothstep(0.68, 2.0, distance_m);
	float air_transmission = 1.0 - 0.37 * smoothstep(6.0, 25.0, distance_m);
	flash_light = lightning_flash * mix(0.10, 0.48, smoothstep(-0.30, 0.90, dot(-eye / distance_m, lightning_direction)));
	opacity = COLOR.a * near_fade * visibility * air_transmission;
	if (!lofted && !close_soft) {
		opacity *= mix(outdoor_exposure, 1.0, smoothstep(0.95, 5.6, distance_m));
	}
	if (lofted) {
		opacity *= 0.90 * smoothstep(0.0, 0.08, intensity) * (1.0 - smoothstep(16.0, 28.0, distance_m));
	}
	float tumble = 0.82 + 0.18 * abs(sin(age * 2.3 + pattern));
	float swept_area = 1.0 + 0.38 * sweep;
	vec2 span = footprint * vec2(tumble, swept_area);
	if (!lofted && !close_soft) {
		// Vary the tiny crystal silhouettes without changing their projected area.
		float oval = mix(0.89, 1.12, fract(pattern * 3.81));
		float aspect = mix(1.0 / sqrt(swept_area), oval, 1.0 - smoothstep(0.62, 0.91, grain));
		span = footprint * sqrt(swept_area) * vec2(tumble * aspect, 1.0 / aspect);
	}
	if (close_soft) {
		span = angular_unit * mix(10.0, 26.0, grain) * vec2(tumble, 1.0);
		opacity = COLOR.a * smoothstep(0.24, 0.56, distance_m)
				* (1.0 - smoothstep(4.0, 9.0, distance_m)) * 0.40;
	}
	vec3 normal = eye / distance_m;
	MODELVIEW_MATRIX = VIEW_MATRIX * mat4(vec4(across * span.x, 0.0), vec4(along * span.y, 0.0),
			vec4(normal, 0.0), vec4(center, 1.0));
	// Keep unused layers simulated while clipping their quads behind the camera.
	if (COLOR.a <= 0.0) {
		MODELVIEW_MATRIX[3].xyz = vec3(0.0, 0.0, 1.0);
	}
	MODELVIEW_NORMAL_MATRIX = mat3(VIEW_MATRIX) * mat3(across, along, normal);
	POSITION = PROJECTION_MATRIX * MODELVIEW_MATRIX * vec4(VERTEX, 1.0);
	if (spgd_half_size.x > 0.0 && COLOR.a > 0.0) {
		// Rotate in screen proportions so a wide viewport does not stretch flakes.
		vec2 corner = (2.0 * UV - 1.0) * spgd_half_size;
		float rotation = pattern + INSTANCE_CUSTOM.z + 0.32 * sin(INSTANCE_CUSTOM.z * 2.0 + pattern);
		float cosine = cos(rotation);
		float sine = sin(rotation);
		corner = mat2(vec2(cosine, sine), vec2(-sine, cosine)) * corner;
		float aspect_scale = sqrt(VIEWPORT_SIZE.x / VIEWPORT_SIZE.y);
		corner *= vec2(1.0 / aspect_scale, aspect_scale);
		POSITION = PROJECTION_MATRIX * VIEW_MATRIX * vec4(center, 1.0);
		POSITION.xy += corner / REFERENCE_UNITS_PER_METRE;
		opacity = COLOR.a * near_fade * visibility * air_transmission
				* mix(outdoor_exposure, 1.0, smoothstep(0.95, 5.6, distance_m));
	}
	sparkle = spgd_half_size.x > 0.0 ? 1.0 : 0.96 + 0.15 * sin(age * 2.8 + pattern);
}

void fragment() {
	vec2 p = UV * 2.0 - 1.0;
	float r = length(p);
	if (close_soft) {
		ALBEDO = sky_irradiance * 0.68 + vec3(0.71, 0.81, 0.92) * flash_light * 0.20;
		ALPHA = opacity * exp(-4.8 * r * r) * (1.0 - smoothstep(0.71, 1.0, r));
	} else if (spgd_half_size.x > 0.0) {
		// A soft irregular aggregate with off-center lobes, kept within the card.
		float variation = fract(pattern_variant * 0.618 + 0.27);
		float bulk = soft_snow_lobe(p - vec2(-0.11, 0.035), vec2(0.76, mix(0.52, 0.73, variation)));
		float branch = soft_snow_lobe(p - vec2(0.31, mix(-0.24, 0.27, variation)), vec2(0.48, 0.41));
		float fleck = soft_snow_lobe(p - vec2(-0.24, -0.34), vec2(0.32, 0.38));
		float shape = max(bulk, 0.71 * branch) + 0.23 * fleck;
		float distant = smoothstep(0.45, 1.45, length(fwidth(p)));
		float soft_disk = 1.0 - smoothstep(0.04, 0.89, r);
		shape = mix(shape, soft_disk * 0.64, distant);
		ALBEDO = sky_irradiance * 0.93 + vec3(0.71, 0.81, 0.92) * flash_light * 0.26;
		ALPHA = opacity * shape * mix(0.64, 0.86, grain);
	} else {
		float angle = atan(p.y, p.x);
		float contour = 0.77 + 0.09 * sin(2.0 * angle + 1.6 * pattern) + 0.10 * cos(3.0 * angle - 0.64 * pattern)
				+ 0.070 * sin(5.0 * angle + pattern) + 0.048 * cos(8.0 * angle + 2.0 * pattern);
		float resolved = 1.0 - smoothstep(0.28, 0.95, length(fwidth(p)));
		contour = mix(0.84, contour, resolved);
		float rim = clamp(0.030 + 0.063 * aggregate + 0.13 * defocus + 0.40 * fwidth(r), 0.03, 0.47);
		float silhouette = 1.0 - smoothstep(contour - rim, contour + rim, r);
		// Reflecting lobes and translucent gaps resolve on the rare close flakes.
		float lobes = 0.47 + 0.28 * sin(p.x * 8.0 + 2.3 * sin(4.2 * p.y - pattern) + pattern)
				+ 0.24 * cos(p.y * 9.0 - p.x * 4.0 - pattern);
		float ice_coverage = mix(1.0, smoothstep(0.10, 0.77, lobes), resolved * aggregate);
		float crystals = 0.54 + 0.46 * ice_coverage;
		float coverage = 1.0;
		if (!lofted) {
			// Sixteen soft crystals retain their distinct coverage at subpixel scale.
			float coverage_rank = mod(pattern_variant * 11.0 + 3.0, 16.0) / 15.0;
			float fine = (1.0 - smoothstep(0.62, 0.91, grain)) * (1.0 - 0.45 * resolved);
			coverage = 1.0 + 0.24 * fine * (2.0 * coverage_rank - 1.0);
		}
		ALBEDO = sky_irradiance * (1.18 * crystals * sparkle) + vec3(0.71, 0.81, 0.92) * flash_light * crystals * 0.34;
		ALPHA = opacity * silhouette * mix(0.41, 0.53, grain) * (0.53 + 0.47 * ice_coverage) * coverage;
	}
}

shader_type spatial;
render_mode unshaded, blend_add, fog_disabled, cull_disabled, depth_draw_never;

const float REFERENCE_HEIGHT = 720.0;
const float REFERENCE_UNITS_PER_METRE = 70.0;
// Moments of the base streak envelope weighted by its transverse coverage.
const float STREAK_CENTER = 0.44577;
const float STREAK_VARIANCE = 0.03943;

uniform vec3 sky_irradiance = vec3(0.80, 0.90, 1.0);
uniform float daylight : hint_range(0.0, 1.0) = 1.0;
uniform float outdoor_exposure : hint_range(0.0, 1.0) = 1.0;
uniform vec2 appearance_profile = vec2(1.0, 0.95);
uniform float faint_streak_fraction = 0.16;
uniform vec2 spgd_half_size = vec2(0.0);
uniform float lightning_flash : hint_range(0.0, 1.0) = 0.0;
uniform vec3 lightning_direction = vec3(0.0, 1.0, 0.0);
varying float opacity;
varying float grain;
varying float phase;
varying float streak_variant;
varying float contact;
varying float seen_from_below;
varying vec2 axis_x;
varying vec2 axis_z;
varying vec2 axis_up;
varying float impact_span;
varying float distance_fade;
varying float flash_light;

float daytime_fine_streaks() {
	// Heavy-rain materials assign a larger faint fraction. Daylight makes
	// those layers readable even with a narrower, lower-coverage trail.
	return smoothstep(0.16, 0.40, faint_streak_fraction) * smoothstep(0.24, 0.76, daylight);
}

// The source atlas concentrates opacity into a narrow lower portion of the
// projected card. Fit original shapes to aggregate coverage and spread.
float authored_streak_coverage(vec2 coordinates) {
	vec2 variant = fract((streak_variant + 0.5) * vec2(0.618034, 0.754878));
	float tail = smoothstep(0.73, 0.96, variant.x);
	vec2 center = vec2(mix(0.46, 0.56, variant.x), mix(0.59, 0.77, variant.y));
	vec2 spread = vec2(mix(0.033, 0.055, variant.y), mix(0.098, 0.175, variant.x));
	spread.y = mix(spread.y, 0.21, tail);
	float fill = mix(0.006, 0.018, variant.y) * mix(1.0, 0.62, tail);
	float peak = min(0.37, fill / (TAU * spread.x * spread.y));

	// Approximate the pixel's box filter by matching its variance. Preserve
	// integrated coverage as the narrow cross section falls below one pixel.
	vec2 footprint = fwidth(coordinates);
	vec2 filtered_spread = sqrt(spread * spread + footprint * footprint / 12.0);
	vec2 offset = (coordinates - center) / filtered_spread;
	vec2 compensation = spread / filtered_spread;
	float tip = 1.0 - smoothstep(0.92, 1.0, coordinates.y);
	return peak * exp(-0.5 * dot(offset, offset)) * compensation.x * compensation.y * tip;
}

void vertex() {
	vec3 center = MODEL_MATRIX[3].xyz;
	vec3 eye = INV_VIEW_MATRIX[3].xyz - center;
	float range = max(length(eye), 0.01);
	vec3 facing = eye / range;
	vec3 camera_x = INV_VIEW_MATRIX[0].xyz;
	vec3 camera_y = INV_VIEW_MATRIX[1].xyz;
	vec3 right = camera_x;
	vec3 up = camera_y;
	vec3 normal = facing;
	vec3 axis = normalize(MODEL_MATRIX[1].xyz);
	grain = INSTANCE_CUSTOM.x;
	phase = INSTANCE_CUSTOM.y;
	streak_variant = floor(fract(phase * 0.15915494) * 8.0);
	contact = INSTANCE_CUSTOM.w;
	seen_from_below = smoothstep(-0.14, 0.55, -facing.y);
	distance_fade = smoothstep(8.0, 30.0, range);
	flash_light = lightning_flash * mix(0.12, 0.62, smoothstep(-0.25, 0.88, dot(-facing, lightning_direction)));
	opacity = COLOR.a * smoothstep(0.36, 1.65, range) * (1.0 - smoothstep(26.0, 38.0, range));
	// The collision field handles actual roofs. Fade very close drops at the
	// sheltered viewer, while retaining rain on the far side of a doorway.
	opacity *= mix(outdoor_exposure, 1.0, smoothstep(0.95, 5.6, range));
	impact_span = 0.28;
	axis_x = vec2(0.0);
	axis_z = vec2(0.0);
	axis_up = vec2(0.0);
	vec2 size;
	if (contact == 0.0) {
		vec3 side = cross(axis, facing);
		float projected = length(side);
		right = projected > 0.001 ? side / projected : right;
		up = normalize(cross(facing, right));
		// One camera pixel in metres. Widen subpixel drops while conserving their opacity.
		float depth = max(0.01, dot(eye, INV_VIEW_MATRIX[2].xyz));
		float angular_unit = depth * 2.0 / (REFERENCE_HEIGHT * abs(PROJECTION_MATRIX[1][1]));
		float pixel = angular_unit * REFERENCE_HEIGHT / VIEWPORT_SIZE.y;
		float fine = daytime_fine_streaks();
		float diameter = mix(0.0032, 0.0105, grain) * appearance_profile.x * mix(1.0, 0.95, fine);
		float defocus = (1.0 - smoothstep(0.8, 2.7, range)) * mix(0.003, 0.002, fine);
		float width = min(diameter + defocus, 1.6 * angular_unit) + mix(1.55, 1.46, fine) * pixel;
		opacity *= min(1.0, (diameter + pixel * 0.84) / width);
		float exposure = mix(0.025, 0.045, grain) * mix(0.61, 1.23, streak_variant / 7.0);
		exposure *= mix(0.82, 1.12, smoothstep(0.10, 0.74, COLOR.b));
		float trail = length(MODEL_MATRIX[1].xyz) * exposure * projected * appearance_profile.y;
		// Lengthen the exposure without changing the simulated drop velocity.
		trail = min(trail, mix(24.0, 44.0, grain) * angular_unit) * mix(1.0, 1.18, fine);
		size = vec2(width, max(width, trail + diameter + defocus));
	} else {
		vec3 guide = abs(axis.y) > 0.85 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0);
		vec3 tangent = normalize(cross(axis, guide));
		vec3 bitangent = cross(axis, tangent);
		if (contact < 0.0) {
			right = tangent;
			up = bitangent;
			normal = axis;
			size = vec2(mix(0.035, 0.27, clamp(-contact / 0.36, 0.0, 1.0)));
		} else {
			// Project ballistic beads into the eye-facing quad using the actual contact plane.
			axis_x = vec2(dot(tangent, camera_x), dot(tangent, camera_y));
			axis_z = vec2(dot(bitangent, camera_x), dot(bitangent, camera_y));
			axis_up = vec2(dot(axis, camera_x), dot(axis, camera_y));
			size = vec2(impact_span);
			opacity *= 1.0 - smoothstep(6.5, 16.0, range);
		}
	}
	MODELVIEW_MATRIX = VIEW_MATRIX * mat4(vec4(right * size.x, 0.0), vec4(up * size.y, 0.0),
			vec4(normal, 0.0), vec4(center, 1.0));
	// Keep unused layers simulated while clipping their quads behind the camera.
	if (COLOR.a <= 0.0) {
		MODELVIEW_MATRIX[3].xyz = vec3(0.0, 0.0, 1.0);
	}
	MODELVIEW_NORMAL_MATRIX = mat3(VIEW_MATRIX) * mat3(right, up, normal);
	POSITION = PROJECTION_MATRIX * MODELVIEW_MATRIX * vec4(VERTEX, 1.0);
	if (spgd_half_size.x > 0.0 && COLOR.a > 0.0) {
		// The rain vertex pass projects the center and its trailing endpoint
		// separately, then interpolates in clip space using the authored corner.
		vec4 lead = PROJECTION_MATRIX * VIEW_MATRIX * vec4(center, 1.0);
		vec4 trail = PROJECTION_MATRIX * VIEW_MATRIX
				* vec4(center + MODEL_MATRIX[1].xyz / 15.0, 1.0);
		vec2 corner = (2.0 * UV - 1.0) * spgd_half_size;
		POSITION = mix(trail, lead, (corner.y + 1.0) * 0.5);
		// Filter subpixel widths so the narrow trail remains continuous under camera motion.
		float coverage_width = 2.0 * abs(POSITION.w) / VIEWPORT_SIZE.x;
		float half_width = max(spgd_half_size.x / REFERENCE_UNITS_PER_METRE, coverage_width);
		POSITION.x += (2.0 * UV.x - 1.0) * half_width;
		POSITION.y += corner.y / REFERENCE_UNITS_PER_METRE;
		opacity = COLOR.a * smoothstep(0.40, 1.25, range)
				* mix(outdoor_exposure, 1.0, smoothstep(0.95, 5.6, range));
	}
}

void fragment() {
	vec2 uv = vec2(UV.x - 0.5, 0.5 - UV.y);
	float shape;
	float reflected;
	vec3 minimum_reflection = vec3(0.0);
	if (contact > 0.0) {
		vec2 p = uv * impact_span;
		float footprint = max(0.0004, max(fwidth(p.x), fwidth(p.y)) * 0.65);
		shape = 0.0;
		for (int i = 0; i < 6; i++) {
			float random_bead = fract(sin(float(i) * 51.3 + phase * 15.7) * 1734.16);
			if (float(i) > 1.0 + 2.3 * grain + 2.0 * fract(phase * 2.7)) {
				break;
			}
			float angle = phase + TAU * (float(i) + 0.65 * random_bead) / 6.0;
			vec2 side = cos(angle) * axis_x + sin(angle) * axis_z;
			float upward = (0.52 + 0.86 * random_bead) * mix(0.70, 1.0, grain);
			float outward = mix(0.10, 0.50, fract(random_bead * 7.13));
			float height = upward * contact - 4.9 * contact * contact;
			vec2 bead = side * (0.005 + outward * contact) + axis_up * max(0.0, height);
			vec2 trail = (side * outward + axis_up * (upward - 9.8 * contact)) * 0.008;
			vec2 offset = p - bead;
			offset -= trail * clamp(dot(offset, trail) / max(dot(trail, trail), 0.000001), -1.0, 0.0);
			float radius = mix(0.0026, 0.0060, random_bead) * (0.65 + 0.45 * grain);
			float coverage = exp(-1.4 * dot(offset, offset) / max(0.000001, radius * radius + footprint * footprint));
			coverage *= min(1.0, radius * radius / (footprint * footprint)) * smoothstep(-0.010, 0.001, height);
			coverage *= 0.38 + 0.35 * fract(random_bead * 13.26);
			shape = max(shape, coverage);
		}
		shape *= 1.0 - smoothstep(0.125, 0.22, contact);
		reflected = 0.38 + 0.26 * grain;
	} else if (contact < 0.0) {
		float radial = 2.0 * length(uv);
		float rim = abs(radial - 0.78);
		float aa = clamp(fwidth(radial) * 0.55, 0.012, 0.22);
		shape = (1.0 - smoothstep(0.014, 0.07 + aa, rim)) * (1.0 - smoothstep(0.08, 0.36, -contact));
		shape *= 0.68 + 0.32 * cos(atan(uv.y, uv.x) + phase);
		reflected = 0.61;
	} else if (spgd_half_size.x > 0.0) {
		shape = authored_streak_coverage(UV);
		// Preserve readable glints under the scene's tone mapping without
		// widening the authored mask or the closest streaks.
		reflected = mix(0.90, 1.08, seen_from_below);
		minimum_reflection = vec3(0.38, 0.43, 0.48);
	} else {
		float along = uv.y + 0.5;
		float fine = daytime_fine_streaks();
		float width = mix(0.52, 1.0, sin(PI * clamp(along, 0.0, 1.0)));
		float across = 2.0 * uv.x / width;
		float sleeve = exp(-2.7 * across * across);
		float axial = smoothstep(0.0, 0.19, along) * (1.0 - smoothstep(0.53, 1.0, along));
		// Eight procedural masks vary head and tail coverage with stable particle ranks.
		vec2 mask_rank = fract((streak_variant + 0.5) * vec2(0.381966, 0.732051));
		float offset = along - STREAK_CENTER;
		float tip_weight = 1.0 + mix(-1.7, 1.7, mask_rank.x) * offset;
		float tail_weight = 1.0 + mix(-3.2, 5.5, smoothstep(0.1, 0.9, mask_rank.y))
				* (offset * offset - STREAK_VARIANCE);
		axial *= mix(tip_weight, tail_weight, 0.66);
		float glint_along = 0.30 + 0.19 * mask_rank.y;
		float glint = exp(-11.0 * (along - glint_along) * (along - glint_along)
			- 3.7 * (across - 0.10) * (across - 0.10));
		float intermittent = mix(0.38, 1.0, pow(fract(phase * 0.58), 1.23));
		float core = exp(-7.2 * across * across);
		shape = mix(core, sleeve, mix(0.77, 0.72, fine)) * axial * mix(0.29, 0.54, grain) * intermittent
			* mix(1.0, 0.59, seen_from_below) * mix(1.0, 0.56, distance_fade);
		float visibility_rank = fract(phase * 91.37);
		shape *= mix(0.34, 1.0, smoothstep(faint_streak_fraction - 0.09,
				faint_streak_fraction, visibility_rank));
		// A smaller set of crisp cores stays legible against a dark storm. Leave
		// the distant ranks soft so they don't become a field of bright needles.
		float readable_core = smoothstep(0.62, 0.96, visibility_rank) * (1.0 - distance_fade * 0.77);
		shape += core * axial * intermittent * readable_core * 0.22;
		// Keep the rain field and its impacts intact. Thin the visible sheet
		// optically using a stable variation for each airborne drop.
		float daylight_coverage = mix(0.72, 1.0, smoothstep(0.18, 0.71, visibility_rank));
		shape *= mix(1.0, daylight_coverage, fine);
		float catch_light = (0.18 + grain * 0.24) * glint * mix(1.0, 0.82, fine);
		reflected = (mix(0.26, 0.39, seen_from_below) + catch_light + readable_core * core * 0.17) * mix(1.0, 1.29, fine);
		minimum_reflection = vec3(0.18, 0.204, 0.235) * (0.72 + 0.32 * glint + 0.32 * readable_core * core)
				* (1.0 - smoothstep(0.04, 0.38, daylight));
		minimum_reflection *= 1.0 + 0.43 * glint * smoothstep(0.58, 0.95, visibility_rank);
	}
	vec3 tint = vec3(0.85, 0.90, 0.95);
	// Alpha-weighted additive light keeps a drop from darkening the scene behind it.
	ALBEDO = max(sky_irradiance * reflected + tint * mix(0.002, 0.022, daylight), minimum_reflection)
			+ tint * flash_light * (0.23 + reflected * 0.44);
	ALPHA = shape * opacity;
}

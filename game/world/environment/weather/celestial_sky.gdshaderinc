group_uniforms Celestial;
uniform float sun_disc_visibility : hint_range(0.0, 1.0) = 1.0;
uniform float sun_glare_visibility : hint_range(0.0, 1.0) = 1.0;
uniform float sun_occlusion_visibility : hint_range(0.0, 1.0) = 1.0;
uniform vec3 sun_cloud_light = vec3(0.6, 0.52, 0.39);
uniform vec3 cloud_key_direction = vec3(0.58, 0.52, -0.63);
uniform vec2 moon_visibility = vec2(1.0);
uniform vec2 moon_shadow_visibility = vec2(0.0);
uniform vec4 aurora_weights = vec4(0.0);
uniform float aurora_ribbon_phase = 0.0;
uniform bool aurora_mesh_enabled = false;
uniform sampler2DArray aurora_ribbon_directions : repeat_disable, filter_linear;
uniform sampler2DArray aurora_ribbon_art : repeat_enable, filter_linear_mipmap;
uniform float celestial_time = 0.0;
// Shared model opacity, root yaw, and the two eye texture cycles.
uniform vec4 soul_cairn_motion = vec4(0.0);
// Swirl cycles at 200, 80 and 133 1/3 seconds, plus the nebula tint cycle.
uniform vec4 soul_cairn_layers = vec4(0.0);
uniform vec2 soul_cairn_pulses = vec2(0.0);
// Model opacity, root yaw, aurora group yaw and 200-second scroll phase.
uniform vec4 sovngarde_motion = vec4(0.0);
// The two sun rotations, solar alpha and the 80-second swirl phase.
uniform vec4 sovngarde_sun_tracks = vec4(0.0);
// The two independent star gains, nebula gain and 133 1/3-second swirl phase.
uniform vec4 sovngarde_nebula_tracks = vec4(0.0);
// Model opacity, root yaw and 200 / 66 2/3-second scroll phases.
uniform vec4 apocrypha_motion = vec4(0.0);
uniform vec3 sky_style = vec3(0.0, 0.0, 1.0);
uniform float sky_eye_height = 0.0;
uniform vec3 sky_horizon_fog = vec3(0.48, 0.64, 0.74);
uniform vec3 sky_near_fog = vec3(0.35, 0.49, 0.59);
uniform vec3 sky_distant_fog = vec3(0.48, 0.64, 0.74);
uniform float sky_distant_fog_opacity : hint_range(0.0, 1.0) = 0.0;
uniform vec3 horizon_air_offset = vec3(0.0);
uniform vec3 lower_air_offset = vec3(0.0);
uniform vec3 upper_air_offset = vec3(0.0);
uniform float source_sky_palette_floor = 0.0;
uniform vec3 source_sky_fog_far = vec3(0.0);
group_uniforms;

// The two reference billboards use separate half-extents at the same depth.
const vec2 MOON_HALF_ANGLE_TANGENTS = vec2(90.0, 40.0) / 512.0;
const float MOON_LIMB_OUTER = 1.055;

float celestial_horizon() {
	float height = clamp(sky_eye_height, -2000.0, 9500.0);
	return -sign(height) * sqrt(abs(height) * (2.0 / 6371000.0));
}

vec3 celestial_style_palette(vec3 color, float elevation, float style) {
	if (style < 0.5) {
		return color;
	}
	if (style < 1.5) {
		vec3 tint = mix(vec3(0.14, 0.24, 0.21), vec3(0.045, 0.15, 0.19), elevation);
		return color * vec3(0.67, 0.83, 0.85) + tint;
	}
	if (style < 2.5) {
		return color * vec3(0.29, 0.22, 0.43) + vec3(0.09, 0.028, 0.14) * (1.0 - elevation * 0.52);
	}
	if (style < 3.5) {
		return color * vec3(0.67, 0.35, 0.36) + vec3(0.19, 0.026, 0.031) * (1.0 - elevation);
	}
	return color * vec3(0.59, 0.48, 0.45) + vec3(0.15, 0.081, 0.048) * (1.0 - elevation * 0.74);
}

float celestial_elevation_ramp(float elevation, float start, float end) {
	return clamp((elevation - start) / (end - start), 0.0, 1.0);
}

vec3 celestial_palette_weights(float elevation) {
	// The horizon gives way to the lower sky first. The upper sky starts
	// near 18 degrees and builds across the rest of the dome.
	float horizon = 1.0
			- 0.54 * celestial_elevation_ramp(elevation, 2.1, 9.7)
			- 0.31 * celestial_elevation_ramp(elevation, 9.7, 14.5)
			- 0.15 * celestial_elevation_ramp(elevation, 14.5, 18.5);
	float upper = 0.55 * celestial_elevation_ramp(elevation, 17.8, 34.9)
			+ 0.27 * celestial_elevation_ramp(elevation, 34.9, 47.0)
			+ 0.12 * celestial_elevation_ramp(elevation, 47.0, 59.0)
			+ 0.06 * celestial_elevation_ramp(elevation, 59.0, 90.0);
	return vec3(horizon, 1.0 - horizon - upper, upper);
}

// The three weather colors are independent contributions. The source dome's
// vertex weights do not sum to one. These angular samples aggregate equivalent
// rings of the original dome without retaining its geometry.
const vec4 ATMOSPHERE_PALETTE_RINGS[13] = {
	vec4(2.09, 255.0, 0.0, 0.0),
	vec4(3.58, 238.0, 18.0, 0.0),
	vec4(5.63, 205.0, 56.0, 0.0),
	vec4(9.67, 125.0, 146.0, 0.0),
	vec4(14.51, 40.0, 232.0, 0.0),
	vec4(18.00, 5.0, 255.0, 4.0),
	vec4(19.39, 2.0, 255.0, 5.0),
	vec4(26.84, 0.0, 196.0, 78.0),
	vec4(34.92, 0.0, 120.0, 149.0),
	vec4(47.045, 0.0, 47.0, 212.0),
	vec4(59.06, 0.0, 16.0, 240.0),
	vec4(73.935, 0.0, 3.0, 251.0),
	vec4(90.0, 0.0, 0.0, 255.0)
};

vec3 source_palette_weights(float elevation) {
	for (int i = 1; i < 13; i++) {
		vec4 next = ATMOSPHERE_PALETTE_RINGS[i];
		if (elevation <= next.x) {
			vec4 previous = ATMOSPHERE_PALETTE_RINGS[i - 1];
			return mix(previous.yzw, next.yzw, celestial_elevation_ramp(elevation, previous.x, next.x)) / 255.0;
		}
	}
	return vec3(0.0, 0.0, 1.0);
}

vec3 sky_air_palette_with_offsets(vec3 ray, float offset_gain) {
	float elevation = clamp(ray.y - (source_weather_grade ? 0.0 : celestial_horizon()), 0.0, 1.0);
	float degrees_above_horizon = degrees(asin(elevation));
	vec3 weights = source_weather_grade ? source_palette_weights(degrees_above_horizon)
			: celestial_palette_weights(degrees_above_horizon);
	vec3 air_horizon = max(vec3(0.0), horizon_color + horizon_air_offset * offset_gain);
	vec3 air_lower = max(vec3(0.0), sky_lower_color + lower_air_offset * offset_gain);
	vec3 air_upper = max(vec3(0.0), zenith_color + upper_air_offset * offset_gain);
	vec3 color = weights.x * air_horizon + weights.y * air_lower + weights.z * air_upper;
	if (source_weather_grade) {
		// These inputs also drive the lower sky continuation and already include
		// the floor. The atmosphere pass adds the floor once after weighting RGB.
		color += vec3(source_sky_palette_floor * (1.0 - dot(weights, vec3(1.0))));
	}
	return mix(celestial_style_palette(color, elevation, sky_style.x),
			celestial_style_palette(color, elevation, sky_style.y), sky_style.z);
}

vec3 sky_air_palette(vec3 ray) {
	return sky_air_palette_with_offsets(ray, 1.0);
}

vec3 source_atmosphere_background(vec3 ray, vec3 palette) {
	// The camera-centered dome lets the distant fog show through its rim.
	// Apply that vertex opacity before adding clouds, stars, and glare.
	float elevation = degrees(asin(clamp(ray.y, 0.0, 1.0)));
	float opacity = (56.0 * celestial_elevation_ramp(elevation, 0.0, 0.466)
			+ 149.0 * celestial_elevation_ramp(elevation, 0.466, 1.476)
			+ 50.0 * celestial_elevation_ramp(elevation, 1.476, 2.087)) / 255.0;
	return mix(source_sky_fog_far, palette, opacity);
}

vec3 sky_horizon_close(vec3 ray, vec3 sky_color, float wet_weight) {
	float elevation = ray.y - celestial_horizon();
	float local_fog = clamp(mist, 0.0, 1.0);
	float atmosphere = smoothstep(-0.036 - local_fog * 0.020, 0.026 + local_fog * 0.014, elevation);
	float ground_fill = 0.73 + 0.27 * clamp(1.0 + elevation, 0.0, 1.0);
	vec3 fog_color = mix(sky_near_fog, sky_horizon_fog, smoothstep(-0.29, -0.031, elevation));
	vec3 closure = mix(horizon_color, fog_color, 0.28 + 0.40 * local_fog) * ground_fill;
	closure = mix(celestial_style_palette(closure, 0.0, sky_style.x),
			celestial_style_palette(closure, 0.0, sky_style.y), sky_style.z);
	vec3 dry_sky = mix(closure, sky_color, atmosphere);
	// The same limit that colors distant geometry should color the air just
	// above it. Continue that air below eye level, including on an empty horizon.
	float wet_air = 1.0 - smoothstep(0.003 + 0.014 * local_fog,
			0.064 + 0.062 * local_fog, elevation);
	float haze_weight = max(wet_weight, smoothstep(0.64, 0.92, local_fog));
	// Let the clear palette return above the horizon while the air continues
	// into the lower hemisphere when no distant geometry covers the sky.
	float dry_air = 1.0 - smoothstep(0.004, 0.037, elevation);
	float dry_match = (1.0 - haze_weight) * dry_air * sky_distant_fog_opacity;
	float wet_match = haze_weight * wet_air * smoothstep(0.20, 0.88, sky_distant_fog_opacity);
	float fog_match = dry_match + wet_match;
	// Above open terrain the air contributes its opacity-weighted radiance.
	return dry_sky * (1.0 - fog_match) +
			sky_distant_fog * (wet_match + dry_match * sky_distant_fog_opacity);
}

float celestial_hash(vec3 point) {
	point = fract(point * vec3(0.1031, 0.11369, 0.13787));
	point += dot(point, point.yxz + 19.19);
	return fract((point.x + point.y) * point.z);
}

float celestial_value_noise(vec3 point) {
	vec3 cell = floor(point);
	vec3 t = fract(point);
	t = t * t * (3.0 - 2.0 * t);
	vec3 axis = vec3(1.0, 0.0, 0.0);
	float low = mix(mix(celestial_hash(cell), celestial_hash(cell + axis.xyz), t.x),
			mix(celestial_hash(cell + axis.yxz), celestial_hash(cell + axis.xxy), t.x), t.y);
	cell.z += 1.0;
	float high = mix(mix(celestial_hash(cell), celestial_hash(cell + axis.xyz), t.x),
			mix(celestial_hash(cell + axis.yxz), celestial_hash(cell + axis.xxy), t.x), t.y);
	return mix(low, high, t.z);
}

vec3 celestial_star_axis(vec3 ray) {
	vec3 pole = source_weather_grade ? normalize(vec3(-0.09, 1.0, -0.35)) : vec3(0.0, 0.7596, -0.6504);
	float spin = cos(star_rotation);
	return ray * spin + cross(pole, ray) * sin(star_rotation) + pole * dot(pole, ray) * (1.0 - spin);
}

vec3 celestial_galaxy(vec3 direction) {
	// The source galactic shell's V gradient in Godot coordinates. Apply
	// this in the rotating star frame, independently of the sky horizon.
	vec3 band_axis = source_weather_grade ? normalize(vec3(-0.5614, -0.5362, -0.0333))
			: normalize(vec3(0.36, 0.81, 0.46));
	float latitude = dot(direction, band_axis);
	float drift = textureLod(cloud_field, direction * 0.46 + vec3(0.72, 0.28, 0.11), 0.0).r - 0.5;
	float band = abs(latitude + drift * 0.15);
	if (band > 0.42) {
		return vec3(0.0);
	}
	vec3 dust = textureLod(cloud_field, direction * 1.75 + vec3(0.27, 0.60, 0.91), 0.0).rgb;
	float fork = abs(latitude - 0.055 + drift * 0.16);
	float lane = exp(-fork * fork * 515.0) * smoothstep(0.29, 0.67, dust.b);
	float cloud = exp(-band * band * 36.0) * smoothstep(0.16, 0.78, dust.r);
	float core = exp(-band * band * 134.0) * smoothstep(0.36, 0.81, dust.g);
	float longitude = 0.52 + 0.48 * smoothstep(-0.7, 0.75, dot(direction, normalize(vec3(-0.75, 0.53, -0.41))));
	return mix(vec3(0.095, 0.132, 0.22), vec3(0.23, 0.18, 0.18), dust.b)
			* (0.076 * cloud + 0.125 * core) * longitude * (1.0 - 0.73 * lane);
}

vec3 celestial_star_tiles(vec3 direction, float pixel_angle) {
	vec3 major = abs(direction);
	vec2 uv;
	float face;
	if (major.x >= major.y && major.x >= major.z) {
		uv = direction.yz / major.x;
		face = sign(direction.x);
	} else if (major.y > major.z) {
		uv = direction.xz / major.y;
		face = 3.0 + sign(direction.y);
	} else {
		uv = direction.xy / major.z;
		face = 7.0 + sign(direction.z);
	}
	vec3 color = vec3(0.0);
	for (int layer = 0; layer < 2; layer++) {
		float grid = 53.0 + float(layer) * 112.0;
		vec2 sample_position = uv * grid + float(layer) * 0.23;
		vec3 tile = vec3(floor(sample_position), face + float(layer) * 17.0);
		float seed = celestial_hash(tile);
		vec2 center = vec2(celestial_hash(tile + 11.73), celestial_hash(tile + 71.31)) * 0.66 + 0.17;
		float distance = length(fract(sample_position) - center);
		float radius = mix(0.022, 0.087, pow(seed, 13.0)) * (1.0 + 0.20 * float(layer));
		float pixel = clamp(pixel_angle * grid * 0.58, 0.019, 0.42);
		float coverage = 1.0 - smoothstep(max(0.0, radius - pixel), radius + pixel, distance);
		coverage *= min(1.0, radius * radius / (pixel * pixel));
		vec3 tint = mix(vec3(0.52, 0.69, 1.0), vec3(1.0, 0.78, 0.57), celestial_hash(tile + 1.97));
		color += tint * coverage * smoothstep(0.76 + 0.10 * float(layer), 0.98, seed)
				* (0.32 + 1.48 * pow(seed, 15.0)) * (1.0 - 0.67 * float(layer));
	}
	return color;
}

vec3 celestial_constellation(vec3 direction, vec3 center, float seed, float pixel_angle) {
	if (dot(direction, center) < 0.979) {
		return vec3(0.0);
	}
	vec3 axis = normalize(cross(center, vec3(0.0, 1.0, 0.0)));
	vec3 up = cross(axis, center);
	vec2 local = vec2(dot(direction, axis), dot(direction, up));
	vec3 glow = vec3(0.0);
	for (int i = 0; i < 6; i++) {
		float node = float(i);
		float identity = node * 1.87 + seed;
		float position = node * 0.035 - 0.084;
		vec2 offset = vec2(position, 0.064 * sin(identity) + 0.016 * sin(identity * 3.0));
		float distance = length(local - offset);
		float radius = 0.0012 + 0.0008 * fract(sin(identity * 9.07) * 271.43);
		float edge = clamp(0.60 * pixel_angle, 0.00045, 0.005);
		float core = 1.0 - smoothstep(max(0.0, radius - edge), radius + edge, distance);
		float bloom = exp(-distance * distance * 435000.0);
		float flux = 0.8 + 0.9 * fract(sin(identity * 27.03) * 492.7);
		vec3 tint = mix(vec3(0.55, 0.73, 1.0), vec3(1.0, 0.88, 0.70), fract(identity));
		glow += tint * (core + bloom * 0.11) * flux * 0.08;
	}
	return glow;
}

vec3 celestial_stars(vec3 ray, bool radiance_pass) {
	vec3 direction = celestial_star_axis(ray);
	vec3 color = celestial_galaxy(direction) * (radiance_pass ? 0.65 : 1.15);
	if (!radiance_pass) {
		float pixel_angle = max(length(fwidth(ray)), 0.0002);
		// Keep fine highlights readable on the display without turning them into bloom halos.
		vec3 star_points = celestial_star_tiles(direction, pixel_angle) * 0.85;
		float point_luminance = dot(star_points, vec3(0.2126, 0.7152, 0.0722));
		const float point_luminance_limit = 0.24;
		color += star_points * (point_luminance_limit / (point_luminance_limit + point_luminance));
		color += celestial_constellation(direction, normalize(vec3(0.51, 0.65, -0.55)), 1.13, pixel_angle);
		color += celestial_constellation(direction, normalize(vec3(-0.73, 0.52, 0.44)), 3.62, pixel_angle);
		color += celestial_constellation(direction, normalize(vec3(0.34, -0.81, 0.47)), 8.71, pixel_angle);
		color += celestial_constellation(direction, normalize(vec3(-0.32, -0.56, -0.76)), 6.31, pixel_angle);
	}
	return color;
}

uniform vec3 lunar_light_direction = vec3(0.52, -0.28, -0.806);

// Low-order coverage and light integral from the two moons' three partial
// phases. The original procedural stone detail stays independent of these profiles.
float moon_phase_transmission(vec2 disk, float phase, bool secunda, float edge) {
	int phase_index = int(round(min(phase, 1.0 - phase) * 8.0));
	if (phase_index <= 0) {
		return 0.0;
	}
	if (phase_index >= 4) {
		return 1.0;
	}
	bool waning = phase < 0.5;
	vec3 masser_limb = waning ? vec3(0.731, 0.242, -0.328) : vec3(0.732, 0.244, -0.355);
	vec3 secunda_limb = waning ? vec3(0.660, 0.135, -0.450) : vec3(0.677, 0.128, -0.434);
	vec3 masser_energy = waning ? vec3(0.404, 0.769, 0.980) : vec3(0.430, 0.755, 0.889);
	vec3 secunda_energy = waning ? vec3(0.404, 0.698, 0.795) : vec3(0.413, 0.617, 0.860);
	int index = phase_index - 1;
	float terminator = (secunda ? secunda_limb[index] : masser_limb[index]) * sqrt(max(1.0 - disk.y * disk.y, 0.0));
	float energy = secunda ? secunda_energy[index] : masser_energy[index];
	float signed_distance = (waning ? disk.x : -disk.x) - terminator;
	return energy * smoothstep(-0.015 - edge * 0.35, 0.11 + edge * 0.35, signed_distance);
}

float celestial_moon_albedo(vec2 disk, vec3 normal, float seed) {
	vec3 surface = normal * 2.5 + vec3(seed * 7.1, seed * 13.5, seed * 3.3);
	float geology = celestial_value_noise(surface) * 0.62 + celestial_value_noise(surface * 2.4) * 0.38;
	float grains = celestial_value_noise(surface * 11.5);
	float craters = 0.0;
	for (int i = 0; i < 7; i++) {
		float id = float(i) + seed * 5.0;
		vec2 center = vec2(celestial_hash(vec3(id, 1.0, 4.0)), celestial_hash(vec3(id, 9.0, 5.0))) * 1.7 - 0.85;
		float scale = 0.065 + 0.17 * celestial_hash(vec3(id, 3.0, 7.0));
		float ring = length((disk - center) * vec2(1.0, 1.16)) / scale;
		float rim = (ring - 0.86) * 6.5;
		craters += 0.22 * exp(-rim * rim)
				- 0.12 * (1.0 - smoothstep(0.17, 0.93, ring));
	}
	float maria = smoothstep(0.30, 0.68, geology);
	return clamp(0.46 + 0.40 * maria + 0.21 * grains + craters, 0.22, 1.25);
}

vec4 celestial_satellite(vec3 ray, vec3 direction, float half_angle_tangent, float phase, vec3 rock, float seed, vec2 visibility, float pixel_angle, bool secunda) {
	float forward = dot(ray, direction);
	float outer_cone = inversesqrt(1.0 + 1.26 * half_angle_tangent * half_angle_tangent);
	if (forward <= outer_cone || (visibility.x <= 0.0 && (!source_weather_grade || visibility.y <= 0.0))) {
		return vec4(0.0);
	}
	vec3 across;
	if (source_weather_grade) {
		// Project the same orbital tangent as the source quad's +U axis.
		across = normalize(vec3(1.0, 0.0, 0.0) - direction.x * direction);
	} else {
		vec3 guide = abs(direction.y) < 0.97 ? vec3(0.0, 1.0, 0.0) : vec3(0.0, 0.0, 1.0);
		across = normalize(cross(direction, guide));
	}
	vec3 up = cross(across, direction);
	vec2 disk = vec2(dot(ray, across), dot(ray, up)) / (forward * half_angle_tangent);
	float radius_squared = dot(disk, disk);
	float outer_edge = clamp(1.4 * pixel_angle / half_angle_tangent, 0.028, 0.18);
	float alpha = (1.0 - smoothstep(1.0 - outer_edge, 1.0 + outer_edge, radius_squared)) * visibility.x;
	float shadow = 0.0;
	if (source_weather_grade) {
		if (max(moon_glare_color.r, max(moon_glare_color.g, moon_glare_color.b)) <= 0.0) {
			return vec4(0.0);
		}
		float rim = sqrt(radius_squared);
		shadow = (1.0 - smoothstep(0.970 - outer_edge * 0.4, 0.997 + outer_edge * 0.4, rim)) * visibility.y;
		alpha *= moon_phase_transmission(disk, phase, secunda, outer_edge);
	}
	if (alpha < 0.001) {
		return vec4(vec3(0.0), shadow);
	}
	vec3 normal = vec3(disk, sqrt(max(0.0, 1.0 - radius_squared)));
	float albedo = celestial_moon_albedo(disk, normal, seed);
	if (source_weather_grade) {
		// Add only the lit phase texture equivalent. The separate radial mask
		// is confined to the stars, including when both moons are new.
		float lunar_light = alpha * albedo * (0.56 + 0.16 * normal.z);
		return vec4(moon_glare_color * rock * lunar_light, shadow);
	}
	// The phase clock fixes how much of the sphere is illuminated. Project
	// the sun onto the moon's own image plane to orient the bright limb.
	vec2 sunward = vec2(dot(lunar_light_direction, across), dot(lunar_light_direction, up));
	float plane_length = length(sunward);
	vec2 phase_axis = plane_length > 0.001 ? sunward / plane_length : vec2(1.0, 0.0);
	float phase_angle = phase * TAU;
	vec3 incident = vec3(phase_axis * abs(sin(phase_angle)), -cos(phase_angle));
	float illuminated = max(dot(normal, incident), 0.0);
	float limb = 0.78 + 0.22 * normal.z;
	float moonlight = (0.018 * night_amount + mix(0.71, 1.18, night_amount) * pow(illuminated, 0.72));
	// In daylight the sky's scattered light fills the unlit part of the disc.
	float occultation = alpha * mix(smoothstep(0.006, 0.080, illuminated), 1.0, night_amount);
	return vec4(rock * albedo * limb * moonlight * alpha, occultation);
}

vec3 aurora_ribbon_light(vec4 ribbon, int layer, vec3 hem, vec3 crown, bool radiance_pass) {
	float phase = aurora_ribbon_phase;
	vec2 drift = vec2(-2.0 * phase, 0.0);
	float opacity = 0.95 + 0.05 * cos(phase * TAU * 3.0);
	if (layer == 1) {
		opacity = 0.85 + 0.15 * cos(phase * TAU * 11.0);
	} else if (layer == 2) {
		drift = vec2(-phase, phase);
		opacity = 0.925 + 0.075 * cos(phase * TAU * 4.0);
	}
	float lift = 1.0 - clamp(ribbon.y, 0.0, 1.0);
	float pattern_lod = radiance_pass ? 3.2 : 1.05;
	float streak = textureLod(aurora_ribbon_art, vec3(ribbon.xy + drift, float(layer)), pattern_lod).r;
	float color_mix = smoothstep(0.14, 0.78, lift);
	vec3 color = mix(hem, crown, color_mix);
	float brightness = mix(1.28, 0.36, smoothstep(0.08, 0.71, lift));
	return color * streak * ribbon.a * opacity * brightness;
}

vec3 celestial_aurora_mesh(vec3 ray, bool radiance_pass) {
	float azimuth = atan(ray.x, -ray.z);
	float elevation = asin(clamp(ray.y, 0.0, 1.0));
	vec2 lookup = sky_mesh_lookup_coordinates(azimuth, elevation);
	float colored_weight = dot(aurora_weights.yzw, vec3(1.0));
	vec3 high_hem = vec3(0.17, 0.98, 0.52);
	vec3 high_crown = vec3(0.46, 0.16, 0.64);
	vec3 low_hem = vec3(0.17, 0.48, 0.97) * aurora_weights.y
			+ vec3(0.16, 0.99, 0.78) * aurora_weights.z + vec3(0.97, 0.58, 0.19) * aurora_weights.w;
	vec3 low_crown = vec3(0.46, 0.22, 0.93) * aurora_weights.y
			+ vec3(0.17, 0.43, 0.88) * aurora_weights.z + vec3(0.87, 0.20, 0.27) * aurora_weights.w;
	float color_shift = 0.14 * (1.0 - cos(aurora_ribbon_phase * TAU));
	vec3 low_color = mix(low_hem, low_crown, color_shift);
	low_crown = mix(low_crown, low_hem, color_shift);
	vec3 light = vec3(0.0);
	for (int layer = 0; layer < 3; layer++) {
		if (aurora_weights.x > 0.0001) {
			vec4 geometry = sky_mesh_sample(aurora_ribbon_directions, lookup, layer);
			light += aurora_ribbon_light(geometry, layer, high_hem, high_crown, radiance_pass) * aurora_weights.x;
		}
		if (colored_weight > 0.0001) {
			vec4 geometry = sky_mesh_sample(aurora_ribbon_directions, lookup, layer + 3);
			light += aurora_ribbon_light(geometry, layer, low_color, low_crown, radiance_pass);
		}
	}
	vec3 weather_tint = mix(vec3(1.0), clamp(sky_static_tint, vec3(0.35), vec3(1.25)), 0.24);
	return light * weather_tint * (radiance_pass ? 0.30 : 1.0);
}

vec3 celestial_aurora(vec3 ray, bool radiance_pass) {
	float weight = dot(aurora_weights, vec4(1.0));
	if (weight < 0.0001 || ray.y <= 0.0) {
		return vec3(0.0);
	}
	if (aurora_mesh_enabled) {
		return celestial_aurora_mesh(ray, radiance_pass);
	}
	vec4 variants = aurora_weights / weight;
	vec3 hem = vec3(0.17, 0.98, 0.52) * variants.x + vec3(0.17, 0.48, 0.97) * variants.y
			+ vec3(0.16, 0.99, 0.78) * variants.z + vec3(0.97, 0.58, 0.19) * variants.w;
	vec3 crown = vec3(0.46, 0.16, 0.64) * variants.x + vec3(0.46, 0.22, 0.93) * variants.y
			+ vec3(0.17, 0.43, 0.88) * variants.z + vec3(0.87, 0.20, 0.27) * variants.w;
	// Bearing is independent of elevation. Soften the footprint at the pole,
	// where horizontal bearing ceases to be a useful coordinate.
	float horizontal = length(ray.xz);
	vec2 bearing = ray.xz / max(horizontal, 0.0001);
	float facing = dot(bearing, vec2(-0.18, -0.984));
	float polar = smoothstep(-0.74, 0.55, facing) * smoothstep(0.10, 0.28, horizontal);
	if (polar < 0.001) {
		return vec3(0.0);
	}
	float angle = atan(ray.y, horizontal);
	float azimuth = atan(bearing.x, -bearing.y);
	float phase = celestial_time;
	float arc = 0.21 + 0.075 * facing + 0.058 * sin(2.0 * azimuth + phase);
	float halo_height = (angle - arc - 0.080) * 3.6;
	float gas = exp(-halo_height * halo_height) * smoothstep(0.025, 0.22, angle);
	// Keep slow ambient color in sky lighting, without resolving tiny ribbons
	// in radiance cubemaps used for reflections and ambient light.
	if (radiance_pass) {
		return hem * gas * polar * weight * 0.040;
	}

	vec3 light = hem * gas * 0.048;
	for (int i = 0; i < 3; i++) {
		float sheet = float(i);
		float x = azimuth - (sheet - 1.0) * 0.41;
		float waves = 0.081 * sin(x * (2.1 + 0.76 * sheet) + phase * (2.0 + sheet) + sheet * 0.81);
		waves += 0.055 * sin(x * (5.8 + 1.3 * sheet) - phase * 2.0 + sheet * 1.5);
		float foot = arc + sheet * 0.134 + waves;
		float height = angle - foot;
		float folded = x + 0.125 * sin(x * 4.5 + sheet + phase * 2.0) - height * (0.16 - 0.15 * sheet);
		vec3 structure = textureLod(cloud_field, vec3(folded * 0.47 - phase / TAU,
				0.22 + sheet * 0.21 + height * 0.54, 0.19 + sheet * 0.25), 0.0).rgb;
		float curtain_span = (1.0 - smoothstep(0.72 + sheet * 0.12, 1.76, abs(x)))
				* smoothstep(0.27, 0.68, structure.g);
		float filament = 0.63 + 0.24 * sin(folded * (43.0 + 15.0 * sheet) + structure.r * 13.0 + phase * 5.0)
				+ 0.13 * sin(folded * (91.0 + 21.0 * sheet) + phase * 9.0);
		float edge = smoothstep(-0.035 - sheet * 0.015, 0.015, height);
		float above_foot = max(height, 0.0);
		float base = edge * exp(-above_foot * (7.9 - 0.58 * sheet + 3.2 * structure.b));
		float tops = smoothstep(-0.02, 0.16 + 0.043 * sheet, height)
				* exp(-above_foot * (3.9 + structure.b * 2.9));
		float hem_energy = mix(0.41, 0.68, structure.r) * base;
		float top_energy = mix(0.12, 0.65, structure.b) * tops;
		light += (hem * hem_energy * (0.44 + 0.56 * filament) + crown * top_energy * filament)
				* curtain_span * (1.0 - sheet * 0.20);
	}
	// The painted weather tint modulates the luminous curtains lightly.
	vec3 weather_tint = mix(vec3(1.0), clamp(sky_static_tint, vec3(0.35), vec3(1.25)), 0.24);
	return light * weather_tint * polar * weight;
}

vec2 sky_model_rotate(vec2 point, float angle) {
	vec2 axis = vec2(cos(angle), sin(angle));
	return vec2(dot(point, vec2(axis.x, -axis.y)), dot(point, axis.yx));
}

float sky_model_band(float elevation, vec2 limits, float softness) {
	return smoothstep(limits.x, limits.x + softness, elevation)
			* (1.0 - smoothstep(limits.y - softness, limits.y, elevation));
}

float sky_model_eye(vec2 plane, float radius, float seed, vec2 drift) {
	vec2 offset = vec2(0.017 * sin(seed * 3.7), 0.025 * cos(seed * 2.6));
	vec2 disk = sky_model_rotate((plane + offset) / radius, seed * 3.3) * vec2(1.15, 0.91);
	float r = length(disk);
	vec2 whirl = sky_model_rotate(disk, r * 2.7 + seed * 4.8);
	vec3 contrast = textureLod(cloud_field, vec3(whirl * 0.43 + drift, seed), 0.0).rgb;
	float distorted_radius = r + (contrast.g - 0.50) * 0.43;
	float iris = exp(-pow((distorted_radius - 0.53) * 4.4, 2.0));
	float tendrils = smoothstep(0.27, 0.75, contrast.r * 0.66 + contrast.b * 0.34);
	return (0.16 + 0.84 * tendrils) * (0.82 * iris + 0.18 * exp(-3.8 * r * r))
			* (1.0 - smoothstep(0.77, 1.05, r));
}

float sky_model_wisp(vec2 bearing, float elevation, vec2 limits, float seed, vec2 drift) {
	float opacity = sky_model_band(elevation, limits, 0.058);
	if (opacity <= 0.0) {
		return 0.0;
	}
	float h = (elevation - limits.x) / (limits.y - limits.x);
	vec2 fold = sky_model_rotate(bearing, h * (1.58 + 0.90 * seed) + seed * 6.28);
	vec3 bend = textureLod(cloud_field, vec3(fold * 0.45 + drift, seed + h * 0.23), 0.0).rgb;
	float filament_height = h - 0.40 * (bend.r - 0.5) - 0.17 * fold.y;
	vec2 threads = fold * 0.34 + vec2(filament_height * 1.08, filament_height * 0.94);
	vec3 details = textureLod(cloud_field, vec3(threads + drift + seed, 0.52 + seed * 1.31), 0.0).rgb;
	float strands = smoothstep(0.28, 0.79, details.r * 0.75 + details.b * 0.25);
	float folds = smoothstep(0.15, 0.74, bend.g) * exp(-pow((filament_height - 0.52) * 1.95, 2.0));
	return opacity * strands * folds;
}

vec3 soul_cairn_pulse_light(vec2 bearing, float elevation, vec3 gas, vec3 fine_gas) {
	if (dot(soul_cairn_pulses, vec2(1.0)) <= 0.0) {
		return vec3(0.0);
	}
	float near_sector = smoothstep(-0.48, 0.77, dot(bearing, vec2(0.8241, 0.5664)));
	float far_sector = smoothstep(-0.44, 0.79, dot(bearing, vec2(0.0645, 0.9979)));
	float first = near_sector * sky_model_band(elevation, vec2(0.201, 0.459), 0.080);
	float second = far_sector * sky_model_band(elevation, vec2(0.122, 0.674), 0.126);
	float gas_density = dot(gas, vec3(0.35, 0.42, 0.23));
	float vapor = smoothstep(0.19, 0.79, gas_density * 0.72 + fine_gas.r * 0.28);
	vec3 light_tint = mix(vec3(0.23, 0.30, 0.50), vec3(0.38, 0.48, 0.64), fine_gas.b);
	return light_tint * dot(soul_cairn_pulses, vec2(first, second)) * vapor;
}

// The shared weather model adds its nebula, six wisps and four high eye
// layers independently. The two brief pulses illuminate localized gas.
vec3 celestial_soul_cairn(vec3 ray, bool radiance_pass) {
	float weight = soul_cairn_motion.x;
	if (weight <= 0.0 || ray.y <= 0.0) {
		return vec3(0.0);
	}
	// The source rotates in XY with Z up. After converting to (x, z, -y),
	// positive planar yaw takes a view ray back to model space.
	vec2 plane = sky_model_rotate(ray.xz, soul_cairn_motion.y);
	float horizontal = length(plane);
	vec2 bearing = plane / max(horizontal, 0.0001);
	float elevation = atan(ray.y, horizontal);
	float common_phase = soul_cairn_motion.w;
	vec2 eye_drift = vec2(common_phase, -soul_cairn_motion.z);
	vec2 swirl_drift = vec2(-common_phase, soul_cairn_layers.x);
	float gas_zone = sky_model_band(elevation, vec2(0.031, 0.987), 0.19);
	vec2 gas_uv = sky_model_rotate(bearing, 0.51 + 0.24 * elevation) * 0.66;
	gas_uv += vec2(elevation * 0.85, elevation * 0.77);
	vec3 gas = textureLod(cloud_field, vec3(gas_uv, 0.29), 0.0).rgb;
	vec3 vapor = textureLod(cloud_field, vec3(gas_uv * 1.73 + vec2(0.37, 0.19), 0.61), 0.0).rgb;
	float cloud = smoothstep(0.19, 0.76, gas.r * 0.78 + vapor.b * 0.22);
	float silver = smoothstep(0.40, 0.88, gas.g * 0.66 + vapor.r * 0.34);
	float stream = smoothstep(0.47, 0.91, textureLod(cloud_field,
			vec3(gas_uv + vec2(common_phase * 3.0, common_phase * 5.0), 0.32), 0.0).g);
	float tint_time = soul_cairn_layers.w;
	vec3 shade = mix(vec3(0.345, 0.333, 0.396), vec3(0.180, 0.231, 0.396), smoothstep(0.0, 0.4, tint_time));
	shade = mix(shade, vec3(0.451, 0.337, 0.518), smoothstep(0.4, 0.8, tint_time));
	shade = mix(shade, vec3(0.345, 0.333, 0.396), smoothstep(0.8, 1.0, tint_time));
	vec3 light = (shade * vec3(0.50, 0.54, 0.76) * cloud * 0.36
			+ vec3(0.48, 0.70, 0.78) * silver * 0.062
			+ vec3(0.49, 0.59, 0.92) * stream * 0.068) * gas_zone;
	if (!radiance_pass) {
		light += soul_cairn_pulse_light(bearing, elevation, gas, vapor);
	}

	if (elevation >= 0.445 && elevation < 1.48) {
		vec3 warm = mix(vec3(1.0, 0.918, 0.725), vec3(1.0, 0.639, 0.529), smoothstep(0.0, 1.0 / 3.0, common_phase));
		warm = mix(warm, vec3(0.843, 0.898, 1.0), smoothstep(1.0 / 3.0, 2.0 / 3.0, common_phase));
		warm = mix(warm, vec3(1.0, 0.918, 0.725), smoothstep(2.0 / 3.0, 1.0, common_phase));
		float wisps = sky_model_wisp(bearing, elevation, vec2(0.445, 1.164), 0.31, swirl_drift)
				+ sky_model_wisp(bearing, elevation, vec2(0.543, 1.428), 0.13, swirl_drift)
				+ sky_model_wisp(bearing, elevation, vec2(0.908, 1.473), 0.71, swirl_drift);
		float pale = sky_model_wisp(bearing, elevation, vec2(0.906, 1.436), 0.52,
				vec2(soul_cairn_layers.y, -soul_cairn_layers.z));
		vec2 upper_drift = vec2(-common_phase * 6.0, soul_cairn_layers.x);
		float indigo = sky_model_wisp(bearing, elevation, vec2(1.051, 1.374), 0.81, upper_drift)
				+ sky_model_wisp(bearing, elevation, vec2(1.129, 1.377), 0.93, upper_drift);
		vec3 upper_tint = mix(vec3(0.35, 0.42, 0.51), vec3(0.35, 0.14, 0.31), smoothstep(0.0, 1.0 / 3.0, common_phase));
		upper_tint = mix(upper_tint, vec3(0.20, 0.40, 0.79), smoothstep(1.0 / 3.0, 2.0 / 3.0, common_phase));
		upper_tint = mix(upper_tint, vec3(0.35, 0.42, 0.51), smoothstep(2.0 / 3.0, 1.0, common_phase));
		light += warm * wisps * 0.075 + vec3(0.75, 0.86, 1.0) * pale * pale * 0.15
				+ upper_tint * indigo * 0.25;
	}
	if (elevation >= 1.025) {
		float outer_eye = sky_model_eye(plane, 0.52, 0.77, eye_drift) * smoothstep(1.025, 1.10, elevation);
		light += vec3(0.17, 0.30, 0.42) * outer_eye * 0.33;
		vec3 core = vec3(
				sky_model_eye(plane, 0.37, 0.37, eye_drift),
				sky_model_eye(plane, 0.36, 0.59, eye_drift),
				sky_model_eye(plane, 0.36, 0.94, -eye_drift));
		light += mat3(vec3(0.43, 0.26, 0.20), vec3(0.23, 0.37, 0.42), vec3(0.26, 0.30, 0.45)) * core
				* (0.29 * smoothstep(1.195, 1.27, elevation));
	}
	return light * weight;
}

float solar_disc_profile(float radius) {
	float core = 0.29 * exp(-pow(radius / 0.017, 2.0));
	float apron = 0.67 * exp(-pow(radius / 0.043, 1.55)) * (1.0 - smoothstep(0.073, 0.123, radius));
	return core + apron;
}

// The two model suns share a zenith center. Their measured near-center UV
// scales from the dome's first ring are 0.55 and 0.36 UV per planar radian.
vec3 sovngarde_suns(vec2 plane, float root_phase) {
	vec2 first = sky_model_rotate(plane, sovngarde_sun_tracks.x * TAU) * vec2(1.12, 0.92);
	vec2 second = sky_model_rotate(plane, sovngarde_sun_tracks.y * TAU) * vec2(0.82, 1.13);
	float first_disk = solar_disc_profile(length(first) * 0.55);
	float second_disk = solar_disc_profile(length(second) * 0.36);
	vec3 tint = mix(vec3(1.0, 0.902, 0.824), vec3(0.824, 1.0, 0.902), smoothstep(0.0, 0.333292, root_phase));
	tint = mix(tint, vec3(0.902, 0.824, 1.0), smoothstep(0.333292, 0.749958, root_phase));
	tint = mix(tint, vec3(1.0, 0.902, 0.824), smoothstep(0.749958, 1.0, root_phase));
	return tint * ((first_disk + second_disk) * 0.30 * sovngarde_sun_tracks.z);
}

vec3 sovngarde_model_stars(vec3 ray, float pixel_angle) {
	float azimuth_scroll = sovngarde_motion.w * TAU;
	float cross_scroll = sovngarde_nebula_tracks.w * TAU;
	vec2 spun = sky_model_rotate(ray.xz, azimuth_scroll);
	vec2 drift = vec2(cos(azimuth_scroll + 1.7), sin(azimuth_scroll + 1.7)) * 0.13;
	vec3 first = normalize(vec3(spun.x + drift.x, ray.y + 0.15, spun.y + drift.y));
	vec3 second = normalize(vec3(spun.y - drift.x, ray.y - 0.19, -spun.x + drift.y));
	vec3 fine = normalize(vec3(ray.y + 0.13 * sin(cross_scroll), spun.y, spun.x + 0.29));
	vec3 bright_stars = celestial_star_tiles(first, pixel_angle) + celestial_star_tiles(second, pixel_angle);
	vec3 faint_stars = celestial_star_tiles(fine, pixel_angle) * vec3(0.85, 0.91, 1.0);
	return (bright_stars * sovngarde_nebula_tracks.x * 0.22 + faint_stars * sovngarde_nebula_tracks.y * 0.12)
			* smoothstep(-0.02, 0.12, ray.y);
}

vec3 celestial_sovngarde(vec3 ray, bool radiance_pass, float pixel_angle) {
	float weight = sovngarde_motion.x;
	if (weight <= 0.0 || ray.y <= -0.02) {
		return vec3(0.0);
	}
	float root_phase = sovngarde_motion.y;
	float scroll = sovngarde_motion.w;
	float common_phase = fract(root_phase * 8.0);
	float color_sweep = smoothstep(0.0, 0.5, root_phase) * (1.0 - smoothstep(0.5, 1.0, root_phase));
	vec2 plane = sky_model_rotate(ray.xz, root_phase * TAU);
	float horizontal = length(plane);
	float elevation = atan(ray.y, horizontal);
	vec2 bearing = plane / max(horizontal, 0.0001);
	vec3 light = vec3(0.0);
	if (elevation > 0.151 && elevation < 1.044) {
		float gas_envelope = sky_model_band(elevation, vec2(0.151, 1.044), 0.18);
		vec2 uv = sky_model_rotate(bearing, elevation * 0.46) * 0.50 + vec2(elevation * 0.74, elevation * 0.21);
		vec3 gas = textureLod(cloud_field, vec3(uv, 0.23), 0.0).rgb;
		vec3 filaments = textureLod(cloud_field, vec3(uv * 1.93 - vec2(0.17, 0.43), 0.62), 0.0).rgb;
		float haze = smoothstep(0.21, 0.84, gas.r * 0.74 + filaments.g * 0.26);
		float gold = smoothstep(0.26, 0.83, gas.g * 0.56 + filaments.b * 0.44);
		float amber = smoothstep(0.39, 0.86, gas.b * 0.41 + filaments.r * 0.59);
		vec3 nebula = vec3(0.36, 0.38, 0.22) * (haze * 0.19 * sovngarde_nebula_tracks.z)
				+ vec3(0.59, 0.37, 0.13) * (gold * gold * 0.077)
				+ vec3(0.50, 0.19, 0.068) * (amber * amber * 0.090);
		float wisp = sky_model_wisp(bearing, elevation, vec2(0.151, 1.038), 0.17,
				vec2(fract(root_phase * 12.0), -scroll));
		vec3 wisp_tint = mix(vec3(0.176, 0.565, 1.0), vec3(1.0, 0.333, 0.176), color_sweep);
		light += nebula * gas_envelope + wisp_tint * wisp * 0.090;
	}

	if (elevation >= 0.187 && elevation < 1.526) {
		vec2 aurora_bearing = sky_model_rotate(bearing, sovngarde_motion.z * TAU);
		vec2 main_span = vec2(0.187, 1.524);
		vec3 lanes = vec3(sky_model_wisp(aurora_bearing, elevation, main_span, 0.28, vec2(-scroll, 0.0)),
				sky_model_wisp(aurora_bearing, elevation, main_span, 0.54, vec2(scroll, 0.0)),
				sky_model_wisp(aurora_bearing, elevation, main_span, 0.83,
						vec2(fract(root_phase * 12.0), -scroll)));
		vec3 amber = mix(vec3(1.0, 0.353, 0.0), vec3(0.0, 0.353, 1.0), color_sweep);
		vec3 blue = mix(vec3(0.0, 0.471, 1.0), vec3(1.0, 0.353, 0.0), color_sweep);
		vec3 lilac = mix(vec3(0.176, 0.565, 1.0), vec3(1.0, 0.333, 0.176), color_sweep);
		light += (amber * lanes.x + blue * lanes.y + lilac * lanes.z) * 0.155;
	}

	if (elevation >= 0.486 && elevation < 1.475) {
		vec2 drift = vec2(-common_phase, scroll);
		vec2 white_drift = vec2(sovngarde_sun_tracks.w, -sovngarde_nebula_tracks.w);
		float narrow = sky_model_wisp(bearing, elevation, vec2(0.558, 1.206), 0.21, drift)
				+ sky_model_wisp(bearing, elevation, vec2(0.640, 1.442), 0.41, drift)
				+ sky_model_wisp(bearing, elevation, vec2(0.922, 1.475), 0.69, drift);
		float whiten = sky_model_wisp(bearing, elevation, vec2(0.486, 1.180), 0.29, white_drift)
				+ sky_model_wisp(bearing, elevation, vec2(0.639, 1.442), 0.50, white_drift)
				+ sky_model_wisp(bearing, elevation, vec2(0.920, 1.439), 0.78, white_drift);
		vec3 swirl_tint = mix(vec3(1.0, 0.918, 0.725), vec3(1.0, 0.639, 0.529),
				smoothstep(0.0, 1.0 / 3.0, common_phase));
		swirl_tint = mix(swirl_tint, vec3(0.843, 0.898, 1.0), smoothstep(1.0 / 3.0, 2.0 / 3.0, common_phase));
		swirl_tint = mix(swirl_tint, vec3(1.0, 0.918, 0.725), smoothstep(2.0 / 3.0, 1.0, common_phase));
		light += swirl_tint * narrow * 0.066 + vec3(1.0, 0.93, 0.79) * whiten * 0.055;
	}

	if (elevation >= 1.043) {
		light += sovngarde_suns(plane, root_phase) * smoothstep(1.043, 1.12, elevation);
	}
	if (elevation >= 1.188) {
		vec2 drift = vec2(common_phase, -fract(root_phase * 12.0));
		float eye = sky_model_eye(plane, 0.37, 0.15, drift) + sky_model_eye(plane, 0.37, 0.48, drift)
				+ sky_model_eye(plane, 0.37, 0.71, drift) + sky_model_eye(plane, 0.37, 0.94, drift);
		light += vec3(0.58, 0.21, 0.10) * eye * smoothstep(1.188, 1.26, elevation) * 0.115;
	}
	if (!radiance_pass) {
		light += sovngarde_model_stars(vec3(plane.x, ray.y, plane.y), pixel_angle);
	}
	return light * weight;
}

float apocrypha_spiral(vec2 bearing, float elevation, float seed, vec2 drift) {
	float altitude = sin(elevation);
	vec2 turn = sky_model_rotate(bearing, altitude * (3.9 + seed * 0.8) + seed * TAU);
	vec3 liquid = textureLod(cloud_field, vec3(turn * 0.45 + drift, altitude * 0.42 + seed), 0.0).rgb;
	float bend = altitude + (liquid.g - 0.5) * 0.18;
	vec3 grain = textureLod(cloud_field, vec3(turn * 0.58 + vec2(bend * 0.96, bend * 1.09) + drift, seed), 0.0).rgb;
	float filament = smoothstep(0.28, 0.79, grain.r * 0.67 + liquid.r * 0.33);
	float swirl = smoothstep(0.18, 0.78, liquid.b * 0.66 + grain.g * 0.34);
	return filament * swirl;
}

vec3 celestial_apocrypha(vec3 ray) {
	float weight = apocrypha_motion.x;
	if (weight <= 0.0 || ray.y <= 0.028) {
		return vec3(0.0);
	}
	vec2 plane = sky_model_rotate(ray.xz, apocrypha_motion.y * TAU);
	float horizontal = length(plane);
	float elevation = atan(ray.y, horizontal);
	float envelope = sky_model_band(elevation, vec2(0.028, 1.512), 0.14);
	if (envelope <= 0.0) {
		return vec3(0.0);
	}
	vec2 bearing = plane / max(horizontal, 0.0001);
	float scroll = apocrypha_motion.z;
	float first = apocrypha_spiral(bearing, elevation, 0.19, vec2(-scroll, 0.0));
	float second = apocrypha_spiral(bearing, elevation, 0.57, vec2(scroll, 0.0));
	float third = apocrypha_spiral(bearing, elevation, 0.88, vec2(apocrypha_motion.w, -scroll));
	return (vec3(0.63, 0.67, 0.17) * first + vec3(0.61, 0.68, 0.24) * second
			+ vec3(0.53, 0.66, 0.26) * third) * (0.155 * envelope * weight);
}

vec3 celestial_special_effect(vec3 ray, float style, bool radiance_pass) {
	if (style < 0.5 || radiance_pass) {
		return vec3(0.0);
	}
	vec3 phase = vec3(sin(celestial_time * 2.0), cos(celestial_time * 3.0), sin(celestial_time * 5.0));
	vec3 detail = textureLod(cloud_field, ray * 0.72 + phase * 0.17, 0.0).rgb;
	if (style < 1.5) {
		float band = dot(ray, normalize(vec3(0.42, 0.58, -0.70))) + 0.14 * detail.g;
		float light = exp(-band * band * 77.0) * smoothstep(0.30, 0.65, detail.r);
		return vec3(0.19, 0.55, 0.43) * light * 0.37;
	}
	if (style < 2.5) {
		float fault = dot(ray, normalize(vec3(-0.69, 0.42, 0.56))) + (detail.r - 0.5) * 0.20;
		float fracture = exp(-abs(fault) * 42.0) * smoothstep(0.30, 0.72, detail.b);
		return vec3(0.36, 0.11, 0.62) * (fracture * 0.65 + exp(-abs(fault) * 6.0) * 0.12);
	}
	if (style < 3.5) {
		float facing = max(dot(ray, normalize(moon_direction)), 0.0);
		return vec3(0.55, 0.074, 0.055) * pow(facing, 19.0) * detail.r * 0.38;
	}
	float seam = ray.y - 0.58 - 0.18 * ray.x - detail.b * 0.10;
	return vec3(0.31, 0.111, 0.052) * exp(-seam * seam * 8.0) * smoothstep(0.31, 0.78, detail.r) * 0.34;
}

float solar_orbit_distance(vec3 sun) {
	const float orbit_north_offset = 40.0;
	return orbit_north_offset / clamp(abs(sun.z),
			orbit_north_offset / 402.0, orbit_north_offset / 286.0);
}

vec2 solar_plane(vec3 ray, vec3 sun, float half_extent) {
	vec3 side = normalize(cross(sun, vec3(0.0, 1.0, 0.0)));
	vec3 up = cross(side, sun);
	return vec2(dot(ray, side), dot(ray, up)) * solar_orbit_distance(sun)
			/ (2.0 * half_extent * max(dot(ray, sun), 0.001));
}

// Encoded additive radiance. Apply the shared frame range in the frame grade.
vec3 solar_glare(vec3 ray, vec3 sun) {
	float weather_alpha = clamp(glare_amount * sun_glare_visibility, 0.0, 1.0);
	float unoccluded = clamp(sun_occlusion_visibility, 0.0, 1.0);
	if (weather_alpha <= 0.0 || unoccluded <= 0.001 || dot(ray, sun) <= 0.0) {
		return vec3(0.0);
	}

	vec2 uv = solar_plane(ray, sun, 600.0 * unoccluded * unoccluded);
	// The installed glare mask is wider horizontally. These original profiles
	// match its measured half-power widths and leave a faint diffuse skirt.
	float vertical_width = mix(0.055, 0.069, smoothstep(-0.013, 0.013, uv.y));
	float radius = length(uv / vec2(0.119, vertical_width));
	float skirt = 0.021 * exp(-0.54 * radius) * (1.0 - smoothstep(2.4, 4.3, radius));
	float footprint = 0.606 * exp(-0.71 * pow(radius, 2.22)) + skirt;
	const float glare_multiplier = 2.0;
	return sun_glare_color * (glare_multiplier * weather_alpha * footprint);
}

vec3 sky_celestials(vec3 ray, vec3 sun, vec3 background, bool radiance_pass, float cloud_transmittance, float special_star_mask) {
	float elevation = ray.y - celestial_horizon();
	float moon_pixel_angle = radiance_pass ? 0.0015 : max(length(fwidth(ray)), 0.00016);
	if (cloud_transmittance < 0.002 || elevation < -0.06) {
		return background;
	}
	float sky_edge = smoothstep(-0.035, 0.115, elevation);
	vec3 atmosphere;
	if (source_weather_grade) {
		float disc_uv = length(solar_plane(ray, sun, 425.0));
		float disc = solar_disc_profile(disc_uv) * step(0.0, dot(ray, sun));
		atmosphere = background + sun_disc_color * disc * sun_disc_visibility * sky_edge;
	} else {
		float sun_facing = max(dot(ray, sun), 0.0);
		float sun_chord = length(ray - sun);
		float solar_disk = 1.0 - smoothstep(0.0080, 0.0103, sun_chord);
		float limb = 0.81 + 0.19 * sqrt(max(0.0, 1.0 - pow(sun_chord / 0.0103, 2.0)));
		float dusk = exp(-8.0 * abs(sun.y));
		float scattering = clamp(volume_scattering_g, 0.0, 0.88);
		float forward_phase = pow((1.0 - scattering) * (1.0 - scattering)
				/ (1.0 + scattering * scattering - 2.0 * scattering * sun_facing), 1.5);
		atmosphere = background + sun_disc_color * solar_disk * limb * sun_disc_visibility * sky_edge;
		float glare = (pow(sun_facing, 25.0) * (0.13 + 0.32 * dusk) + pow(sun_facing, 450.0) * 0.41)
				* sun_occlusion_visibility;
		float sky_scatter = forward_phase * volume_scattering_strength * (0.057 + 0.12 * dusk);
		atmosphere += sun_glare_color * sun_glare_visibility * glare_amount * (glare + sky_scatter);
	}

	// The reference star shell fades by height above the camera over a 17-unit ramp.
	float star_horizon_alpha = clamp(ray.y * (16.0 / 17.0), 0.0, 1.0);
	vec3 stars = vec3(0.0);
	if (star_clock_alpha > 0.0 && star_horizon_alpha > 0.0 && max(star_tint.r, max(star_tint.g, star_tint.b)) > 0.0) {
		stars = celestial_stars(ray, radiance_pass) * star_tint * star_clock_alpha * star_horizon_alpha;
	}
	vec3 near_moon = normalize(moon_direction);
	vec3 far_moon = normalize(secondary_moon_direction);
	float near_visibility = moon_visibility.x;
	float far_visibility = moon_visibility.y;
	float blood_moon = mix(1.0 - step(0.5, abs(sky_style.x - 3.0)),
			1.0 - step(0.5, abs(sky_style.y - 3.0)), sky_style.z);
	vec3 near_rock = mix(vec3(0.94, 0.76, 0.64), vec3(1.08, 0.28, 0.14), blood_moon);
	vec4 near_surface = celestial_satellite(ray, near_moon, MOON_HALF_ANGLE_TANGENTS.x, moon_phase,
			near_rock, 0.32, vec2(near_visibility, moon_shadow_visibility.x), moon_pixel_angle, false);
	vec4 far_surface = celestial_satellite(ray, far_moon, MOON_HALF_ANGLE_TANGENTS.y, secondary_moon_phase,
			vec3(0.67, 0.81, 0.97), 0.81, vec2(far_visibility, moon_shadow_visibility.y), moon_pixel_angle, true);
	vec3 lunar = near_surface.rgb + far_surface.rgb;
	if (!source_weather_grade) {
		float near_glare = exp(-length(ray - near_moon) * 23.0) * (0.50 - 0.50 * cos(moon_phase * TAU)) * near_visibility;
		float far_glare = exp(-length(ray - far_moon) * 42.0) * (0.27 - 0.27 * cos(secondary_moon_phase * TAU)) * far_visibility;
		lunar = near_surface.rgb + far_surface.rgb * (1.0 - near_surface.a)
				+ moon_glare_color * (near_glare + far_glare) * night_amount * 0.37;
	}
	vec3 special = mix(celestial_special_effect(ray, sky_style.x, radiance_pass),
			celestial_special_effect(ray, sky_style.y, radiance_pass), sky_style.z);
	vec3 aurora = celestial_aurora(ray, radiance_pass);
	vec3 visible_stars = stars * (1.0 - near_surface.a) * (1.0 - far_surface.a) * (1.0 - special_star_mask);
	return atmosphere + visible_stars + (lunar + aurora + special) * sky_edge
			+ celestial_soul_cairn(ray, radiance_pass)
			+ celestial_sovngarde(ray, radiance_pass, moon_pixel_angle)
			+ celestial_apocrypha(ray);
}

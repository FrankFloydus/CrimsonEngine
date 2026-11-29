shader_type particles;

uniform vec2 wind = vec2(0.0);
uniform vec3 field_shift = vec3(0.0);
uniform float water_height = -1000000.0;
uniform vec4 motion_profile = vec4(8.05, 11.80, 0.82, 0.72);
uniform float field_scale = 1.0;
uniform int field_layers = 1;
uniform bool contacts_only = false;
uniform mat3 collision_basis = mat3(1.0);

// CUSTOM stores diameter variety, a random azimuth, age and contact time.
// A negative contact time marks a water impact.
float sample_random(inout uint seed) {
	seed = seed * 1664525u + 1013904223u;
	uint value = (seed ^ (seed >> 16u)) >> 8u;
	return float(value) / 16777216.0;
}

void start() {
	uint seed = NUMBER * 747796405u + RANDOM_SEED;
	float feature = sample_random(seed);
	float depth_band = sample_random(seed);
	float azimuth = TAU * sample_random(seed);
	// A few drops pass through the immediate foreground. The middle and
	// outer bands keep the sheet of rain visible across the wider view.
	vec2 band = depth_band < 0.12 ? vec2(0.0, 7.0) : vec2(7.0, 20.0);
	if (depth_band > 0.67) {
		band = vec2(20.0, 34.0);
	}
	float radius = sqrt(mix(band.x * band.x, band.y * band.y, sample_random(seed))) * field_scale;
	float grain = pow(feature, mix(1.55, 1.20, smoothstep(0.72, 1.24, motion_profile.w)));
	float speed = mix(motion_profile.x, motion_profile.y, grain);
	float altitude = mix(4.6, 16.4, sample_random(seed));
	vec2 carry = wind * motion_profile.z * mix(1.0, 0.68, grain);
	vec2 offset = vec2(cos(azimuth), sin(azimuth)) * radius - carry * (altitude / speed);
	TRANSFORM = mat4(1.0);
	TRANSFORM[3].xyz = EMISSION_TRANSFORM[3].xyz + vec3(offset.x, altitude, offset.y);
	VELOCITY = vec3(carry.x, -speed, carry.y);
	TRANSFORM[1].xyz = -VELOCITY;
	CUSTOM = vec4(grain, azimuth, 0.0, 0.0);
	USERDATA1 = vec4(field_shift, sample_random(seed));
	COLOR = vec4(1.0, 0.0, depth_band, 0.0);
}

void process() {
	vec3 correction = field_shift - USERDATA1.xyz;
	TRANSFORM[3].xyz += correction;
	USERDATA1.xyz = field_shift;
	CUSTOM.z += DELTA;
	// Whole SPGD layers retain their opacity. The last active layer carries the fraction.
	float density = float(field_layers) * AMOUNT_RATIO;
	float field_opacity = clamp(density - float(INDEX % uint(field_layers)), 0.0, 1.0);
	if (CUSTOM.w != 0.0) {
		COLOR.a = field_opacity;
		CUSTOM.w += sign(CUSTOM.w) * DELTA;
		if (abs(CUSTOM.w) >= (CUSTOM.w < 0.0 ? 0.36 : 0.22)) {
			ACTIVE = false;
		}
	} else {
		vec3 p = TRANSFORM[3].xyz;
		// Wrap the edge of the moving field before testing contact against the
		// next frame's depth. Impacts stay at the actual surface they landed on.
		float half_width = 35.0 * field_scale;
		vec2 relative = p.xz - EMISSION_TRANSFORM[3].xz;
		bool wrapped = any(greaterThan(abs(relative), vec2(half_width)));
		if (wrapped) {
			p.xz = EMISSION_TRANSFORM[3].xz + mod(relative + half_width, half_width * 2.0) - half_width;
			TRANSFORM[3].xyz = p;
		}
		float grain = CUSTOM.x;
		// Adjacent drops share the air movement. Larger drops have more downward momentum.
		float gust = sin(dot(p.xz - field_shift.xz, vec2(0.13, 0.085)) + TIME * 0.69);
		vec2 air = wind * motion_profile.z * (1.0 + 0.15 * motion_profile.w * gust) * mix(1.0, 0.68, grain);
		vec2 shear = vec2(-wind.y, wind.x) * motion_profile.w
				* (0.09 * sin(p.y * 0.3 + gust) + 0.07 * sin(CUSTOM.y));
		vec3 target = vec3(air.x + shear.x, -mix(motion_profile.x, motion_profile.y, grain), air.y + shear.y);
		VELOCITY = mix(VELOCITY, target, 1.0 - exp(-DELTA * 6.0));
		TRANSFORM[1].xyz = -VELOCITY;
		COLOR.a = smoothstep(0.0, 0.06, CUSTOM.z)
				* (1.0 - smoothstep(LIFETIME * 0.91, LIFETIME, CUSTOM.z)) * field_opacity;

		// A step can cross both the bank and the water plane. Resolve the first surface.
		// Rain receives normals in the height-field capture's coordinate space.
		bool contact_solid = COLLIDED && !wrapped;
		vec3 normal = contact_solid ? collision_basis * COLLISION_NORMAL : vec3(0.0);
		float solid_y = p.y + normal.y * COLLISION_DEPTH;
		bool in_water = p.y <= water_height && (!contact_solid || solid_y <= water_height + 0.02);
		if ((contact_solid || in_water) && dot(correction, correction) < 0.001) {
			float depth = in_water ? water_height - p.y : abs(COLLISION_DEPTH);
			bool reached_surface = !RESTART && depth < max(0.12, length(VELOCITY) * DELTA * 1.7);
			if (reached_surface && USERDATA1.w < (in_water ? 0.52 : 0.68)) {
				vec3 up = vec3(0.0, 1.0, 0.0);
				if (in_water) {
					TRANSFORM[3].y = water_height + 0.013;
				} else {
					up = normal.y < 0.0 ? -normal : normal;
					TRANSFORM[3].xyz += normal * COLLISION_DEPTH + up * 0.012;
				}
				TRANSFORM[1].xyz = up;
				CUSTOM.w = in_water ? -0.001 : 0.001;
				COLOR.a = field_opacity;
				VELOCITY = vec3(0.0);
			} else {
				ACTIVE = false;
			}
		}
		if (contacts_only && CUSTOM.w == 0.0) {
			COLOR.a = 0.0;
		}
		if (CUSTOM.z >= LIFETIME) {
			ACTIVE = false;
		}
	}
}

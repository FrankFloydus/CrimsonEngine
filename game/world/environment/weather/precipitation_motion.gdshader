shader_type particles;

uniform vec2 wind = vec2(0.0);
uniform vec3 field_shift = vec3(0.0);
uniform float water_height = -1000000.0;
uniform vec4 motion_profile = vec4(0.73, 2.13, 0.85, 0.68);
uniform int field_layers = 3;
uniform bool lofted = false;
uniform bool close_soft = false;

const float REFERENCE_UNITS_PER_METRE = 70.0;

float draw(inout uint state) {
	state = state * 747796405u + 2891336453u;
	uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return float((word ^ (word >> 22u)) >> 8u) * (1.0 / 16777216.0);
}

void start() {
	uint state = NUMBER ^ RANDOM_SEED;
	float accepted = draw(state);
	float grain = draw(state);
	float phase = draw(state) * TAU;
	float x = draw(state);
	float z = draw(state);
	float height = draw(state);
	TRANSFORM = mat4(1.0);
	CUSTOM = vec4(grain, phase, 0.0, draw(state));
	USERDATA1.xyz = field_shift;
	COLOR = vec4(0.0, accepted, 0.0, 0.0);
	if (lofted || close_soft) {
		ACTIVE = accepted < AMOUNT_RATIO;
		// Camera-relative NiPSysBoxEmitter dimensions in X/right, Y/up, Z/back.
		mat3 camera_axes = mat3(EMISSION_TRANSFORM);
		vec3 center = close_soft ? vec3(0.0, 438.4719, -351.0737) : vec3(0.0, -375.9047, -1008.0175);
		vec3 box_size = close_soft ? vec3(1777.6384, 1.0, 68.8817) : vec3(2491.7837, 700.8665, 1072.0492);
		vec3 offset = (center + box_size * (vec3(x, height, z) - 0.5)) / REFERENCE_UNITS_PER_METRE;
		TRANSFORM[3].xyz = EMISSION_TRANSFORM[3].xyz + camera_axes * offset;
		float speed = close_soft ? mix(960.0, 1440.0, grain) : mix(54.0, 126.0, grain);
		float declination = close_soft ? PI + mix(-0.9425, 0.9425, draw(state)) : mix(-PI, PI, draw(state));
		vec3 direction = vec3(sin(declination) * cos(phase), cos(declination), sin(declination) * sin(phase));
		VELOCITY = (camera_axes * direction) * (speed / REFERENCE_UNITS_PER_METRE);
		vec3 acceleration = close_soft ? vec3(0.7296, -0.6812, 0.0607) * 450.0
				: vec3(0.9266, 0.3688, 0.0737) * 225.0;
		float life = close_soft ? 1.0 : mix(5.0, 8.3333, draw(state));
		USERDATA2 = vec4(camera_axes * acceleration / REFERENCE_UNITS_PER_METRE, life);
	} else {
		TRANSFORM[3].xyz = EMISSION_TRANSFORM[3].xyz
				+ vec3((x * 2.0 - 1.0) * 15.0, mix(-1.0, 17.0, height), (z * 2.0 - 1.0) * 15.0);
		vec2 air = wind * motion_profile.z * mix(0.58, 0.24, grain);
		VELOCITY = vec3(air.x, -mix(motion_profile.x, motion_profile.y, grain), air.y);
	}
}

void process() {
	vec3 rebase = field_shift - USERDATA1.xyz;
	TRANSFORM[3].xyz += rebase;
	USERDATA1.xyz = field_shift;
	CUSTOM.z += DELTA;
	if (lofted || close_soft) {
		float field_opacity = smoothstep(COLOR.g - 0.07, COLOR.g + 0.025, AMOUNT_RATIO);
		VELOCITY += DELTA * USERDATA2.xyz;
		TRANSFORM[1].xyz = normalize(-VELOCITY);
		float age = CUSTOM.z / USERDATA2.w;
		float fade_start = close_soft ? 0.80 : 0.90;
		float fade = smoothstep(0.0, 0.10, age) * (1.0 - smoothstep(fade_start, 1.0, age));
		COLOR.a = fade * field_opacity;
		COLOR.r = 1.0;
		if (age >= 1.0 || TRANSFORM[3].y <= water_height || (COLLIDED && dot(rebase, rebase) < 0.001)) {
			ACTIVE = false;
		}
	} else {
		float half_width = 15.0;
		vec2 relative = TRANSFORM[3].xz - EMISSION_TRANSFORM[3].xz;
		vec2 local = mod(relative + half_width, 2.0 * half_width) - half_width;
		bool wrapped = any(greaterThan(abs(relative), vec2(half_width)));
		if (wrapped) {
			TRANSFORM[3].xz = EMISSION_TRANSFORM[3].xz + local;
		}
		// Fine snow follows the wind closely. Heavier aggregates describe slower,
		// tumbling paths through the same gust instead of travelling as one sheet.
		float grain = CUSTOM.x;
		float phase = CUSTOM.y;
		vec2 p = TRANSFORM[3].xz - field_shift.xz;
		float gust = 0.90 + motion_profile.w * (0.16 * sin(dot(p, vec2(0.13, 0.08)) + TIME * 0.73)
				+ 0.14 * sin(dot(p, vec2(-0.06, 0.18)) - TIME * 1.05));
		vec2 drift = wind * motion_profile.z * gust * mix(0.58, 0.24, grain);
		drift += vec2(cos(TIME * 1.18 + phase), sin(TIME * 1.52 + phase * 1.37))
				* mix(0.25, 0.72, grain) * motion_profile.w;
		float fall_speed = mix(motion_profile.x, motion_profile.y, grain)
				+ 0.18 * motion_profile.w * sin(phase + TIME * 2.1);
		VELOCITY = vec3(drift.x, -fall_speed, drift.y);
		TRANSFORM[1].xyz = normalize(-VELOCITY);
		float edge = max(abs(local.x), abs(local.y));
		float life = smoothstep(0.0, 0.16, CUSTOM.z) * (1.0 - smoothstep(LIFETIME - 0.36, LIFETIME, CUSTOM.z));
		float feather = 1.8;
		float density = float(field_layers) * AMOUNT_RATIO;
		float field_opacity = clamp(density - float(INDEX % uint(field_layers)), 0.0, 1.0);
		COLOR.a = life * (1.0 - smoothstep(half_width - feather, half_width, edge)) * field_opacity;
		COLOR.r = smoothstep(1.5, 8.5, length(drift));
		if (CUSTOM.z >= LIFETIME || TRANSFORM[3].y <= water_height
				|| (COLLIDED && !wrapped && dot(rebase, rebase) < 0.001)) {
			ACTIVE = false;
		}
	}
}

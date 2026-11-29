
shader_type particles;
render_mode disable_force;

uniform float strike_width;
uniform float drop_energy;
uniform float pool_grade;
uniform bool authored = false;

float random01(inout uint state) {
	state = state * 747796405u + 2891336453u;
	uint bits = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return float((bits >> 22u) ^ bits) * (1.0 / 4294967295.0);
}

void start() {
	uint state = RANDOM_SEED ^ (NUMBER * 1597334677u);
	float side = random01(state) < 0.5 ? -1.0 : 1.0;
	float shoulder = step(0.39, random01(state));
	float across_seed = random01(state);
	float across = side * strike_width * mix(0.46 * across_seed, mix(0.34, 0.48, across_seed), shoulder);
	float from_strike = mix(-0.14, 0.90, random01(state)) + shoulder * 0.43;
	float vertical = mix(2.0, 5.28, pow(random01(state), 0.91)) * mix(0.77, 1.0, drop_energy);
	float outflow = mix(1.2, 4.4, random01(state)) * mix(0.8, 1.0, drop_energy) + shoulder * 2.20;
	float crossflow = mix(-0.90, 0.90, random01(state)) + side * mix(0.35, 2.11, shoulder);
	float diameter = mix(0.006, 0.025, pow(random01(state), 1.34));

	TRANSFORM = mat4(1.0);
	TRANSFORM[3].xyz = vec3(across, pool_grade * from_strike + mix(0.038, 0.16, random01(state)), from_strike);
	VELOCITY = vec3(crossflow, vertical, outflow);
	COLOR = vec4(1.0);
	// The draw shader consumes diameter, elapsed seconds and per-drop
	// brightness. Retire each bead when it reaches the graded pool.
	float light_seed = random01(state);
	CUSTOM = vec4(diameter, 0.0, light_seed, mix(0.52, 1.10, random01(state)));
	if (authored) {
		float x = (random01(state) * 2.0 - 1.0) * min(strike_width * 0.30, 3.25);
		float z = (random01(state) * 2.0 - 1.0) * 1.76;
		float azimuth = random01(state) * TAU;
		float declination = random01(state);
		float speed = mix(0.62, 10.67, random01(state)) * drop_energy;
		TRANSFORM[3].xyz = vec3(x, pool_grade * z + 0.125, z);
		VELOCITY = speed * vec3(cos(azimuth) * sin(declination), cos(declination), sin(azimuth) * sin(declination));
		VELOCITY.xz += vec2(x, z) * (0.44 * exp(-0.13 * dot(vec2(x, z), vec2(x, z))));
		CUSTOM = vec4(mix(0.006, 0.018, random01(state)), 0.0, light_seed, mix(1.10, 1.23, random01(state)));
	}
}

void process() {
	CUSTOM.y += DELTA;
	VELOCITY.y -= 9.81 * DELTA;
	VELOCITY.xz *= exp(-0.49 * DELTA);
	if (authored) {
		// Store the direction and speed for the velocity-aligned draw.
		TRANSFORM[2].xyz = length(VELOCITY) > 0.01 ? VELOCITY : vec3(0.0, 0.01, 0.0);
	}
	float waterline = pool_grade * TRANSFORM[3].z;
	if (CUSTOM.y >= CUSTOM.w || (TRANSFORM[3].y < waterline + 0.014 && VELOCITY.y < 0.0)) {
		ACTIVE = false;
	}
}

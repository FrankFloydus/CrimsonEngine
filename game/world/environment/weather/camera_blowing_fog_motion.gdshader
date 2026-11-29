shader_type particles;
render_mode disable_force, disable_velocity;

uniform vec3 box_center = vec3(0.0, -0.019984, -4.28098);
uniform vec3 box_size = vec3(17.142857, 14.285714, 7.142857);
uniform vec3 box_minimum = vec3(-8.571429, -7.148849, -7.853714);
uniform vec3 acceleration = vec3(2.306123, 0.0, -0.194203);
uniform float radius = 3.928571;
uniform float radius_variation = 0.785714;
uniform float particle_life = 3.3333335;


float draw(inout uint state) {
	state = state * 747796405u + 2891336453u;
	uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return float((word ^ (word >> 22u)) >> 8u) * (1.0 / 16777216.0);
}


void start() {
	uint state = NUMBER ^ RANDOM_SEED;
	float offset_x = draw(state);
	float offset_y = draw(state);
	float offset_z = draw(state);
	vec3 origin = box_center + box_size * (vec3(offset_x, offset_y, offset_z) - 0.5);
	float spin = radians(mix(15.0, 35.0, draw(state))) * (draw(state) < 0.5 ? -1.0 : 1.0);
	float angle = radians(mix(-100.0, 100.0, draw(state)));
	float size = 2.0 * (radius + mix(-radius_variation, radius_variation, draw(state)));
	USERDATA1 = vec4(origin, angle);
	USERDATA2 = vec4(spin, size, 0.0, draw(state));
	TRANSFORM = mat4(1.0);
	TRANSFORM[3].xyz = origin;
	CUSTOM = vec4(0.0, USERDATA2.w, 0.0, 0.0);
}


void process() {
	float age = USERDATA2.z + DELTA;
	USERDATA2.z = age;
	if (age >= particle_life) {
		ACTIVE = false;
	} else {
		vec3 point = USERDATA1.xyz + acceleration * (0.5 * age * age);
		TRANSFORM[3].xyz = box_minimum + mod(point - box_minimum, box_size);
		float angle = USERDATA1.w + USERDATA2.x * age;
		float size = USERDATA2.y;
		TRANSFORM[0].xyz = vec3(cos(angle), sin(angle), 0.0) * size;
		TRANSFORM[1].xyz = vec3(-sin(angle), cos(angle), 0.0) * size;
		float fraction = age / particle_life;
		// The source BSPSysSimpleColorModifier reaches a 0.4 alpha midpoint.
		CUSTOM.x = 0.4 * min(fraction / 0.50, (1.0 - fraction) / 0.49);
		CUSTOM.z = fraction;
	}
}

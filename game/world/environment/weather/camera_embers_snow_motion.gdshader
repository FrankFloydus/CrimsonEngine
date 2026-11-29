shader_type particles;
render_mode disable_force, disable_velocity;

uniform vec3 acceleration = vec3(0.0);
uniform float velocity_damping = 0.0;
uniform vec3 recycle_minimum = vec3(0.0);
uniform vec3 recycle_extent = vec3(0.0);

void start() {
	USERDATA1 = CUSTOM;
	USERDATA2 = vec4(0.0);
	CUSTOM = vec4(0.0, USERDATA1.y, 0.0, USERDATA1.w);
}

void process() {
	float age = USERDATA2.x + DELTA;
	USERDATA2.x = age;
	if (age >= USERDATA1.x) {
		ACTIVE = false;
	} else {
		VELOCITY += acceleration * DELTA;
		VELOCITY *= exp(-velocity_damping * DELTA);
		vec3 position = TRANSFORM[3].xyz + VELOCITY * DELTA;
		if (recycle_extent.x > 0.0) {
			vec3 local_position = (inverse(EMISSION_TRANSFORM) * vec4(position, 1.0)).xyz;
			local_position = recycle_minimum + mod(local_position - recycle_minimum, recycle_extent);
			position = (EMISSION_TRANSFORM * vec4(local_position, 1.0)).xyz;
		}
		TRANSFORM[3].xyz = position;
		CUSTOM = vec4(age / USERDATA1.x, USERDATA1.y, USERDATA1.z * age, USERDATA1.w);
	}
}

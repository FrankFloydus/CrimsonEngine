shader_type particles;
render_mode disable_velocity;

uniform int field_layers = 1;
uniform uint field_seed = 1u;
uniform bool rain_field = false;
uniform float box_size = 20.0;
uniform float water_height = -1000000.0;
uniform vec3 field_phase = vec3(0.0);
uniform vec3 field_velocity = vec3(0.0, -9.642857, 0.0);
uniform float field_angle = 0.0;
uniform float snow_flutter = 0.0;

const uint CARDS_PER_LAYER = 1000u;

float sample_random(inout uint seed) {
	seed = seed * 747796405u + 2891336453u;
	uint word = ((seed >> ((seed >> 28u) + 4u)) ^ seed) * 277803737u;
	return float((word ^ (word >> 22u)) >> 8u) / 16777216.0;
}

vec3 card_center(vec3 eye, vec3 lattice, vec3 layer_offset, vec2 flake) {
	vec3 slip = vec3(0.0);
	if (snow_flutter > 0.0) {
		float phase = flake.y;
		// Nearby flakes share some air motion, with individual slip and tumble on top.
		float eddy = dot(lattice, vec3(0.24, 0.17, -0.31)) + dot(layer_offset, vec3(0.13, 0.21, 0.09));
		slip = snow_flutter * vec3(
				0.63 * sin(field_angle + eddy) + flake.x * 0.55 * sin(3.0 * field_angle + phase),
				0.43 * sin(field_angle * 2.0 + eddy) + (0.15 + flake.x * 0.24) * cos(3.0 * field_angle - phase),
				0.58 * cos(field_angle - eddy) + flake.x * 0.52 * sin(2.0 * field_angle - phase));
	}
	return eye + mod(lattice + layer_offset + field_phase + slip, box_size) - box_size * 0.5;
}

void start() {
	// Each density layer reuses the same jittered lattice and atlas assignments.
	uint card = INDEX % CARDS_PER_LAYER;
	uint layer = INDEX / CARDS_PER_LAYER;
	uint seed = card + field_seed * CARDS_PER_LAYER;
	vec3 cell = vec3(float(card % 10u), float(card / 10u % 10u), float(card / 100u));
	float jitter_x = sample_random(seed);
	float jitter_y = sample_random(seed);
	float jitter_z = sample_random(seed);
	vec3 jitter = vec3(jitter_x, jitter_y, jitter_z) - 0.5;
	USERDATA1.xyz = (cell + jitter) * (box_size / 9.0);
	float grain = sample_random(seed);
	float atlas_rank = sample_random(seed);
	CUSTOM = vec4(grain, atlas_rank * TAU, field_angle, rain_field ? 0.0 : atlas_rank);
	USERDATA1.w = float(layer);
	seed = 76351u * (field_seed + 17u * layer + 1u);
	float offset_x = sample_random(seed);
	float offset_y = sample_random(seed);
	float offset_z = sample_random(seed);
	USERDATA2.xyz = vec3(offset_x, offset_y, offset_z) * box_size;
	TRANSFORM = mat4(1.0);
	TRANSFORM[3].xyz = card_center(EMISSION_TRANSFORM[3].xyz, USERDATA1.xyz, USERDATA2.xyz, CUSTOM.xy);
}

void process() {
	vec3 eye = EMISSION_TRANSFORM[3].xyz;
	vec3 center = card_center(eye, USERDATA1.xyz, USERDATA2.xyz, CUSTOM.xy);
	// Godot's collision test observes the previously submitted position.
	// Ignore that result when the card crosses a toroidal edge or a camera cut.
	bool near_previous = distance(center, TRANSFORM[3].xyz) < box_size * 0.35;
	TRANSFORM[3].xyz = center;
	TRANSFORM[1].xyz = -field_velocity;
	CUSTOM.z = field_angle;
	float layer_opacity = clamp(float(field_layers) * AMOUNT_RATIO - USERDATA1.w, 0.0, 1.0);
	if (snow_flutter > 0.0) {
		vec3 boundary = abs(center - eye) - vec3(box_size * 0.5);
		layer_opacity *= 1.0 - smoothstep(-0.63, -0.04, max(boundary.x, max(boundary.y, boundary.z)));
	}
	COLOR = vec4(1.0, 0.0, 0.5, layer_opacity);
	// Preserve occlusion beneath roofs and the water surface as the field wraps.
	if ((COLLIDED && near_previous) || center.y <= water_height) {
		COLOR.a = 0.0;
	}
}

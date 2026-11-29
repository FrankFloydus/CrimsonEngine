// Shared by the bark and needles, so the crown follows the trunk under wind.
global uniform vec2 crimson_vegetation_wind;

vec2 foliage_wind_in_mesh(mat4 model, float seconds, float amplitude, float origin_cell_size) {
	float world_speed = length(crimson_vegetation_wind);
	if (world_speed < 0.001 || amplitude <= 0.0) {
		return vec2(0.0);
	}
	// Existing amplitudes describe a 2 m/s breeze.
	amplitude *= min(world_speed * 0.5, 4.0);
	vec2 cell = fract(model[3].xz / max(origin_cell_size, 1.0));
	float heading = dot(normalize(model[0].xyz), vec3(0.69, 0.0, 0.46));
	float phase = TAU * dot(cell, vec2(3.0, 2.0)) + heading * 1.35;
	float sway = sin(seconds * 1.23 + phase);
	float gust = 0.5 + 0.5 * sin(seconds * 0.58 + phase * 0.63);
	float tremble = sin(seconds * 2.91 + phase * 1.47);
	vec2 axis = crimson_vegetation_wind / world_speed;
	vec2 across = vec2(-axis.y, axis.x);
	vec2 motion = amplitude * (axis * (0.32 + 0.24 * sway + 0.31 * gust * gust) +
			across * (0.16 * tremble));
	// These instances use a rotation and scale, so each column projects world
	// wind into its local axis without an inverse matrix in the vertex shader.
	vec3 x_axis = model[0].xyz;
	vec3 z_axis = model[2].xyz;
	return vec2(dot(motion, x_axis.xz) / max(dot(x_axis, x_axis), 0.001),
			dot(motion, z_axis.xz) / max(dot(z_axis, z_axis), 0.001));
}

vec3 foliage_bent_normal(vec3 normal, vec2 wind, float height_ratio, float plant_height) {
	vec2 shear = wind * (2.0 * height_ratio / max(plant_height, 0.01));
	return normalize(vec3(normal.x, normal.y - dot(normal.xz, shear), normal.z));
}

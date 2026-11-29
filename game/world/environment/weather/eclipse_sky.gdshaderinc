// Sun-attached model in the eclipse weather. The three clocks reproduce
// the changing angular positions of its separately animated layer groups.
uniform vec4 eclipse_motion = vec4(0.0);
uniform vec4 eclipse_uv_tracks = vec4(0.0);
uniform vec4 eclipse_haze_tracks = vec4(0.0);

// Returns premultiplied emitted radiance and extinction of the sky behind it.
vec4 celestial_eclipse(vec3 ray, vec3 sun) {
	float weight = eclipse_motion.x;
	if (weight <= 0.0 || dot(ray, sun) < 0.95) {
		return vec4(0.0);
	}
	float sun_distance = solar_orbit_distance(sun);
	vec2 plate = solar_plane(ray, sun, 0.5) / sun_distance;
	vec2 ring_plane = plate * (sun_distance + 513.7);
	vec2 outer_plane = plate * (sun_distance + 537.6);
	float outer_radius = length(outer_plane);
	if (outer_radius >= 241.6) {
		return vec4(0.0);
	}
	vec2 clockwise = sky_model_rotate(ring_plane, eclipse_motion.y * TAU);
	vec2 counterclockwise = sky_model_rotate(ring_plane, eclipse_motion.z * TAU);
	vec2 ring_uv = clockwise * 0.005 + vec2(eclipse_uv_tracks.x, -eclipse_uv_tracks.y);
	vec2 warp_uv = counterclockwise * 0.008 + vec2(eclipse_uv_tracks.z, -eclipse_uv_tracks.w);
	vec3 ring_field = textureLod(cloud_field, vec3(ring_uv, 0.42), 0.0).rgb;
	vec3 warp_field = textureLod(cloud_field, vec3(warp_uv, 0.67), 0.0).rgb;
	float bearing = atan(clockwise.y + 0.00001, clockwise.x);
	float bend = sin(3.0 * bearing + 0.4) * 2.0 + sin(7.0 * bearing + 0.8) * 1.4;
	float ring_radius = length(ring_plane) + bend + (ring_field.r - 0.5) * 3.0;
	float ring = smoothstep(59.6, 73.0, ring_radius) * (1.0 - smoothstep(96.4, 118.2, ring_radius));
	ring *= mix(0.66, 1.0, smoothstep(0.22, 0.85, ring_field.g * 0.68 + warp_field.r * 0.32));
	float inner_warp = smoothstep(52.0, 70.0, ring_radius) * (1.0 - smoothstep(115.0, 136.4, ring_radius));
	inner_warp *= smoothstep(0.40, 0.81, warp_field.g) * 0.55;

	vec2 haze = sky_model_rotate(outer_plane, eclipse_haze_tracks.x * TAU);
	vec2 haze_uv = haze * 0.004 + vec2(eclipse_haze_tracks.y, -eclipse_haze_tracks.z);
	vec3 envelope = textureLod(cloud_field, vec3(haze_uv, 0.31), 0.0).rgb;
	float outer_swirl = smoothstep(45.0, 91.0, outer_radius) * (1.0 - smoothstep(142.0, 241.6, outer_radius));
	outer_swirl *= smoothstep(0.36, 0.80, envelope.r) * (0.14 + 0.23 * envelope.g);

	float dark_radius = length(plate * (sun_distance + 524.0));
	float core = (1.0 - smoothstep(48.0, 88.9, dark_radius)) * eclipse_haze_tracks.w;
	float dark_lobes = (1.0 - smoothstep(78.0 * eclipse_motion.w, 162.3, dark_radius))
			* smoothstep(0.21, 0.78, warp_field.b) * 0.48;
	float extinction = core + dark_lobes * (1.0 - core);
	vec3 emission = vec3(1.05, 0.036, 0.013) * (ring + inner_warp) * (1.0 - core);
	emission += vec3(0.42, 0.017, 0.039) * outer_swirl;
	return vec4(emission, extinction) * weight;
}

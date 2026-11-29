// The DA05 model has a fixed orientation and no animation controllers.
uniform float grotto_blood_moon_weight : hint_range(0.0, 1.0) = 0.0;

const vec3 GROTTO_MOON_DIRECTION = vec3(-0.67249864, 0.70710671, -0.21850789);
const vec3 GROTTO_MOON_ACROSS = vec3(0.30901682, 0.0, -0.95105654);
const vec3 GROTTO_MOON_UP = vec3(0.67249846, 0.70710683, 0.21850789);
const float GROTTO_MOON_HALF_ANGLE_TANGENT = 166.25 / 1000.0;
const float GROTTO_MASK_HALF_ANGLE_TANGENT = 166.25 / 1001.9971;
const float GROTTO_GLOW_HALF_ANGLE_TANGENT = 581.875 / 1001.0011;


vec4 celestial_grotto_moon(vec3 ray, bool radiance_pass, out float star_mask) {
	star_mask = 0.0;
	float weight = grotto_blood_moon_weight;
	float forward = dot(ray, GROTTO_MOON_DIRECTION);
	if (weight <= 0.0 || forward < 0.969) {
		return vec4(0.0);
	}
	vec2 plane = vec2(dot(ray, GROTTO_MOON_ACROSS), dot(ray, GROTTO_MOON_UP)) / forward;
	float ray_distance = length(plane);
	float pixel_angle = radiance_pass ? 0.0015 : max(length(fwidth(ray)), 0.00016);
	float edge = pixel_angle / GROTTO_MOON_HALF_ANGLE_TANGENT;
	float disk_radius = ray_distance / GROTTO_MOON_HALF_ANGLE_TANGENT;
	float shadow_radius = ray_distance / GROTTO_MASK_HALF_ANGLE_TANGENT;
	// The source technique-7 layer masks stars just past the textured limb.
	star_mask = weight * (1.0 - smoothstep(0.945 - edge, 1.0 + edge, shadow_radius));
	float alpha = 0.995 * (1.0 - smoothstep(0.80 - edge, 1.021 + edge, disk_radius));
	float glow_radius = ray_distance / GROTTO_GLOW_HALF_ANGLE_TANGENT;
	float glow = 0.77 * 0.48 * exp(-70.0 * glow_radius * glow_radius);
	vec3 light = vec3(1.0, 0.125, 0.227) * glow * (1.0 - alpha);
	if (alpha > 0.001) {
		vec2 disk = plane / GROTTO_MOON_HALF_ANGLE_TANGENT;
		vec3 normal = vec3(disk, sqrt(max(0.0, 1.0 - dot(disk, disk))));
		float surface = celestial_moon_albedo(disk, normal, 0.32);
		float limb = 0.38 + 0.62 * pow(normal.z, 0.43);
		// Full-phase red terrain uses the model's own vertex tint and gain.
		light += vec3(0.56, 0.091, 0.073) * (1.27 * alpha * surface * limb);
	}
	return vec4(light, alpha) * weight;
}

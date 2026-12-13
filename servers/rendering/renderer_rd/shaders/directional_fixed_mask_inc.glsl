// Fixed signed offsets used by the desktop directional shadow mask reference.
const vec2 directional_mask_samples[16] = vec2[16](
		vec2(-0.013213992, -0.211462021), vec2(0.597094059, 0.771844029),
		vec2(-0.505356014, 0.852900028), vec2(-0.897091597, -0.718436003),
		vec2(0.663686037, -0.980895421), vec2(-0.142736018, -0.965697199),
		vec2(-0.968688000, 0.499557972), vec2(0.516770005, -0.007659972),
		vec2(-0.553025991, 0.124302030), vec2(-0.976744801, -0.186010003),
		vec2(-0.517075986, -0.390727997), vec2(-0.139378011, 0.454452038),
		vec2(0.963621974, -0.443282008), vec2(-0.185887992, 0.001067996),
		vec2(-0.753043994, -0.072907984), vec2(0.619068027, 0.364544034));

float sample_fixed_directional_mask(texture2D shadow, sampler comparison_sampler, vec3 coordinate, vec2 atlas_texel) {
	vec2 radius = 4.0 * atlas_texel;
	float visibility = 0.0;
	for (int tap = 0; tap < 16; ++tap) {
		vec2 sample_uv = coordinate.xy + directional_mask_samples[tap] * radius;
		visibility += textureLod(sampler2DShadow(shadow, comparison_sampler), vec3(sample_uv, coordinate.z), 0.0);
	}
	return visibility * (1.0 / 16.0);
}

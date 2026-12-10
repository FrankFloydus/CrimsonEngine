float local_exposure_gain(sampler2D p_log_luminance, sampler2D p_compensation, vec2 p_uv, vec3 p_raw_rgb, float p_global_gain, vec3 p_local_controls, uint p_uv_scale_half) {
	float scene_luma = max(dot(max(p_raw_rgb, vec3(0.0)), vec3(1.0 / 3.0)), exp2(-10.0));
	float blurred_log_luma = textureLod(p_log_luminance, p_uv * unpackHalf2x16(p_uv_scale_half), 0.0).r;
	float base_log_luma = mix(log2(scene_luma), blurred_log_luma, 0.6);
	float compensation = texelFetch(p_compensation, ivec2(0), 0).r;
	float centered = base_log_luma + log2(max(p_global_gain, 1e-8)) - log2(0.18 * max(compensation, 1e-8)) - p_local_controls.z;
	float contrast = centered > 0.0 ? p_local_controls.x : p_local_controls.y;
	return exp2((contrast - 1.0) * centered);
}

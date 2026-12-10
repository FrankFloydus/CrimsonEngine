vec3 sample_directional_projector(texture2D projector_atlas, sampler projector_sampler, vec4 rect, vec4 uv_x, vec4 uv_y, vec3 view_position) {
	if (rect.z <= 0.0) {
		return vec3(1.0);
	}

	vec4 position = vec4(view_position, 1.0);
	vec2 uv = vec2(dot(uv_x, position), dot(uv_y, position));
	vec2 edge = min(uv, 1.0 - uv);
	float edge_distance = min(edge.x, edge.y);
	if (edge_distance <= 0.0) {
		return vec3(1.0);
	}

	vec4 transmission = textureLod(sampler2D(projector_atlas, projector_sampler), rect.xy + uv * rect.zw, 0.0);
	return mix(vec3(1.0), transmission.rgb, transmission.a * smoothstep(0.0, 0.04, edge_distance));
}

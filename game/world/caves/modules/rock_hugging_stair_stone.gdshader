shader_type spatial;

varying vec3 stone_position;
varying vec3 stone_color;

float hash3(vec3 point) {
	point = fract(point * vec3(0.1031, 0.1030, 0.0973));
	point += dot(point, point.yxz + 33.33);
	return fract((point.x + point.y) * point.z);
}

float stone_noise(vec3 point) {
	vec3 cell = floor(point);
	vec3 blend = fract(point);
	blend = blend * blend * (3.0 - 2.0 * blend);
	float bottom = mix(
		mix(hash3(cell), hash3(cell + vec3(1.0, 0.0, 0.0)), blend.x),
		mix(hash3(cell + vec3(0.0, 1.0, 0.0)), hash3(cell + vec3(1.0, 1.0, 0.0)), blend.x),
		blend.y
	);
	float top = mix(
		mix(hash3(cell + vec3(0.0, 0.0, 1.0)), hash3(cell + vec3(1.0, 0.0, 1.0)), blend.x),
		mix(hash3(cell + vec3(0.0, 1.0, 1.0)), hash3(cell + vec3(1.0, 1.0, 1.0)), blend.x),
		blend.y
	);
	return mix(bottom, top, blend.z);
}

void vertex() {
	stone_position = VERTEX;
	stone_color = COLOR.rgb;
}

void fragment() {
	vec3 p = stone_position;
	float broad = stone_noise(p * 1.9);
	float grain = stone_noise(p * 37.0);
	float medium = stone_noise(p * 10.0);
	vec3 layered_position = vec3(p.x * 2.1, (p.y + p.z * 0.19 + p.x * 0.08) * 15.0, p.z * 1.9);
	float stratum = stone_noise(layered_position);
	float moss = smoothstep(0.65, 0.84, stone_noise(p * vec3(2.6, 1.8, 2.4))) * 0.34;
	vec3 rock = stone_color * (0.69 + 0.22 * broad + 0.17 * medium + 0.13 * stratum + 0.15 * grain);
	ALBEDO = mix(rock, rock * vec3(0.79, 0.90, 0.79), moss);
	ROUGHNESS = clamp(0.82 + medium * 0.09 + grain * 0.06, 0.0, 1.0);
	SPECULAR = 0.30;

	// Subtle procedural micro-relief preserves the authored bevel normals.
	float relief = 0.0026 * medium + 0.0012 * grain + 0.0017 * stratum;
	vec3 dx = dFdx(VERTEX);
	vec3 dy = dFdy(VERTEX);
	vec3 to_x = cross(dy, NORMAL);
	vec3 to_y = cross(NORMAL, dx);
	float det = dot(dx, to_x);
	vec3 gradient = dFdx(relief) * to_x + dFdy(relief) * to_y;
	NORMAL = normalize(max(abs(det), 0.0000001) * NORMAL - sign(det) * gradient);
}

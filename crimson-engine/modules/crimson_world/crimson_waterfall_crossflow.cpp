#include "crimson_waterfall_crossflow.h"

#include "core/object/object.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/shader.h"

namespace {

const char *const CROSSFLOW_SHADER = R"SHADER(
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_disabled, diffuse_lambert_wrap, shadows_disabled;

uniform float wet_width = 8.0;
uniform float wet_run = 4.0;
uniform float flow_speed = 2.1;
uniform float seed_phase = 0.0;
uniform bool split_around_rock = false;
uniform bool foam_texture_enabled = false;
uniform sampler2D foam_texture : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;

varying flat vec2 film_state;

float cell_hash(vec2 point) {
	vec3 h = fract(vec3(point.xyx) * 0.1031);
	h += dot(h, h.yzx + 33.33);
	return fract((h.x + h.y) * h.z);
}

float film_noise(vec2 point) {
	vec2 cell = floor(point);
	vec2 t = fract(point);
	vec2 blend = t * t * (3.0 - 2.0 * t);
	return mix(mix(cell_hash(cell), cell_hash(cell + vec2(1.0, 0.0)), blend.x),
			mix(cell_hash(cell + vec2(0.0, 1.0)), cell_hash(cell + vec2(1.0)), blend.x), blend.y);
}

void vertex() {
	float seed = COLOR.g;
	float period = mix(0.58, 0.99, COLOR.b);
	float age = fract(TIME / period + COLOR.a + seed_phase);
	film_state = vec2(age, seed);

	float along = UV.y;
	float across = UV.x * 2.0 - 1.0;
	float reach = min(wet_run, flow_speed * period * mix(1.38, 2.40, seed));
	float burst = age * (1.46 - 0.46 * age);
	float start_lane = (COLOR.r - 0.5) * wet_width * 0.72;
	float turn = (COLOR.r - 0.5) * 0.39 + (COLOR.b - 0.5) * 0.31;
	if (split_around_rock) {
		float side = sign(COLOR.r - 0.5);
		start_lane = side * wet_width * mix(0.26, 0.34, COLOR.b);
		turn = side * mix(0.08, 0.19, seed);
	}
	float travel = reach * burst * 0.67;
	float extent = reach * mix(0.19, 0.42, COLOR.b) * mix(0.58, 1.04, age);
	float z = travel + (along - 0.14) * extent;
	float swerving = turn * z + sin(along * 2.8 + seed * 9.5) * 0.036 * mix(0.5, 1.0, wet_run / 7.0);
	float center = clamp(start_lane + swerving, -wet_width * 0.39, wet_width * 0.39);
	float width = min(wet_width * 0.18, mix(0.14, 0.52, seed)) * mix(0.71, 1.32, age);
	float taper = mix(0.95, 0.34, along) * (0.83 + 0.17 * sin(along * 5.0 + seed * 7.7));
	float lift = sin(PI * age) * mix(0.06, 0.26, COLOR.b) * min(wet_width * 0.28, 1.0);
	float lobe = sin(PI * along) * (1.0 - across * across * 0.79);
	VERTEX = vec3(center + across * width * taper * 0.5, 0.023 + lift * lobe, z);
	NORMAL = normalize(vec3(across * lift * 1.6, 1.0, lift * (1.0 - 2.0 * along)));
}

void fragment() {
	float age = film_state.x;
	float seed = film_state.y;
	float along = UV.y;
	float across = (UV.x - 0.5) * 2.0;
	vec2 source = vec2(across + seed * 13.7, along * 3.63 - age * 1.52);
	float current = film_noise(source * vec2(3.6, 1.73));
	float grain = film_noise(vec2(across * 7.2 + current * 0.32 + seed * 31.0, along * 13.36 - age * 3.9));
	float fine = film_noise(vec2(across * 15.1 + grain * 0.25, along * 23.1 - age * 4.1 + seed * 82.8));
	if (foam_texture_enabled) {
		vec3 film = texture(foam_texture, source * vec2(0.77, 0.53)).rgb;
		grain = mix(grain, film.b, 0.56);
		fine = mix(fine, film.r, 0.65);
	}
	float stream_mask = mix(0.30, 0.85, smoothstep(0.25, 0.74, grain));
	float rim = abs(across + (current - 0.5) * 0.29);
	float edge = 1.0 - smoothstep(0.12 + 0.24 * grain, 0.97, rim);
	float ends = smoothstep(0.02, 0.28, along) * (1.0 - smoothstep(0.70, 0.99, along));
	float life = smoothstep(0.025, 0.17, age) * (1.0 - smoothstep(0.42, 0.89, age));
	float lacing = 0.46 * current + 0.31 * grain + 0.23 * fine;
	float aa = min(fwidth(lacing), 0.09);
	float air = smoothstep(0.22 - aa, 0.68 + aa, lacing);
	float alpha = edge * ends * life * stream_mask * air * smoothstep(0.48, 1.45, flow_speed);
	if (alpha <= 0.006) {
		discard;
	}

	float depth = texture(scene_depth, SCREEN_UV).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	depth = depth * 2.0 - 1.0;
#endif
	vec4 opaque = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, depth, 1.0);
	float gap = VERTEX.z - opaque.z / max(opaque.w, 0.00001);
	float intersection = smoothstep(0.018, 0.15, gap);
	vec3 normal = FRONT_FACING ? NORMAL : -NORMAL;
	NORMAL = normalize(mix(normal, vec3(0.0, 0.0, 1.0), 0.23));
	ALBEDO = mix(vec3(0.37, 0.43, 0.40), vec3(0.72, 0.74, 0.67), air);
	ROUGHNESS = 0.79;
	SPECULAR = 0.08;
	ALPHA = alpha * intersection * 0.89;
}
)SHADER";

Ref<Shader> get_crossflow_shader() {
	static ObjectID shader_id;
	Ref<Shader> shader = ObjectDB::get_instance<Shader>(shader_id);
	if (shader.is_null()) {
		shader.instantiate();
		shader->set_code(CROSSFLOW_SHADER);
		shader_id = shader->get_instance_id();
	}
	return shader;
}

Ref<ArrayMesh> make_ribbons(int p_count, uint32_t p_seed) {
	constexpr int ROWS = 8;
	constexpr int COLUMNS = 4;
	constexpr int STRIDE = COLUMNS + 1;
	constexpr int VERTICES = (ROWS + 1) * STRIDE;
	PackedVector3Array vertices;
	PackedVector3Array normals;
	PackedVector2Array uvs;
	PackedColorArray parameters;
	PackedInt32Array indices;
	vertices.resize(p_count * VERTICES);
	normals.resize(vertices.size());
	uvs.resize(vertices.size());
	parameters.resize(vertices.size());
	indices.resize(p_count * ROWS * COLUMNS * 6);
	Vector3 *vertex = vertices.ptrw();
	Vector3 *normal = normals.ptrw();
	Vector2 *uv = uvs.ptrw();
	Color *parameter = parameters.ptrw();
	int32_t *index = indices.ptrw();
	for (int ribbon = 0; ribbon < p_count; ribbon++) {
		p_seed = p_seed * 1664525u + 1013904223u;
		const float shape = float(p_seed >> 16) / 65536.0f;
		p_seed = p_seed * 1664525u + 1013904223u;
		const float frequency = float(p_seed >> 16) / 65536.0f;
		p_seed = p_seed * 1664525u + 1013904223u;
		const float timing = float(p_seed >> 16) / 65536.0f;
		const Color film((float(ribbon) + 0.21f + frequency * 0.58f) / p_count, shape, frequency, timing);
		for (int row = 0; row <= ROWS; row++) {
			const real_t along = real_t(row) / ROWS;
			for (int column = 0; column <= COLUMNS; column++) {
				const real_t lateral = real_t(column) / COLUMNS;
				*vertex++ = Vector3(lateral, 0.0, along);
				*normal++ = Vector3(0.0, 1.0, 0.0);
				*uv++ = Vector2(lateral, along);
				*parameter++ = film;
				if (row == ROWS || column == COLUMNS) {
					continue;
				}
				const int corner = ribbon * VERTICES + row * STRIDE + column;
				*index++ = corner;
				*index++ = corner + 1;
				*index++ = corner + STRIDE;
				*index++ = corner + 1;
				*index++ = corner + STRIDE + 1;
				*index++ = corner + STRIDE;
			}
		}
	}

	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = vertices;
	arrays[Mesh::ARRAY_NORMAL] = normals;
	arrays[Mesh::ARRAY_TEX_UV] = uvs;
	arrays[Mesh::ARRAY_COLOR] = parameters;
	arrays[Mesh::ARRAY_INDEX] = indices;
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	return mesh;
}

} // namespace

void add_crimson_waterfall_crossflow(Node3D *p_parent, const Transform3D &p_water_frame, real_t p_width,
		real_t p_run, real_t p_flow_speed, const Ref<Texture2D> &p_foam_texture, uint32_t p_seed, bool p_split_around_rock) {
	ERR_FAIL_NULL(p_parent);
	ERR_FAIL_COND(!p_water_frame.is_finite() || !Math::is_finite(p_width) ||
			!Math::is_finite(p_run) || !Math::is_finite(p_flow_speed));
	if (p_width < 0.24 || p_flow_speed < 0.48 || p_run < 0.35) {
		return;
	}

	const real_t width = MIN(p_width, real_t(32.0));
	const real_t run = MIN(p_run, real_t(9.0));
	const int count = p_split_around_rock ? int(CLAMP(Math::ceil(width * 3.2), real_t(4.0), real_t(14.0))) :
										  int(CLAMP(Math::ceil(width * 3.7), real_t(10.0), real_t(52.0)));
	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_shader(get_crossflow_shader());
	material->set_render_priority(10);
	material->set_shader_parameter(SNAME("wet_width"), width);
	material->set_shader_parameter(SNAME("wet_run"), run);
	material->set_shader_parameter(SNAME("flow_speed"), MIN(p_flow_speed, real_t(7.5)));
	material->set_shader_parameter(SNAME("seed_phase"), real_t(p_seed % 997) / real_t(997.0));
	material->set_shader_parameter(SNAME("split_around_rock"), p_split_around_rock);
	if (p_foam_texture.is_valid()) {
		material->set_shader_parameter(SNAME("foam_texture_enabled"), true);
		material->set_shader_parameter(SNAME("foam_texture"), p_foam_texture);
	}

	MeshInstance3D *visual = memnew(MeshInstance3D);
	visual->set_name(SNAME("ImpactCrossflow"));
	visual->set_transform(p_water_frame);
	visual->set_mesh(make_ribbons(count, p_seed));
	visual->set_material_override(material);
	visual->set_custom_aabb(AABB(Vector3(-0.5 * width, -0.08, -run * 0.08), Vector3(width, 0.47, run * 1.16)));
	visual->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	visual->set_gi_mode(GeometryInstance3D::GI_MODE_DISABLED);
	visual->set_visibility_range_end(73.0);
	visual->set_visibility_range_end_margin(9.0);
	visual->set_visibility_range_fade_mode(GeometryInstance3D::VISIBILITY_RANGE_FADE_SELF);
	p_parent->add_child(visual, true, Node::INTERNAL_MODE_BACK);
}

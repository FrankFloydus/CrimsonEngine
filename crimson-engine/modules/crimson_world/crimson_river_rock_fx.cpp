#include "crimson_river_rock_fx.h"

#include "core/object/object.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/shader.h"

namespace {

const char *const ROCK_CONTACT_SHADER = R"SHADER(
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_disabled, diffuse_lambert_wrap, shadows_disabled;

uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;

uniform vec2 rock_radii = vec2(0.5);
uniform float flow_speed = 1.5;
uniform float flow_energy = 0.5;
uniform float phase = 0.0;
uniform float wake_length = 2.0;

float foam_hash(vec2 cell) {
	vec3 h = fract(vec3(cell.xyx) * 0.1031);
	h += dot(h, h.yzx + 33.33);
	return fract((h.x + h.y) * h.z);
}

float foam_noise(vec2 point) {
	vec2 cell = floor(point);
	vec2 blend = fract(point);
	blend = blend * blend * (3.0 - 2.0 * blend);
	return mix(mix(foam_hash(cell), foam_hash(cell + vec2(1.0, 0.0)), blend.x),
			mix(foam_hash(cell + vec2(0.0, 1.0)), foam_hash(cell + vec2(1.0)), blend.x), blend.y);
}

float impact_band(vec2 rock, float irregularity) {
	float bend = length(vec2(rock.x, rock.y + rock.x * 0.10));
	float rim = 1.06 + 0.13 * irregularity + 0.045 * sin(rock.x * 8.0 + phase);
	float front = 1.0 - smoothstep(-0.43, 0.50, rock.y + abs(rock.x) * 0.20);
	return (1.0 - smoothstep(0.025, 0.30, abs(bend - rim))) * front;
}

float outer_fade(vec2 uv) {
	float lateral = smoothstep(0.0, 0.11, min(uv.x, 1.0 - uv.x));
	float longitudinal = smoothstep(0.0, 0.085, uv.y) * (1.0 - smoothstep(0.79, 1.0, uv.y));
	return lateral * longitudinal;
}

float contact_height(vec2 meters, float t) {
	vec2 rock = meters / rock_radii;
	float push = foam_noise(vec2(meters.x * 4.0 + phase, meters.y * 3.2 - t * 1.7));
	float knots = smoothstep(0.26, 0.82, push);
	float bow = impact_band(rock, push - 0.5);
	return flow_energy * bow * (0.022 + 0.28 * knots) * clamp(0.17 + rock_radii.x * 0.72, 0.27, 1.0);
}

void vertex() {
	float t = TIME * flow_speed;
	float edge = outer_fade(UV);
	const float step_meters = 0.07;
	float height = contact_height(UV2, t);
	float cross_gradient = contact_height(UV2 + vec2(step_meters, 0.0), t) - height;
	float along_gradient = contact_height(UV2 + vec2(0.0, step_meters), t) - height;
	VERTEX.y += height * edge;
	NORMAL = normalize(vec3(-cross_gradient * edge / step_meters, 1.0, -along_gradient * edge / step_meters));
}

void fragment() {
	vec2 meters = UV2;
	vec2 rock = meters / rock_radii;
	float t = TIME * flow_speed;
	float boil = foam_noise(vec2(meters.x * 5.4 + phase, (meters.y - t) * 4.6));
	float lace = foam_noise(vec2(meters.x * 13.3 + boil * 1.4, (meters.y - t * 0.83) * 11.6));
	float streak = foam_noise(vec2(meters.x * 8.0 + phase + rock.y * 0.28, (meters.y - t * 0.78) * 2.7));
	float contact = impact_band(rock, boil - 0.5);
	float churning = smoothstep(0.32, 0.76, 0.62 * boil + 0.38 * lace);
	float bow = contact * mix(0.15, 0.84, churning);

	// Foam turns around either side of the rock, then thins along the
	// receiving surface. Keep the center clear immediately behind the rock.
	float downstream = max(meters.y - rock_radii.y * 0.18, 0.0);
	float run = downstream / wake_length;
	float along = smoothstep(-0.35, 0.30, rock.y) * (1.0 - smoothstep(0.38, 1.0, run));
	float center = mix(1.07, 0.72, run) + (streak - 0.5) * (0.21 + 0.34 * run);
	float width = mix(0.19, 0.51, run);
	float trail = 1.0 - smoothstep(width * 0.17, width, abs(abs(rock.x) - center));
	float tie = smoothstep(0.40, 0.76, 0.62 * streak + 0.38 * lace);
	float wake = trail * along * mix(0.06, 0.49, tie);

	float density = (bow + wake * (1.0 - bow)) * flow_energy * outer_fade(UV);
	if (density <= 0.004) {
		discard;
	}

	float depth = texture(scene_depth, SCREEN_UV).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	depth = depth * 2.0 - 1.0;
#endif
	vec4 opaque = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, depth, 1.0);
	float gap = VERTEX.z - opaque.z / max(opaque.w, 0.00001);
	float intersection = smoothstep(0.016, 0.13, gap);
	vec3 up = normalize(mat3(VIEW_MATRIX) * vec3(0.0, 1.0, 0.0));
	vec3 crest = dot(NORMAL, up) < 0.0 ? -NORMAL : NORMAL;
	NORMAL = normalize(mix(crest, up, 0.46));
	ALBEDO = mix(vec3(0.28, 0.31, 0.30), vec3(0.64, 0.67, 0.61), max(churning, tie * 0.82));
	ROUGHNESS = 0.80;
	SPECULAR = 0.08;
	ALPHA = min(density, 0.78) * intersection;
}
)SHADER";

Ref<Shader> get_rock_contact_shader() {
	static ObjectID shader_id;
	Ref<Shader> shader = ObjectDB::get_instance<Shader>(shader_id);
	if (shader.is_null()) {
		shader.instantiate();
		shader->set_code(ROCK_CONTACT_SHADER);
		shader_id = shader->get_instance_id();
	}
	return shader;
}

} // namespace

void add_crimson_river_rock_fx(Node3D *p_parent, const Transform3D &p_water_frame,
		const Vector2 &p_rock_radii, const Vector2 &p_bank_clearance, const Vector2 &p_reach_clearance, real_t p_flow_speed, uint32_t p_seed) {
	ERR_FAIL_NULL(p_parent);
	ERR_FAIL_COND(!p_water_frame.is_finite() || !p_rock_radii.is_finite() || !p_bank_clearance.is_finite() ||
			!p_reach_clearance.is_finite() || !Math::is_finite(p_flow_speed));
	if (p_flow_speed <= 0.26 || p_rock_radii.x < 0.055 || p_rock_radii.y < 0.055) {
		return;
	}

	const real_t energy = Math::smoothstep(real_t(0.26), real_t(2.35), p_flow_speed);
	const Vector2 radii(CLAMP(p_rock_radii.x, real_t(0.11), real_t(3.0)),
			CLAMP(p_rock_radii.y, real_t(0.11), real_t(3.0)));
	const real_t half_width = radii.x * real_t(1.84);
	const real_t left = -MIN(half_width, MAX(real_t(0.0), p_bank_clearance.x));
	const real_t right = MIN(half_width, MAX(real_t(0.0), p_bank_clearance.y));
	if (right - left < 0.14) {
		return;
	}

	const real_t first = MAX(-radii.y * real_t(1.48), -p_reach_clearance.x);
	const real_t wake_length = CLAMP(radii.x * real_t(2.25) + radii.y * real_t(0.68) + p_flow_speed * real_t(0.48),
			radii.y * real_t(1.25), real_t(5.7));
	const real_t last = MIN(radii.y * real_t(0.18) + wake_length, p_reach_clearance.y);
	if (last - first < 0.14) {
		return;
	}

	constexpr int COLUMNS = 20;
	constexpr int ROWS = 24;
	constexpr int STRIDE = COLUMNS + 1;
	PackedVector3Array vertices;
	PackedVector3Array normals;
	PackedVector2Array uvs;
	PackedVector2Array meters;
	PackedInt32Array indices;
	vertices.resize((ROWS + 1) * STRIDE);
	normals.resize(vertices.size());
	uvs.resize(vertices.size());
	meters.resize(vertices.size());
	indices.resize(ROWS * COLUMNS * 6);
	Vector3 *vertex = vertices.ptrw();
	Vector3 *normal = normals.ptrw();
	Vector2 *uv = uvs.ptrw();
	Vector2 *water_meters = meters.ptrw();
	int32_t *index = indices.ptrw();
	for (int row = 0; row <= ROWS; ++row) {
		const real_t v = real_t(row) / ROWS;
		const real_t z = Math::lerp(first, last, v);
		for (int column = 0; column <= COLUMNS; ++column) {
			const real_t u = real_t(column) / COLUMNS;
			const real_t x = Math::lerp(left, right, u);
			*vertex++ = Vector3(x, 0.021, z);
			*normal++ = Vector3(0.0, 1.0, 0.0);
			*uv++ = Vector2(u, v);
			*water_meters++ = Vector2(x, z);
			if (row == ROWS || column == COLUMNS) {
				continue;
			}
			const int corner = row * STRIDE + column;
			*index++ = corner;
			*index++ = corner + 1;
			*index++ = corner + STRIDE;
			*index++ = corner + 1;
			*index++ = corner + STRIDE + 1;
			*index++ = corner + STRIDE;
		}
	}

	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = vertices;
	arrays[Mesh::ARRAY_NORMAL] = normals;
	arrays[Mesh::ARRAY_TEX_UV] = uvs;
	arrays[Mesh::ARRAY_TEX_UV2] = meters;
	arrays[Mesh::ARRAY_INDEX] = indices;
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);

	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_shader(get_rock_contact_shader());
	material->set_render_priority(8);
	material->set_shader_parameter(SNAME("rock_radii"), radii);
	material->set_shader_parameter(SNAME("flow_speed"), CLAMP(p_flow_speed, real_t(0.26), real_t(4.5)));
	material->set_shader_parameter(SNAME("flow_energy"), energy);
	material->set_shader_parameter(SNAME("phase"), real_t(p_seed % 997) * real_t(0.091));
	material->set_shader_parameter(SNAME("wake_length"), wake_length);

	MeshInstance3D *visual = memnew(MeshInstance3D);
	visual->set_name(SNAME("RockContactFX"));
	visual->set_transform(p_water_frame);
	visual->set_mesh(mesh);
	visual->set_material_override(material);
	visual->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	visual->set_gi_mode(GeometryInstance3D::GI_MODE_DISABLED);
	visual->set_extra_cull_margin(0.32);
	visual->set_visibility_range_end(68.0);
	visual->set_visibility_range_end_margin(11.0);
	visual->set_visibility_range_fade_mode(GeometryInstance3D::VISIBILITY_RANGE_FADE_SELF);
	p_parent->add_child(visual, true, Node::INTERNAL_MODE_BACK);
}

#include "crimson_waterfall_placed_foam.h"

#include "core/object/object.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/shader.h"

namespace {

const char *const PLACED_FOAM_SHADER = R"SHADER(
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_disabled, diffuse_lambert_wrap, shadows_disabled;

uniform sampler2D foam_texture : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;
uniform bool foam_texture_enabled = false;
uniform int effect_kind = 0;
uniform vec2 extent_meters = vec2(2.0, 4.0);
uniform float flow_scale = 1.0;
uniform float seed_phase = 0.0;

const int SKIRT_JETS = 0;
const int CREST_STRIP = 1;
const int UPSTREAM_PATCH = 2;

float foam_hash(vec2 point) {
	vec3 h = fract(vec3(point.xyx) * 0.1031);
	h += dot(h, h.yzx + 33.33);
	return fract((h.x + h.y) * h.z);
}

float foam_noise(vec2 point) {
	vec2 cell = floor(point);
	vec2 t = fract(point);
	t = t * t * (3.0 - 2.0 * t);
	return mix(mix(foam_hash(cell), foam_hash(cell + vec2(1.0, 0.0)), t.x),
			mix(foam_hash(cell + vec2(0.0, 1.0)), foam_hash(cell + vec2(1.0)), t.x), t.y);
}

vec3 film(vec2 coords) {
	if (foam_texture_enabled) {
		return texture(foam_texture, coords).rgb;
	}
	return vec3(foam_noise(coords * vec2(13.0, 11.0)),
			foam_noise(coords * vec2(6.8, 4.8)),
			foam_noise(coords * vec2(3.7, 9.2)));
}

void vertex() {
	if (effect_kind == SKIRT_JETS) {
		// A row of short crests rises in the film as the current throws it
		// forward. Its lower edges remain attached to the receiving flow.
		float crest = foam_noise(vec2(UV.x * 4.8 + COLOR.r * 12.0, UV.y * 5.5 - TIME * flow_scale * 3.24));
		float edge = sin(PI * UV.y) * (1.0 - smoothstep(0.57, 1.0, abs(UV.x * 2.0 - 1.0)));
		VERTEX.y += smoothstep(0.30, 0.79, crest) * edge * 0.063;
	}
}

void fragment() {
	float u = UV.x * 2.0 - 1.0;
	float v = UV.y;
	float t = TIME * flow_scale;
	float phase = seed_phase + COLOR.r * 2.19;
	float coherence = 0.0;
	float froth = 0.0;
	float coverage = 0.0;
	if (effect_kind == SKIRT_JETS) {
		// The advancing packets pass through three separate low, feathered
		// lobes. Each lobe carries only a narrow, torn strip of water.
		float run_time = extent_meters.y / mix(7.4, 10.6, COLOR.g);
		float projected_time = t - run_time * v;
		float jet_phase = fract(projected_time * mix(1.78, 2.31, COLOR.g) + phase);
		float packet = smoothstep(0.02, 0.15, jet_phase) * (1.0 - smoothstep(0.44, 0.70, jet_phase));
		vec2 ribbon = vec2(u * 0.86 + phase, v * 1.23 - t * 2.09);
		vec3 first = film(ribbon);
		vec3 second = film(vec2(u * 1.57 + first.g * 0.21 - phase, v * 2.31 - t * 2.66));
		coherence = 0.53 * first.g + 0.28 * second.b + 0.19 * second.r;
		froth = 0.58 * second.r + 0.42 * first.b;
		float torn_rim = abs(u + (first.g - 0.5) * 0.35);
		float sides = 1.0 - smoothstep(0.22 + 0.26 * second.g, 0.97, torn_rim);
		float ends = smoothstep(0.0, 0.09, v) * (1.0 - smoothstep(0.64, 1.0, v));
		coverage = sides * ends * mix(0.23, 0.84, packet);
	} else {
		// A bright short crest trace slips over slower, porous sheets.
		// The receiving pool uses the same three rates at a wider spacing.
		bool crest = effect_kind == CREST_STRIP;
		bool upstream = effect_kind == UPSTREAM_PATCH;
		float horizontal = clamp(extent_meters.x * (upstream ? 0.37 : 0.50), 0.76, 4.6);
		float longitudinal = clamp(extent_meters.y * (upstream ? 0.27 : 0.34), 0.81, 4.3);
		vec2 coords = vec2(u * horizontal * 0.5 + phase, v * longitudinal);
		float short_period = upstream ? 3.333 : 2.0;
		float long_period = upstream ? 3.333 : (crest ? 13.333 : 6.667);
		vec3 quick = film(coords + vec2(v * 0.28, -t / short_period));
		vec3 middle = film(coords * vec2(0.74, 1.20) + vec2(-phase + quick.g * 0.11, -t / (upstream ? long_period : 6.667)));
		vec3 slow = film(coords * vec2(1.18, 0.78) + vec2(phase + v * 0.34, -t / long_period));
		coherence = 0.46 * middle.g + 0.33 * slow.b + 0.21 * quick.g;
		froth = 0.53 * quick.r + 0.47 * middle.r;
		float torn_rim = abs(u + (slow.g - 0.5) * (upstream ? 0.66 : 0.38));
		float sides = 1.0 - smoothstep(crest ? 0.25 : 0.39, 0.99, torn_rim);
		float ends = smoothstep(0.0, upstream ? 0.28 : 0.14, v)
				* (1.0 - smoothstep(crest ? 0.74 : 0.63, 0.99, v));
		float broken = smoothstep(upstream ? 0.33 : 0.20, 0.69, coherence);
		coverage = sides * ends * mix(0.24, 0.87, broken) * (upstream ? 0.39 : (crest ? 0.77 : 0.62));
	}

	float contrast = 0.61 * coherence + 0.39 * froth;
	float aa = min(fwidth(contrast), 0.11);
	float whitewater = smoothstep(0.27 - aa, 0.68 + aa, contrast);
	coverage *= whitewater;
	if (coverage <= 0.008) {
		discard;
	}

	float depth = texture(scene_depth, SCREEN_UV).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	depth = depth * 2.0 - 1.0;
#endif
	vec4 opaque = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, depth, 1.0);
	float gap = VERTEX.z - opaque.z / max(opaque.w, 0.00001);
	float intersection = smoothstep(0.014, effect_kind == SKIRT_JETS ? 0.20 : 0.13, gap);
	vec3 normal = FRONT_FACING ? NORMAL : -NORMAL;
	NORMAL = normalize(mix(normal, vec3(0.0, 0.0, 1.0), 0.20));
	ALBEDO = mix(vec3(0.37, 0.43, 0.38), vec3(0.69, 0.73, 0.67), whitewater);
	SPECULAR = 0.08;
	ROUGHNESS = 0.82;
	ALPHA = min(coverage, 0.72) * intersection;
}
)SHADER";

Ref<Shader> get_placed_foam_shader() {
	static ObjectID shader_id;
	Ref<Shader> shader = ObjectDB::get_instance<Shader>(shader_id);
	if (shader.is_null()) {
		shader.instantiate();
		shader->set_code(PLACED_FOAM_SHADER);
		shader_id = shader->get_instance_id();
	}
	return shader;
}

struct JetShape {
	real_t position;
	real_t width;
	real_t splay;
	real_t rise;
};

Vector3 jet_point(const JetShape &p_jet, const Vector2 &p_extent, real_t p_across, real_t p_along) {
	const real_t shoulders = real_t(1.0) - p_across * p_across * real_t(0.72);
	const real_t lift = Math::sin(Math::PI * p_along) * shoulders;
	const real_t fold = real_t(1.0) + real_t(0.12) * Math::sin(real_t(11.5) * p_along + p_jet.position * real_t(14.0));
	const real_t width = MIN(p_jet.width * p_extent.x, real_t(1.11)) *
			(real_t(0.74) + p_along * real_t(0.43)) * fold;
	const real_t center = p_jet.position + p_jet.splay * p_along * (real_t(0.48) + real_t(0.52) * p_along);
	const real_t x = center * p_extent.x + p_across * width * real_t(0.5);
	const real_t y = real_t(0.026) + lift * p_jet.rise * MIN(p_extent.y * real_t(0.20), real_t(0.51));
	return Vector3(x, y, p_along * p_extent.y);
}

Ref<ArrayMesh> make_placed_foam_mesh(CrimsonWaterfallFoamKind p_kind, const Vector2 &p_extent) {
	constexpr JetShape JETS[] = {
		{ -0.28, 0.27, -0.10, 0.64 },
		{ -0.03, 0.30, 0.04, 0.94 },
		{ 0.24, 0.26, 0.13, 0.52 },
	};
	const bool skirt = p_kind == CrimsonWaterfallFoamKind::SKIRT_JETS;
	const int strips = skirt ? 3 : 1;
	const int columns = skirt ? 6 : 12;
	const int rows = skirt ? 16 : 18;
	const int stride = columns + 1;
	const int count = stride * (rows + 1);
	PackedVector3Array vertices;
	PackedVector3Array normals;
	PackedVector2Array uvs;
	PackedColorArray colors;
	PackedInt32Array indices;
	vertices.resize(strips * count);
	normals.resize(vertices.size());
	uvs.resize(vertices.size());
	colors.resize(vertices.size());
	indices.resize(strips * rows * columns * 6);
	Vector3 *vertex = vertices.ptrw();
	Vector3 *normal = normals.ptrw();
	Vector2 *uv = uvs.ptrw();
	Color *color = colors.ptrw();
	int32_t *index = indices.ptrw();
	for (int strip = 0; strip < strips; ++strip) {
		for (int row = 0; row <= rows; ++row) {
			const real_t v = real_t(row) / rows;
			const real_t taper = real_t(0.78) + real_t(0.22) * Math::sin(Math::PI * v);
			const real_t meander = Math::sin(v * real_t(5.4)) * real_t(0.07);
			for (int column = 0; column <= columns; ++column) {
				const real_t u = real_t(column) / columns;
				const real_t lane = u * real_t(2.0) - real_t(1.0);
				if (skirt) {
					const JetShape &jet = JETS[strip];
					*vertex++ = jet_point(jet, p_extent, lane, v);
					const Vector3 tangent = jet_point(jet, p_extent, lane, v + real_t(0.006)) -
							jet_point(jet, p_extent, lane, v - real_t(0.006));
					const Vector3 across = jet_point(jet, p_extent, lane + real_t(0.02), v) -
							jet_point(jet, p_extent, lane - real_t(0.02), v);
					*normal++ = tangent.cross(across).normalized();
				} else {
					const real_t x = ((u - real_t(0.5)) * taper + meander) * p_extent.x;
					*vertex++ = Vector3(x, 0.027, (v - real_t(0.5)) * p_extent.y);
					*normal++ = Vector3(0.0, 1.0, 0.0);
				}
				*uv++ = Vector2(u, v);
				*color++ = Color(float(strip) / strips, float(strip + 1) * 0.27f, 0.0, 1.0);
				if (row == rows || column == columns) {
					continue;
				}
				const int corner = strip * count + row * stride + column;
				*index++ = corner;
				*index++ = corner + 1;
				*index++ = corner + stride;
				*index++ = corner + 1;
				*index++ = corner + stride + 1;
				*index++ = corner + stride;
			}
		}
	}

	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = vertices;
	arrays[Mesh::ARRAY_NORMAL] = normals;
	arrays[Mesh::ARRAY_TEX_UV] = uvs;
	arrays[Mesh::ARRAY_COLOR] = colors;
	arrays[Mesh::ARRAY_INDEX] = indices;
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	return mesh;
}

} // namespace

void add_crimson_waterfall_placed_foam(Node3D *p_parent, CrimsonWaterfallFoamKind p_kind,
		const Transform3D &p_water_frame, const Vector2 &p_size, real_t p_flow_speed,
		const Ref<Texture2D> &p_foam_texture, uint32_t p_seed) {
	ERR_FAIL_NULL(p_parent);
	ERR_FAIL_COND(!p_water_frame.is_finite() || !p_size.is_finite() || !Math::is_finite(p_flow_speed));
	const int kind = int(p_kind);
	constexpr const char *NAMES[] = { "SkirtJets", "CrestFoamStrip", "UpstreamFoamPatch", "PoolRapids" };
	ERR_FAIL_INDEX(kind, 4);
	if (p_size.x < 0.15 || p_size.y < 0.23) {
		return;
	}

	const Vector2 extent(MIN(p_size.x, real_t(55.0)), MIN(p_size.y, real_t(60.0)));
	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_shader(get_placed_foam_shader());
	material->set_render_priority(7);
	material->set_shader_parameter(SNAME("effect_kind"), kind);
	material->set_shader_parameter(SNAME("extent_meters"), extent);
	material->set_shader_parameter(SNAME("flow_scale"), CLAMP(p_flow_speed / real_t(2.1), real_t(0.48), real_t(1.85)));
	material->set_shader_parameter(SNAME("seed_phase"), real_t(p_seed % 997) / real_t(379.0));
	if (p_foam_texture.is_valid()) {
		material->set_shader_parameter(SNAME("foam_texture_enabled"), true);
		material->set_shader_parameter(SNAME("foam_texture"), p_foam_texture);
	}

	MeshInstance3D *visual = memnew(MeshInstance3D);
	visual->set_name(StringName(NAMES[kind]));
	visual->set_transform(p_water_frame);
	visual->set_mesh(make_placed_foam_mesh(p_kind, extent));
	visual->set_material_override(material);
	visual->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	visual->set_gi_mode(GeometryInstance3D::GI_MODE_DISABLED);
	if (p_kind == CrimsonWaterfallFoamKind::SKIRT_JETS) {
		visual->set_extra_cull_margin(0.07);
	}
	visual->set_visibility_range_end(120.0);
	visual->set_visibility_range_end_margin(17.0);
	visual->set_visibility_range_fade_mode(GeometryInstance3D::VISIBILITY_RANGE_FADE_SELF);
	p_parent->add_child(visual, true, Node::INTERNAL_MODE_BACK);
}

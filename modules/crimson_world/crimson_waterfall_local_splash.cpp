#include "crimson_waterfall_local_splash.h"

#include "core/math/random_pcg.h"
#include "core/object/object.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/shader.h"

namespace {

const char *const LOCAL_SPLASH_SHADER = R"SHADER(
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_disabled, shadows_disabled, ambient_light_disabled;

instance uniform vec3 crimson_water_effect_light : instance_index(4) = vec3(1.0);
uniform sampler2D scene_depth : hint_depth_texture, repeat_disable, filter_nearest;
uniform vec3 gravity;
uniform float seed_phase;
uniform bool long_emitter = false;

varying flat float droplet;
varying flat float event_age;
varying flat float event_seed;
varying float splash_strength;

float noise_hash(vec2 p) {
	vec3 h = fract(vec3(p.xyx) * 0.1031);
	h += dot(h, h.yzx + 33.33);
	return fract((h.x + h.y) * h.z);
}

float splash_noise(vec2 p) {
	vec2 cell = floor(p);
	vec2 f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	return mix(mix(noise_hash(cell), noise_hash(cell + vec2(1.0, 0.0)), f.x),
			mix(noise_hash(cell + vec2(0.0, 1.0)), noise_hash(cell + 1.0), f.x), f.y);
}

float wet_branch(vec2 point, vec2 bottom, vec2 tip, float base_width) {
	vec2 axis = tip - bottom;
	float lane = clamp(dot(point - bottom, axis) / dot(axis, axis), 0.0, 1.0);
	float separation = distance(point, bottom + lane * axis);
	float width = mix(base_width, 0.024, lane);
	return (1.0 - smoothstep(width * 0.32, width, separation))
			* smoothstep(0.0, 0.18, lane) * (1.0 - smoothstep(0.79, 1.0, lane));
}

float wet_bead(vec2 point, vec2 center, float radius) {
	float separation = length((point - center) * vec2(0.91, 1.08));
	return 1.0 - smoothstep(radius * 0.33, radius, separation);
}

void vertex() {
	droplet = COLOR.a;
	event_age = 0.0;
	event_seed = 0.0;
	splash_strength = 1.0;
	if (droplet > 0.5) {
		float age = fract(TIME / 0.60 + COLOR.r);
		float seconds = age * 0.60;
		event_age = age;
		event_seed = COLOR.b;
		vec3 velocity = vec3(UV2.x, COLOR.g * 3.2, UV2.y);
		VERTEX += velocity * seconds + 0.5 * gravity * seconds * seconds;
		vec4 center = MODELVIEW_MATRIX * vec4(VERTEX, 1.0);
		float projection_depth = abs(PROJECTION_MATRIX[3][3]) < 0.5 ? max(0.12, -center.z) : 1.0;
		float pixel_size = 2.0 * projection_depth / max(abs(PROJECTION_MATRIX[1][1]) * VIEWPORT_SIZE.y, 1.0);
		float diameter = long_emitter ? mix(0.086, 0.133, COLOR.b) : mix(0.046, 0.084, COLOR.b);
		diameter *= mix(0.39, 1.21, smoothstep(0.0, 0.82, age));
		float visible_size = max(diameter, pixel_size * 1.9);
		splash_strength = smoothstep(0.0, 0.09, age) * (1.0 - smoothstep(0.34, 0.98, age));
		splash_strength *= pow(diameter / max(visible_size, 0.001), 1.16) * smoothstep(-0.027, 0.045, VERTEX.y);
		VERTEX += inverse(mat3(MODELVIEW_MATRIX)) * vec3((UV - vec2(0.5)) * visible_size, 0.0);
	} else {
		float along = UV.y;
		float side = 1.0 - abs(UV.x * 2.0 - 1.0);
		float flutter = sin(UV2.x * 9.3 + along * 8.7 - TIME * 14.4 + seed_phase);
		VERTEX.y += flutter * mix(0.006, 0.024, COLOR.g) * sin(along * PI) * side;
	}
}

void fragment() {
	vec2 point = UV * 2.0 - 1.0;
	float density = 0.0;
	float aeration = 0.0;
	if (droplet > 0.5) {
		// Each sprite begins as a torn fork of water and disperses into
		// detached beads. Keeping the shape sparse preserves subpixel detail.
		float variation = fract(event_seed * 7.13);
		float turn = event_seed < 0.5 ? -1.0 : 1.0;
		float angle = -(long_emitter ? 0.31 : 0.16) * (1.0 - 2.0 * variation)
				+ turn * mix(0.07, 0.97, variation) * event_age;
		mat2 roll = mat2(vec2(cos(angle), sin(angle)), vec2(-sin(angle), cos(angle)));
		vec2 p = roll * point;
		float split = smoothstep(0.14, 0.74, event_age);
		vec2 left_tip = vec2(-mix(0.27, 0.52, split), mix(0.28, 0.51, variation));
		vec2 right_tip = vec2(mix(0.29, 0.60, split), mix(0.33, 0.51, event_seed));
		float left = wet_branch(p, vec2(-0.14, -0.38), left_tip, mix(0.10, 0.16, event_seed));
		float right = wet_branch(p, vec2(0.12, -0.35), right_tip, mix(0.11, 0.18, variation));
		float lip = wet_bead(p, vec2(-0.04, -0.35), mix(0.13, 0.24, variation)) * (1.0 - 0.72 * split);
		float pieces = max(wet_bead(p, left_tip * 0.88, mix(0.09, 0.16, event_seed)),
				wet_bead(p, right_tip * 0.87, mix(0.075, 0.14, variation)));
		pieces = max(pieces, wet_bead(p, vec2(0.03 * turn, 0.03 + 0.54 * split), 0.09) * 0.61);
		float lacing = splash_noise(p * vec2(7.7, 11.0) + vec2(event_seed * 19.5, event_age * 2.2));
		float crest = max(max(left, right) * mix(0.52, 1.0, lacing), lip * 0.82);
		density = splash_strength * mix(crest, max(pieces * 0.83, crest * 0.13), split);
		aeration = mix(0.95, 0.50, smoothstep(0.15, 0.83, event_age)) * mix(0.64, 1.0, lacing);
	} else {
		// The contact film is independent from airborne motion. Its rapid
		// scroll falls through the shape, with a slower transverse offset.
		float t = TIME;
		float across = UV2.x;
		float around = COLOR.b * 2.7 + seed_phase;
		vec2 motion_uv = vec2(across + t / 33.333, -UV2.y + t / 2.667);
		float rolls = splash_noise(motion_uv * vec2(3.8, 4.31) + vec2(around, 1.80));
		float lace = splash_noise(motion_uv * vec2(13.8, 9.6) + vec2(rolls * 1.1 - around, seed_phase));
		float rim = abs(point.x + (rolls - 0.5) * mix(0.34, 0.57, COLOR.g));
		float edge = 1.0 - smoothstep(mix(0.18, 0.30, lace), 0.97, rim);
		float front = smoothstep(0.015, 0.22, UV.y);
		float tail = 1.0 - smoothstep(0.38, 0.98, UV.y + (lace - 0.5) * 0.18);
		aeration = smoothstep(0.28, 0.75, 0.48 * rolls + 0.52 * lace);
		density = edge * front * tail * aeration * COLOR.r;
	}
	if (density < 0.007) {
		discard;
	}

	float depth = texture(scene_depth, SCREEN_UV).r;
	float intersection = 1.0;
	if (depth > 0.000001) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
		vec3 ndc = vec3(SCREEN_UV, depth) * 2.0 - 1.0;
#else
		vec3 ndc = vec3(SCREEN_UV * 2.0 - 1.0, depth);
#endif
		vec4 hit = INV_PROJECTION_MATRIX * vec4(ndc, 1.0);
		float gap = VERTEX.z - hit.z / max(hit.w, 0.00001);
		intersection = smoothstep(0.001, mix(0.055, 0.085, droplet), gap);
	}
	float close = smoothstep(0.28, 0.81, -VERTEX.z);
	vec3 pale_water = mix(vec3(0.32, 0.39, 0.37), vec3(0.75, 0.80, 0.76), aeration);
	ALBEDO = pale_water;
	EMISSION = pale_water * mix(0.055, 0.105, droplet) * crimson_water_effect_light * EXPOSURE;
	ROUGHNESS = mix(0.73, 0.90, aeration);
	SPECULAR = 0.0;
	float opacity = droplet > 0.5 ? (long_emitter ? 0.72 : 0.86) : 1.0;
	ALPHA = density * intersection * close * opacity;
}

void light() {
	vec3 light_color = LIGHT_COLOR * 0.318309886;
	DIFFUSE_LIGHT += min(light_color * 0.35, vec3(0.28)) * ATTENUATION;
}
)SHADER";

Ref<Shader> get_local_splash_shader() {
	static ObjectID shader_id;
	Ref<Shader> shader = ObjectDB::get_instance<Shader>(shader_id);
	if (shader.is_null()) {
		shader.instantiate();
		shader->set_name("Crimson Water Weather Effect");
		shader->set_code(LOCAL_SPLASH_SHADER);
		shader_id = shader->get_instance_id();
	}
	return shader;
}

struct SplashMesh {
	PackedVector3Array positions;
	PackedVector3Array normals;
	PackedVector2Array uv;
	PackedVector2Array motion;
	PackedColorArray colors;
	PackedInt32Array indices;

	void append_vertex(const Vector3 &p_position, const Vector2 &p_uv, const Vector2 &p_motion, const Color &p_color) {
		positions.push_back(p_position);
		normals.push_back(Vector3(0.0, 1.0, 0.0));
		uv.push_back(p_uv);
		motion.push_back(p_motion);
		colors.push_back(p_color);
	}

	void append_quad(int p_top_left, int p_top_right, int p_bottom_left, int p_bottom_right) {
		indices.push_back(p_top_left);
		indices.push_back(p_top_right);
		indices.push_back(p_bottom_left);
		indices.push_back(p_top_right);
		indices.push_back(p_bottom_right);
		indices.push_back(p_bottom_left);
	}

	Ref<ArrayMesh> bake() const {
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = positions;
		arrays[Mesh::ARRAY_NORMAL] = normals;
		arrays[Mesh::ARRAY_TEX_UV] = uv;
		arrays[Mesh::ARRAY_TEX_UV2] = motion;
		arrays[Mesh::ARRAY_COLOR] = colors;
		arrays[Mesh::ARRAY_INDEX] = indices;
		Ref<ArrayMesh> mesh;
		mesh.instantiate();
		mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
		return mesh;
	}
};

void append_contact_arc(SplashMesh &r_mesh, const Vector2 &p_radius, real_t p_alpha) {
	constexpr int SEGMENTS = 20;
	constexpr int BANDS = 5;
	constexpr int STRIDE = SEGMENTS + 1;
	const int start = r_mesh.positions.size();
	for (int band = 0; band <= BANDS; ++band) {
		const real_t v = real_t(band) / BANDS;
		const real_t radius = Math::lerp(real_t(0.53), real_t(1.13), v);
		for (int segment = 0; segment <= SEGMENTS; ++segment) {
			const real_t u = real_t(segment) / SEGMENTS;
			const real_t angle = Math::lerp(real_t(-1.72), real_t(1.78), u);
			const real_t irregular = 1.0 + Math::sin(angle * 6.8 + 0.9) * 0.063;
			const real_t x = Math::sin(angle) * radius * p_radius.x * irregular;
			const real_t z = -Math::cos(angle) * radius * p_radius.y * irregular;
			const real_t y = 0.028 + Math::sin(v * Math::PI) * 0.036;
			r_mesh.append_vertex(Vector3(x, y, z), Vector2(u, v), Vector2(x, z),
					Color(p_alpha, 0.16, 0.31, 0.0));
			if (band < BANDS && segment < SEGMENTS) {
				const int index = start + band * STRIDE + segment;
				r_mesh.append_quad(index, index + 1, index + STRIDE, index + STRIDE + 1);
			}
		}
	}
}

void append_contact_film(SplashMesh &r_mesh, real_t p_across, real_t p_span,
		real_t p_length, real_t p_bias, real_t p_lift, real_t p_phase) {
	constexpr int COLUMNS = 8;
	constexpr int ROWS = 11;
	constexpr int STRIDE = COLUMNS + 1;
	const int start = r_mesh.positions.size();
	for (int row = 0; row <= ROWS; ++row) {
		const real_t v = real_t(row) / ROWS;
		const real_t taper = (1.0 - v * 0.62) * (0.74 + 0.26 * Math::sin(v * Math::PI));
		const real_t z = (v - 0.22) * p_length;
		for (int column = 0; column <= COLUMNS; ++column) {
			const real_t u = real_t(column) / COLUMNS;
			const real_t side = u * 2.0 - 1.0;
			const real_t x = p_across + p_span * taper * side * 0.5 + p_bias * v * v;
			const real_t ripple = 0.92 + 0.08 * Math::sin(side * 8.3 + v * 12.7 + p_phase * Math::TAU);
			const real_t y = 0.035 + Math::sin(v * Math::PI) * p_lift * (1.0 - side * side) * ripple;
			const real_t run = z + p_bias * side * 0.14;
			r_mesh.append_vertex(Vector3(x, y, run), Vector2(u, v), Vector2(x, run),
					Color(0.42 + p_phase * 0.11, 0.77, p_phase, 0.0));
			if (row < ROWS && column < COLUMNS) {
				const int index = start + row * STRIDE + column;
				r_mesh.append_quad(index, index + 1, index + STRIDE, index + STRIDE + 1);
			}
		}
	}
}

void append_droplet(SplashMesh &r_mesh, RandomPCG &p_random, bool p_long, int p_event, real_t p_phase) {
	constexpr Vector2 LONG_ISLANDS[] = {
		Vector2(-0.41, 0.020),
		Vector2(-0.015, -0.047),
		Vector2(0.40, 0.035),
	};
	const Vector2 island = p_long ? LONG_ISLANDS[p_event % 3] : Vector2();
	const real_t direction = p_random.randf() * Math::TAU;
	const Vector2 radial(Math::cos(direction), Math::sin(direction));
	const real_t radius = Math::sqrt(p_random.randf());
	const Vector2 footprint = p_long ? Vector2(0.266, 0.070) : Vector2(0.078, 0.067);
	const Vector2 center = island + Vector2(radial.x * footprint.x, radial.y * footprint.y) * radius;
	const real_t variation = real_t(p_random.randf());
	const real_t speed = p_long ? Math::lerp(real_t(0.88), real_t(2.03), variation) :
								  Math::lerp(real_t(0.49), real_t(2.21), variation);
	// The hidden emitter surfaces are small domes. Their normals spread
	// near the rim and turn toward the surface normal around the center.
	const real_t elevation = Math::deg_to_rad(Math::lerp(real_t(81.0), real_t(54.0), radius));
	const real_t horizontal = Math::cos(elevation) * speed;
	const Vector2 velocity = radial * horizontal;
	const real_t rise = Math::sin(elevation) * speed;
	const Color event(p_phase, rise / 3.2, p_random.randf(), 1.0);
	const Vector3 origin(center.x, real_t(0.024) + (1.0 - radius) * 0.031, center.y);
	const int tile = r_mesh.positions.size();
	r_mesh.append_vertex(origin, Vector2(0.0, 0.0), velocity, event);
	r_mesh.append_vertex(origin, Vector2(1.0, 0.0), velocity, event);
	r_mesh.append_vertex(origin, Vector2(0.0, 1.0), velocity, event);
	r_mesh.append_vertex(origin, Vector2(1.0, 1.0), velocity, event);
	r_mesh.append_quad(tile, tile + 1, tile + 2, tile + 3);
}

} // namespace

void add_crimson_waterfall_local_splash(Node3D *p_parent, const Transform3D &p_surface_frame,
		bool p_long_emitter, uint32_t p_seed) {
	ERR_FAIL_NULL(p_parent);
	ERR_FAIL_COND(!p_surface_frame.is_finite() || p_surface_frame.basis.determinant() <= CMP_EPSILON);
	RandomPCG random(p_seed ^ 0x16430c93u);
	SplashMesh mesh;
	if (p_long_emitter) {
		append_contact_arc(mesh, Vector2(0.93, 0.56), 0.31);
		append_contact_film(mesh, -0.45, 0.72, 0.88, -0.21, 0.15, 0.69);
		append_contact_film(mesh, 0.035, 0.52, 0.67, 0.17, 0.21, 0.22);
		append_contact_film(mesh, 0.44, 0.63, 0.86, 0.24, 0.12, 0.97);
	} else {
		append_contact_arc(mesh, Vector2(0.40, 0.37), 0.38);
		append_contact_film(mesh, -0.018, 0.59, 0.71, 0.09, 0.16, 0.42);
	}
	// 9 or 18 retained launch slots over 0.60 s are 15 or 30 births/s.
	const int launches = p_long_emitter ? 18 : 9;
	for (int i = 0; i < launches; ++i) {
		const real_t phase = (i + real_t(random.randf()) * real_t(0.72)) / launches;
		append_droplet(mesh, random, p_long_emitter, i, phase);
	}

	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_shader(get_local_splash_shader());
	material->set_render_priority(12);
	material->set_shader_parameter(SNAME("gravity"), p_surface_frame.basis.inverse().xform(Vector3(0.0, -3.15, 0.0)));
	material->set_shader_parameter(SNAME("seed_phase"), real_t(p_seed % 997) * real_t(0.059));
	material->set_shader_parameter(SNAME("long_emitter"), p_long_emitter);
	MeshInstance3D *splash = memnew(MeshInstance3D);
	splash->set_name(p_long_emitter ? "LocalSplashLong" : "LocalSplashShort");
	splash->set_mesh(mesh.bake());
	splash->set_transform(p_surface_frame);
	splash->set_material_override(material);
	splash->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	splash->set_gi_mode(GeometryInstance3D::GI_MODE_DISABLED);
	splash->set_extra_cull_margin(2.0);
	splash->set_visibility_range_end(63.0);
	splash->set_visibility_range_end_margin(10.0);
	splash->set_visibility_range_fade_mode(GeometryInstance3D::VISIBILITY_RANGE_FADE_SELF);
	p_parent->add_child(splash, true, Node::INTERNAL_MODE_BACK);
}

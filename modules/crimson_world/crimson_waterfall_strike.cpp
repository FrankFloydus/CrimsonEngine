#include "crimson_waterfall_strike.h"

#include "core/io/image.h"
#include "core/math/random_pcg.h"
#include "core/object/object.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"

namespace {

const char *const STRIKE_SHADER = R"SHADER(
shader_type spatial;
render_mode blend_mix, depth_draw_never, depth_test_disabled, cull_front, ambient_light_disabled, shadows_disabled;

instance uniform vec3 crimson_water_effect_light : instance_index(4) = vec3(1.0);
uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;
uniform sampler3D turbulence : repeat_enable, filter_linear;
uniform vec3 box_center;
uniform vec3 box_half_size;
uniform vec3 strike_size;
uniform bool has_placed_foam = false;
uniform float pool_grade;
uniform float seed_phase;
uniform float extinction;

varying vec3 box_point;
varying flat vec3 eye_at_strike;
varying flat vec3 parallel_view;

void vertex() {
	mat4 view_to_strike = inverse(MODELVIEW_MATRIX);
	box_point = VERTEX + box_center;
	eye_at_strike = view_to_strike[3].xyz + box_center;
	parallel_view = -view_to_strike[2].xyz;
}

vec3 placed_water_density(vec3 point, float height, float fine_weight) {
	float along = point.z / strike_size.z;
	float across = point.x / strike_size.x;
	float up = height / strike_size.y;
	float spread = smoothstep(0.02, 0.79, along);
	float shoulders = 1.0 - smoothstep(0.60 + 0.17 * spread, 0.99, abs(across + 0.075 * spread));
	float contact = smoothstep(0.012, 0.13, height);
	if (shoulders < 0.001 || up > 1.04 || along < -0.09) {
		return vec3(0.0);
	}

	// Pressure from the falling sheet sends vapor both out into the pool
	// and up the face. Sample the two velocities in separate fields so the
	// spreading mist does not climb in lockstep with the strike.
	vec3 lift = vec3(point.x + 0.24 * point.z, height, point.z - 0.26 * point.x);
	lift -= TIME * vec3(0.38, 1.44, 1.35);
	float billow = textureLod(turbulence, lift * vec3(0.145, 0.253, 0.245) + vec3(seed_phase, 0.17, 0.67), 0.0).r;
	float fold = textureLod(turbulence, (lift + vec3(billow * 1.36, 0.0, -0.93 * billow)) *
			vec3(0.292, 0.462, 0.354) + vec3(0.31, seed_phase, 0.57), 0.0).r;
	float outlets = 0.51 + 0.19 * sin(point.x * 0.84 - 0.37 * TIME + seed_phase) +
			0.15 * sin(point.x * 1.77 + 0.74 * TIME - seed_phase);
	float pulse = smoothstep(0.35, 0.72, 0.57 * billow + 0.43 * outlets);
	float crest = mix(0.32, 0.81, pulse) + (fold - 0.5) * 0.28;
	float away_from_face = along - up * 0.19 + (billow - 0.5) * 0.12;
	float rooted = smoothstep(-0.075, 0.07, along) *
			(1.0 - smoothstep(0.18, 0.49 + pulse * 0.07, away_from_face));
	float vertical_shape = 1.0 - smoothstep(crest * 0.41, crest + 0.14, up);
	float scallops = smoothstep(0.30, 0.71, 0.57 * billow + 0.43 * fold);
	float loft = rooted * vertical_shape * mix(0.34, 1.30, pulse) * mix(0.42, 1.24, scallops);
	float lifted_wisps = rooted * smoothstep(0.22, 0.49, up) *
			(1.0 - smoothstep(0.66 + fold * 0.14, 1.00, up)) * smoothstep(0.56, 0.77, billow) * 0.21;

	vec3 outward = vec3(point.x - 0.32 * point.z, height + 0.085 * point.x, point.z);
	outward -= TIME * vec3(0.87, 0.21, 4.35);
	float strips = textureLod(turbulence, outward * vec3(0.181, 0.723, 0.243) + vec3(0.52, seed_phase, 0.435), 0.0).r;
	float texture_fine = mix(0.5, textureLod(turbulence, outward * vec3(0.482, 1.131, 0.401) +
			vec3(seed_phase, 0.169, 0.73), 0.0).r, fine_weight);
	float vapor_edge = 0.19 + 0.19 * strips - 0.18 * spread;
	float low_sheet = (1.0 - smoothstep(vapor_edge * 0.38, vapor_edge, up));
	float fingers = smoothstep(0.36, 0.69, strips * 0.76 + texture_fine * 0.24);
	float sweep = smoothstep(-0.002, 0.148, along) *
			(1.0 - smoothstep(0.50, 1.0, along + (strips - 0.5) * 0.27));
	float moving_band = sweep * low_sheet * mix(0.10, 0.85, fingers);
	// Keep the brightest loft over the falling water. The side gaps and the
	// forward edge give the jets and ground-level foam room to show.
	float loft_width = 1.0 - smoothstep(0.42 + 0.10 * spread, 0.98, abs(across));
	float crest_fade = 1.0 - smoothstep(0.88, 1.04, up);
	float fresh_scatter = ((loft + lifted_wisps) * loft_width * crest_fade + 0.21 * moving_band) * shoulders * contact;
	float drift_scatter = 0.57 * moving_band * shoulders * contact;
	float white_core = mix(0.48, 0.97, 0.62 * scallops + 0.38 * fingers);
	return vec3(fresh_scatter, drift_scatter, white_core);
}

vec3 water_density(vec3 point, float fine_weight) {
	float height = point.y - pool_grade * max(point.z, 0.0);
	if (height < 0.0) {
		return vec3(0.0);
	}
	if (has_placed_foam) {
		return placed_water_density(point, height, fine_weight);
	}
	float along = point.z / strike_size.z;
	float across = point.x / strike_size.x;
	float up = height / strike_size.y;
	// Fresh froth rises directly out of the strike. The lower part spreads
	// outward and loses density as the current carries it away.
	vec3 rise = point - TIME * vec3(0.17, 1.64, 1.25);
	vec3 wash = point - TIME * vec3(-0.22, 0.47, 3.32);
	const mat3 turn = mat3(vec3(0.80, 0.36, -0.48), vec3(0.0, 0.80, 0.60), vec3(0.60, -0.48, 0.64));
	float coarse = textureLod(turbulence, (turn * rise) * vec3(0.17, 0.24, 0.22) + vec3(seed_phase, 0.31, 0.059), 0.0).r;
	float roll = textureLod(turbulence, (transpose(turn) * wash) * vec3(0.34, 0.31, 0.27) + vec3(0.52, seed_phase, 0.435), 0.0).r;
	vec3 shiver = (turn * rise) * vec3(0.47, 0.57, 0.50) + vec3(0.23, -0.19 * TIME, seed_phase) + 0.13 * (roll - 0.5);
	float detail = mix(0.5, textureLod(turbulence, shiver, 0.0).r, fine_weight);
	float feed = 0.52 + 0.19 * sin(point.x * 0.57 + seed_phase) +
			0.14 * sin(point.x * 1.19 - 0.28 * TIME - seed_phase);
	float rooted = 1.0 - smoothstep(0.11, 0.39, along);
	float side = 1.0 - smoothstep(0.59 + 0.11 * coarse, 0.96, abs(across - 0.10 * rooted - 0.045 * detail));
	float rebound_height = mix(0.56, 1.02, feed) * (1.0 - smoothstep(0.14, 0.69, along) * 0.51);
	float rim = up - (coarse - 0.5) * 0.29 - (detail - 0.5) * 0.19;
	float lift = 1.0 - smoothstep(0.24, rebound_height, rim);
	float source = smoothstep(-0.075, 0.065, along) * (1.0 - smoothstep(0.20, 0.59, along));
	float clumps = smoothstep(0.28, 0.72, 0.60 * coarse + 0.40 * detail);
	float contact = smoothstep(0.008, 0.13, height);
	float main_spray = side * contact * source * lift *
			mix(0.30, 1.0, clumps) * mix(0.61, 1.14, feed);
	float apron = smoothstep(0.01, 0.19, along) * (1.0 - smoothstep(0.36, 0.99, along + (roll - 0.5) * 0.24));
	float low_edge = 0.12 + 0.27 * roll - 0.13 * clamp(along, 0.0, 1.0);
	float drifting = smoothstep(0.27, 0.72, 0.89 * roll + 0.11 * detail);
	float suspended = apron * contact * (1.0 - smoothstep(low_edge * 0.34, low_edge, up)) *
			side * mix(0.11, 0.49, drifting);
	return vec3(main_spray, suspended, mix(0.46, 0.84, 0.63 * clumps + 0.37 * coarse));
}

void fragment() {
	float box_depth = max(-VERTEX.z, 0.0001);
	vec3 origin = eye_at_strike;
	vec3 ray = (box_point - origin) / box_depth;
	if (PROJECTION_MATRIX[3][3] > 0.5) {
		ray = parallel_view;
		origin = box_point - ray * box_depth;
	}
	vec3 safe_ray = mix(vec3(-1.0), vec3(1.0), greaterThanEqual(ray, vec3(0.0))) * max(abs(ray), vec3(0.0001));
	vec3 a = (box_center - box_half_size - origin) / safe_ray;
	vec3 b = (box_center + box_half_size - origin) / safe_ray;
	vec3 near_z = min(a, b);
	vec3 far_z = max(a, b);
	float start = max(0.015, max(near_z.x, max(near_z.y, near_z.z)));
	float exit_depth = min(far_z.x, min(far_z.y, far_z.z));
	float depth = texture(scene_depth, SCREEN_UV).r;
	float scene_z = exit_depth + 1.0;
	if (depth > 0.000001) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
		vec3 ndc = vec3(SCREEN_UV, depth) * 2.0 - 1.0;
#else
		vec3 ndc = vec3(SCREEN_UV * 2.0 - 1.0, depth);
#endif
		vec4 hit = INV_PROJECTION_MATRIX * vec4(ndc, 1.0);
		scene_z = -hit.z / max(hit.w, 0.00001);
	}
	float end = min(exit_depth, scene_z);
	if (end <= start) {
		discard;
	}

	float ray_metres = max(length(ray), 0.0001);
	const int MAX_GENERIC_SAMPLES = 24;
	const int MAX_PLACED_SAMPLES = 52;
	int samples;
	float depth_step;
	float sample_phase;
	if (has_placed_foam) {
		// Adjacent rays use the same metric step. Opaque terrain clips the
		// last segment without moving the earlier taps or introducing a
		// screen-space dither pattern into the spray.
		depth_step = max(0.155 / ray_metres, (exit_depth - start) / float(MAX_PLACED_SAMPLES));
		samples = int(clamp(ceil((end - start) / depth_step), 1.0, float(MAX_PLACED_SAMPLES)));
		sample_phase = 0.5;
	} else {
		samples = int(clamp(ceil((end - start) * ray_metres / 0.22), 6.0, float(MAX_GENERIC_SAMPLES)));
		depth_step = (end - start) / float(samples);
		float jitter = fract(52.9829189 * fract(dot(floor(FRAGCOORD.xy), vec2(0.06711056, 0.00583715))));
		sample_phase = 0.20 + 0.60 * jitter;
	}
	float metre_step = depth_step * ray_metres;
	float fine_weight = has_placed_foam ? 1.0 - smoothstep(0.12, 0.31, metre_step) :
			1.0 - smoothstep(0.26, 0.53, metre_step);
	float contact_scale = has_placed_foam ? ray_metres : 1.0;
	float opaque_limit = has_placed_foam ? 0.025 : 0.045;
	float transmittance = 1.0;
	float lit_spray = 0.0;
	for (int i = 0; i < MAX_PLACED_SAMPLES; i++) {
		if (i >= samples || transmittance < opaque_limit) {
			break;
		}
		float segment_start = start + float(i) * depth_step;
		float segment_depth = has_placed_foam ? clamp(end - segment_start, 0.0, depth_step) : depth_step;
		float distance_along_ray = segment_start + sample_phase * segment_depth;
		vec3 point = origin + ray * distance_along_ray;
		vec3 water = water_density(point, fine_weight);
		float rock_contact = smoothstep(0.0, 0.25, (scene_z - distance_along_ray) * contact_scale);
		float density = water.x + water.y;
		float scattered = 1.0 - exp(-density * segment_depth * ray_metres * rock_contact * extinction);
		lit_spray += transmittance * scattered * water.z * (water.x / max(density, 0.0001));
		transmittance *= 1.0 - scattered;
	}
	float coverage = 1.0 - transmittance;
	if (coverage < (has_placed_foam ? 0.001 : 0.009)) {
		discard;
	}
	float fresh = lit_spray / coverage;
	NORMAL = normalize(mat3(VIEW_MATRIX) * vec3(0.0, 1.0, 0.0));
	ALBEDO = mix(vec3(0.50, 0.52, 0.51), vec3(0.81, 0.80, 0.75), fresh);
	// Small droplets scatter light from the whole sky. Use a neutral fill
	// and a bounded direct contribution so bright sunlight preserves detail.
	EMISSION = mix(vec3(0.214, 0.216, 0.201), vec3(0.404, 0.400, 0.369), fresh) * crimson_water_effect_light * EXPOSURE;
	if (has_placed_foam) {
		// Drift stays cool and transparent. Densely aerated water at the
		// toe catches a warmer, brighter sky fill even before direct light.
		ALBEDO = mix(vec3(0.58, 0.61, 0.63), vec3(0.93, 0.91, 0.85), fresh);
		EMISSION = mix(vec3(0.236, 0.241, 0.238), vec3(0.498, 0.474, 0.424), fresh) * crimson_water_effect_light * EXPOSURE;
	}
	ROUGHNESS = 1.0;
	SPECULAR = 0.0;
	ALPHA = coverage * 0.91 * (has_placed_foam ? smoothstep(0.001, 0.012, coverage) : 1.0);
}

void light() {
	vec3 incident = LIGHT_COLOR * 0.318309886;
	float luminance = dot(incident, vec3(0.2126, 0.7152, 0.0722));
	vec3 neutral = mix(vec3(luminance), incident, 0.34);
	float side_light = mix(0.53, 0.86, max(dot(NORMAL, LIGHT), 0.0));
	if (has_placed_foam) {
		// Water droplets scatter across the hemisphere, with the brightest
		// contribution when the sun lights the plume from behind.
		float forward_scatter = max(dot(-LIGHT, VIEW), 0.0);
		float phase = 0.69 + forward_scatter * forward_scatter * 0.38;
		vec3 transmitted = mix(vec3(luminance), incident, 0.46);
		DIFFUSE_LIGHT += min(transmitted * 0.39, vec3(0.31)) * ATTENUATION * phase;
	} else {
		DIFFUSE_LIGHT += min(neutral * 0.36, vec3(0.29)) * ATTENUATION * side_light;
	}
}
)SHADER";

// A repeatable gradient field shared by all strike materials.
Ref<ImageTexture3D> make_turbulence() {
	constexpr int SIZE = 80;
	constexpr int GRID = 10;
	constexpr Vector3 directions[] = {
		Vector3(1, 1, 0), Vector3(-1, 1, 0), Vector3(1, -1, 0), Vector3(-1, -1, 0),
		Vector3(1, 0, 1), Vector3(-1, 0, 1), Vector3(1, 0, -1), Vector3(-1, 0, -1),
		Vector3(0, 1, 1), Vector3(0, -1, 1), Vector3(0, 1, -1), Vector3(0, -1, -1),
	};
	Vector3 lattice[GRID][GRID][GRID];
	RandomPCG random(0x41ed8a37u);
	for (auto &plane : lattice) {
		for (auto &row : plane) {
			for (Vector3 &point : row) {
				point = directions[random.rand() % 12] * real_t(0.707106781);
			}
		}
	}

	int cell[SIZE];
	float fraction[SIZE];
	float blend[SIZE];
	for (int i = 0; i < SIZE; ++i) {
		const float coord = (i + 0.5f) * GRID / SIZE;
		cell[i] = int(coord);
		const float t = coord - cell[i];
		fraction[i] = t;
		blend[i] = t * t * t * (t * (6.0f * t - 15.0f) + 10.0f);
	}

	Vector<Ref<Image>> slices;
	slices.resize(SIZE);
	for (int z = 0; z < SIZE; ++z) {
		PackedByteArray pixels;
		pixels.resize(SIZE * SIZE);
		uint8_t *pixel = pixels.ptrw();
		const auto &lower = lattice[cell[z]];
		const auto &upper = lattice[(cell[z] + 1) % GRID];
		for (int y = 0; y < SIZE; ++y) {
			const int low_y = cell[y];
			const int high_y = (low_y + 1) % GRID;
			for (int x = 0; x < SIZE; ++x) {
				const int low_x = cell[x];
				const int high_x = (low_x + 1) % GRID;
				const Vector3 delta(fraction[x], fraction[y], fraction[z]);
				const auto sample_row = [&](const Vector3 (&p_row)[GRID], const Vector3 &p_offset) {
					return Math::lerp(p_row[low_x].dot(p_offset),
							p_row[high_x].dot(p_offset - Vector3(1, 0, 0)), real_t(blend[x]));
				};
				const real_t low_z = Math::lerp(sample_row(lower[low_y], delta),
						sample_row(lower[high_y], delta - Vector3(0, 1, 0)), real_t(blend[y]));
				const real_t high_z = Math::lerp(sample_row(upper[low_y], delta - Vector3(0, 0, 1)),
						sample_row(upper[high_y], delta - Vector3(0, 1, 1)), real_t(blend[y]));
				const real_t value = CLAMP(real_t(0.5) + real_t(1.05) * Math::lerp(low_z, high_z, real_t(blend[z])), 0.0, 1.0);
				*pixel++ = uint8_t(value * 255.0 + 0.5);
			}
		}
		slices.write[z] = Image::create_from_data(SIZE, SIZE, false, Image::FORMAT_L8, pixels);
	}
	Ref<ImageTexture3D> volume;
	volume.instantiate();
	ERR_FAIL_COND_V(volume->create(Image::FORMAT_L8, SIZE, SIZE, SIZE, false, slices) != OK, Ref<ImageTexture3D>());
	return volume;
}

} // namespace

void add_crimson_waterfall_strike(Node3D *p_parent, const Vector3 &p_landing, const Vector3 &p_downstream,
		real_t p_width, real_t p_drop, real_t p_receiving_grade, uint32_t p_seed, bool p_has_placed_foam) {
	static ObjectID turbulence_id;
	Ref<ImageTexture3D> turbulence = ObjectDB::get_instance<ImageTexture3D>(turbulence_id);
	if (turbulence.is_null()) {
		turbulence = make_turbulence();
		ERR_FAIL_COND(turbulence.is_null());
		turbulence_id = turbulence->get_instance_id();
	}
	static ObjectID shader_id;
	Ref<Shader> shader = ObjectDB::get_instance<Shader>(shader_id);
	if (shader.is_null()) {
		shader.instantiate();
		shader->set_name("Crimson Water Weather Effect");
		shader->set_code(STRIKE_SHADER);
		shader_id = shader->get_instance_id();
	}

	const real_t width = MAX(real_t(0.24), p_width * real_t(0.5));
	const real_t height = CLAMP(real_t(0.45) + p_drop * real_t(0.28), real_t(1.20), real_t(5.5));
	const real_t runout = CLAMP(width * real_t(0.68) + p_drop * real_t(0.155), real_t(1.8), real_t(12.0));
	const Vector3 strike_size(width, height, runout);
	const Vector3 minimum(-width * 1.05, MIN(real_t(0.0), runout * p_receiving_grade) - 0.20, -runout * 0.095);
	const Vector3 maximum(width * 1.05, height * 1.23 + MAX(real_t(0.0), runout * p_receiving_grade), runout * 1.045);
	const Vector3 center = (minimum + maximum) * real_t(0.5);
	const Vector3 size = maximum - minimum;
	const Vector3 up(0.0, 1.0, 0.0);
	const Basis basis(up.cross(p_downstream), up, p_downstream);

	Ref<BoxMesh> box;
	box.instantiate();
	box->set_size(size);
	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_shader(shader);
	material->set_render_priority(11);
	material->set_shader_parameter(SNAME("turbulence"), turbulence);
	material->set_shader_parameter(SNAME("box_center"), center);
	material->set_shader_parameter(SNAME("box_half_size"), size * real_t(0.5));
	material->set_shader_parameter(SNAME("strike_size"), strike_size);
	material->set_shader_parameter(SNAME("has_placed_foam"), p_has_placed_foam);
	material->set_shader_parameter(SNAME("pool_grade"), p_receiving_grade);
	material->set_shader_parameter(SNAME("seed_phase"), float(p_seed % 997) * 0.047f);
	material->set_shader_parameter(SNAME("extinction"), Math::lerp(real_t(0.63), real_t(1.44),
			Math::smoothstep(real_t(4.8), real_t(11.0), p_drop)));

	MeshInstance3D *spray = memnew(MeshInstance3D);
	spray->set_name(SNAME("ImpactSprayCurtain"));
	spray->set_mesh(box);
	spray->set_material_override(material);
	spray->set_transform(Transform3D(basis, p_landing + basis.xform(center)));
	spray->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	spray->set_gi_mode(GeometryInstance3D::GI_MODE_DISABLED);
	spray->set_visibility_range_end(96.0);
	spray->set_visibility_range_end_margin(16.0);
	spray->set_visibility_range_fade_mode(GeometryInstance3D::VISIBILITY_RANGE_FADE_SELF);
	p_parent->add_child(spray, false, Node::INTERNAL_MODE_BACK);
}

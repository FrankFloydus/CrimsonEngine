#include "crimson_waterfall_impact_vapor.h"

#include "core/io/image.h"
#include "core/math/random_pcg.h"
#include "core/object/object.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/shader.h"

namespace {

constexpr const char *VAPOR_SHADER = R"SHADER(
shader_type spatial;
render_mode blend_mix, cull_disabled, depth_draw_never, ambient_light_disabled, shadows_disabled, specular_disabled;

instance uniform vec3 crimson_water_effect_light : instance_index(4) = vec3(1.0);
uniform sampler2D vapor_field : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;
uniform vec2 area;
uniform bool skirt;
uniform float seed;

varying flat float is_puff;
varying flat float cycle;
varying flat float opacity;
varying flat float variant;
varying float puff_age;

void vertex() {
	is_puff = COLOR.r;
	cycle = COLOR.b;
	opacity = COLOR.g;
	variant = COLOR.a;
	puff_age = 0.0;
	if (is_puff > 0.5) {
		float lifespan = skirt ? mix(1.08, 2.66, variant) : mix(0.50, 1.16, variant);
		float birth_clock = TIME / lifespan + cycle;
		float age = fract(birth_clock);
		float turn = fract(sin((floor(birth_clock) + seed) * 17.32 + cycle * 18.41) * 372.627);
		// The loose vapor follows moving parcels. Fade both ends of the
		// lifetime so resetting an emitter never jumps a visible sprite.
		puff_age = age;
		float travel = (1.0 - exp(-1.28 * age)) / 0.722;
		VERTEX.z += area.y * travel * (skirt ? mix(0.38, 0.86, turn) : mix(0.31, 0.61, turn));
		float lift = skirt ? min(area.y * 0.35, 2.2) : min(area.y * 0.23, 1.2);
		VERTEX.y += lift * (sin(age * 2.07) * (0.58 + 0.42 * variant) + age * 0.13);
		VERTEX.x += area.y * (turn - 0.5) * 0.37 * travel;

		mat3 view_to_local = inverse(mat3(MODELVIEW_MATRIX));
		vec3 right = normalize(view_to_local[0]);
		vec3 camera_up = normalize(view_to_local[1]);
		vec2 corner = UV * 2.0 - 1.0;
		float radius = min(area.x, area.y * 1.45) * mix(0.075, skirt ? 0.27 : 0.205, smoothstep(0.01, 0.88, age));
		radius *= mix(0.78, 1.15, variant);
		float tilt = (turn - 0.5) * 0.84 + (variant - 0.5) * 0.30 * age;
		corner = mat2(vec2(cos(tilt), sin(tilt)), vec2(-sin(tilt), cos(tilt))) * corner;
		VERTEX += right * corner.x * radius * (skirt ? 1.30 : 1.12) + camera_up * corner.y * radius;
	} else {
		float advect = seed + cycle + TIME * 0.31;
		VERTEX.y += sin(advect * 6.283 + UV.x * 5.6 - UV.y * 5.1) * sin(UV.y * 3.14159) * 0.038;
	}
}

float depth_fade(vec2 screen_uv, float view_z, mat4 inverse_projection, float soft_distance) {
	float depth = texture(scene_depth, screen_uv).r;
	if (depth <= 0.000001) {
		return 1.0;
	}
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	depth = depth * 2.0 - 1.0;
#endif
	vec4 hit = inverse_projection * vec4(screen_uv * 2.0 - 1.0, depth, 1.0);
	float gap = view_z - hit.z / max(0.0001, hit.w);
	return smoothstep(0.008, soft_distance, gap);
}

void fragment() {
	float coverage;
	float density;
	if (is_puff > 0.5) {
		vec2 point = UV * 2.0 - 1.0;
		vec2 drift = vec2(cycle * 5.7 + seed, -puff_age * 0.44 + variant * 3.1);
		vec2 coarse = texture(vapor_field, point * vec2(0.21, 0.23) + drift).rg;
		float billow = texture(vapor_field, point * vec2(0.34, 0.39) + drift + (coarse - 0.5) * 0.11).r;
		vec2 distortion = vec2(coarse.r - 0.5, coarse.g - 0.5) * (0.24 + puff_age * 0.11);
		vec2 outline = (point + distortion) * vec2(0.86, 1.04);
		float edge = 1.0 - smoothstep(0.20, 0.89, length(outline) + (0.5 - billow) * 0.16);
		float perimeter = 1.0 - smoothstep(0.82, 1.0, max(abs(point.x), abs(point.y)));
		float lifetime = smoothstep(0.015, skirt ? 0.19 : 0.11, puff_age) *
				(1.0 - smoothstep(0.50, 0.99, puff_age));
		density = smoothstep(0.30, 0.74, 0.48 * billow + 0.52 * coarse.r);
		coverage = edge * perimeter * lifetime * opacity * density * (skirt ? 1.20 : 1.0);
	} else {
		float run = UV.y;
		float lateral = UV.x * 2.0 - 1.0;
		float clock = TIME * mix(0.24, 0.56, variant);
		vec2 moving = vec2(UV.x * 0.78 + seed + cycle, run * 0.91 - clock + cycle * 3.1);
		vec2 coarse = texture(vapor_field, moving + vec2(run * 0.15, 0.0)).rg;
		float rolling = texture(vapor_field, moving * vec2(0.81, 1.47) + vec2(cycle + 0.12 * (coarse.g - 0.5), -clock * 0.44)).r;
		float texture_density = 0.66 * coarse.r + 0.34 * rolling;
		density = smoothstep(0.30, 0.71, texture_density);

		float irregular_side = abs(lateral + (coarse.g - 0.5) * 0.26);
		float side = 1.0 - smoothstep(0.21, 0.95, irregular_side + run * 0.09);
		float tail = 1.0 - smoothstep(0.44 + coarse.r * 0.22, 0.98, run);
		float front = smoothstep(0.01, 0.21, run);
		float facing = abs(dot(normalize(NORMAL), normalize(VIEW)));
		float angular = smoothstep(0.07, mix(0.37, 0.57, variant), facing);
		coverage = side * tail * front * angular * opacity * density;
	}

	vec3 water_white = mix(vec3(0.67, 0.70, 0.69), vec3(0.94, 0.92, 0.87), density);
	ALBEDO = water_white;
	EMISSION = water_white * mix(0.22, 0.42, density) * crimson_water_effect_light * EXPOSURE;
	ALPHA = coverage * depth_fade(SCREEN_UV, VERTEX.z, INV_PROJECTION_MATRIX, is_puff > 0.5 ? 0.36 : 0.22);
}

void light() {
	vec3 incoming = LIGHT_COLOR * 0.318309886;
	float luma = dot(incoming, vec3(0.2126, 0.7152, 0.0722));
	float forward = max(0.0, dot(-LIGHT, VIEW));
	vec3 sky = mix(vec3(luma), incoming, 0.37);
	DIFFUSE_LIGHT += ALBEDO * min(sky * (0.32 + 0.16 * forward * forward), vec3(0.31)) * ATTENUATION;
}
)SHADER";

constexpr int TEXTURE_SIZE = 256;

float lattice_value(uint32_t p_x, uint32_t p_y, uint32_t p_seed) {
	uint32_t h = p_x * 0xa511e9b3u ^ p_y * 0x63d83595u ^ p_seed;
	h ^= h >> 16;
	h *= 0x7feb352du;
	h ^= h >> 15;
	h *= 0x846ca68bu;
	h ^= h >> 16;
	return float(h & 0xffffu) / 65535.0f;
}

float tiled_noise(float p_x, float p_y, int p_period, uint32_t p_seed) {
	const float x = p_x * p_period;
	const float y = p_y * p_period;
	const int ix = int(x);
	const int iy = int(y);
	const int next_x = (ix + 1) % p_period;
	const int next_y = (iy + 1) % p_period;
	const float fx = x - ix;
	const float fy = y - iy;
	const float tx = fx * fx * (3.0f - 2.0f * fx);
	const float ty = fy * fy * (3.0f - 2.0f * fy);
	const float low = Math::lerp(lattice_value(ix, iy, p_seed), lattice_value(next_x, iy, p_seed), tx);
	const float high = Math::lerp(lattice_value(ix, next_y, p_seed), lattice_value(next_x, next_y, p_seed), tx);
	return Math::lerp(low, high, ty);
}

Ref<ImageTexture> get_vapor_noise() {
	static ObjectID texture_id;
	Ref<ImageTexture> texture = ObjectDB::get_instance<ImageTexture>(texture_id);
	if (texture.is_valid()) {
		return texture;
	}
	PackedByteArray bytes;
	bytes.resize(TEXTURE_SIZE * TEXTURE_SIZE * 4);
	uint8_t *out = bytes.ptrw();
	for (int y = 0; y < TEXTURE_SIZE; ++y) {
		const float v = float(y) / TEXTURE_SIZE;
		for (int x = 0; x < TEXTURE_SIZE; ++x) {
			const float u = float(x) / TEXTURE_SIZE;
			const float broad = tiled_noise(u, v, 7, 0x181d0af9u);
			const float fold = tiled_noise(u, v, 17, 0x51c330f2u);
			const float detail = tiled_noise(u, v, 31, 0xa4826c9du);
			const float warp = tiled_noise(u, v, 11, 0xc1612e4du);
			*out++ = uint8_t((broad * 0.62f + fold * 0.28f + detail * 0.10f) * 255.0f);
			*out++ = uint8_t(warp * 255.0f);
			*out++ = 0;
			*out++ = 255;
		}
	}
	Ref<Image> image = Image::create_from_data(TEXTURE_SIZE, TEXTURE_SIZE, false, Image::FORMAT_RGBA8, bytes);
	image->generate_mipmaps();
	texture = ImageTexture::create_from_image(image);
	texture_id = texture->get_instance_id();
	return texture;
}

struct Sheet {
	float lane;
	float width;
	float start;
	float length;
	float lift;
	float opacity;
};

void append_sheet(PackedVector3Array &r_positions, PackedVector3Array &r_normals,
		PackedVector2Array &r_uvs, PackedColorArray &r_colors, PackedInt32Array &r_indices,
		const Sheet &p_sheet, const Vector2 &p_size, float p_phase) {
	constexpr int COLUMNS = 12;
	constexpr int ROWS = 12;
	const int first = r_positions.size();
	for (int row = 0; row <= ROWS; ++row) {
		const real_t v = real_t(row) / ROWS;
		const real_t bank_curve = Math::sin(v * 2.62 + p_phase * 3.2) * 0.075;
		const real_t bloom = Math::lerp(real_t(0.50), real_t(1.0), Math::sin(v * real_t(1.77)));
		for (int column = 0; column <= COLUMNS; ++column) {
			const real_t u = real_t(column) / COLUMNS;
			const real_t across = u * 2.0 - 1.0;
			const real_t x = p_size.x * (p_sheet.lane + 0.5 * p_sheet.width * across * bloom + bank_curve * v);
			const real_t z = p_size.y * (p_sheet.start + p_sheet.length * v + across * 0.08 * v);
			const real_t rise = p_sheet.lift * v * (1.61 - 0.58 * v) * (0.92 - 0.20 * across * across);
			r_positions.push_back(Vector3(x, 0.06 + rise, z));
			const real_t slope = p_sheet.lift * (1.61 - 1.16 * v) / (p_size.y * p_sheet.length);
			r_normals.push_back(Vector3(0.0, 1.0, -slope).normalized());
			r_uvs.push_back(Vector2(u, v));
			r_colors.push_back(Color(0.0f, p_sheet.opacity, p_phase, CLAMP(p_sheet.lift * 0.71f, 0.13f, 0.98f)));
			if (row < ROWS && column < COLUMNS) {
				const int corner = first + row * (COLUMNS + 1) + column;
				r_indices.push_back(corner);
				r_indices.push_back(corner + 1);
				r_indices.push_back(corner + COLUMNS + 1);
				r_indices.push_back(corner + 1);
				r_indices.push_back(corner + COLUMNS + 2);
				r_indices.push_back(corner + COLUMNS + 1);
			}
		}
	}
}

Ref<ArrayMesh> create_vapor_mesh(const Vector2 &p_size, bool p_is_skirt, uint32_t p_seed) {
	PackedVector3Array positions;
	PackedVector3Array normals;
	PackedVector2Array uvs;
	PackedColorArray colors;
	PackedInt32Array indices;
	RandomPCG rng(p_seed);
	const Sheet plume_sheets[] = {
		{ -0.11f, 0.72f, 0.01f, 0.65f, 0.17f, 0.39f },
		{ 0.09f, 0.54f, 0.02f, 0.73f, 0.53f, 0.30f },
	};
	const Sheet skirt_sheets[] = {
		{ -0.15f, 0.65f, 0.02f, 0.57f, 1.07f, 0.48f },
		{ 0.16f, 0.61f, 0.03f, 0.54f, 0.82f, 0.43f },
		{ -0.27f, 0.41f, 0.16f, 0.67f, 0.33f, 0.31f },
		{ 0.07f, 0.44f, 0.05f, 0.85f, 0.51f, 0.35f },
		{ 0.30f, 0.35f, 0.18f, 0.70f, 0.41f, 0.29f },
	};
	const Sheet *sheets = p_is_skirt ? skirt_sheets : plume_sheets;
	const int sheet_count = p_is_skirt ? 5 : 2;
	for (int i = 0; i < sheet_count; ++i) {
		append_sheet(positions, normals, uvs, colors, indices, sheets[i], p_size, rng.randf());
	}

	const int puff_count = p_is_skirt ? 13 : 9;
	constexpr Vector2 corners[] = { Vector2(0.0, 0.0), Vector2(1.0, 0.0), Vector2(0.0, 1.0), Vector2(1.0, 1.0) };
	constexpr int quad[] = { 0, 1, 2, 1, 3, 2 };
	for (int index = 0; index < puff_count; ++index) {
		const real_t lane = (real_t(index) + rng.randf()) / puff_count - 0.5;
		const Vector3 center(lane * p_size.x * (p_is_skirt ? 0.86 : 0.71),
				Math::lerp(real_t(0.28), real_t(0.66), real_t(rng.randf())), p_size.y * rng.randf() * 0.12);
		const Color settings(1.0f, rng.random(0.42f, p_is_skirt ? 0.82f : 0.77f), rng.randf(), rng.randf());
		const int first = positions.size();
		for (const Vector2 &corner : corners) {
			positions.push_back(center);
			normals.push_back(Vector3(0.0, 1.0, 0.0));
			uvs.push_back(corner);
			colors.push_back(settings);
		}
		for (int vertex : quad) {
			indices.push_back(first + vertex);
		}
	}

	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = positions;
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

void add_crimson_waterfall_impact_vapor(Node3D *p_parent, const Transform3D &p_frame,
		const Vector2 &p_size, bool p_is_skirt, uint32_t p_seed) {
	ERR_FAIL_NULL(p_parent);
	ERR_FAIL_COND(!p_frame.is_finite() || !p_size.is_finite() || p_size.x < 0.2 || p_size.y < 0.2);
	static ObjectID shader_id;
	Ref<Shader> shader = ObjectDB::get_instance<Shader>(shader_id);
	if (shader.is_null()) {
		shader.instantiate();
		shader->set_name("Crimson Water Weather Effect");
		shader->set_code(VAPOR_SHADER);
		shader_id = shader->get_instance_id();
	}
	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_shader(shader);
	material->set_shader_parameter(SNAME("area"), p_size);
	material->set_shader_parameter(SNAME("skirt"), p_is_skirt);
	material->set_shader_parameter(SNAME("seed"), float(p_seed % 997) / 113.0f);
	material->set_shader_parameter(SNAME("vapor_field"), get_vapor_noise());
	material->set_render_priority(p_is_skirt ? 9 : 11);

	MeshInstance3D *vapor = memnew(MeshInstance3D);
	vapor->set_name(p_is_skirt ? SNAME("SkirtVapor") : SNAME("ChurnVapor"));
	vapor->set_mesh(create_vapor_mesh(p_size, p_is_skirt, p_seed));
	vapor->set_material_override(material);
	vapor->set_transform(p_frame);
	const real_t margin = p_size.x * 0.44;
	vapor->set_custom_aabb(AABB(Vector3(-p_size.x * 0.5 - margin, -margin, -margin),
			Vector3(p_size.x + 2.0 * margin, 2.8 + 2.0 * margin, p_size.y + 2.0 * margin)));
	vapor->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	vapor->set_gi_mode(GeometryInstance3D::GI_MODE_DISABLED);
	vapor->set_visibility_range_end(88.0);
	vapor->set_visibility_range_end_margin(14.0);
	vapor->set_visibility_range_fade_mode(GeometryInstance3D::VISIBILITY_RANGE_FADE_SELF);
	p_parent->add_child(vapor, false, Node::INTERNAL_MODE_BACK);
}

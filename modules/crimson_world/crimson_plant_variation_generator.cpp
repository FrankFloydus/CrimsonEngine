#include "crimson_plant_variation_generator.h"

#include "core/io/image.h"
#include "core/math/random_pcg.h"
#include "core/os/mutex.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "scene/resources/weather_material_3d.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"

#include <algorithm>
#include <iterator>

namespace {

struct FoliageIsland {
	int triangle_count = 0;
	AABB bounds;
	Vector3 anchor;
	real_t local_scale = 1.0;
	int height_band = 0;
	bool shared_anchor = false;
	bool keep = false;
};

struct IslandPriority {
	int index;
	double weight;
};

struct HigherPriority {
	bool operator()(const IslandPriority &p_left, const IslandPriority &p_right) const {
		return p_left.weight == p_right.weight ? p_left.index < p_right.index : p_left.weight > p_right.weight;
	}
};

static bool is_wood(const String &p_label) {
	return p_label.contains("bark") || p_label.contains("stem") || p_label.contains("trunk") ||
			p_label == "wood" || p_label == "branches" || p_label == "roots";
}

static bool is_foliage(const String &p_surface_name, const Ref<Material> &p_material) {
	const String surface = p_surface_name.to_lower();
	const String material = p_material.is_valid() ? p_material->get_name().to_lower() : String();
	if (is_wood(surface) || is_wood(material)) {
		return false;
	}
	if (surface.contains("foliage") || surface.contains("seed heads") || surface.contains("petals") ||
			surface.contains("needles") || material.contains("foliage") || material.contains("seed heads") ||
			material.contains("petals") || material.contains("needles")) {
		return true;
	}
	const Ref<BaseMaterial3D> standard = p_material;
	if (standard.is_valid()) {
		return standard->get_transparency() == BaseMaterial3D::TRANSPARENCY_ALPHA_SCISSOR ||
				standard->get_transparency() == BaseMaterial3D::TRANSPARENCY_ALPHA_HASH;
	}
	const Ref<ShaderMaterial> custom = p_material;
	if (custom.is_valid()) {
		const Ref<Shader> shader = custom->get_shader();
		if (shader.is_valid() && shader->get_path().get_file() == "foliage_cutout.gdshader") {
			return true;
		}
		const Variant cutoff = custom->get_shader_parameter(SNAME("alpha_cutoff"));
		return (cutoff.get_type() == Variant::FLOAT || cutoff.get_type() == Variant::INT) && double(cutoff) > 0.0;
	}
	return false;
}

static uint64_t stable_hash(uint64_t p_value) {
	p_value = (p_value ^ (p_value >> 30)) * 0xbf58476d1ce4e5b9ULL;
	p_value = (p_value ^ (p_value >> 27)) * 0x94d049bb133111ebULL;
	return p_value ^ (p_value >> 31);
}

static double unit_sample(uint64_t p_key) {
	return double(stable_hash(p_key) >> 40) / 16777216.0;
}

static int find_parent(LocalVector<int> &r_parents, int p_triangle) {
	while (p_triangle != r_parents[p_triangle]) {
		r_parents[p_triangle] = r_parents[r_parents[p_triangle]];
		p_triangle = r_parents[p_triangle];
	}
	return p_triangle;
}

static int source_vertex(const PackedInt32Array &p_indices, int p_corner) {
	return p_indices.is_empty() ? p_corner : p_indices[p_corner];
}

static void build_islands(const PackedVector3Array &p_positions, const PackedInt32Array &p_indices,
		LocalVector<int> &r_triangle_islands, LocalVector<FoliageIsland> &r_islands) {
	const int triangle_count = (p_indices.is_empty() ? p_positions.size() : p_indices.size()) / 3;
	HashMap<Vector3, int> vertex_lookup;
	LocalVector<int> welded;
	welded.resize(p_positions.size());
	for (int v = 0; v < p_positions.size(); ++v) {
		const Vector3 position = p_positions[v];
		const int *existing = vertex_lookup.getptr(position);
		welded[v] = existing ? *existing : v;
		if (!existing) {
			vertex_lookup.insert(position, v);
		}
	}

	// Edges reconnect UV seams without welding the output vertices. A blade
	// that touches its neighbor at a single tip remains a separate island.
	LocalVector<int> parents;
	parents.resize(triangle_count);
	HashMap<Vector2i, int> edge_owners;
	for (int triangle = 0; triangle < triangle_count; ++triangle) {
		parents[triangle] = triangle;
		for (int edge = 0; edge < 3; ++edge) {
			const int a = welded[source_vertex(p_indices, triangle * 3 + edge)];
			const int b = welded[source_vertex(p_indices, triangle * 3 + (edge + 1) % 3)];
			if (a == b) {
				continue;
			}
			const Vector2i key(MIN(a, b), MAX(a, b));
			const int *other = edge_owners.getptr(key);
			if (other) {
				const int first = find_parent(parents, triangle);
				const int second = find_parent(parents, *other);
				parents[MAX(first, second)] = MIN(first, second);
			} else {
				edge_owners.insert(key, triangle);
			}
		}
	}

	LocalVector<int> grouped_roots;
	grouped_roots.resize(triangle_count);
	for (int i = 0; i < triangle_count; ++i) {
		grouped_roots[i] = -1;
	}
	r_triangle_islands.resize(triangle_count);
	for (int triangle = 0; triangle < triangle_count; ++triangle) {
		const int dsu_root = find_parent(parents, triangle);
		if (grouped_roots[dsu_root] < 0) {
			FoliageIsland group;
			group.anchor = p_positions[source_vertex(p_indices, triangle * 3)];
			group.bounds = AABB(group.anchor, Vector3());
			grouped_roots[dsu_root] = r_islands.size();
			r_islands.push_back(group);
		}
		const int group_index = grouped_roots[dsu_root];
		r_triangle_islands[triangle] = group_index;
		FoliageIsland &island = r_islands[group_index];
		++island.triangle_count;
		for (int corner = 0; corner < 3; ++corner) {
			const Vector3 v = p_positions[source_vertex(p_indices, triangle * 3 + corner)];
			island.bounds.expand_to(v);
			// Anchor the variation toward the stem rather than shifting a card away from it.
			const real_t distance = v.x * v.x + v.z * v.z;
			const real_t anchor_distance = island.anchor.x * island.anchor.x + island.anchor.z * island.anchor.z;
			if (distance < anchor_distance || (distance == anchor_distance && v.y < island.anchor.y)) {
				island.anchor = v;
			}
		}
	}

	// Groups sharing a point can thin independently, but keep their shapes
	// fixed at mutual attachment points to avoid a geometric split.
	LocalVector<int> position_owner;
	position_owner.resize(p_positions.size());
	for (int i = 0; i < p_positions.size(); ++i) {
		position_owner[i] = -1;
	}
	for (int triangle = 0; triangle < triangle_count; ++triangle) {
		const int group_index = r_triangle_islands[triangle];
		for (int corner = 0; corner < 3; ++corner) {
			const int vertex = welded[source_vertex(p_indices, triangle * 3 + corner)];
			int &owner = position_owner[vertex];
			if (owner >= 0 && owner != group_index) {
				r_islands[owner].shared_anchor = true;
				r_islands[group_index].shared_anchor = true;
			}
			owner = group_index;
		}
	}
}

static int select_islands(LocalVector<FoliageIsland> &r_islands, const AABB &p_bounds,
		int p_triangles, float p_card_fraction, uint64_t p_seed) {
	// Keep representatives from across the canopy before spending the remainder
	// of the budget on the highest-ranked silhouette contributors.
	constexpr int HEIGHT_BANDS = 5;
	LocalVector<IslandPriority> ranking;
	const real_t max_radius = Vector2(p_bounds.size.x, p_bounds.size.z).length() * 0.5;
	int smallest = p_triangles;
	for (uint32_t i = 0; i < r_islands.size(); ++i) {
		FoliageIsland &island = r_islands[i];
		const uint64_t key = p_seed + (uint64_t(i) + 1) * 0x9e3779b97f4a7c15ULL;
		const Vector3 center = island.bounds.get_center();
		const real_t radius = Vector2(center.x, center.z).length();
		const real_t relative_radius = max_radius > 0.0 ? MIN(radius / max_radius, real_t(1.0)) : real_t(0.0);
		const real_t relative_height = p_bounds.size.y > 0.0 ? (center.y - p_bounds.position.y) / p_bounds.size.y : real_t(0.0);
		island.height_band = CLAMP(int(relative_height * HEIGHT_BANDS), 0, HEIGHT_BANDS - 1);
		if (!island.shared_anchor && r_islands.size() > 1) {
			island.local_scale = 0.92 + 0.16 * unit_sample(key ^ 0x632be59bd9b4e019ULL);
		}
		ranking.push_back({ int(i), 0.74 * unit_sample(key) + 0.26 * relative_radius });
		smallest = MIN(smallest, island.triangle_count);
	}
	ranking.sort_custom<HigherPriority>();

	const int budget = MAX(smallest, int(Math::floor(double(p_triangles) * p_card_fraction)));
	int remaining = budget;
	bool represented[HEIGHT_BANDS] = {};
	for (const IslandPriority &entry : ranking) {
		FoliageIsland &island = r_islands[entry.index];
		if (!represented[island.height_band] && island.triangle_count <= remaining) {
			island.keep = true;
			represented[island.height_band] = true;
			remaining -= island.triangle_count;
		}
	}
	for (const IslandPriority &entry : ranking) {
		FoliageIsland &island = r_islands[entry.index];
		if (!island.keep && island.triangle_count <= remaining) {
			island.keep = true;
			remaining -= island.triangle_count;
		}
	}
	return budget - remaining;
}

template <class PackedArray>
static Variant remap_attribute(const Variant &p_channel, int p_vertex_count, const LocalVector<int> &p_sources) {
	const PackedArray source = p_channel;
	const int stride = source.size() / p_vertex_count;
	ERR_FAIL_COND_V_MSG(stride == 0 || source.size() % p_vertex_count != 0, Variant(), "Invalid plant vertex attribute length.");
	PackedArray out;
	out.resize(p_sources.size() * stride);
	const auto *read = source.ptr();
	auto *write = out.ptrw();
	for (uint32_t i = 0; i < p_sources.size(); ++i) {
		for (int channel = 0; channel < stride; ++channel) {
			write[i * stride + channel] = read[p_sources[i] * stride + channel];
		}
	}
	return out;
}

static bool remap_vertex_attributes(Array &r_arrays, int p_vertex_count, const LocalVector<int> &p_sources) {
	for (int slot = 0; slot < Mesh::ARRAY_INDEX; ++slot) {
		const Variant attribute = r_arrays[slot];
		if (attribute.get_type() == Variant::NIL) {
			continue;
		}
		Variant remapped;
		switch (attribute.get_type()) {
			case Variant::PACKED_VECTOR3_ARRAY:
				remapped = remap_attribute<PackedVector3Array>(attribute, p_vertex_count, p_sources);
				break;
			case Variant::PACKED_VECTOR2_ARRAY:
				remapped = remap_attribute<PackedVector2Array>(attribute, p_vertex_count, p_sources);
				break;
			case Variant::PACKED_COLOR_ARRAY:
				remapped = remap_attribute<PackedColorArray>(attribute, p_vertex_count, p_sources);
				break;
			case Variant::PACKED_BYTE_ARRAY:
				remapped = remap_attribute<PackedByteArray>(attribute, p_vertex_count, p_sources);
				break;
			case Variant::PACKED_FLOAT32_ARRAY:
				remapped = remap_attribute<PackedFloat32Array>(attribute, p_vertex_count, p_sources);
				break;
			case Variant::PACKED_INT32_ARRAY:
				remapped = remap_attribute<PackedInt32Array>(attribute, p_vertex_count, p_sources);
				break;
			default:
				ERR_FAIL_V_MSG(false, "Unsupported vertex attribute in a plant mesh.");
		}
		if (remapped.get_type() == Variant::NIL) {
			return false;
		}
		r_arrays[slot] = remapped;
	}
	return true;
}

static void transform_surface(Array &r_arrays, const Vector3 &p_scale) {
	PackedVector3Array positions = r_arrays[Mesh::ARRAY_VERTEX];
	Vector3 *vertex_write = positions.ptrw();
	for (int i = 0; i < positions.size(); ++i) {
		vertex_write[i] *= p_scale;
	}
	r_arrays[Mesh::ARRAY_VERTEX] = positions;
	if (p_scale.x == p_scale.y && p_scale.y == p_scale.z) {
		return;
	}
	PackedVector3Array normals = r_arrays[Mesh::ARRAY_NORMAL];
	Vector3 *normal_write = normals.ptrw();
	for (int i = 0; i < normals.size(); ++i) {
		normal_write[i] = (normal_write[i] / p_scale).normalized();
	}
	if (!normals.is_empty()) {
		r_arrays[Mesh::ARRAY_NORMAL] = normals;
	}

	PackedFloat32Array tangents = r_arrays[Mesh::ARRAY_TANGENT];
	float *tangent_write = tangents.ptrw();
	for (int i = 0; i + 3 < tangents.size(); i += 4) {
		const Vector3 tangent = (Vector3(tangent_write[i], tangent_write[i + 1], tangent_write[i + 2]) * p_scale).normalized();
		tangent_write[i] = tangent.x;
		tangent_write[i + 1] = tangent.y;
		tangent_write[i + 2] = tangent.z;
	}
	if (!tangents.is_empty()) {
		r_arrays[Mesh::ARRAY_TANGENT] = tangents;
	}
}

static void deform_cactus_surface(Array &r_arrays, const CrimsonPlantVariationGenerator::CactusDeformation &p_shape,
		const Transform3D &p_mesh_to_plant, const Vector3 &p_scale) {
	const Transform3D plant_to_mesh = p_mesh_to_plant.affine_inverse();
	const Basis scaled_plant_to_mesh = plant_to_mesh.basis * Basis::from_scale(p_scale);
	PackedVector3Array positions = r_arrays[Mesh::ARRAY_VERTEX];
	PackedVector3Array normals = r_arrays[Mesh::ARRAY_NORMAL];
	PackedFloat32Array tangents = r_arrays[Mesh::ARRAY_TANGENT];
	Vector3 *vertices = positions.ptrw();
	Vector3 *normal_data = normals.ptrw();
	float *tangent_data = tangents.ptrw();
	for (int i = 0; i < positions.size(); ++i) {
		// Deform in a single plant-space coordinate field so visible surfaces,
		// flowers, and the roots of separate spine meshes remain attached.
		const Vector3 point = p_mesh_to_plant.xform(vertices[i]);
		const real_t height = CLAMP(point.y * p_shape.inverse_height, real_t(0), real_t(1));
		const real_t crown = height * height * (3.0f - 2.0f * height);
		const real_t crown_slope = 6.0f * height * (1.0f - height) * p_shape.inverse_height;
		const Vector2 horizontal(point.x, point.z);
		const Vector2 width = p_shape.base_width + p_shape.crown_width_change * crown;
		const Vector2 shifted = horizontal * width + p_shape.crown_lean * crown;
		const real_t rise = p_shape.height_change + p_shape.crown_height_gradient.dot(horizontal);
		const Vector3 shaped(shifted.x, point.y * (1.0f + rise * crown), shifted.y);
		vertices[i] = plant_to_mesh.xform(shaped * p_scale);

		// The derivative of the same field transforms vertex normals and
		// tangent-space textures without rotating or scaling them independently.
		const Vector2 bend_slope = (horizontal * p_shape.crown_width_change + p_shape.crown_lean) * crown_slope;
		const real_t height_crown = point.y * crown;
		const Basis tangent_frame = scaled_plant_to_mesh * Basis(
				Vector3(width.x, height_crown * p_shape.crown_height_gradient.x, 0.0f),
				Vector3(bend_slope.x, 1.0f + rise * (crown + point.y * crown_slope), bend_slope.y),
				Vector3(0.0f, height_crown * p_shape.crown_height_gradient.y, width.y)) * p_mesh_to_plant.basis;
		if (!normals.is_empty()) {
			normal_data[i] = tangent_frame.inverse().transposed().xform(normal_data[i]).normalized();
		}
		if (!tangents.is_empty()) {
			float *tangent = tangent_data + i * 4;
			const Vector3 deformed = tangent_frame.xform(Vector3(tangent[0], tangent[1], tangent[2])).normalized();
			tangent[0] = deformed.x;
			tangent[1] = deformed.y;
			tangent[2] = deformed.z;
		}
	}
	r_arrays[Mesh::ARRAY_VERTEX] = positions;
	if (!normals.is_empty()) {
		r_arrays[Mesh::ARRAY_NORMAL] = normals;
	}
	if (!tangents.is_empty()) {
		r_arrays[Mesh::ARRAY_TANGENT] = tangents;
	}
}

static BitField<Mesh::ArrayFormat> storage_flags(BitField<Mesh::ArrayFormat> p_source_format) {
	uint64_t flags = Mesh::ARRAY_FLAG_USE_8_BONE_WEIGHTS | Mesh::ARRAY_FLAG_USE_2D_VERTICES;
	for (int i = 0; i < 4; ++i) {
		flags |= uint64_t(Mesh::ARRAY_FORMAT_CUSTOM_MASK) << (Mesh::ARRAY_FORMAT_CUSTOM_BASE + i * Mesh::ARRAY_FORMAT_CUSTOM_BITS);
	}
	return uint64_t(p_source_format) & flags;
}

} // namespace

CrimsonPlantVariationGenerator::CactusDeformation CrimsonPlantVariationGenerator::make_cactus_deformation(
		uint64_t p_seed, const AABB &p_bounds, bool p_columnar) {
	const Vector3 end = p_bounds.get_end();
	const real_t height = MAX(end.y, real_t(0.01));
	const Vector2 radius(MAX(MAX(Math::abs(p_bounds.position.x), Math::abs(end.x)), real_t(0.01)),
			MAX(MAX(Math::abs(p_bounds.position.z), Math::abs(end.z)), real_t(0.01)));
	const auto sample = [p_seed](uint64_t p_channel) {
		return real_t(unit_sample(p_seed + p_channel * 0x9e3779b97f4a7c15ULL) * 2.0 - 1.0);
	};
	const real_t width_range = p_columnar ? 0.27 : 0.32;
	const real_t lean_range = height * (p_columnar ? 0.19 : 0.07);
	const real_t shape_asymmetry = p_columnar ? 0.085 : 0.065;
	return {
		Vector2(1.0 + sample(1) * width_range, 1.0 + sample(2) * width_range),
		Vector2(sample(3), sample(4)) * (p_columnar ? 0.24 : 0.19),
		Vector2(sample(5), sample(6)) * lean_range,
		Vector2(sample(7), sample(8)) * shape_asymmetry / radius,
		sample(9) * (p_columnar ? 0.14f : 0.20f),
		1.0f / height,
	};
}

Ref<ArrayMesh> CrimsonPlantVariationGenerator::generate(const Ref<Mesh> &p_source, uint64_t p_seed, float p_card_fraction,
		float p_height_scale, float p_spread, int &r_source_foliage_triangles, int &r_output_foliage_triangles,
		const Vector<Ref<Material>> &p_material_overrides, bool p_vary_canopy, const CactusDeformation *p_cactus,
		const Transform3D &p_mesh_to_plant) {
	r_source_foliage_triangles = 0;
	r_output_foliage_triangles = 0;
	ERR_FAIL_COND_V_MSG(p_source.is_null() || p_source->get_surface_count() == 0, Ref<ArrayMesh>(), "Plant variation requires a mesh with geometry.");
	ERR_FAIL_COND_V_MSG(p_source->get_blend_shape_count() != 0, Ref<ArrayMesh>(), "Plant variation requires a static mesh without blend shapes.");
	ERR_FAIL_COND_V_MSG(!Math::is_finite(p_card_fraction) || !Math::is_finite(p_height_scale) || !Math::is_finite(p_spread) ||
					p_height_scale <= 0.0 || p_spread <= 0.0,
			Ref<ArrayMesh>(), "Plant height and spread must be finite positive scales.");
	ERR_FAIL_COND_V_MSG(p_cactus && (!p_mesh_to_plant.is_finite() || Math::is_zero_approx(p_mesh_to_plant.basis.determinant())),
			Ref<ArrayMesh>(), "A cactus mesh requires a finite, invertible transform.");
	const Vector3 scale(p_spread, p_height_scale, p_spread);
	const float fraction = CLAMP(p_card_fraction, 0.0f, 1.0f);
	const Ref<ArrayMesh> source_arrays = p_source;
	Ref<ArrayMesh> output;
	output.instantiate();
	int input_triangles = 0;
	int output_triangles = 0;
	for (int surface = 0; surface < p_source->get_surface_count(); ++surface) {
		Array arrays = p_source->surface_get_arrays(surface);
		ERR_FAIL_COND_V_MSG(arrays.size() != Mesh::ARRAY_MAX, Ref<ArrayMesh>(), "Plant mesh surface has invalid arrays.");
		const Mesh::PrimitiveType primitive = p_source->surface_get_primitive_type(surface);
		Ref<Material> effective_material = p_source->surface_get_material(surface);
		if (surface < p_material_overrides.size() && p_material_overrides[surface].is_valid()) {
			effective_material = p_material_overrides[surface];
		}
		const String surface_name = source_arrays.is_valid() ? source_arrays->surface_get_name(surface) : String();
		const bool three_d = arrays[Mesh::ARRAY_VERTEX].get_type() == Variant::PACKED_VECTOR3_ARRAY;
		Dictionary lods = p_source->surface_get_lods(surface);
		if (p_vary_canopy && primitive == Mesh::PRIMITIVE_TRIANGLES && three_d && is_foliage(surface_name, effective_material)) {
			PackedVector3Array positions = arrays[Mesh::ARRAY_VERTEX];
			const PackedInt32Array indices = arrays[Mesh::ARRAY_INDEX];
			const int count = (indices.is_empty() ? positions.size() : indices.size()) / 3;
			ERR_FAIL_COND_V_MSG(count == 0, Ref<ArrayMesh>(), "Plant foliage has no triangles.");
			for (int index : indices) {
				ERR_FAIL_INDEX_V(index, positions.size(), Ref<ArrayMesh>());
			}
			AABB bounds(positions[0], Vector3());
			for (const Vector3 &position : positions) {
				ERR_FAIL_COND_V_MSG(!position.is_finite(), Ref<ArrayMesh>(), "Plant vertices must be finite.");
				bounds.expand_to(position);
			}
			LocalVector<int> triangle_islands;
			LocalVector<FoliageIsland> islands;
			build_islands(positions, indices, triangle_islands, islands);
			const int kept = select_islands(islands, bounds, count, fraction,
					stable_hash(p_seed ^ (uint64_t(surface) * 0x6a09e667f3bcc909ULL)));
			input_triangles += count;
			output_triangles += kept;

			LocalVector<int> vertex_owner;
			vertex_owner.resize(positions.size());
			for (int i = 0; i < positions.size(); ++i) {
				vertex_owner[i] = -1;
			}
			LocalVector<int> sources;
			PackedInt32Array retained_indices;
			if (kept < count) {
				retained_indices.resize(kept * 3);
			}
			for (int triangle = 0, write = 0; triangle < count; ++triangle) {
				const int island_id = triangle_islands[triangle];
				const FoliageIsland &island = islands[island_id];
				if (!island.keep) {
					continue;
				}
				for (int corner = 0; corner < 3; ++corner) {
					const int src = source_vertex(indices, triangle * 3 + corner);
					if (vertex_owner[src] < 0) {
						vertex_owner[src] = sources.size();
						sources.push_back(src);
						positions.set(src, island.anchor + (positions[src] - island.anchor) * island.local_scale);
					}
					if (kept < count) {
						retained_indices.set(write++, vertex_owner[src]);
					}
				}
			}
			arrays[Mesh::ARRAY_VERTEX] = positions;
			if (kept < count) {
				ERR_FAIL_COND_V(!remap_vertex_attributes(arrays, positions.size(), sources), Ref<ArrayMesh>());
				arrays[Mesh::ARRAY_INDEX] = retained_indices;
				// The original lower LODs refer to vertices that may have been removed.
				lods = Dictionary();
			}
		}
		if (three_d && p_cactus) {
			deform_cactus_surface(arrays, *p_cactus, p_mesh_to_plant, scale);
		} else if (three_d && scale != Vector3(1, 1, 1)) {
			transform_surface(arrays, scale);
		}

		output->add_surface_from_arrays(primitive, arrays, TypedArray<Array>(), lods, storage_flags(p_source->surface_get_format(surface)));
		ERR_FAIL_COND_V(output->get_surface_count() != surface + 1, Ref<ArrayMesh>());
		output->surface_set_name(surface, surface_name);
		output->surface_set_material(surface, effective_material);
	}
	r_source_foliage_triangles = input_triangles;
	r_output_foliage_triangles = output_triangles;
	return output;
}

namespace {

constexpr int MAX_VINE_SEGMENTS = 32;
constexpr int MAX_VINE_SIDES = 10;

real_t vine_option(const Dictionary &p_options, const char *p_key, real_t p_default, real_t p_minimum, real_t p_maximum) {
	const real_t value = p_options.get(p_key, p_default);
	return Math::is_finite(value) ? CLAMP(value, p_minimum, p_maximum) : p_default;
}

struct VineVertex {
	Vector3 position;
	Vector3 normal;
	Vector3 tangent;
	Vector2 uv;
	Color color;
	float tangent_sign = 1.0f;
};

struct VineSurface {
	LocalVector<VineVertex> vertices;
	LocalVector<int32_t> indices;

	void add_triangle(int p_a, int p_b, int p_c) {
		indices.push_back(p_a);
		indices.push_back(p_b);
		indices.push_back(p_c);
	}

	void append_to(const Ref<ArrayMesh> &p_mesh, const String &p_name, const Ref<Material> &p_material) const {
		const int count = vertices.size();
		PackedVector3Array positions;
		PackedVector3Array normals;
		PackedFloat32Array tangents;
		PackedVector2Array uvs;
		PackedColorArray colors;
		PackedInt32Array packed_indices;
		positions.resize(count);
		normals.resize(count);
		tangents.resize(count * 4);
		uvs.resize(count);
		colors.resize(count);
		packed_indices.resize(indices.size());

		Vector3 *position = positions.ptrw();
		Vector3 *normal = normals.ptrw();
		float *tangent = tangents.ptrw();
		Vector2 *uv = uvs.ptrw();
		Color *color = colors.ptrw();
		for (int i = 0; i < count; ++i) {
			const VineVertex &vertex = vertices[i];
			position[i] = vertex.position;
			normal[i] = vertex.normal;
			tangent[i * 4] = vertex.tangent.x;
			tangent[i * 4 + 1] = vertex.tangent.y;
			tangent[i * 4 + 2] = vertex.tangent.z;
			tangent[i * 4 + 3] = vertex.tangent_sign;
			uv[i] = vertex.uv;
			color[i] = vertex.color;
		}
		std::copy_n(indices.ptr(), indices.size(), packed_indices.ptrw());

		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = positions;
		arrays[Mesh::ARRAY_NORMAL] = normals;
		arrays[Mesh::ARRAY_TANGENT] = tangents;
		arrays[Mesh::ARRAY_TEX_UV] = uvs;
		arrays[Mesh::ARRAY_COLOR] = colors;
		arrays[Mesh::ARRAY_INDEX] = packed_indices;
		const int index = p_mesh->get_surface_count();
		p_mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
		p_mesh->surface_set_name(index, p_name);
		p_mesh->surface_set_material(index, p_material);
	}
};

struct VineCurve {
	Vector3 start;
	Vector3 fall;
	Vector3 lean;
	Vector3 curl_x;
	Vector3 curl_z;
	real_t phase;
	real_t turns;
	real_t length;

	Vector3 sample(real_t p_t) const {
		const real_t angle = (phase + p_t * turns) * Math::TAU;
		const real_t initial_angle = phase * Math::TAU;
		const real_t lift = p_t * (0.45 + p_t * 0.55);
		const real_t wobble = (Math::sin(angle * 2.0) - Math::sin(initial_angle * 2.0)) * 0.17 +
				(Math::sin(angle * 5.0) - Math::sin(initial_angle * 5.0)) * 0.065;
		return start + fall * p_t + lean * lift +
				(curl_x * (Math::sin(angle) - Math::sin(initial_angle) + wobble) +
						curl_z * (Math::cos(angle * 0.71) - Math::cos(initial_angle * 0.71))) *
						(0.4 + 0.6 * p_t);
	}
};

struct TubeProfile {
	int sides;
	Vector2 unit_circle[MAX_VINE_SIDES + 1];

	explicit TubeProfile(int p_sides) :
			sides(p_sides) {
		for (int side = 0; side < sides; ++side) {
			const real_t angle = real_t(side) / sides * Math::TAU;
			unit_circle[side] = Vector2(Math::cos(angle), Math::sin(angle));
		}
		unit_circle[sides] = unit_circle[0];
	}
};

real_t vine_radius_at(real_t p_start, real_t p_taper, real_t p_t) {
	return p_start * (1.0 - p_taper * (0.64 * p_t + 0.36 * p_t * p_t));
}

Color vine_bark_tint(const Color &p_bark, real_t p_t, real_t p_phase) {
	const real_t patch = MAX(real_t(0), Math::sin((p_phase + 1.8 * p_t) * Math::TAU));
	return p_bark.lerp(Color(0.64, 0.68, 0.48), patch * (0.09 + 0.27 * (1.0 - p_t)));
}

void cap_vine_tube(VineSurface &r_surface, const TubeProfile &p_profile, int p_ring, const Vector3 &p_center,
		const Vector3 &p_axis, const Vector3 &p_across, bool p_tip) {
	const Color color = r_surface.vertices[p_ring].color;
	const Vector3 normal = p_tip ? p_axis : -p_axis;
	const float sign = p_tip ? 1.0f : -1.0f;
	const int hub = r_surface.vertices.size();
	r_surface.vertices.push_back({ p_center, normal, p_across, Vector2(0.5, 0.5), color, sign });
	for (int side = 0; side < p_profile.sides; ++side) {
		// Separate cap vertices keep the tube's silhouette smooth along the stem.
		const Vector3 position = r_surface.vertices[p_ring + side].position;
		const Vector2 uv = p_profile.unit_circle[side] * 0.5 + Vector2(0.5, 0.5);
		r_surface.vertices.push_back({ position, normal, p_across, uv, color, sign });
		const int a = hub + 1 + side;
		const int b = hub + 1 + (side + 1) % p_profile.sides;
		r_surface.add_triangle(hub, p_tip ? b : a, p_tip ? a : b);
	}
}

real_t add_vine_tube(VineSurface &r_surface, const VineCurve &p_curve, const TubeProfile &p_profile, int p_segments,
		real_t p_start_radius, real_t p_taper, const Color &p_bark, real_t p_phase, bool p_on_anchor_plane) {
	Vector3 centers[MAX_VINE_SEGMENTS + 1];
	Vector3 axes[MAX_VINE_SEGMENTS + 1];
	real_t radii[MAX_VINE_SEGMENTS + 1];
	for (int ring = 0; ring <= p_segments; ++ring) {
		const real_t t = real_t(ring) / p_segments;
		centers[ring] = p_curve.sample(t);
		const real_t swelling = 1.0 + 0.11 * Math::sin((p_phase + t * 2.3) * Math::TAU) +
				0.055 * Math::cos((p_phase + t * 5.8) * Math::TAU);
		radii[ring] = vine_radius_at(p_start_radius, p_taper, t) * swelling;
	}
	for (int ring = 0; ring <= p_segments; ++ring) {
		axes[ring] = (centers[MIN(p_segments, ring + 1)] - centers[MAX(0, ring - 1)]).normalized();
	}
	if (p_on_anchor_plane) {
		axes[0] = Vector3::DOWN;
	}
	// A thick stem cannot sweep around a bend tighter than its own radius.
	// Fit the entire taper to the tightest turn to keep the inner wall from folding.
	real_t radius_scale = 1.0;
	for (int ring = 0; ring < p_segments; ++ring) {
		const real_t radius = MAX(radii[ring], radii[ring + 1]);
		const real_t inward_travel_squared = axes[ring].distance_squared_to(axes[ring + 1]) * radius * radius * 1.12;
		const real_t available_travel_squared = centers[ring].distance_squared_to(centers[ring + 1]) * 0.25;
		if (inward_travel_squared > available_travel_squared) {
			radius_scale = MIN(radius_scale, Math::sqrt(available_travel_squared / inward_travel_squared));
		}
	}

	const int stride = p_profile.sides + 1;
	const int start = r_surface.vertices.size();
	real_t arc = 0.0;
	Vector3 across = Vector3::RIGHT;
	Vector3 first_across;
	for (int ring = 0; ring <= p_segments; ++ring) {
		const int previous = MAX(0, ring - 1);
		const int next = MIN(p_segments, ring + 1);
		const Vector3 span = centers[next] - centers[previous];
		const Vector3 axis = axes[ring];
		// Carry the last cross-section orientation forward to avoid visible twists.
		if (Math::abs(across.dot(axis)) > 0.98) {
			across = axis.get_any_perpendicular();
		}
		across = (across - axis * across.dot(axis)).normalized();
		const Vector3 around = axis.cross(across);
		if (ring == 0) {
			first_across = across;
		}
		arc += centers[ring].distance_to(centers[previous]);
		const real_t slope = (radii[next] - radii[previous]) * radius_scale / span.length();
		const real_t radius = radii[ring] * radius_scale;
		const real_t t = real_t(ring) / p_segments;
		const Color tint = vine_bark_tint(p_bark, t, p_phase);
		for (int side = 0; side <= p_profile.sides; ++side) {
			const Vector2 direction = p_profile.unit_circle[side];
			const Vector3 radial = across * direction.x + around * direction.y;
			const Vector3 tangent = around * direction.x - across * direction.y;
			const Vector3 normal = (radial - axis * slope).normalized();
			const real_t profile = 1.0 + (direction.x * direction.x - direction.y * direction.y) * 0.11 + direction.y * 0.055;
			const Vector2 uv(real_t(side) / p_profile.sides, p_phase + arc * 5.5);
			r_surface.vertices.push_back({ centers[ring] + radial * (radius * profile), normal, tangent, uv, tint });
		}
	}

	for (int row = 0; row < p_segments; ++row) {
		for (int side = 0; side < p_profile.sides; ++side) {
			const int a = start + row * stride + side;
			const int b = a + 1;
			const int c = a + stride;
			r_surface.add_triangle(a, c, b);
			r_surface.add_triangle(b, c, c + 1);
		}
	}
	cap_vine_tube(r_surface, p_profile, start, centers[0], axes[0], first_across, false);
	cap_vine_tube(r_surface, p_profile, start + p_segments * stride, centers[p_segments], axes[p_segments], across, true);
	return radii[0] * radius_scale;
}

void add_vine_ribbon(VineSurface &r_surface, const VineCurve &p_curve, int p_segments, real_t p_radius,
		real_t p_taper, const Color &p_bark, real_t p_phase, bool p_anchor_plane) {
	const int first = r_surface.vertices.size();
	const real_t angle = (p_phase - 0.5) * 1.62;
	const Vector3 spread(Math::cos(angle), 0, Math::sin(angle));
	Vector3 previous = p_curve.start;
	real_t arc = 0.0;
	// A folded three-vertex cross-section shades as a bent sheet. Both faces belong to the same bark surface.
	for (int ring = 0; ring <= p_segments; ++ring) {
		const real_t t = real_t(ring) / p_segments;
		const Vector3 center = p_curve.sample(t);
		const Vector3 axis = (ring == 0 && p_anchor_plane) ? Vector3::DOWN :
				(p_curve.sample(real_t(MIN(ring + 1, p_segments)) / p_segments) -
						p_curve.sample(real_t(MAX(ring - 1, 0)) / p_segments))
						.normalized();
		Vector3 across = (spread - axis * axis.dot(spread)).normalized();
		if (across.is_zero_approx()) {
			across = axis.get_any_perpendicular();
		}
		const Vector3 normal = axis.cross(across);
		arc += previous.distance_to(center);
		previous = center;
		const real_t pulse = 1.0 + 0.13 * Math::sin((p_phase + 3.0 * t) * Math::TAU);
		const real_t radius = vine_radius_at(MIN(p_radius, p_curve.length * 0.085), p_taper, t) * pulse;
		const Color tint = vine_bark_tint(p_bark, t, p_phase);
		for (int face = 0; face < 2; ++face) {
			const real_t sign = face == 0 ? 1.0 : -1.0;
			for (int edge = -1; edge <= 1; ++edge) {
				const Vector3 position = center + (across * edge + normal * (edge == 0 ? 0.32 : 0.0)) * radius;
				const Vector3 lit_normal = (normal + across * (edge * 0.42)).normalized() * sign;
				const Vector3 tangent = (across - lit_normal * across.dot(lit_normal)).normalized();
				const Vector2 uv(0.5 + edge * 0.34, arc * 5.5 + p_phase);
				r_surface.vertices.push_back({ position, lit_normal, tangent, uv, tint, float(sign) });
			}
		}
	}
	for (int ring = 0; ring < p_segments; ++ring) {
		for (int side = 0; side < 2; ++side) {
			const int a = first + ring * 6 + side;
			const int b = a + 1;
			const int c = a + 6;
			const int d = c + 1;
			r_surface.add_triangle(a, b, c);
			r_surface.add_triangle(b, d, c);
			r_surface.add_triangle(a + 3, c + 3, b + 3);
			r_surface.add_triangle(b + 3, c + 3, d + 3);
		}
	}
}

Vector3 vine_direction(RandomPCG &r_random) {
	const real_t angle = r_random.randf() * Math::TAU;
	return Vector3(Math::cos(angle), 0, Math::sin(angle));
}

VineCurve make_vine_rootlet(const VineCurve &p_parent, real_t p_joint, real_t p_length, real_t p_curl, RandomPCG &r_random) {
	const Vector3 side = vine_direction(r_random);
	const Vector3 forward(-side.z, 0, side.x);
	// First spread away from the parent, then trail down under its own weight.
	const Vector3 spread = side * (p_length * r_random.random(0.25f, 0.68f));
	const real_t drop = p_length * r_random.random(0.68f, 0.94f);
	return { p_parent.sample(p_joint), Vector3(0, -drop, 0), spread, forward * p_length * p_curl * 0.16,
		side * p_length * p_curl * 0.06, r_random.randf(), r_random.random(0.63f, 1.58f), drop };
}

void add_vine_leaf(VineSurface &r_surface, const Vector3 &p_base, RandomPCG &r_random) {
	const Vector3 lateral = vine_direction(r_random);
	const Vector3 tip_direction = (lateral + Vector3(0, r_random.random(-0.72f, 0.30f), 0)).normalized();
	const Vector3 across = Vector3(-lateral.z, 0, lateral.x).rotated(tip_direction, r_random.random(-1.1f, 1.1f));
	const Vector3 normal = across.cross(tip_direction);
	const real_t length = r_random.random(0.042f, 0.127f);
	const real_t width = length * r_random.random(0.33f, 0.65f);
	const Color edge_color = Color(0.25, 0.40, 0.105).lerp(Color(0.49, 0.54, 0.13), r_random.randf());
	const Color vein = edge_color.lightened(0.09);
	constexpr Vector2 outline[] = {
		Vector2(0, 0), Vector2(-0.44, 0.28), Vector2(-0.50, 0.59), Vector2(0, 1.0),
		Vector2(0.47, 0.62), Vector2(0.39, 0.31),
	};
	const int hub = r_surface.vertices.size();
	r_surface.vertices.push_back({ p_base + tip_direction * (0.53 * length) + normal * (0.09 * width),
			normal, across, Vector2(0.5, 0.53), vein });
	for (int corner = 0; corner < int(std::size(outline)); ++corner) {
		const Vector2 uv = outline[corner];
		const Vector3 position = p_base + across * (uv.x * width) + tip_direction * (uv.y * length);
		const Vector3 bent = (normal + across * (uv.x * 0.32)).normalized();
		r_surface.vertices.push_back({ position, bent, (across - bent * across.dot(bent)).normalized(), Vector2(uv.x + 0.5, uv.y), edge_color });
		r_surface.add_triangle(hub, hub + 1 + corner, hub + 1 + (corner + 1) % std::size(outline));
	}
}

struct VineBarkTextures {
	Ref<ImageTexture> color;
	Ref<ImageTexture> normal;
};

Mutex vine_bark_mutex;
VineBarkTextures *vine_bark_textures = nullptr;

float bark_noise(float p_u, float p_v, int p_cells_x, int p_cells_y, uint64_t p_seed) {
	const float x = p_u * p_cells_x;
	const float y = p_v * p_cells_y;
	const int ix = Math::floor(x);
	const int iy = Math::floor(y);
	const float u = x - ix;
	const float v = y - iy;
	const auto noise = [=](int p_x, int p_y) {
		const uint64_t index = Math::posmod(p_x, p_cells_x) + Math::posmod(p_y, p_cells_y) * p_cells_x;
		return float(unit_sample(p_seed + index * 0x9e3779b97f4a7c15ULL));
	};
	const float sx = u * u * (3.0f - 2.0f * u);
	const float sy = v * v * (3.0f - 2.0f * v);
	return Math::lerp(Math::lerp(noise(ix, iy), noise(ix + 1, iy), sx),
			Math::lerp(noise(ix, iy + 1), noise(ix + 1, iy + 1), sx), sy);
}

VineBarkTextures get_vine_bark_textures() {
	MutexLock lock(vine_bark_mutex);
	if (vine_bark_textures) {
		return *vine_bark_textures;
	}
	constexpr int size = 256;
	Ref<Image> color = Image::create_empty(size, size, false, Image::FORMAT_RGB8);
	Ref<Image> normal = Image::create_empty(size, size, false, Image::FORMAT_RGB8);
	Vector<float> height;
	height.resize(size * size);
	float *samples = height.ptrw();
	for (int y = 0; y < size; ++y) {
		for (int x = 0; x < size; ++x) {
			const float u = float(x) / size;
			const float v = float(y) / size;
			const float warp = 0.13f * (bark_noise(u, v, 4, 3, 1817) - 0.5f);
			const float grain = bark_noise(u + warp, v, 38, 5, 8145);
			const float flecks = bark_noise(u, v, 99, 79, 72819);
			const float plates = bark_noise(u + warp, v, 11, 13, 61353);
			const float fibres = bark_noise(u - warp * 0.46f, v, 66, 13, 172763);
			const float cracks = Math::smoothstep(0.24f, 0.43f, grain);
			const float relief = 0.34f * cracks + 0.25f * fibres + 0.22f * plates + 0.07f * flecks;
			samples[y * size + x] = relief;
			const float tone = CLAMP(0.13f + relief * 0.97f + 0.12f * (plates - 0.5f), 0.0f, 1.0f);
			color->set_pixel(x, y, Color(0.105f, 0.072f, 0.046f).lerp(Color(0.62f, 0.51f, 0.36f), tone));
		}
	}
	for (int y = 0; y < size; ++y) {
		for (int x = 0; x < size; ++x) {
			const float dx = samples[y * size + (x + 1) % size] - samples[y * size + (x + size - 1) % size];
			const float dy = samples[((y + 1) % size) * size + x] - samples[((y + size - 1) % size) * size + x];
			const Vector3 slope = Vector3(-dx * 4.5f, -dy * 4.5f, 1.0f).normalized();
			normal->set_pixel(x, y, Color(slope.x * 0.5f + 0.5f, slope.y * 0.5f + 0.5f, slope.z * 0.5f + 0.5f));
		}
	}
	color->generate_mipmaps();
	normal->generate_mipmaps(true);
	vine_bark_textures = memnew(VineBarkTextures);
	vine_bark_textures->color = ImageTexture::create_from_image(color);
	vine_bark_textures->normal = ImageTexture::create_from_image(normal);
	vine_bark_textures->color->set_name("Cave Bark Color");
	vine_bark_textures->normal->set_name("Cave Bark Relief");
	return *vine_bark_textures;
}

} // namespace

void CrimsonPlantVariationGenerator::clear_cave_bark_cache() {
	MutexLock lock(vine_bark_mutex);
	if (vine_bark_textures) {
		memdelete(vine_bark_textures);
		vine_bark_textures = nullptr;
	}
}

Ref<Material> CrimsonPlantVariationGenerator::create_cave_vine_root_material() {
	Ref<WeatherMaterial3D> material;
	material.instantiate();
	material->set_name("Cave Root Bark");
	material->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
	material->set_roughness(0.9f);
	material->set_specular(0.16f);
	material->set_foliage_wind(Vector4(0.0, -2.0, 0.004f, 0.08f));
	const VineBarkTextures bark = get_vine_bark_textures();
	material->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, bark.color);
	material->set_feature(BaseMaterial3D::FEATURE_NORMAL_MAPPING, true);
	material->set_texture(BaseMaterial3D::TEXTURE_NORMAL, bark.normal);
	material->set_normal_scale(0.7f);
	return material;
}

Ref<Material> CrimsonPlantVariationGenerator::create_cave_vine_leaf_material() {
	Ref<WeatherMaterial3D> material;
	material.instantiate();
	material->set_name("Cave Vine Leaves");
	material->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
	material->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
	material->set_roughness(0.63f);
	material->set_specular(0.48f);
	material->set_foliage_wind(Vector4(0.0, -2.0, 0.004f, 0.25f));
	return material;
}

Ref<ArrayMesh> CrimsonPlantVariationGenerator::generate_cave_vines(const Dictionary &p_options, const Ref<Material> &p_root_material, const Ref<Material> &p_leaf_material) {
	const uint64_t seed = int64_t(p_options.get("seed", 2156));
	const real_t length = vine_option(p_options, "vine_length", 1.8, 0.1, 25.0);
	const real_t width = vine_option(p_options, "vine_width", 2.0, 0.0, 30.0);
	const real_t depth = vine_option(p_options, "vine_depth", 0.25, 0.0, 10.0);
	const int strand_count = vine_option(p_options, "strand_count", 24, 1, 128);
	const real_t stem_radius = vine_option(p_options, "stem_radius", 0.018, 0.002, 0.2);
	const real_t length_variation = vine_option(p_options, "length_variation", 0.55, 0.0, 1.0);
	const real_t curl = vine_option(p_options, "curl", 0.48, 0.0, 1.0);
	const real_t taper = vine_option(p_options, "taper", 0.85, 0.0, 1.0);
	const real_t branch_density = vine_option(p_options, "branch_density", 0.55, 0.0, 1.0);
	const real_t leaf_density = vine_option(p_options, "leaf_density", 0.0, 0.0, 1.0);
	const int segments = vine_option(p_options, "segments", 12, 3, MAX_VINE_SEGMENTS);
	const int sides = vine_option(p_options, "radial_sides", 5, 3, MAX_VINE_SIDES);
	const TubeProfile main_profile(sides);
	const TubeProfile branch_profile(MAX(3, sides - 2));
	const real_t cluster_phase = unit_sample(seed ^ 0xbc2ae86206ed8b0dULL) * Math::TAU;
	VineSurface roots;
	VineSurface leaves;
	roots.vertices.reserve(strand_count * ((segments + 3) * (sides + 1)));
	roots.indices.reserve(6 * strand_count * (segments + 1) * sides);

	for (int i = 0; i < strand_count; ++i) {
		const uint64_t strand_seed = stable_hash(seed + (i + 1) * 0x9e3779b97f4a7c15ULL);
		RandomPCG random(strand_seed);
		const real_t along = (i + random.random(0.06f, 0.94f)) / strand_count;
		const real_t partition = CLAMP(along + 0.052 * Math::sin(along * Math::TAU * 3.0 + cluster_phase), 0.0, 1.0);
		const Vector3 anchor(strand_count == 1 ? 0.0 : (partition - 0.5) * width, 0,
				strand_count == 1 ? 0.0 : random.random(-0.5f, 0.5f) * depth);
		const bool leader = i % 7 == 0;
		const real_t drop = length * (leader ? 1.0 : 1.0 - length_variation * random.random(0.12f, 0.82f));
		const real_t radius = stem_radius * (leader ? random.random(0.88f, 1.26f) : random.random(0.23f, 0.63f));
		const Vector3 side = vine_direction(random);
		const Vector3 sideways(-side.z, 0, side.x);
		const real_t bend = curl * MIN(drop, 2.0 + drop * 0.38);
		const VineCurve main{ anchor, Vector3(0, -drop, 0), side * (bend * random.random(-0.43f, 0.43f)),
			side * (bend * random.random(0.12f, 0.28f)), sideways * (bend * random.random(0.05f, 0.16f)),
			random.randf(), random.random(0.42f, 1.35f), drop };
		const Color bark = Color(0.69, 0.58, 0.47).lerp(Color(0.96, 0.86, 0.71), random.randf());
		const int main_segments = CLAMP(int(Math::ceil(segments * (0.46 + 0.54 * drop / length))), 3, segments);
		const real_t phase = random.randf();
		real_t fitted_radius = radius;
		if (leader) {
			fitted_radius = add_vine_tube(roots, main, main_profile, main_segments, radius, taper * 0.96, bark, phase, true);
		} else {
			add_vine_ribbon(roots, main, main_segments, radius, taper * 0.96, bark, phase, true);
		}

		const int forks = int(branch_density * 4.0 + random.randf());
		for (int fork = 0; fork < forks; ++fork) {
			const real_t joint = 0.12 + 0.70 * (fork + random.random(0.18f, 0.82f)) / forks;
			const real_t reach = MIN(drop * random.random(0.19f, 0.49f), main.length * (1.0 - joint));
			const VineCurve branch = make_vine_rootlet(main, joint, reach, curl, random);
			const real_t branch_radius = vine_radius_at(fitted_radius, taper * 0.96, joint) * random.random(0.27f, 0.57f);
			const int branch_segments = CLAMP(int(Math::ceil(segments * (0.27 + 0.64 * reach / length))), 3, 15);
			const real_t branch_phase = random.randf();
			real_t fitted_branch_radius = branch_radius;
			if (leader && fork == 0) {
				fitted_branch_radius = add_vine_tube(roots, branch, branch_profile, branch_segments, branch_radius, 0.72 + taper * 0.24, bark, branch_phase, false);
			} else {
				add_vine_ribbon(roots, branch, branch_segments, branch_radius, 0.72 + taper * 0.24, bark, branch_phase, false);
			}

			if (random.randf() < branch_density * 0.40) {
				const real_t branch_joint = random.random(0.26f, 0.57f);
				const VineCurve rootlet = make_vine_rootlet(branch, branch_joint, branch.length * (1.0 - branch_joint) * 0.78, curl, random);
				add_vine_ribbon(roots, rootlet, CLAMP(segments / 3, 3, 8), fitted_branch_radius * 0.34, 0.92, bark, random.randf(), false);
			}
		}

		// Use a separate sample stream so enabling leaves never changes the roots.
		if (leaf_density > 0.0) {
			RandomPCG leaf_random(stable_hash(strand_seed ^ 0x5b966c960430ade3ULL));
			for (int site = 0; site < 7; ++site) {
				if ((i == 0 && site == 0) || leaf_random.randf() < leaf_density) {
					const real_t joint = 0.14 + 0.74 * (site + leaf_random.randf()) / 7.0;
					add_vine_leaf(leaves, main.sample(joint), leaf_random);
				}
			}
		}
	}

	Ref<ArrayMesh> result;
	result.instantiate();
	result->set_name("Cave Vines");
	roots.append_to(result, "Roots", p_root_material.is_valid() ? p_root_material : create_cave_vine_root_material());
	if (!leaves.vertices.is_empty()) {
		leaves.append_to(result, "Leaves", p_leaf_material.is_valid() ? p_leaf_material : create_cave_vine_leaf_material());
	}
	return result;
}

#include "crimson_plant_variation_generator.h"

#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "scene/resources/3d/legacy_specular_material_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"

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
	const Ref<LegacySpecularMaterial3D> legacy = p_material;
	if (legacy.is_valid()) {
		return legacy->is_alpha_scissor_enabled();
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

static BitField<Mesh::ArrayFormat> storage_flags(BitField<Mesh::ArrayFormat> p_source_format) {
	uint64_t flags = Mesh::ARRAY_FLAG_USE_8_BONE_WEIGHTS | Mesh::ARRAY_FLAG_USE_2D_VERTICES;
	for (int i = 0; i < 4; ++i) {
		flags |= uint64_t(Mesh::ARRAY_FORMAT_CUSTOM_MASK) << (Mesh::ARRAY_FORMAT_CUSTOM_BASE + i * Mesh::ARRAY_FORMAT_CUSTOM_BITS);
	}
	return uint64_t(p_source_format) & flags;
}

} // namespace

Ref<ArrayMesh> CrimsonPlantVariationGenerator::generate(const Ref<Mesh> &p_source, uint64_t p_seed, float p_card_fraction,
		float p_height_scale, float p_spread, int &r_source_foliage_triangles, int &r_output_foliage_triangles,
		const Vector<Ref<Material>> &p_material_overrides) {
	r_source_foliage_triangles = 0;
	r_output_foliage_triangles = 0;
	ERR_FAIL_COND_V_MSG(p_source.is_null() || p_source->get_surface_count() == 0, Ref<ArrayMesh>(), "Plant variation requires a mesh with geometry.");
	ERR_FAIL_COND_V_MSG(p_source->get_blend_shape_count() != 0, Ref<ArrayMesh>(), "Plant variation requires a static mesh without blend shapes.");
	ERR_FAIL_COND_V_MSG(!Math::is_finite(p_card_fraction) || !Math::is_finite(p_height_scale) || !Math::is_finite(p_spread) ||
					p_height_scale <= 0.0 || p_spread <= 0.0,
			Ref<ArrayMesh>(), "Plant height and spread must be finite positive scales.");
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
		if (primitive == Mesh::PRIMITIVE_TRIANGLES && three_d && is_foliage(surface_name, effective_material)) {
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
		if (three_d && scale != Vector3(1, 1, 1)) {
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

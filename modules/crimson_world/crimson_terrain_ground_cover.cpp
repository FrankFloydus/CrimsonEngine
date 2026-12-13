#include "crimson_terrain.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"

namespace {
real_t recipe_number(const Dictionary &p_row, const StringName &p_key, real_t p_default, real_t p_limit = 1.0) {
	const Variant value = p_row.get(p_key, p_default);
	if (!value.is_num()) {
		return p_default;
	}
	const real_t number = value;
	return Math::is_finite(number) ? CLAMP(number, real_t(0.0), p_limit) : p_default;
}

uint32_t ingredient_seed(uint32_t p_seed, uint32_t p_ingredient) {
	uint32_t mixed = p_seed + p_ingredient * 0x9e3779b9U;
	mixed ^= mixed >> 16;
	mixed *= 0x7feb352dU;
	mixed ^= mixed >> 15;
	return mixed;
}

real_t seed_phase(uint32_t p_seed) {
	return real_t(Math::TAU) * (p_seed & 0xffffU) / 65536.0;
}

real_t radius_scale(real_t p_angle, real_t p_irregularity, real_t p_phase) {
	const real_t azimuth = p_angle + p_phase;
	return 1.0 - p_irregularity * (0.22 + 0.12 * Math::sin(3.0 * azimuth) + 0.06 * Math::sin(7.0 * azimuth + p_phase));
}

struct SlopeFalloff {
	real_t cutoff = 0.0;
	real_t full_weight = 0.0;

	explicit SlopeFalloff(real_t p_degrees) {
		if (p_degrees < 90.0) {
			cutoff = Math::cos(Math::deg_to_rad(p_degrees));
			full_weight = Math::cos(Math::deg_to_rad(MAX(real_t(0.0), p_degrees - 8.0f)));
		}
	}

	real_t get_weight(real_t p_normal_up) const {
		if (p_normal_up >= full_weight) {
			return 1.0;
		}
		if (p_normal_up <= cutoff) {
			return 0.0;
		}
		return Math::smoothstep(cutoff, full_weight, p_normal_up);
	}
};

struct PatchFootprint {
	Vector2 center;
	real_t radius = 0.0;
	real_t edge_falloff = 0.0;
	real_t irregularity = 0.0;
	real_t phase = 0.0;

	real_t get_weight(const Vector2 &p_local_xz) const {
		const Vector2 offset = p_local_xz - center;
		const real_t distance = offset.length() / radius;
		if (distance >= 1.0) {
			return 0.0;
		}
		const real_t boundary = irregularity > 0.0 && distance > 0.0 ? radius_scale(offset.angle(), irregularity, phase) : real_t(1.0);
		if (distance >= boundary) {
			return 0.0;
		}
		return edge_falloff == 0.0 ? real_t(1.0) : real_t(1.0) - Math::smoothstep(boundary * (real_t(1.0) - edge_falloff), boundary, distance);
	}
};

struct MaterialIngredient {
	StringName target;
	real_t amount;
	SlopeFalloff slope;
	real_t phase;
};
} // namespace

real_t Terrain::get_ground_cover_radius_scale(real_t p_angle, real_t p_irregularity, uint32_t p_seed) {
	return radius_scale(p_angle, CLAMP(p_irregularity, real_t(0.0), real_t(1.0)), seed_phase(ingredient_seed(p_seed, 0)));
}

void Terrain::_bind_ground_cover_methods() {
	ClassDB::bind_method(D_METHOD("apply_ground_cover_patch", "global_hit", "radius", "recipe", "seed"), &Terrain::apply_ground_cover_patch);
}

bool Terrain::is_ground_cover_patch_blocked(const Vector3 &p_global_hit, real_t p_radius) const {
	Vector2 center;
	real_t radius;
	return !_get_ground_cover_footprint(p_global_hit, p_radius, center, radius);
}

bool Terrain::_get_ground_cover_footprint(const Vector3 &p_global_hit, real_t p_radius, Vector2 &r_center, real_t &r_radius) const {
	if (!_has_height_data() || terrain_save_in_progress || !p_global_hit.is_finite() || !Math::is_finite(p_radius) || p_radius <= 0.0) {
		return false;
	}
	const Transform3D world = is_inside_tree() ? get_global_transform() : get_transform();
	const real_t scale = world.basis.get_column(0).length();
	const real_t determinant = world.basis.determinant();
	if (!Math::is_finite(scale) || scale <= 0.0 || !Math::is_finite(determinant) || determinant == 0.0) {
		return false;
	}
	const Vector3 local = world.affine_inverse().xform(p_global_hit);
	const Vector2 center(local.x, local.z);
	const real_t radius = MIN(p_radius / scale, real_t(cell_size) * MAX(cell_count.x, cell_count.y) * 2.0f);
	Vector3 center_point;
	Vector3 center_normal;
	if (radius <= 0.0 || !_sample_foliage_surface(center, center_point, center_normal)) {
		return false;
	}

#ifdef TOOLS_ENABLED
	if (Engine::get_singleton()->is_editor_hint()) {
		const Vector2 extent(radius, radius);
		const Vector2i first = Vector2i(((center - extent) / cell_size).floor()).max(Vector2i());
		const Vector2i last = Vector2i(((center + extent) / cell_size).floor()).min(cell_count - Vector2i(1, 1));
		for (int z = first.y; z <= last.y; ++z) {
			for (int x = first.x; x <= last.x; ++x) {
				const Vector2i cell(x, z);
				const Vector2 nearest = center.clamp(Vector2(cell) * cell_size, Vector2(cell + Vector2i(1, 1)) * cell_size);
				if (center.distance_squared_to(nearest) <= radius * radius && has_terrain_component(cell) && !is_editor_terrain_component_loaded(cell)) {
					return false;
				}
			}
		}
	}
#endif
	r_center = center;
	r_radius = radius;
	return true;
}

int Terrain::apply_ground_cover_patch(const Vector3 &p_global_hit, real_t p_radius, const Dictionary &p_recipe, uint32_t p_seed) {
	const Variant materials_value = p_recipe.get(SNAME("materials"), Array());
	const Variant foliage_value = p_recipe.get(SNAME("foliage"), Array());
	if (materials_value.get_type() != Variant::ARRAY || foliage_value.get_type() != Variant::ARRAY) {
		return 0;
	}
	const Array material_rows = materials_value;
	const Array foliage_rows = foliage_value;
	const real_t strength = recipe_number(p_recipe, SNAME("strength"), 1.0);
	if (strength <= 0.0 || (material_rows.is_empty() && foliage_rows.is_empty()) || (!material_rows.is_empty() && !can_edit_paint_targets())) {
		return 0;
	}
	Vector2 center;
	real_t radius;
	if (!_get_ground_cover_footprint(p_global_hit, p_radius, center, radius)) {
		return 0;
	}
	const real_t max_slope = recipe_number(p_recipe, SNAME("max_slope"), 90.0, 90.0);
	const PatchFootprint patch{ center, radius,
			recipe_number(p_recipe, SNAME("edge_falloff"), 0.55), recipe_number(p_recipe, SNAME("irregularity"), 0.65), seed_phase(ingredient_seed(p_seed, 0)) };
	Vector<MaterialIngredient> materials;
	if (!material_rows.is_empty()) {
		const PackedStringArray targets = get_paint_target_keys();
		for (const Variant &value : material_rows) {
			if (value.get_type() != Variant::DICTIONARY) {
				continue;
			}
			const Dictionary row = value;
			const Variant target_value = row.get(SNAME("target"), StringName());
			if (target_value.get_type() != Variant::STRING && target_value.get_type() != Variant::STRING_NAME) {
				continue;
			}
			const StringName target = target_value;
			const real_t amount = recipe_number(row, SNAME("amount"), 1.0);
			if (amount > 0.0 && target != SNAME("base") && targets.has(String(target)) && !is_deleted_paint_target(target)) {
				materials.push_back({ target, amount, SlopeFalloff(recipe_number(row, SNAME("max_slope"), max_slope, max_slope)), seed_phase(ingredient_seed(p_seed, target.hash())) });
			}
		}
	}

	int changed = 0;
	if (!materials.is_empty()) {
		const Vector2 extent(radius, radius);
		const Rect2i bounds = _height_samples_in_rect(Rect2(center - extent, extent * 2.0));
		const int64_t area = int64_t(bounds.size.x) * bounds.size.y;
		if (area <= 0 || area > (1 << 22)) {
			return 0;
		}
		// Cache the visible-ground and silhouette tests for all material ingredients.
		Vector<Vector2> samples;
		ERR_FAIL_COND_V(samples.resize(area) != OK, 0);
		Vector2 *weights = samples.ptrw();
		const Vector2i end = bounds.get_end();
		const real_t step = real_t(cell_size) / height_segments_per_cell;
		for (int z = bounds.position.y; z < end.y; ++z) {
			for (int x = bounds.position.x; x < end.x; ++x) {
				const Vector2 local_xz = Vector2(x, z) * step;
				const real_t weight = patch.get_weight(local_xz);
				Vector3 point;
				Vector3 normal;
				*weights++ = weight > 0.0 && _sample_foliage_surface(local_xz, point, normal) ? Vector2(weight, normal.y) : Vector2();
			}
		}
		Rect2i dirty;
		const Vector2 *coverage = samples.ptr();
		const real_t grain_scale = 4.0 / radius;
		for (const MaterialIngredient &ingredient : materials) {
			const real_t opacity = strength * ingredient.amount * UINT8_MAX;
			const Rect2i edited = _edit_paint_target(ingredient.target, bounds, [&](const Vector2i &p_sample, uint8_t p_previous) -> uint8_t {
				const Vector2i at = p_sample - bounds.position;
				const Vector2 sample = coverage[at.y * bounds.size.x + at.x];
				const real_t weight = sample.x * ingredient.slope.get_weight(sample.y);
				if (weight <= 0.0) {
					return p_previous;
				}
				const Vector2 grain = (Vector2(p_sample) * step - center) * grain_scale;
				const real_t texture_mix = 0.82 + 0.18 * Math::sin(grain.x + grain.y * 0.74 + ingredient.phase);
				const uint8_t next = uint8_t(Math::round(opacity * weight * texture_mix));
				changed += next > p_previous;
				return MAX(p_previous, next);
			});
			if (edited.has_area()) {
				dirty = dirty.has_area() ? dirty.merge(edited) : edited;
			}
		}
		// Placement rules can read paint layers, so publish the mixed paint before scattering.
		_refresh_paint_target_cells(dirty);
	}

	if (foliage_rows.is_empty()) {
		return changed;
	}
	// Estimate the effective area so the same foliage density thins out when the patch gets narrower or steeper.
	constexpr int RINGS = 4;
	constexpr int SAMPLES_PER_RING = 16;
	Vector2 probes[RINGS * SAMPLES_PER_RING];
	for (int ring = 0; ring < RINGS; ++ring) {
		const real_t distance = radius * Math::sqrt((real_t(ring) + 0.5f) / RINGS);
		for (int slice = 0; slice < SAMPLES_PER_RING; ++slice) {
			const real_t angle = real_t(Math::TAU) * (real_t(slice) + (ring % 2) * 0.5f) / SAMPLES_PER_RING;
			const Vector2 at = center + Vector2(Math::cos(angle), Math::sin(angle)) * distance;
			const real_t weight = patch.get_weight(at);
			Vector3 point;
			Vector3 normal;
			if (weight > 0.0 && _sample_foliage_surface(at, point, normal)) {
				probes[ring * SAMPLES_PER_RING + slice] = Vector2(weight, normal.y);
			}
		}
	}

	for (const Variant &value : foliage_rows) {
		if (value.get_type() != Variant::DICTIONARY) {
			continue;
		}
		const Dictionary row = value;
		const Variant type_value = row.get(SNAME("type_index"), -1);
		if (type_value.get_type() != Variant::INT) {
			continue;
		}
		const int64_t type = type_value;
		const real_t amount = recipe_number(row, SNAME("amount"), 1.0);
		if (type < 0 || type >= foliage_types.size() || amount <= 0.0) {
			continue;
		}
		const SlopeFalloff slope(recipe_number(row, SNAME("max_slope"), max_slope, max_slope));
		real_t effective_area = 0.0;
		for (const Vector2 &probe : probes) {
			effective_area += probe.x * slope.get_weight(probe.y);
		}
		const real_t density = strength * amount * effective_area / (RINGS * SAMPLES_PER_RING);
		changed += _apply_foliage_brush(p_global_hit, radius, density, 0.0, int(type), FOLIAGE_FILL, ingredient_seed(p_seed, uint32_t(type)),
				[&](const Vector2 &p_xz, const Vector3 &p_normal) { return patch.get_weight(p_xz) * slope.get_weight(p_normal.y); });
	}
	return changed;
}

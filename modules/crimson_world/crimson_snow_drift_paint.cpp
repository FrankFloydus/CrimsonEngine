#ifdef TOOLS_ENABLED

#include "crimson_snow_drift.h"
#include "crimson_terrain.h"

#include "core/io/resource_loader.h"
#include "scene/resources/weather_material_3d.h"

StringName Terrain::get_editor_snow_footprint_target() const {
	const String preferred_path = SnowDrift::get_stock_surface_material_path();
	for (const String &key : get_paint_targets_in_material_order()) {
		if (key == "base") {
			continue;
		}
		const Ref<WeatherMaterial3D> material = get_paint_target_material(key);
		if (material.is_null() || !bool(material->get_meta(SNAME("crimson_terrain_snow_surface"), false))) {
			continue;
		}
		const String &path = material->get_path();
		if (path == preferred_path) {
			return StringName(key);
		}
	}
	if (!ResourceLoader::exists(preferred_path, "WeatherMaterial3D")) {
		return StringName();
	}

	const PackedStringArray registered = get_paint_target_keys();
	const String base_key = "powder_snow";
	StringName target(base_key);
	for (int suffix = 2; registered.has(target) || is_deleted_paint_target(target); ++suffix) {
		target = vformat("%s_%d", base_key, suffix);
	}
	return target;
}

Rect2i Terrain::blend_editor_snow_footprint(const SnowDrift &p_drift, const StringName &p_target) {
	if (!can_edit_paint_targets() || p_target.is_empty() || p_target != get_editor_snow_footprint_target() ||
			is_paint_edit_layer_subtractive(get_active_height_edit_layer(), p_target)) {
		return Rect2i();
	}

	const Transform3D world = is_inside_tree() ? get_global_transform() : get_transform();
	const AABB footprint = p_drift.get_footprint_bounds();
	if (!world.is_finite() || world.basis.determinant() == 0.0 || !footprint.is_finite()) {
		return Rect2i();
	}
	const AABB local = world.affine_inverse().xform(footprint);
	const Rect2i samples = _height_samples_in_rect(Rect2(local.position.x, local.position.z, local.size.x, local.size.z));
	if (!samples.has_area()) {
		return Rect2i();
	}

	Ref<WeatherMaterial3D> new_material;
	if (get_paint_target_material(p_target).is_null()) {
		new_material = ResourceLoader::load(SnowDrift::get_stock_surface_material_path(), "WeatherMaterial3D");
		if (new_material.is_null() || !bool(new_material->get_meta(SNAME("crimson_terrain_snow_surface"), false))) {
			return Rect2i();
		}
	}

	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const int stride = _sample_width();
	const float *height_samples = heights.ptr();
	const bool has_holes = has_any_height_visibility();
	const Vector2i last_quad = cell_count * height_segments_per_cell - Vector2i(1, 1);
	const Rect2i changed = _edit_paint_target(p_target, samples, [&](const Vector2i &p_sample, uint8_t p_previous) -> uint8_t {
		constexpr int FULL_WEIGHT = 255;
		if (p_previous == FULL_WEIGHT || !is_editor_terrain_height_sample_loaded(p_sample)) {
			return p_previous;
		}
		const Vector3 terrain_point = world.xform(Vector3(p_sample.x * step, height_samples[p_sample.y * stride + p_sample.x], p_sample.y * step));
		const real_t coverage = CLAMP(p_drift.sample_footprint(terrain_point), real_t(0), real_t(1));
		const uint8_t weight = uint8_t(Math::round(coverage * FULL_WEIGHT));
		if (weight <= p_previous) {
			return p_previous;
		}
		if (has_holes) {
			const Vector2i first = (p_sample - Vector2i(1, 1)).max(Vector2i());
			const Vector2i last = p_sample.min(last_quad);
			if (is_height_visibility_region_hidden(Rect2i(first, last - first + Vector2i(1, 1)))) {
				return p_previous;
			}
		}
		return weight;
	});
	if (changed.has_area()) {
		if (new_material.is_valid()) {
			set_paint_target_material(p_target, new_material);
		}
		_refresh_paint_target_cells(changed);
	}
	return changed;
}

#endif // TOOLS_ENABLED

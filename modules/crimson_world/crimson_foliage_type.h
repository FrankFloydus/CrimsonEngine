/**************************************************************************/
/*  crimson_foliage_type.h                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#pragma once

#include "core/io/resource.h"
#include "core/math/transform_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"

class Node;

class FoliageType : public Resource {
	GDCLASS(FoliageType, Resource);

public:
	enum ScaleMode {
		SCALE_UNIFORM,
		SCALE_FREE,
		SCALE_LOCK_XY,
		SCALE_LOCK_XZ,
		SCALE_LOCK_YZ,
	};

	enum WaterPlacement {
		WATER_ANY,
		WATER_ABOVE,
		WATER_BELOW,
	};

	enum TreeWindMode {
		TREE_WIND_GENERIC,
		TREE_WIND_RIGID_WOOD,
		TREE_WIND_FLEXIBLE_CROWN,
		TREE_WIND_PALM_TRUNK = 3,
		TREE_WIND_PALM_CROWN = 4,
	};

	struct VisualPart {
		Ref<Mesh> mesh;
		Transform3D transform;
		Ref<Material> material_override;
		Ref<Material> material_overlay;
		RSE::ShadowCastingSetting shadow_casting = RSE::SHADOW_CASTING_SETTING_ON;
		float extra_cull_margin = 0.0f;
		TreeWindMode tree_wind_mode = TREE_WIND_GENERIC;
	};

private:
	enum class CatalogueTreeKind {
		NONE,
		TREE,
		PALM,
	};

	Ref<Resource> source;
	PackedStringArray tags;
	mutable bool visual_cache_dirty = true;
	mutable bool ground_contact_dirty = true;
	mutable Vector<VisualPart> visual_parts;
	mutable AABB bounds;
	mutable Vector3 contact_point;
	mutable Vector<Vector3> support_points;

	real_t density = 50.0;
	real_t erase_density = 0.0;
	real_t min_spacing = 0.0;
	Vector2 slope_range = Vector2(0, 90);
	Vector2 elevation_range = Vector2(-1000000, 1000000);
	int required_paint_layer = -1;
	real_t min_layer_weight = 0.5;
	int excluded_paint_layer = -1;
	real_t max_excluded_layer_weight = 0.5;
	WaterPlacement water_placement = WATER_ANY;
	real_t support_max_drop = 0.0;

	bool align_to_normal = true;
	real_t align_max_angle = 45.0;
	bool random_yaw_enabled = true;
	Vector2 yaw_range = Vector2(0, 360);
	Vector2 pitch_range;
	Vector2 roll_range;
	ScaleMode scale_mode = SCALE_UNIFORM;
	Vector3 scale_min = Vector3(1, 1, 1);
	Vector3 scale_max = Vector3(1, 1, 1);
	Vector2 height_offset;
	bool auto_ground_contact = true;

	real_t cull_distance = 180.0;
	real_t lod_bias = 1.0;
	bool cast_shadows = true;
	real_t collision_radius = 0.0;
	real_t collision_height = 2.0;

	template <typename T>
	void _set_value(T &r_value, const T &p_value) {
		if (r_value != p_value) {
			r_value = p_value;
			emit_changed();
		}
	}

	void _set_scalar(real_t &r_value, real_t p_value, real_t p_min, real_t p_max);
	void _set_range(Vector2 &r_range, const Vector2 &p_range, real_t p_min, real_t p_max);
	void _set_scale(Vector3 &r_scale, const Vector3 &p_scale);
	void _source_changed();
	void _resolve_visual_parts() const;
	void _collect_visual_parts(Node *p_node, const Transform3D &p_parent, bool p_parent_visible, CatalogueTreeKind p_tree_kind) const;
	void _resolve_ground_contact() const;

protected:
	static void _bind_methods();

public:
	void set_source(const Ref<Resource> &p_source);
	Ref<Resource> get_source() const { return source; }
	void set_tags(const PackedStringArray &p_tags) { _set_value(tags, p_tags); }
	PackedStringArray get_tags() const { return tags; }
	const Vector<VisualPart> &get_visual_parts() const;
	AABB get_bounds() const;
	Vector3 get_contact_point() const;
	const Vector<Vector3> &get_support_points() const;
	Transform3D make_transform(const Vector3 &p_ground_point, const Vector3 &p_normal, uint32_t p_seed) const;

	void set_density(real_t p_value);
	real_t get_density() const { return density; }
	void set_erase_density(real_t p_value);
	real_t get_erase_density() const { return erase_density; }
	void set_min_spacing(real_t p_value);
	real_t get_min_spacing() const { return min_spacing; }
	void set_slope_range(const Vector2 &p_range);
	Vector2 get_slope_range() const { return slope_range; }
	void set_elevation_range(const Vector2 &p_range);
	Vector2 get_elevation_range() const { return elevation_range; }
	void set_required_paint_layer(int p_layer);
	int get_required_paint_layer() const { return required_paint_layer; }
	void set_min_layer_weight(real_t p_weight);
	real_t get_min_layer_weight() const { return min_layer_weight; }
	void set_excluded_paint_layer(int p_layer);
	int get_excluded_paint_layer() const { return excluded_paint_layer; }
	void set_max_excluded_layer_weight(real_t p_weight);
	real_t get_max_excluded_layer_weight() const { return max_excluded_layer_weight; }
	void set_water_placement(WaterPlacement p_placement);
	WaterPlacement get_water_placement() const { return water_placement; }
	void set_support_max_drop(real_t p_value);
	real_t get_support_max_drop() const { return support_max_drop; }

	void set_align_to_normal(bool p_align) { _set_value(align_to_normal, p_align); }
	bool get_align_to_normal() const { return align_to_normal; }
	void set_align_max_angle(real_t p_angle);
	real_t get_align_max_angle() const { return align_max_angle; }
	void set_random_yaw_enabled(bool p_enabled) { _set_value(random_yaw_enabled, p_enabled); }
	bool get_random_yaw_enabled() const { return random_yaw_enabled; }
	void set_random_yaw(bool p_yaw);
	bool get_random_yaw() const { return random_yaw_enabled && yaw_range.x != yaw_range.y; }
	void set_random_pitch(real_t p_pitch);
	real_t get_random_pitch() const;
	void set_yaw_range(const Vector2 &p_range);
	Vector2 get_yaw_range() const { return yaw_range; }
	void set_pitch_range(const Vector2 &p_range);
	Vector2 get_pitch_range() const { return pitch_range; }
	void set_roll_range(const Vector2 &p_range);
	Vector2 get_roll_range() const { return roll_range; }
	void set_scale_mode(ScaleMode p_mode);
	ScaleMode get_scale_mode() const { return scale_mode; }
	void set_scale_min(const Vector3 &p_scale) { _set_scale(scale_min, p_scale); }
	Vector3 get_scale_min() const { return scale_min; }
	void set_scale_max(const Vector3 &p_scale) { _set_scale(scale_max, p_scale); }
	Vector3 get_scale_max() const { return scale_max; }
	void set_height_offset(const Vector2 &p_offset);
	Vector2 get_height_offset() const { return height_offset; }
	void set_auto_ground_contact(bool p_enabled) { _set_value(auto_ground_contact, p_enabled); }
	bool get_auto_ground_contact() const { return auto_ground_contact; }

	void set_cull_distance(real_t p_distance);
	real_t get_cull_distance() const { return cull_distance; }
	void set_lod_bias(real_t p_bias);
	real_t get_lod_bias() const { return lod_bias; }
	void set_cast_shadows(bool p_cast) { _set_value(cast_shadows, p_cast); }
	bool get_cast_shadows() const { return cast_shadows; }
	void set_collision_radius(real_t p_radius);
	real_t get_collision_radius() const { return collision_radius; }
	void set_collision_height(real_t p_height);
	real_t get_collision_height() const { return collision_height; }
};

VARIANT_ENUM_CAST(FoliageType::ScaleMode);
VARIANT_ENUM_CAST(FoliageType::WaterPlacement);

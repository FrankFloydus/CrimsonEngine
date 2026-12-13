/**************************************************************************/
/*  crimson_foliage_type.cpp                                             */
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

#include "crimson_foliage_type.h"

#include "core/math/random_pcg.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/packed_scene.h"

void FoliageType::_bind_methods() {
#define BIND_FOLIAGE_PROPERTY(m_type, m_name, m_hint, m_hint_text) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &FoliageType::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &FoliageType::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_text), "set_" #m_name, "get_" #m_name)

	BIND_FOLIAGE_PROPERTY(OBJECT, source, PROPERTY_HINT_RESOURCE_TYPE, "Mesh,PackedScene");
	BIND_FOLIAGE_PROPERTY(PACKED_STRING_ARRAY, tags, PROPERTY_HINT_NONE, "");
	ADD_GROUP("Paint", "");
	BIND_FOLIAGE_PROPERTY(FLOAT, density, PROPERTY_HINT_RANGE, String::utf8("0,1000,0.1,or_greater,suffix:/100m²"));
	BIND_FOLIAGE_PROPERTY(FLOAT, erase_density, PROPERTY_HINT_RANGE, String::utf8("0,1000,0.1,or_greater,suffix:/100m²"));
	BIND_FOLIAGE_PROPERTY(FLOAT, min_spacing, PROPERTY_HINT_RANGE, "0,50,0.01,or_greater,suffix:m");

	ADD_GROUP("Placement Filters", "");
	BIND_FOLIAGE_PROPERTY(VECTOR2, slope_range, PROPERTY_HINT_RANGE, "0,90,0.1,degrees");
	BIND_FOLIAGE_PROPERTY(VECTOR2, elevation_range, PROPERTY_HINT_RANGE, "-1000,1000,0.01,or_less,or_greater,suffix:m");
	BIND_FOLIAGE_PROPERTY(INT, required_paint_layer, PROPERTY_HINT_RANGE, "-1,3,1,prefer_slider");
	BIND_FOLIAGE_PROPERTY(FLOAT, min_layer_weight, PROPERTY_HINT_RANGE, "0,1,0.01");
	BIND_FOLIAGE_PROPERTY(INT, excluded_paint_layer, PROPERTY_HINT_RANGE, "-1,3,1,prefer_slider");
	BIND_FOLIAGE_PROPERTY(FLOAT, max_excluded_layer_weight, PROPERTY_HINT_RANGE, "0,1,0.01");
	BIND_FOLIAGE_PROPERTY(INT, water_placement, PROPERTY_HINT_ENUM, "Anywhere,Above Water,Below Water");
	BIND_FOLIAGE_PROPERTY(FLOAT, support_max_drop, PROPERTY_HINT_RANGE, "0,5,0.01,or_greater,suffix:m");

	ADD_GROUP("Variation", "");
	BIND_FOLIAGE_PROPERTY(INT, scale_mode, PROPERTY_HINT_ENUM, "Uniform,Free,Lock XY,Lock XZ,Lock YZ");
	BIND_FOLIAGE_PROPERTY(VECTOR3, scale_min, PROPERTY_HINT_RANGE, "0.001,4,0.001,or_greater");
	BIND_FOLIAGE_PROPERTY(VECTOR3, scale_max, PROPERTY_HINT_RANGE, "0.001,4,0.001,or_greater");
	BIND_FOLIAGE_PROPERTY(BOOL, random_yaw_enabled, PROPERTY_HINT_NONE, "");
	BIND_FOLIAGE_PROPERTY(VECTOR2, yaw_range, PROPERTY_HINT_RANGE, "-360,360,0.1,degrees");
	BIND_FOLIAGE_PROPERTY(VECTOR2, pitch_range, PROPERTY_HINT_RANGE, "-360,360,0.1,degrees");
	BIND_FOLIAGE_PROPERTY(VECTOR2, roll_range, PROPERTY_HINT_RANGE, "-360,360,0.1,degrees");
	BIND_FOLIAGE_PROPERTY(VECTOR2, height_offset, PROPERTY_HINT_RANGE, "-10,10,0.01,or_less,or_greater,suffix:m");
	BIND_FOLIAGE_PROPERTY(BOOL, align_to_normal, PROPERTY_HINT_NONE, "");
	BIND_FOLIAGE_PROPERTY(FLOAT, align_max_angle, PROPERTY_HINT_RANGE, "0,90,0.1,degrees");
	BIND_FOLIAGE_PROPERTY(BOOL, auto_ground_contact, PROPERTY_HINT_NONE, "");

	ADD_GROUP("Rendering", "");
	BIND_FOLIAGE_PROPERTY(FLOAT, cull_distance, PROPERTY_HINT_RANGE, "0,1000,1,or_greater,suffix:m");
	BIND_FOLIAGE_PROPERTY(FLOAT, lod_bias, PROPERTY_HINT_RANGE, "0.01,4,0.01,or_greater");
	BIND_FOLIAGE_PROPERTY(BOOL, cast_shadows, PROPERTY_HINT_NONE, "");

	ADD_GROUP("Collision", "");
	BIND_FOLIAGE_PROPERTY(FLOAT, collision_radius, PROPERTY_HINT_RANGE, "0,10,0.01,or_greater,suffix:m");
	BIND_FOLIAGE_PROPERTY(FLOAT, collision_height, PROPERTY_HINT_RANGE, "0.01,30,0.01,or_greater,suffix:m");

#undef BIND_FOLIAGE_PROPERTY

	// Older callers set these fields to replace a rotation range outright.
	ClassDB::bind_method(D_METHOD("set_random_yaw", "enabled"), &FoliageType::set_random_yaw);
	ClassDB::bind_method(D_METHOD("get_random_yaw"), &FoliageType::get_random_yaw);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "random_yaw", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "set_random_yaw", "get_random_yaw");
	ClassDB::bind_method(D_METHOD("set_random_pitch", "degrees"), &FoliageType::set_random_pitch);
	ClassDB::bind_method(D_METHOD("get_random_pitch"), &FoliageType::get_random_pitch);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "random_pitch", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "set_random_pitch", "get_random_pitch");

	ClassDB::bind_method(D_METHOD("get_bounds"), &FoliageType::get_bounds);
	ClassDB::bind_method(D_METHOD("get_contact_point"), &FoliageType::get_contact_point);
	ClassDB::bind_method(D_METHOD("make_transform", "ground_point", "normal", "seed"), &FoliageType::make_transform);

	BIND_ENUM_CONSTANT(SCALE_UNIFORM);
	BIND_ENUM_CONSTANT(SCALE_FREE);
	BIND_ENUM_CONSTANT(SCALE_LOCK_XY);
	BIND_ENUM_CONSTANT(SCALE_LOCK_XZ);
	BIND_ENUM_CONSTANT(SCALE_LOCK_YZ);

	BIND_ENUM_CONSTANT(WATER_ANY);
	BIND_ENUM_CONSTANT(WATER_ABOVE);
	BIND_ENUM_CONSTANT(WATER_BELOW);
}

void FoliageType::_set_scalar(real_t &r_value, real_t p_value, real_t p_min, real_t p_max) {
	ERR_FAIL_COND(!Math::is_finite(p_value));
	_set_value(r_value, CLAMP(p_value, p_min, p_max));
}

void FoliageType::_set_range(Vector2 &r_range, const Vector2 &p_range, real_t p_min, real_t p_max) {
	ERR_FAIL_COND(!p_range.is_finite());
	// Preserve the two authored inputs so either bound can be edited first.
	_set_value(r_range, Vector2(CLAMP(p_range.x, p_min, p_max), CLAMP(p_range.y, p_min, p_max)));
}

void FoliageType::_set_scale(Vector3 &r_scale, const Vector3 &p_scale) {
	ERR_FAIL_COND(!p_scale.is_finite());
	_set_value(r_scale, p_scale.max(Vector3(0.001, 0.001, 0.001)).min(Vector3(1000, 1000, 1000)));
}

void FoliageType::set_density(real_t p_value) {
	_set_scalar(density, p_value, 0, 1000000);
}

void FoliageType::set_erase_density(real_t p_value) {
	_set_scalar(erase_density, p_value, 0, 1000000);
}

void FoliageType::set_min_spacing(real_t p_value) {
	_set_scalar(min_spacing, p_value, 0, 10000);
}

void FoliageType::set_slope_range(const Vector2 &p_range) {
	_set_range(slope_range, p_range, 0, 90);
}

void FoliageType::set_elevation_range(const Vector2 &p_range) {
	_set_range(elevation_range, p_range, -1000000, 1000000);
}

void FoliageType::set_required_paint_layer(int p_layer) {
	_set_value(required_paint_layer, CLAMP(p_layer, -1, 3));
}

void FoliageType::set_min_layer_weight(real_t p_weight) {
	_set_scalar(min_layer_weight, p_weight, 0, 1);
}

void FoliageType::set_excluded_paint_layer(int p_layer) {
	_set_value(excluded_paint_layer, CLAMP(p_layer, -1, 3));
}

void FoliageType::set_max_excluded_layer_weight(real_t p_weight) {
	_set_scalar(max_excluded_layer_weight, p_weight, 0, 1);
}

void FoliageType::set_water_placement(WaterPlacement p_placement) {
	ERR_FAIL_INDEX(p_placement, WATER_BELOW + 1);
	_set_value(water_placement, p_placement);
}

void FoliageType::set_support_max_drop(real_t p_value) {
	_set_scalar(support_max_drop, p_value, 0, 1000);
}

void FoliageType::set_align_max_angle(real_t p_angle) {
	_set_scalar(align_max_angle, p_angle, 0, 90);
}

void FoliageType::set_random_yaw(bool p_yaw) {
	const Vector2 next = p_yaw ? Vector2(0, 360) : Vector2();
	if (!random_yaw_enabled || yaw_range != next) {
		random_yaw_enabled = true;
		yaw_range = next;
		emit_changed();
	}
}

void FoliageType::set_random_pitch(real_t p_pitch) {
	ERR_FAIL_COND(!Math::is_finite(p_pitch));
	const real_t degrees = CLAMP(p_pitch, 0, 90);
	set_pitch_range(Vector2(-degrees, degrees));
}

real_t FoliageType::get_random_pitch() const {
	return MAX(Math::abs(pitch_range.x), Math::abs(pitch_range.y));
}

void FoliageType::set_yaw_range(const Vector2 &p_range) {
	_set_range(yaw_range, p_range, -360, 360);
}

void FoliageType::set_pitch_range(const Vector2 &p_range) {
	_set_range(pitch_range, p_range, -360, 360);
}

void FoliageType::set_roll_range(const Vector2 &p_range) {
	_set_range(roll_range, p_range, -360, 360);
}

void FoliageType::set_scale_mode(ScaleMode p_mode) {
	ERR_FAIL_INDEX(p_mode, SCALE_LOCK_YZ + 1);
	_set_value(scale_mode, p_mode);
}

void FoliageType::set_height_offset(const Vector2 &p_offset) {
	_set_range(height_offset, p_offset, -10000, 10000);
}

void FoliageType::set_cull_distance(real_t p_distance) {
	_set_scalar(cull_distance, p_distance, 0, 1000000);
}

void FoliageType::set_lod_bias(real_t p_bias) {
	_set_scalar(lod_bias, p_bias, 0.01, 100);
}

void FoliageType::set_collision_radius(real_t p_radius) {
	_set_scalar(collision_radius, p_radius, 0, 1000);
}

void FoliageType::set_collision_height(real_t p_height) {
	_set_scalar(collision_height, p_height, 0.01, 1000);
}

void FoliageType::set_source(const Ref<Resource> &p_source) {
	ERR_FAIL_COND(p_source.is_valid() && !Object::cast_to<Mesh>(p_source.ptr()) && !Object::cast_to<PackedScene>(p_source.ptr()));
	if (source == p_source) {
		return;
	}
	const Callable changed = callable_mp(this, &FoliageType::_source_changed);
	if (source.is_valid()) {
		source->disconnect_changed(changed);
	}
	source = p_source;
	if (source.is_valid()) {
		source->connect_changed(changed);
	}
	_source_changed();
}

void FoliageType::_source_changed() {
	visual_cache_dirty = true;
	ground_contact_dirty = true;
	emit_changed();
}

void FoliageType::_collect_visual_parts(Node *p_node, const Transform3D &p_parent, bool p_parent_visible, CatalogueTreeKind p_tree_kind) const {
	Transform3D transform;
	bool visible = true;
	const Dictionary extras = p_node->get_meta(SNAME("extras"), Dictionary());
	if (extras.has("category")) {
		p_tree_kind = CatalogueTreeKind::NONE;
		if (String(extras["category"]) == "trees") {
			const String preset = extras.get("preset", "");
			const bool is_palm = preset == "palm" || preset == "latan-fan-palm" || preset == "white-elephant-fan-palm";
			p_tree_kind = is_palm ? CatalogueTreeKind::PALM : CatalogueTreeKind::TREE;
		}
	}
	if (const Node3D *spatial = Object::cast_to<Node3D>(p_node)) {
		transform = spatial->is_set_as_top_level() ? spatial->get_transform() : p_parent * spatial->get_transform();
		visible = p_parent_visible && spatial->is_visible();
	}
	if (visible && transform.is_finite()) {
		if (const MeshInstance3D *instance = Object::cast_to<MeshInstance3D>(p_node)) {
			Ref<Mesh> mesh = instance->get_mesh();
			if (mesh.is_valid() && mesh->get_surface_count() > 0) {
				Ref<Mesh> override_mesh;
				for (int i = 0; i < instance->get_surface_override_material_count(); i++) {
					const Ref<Material> material = instance->get_surface_override_material(i);
					if (material.is_null()) {
						continue;
					}
					if (override_mesh.is_null()) {
						override_mesh = mesh->duplicate();
						ERR_FAIL_COND(override_mesh.is_null());
					}
					override_mesh->surface_set_material(i, material);
				}
				if (override_mesh.is_valid()) {
					mesh = override_mesh;
				}
				// The batch renderer has no access to the source scene's node metadata.
				TreeWindMode tree_wind_mode = TREE_WIND_GENERIC;
				if (p_tree_kind != CatalogueTreeKind::NONE) {
					const String role = extras.get("role", "");
					const bool is_palm = p_tree_kind == CatalogueTreeKind::PALM;
					if (role == "bark") {
						tree_wind_mode = is_palm ? TREE_WIND_PALM_TRUNK : TREE_WIND_RIGID_WOOD;
					} else if (role == "foliage" || role == "accents" || role == "seeds") {
						tree_wind_mode = is_palm ? TREE_WIND_PALM_CROWN : TREE_WIND_FLEXIBLE_CROWN;
					}
				}
				const int explicit_mode = instance->get_meta(SNAME("_crimson_catalogue_tree_wind"), tree_wind_mode);
				if (explicit_mode >= TREE_WIND_GENERIC && explicit_mode <= TREE_WIND_PALM_CROWN) {
					tree_wind_mode = TreeWindMode(explicit_mode);
				}
				visual_parts.push_back({ mesh, transform, instance->get_material_override(), instance->get_material_overlay(), RSE::ShadowCastingSetting(instance->get_cast_shadows_setting()), instance->get_extra_cull_margin(), tree_wind_mode });
			}
		}
	}
	for (int i = 0; i < p_node->get_child_count(); i++) {
		_collect_visual_parts(p_node->get_child(i), transform, visible, p_tree_kind);
	}
}

void FoliageType::_resolve_visual_parts() const {
	if (!visual_cache_dirty) {
		return;
	}
	visual_cache_dirty = false;
	visual_parts.clear();
	bounds = AABB();

	const Ref<Mesh> mesh = source;
	if (mesh.is_valid() && mesh->get_surface_count() > 0) {
		visual_parts.push_back({ mesh, Transform3D(), Ref<Material>(), Ref<Material>() });
	} else {
		const Ref<PackedScene> scene = source;
		if (scene.is_valid() && scene->can_instantiate()) {
			Node *root = scene->instantiate();
			if (root) {
				_collect_visual_parts(root, Transform3D(), true, CatalogueTreeKind::NONE);
				memdelete(root);
			}
		}
	}
	if (visual_parts.is_empty()) {
		return;
	}
	bounds = visual_parts[0].transform.xform(visual_parts[0].mesh->get_aabb());
	for (int i = 1; i < visual_parts.size(); i++) {
		const VisualPart &part = visual_parts[i];
		bounds.merge_with(part.transform.xform(part.mesh->get_aabb()));
	}
}

void FoliageType::_resolve_ground_contact() const {
	_resolve_visual_parts();
	if (!ground_contact_dirty) {
		return;
	}
	ground_contact_dirty = false;
	contact_point = Vector3();
	support_points.clear();
	if (visual_parts.is_empty()) {
		return;
	}

	// Get the footprint from the base geometry. A whole-tree AABB centers on the
	// canopy, which can be offset from the trunk in imported meshes.
	const real_t base_band = CLAMP(bounds.size.y * real_t(0.015), real_t(0.005), real_t(0.12));
	real_t lowest_y = real_t(Math::INF);
	Vector<Vector3> base_vertices;
	for (const VisualPart &part : visual_parts) {
		const Ref<ArrayMesh> array_mesh = part.mesh;
		const AABB part_bounds = part.transform.xform(part.mesh->get_aabb());
		if (array_mesh.is_valid() && part_bounds.is_finite() && part_bounds.position.y > lowest_y + base_band + CMP_EPSILON) {
			// A static part wholly above the footprint cannot contribute. Avoid
			// synchronously reading its vertex and index buffers from the renderer.
			bool static_bounds = true;
			for (int surface = 0; surface < array_mesh->get_surface_count(); surface++) {
				if (array_mesh->surface_get_format(surface) & Mesh::ARRAY_FLAG_USE_DYNAMIC_UPDATE) {
					static_bounds = false;
					break;
				}
			}
			if (static_bounds) {
				continue;
			}
		}
		for (int i = 0; i < part.mesh->get_surface_count(); i++) {
			const Array arrays = part.mesh->surface_get_arrays(i);
			if (arrays.size() <= Mesh::ARRAY_VERTEX || arrays[Mesh::ARRAY_VERTEX].get_type() != Variant::PACKED_VECTOR3_ARRAY) {
				continue;
			}
			const PackedVector3Array vertices = arrays[Mesh::ARRAY_VERTEX];
			for (const Vector3 &vertex : vertices) {
				const Vector3 point = part.transform.xform(vertex);
				if (!point.is_finite() || point.y > lowest_y + base_band) {
					continue;
				}
				if (point.y + base_band < lowest_y) {
					base_vertices.clear();
				}
				lowest_y = MIN(lowest_y, point.y);
				base_vertices.push_back(point);
			}
		}
	}

	Vector2 footprint_min(bounds.position.x, bounds.position.z);
	Vector2 footprint_max(bounds.get_end().x, bounds.get_end().z);
	if (base_vertices.is_empty()) {
		lowest_y = bounds.position.y;
	} else {
		footprint_min = Vector2(real_t(Math::INF), real_t(Math::INF));
		footprint_max = Vector2(-real_t(Math::INF), -real_t(Math::INF));
		for (const Vector3 &point : base_vertices) {
			if (point.y <= lowest_y + base_band) {
				const Vector2 footprint_point(point.x, point.z);
				footprint_min = footprint_min.min(footprint_point);
				footprint_max = footprint_max.max(footprint_point);
			}
		}
	}
	const Vector2 center = (footprint_min + footprint_max) * 0.5;
	contact_point = Vector3(center.x, lowest_y, center.y);

	// Keep support probes inside the rim to avoid rejecting assets with a bevel.
	const Vector2 half_extent = (footprint_max - footprint_min) * 0.325;
	support_points.push_back(Vector3(center.x - half_extent.x, lowest_y, center.y - half_extent.y));
	support_points.push_back(Vector3(center.x + half_extent.x, lowest_y, center.y - half_extent.y));
	support_points.push_back(Vector3(center.x - half_extent.x, lowest_y, center.y + half_extent.y));
	support_points.push_back(Vector3(center.x + half_extent.x, lowest_y, center.y + half_extent.y));
}

const Vector<FoliageType::VisualPart> &FoliageType::get_visual_parts() const {
	_resolve_visual_parts();
	return visual_parts;
}

AABB FoliageType::get_bounds() const {
	_resolve_visual_parts();
	return bounds;
}

Vector3 FoliageType::get_contact_point() const {
	if (!auto_ground_contact) {
		return Vector3();
	}
	_resolve_ground_contact();
	return contact_point;
}

const Vector<Vector3> &FoliageType::get_support_points() const {
	_resolve_ground_contact();
	return support_points;
}

Transform3D FoliageType::make_transform(const Vector3 &p_ground_point, const Vector3 &p_normal, uint32_t p_seed) const {
	RandomPCG random(p_seed);
	// Keep the original draw order so existing placement seeds retain their transforms.
	const real_t yaw_sample = random.randf();
	const real_t pitch_sample = random.randf();
	const real_t height_sample = random.randf();
	const real_t x_scale = random.randf();
	const real_t y_scale = random.randf();
	const real_t z_scale = random.randf();
	real_t yaw = 0;
	if (random_yaw_enabled) {
		yaw = yaw_range == Vector2(0, 360) ? yaw_sample * real_t(Math::TAU) : Math::deg_to_rad(Math::lerp(yaw_range.x, yaw_range.y, yaw_sample));
	}
	const real_t pitch = Math::deg_to_rad(Math::lerp(pitch_range.x, pitch_range.y, pitch_sample));
	const real_t offset = Math::lerp(height_offset.x, height_offset.y, height_sample);

	Vector3 scale_fractions(x_scale, y_scale, z_scale);
	switch (scale_mode) {
		case SCALE_UNIFORM:
		case SCALE_FREE:
			break;
		case SCALE_LOCK_XY:
			scale_fractions.y = x_scale;
			break;
		case SCALE_LOCK_XZ:
			scale_fractions.z = x_scale;
			break;
		case SCALE_LOCK_YZ:
			scale_fractions.z = y_scale;
			break;
	}
	const Vector3 scale = scale_mode == SCALE_UNIFORM ? Vector3(1, 1, 1) * Math::lerp(scale_min.x, scale_max.x, x_scale) : scale_min + (scale_max - scale_min) * scale_fractions;

	Basis orientation = Basis(Vector3::UP, yaw) * Basis(Vector3::RIGHT, pitch);
	if (roll_range != Vector2()) {
		const real_t roll = Math::deg_to_rad(Math::lerp(roll_range.x, roll_range.y, random.randf()));
		orientation = orientation * Basis(Vector3::BACK, roll);
	}
	if (align_to_normal && align_max_angle > 0 && p_normal.is_finite()) {
		const Vector3 normal = p_normal.normalized();
		const Vector3 axis = Vector3::UP.cross(normal);
		if (axis.length_squared() > CMP_EPSILON2) {
			const real_t angle = MIN(Math::atan2(axis.length(), normal.y), Math::deg_to_rad(align_max_angle));
			orientation = Basis(axis.normalized(), angle) * orientation;
		}
	}
	const Basis basis = orientation * Basis::from_scale(scale);
	const Vector3 origin = p_ground_point + orientation.get_column(1) * offset - basis.xform(get_contact_point());
	return Transform3D(basis, origin);
}

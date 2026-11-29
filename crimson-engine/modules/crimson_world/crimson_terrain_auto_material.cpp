/**************************************************************************/
/*  crimson_terrain_auto_material.cpp                                     */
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

#include "crimson_terrain_auto_material.h"

#include "core/object/callable_mp.h"
#include "core/object/class_db.h"

void CrimsonTerrainAutoMaterial::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_base_material", "material"), &CrimsonTerrainAutoMaterial::set_base_material);
	ClassDB::bind_method(D_METHOD("get_base_material"), &CrimsonTerrainAutoMaterial::get_base_material);
	ClassDB::bind_method(D_METHOD("set_rock_material", "material"), &CrimsonTerrainAutoMaterial::set_rock_material);
	ClassDB::bind_method(D_METHOD("get_rock_material"), &CrimsonTerrainAutoMaterial::get_rock_material);
	ClassDB::bind_method(D_METHOD("set_mud_material", "material"), &CrimsonTerrainAutoMaterial::set_mud_material);
	ClassDB::bind_method(D_METHOD("get_mud_material"), &CrimsonTerrainAutoMaterial::get_mud_material);
	ClassDB::bind_method(D_METHOD("set_ground_cover_material", "material"), &CrimsonTerrainAutoMaterial::set_ground_cover_material);
	ClassDB::bind_method(D_METHOD("get_ground_cover_material"), &CrimsonTerrainAutoMaterial::get_ground_cover_material);

	ClassDB::bind_method(D_METHOD("set_slope_degrees", "degrees"), &CrimsonTerrainAutoMaterial::set_slope_degrees);
	ClassDB::bind_method(D_METHOD("get_slope_degrees"), &CrimsonTerrainAutoMaterial::get_slope_degrees);
	ClassDB::bind_method(D_METHOD("set_rock_elevation_enabled", "enabled"), &CrimsonTerrainAutoMaterial::set_rock_elevation_enabled);
	ClassDB::bind_method(D_METHOD("is_rock_elevation_enabled"), &CrimsonTerrainAutoMaterial::is_rock_elevation_enabled);
	ClassDB::bind_method(D_METHOD("set_rock_elevation", "elevation"), &CrimsonTerrainAutoMaterial::set_rock_elevation);
	ClassDB::bind_method(D_METHOD("get_rock_elevation"), &CrimsonTerrainAutoMaterial::get_rock_elevation);
	ClassDB::bind_method(D_METHOD("set_shore_height", "height"), &CrimsonTerrainAutoMaterial::set_shore_height);
	ClassDB::bind_method(D_METHOD("get_shore_height"), &CrimsonTerrainAutoMaterial::get_shore_height);

	ClassDB::bind_method(D_METHOD("set_ground_cover_amount", "amount"), &CrimsonTerrainAutoMaterial::set_ground_cover_amount);
	ClassDB::bind_method(D_METHOD("get_ground_cover_amount"), &CrimsonTerrainAutoMaterial::get_ground_cover_amount);
	ClassDB::bind_method(D_METHOD("set_pattern_scale", "scale"), &CrimsonTerrainAutoMaterial::set_pattern_scale);
	ClassDB::bind_method(D_METHOD("get_pattern_scale"), &CrimsonTerrainAutoMaterial::get_pattern_scale);
	ClassDB::bind_method(D_METHOD("set_transition_breakup", "amount"), &CrimsonTerrainAutoMaterial::set_transition_breakup);
	ClassDB::bind_method(D_METHOD("get_transition_breakup"), &CrimsonTerrainAutoMaterial::get_transition_breakup);
	ClassDB::bind_method(D_METHOD("set_macro_variation", "amount"), &CrimsonTerrainAutoMaterial::set_macro_variation);
	ClassDB::bind_method(D_METHOD("get_macro_variation"), &CrimsonTerrainAutoMaterial::get_macro_variation);
	ClassDB::bind_method(D_METHOD("set_far_blend", "distances"), &CrimsonTerrainAutoMaterial::set_far_blend);
	ClassDB::bind_method(D_METHOD("get_far_blend"), &CrimsonTerrainAutoMaterial::get_far_blend);
	ClassDB::bind_method(D_METHOD("set_height_blend", "amount"), &CrimsonTerrainAutoMaterial::set_height_blend);
	ClassDB::bind_method(D_METHOD("get_height_blend"), &CrimsonTerrainAutoMaterial::get_height_blend);

	ADD_GROUP("Surface Materials", "");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "base_material", PROPERTY_HINT_RESOURCE_TYPE, "LegacySpecularMaterial3D"), "set_base_material", "get_base_material");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "rock_material", PROPERTY_HINT_RESOURCE_TYPE, "LegacySpecularMaterial3D"), "set_rock_material", "get_rock_material");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "mud_material", PROPERTY_HINT_RESOURCE_TYPE, "LegacySpecularMaterial3D"), "set_mud_material", "get_mud_material");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "ground_cover_material", PROPERTY_HINT_RESOURCE_TYPE, "LegacySpecularMaterial3D"), "set_ground_cover_material", "get_ground_cover_material");

	ADD_GROUP("Placement", "");
	ADD_SUBGROUP("Cliff Rock", "");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "slope_degrees", PROPERTY_HINT_RANGE, "0,90,0.1,suffix:°"), "set_slope_degrees", "get_slope_degrees");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "rock_elevation_enabled"), "set_rock_elevation_enabled", "is_rock_elevation_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "rock_elevation", PROPERTY_HINT_RANGE, "-10000,10000,0.1,or_less,or_greater,suffix:m"), "set_rock_elevation", "get_rock_elevation");
	ADD_SUBGROUP("Shore Mud", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shore_height", PROPERTY_HINT_RANGE, "0,10,0.1,or_greater,suffix:m"), "set_shore_height", "get_shore_height");
	ADD_SUBGROUP("Ground Cover", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "ground_cover_amount", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_ground_cover_amount", "get_ground_cover_amount");

	ADD_GROUP("Blending", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "pattern_scale", PROPERTY_HINT_RANGE, "1,1000,0.5,or_greater,suffix:m"), "set_pattern_scale", "get_pattern_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "transition_breakup", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_transition_breakup", "get_transition_breakup");
	ADD_SUBGROUP("Advanced", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "macro_variation", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_macro_variation", "get_macro_variation");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "height_blend", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_height_blend", "get_height_blend");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "far_blend", PROPERTY_HINT_RANGE, "0,1000,1,or_greater,suffix:m"), "set_far_blend", "get_far_blend");
}

void CrimsonTerrainAutoMaterial::_validate_property(PropertyInfo &p_property) const {
	const StringName property = p_property.name;
	const bool hidden = (rock_material.is_null() && (property == SNAME("slope_degrees") || property == SNAME("rock_elevation_enabled"))) ||
			(property == SNAME("rock_elevation") && (rock_material.is_null() || !rock_elevation_enabled)) ||
			(property == SNAME("shore_height") && mud_material.is_null()) ||
			(property == SNAME("ground_cover_amount") && ground_cover_material.is_null());
	if (hidden) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

void CrimsonTerrainAutoMaterial::_set_material(Ref<LegacySpecularMaterial3D> &r_slot, const Ref<LegacySpecularMaterial3D> &p_material) {
	if (r_slot == p_material) {
		return;
	}
	const bool update_inspector = &r_slot != &base_material && r_slot.is_valid() != p_material.is_valid();
	const Callable changed = callable_mp(static_cast<Resource *>(this), &Resource::emit_changed);
	if (r_slot.is_valid()) {
		r_slot->disconnect_changed(changed);
	}
	r_slot = p_material;
	if (r_slot.is_valid()) {
		r_slot->connect_changed(changed, CONNECT_REFERENCE_COUNTED);
	}
	if (update_inspector) {
		notify_property_list_changed();
	}
	emit_changed();
}

void CrimsonTerrainAutoMaterial::_set_scalar(real_t &r_setting, real_t p_value, real_t p_min, real_t p_max) {
	ERR_FAIL_COND(!Math::is_finite(p_value));
	const real_t value = CLAMP(p_value, p_min, p_max);
	if (value != r_setting) {
		r_setting = value;
		emit_changed();
	}
}

void CrimsonTerrainAutoMaterial::set_base_material(const Ref<LegacySpecularMaterial3D> &p_material) {
	_set_material(base_material, p_material);
}

void CrimsonTerrainAutoMaterial::set_rock_material(const Ref<LegacySpecularMaterial3D> &p_material) {
	_set_material(rock_material, p_material);
}

void CrimsonTerrainAutoMaterial::set_mud_material(const Ref<LegacySpecularMaterial3D> &p_material) {
	_set_material(mud_material, p_material);
}

void CrimsonTerrainAutoMaterial::set_ground_cover_material(const Ref<LegacySpecularMaterial3D> &p_material) {
	_set_material(ground_cover_material, p_material);
}

void CrimsonTerrainAutoMaterial::set_slope_degrees(Vector2 p_degrees) {
	ERR_FAIL_COND(!p_degrees.is_finite());
	const Vector2 degrees(CLAMP(MIN(p_degrees.x, p_degrees.y), real_t(0), real_t(90)),
			CLAMP(MAX(p_degrees.x, p_degrees.y), real_t(0), real_t(90)));
	if (slope_degrees != degrees) {
		slope_degrees = degrees;
		emit_changed();
	}
}

void CrimsonTerrainAutoMaterial::set_rock_elevation_enabled(bool p_enabled) {
	if (rock_elevation_enabled != p_enabled) {
		rock_elevation_enabled = p_enabled;
		notify_property_list_changed();
		emit_changed();
	}
}

void CrimsonTerrainAutoMaterial::set_rock_elevation(Vector2 p_elevation) {
	ERR_FAIL_COND(!p_elevation.is_finite());
	const Vector2 elevation(MIN(p_elevation.x, p_elevation.y), MAX(p_elevation.x, p_elevation.y));
	if (rock_elevation != elevation) {
		rock_elevation = elevation;
		emit_changed();
	}
}

void CrimsonTerrainAutoMaterial::set_shore_height(real_t p_height) {
	ERR_FAIL_COND(!Math::is_finite(p_height) || p_height < 0.0);
	if (shore_height != p_height) {
		shore_height = p_height;
		emit_changed();
	}
}

void CrimsonTerrainAutoMaterial::set_ground_cover_amount(real_t p_amount) {
	_set_scalar(ground_cover_amount, p_amount, 0.0, 1.0);
}

void CrimsonTerrainAutoMaterial::set_pattern_scale(real_t p_scale) {
	_set_scalar(pattern_scale, p_scale, 1.0, 10000.0);
}

void CrimsonTerrainAutoMaterial::set_transition_breakup(real_t p_amount) {
	_set_scalar(transition_breakup, p_amount, 0.0, 1.0);
}

void CrimsonTerrainAutoMaterial::set_macro_variation(real_t p_amount) {
	_set_scalar(macro_variation, p_amount, 0.0, 1.0);
}

void CrimsonTerrainAutoMaterial::set_far_blend(Vector2 p_distances) {
	ERR_FAIL_COND(!p_distances.is_finite());
	const Vector2 distances(MAX(real_t(0), MIN(p_distances.x, p_distances.y)),
			MAX(real_t(0), MAX(p_distances.x, p_distances.y)));
	if (far_blend != distances) {
		far_blend = distances;
		emit_changed();
	}
}

void CrimsonTerrainAutoMaterial::set_height_blend(real_t p_amount) {
	_set_scalar(height_blend, p_amount, 0.0, 1.0);
}

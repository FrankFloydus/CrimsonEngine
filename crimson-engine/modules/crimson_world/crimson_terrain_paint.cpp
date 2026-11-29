/**************************************************************************/
/*  crimson_terrain_paint.cpp                                             */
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

#include "crimson_terrain.h"
#include "crimson_terrain_ground_material.h"

#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "scene/resources/3d/legacy_specular_material_3d.h"
#include "scene/resources/shader.h"

namespace {
Ref<LegacySpecularMaterial3D> legacy_ground_material(const Ref<Texture2D> &p_texture) {
	if (p_texture.is_null()) {
		return Ref<LegacySpecularMaterial3D>();
	}
	Ref<LegacySpecularMaterial3D> material;
	material.instantiate();
	material->set_name(p_texture->get_name().is_empty() ? p_texture->get_path().get_file().get_basename() : p_texture->get_name());
	material->set_albedo_texture(p_texture);
	material->set_uv1_scale(Vector3(0.4, 0.4, 0.4));
	material->set_uv1_triplanar(true);
	material->set_specular_enabled(false);
	material->set_meta(SNAME("crimson_legacy_ground_texture"), true);
	return material;
}

void set_named_paint_metadata(const Ref<ShaderMaterial> &p_material, const Dictionary &p_targets) {
	const StringName key = SNAME("crimson_ground_named_materials");
	if (!p_targets.is_empty()) {
		p_material->set_meta(key, p_targets);
	} else if (p_material->has_meta(key)) {
		p_material->remove_meta(key);
	}
}
} // namespace

void CrimsonTerrain::_bind_terrain_paint_methods() {
	ClassDB::bind_method(D_METHOD("get_paint_weights"), &CrimsonTerrain::get_paint_weights);
	ClassDB::bind_method(D_METHOD("build_region_paint", "layer", "rules"), &CrimsonTerrain::build_region_paint);
	ClassDB::bind_method(D_METHOD("set_paint_weights", "weights"), &CrimsonTerrain::set_paint_weights);
	ClassDB::bind_method(D_METHOD("get_paint_target_keys"), &CrimsonTerrain::get_paint_target_keys);
	ClassDB::bind_method(D_METHOD("get_visible_paint_target_keys"), &CrimsonTerrain::get_visible_paint_target_keys);
	ClassDB::bind_method(D_METHOD("get_paint_target_display"), &CrimsonTerrain::get_paint_target_display);
	ClassDB::bind_method(D_METHOD("set_paint_target_display", "display"), &CrimsonTerrain::set_paint_target_display);
	ClassDB::bind_method(D_METHOD("is_paint_target_used", "target"), &CrimsonTerrain::is_paint_target_used);
	ClassDB::bind_method(D_METHOD("get_paint_target_material", "layer"), &CrimsonTerrain::get_paint_target_material);
	ClassDB::bind_method(D_METHOD("set_paint_target_material", "layer", "material"), &CrimsonTerrain::set_paint_target_material);
	ClassDB::bind_method(D_METHOD("get_paint_target_hardness", "layer"), &CrimsonTerrain::get_paint_target_hardness);
	ClassDB::bind_method(D_METHOD("set_paint_target_hardness", "layer", "hardness"), &CrimsonTerrain::set_paint_target_hardness);
	ClassDB::bind_method(D_METHOD("_get_named_paint_target_hardness"), &CrimsonTerrain::_get_named_paint_target_hardness);
	ClassDB::bind_method(D_METHOD("_set_named_paint_target_hardness", "hardness"), &CrimsonTerrain::_set_named_paint_target_hardness);
	ClassDB::bind_method(D_METHOD("_get_named_paint_materials"), &CrimsonTerrain::_get_named_paint_materials);
	ClassDB::bind_method(D_METHOD("_set_named_paint_materials", "materials"), &CrimsonTerrain::_set_named_paint_materials);
	ClassDB::bind_method(D_METHOD("_get_named_paint_material_order"), &CrimsonTerrain::_get_named_paint_material_order);
	ClassDB::bind_method(D_METHOD("_set_named_paint_material_order", "order"), &CrimsonTerrain::_set_named_paint_material_order);
	ClassDB::bind_method(D_METHOD("_get_imported_paint_target_keys"), &CrimsonTerrain::_get_imported_paint_target_keys);
	ClassDB::bind_method(D_METHOD("_set_imported_paint_target_keys", "targets"), &CrimsonTerrain::_set_imported_paint_target_keys);
	ClassDB::bind_method(D_METHOD("_get_deleted_paint_target_keys"), &CrimsonTerrain::_get_deleted_paint_target_keys);
	ClassDB::bind_method(D_METHOD("_set_deleted_paint_target_keys", "targets"), &CrimsonTerrain::_set_deleted_paint_target_keys);
	ClassDB::bind_method(D_METHOD("get_paint_target_image", "layer"), &CrimsonTerrain::get_paint_target_image);
	ClassDB::bind_method(D_METHOD("get_active_paint_target_image", "layer"), &CrimsonTerrain::get_active_paint_target_image);
	ClassDB::bind_method(D_METHOD("set_paint_target_image", "layer", "weightmap"), &CrimsonTerrain::set_paint_target_image);
	ClassDB::bind_method(D_METHOD("get_paint_target_blend_group", "layer"), &CrimsonTerrain::get_paint_target_blend_group);
	ClassDB::bind_method(D_METHOD("set_paint_target_blend_group", "layer", "group"), &CrimsonTerrain::set_paint_target_blend_group);
	ClassDB::bind_method(D_METHOD("get_paint_target_blend_mode", "layer"), &CrimsonTerrain::get_paint_target_blend_mode);
	ClassDB::bind_method(D_METHOD("set_paint_target_blend_mode", "layer", "mode"), &CrimsonTerrain::set_paint_target_blend_mode);
	ClassDB::bind_method(D_METHOD("get_paint_edit_layer_alpha", "id"), &CrimsonTerrain::get_paint_edit_layer_alpha);
	ClassDB::bind_method(D_METHOD("set_paint_edit_layer_alpha", "id", "alpha"), &CrimsonTerrain::set_paint_edit_layer_alpha);
	ClassDB::bind_method(D_METHOD("is_paint_edit_layer_subtractive", "id", "target"), &CrimsonTerrain::is_paint_edit_layer_subtractive);
	ClassDB::bind_method(D_METHOD("set_paint_edit_layer_subtractive", "id", "target", "enabled"), &CrimsonTerrain::set_paint_edit_layer_subtractive);
	ClassDB::bind_method(D_METHOD("get_paint_edit_layer_input", "id", "target"), &CrimsonTerrain::get_paint_edit_layer_input);
	ClassDB::bind_method(D_METHOD("write_paint_edit_layer_surface", "id", "target", "absolute_surface"), &CrimsonTerrain::write_paint_edit_layer_surface);
	ClassDB::bind_method(D_METHOD("_get_paint_target_blend_modes"), &CrimsonTerrain::_get_paint_target_blend_modes);
	ClassDB::bind_method(D_METHOD("_set_paint_target_blend_modes", "modes"), &CrimsonTerrain::_set_paint_target_blend_modes);
	ClassDB::bind_method(D_METHOD("is_paint_component_allowed", "layer", "component"), &CrimsonTerrain::is_paint_component_allowed);
	ClassDB::bind_method(D_METHOD("set_paint_component_allowed", "layer", "component", "allowed"), &CrimsonTerrain::set_paint_component_allowed);
	ClassDB::bind_method(D_METHOD("apply_paint_brush", "global_hit", "radius", "strength", "falloff", "opacity", "layer"), &CrimsonTerrain::apply_paint_brush);
	ClassDB::bind_method(D_METHOD("get_paint_layer_texture", "layer"), &CrimsonTerrain::get_paint_layer_texture);
	ClassDB::bind_method(D_METHOD("set_paint_layer_texture", "layer", "texture"), &CrimsonTerrain::set_paint_layer_texture);
	ClassDB::bind_method(D_METHOD("_get_paint_layer_textures"), &CrimsonTerrain::_get_paint_layer_textures);
	ClassDB::bind_method(D_METHOD("_set_paint_layer_textures", "textures"), &CrimsonTerrain::_set_paint_layer_textures);
	ClassDB::bind_method(D_METHOD("get_paint_layer_material", "layer"), &CrimsonTerrain::get_paint_layer_material);
	ClassDB::bind_method(D_METHOD("set_paint_layer_material", "layer", "material"), &CrimsonTerrain::set_paint_layer_material);
	ClassDB::bind_method(D_METHOD("_get_paint_layer_materials"), &CrimsonTerrain::_get_paint_layer_materials);
	ClassDB::bind_method(D_METHOD("_set_paint_layer_materials", "materials"), &CrimsonTerrain::_set_paint_layer_materials);
	ClassDB::bind_method(D_METHOD("set_diffuse_gloss_lighting", "shader_include"), &CrimsonTerrain::set_diffuse_gloss_lighting);
	ClassDB::bind_method(D_METHOD("get_diffuse_gloss_lighting"), &CrimsonTerrain::get_diffuse_gloss_lighting);
	ClassDB::bind_method(D_METHOD("set_auto_material_enabled", "enabled"), &CrimsonTerrain::set_auto_material_enabled);
	ClassDB::bind_method(D_METHOD("is_auto_material_enabled"), &CrimsonTerrain::is_auto_material_enabled);
	ClassDB::bind_method(D_METHOD("set_auto_terrain_material", "material"), &CrimsonTerrain::set_auto_terrain_material);
	ClassDB::bind_method(D_METHOD("get_auto_terrain_material"), &CrimsonTerrain::get_auto_terrain_material);
	ClassDB::bind_method(D_METHOD("set_auto_rock_material", "material"), &CrimsonTerrain::set_auto_rock_material);
	ClassDB::bind_method(D_METHOD("get_auto_rock_material"), &CrimsonTerrain::get_auto_rock_material);
	ClassDB::bind_method(D_METHOD("set_auto_mud_material", "material"), &CrimsonTerrain::set_auto_mud_material);
	ClassDB::bind_method(D_METHOD("get_auto_mud_material"), &CrimsonTerrain::get_auto_mud_material);
	ClassDB::bind_method(D_METHOD("set_auto_ground_cover_material", "material"), &CrimsonTerrain::set_auto_ground_cover_material);
	ClassDB::bind_method(D_METHOD("get_auto_ground_cover_material"), &CrimsonTerrain::get_auto_ground_cover_material);
	ClassDB::bind_method(D_METHOD("set_auto_ground_cover_amount", "amount"), &CrimsonTerrain::set_auto_ground_cover_amount);
	ClassDB::bind_method(D_METHOD("get_auto_ground_cover_amount"), &CrimsonTerrain::get_auto_ground_cover_amount);
	ClassDB::bind_method(D_METHOD("set_auto_pattern_scale", "scale"), &CrimsonTerrain::set_auto_pattern_scale);
	ClassDB::bind_method(D_METHOD("get_auto_pattern_scale"), &CrimsonTerrain::get_auto_pattern_scale);
	ClassDB::bind_method(D_METHOD("set_auto_transition_breakup", "amount"), &CrimsonTerrain::set_auto_transition_breakup);
	ClassDB::bind_method(D_METHOD("get_auto_transition_breakup"), &CrimsonTerrain::get_auto_transition_breakup);
	ClassDB::bind_method(D_METHOD("set_auto_macro_variation", "amount"), &CrimsonTerrain::set_auto_macro_variation);
	ClassDB::bind_method(D_METHOD("get_auto_macro_variation"), &CrimsonTerrain::get_auto_macro_variation);
	ClassDB::bind_method(D_METHOD("set_auto_far_blend", "distances"), &CrimsonTerrain::set_auto_far_blend);
	ClassDB::bind_method(D_METHOD("get_auto_far_blend"), &CrimsonTerrain::get_auto_far_blend);
	ClassDB::bind_method(D_METHOD("set_auto_height_blend", "amount"), &CrimsonTerrain::set_auto_height_blend);
	ClassDB::bind_method(D_METHOD("get_auto_height_blend"), &CrimsonTerrain::get_auto_height_blend);
	ClassDB::bind_method(D_METHOD("set_auto_slope_degrees", "degrees"), &CrimsonTerrain::set_auto_slope_degrees);
	ClassDB::bind_method(D_METHOD("get_auto_slope_degrees"), &CrimsonTerrain::get_auto_slope_degrees);
	ClassDB::bind_method(D_METHOD("set_auto_rock_elevation_enabled", "enabled"), &CrimsonTerrain::set_auto_rock_elevation_enabled);
	ClassDB::bind_method(D_METHOD("is_auto_rock_elevation_enabled"), &CrimsonTerrain::is_auto_rock_elevation_enabled);
	ClassDB::bind_method(D_METHOD("set_auto_rock_elevation", "elevation"), &CrimsonTerrain::set_auto_rock_elevation);
	ClassDB::bind_method(D_METHOD("get_auto_rock_elevation"), &CrimsonTerrain::get_auto_rock_elevation);
	ClassDB::bind_method(D_METHOD("set_auto_shore_height", "height"), &CrimsonTerrain::set_auto_shore_height);
	ClassDB::bind_method(D_METHOD("get_auto_shore_height"), &CrimsonTerrain::get_auto_shore_height);

	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "paint_layer_textures", PROPERTY_HINT_ARRAY_TYPE, "Texture2D", PROPERTY_USAGE_NONE), "_set_paint_layer_textures", "_get_paint_layer_textures");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "paint_layer_materials", PROPERTY_HINT_ARRAY_TYPE, "Material", PROPERTY_USAGE_STORAGE), "_set_paint_layer_materials", "_get_paint_layer_materials");
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "named_paint_materials", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_named_paint_materials", "_get_named_paint_materials");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "named_paint_material_order", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_named_paint_material_order", "_get_named_paint_material_order");
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "paint_target_display", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_paint_target_display", "get_paint_target_display");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "imported_paint_target_keys", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_imported_paint_target_keys", "_get_imported_paint_target_keys");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "deleted_paint_target_keys", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_deleted_paint_target_keys", "_get_deleted_paint_target_keys");
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "named_paint_target_hardness", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_named_paint_target_hardness", "_get_named_paint_target_hardness");
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "paint_target_blend_modes", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_paint_target_blend_modes", "_get_paint_target_blend_modes");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "diffuse_gloss_lighting", PROPERTY_HINT_RESOURCE_TYPE, "ShaderInclude", PROPERTY_USAGE_STORAGE), "set_diffuse_gloss_lighting", "get_diffuse_gloss_lighting");
	ADD_GROUP("Auto Material", "auto_");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "auto_terrain_material", PROPERTY_HINT_RESOURCE_TYPE, "CrimsonTerrainAutoMaterial"), "set_auto_terrain_material", "get_auto_terrain_material");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_material_enabled"), "set_auto_material_enabled", "is_auto_material_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "auto_rock_material", PROPERTY_HINT_RESOURCE_TYPE, "LegacySpecularMaterial3D"), "set_auto_rock_material", "get_auto_rock_material");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "auto_mud_material", PROPERTY_HINT_RESOURCE_TYPE, "LegacySpecularMaterial3D"), "set_auto_mud_material", "get_auto_mud_material");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "auto_ground_cover_material", PROPERTY_HINT_RESOURCE_TYPE, "LegacySpecularMaterial3D"), "set_auto_ground_cover_material", "get_auto_ground_cover_material");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "auto_ground_cover_amount", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_auto_ground_cover_amount", "get_auto_ground_cover_amount");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "auto_pattern_scale", PROPERTY_HINT_RANGE, "1,1000,0.5,or_greater,suffix:m"), "set_auto_pattern_scale", "get_auto_pattern_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "auto_transition_breakup", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_auto_transition_breakup", "get_auto_transition_breakup");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "auto_macro_variation", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_auto_macro_variation", "get_auto_macro_variation");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "auto_far_blend", PROPERTY_HINT_RANGE, "0,1000,1,or_greater,suffix:m"), "set_auto_far_blend", "get_auto_far_blend");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "auto_height_blend", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_auto_height_blend", "get_auto_height_blend");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "auto_slope_degrees", PROPERTY_HINT_RANGE, "0,90,0.1,suffix:°"), "set_auto_slope_degrees", "get_auto_slope_degrees");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_rock_elevation_enabled"), "set_auto_rock_elevation_enabled", "is_auto_rock_elevation_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "auto_rock_elevation", PROPERTY_HINT_RANGE, "-10000,10000,0.1,or_less,or_greater,suffix:m"), "set_auto_rock_elevation", "get_auto_rock_elevation");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "auto_shore_height", PROPERTY_HINT_RANGE, "0,10,0.1,or_greater,suffix:m"), "set_auto_shore_height", "get_auto_shore_height");

	ADD_SIGNAL(MethodInfo("paint_layers_changed"));
	ADD_SIGNAL(MethodInfo("terrain_component_residency_changed"));
	ADD_SIGNAL(MethodInfo("ground_material_changed"));
}

TypedArray<Texture2D> CrimsonTerrain::_get_paint_layer_textures() const {
	TypedArray<Texture2D> textures;
	textures.resize(paint_layer_materials.size());
	for (int slot = 0; slot < textures.size(); ++slot) {
		textures[slot] = get_paint_layer_texture(slot);
	}
	return textures;
}

void CrimsonTerrain::_set_paint_layer_textures(const TypedArray<Texture2D> &p_textures) {
	ERR_FAIL_COND(p_textures.size() > PAINT_LAYER_COUNT);
	TypedArray<Material> materials;
	materials.resize(p_textures.size());
	for (int slot = 0; slot < p_textures.size(); ++slot) {
		materials[slot] = legacy_ground_material(p_textures[slot]);
	}
	_set_paint_layer_materials(materials);
}

Ref<Texture2D> CrimsonTerrain::get_paint_layer_texture(int p_layer) const {
	return get_crimson_terrain_material_preview_texture(get_paint_layer_material(p_layer));
}

void CrimsonTerrain::set_paint_layer_texture(int p_layer, const Ref<Texture2D> &p_texture) {
	ERR_FAIL_INDEX(p_layer, PAINT_LAYER_COUNT);
	if (get_paint_layer_texture(p_layer) != p_texture) {
		set_paint_layer_material(p_layer, legacy_ground_material(p_texture));
	}
}

TypedArray<Material> CrimsonTerrain::_get_paint_layer_materials() const {
	return paint_layer_materials.duplicate();
}

void CrimsonTerrain::_set_paint_layer_materials(const TypedArray<Material> &p_materials) {
	ERR_FAIL_COND(p_materials.size() > PAINT_LAYER_COUNT);
	if (paint_layer_materials == p_materials) {
		return;
	}
	const Callable changed = callable_mp(this, &CrimsonTerrain::_on_ground_material_resource_changed);
	for (const Variant &entry : paint_layer_materials) {
		const Ref<Material> material = entry;
		if (material.is_valid()) {
			material->disconnect_changed(changed);
		}
	}
	paint_layer_materials = p_materials.duplicate();
	for (const Variant &entry : paint_layer_materials) {
		const Ref<Material> material = entry;
		if (material.is_valid()) {
			material->connect_changed(changed, CONNECT_REFERENCE_COUNTED);
		}
	}
	_on_ground_material_resource_changed();
}

Ref<Material> CrimsonTerrain::get_paint_layer_material(int p_layer) const {
	ERR_FAIL_INDEX_V(p_layer, PAINT_LAYER_COUNT, Ref<Material>());
	return p_layer < paint_layer_materials.size() ? Ref<Material>(paint_layer_materials[p_layer]) : Ref<Material>();
}

void CrimsonTerrain::set_paint_layer_material(int p_layer, const Ref<Material> &p_material) {
	ERR_FAIL_INDEX(p_layer, PAINT_LAYER_COUNT);
	if (get_paint_layer_material(p_layer) == p_material) {
		return;
	}
	TypedArray<Material> next = paint_layer_materials.duplicate();
	ERR_FAIL_COND(next.resize(PAINT_LAYER_COUNT) != OK);
	next[p_layer] = p_material;
	while (!next.is_empty() && Ref<Material>(next[next.size() - 1]).is_null()) {
		next.pop_back();
	}
	_set_paint_layer_materials(next);
}

Dictionary CrimsonTerrain::_get_named_paint_materials() const {
	return paint_target_materials.duplicate();
}

void CrimsonTerrain::_set_named_paint_material_order(const PackedStringArray &p_order) {
	PackedStringArray order;
	for (const String &key : p_order) {
		if (paint_target_materials.has(StringName(key)) && !order.has(key)) {
			order.push_back(key);
		}
	}
	for (const KeyValue<Variant, Variant> &entry : paint_target_materials) {
		if (!order.has(entry.key)) {
			order.push_back(entry.key);
		}
	}
	if (order != named_paint_material_order) {
		named_paint_material_order = order;
		if (is_inside_tree()) {
			emit_signal(SNAME("paint_layers_changed"));
		}
	}
}

void CrimsonTerrain::_set_named_paint_materials(const Dictionary &p_materials) {
	if (paint_target_materials == p_materials) {
		return;
	}
	bool refresh = false;
	for (const KeyValue<Variant, Variant> &entry : paint_target_maps) {
		if (paint_target_materials.get(entry.key, Variant()) != p_materials.get(entry.key, Variant())) {
			refresh = true;
			break;
		}
	}
	const Callable changed = callable_mp(this, &CrimsonTerrain::_on_ground_material_resource_changed);
	for (const KeyValue<Variant, Variant> &entry : paint_target_materials) {
		const Ref<Material> material = entry.value;
		if (material.is_valid()) {
			material->disconnect_changed(changed);
		}
	}
	paint_target_materials = p_materials.duplicate();
	_set_named_paint_material_order(named_paint_material_order);
	for (const KeyValue<Variant, Variant> &entry : paint_target_materials) {
		const Ref<Material> material = entry.value;
		if (material.is_valid()) {
			material->connect_changed(changed, CONNECT_REFERENCE_COUNTED);
		}
	}
	_update_ground_material_resources(refresh);
}

void CrimsonTerrain::configure_ground_material(const Ref<ShaderMaterial> &p_material, bool p_include_specular) const {
	ERR_FAIL_COND(p_material.is_null());
	if (auto_terrain_material.is_valid()) {
		const CrimsonTerrainAutoMaterial &profile = **auto_terrain_material;
		TypedArray<Material> layers = paint_layer_materials;
		if (get_paint_layer_material(0).is_null() && profile.get_base_material().is_valid()) {
			layers = layers.duplicate();
			if (layers.is_empty()) {
				layers.push_back(profile.get_base_material());
			} else {
				layers[0] = profile.get_base_material();
			}
		}
		const CrimsonGroundAutoPattern pattern{ profile.get_ground_cover_material(), profile.get_ground_cover_amount(), profile.get_pattern_scale(),
			profile.get_transition_breakup(), profile.get_macro_variation(), profile.get_far_blend(), profile.get_height_blend() };
		configure_crimson_terrain_ground_material(p_material, layers, true, profile.get_rock_material(), profile.get_mud_material(),
				profile.get_slope_degrees(), profile.is_rock_elevation_enabled(), profile.get_rock_elevation(), profile.get_shore_height(),
				water_level, water_enabled, pattern, p_include_specular, ground_diffuse_gloss_code);
	} else {
		const CrimsonGroundAutoPattern pattern{ auto_ground_cover_material, auto_ground_cover_amount, auto_pattern_scale,
			auto_transition_breakup, auto_macro_variation, auto_far_blend, auto_height_blend };
		configure_crimson_terrain_ground_material(p_material, paint_layer_materials,
				auto_material_enabled, auto_rock_material, auto_mud_material, auto_slope_degrees,
				auto_rock_elevation_enabled, auto_rock_elevation, auto_shore_height, water_level, water_enabled,
				pattern, p_include_specular, ground_diffuse_gloss_code);
	}
	p_material->set_shader_parameter(SNAME("terrain_unassigned_base_grid"), unassigned_ground_grid);
	set_named_paint_metadata(p_material, paint_target_materials);
}

void CrimsonTerrain::set_diffuse_gloss_lighting(const Ref<ShaderInclude> &p_shader_include) {
	if (diffuse_gloss_lighting == p_shader_include) {
		return;
	}
	const Callable changed = callable_mp(this, &CrimsonTerrain::_on_diffuse_gloss_lighting_changed);
	if (diffuse_gloss_lighting.is_valid()) {
		diffuse_gloss_lighting->disconnect_changed(changed);
	}
	diffuse_gloss_lighting = p_shader_include;
	if (diffuse_gloss_lighting.is_valid()) {
		diffuse_gloss_lighting->connect_changed(changed);
	}
	_on_diffuse_gloss_lighting_changed();
}

Ref<ShaderInclude> CrimsonTerrain::get_diffuse_gloss_lighting() const {
	return diffuse_gloss_lighting;
}

void CrimsonTerrain::_on_diffuse_gloss_lighting_changed() {
	ground_diffuse_gloss_code = create_crimson_terrain_diffuse_gloss_code(diffuse_gloss_lighting);
	_on_ground_material_resource_changed();
}

void CrimsonTerrain::_refresh_ground_material() {
	if (preview_material.is_valid()) {
		configure_ground_material(preview_material);
	}
#ifdef TOOLS_ENABLED
	_refresh_fine_paint_materials();
#endif
	emit_signal(SNAME("ground_material_changed"));
}

void CrimsonTerrain::_on_ground_material_resource_changed() {
	_update_ground_material_resources(true);
}

void CrimsonTerrain::_update_ground_material_resources(bool p_refresh) {
#ifdef TOOLS_ENABLED
	ground_material_versions = _get_ground_material_versions();
#endif
	if (is_inside_tree()) {
		paint_palette_dirty = true;
	}
	if (p_refresh) {
		_refresh_ground_material();
	} else if (preview_material.is_valid()) {
		// Keep the saved palette current without rebinding unpainted terrain meshes.
		set_named_paint_metadata(preview_material, paint_target_materials);
	}
	emit_signal(SNAME("paint_layers_changed"));
	if (is_inside_tree()) {
		emit_signal(SNAME("terrain_edited"));
	}
}

#ifdef TOOLS_ENABLED
Ref<Texture2D> CrimsonTerrain::get_paint_layer_preview_texture(int p_layer) const {
	const Ref<Material> material = get_paint_layer_material(p_layer);
	if (p_layer == 0 && material.is_null()) {
		if (unassigned_ground_grid) {
			return Ref<Texture2D>();
		}
		return _get_ground_material()->get_shader_parameter(SNAME("soil_albedo"));
	}
	return get_crimson_terrain_material_preview_texture(material);
}

Vector<uint32_t> CrimsonTerrain::_get_ground_material_versions() const {
	Vector<uint32_t> versions;
	const auto append_version = [&versions](const Ref<Material> &p_material) {
		const Ref<ShaderMaterial> shader_material = p_material;
		const Ref<Shader> shader = shader_material.is_valid() ? shader_material->get_shader() : Ref<Shader>();
		versions.push_back(p_material.is_valid() ? p_material->get_edited_version() : 0);
		versions.push_back(shader.is_valid() ? shader->get_edited_version() : 0);
	};
	for (int slot = 0; slot < paint_layer_materials.size(); ++slot) {
		append_version(get_paint_layer_material(slot));
	}
	append_version(auto_rock_material);
	append_version(auto_mud_material);
	append_version(auto_ground_cover_material);
	if (auto_terrain_material.is_valid()) {
		append_version(auto_terrain_material->get_base_material());
		append_version(auto_terrain_material->get_rock_material());
		append_version(auto_terrain_material->get_mud_material());
		append_version(auto_terrain_material->get_ground_cover_material());
	}
	return versions;
}

void CrimsonTerrain::_on_ground_material_history_changed() {
	// Standard and shader property setters do not always emit Resource::changed.
	if (ground_material_versions != _get_ground_material_versions()) {
		_on_ground_material_resource_changed();
	}
}
#endif

void CrimsonTerrain::set_auto_terrain_material(const Ref<CrimsonTerrainAutoMaterial> &p_material) {
	if (auto_terrain_material == p_material) {
		return;
	}
	const Callable changed = callable_mp(this, &CrimsonTerrain::_on_ground_material_resource_changed);
	if (auto_terrain_material.is_valid()) {
		auto_terrain_material->disconnect_changed(changed);
	}
	auto_terrain_material = p_material;
	if (auto_terrain_material.is_valid()) {
		auto_terrain_material->connect_changed(changed);
	}
	_on_ground_material_resource_changed();
}

void CrimsonTerrain::set_auto_material_enabled(bool p_enabled) {
	if (auto_material_enabled != p_enabled) {
		auto_material_enabled = p_enabled;
		_on_ground_material_resource_changed();
	}
}

void CrimsonTerrain::_set_auto_rule_material(Ref<Material> &r_material, const Ref<Material> &p_material) {
	if (r_material == p_material) {
		return;
	}
	const Callable changed = callable_mp(this, &CrimsonTerrain::_on_ground_material_resource_changed);
	if (r_material.is_valid()) {
		r_material->disconnect_changed(changed);
	}
	r_material = p_material;
	if (r_material.is_valid()) {
		r_material->connect_changed(changed, CONNECT_REFERENCE_COUNTED);
	}
	_on_ground_material_resource_changed();
}

void CrimsonTerrain::set_auto_rock_material(const Ref<Material> &p_material) {
	_set_auto_rule_material(auto_rock_material, p_material);
}

Ref<Material> CrimsonTerrain::get_auto_rock_material() const {
	return auto_rock_material;
}

void CrimsonTerrain::set_auto_mud_material(const Ref<Material> &p_material) {
	_set_auto_rule_material(auto_mud_material, p_material);
}

Ref<Material> CrimsonTerrain::get_auto_mud_material() const {
	return auto_mud_material;
}

void CrimsonTerrain::set_auto_ground_cover_material(const Ref<Material> &p_material) {
	_set_auto_rule_material(auto_ground_cover_material, p_material);
}

void CrimsonTerrain::_set_auto_ground_parameter(real_t &r_value, real_t p_value, real_t p_min, real_t p_max) {
	ERR_FAIL_COND(!Math::is_finite(p_value));
	const real_t value = CLAMP(p_value, p_min, p_max);
	if (r_value != value) {
		r_value = value;
		_on_ground_material_resource_changed();
	}
}

void CrimsonTerrain::set_auto_ground_cover_amount(real_t p_amount) {
	_set_auto_ground_parameter(auto_ground_cover_amount, p_amount, 0.0, 1.0);
}

void CrimsonTerrain::set_auto_pattern_scale(real_t p_scale) {
	_set_auto_ground_parameter(auto_pattern_scale, p_scale, 1.0, 10000.0);
}

void CrimsonTerrain::set_auto_transition_breakup(real_t p_amount) {
	_set_auto_ground_parameter(auto_transition_breakup, p_amount, 0.0, 1.0);
}

void CrimsonTerrain::set_auto_macro_variation(real_t p_amount) {
	_set_auto_ground_parameter(auto_macro_variation, p_amount, 0.0, 1.0);
}

void CrimsonTerrain::set_auto_far_blend(Vector2 p_distances) {
	ERR_FAIL_COND(!p_distances.is_finite());
	const Vector2 distances(MAX(real_t(0), MIN(p_distances.x, p_distances.y)), MAX(real_t(0), MAX(p_distances.x, p_distances.y)));
	if (auto_far_blend != distances) {
		auto_far_blend = distances;
		_on_ground_material_resource_changed();
	}
}

void CrimsonTerrain::set_auto_height_blend(real_t p_amount) {
	_set_auto_ground_parameter(auto_height_blend, p_amount, 0.0, 1.0);
}

void CrimsonTerrain::set_auto_slope_degrees(Vector2 p_degrees) {
	ERR_FAIL_COND(!p_degrees.is_finite());
	const Vector2 degrees(
			CLAMP(MIN(p_degrees.x, p_degrees.y), real_t(0), real_t(90)),
			CLAMP(MAX(p_degrees.x, p_degrees.y), real_t(0), real_t(90)));
	if (auto_slope_degrees != degrees) {
		auto_slope_degrees = degrees;
		_on_ground_material_resource_changed();
	}
}

void CrimsonTerrain::set_auto_rock_elevation_enabled(bool p_enabled) {
	if (auto_rock_elevation_enabled != p_enabled) {
		auto_rock_elevation_enabled = p_enabled;
		_on_ground_material_resource_changed();
	}
}

void CrimsonTerrain::set_auto_rock_elevation(Vector2 p_elevation) {
	ERR_FAIL_COND(!p_elevation.is_finite());
	const Vector2 elevation(MIN(p_elevation.x, p_elevation.y), MAX(p_elevation.x, p_elevation.y));
	if (auto_rock_elevation != elevation) {
		auto_rock_elevation = elevation;
		_on_ground_material_resource_changed();
	}
}

void CrimsonTerrain::set_auto_shore_height(real_t p_height) {
	ERR_FAIL_COND(!Math::is_finite(p_height) || p_height < 0.0);
	if (auto_shore_height != p_height) {
		auto_shore_height = p_height;
		_on_ground_material_resource_changed();
	}
}

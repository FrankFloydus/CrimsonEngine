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
#include "scene/resources/shader.h"

namespace {
Ref<StandardMaterial3D> legacy_ground_material(const Ref<Texture2D> &p_texture) {
	if (p_texture.is_null()) {
		return Ref<StandardMaterial3D>();
	}
	Ref<StandardMaterial3D> material;
	material.instantiate();
	material->set_name(p_texture->get_name().is_empty() ? p_texture->get_path().get_file().get_basename() : p_texture->get_name());
	material->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, p_texture);
	material->set_roughness(0.92);
	material->set_specular(0.24);
	material->set_meta(SNAME("crimson_legacy_ground_texture"), true);
	return material;
}
} // namespace

void CrimsonTerrain::_bind_terrain_paint_methods() {
	ClassDB::bind_method(D_METHOD("get_paint_weights"), &CrimsonTerrain::get_paint_weights);
	ClassDB::bind_method(D_METHOD("set_paint_weights", "weights"), &CrimsonTerrain::set_paint_weights);
	ClassDB::bind_method(D_METHOD("apply_paint_brush", "global_hit", "radius", "strength", "falloff", "opacity", "layer"), &CrimsonTerrain::apply_paint_brush);
	ClassDB::bind_method(D_METHOD("get_paint_layer_texture", "layer"), &CrimsonTerrain::get_paint_layer_texture);
	ClassDB::bind_method(D_METHOD("set_paint_layer_texture", "layer", "texture"), &CrimsonTerrain::set_paint_layer_texture);
	ClassDB::bind_method(D_METHOD("_get_paint_layer_textures"), &CrimsonTerrain::_get_paint_layer_textures);
	ClassDB::bind_method(D_METHOD("_set_paint_layer_textures", "textures"), &CrimsonTerrain::_set_paint_layer_textures);
	ClassDB::bind_method(D_METHOD("get_paint_layer_material", "layer"), &CrimsonTerrain::get_paint_layer_material);
	ClassDB::bind_method(D_METHOD("set_paint_layer_material", "layer", "material"), &CrimsonTerrain::set_paint_layer_material);
	ClassDB::bind_method(D_METHOD("_get_paint_layer_materials"), &CrimsonTerrain::_get_paint_layer_materials);
	ClassDB::bind_method(D_METHOD("_set_paint_layer_materials", "materials"), &CrimsonTerrain::_set_paint_layer_materials);
	ClassDB::bind_method(D_METHOD("set_auto_material_enabled", "enabled"), &CrimsonTerrain::set_auto_material_enabled);
	ClassDB::bind_method(D_METHOD("is_auto_material_enabled"), &CrimsonTerrain::is_auto_material_enabled);
	ClassDB::bind_method(D_METHOD("set_auto_rock_material", "material"), &CrimsonTerrain::set_auto_rock_material);
	ClassDB::bind_method(D_METHOD("get_auto_rock_material"), &CrimsonTerrain::get_auto_rock_material);
	ClassDB::bind_method(D_METHOD("set_auto_mud_material", "material"), &CrimsonTerrain::set_auto_mud_material);
	ClassDB::bind_method(D_METHOD("get_auto_mud_material"), &CrimsonTerrain::get_auto_mud_material);
	ClassDB::bind_method(D_METHOD("set_auto_slope_degrees", "degrees"), &CrimsonTerrain::set_auto_slope_degrees);
	ClassDB::bind_method(D_METHOD("get_auto_slope_degrees"), &CrimsonTerrain::get_auto_slope_degrees);
	ClassDB::bind_method(D_METHOD("set_auto_shore_height", "height"), &CrimsonTerrain::set_auto_shore_height);
	ClassDB::bind_method(D_METHOD("get_auto_shore_height"), &CrimsonTerrain::get_auto_shore_height);

	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "paint_layer_textures", PROPERTY_HINT_ARRAY_TYPE, "Texture2D", PROPERTY_USAGE_NONE), "_set_paint_layer_textures", "_get_paint_layer_textures");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "paint_layer_materials", PROPERTY_HINT_ARRAY_TYPE, "Material", PROPERTY_USAGE_STORAGE), "_set_paint_layer_materials", "_get_paint_layer_materials");
	ADD_GROUP("Auto Material", "auto_");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_material_enabled"), "set_auto_material_enabled", "is_auto_material_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "auto_rock_material", PROPERTY_HINT_RESOURCE_TYPE, "StandardMaterial3D,ORMMaterial3D,ShaderMaterial"), "set_auto_rock_material", "get_auto_rock_material");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "auto_mud_material", PROPERTY_HINT_RESOURCE_TYPE, "StandardMaterial3D,ORMMaterial3D,ShaderMaterial"), "set_auto_mud_material", "get_auto_mud_material");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "auto_slope_degrees", PROPERTY_HINT_RANGE, "0,90,0.1,suffix:°"), "set_auto_slope_degrees", "get_auto_slope_degrees");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "auto_shore_height", PROPERTY_HINT_RANGE, "0,10,0.1,or_greater,suffix:m"), "set_auto_shore_height", "get_auto_shore_height");

	ADD_SIGNAL(MethodInfo("paint_layers_changed"));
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

void CrimsonTerrain::configure_ground_material(const Ref<ShaderMaterial> &p_material) const {
	set_crimson_terrain_ground_materials(p_material, paint_layer_materials);
	set_crimson_terrain_ground_auto(p_material, auto_material_enabled, auto_rock_material, auto_mud_material, auto_slope_degrees, auto_shore_height, water_level, water_enabled);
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
#ifdef TOOLS_ENABLED
	ground_material_versions = _get_ground_material_versions();
#endif
	if (is_inside_tree()) {
		paint_palette_dirty = true;
	}
	_refresh_ground_material();
	emit_signal(SNAME("paint_layers_changed"));
	if (is_inside_tree()) {
		emit_signal(SNAME("terrain_edited"));
	}
}

#ifdef TOOLS_ENABLED
Ref<Texture2D> CrimsonTerrain::get_paint_layer_preview_texture(int p_layer) const {
	const Ref<Material> material = get_paint_layer_material(p_layer);
	if (p_layer == 0 && material.is_null()) {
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
	return versions;
}

void CrimsonTerrain::_on_ground_material_history_changed() {
	// Standard and shader property setters do not always emit Resource::changed.
	if (ground_material_versions != _get_ground_material_versions()) {
		_on_ground_material_resource_changed();
	}
}
#endif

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

void CrimsonTerrain::set_auto_shore_height(real_t p_height) {
	ERR_FAIL_COND(!Math::is_finite(p_height) || p_height < 0.0);
	if (auto_shore_height != p_height) {
		auto_shore_height = p_height;
		_on_ground_material_resource_changed();
	}
}

#pragma once

#include "core/error/error_list.h"
#include "core/variant/typed_array.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/packed_scene.h"

class CrimsonPlantVariationLibrary {
public:
	static String get_model_vegetation_root();
	static String resolve_source_path(const String &p_relative_path);
	static String source_asset_stem(const String &p_path);
	static Array catalogue();
	static Array source_assets();
	static bool has_appearance(const String &p_preset, const String &p_form, const String &p_appearance);
	static Node3D *generate(const Dictionary &p_options, Dictionary &r_stats, String &r_error);
	static Error save(Node3D *p_generated, const String &p_path);
	static void clear_cache();
};

class PlantFormation : public Node3D {
	GDCLASS(PlantFormation, Node3D);

public:
	enum PlantType {
		CAVE_VINES,
		PLANT_LIBRARY,
	};

private:
	int plant_type = CAVE_VINES;
	int64_t seed = 2156;
	Dictionary overrides;
	Ref<Material> root_material;
	Ref<Material> leaf_material;
	Ref<PackedScene> baked_plant;
	Dictionary displayed_recipe;
	ObjectID generated_plant_id;
	String generation_error;
	uint64_t rebuild_at = 0;

	void _queue_rebuild();
	void _prepare_vine_materials();
	void _apply_materials(Node3D *p_plant) const;
	String _get_family() const;
	Dictionary _get_recipe() const;
	bool _has_baked_recipe(const Dictionary &p_recipe) const;
	Node3D *_generate_plant(const Dictionary &p_recipe, String &r_error);
	Error _bake_plant();
	void _set_overrides(const Dictionary &p_overrides);
	Dictionary _get_overrides() const;
	void _set_baked_plant(const Ref<PackedScene> &p_plant);
	Ref<PackedScene> _get_baked_plant() const;

protected:
	static void _bind_methods();
	void _notification(int p_what);
	bool _set(const StringName &p_name, const Variant &p_value);
	bool _get(const StringName &p_name, Variant &r_value) const;
	void _get_property_list(List<PropertyInfo> *p_list) const;
	bool _property_can_revert(const StringName &p_name) const;
	bool _property_get_revert(const StringName &p_name, Variant &r_value) const;

public:
	void set_plant_type(int p_type);
	int get_plant_type() const;
	void set_seed(int64_t p_seed);
	int64_t get_seed() const;
	void refresh_plant();
	Node3D *get_generated_plant() const;
	String get_generation_error() const;
	PackedStringArray get_configuration_warnings() const override;
	Error save_plant_scene(const String &p_path);
};

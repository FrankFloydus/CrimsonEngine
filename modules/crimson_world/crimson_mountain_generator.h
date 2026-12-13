#pragma once

#include "core/object/ref_counted.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/weather_material_3d.h"
#include "scene/resources/mesh.h"

#ifndef PHYSICS_3D_DISABLED
#include "core/variant/typed_array.h"
#include "scene/resources/3d/shape_3d.h"
#endif

#include "snow_projection.h"

class MountainGenerator : public RefCounted {
	GDCLASS(MountainGenerator, RefCounted);

protected:
	static void _bind_methods();

public:
	static constexpr int ROCK_MAX_RESOLUTION = 64;
	static constexpr int MAX_BOULDER_COUNT = 12;
	static constexpr int MAX_SCATTER_COUNT = 24;

	static Dictionary get_presets();
	static Ref<ArrayMesh> generate(const Dictionary &p_options = Dictionary());
	static Ref<WeatherMaterial3D> load_default_material();
	static Vector3 get_default_uv_scale(const Ref<WeatherMaterial3D> &p_material, const Dictionary &p_options, const AABB &p_bounds);
};

class RockFormation : public MeshInstance3D {
	GDCLASS(RockFormation, MeshInstance3D);

	StringName preset_key = SNAME("boulder");
	int64_t seed = 1;
	Dictionary preset_overrides;
	Ref<WeatherMaterial3D> stock_material;
	Ref<WeatherMaterial3D> stock_surface;
	Ref<Mesh> resize_source_mesh;
	Ref<Material> observed_material;
	Ref<Material> effective_material;
	Vector3 material_basis_scale;
	double texture_density = 0.0;
	float uv_rotation = 0.0f;
	Vector3 uv_offset;
	bool snow_enabled = true;
	Ref<SnowProjection> snow_profile;
	uint64_t rebuild_at = 0;

	void _queue_mesh_update();
	void _preview_dimensions(const Vector3 &p_size);
	Ref<WeatherMaterial3D> _make_stock_surface(const AABB &p_bounds);
	void _sync_stock_surface();
	void _formation_material_changed();
	void _refresh_surface_material();
	void _set_preset_overrides(const Dictionary &p_overrides);
	Dictionary _get_preset_overrides() const;

	static void _bind_formation_collision();
	void _refresh_formation_collision(const Dictionary &p_settings);

#ifndef PHYSICS_3D_DISABLED
	bool generate_collision = false;
	ObjectID collision_body_id;
	uint32_t collision_shape_owner = 0;
	TypedArray<Shape3D> collision_shapes;
	Dictionary collision_settings;

	void _set_collision_shapes(const TypedArray<Shape3D> &p_shapes);
	TypedArray<Shape3D> _get_collision_shapes() const;
	void _set_collision_settings(const Dictionary &p_settings);
	Dictionary _get_collision_settings() const;
#endif

protected:
	static void _bind_methods();
	void _update_material_override() override;
	void _notification(int p_what);
	bool _set(const StringName &p_name, const Variant &p_value);
	bool _get(const StringName &p_name, Variant &r_value) const;
	void _get_property_list(List<PropertyInfo> *p_list) const;
	void _validate_property(PropertyInfo &p_property) const;
	bool _property_can_revert(const StringName &p_name) const;
	bool _property_get_revert(const StringName &p_name, Variant &r_value) const;

public:
	void set_preset(const StringName &p_preset);
	StringName get_preset() const;
	void set_seed(int64_t p_seed);
	int64_t get_seed() const;
	void set_size(const Vector3 &p_size);
	Vector3 get_size() const;
	void set_formation_settings(const Dictionary &p_settings);
	Dictionary get_formation_settings() const;
	void refresh_mesh();
	void set_formation_material(const Ref<Material> &p_material);
	Ref<Material> get_formation_material() const;
	Ref<Material> get_effective_material() const;
	Ref<Material> get_formation_renderer_override() const;
	void set_texture_density(double p_density);
	double get_texture_density() const;
	void set_uv_rotation(float p_rotation);
	float get_uv_rotation() const;
	void set_uv_offset(const Vector3 &p_offset);
	Vector3 get_uv_offset() const;
	void set_snow_enabled(bool p_enabled);
	bool is_snow_enabled() const;
	void set_snow_profile(const Ref<SnowProjection> &p_profile);
	Ref<SnowProjection> get_snow_profile() const;

#ifndef PHYSICS_3D_DISABLED
	void set_generate_collision(bool p_enabled);
	bool get_generate_collision() const;
#endif
};

class CliffScree : public MeshInstance3D {
	GDCLASS(CliffScree, MeshInstance3D);

public:
	enum Preset {
		LAYERED_CLIFF,
		BROKEN_ROAD_CUT,
		LOOSE_SCREE_SLOPE,
	};

	static constexpr int MAX_STROKE_POINTS = 256;
	static String preset_label(int p_preset);
	static bool intersect_draw_surface(Node3D *p_surface, const Vector3 &p_origin, const Vector3 &p_end, Vector3 &r_hit, Vector3 *r_normal = nullptr);

private:
	int preset = LAYERED_CLIFF;
	int64_t seed = 1;
	PackedVector3Array points;
	PackedVector2Array grades;
	PackedVector2Array outer_grades;
	NodePath stroke_support;
	Dictionary stroke_contacts;
	bool stroke_support_dirty = false;
	Dictionary shape_overrides;
	Ref<Material> observed_cliff_material;
	Ref<Material> cliff_face_material;
	Ref<Material> cliff_apron_material;

	void _refresh_cliff_materials();
	void _apply_cliff_materials();
	void _set_points(const PackedVector3Array &p_points);
	void _set_grades(const PackedVector2Array &p_grades);
	void _set_outer_grades(const PackedVector2Array &p_grades);
	void _set_stroke_support_path(const NodePath &p_support);
	void _set_stroke_contacts(const Dictionary &p_contacts);
	void _set_shape_overrides(const Dictionary &p_overrides);
	Dictionary _get_shape_overrides() const;

	static void _bind_cliff_collision();
	void _refresh_cliff_collision(bool p_immediate = false);
	bool cliff_collision_tree_locked = false;

#ifndef PHYSICS_3D_DISABLED
	bool generate_collision = false;
	ObjectID collision_body_id;
	ObjectID pending_collision_mesh_id;
	uint64_t collision_rebuild_at = 0;
	uint32_t collision_shape_owner = 0;
	Ref<Shape3D> cliff_collision_shape;
	Dictionary cliff_collision_recipe;

	void _set_cliff_collision_shape(const Ref<Shape3D> &p_shape);
	Ref<Shape3D> _get_cliff_collision_shape() const;
	void _set_cliff_collision_recipe(const Dictionary &p_recipe);
	Dictionary _get_cliff_collision_recipe() const;
#endif

protected:
	static void _bind_methods();
	void _queue_rebuild();
	void _update_material_override() override;
	void _notification(int p_what);
	bool _set(const StringName &p_name, const Variant &p_value);
	bool _get(const StringName &p_name, Variant &r_value) const;
	void _get_property_list(List<PropertyInfo> *p_list) const;
	void _validate_property(PropertyInfo &p_property) const;
	bool _property_can_revert(const StringName &p_name) const;
	bool _property_get_revert(const StringName &p_name, Variant &r_value) const;

public:
	void set_preset(int p_preset);
	int get_preset() const;
	void set_seed(int64_t p_seed);
	int64_t get_seed() const;
	void set_stroke(const PackedVector3Array &p_points, const PackedVector2Array &p_grades, const PackedVector2Array &p_outer_grades = {});
	PackedVector3Array get_points() const;
	PackedVector2Array get_grades() const;
	PackedVector2Array get_outer_grades() const;
	void set_stroke_support(const NodePath &p_support, const Dictionary &p_contacts = Dictionary());
	NodePath get_stroke_support() const;
	Dictionary get_stroke_contacts() const;
	void set_cliff_material(const Ref<Material> &p_material);
	Ref<Material> get_cliff_material() const;
	Ref<Material> get_effective_cliff_material(int p_surface) const;
	bool has_cliff_surface_overrides() const;
	virtual void refresh_mesh();
	Error save_cliff_scene(const String &p_path);
	~CliffScree();

#ifndef PHYSICS_3D_DISABLED
	void set_generate_collision(bool p_enabled);
	bool get_generate_collision() const;
#endif
};

#pragma once

#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/templates/hash_map.hpp>
#include <godot_cpp/templates/hash_set.hpp>

#include <limits>

namespace dynamic_sky {

using namespace godot;

class SkyWeatherMaterialSlotNative : public RefCounted {
	GDCLASS(SkyWeatherMaterialSlotNative, RefCounted)

	ObjectID geometry_id;
	Ref<Mesh> original_mesh;
	int index = -1;
	Ref<Material> previous_assignment;
	HashSet<int64_t> users;
	Ref<Material> standard_source;
	int64_t standard_owner = 0;
	Ref<ShaderMaterial> authored;
	Ref<ShaderMaterial> local;

	static Ref<SkyWeatherMaterialSlotNative> get_registered(GeometryInstance3D *p_geometry, int p_index);
	static bool can_use(GeometryInstance3D *p_geometry, int p_index);
	static Ref<Material> get_assignment(GeometryInstance3D *p_geometry, int p_index);
	static Ref<Material> get_dry_material(GeometryInstance3D *p_geometry, int p_index);
	static Ref<Material> get_renderer_default(GeometryInstance3D *p_geometry, int p_index);
	static void set_assignment(GeometryInstance3D *p_geometry, int p_index, const Ref<Material> &p_material);
	static void set_renderer_assignment(GeometryInstance3D *p_geometry, int p_index, const Ref<Material> &p_material);
	void set_weather_enabled(bool p_allow_weather);
	void restore();
	void restore_standard();
	void restore_after_mesh_change();

protected:
	static void _bind_methods();

public:
	static constexpr int WHOLE_OVERRIDE = -1;
	static Array get_indices(GeometryInstance3D *p_geometry);
	static Ref<ShaderMaterial> get_authored(GeometryInstance3D *p_geometry, int p_index);
	static Ref<Material> get_effective(GeometryInstance3D *p_geometry, int p_index);
	static Ref<SkyWeatherMaterialSlotNative> acquire(MeshInstance3D *p_geometry, int p_index, int64_t p_user);
	static Ref<SkyWeatherMaterialSlotNative> acquire_standard(GeometryInstance3D *p_geometry, int p_index, int64_t p_user,
			const Ref<Resource> &p_catalog, bool p_allow_weather, double p_hour);
	static void clear_registry();

	Ref<ShaderMaterial> get_authored_material() const { return authored; }
	Ref<ShaderMaterial> get_local_material() const { return local; }
	bool is_current() const;
	bool sync_standard(const Ref<Resource> &p_catalog, bool p_allow_weather, double p_hour);
	void apply_time_style(double p_hour);
	void release(int64_t p_user);
};

class SkyMultimeshWeatherSlotsNative : public RefCounted {
	GDCLASS(SkyMultimeshWeatherSlotsNative, RefCounted)

	struct RenderMesh {
		Ref<Mesh> source;
		Ref<Mesh> variant;
		HashMap<int, Ref<ShaderMaterial>> surfaces;
		int users = 0;
		int64_t last_frame = -1;
		Ref<Resource> catalog;
		bool allow_weather = false;
		bool geometry_changed = false;
	};

	struct Batch {
		Ref<MultiMesh> multimesh;
		uint64_t source_id = 0;
		Ref<Mesh> assigned_variant;
	};

	HashMap<uint64_t, RenderMesh> meshes;
	HashMap<uint64_t, Batch> batches;

	void mark_geometry_changed(int64_t p_source_id);
	void release_entry(uint64_t p_source_id);
	static void sync_surfaces(RenderMesh &r_entry, double p_hour);

protected:
	static void _bind_methods();

public:
	~SkyMultimeshWeatherSlotsNative();
	static Array get_materials(MultiMeshInstance3D *p_geometry);
	void refresh(MultiMeshInstance3D *p_geometry, const Ref<Resource> &p_catalog, bool p_allow_weather, double p_hour);
	void apply_time(double p_hour);
	void release_geometry(int64_t p_id);
	void prune(const Dictionary &p_visited);
	void clear();
};

class SkyStandardWeatherSlotsNative : public RefCounted {
	GDCLASS(SkyStandardWeatherSlotsNative, RefCounted)

	HashMap<uint64_t, HashMap<int, Ref<SkyWeatherMaterialSlotNative>>> slots;
	Ref<SkyMultimeshWeatherSlotsNative> multimesh_slots;
	double last_hour = std::numeric_limits<double>::quiet_NaN();

protected:
	static void _bind_methods();

public:
	SkyStandardWeatherSlotsNative();
	~SkyStandardWeatherSlotsNative();
	static Array get_multimesh_surface_materials(MultiMeshInstance3D *p_geometry);
	void refresh(GeometryInstance3D *p_geometry, const Ref<Resource> &p_catalog, bool p_allow_weather, double p_hour);
	void apply_time(double p_hour);
	void release_geometry(int64_t p_id);
	void prune(const Dictionary &p_visited);
	void clear();
};

class SkyRadialMaterialFieldNative : public RefCounted {
	GDCLASS(SkyRadialMaterialFieldNative, RefCounted)

	Ref<World3D> world;
	Ref<Image> image;
	Ref<ImageTexture> texture;
	PackedVector4Array payload;
	HashMap<uint64_t, Ref<SkyWeatherMaterialSlotNative>> bound;
	HashSet<uint64_t> compatible;
	double elapsed = 0.25;

	void upload(const PackedVector4Array &p_rows);
	void reconcile(const Dictionary &p_candidates, bool p_use_field);
	void release(const Ref<SkyWeatherMaterialSlotNative> &p_slot);

protected:
	static void _bind_methods();

public:
	~SkyRadialMaterialFieldNative();
	void update(Node3D *p_host, const Ref<RefCounted> &p_weather, const Dictionary &p_candidates, double p_delta, bool p_active);
	bool manages_accumulation(GeometryInstance3D *p_geometry) const;
	void clear();
};

class SkyMaterialWeatherPreviewNative : public RefCounted {
	GDCLASS(SkyMaterialWeatherPreviewNative, RefCounted)

	struct InstanceOverride {
		Variant previous;
		Variant applied;
		bool active = false;
	};
	struct WindEntry {
		int mode = 0;
		InstanceOverride classification;
		InstanceOverride velocity;
	};

	HashMap<uint64_t, Vector4> previous_values;
	HashMap<uint64_t, WindEntry> wind_entries;
	Vector4 preview_value;
	Dictionary snow_shader_defaults;
	Dictionary snow_textures;
	Ref<SkyStandardWeatherSlotsNative> standard_slots;
	double wind_seconds = 0.0;

	void restore_geometry(uint64_t p_id);
	void restore_wind(uint64_t p_id);
	static void set_preview_parameter(GeometryInstance3D *p_geometry, const StringName &p_name, const Variant &p_value, InstanceOverride &r_override);
	static void restore_preview_parameter(GeometryInstance3D *p_geometry, const StringName &p_name, const InstanceOverride &p_override);
	static bool collect_weather_shaders(const TypedArray<Material> &p_materials, Dictionary &r_compatible);
	void bind_snow_defaults(const Ref<Shader> &p_shader, const Dictionary &p_uniforms);
	void clear_snow_defaults();
	void clear_shader_defaults(const Ref<Shader> &p_shader);

protected:
	static void _bind_methods();

public:
	SkyMaterialWeatherPreviewNative();
	~SkyMaterialWeatherPreviewNative();
	void apply(Node *p_scene, const Ref<World3D> &p_world, const Ref<Resource> &p_profile, double p_temperature,
			const Ref<Resource> &p_settings, double p_hour = 12.0, double p_sun_elevation = 0.0);
	void clear();
	void apply_time(double p_hour);
	void update_wind(Node3D *p_host, double p_delta);
};

void register_surface_material_types();
void clear_surface_material_types();

} // namespace dynamic_sky

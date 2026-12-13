#pragma once

#include "surface_materials.hpp"

#include <unordered_map>
#include <unordered_set>

#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/variant/typed_array.hpp>

namespace dynamic_sky {

class DynamicSkyMaterialWeatherSettings;

class SkySurfaceStateNative : public godot::RefCounted {
	GDCLASS(SkySurfaceStateNative, godot::RefCounted)

	godot::ObjectID geometry_id;
	godot::Variant previous_preview;
	godot::Vector4 preview;

protected:
	static void _bind_methods();

public:
	void set_geometry(godot::GeometryInstance3D *geometry);
	godot::GeometryInstance3D *get_geometry() const;
	godot::Vector4 apply_weather(godot::Vector3 accumulation, godot::Object *response, double rain, double snow, double dust, double delta, double temperature,
			double snow_limit, godot::Vector2 precipitation, double dust_wash);
	void show_preview(godot::Vector4 state);
	void clear_preview();

	static godot::Vector4 calculate(godot::Vector3 accumulation, double rain, double snow, double dust, double delta,
			double temperature, godot::Object *response, double snow_limit, godot::Vector2 precipitation,
			double dust_wash, godot::Vector2 rate_multipliers);
	static godot::Vector4 sample_preview(godot::Object *profile, double base_temperature, godot::Object *response, godot::Vector2 rate_multipliers);
	static godot::Vector3 get_starting_coating(const DynamicSkyMaterialWeatherSettings &p_settings,
			const godot::Dictionary &p_conditions, double p_exposure);
	static godot::Vector2 sample_rates(godot::Object *response, double sun_elevation, double clouds, double wind_speed);
	static bool can_preview(godot::GeometryInstance3D *geometry, const godot::StringName &name, bool restoring);
};

class DynamicSkySurface : public godot::Node {
	GDCLASS(DynamicSkySurface, godot::Node)

	godot::ObjectID geometry_id;
	godot::Ref<SkySurfaceStateNative> surface_state;
	double exposure = 1.0;
	double wetting_seconds = 12.0;
	double drying_seconds = 65.0;
	double drying_temperature_influence = 1.0;
	double snow_seconds = 22.0;
	double thaw_seconds = 120.0;
	double dust_seconds = 19.0;
	double wash_seconds = 16.0;
	double clear_dust_seconds = 0.0;
	int preview_seconds = 30;
	godot::Vector3 preview_starting_coating;
	godot::Vector3 accumulation;
	bool starting_coating_initialized = false;

	godot::GeometryInstance3D *resolve_geometry() const;
	void set_geometry(godot::GeometryInstance3D *p_geometry);
	godot::GeometryInstance3D *get_geometry() const;

protected:
	static void _bind_methods();
	void set_accumulation(godot::Vector3 p_accumulation);
	virtual godot::Vector4 get_preview_weather_state(const godot::Ref<godot::Resource> &p_profile, double p_base_temperature);

#define DYNAMIC_SKY_SURFACE_ACCESSOR(m_type, m_name) \
	void set_##m_name(m_type p_value) { m_name = p_value; } \
	m_type get_##m_name() const { return m_name; }
	DYNAMIC_SKY_SURFACE_ACCESSOR(double, exposure)
	DYNAMIC_SKY_SURFACE_ACCESSOR(double, wetting_seconds)
	DYNAMIC_SKY_SURFACE_ACCESSOR(double, drying_seconds)
	DYNAMIC_SKY_SURFACE_ACCESSOR(double, drying_temperature_influence)
	DYNAMIC_SKY_SURFACE_ACCESSOR(double, snow_seconds)
	DYNAMIC_SKY_SURFACE_ACCESSOR(double, thaw_seconds)
	DYNAMIC_SKY_SURFACE_ACCESSOR(double, dust_seconds)
	DYNAMIC_SKY_SURFACE_ACCESSOR(double, wash_seconds)
	DYNAMIC_SKY_SURFACE_ACCESSOR(double, clear_dust_seconds)
	DYNAMIC_SKY_SURFACE_ACCESSOR(int, preview_seconds)
	DYNAMIC_SKY_SURFACE_ACCESSOR(godot::Vector3, preview_starting_coating)
#undef DYNAMIC_SKY_SURFACE_ACCESSOR

public:
	void _ready() override;
	void _exit_tree() override;
	godot::PackedStringArray _get_configuration_warnings() const override;
	virtual void apply_weather(double p_rain, double p_snow, double p_dust, double p_delta, double p_temperature = 0.0,
			double p_snow_limit = 1.0, godot::Vector2 p_precipitation = godot::Vector2(-1, -1), double p_dust_wash = 1.0);
	bool needs_starting_coating() const { return !starting_coating_initialized; }
	void seed_starting_coating(const DynamicSkyMaterialWeatherSettings &p_settings, const godot::Dictionary &p_conditions);
	void preview_weather(const godot::Ref<godot::Resource> &p_profile, double p_base_temperature);
	void clear_weather_preview();
	godot::Vector3 get_accumulation() const;
	godot::GeometryInstance3D *get_surface_geometry() const;
	godot::Ref<godot::World3D> get_surface_world() const;
	godot::Vector3 get_surface_position() const;
};

class SkyMaterialWeatherBindingNative : public godot::RefCounted {
	GDCLASS(SkyMaterialWeatherBindingNative, godot::RefCounted)

	struct SurfaceEntry {
		godot::Variant previous;
		godot::Vector4 state;
		bool has_starting_coating = false;
	};
	struct ShaderEntry {
		godot::Dictionary uniforms;
		bool dirty = true;
	};

	godot::ObjectID host_id;
	godot::ObjectID tree_id;
	godot::Ref<SkyRadialMaterialFieldNative> radial_field;
	godot::Ref<SkyStandardWeatherSlotsNative> standard_slots;
	godot::Ref<godot::Resource> deposit_catalog;
	godot::Dictionary watched;
	godot::Array refresh_order;
	std::unordered_map<uint64_t, SurfaceEntry> surfaces;
	std::unordered_map<uint64_t, ShaderEntry> shaders;
	std::unordered_set<uint64_t> wind_surfaces;
	std::unordered_map<uint64_t, int> tree_wind_modes;
	std::unordered_set<uint64_t> refreshing;
	godot::TypedArray<godot::MeshInstance3D> rain_receivers;
	bool rain_receivers_dirty = true;
	bool enabled = false;
	bool allow_standard_weather = false;
	double hour = 12.0;
	int64_t refresh_cursor = 0;
	double refresh_credit = 0.0;
	double wind_seconds = 0.0;

	void watch_branch(godot::Node *node);
	void node_added(godot::Node *node);
	void node_removed(godot::Node *node);
	void watch_geometry(int64_t id);
	void refresh_geometry_batch(double delta, bool refresh_all);
	void refresh_geometry(int64_t id);
	void refresh_materials(godot::GeometryInstance3D *geometry, uint64_t id);
	void sync_terrain_deposits(const godot::Ref<godot::ShaderMaterial> &material);
	void update_wind(godot::Node3D *host, double delta);
	void release_wind(uint64_t id);
	void set_tree_wind_mode(godot::GeometryInstance3D *geometry, uint64_t id, int mode);
	const godot::Dictionary &get_uniforms(const godot::Ref<godot::Shader> &shader);
	void shader_changed(int64_t id);
	void restore_surface(uint64_t id);
	void restore_surfaces();

protected:
	static void _bind_methods();

public:
	// These values are shared with the terrain foliage metadata and the material shader.
	enum TreeWindMode {
		GENERIC_WIND = 0,
		RIGID_WOOD = 1,
		FLEXIBLE_CROWN = 2,
		PALM_TRUNK = 3,
		PALM_CROWN = 4,
	};
	static constexpr const char *WIND_VELOCITY_PARAMETER = "dynamic_sky_material_wind_velocity";
	static constexpr const char *TREE_WIND_PARAMETER = "dynamic_sky_material_tree_wind";

	void bind(godot::Node3D *host);
	void unbind();
	void apply(const godot::Ref<godot::RefCounted> &weather, double delta, double base_temperature, const godot::Ref<godot::Resource> &settings,
			bool active, bool preserve_radial_cloud_coverage, double clock_hour, double sun_elevation);
	bool uses_radial_coating(godot::GeometryInstance3D *geometry) const;
	godot::TypedArray<godot::MeshInstance3D> get_rain_contact_receivers();
	static godot::TypedArray<godot::Material> get_materials(godot::GeometryInstance3D *geometry);
	static bool has_foliage_wind(const godot::Ref<godot::ShaderMaterial> &material);
	static int get_tree_wind_mode(godot::GeometryInstance3D *geometry);
	static godot::Vector3 sample_foliage_wind(godot::Node3D *host, godot::GeometryInstance3D *geometry, int mode);
	static double get_wind_update_period(godot::Node3D *host);
};

void register_surface_weather_types();

} // namespace dynamic_sky

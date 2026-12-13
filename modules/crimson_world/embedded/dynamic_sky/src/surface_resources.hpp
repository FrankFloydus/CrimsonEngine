#pragma once

#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/typed_dictionary.hpp>

namespace dynamic_sky {

using namespace godot;

class DynamicSkyDepositCatalog;

#define SKY_SURFACE_VALUE(m_type, m_name, m_default, m_set_value) \
	m_type m_name = m_default; \
	void set_##m_name(m_type p_value) { m_name = m_set_value; emit_changed(); } \
	m_type get_##m_name() const { return m_name; }
#define SKY_SURFACE_TEXTURE(m_name) SKY_SURFACE_VALUE(Ref<Texture2D>, m_name, Ref<Texture2D>(), p_value)

class DynamicSkySurfaceDeposit : public Resource {
	GDCLASS(DynamicSkySurfaceDeposit, Resource)

	SKY_SURFACE_TEXTURE(albedo_texture)
	SKY_SURFACE_TEXTURE(normal_texture)
	SKY_SURFACE_TEXTURE(orm_texture)
	SKY_SURFACE_TEXTURE(height_texture)
	SKY_SURFACE_VALUE(Color, tint, Color(1, 1, 1, 1), p_value)
	SKY_SURFACE_VALUE(double, roughness, 1.0, CLAMP(p_value, 0.0, 1.0))
	SKY_SURFACE_VALUE(double, metallic, 0.0, CLAMP(p_value, 0.0, 1.0))
	SKY_SURFACE_VALUE(double, specular, 0.35, CLAMP(p_value, 0.0, 1.0))
	SKY_SURFACE_VALUE(double, occlusion_strength, 1.0, CLAMP(p_value, 0.0, 1.0))
	SKY_SURFACE_VALUE(double, normal_strength, 0.58, CLAMP(p_value, 0.0, 2.0))
	SKY_SURFACE_VALUE(double, texture_scale, 0.625, CLAMP(p_value, 0.01, 12.0))
	SKY_SURFACE_VALUE(double, pattern_scale, 0.61, CLAMP(p_value, 0.01, 12.0))
	SKY_SURFACE_VALUE(double, coverage_scale, 1.0, CLAMP(p_value, 0.0, 2.0))
	SKY_SURFACE_VALUE(double, height_influence, 0.20, CLAMP(p_value, 0.0, 1.0))

protected:
	static void _bind_methods();

public:
	TypedDictionary<StringName, Variant> get_shader_parameters(const String &p_prefix);
};

class DynamicSkyWetSurfaceDeposit : public Resource {
	GDCLASS(DynamicSkyWetSurfaceDeposit, Resource)

	SKY_SURFACE_TEXTURE(albedo_texture)
	SKY_SURFACE_TEXTURE(normal_texture)
	SKY_SURFACE_TEXTURE(orm_texture)
	SKY_SURFACE_VALUE(Color, tint, Color(0.754, 0.754, 0.754, 1.0), p_value)
	SKY_SURFACE_VALUE(double, roughness, 0.22, CLAMP(p_value, 0.0, 1.0))
	SKY_SURFACE_VALUE(double, metallic_scale, 1.0, CLAMP(p_value, 0.0, 1.0))
	SKY_SURFACE_VALUE(double, specular_scale, 1.0, CLAMP(p_value, 0.0, 2.0))
	SKY_SURFACE_VALUE(double, occlusion_strength, 1.0, CLAMP(p_value, 0.0, 1.0))
	SKY_SURFACE_VALUE(double, normal_strength, 0.35, CLAMP(p_value, 0.0, 2.0))
	SKY_SURFACE_VALUE(double, texture_scale, 1.0, CLAMP(p_value, 0.01, 12.0))
	SKY_SURFACE_VALUE(double, clearcoat, 0.30, CLAMP(p_value, 0.0, 1.0))
	SKY_SURFACE_VALUE(double, ripple_strength, 0.10, CLAMP(p_value, 0.0, 2.0))
	SKY_SURFACE_VALUE(double, coverage_scale, 1.0, CLAMP(p_value, 0.0, 2.0))
	SKY_SURFACE_VALUE(double, wall_coverage, 0.37, CLAMP(p_value, 0.0, 1.0))
	SKY_SURFACE_VALUE(double, dust_water_absorption, 1.0, CLAMP(p_value, 0.0, 1.0))

protected:
	static void _bind_methods();

public:
	TypedDictionary<StringName, Variant> get_shader_parameters();
};

class DynamicSkyPuddleDeposit : public Resource {
	GDCLASS(DynamicSkyPuddleDeposit, Resource)

	SKY_SURFACE_TEXTURE(coverage_texture)
	SKY_SURFACE_TEXTURE(normal_texture)
	SKY_SURFACE_VALUE(Color, tint, Color(0.916, 0.916, 0.916, 1.0), p_value)
	SKY_SURFACE_VALUE(double, roughness, 0.055, CLAMP(p_value, 0.0, 1.0))
	SKY_SURFACE_VALUE(double, specular, 0.357, CLAMP(p_value, 0.0, 1.0))
	SKY_SURFACE_VALUE(double, normal_strength, 0.5, CLAMP(p_value, 0.0, 2.0))
	SKY_SURFACE_VALUE(double, normal_scale, 2.0, CLAMP(p_value, 0.01, 12.0))
	SKY_SURFACE_VALUE(double, ripple_strength, 1.0, CLAMP(p_value, 0.0, 2.0))
	SKY_SURFACE_VALUE(double, ripple_scale, 6.0, CLAMP(p_value, 0.5, 12.0))
	SKY_SURFACE_VALUE(double, coverage_scale, 1.0, CLAMP(p_value, 0.0, 2.0))
	SKY_SURFACE_VALUE(double, pattern_scale, 1.20, CLAMP(p_value, 0.01, 12.0))
	SKY_SURFACE_VALUE(double, coverage_threshold, 0.60, CLAMP(p_value, 0.0, 1.0))
	SKY_SURFACE_VALUE(double, cavity_bias, 0.22, CLAMP(p_value, 0.0, 1.0))

protected:
	static void _bind_methods();

public:
	TypedDictionary<StringName, Variant> get_shader_parameters();
};

class DynamicSkyMaterialTimeBand : public Resource {
	GDCLASS(DynamicSkyMaterialTimeBand, Resource)

	SKY_SURFACE_VALUE(double, start_hour, 6.0, CLAMP(p_value, 0.0, 23.99))
	SKY_SURFACE_VALUE(double, end_hour, 18.0, CLAMP(p_value, 0.0, 24.0))
	SKY_SURFACE_VALUE(Color, albedo_tint, Color(1, 1, 1, 1), p_value)
	SKY_SURFACE_VALUE(double, roughness_offset, 0.0, CLAMP(p_value, -1.0, 1.0))
	SKY_SURFACE_VALUE(double, metallic_offset, 0.0, CLAMP(p_value, -1.0, 1.0))
	SKY_SURFACE_VALUE(double, specular_offset, 0.0, CLAMP(p_value, -1.0, 1.0))
	SKY_SURFACE_VALUE(double, emission_scale, 1.0, MAX(p_value, 0.0))

protected:
	static void _bind_methods();

public:
	bool includes_hour(double p_hour) const;
	Color get_band_tint() const { return albedo_tint; }
	Vector4 get_band_pbr() const { return Vector4(roughness_offset, metallic_offset, specular_offset, emission_scale); }
};

class DynamicSkyMaterialWeatherSettings : public Resource {
	GDCLASS(DynamicSkyMaterialWeatherSettings, Resource)

	SKY_SURFACE_VALUE(bool, enabled, true, p_value)
	Ref<DynamicSkyDepositCatalog> deposit_catalog;
	void set_deposit_catalog(const Ref<DynamicSkyDepositCatalog> &p_catalog);
	Ref<DynamicSkyDepositCatalog> get_authored_deposit_catalog() const;
	SKY_SURFACE_VALUE(double, exposure, 1.0, CLAMP(p_value, 0.0, 1.0))
	SKY_SURFACE_VALUE(double, wetting_seconds, 12.0, MAX(p_value, 0.1))
	SKY_SURFACE_VALUE(double, drying_seconds, 65.0, MAX(p_value, 0.1))
	SKY_SURFACE_VALUE(double, drying_temperature_influence, 1.0, CLAMP(p_value, 0.0, 1.0))
	SKY_SURFACE_VALUE(double, drying_speed_sunlit, 1.0, MAX(p_value, 0.0))
	SKY_SURFACE_VALUE(double, drying_speed_shaded, 1.0, MAX(p_value, 0.0))
	SKY_SURFACE_VALUE(double, snow_seconds, 22.0, MAX(p_value, 0.1))
	SKY_SURFACE_VALUE(double, thaw_seconds, 120.0, MAX(p_value, 0.1))
	SKY_SURFACE_VALUE(double, dust_seconds, 19.0, MAX(p_value, 0.1))
	SKY_SURFACE_VALUE(double, wash_seconds, 16.0, MAX(p_value, 0.1))
	SKY_SURFACE_VALUE(double, clear_dust_seconds, 0.0, MAX(p_value, 0.0))
	SKY_SURFACE_VALUE(double, dust_clear_speed_calm, 1.0, MAX(p_value, 0.0))
	SKY_SURFACE_VALUE(double, dust_clear_speed_windy, 1.0, MAX(p_value, 0.0))
	SKY_SURFACE_VALUE(double, dust_clear_windy_mps, 12.0, MAX(p_value, 0.1))
	SKY_SURFACE_VALUE(int, preview_seconds, 30, CLAMP(p_value, 0, 300))
	SKY_SURFACE_VALUE(Vector3, preview_starting_coating, Vector3(), p_value.clamp(Vector3(), Vector3(1, 1, 1)))

public:
	SKY_SURFACE_VALUE(int, startup_coating_mode, 0, CLAMP(p_value, 0, 2))
	SKY_SURFACE_VALUE(Vector3, startup_coating, Vector3(), p_value.clamp(Vector3(), Vector3(1, 1, 1)))
	SKY_SURFACE_VALUE(bool, simulate_material_changes, true, p_value)
	SKY_SURFACE_VALUE(double, maximum_wetness, 1.0, CLAMP(p_value, 0.0, 1.0))
	SKY_SURFACE_VALUE(double, maximum_snow_coverage, 1.0, CLAMP(p_value, 0.0, 1.0))
	SKY_SURFACE_VALUE(double, maximum_dust_coverage, 1.0, CLAMP(p_value, 0.0, 1.0))
	SKY_SURFACE_VALUE(double, snow_melt_wetness, 1.0, CLAMP(p_value, 0.0, 1.0))
	SKY_SURFACE_VALUE(double, snow_melt_speed_above_freezing, 1.0, MAX(p_value, 0.0))
	SKY_SURFACE_VALUE(double, snow_melt_speed_below_freezing, 0.0, MAX(p_value, 0.0))

protected:
	static void _bind_methods();

public:
	Ref<DynamicSkyDepositCatalog> get_deposit_catalog() const;
	Vector2 sample_rate_multipliers(double p_sun_elevation, double p_cloud_coverage, double p_wind_speed);
};

#undef SKY_SURFACE_VALUE
#undef SKY_SURFACE_TEXTURE

class DynamicSkyDepositCatalog : public Resource {
	GDCLASS(DynamicSkyDepositCatalog, Resource)

	Ref<DynamicSkySurfaceDeposit> snow;
	Ref<DynamicSkySurfaceDeposit> dust;
	Ref<DynamicSkyWetSurfaceDeposit> wet_surface;
	Ref<DynamicSkyPuddleDeposit> puddles;

	void watch_layer(const Ref<Resource> &p_previous, const Ref<Resource> &p_next);
	void set_snow(const Ref<DynamicSkySurfaceDeposit> &p_layer);
	Ref<DynamicSkySurfaceDeposit> get_snow() const { return snow; }
	void set_dust(const Ref<DynamicSkySurfaceDeposit> &p_layer);
	Ref<DynamicSkySurfaceDeposit> get_dust() const { return dust; }
	void set_wet_surface(const Ref<DynamicSkyWetSurfaceDeposit> &p_layer);
	Ref<DynamicSkyWetSurfaceDeposit> get_wet_surface() const { return wet_surface; }
	void set_puddles(const Ref<DynamicSkyPuddleDeposit> &p_layer);
	Ref<DynamicSkyPuddleDeposit> get_puddles() const { return puddles; }

protected:
	static void _bind_methods();

public:
	TypedDictionary<StringName, Variant> get_shader_parameters(const Ref<DynamicSkySurfaceDeposit> &p_snow,
			const Ref<DynamicSkySurfaceDeposit> &p_dust, const Ref<DynamicSkyWetSurfaceDeposit> &p_wet, const Ref<DynamicSkyPuddleDeposit> &p_puddles);
};

void register_surface_resource_types();

} // namespace dynamic_sky

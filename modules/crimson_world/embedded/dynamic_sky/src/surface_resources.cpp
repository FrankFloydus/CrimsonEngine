#include "surface_resources.hpp"
#include "surface_weather.hpp"
#include "weather_resources.hpp"

#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/core/class_db.hpp>

namespace dynamic_sky {

#define BIND_SURFACE_VALUE(m_class, m_type, m_name, m_hint, m_hint_text) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &m_class::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &m_class::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_text), "set_" #m_name, "get_" #m_name)

void DynamicSkySurfaceDeposit::_bind_methods() {
	ADD_GROUP("Surface Maps", "");
	BIND_SURFACE_VALUE(DynamicSkySurfaceDeposit, OBJECT, albedo_texture, PROPERTY_HINT_RESOURCE_TYPE, "Texture2D");
	BIND_SURFACE_VALUE(DynamicSkySurfaceDeposit, OBJECT, normal_texture, PROPERTY_HINT_RESOURCE_TYPE, "Texture2D");
	BIND_SURFACE_VALUE(DynamicSkySurfaceDeposit, OBJECT, orm_texture, PROPERTY_HINT_RESOURCE_TYPE, "Texture2D");
	BIND_SURFACE_VALUE(DynamicSkySurfaceDeposit, OBJECT, height_texture, PROPERTY_HINT_RESOURCE_TYPE, "Texture2D");
	ADD_GROUP("Appearance", "");
	BIND_SURFACE_VALUE(DynamicSkySurfaceDeposit, COLOR, tint, PROPERTY_HINT_NONE, "");
	BIND_SURFACE_VALUE(DynamicSkySurfaceDeposit, FLOAT, roughness, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkySurfaceDeposit, FLOAT, metallic, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkySurfaceDeposit, FLOAT, specular, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkySurfaceDeposit, FLOAT, occlusion_strength, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkySurfaceDeposit, FLOAT, normal_strength, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkySurfaceDeposit, FLOAT, texture_scale, PROPERTY_HINT_RANGE, "0.01,12.0,0.005,suffix:repeats/m");
	ADD_GROUP("Coverage", "");
	BIND_SURFACE_VALUE(DynamicSkySurfaceDeposit, FLOAT, pattern_scale, PROPERTY_HINT_RANGE, "0.01,12.0,0.005,suffix:repeats/m");
	BIND_SURFACE_VALUE(DynamicSkySurfaceDeposit, FLOAT, coverage_scale, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkySurfaceDeposit, FLOAT, height_influence, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	ClassDB::bind_method(D_METHOD("get_shader_parameters", "prefix"), &DynamicSkySurfaceDeposit::get_shader_parameters);
}

void DynamicSkyWetSurfaceDeposit::_bind_methods() {
	ADD_GROUP("Surface Maps", "");
	BIND_SURFACE_VALUE(DynamicSkyWetSurfaceDeposit, OBJECT, albedo_texture, PROPERTY_HINT_RESOURCE_TYPE, "Texture2D");
	BIND_SURFACE_VALUE(DynamicSkyWetSurfaceDeposit, OBJECT, normal_texture, PROPERTY_HINT_RESOURCE_TYPE, "Texture2D");
	BIND_SURFACE_VALUE(DynamicSkyWetSurfaceDeposit, OBJECT, orm_texture, PROPERTY_HINT_RESOURCE_TYPE, "Texture2D");
	ADD_GROUP("Appearance", "");
	BIND_SURFACE_VALUE(DynamicSkyWetSurfaceDeposit, COLOR, tint, PROPERTY_HINT_NONE, "");
	BIND_SURFACE_VALUE(DynamicSkyWetSurfaceDeposit, FLOAT, roughness, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyWetSurfaceDeposit, FLOAT, metallic_scale, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyWetSurfaceDeposit, FLOAT, specular_scale, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyWetSurfaceDeposit, FLOAT, occlusion_strength, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyWetSurfaceDeposit, FLOAT, normal_strength, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyWetSurfaceDeposit, FLOAT, texture_scale, PROPERTY_HINT_RANGE, "0.01,12.0,0.005,suffix:repeats/m");
	BIND_SURFACE_VALUE(DynamicSkyWetSurfaceDeposit, FLOAT, clearcoat, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyWetSurfaceDeposit, FLOAT, ripple_strength, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	ADD_GROUP("Coverage", "");
	BIND_SURFACE_VALUE(DynamicSkyWetSurfaceDeposit, FLOAT, coverage_scale, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyWetSurfaceDeposit, FLOAT, wall_coverage, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyWetSurfaceDeposit, FLOAT, dust_water_absorption, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	ClassDB::bind_method(D_METHOD("get_shader_parameters"), &DynamicSkyWetSurfaceDeposit::get_shader_parameters);
}

void DynamicSkyPuddleDeposit::_bind_methods() {
	ADD_GROUP("Water Maps", "");
	BIND_SURFACE_VALUE(DynamicSkyPuddleDeposit, OBJECT, coverage_texture, PROPERTY_HINT_RESOURCE_TYPE, "Texture2D");
	BIND_SURFACE_VALUE(DynamicSkyPuddleDeposit, OBJECT, normal_texture, PROPERTY_HINT_RESOURCE_TYPE, "Texture2D");
	ADD_GROUP("Appearance", "");
	BIND_SURFACE_VALUE(DynamicSkyPuddleDeposit, COLOR, tint, PROPERTY_HINT_NONE, "");
	BIND_SURFACE_VALUE(DynamicSkyPuddleDeposit, FLOAT, roughness, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyPuddleDeposit, FLOAT, specular, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyPuddleDeposit, FLOAT, normal_strength, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyPuddleDeposit, FLOAT, normal_scale, PROPERTY_HINT_RANGE, "0.01,12.0,0.01,suffix:repeats/m");
	BIND_SURFACE_VALUE(DynamicSkyPuddleDeposit, FLOAT, ripple_strength, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyPuddleDeposit, FLOAT, ripple_scale, PROPERTY_HINT_RANGE, "0.5,12.0,0.05,suffix:cells/m");
	ADD_GROUP("Coverage", "");
	BIND_SURFACE_VALUE(DynamicSkyPuddleDeposit, FLOAT, coverage_scale, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyPuddleDeposit, FLOAT, pattern_scale, PROPERTY_HINT_RANGE, "0.01,12.0,0.01,suffix:repeats/m");
	BIND_SURFACE_VALUE(DynamicSkyPuddleDeposit, FLOAT, coverage_threshold, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyPuddleDeposit, FLOAT, cavity_bias, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	ClassDB::bind_method(D_METHOD("get_shader_parameters"), &DynamicSkyPuddleDeposit::get_shader_parameters);
}

void DynamicSkyMaterialTimeBand::_bind_methods() {
	BIND_SURFACE_VALUE(DynamicSkyMaterialTimeBand, FLOAT, start_hour, PROPERTY_HINT_RANGE, "0.0,23.99,0.01,suffix:h");
	BIND_SURFACE_VALUE(DynamicSkyMaterialTimeBand, FLOAT, end_hour, PROPERTY_HINT_RANGE, "0.0,24.0,0.01,suffix:h");
	BIND_SURFACE_VALUE(DynamicSkyMaterialTimeBand, COLOR, albedo_tint, PROPERTY_HINT_COLOR_NO_ALPHA, "");
	BIND_SURFACE_VALUE(DynamicSkyMaterialTimeBand, FLOAT, roughness_offset, PROPERTY_HINT_RANGE, "-1.0,1.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyMaterialTimeBand, FLOAT, metallic_offset, PROPERTY_HINT_RANGE, "-1.0,1.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyMaterialTimeBand, FLOAT, specular_offset, PROPERTY_HINT_RANGE, "-1.0,1.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyMaterialTimeBand, FLOAT, emission_scale, PROPERTY_HINT_RANGE, "0.0,8.0,0.01,or_greater");
	ClassDB::bind_method(D_METHOD("includes_hour", "hour"), &DynamicSkyMaterialTimeBand::includes_hour);
}

void DynamicSkyMaterialWeatherSettings::_bind_methods() {
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, BOOL, enabled, PROPERTY_HINT_NONE, "");
	ClassDB::bind_method(D_METHOD("set_deposit_catalog", "catalog"), &DynamicSkyMaterialWeatherSettings::set_deposit_catalog);
	ClassDB::bind_method(D_METHOD("get_authored_deposit_catalog"), &DynamicSkyMaterialWeatherSettings::get_authored_deposit_catalog);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "deposit_catalog", PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyDepositCatalog"), "set_deposit_catalog", "get_authored_deposit_catalog");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, exposure, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	ADD_GROUP("Coverage", "");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, maximum_wetness, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, maximum_snow_coverage, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, maximum_dust_coverage, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	ADD_GROUP("Response Times", "");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, BOOL, simulate_material_changes, PROPERTY_HINT_NONE, "");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, wetting_seconds, PROPERTY_HINT_RANGE, "0.1,600.0,0.1,suffix:s");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, drying_seconds, PROPERTY_HINT_RANGE, "0.1,1200.0,0.1,suffix:s");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, drying_temperature_influence, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, drying_speed_sunlit, PROPERTY_HINT_RANGE, "0.0,4.0,0.05,or_greater");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, drying_speed_shaded, PROPERTY_HINT_RANGE, "0.0,4.0,0.05,or_greater");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, snow_seconds, PROPERTY_HINT_RANGE, "0.1,600.0,0.1,suffix:s");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, thaw_seconds, PROPERTY_HINT_RANGE, "0.1,1200.0,0.1,suffix:s");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, snow_melt_speed_above_freezing, PROPERTY_HINT_RANGE, "0.0,4.0,0.05,or_greater");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, snow_melt_speed_below_freezing, PROPERTY_HINT_RANGE, "0.0,4.0,0.05,or_greater");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, snow_melt_wetness, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, dust_seconds, PROPERTY_HINT_RANGE, "0.1,600.0,0.1,suffix:s");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, wash_seconds, PROPERTY_HINT_RANGE, "0.1,1200.0,0.1,suffix:s");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, clear_dust_seconds, PROPERTY_HINT_RANGE, "0.0,1200.0,0.1,or_greater,suffix:s");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, dust_clear_speed_calm, PROPERTY_HINT_RANGE, "0.0,4.0,0.05,or_greater");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, dust_clear_speed_windy, PROPERTY_HINT_RANGE, "0.0,4.0,0.05,or_greater");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, FLOAT, dust_clear_windy_mps, PROPERTY_HINT_RANGE, "0.1,50.0,0.1,or_greater,suffix:m/s");
	ADD_GROUP("Startup", "");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, INT, startup_coating_mode, PROPERTY_HINT_ENUM, "Off,From Starting Weather,Custom");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, VECTOR3, startup_coating, PROPERTY_HINT_NONE, "");
	ADD_GROUP("Editor Preview", "");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, INT, preview_seconds, PROPERTY_HINT_RANGE, "0,300,1,suffix:s");
	BIND_SURFACE_VALUE(DynamicSkyMaterialWeatherSettings, VECTOR3, preview_starting_coating, PROPERTY_HINT_NONE, "");
	ClassDB::bind_method(D_METHOD("get_deposit_catalog"), &DynamicSkyMaterialWeatherSettings::get_deposit_catalog);
	ClassDB::bind_method(D_METHOD("sample_rate_multipliers", "sun_elevation", "cloud_coverage", "wind_speed"), &DynamicSkyMaterialWeatherSettings::sample_rate_multipliers);
}

void DynamicSkyDepositCatalog::_bind_methods() {
	BIND_SURFACE_VALUE(DynamicSkyDepositCatalog, OBJECT, snow, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkySurfaceDeposit");
	BIND_SURFACE_VALUE(DynamicSkyDepositCatalog, OBJECT, dust, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkySurfaceDeposit");
	BIND_SURFACE_VALUE(DynamicSkyDepositCatalog, OBJECT, wet_surface, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWetSurfaceDeposit");
	BIND_SURFACE_VALUE(DynamicSkyDepositCatalog, OBJECT, puddles, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyPuddleDeposit");
	ClassDB::bind_method(D_METHOD("get_shader_parameters", "snow_override", "dust_override", "wet_surface_override", "puddles_override"),
			&DynamicSkyDepositCatalog::get_shader_parameters, DEFVAL(Ref<DynamicSkySurfaceDeposit>()), DEFVAL(Ref<DynamicSkySurfaceDeposit>()),
			DEFVAL(Ref<DynamicSkyWetSurfaceDeposit>()), DEFVAL(Ref<DynamicSkyPuddleDeposit>()));
}

#undef BIND_SURFACE_VALUE

TypedDictionary<StringName, Variant> DynamicSkySurfaceDeposit::get_shader_parameters(const String &p_prefix) {
	TypedDictionary<StringName, Variant> result;
	result.assign(SkyWeatherResourcesNative::solid_deposit(this, p_prefix));
	return result;
}

TypedDictionary<StringName, Variant> DynamicSkyWetSurfaceDeposit::get_shader_parameters() {
	TypedDictionary<StringName, Variant> result;
	result.assign(SkyWeatherResourcesNative::wet_deposit(this));
	return result;
}

TypedDictionary<StringName, Variant> DynamicSkyPuddleDeposit::get_shader_parameters() {
	TypedDictionary<StringName, Variant> result;
	result.assign(SkyWeatherResourcesNative::puddle_deposit(this));
	return result;
}

bool DynamicSkyMaterialTimeBand::includes_hour(double p_hour) const {
	return SkyWeatherResourcesNative::time_band_contains(p_hour, start_hour, end_hour);
}

void DynamicSkyMaterialWeatherSettings::set_deposit_catalog(const Ref<DynamicSkyDepositCatalog> &p_catalog) {
	if (deposit_catalog == p_catalog) {
		return;
	}
	const Callable changed(this, "emit_changed");
	if (deposit_catalog.is_valid() && deposit_catalog->is_connected("changed", changed)) {
		deposit_catalog->disconnect("changed", changed);
	}
	deposit_catalog = p_catalog;
	if (deposit_catalog.is_valid()) {
		deposit_catalog->connect("changed", changed);
	}
	emit_changed();
}

Ref<DynamicSkyDepositCatalog> DynamicSkyMaterialWeatherSettings::get_authored_deposit_catalog() const {
	return deposit_catalog;
}

Ref<DynamicSkyDepositCatalog> DynamicSkyMaterialWeatherSettings::get_deposit_catalog() const {
	if (deposit_catalog.is_valid()) {
		return deposit_catalog;
	}
	return ResourceLoader::get_singleton()->load("res://addons/dynamic_sky/surfaces/deposits/deposit_catalog.tres", "DynamicSkyDepositCatalog");
}

Vector2 DynamicSkyMaterialWeatherSettings::sample_rate_multipliers(double p_sun_elevation, double p_cloud_coverage, double p_wind_speed) {
	return SkySurfaceStateNative::sample_rates(this, p_sun_elevation, p_cloud_coverage, p_wind_speed);
}

void DynamicSkyDepositCatalog::set_snow(const Ref<DynamicSkySurfaceDeposit> &p_layer) {
	const Ref<Resource> previous = snow;
	snow = p_layer;
	watch_layer(previous, p_layer);
}

void DynamicSkyDepositCatalog::set_dust(const Ref<DynamicSkySurfaceDeposit> &p_layer) {
	const Ref<Resource> previous = dust;
	dust = p_layer;
	watch_layer(previous, p_layer);
}

void DynamicSkyDepositCatalog::set_wet_surface(const Ref<DynamicSkyWetSurfaceDeposit> &p_layer) {
	const Ref<Resource> previous = wet_surface;
	wet_surface = p_layer;
	watch_layer(previous, p_layer);
}

void DynamicSkyDepositCatalog::set_puddles(const Ref<DynamicSkyPuddleDeposit> &p_layer) {
	const Ref<Resource> previous = puddles;
	puddles = p_layer;
	watch_layer(previous, p_layer);
}

void DynamicSkyDepositCatalog::watch_layer(const Ref<Resource> &p_previous, const Ref<Resource> &p_next) {
	const Callable changed(this, "emit_changed");
	const bool retained = p_previous.ptr() == snow.ptr() || p_previous.ptr() == dust.ptr() || p_previous.ptr() == wet_surface.ptr() || p_previous.ptr() == puddles.ptr();
	if (p_previous.is_valid() && !retained && p_previous->is_connected("changed", changed)) {
		p_previous->disconnect("changed", changed);
	}
	if (p_next.is_valid() && !p_next->is_connected("changed", changed)) {
		p_next->connect("changed", changed);
	}
	emit_changed();
}

TypedDictionary<StringName, Variant> DynamicSkyDepositCatalog::get_shader_parameters(const Ref<DynamicSkySurfaceDeposit> &p_snow,
		const Ref<DynamicSkySurfaceDeposit> &p_dust, const Ref<DynamicSkyWetSurfaceDeposit> &p_wet, const Ref<DynamicSkyPuddleDeposit> &p_puddles) {
	TypedDictionary<StringName, Variant> result;
	result.assign(SkyWeatherResourcesNative::deposit_catalog(this, p_snow, p_dust, p_wet, p_puddles));
	return result;
}

void register_surface_resource_types() {
	ClassDB::register_class<DynamicSkySurfaceDeposit>();
	ClassDB::register_class<DynamicSkyWetSurfaceDeposit>();
	ClassDB::register_class<DynamicSkyPuddleDeposit>();
	ClassDB::register_class<DynamicSkyDepositCatalog>();
	ClassDB::register_class<DynamicSkyMaterialWeatherSettings>();
	ClassDB::register_class<DynamicSkyMaterialTimeBand>();
}

} // namespace dynamic_sky

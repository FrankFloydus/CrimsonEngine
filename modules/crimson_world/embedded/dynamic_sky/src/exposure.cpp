#include "exposure.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace dynamic_sky {

namespace {

constexpr int VOLUMETRIC_CLOUD_MODE = 0;

struct WeatherChannel {
	const char *name;
	const char *multiplier;
};

constexpr std::array<WeatherChannel, 7> WEATHER_CHANNELS{
	WeatherChannel{ "rain", "rain_multiplier" },
	WeatherChannel{ "snow", "snow_multiplier" },
	WeatherChannel{ "dust", "dust_multiplier" },
	WeatherChannel{ "fog_density", "fog_multiplier" },
	WeatherChannel{ "fog_amount", "fog_multiplier" },
	WeatherChannel{ "lightning_rate", "thunder_multiplier" },
	WeatherChannel{ "sheet_lightning_rate", "thunder_multiplier" },
};

double filtered_multiplier(const Ref<Resource> &p_settings, const char *p_property, double p_suppression) {
	return Math::lerp(1.0, std::clamp(double(p_settings->get(p_property)), 0.0, 1.0), p_suppression);
}

} // namespace

void SkyWeatherExposureNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_settings", "settings"), &SkyWeatherExposureNative::set_settings);
	ClassDB::bind_method(D_METHOD("reset_runtime"), &SkyWeatherExposureNative::reset_runtime);
	ClassDB::bind_method(D_METHOD("advance", "delta"), &SkyWeatherExposureNative::advance);
	ClassDB::bind_method(D_METHOD("clear_observer"), &SkyWeatherExposureNative::clear_observer);
	ClassDB::bind_method(D_METHOD("get_night_storm_weight", "rain", "sun_height"), &SkyWeatherExposureNative::get_night_storm_weight);
	ClassDB::bind_method(D_METHOD("update_camera_exposure", "camera", "dust", "sun_height", "storm_weight", "delta", "cloud_coverage", "fog_amount", "interior_bias"),
			&SkyWeatherExposureNative::update_camera_exposure, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("update_exposure_bias", "environment", "dust", "sun_height", "cloud_coverage", "fog_amount", "interior_bias"),
			&SkyWeatherExposureNative::update_exposure_bias, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("clear_exposure_bias"), &SkyWeatherExposureNative::clear_exposure_bias);
	ClassDB::bind_method(D_METHOD("hold_night_storm_exposure"), &SkyWeatherExposureNative::hold_night_storm_exposure);
	ClassDB::bind_method(D_METHOD("get_night_storm_grade", "camera", "weight"), &SkyWeatherExposureNative::get_night_storm_grade);
	ClassDB::bind_method(D_METHOD("filter_view", "owner", "weather", "observer", "rig_origin", "cloud_base_km", "cloud_thickness_km", "cloud_mode", "space_mode"), &SkyWeatherExposureNative::filter_view);
	ClassDB::bind_method(D_METHOD("get_above_cloud_suppression", "observer", "rig_origin", "cloud_base_km", "cloud_thickness_km", "cloud_mode", "space_mode"), &SkyWeatherExposureNative::get_above_cloud_suppression);
	ClassDB::bind_method(D_METHOD("get_water_level_at", "owner", "world_position"), &SkyWeatherExposureNative::get_water_level_at);
	ClassDB::bind_method(D_METHOD("is_underwater_at", "owner", "world_position"), &SkyWeatherExposureNative::is_underwater_at);
	ClassDB::bind_method(D_METHOD("get_airborne_exposure", "owner", "observer", "rig_origin", "cloud_base_km", "cloud_thickness_km", "cloud_mode", "space_mode"), &SkyWeatherExposureNative::get_airborne_exposure);
	ClassDB::bind_method(D_METHOD("should_wet_on_emerge", "owner", "was_underwater", "now_underwater"), &SkyWeatherExposureNative::should_wet_on_emerge);
	ClassDB::bind_method(D_METHOD("update_cloud_interior", "owner", "camera", "sky_material", "environment", "rig_origin", "volumetric_view", "fog_shader", "fog_length"),
			&SkyWeatherExposureNative::update_cloud_interior, DEFVAL(0.0));
	ClassDB::bind_static_method(get_class_static(), D_METHOD("calculate_bias", "settings", "sun_elevation", "cloud_coverage", "fog_amount", "dust"), &SkyWeatherExposureNative::calculate_bias);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("enter_water_region", "owner"), &SkyWeatherExposureNative::enter_water_region);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("update_water_region", "owner", "shape"), &SkyWeatherExposureNative::update_water_region);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("water_region_warnings", "owner", "shape"), &SkyWeatherExposureNative::water_region_warnings);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("water_region_level", "owner", "shape", "enabled", "world_position"), &SkyWeatherExposureNative::water_region_level);
}

bool SkyWeatherExposureNative::enabled() const {
	return settings.is_valid() && bool(settings->get("enabled"));
}

void SkyWeatherExposureNative::clear_observer() {
	clear_camera_exposure();
	hide_cloud_interior();
	clear_exposure_bias();
}

TypedDictionary<StringName, Variant> SkyWeatherExposureNative::filter_view(Node3D *p_owner, const TypedDictionary<StringName, Variant> &p_weather,
		const Vector3 &p_observer, const Vector3 &p_rig_origin, double p_cloud_base_km, double p_cloud_thickness_km,
		int p_cloud_mode, bool p_space_mode) const {
	const double suppression = get_above_cloud_suppression(p_observer, p_rig_origin, p_cloud_base_km, p_cloud_thickness_km, p_cloud_mode, p_space_mode);
	const bool underwater = !p_space_mode && is_underwater_at(p_owner, p_observer);
	return filter_observer_channels(p_weather, suppression, underwater, p_space_mode);
}

TypedDictionary<StringName, Variant> SkyWeatherExposureNative::filter_observer_channels(const TypedDictionary<StringName, Variant> &p_weather,
		double p_suppression, bool p_underwater, bool p_space_mode) const {
	TypedDictionary<StringName, Variant> filtered = p_weather.duplicate();
	if (!enabled() || p_space_mode) {
		return filtered;
	}
	for (const WeatherChannel &channel : WEATHER_CHANNELS) {
		const StringName name(channel.name);
		if (filtered.has(name)) {
			filtered[name] = p_underwater ? 0.0 : double(filtered[name]) * filtered_multiplier(settings, channel.multiplier, p_suppression);
		}
	}
	const StringName wind("wind");
	if (filtered.has(wind)) {
		filtered[wind] = Vector2(filtered[wind]) * filtered_multiplier(settings, "wind_multiplier", p_suppression);
	}
	return filtered;
}

double SkyWeatherExposureNative::get_above_cloud_suppression(const Vector3 &p_observer, const Vector3 &p_rig_origin,
		double p_cloud_base_km, double p_cloud_thickness_km, int p_cloud_mode, bool p_space_mode) const {
	if (!enabled() || !bool(settings->get("above_clouds_enabled")) || p_space_mode || p_cloud_mode != VOLUMETRIC_CLOUD_MODE ||
			!p_observer.is_finite() || !p_rig_origin.is_finite() || !std::isfinite(p_cloud_base_km) ||
			!std::isfinite(p_cloud_thickness_km) || p_cloud_thickness_km <= 0.0) {
		return 0.0;
	}
	const double normalized_height = (double(p_observer.y) - p_rig_origin.y - p_cloud_base_km * 1000.0) / (p_cloud_thickness_km * 1000.0);
	const double start = std::clamp(double(settings->get("suppression_start")), 0.0, 1.0);
	const double end = std::clamp(double(settings->get("suppression_end")), start + 0.0001, 1.0001);
	return std::clamp((normalized_height - start) / (end - start), 0.0, 1.0);
}

double SkyWeatherExposureNative::get_water_level_at(Node3D *p_owner, const Vector3 &p_world_position) const {
	if (!enabled() || !p_world_position.is_finite()) {
		return -Math::INF;
	}
	double level = -Math::INF;
	if (bool(settings->get("global_water_enabled"))) {
		const double global_level = settings->get("global_water_level");
		if (std::isfinite(global_level)) {
			level = global_level;
		}
	}
	if (!bool(settings->get("local_water_regions_enabled")) || p_owner == nullptr || !p_owner->is_inside_tree()) {
		return level;
	}
	const Ref<World3D> world = p_owner->get_world_3d();
	const Array regions = p_owner->get_tree()->get_nodes_in_group("dynamic_sky_water_regions");
	for (int64_t index = 0; index < regions.size(); ++index) {
		Node3D *region = Object::cast_to<Node3D>(regions[index]);
		if (region != nullptr && region->is_inside_tree() && region->get_world_3d() == world && region->has_method("get_water_level_at")) {
			level = std::max(level, double(region->call("get_water_level_at", p_world_position)));
		}
	}
	return level;
}

bool SkyWeatherExposureNative::is_underwater_at(Node3D *p_owner, const Vector3 &p_world_position) const {
	if (!p_world_position.is_finite() || !enabled()) {
		return false;
	}
	if (p_world_position.y < get_water_level_at(p_owner, p_world_position)) {
		return true;
	}
	if (!bool(settings->get("local_water_regions_enabled")) || !p_owner || !p_owner->is_inside_tree()) {
		return false;
	}
	const Ref<World3D> world = p_owner->get_world_3d();
	if (world.is_null()) {
		return false;
	}
	// Terrain already joins one water group per renderer scenario. Older engines omit the query.
	const StringName terrain_group = String("_crimson_water_") + String::num_int64(world->get_scenario().get_id());
	const StringName point_query("is_point_in_water");
	const TypedArray<Node> terrains = p_owner->get_tree()->get_nodes_in_group(terrain_group);
	for (const Variant &entry : terrains) {
		Node3D *terrain = Object::cast_to<Node3D>(static_cast<Object *>(entry));
		if (terrain && terrain->get_world_3d() == world && terrain->has_method(point_query) && bool(terrain->call(point_query, p_world_position))) {
			return true;
		}
	}
	return false;
}

double SkyWeatherExposureNative::get_airborne_exposure(Node3D *p_owner, const Vector3 &p_observer, const Vector3 &p_rig_origin,
		double p_cloud_base_km, double p_cloud_thickness_km, int p_cloud_mode, bool p_space_mode) const {
	if (p_space_mode || is_underwater_at(p_owner, p_observer)) {
		return 0.0;
	}
	return 1.0 - get_above_cloud_suppression(p_observer, p_rig_origin, p_cloud_base_km, p_cloud_thickness_km, p_cloud_mode, p_space_mode);
}

bool SkyWeatherExposureNative::should_wet_on_emerge(Node3D *p_owner, bool p_was_underwater, bool p_now_underwater) const {
	return enabled() && bool(settings->get("wet_screen_on_emerge")) && p_was_underwater && !p_now_underwater &&
			p_owner != nullptr && p_owner->is_node_ready() && runtime_seconds > std::max(double(settings->get("emerging_runtime_delay_seconds")), 0.0);
}

double SkyWeatherExposureNative::calculate_bias(const Ref<Resource> &p_settings, double p_sun_elevation,
		double p_cloud_coverage, double p_fog_amount, double p_dust) {
	if (p_settings.is_null()) {
		return 0.0;
	}
	const double daylight = Math::smoothstep(0.0, 0.35, p_sun_elevation);
	const double night = 1.0 - Math::smoothstep(-0.25, 0.0, p_sun_elevation);
	const double twilight = 1.0 - daylight - night;
	return double(p_settings->get("exposure_bias_day")) * daylight +
			double(p_settings->get("exposure_bias_dusk")) * twilight +
			double(p_settings->get("exposure_bias_night")) * night +
			double(p_settings->get("exposure_bias_cloudy")) * Math::smoothstep(0.55, 1.0, p_cloud_coverage) +
			double(p_settings->get("exposure_bias_foggy")) * Math::smoothstep(0.10, 1.0, p_fog_amount) +
			double(p_settings->get("exposure_bias_dusty")) * Math::smoothstep(0.30, 1.0, p_dust);
}

#define BIND_EXPOSURE_PROPERTY(m_class, m_type, m_name, m_hint, m_hint_string) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &m_class::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &m_class::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_string), "set_" #m_name, "get_" #m_name)

void DynamicSkyNightStormSettings::_bind_methods() {
	BIND_EXPOSURE_PROPERTY(DynamicSkyNightStormSettings, OBJECT, camera_attributes, PROPERTY_HINT_RESOURCE_TYPE, "CameraAttributesPractical");
	BIND_EXPOSURE_PROPERTY(DynamicSkyNightStormSettings, FLOAT, moon_irradiance, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_EXPOSURE_PROPERTY(DynamicSkyNightStormSettings, FLOAT, sky_irradiance, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_EXPOSURE_PROPERTY(DynamicSkyNightStormSettings, FLOAT, shadow_grade_strength, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_EXPOSURE_PROPERTY(DynamicSkyNightStormSettings, FLOAT, shadow_toe_end, PROPERTY_HINT_RANGE, "0.04,0.7,0.005");
	BIND_EXPOSURE_PROPERTY(DynamicSkyNightStormSettings, FLOAT, flash_hold_seconds, PROPERTY_HINT_RANGE, "0.0,2.0,0.05,suffix:s");
}

void DynamicSkyExposureSettings::_bind_methods() {
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, BOOL, enabled, PROPERTY_HINT_NONE, "");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, FLOAT, cloud_interior_fog_strength, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");

	ADD_GROUP("Exposure Bias", "");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, FLOAT, exposure_bias_day, PROPERTY_HINT_RANGE, "-8.0,8.0,0.1,suffix:EV");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, FLOAT, exposure_bias_dusk, PROPERTY_HINT_RANGE, "-8.0,8.0,0.1,suffix:EV");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, FLOAT, exposure_bias_night, PROPERTY_HINT_RANGE, "-8.0,8.0,0.1,suffix:EV");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, FLOAT, exposure_bias_cloudy, PROPERTY_HINT_RANGE, "-8.0,8.0,0.1,suffix:EV");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, FLOAT, exposure_bias_foggy, PROPERTY_HINT_RANGE, "-8.0,8.0,0.1,suffix:EV");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, FLOAT, exposure_bias_dusty, PROPERTY_HINT_RANGE, "-8.0,8.0,0.1,suffix:EV");

	ADD_GROUP("Nighttime Dust", "");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, OBJECT, dust_night_exposure, PROPERTY_HINT_RESOURCE_TYPE, "CameraAttributesPractical");
	ADD_GROUP("Nighttime Storm", "");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, OBJECT, night_storm, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyNightStormSettings");

	ADD_GROUP("Above Volumetric Clouds", "");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, BOOL, above_clouds_enabled, PROPERTY_HINT_NONE, "");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, FLOAT, suppression_start, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, FLOAT, suppression_end, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, FLOAT, rain_multiplier, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, FLOAT, snow_multiplier, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, FLOAT, dust_multiplier, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, FLOAT, fog_multiplier, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, FLOAT, thunder_multiplier, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, FLOAT, wind_multiplier, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");

	ADD_GROUP("Water Surfaces", "");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, BOOL, global_water_enabled, PROPERTY_HINT_NONE, "");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, FLOAT, global_water_level, PROPERTY_HINT_RANGE, "-1000000.0,1000000.0,0.1,suffix:m");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, BOOL, local_water_regions_enabled, PROPERTY_HINT_NONE, "");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, BOOL, suppress_screen_underwater, PROPERTY_HINT_NONE, "");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, BOOL, force_underwater_audio_occlusion, PROPERTY_HINT_NONE, "");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, BOOL, wet_screen_on_emerge, PROPERTY_HINT_NONE, "");
	BIND_EXPOSURE_PROPERTY(DynamicSkyExposureSettings, FLOAT, emerging_runtime_delay_seconds, PROPERTY_HINT_RANGE, "0.0,30.0,0.1,suffix:s");

	ClassDB::bind_method(D_METHOD("get_exposure_bias", "sun_elevation", "cloud_coverage", "fog_amount", "dust"), &DynamicSkyExposureSettings::get_exposure_bias);
}

void DynamicSkyExposureSettings::set_exposure_bias_day(double p_value) {
	exposure_bias_day = std::clamp(p_value, -8.0, 8.0);
	emit_changed();
}

void DynamicSkyExposureSettings::set_exposure_bias_dusk(double p_value) {
	exposure_bias_dusk = std::clamp(p_value, -8.0, 8.0);
	emit_changed();
}

void DynamicSkyExposureSettings::set_exposure_bias_night(double p_value) {
	exposure_bias_night = std::clamp(p_value, -8.0, 8.0);
	emit_changed();
}

void DynamicSkyExposureSettings::set_exposure_bias_cloudy(double p_value) {
	exposure_bias_cloudy = std::clamp(p_value, -8.0, 8.0);
	emit_changed();
}

void DynamicSkyExposureSettings::set_exposure_bias_foggy(double p_value) {
	exposure_bias_foggy = std::clamp(p_value, -8.0, 8.0);
	emit_changed();
}

void DynamicSkyExposureSettings::set_exposure_bias_dusty(double p_value) {
	exposure_bias_dusty = std::clamp(p_value, -8.0, 8.0);
	emit_changed();
}

double DynamicSkyExposureSettings::get_exposure_bias(double p_sun_elevation, double p_cloud_coverage, double p_fog_amount, double p_dust) {
	return SkyWeatherExposureNative::calculate_bias(Ref<Resource>(this), p_sun_elevation, p_cloud_coverage, p_fog_amount, p_dust);
}

DynamicSkyWeatherExposure::DynamicSkyWeatherExposure() {
	observer_state.instantiate();
}

void DynamicSkyWeatherExposure::_bind_methods() {
	BIND_EXPOSURE_PROPERTY(DynamicSkyWeatherExposure, OBJECT, settings, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyExposureSettings");
	ClassDB::bind_method(D_METHOD("clear_observer"), &DynamicSkyWeatherExposure::clear_observer);
	ClassDB::bind_method(D_METHOD("get_night_storm_weight", "rain", "sun_height"), &DynamicSkyWeatherExposure::get_night_storm_weight);
	ClassDB::bind_method(D_METHOD("update_camera_exposure", "camera", "dust", "sun_height", "storm_weight", "delta", "cloud_coverage", "fog_amount", "interior_bias"),
			&DynamicSkyWeatherExposure::update_camera_exposure, DEFVAL(0.0), DEFVAL(0.0), DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("update_exposure_bias", "environment", "dust", "sun_elevation", "cloud_coverage", "fog_amount"), &DynamicSkyWeatherExposure::update_exposure_bias);
	ClassDB::bind_method(D_METHOD("clear_exposure_bias"), &DynamicSkyWeatherExposure::clear_exposure_bias);
	ClassDB::bind_method(D_METHOD("update_dust_exposure", "camera", "dust", "sun_height"), &DynamicSkyWeatherExposure::update_dust_exposure);
	ClassDB::bind_method(D_METHOD("hold_night_storm_exposure"), &DynamicSkyWeatherExposure::hold_night_storm_exposure);
	ClassDB::bind_method(D_METHOD("get_night_storm_grade", "camera", "weight"), &DynamicSkyWeatherExposure::get_night_storm_grade);
	ClassDB::bind_method(D_METHOD("filter_view", "weather", "observer", "rig_origin", "cloud_base_km", "cloud_thickness_km", "cloud_mode", "space_mode"),
			&DynamicSkyWeatherExposure::filter_view, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("get_above_cloud_suppression", "observer", "rig_origin", "cloud_base_km", "cloud_thickness_km", "cloud_mode", "space_mode"),
			&DynamicSkyWeatherExposure::get_above_cloud_suppression, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("get_water_level_at", "world_position"), &DynamicSkyWeatherExposure::get_water_level_at);
	ClassDB::bind_method(D_METHOD("is_underwater_at", "world_position"), &DynamicSkyWeatherExposure::is_underwater_at);
	ClassDB::bind_method(D_METHOD("get_airborne_exposure", "observer", "rig_origin", "cloud_base_km", "cloud_thickness_km", "cloud_mode", "space_mode"),
			&DynamicSkyWeatherExposure::get_airborne_exposure, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("should_wet_on_emerge", "was_underwater", "now_underwater"), &DynamicSkyWeatherExposure::should_wet_on_emerge);
	ClassDB::bind_method(D_METHOD("update_cloud_interior", "camera", "sky_material", "environment", "rig_origin", "volumetric_view", "fog_length"),
			&DynamicSkyWeatherExposure::update_cloud_interior, DEFVAL(0.0));
}

#undef BIND_EXPOSURE_PROPERTY

void DynamicSkyWeatherExposure::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_READY:
			observer_state->reset_runtime();
			set_process(true);
			break;
		case NOTIFICATION_PROCESS:
			observer_state->advance(get_process_delta_time());
			break;
		case NOTIFICATION_EXIT_TREE:
			clear_observer();
			break;
	}
}

void DynamicSkyWeatherExposure::set_settings(const Ref<DynamicSkyExposureSettings> &p_value) {
	settings = p_value;
	observer_state->set_settings(settings);
}

void DynamicSkyWeatherExposure::update_camera_exposure(Camera3D *p_camera, double p_dust, double p_sun_height, double p_storm_weight,
		double p_delta, double p_cloud_coverage, double p_fog_amount, double p_interior_bias) {
	observer_state->update_camera_exposure(p_camera, p_dust, p_sun_height, p_storm_weight, p_delta, p_cloud_coverage, p_fog_amount, p_interior_bias);
}

void DynamicSkyWeatherExposure::update_exposure_bias(const Ref<Environment> &p_environment, double p_dust, double p_sun_elevation,
		double p_cloud_coverage, double p_fog_amount) {
	observer_state->update_exposure_bias(p_environment, p_dust, p_sun_elevation, p_cloud_coverage, p_fog_amount);
}

void DynamicSkyWeatherExposure::update_dust_exposure(Camera3D *p_camera, double p_dust, double p_sun_height) {
	update_camera_exposure(p_camera, p_dust, p_sun_height, 0.0, 0.0);
}

DynamicSkyWeatherExposure::WeatherChannels DynamicSkyWeatherExposure::filter_view(const WeatherChannels &p_weather,
		const Vector3 &p_observer, const Vector3 &p_rig_origin, double p_cloud_base_km, double p_cloud_thickness_km, int p_cloud_mode, bool p_space_mode) {
	return observer_state->filter_view(this, p_weather, p_observer, p_rig_origin, p_cloud_base_km, p_cloud_thickness_km, p_cloud_mode, p_space_mode);
}

double DynamicSkyWeatherExposure::get_above_cloud_suppression(const Vector3 &p_observer, const Vector3 &p_rig_origin,
		double p_cloud_base_km, double p_cloud_thickness_km, int p_cloud_mode, bool p_space_mode) const {
	return observer_state->get_above_cloud_suppression(p_observer, p_rig_origin, p_cloud_base_km, p_cloud_thickness_km, p_cloud_mode, p_space_mode);
}

double DynamicSkyWeatherExposure::get_airborne_exposure(const Vector3 &p_observer, const Vector3 &p_rig_origin,
		double p_cloud_base_km, double p_cloud_thickness_km, int p_cloud_mode, bool p_space_mode) {
	return observer_state->get_airborne_exposure(this, p_observer, p_rig_origin, p_cloud_base_km, p_cloud_thickness_km, p_cloud_mode, p_space_mode);
}

void DynamicSkyWeatherExposure::update_cloud_interior(Camera3D *p_camera, const Ref<ShaderMaterial> &p_sky_material,
		const Ref<Environment> &p_environment, const Vector3 &p_rig_origin, bool p_volumetric_view, double p_fog_length) {
	if (p_volumetric_view && cloud_interior_shader.is_null()) {
		cloud_interior_shader = ResourceLoader::get_singleton()->load("res://addons/dynamic_sky/weather/exposure/cloud_interior_fog.gdshader");
	}
	observer_state->update_cloud_interior(this, p_camera, p_sky_material, p_environment, p_rig_origin, p_volumetric_view, cloud_interior_shader, p_fog_length);
}

void register_exposure_types() {
	ClassDB::register_class<SkyWeatherExposureNative>();
	ClassDB::register_class<DynamicSkyNightStormSettings>();
	ClassDB::register_class<DynamicSkyExposureSettings>();
	ClassDB::register_class<DynamicSkyWeatherExposure>();
	ClassDB::register_class<DynamicSkyWaterRegion>();
}

} // namespace dynamic_sky

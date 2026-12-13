#include "dynamic_sky_node.hpp"

#include "airborne_lightning_settings.hpp"
#include "atmosphere_settings.hpp"
#include "audio_settings.hpp"
#include "celestial.hpp"
#include "celestial_resources.hpp"
#include "climate_resources.hpp"
#include "cloud_settings.hpp"
#include "dynamic_sky_configuration.hpp"
#include "exposure.hpp"
#include "live_weather.hpp"
#include "precipitation_settings.hpp"
#include "radial.hpp"
#include "rainbow_settings.hpp"
#include "rendering_helpers.hpp"
#include "start_weather_overrides.hpp"
#include "surface_resources.hpp"
#include "surface_weather.hpp"
#include "weather_effect_settings.hpp"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/random_number_generator.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>

namespace dynamic_sky {

using namespace godot;
using ResourceRef = Ref<Resource>;
using CelestialRef = Ref<DynamicSkyCelestialSettings>;
using PlanetArray = TypedArray<DynamicSkyPlanet>;
using SkyLookRef = Ref<DynamicSkyLookSettings>;
using WeatherProfileRef = Ref<DynamicSkyWeather>;
using WeatherOverridesRef = Ref<DynamicSkyStartWeatherOverrides>;
using WeatherPresetArray = TypedArray<DynamicSkyWeather>;

// This list keeps defaults, binding order, and Inspector metadata together.
#define SKY_RIG_FIELDS(FIELD, GROUP, SUBGROUP) \
	GROUP("Configuration") \
	FIELD(configuration, Ref<DynamicSkyConfiguration>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyConfiguration", PROPERTY_USAGE_DEFAULT, Variant()) \
	GROUP("Clock") \
	FIELD(time_of_day, double, Variant::FLOAT, PROPERTY_HINT_RANGE, "0.0,24.0,0.01,suffix:h", PROPERTY_USAGE_DEFAULT, 9.6) \
	FIELD(day_length_seconds, double, Variant::FLOAT, PROPERTY_HINT_RANGE, "0.0,3600.0,1.0,or_greater,suffix:s", PROPERTY_USAGE_DEFAULT, 0.0) \
	FIELD(clock_settings, Ref<DynamicSkyClockSettings>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyClockSettings", PROPERTY_USAGE_DEFAULT, Variant()) \
	FIELD(use_system_time, bool, Variant::BOOL, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT, false) \
	FIELD(latitude, double, Variant::FLOAT, PROPERTY_HINT_RANGE, "-89.0,89.0,0.1,degrees", PROPERTY_USAGE_DEFAULT, 30.0) \
	FIELD(north_rotation, double, Variant::FLOAT, PROPERTY_HINT_RANGE, "-180.0,180.0,0.1,degrees", PROPERTY_USAGE_DEFAULT, 0.0) \
	FIELD(astronomy, Ref<DynamicSkyAstronomy>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyAstronomy", PROPERTY_USAGE_DEFAULT, Variant()) \
	GROUP("Celestial Appearance") \
	FIELD(celestial_settings, CelestialRef, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyCelestialSettings", PROPERTY_USAGE_DEFAULT, Variant()) \
	FIELD(additional_planets, PlanetArray, Variant::ARRAY, PROPERTY_HINT_TYPE_STRING, "24/17:DynamicSkyPlanet", PROPERTY_USAGE_DEFAULT, PlanetArray()) \
	GROUP("Weather") \
	FIELD(start_weather, WeatherProfileRef, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWeather", PROPERTY_USAGE_DEFAULT, Variant()) \
	FIELD(override_start_weather, bool, Variant::BOOL, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT, false) \
	FIELD(start_weather_overrides, WeatherOverridesRef, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyStartWeatherOverrides", PROPERTY_USAGE_DEFAULT, Variant()) \
	FIELD(weather_presets, WeatherPresetArray, Variant::ARRAY, PROPERTY_HINT_ARRAY_TYPE, "DynamicSkyWeather", PROPERTY_USAGE_STORAGE, Array()) \
	GROUP("Camera Weather Exposure") \
	FIELD(exposure_settings, Ref<DynamicSkyExposureSettings>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyExposureSettings", PROPERTY_USAGE_DEFAULT, Variant()) \
	GROUP("Interior Adjustments") \
	FIELD(interior_adjustments, Ref<DynamicSkyInteriorAdjustments>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyInteriorAdjustments", PROPERTY_USAGE_DEFAULT, Variant()) \
	GROUP("Climate and Automation") \
	FIELD(climate, Ref<DynamicSkyClimate>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyClimate", PROPERTY_USAGE_DEFAULT, Variant()) \
	FIELD(radial_storm_spawning, Ref<DynamicSkyRadialStormSpawning>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyRadialStormSpawning", PROPERTY_USAGE_DEFAULT, Variant()) \
	GROUP("Sky Rendering") \
	FIELD(cloud_drift_scale, double, Variant::FLOAT, PROPERTY_HINT_RANGE, "0.0,0.01,0.0001,or_greater", PROPERTY_USAGE_DEFAULT, 0.001) \
	FIELD(cloud_settings, Ref<DynamicSkyCloudSettings>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyCloudSettings", PROPERTY_USAGE_DEFAULT, Variant()) \
	FIELD(look_settings, SkyLookRef, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyLookSettings", PROPERTY_USAGE_DEFAULT, Variant()) \
	FIELD(cloud_mode, int64_t, Variant::INT, PROPERTY_HINT_ENUM, "Material Default:-1,Volumetric:0,Static:1,Clear:2,Dynamic 2D:3,Space:4", PROPERTY_USAGE_DEFAULT, -1) \
	FIELD(color_mode, int64_t, Variant::INT, PROPERTY_HINT_ENUM, "Material Default:-1,Sky Atmosphere:0,Simplified Color:1", PROPERTY_USAGE_DEFAULT, -1) \
	FIELD(volumetric_quality, int64_t, Variant::INT, PROPERTY_HINT_ENUM, "Material Default:-1,Balanced:0,High:1", PROPERTY_USAGE_DEFAULT, -1) \
	FIELD(cloud_shadow_settings, Ref<DynamicSkyCloudShadowSettings>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyCloudShadowSettings", PROPERTY_USAGE_DEFAULT, Variant()) \
	GROUP("Shared Weather Effects") \
	SUBGROUP("Wind Simulation") \
	FIELD(wind_settings, Ref<DynamicSkyWindSettings>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWindSettings", PROPERTY_USAGE_DEFAULT, Variant()) \
	SUBGROUP("Atmospheric Optics") \
	FIELD(rainbow_settings, Ref<DynamicSkyRainbowSettings>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyRainbowSettings", PROPERTY_USAGE_DEFAULT, Variant()) \
	SUBGROUP("Precipitation") \
	FIELD(rain_settings, Ref<DynamicSkyRainSettings>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyRainSettings", PROPERTY_USAGE_DEFAULT, Variant()) \
	FIELD(snow_settings, Ref<DynamicSkySnowSettings>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkySnowSettings", PROPERTY_USAGE_DEFAULT, Variant()) \
	SUBGROUP("Shared Particle Settings") \
	FIELD(particle_settings, Ref<DynamicSkyParticleSettings>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyParticleSettings", PROPERTY_USAGE_DEFAULT, Variant()) \
	FIELD(precipitation_camera, Camera3D *, Variant::OBJECT, PROPERTY_HINT_NODE_TYPE, "Camera3D", PROPERTY_USAGE_DEFAULT, Variant()) \
	FIELD(precipitation_surface_collision, bool, Variant::BOOL, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT, true) \
	FIELD(snow_contact_enabled, bool, Variant::BOOL, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT, true) \
	SUBGROUP("Airborne Weather") \
	FIELD(airborne_settings, Ref<DynamicSkyAirborneSettings>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyAirborneSettings", PROPERTY_USAGE_DEFAULT, Variant()) \
	FIELD(wind_fog_settings, Ref<DynamicSkyWindFogSettings>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWindFogSettings", PROPERTY_USAGE_DEFAULT, Variant()) \
	SUBGROUP("Screen Weather") \
	FIELD(screen_settings, Ref<DynamicSkyScreenSettings>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyScreenSettings", PROPERTY_USAGE_DEFAULT, Variant()) \
	FIELD(screen_camera, Camera3D *, Variant::OBJECT, PROPERTY_HINT_NODE_TYPE, "Camera3D", PROPERTY_USAGE_DEFAULT, Variant()) \
	SUBGROUP("Wind Effects") \
	FIELD(wind_shake_settings, Ref<DynamicSkyWindShakeSettings>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWindShakeSettings", PROPERTY_USAGE_DEFAULT, Variant()) \
	FIELD(wind_shake_camera, Camera3D *, Variant::OBJECT, PROPERTY_HINT_NODE_TYPE, "Camera3D", PROPERTY_USAGE_DEFAULT, Variant()) \
	FIELD(wind_shake_enabled, bool, Variant::BOOL, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT, false) \
	FIELD(wind_debris_settings, Ref<DynamicSkyWindDebrisSettings>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWindDebrisSettings", PROPERTY_USAGE_DEFAULT, Variant()) \
	FIELD(wind_debris_camera, Camera3D *, Variant::OBJECT, PROPERTY_HINT_NODE_TYPE, "Camera3D", PROPERTY_USAGE_DEFAULT, Variant()) \
	SUBGROUP("Weather Audio") \
	FIELD(weather_audio_settings, Ref<DynamicSkyWeatherAudioSettings>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWeatherAudioSettings", PROPERTY_USAGE_DEFAULT, Variant()) \
	FIELD(audio_listener, Node3D *, Variant::OBJECT, PROPERTY_HINT_NODE_TYPE, "Node3D", PROPERTY_USAGE_DEFAULT, Variant()) \
	SUBGROUP("Lightning Strikes") \
	FIELD(lightning_settings, Ref<DynamicSkyLightningSettings>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyLightningSettings", PROPERTY_USAGE_DEFAULT, Variant()) \
	FIELD(lightning_observer, Node3D *, Variant::OBJECT, PROPERTY_HINT_NODE_TYPE, "Node3D", PROPERTY_USAGE_DEFAULT, Variant()) \
	GROUP("Material Effects") \
	FIELD(material_weather_settings, Ref<DynamicSkyMaterialWeatherSettings>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyMaterialWeatherSettings", PROPERTY_USAGE_DEFAULT, Variant()) \
	GROUP("Temperature") \
	FIELD(day_temperature, double, Variant::FLOAT, PROPERTY_HINT_RANGE, "-60.0,60.0,0.1,suffix:°C", PROPERTY_USAGE_DEFAULT, 18.0) \
	FIELD(night_temperature, double, Variant::FLOAT, PROPERTY_HINT_RANGE, "-80.0,60.0,0.1,suffix:°C", PROPERTY_USAGE_DEFAULT, 7.0) \
	GROUP("Lighting") \
	FIELD(sun_energy, double, Variant::FLOAT, PROPERTY_HINT_RANGE, "0.0,8.0,0.01,or_greater", PROPERTY_USAGE_DEFAULT, 1.25) \
	FIELD(moon_energy, double, Variant::FLOAT, PROPERTY_HINT_RANGE, "0.0,2.0,0.01,or_greater", PROPERTY_USAGE_DEFAULT, 0.18) \
	FIELD(daylight_color, Color, Variant::COLOR, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT, Color(1.0, 0.94, 0.85)) \
	FIELD(moon_light_color, Color, Variant::COLOR, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT, Color(0.69846177, 0.77201432, 0.93793751)) \
	FIELD(sunset_light_color, Color, Variant::COLOR, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT, Color(1.0, 0.48, 0.23)) \
	FIELD(day_fog_color, Color, Variant::COLOR, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT, Color(0.59, 0.67, 0.76)) \
	FIELD(night_fog_color, Color, Variant::COLOR, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT, Color(0.10, 0.15, 0.24)) \
	FIELD(overcast_fog_color, Color, Variant::COLOR, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT, Color(0.48, 0.54, 0.63)) \
	FIELD(dust_fog_color, Color, Variant::COLOR, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT, Color(0.62, 0.53, 0.43)) \
	FIELD(lightning_energy, double, Variant::FLOAT, PROPERTY_HINT_RANGE, "0.0,5.0,0.01,or_greater", PROPERTY_USAGE_DEFAULT, 1.45) \
	FIELD(lightning_duration, double, Variant::FLOAT, PROPERTY_HINT_RANGE, "0.05,1.0,0.01,suffix:s", PROPERTY_USAGE_DEFAULT, 0.26) \
	GROUP("Height Fog") \
	FIELD(drive_height_fog_from_weather, bool, Variant::BOOL, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT, false) \
	GROUP("Volumetric Fog") \
	FIELD(volumetric_fog_settings, Ref<DynamicSkyVolumetricFogSettings>, Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyVolumetricFogSettings", PROPERTY_USAGE_DEFAULT, Variant())

enum class RigField : size_t {
#define FIELD(name, type, variant_type, hint, hint_text, usage, value) name,
#define GROUP(label)
#define SUBGROUP(label)
	SKY_RIG_FIELDS(FIELD, GROUP, SUBGROUP)
#undef FIELD
#undef GROUP
#undef SUBGROUP
	count,
};

namespace {

constexpr auto FACTORY_WEATHER = "res://addons/dynamic_sky/configuration/factory_weather.tres";
constexpr auto WEATHER_LIBRARY = "res://addons/dynamic_sky/presets/weather_library.tres";
constexpr auto EXPOSURE_DEFAULT = "res://addons/dynamic_sky/weather/exposure/exposure_settings.tres";
constexpr auto WIND_DEFAULT = "res://addons/dynamic_sky/weather/wind/wind_settings.tres";
constexpr auto MATERIAL_DEFAULT = "res://addons/dynamic_sky/surfaces/material_weather_settings.tres";

struct EffectBinding {
	RigField field;
	const char *name;
	const char *path;
	const char *target;
};

constexpr EffectBinding EFFECT_BINDINGS[] = {
	{ RigField::rain_settings, "rain_settings", "Precipitation/Rain", "settings" },
	{ RigField::cloud_shadow_settings, "cloud_shadow_settings", "CloudShadows", "" },
	{ RigField::snow_settings, "snow_settings", "Precipitation/Snowfall", "settings" },
	{ RigField::airborne_settings, "airborne_settings", "AirborneWeather", "" },
	{ RigField::wind_fog_settings, "wind_fog_settings", "AirborneWeather", "wind_fog_settings" },
	{ RigField::screen_settings, "screen_settings", "ScreenWeather", "settings" },
	{ RigField::wind_shake_settings, "wind_shake_settings", "WindCameraShake", "settings" },
	{ RigField::wind_debris_settings, "wind_debris_settings", "WindDebris", "" },
	{ RigField::weather_audio_settings, "weather_audio_settings", "WeatherAudio", "" },
	{ RigField::lightning_settings, "lightning_settings", "LightningStrikes", "" },
};

constexpr const char *CONFIGURATION_REFERENCES[] = {
	"astronomy", "start_weather", "start_weather_overrides", "override_start_weather",
	"climate", "wind_settings", "weather_presets", "exposure_settings",
	"clock_settings", "celestial_settings", "additional_planets", "cloud_settings", "look_settings",
	"rainbow_settings", "snow_settings", "airborne_settings", "wind_fog_settings",
	"screen_settings", "wind_shake_settings", "wind_debris_settings",
	"weather_audio_settings", "lightning_settings", "material_weather_settings",
	"rain_settings", "particle_settings", "cloud_shadow_settings", "radial_storm_spawning",
	"volumetric_fog_settings", "interior_adjustments",
};

constexpr const char *EFFECT_SCALAR_FIELDS[] = {
	"precipitation_surface_collision", "snow_contact_enabled", "wind_shake_enabled",
};

constexpr const char *NATIVE_HELPER_FIELDS[] = {
	"_weather", "_clock", "_radial_storm_scheduler", "_planet_lighting", "_material_weather",
	"_preview_material_weather", "_editor_sky_material",
};

struct RigChild {
	const char *field;
	const char *path;
};

constexpr RigChild RIG_CHILDREN[] = {
	{ "_sun", "Sun" },
	{ "_moon", "Moon" },
	{ "_lightning", "Lightning" },
	{ "_strikes", "LightningStrikes" },
	{ "_cloud_shadows", "CloudShadows" },
	{ "_precipitation", "Precipitation" },
	{ "_audio", "WeatherAudio" },
	{ "_airborne", "AirborneWeather" },
	{ "_wind_debris", "WindDebris" },
	{ "_screen_weather", "ScreenWeather" },
	{ "_modifiers", "Modifiers" },
	{ "_exposure", "WeatherExposure" },
};

template <size_t Size>
Array property_names(const char *const (&names)[Size]) {
	Array result;
	for (const char *name : names) {
		result.push_back(StringName(name));
	}
	return result;
}

Dictionary effect_bindings() {
	Dictionary result;
	for (const auto &binding : EFFECT_BINDINGS) {
		result[StringName(binding.name)] = Array::make(NodePath(binding.path), StringName(binding.target));
	}
	return result;
}

ResourceRef load_resource(const char *path) {
	ResourceLoader *loader = ResourceLoader::get_singleton();
	return loader->exists(path) ? loader->load(path) : ResourceRef();
}

template <typename T>
Ref<T> instantiate_helper() {
	Ref<T> helper;
	helper.instantiate();
	return helper;
}

WeatherPresetArray default_weather_presets() {
	const Ref<DynamicSkyWeatherLibrary> library = load_resource(WEATHER_LIBRARY);
	WeatherPresetArray presets;
	if (library.is_valid()) {
		presets.assign(library->get_presets());
	}
	return presets;
}

const char *resource_changed_callback(RigField field) {
	switch (field) {
		case RigField::configuration: return "_apply_configuration";
		case RigField::clock_settings: return "_clock_settings_changed";
		case RigField::astronomy:
		case RigField::celestial_settings: return "_celestial_changed";
		case RigField::start_weather:
		case RigField::start_weather_overrides: return "_start_weather_changed";
		case RigField::climate: return "_climate_settings_changed";
		case RigField::cloud_settings: return "_cloud_authoring_changed";
		case RigField::look_settings: return "_redraw_authored_sky";
		case RigField::rainbow_settings: return "_rainbow_settings_changed";
		case RigField::volumetric_fog_settings:
		case RigField::interior_adjustments:
		case RigField::particle_settings:
		case RigField::material_weather_settings: return "_effect_settings_changed";
		default: break;
	}
	for (const auto &binding : EFFECT_BINDINGS) {
		if (binding.field == field) {
			return "_effect_settings_changed";
		}
	}
	return nullptr;
}

bool editor_hint() {
	return Engine::get_singleton()->is_editor_hint();
}

} // namespace

DynamicSky::DynamicSky() : fields(static_cast<size_t>(RigField::count)) {
#define FIELD(name, type, variant_type, hint, hint_text, usage, value) fields[static_cast<size_t>(RigField::name)] = Variant(value);
#define GROUP(label)
#define SUBGROUP(label)
	SKY_RIG_FIELDS(FIELD, GROUP, SUBGROUP)
#undef FIELD
#undef GROUP
#undef SUBGROUP

	for (const auto &child : RIG_CHILDREN) {
		state[StringName(child.field)] = Variant();
	}
	for (const char *name : NATIVE_HELPER_FIELDS) {
		state[StringName(name)] = Variant();
	}

	for (const char *name : { "_effect_fallbacks", "_cloud_authored_parameters", "_planet_parameters",
				 "_sky_parameter_bases", "_astronomy_state", "_configuration_values", "_configuration_references",
				 "_template_environment_values", "_view_weather" }) {
		state[StringName(name)] = Dictionary();
	}
	for (const char *name : { "_applying_effect_authoring", "_advancing_clock", "_planets_follow_celestials",
				 "_cloud_projector_active", "_template_environment_captured", "_has_scene_environment_override",
				 "_applying_startup_configuration", "_observer_underwater", "_wet_on_emerge_pending" }) {
		state[StringName(name)] = false;
	}
	for (const char *name : { "_cloud_offset_x", "_cloud_offset_z", "_cloud_clock_origin", "_cloud_motion_seconds",
				 "_wind_phase", "_wind_direction_elapsed", "_rainbow_moisture", "_flash_remaining",
				 "_flash_intensity", "_lightning_budget", "_climate_time_remaining", "_preview_material_refresh" }) {
		state[StringName(name)] = 0.0;
	}
	for (const char *name : { "_cloud_startup_offsets", "_wisp_motion", "_planet_sun_direction",
				 "_planet_moon_direction", "_flash_world_position", "_editor_weather_position" }) {
		state[StringName(name)] = Vector3();
	}
	for (const char *name : { "_calendar_day_offset", "_editor_shader_refresh_at", "_exposure_camera_id" }) {
		state[StringName(name)] = int64_t(0);
	}
	for (const char *name : { "_environment", "_native_sky", "_native_sky_material", "_sky_material", "_scene_environment",
				 "_template_environment", "_editor_weather_camera", "_preview_precipitation", "_preview_airborne",
				 "_preview_wind_debris", "_preview_lightning", "_preview_sheet_light", "_resolved_start_weather" }) {
		state[StringName(name)] = Variant();
	}

	state["_planet_parameters_dirty"] = true;
	state["_planet_warnings"] = PackedStringArray();
	state["_preview_surfaces"] = Array();
	state["_sheet_light_base_color"] = Color(1.0, 1.0, 1.0);
	state["_airborne_exposure"] = 1.0;
	state["_thunder_exposure"] = 1.0;
	state["_cloud_run_seed"] = UtilityFunctions::randi();
	Ref<RandomNumberGenerator> lightning_rng;
	Ref<RandomNumberGenerator> climate_rng;
	lightning_rng.instantiate();
	climate_rng.instantiate();
	state["_lightning_rng"] = lightning_rng;
	state["_climate_rng"] = climate_rng;
}

void DynamicSky::_bind_methods() {
#define FIELD(name, type, variant_type, hint, hint_text, usage, value) \
	ClassDB::bind_method(D_METHOD("_get_rig_" #name), &DynamicSky::get_authored_property<RigField::name, type>); \
	ClassDB::bind_method(D_METHOD("_set_rig_" #name, "value"), &DynamicSky::set_authored_property<RigField::name, type>); \
	ADD_PROPERTY(PropertyInfo(variant_type, #name, hint, String::utf8(hint_text), usage), "_set_rig_" #name, "_get_rig_" #name);
#define GROUP(label) ADD_GROUP(label, "");
#define SUBGROUP(label) ADD_SUBGROUP(label, "");
	SKY_RIG_FIELDS(FIELD, GROUP, SUBGROUP)
#undef FIELD
#undef GROUP
#undef SUBGROUP

	ClassDB::bind_method(D_METHOD("_starting_profile"), &DynamicSky::starting_profile);
	ClassDB::bind_method(D_METHOD("_apply_configuration"), &DynamicSky::apply_root_configuration);
	ClassDB::bind_method(D_METHOD("_apply_effect_authoring"), &DynamicSky::apply_root_effect_authoring);
	ClassDB::bind_method(D_METHOD("_effect_settings_changed"), &DynamicSky::on_effect_settings_changed);
	ClassDB::bind_method(D_METHOD("_climate_settings_changed"), &DynamicSky::on_climate_settings_changed);
	ClassDB::bind_method(D_METHOD("capture_state"), &DynamicSky::capture_state);

	const PropertyInfo profile(Variant::OBJECT, "profile", PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWeather", PROPERTY_USAGE_DEFAULT, "DynamicSkyWeather");
	ADD_SIGNAL(MethodInfo("weather_transition_finished", profile));
	ADD_SIGNAL(MethodInfo("editor_weather_authored", profile));
	ADD_SIGNAL(MethodInfo("editor_hour_authored", PropertyInfo(Variant::FLOAT, "hour")));
	ADD_SIGNAL(MethodInfo("civil_hour_changed", PropertyInfo(Variant::INT, "hour"), PropertyInfo(Variant::INT, "day_offset")));
	ADD_SIGNAL(MethodInfo("civil_date_changed", PropertyInfo(Variant::DICTIONARY, "date")));
	ADD_SIGNAL(MethodInfo("sunrise", PropertyInfo(Variant::INT, "day_offset"), PropertyInfo(Variant::FLOAT, "hour")));
	ADD_SIGNAL(MethodInfo("sunset", PropertyInfo(Variant::INT, "day_offset"), PropertyInfo(Variant::FLOAT, "hour")));
	ADD_SIGNAL(MethodInfo("midnight", PropertyInfo(Variant::INT, "day_offset")));
	ADD_SIGNAL(MethodInfo("lightning_struck", PropertyInfo(Variant::VECTOR3, "world_position"), PropertyInfo(Variant::FLOAT, "intensity")));

	ClassDB::bind_integer_constant(get_class_static(), "CloudMode", "MATERIAL_DEFAULT", -1);
	ClassDB::bind_integer_constant(get_class_static(), "CloudMode", "VOLUMETRIC", VOLUMETRIC);
	ClassDB::bind_integer_constant(get_class_static(), "CloudMode", "STATIC", STATIC);
	ClassDB::bind_integer_constant(get_class_static(), "CloudMode", "CLEAR", CLEAR);
	ClassDB::bind_integer_constant(get_class_static(), "CloudMode", "DYNAMIC_2D", DYNAMIC_2D);
	ClassDB::bind_integer_constant(get_class_static(), "CloudMode", "SPACE", SPACE);
	ClassDB::bind_integer_constant(get_class_static(), "ColorMode", "COLOR_MATERIAL_DEFAULT", -1);
	ClassDB::bind_integer_constant(get_class_static(), "ColorMode", "SKY_ATMOSPHERE", 0);
	ClassDB::bind_integer_constant(get_class_static(), "ColorMode", "SIMPLIFIED_COLOR", 1);
}

void DynamicSky::initialize_resources() {
	if (resources_initialized) {
		return;
	}
	resources_initialized = true;
	state["_weather"] = instantiate_helper<SkyWeatherStateNative>();
	state["_clock"] = instantiate_helper<SkyClockNative>();
	state["_radial_storm_scheduler"] = instantiate_helper<SkyRadialStormSchedulerNative>();
	state["_planet_lighting"] = instantiate_helper<SkyPlanetLightingNative>();
	state["_material_weather"] = instantiate_helper<SkyMaterialWeatherBindingNative>();
	state["_preview_material_weather"] = instantiate_helper<SkyMaterialWeatherPreviewNative>();
	state["_editor_sky_material"] = instantiate_helper<SkyEditorMaterialNative>();

	const ResourceRef factory = load_resource(FACTORY_WEATHER);
	const ResourceRef starting = factory.is_valid() ? factory->duplicate(true) : ResourceRef();
	fields[static_cast<size_t>(RigField::start_weather)] = starting;
	watch_resource(ResourceRef(), starting, "_start_weather_changed");
	fields[static_cast<size_t>(RigField::weather_presets)] = default_weather_presets();
	fields[static_cast<size_t>(RigField::exposure_settings)] = load_resource(EXPOSURE_DEFAULT);
	fields[static_cast<size_t>(RigField::wind_settings)] = load_resource(WIND_DEFAULT);
	fields[static_cast<size_t>(RigField::material_weather_settings)] = load_resource(MATERIAL_DEFAULT);
	watch_resource(ResourceRef(), fields[static_cast<size_t>(RigField::material_weather_settings)], "_effect_settings_changed");
}

const Variant &DynamicSky::get_field(RigField field) const {
	const_cast<DynamicSky *>(this)->initialize_resources();
	return fields[static_cast<size_t>(field)];
}

bool DynamicSky::_get(const StringName &name, Variant &value) const {
	if (!state.has(name)) {
		return false;
	}
	const_cast<DynamicSky *>(this)->initialize_resources();
	value = state[name];
	return true;
}

bool DynamicSky::_set(const StringName &name, const Variant &value) {
	if (!state.has(name)) {
		return false;
	}
	initialize_resources();
	state[name] = value;
	return true;
}

void DynamicSky::watch_resource(const Variant &previous, const Variant &next, const char *method) {
	const ResourceRef old_resource = previous;
	const ResourceRef new_resource = next;
	const Callable callback(this, method);
	if (old_resource.is_valid() && old_resource->is_connected("changed", callback)) {
		old_resource->disconnect("changed", callback);
	}
	if (new_resource.is_valid() && !new_resource->is_connected("changed", callback)) {
		new_resource->connect("changed", callback);
	}
}

void DynamicSky::set_field(RigField field, const Variant &value) {
	initialize_resources();
	Variant &stored = fields[static_cast<size_t>(field)];
	const char *watcher = resource_changed_callback(field);
	if (field == RigField::configuration && stored == value) {
		return;
	}
	if (watcher) {
		watch_resource(stored, value, watcher);
	}

	switch (field) {
		case RigField::configuration:
			stored = value;
			notify_property_list_changed();
			if (is_node_ready()) {
				Dictionary(state["_configuration_values"]).clear();
				Dictionary(state["_configuration_references"]).clear();
				apply_root_configuration();
			}
			break;
		case RigField::time_of_day: {
			const double hour = Math::fposmod(double(value), 24.0);
			const bool authored = editor_hint() && is_node_ready() && !bool(state["_advancing_clock"]) && !Math::is_equal_approx(double(stored), hour);
			stored = hour;
			celestial_changed();
			if (authored) {
				emit_signal("editor_hour_authored", hour);
			}
		} break;
		case RigField::use_system_time:
			stored = value;
			notify_property_list_changed();
			if (is_node_ready()) {
				if (bool(value)) {
					synchronize_system_time();
				}
				reset_sky_clock();
				set_process(!editor_hint() || bool(value));
			}
			break;
		case RigField::latitude:
			stored = std::clamp(double(value), -89.0, 89.0);
			celestial_changed();
			break;
		case RigField::astronomy:
			stored = value;
			notify_property_list_changed();
			celestial_changed();
			break;
		case RigField::north_rotation:
		case RigField::celestial_settings:
			stored = value;
			celestial_changed();
			break;
		case RigField::clock_settings:
			stored = value;
			clock_settings_changed();
			break;
		case RigField::additional_planets: {
			for (const Variant &planet : Array(stored)) {
				watch_resource(planet, ResourceRef(), "_planets_changed");
			}
			stored = Array(value).duplicate();
			for (const Variant &planet : Array(stored)) {
				watch_resource(ResourceRef(), planet, "_planets_changed");
			}
			planets_changed();
		} break;
		case RigField::start_weather:
		case RigField::start_weather_overrides:
			stored = value;
			start_weather_changed();
			break;
		case RigField::override_start_weather: {
			stored = value;
			const WeatherOverridesRef overrides = get_field(RigField::start_weather_overrides);
			const ResourceRef configuration = get_field(RigField::configuration);
			if (bool(value) && overrides.is_null() && configuration.is_null()) {
				WeatherOverridesRef settings;
				settings.instantiate();
				const WeatherProfileRef profile = get_field(RigField::start_weather);
				settings->initialize_from(profile.is_valid() ? profile : WeatherProfileRef(load_resource(FACTORY_WEATHER)));
				set_field(RigField::start_weather_overrides, settings);
			}
			notify_property_list_changed();
			start_weather_changed();
		} break;
		case RigField::weather_presets: {
			const WeatherPresetArray presets = value;
			stored = presets.is_empty() ? default_weather_presets() : presets;
			notify_property_list_changed();
		} break;
		case RigField::exposure_settings:
			stored = value;
			if (Object *exposure = state["_exposure"]) {
				exposure->set("settings", value);
			}
			if (is_node_ready() && get_weather_simulation() && !get_weather_simulation()->get_current().is_empty()) {
				refresh_view_weather();
				update_sky(false);
				apply_weather_effects(0.0);
			}
			break;
		case RigField::climate:
			stored = value;
			on_climate_settings_changed();
			break;
		case RigField::cloud_settings:
			stored = value;
			cloud_authoring_changed();
			break;
		case RigField::look_settings:
			stored = value;
			redraw_authored_sky();
			break;
		case RigField::cloud_mode:
			stored = std::clamp(int64_t(value), int64_t(-1), int64_t(SPACE));
			if (is_node_ready() && int64_t(stored) >= 0) {
				set_cloud_mode(stored);
			}
			break;
		case RigField::color_mode:
			stored = std::clamp(int64_t(value), int64_t(-1), int64_t(1));
			if (is_node_ready() && int64_t(stored) >= 0) {
				set_color_mode(stored);
			}
			break;
		case RigField::volumetric_quality:
			stored = std::clamp(int64_t(value), int64_t(-1), int64_t(1));
			if (is_node_ready()) {
				sync_environment_resources();
			}
			if (int64_t(stored) >= 0 && Ref<ShaderMaterial>(state["_sky_material"]).is_valid()) {
				set_sky_parameter("volumetric_quality", stored);
			}
			break;
		case RigField::rainbow_settings:
			stored = value;
			rainbow_settings_changed();
			break;
		case RigField::sun_energy:
		case RigField::moon_energy:
			stored = std::max(double(value), 0.0);
			apply_sky();
			break;
		case RigField::daylight_color:
		case RigField::moon_light_color:
		case RigField::sunset_light_color:
		case RigField::day_fog_color:
		case RigField::night_fog_color:
		case RigField::overcast_fog_color:
		case RigField::dust_fog_color:
			stored = value;
			apply_sky();
			break;
		case RigField::drive_height_fog_from_weather:
			if (stored != value) {
				stored = value;
				if (!bool(value)) {
					restore_authored_height_fog();
				}
				if (is_node_ready()) {
					apply_sky();
				}
			}
			break;
		case RigField::precipitation_camera:
		case RigField::precipitation_surface_collision:
		case RigField::snow_contact_enabled:
		case RigField::screen_camera:
		case RigField::wind_shake_camera:
		case RigField::wind_shake_enabled:
		case RigField::wind_debris_camera:
		case RigField::audio_listener:
		case RigField::lightning_observer:
			stored = value;
			on_effect_settings_changed();
			break;
		default:
			stored = value;
			if (watcher) {
				on_effect_settings_changed();
			}
			break;
	}
}

void DynamicSky::_enter_tree() {
	initialize_resources();
	enter_rig(effect_bindings(), property_names(EFFECT_SCALAR_FIELDS));
}

void DynamicSky::_ready() {
	for (const auto &child : RIG_CHILDREN) {
		state[StringName(child.field)] = get_node_or_null(NodePath(child.path));
	}
	initialize_rig();
}

void DynamicSky::_exit_tree() {
	exit_rig();
}

void DynamicSky::_notification(int what) {
	if (what == NOTIFICATION_SCENE_INSTANTIATED) {
		capture_scene_environment();
	}
}

void DynamicSky::_validate_property(PropertyInfo &property) const {
	const ResourceRef configuration = get_field(RigField::configuration);
	if (configuration.is_valid()) {
		const Dictionary scalars = configuration->call("get_scalar_values");
		const auto reference = std::find_if(std::begin(CONFIGURATION_REFERENCES), std::end(CONFIGURATION_REFERENCES),
				[&property](const char *name) { return property.name == StringName(name); });
		if (scalars.has(property.name) || reference != std::end(CONFIGURATION_REFERENCES)) {
			property.usage &= ~PROPERTY_USAGE_EDITOR;
		}
	}
	const bool system_time = get_field(RigField::use_system_time);
	if ((property.name == StringName("time_of_day") && system_time) ||
			(property.name == StringName("day_length_seconds") && (system_time || uses_separate_day_night_schedule())) ||
			(property.name == StringName("start_weather_overrides") && !bool(get_field(RigField::override_start_weather)))) {
		property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

PackedStringArray DynamicSky::_get_configuration_warnings() const {
	return state["_planet_warnings"];
}

void DynamicSky::apply_root_configuration() {
	apply_configuration(property_names(CONFIGURATION_REFERENCES));
}

void DynamicSky::apply_root_effect_authoring() {
	apply_effect_authoring(effect_bindings());
}

void DynamicSky::on_effect_settings_changed() {
	if (!is_inside_tree() || bool(state["_applying_effect_authoring"])) {
		return;
	}
	apply_root_effect_authoring();
	const auto *weather = get_weather_simulation();
	if (is_node_ready() && weather && !weather->get_current().is_empty()) {
		if (editor_hint()) {
			state["_preview_material_refresh"] = 0.0;
			apply_sky();
		}
		apply_weather_effects(0.0);
	}
}

void DynamicSky::on_climate_settings_changed() {
	state["_climate_time_remaining"] = 0.0;
	state["_preview_material_refresh"] = 0.0;
}

Ref<DynamicSkySnapshot> DynamicSky::capture_state() {
	return capture_native_state();
}

WeatherProfileRef DynamicSky::starting_profile() {
	return resolve_starting_profile(load_resource(FACTORY_WEATHER));
}

void register_dynamic_sky_node() {
	ClassDB::register_class<DynamicSky>();
}

#undef SKY_RIG_FIELDS

} // namespace dynamic_sky

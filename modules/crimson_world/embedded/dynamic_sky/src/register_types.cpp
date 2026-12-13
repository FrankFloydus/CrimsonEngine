#include "airborne.hpp"
#include "airborne_lightning_nodes.hpp"
#include "airborne_lightning_settings.hpp"
#include "atmosphere_settings.hpp"
#include "audio.hpp"
#include "celestial.hpp"
#include "climate.hpp"
#include "climate_resources.hpp"
#include "dust.hpp"
#include "dynamic_sky_configuration.hpp"
#include "dynamic_sky_node.hpp"
#include "exposure.hpp"
#include "lightning.hpp"
#include "live_weather.hpp"
#include "material_bridge.hpp"
#include "modifier.hpp"
#include "particle_paths.hpp"
#include "precipitation.hpp"
#include "precipitation_settings.hpp"
#include "radial.hpp"
#include "rain.hpp"
#include "rain_contact_field.hpp"
#include "rain_runoff.hpp"
#include "rendering_helpers.hpp"
#include "sky_configuration.hpp"
#include "sky_demos.hpp"
#include "sky_rig.hpp"
#include "snow_tracks.hpp"
#include "snowfall.hpp"
#include "spatial_weather.hpp"
#include "start_weather_overrides.hpp"
#include "surface_materials.hpp"
#include "surface_resources.hpp"
#include "surface_weather.hpp"
#include "weather_channels.hpp"
#include "weather_effect_settings.hpp"
#include "weather_profile.hpp"
#include "weather_receivers.hpp"
#include "weather_resources.hpp"
#include "weather_snapshot.hpp"
#include "weather_state.hpp"
#include "wind.hpp"

#ifdef TOOLS_ENABLED
#include "sky_editor.hpp"
#endif

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>

void initialize_embedded_dynamic_sky(godot::ModuleInitializationLevel level) {
#ifdef TOOLS_ENABLED
    if (level == godot::MODULE_INITIALIZATION_LEVEL_EDITOR) {
        dynamic_sky::register_sky_editor_types();
        return;
    }
#endif
    if (level != godot::MODULE_INITIALIZATION_LEVEL_SCENE) {
        return;
    }
    godot::ClassDB::register_class<dynamic_sky::SkyWeatherStateNative>();
    godot::ClassDB::register_class<dynamic_sky::SkyWindNative>();
    godot::ClassDB::register_class<dynamic_sky::SkyRigNative>();
    dynamic_sky::register_precipitation_settings_types();
    dynamic_sky::register_modifier_types();
    dynamic_sky::register_weather_channel_types();
    dynamic_sky::register_weather_profile_types();
    dynamic_sky::register_climate_resource_types();
    dynamic_sky::register_weather_snapshot_types();
    dynamic_sky::register_start_weather_override_types();
    godot::ClassDB::register_class<dynamic_sky::SkyPrecipitationNative>();
    godot::ClassDB::register_class<dynamic_sky::SkySnowfallNative>();
    godot::ClassDB::register_class<dynamic_sky::SkyRainNative>();
    dynamic_sky::register_celestial_types();
    dynamic_sky::register_climate_types();
    dynamic_sky::register_particle_path_types();
    dynamic_sky::register_radial_types();
    dynamic_sky::register_audio_types();
    dynamic_sky::register_airborne_types();
    dynamic_sky::register_exposure_types();
    dynamic_sky::register_lightning_types();
    dynamic_sky::register_spatial_weather_types();
    dynamic_sky::register_surface_weather_types();
    godot::ClassDB::register_class<dynamic_sky::DynamicSkySurface>();
    dynamic_sky::register_sky_demo_types();
    dynamic_sky::register_surface_resource_types();
    dynamic_sky::register_material_bridge_types();
    dynamic_sky::register_surface_material_types();
    dynamic_sky::register_rendering_helper_types();
    dynamic_sky::register_snow_tracks_types();
    dynamic_sky::register_weather_effect_settings_types();
    dynamic_sky::register_weather_receiver_types();
    dynamic_sky::register_dust_types();
    dynamic_sky::register_live_weather_types();
    dynamic_sky::register_rain_contact_types();
    dynamic_sky::register_rain_runoff_types();
    dynamic_sky::register_sky_configuration_types();
    dynamic_sky::register_weather_resource_types();
    dynamic_sky::register_airborne_lightning_settings_types();
    dynamic_sky::register_airborne_lightning_nodes_types();
    dynamic_sky::register_atmosphere_settings_types();
    dynamic_sky::register_dynamic_sky_configuration_types();
    dynamic_sky::register_dynamic_sky_node();
}

void uninitialize_embedded_dynamic_sky(godot::ModuleInitializationLevel level) {
#ifdef TOOLS_ENABLED
    if (level == godot::MODULE_INITIALIZATION_LEVEL_EDITOR) {
        dynamic_sky::unregister_sky_editor_types();
        return;
    }
#endif
    if (level == godot::MODULE_INITIALIZATION_LEVEL_SCENE) {
        dynamic_sky::clear_material_shader_cache();
        dynamic_sky::clear_surface_material_types();
        dynamic_sky::shutdown_live_weather();
    }
}

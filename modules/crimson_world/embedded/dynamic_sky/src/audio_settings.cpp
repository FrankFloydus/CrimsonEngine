#include "audio_settings.hpp"

#include <godot_cpp/core/class_db.hpp>

#include <cmath>

namespace dynamic_sky {

DynamicSkyWeatherAudioClips::DynamicSkyWeatherAudioClips() {
	set_local_to_scene(true);
}

void DynamicSkyWeatherAudioClips::_bind_methods() {
#define BIND_AUDIO_CLIP_USAGE(m_name, m_usage) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &DynamicSkyWeatherAudioClips::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &DynamicSkyWeatherAudioClips::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, #m_name, PROPERTY_HINT_RESOURCE_TYPE, "AudioStream", m_usage), "set_" #m_name, "get_" #m_name)
#define BIND_AUDIO_CLIP(m_name) BIND_AUDIO_CLIP_USAGE(m_name, PROPERTY_USAGE_DEFAULT)
#define BIND_LEGACY_AUDIO_CLIP(m_name) BIND_AUDIO_CLIP_USAGE(m_name, PROPERTY_USAGE_STORAGE)

	ADD_GROUP("Rain and Snow", "");
	BIND_AUDIO_CLIP(rain);
	BIND_LEGACY_AUDIO_CLIP(rain_sheltered);
	BIND_AUDIO_CLIP(snow);
	BIND_LEGACY_AUDIO_CLIP(snow_sheltered);
	ADD_GROUP("Wind and Dust", "");
	BIND_AUDIO_CLIP(wind);
	BIND_LEGACY_AUDIO_CLIP(wind_sheltered);
	BIND_AUDIO_CLIP(dust);
	BIND_LEGACY_AUDIO_CLIP(dust_sheltered);
	ADD_GROUP("Close Rain and Wind Whistle", "");
	BIND_AUDIO_CLIP(close_rain);
	BIND_LEGACY_AUDIO_CLIP(close_rain_sheltered);
	BIND_AUDIO_CLIP(whistle);
	BIND_LEGACY_AUDIO_CLIP(whistle_sheltered);
	ADD_GROUP("Lightning Strike", "");
	BIND_AUDIO_CLIP(thunder);
	BIND_LEGACY_AUDIO_CLIP(thunder_sheltered);

	ADD_GROUP("Sound Layers", "");
	ClassDB::bind_method(D_METHOD("set_layers", "layers"), &DynamicSkyWeatherAudioClips::set_layers);
	ClassDB::bind_method(D_METHOD("get_layers"), &DynamicSkyWeatherAudioClips::get_layers);
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "layers", PROPERTY_HINT_ARRAY_TYPE, "WorldWeatherSoundLayer"), "set_layers", "get_layers");
	ADD_GROUP("Procedural Shelter", "shelter_");
	ClassDB::bind_method(D_METHOD("set_shelter_override", "enabled"), &DynamicSkyWeatherAudioClips::set_shelter_override);
	ClassDB::bind_method(D_METHOD("get_shelter_override"), &DynamicSkyWeatherAudioClips::get_shelter_override);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "shelter_override"), "set_shelter_override", "get_shelter_override");
	ClassDB::bind_method(D_METHOD("set_shelter_cutoff_hz", "cutoff_hz"), &DynamicSkyWeatherAudioClips::set_shelter_cutoff_hz);
	ClassDB::bind_method(D_METHOD("get_shelter_cutoff_hz"), &DynamicSkyWeatherAudioClips::get_shelter_cutoff_hz);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shelter_cutoff_hz", PROPERTY_HINT_RANGE, "80,20000,10,suffix:Hz"), "set_shelter_cutoff_hz", "get_shelter_cutoff_hz");
	ClassDB::bind_method(D_METHOD("set_shelter_gain_db", "gain_db"), &DynamicSkyWeatherAudioClips::set_shelter_gain_db);
	ClassDB::bind_method(D_METHOD("get_shelter_gain_db"), &DynamicSkyWeatherAudioClips::get_shelter_gain_db);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shelter_gain_db", PROPERTY_HINT_RANGE, "-36,0,0.5,suffix:dB"), "set_shelter_gain_db", "get_shelter_gain_db");

#undef BIND_AUDIO_CLIP
#undef BIND_LEGACY_AUDIO_CLIP
#undef BIND_AUDIO_CLIP_USAGE
}

void DynamicSkyWeatherAudioClips::set_layers(const TypedArray<Resource> &p_layers) {
	TypedArray<Resource> authored;
	for (int64_t index = 0; index < p_layers.size() && authored.size() < 32; ++index) {
		const Ref<Resource> layer = p_layers[index];
		if (layer.is_valid() && layer->is_class("WorldWeatherSoundLayer") && !authored.has(layer)) {
			authored.append(layer);
		}
	}
	if (layers != authored) {
		layers = authored;
		emit_changed();
	}
}

void DynamicSkyWeatherAudioClips::set_shelter_override(bool p_enabled) {
	if (shelter_override != p_enabled) {
		shelter_override = p_enabled;
		emit_changed();
	}
}

void DynamicSkyWeatherAudioClips::set_shelter_cutoff_hz(double p_cutoff) {
	if (std::isfinite(p_cutoff)) {
		p_cutoff = Math::clamp(p_cutoff, 80.0, 20000.0);
		if (shelter_cutoff_hz != p_cutoff) {
			shelter_cutoff_hz = p_cutoff;
			emit_changed();
		}
	}
}

void DynamicSkyWeatherAudioClips::set_shelter_gain_db(double p_gain) {
	if (std::isfinite(p_gain)) {
		p_gain = Math::clamp(p_gain, -36.0, 0.0);
		if (shelter_gain_db != p_gain) {
			shelter_gain_db = p_gain;
			emit_changed();
		}
	}
}

DynamicSkyWeatherAudioSettings::DynamicSkyWeatherAudioSettings() {
	set_local_to_scene(true);
}

void DynamicSkyWeatherAudioSettings::_bind_methods() {
#define BIND_AUDIO_SETTING(m_type, m_name, m_hint, m_hint_string) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &DynamicSkyWeatherAudioSettings::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &DynamicSkyWeatherAudioSettings::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_string), "set_" #m_name, "get_" #m_name)
#define BIND_AUDIO_RANGE(m_name, m_range) BIND_AUDIO_SETTING(FLOAT, m_name, PROPERTY_HINT_RANGE, m_range)

	constexpr const char *GAIN_RANGE = "-80,12,0.5,suffix:dB";
	constexpr const char *PROBE_DISTANCE_RANGE = "1,100,0.5,suffix:m";
	constexpr const char *SAMPLE_INTERVAL_RANGE = "0.05,1,0.01,suffix:s";

	ADD_GROUP("Sound Effects", "");
	BIND_AUDIO_SETTING(BOOL, enabled, PROPERTY_HINT_NONE, "");
	BIND_AUDIO_RANGE(master_gain_db, GAIN_RANGE);
	BIND_AUDIO_RANGE(rain_gain_db, GAIN_RANGE);
	BIND_AUDIO_RANGE(snow_gain_db, GAIN_RANGE);
	BIND_AUDIO_RANGE(wind_gain_db, GAIN_RANGE);
	BIND_AUDIO_RANGE(dust_gain_db, GAIN_RANGE);
	BIND_AUDIO_RANGE(whistle_gain_db, GAIN_RANGE);
	BIND_AUDIO_RANGE(thunder_gain_db, GAIN_RANGE);
	BIND_AUDIO_RANGE(mix_response_seconds, "0.05,2,0.01,suffix:s");
	BIND_AUDIO_RANGE(full_wind_speed, "1,60,0.5,suffix:m/s");
	ADD_GROUP("Recordings", "");
	BIND_AUDIO_SETTING(OBJECT, clips, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWeatherAudioClips");
	ADD_GROUP("Sound Occlusion", "");
	BIND_AUDIO_SETTING(BOOL, occlusion_enabled, PROPERTY_HINT_NONE, "");
	BIND_AUDIO_SETTING(INT, occlusion_mask, PROPERTY_HINT_LAYERS_3D_PHYSICS, "");
	BIND_AUDIO_SETTING(BOOL, use_cardinal_occlusion, PROPERTY_HINT_NONE, "");
	BIND_AUDIO_RANGE(indoor_gain_db, "-36,0,0.5,suffix:dB");
	BIND_AUDIO_RANGE(indoor_cutoff_hz, "80,20000,10,suffix:Hz");
	BIND_AUDIO_RANGE(cover_probe_spread, "0.1,3,0.05,suffix:m");
	ADD_SUBGROUP("Basic", "");
	BIND_AUDIO_RANGE(cover_probe_distance, PROBE_DISTANCE_RANGE);
	BIND_AUDIO_RANGE(cover_sample_interval, SAMPLE_INTERVAL_RANGE);
	ADD_SUBGROUP("Cardinal", "");
	BIND_AUDIO_RANGE(cardinal_probe_distance, PROBE_DISTANCE_RANGE);
	BIND_AUDIO_RANGE(cardinal_sample_interval, SAMPLE_INTERVAL_RANGE);
	ADD_GROUP("Thunder", "");
	BIND_AUDIO_RANGE(speed_of_sound, "200,450,1,suffix:m/s");
	BIND_AUDIO_RANGE(thunder_range, "50,10000,10,or_greater,suffix:m");

#undef BIND_AUDIO_RANGE
#undef BIND_AUDIO_SETTING
}

} // namespace dynamic_sky

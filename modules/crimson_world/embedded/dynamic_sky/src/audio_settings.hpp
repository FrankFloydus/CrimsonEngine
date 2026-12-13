#pragma once

#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/variant/typed_array.hpp>

namespace dynamic_sky {

using namespace godot;

class DynamicSkyWeatherAudioClips : public Resource {
	GDCLASS(DynamicSkyWeatherAudioClips, Resource)

	TypedArray<Resource> layers;
	bool shelter_override = false;
	double shelter_cutoff_hz = 950.0;
	double shelter_gain_db = -8.0;

protected:
	static void _bind_methods();

public:
	DynamicSkyWeatherAudioClips();
	void set_layers(const TypedArray<Resource> &p_layers);
	TypedArray<Resource> get_layers() const { return layers; }
	void set_shelter_override(bool p_enabled);
	bool get_shelter_override() const { return shelter_override; }
	void set_shelter_cutoff_hz(double p_cutoff);
	double get_shelter_cutoff_hz() const { return shelter_cutoff_hz; }
	void set_shelter_gain_db(double p_gain);
	double get_shelter_gain_db() const { return shelter_gain_db; }

#define AUDIO_CLIP(m_name) \
	private: \
		Ref<AudioStream> m_name; \
	public: \
		void set_##m_name(const Ref<AudioStream> &p_value) { \
			if (m_name != p_value) { \
				m_name = p_value; \
				emit_changed(); \
			} \
		} \
		Ref<AudioStream> get_##m_name() const { return m_name; }

	AUDIO_CLIP(rain)
	AUDIO_CLIP(rain_sheltered)
	AUDIO_CLIP(snow)
	AUDIO_CLIP(snow_sheltered)
	AUDIO_CLIP(wind)
	AUDIO_CLIP(wind_sheltered)
	AUDIO_CLIP(dust)
	AUDIO_CLIP(dust_sheltered)
	AUDIO_CLIP(close_rain)
	AUDIO_CLIP(close_rain_sheltered)
	AUDIO_CLIP(whistle)
	AUDIO_CLIP(whistle_sheltered)
	AUDIO_CLIP(thunder)
	AUDIO_CLIP(thunder_sheltered)

#undef AUDIO_CLIP
};

class DynamicSkyWeatherAudioSettings : public Resource {
	GDCLASS(DynamicSkyWeatherAudioSettings, Resource)

protected:
	static void _bind_methods();

public:
	DynamicSkyWeatherAudioSettings();

#define AUDIO_SETTING(m_type, m_name, m_initial, m_emit_every_write) \
	private: \
		m_type m_name = m_initial; \
	public: \
		void set_##m_name(m_type p_value) { \
			if (m_emit_every_write || m_name != p_value) { \
				m_name = p_value; \
				emit_changed(); \
			} \
		} \
		m_type get_##m_name() const { return m_name; }

	AUDIO_SETTING(bool, enabled, true, false)
	AUDIO_SETTING(double, master_gain_db, 0.0, false)
	AUDIO_SETTING(double, rain_gain_db, 0.0, false)
	AUDIO_SETTING(double, snow_gain_db, 0.0, false)
	AUDIO_SETTING(double, wind_gain_db, 0.0, false)
	AUDIO_SETTING(double, dust_gain_db, 0.0, false)
	AUDIO_SETTING(double, whistle_gain_db, 0.0, false)
	AUDIO_SETTING(double, thunder_gain_db, 0.0, false)
	AUDIO_SETTING(double, mix_response_seconds, 0.32, true)
	AUDIO_SETTING(double, full_wind_speed, 12.0, true)
	AUDIO_SETTING(Ref<DynamicSkyWeatherAudioClips>, clips, {}, false)
	AUDIO_SETTING(bool, occlusion_enabled, true, false)
	AUDIO_SETTING(int64_t, occlusion_mask, 1, true)
	AUDIO_SETTING(bool, use_cardinal_occlusion, false, true)
	AUDIO_SETTING(double, indoor_gain_db, 0.0, false)
	AUDIO_SETTING(double, indoor_cutoff_hz, 20000.0, false)
	AUDIO_SETTING(double, cover_probe_spread, 0.55, true)
	AUDIO_SETTING(double, cover_probe_distance, 24.0, true)
	AUDIO_SETTING(double, cover_sample_interval, 0.55, true)
	AUDIO_SETTING(double, cardinal_probe_distance, 45.0, true)
	AUDIO_SETTING(double, cardinal_sample_interval, 0.55, true)
	AUDIO_SETTING(double, speed_of_sound, 343.0, true)
	AUDIO_SETTING(double, thunder_range, 6400.0, true)

#undef AUDIO_SETTING
};

} // namespace dynamic_sky

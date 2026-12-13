#pragma once

#include "audio_settings.hpp"
#include "weather_sound_layers.hpp"

#include <array>
#include <limits>

#include <godot_cpp/classes/audio_effect_low_pass_filter.hpp>
#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/audio_stream_player.hpp>
#include <godot_cpp/classes/audio_stream_player3d.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/marker3d.hpp>
#include <godot_cpp/classes/physics_ray_query_parameters3d.hpp>
#include <godot_cpp/classes/random_number_generator.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/typed_array.hpp>

namespace godot {
class PhysicsDirectSpaceState3D;
}

namespace dynamic_sky {

enum class AudioLayer { rain, snow, wind, dust, whistle, thunder, count };
inline constexpr double audio_silent_gain = 0.0001;
inline constexpr double audio_audible_intensity = 0.001;

class WeatherAudioBuses {
	static constexpr size_t layer_count = size_t(AudioLayer::count);
	godot::StringName master;
	godot::StringName overlays;
	godot::Ref<godot::AudioEffectLowPassFilter> overlay_filter;
	std::array<godot::StringName, layer_count> outdoor;
	std::array<godot::StringName, layer_count> sheltered;
	std::array<godot::Ref<godot::AudioEffectLowPassFilter>, layer_count> filters;

public:
	static constexpr double filter_bypass_hz = 20000.0;

	void create(uint64_t rig_id);
	bool is_active() const { return master != godot::StringName(); }
	void release();
	godot::StringName route(AudioLayer layer, bool sheltered_voice = false) const;
	godot::StringName route_overlays() const { return overlays; }
	void set_overlay_cutoff(double p_cutoff);
	void set_enabled(bool value);
	void set_master_gain(double value);
	void set_layer_gain(AudioLayer layer, double value);
	void set_indoor_mix(double gain_db, double cutoff_hz);
};

struct AudioOpenness {
	double global = 1.0;
	double upward = 1.0;
	godot::Vector4 cardinal{ 1, 1, 1, 1 };

	double in_direction(const godot::Vector3 &heading) const;
};

class CardinalAudioOcclusion {
	std::array<godot::Vector3, 48> offsets;
	godot::Vector3 positive_total;
	godot::Vector3 negative_total;
	godot::Ref<godot::PhysicsRayQueryParameters3D> query;

public:
	static constexpr double trace_distance = 45.0;
	static constexpr double update_period = 0.55;

	CardinalAudioOcclusion();
	AudioOpenness sample(godot::PhysicsDirectSpaceState3D *space, const godot::Vector3 &origin, uint32_t mask,
			const godot::TypedArray<godot::RID> &exclude, double distance);
};

struct WeatherLoopRecording {
	godot::Ref<godot::AudioStream> stream;
	double pitch = 1.0;
	double gain = 1.0;
};

WeatherLoopRecording select_weather_loop_recording(const godot::Ref<godot::AudioStream> &p_stream, godot::Dictionary &r_history,
		godot::Ref<godot::RandomNumberGenerator> &r_random);

template <typename Player>
class WeatherAudioPair {
	struct Bank {
		godot::ObjectID outdoor_id;
		godot::ObjectID sheltered_id;
		godot::Ref<godot::AudioStream> outdoor_clip;
		godot::Ref<godot::AudioStream> sheltered_clip;
		godot::Dictionary history;
		godot::Vector2 pitch{ 1, 1 };
		godot::Vector2 gain{ 1, 1 };
		bool distinct_recordings = false;
		bool prepared = false;
	};

	std::array<Bank, 2> banks;
	size_t active = 0;
	double fade = 1.0;
	double base_pitch = 1.0;
	godot::Ref<godot::AudioStream> saved_outdoor;
	godot::Ref<godot::AudioStream> saved_sheltered;
	godot::Ref<godot::RandomNumberGenerator> random;
	godot::Vector2 gains;
	WeatherAudioBuses *buses = nullptr;
	AudioLayer layer = AudioLayer::rain;

	Player *resolve(godot::ObjectID id) const {
		return godot::Object::cast_to<Player>(godot::ObjectDB::get_instance(id));
	}

	double playback_phase(const Bank &p_bank) const {
		for (godot::ObjectID id : { p_bank.outdoor_id, p_bank.sheltered_id }) {
			Player *player = resolve(id);
			if (player && player->is_playing() && player->get_stream().is_valid()) {
				const double duration = player->get_stream()->get_length();
				if (duration > 0.0) {
					return godot::Math::fposmod(player->get_playback_position() / duration, 1.0);
				}
			}
		}
		return phase;
	}

	void start_missing(Bank &r_bank, double p_position) {
		Player *open = resolve(r_bank.outdoor_id);
		Player *covered = resolve(r_bank.sheltered_id);
		if (!open || !covered) {
			return;
		}
		if (!r_bank.prepared) {
			const WeatherLoopRecording first = select_weather_loop_recording(r_bank.outdoor_clip, r_bank.history, random);
			const WeatherLoopRecording second = r_bank.outdoor_clip == r_bank.sheltered_clip ? first :
					select_weather_loop_recording(r_bank.sheltered_clip, r_bank.history, random);
			open->set_stream(first.stream);
			covered->set_stream(second.stream);
			r_bank.pitch = godot::Vector2(first.pitch, second.pitch);
			r_bank.gain = godot::Vector2(first.gain, second.gain);
			apply_pitch(r_bank);
			r_bank.prepared = true;
		}
		for (Player *player : { open, covered }) {
			if (player && !player->is_playing() && player->get_stream().is_valid()) {
				player->play(p_position * player->get_stream()->get_length());
			}
		}
	}

	void route_voice(Player *p_player, bool p_filter) {
		if (buses && p_player) {
			const godot::StringName bus = buses->route(layer, p_filter);
			if (p_player->get_bus() != bus) {
				p_player->set_bus(bus);
			}
		}
	}

	void route_bank(const Bank &p_bank) {
		route_voice(resolve(p_bank.outdoor_id), false);
		route_voice(resolve(p_bank.sheltered_id), !p_bank.distinct_recordings);
	}

	void apply_pitch(const Bank &p_bank) {
		if (Player *open = resolve(p_bank.outdoor_id)) {
			open->set_pitch_scale(base_pitch * p_bank.pitch.x);
		}
		if (Player *sheltered = resolve(p_bank.sheltered_id)) {
			sheltered->set_pitch_scale(base_pitch * p_bank.pitch.y);
		}
	}

	static bool is_playing(Player *p_player) { return p_player && p_player->is_playing(); }

	bool is_playing(const Bank &p_bank) const {
		return is_playing(resolve(p_bank.outdoor_id)) || is_playing(resolve(p_bank.sheltered_id));
	}

	void stop_bank(Bank &r_bank, bool p_release) {
		for (godot::ObjectID id : { r_bank.outdoor_id, r_bank.sheltered_id }) {
			if (Player *player = resolve(id)) {
				if (player->is_playing()) {
					player->stop();
				}
				if (p_release) {
					player->set_stream({});
				}
			}
		}
		r_bank.prepared = false;
		if (p_release) {
			r_bank.outdoor_clip.unref();
			r_bank.sheltered_clip.unref();
			r_bank.history.clear();
		}
	}

	godot::ObjectID make_spare(Player *p_player) {
		Player *spare = godot::Object::cast_to<Player>(p_player->duplicate(0));
		if (!spare) {
			return {};
		}
		spare->set_autoplay(false);
		spare->set_volume_linear(audio_silent_gain);
		p_player->get_parent()->add_child(spare, false, godot::Node::INTERNAL_MODE_BACK);
		return godot::ObjectID(spare->get_instance_id());
	}

	void set_bank(Bank &r_bank, const godot::Ref<godot::AudioStream> &p_open, const godot::Ref<godot::AudioStream> &p_sheltered, bool p_distinct) {
		stop_bank(r_bank, false);
		r_bank.outdoor_clip = p_open;
		r_bank.sheltered_clip = p_sheltered;
		r_bank.history.clear();
		r_bank.distinct_recordings = p_distinct;
		if (Player *open = resolve(r_bank.outdoor_id)) {
			open->set_stream(p_open);
		}
		if (Player *sheltered = resolve(r_bank.sheltered_id)) {
			sheltered->set_stream(p_sheltered);
		}
		route_bank(r_bank);
	}

	void mix_bank(const Bank &p_bank, double p_level, double p_cover, double p_gain_floor) {
		if (Player *player = resolve(p_bank.outdoor_id)) {
			player->set_volume_linear(godot::Math::max(p_level * (1.0 - p_cover) * gains.x * p_bank.gain.x, p_gain_floor));
		}
		if (Player *player = resolve(p_bank.sheltered_id)) {
			const double gain = p_bank.distinct_recordings ? indoor_gain : 1.0;
			player->set_volume_linear(godot::Math::max(p_level * p_cover * gains.y * gain * p_bank.gain.y, p_gain_floor));
		}
	}

public:
	double phase = 0.0;
	double indoor_gain = 1.0;

	Player *outdoor() const { return resolve(banks[active].outdoor_id); }
	Player *sheltered() const { return resolve(banks[active].sheltered_id); }

	void bind(godot::Node *emitter, double start_phase) {
		if (!emitter || banks[0].outdoor_id.is_valid()) {
			return;
		}
		Player *open = godot::Object::cast_to<Player>(emitter->get_node_or_null(godot::NodePath("Open")));
		Player *covered = godot::Object::cast_to<Player>(emitter->get_node_or_null(godot::NodePath("Sheltered")));
		if (!open || !covered) {
			return;
		}
		banks[0].outdoor_id = godot::ObjectID(open->get_instance_id());
		banks[0].sheltered_id = godot::ObjectID(covered->get_instance_id());
		saved_outdoor = open->get_stream();
		saved_sheltered = covered->get_stream();
		banks[0].outdoor_clip = saved_outdoor;
		banks[0].sheltered_clip = saved_sheltered;
		gains = godot::Vector2(open->get_volume_linear(), covered->get_volume_linear());
		phase = godot::Math::clamp(start_phase, 0.0, 0.99);
	}

	void route(WeatherAudioBuses &audio_buses, AudioLayer audio_layer) {
		buses = &audio_buses;
		layer = audio_layer;
		for (const Bank &bank : banks) {
			route_bank(bank);
		}
	}

	void set_clips(const godot::Ref<godot::AudioStream> &open_clip, const godot::Ref<godot::AudioStream> &covered_clip, bool configured) {
		if (!outdoor() || !sheltered()) {
			return;
		}
		const godot::Ref<godot::AudioStream> next_open = open_clip.is_valid() ? open_clip : saved_outdoor;
		const godot::Ref<godot::AudioStream> next_covered = covered_clip.is_valid() ? covered_clip : (open_clip.is_valid() ? open_clip : saved_sheltered);
		const bool distinct = configured && next_open != next_covered;
		Bank &current = banks[active];
		Bank &next = banks[1 - active];
		if (current.outdoor_clip == next_open && current.sheltered_clip == next_covered) {
			current.distinct_recordings = distinct;
			route_bank(current);
			return;
		}
		if (!is_playing(current)) {
			set_bank(current, next_open, next_covered, distinct);
			return;
		}
		if (fade < 1.0 && next.outdoor_clip == next_open && next.sheltered_clip == next_covered) {
			next.distinct_recordings = distinct;
			route_bank(next);
			active = 1 - active;
			fade = 1.0 - fade;
			return;
		}
		if (!next.outdoor_id.is_valid()) {
			next.outdoor_id = make_spare(outdoor());
			next.sheltered_id = make_spare(sheltered());
		}
		if (!resolve(next.outdoor_id) || !resolve(next.sheltered_id)) {
			const double position = playback_phase(current);
			set_bank(current, next_open, next_covered, distinct);
			start_missing(current, position);
			return;
		}
		set_bank(next, next_open, next_covered, distinct);
		mix_bank(next, 0.0, 0.0, audio_silent_gain);
		start_missing(next, playback_phase(current));
		active = 1 - active;
		fade = 0.0;
	}

	void mix(double level, double cover, double gain_floor = audio_silent_gain) {
		mix_bank(banks[active], level * fade, cover, gain_floor);
		if (fade < 1.0) {
			mix_bank(banks[1 - active], level * (1.0 - fade), cover, gain_floor);
		}
	}

	void advance_fade(double p_delta, double p_duration) {
		if (fade < 1.0) {
			fade = godot::Math::min(fade + p_delta / godot::Math::max(p_duration, 0.001), 1.0);
			if (fade >= 1.0) {
				stop_bank(banks[1 - active], true);
			}
		}
	}

	void set_pitch(double p_pitch) {
		base_pitch = p_pitch;
		apply_pitch(banks[active]);
		if (fade < 1.0) {
			apply_pitch(banks[1 - active]);
		}
	}

	void update(double level, double cover, double threshold = audio_audible_intensity, double gain_floor = audio_silent_gain) {
		if (level <= threshold) {
			stop();
		} else {
			mix(level, cover, gain_floor);
			start_if_missing();
		}
	}

	void start_if_missing() {
		Player *open = outdoor();
		Player *covered = sheltered();
		if ((open && !open->is_playing()) || (covered && !covered->is_playing())) {
			Bank &current = banks[active];
			start_missing(current, playback_phase(current));
		}
	}

	void stop() {
		stop_bank(banks[active], false);
		if (fade < 1.0) {
			stop_bank(banks[1 - active], true);
			fade = 1.0;
		}
	}
};

class SkyCardinalWeatherBedsNative : public godot::Node3D {
	GDCLASS(SkyCardinalWeatherBedsNative, godot::Node3D)

	std::array<WeatherAudioPair<godot::AudioStreamPlayer3D>, 4> rain;
	std::array<WeatherAudioPair<godot::AudioStreamPlayer3D>, 4> wind;
	WeatherAudioPair<godot::AudioStreamPlayer> close_rain;
	WeatherAudioPair<godot::AudioStreamPlayer> whistle;
	godot::Ref<godot::RandomNumberGenerator> whistle_random;
	godot::Vector4 rain_start_phases{ 0.0, 0.25, 0.5, 0.75 };
	godot::Vector4 wind_start_phases{ 0.0, 0.25, 0.5, 0.75 };

	void stop_directional_beds();
	void update_whistle(double wind_strength, double gust, double cover, bool enabled);
	void set_rain_start_phases(godot::Vector4 p_phases) { rain_start_phases = p_phases; }
	godot::Vector4 get_rain_start_phases() const { return rain_start_phases; }
	void set_wind_start_phases(godot::Vector4 p_phases) { wind_start_phases = p_phases; }
	godot::Vector4 get_wind_start_phases() const { return wind_start_phases; }

protected:
	static void _bind_methods();

public:
	void _ready() override;
	void route_buses(WeatherAudioBuses &buses);
	void set_clips(const godot::Dictionary &streams, bool configured);
	void set_baked_indoor_gain(double gain);
	void advance_fades(double p_delta, double p_duration);
	double apply_basic_center_mix(double rain_level, godot::Vector2 cover, bool rain_enabled, bool whistle_enabled, double wind_strength, double gust);
	void apply_mix(double rain_level, double wind_level, godot::Vector4 rain_cover, godot::Vector4 wind_cover, double close_cover,
			godot::Vector2 wind_velocity, bool centered_enabled, double wind_strength, double gust);
	void stop_beds();
};

class SkyWeatherAudioNative : public godot::Node3D {
	GDCLASS(SkyWeatherAudioNative, godot::Node3D)

	WeatherAudioBuses buses;
	WeatherSoundLayers sound_layers;
	CardinalAudioOcclusion sampler;
	std::array<WeatherAudioPair<godot::AudioStreamPlayer3D>, 4> beds;
	std::array<godot::Vector3, 4> authored_offsets;
	godot::ObjectID ambience_id;
	std::array<godot::ObjectID, 4> emitter_ids;
	godot::ObjectID listener_override_id;
	godot::ObjectID previous_listener_id;
	godot::ObjectID cardinal_beds_id;
	godot::Ref<godot::Resource> clips;
	godot::Ref<DynamicSkyWeatherAudioClips> weather_clips;
	godot::Dictionary loop_cache;
	godot::Dictionary loop_clips;
	godot::Ref<godot::AudioStream> thunder_open;
	godot::Ref<godot::PackedScene> thunder_voice_scene;
	godot::Dictionary thunder_open_history;
	godot::Ref<godot::RandomNumberGenerator> random;
	godot::Vector2 wind;
	godot::Vector2 shelter_wind;
	godot::Vector4 intensity;
	godot::Vector4 mixed_intensity;
	godot::Vector2 cover;
	godot::Vector2 target_cover;
	godot::Vector4 cardinal_cover;
	godot::Vector4 target_cardinal_cover;
	double rain_portal = 0.0;
	double target_rain_portal = 0.0;
	double close_rain_cover = 0.0;
	double target_close_rain_cover = 0.0;
	double source_wind_strength = 0.0;
	double wind_gust = 1.0;
	double probe_remaining = 0.0;
	double baked_indoor_gain = 1.0;
	bool cardinal_mix_initialized = false;
	bool underwater = false;
	bool enabled = true;
	bool use_cardinal_occlusion = false;
	bool occlusion_enabled = true;
	double indoor_gain_db = 0.0;
	double indoor_cutoff_hz = WeatherAudioBuses::filter_bypass_hz;
	double master_gain_db = 0.0;
	std::array<double, size_t(AudioLayer::count)> layer_gains{};
	int64_t tree_generation = 0;

	struct PortalOpenings {
		godot::Vector2 legacy;
		godot::Vector4 cardinal;
	};

	godot::Node3D *get_listener() const;
	SkyCardinalWeatherBedsNative *get_cardinal_beds() const;
	void route_beds();
	void refresh_clips();
	void refresh_weather_clips();
	void refresh_loop_clips();
	void refresh_indoor_mix();
	double current_indoor_cutoff() const;
	void stop_audio();
	void set_layer_gain(AudioLayer layer, double gain);
	godot::Vector2 sample_cover(godot::Node3D *listener, const godot::Vector3 &upwind);
	PortalOpenings sample_portals(const godot::Vector3 &origin, const godot::Vector3 &upwind, const godot::TypedArray<godot::RID> &exclude) const;
	double blocked_fraction(const godot::Vector3 &from, const godot::Vector3 &to, const godot::TypedArray<godot::RID> &exclude) const;
	void update_beds(bool centered_enabled = false, double p_delta = 0.0);
	double update_directional_and_center_beds(bool centered_enabled);
	void play_arrived_thunder(godot::Vector3 position, double level, int64_t generation, const godot::Ref<godot::AudioStream> &p_sound,
			const godot::Ref<godot::AudioStream> &p_sheltered_sound);
	void release_finished_thunder(int64_t source_id);

protected:
	static void _bind_methods();
	void _notification(int what);

public:
	void _physics_process(double delta) override;
	void set_listener_override(godot::Node3D *listener);
	godot::Node3D *get_listener_override() const;
	void set_clips(const godot::Ref<godot::Resource> &value);
	void set_weather_clips(const godot::Ref<DynamicSkyWeatherAudioClips> &p_value);
	void set_sound_layer_profiles(const godot::Dictionary &p_profiles);
	godot::Ref<godot::Resource> get_clips() const { return clips; }
	void set_enabled(bool value);
	bool get_enabled() const { return enabled; }
	void set_use_cardinal_occlusion(bool value);
	bool get_use_cardinal_occlusion() const { return use_cardinal_occlusion; }
	void set_occlusion_enabled(bool value);
	bool get_occlusion_enabled() const { return occlusion_enabled; }
	void set_master_gain_db(double value);
	double get_master_gain_db() const { return master_gain_db; }
	void set_indoor_gain_db(double value);
	double get_indoor_gain_db() const { return indoor_gain_db; }
	void set_indoor_cutoff_hz(double value);
	double get_indoor_cutoff_hz() const { return indoor_cutoff_hz; }
	void apply_weather(double rain, double snow, double dust, godot::Vector2 velocity, double strength, double gust, godot::Vector2 mean_wind);
	void set_underwater(bool value);
	godot::StringName get_thunder_bus() const;
	void play_thunder(godot::Vector3 position, double level, const godot::Ref<godot::AudioStream> &p_sound = {},
			const godot::Ref<godot::AudioStream> &p_sheltered_sound = {});

#define SKY_AUDIO_VALUE(type, name, initial) \
private: \
	type name = initial; \
public: \
	void set_##name(type value) { name = value; } \
	type get_##name() const { return name; }
	SKY_AUDIO_VALUE(uint32_t, occlusion_mask, 1)
	SKY_AUDIO_VALUE(double, cover_probe_distance, 24.0)
	SKY_AUDIO_VALUE(double, cover_probe_spread, 0.55)
	SKY_AUDIO_VALUE(double, cover_sample_interval, CardinalAudioOcclusion::update_period)
	SKY_AUDIO_VALUE(double, mix_response_seconds, 0.32)
	SKY_AUDIO_VALUE(double, full_wind_speed, 12.0)
	SKY_AUDIO_VALUE(double, speed_of_sound, 343.0)
	SKY_AUDIO_VALUE(double, thunder_range, 6400.0)
	SKY_AUDIO_VALUE(double, cardinal_probe_distance, CardinalAudioOcclusion::trace_distance)
	SKY_AUDIO_VALUE(double, cardinal_sample_interval, CardinalAudioOcclusion::update_period)
#undef SKY_AUDIO_VALUE

#define SKY_AUDIO_LAYER_GAIN(name) \
	void set_##name##_gain_db(double value) { set_layer_gain(AudioLayer::name, value); } \
	double get_##name##_gain_db() const { return layer_gains[size_t(AudioLayer::name)]; }
	SKY_AUDIO_LAYER_GAIN(rain)
	SKY_AUDIO_LAYER_GAIN(snow)
	SKY_AUDIO_LAYER_GAIN(wind)
	SKY_AUDIO_LAYER_GAIN(dust)
	SKY_AUDIO_LAYER_GAIN(whistle)
	SKY_AUDIO_LAYER_GAIN(thunder)
#undef SKY_AUDIO_LAYER_GAIN
};

class DynamicSkyWeatherAudioPortal : public godot::Marker3D {
	GDCLASS(DynamicSkyWeatherAudioPortal, godot::Marker3D)

	bool enabled = true;
	double sample_range = 20.0;
	double distance_falloff_exponent = 2.0;
	double global_openness = 0.0;
	double directional_openness = 0.55;

	void set_enabled(bool p_enabled) { enabled = p_enabled; }
	bool get_enabled() const { return enabled; }
	void set_sample_range(double p_range) { sample_range = p_range; }
	double get_sample_range() const { return sample_range; }
	void set_distance_falloff_exponent(double p_exponent) { distance_falloff_exponent = p_exponent; }
	double get_distance_falloff_exponent() const { return distance_falloff_exponent; }
	void set_global_openness(double p_openness) { global_openness = p_openness; }
	double get_global_openness() const { return global_openness; }
	void set_directional_openness(double p_openness) { directional_openness = p_openness; }
	double get_directional_openness() const { return directional_openness; }

protected:
	static void _bind_methods();

public:
	void _enter_tree() override;
	godot::Vector2 openness_at(double distance) const;
};

class SkyRadialThunderNative : public godot::Node3D {
	GDCLASS(SkyRadialThunderNative, godot::Node3D)

	std::array<godot::ObjectID, 2> voice_ids;
	godot::ObjectID sky_id;
	godot::Ref<godot::AudioStream> authored_stream;
	godot::Ref<godot::RandomNumberGenerator> random;
	godot::Vector2 voice_gains{ 0.7071067812, 0.7071067812 };
	bool paired_recording = false;

	godot::Node3D *resolve_sky();
	void set_stream(const godot::Ref<godot::AudioStream> &stream, godot::AudioStreamPlayer3D *left, godot::AudioStreamPlayer3D *right);
	void start_voices(godot::AudioStreamPlayer3D *left, godot::AudioStreamPlayer3D *right);
	double random_phase(const godot::Ref<godot::AudioStream> &stream);

protected:
	static void _bind_methods() {}

public:
	void _ready() override;
	void _process(double delta) override;
};

void register_audio_types();
godot::Ref<godot::AudioStream> audio_stream_with_loop(const godot::Ref<godot::AudioStream> &stream, bool loop);
godot::Node3D *audio_listener(godot::Node3D *context, godot::Node3D *requested);

} // namespace dynamic_sky

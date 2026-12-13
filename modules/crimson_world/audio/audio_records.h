#pragma once

#include "core/io/resource.h"
#include "core/variant/typed_array.h"
#include "scene/resources/audio/audio_stream.h"
#include "servers/audio/effects/audio_effect_reverb.h"

class WorldSoundDescriptor : public Resource {
	GDCLASS(WorldSoundDescriptor, Resource);

	Ref<AudioStream> stream;
	StringName bus = SNAME("Master");
	float gain_db = 0.0f;
	float pitch_scale = 1.0f;
	float unit_size = 1.0f;
	float max_distance = 0.0f;
	int max_polyphony = 4;
	bool loop = false;

protected:
	static void _bind_methods();
	void _validate_property(PropertyInfo &p_property) const;

public:
	void set_stream(const Ref<AudioStream> &p_value);
	Ref<AudioStream> get_stream() const { return stream; }
	void set_bus(const StringName &p_value);
	StringName get_bus() const { return bus; }
	void set_gain_db(float p_value);
	float get_gain_db() const { return gain_db; }
	void set_pitch_scale(float p_value);
	float get_pitch_scale() const { return pitch_scale; }
	void set_unit_size(float p_value);
	float get_unit_size() const { return unit_size; }
	void set_max_distance(float p_value);
	float get_max_distance() const { return max_distance; }
	void set_max_polyphony(int p_value);
	int get_max_polyphony() const { return max_polyphony; }
	void set_loop(bool p_value);
	bool get_loop() const { return loop; }
};

class WorldReverbProfile : public Resource {
	GDCLASS(WorldReverbProfile, Resource);

	float predelay_msec = 150.0f;
	float predelay_feedback = 0.4f;
	float room_size = 0.8f;
	float damping = 0.5f;
	float spread = 1.0f;
	float hipass = 0.0f;
	float dry = 1.0f;
	float wet = 0.5f;

protected:
	static void _bind_methods();

public:
	void set_predelay_msec(float p_value);
	float get_predelay_msec() const { return predelay_msec; }
	void set_predelay_feedback(float p_value);
	float get_predelay_feedback() const { return predelay_feedback; }
	void set_room_size(float p_value);
	float get_room_size() const { return room_size; }
	void set_damping(float p_value);
	float get_damping() const { return damping; }
	void set_spread(float p_value);
	float get_spread() const { return spread; }
	void set_hipass(float p_value);
	float get_hipass() const { return hipass; }
	void set_dry(float p_value);
	float get_dry() const { return dry; }
	void set_wet(float p_value);
	float get_wet() const { return wet; }

	Ref<AudioEffectReverb> create_effect() const;
};

class WorldAcousticSpaceProfile : public Resource {
	GDCLASS(WorldAcousticSpaceProfile, Resource);

	Ref<WorldReverbProfile> reverb;
	Ref<WorldSoundDescriptor> ambience;

protected:
	static void _bind_methods();

public:
	void set_reverb(const Ref<WorldReverbProfile> &p_value);
	Ref<WorldReverbProfile> get_reverb() const { return reverb; }
	void set_ambience(const Ref<WorldSoundDescriptor> &p_value);
	Ref<WorldSoundDescriptor> get_ambience() const { return ambience; }
};

class WorldMusicType : public Resource {
	GDCLASS(WorldMusicType, Resource);

	TypedArray<WorldSoundDescriptor> tracks;
	PackedFloat32Array weights;
	int priority = 50;
	float fade_seconds = 2.0f;
	float duck_db = -80.0f;
	float silence_min_seconds = 0.0f;
	float silence_max_seconds = 0.0f;
	bool one_shot = false;

protected:
	static void _bind_methods();

public:
	void set_tracks(const TypedArray<WorldSoundDescriptor> &p_value);
	TypedArray<WorldSoundDescriptor> get_tracks() const { return tracks; }
	void set_weights(const PackedFloat32Array &p_value);
	PackedFloat32Array get_weights() const { return weights; }
	void set_priority(int p_value);
	int get_priority() const { return priority; }
	void set_fade_seconds(float p_value);
	float get_fade_seconds() const { return fade_seconds; }
	void set_duck_db(float p_value);
	float get_duck_db() const { return duck_db; }
	void set_silence_min_seconds(float p_value);
	float get_silence_min_seconds() const { return silence_min_seconds; }
	void set_silence_max_seconds(float p_value);
	float get_silence_max_seconds() const { return silence_max_seconds; }
	void set_one_shot(bool p_value);
	bool get_one_shot() const { return one_shot; }
};

class WorldWeatherSoundLayer : public Resource {
	GDCLASS(WorldWeatherSoundLayer, Resource);

public:
	enum Driver {
		DRIVER_ALWAYS,
		DRIVER_WIND,
		DRIVER_RAIN,
		DRIVER_SNOW,
		DRIVER_DUST,
	};

private:
	Ref<WorldSoundDescriptor> sound;
	Driver driver = DRIVER_ALWAYS;
	float start_at = 0.0f;
	float full_at = 1.0f;
	float gain_db = 0.0f;
	float covered_gain_db = -12.0f;
	float interval_min_seconds = 8.0f;
	float interval_max_seconds = 25.0f;
	float distance_m = 0.0f;

protected:
	static void _bind_methods();

public:
	void set_sound(const Ref<WorldSoundDescriptor> &p_value);
	Ref<WorldSoundDescriptor> get_sound() const { return sound; }
	void set_driver(Driver p_value);
	Driver get_driver() const { return driver; }
	void set_start_at(float p_value);
	float get_start_at() const { return start_at; }
	void set_full_at(float p_value);
	float get_full_at() const { return full_at; }
	void set_gain_db(float p_value);
	float get_gain_db() const { return gain_db; }
	void set_covered_gain_db(float p_value);
	float get_covered_gain_db() const { return covered_gain_db; }
	void set_interval_min_seconds(float p_value);
	float get_interval_min_seconds() const { return interval_min_seconds; }
	void set_interval_max_seconds(float p_value);
	float get_interval_max_seconds() const { return interval_max_seconds; }
	void set_distance_m(float p_value);
	float get_distance_m() const { return distance_m; }
};

VARIANT_ENUM_CAST(WorldWeatherSoundLayer::Driver);

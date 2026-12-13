#pragma once

#include "audio_records.h"
#include "core/math/random_number_generator.h"
#include "scene/3d/node_3d.h"

class WorldAudioManager;

class WorldSoundMarker : public Node3D {
	GDCLASS(WorldSoundMarker, Node3D);

public:
	enum PlaybackMode {
		PLAY_MANUALLY,
		PLAY_ON_LOAD,
		PLAY_AT_INTERVALS,
	};

private:
	Ref<WorldSoundDescriptor> descriptor;
	PlaybackMode playback_mode = PLAY_ON_LOAD;
	bool enabled = true;
	double minimum_interval = 6.0;
	double maximum_interval = 14.0;
	double start_offset = 0.0;
	float gain_db = 0.0f;
	uint64_t random_seed = 0;

	Ref<RandomNumberGenerator> random;
	ObjectID manager_id;
	uint64_t voice = 0;
	uint64_t retiring_voice = 0;
	double wait_remaining = 0.0;
	bool scheduled = false;
	bool manual_voice = false;

	WorldAudioManager *_manager() const;
	double _next_wait();
	bool _listener_in_range() const;
	void _reset_schedule();
	uint64_t _start_voice(bool p_manual);
	void _stop_voice(float p_fade_seconds);

protected:
	static void _bind_methods();
	void _notification(int p_what);
	void _validate_property(PropertyInfo &p_property) const;

public:
	void set_descriptor(const Ref<WorldSoundDescriptor> &p_descriptor);
	Ref<WorldSoundDescriptor> get_descriptor() const { return descriptor; }
	void set_enabled(bool p_enabled);
	bool is_enabled() const { return enabled; }
	void set_playback_mode(PlaybackMode p_mode);
	PlaybackMode get_playback_mode() const { return playback_mode; }
	void set_minimum_interval(double p_seconds);
	double get_minimum_interval() const { return minimum_interval; }
	void set_maximum_interval(double p_seconds);
	double get_maximum_interval() const { return maximum_interval; }
	void set_start_offset(double p_seconds);
	double get_start_offset() const { return start_offset; }
	void set_gain_db(float p_gain_db);
	float get_gain_db() const { return gain_db; }
	void set_random_seed(uint64_t p_seed);
	uint64_t get_random_seed() const { return random_seed; }

	uint64_t play();
	void stop(float p_fade_seconds = 0.0f);
	bool is_playing() const;

	void update_playback(double p_elapsed);
	PackedStringArray get_configuration_warnings() const override;
};

VARIANT_ENUM_CAST(WorldSoundMarker::PlaybackMode);

class WorldAcousticZone : public Node3D {
	GDCLASS(WorldAcousticZone, Node3D);

public:
	enum Shape {
		BOX,
		SPHERE,
	};

private:
	Ref<WorldAcousticSpaceProfile> space;
	Ref<WorldMusicType> music_type;
	Shape shape = BOX;
	Vector3 size{ 16, 8, 16 };
	double radius = 8.0;
	int priority = 0;
	bool enabled = true;

	ObjectID manager_id;
	Ref<WorldAcousticSpaceProfile> applied_space;
	Ref<WorldMusicType> applied_music_type;
	int applied_priority = 0;
	uint64_t music_token = 0;

	void _update_context(bool p_inside);

protected:
	static void _bind_methods();
	void _notification(int p_what);
	void _validate_property(PropertyInfo &p_property) const;

public:
	void set_space(const Ref<WorldAcousticSpaceProfile> &p_space);
	Ref<WorldAcousticSpaceProfile> get_space() const { return space; }
	void set_music_type(const Ref<WorldMusicType> &p_music_type);
	Ref<WorldMusicType> get_music_type() const { return music_type; }
	void set_shape(Shape p_shape);
	Shape get_shape() const { return shape; }
	void set_size(const Vector3 &p_size);
	Vector3 get_size() const { return size; }
	void set_radius(double p_radius);
	double get_radius() const { return radius; }
	void set_priority(int p_priority);
	int get_priority() const { return priority; }
	void set_enabled(bool p_enabled);
	bool is_enabled() const { return enabled; }

	bool contains_position(const Vector3 &p_world_position) const;
	void update_listener();
	PackedStringArray get_configuration_warnings() const override;
};

VARIANT_ENUM_CAST(WorldAcousticZone::Shape);

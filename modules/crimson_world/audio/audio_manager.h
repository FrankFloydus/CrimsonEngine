#pragma once

#include "audio_records.h"
#include "scene/main/node.h"
#include "servers/audio/effects/audio_effect_reverb.h"

class AudioStreamPlayer;
class WorldAcousticZone;
class WorldSoundMarker;

class WorldAudioManager : public Node {
	GDCLASS(WorldAudioManager, Node);

	static constexpr int MUSIC_DECKS = 3;
	static constexpr int MAX_SOUND_VOICES = 64;
	static constexpr uint64_t BASE_MUSIC = 1;
	static constexpr float SPACE_FADE_SECONDS = 1.0f;

	struct Fade {
		float current = 0.0f;
		float start = 0.0f;
		float target = 0.0f;
		double elapsed = 0.0;
		double duration = 0.0;

		void retarget(float p_value, double p_duration);
		bool advance(double p_delta);
	};

	struct SoundVoice {
		ObjectID player;
		Ref<WorldSoundDescriptor> descriptor;
		float gain_offset_db = 0.0f;
		Fade fade;
		bool loop = false;
		bool retiring = false;
	};

	struct MusicContext {
		Ref<WorldMusicType> type;
		Ref<WorldSoundDescriptor> track;
		float resume_at = 0.0f;
		double wait_remaining = 0.0;
		int last_track = -1;
		bool silent = false;
	};

	struct MusicDeck {
		AudioStreamPlayer *player = nullptr;
		uint64_t token = 0;
		float track_gain = 1.0f;
		double fade_out_seconds = 1.0;
		Fade fade;
		bool loop = false;
	};

	struct AcousticSelection {
		Ref<WorldAcousticSpaceProfile> profile;
		int priority = 0;
		uint64_t order = 0;
	};

	struct ReverbValues {
		float size = 0.5f;
		float damping = 0.5f;
		float spread = 1.0f;
		float dry = 1.0f;
		float wet = 0.0f;
		float predelay = 0.0f;
		float feedback = 0.0f;
		float highpass = 0.0f;
	};

	uint64_t next_token = BASE_MUSIC + 1;
	bool running = false;
	HashMap<uint64_t, SoundVoice> sound_voices;
	Vector<uint64_t> fading_voices;

	HashMap<uint64_t, MusicContext> music_contexts;
	MusicDeck music_decks[MUSIC_DECKS];
	uint64_t foreground_music = 0;
	uint64_t background_music = 0;
	bool music_dirty = false;
	double music_fade_in = 1.0;
	float music_background_gain = 0.0f;

	Ref<WorldAcousticSpaceProfile> base_acoustic_space;
	Ref<WorldAcousticSpaceProfile> active_acoustic_space;
	HashMap<ObjectID, AcousticSelection> acoustic_spaces;
	Vector<ObjectID> acoustic_zones;
	Vector<ObjectID> sound_markers;
	uint64_t acoustic_order = 0;
	uint64_t ambience_token = 0;
	Ref<WorldSoundDescriptor> active_ambience;
	double placement_elapsed = 0.0;
	bool placements_dirty = false;
	Ref<AudioEffectReverb> reverb;
	ReverbValues current_reverb;
	ReverbValues initial_reverb;
	ReverbValues target_reverb;
	Fade reverb_fade;

	void _ensure_mixer();
	uint64_t _play_sound(const Ref<WorldSoundDescriptor> &p_descriptor, const StringName &p_bus_override, float p_gain_offset_db, const Vector3 *p_position, float p_fade_in = 0.0f, float p_start_position = 0.0f);
	void _sound_finished(uint64_t p_token);
	void _remove_voice(uint64_t p_token);
	void _set_voice_volume(const SoundVoice &p_voice) const;
	void _process_voices(double p_delta);

	uint64_t _choose_music_context(uint64_t p_exclude = 0) const;
	int _find_deck(uint64_t p_token) const;
	int _available_deck() const;
	int _choose_track(const MusicContext &p_context) const;
	void _resolve_music();
	void _update_music(double p_delta);
	void _start_music(uint64_t p_token, float p_weight, double p_delta);
	void _release_deck(int p_index, bool p_remember);
	void _music_finished(int p_index);

	void _resolve_acoustic_space();
	void _update_placements(double p_delta);
	void _enable_reverb(bool p_enabled);
	void _update_reverb(double p_delta);

protected:
	static void _bind_methods();
	void _notification(int p_what);

public:
	uint64_t play_sound(const Ref<WorldSoundDescriptor> &p_descriptor, const StringName &p_bus_override = StringName(), float p_gain_offset_db = 0.0f);
	uint64_t play_sound_at(const Ref<WorldSoundDescriptor> &p_descriptor, const Vector3 &p_position, const StringName &p_bus_override = StringName(), float p_gain_offset_db = 0.0f, float p_start_position = 0.0f);
	void stop_sound(uint64_t p_token, float p_fade_seconds = 0.0f);
	void set_sound_position(uint64_t p_token, const Vector3 &p_position);
	void set_sound_gain(uint64_t p_token, float p_gain_offset_db);
	int get_active_sound_count() const { return sound_voices.size(); }
	bool is_sound_active(uint64_t p_token) const { return sound_voices.has(p_token); }

	uint64_t push_music(const Ref<WorldMusicType> &p_type);
	void pop_music(uint64_t p_token);
	void set_base_music(const Ref<WorldMusicType> &p_type);
	Ref<WorldMusicType> get_active_music() const;

	void set_base_acoustic_space(const Ref<WorldAcousticSpaceProfile> &p_profile);
	void set_acoustic_space(Object *p_owner, const Ref<WorldAcousticSpaceProfile> &p_profile, int p_priority = 0);
	void clear_acoustic_space(Object *p_owner);
	Ref<WorldAcousticSpaceProfile> get_active_acoustic_space() const { return active_acoustic_space; }
	void register_zone(WorldAcousticZone *p_zone);
	void unregister_zone(WorldAcousticZone *p_zone);
	void register_marker(WorldSoundMarker *p_marker);
	void unregister_marker(WorldSoundMarker *p_marker);
};

#include "audio_manager.h"

#include "audio_emitters.h"
#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "scene/3d/audio_stream_player_3d.h"
#include "scene/audio/audio_stream_player.h"
#include "scene/resources/audio/audio_stream_wav.h"
#include "servers/audio/audio_server.h"
#include "servers/audio/effects/audio_effect_reverb.h"

namespace {

constexpr float MINIMUM_GAIN_DB = -80.0f;
constexpr float MAXIMUM_GAIN_DB = 12.0f;
constexpr double MINIMUM_MUSIC_FADE = 0.015;

StringName resolved_bus(const StringName &p_bus) {
	const StringName bus = p_bus.is_empty() ? SNAME("SFX") : p_bus;
	return AudioServer::get_singleton()->get_bus_index(bus) >= 0 ? bus : SNAME("SFX");
}

int ensure_bus(AudioServer &p_server, const StringName &p_name, const StringName &p_send) {
	int index = p_server.get_bus_index(p_name);
	if (index < 0) {
		p_server.add_bus();
		index = p_server.get_bus_count() - 1;
		p_server.set_bus_name(index, p_name);
		p_server.set_bus_send(index, p_send);
	}
	return index;
}

Ref<AudioStream> stream_with_loop(const Ref<AudioStream> &p_stream, bool p_loop) {
	if (p_stream.is_null()) {
		return p_stream;
	}
	Ref<AudioStreamWAV> wave = p_stream;
	if (wave.is_valid()) {
		if ((wave->get_loop_mode() != AudioStreamWAV::LOOP_DISABLED) != p_loop) {
			wave = Ref<AudioStreamWAV>(wave->duplicate());
			wave->set_loop_mode(p_loop ? AudioStreamWAV::LOOP_FORWARD : AudioStreamWAV::LOOP_DISABLED);
			if (p_loop) {
				wave->set_loop_begin(0);
				wave->set_loop_end(Math::round(wave->get_length() * wave->get_mix_rate()));
			}
		}
		return wave;
	}
	bool valid = false;
	const Variant loop = p_stream->get(SNAME("loop"), &valid);
	if (valid && loop.get_type() == Variant::BOOL && bool(loop) != p_loop) {
		Ref<AudioStream> stream = p_stream->duplicate();
		stream->set(SNAME("loop"), p_loop);
		return stream;
	}
	// A Sound Set chooses its variant at playback time. Keep that resource identity
	// so repeated calls retain its sequential or no-repeat state.
	return p_stream;
}

float descriptor_gain(const Ref<WorldSoundDescriptor> &p_descriptor, float p_offset = 0.0f) {
	return Math::db_to_linear(CLAMP(p_descriptor->get_gain_db() + p_offset, MINIMUM_GAIN_DB, MAXIMUM_GAIN_DB));
}

} // namespace

void WorldAudioManager::_bind_methods() {
	ClassDB::bind_method(D_METHOD("play_sound", "descriptor", "bus_override", "gain_offset_db"), &WorldAudioManager::play_sound, DEFVAL(StringName()), DEFVAL(0.0f));
	ClassDB::bind_method(D_METHOD("play_sound_at", "descriptor", "position", "bus_override", "gain_offset_db", "start_position"), &WorldAudioManager::play_sound_at, DEFVAL(StringName()), DEFVAL(0.0f), DEFVAL(0.0f));
	ClassDB::bind_method(D_METHOD("stop_sound", "token", "fade_seconds"), &WorldAudioManager::stop_sound, DEFVAL(0.0f));
	ClassDB::bind_method(D_METHOD("set_sound_position", "token", "position"), &WorldAudioManager::set_sound_position);
	ClassDB::bind_method(D_METHOD("set_sound_gain", "token", "gain_offset_db"), &WorldAudioManager::set_sound_gain);
	ClassDB::bind_method(D_METHOD("get_active_sound_count"), &WorldAudioManager::get_active_sound_count);
	ClassDB::bind_method(D_METHOD("is_sound_active", "token"), &WorldAudioManager::is_sound_active);

	ClassDB::bind_method(D_METHOD("push_music", "type"), &WorldAudioManager::push_music);
	ClassDB::bind_method(D_METHOD("pop_music", "token"), &WorldAudioManager::pop_music);
	ClassDB::bind_method(D_METHOD("set_base_music", "type"), &WorldAudioManager::set_base_music);
	ClassDB::bind_method(D_METHOD("get_active_music"), &WorldAudioManager::get_active_music);

	ClassDB::bind_method(D_METHOD("set_base_acoustic_space", "profile"), &WorldAudioManager::set_base_acoustic_space);
	ClassDB::bind_method(D_METHOD("set_acoustic_space", "owner", "profile", "priority"), &WorldAudioManager::set_acoustic_space, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("clear_acoustic_space", "owner"), &WorldAudioManager::clear_acoustic_space);
	ClassDB::bind_method(D_METHOD("get_active_acoustic_space"), &WorldAudioManager::get_active_acoustic_space);

	ADD_SIGNAL(MethodInfo("music_context_changed", PropertyInfo(Variant::OBJECT, "type", PROPERTY_HINT_RESOURCE_TYPE, "WorldMusicType")));
	ADD_SIGNAL(MethodInfo("acoustic_space_changed", PropertyInfo(Variant::OBJECT, "profile", PROPERTY_HINT_RESOURCE_TYPE, "WorldAcousticSpaceProfile")));
}

void WorldAudioManager::Fade::retarget(float p_value, double p_duration) {
	if (target == p_value) {
		return;
	}
	start = current;
	target = p_value;
	elapsed = 0.0;
	duration = p_duration;
	if (duration <= 0.0) {
		current = target;
	}
}

bool WorldAudioManager::Fade::advance(double p_delta) {
	if (current == target) {
		return false;
	}
	elapsed += p_delta;
	current = elapsed >= duration ? target : Math::lerp(start, target, float(elapsed / duration));
	return true;
}

void WorldAudioManager::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_READY: {
			if (Engine::get_singleton()->is_editor_hint()) {
				break;
			}
			_ensure_mixer();
			for (int i = 0; i < MUSIC_DECKS; i++) {
				music_decks[i].player = memnew(AudioStreamPlayer);
				music_decks[i].player->set_bus(SNAME("Music"));
				add_child(music_decks[i].player, false, INTERNAL_MODE_BACK);
				music_decks[i].player->connect(SNAME("finished"), callable_mp(this, &WorldAudioManager::_music_finished).bind(i));
			}
			running = true;
			_resolve_acoustic_space();
			set_process_internal(true);
		} break;
		case NOTIFICATION_INTERNAL_PROCESS: {
			const double delta = get_process_delta_time();
			_update_music(delta);
			_process_voices(delta);
			_update_reverb(delta);
			_update_placements(delta);
		} break;
		case NOTIFICATION_EXIT_TREE: {
			running = false;
			set_process_internal(false);
		} break;
	}
}

void WorldAudioManager::_ensure_mixer() {
	AudioServer &server = *AudioServer::get_singleton();
	const int acoustic = ensure_bus(server, SNAME("Acoustic"), SNAME("Master"));
	ensure_bus(server, SNAME("Music"), SNAME("Master"));
	ensure_bus(server, SNAME("Ambience"), SNAME("Acoustic"));
	ensure_bus(server, SNAME("Weather"), SNAME("Master"));
	ensure_bus(server, SNAME("SFX"), SNAME("Acoustic"));

	int effect_index = 0;
	const int count = server.get_bus_effect_count(acoustic);
	for (; effect_index < count; effect_index++) {
		reverb = server.get_bus_effect(acoustic, effect_index);
		if (reverb.is_valid()) {
			break;
		}
	}
	if (reverb.is_null()) {
		reverb.instantiate();
		server.add_bus_effect(acoustic, reverb, effect_index);
	}
	reverb->set_dry(1.0f);
	reverb->set_wet(0.0f);
	server.set_bus_effect_enabled(acoustic, effect_index, false);
}

uint64_t WorldAudioManager::play_sound(const Ref<WorldSoundDescriptor> &p_descriptor, const StringName &p_bus_override, float p_gain_offset_db) {
	return _play_sound(p_descriptor, p_bus_override, p_gain_offset_db, nullptr);
}

uint64_t WorldAudioManager::play_sound_at(const Ref<WorldSoundDescriptor> &p_descriptor, const Vector3 &p_position, const StringName &p_bus_override, float p_gain_offset_db, float p_start_position) {
	if (!p_position.is_finite() || !Math::is_finite(p_start_position)) {
		return 0;
	}
	return _play_sound(p_descriptor, p_bus_override, p_gain_offset_db, &p_position, 0.0f, MAX(p_start_position, 0.0f));
}

uint64_t WorldAudioManager::_play_sound(const Ref<WorldSoundDescriptor> &p_descriptor, const StringName &p_bus_override, float p_gain_offset_db, const Vector3 *p_position, float p_fade_in, float p_start_position) {
	if (!running || p_descriptor.is_null() || p_descriptor->get_stream().is_null() || sound_voices.size() >= MAX_SOUND_VOICES || !Math::is_finite(p_gain_offset_db)) {
		return 0;
	}
	int active = 0;
	for (const KeyValue<uint64_t, SoundVoice> &entry : sound_voices) {
		if (!entry.value.retiring && entry.value.descriptor == p_descriptor) {
			active++;
		}
	}
	if (active >= p_descriptor->get_max_polyphony()) {
		return 0;
	}

	const uint64_t token = next_token++;
	const bool loop = p_descriptor->get_loop();
	const Ref<AudioStream> stream = stream_with_loop(p_descriptor->get_stream(), loop);
	const StringName bus = resolved_bus(p_bus_override.is_empty() ? p_descriptor->get_bus() : p_bus_override);
	const float gain = p_fade_in > 0.0f ? 0.0f : descriptor_gain(p_descriptor, p_gain_offset_db);
	Node *player = nullptr;
	if (p_position) {
		AudioStreamPlayer3D *spatial = memnew(AudioStreamPlayer3D);
		spatial->set_stream(stream);
		spatial->set_bus(bus);
		spatial->set_pitch_scale(p_descriptor->get_pitch_scale());
		spatial->set_unit_size(p_descriptor->get_unit_size());
		spatial->set_max_distance(p_descriptor->get_max_distance());
		spatial->set_volume_linear(gain);
		add_child(spatial, false, INTERNAL_MODE_BACK);
		spatial->set_global_position(*p_position);
		player = spatial;
	} else {
		AudioStreamPlayer *global = memnew(AudioStreamPlayer);
		global->set_stream(stream);
		global->set_bus(bus);
		global->set_pitch_scale(p_descriptor->get_pitch_scale());
		global->set_volume_linear(gain);
		add_child(global, false, INTERNAL_MODE_BACK);
		player = global;
	}
	SoundVoice voice;
	voice.player = player->get_instance_id();
	voice.descriptor = p_descriptor;
	voice.gain_offset_db = p_gain_offset_db;
	voice.loop = loop;
	voice.fade.retarget(1.0f, p_fade_in);
	sound_voices.insert(token, voice);
	if (p_fade_in > 0.0f) {
		fading_voices.push_back(token);
	}
	player->connect(SNAME("finished"), callable_mp(this, &WorldAudioManager::_sound_finished).bind(token));
	if (p_position) {
		AudioStreamPlayer3D *spatial = static_cast<AudioStreamPlayer3D *>(player);
		spatial->play(p_start_position);
		if (!spatial->has_stream_playback()) {
			_remove_voice(token);
			return 0;
		}
	} else {
		AudioStreamPlayer *global = static_cast<AudioStreamPlayer *>(player);
		global->play();
		if (!global->has_stream_playback()) {
			_remove_voice(token);
			return 0;
		}
	}
	return token;
}

void WorldAudioManager::stop_sound(uint64_t p_token, float p_fade_seconds) {
	SoundVoice *voice = sound_voices.getptr(p_token);
	if (!voice) {
		return;
	}
	if (!Math::is_finite(p_fade_seconds) || p_fade_seconds <= 0.0f || voice->fade.current <= 0.0f) {
		_remove_voice(p_token);
		return;
	}
	voice->retiring = true;
	voice->fade.retarget(0.0f, p_fade_seconds);
	if (!fading_voices.has(p_token)) {
		fading_voices.push_back(p_token);
	}
}

void WorldAudioManager::set_sound_position(uint64_t p_token, const Vector3 &p_position) {
	const SoundVoice *voice = sound_voices.getptr(p_token);
	if (voice && p_position.is_finite()) {
		if (AudioStreamPlayer3D *player = ObjectDB::get_instance<AudioStreamPlayer3D>(voice->player)) {
			player->set_global_position(p_position);
		}
	}
}

void WorldAudioManager::set_sound_gain(uint64_t p_token, float p_gain_offset_db) {
	SoundVoice *voice = sound_voices.getptr(p_token);
	if (voice && Math::is_finite(p_gain_offset_db)) {
		voice->gain_offset_db = p_gain_offset_db;
		_set_voice_volume(*voice);
	}
}

void WorldAudioManager::_set_voice_volume(const SoundVoice &p_voice) const {
	const float gain = descriptor_gain(p_voice.descriptor, p_voice.gain_offset_db) * p_voice.fade.current;
	Object *player = ObjectDB::get_instance(p_voice.player);
	if (AudioStreamPlayer *global = Object::cast_to<AudioStreamPlayer>(player)) {
		global->set_volume_linear(gain);
	} else if (AudioStreamPlayer3D *spatial = Object::cast_to<AudioStreamPlayer3D>(player)) {
		spatial->set_volume_linear(gain);
	}
}

void WorldAudioManager::_sound_finished(uint64_t p_token) {
	SoundVoice *voice = sound_voices.getptr(p_token);
	if (voice && voice->loop && !voice->retiring) {
		Object *player = ObjectDB::get_instance(voice->player);
		if (AudioStreamPlayer *global = Object::cast_to<AudioStreamPlayer>(player)) {
			global->play();
			if (global->has_stream_playback()) {
				return;
			}
		} else if (AudioStreamPlayer3D *spatial = Object::cast_to<AudioStreamPlayer3D>(player)) {
			spatial->play();
			if (spatial->has_stream_playback()) {
				return;
			}
		}
	}
	_remove_voice(p_token);
}

void WorldAudioManager::_remove_voice(uint64_t p_token) {
	const SoundVoice *voice = sound_voices.getptr(p_token);
	if (!voice) {
		return;
	}
	Object *player = ObjectDB::get_instance(voice->player);
	sound_voices.erase(p_token);
	fading_voices.erase(p_token);
	if (AudioStreamPlayer *global = Object::cast_to<AudioStreamPlayer>(player)) {
		global->stop();
		global->queue_free();
	} else if (AudioStreamPlayer3D *spatial = Object::cast_to<AudioStreamPlayer3D>(player)) {
		spatial->stop();
		spatial->queue_free();
	}
}

void WorldAudioManager::_process_voices(double p_delta) {
	for (int i = fading_voices.size() - 1; i >= 0; i--) {
		const uint64_t token = fading_voices[i];
		SoundVoice *voice = sound_voices.getptr(token);
		if (!voice) {
			fading_voices.remove_at(i);
			continue;
		}
		if (voice->fade.advance(p_delta)) {
			_set_voice_volume(*voice);
		}
		if (voice->fade.current == voice->fade.target) {
			if (voice->retiring) {
				_remove_voice(token);
			} else {
				fading_voices.remove_at(i);
			}
		}
	}
}

uint64_t WorldAudioManager::push_music(const Ref<WorldMusicType> &p_type) {
	if (p_type.is_null()) {
		return 0;
	}
	const uint64_t token = next_token++;
	MusicContext context;
	context.type = p_type;
	music_contexts.insert(token, context);
	music_dirty = true;
	return token;
}

void WorldAudioManager::pop_music(uint64_t p_token) {
	if (p_token != BASE_MUSIC && music_contexts.erase(p_token)) {
		music_dirty = true;
	}
}

void WorldAudioManager::set_base_music(const Ref<WorldMusicType> &p_type) {
	const MusicContext *current = music_contexts.getptr(BASE_MUSIC);
	if ((!current && p_type.is_null()) || (current && current->type == p_type)) {
		return;
	}
	// A repeated base slot can refer to an entirely different playlist. Retire
	// its prior deck under a separate ID while the new base fades in.
	const int deck = _find_deck(BASE_MUSIC);
	if (deck >= 0) {
		music_decks[deck].token = next_token++;
	}
	if (p_type.is_null()) {
		music_contexts.erase(BASE_MUSIC);
	} else {
		MusicContext context;
		context.type = p_type;
		music_contexts.insert(BASE_MUSIC, context);
	}
	music_dirty = true;
}

Ref<WorldMusicType> WorldAudioManager::get_active_music() const {
	const MusicContext *context = music_contexts.getptr(_choose_music_context());
	return context ? context->type : Ref<WorldMusicType>();
}

uint64_t WorldAudioManager::_choose_music_context(uint64_t p_exclude) const {
	uint64_t selected = 0;
	int priority = 0;
	for (const KeyValue<uint64_t, MusicContext> &entry : music_contexts) {
		if (entry.key == p_exclude) {
			continue;
		}
		const int candidate = entry.value.type->get_priority();
		if (selected == 0 || candidate < priority || (candidate == priority && entry.key > selected)) {
			selected = entry.key;
			priority = candidate;
		}
	}
	return selected;
}

int WorldAudioManager::_find_deck(uint64_t p_token) const {
	if (p_token != 0) {
		for (int i = 0; i < MUSIC_DECKS; i++) {
			if (music_decks[i].token == p_token) {
				return i;
			}
		}
	}
	return -1;
}

int WorldAudioManager::_available_deck() const {
	int quietest = -1;
	for (int i = 0; i < MUSIC_DECKS; i++) {
		const MusicDeck &deck = music_decks[i];
		if (deck.token == 0) {
			return i;
		}
		if (deck.token != foreground_music && deck.token != background_music &&
				(quietest < 0 || deck.fade.current < music_decks[quietest].fade.current)) {
			quietest = i;
		}
	}
	return quietest;
}

int WorldAudioManager::_choose_track(const MusicContext &p_context) const {
	const TypedArray<WorldSoundDescriptor> tracks = p_context.type->get_tracks();
	const PackedFloat32Array weights = p_context.type->get_weights();
	double available = 0.0;
	double previous = 0.0;
	for (int i = 0; i < tracks.size(); i++) {
		const Ref<WorldSoundDescriptor> track = tracks[i];
		if (track.is_null() || track->get_stream().is_null()) {
			continue;
		}
		const double weight = i < weights.size() ? weights[i] : 1.0;
		if (i == p_context.last_track) {
			previous = weight;
		} else {
			available += weight;
		}
	}
	if (available <= 0.0) {
		return previous > 0.0 ? p_context.last_track : -1;
	}
	double draw = Math::random(0.0, available);
	int selected = -1;
	for (int i = 0; i < tracks.size(); i++) {
		const Ref<WorldSoundDescriptor> track = tracks[i];
		const double weight = i < weights.size() ? weights[i] : 1.0;
		if (i == p_context.last_track || track.is_null() || track->get_stream().is_null() || weight <= 0.0) {
			continue;
		}
		selected = i;
		draw -= weight;
		if (draw < 0.0) {
			break;
		}
	}
	return selected;
}

void WorldAudioManager::_resolve_music() {
	music_dirty = false;
	const uint64_t old_foreground = foreground_music;
	foreground_music = _choose_music_context();
	background_music = 0;
	music_background_gain = 0.0f;
	const MusicContext *foreground = music_contexts.getptr(foreground_music);
	if (foreground) {
		music_fade_in = MAX(double(foreground->type->get_fade_seconds()), MINIMUM_MUSIC_FADE);
		const float duck_db = foreground->type->get_duck_db();
		if (duck_db > MINIMUM_GAIN_DB) {
			background_music = _choose_music_context(foreground_music);
			// Decks track power. Convert double the dB here so sqrt(power)
			// produces the exact authored attenuation when it reaches target.
			music_background_gain = Math::db_to_linear(duck_db * 2.0f);
		}
	}
	for (MusicDeck &deck : music_decks) {
		if (deck.token == 0) {
			continue;
		}
		const float target = deck.token == foreground_music ? 1.0f : deck.token == background_music ? music_background_gain : 0.0f;
		const double duration = target > deck.fade.current ? music_fade_in : deck.fade_out_seconds;
		deck.fade.retarget(target, duration);
	}
	if (foreground_music != old_foreground) {
		const Ref<WorldMusicType> active = foreground ? foreground->type : Ref<WorldMusicType>();
		emit_signal(SNAME("music_context_changed"), active);
	}
}

void WorldAudioManager::_update_music(double p_delta) {
	if (music_dirty) {
		_resolve_music();
	}
	_start_music(foreground_music, 1.0f, p_delta);
	_start_music(background_music, music_background_gain, p_delta);
	for (int i = 0; i < MUSIC_DECKS; i++) {
		MusicDeck &deck = music_decks[i];
		if (deck.token == 0) {
			continue;
		}
		if (deck.fade.advance(p_delta)) {
			deck.player->set_volume_linear(Math::sqrt(deck.fade.current) * deck.track_gain);
		}
		if (deck.fade.current == 0.0f && deck.fade.target == 0.0f) {
			_release_deck(i, true);
		}
	}
}

void WorldAudioManager::_start_music(uint64_t p_token, float p_weight, double p_delta) {
	if (p_token == 0 || _find_deck(p_token) >= 0) {
		return;
	}
	MusicContext *context = music_contexts.getptr(p_token);
	if (!context || context->silent) {
		return;
	}
	if (context->wait_remaining > 0.0) {
		context->wait_remaining -= p_delta;
		if (context->wait_remaining > 0.0) {
			return;
		}
	}
	if (context->track.is_null()) {
		context->last_track = _choose_track(*context);
		if (context->last_track < 0) {
			context->silent = true;
			return;
		}
		context->track = context->type->get_tracks()[context->last_track];
		context->resume_at = 0.0f;
	}
	const int index = _available_deck();
	if (index < 0) {
		return;
	}
	_release_deck(index, true);
	MusicDeck &deck = music_decks[index];
	deck.token = p_token;
	deck.track_gain = descriptor_gain(context->track);
	deck.fade_out_seconds = MAX(double(context->type->get_fade_seconds()), MINIMUM_MUSIC_FADE);
	deck.loop = context->track->get_loop() && !context->type->get_one_shot();
	deck.fade.retarget(p_weight, music_fade_in);
	deck.player->set_stream(stream_with_loop(context->track->get_stream(), deck.loop));
	deck.player->set_pitch_scale(context->track->get_pitch_scale());
	deck.player->set_volume_linear(0.0f);
	deck.player->play(context->resume_at);
}

void WorldAudioManager::_release_deck(int p_index, bool p_remember) {
	MusicDeck &deck = music_decks[p_index];
	if (deck.token == 0) {
		return;
	}
	MusicContext *context = music_contexts.getptr(deck.token);
	const Ref<AudioStream> stream = deck.player->get_stream();
	if (p_remember && context && deck.player->is_playing() && stream.is_valid() && !stream->is_meta_stream()) {
		context->resume_at = deck.player->get_playback_position();
	}
	deck.token = 0;
	deck.fade = Fade();
	deck.player->stop();
	deck.player->set_stream(Ref<AudioStream>());
}

void WorldAudioManager::_music_finished(int p_index) {
	MusicDeck &deck = music_decks[p_index];
	const uint64_t token = deck.token;
	MusicContext *context = music_contexts.getptr(token);
	if (context && deck.loop && deck.fade.target > 0.0f) {
		deck.player->play();
		return;
	}
	_release_deck(p_index, false);
	if (!context) {
		return;
	}
	if (context->type->get_one_shot()) {
		music_contexts.erase(token);
		music_dirty = true;
		return;
	}
	const double minimum = context->type->get_silence_min_seconds();
	const double maximum = MAX(minimum, double(context->type->get_silence_max_seconds()));
	context->wait_remaining = Math::random(minimum, maximum);
	context->track.unref();
	context->resume_at = 0.0f;
}

void WorldAudioManager::set_base_acoustic_space(const Ref<WorldAcousticSpaceProfile> &p_profile) {
	base_acoustic_space = p_profile;
	_resolve_acoustic_space();
}

void WorldAudioManager::set_acoustic_space(Object *p_owner, const Ref<WorldAcousticSpaceProfile> &p_profile, int p_priority) {
	if (!p_owner) {
		return;
	}
	if (p_profile.is_null()) {
		clear_acoustic_space(p_owner);
		return;
	}
	const ObjectID owner_id = p_owner->get_instance_id();
	const AcousticSelection *current = acoustic_spaces.getptr(owner_id);
	if (!current || current->profile != p_profile || current->priority != p_priority) {
		acoustic_spaces.insert(owner_id, { p_profile, p_priority, ++acoustic_order });
		_resolve_acoustic_space();
	}
}

void WorldAudioManager::clear_acoustic_space(Object *p_owner) {
	if (p_owner && acoustic_spaces.erase(p_owner->get_instance_id())) {
		_resolve_acoustic_space();
	}
}

void WorldAudioManager::register_zone(WorldAcousticZone *p_zone) {
	const ObjectID id = p_zone->get_instance_id();
	if (!acoustic_zones.has(id)) {
		acoustic_zones.push_back(id);
		placements_dirty = true;
	}
}

void WorldAudioManager::unregister_zone(WorldAcousticZone *p_zone) {
	acoustic_zones.erase(p_zone->get_instance_id());
	clear_acoustic_space(p_zone);
}

void WorldAudioManager::register_marker(WorldSoundMarker *p_marker) {
	const ObjectID id = p_marker->get_instance_id();
	if (!sound_markers.has(id)) {
		sound_markers.push_back(id);
		placements_dirty = true;
	}
}

void WorldAudioManager::unregister_marker(WorldSoundMarker *p_marker) {
	sound_markers.erase(p_marker->get_instance_id());
}

void WorldAudioManager::_update_placements(double p_delta) {
	placement_elapsed += p_delta;
	if (!placements_dirty && placement_elapsed < 0.3) {
		return;
	}
	const double elapsed = placement_elapsed;
	placement_elapsed = 0.0;
	placements_dirty = false;
	const Vector<ObjectID> zones = acoustic_zones;
	for (const ObjectID &id : zones) {
		if (WorldAcousticZone *zone = ObjectDB::get_instance<WorldAcousticZone>(id)) {
			zone->update_listener();
		} else {
			acoustic_zones.erase(id);
		}
	}
	_resolve_acoustic_space();
	const Vector<ObjectID> markers = sound_markers;
	for (const ObjectID &id : markers) {
		if (WorldSoundMarker *marker = ObjectDB::get_instance<WorldSoundMarker>(id)) {
			marker->update_playback(elapsed);
		} else {
			sound_markers.erase(id);
		}
	}
}

void WorldAudioManager::_resolve_acoustic_space() {
	if (!running) {
		return;
	}
	const AcousticSelection *selected = nullptr;
	Vector<ObjectID> stale;
	for (const KeyValue<ObjectID, AcousticSelection> &entry : acoustic_spaces) {
		Object *owner = ObjectDB::get_instance(entry.key);
		const Node *owner_node = Object::cast_to<Node>(owner);
		if (!owner || (owner_node && !owner_node->is_inside_tree())) {
			stale.push_back(entry.key);
			continue;
		}
		if (!selected || entry.value.priority > selected->priority ||
				(entry.value.priority == selected->priority && entry.value.order > selected->order)) {
			selected = &entry.value;
		}
	}
	const Ref<WorldAcousticSpaceProfile> profile = selected ? selected->profile : base_acoustic_space;
	for (const ObjectID &owner : stale) {
		acoustic_spaces.erase(owner);
	}
	if (profile == active_acoustic_space) {
		return;
	}
	active_acoustic_space = profile;
	const Ref<WorldSoundDescriptor> ambience = profile.is_valid() ? profile->get_ambience() : Ref<WorldSoundDescriptor>();
	if (ambience != active_ambience) {
		stop_sound(ambience_token, SPACE_FADE_SECONDS);
		ambience_token = _play_sound(ambience, SNAME("Ambience"), 0.0f, nullptr, SPACE_FADE_SECONDS);
		active_ambience = ambience;
	}
	const Ref<WorldReverbProfile> reverb_profile = profile.is_valid() ? profile->get_reverb() : Ref<WorldReverbProfile>();
	initial_reverb = current_reverb;
	// With the wet output fading to zero, retain the previous room shape so
	// its tail decays naturally as the listener returns to open air.
	target_reverb = current_reverb;
	if (reverb_profile.is_valid()) {
		target_reverb.size = reverb_profile->get_room_size();
		target_reverb.damping = reverb_profile->get_damping();
		target_reverb.spread = reverb_profile->get_spread();
		target_reverb.dry = reverb_profile->get_dry();
		target_reverb.wet = reverb_profile->get_wet();
		target_reverb.predelay = reverb_profile->get_predelay_msec();
		target_reverb.feedback = reverb_profile->get_predelay_feedback();
		target_reverb.highpass = reverb_profile->get_hipass();
	} else {
		target_reverb.dry = 1.0f;
		target_reverb.wet = 0.0f;
	}
	reverb_fade = Fade();
	reverb_fade.retarget(1.0f, SPACE_FADE_SECONDS);
	if (target_reverb.wet > 0.0f || target_reverb.dry != 1.0f) {
		_enable_reverb(true);
	}
	emit_signal(SNAME("acoustic_space_changed"), active_acoustic_space);
}

void WorldAudioManager::_enable_reverb(bool p_enabled) {
	AudioServer &server = *AudioServer::get_singleton();
	const int acoustic = server.get_bus_index(SNAME("Acoustic"));
	if (acoustic < 0 || reverb.is_null()) {
		return;
	}
	const int count = server.get_bus_effect_count(acoustic);
	for (int i = 0; i < count; i++) {
		if (server.get_bus_effect(acoustic, i).ptr() == reverb.ptr()) {
			server.set_bus_effect_enabled(acoustic, i, p_enabled);
			return;
		}
	}
}

void WorldAudioManager::_update_reverb(double p_delta) {
	if (reverb.is_null() || !reverb_fade.advance(p_delta)) {
		return;
	}
	const float weight = reverb_fade.current;
	current_reverb.size = Math::lerp(initial_reverb.size, target_reverb.size, weight);
	current_reverb.damping = Math::lerp(initial_reverb.damping, target_reverb.damping, weight);
	current_reverb.spread = Math::lerp(initial_reverb.spread, target_reverb.spread, weight);
	current_reverb.dry = Math::lerp(initial_reverb.dry, target_reverb.dry, weight);
	current_reverb.wet = Math::lerp(initial_reverb.wet, target_reverb.wet, weight);
	current_reverb.predelay = Math::lerp(initial_reverb.predelay, target_reverb.predelay, weight);
	current_reverb.feedback = Math::lerp(initial_reverb.feedback, target_reverb.feedback, weight);
	current_reverb.highpass = Math::lerp(initial_reverb.highpass, target_reverb.highpass, weight);
	AudioServer &server = *AudioServer::get_singleton();
	server.lock();
	reverb->set_room_size(current_reverb.size);
	reverb->set_damping(current_reverb.damping);
	reverb->set_spread(current_reverb.spread);
	reverb->set_dry(current_reverb.dry);
	reverb->set_wet(current_reverb.wet);
	reverb->set_predelay_msec(current_reverb.predelay);
	reverb->set_predelay_feedback(current_reverb.feedback);
	reverb->set_hpf(current_reverb.highpass);
	server.unlock();
	if (weight == 1.0f && current_reverb.wet == 0.0f && current_reverb.dry == 1.0f) {
		_enable_reverb(false);
	}
}

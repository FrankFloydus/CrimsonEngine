#include "audio.hpp"

#include "live_weather.hpp"
#include "weather_profile.hpp"
#include "weather_state.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include <godot_cpp/classes/audio_stream_randomizer.hpp>
#include <godot_cpp/classes/collision_object3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/physics_direct_space_state3d.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/scene_tree_timer.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

namespace dynamic_sky {
using namespace godot;

namespace {
constexpr const char *thunder_scene = "res://addons/dynamic_sky/audio/thunder_voice.tscn";
constexpr const char *cardinal_scene = "res://addons/dynamic_sky/audio/cardinal_weather_beds.tscn";
constexpr const char *bed_names[] = { "rain", "snow", "wind", "dust" };
constexpr const char *emitter_names[] = { "Rain", "Snow", "Wind", "Dust" };
constexpr const char *loop_fields[] = {
	"rain", "rain_sheltered", "snow", "snow_sheltered", "wind", "wind_sheltered",
	"dust", "dust_sheltered", "close_rain", "close_rain_sheltered", "whistle", "whistle_sheltered",
};

const Vector2 full_cover(1, 1);
const Vector4 full_cardinal_cover(1, 1, 1, 1);
const Vector3 up(0, 1, 0);

template <typename T>
T *resolve(ObjectID id) {
	return Object::cast_to<T>(ObjectDB::get_instance(id));
}

Node *world_audio_manager(Node &p_owner) {
	return p_owner.get_node_or_null(NodePath("/root/GameAudio"));
}

TypedArray<RID> listener_colliders(Node *listener) {
	TypedArray<RID> exclude;
	for (Node *ancestor = listener; ancestor; ancestor = ancestor->get_parent()) {
		if (CollisionObject3D *collider = Object::cast_to<CollisionObject3D>(ancestor)) {
			exclude.append(collider->get_rid());
		}
	}
	return exclude;
}

Vector3 directional_position(Vector3 offset, Vector3 upwind) {
	return upwind * Vector2(offset.x, offset.z).length() + up * offset.y;
}

Ref<AudioStream> choose_recording(const Ref<AudioStreamRandomizer> &pool, const Ref<AudioStream> &previous, RandomNumberGenerator &rng) {
	const int count = pool->get_streams_count();
	const auto mode = pool->get_playback_mode();
	if (mode == AudioStreamRandomizer::PLAYBACK_SEQUENTIAL) {
		std::vector<Ref<AudioStream>> streams;
		for (int index = 0; index < count; ++index) {
			const Ref<AudioStream> stream = pool->get_stream(index);
			if (stream.is_valid() && std::find(streams.begin(), streams.end(), stream) == streams.end()) {
				streams.push_back(stream);
			}
		}
		if (streams.empty()) {
			return {};
		}
		const auto last = std::find(streams.begin(), streams.end(), previous);
		return last != streams.end() && last + 1 != streams.end() ? *(last + 1) : streams.front();
	}

	const bool avoid_repeat = mode == AudioStreamRandomizer::PLAYBACK_RANDOM_NO_REPEATS;
	double total_weight = 0.0;
	Ref<AudioStream> selected;
	Ref<AudioStream> repeat;
	for (int index = 0; index < count; ++index) {
		const Ref<AudioStream> stream = pool->get_stream(index);
		const double weight = pool->get_stream_probability_weight(index);
		if (stream.is_null() || weight <= 0.0) {
			continue;
		}
		if (avoid_repeat && stream == previous) {
			repeat = stream;
			continue;
		}
		total_weight += weight;
		if (selected.is_null() || rng.randf() * total_weight < weight) {
			selected = stream;
		}
	}
	return selected.is_valid() ? selected : repeat;
}

WeatherLoopRecording select_recording(const Ref<AudioStream> &stream, Dictionary &history, RandomNumberGenerator &rng) {
	WeatherLoopRecording playback{ stream };
	std::vector<uint64_t> seen_pools;
	Ref<AudioStreamRandomizer> pool = playback.stream;
	while (pool.is_valid()) {
		const uint64_t id = pool->get_instance_id();
		if (std::find(seen_pools.begin(), seen_pools.end(), id) != seen_pools.end()) {
			return {};
		}
		seen_pools.push_back(id);
		const Ref<AudioStream> previous = history.get(id, Variant());
		playback.stream = choose_recording(pool, previous, rng);
		history[id] = playback.stream;
		const double pitch_range = Math::log(Math::max(double(pool->get_random_pitch()), 1.0));
		const double gain_range = pool->get_random_volume_offset_db();
		playback.pitch *= Math::exp(rng.randf_range(-pitch_range, pitch_range));
		playback.gain *= Math::db_to_linear(rng.randf_range(-gain_range, gain_range));
		pool = playback.stream;
	}
	return playback;
}

WeatherLoopRecording prepare_thunder_playback(const Ref<AudioStream> &p_stream, Dictionary &r_history, RandomNumberGenerator &r_random) {
	WeatherLoopRecording playback = select_recording(p_stream, r_history, r_random);
	playback.stream = audio_stream_with_loop(playback.stream, false);
	return playback;
}

Ref<AudioStream> prepare_loop(const Ref<AudioStream> &p_stream, const Dictionary &p_previous, Dictionary &r_cache) {
	if (p_stream.is_null()) {
		return {};
	}
	if (r_cache.has(p_stream)) {
		return r_cache[p_stream];
	}
	if (p_previous.has(p_stream)) {
		r_cache[p_stream] = p_previous[p_stream];
		return r_cache[p_stream];
	}
	const Ref<AudioStreamRandomizer> pool = p_stream;
	if (pool.is_null()) {
		const Ref<AudioStream> loop = audio_stream_with_loop(p_stream, true);
		r_cache[p_stream] = loop;
		return loop;
	}

	// Mark the pool before following its children. Cyclic slots cannot play.
	r_cache[p_stream] = Variant();
	Ref<AudioStreamRandomizer> loop;
	loop.instantiate();
	loop->set_playback_mode(pool->get_playback_mode());
	loop->set_random_pitch(pool->get_random_pitch());
	loop->set_random_volume_offset_db(pool->get_random_volume_offset_db());
	for (int index = 0; index < pool->get_streams_count(); ++index) {
		const double weight = pool->get_stream_probability_weight(index);
		if (!std::isfinite(weight) || (pool->get_playback_mode() != AudioStreamRandomizer::PLAYBACK_SEQUENTIAL && weight <= 0.0)) {
			continue;
		}
		const Ref<AudioStream> child = prepare_loop(pool->get_stream(index), p_previous, r_cache);
		if (child.is_valid()) {
			loop->add_stream(-1, child, weight);
		}
	}
	if (loop->get_streams_count() == 0) {
		return {};
	}
	r_cache[p_stream] = loop;
	return loop;
}
} // namespace

WeatherLoopRecording select_weather_loop_recording(const Ref<AudioStream> &p_stream, Dictionary &r_history,
		Ref<RandomNumberGenerator> &r_random) {
	if (Ref<AudioStreamRandomizer>(p_stream).is_null()) {
		return WeatherLoopRecording{ p_stream };
	}
	if (r_random.is_null()) {
		r_random.instantiate();
	}
	return select_recording(p_stream, r_history, *r_random.ptr());
}

void SkyWeatherAudioNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("apply_weather", "rain", "snow", "dust", "wind", "source_strength", "gust", "mean_wind"),
			&SkyWeatherAudioNative::apply_weather, DEFVAL(-1.0), DEFVAL(1.0),
			DEFVAL(Vector2(std::numeric_limits<real_t>::infinity(), std::numeric_limits<real_t>::infinity())));
	ClassDB::bind_method(D_METHOD("set_underwater", "underwater"), &SkyWeatherAudioNative::set_underwater);
	ClassDB::bind_method(D_METHOD("get_thunder_bus"), &SkyWeatherAudioNative::get_thunder_bus);
	ClassDB::bind_method(D_METHOD("play_thunder", "world_position", "intensity", "sound", "sheltered_sound"), &SkyWeatherAudioNative::play_thunder,
			DEFVAL(1.0), DEFVAL(Ref<AudioStream>()), DEFVAL(Ref<AudioStream>()));

#define BIND_AUDIO_VALUE(type, name, hint, hint_text, usage) \
	ClassDB::bind_method(D_METHOD("set_" #name, "value"), &SkyWeatherAudioNative::set_##name); \
	ClassDB::bind_method(D_METHOD("get_" #name), &SkyWeatherAudioNative::get_##name); \
	ADD_PROPERTY(PropertyInfo(Variant::type, #name, hint, hint_text, usage), "set_" #name, "get_" #name)

	BIND_AUDIO_VALUE(OBJECT, listener_override, PROPERTY_HINT_NODE_TYPE, "Node3D", PROPERTY_USAGE_DEFAULT);
	BIND_AUDIO_VALUE(OBJECT, clips, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWeatherAudioClips", PROPERTY_USAGE_DEFAULT);
	BIND_AUDIO_VALUE(INT, occlusion_mask, PROPERTY_HINT_LAYERS_3D_PHYSICS, "", PROPERTY_USAGE_DEFAULT);
	BIND_AUDIO_VALUE(BOOL, use_cardinal_occlusion, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT);
	BIND_AUDIO_VALUE(FLOAT, cover_probe_distance, PROPERTY_HINT_RANGE, "1,100,0.5,suffix:m", PROPERTY_USAGE_DEFAULT);
	BIND_AUDIO_VALUE(FLOAT, cover_probe_spread, PROPERTY_HINT_RANGE, "0.1,3,0.05,suffix:m", PROPERTY_USAGE_DEFAULT);
	BIND_AUDIO_VALUE(FLOAT, cover_sample_interval, PROPERTY_HINT_RANGE, "0.05,1,0.01,suffix:s", PROPERTY_USAGE_DEFAULT);
	BIND_AUDIO_VALUE(FLOAT, mix_response_seconds, PROPERTY_HINT_RANGE, "0.05,2,0.01,suffix:s", PROPERTY_USAGE_DEFAULT);
	BIND_AUDIO_VALUE(FLOAT, full_wind_speed, PROPERTY_HINT_RANGE, "1,60,0.5,suffix:m/s", PROPERTY_USAGE_DEFAULT);
	BIND_AUDIO_VALUE(FLOAT, speed_of_sound, PROPERTY_HINT_RANGE, "200,450,1,suffix:m/s", PROPERTY_USAGE_DEFAULT);
	BIND_AUDIO_VALUE(FLOAT, thunder_range, PROPERTY_HINT_RANGE, "50,10000,10,or_greater,suffix:m", PROPERTY_USAGE_DEFAULT);

	BIND_AUDIO_VALUE(BOOL, enabled, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_AUDIO_VALUE(BOOL, occlusion_enabled, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_AUDIO_VALUE(FLOAT, master_gain_db, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_AUDIO_VALUE(FLOAT, rain_gain_db, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_AUDIO_VALUE(FLOAT, snow_gain_db, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_AUDIO_VALUE(FLOAT, wind_gain_db, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_AUDIO_VALUE(FLOAT, dust_gain_db, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_AUDIO_VALUE(FLOAT, whistle_gain_db, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_AUDIO_VALUE(FLOAT, thunder_gain_db, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_AUDIO_VALUE(FLOAT, indoor_gain_db, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_AUDIO_VALUE(FLOAT, indoor_cutoff_hz, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_AUDIO_VALUE(FLOAT, cardinal_probe_distance, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_AUDIO_VALUE(FLOAT, cardinal_sample_interval, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
#undef BIND_AUDIO_VALUE
}

void SkyWeatherAudioNative::_notification(int what) {
	if (Engine::get_singleton()->is_editor_hint()) {
		return;
	}
	if (what == NOTIFICATION_POST_ENTER_TREE) {
		Node3D *ambience = Object::cast_to<Node3D>(get_node_or_null(NodePath("Ambience")));
		if (!ambience) {
			set_physics_process(false);
			return;
		}
		ambience_id = ObjectID(ambience->get_instance_id());
		for (size_t index = 0; index < beds.size(); ++index) {
			Node3D *emitter = Object::cast_to<Node3D>(ambience->get_node_or_null(NodePath(emitter_names[index])));
			if (emitter) {
				if (!emitter_ids[index].is_valid()) {
					authored_offsets[index] = emitter->get_position();
				}
				emitter_ids[index] = ObjectID(emitter->get_instance_id());
				beds[index].bind(emitter, 0.0);
			}
		}
		if (random.is_null()) {
			random.instantiate();
		}
		buses.create(get_instance_id());
		buses.set_enabled(enabled);
		buses.set_master_gain(master_gain_db);
		for (size_t index = 0; index < layer_gains.size(); ++index) {
			buses.set_layer_gain(AudioLayer(index), layer_gains[index]);
		}
		refresh_indoor_mix();
		route_beds();
		refresh_clips();
		set_physics_process(enabled);
	} else if (what == NOTIFICATION_EXIT_TREE && buses.is_active()) {
		stop_audio();
		buses.release();
	}
}

void SkyWeatherAudioNative::set_listener_override(Node3D *listener) {
	listener_override_id = listener ? ObjectID(listener->get_instance_id()) : ObjectID();
}

Node3D *SkyWeatherAudioNative::get_listener_override() const {
	return resolve<Node3D>(listener_override_id);
}

Node3D *SkyWeatherAudioNative::get_listener() const {
	return audio_listener(const_cast<SkyWeatherAudioNative *>(this), get_listener_override());
}

void SkyWeatherAudioNative::set_clips(const Ref<Resource> &value) {
	if (clips == value) {
		return;
	}
	const Callable changed = callable_mp(this, &SkyWeatherAudioNative::refresh_clips);
	if (clips.is_valid()) {
		clips->disconnect("changed", changed);
	}
	clips = value;
	if (clips.is_valid()) {
		clips->connect("changed", changed);
	}
	refresh_clips();
	refresh_indoor_mix();
}

void SkyWeatherAudioNative::set_weather_clips(const Ref<DynamicSkyWeatherAudioClips> &p_value) {
	if (weather_clips == p_value) {
		return;
	}
	const Callable changed = callable_mp(this, &SkyWeatherAudioNative::refresh_weather_clips);
	if (weather_clips.is_valid()) {
		weather_clips->disconnect("changed", changed);
	}
	weather_clips = p_value;
	if (weather_clips.is_valid()) {
		weather_clips->connect("changed", changed);
	}
	refresh_weather_clips();
}

void SkyWeatherAudioNative::set_sound_layer_profiles(const Dictionary &p_profiles) {
	sound_layers.begin_profiles();
	for (const Variant &key : p_profiles.keys()) {
		const Ref<Resource> authored = key;
		const Ref<DynamicSkyWeather> profile = SkyLiveWeatherNative::preview_profile(authored);
		const Ref<DynamicSkyWeatherAudioClips> audio = profile.is_valid() ? profile->get_audio_clips() : Ref<DynamicSkyWeatherAudioClips>();
		const double weight = p_profiles[key];
		if (audio.is_valid() && weight > 0.0) {
			sound_layers.add_profile(audio->get_layers(), weight);
		}
	}
}

void SkyWeatherAudioNative::refresh_weather_clips() {
	refresh_loop_clips();
	refresh_indoor_mix();
}

void SkyWeatherAudioNative::set_use_cardinal_occlusion(bool value) {
	if (use_cardinal_occlusion != value) {
		use_cardinal_occlusion = value;
		probe_remaining = 0.0;
		cardinal_mix_initialized = false;
	}
}

void SkyWeatherAudioNative::set_enabled(bool value) {
	if (enabled == value) {
		return;
	}
	enabled = value;
	if (buses.is_active()) {
		buses.set_enabled(value);
		set_physics_process(value);
		if (!value) {
			stop_audio();
		}
	}
}

void SkyWeatherAudioNative::set_master_gain_db(double value) {
	master_gain_db = value;
	if (buses.is_active()) {
		buses.set_master_gain(value);
	}
}

void SkyWeatherAudioNative::set_layer_gain(AudioLayer layer, double gain) {
	layer_gains[size_t(layer)] = gain;
	if (buses.is_active()) {
		buses.set_layer_gain(layer, gain);
	}
}

void SkyWeatherAudioNative::set_occlusion_enabled(bool value) {
	if (occlusion_enabled != value) {
		occlusion_enabled = value;
		probe_remaining = 0.0;
		previous_listener_id = ObjectID();
		refresh_indoor_mix();
	}
}

void SkyWeatherAudioNative::set_indoor_gain_db(double value) {
	indoor_gain_db = value;
	refresh_indoor_mix();
}

void SkyWeatherAudioNative::set_indoor_cutoff_hz(double value) {
	indoor_cutoff_hz = value;
	refresh_indoor_mix();
}

SkyCardinalWeatherBedsNative *SkyWeatherAudioNative::get_cardinal_beds() const {
	return resolve<SkyCardinalWeatherBedsNative>(cardinal_beds_id);
}

void SkyWeatherAudioNative::route_beds() {
	for (size_t index = 0; index < beds.size(); ++index) {
		beds[index].route(buses, AudioLayer(index));
	}
	if (SkyCardinalWeatherBedsNative *cardinal = get_cardinal_beds()) {
		cardinal->route_buses(buses);
	}
}

void SkyWeatherAudioNative::refresh_clips() {
	if (!buses.is_active()) {
		return;
	}
	thunder_open.unref();
	thunder_open_history.clear();
	if (clips.is_valid()) {
		Ref<AudioStream> open = clips->get("thunder");
		if (open.is_null()) {
			open = clips->get("thunder_sheltered");
		}
		thunder_open = audio_stream_with_loop(open, false);
	}
	refresh_loop_clips();
}

void SkyWeatherAudioNative::refresh_loop_clips() {
	if (!buses.is_active()) {
		return;
	}
	Dictionary next_cache;
	loop_clips.clear();
	for (size_t index = 0; index < std::size(loop_fields); index += 2) {
		const StringName outdoor_field(loop_fields[index]);
		const StringName sheltered_field(loop_fields[index + 1]);
		Ref<AudioStream> chosen;
		for (const Ref<Resource> &source : { Ref<Resource>(weather_clips), clips }) {
			if (source.is_valid()) {
				chosen = source->get(outdoor_field);
				if (chosen.is_null()) {
					chosen = source->get(sheltered_field);
				}
			}
			if (chosen.is_valid()) {
				break;
			}
		}
		const Ref<AudioStream> outdoor = prepare_loop(chosen, loop_cache, next_cache);
		if (outdoor.is_valid()) {
			loop_clips[outdoor_field] = outdoor;
			loop_clips[sheltered_field] = outdoor;
		}
	}
	loop_cache = next_cache;
	for (size_t index = 0; index < beds.size(); ++index) {
		const StringName open(bed_names[index]);
		const StringName sheltered(String(bed_names[index]) + String("_sheltered"));
		beds[index].set_clips(loop_clips.get(open, Variant()), loop_clips.get(sheltered, Variant()),
				clips.is_valid() || loop_clips.has(open) || loop_clips.has(sheltered));
	}
	if (SkyCardinalWeatherBedsNative *cardinal = get_cardinal_beds()) {
		cardinal->set_clips(loop_clips, clips.is_valid());
	}
}

double SkyWeatherAudioNative::current_indoor_cutoff() const {
	return weather_clips.is_valid() && weather_clips->get_shelter_override() ? weather_clips->get_shelter_cutoff_hz() : indoor_cutoff_hz;
}

void SkyWeatherAudioNative::refresh_indoor_mix() {
	if (!buses.is_active()) {
		return;
	}
	const bool active = occlusion_enabled && !underwater;
	const double authored_gain = weather_clips.is_valid() && weather_clips->get_shelter_override() ? weather_clips->get_shelter_gain_db() : indoor_gain_db;
	const double gain_db = active ? authored_gain : 0.0;
	const bool filter_active = active || (underwater && (clips.is_valid() || !loop_clips.is_empty()));
	buses.set_indoor_mix(gain_db, filter_active ? current_indoor_cutoff() : WeatherAudioBuses::filter_bypass_hz);
	baked_indoor_gain = Math::db_to_linear(gain_db);
	for (auto &bed : beds) {
		bed.indoor_gain = baked_indoor_gain;
	}
	if (SkyCardinalWeatherBedsNative *cardinal = get_cardinal_beds()) {
		cardinal->set_baked_indoor_gain(baked_indoor_gain);
	}
}

void SkyWeatherAudioNative::stop_audio() {
	sound_layers.stop(world_audio_manager(*this));
	++tree_generation;
	previous_listener_id = ObjectID();
	mixed_intensity = Vector4();
	cardinal_mix_initialized = false;
	for (auto &bed : beds) {
		bed.stop();
	}
	if (SkyCardinalWeatherBedsNative *cardinal = get_cardinal_beds()) {
		cardinal->stop_beds();
	}
	for (int index = 0; index < get_child_count(); ++index) {
		Node *source = get_child(index);
		if (source->get_scene_file_path() != thunder_scene) {
			continue;
		}
		for (const char *voice : { "Open", "Sheltered" }) {
			if (auto *player = Object::cast_to<AudioStreamPlayer3D>(source->get_node_or_null(NodePath(voice)))) {
				player->stop();
			}
		}
		source->queue_free();
	}
}

void SkyWeatherAudioNative::_physics_process(double delta) {
	Node3D *listener = get_listener();
	if (!listener) {
		if (sound_layers.is_active()) {
			sound_layers.stop(world_audio_manager(*this));
		}
		previous_listener_id = ObjectID();
		mixed_intensity = Vector4();
		cardinal_mix_initialized = false;
		update_beds();
		return;
	}
	const Vector3 upwind = Vector3(-wind.x, 0.0, -wind.y).normalized();
	const Vector3 shelter_upwind = Vector3(-shelter_wind.x, 0.0, -shelter_wind.y).normalized();
	if (Node3D *ambience = resolve<Node3D>(ambience_id)) {
		ambience->set_global_position(listener->get_global_position());
	}
	for (AudioLayer layer : { AudioLayer::wind, AudioLayer::dust }) {
		if (Node3D *emitter = resolve<Node3D>(emitter_ids[size_t(layer)])) {
			emitter->set_position(directional_position(authored_offsets[size_t(layer)], upwind));
		}
	}

	const ObjectID listener_id(listener->get_instance_id());
	const bool new_listener = listener_id != previous_listener_id;
	if (underwater || !occlusion_enabled) {
		target_cover = underwater ? full_cover : Vector2();
		target_cardinal_cover = underwater ? full_cardinal_cover : Vector4();
		target_rain_portal = 0.0;
		target_close_rain_cover = underwater ? 1.0 : 0.0;
	} else if (sound_layers.is_active() || intensity != Vector4() || mixed_intensity.length_squared() > audio_audible_intensity) {
		probe_remaining -= delta;
		if (probe_remaining <= 0.0 || new_listener) {
			target_cover = sample_cover(listener, shelter_upwind);
			const bool snap = new_listener || mixed_intensity.is_zero_approx();
			if (snap) {
				cover = target_cover;
			}
			if (use_cardinal_occlusion && (snap || !cardinal_mix_initialized)) {
				cardinal_cover = target_cardinal_cover;
				rain_portal = target_rain_portal;
				close_rain_cover = target_close_rain_cover;
				cardinal_mix_initialized = true;
			}
			probe_remaining = use_cardinal_occlusion ? cardinal_sample_interval : cover_sample_interval;
		}
	} else {
		probe_remaining = 0.0;
	}
	previous_listener_id = listener_id;
	const double blend = Math::min(delta / Math::max(mix_response_seconds, 0.001), 1.0);
	cover = cover.move_toward(target_cover, blend);
	mixed_intensity = mixed_intensity.lerp(intensity, blend);
	if (use_cardinal_occlusion) {
		cardinal_cover = cardinal_cover.lerp(target_cardinal_cover, blend);
		rain_portal = Math::lerp(rain_portal, target_rain_portal, blend);
		close_rain_cover = Math::lerp(close_rain_cover, target_close_rain_cover, blend);
	}
	const bool audible = listener->get_viewport()->is_audio_listener_3d();
	update_beds(audible, delta);
	if (sound_layers.is_active() && audible && random.is_valid()) {
		if (Node *manager = world_audio_manager(*this)) {
			const double shelter = Math::max(cover.x, cover.y);
			const double cutoff = std::exp(Math::lerp(std::log(WeatherAudioBuses::filter_bypass_hz), std::log(current_indoor_cutoff()), shelter));
			buses.set_overlay_cutoff(shelter <= 0.001 ? WeatherAudioBuses::filter_bypass_hz : cutoff);
			sound_layers.tick(*manager, *random.ptr(), buses.route_overlays(), listener->get_global_position(),
					Vector4(wind.length(), mixed_intensity.x, mixed_intensity.y, mixed_intensity.w), shelter, delta);
		}
	} else if (sound_layers.is_active() && !audible) {
		sound_layers.stop(world_audio_manager(*this));
	}
}

void SkyWeatherAudioNative::apply_weather(double rain, double snow, double dust, Vector2 velocity, double strength, double gust, Vector2 mean_wind) {
	wind = velocity;
	shelter_wind = mean_wind.is_finite() ? mean_wind : velocity;
	source_wind_strength = strength >= 0.0 ? Math::clamp(strength, 0.0, 10.0) : SkyWeatherStateNative::source_wind_strength(velocity);
	wind_gust = Math::max(gust, 0.0);
	intensity = Vector4(Math::clamp(rain, 0.0, 1.0), Math::clamp(snow, 0.0, 1.0),
			Math::clamp(wind.length() / Math::max(full_wind_speed, 0.001), 0.0, 1.0), Math::clamp(dust, 0.0, 1.0));
}

void SkyWeatherAudioNative::set_underwater(bool value) {
	if (underwater == value) {
		return;
	}
	underwater = value;
	probe_remaining = 0.0;
	refresh_indoor_mix();
	if (underwater) {
		target_cover = cover = full_cover;
		target_cardinal_cover = cardinal_cover = full_cardinal_cover;
		target_rain_portal = rain_portal = 0.0;
		target_close_rain_cover = close_rain_cover = 1.0;
	} else if (is_inside_tree()) {
		previous_listener_id = ObjectID();
	}
	if (buses.is_active() && enabled) {
		Node3D *listener = get_listener();
		update_beds(listener && listener->get_viewport()->is_audio_listener_3d());
	}
}

Vector2 SkyWeatherAudioNative::sample_cover(Node3D *listener, const Vector3 &upwind) {
	if (!occlusion_enabled || occlusion_mask == 0) {
		target_cardinal_cover = Vector4();
		target_rain_portal = 0.0;
		target_close_rain_cover = 0.0;
		return Vector2();
	}
	const Vector3 origin = listener->get_global_position();
	const TypedArray<RID> exclude = listener_colliders(listener);
	const double distance = use_cardinal_occlusion ? cardinal_probe_distance : cover_probe_distance;
	const AudioOpenness openness = sampler.sample(get_world_3d()->get_direct_space_state(), origin, occlusion_mask, exclude, distance);
	Vector2 result(1.0 - openness.upward, 1.0 - openness.in_direction(upwind));
	if (use_cardinal_occlusion) {
		const PortalOpenings openings = sample_portals(origin, upwind, exclude);
		target_cardinal_cover = (full_cardinal_cover - openness.cardinal - openings.cardinal).clamp(Vector4(), full_cardinal_cover);
		target_rain_portal = Math::min(double(openings.legacy.x), 1.0);
		const double global_open = Math::max(openness.global + openings.legacy.x, Math::min(openness.upward, 0.7));
		target_close_rain_cover = 1.0 - Math::min(global_open, 1.0);
		return (result - openings.legacy).clamp(Vector2(), full_cover);
	}
	const double roof = blocked_fraction(origin, origin + up * cover_probe_distance, exclude);
	result.x = Math::max(double(result.x), roof);
	result.y = Math::max(double(result.y), roof * 0.5);
	if (!result.is_zero_approx()) {
		result -= sample_portals(origin, upwind, exclude).legacy;
	}
	return result.clamp(Vector2(), full_cover);
}

SkyWeatherAudioNative::PortalOpenings SkyWeatherAudioNative::sample_portals(const Vector3 &origin, const Vector3 &upwind, const TypedArray<RID> &exclude) const {
	PortalOpenings openings;
	const Ref<World3D> world = get_world_3d();
	PhysicsDirectSpaceState3D *space = world->get_direct_space_state();
	if (!space) {
		return openings;
	}
	const TypedArray<Node> portals = get_tree()->get_nodes_in_group(StringName("dynamic_sky_weather_audio_portals"));
	for (int64_t index = 0; index < portals.size(); ++index) {
		Object *candidate = portals[index];
		auto *portal = Object::cast_to<DynamicSkyWeatherAudioPortal>(candidate);
		if (!portal || portal->get_world_3d() != world) {
			continue;
		}
		const Vector3 position = portal->get_global_position();
		const Vector3 offset = position - origin;
		const Vector2 openness = portal->openness_at(offset.length());
		if (openness.is_zero_approx()) {
			continue;
		}
		const Vector3 heading = Vector3(offset.x, 0.0, offset.z).normalized();
		const double upwind_open = openness.y * Math::max(upwind.dot(heading), real_t(0.0));
		if (!use_cardinal_occlusion && Math::is_zero_approx(openness.x) && Math::is_zero_approx(upwind_open)) {
			continue;
		}
		if (!offset.is_zero_approx()) {
			const Ref<PhysicsRayQueryParameters3D> ray = PhysicsRayQueryParameters3D::create(position, origin, occlusion_mask, exclude);
			ray->set_hit_from_inside(true);
			if (!space->intersect_ray(ray).is_empty()) {
				continue;
			}
		}
		openings.legacy += Vector2(openness.x, upwind_open);
		if (use_cardinal_occlusion) {
			openings.cardinal += Vector4(heading.x, -heading.x, heading.z, -heading.z).max(Vector4()) * openness.y;
		}
	}
	return openings;
}

double SkyWeatherAudioNative::blocked_fraction(const Vector3 &from, const Vector3 &to, const TypedArray<RID> &exclude) const {
	const Vector3 direction = to - from;
	if (!occlusion_enabled || occlusion_mask == 0 || direction.length_squared() < 0.01) {
		return 0.0;
	}
	Vector3 across = direction.cross(up).normalized();
	if (across.is_zero_approx()) {
		across = Vector3(1, 0, 0);
	}
	PhysicsDirectSpaceState3D *space = get_world_3d()->get_direct_space_state();
	if (!space) {
		return 0.0;
	}
	double blocked = 0.0;
	for (double sample : { 0.0, -1.0, 1.0 }) {
		const Vector3 offset = across * (sample * cover_probe_spread);
		const Ref<PhysicsRayQueryParameters3D> ray = PhysicsRayQueryParameters3D::create(from + offset, to + offset, occlusion_mask, exclude);
		ray->set_hit_from_inside(true);
		if (!space->intersect_ray(ray).is_empty()) {
			blocked += 1.0;
		}
	}
	return blocked / 3.0;
}

void SkyWeatherAudioNative::update_beds(bool centered_enabled, double p_delta) {
	if (SkyCardinalWeatherBedsNative *cardinal = get_cardinal_beds()) {
		cardinal->advance_fades(p_delta, mix_response_seconds);
	}
	const double basic_rain = update_directional_and_center_beds(centered_enabled);
	for (size_t index = 0; index < beds.size(); ++index) {
		beds[index].advance_fade(p_delta, mix_response_seconds);
		const double level = index == size_t(AudioLayer::rain) ? basic_rain : mixed_intensity[index];
		const double shelter = index < 2 ? cover.x : cover.y;
		const bool replaced = use_cardinal_occlusion && (index == size_t(AudioLayer::rain) || index == size_t(AudioLayer::wind));
		const bool dry = level <= audio_audible_intensity && intensity[index] <= audio_audible_intensity;
		if (!previous_listener_id.is_valid() || replaced || dry) {
			beds[index].stop();
		} else {
			beds[index].mix(level, shelter);
			if (level > audio_audible_intensity) {
				beds[index].start_if_missing();
			}
		}
	}
}

double SkyWeatherAudioNative::update_directional_and_center_beds(bool centered_enabled) {
	const double rain = mixed_intensity.x;
	const bool basic_close_rain = loop_clips.has(StringName("close_rain")) || loop_clips.has(StringName("close_rain_sheltered"));
	const bool basic_whistle = loop_clips.has(StringName("whistle")) || loop_clips.has(StringName("whistle_sheltered"));
	SkyCardinalWeatherBedsNative *cardinal = get_cardinal_beds();
	if (!previous_listener_id.is_valid() || !(use_cardinal_occlusion || basic_close_rain || basic_whistle)) {
		if (cardinal) {
			cardinal->stop_beds();
		}
		return rain;
	}
	if (!cardinal) {
		if (Math::max(rain, double(mixed_intensity.z)) <= audio_audible_intensity) {
			return rain;
		}
		const Ref<PackedScene> scene = ResourceLoader::get_singleton()->load(cardinal_scene);
		if (scene.is_null()) {
			return rain;
		}
		Node *instance = scene->instantiate();
		cardinal = Object::cast_to<SkyCardinalWeatherBedsNative>(instance);
		if (!cardinal) {
			if (instance) {
				instance->queue_free();
			}
			return rain;
		}
		cardinal_beds_id = ObjectID(cardinal->get_instance_id());
		add_child(cardinal);
		cardinal->route_buses(buses);
		cardinal->set_clips(loop_clips, clips.is_valid());
		cardinal->set_baked_indoor_gain(baked_indoor_gain);
		cardinal->set_global_basis(Basis());
	}
	if (Node3D *ambience = resolve<Node3D>(ambience_id)) {
		cardinal->set_global_position(ambience->get_global_position());
	}
	if (!use_cardinal_occlusion) {
		return cardinal->apply_basic_center_mix(rain, cover, centered_enabled && basic_close_rain,
				centered_enabled && basic_whistle, source_wind_strength, wind_gust);
	}
	const Vector4 rain_cover = (cardinal_cover - full_cardinal_cover * rain_portal).max(Vector4());
	cardinal->apply_mix(rain, mixed_intensity.z, rain_cover, cardinal_cover, close_rain_cover, wind,
			centered_enabled, source_wind_strength, wind_gust);
	return rain;
}

StringName SkyWeatherAudioNative::get_thunder_bus() const {
	return buses.route(AudioLayer::thunder);
}

void SkyWeatherAudioNative::play_thunder(Vector3 position, double level, const Ref<AudioStream> &p_sound, const Ref<AudioStream> &p_sheltered_sound) {
	if (!enabled || !buses.is_active() || !is_inside_tree() || level <= 0.0) {
		return;
	}
	Node3D *listener = get_listener();
	if (!listener) {
		return;
	}
	const double distance = listener->get_global_position().distance_to(position);
	if (distance < thunder_range) {
		const Ref<SceneTreeTimer> arrival = get_tree()->create_timer(distance / Math::max(speed_of_sound, 1.0), false, true);
		arrival->connect("timeout", callable_mp(this, &SkyWeatherAudioNative::play_arrived_thunder).bind(position, level, tree_generation,
				p_sound, p_sheltered_sound), CONNECT_ONE_SHOT);
	}
}

void SkyWeatherAudioNative::play_arrived_thunder(Vector3 position, double p_intensity, int64_t generation, const Ref<AudioStream> &p_sound,
		const Ref<AudioStream> &p_sheltered_sound) {
	if (!enabled || !is_inside_tree() || generation != tree_generation) {
		return;
	}
	Node3D *listener = get_listener();
	if (!listener || listener->get_global_position().distance_to(position) >= thunder_range) {
		return;
	}
	const Vector3 source_position = position + up * 2.0;
	const double shelter = underwater ? 1.0 : blocked_fraction(listener->get_global_position(), source_position, listener_colliders(listener));
	if (thunder_voice_scene.is_null()) {
		thunder_voice_scene = ResourceLoader::get_singleton()->load(thunder_scene);
	}
	if (thunder_voice_scene.is_null()) {
		return;
	}
	Node *instance = thunder_voice_scene->instantiate();
	Node3D *source = Object::cast_to<Node3D>(instance);
	if (!source) {
		if (instance) {
			instance->queue_free();
		}
		return;
	}
	auto *open = Object::cast_to<AudioStreamPlayer3D>(source->get_node_or_null(NodePath("Open")));
	auto *sheltered = Object::cast_to<AudioStreamPlayer3D>(source->get_node_or_null(NodePath("Sheltered")));
	if (!open || !sheltered) {
		source->queue_free();
		return;
	}
	Ref<AudioStream> chosen = p_sound.is_valid() ? p_sound : p_sheltered_sound;
	if (chosen.is_null()) {
		chosen = thunder_open.is_valid() ? thunder_open : open->get_stream();
	}
	const WeatherLoopRecording open_playback = prepare_thunder_playback(chosen, thunder_open_history, *random.ptr());
	if (open_playback.stream.is_null()) {
		source->queue_free();
		return;
	}
	add_child(source);
	source->set_global_position(source_position);
	open->set_stream(open_playback.stream);
	sheltered->set_stream(open_playback.stream);
	open->set_bus(get_thunder_bus());
	sheltered->set_bus(buses.route(AudioLayer::thunder, true));
	const double level = Math::clamp(p_intensity, 0.0, 1.0);
	const double pitch = random->randf_range(0.89, 1.10);
	open->set_pitch_scale(pitch * open_playback.pitch);
	sheltered->set_pitch_scale(pitch * open_playback.pitch);
	open->set_volume_linear(Math::max(open->get_volume_linear() * open_playback.gain * level * (1.0 - shelter), audio_silent_gain));
	sheltered->set_volume_linear(Math::max(sheltered->get_volume_linear() * open_playback.gain * level * shelter, audio_silent_gain));
	const Callable finished = callable_mp(this, &SkyWeatherAudioNative::release_finished_thunder).bind(int64_t(source->get_instance_id()));
	for (AudioStreamPlayer3D *player : { open, sheltered }) {
		player->set_max_distance(thunder_range);
		player->connect("finished", finished, CONNECT_ONE_SHOT);
		player->play();
	}
}

void SkyWeatherAudioNative::release_finished_thunder(int64_t source_id) {
	Node3D *source = resolve<Node3D>(ObjectID(source_id));
	if (!source) {
		return;
	}
	for (const char *voice : { "Open", "Sheltered" }) {
		const auto *player = Object::cast_to<AudioStreamPlayer3D>(source->get_node_or_null(NodePath(voice)));
		if (player && player->is_playing()) {
			return;
		}
	}
	source->queue_free();
}

} // namespace dynamic_sky

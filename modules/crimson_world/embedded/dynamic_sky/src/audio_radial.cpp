#include "audio.hpp"

#include <cmath>

#include <godot_cpp/classes/audio_stream_synchronized.hpp>
#include <godot_cpp/classes/audio_stream_wav.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

namespace dynamic_sky {
using namespace godot;

namespace {
const Vector3 up(0, 1, 0);

bool matches_recording_channels(const Ref<AudioStreamWAV> &left, const Ref<AudioStreamWAV> &right) {
	if (left.is_null() || right.is_null() || left->is_stereo() || right->is_stereo() || left->get_mix_rate() != right->get_mix_rate()) {
		return false;
	}
	const int64_t samples = std::lround(left->get_length() * left->get_mix_rate());
	return samples > 0 && samples == std::lround(right->get_length() * right->get_mix_rate()) &&
			left->get_loop_mode() == AudioStreamWAV::LOOP_FORWARD && right->get_loop_mode() == AudioStreamWAV::LOOP_FORWARD &&
			left->get_loop_begin() == right->get_loop_begin() && left->get_loop_end() == right->get_loop_end() &&
			left->get_loop_begin() >= 0 && left->get_loop_end() > left->get_loop_begin() && left->get_loop_end() <= samples;
}

void stop_voices(AudioStreamPlayer3D *left, AudioStreamPlayer3D *right) {
	for (AudioStreamPlayer3D *voice : { left, right }) {
		if (voice->is_playing()) {
			voice->stop();
		}
	}
}
} // namespace

void SkyRadialThunderNative::_ready() {
	if (Engine::get_singleton()->is_editor_hint()) {
		set_process(false);
		return;
	}
	random.instantiate();
	const char *names[] = { "Left", "Right" };
	for (size_t index = 0; index < voice_ids.size(); ++index) {
		if (Node *voice = get_node_or_null(NodePath(names[index]))) {
			voice_ids[index] = ObjectID(voice->get_instance_id());
		}
	}
}

Node3D *SkyRadialThunderNative::resolve_sky() {
	const Ref<World3D> world = get_world_3d();
	auto *cached = Object::cast_to<Node3D>(ObjectDB::get_instance(sky_id));
	if (cached && cached->is_inside_tree() && cached->get_world_3d() == world) {
		return cached;
	}
	sky_id = ObjectID();
	const TypedArray<Node> candidates = get_tree()->get_nodes_in_group(StringName("dynamic_sky_worlds"));
	for (int64_t index = 0; index < candidates.size(); ++index) {
		Object *node = candidates[index];
		auto *candidate = Object::cast_to<Node3D>(node);
		if (candidate && candidate->is_inside_tree() && candidate->get_world_3d() == world) {
			sky_id = ObjectID(candidate->get_instance_id());
			return candidate;
		}
	}
	return nullptr;
}

void SkyRadialThunderNative::_process(double) {
	auto *storm = Object::cast_to<Node3D>(get_parent());
	auto *left = Object::cast_to<AudioStreamPlayer3D>(ObjectDB::get_instance(voice_ids[0]));
	auto *right = Object::cast_to<AudioStreamPlayer3D>(ObjectDB::get_instance(voice_ids[1]));
	if (!storm || !storm->has_method("get_thunder_strength") || !left || !right) {
		return;
	}
	const Ref<AudioStream> stream = storm->get("thunder_stream");
	if (authored_stream != stream) {
		set_stream(stream, left, right);
	}
	const double strength = storm->call("get_thunder_strength");
	if (!bool(storm->get("enabled")) || !bool(storm->get("thunder_enabled")) || left->get_stream().is_null() || strength <= 0.0) {
		stop_voices(left, right);
		return;
	}

	Node3D *sky = resolve_sky();
	if (!sky) {
		stop_voices(left, right);
		return;
	}
	Object *requested = sky->get("audio_listener");
	Node3D *listener = audio_listener(sky, Object::cast_to<Node3D>(requested));
	if (!listener || !listener->get_viewport()->is_audio_listener_3d()) {
		stop_voices(left, right);
		return;
	}
	StringName bus("Master");
	Node *weather_audio = sky->get_node_or_null(NodePath("WeatherAudio"));
	if (weather_audio && weather_audio->has_method("get_thunder_bus")) {
		if (!bool(weather_audio->get("enabled"))) {
			stop_voices(left, right);
			return;
		}
		bus = weather_audio->call("get_thunder_bus");
	}
	Vector3 center = storm->get_global_position();
	const double cloud_base = sky->call("_get_cloud_layer_value", StringName("cloud_base_km"), 0.60);
	center.y = sky->get_global_position().y + 1000.0 * cloud_base;
	const Vector3 eye = listener->get_global_position();
	const Vector3 offset = center - eye;
	const double falloff = Math::clamp(1.0 - offset.length() / Math::max(double(storm->get("thunder_range")), 1.0), 0.0, 1.0);
	const double gain = double(storm->get("thunder_gain")) * double(storm->call("get_effective_alpha")) * strength * falloff * falloff;
	const double angle = Math::deg_to_rad(40.0);
	left->set_global_position(eye + offset.rotated(up, -angle));
	right->set_global_position(eye + offset.rotated(up, angle));
	left->set_volume_linear(gain * voice_gains.x);
	right->set_volume_linear(gain * voice_gains.y);
	for (auto *voice : { left, right }) {
		if (voice->get_bus() != bus) {
			voice->set_bus(bus);
		}
	}
	start_voices(left, right);
}

void SkyRadialThunderNative::set_stream(const Ref<AudioStream> &stream, AudioStreamPlayer3D *left, AudioStreamPlayer3D *right) {
	stop_voices(left, right);
	authored_stream = stream;
	paired_recording = false;
	voice_gains = Vector2(0.7071067812, 0.7071067812);
	const Ref<AudioStreamSynchronized> synchronized = stream;
	if (synchronized.is_valid()) {
		left->set_stream({});
		right->set_stream({});
		if (synchronized->get_stream_count() == 2) {
			const Ref<AudioStreamWAV> source_left = synchronized->get_sync_stream(0);
			const Ref<AudioStreamWAV> source_right = synchronized->get_sync_stream(1);
			const Ref<AudioStreamWAV> wave_left = audio_stream_with_loop(source_left, true);
			const Ref<AudioStreamWAV> wave_right = audio_stream_with_loop(source_right, true);
			if (matches_recording_channels(wave_left, wave_right)) {
				left->set_stream(wave_left);
				right->set_stream(wave_right);
				paired_recording = true;
				voice_gains = Vector2(Math::db_to_linear(synchronized->get_sync_stream_volume(0)), Math::db_to_linear(synchronized->get_sync_stream_volume(1)));
				return;
			}
		}
		UtilityFunctions::push_warning("Radial Storm thunder requires two mono WAVs with matching duration and forward loops.");
		return;
	}
	const Ref<AudioStreamWAV> wave = stream;
	if (stream.is_valid() && wave.is_null()) {
		UtilityFunctions::push_warning("Radial Storm thunder requires a WAV or a synchronized pair of mono WAVs.");
	}
	const Ref<AudioStream> loop = audio_stream_with_loop(wave, true);
	left->set_stream(loop);
	right->set_stream(loop);
}

void SkyRadialThunderNative::start_voices(AudioStreamPlayer3D *left, AudioStreamPlayer3D *right) {
	if (!paired_recording) {
		for (AudioStreamPlayer3D *voice : { left, right }) {
			if (!voice->is_playing()) {
				voice->play(random_phase(voice->get_stream()));
			}
		}
		return;
	}
	if (left->is_playing() && right->is_playing()) {
		return;
	}
	const double phase = left->is_playing() ? left->get_playback_position() :
			(right->is_playing() ? right->get_playback_position() : random_phase(left->get_stream()));
	for (AudioStreamPlayer3D *voice : { left, right }) {
		if (!voice->is_playing()) {
			voice->play(phase);
		}
	}
}

double SkyRadialThunderNative::random_phase(const Ref<AudioStream> &stream) {
	const double length = stream.is_valid() ? stream->get_length() : 0.0;
	return length > 0.0 ? Math::fposmod(double(random->randf_range(0.0, 90.0)), length) : 0.0;
}

} // namespace dynamic_sky

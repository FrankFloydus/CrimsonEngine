#include "audio_emitters.h"

#include "audio_manager.h"
#include "core/config/engine.h"
#include "core/object/class_db.h"
#include "scene/3d/camera_3d.h"
#include "scene/main/scene_tree.h"
#include "scene/main/window.h"
#include "scene/resources/3d/world_3d.h"

#include <limits>

namespace {

constexpr float RANGE_FADE_SECONDS = 0.18f;
constexpr double MINIMUM_SIZE = 0.01;

WorldAudioManager *find_game_audio(const Node *p_node) {
	SceneTree *tree = p_node->get_tree();
	return tree ? Object::cast_to<WorldAudioManager>(tree->get_root()->get_node_or_null(NodePath("GameAudio"))) : nullptr;
}

Camera3D *find_game_camera(const Node3D *p_node) {
	SceneTree *tree = p_node->get_tree();
	if (!tree) {
		return nullptr;
	}
	Node *scene = tree->get_current_scene();
	Viewport *viewport = scene ? scene->get_viewport() : tree->get_root();
	if (!viewport || viewport != p_node->get_viewport()) {
		return nullptr;
	}
	Camera3D *camera = viewport->get_camera_3d();
	return camera && camera->get_world_3d() == p_node->get_world_3d() ? camera : nullptr;
}

} // namespace

void WorldSoundMarker::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_descriptor", "descriptor"), &WorldSoundMarker::set_descriptor);
	ClassDB::bind_method(D_METHOD("get_descriptor"), &WorldSoundMarker::get_descriptor);
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &WorldSoundMarker::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &WorldSoundMarker::is_enabled);
	ClassDB::bind_method(D_METHOD("set_playback_mode", "mode"), &WorldSoundMarker::set_playback_mode);
	ClassDB::bind_method(D_METHOD("get_playback_mode"), &WorldSoundMarker::get_playback_mode);
	ClassDB::bind_method(D_METHOD("set_minimum_interval", "seconds"), &WorldSoundMarker::set_minimum_interval);
	ClassDB::bind_method(D_METHOD("get_minimum_interval"), &WorldSoundMarker::get_minimum_interval);
	ClassDB::bind_method(D_METHOD("set_maximum_interval", "seconds"), &WorldSoundMarker::set_maximum_interval);
	ClassDB::bind_method(D_METHOD("get_maximum_interval"), &WorldSoundMarker::get_maximum_interval);
	ClassDB::bind_method(D_METHOD("set_start_offset", "seconds"), &WorldSoundMarker::set_start_offset);
	ClassDB::bind_method(D_METHOD("get_start_offset"), &WorldSoundMarker::get_start_offset);
	ClassDB::bind_method(D_METHOD("set_gain_db", "gain_db"), &WorldSoundMarker::set_gain_db);
	ClassDB::bind_method(D_METHOD("get_gain_db"), &WorldSoundMarker::get_gain_db);
	ClassDB::bind_method(D_METHOD("set_random_seed", "seed"), &WorldSoundMarker::set_random_seed);
	ClassDB::bind_method(D_METHOD("get_random_seed"), &WorldSoundMarker::get_random_seed);

	ClassDB::bind_method(D_METHOD("play"), &WorldSoundMarker::play);
	ClassDB::bind_method(D_METHOD("stop", "fade_seconds"), &WorldSoundMarker::stop, DEFVAL(0.0f));
	ClassDB::bind_method(D_METHOD("is_playing"), &WorldSoundMarker::is_playing);

	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "descriptor", PROPERTY_HINT_RESOURCE_TYPE, "WorldSoundDescriptor"), "set_descriptor", "get_descriptor");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "playback_mode", PROPERTY_HINT_ENUM, "Manual,On Load,Repeat"), "set_playback_mode", "get_playback_mode");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "start_offset", PROPERTY_HINT_RANGE, "0,60,0.01,or_greater,suffix:s"), "set_start_offset", "get_start_offset");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "gain_db", PROPERTY_HINT_RANGE, "-80,24,0.1,suffix:dB"), "set_gain_db", "get_gain_db");
	ADD_GROUP("Repeat Timing", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "minimum_interval", PROPERTY_HINT_RANGE, "0,120,0.1,or_greater,suffix:s"), "set_minimum_interval", "get_minimum_interval");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "maximum_interval", PROPERTY_HINT_RANGE, "0,120,0.1,or_greater,suffix:s"), "set_maximum_interval", "get_maximum_interval");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "random_seed", PROPERTY_HINT_RANGE, "0,9999999,1,or_greater"), "set_random_seed", "get_random_seed");

	BIND_ENUM_CONSTANT(PLAY_MANUALLY);
	BIND_ENUM_CONSTANT(PLAY_ON_LOAD);
	BIND_ENUM_CONSTANT(PLAY_AT_INTERVALS);
}

void WorldSoundMarker::_validate_property(PropertyInfo &p_property) const {
	if (playback_mode != PLAY_AT_INTERVALS &&
			(p_property.name == "minimum_interval" || p_property.name == "maximum_interval" || p_property.name == "random_seed")) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

void WorldSoundMarker::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_POST_ENTER_TREE: {
			if (!Engine::get_singleton()->is_editor_hint()) {
				if (WorldAudioManager *manager = find_game_audio(this)) {
					manager_id = manager->get_instance_id();
					manager->register_marker(this);
					_reset_schedule();
				}
			}
		} break;
		case NOTIFICATION_TRANSFORM_CHANGED: {
			if (voice != 0 || retiring_voice != 0) {
				if (WorldAudioManager *manager = _manager()) {
					const Vector3 position = get_global_position();
					if (position.is_finite()) {
						manager->set_sound_position(voice, position);
						manager->set_sound_position(retiring_voice, position);
					}
				}
			}
		} break;
		case NOTIFICATION_EXIT_TREE: {
			_stop_voice(0.0f);
			if (WorldAudioManager *manager = _manager()) {
				manager->unregister_marker(this);
			}
			manager_id = ObjectID();
			scheduled = false;
		} break;
	}
}

WorldAudioManager *WorldSoundMarker::_manager() const {
	return ObjectDB::get_instance<WorldAudioManager>(manager_id);
}

double WorldSoundMarker::_next_wait() {
	if (random.is_null()) {
		random.instantiate();
		if (random_seed == 0) {
			random->randomize();
		} else {
			random->set_seed(random_seed);
		}
	}
	return random->randf_range(minimum_interval, MAX(minimum_interval, maximum_interval));
}

bool WorldSoundMarker::_listener_in_range() const {
	const Camera3D *camera = find_game_camera(this);
	if (!camera) {
		return false;
	}
	const double range = descriptor->get_max_distance();
	return range <= 0.0 || get_global_position().distance_squared_to(camera->get_global_position()) <= range * range;
}

void WorldSoundMarker::_reset_schedule() {
	random.unref();
	scheduled = enabled && descriptor.is_valid() && playback_mode != PLAY_MANUALLY;
	wait_remaining = scheduled && playback_mode == PLAY_AT_INTERVALS && !descriptor->get_loop() ? _next_wait() : 0.0;
}

uint64_t WorldSoundMarker::_start_voice(bool p_manual) {
	WorldAudioManager *manager = _manager();
	if (!manager || !enabled || descriptor.is_null() || descriptor->get_stream().is_null()) {
		return 0;
	}
	const Vector3 position = get_global_position();
	if (!position.is_finite()) {
		return 0;
	}
	voice = manager->play_sound_at(descriptor, position, StringName(), gain_db, start_offset);
	manual_voice = voice != 0 && p_manual;
	if (voice != 0) {
		set_notify_transform(true);
	}
	return voice;
}

void WorldSoundMarker::_stop_voice(float p_fade_seconds) {
	if (WorldAudioManager *manager = _manager()) {
		if (retiring_voice != 0 && (p_fade_seconds <= 0.0f || voice != 0)) {
			manager->stop_sound(retiring_voice);
			retiring_voice = 0;
		}
		if (voice != 0) {
			manager->stop_sound(voice, p_fade_seconds);
			retiring_voice = p_fade_seconds > 0.0f ? voice : 0;
		}
	} else {
		retiring_voice = 0;
	}
	voice = 0;
	manual_voice = false;
	set_notify_transform(retiring_voice != 0);
}

uint64_t WorldSoundMarker::play() {
	if (is_playing()) {
		manual_voice = true;
		return voice;
	}
	if (_start_voice(true) != 0) {
		scheduled = playback_mode == PLAY_AT_INTERVALS;
	}
	return voice;
}

void WorldSoundMarker::stop(float p_fade_seconds) {
	scheduled = false;
	_stop_voice(Math::is_finite(p_fade_seconds) ? MAX(p_fade_seconds, 0.0f) : 0.0f);
}

bool WorldSoundMarker::is_playing() const {
	const WorldAudioManager *manager = _manager();
	return voice != 0 && manager && manager->is_sound_active(voice);
}

void WorldSoundMarker::update_playback(double p_elapsed) {
	WorldAudioManager *manager = _manager();
	if (!manager) {
		return;
	}
	if (retiring_voice != 0 && !manager->is_sound_active(retiring_voice)) {
		retiring_voice = 0;
		set_notify_transform(voice != 0);
	}
	if (!enabled || descriptor.is_null()) {
		return;
	}
	const bool looping = descriptor->get_loop();
	if (voice != 0) {
		if (manager->is_sound_active(voice)) {
			if (looping && !manual_voice && !_listener_in_range()) {
				_stop_voice(RANGE_FADE_SECONDS);
			}
			return;
		}
		voice = 0;
		manual_voice = false;
		set_notify_transform(retiring_voice != 0);
		if (scheduled && !looping && playback_mode == PLAY_AT_INTERVALS) {
			wait_remaining = _next_wait();
			return;
		}
	}
	if (!scheduled || !_listener_in_range()) {
		return;
	}
	wait_remaining -= p_elapsed;
	if (wait_remaining <= 0.0 && _start_voice(false) != 0 && playback_mode == PLAY_ON_LOAD && !looping) {
		scheduled = false;
	}
}

void WorldSoundMarker::set_descriptor(const Ref<WorldSoundDescriptor> &p_descriptor) {
	if (descriptor == p_descriptor) {
		return;
	}
	_stop_voice(RANGE_FADE_SECONDS);
	descriptor = p_descriptor;
	_reset_schedule();
	update_configuration_warnings();
}

void WorldSoundMarker::set_enabled(bool p_enabled) {
	if (enabled == p_enabled) {
		return;
	}
	enabled = p_enabled;
	if (!enabled) {
		_stop_voice(RANGE_FADE_SECONDS);
	}
	_reset_schedule();
}

void WorldSoundMarker::set_playback_mode(PlaybackMode p_mode) {
	ERR_FAIL_INDEX(int(p_mode), PLAY_AT_INTERVALS + 1);
	if (playback_mode != p_mode) {
		playback_mode = p_mode;
		_reset_schedule();
		notify_property_list_changed();
	}
}

void WorldSoundMarker::set_minimum_interval(double p_seconds) {
	ERR_FAIL_COND(!Math::is_finite(p_seconds));
	minimum_interval = MAX(0.0, p_seconds);
	update_configuration_warnings();
}

void WorldSoundMarker::set_maximum_interval(double p_seconds) {
	ERR_FAIL_COND(!Math::is_finite(p_seconds));
	maximum_interval = MAX(0.0, p_seconds);
	update_configuration_warnings();
}

void WorldSoundMarker::set_start_offset(double p_seconds) {
	ERR_FAIL_COND(!Math::is_finite(p_seconds));
	start_offset = CLAMP(p_seconds, 0.0, double(std::numeric_limits<float>::max()));
}

void WorldSoundMarker::set_gain_db(float p_gain_db) {
	ERR_FAIL_COND(!Math::is_finite(p_gain_db));
	gain_db = CLAMP(p_gain_db, -80.0f, 24.0f);
	if (WorldAudioManager *manager = _manager(); manager && voice != 0) {
		manager->set_sound_gain(voice, gain_db);
	}
}

void WorldSoundMarker::set_random_seed(uint64_t p_seed) {
	if (random_seed != p_seed) {
		random_seed = p_seed;
		_reset_schedule();
	}
}

PackedStringArray WorldSoundMarker::get_configuration_warnings() const {
	PackedStringArray warnings = Node3D::get_configuration_warnings();
	if (descriptor.is_null() || descriptor->get_stream().is_null()) {
		warnings.push_back(RTR("Assign a Sound Descriptor with a recording to this marker."));
	}
	if (playback_mode == PLAY_AT_INTERVALS && maximum_interval < minimum_interval) {
		warnings.push_back(RTR("Set Maximum Interval at least as high as Minimum Interval."));
	}
	return warnings;
}

void WorldAcousticZone::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_space", "space"), &WorldAcousticZone::set_space);
	ClassDB::bind_method(D_METHOD("get_space"), &WorldAcousticZone::get_space);
	ClassDB::bind_method(D_METHOD("set_music_type", "music_type"), &WorldAcousticZone::set_music_type);
	ClassDB::bind_method(D_METHOD("get_music_type"), &WorldAcousticZone::get_music_type);
	ClassDB::bind_method(D_METHOD("set_shape", "shape"), &WorldAcousticZone::set_shape);
	ClassDB::bind_method(D_METHOD("get_shape"), &WorldAcousticZone::get_shape);
	ClassDB::bind_method(D_METHOD("set_size", "size"), &WorldAcousticZone::set_size);
	ClassDB::bind_method(D_METHOD("get_size"), &WorldAcousticZone::get_size);
	ClassDB::bind_method(D_METHOD("set_radius", "radius"), &WorldAcousticZone::set_radius);
	ClassDB::bind_method(D_METHOD("get_radius"), &WorldAcousticZone::get_radius);
	ClassDB::bind_method(D_METHOD("set_priority", "priority"), &WorldAcousticZone::set_priority);
	ClassDB::bind_method(D_METHOD("get_priority"), &WorldAcousticZone::get_priority);
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &WorldAcousticZone::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &WorldAcousticZone::is_enabled);
	ClassDB::bind_method(D_METHOD("contains_position", "world_position"), &WorldAcousticZone::contains_position);

	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "space", PROPERTY_HINT_RESOURCE_TYPE, "WorldAcousticSpaceProfile"), "set_space", "get_space");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "music_type", PROPERTY_HINT_RESOURCE_TYPE, "WorldMusicType"), "set_music_type", "get_music_type");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "priority", PROPERTY_HINT_RANGE, "-100,100,1,or_less,or_greater"), "set_priority", "get_priority");
	ADD_GROUP("Volume", "");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "shape", PROPERTY_HINT_ENUM, "Box,Sphere"), "set_shape", "get_shape");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "size", PROPERTY_HINT_RANGE, "0.01,1024,0.01,or_greater,suffix:m"), "set_size", "get_size");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "radius", PROPERTY_HINT_RANGE, "0.01,512,0.01,or_greater,suffix:m"), "set_radius", "get_radius");

	BIND_ENUM_CONSTANT(BOX);
	BIND_ENUM_CONSTANT(SPHERE);
}

void WorldAcousticZone::_validate_property(PropertyInfo &p_property) const {
	if ((p_property.name == "size" && shape != BOX) || (p_property.name == "radius" && shape != SPHERE)) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

void WorldAcousticZone::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_POST_ENTER_TREE: {
			if (!Engine::get_singleton()->is_editor_hint()) {
				if (WorldAudioManager *manager = find_game_audio(this)) {
					manager_id = manager->get_instance_id();
					manager->register_zone(this);
				}
			}
		} break;
		case NOTIFICATION_EXIT_TREE: {
			_update_context(false);
			if (WorldAudioManager *manager = ObjectDB::get_instance<WorldAudioManager>(manager_id)) {
				manager->unregister_zone(this);
			}
			manager_id = ObjectID();
		} break;
	}
}

bool WorldAcousticZone::contains_position(const Vector3 &p_world_position) const {
	if (!enabled || !is_inside_tree() || !p_world_position.is_finite()) {
		return false;
	}
	const Transform3D transform = get_global_transform();
	if (!transform.is_finite() || transform.basis.determinant() == 0.0) {
		return false;
	}
	const Vector3 local = transform.affine_inverse().xform(p_world_position);
	if (shape == SPHERE) {
		return local.length_squared() <= radius * radius;
	}
	const Vector3 point = local.abs();
	const Vector3 half_size = size * 0.5;
	return point.x <= half_size.x && point.y <= half_size.y && point.z <= half_size.z;
}

void WorldAcousticZone::update_listener() {
	const Camera3D *camera = enabled && (space.is_valid() || music_type.is_valid()) ? find_game_camera(this) : nullptr;
	_update_context(camera && contains_position(camera->get_global_position()));
}

void WorldAcousticZone::_update_context(bool p_inside) {
	WorldAudioManager *manager = ObjectDB::get_instance<WorldAudioManager>(manager_id);
	const Ref<WorldAcousticSpaceProfile> next_space = p_inside ? space : Ref<WorldAcousticSpaceProfile>();
	const Ref<WorldMusicType> next_music = p_inside ? music_type : Ref<WorldMusicType>();
	if (manager && (next_space != applied_space || (next_space.is_valid() && priority != applied_priority))) {
		if (next_space.is_valid()) {
			manager->set_acoustic_space(this, next_space, priority);
		} else {
			manager->clear_acoustic_space(this);
		}
	}
	if (next_music != applied_music_type) {
		if (manager && music_token != 0) {
			manager->pop_music(music_token);
		}
		music_token = manager && next_music.is_valid() ? manager->push_music(next_music) : 0;
	}
	applied_space = next_space;
	applied_priority = priority;
	applied_music_type = next_music;
}

void WorldAcousticZone::set_space(const Ref<WorldAcousticSpaceProfile> &p_space) {
	space = p_space;
	update_configuration_warnings();
}

void WorldAcousticZone::set_music_type(const Ref<WorldMusicType> &p_music_type) {
	music_type = p_music_type;
	update_configuration_warnings();
}

void WorldAcousticZone::set_shape(Shape p_shape) {
	ERR_FAIL_INDEX(int(p_shape), SPHERE + 1);
	if (shape != p_shape) {
		shape = p_shape;
		notify_property_list_changed();
	}
}

void WorldAcousticZone::set_size(const Vector3 &p_size) {
	ERR_FAIL_COND(!p_size.is_finite());
	const Vector3 minimum(MINIMUM_SIZE, MINIMUM_SIZE, MINIMUM_SIZE);
	size = p_size.abs().max(minimum);
}

void WorldAcousticZone::set_radius(double p_radius) {
	ERR_FAIL_COND(!Math::is_finite(p_radius));
	radius = MAX(p_radius, MINIMUM_SIZE);
}

void WorldAcousticZone::set_priority(int p_priority) {
	priority = p_priority;
}

void WorldAcousticZone::set_enabled(bool p_enabled) {
	enabled = p_enabled;
	if (!enabled) {
		_update_context(false);
	}
}

PackedStringArray WorldAcousticZone::get_configuration_warnings() const {
	PackedStringArray warnings = Node3D::get_configuration_warnings();
	if (space.is_null() && music_type.is_null()) {
		warnings.push_back(RTR("Assign an Acoustic Space or a Music Type to this zone."));
	}
	return warnings;
}

#include "live_weather.hpp"
#include "audio_settings.hpp"
#include "modifier.hpp"
#include "sky_rig.hpp"
#include "weather_profile.hpp"
#include "weather_state.hpp"

#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/engine_debugger.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/gd_script.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scene_tree_timer.hpp>
#include <godot_cpp/classes/script.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/typed_dictionary.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace dynamic_sky {

namespace {

constexpr const char *MODIFIER_FIELDS[] = {
	"enabled", "weight_mode", "weight", "fade_in_seconds", "fade_out_seconds",
	"clock_fade_in", "clock_fade_out", "max_alpha", "easing", "blend_exponent",
};
constexpr const char *ADJUSTMENT_FIELDS[] = { "target", "value_type", "property_name", "float_value", "color_value" };
constexpr const char *PROFILE_METADATA[] = { "source_material_state", "source_thunder_lightning" };
constexpr const char *AUDIO_FIELDS[] = {
	"rain", "rain_sheltered", "snow", "snow_sheltered", "wind", "wind_sheltered",
	"dust", "dust_sheltered", "close_rain", "close_rain_sheltered", "whistle", "whistle_sheltered", "thunder", "thunder_sheltered",
};

Variant json_value(const Variant &p_input) {
	switch (p_input.get_type()) {
		case Variant::DICTIONARY: {
			const Dictionary source = p_input;
			Dictionary result;
			for (const Variant &key : source.keys()) {
				result[String(key)] = json_value(source[key]);
			}
			return result;
		}
		case Variant::ARRAY: {
			const Array source = p_input;
			Array result;
			for (const Variant &value : source) {
				result.append(json_value(value));
			}
			return result;
		}
		case Variant::VECTOR2: {
			const Vector2 vector = p_input;
			return Array::make(vector.x, vector.y);
		}
		case Variant::VECTOR3: {
			const Vector3 vector = p_input;
			return Array::make(vector.x, vector.y, vector.z);
		}
		case Variant::COLOR: {
			const Color color = p_input;
			return Array::make(color.r, color.g, color.b, color.a);
		}
		case Variant::STRING_NAME:
			return String(p_input);
		default:
			return p_input;
	}
}

Variant pack_audio_file(const Ref<Resource> &p_stream) {
	if (p_stream.is_null()) {
		return String();
	}
	const String path = p_stream->get_path();
	return path.begins_with("res://") && !path.contains("::") ? Variant(path) : Variant();
}

std::vector<ObjectID> rigs;
bool capture_registered = false;

#ifdef TOOLS_ENABLED
constexpr auto KIT_WEATHER_DIRECTORY = "res://.godot/creation_kit/live_weather";
constexpr auto KIT_PRESET_DIRECTORY = "res://addons/dynamic_sky/presets/";
constexpr double KIT_WEATHER_POLL_INTERVAL = 0.35;
constexpr uint64_t KIT_WEATHER_NOTICE_MAX_BYTES = 64 * 1024;
constexpr double KIT_PREVIEW_MAX_LEASE_SECONDS = 15.0;

struct KitRevision {
	String file;
	String revision;
};

struct KitPreview {
	String file;
	String revision;
	String session;
	String initial_disk_revision;
	double expires_at;
	Ref<DynamicSkyWeather> source;
	Ref<Resource> draft;
};

std::vector<ObjectID> kit_rigs;
std::vector<KitRevision> kit_revisions;
std::vector<KitPreview> kit_previews;
bool kit_tick_scheduled = false;

SkyRigNative *kit_rig(ObjectID p_id) {
	auto *rig = Object::cast_to<SkyRigNative>(ObjectDB::get_instance(p_id));
	return rig != nullptr && rig->is_inside_tree() && rig->is_node_ready() ? rig : nullptr;
}

bool project_file_path(const String &p_path) {
	if (p_path.length() > 512 || !p_path.begins_with("res://") || p_path.simplify_path() != p_path || p_path.contains("::")) {
		return false;
	}
	const Ref<DirAccess> project = DirAccess::open("res://");
	if (project.is_null()) {
		return false;
	}
	String relative;
	for (const String &part : p_path.trim_prefix("res://").split("/")) {
		if (part.is_empty() || part.begins_with(".") || part.ends_with(".") || part.ends_with(" ") || part.validate_filename() != part) {
			return false;
		}
		relative = relative.path_join(part);
		if (project->is_link(relative)) {
			return false;
		}
	}
	return true;
}

bool numeric_components(const Variant &p_input, int p_size, double *r_numbers) {
	if (p_input.get_type() != Variant::ARRAY) {
		return false;
	}
	const Array values = p_input;
	if (values.size() != p_size) {
		return false;
	}
	for (int index = 0; index < p_size; ++index) {
		const Variant &value = values[index];
		if ((value.get_type() != Variant::FLOAT && value.get_type() != Variant::INT) || !std::isfinite(double(value)) || std::abs(double(value)) > 1.0e12) {
			return false;
		}
		r_numbers[index] = value;
	}
	return true;
}

bool restore_vector(Dictionary &r_fields, const String &p_name) {
	if (!r_fields.has(p_name)) {
		return true;
	}
	double components[2];
	if (!numeric_components(r_fields[p_name], 2, components)) {
		return false;
	}
	r_fields[p_name] = Vector2(components[0], components[1]);
	return true;
}

bool restore_integer(Dictionary &r_fields, const String &p_name, int p_maximum) {
	if (!r_fields.has(p_name)) {
		return true;
	}
	const Variant value = r_fields[p_name];
	if (value.get_type() != Variant::FLOAT && value.get_type() != Variant::INT) {
		return false;
	}
	const double numeric = value;
	if (!std::isfinite(numeric) || numeric < 0.0 || numeric > p_maximum || std::floor(numeric) != numeric) {
		return false;
	}
	r_fields[p_name] = int64_t(numeric);
	return true;
}

bool restore_modifier(Dictionary &r_weather) {
	const Variant raw = r_weather.get("modifier", Variant());
	if (raw.get_type() == Variant::NIL) {
		return true;
	}
	if (raw.get_type() != Variant::DICTIONARY) {
		return false;
	}
	Dictionary modifier = raw;
	if (!restore_vector(modifier, "clock_fade_in") || !restore_vector(modifier, "clock_fade_out") ||
			!restore_integer(modifier, "weight_mode", DynamicSkyModifier::CLOCK_WINDOW) ||
			!restore_integer(modifier, "easing", DynamicSkyModifier::EASE_IN_OUT)) {
		return false;
	}
	const Variant raw_properties = modifier.get("properties", Array());
	if (raw_properties.get_type() != Variant::ARRAY || Array(raw_properties).size() > 256) {
		return false;
	}
	for (const Variant &value : Array(raw_properties)) {
		if (value.get_type() != Variant::DICTIONARY) {
			return false;
		}
		Dictionary property = value;
		if (!restore_integer(property, "target", DynamicSkyModifierProperty::MOON_LIGHT) ||
				!restore_integer(property, "value_type", DynamicSkyModifierProperty::COLOR)) {
			return false;
		}
		const Variant name = property.get("property_name", String());
		if (name.get_type() != Variant::STRING || String(name).length() > 200) {
			return false;
		}
		property["property_name"] = StringName(String(name));
		double color[4];
		if (!numeric_components(property.get("color_value", Variant()), 4, color)) {
			return false;
		}
		property["color_value"] = Color(color[0], color[1], color[2], color[3]);
	}
	return true;
}

bool restore_audio_file(const Variant &p_value, Ref<AudioStream> &r_stream) {
	if (p_value.get_type() == Variant::NIL) {
		return true;
	}
	if (p_value.get_type() != Variant::STRING) {
		return false;
	}
	const String path = p_value;
	if (path.is_empty()) {
		r_stream.unref();
		return true;
	}
	const String extension = path.get_extension().to_lower();
	if (!(extension == "wav" || extension == "ogg" || extension == "mp3" || extension == "tres" || extension == "res") || !project_file_path(path)) {
		return false;
	}
	r_stream = ResourceLoader::get_singleton()->load(path, "AudioStream");
	return r_stream.is_valid();
}

bool restore_preview_audio(DynamicSkyWeather &r_draft, const DynamicSkyWeather &p_source, const Variant &p_values) {
	if (p_values.get_type() == Variant::NIL) {
		r_draft.set_audio_clips(p_source.get_audio_clips());
		r_draft.set_thunder_sound(p_source.get_thunder_sound());
		return true;
	}
	if (p_values.get_type() != Variant::DICTIONARY) {
		return false;
	}
	const Dictionary values = p_values;
	const Ref<DynamicSkyWeatherAudioClips> original = p_source.get_audio_clips();
	Ref<DynamicSkyWeatherAudioClips> clips;
	clips.instantiate();
	bool any = false;
	bool changed = false;
	TypedArray<Resource> layers = original.is_valid() ? original->get_layers() : TypedArray<Resource>();
	if (values.has("layers")) {
		const Variant raw = values["layers"];
		if (raw.get_type() != Variant::ARRAY || Array(raw).size() > 32) {
			return false;
		}
		TypedArray<Resource> restored;
		const Array paths = raw;
		for (int64_t index = 0; index < paths.size(); ++index) {
			const Variant entry = paths[index];
			Ref<Resource> layer;
			if (entry.get_type() == Variant::NIL && index < layers.size()) {
				layer = layers[index];
			} else if (entry.get_type() == Variant::STRING) {
				const String path = entry;
				if (!path.begins_with("res://data/audio/weather_layers/") || !path.ends_with(".tres") || !project_file_path(path)) {
					return false;
				}
				layer = ResourceLoader::get_singleton()->load(path, "WorldWeatherSoundLayer");
			}
			if (layer.is_null() || !layer->is_class("WorldWeatherSoundLayer")) {
				return false;
			}
			restored.append(layer);
		}
		changed |= layers != restored;
		layers = restored;
	}
	const bool default_override = original.is_valid() && original->get_shelter_override();
	const double default_cutoff = original.is_valid() ? original->get_shelter_cutoff_hz() : clips->get_shelter_cutoff_hz();
	const double default_gain = original.is_valid() ? original->get_shelter_gain_db() : clips->get_shelter_gain_db();
	const Variant shelter_override = values.get("shelter_override", default_override);
	const Variant shelter_cutoff = values.get("shelter_cutoff_hz", default_cutoff);
	const Variant shelter_gain = values.get("shelter_gain_db", default_gain);
	if (shelter_override.get_type() != Variant::BOOL ||
			(shelter_cutoff.get_type() != Variant::INT && shelter_cutoff.get_type() != Variant::FLOAT) ||
			(shelter_gain.get_type() != Variant::INT && shelter_gain.get_type() != Variant::FLOAT) ||
			!std::isfinite(double(shelter_cutoff)) || double(shelter_cutoff) < 80.0 || double(shelter_cutoff) > 20000.0 ||
			!std::isfinite(double(shelter_gain)) || double(shelter_gain) < -36.0 || double(shelter_gain) > 0.0) {
		return false;
	}
	clips->set_layers(layers);
	clips->set_shelter_override(shelter_override);
	clips->set_shelter_cutoff_hz(shelter_cutoff);
	clips->set_shelter_gain_db(shelter_gain);
	changed |= bool(shelter_override) != default_override || double(shelter_cutoff) != default_cutoff || double(shelter_gain) != default_gain;
	any = !layers.is_empty() || bool(shelter_override) || double(shelter_cutoff) != 950.0 || double(shelter_gain) != -8.0;
	for (const char *name : AUDIO_FIELDS) {
		const Ref<AudioStream> previous = original.is_valid() ? Ref<AudioStream>(original->get(name)) : Ref<AudioStream>();
		Ref<AudioStream> stream = previous;
		if (!restore_audio_file(values.get(name, Variant()), stream)) {
			return false;
		}
		changed |= stream != previous;
		if (stream.is_valid()) {
			clips->set(name, stream);
			any = true;
		}
	}
	Ref<AudioStream> thunder = p_source.get_thunder_sound();
	if (!restore_audio_file(values.get("legacy_thunder", Variant()), thunder)) {
		return false;
	}
	if (!changed) {
		r_draft.set_audio_clips(original);
	} else if (any) {
		r_draft.set_audio_clips(clips);
	}
	r_draft.set_thunder_sound(thunder);
	return true;
}

Ref<DynamicSkyWeather> read_preview_profile(const Dictionary &p_payload, const Ref<DynamicSkyWeather> &p_source) {
	Dictionary weather = p_payload.duplicate(true);
	const Variant raw_channels = weather.get("channels", Variant());
	if (raw_channels.get_type() != Variant::DICTIONARY || !restore_modifier(weather)) {
		return {};
	}
	Dictionary channels = raw_channels;
	if (!restore_vector(channels, "wind")) {
		return {};
	}
	const Variant raw_metadata = weather.get("metadata", Dictionary());
	if (raw_metadata.get_type() != Variant::DICTIONARY) {
		return {};
	}
	Dictionary metadata = raw_metadata;
	if (metadata.has("source_material_state")) {
		double components[3];
		if (!numeric_components(metadata["source_material_state"], 3, components)) {
			return {};
		}
		metadata["source_material_state"] = Vector3(components[0], components[1], components[2]);
	}
	Ref<DynamicSkyWeather> preview = SkyLiveWeatherNative::unpack(weather);
	if (preview.is_null() || !restore_preview_audio(*preview.ptr(), *p_source.ptr(), weather.get("audio", Variant()))) {
		return {};
	}
	return preview;
}

void copy_kit_weather(DynamicSkyWeather &r_destination, const DynamicSkyWeather &p_source) {
	const bool was_blocked = r_destination.is_blocking_signals();
	r_destination.set_block_signals(true);
	r_destination.set_name(p_source.get_name());
	r_destination.set_temperature_offset(p_source.get_temperature_offset());
	r_destination.set_snow_coverage_without_module(p_source.get_snow_coverage_without_module());
	r_destination.set_clouds(p_source.get_clouds());
	r_destination.set_fog(p_source.get_fog());
	r_destination.set_rain_module(p_source.get_rain_module());
	r_destination.set_snow_module(p_source.get_snow_module());
	r_destination.set_dust_module(p_source.get_dust_module());
	r_destination.set_wind_module(p_source.get_wind_module());
	r_destination.set_lightning(p_source.get_lightning());
	r_destination.set_audio_clips(p_source.get_audio_clips());
	r_destination.set_thunder_sound(p_source.get_thunder_sound());
	r_destination.set_sky_modifier(p_source.get_sky_modifier());
	for (const StringName &field : r_destination.get_meta_list()) {
		if (!p_source.has_meta(field)) {
			r_destination.remove_meta(field);
		}
	}
	for (const StringName &field : p_source.get_meta_list()) {
		r_destination.set_meta(field, p_source.get_meta(field));
	}
	r_destination.set_block_signals(was_blocked);
	// Avoid reapplying authored startup weather over a manually selected playtest preset.
	r_destination.notify_property_list_changed();
}

void refresh_kit_weather(const Ref<Resource> &p_profile) {
	const std::vector<ObjectID> active_rigs = kit_rigs;
	for (ObjectID id : active_rigs) {
		if (SkyRigNative *rig = kit_rig(id)) {
			rig->refresh_kit_weather_profile(p_profile);
		}
	}
}

void restore_kit_preview(const KitPreview &p_preview) {
	const String path = p_preview.source->get_path();
	if (!p_preview.initial_disk_revision.is_empty() && project_file_path(path) && FileAccess::file_exists(path) &&
			FileAccess::get_sha256(path) != p_preview.initial_disk_revision) {
		const Ref<DynamicSkyWeather> saved = ResourceLoader::get_singleton()->load(path, "DynamicSkyWeather", ResourceLoader::CACHE_MODE_IGNORE_DEEP);
		if (saved.is_valid()) {
			copy_kit_weather(*p_preview.source.ptr(), *saved.ptr());
		}
	}
	refresh_kit_weather(p_preview.source);
}

void apply_kit_weather_file(const String &p_file, double p_now) {
	const Ref<FileAccess> file = FileAccess::open(String(KIT_WEATHER_DIRECTORY).path_join(p_file), FileAccess::READ);
	if (file.is_null() || file->get_length() > KIT_WEATHER_NOTICE_MAX_BYTES) {
		return;
	}
	const Variant message = JSON::parse_string(file->get_as_text());
	if (message.get_type() != Variant::DICTIONARY) {
		return;
	}
	const Dictionary payload = message;
	const String path = payload.get("path", String());
	const String revision = payload.get("revision", String());
	const String action = payload.get("action", String());
	if (revision.is_empty() || revision.length() > 128 || path.length() > 512 ||
			!path.begins_with(KIT_PRESET_DIRECTORY) || path.simplify_path() != path || path.get_extension() != "tres" ||
			p_file != path.sha256_text() + ".json") {
		return;
	}
	auto active = std::find_if(kit_previews.begin(), kit_previews.end(), [&p_file](const KitPreview &p_entry) {
		return p_entry.file == p_file;
	});
	const String session = payload.get("session", String());
	if (action == "preview") {
		const Variant expiry = payload.get("expires_at", Variant());
		const Variant data = payload.get("weather", Variant());
		if (session.is_empty() || session.length() > 96 || (expiry.get_type() != Variant::FLOAT && expiry.get_type() != Variant::INT) ||
				!std::isfinite(double(expiry)) || double(expiry) <= p_now || double(expiry) > p_now + KIT_PREVIEW_MAX_LEASE_SECONDS ||
				data.get_type() != Variant::DICTIONARY) {
			return;
		}
		if (active != kit_previews.end() && active->revision == revision && active->session == session) {
			active->expires_at = expiry;
			return;
		}
		const Ref<DynamicSkyWeather> source = ResourceLoader::get_singleton()->get_cached_ref(path);
		if (source.is_null() || !project_file_path(path) || !FileAccess::file_exists(path)) {
			return;
		}
		const Ref<DynamicSkyWeather> draft = read_preview_profile(data, source);
		if (draft.is_null()) {
			return;
		}
		const String original_revision = active == kit_previews.end() ? FileAccess::get_sha256(path) : active->initial_disk_revision;
		const KitPreview preview{ p_file, revision, session, original_revision, double(expiry), source, draft };
		if (active == kit_previews.end()) {
			kit_previews.push_back(preview);
		} else {
			*active = preview;
		}
		refresh_kit_weather(source);
		return;
	}
	if (action == "cancel") {
		if (active != kit_previews.end() && active->session == session) {
			const KitPreview previous = *active;
			kit_previews.erase(active);
			restore_kit_preview(previous);
		}
		return;
	}
	if (action != "commit") {
		return;
	}
	auto known = std::find_if(kit_revisions.begin(), kit_revisions.end(), [&p_file](const KitRevision &p_entry) {
		return p_entry.file == p_file;
	});
	if (known != kit_revisions.end() && known->revision == revision) {
		return;
	}
	auto *loader = ResourceLoader::get_singleton();
	const Ref<DynamicSkyWeather> cached = loader->get_cached_ref(path);
	if (cached.is_null() || !project_file_path(path)) {
		return;
	}
	const bool exists = FileAccess::file_exists(path);
	if (exists) {
		const Ref<DynamicSkyWeather> updated = loader->load(path, "DynamicSkyWeather", ResourceLoader::CACHE_MODE_IGNORE_DEEP);
		if (updated.is_null()) {
			return;
		}
		copy_kit_weather(*cached.ptr(), *updated.ptr());
	}
	if (known == kit_revisions.end()) {
		kit_revisions.push_back({ p_file, revision });
	} else {
		known->revision = revision;
	}
	const bool had_preview = active != kit_previews.end();
	if (had_preview) {
		kit_previews.erase(active);
	}
	if (exists || had_preview) {
		refresh_kit_weather(cached);
	}
}

void schedule_kit_weather_tick(SceneTree *p_tree);

void kit_weather_tick() {
	kit_tick_scheduled = false;
	SceneTree *tree = nullptr;
	for (ObjectID id : kit_rigs) {
		if (SkyRigNative *rig = kit_rig(id)) {
			tree = rig->get_tree();
			break;
		}
	}
	if (tree == nullptr) {
		return;
	}
	const double now = Time::get_singleton()->get_unix_time_from_system();
	if (DirAccess::dir_exists_absolute(KIT_WEATHER_DIRECTORY)) {
		for (const String &file : DirAccess::get_files_at(KIT_WEATHER_DIRECTORY)) {
			if (file.length() == 69 && file.get_extension() == "json") {
				apply_kit_weather_file(file, now);
			}
		}
	}
	for (auto preview = kit_previews.begin(); preview != kit_previews.end();) {
		if (preview->expires_at <= now) {
			const KitPreview previous = *preview;
			preview = kit_previews.erase(preview);
			restore_kit_preview(previous);
		} else {
			++preview;
		}
	}
	schedule_kit_weather_tick(tree);
}

void schedule_kit_weather_tick(SceneTree *p_tree) {
	if (!kit_tick_scheduled) {
		kit_tick_scheduled = true;
		p_tree->create_timer(KIT_WEATHER_POLL_INTERVAL, true, false, true)->connect("timeout", callable_mp_static(&kit_weather_tick));
	}
}
#endif

template <size_t N>
Dictionary pack_fields(const Ref<Resource> &p_resource, const char *const (&p_fields)[N]) {
	Dictionary result;
	for (const char *field : p_fields) {
		const StringName key(field);
		result[key] = p_resource->get(key);
	}
	return result;
}

template <size_t N>
void apply_fields(const Ref<Resource> &p_resource, const Dictionary &p_values, const char *const (&p_fields)[N]) {
	for (const char *field : p_fields) {
		const StringName key(field);
		const Variant value = p_values.get(key, Variant());
		if (value.get_type() == p_resource->get(key).get_type()) {
			p_resource->set(key, value);
		}
	}
}

Ref<Resource> unpack_modifier(const Variant &p_values) {
	if (p_values.get_type() != Variant::DICTIONARY || Dictionary(p_values).is_empty()) {
		return {};
	}
	const Dictionary fields = p_values;
	Ref<DynamicSkyModifier> modifier;
	modifier.instantiate();
	apply_fields(modifier, fields, MODIFIER_FIELDS);
	TypedArray<DynamicSkyModifierProperty> adjustments;
	const Variant properties = fields.get("properties", Variant());
	if (properties.get_type() == Variant::ARRAY) {
		const Array values = properties;
		for (int64_t index = 0; index < values.size(); ++index) {
			if (values[index].get_type() != Variant::DICTIONARY) {
				continue;
			}
			Ref<DynamicSkyModifierProperty> adjustment;
			adjustment.instantiate();
			apply_fields(adjustment, values[index], ADJUSTMENT_FIELDS);
			adjustments.append(adjustment);
		}
	}
	modifier->set_properties(adjustments);
	return modifier;
}

bool matches_scene(Node *p_rig, const String &p_scene_file, const NodePath &p_rig_path) {
	for (Node *ancestor = p_rig; ancestor != nullptr; ancestor = ancestor->get_parent()) {
		if (ancestor->get_scene_file_path() == p_scene_file && ancestor->get_node_or_null(p_rig_path) == p_rig) {
			return true;
		}
	}
	return false;
}

bool capture_message(const String &p_message, const Array &p_data) {
	if (p_message != "weather" && p_message != "hour") {
		return false;
	}
	if (p_data.size() != 3 || p_data[0].get_type() != Variant::STRING || p_data[1].get_type() != Variant::NODE_PATH) {
		return true;
	}
	const std::vector<ObjectID> snapshot = rigs;
	const Variant payload = p_data[2];
	const String scene_file = p_data[0];
	const NodePath rig_path = p_data[1];
	for (ObjectID id : snapshot) {
		Node *rig = Object::cast_to<Node>(ObjectDB::get_instance(id));
		if (rig == nullptr || !rig->is_node_ready() || !matches_scene(rig, scene_file, rig_path)) {
			continue;
		}
		if (p_message == "hour") {
			if (payload.get_type() == Variant::FLOAT && std::isfinite(double(payload)) && !bool(rig->get("use_system_time"))) {
				rig->set("time_of_day", payload);
			}
		} else if (payload.get_type() == Variant::DICTIONARY) {
			const Ref<Resource> profile = SkyLiveWeatherNative::unpack(payload);
			if (profile.is_valid()) {
				rig->call("set_weather", profile);
			}
		}
	}
	return true;
}

} // namespace

bool has_script_class(const Object *p_object, const StringName &p_class) {
	if (p_object == nullptr) {
		return false;
	}
	for (Ref<Script> script = p_object->get_script(); script.is_valid(); script = script->get_base_script()) {
		if (script->get_global_name() == p_class) {
			return true;
		}
	}
	return false;
}

Ref<Resource> instantiate_resource_script(const char *p_path) {
	const Ref<GDScript> script = ResourceLoader::get_singleton()->load(p_path, "GDScript");
	return script.is_valid() ? Ref<Resource>(script->call("new")) : Ref<Resource>();
}

void SkyLiveWeatherNative::_bind_methods() {
	ClassDB::bind_static_method(get_class_static(), D_METHOD("attach", "rig"), &SkyLiveWeatherNative::attach);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("detach", "rig"), &SkyLiveWeatherNative::detach);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("pack", "profile"), &SkyLiveWeatherNative::pack);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("pack_json", "profile"), &SkyLiveWeatherNative::pack_json);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("unpack", "payload"), &SkyLiveWeatherNative::unpack);
}

void SkyLiveWeatherNative::attach(Node *p_rig) {
	EngineDebugger *debugger = EngineDebugger::get_singleton();
	if (p_rig == nullptr || debugger == nullptr || !debugger->is_active()) {
		return;
	}
	const ObjectID id(p_rig->get_instance_id());
	if (std::find(rigs.begin(), rigs.end(), id) != rigs.end()) {
		return;
	}
	rigs.push_back(id);
	if (!capture_registered) {
		debugger->register_message_capture(LIVE_WEATHER_CHANNEL, callable_mp_static(&capture_message));
		capture_registered = true;
		debugger->send_message(String(LIVE_WEATHER_CHANNEL) + ":ready", Array());
	}
}

void SkyLiveWeatherNative::detach(Node *p_rig) {
	if (p_rig == nullptr) {
		return;
	}
	const auto found = std::find(rigs.begin(), rigs.end(), ObjectID(p_rig->get_instance_id()));
	if (found != rigs.end()) {
		rigs.erase(found);
		if (rigs.empty() && capture_registered) {
			EngineDebugger *debugger = EngineDebugger::get_singleton();
			if (debugger != nullptr && debugger->is_active()) {
				debugger->unregister_message_capture(LIVE_WEATHER_CHANNEL);
			}
			capture_registered = false;
		}
	}
}

void SkyLiveWeatherNative::attach_kit_preview(Node *p_rig) {
#ifdef TOOLS_ENABLED
	if (p_rig == nullptr || !p_rig->is_inside_tree() ||
			(!Engine::get_singleton()->is_editor_hint() && !OS::get_singleton()->has_feature("editor"))) {
		return;
	}
	const ObjectID id(p_rig->get_instance_id());
	if (std::find(kit_rigs.begin(), kit_rigs.end(), id) == kit_rigs.end()) {
		kit_rigs.push_back(id);
	}
	schedule_kit_weather_tick(p_rig->get_tree());
#endif
}

void SkyLiveWeatherNative::detach_kit_preview(Node *p_rig) {
#ifdef TOOLS_ENABLED
	if (p_rig != nullptr) {
		const ObjectID id(p_rig->get_instance_id());
		kit_rigs.erase(std::remove(kit_rigs.begin(), kit_rigs.end(), id), kit_rigs.end());
		if (kit_rigs.empty()) {
			kit_previews.clear();
		}
	}
#endif
}

Dictionary SkyLiveWeatherNative::pack(const Ref<Resource> &p_profile) {
	if (p_profile.is_null()) {
		return {};
	}
	Dictionary metadata;
	for (const char *field : PROFILE_METADATA) {
		const StringName key(field);
		if (p_profile->has_meta(key)) {
			metadata[key] = p_profile->get_meta(key);
		}
	}
	const Ref<Resource> modifier = p_profile->get("sky_modifier");
	Dictionary modifier_values;
	if (modifier.is_valid()) {
		modifier_values = pack_fields(modifier, MODIFIER_FIELDS);
		TypedArray<Dictionary> adjustments;
		const Array properties = modifier->get("properties");
		for (int64_t index = 0; index < properties.size(); ++index) {
			const Ref<Resource> adjustment = properties[index];
			if (adjustment.is_valid()) {
				adjustments.append(pack_fields(adjustment, ADJUSTMENT_FIELDS));
			}
		}
		modifier_values[StringName("properties")] = adjustments;
	}
	Dictionary result;
	result[StringName("name")] = p_profile->get_name();
	result[StringName("channels")] = p_profile->call("sample");
	result[StringName("metadata")] = metadata;
	result[StringName("modifier")] = modifier_values;
	return result;
}

Dictionary SkyLiveWeatherNative::pack_json(const Ref<Resource> &p_profile) {
	const Ref<DynamicSkyWeather> profile = p_profile;
	if (profile.is_null()) {
		return {};
	}
	Dictionary result = json_value(pack(profile));
	Dictionary audio;
	const Ref<DynamicSkyWeatherAudioClips> clips = profile->get_audio_clips();
	for (const char *name : AUDIO_FIELDS) {
		const Ref<Resource> stream = clips.is_valid() ? Ref<Resource>(clips->get(name)) : Ref<Resource>();
		audio[name] = pack_audio_file(stream);
	}
	audio["legacy_thunder"] = pack_audio_file(profile->get_thunder_sound());
	Array layers;
	if (clips.is_valid()) {
		const TypedArray<Resource> authored = clips->get_layers();
		for (int64_t index = 0; index < authored.size(); ++index) {
			layers.append(pack_audio_file(Ref<Resource>(authored[index])));
		}
	}
	audio["layers"] = layers;
	audio["shelter_override"] = clips.is_valid() && clips->get_shelter_override();
	audio["shelter_cutoff_hz"] = clips.is_valid() ? clips->get_shelter_cutoff_hz() : 950.0;
	audio["shelter_gain_db"] = clips.is_valid() ? clips->get_shelter_gain_db() : -8.0;
	result["audio"] = audio;
	return result;
}

const Ref<Resource> &SkyLiveWeatherNative::preview_profile(const Ref<Resource> &p_profile) {
#ifdef TOOLS_ENABLED
	// The authored Resource and its identity are shared with the Inspector, climate and scene serializer.
	for (const KitPreview &preview : kit_previews) {
		if (p_profile == preview.source) {
			return preview.draft;
		}
	}
#endif
	return p_profile;
}

Ref<Resource> SkyLiveWeatherNative::unpack(const Dictionary &p_payload) {
	const Variant values = p_payload.get("channels", Variant());
	if (values.get_type() != Variant::DICTIONARY) {
		return {};
	}
	Ref<DynamicSkyWeather> defaults;
	defaults.instantiate();
	TypedDictionary<StringName, Variant> channels = defaults->sample();
	const Dictionary payload_channels = values;
	const Array keys = channels.keys();
	for (int64_t index = 0; index < keys.size(); ++index) {
		const Variant &key = keys[index];
		const Variant value = payload_channels.get(key, Variant());
		if (value.get_type() != channels[key].get_type()) {
			return {};
		}
		const bool finite = value.get_type() == Variant::FLOAT ? std::isfinite(double(value)) : Vector2(value).is_finite();
		if (!finite) {
			return {};
		}
		channels[key] = value;
	}
	const Ref<Resource> modifier = unpack_modifier(p_payload.get("modifier", Variant()));
	const String name = p_payload.get("name", String());
	const Ref<Resource> profile = SkyWeatherStateNative::make_native_profile(channels, name, modifier);
	const Variant raw_metadata = p_payload.get("metadata", Variant());
	if (profile.is_valid() && raw_metadata.get_type() == Variant::DICTIONARY) {
		const Dictionary metadata = raw_metadata;
		for (const char *field : PROFILE_METADATA) {
			const StringName key(field);
			if (metadata.has(key)) {
				profile->set_meta(key, metadata[key]);
			}
		}
	}
	return profile;
}

void register_live_weather_types() {
	ClassDB::register_class<SkyLiveWeatherNative>();
}

void shutdown_live_weather() {
	rigs.clear();
#ifdef TOOLS_ENABLED
	kit_rigs.clear();
	kit_revisions.clear();
	kit_previews.clear();
	kit_tick_scheduled = false;
#endif
	if (capture_registered) {
		EngineDebugger *debugger = EngineDebugger::get_singleton();
		if (debugger != nullptr && debugger->is_active()) {
			debugger->unregister_message_capture(LIVE_WEATHER_CHANNEL);
		}
		capture_registered = false;
	}
}

} // namespace dynamic_sky

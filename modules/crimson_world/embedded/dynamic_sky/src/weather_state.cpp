#include "weather_state.hpp"
#include "live_weather.hpp"
#include "spatial_weather.hpp"
#include "weather_profile.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <algorithm>
#include <cmath>

namespace dynamic_sky {

using namespace godot;

namespace {

constexpr auto ZONE_GROUP = "dynamic_sky_weather_zones";

using Channels = TypedDictionary<StringName, Variant>;

Channels sample_profile(const Ref<Resource> &profile) {
	const Ref<Resource> &sampled = SkyLiveWeatherNative::preview_profile(profile);
	return sampled.is_valid() ? Channels(Dictionary(sampled->call("sample"))) : Channels();
}

Ref<Resource> get_modifier(const Ref<Resource> &profile) {
	const Ref<Resource> &sampled = SkyLiveWeatherNative::preview_profile(profile);
	return sampled.is_valid() ? Ref<Resource>(sampled->get("sky_modifier")) : Ref<Resource>();
}

bool valid_modifier_weights(const Dictionary &weights) {
	double total = 0.0;
	for (const Variant &key : weights.keys()) {
		const double weight = weights[key];
		if (!Object::cast_to<Resource>(static_cast<Object *>(key)) || !std::isfinite(weight) ||
				weight <= 0.0 || weight > 1.0) {
			return false;
		}
		total += weight;
	}
	return total <= 1.000001;
}

bool has_finite_channels(const Dictionary &channels) {
	for (const Variant &value : channels.values()) {
		if (value.get_type() == Variant::FLOAT && !std::isfinite(double(value))) {
			return false;
		}
		if (value.get_type() == Variant::VECTOR2 && !Vector2(value).is_finite()) {
			return false;
		}
	}
	return true;
}

void blend_modifier_weights(Dictionary &weights, const Ref<Resource> &modifier, double incoming_weight) {
	const double retained = 1.0 - incoming_weight;
	for (const Variant &key : weights.keys()) {
		const double weight = double(weights[key]) * retained;
		if (weight <= 0.0) {
			weights.erase(key);
		} else {
			weights[key] = weight;
		}
	}
	if (modifier.is_valid() && incoming_weight > 0.0) {
		weights[modifier] = double(weights.get(modifier, 0.0)) + incoming_weight;
	}
}

void blend_modifier_set(Dictionary &r_weights, const Dictionary &p_incoming, double p_weight) {
	blend_modifier_weights(r_weights, {}, p_weight);
	for (const Variant &key : p_incoming.keys()) {
		r_weights[key] = double(r_weights.get(key, 0.0)) + double(p_incoming[key]) * p_weight;
	}
}

bool is_precipitation_channel(const StringName &name) {
	static const StringName rain("rain");
	static const StringName snow("snow");
	static const StringName lightning("lightning_rate");
	static const StringName sheet("sheet_lightning_rate");
	return name == rain || name == snow || name == lightning || name == sheet;
}

Variant blend_channel(const Variant &from, const Variant &to, double weight) {
	if (from.get_type() == Variant::VECTOR2) {
		return Vector2(from).lerp(Vector2(to), weight);
	}
	return Math::lerp(double(from), double(to), weight);
}

Vector2 surface_precipitation(const Dictionary &channels) {
	static const StringName rain("rain");
	static const StringName snow("snow");
	return Vector2(channels[rain], channels[snow]);
}

Node3D *get_zone(ObjectID id) {
	auto *node = Object::cast_to<Node3D>(ObjectDB::get_instance(id));
	return node && node->is_inside_tree() ? node : nullptr;
}

} // namespace

void SkyWeatherStateNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_current"), &SkyWeatherStateNative::get_current);
	ClassDB::bind_method(D_METHOD("get_view"), &SkyWeatherStateNative::get_view);
	ClassDB::bind_method(D_METHOD("get_view_modifier_weights"), &SkyWeatherStateNative::get_view_modifier_weights);
	ClassDB::bind_static_method("SkyWeatherStateNative", D_METHOD("source_wind_strength", "wind"), &SkyWeatherStateNative::source_wind_strength);
	ClassDB::bind_static_method("SkyWeatherStateNative", D_METHOD("make_native_profile", "channels", "name", "modifier"), &SkyWeatherStateNative::make_native_profile);
	ClassDB::bind_method(D_METHOD("apply", "profile"), &SkyWeatherStateNative::apply);
	ClassDB::bind_method(D_METHOD("blend_to", "profile", "seconds"), &SkyWeatherStateNative::blend_to);
	ClassDB::bind_method(D_METHOD("advance_native", "delta"), &SkyWeatherStateNative::advance_native);
	ClassDB::bind_method(D_METHOD("capture_into", "snapshot"), &SkyWeatherStateNative::capture_into);
	ClassDB::bind_method(D_METHOD("restore_from", "snapshot"), &SkyWeatherStateNative::restore_from);
	ClassDB::bind_method(D_METHOD("collect_zones", "world", "tree"), &SkyWeatherStateNative::collect_zones);
	ClassDB::bind_method(D_METHOD("refresh_view", "world", "tree", "camera", "preserve_radial_cloud_coverage"),
			&SkyWeatherStateNative::refresh_view, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("get_native_radial_storms"), &SkyWeatherStateNative::get_native_radial_storms);
	ClassDB::bind_method(D_METHOD("sample_modifier_weights_native", "position"), &SkyWeatherStateNative::sample_modifier_weights_native);
	ClassDB::bind_method(D_METHOD("sample_at", "position", "preserve_radial_cloud_coverage", "include_surface_precipitation", "exclude_radial_storms"),
			&SkyWeatherStateNative::sample_at, DEFVAL(false), DEFVAL(false), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("sample_starting_at", "position"), &SkyWeatherStateNative::sample_starting_at);
}

Channels SkyWeatherStateNative::get_current() const {
	return current;
}

Channels SkyWeatherStateNative::get_view() const {
	return view;
}

Dictionary SkyWeatherStateNative::get_view_modifier_weights() const {
	return view_modifier_weights;
}

void SkyWeatherStateNative::add_profile_weight(ProfileWeights &r_weights, const Ref<Resource> &p_profile, double p_weight) {
	if (p_profile.is_null() || p_weight <= 0.0) {
		return;
	}
	for (ProfileWeight &entry : r_weights) {
		if (entry.profile == p_profile) {
			entry.weight += p_weight;
			return;
		}
	}
	r_weights.push_back({ p_profile, p_weight });
}

void SkyWeatherStateNative::fade_profile_weights(ProfileWeights &r_weights, double p_amount) {
	const double retain = 1.0 - p_amount;
	if (retain <= 0.0) {
		r_weights.clear();
		return;
	}
	for (ProfileWeight &entry : r_weights) {
		entry.weight *= retain;
	}
}

Dictionary SkyWeatherStateNative::serialize_profile_weights(const ProfileWeights &p_weights) {
	Dictionary result;
	for (const ProfileWeight &entry : p_weights) {
		result[entry.profile] = entry.weight;
	}
	return result;
}

bool SkyWeatherStateNative::deserialize_profile_weights(const Dictionary &p_saved, ProfileWeights &r_weights) {
	double sum = 0.0;
	for (const Variant &key : p_saved.keys()) {
		const Ref<DynamicSkyWeather> profile = key;
		const double weight = p_saved[key];
		if (profile.is_null() || !std::isfinite(weight) || weight <= 0.0 || weight > 1.0) {
			return false;
		}
		sum += weight;
		add_profile_weight(r_weights, profile, weight);
	}
	return sum <= 1.000001;
}

Ref<Resource> SkyWeatherStateNative::dominant_profile(const ProfileWeights &p_weights) {
	const auto strongest = std::max_element(p_weights.begin(), p_weights.end(), [](const ProfileWeight &p_left, const ProfileWeight &p_right) {
		return p_left.weight < p_right.weight;
	});
	return strongest == p_weights.end() ? Ref<Resource>() : strongest->profile;
}

Ref<Resource> SkyWeatherStateNative::get_current_profile() const {
	return dominant_profile(current_profile_weights);
}

Ref<Resource> SkyWeatherStateNative::get_dominant_profile_at(Vector3 p_position) const {
	return zone_ids.empty() ? get_current_profile() : dominant_profile(resolve_profile_weights(p_position));
}

Dictionary SkyWeatherStateNative::get_profile_weights_at(Vector3 p_position) const {
	return serialize_profile_weights(resolve_profile_weights(p_position));
}

bool SkyWeatherStateNative::replace_profile_reference(ProfileWeights &r_weights, const Ref<Resource> &p_profile, const Ref<Resource> &p_replacement) {
	for (ProfileWeight &entry : r_weights) {
		if (entry.profile == p_profile) {
			entry.profile = p_replacement;
			return true;
		}
	}
	return false;
}

Channels SkyWeatherStateNative::sample_profiles(const ProfileWeights &p_weights) {
	Channels result;
	double sum = 0.0;
	for (const ProfileWeight &entry : p_weights) {
		const Channels target = sample_profile(entry.profile);
		if (sum == 0.0) {
			result = target;
		} else {
			const double weight = entry.weight / (sum + entry.weight);
			for (const Variant &key : result.keys()) {
				result[key] = blend_channel(result[key], target[key], weight);
			}
		}
		sum += entry.weight;
	}
	return result;
}

Dictionary SkyWeatherStateNative::sample_profile_modifiers(const ProfileWeights &p_weights) {
	Dictionary result;
	for (const ProfileWeight &entry : p_weights) {
		const Ref<Resource> modifier = get_modifier(entry.profile);
		if (modifier.is_valid()) {
			result[modifier] = double(result.get(modifier, 0.0)) + entry.weight;
		}
	}
	return result;
}

bool SkyWeatherStateNative::refresh_kit_profile(const Ref<Resource> &p_profile, const Ref<Resource> &p_replacement) {
	const bool current_changed = replace_profile_reference(current_profile_weights, p_profile, p_replacement);
	const bool from_changed = replace_profile_reference(transition_from_profile_weights, p_profile, p_replacement);
	const bool to_changed = transition_authored_profile == p_profile;
	if (from_changed) {
		transition_from = sample_profiles(transition_from_profile_weights);
		transition_from_modifier_weights = sample_profile_modifiers(transition_from_profile_weights);
	}
	if (to_changed) {
		transition_authored_profile = p_replacement;
		transition_to = sample_profile(p_replacement);
		transition_to_modifier = get_modifier(p_replacement);
	}
	if (transition_profile.is_valid() && (from_changed || to_changed)) {
		advance_native(0.0);
	} else if (current_changed) {
		current = sample_profiles(current_profile_weights);
		current_modifier_weights = sample_profile_modifiers(current_profile_weights);
	}
	bool affected = current_changed || from_changed || to_changed;
	for (auto &entry : regional_climates) {
		RegionalSimulation &simulation = entry.second;
		if (simulation.weather.is_valid() && simulation.weather->refresh_kit_profile(p_profile, p_replacement)) {
			affected = true;
		}
	}
	for (ObjectID id : zone_ids) {
		Node3D *zone = get_zone(id);
		if (zone && Ref<Resource>(zone->get("weather")) == p_profile) {
			affected = true;
		}
	}
	return affected;
}

SkyWeatherStateNative::ProfileWeights SkyWeatherStateNative::resolve_profile_weights(Vector3 p_position) const {
	ProfileWeights weights = current_profile_weights;
	for (ObjectID id : zone_ids) {
		Node3D *zone = get_zone(id);
		if (!zone) {
			continue;
		}
		const double weight = zone_influence * double(zone->call("get_weather_weight", p_position));
		if (weight <= 0.0) {
			continue;
		}
		const auto simulation = regional_climates.find(uint64_t(id));
		if (simulation != regional_climates.end() && simulation->second.weather.is_valid() &&
				!simulation->second.weather->current_profile_weights.empty()) {
			fade_profile_weights(weights, weight);
			for (const ProfileWeight &entry : simulation->second.weather->current_profile_weights) {
				add_profile_weight(weights, entry.profile, entry.weight * weight);
			}
		} else if (const Ref<Resource> profile = zone->get("weather"); profile.is_valid()) {
			fade_profile_weights(weights, weight);
			add_profile_weight(weights, profile, weight);
		}
	}
	return weights;
}

double SkyWeatherStateNative::source_wind_strength(Vector2 wind) {
	return 10.0 * std::sqrt(Math::clamp(wind.length() / 15.0, 0.0, 1.0));
}

Ref<Resource> SkyWeatherStateNative::make_native_profile(const Dictionary &channels, const String &name, const Ref<Resource> &modifier) {
	Ref<DynamicSkyWeather> profile;
	profile.instantiate();
	profile->set_name(name);
	for (const Variant &key : channels.keys()) {
		profile->set(StringName(key), channels[key]);
	}
	profile->set_sky_modifier(modifier);
	return profile;
}

void SkyWeatherStateNative::apply(const Ref<Resource> &profile) {
	clear_transition();
	current = sample_profile(profile);
	view = current;
	current_modifier_weights = make_modifier_weights(get_modifier(profile));
	view_modifier_weights = current_modifier_weights;
	current_profile_weights.clear();
	add_profile_weight(current_profile_weights, profile, 1.0);
}

void SkyWeatherStateNative::blend_to(const Ref<Resource> &profile, double seconds) {
	transition_from = current.duplicate();
	transition_to = sample_profile(profile);
	transition_from_modifier_weights = current_modifier_weights;
	transition_profile = profile;
	transition_authored_profile = profile;
	transition_from_profile_weights = current_profile_weights;
	transition_to_modifier = get_modifier(profile);
	transition_elapsed = 0.0;
	transition_seconds = seconds;
}

Ref<Resource> SkyWeatherStateNative::advance_native(double delta) {
	if (transition_profile.is_null()) {
		return {};
	}
	transition_elapsed += delta;
	const double progress = transition_seconds > 0.0 ? Math::clamp(transition_elapsed / transition_seconds, 0.0, 1.0) : 1.0;
	if (progress < 1.0) {
		const double weight = Math::smoothstep(0.0, 1.0, progress);
		for (const Variant &key : current.keys()) {
			current[key] = blend_channel(transition_from[key], transition_to[key], weight);
		}
		current_modifier_weights = transition_from_modifier_weights.duplicate();
		blend_modifier_weights(current_modifier_weights, transition_to_modifier, weight);
		current_profile_weights = transition_from_profile_weights;
		fade_profile_weights(current_profile_weights, weight);
		add_profile_weight(current_profile_weights, transition_authored_profile, weight);
		return {};
	}

	const Ref<Resource> completed_profile = transition_profile;
	current = transition_to;
	current_modifier_weights = make_modifier_weights(transition_to_modifier);
	current_profile_weights.clear();
	add_profile_weight(current_profile_weights, transition_authored_profile, 1.0);
	clear_transition();
	return completed_profile;
}

void SkyWeatherStateNative::capture_into(const Ref<Resource> &snapshot) const {
	if (snapshot.is_null()) {
		return;
	}
	snapshot->set("current_weather", current.is_empty() ? Ref<Resource>() : make_native_profile(current, "", {}));
	Dictionary current_weights = snapshot->get("current_modifier_weights");
	current_weights = current_weights.duplicate();
	current_weights.assign(current_modifier_weights);
	snapshot->set("current_modifier_weights", current_weights);
	Dictionary from_weights = snapshot->get("transition_from_modifier_weights");
	from_weights = from_weights.duplicate();
	from_weights.assign(transition_from_modifier_weights);
	snapshot->set("transition_from_modifier_weights", from_weights);
	Dictionary profiles = snapshot->get("current_profile_weights");
	profiles = profiles.duplicate();
	profiles.assign(serialize_profile_weights(current_profile_weights));
	snapshot->set("current_profile_weights", profiles);
	Dictionary from_profiles = snapshot->get("transition_from_profile_weights");
	from_profiles = from_profiles.duplicate();
	from_profiles.assign(serialize_profile_weights(transition_from_profile_weights));
	snapshot->set("transition_from_profile_weights", from_profiles);
	snapshot->set("transition_authored_profile", transition_authored_profile);
	if (transition_profile.is_null()) {
		snapshot->set("transition_from", Variant());
		snapshot->set("transition_to", Variant());
		snapshot->set("transition_elapsed", 0.0);
		snapshot->set("transition_seconds", 0.0);
		return;
	}
	snapshot->set("transition_from", make_native_profile(transition_from, "", {}));
	snapshot->set("transition_to", make_native_profile(transition_to, transition_profile->get_name(), transition_to_modifier));
	snapshot->set("transition_elapsed", transition_elapsed);
	snapshot->set("transition_seconds", transition_seconds);
}

bool SkyWeatherStateNative::restore_from(const Ref<Resource> &snapshot) {
	if (snapshot.is_null()) {
		return false;
	}
	const Ref<Resource> current_profile = snapshot->get("current_weather");
	if (current_profile.is_null()) {
		return false;
	}
	const Channels restored_current = sample_profile(current_profile);
	const Dictionary current_weights = snapshot->get("current_modifier_weights");
	const Dictionary from_weights = snapshot->get("transition_from_modifier_weights");
	ProfileWeights restored_current_profiles;
	ProfileWeights restored_from_profiles;
	if (!deserialize_profile_weights(snapshot->get("current_profile_weights"), restored_current_profiles) ||
			!deserialize_profile_weights(snapshot->get("transition_from_profile_weights"), restored_from_profiles)) {
		return false;
	}
	const double elapsed = snapshot->get("transition_elapsed");
	const double duration = snapshot->get("transition_seconds");
	if (!has_finite_channels(restored_current) || !valid_modifier_weights(current_weights) || !valid_modifier_weights(from_weights) ||
			!std::isfinite(elapsed) || elapsed < 0.0 || !std::isfinite(duration) || duration < 0.0) {
		return false;
	}

	const Ref<Resource> from = snapshot->get("transition_from");
	const Ref<Resource> to = snapshot->get("transition_to");
	Channels restored_from;
	Channels restored_to;
	Ref<Resource> restored_profile;
	if (duration > 0.0) {
		if (from.is_null() || to.is_null() || elapsed >= duration) {
			return false;
		}
		restored_from = sample_profile(from);
		restored_to = sample_profile(to);
		if (!has_finite_channels(restored_from) || !has_finite_channels(restored_to)) {
			return false;
		}
		restored_profile = make_native_profile(restored_to, to->get_name(), get_modifier(to));
	} else if (elapsed != 0.0 || from.is_valid() || to.is_valid()) {
		return false;
	}

	current = restored_current;
	view = current;
	current_modifier_weights = snapshot_weights(current_weights, current_profile);
	view_modifier_weights = current_modifier_weights;
	current_profile_weights = std::move(restored_current_profiles);
	if (current_profile_weights.empty()) {
		add_profile_weight(current_profile_weights, current_profile, 1.0);
	}
	transition_from = restored_from;
	transition_to = restored_to;
	transition_from_modifier_weights = snapshot_weights(from_weights, from);
	transition_profile = restored_profile;
	transition_authored_profile = snapshot->get("transition_authored_profile");
	if (transition_authored_profile.is_null()) {
		transition_authored_profile = to;
	}
	transition_from_profile_weights = std::move(restored_from_profiles);
	if (transition_from_profile_weights.empty()) {
		add_profile_weight(transition_from_profile_weights, from, 1.0);
	}
	transition_to_modifier = get_modifier(restored_profile);
	transition_elapsed = elapsed;
	transition_seconds = duration;
	return true;
}

void SkyWeatherStateNative::refresh_view(const Ref<World3D> &world, SceneTree *tree, Camera3D *camera, bool preserve_radial_cloud_coverage) {
	collect_zones(world, tree);
	refresh_collected_view(camera, preserve_radial_cloud_coverage);
}

void SkyWeatherStateNative::refresh_collected_view(Camera3D *camera, bool preserve_radial_cloud_coverage) {
	view = camera ? sample_at(camera->get_global_position(), preserve_radial_cloud_coverage, false, false) : current;
	if (!camera && global_monthly_temperature && !view.is_empty()) {
		view = current.duplicate();
		view[StringName("temperature_offset")] = 0.0;
	}
	view_modifier_weights = camera && !zone_ids.empty() ? sample_modifier_weights_native(camera->get_global_position()) : current_modifier_weights;
}

void SkyWeatherStateNative::advance_play_preset(double p_delta) {
	// Ease regional weather back in after a preset starts the global simulation.
	constexpr double RETURN_SECONDS = 5.0;
	zone_influence = Math::min(1.0, zone_influence + p_delta / RETURN_SECONDS);
}

void SkyWeatherStateNative::lock_play_weather_at(Vector3 p_position) {
	// Preserve the complete boundary blend, including its material/sky modifiers.
	clear_transition();
	current_profile_weights = resolve_profile_weights(p_position);
	current_modifier_weights = sample_modifier_weights_native(p_position);
	current = sample_at(p_position, false, false, false);
	zone_influence = 0.0;
	zone_ids.clear();
	reset_starting_conditions();
}

void SkyWeatherStateNative::collect_zones(const Ref<World3D> &world, SceneTree *tree) {
	zone_ids.clear();
	if (!tree || zone_influence == 0.0) {
		return;
	}
	const Array nodes = tree->get_nodes_in_group(ZONE_GROUP);
	struct Candidate {
		Node3D *node;
		int64_t priority;
	};
	std::vector<Candidate> zones;
	zones.reserve(nodes.size());
	for (const Variant &entry : nodes) {
		Node3D *node = Object::cast_to<Node3D>(entry);
		if (node && node->get_world_3d() == world && bool(node->get("enabled"))) {
			zones.push_back({ node, node->get("priority") });
		}
	}
	std::stable_sort(zones.begin(), zones.end(), [](const Candidate &first, const Candidate &second) {
		if (first.priority == second.priority) {
			return second.node->is_greater_than(first.node);
		}
		return first.priority < second.priority;
	});
	zone_ids.reserve(zones.size());
	for (const Candidate &zone : zones) {
		zone_ids.emplace_back(zone.node->get_instance_id());
	}
}

Array SkyWeatherStateNative::get_native_radial_storms() const {
	Array storms;
	for (ObjectID id : zone_ids) {
		DynamicSkyRadialStorm *storm = Object::cast_to<DynamicSkyRadialStorm>(get_zone(id));
		if (storm && storm->get_effective_alpha() > 0.0) {
			storms.push_back(storm);
		}
	}
	return storms;
}

Dictionary SkyWeatherStateNative::sample_modifier_weights_native(Vector3 position) const {
	Dictionary resolved = current_modifier_weights.duplicate();
	for (ObjectID id : zone_ids) {
		Node3D *zone = get_zone(id);
		if (!zone) {
			continue;
		}
		const double weight = zone_influence * double(zone->call("get_weather_weight", position));
		if (weight <= 0.0) {
			continue;
		}
		const auto simulation = regional_climates.find(uint64_t(id));
		if (simulation != regional_climates.end() && simulation->second.weather.is_valid()) {
			blend_modifier_set(resolved, simulation->second.weather->current_modifier_weights, weight);
		} else if (const Ref<Resource> profile = zone->get("weather"); profile.is_valid()) {
			blend_modifier_weights(resolved, get_modifier(profile), weight);
		}
	}
	return resolved;
}

Channels SkyWeatherStateNative::sample_at(Vector3 position, bool preserve_radial_cloud_coverage,
		bool include_surface_precipitation, bool exclude_radial_storms) const {
	return sample_at_internal(position, preserve_radial_cloud_coverage, include_surface_precipitation, exclude_radial_storms, false);
}

Channels SkyWeatherStateNative::sample_at_internal(Vector3 position, bool preserve_radial_cloud_coverage,
		bool include_surface_precipitation, bool exclude_radial_storms, bool starting) const {
	const Channels &base = starting && !starting_weather.is_empty() ? starting_weather : current;
	if (base.is_empty()) {
		return base;
	}
	Channels resolved = base;
	bool has_override = false;
	static const StringName temperature_offset("temperature_offset");
	double legacy_temperature_weight = !starting && global_monthly_temperature ? 0.0 : 1.0;
	double climate_temperature = 0.0;
	double weather_temperature = double(base.get(temperature_offset, 0.0)) * legacy_temperature_weight;
	Vector2 precipitation = include_surface_precipitation ? surface_precipitation(base) : Vector2();
	for (ObjectID id : zone_ids) {
		Node3D *zone = get_zone(id);
		if (!zone) {
			continue;
		}
		const auto *radial = Object::cast_to<DynamicSkyRadialStorm>(zone);
		if (exclude_radial_storms && radial) {
			continue;
		}
		const double weight = zone_influence * double(zone->call("get_weather_weight", position));
		if (weight <= 0.0) {
			continue;
		}
		Channels target;
		const RegionalSimulation *regional = nullptr;
		if (starting) {
			const auto startup = starting_zone_weather.find(uint64_t(id));
			if (startup != starting_zone_weather.end()) {
				target = startup->second;
			}
		} else {
			const auto simulation = regional_climates.find(uint64_t(id));
			if (simulation != regional_climates.end()) {
				regional = &simulation->second;
				if (regional->weather.is_valid()) {
					target = regional->weather->current;
				}
			}
			if (target.is_empty()) {
				target = sample_profile(zone->get("weather"));
			}
		}
		// Climate replaces the clear-air baseline and controls whether a weather
		// preset contributes a temperature offset in its share of the blend.
		if (regional) {
			climate_temperature = Math::lerp(climate_temperature, regional->temperature_offset, weight);
			const double target_offset = target.is_empty() ? double(resolved.get(temperature_offset, 0.0)) : double(target.get(temperature_offset, 0.0));
			weather_temperature = Math::lerp(weather_temperature, regional->monthly_temperature ? 0.0 : target_offset, weight);
			legacy_temperature_weight = Math::lerp(legacy_temperature_weight, regional->monthly_temperature ? 0.0 : 1.0, weight);
		} else if (!starting && !target.is_empty()) {
			weather_temperature = Math::lerp(weather_temperature, legacy_temperature_weight * double(target.get(temperature_offset, 0.0)), weight);
		}
		if (target.is_empty()) {
			continue;
		}
		if (!has_override) {
			resolved = base.duplicate();
			has_override = true;
		}
		const bool keep_coverage = preserve_radial_cloud_coverage && radial;
		const double precipitation_weight = radial ? radial->get_precipitation_weight(weight, resolved, target) : weight;
		if (include_surface_precipitation) {
			precipitation = precipitation.lerp(surface_precipitation(target), weight);
		}
		static const StringName cloud_coverage("cloud_coverage");
		for (const Variant &key : resolved.keys()) {
			const StringName channel = key;
			if (!keep_coverage || channel != cloud_coverage) {
				resolved[key] = blend_channel(resolved[key], target[key], is_precipitation_channel(channel) ? precipitation_weight : weight);
			}
		}
	}
	if (include_surface_precipitation && has_override) {
		resolved[StringName("surface_precipitation")] = precipitation;
	}
	const double temperature = climate_temperature + weather_temperature;
	if (!starting && temperature != double(resolved.get(temperature_offset, 0.0))) {
		if (!has_override) {
			resolved = base.duplicate();
		}
		resolved[temperature_offset] = temperature;
	}
	return resolved;
}

void SkyWeatherStateNative::clear_transition() {
	transition_profile.unref();
	transition_authored_profile.unref();
	transition_from_profile_weights.clear();
	transition_to_modifier.unref();
	transition_from = Channels();
	transition_to = Channels();
	transition_from_modifier_weights = Dictionary();
	transition_elapsed = 0.0;
	transition_seconds = 0.0;
}

Dictionary SkyWeatherStateNative::make_modifier_weights(const Ref<Resource> &modifier) const {
	Dictionary weights;
	if (modifier.is_valid()) {
		weights[modifier] = 1.0;
	}
	return weights;
}

Dictionary SkyWeatherStateNative::snapshot_weights(const Dictionary &weights, const Ref<Resource> &profile) const {
	return weights.is_empty() && profile.is_valid() ? make_modifier_weights(get_modifier(profile)) : weights.duplicate();
}

} // namespace dynamic_sky

#pragma once

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/random_number_generator.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/variant/typed_dictionary.hpp>
#include <unordered_map>
#include <vector>

namespace dynamic_sky {

class SkyWeatherStateNative : public godot::RefCounted {
	GDCLASS(SkyWeatherStateNative, godot::RefCounted)

	using Channels = godot::TypedDictionary<godot::StringName, godot::Variant>;
	struct ProfileWeight {
		godot::Ref<godot::Resource> profile;
		double weight = 0.0;
	};
	using ProfileWeights = std::vector<ProfileWeight>;
	struct RegionalSimulation {
		godot::Ref<godot::Resource> climate;
		godot::Ref<SkyWeatherStateNative> weather;
		godot::Ref<godot::RandomNumberGenerator> random;
		double temperature_offset = 0.0;
		double schedule_remaining = 0.0;
		int64_t monthly_day = 0;
		godot::Ref<godot::Resource> monthly_weather;
		bool monthly_temperature = false;
		bool automatic = false;
	};

	Channels current;
	Channels view;
	godot::Dictionary current_modifier_weights;
	godot::Dictionary view_modifier_weights;
	Channels transition_from;
	Channels transition_to;
	godot::Dictionary transition_from_modifier_weights;
	godot::Ref<godot::Resource> transition_profile;
	godot::Ref<godot::Resource> transition_to_modifier;
	ProfileWeights current_profile_weights;
	ProfileWeights transition_from_profile_weights;
	godot::Ref<godot::Resource> transition_authored_profile;
	double transition_elapsed = 0.0;
	double transition_seconds = 0.0;
	std::vector<godot::ObjectID> zone_ids;
	std::unordered_map<uint64_t, RegionalSimulation> regional_climates;
	Channels starting_weather;
	std::unordered_map<uint64_t, Channels> starting_zone_weather;
	bool global_monthly_temperature = false;
	double zone_influence = 1.0;

	void clear_transition();
	static void add_profile_weight(ProfileWeights &r_weights, const godot::Ref<godot::Resource> &p_profile, double p_weight);
	static void fade_profile_weights(ProfileWeights &r_weights, double p_amount);
	static godot::Dictionary serialize_profile_weights(const ProfileWeights &p_weights);
	static bool deserialize_profile_weights(const godot::Dictionary &p_saved, ProfileWeights &r_weights);
	static godot::Ref<godot::Resource> dominant_profile(const ProfileWeights &p_weights);
	static bool replace_profile_reference(ProfileWeights &r_weights, const godot::Ref<godot::Resource> &p_profile, const godot::Ref<godot::Resource> &p_replacement);
	static Channels sample_profiles(const ProfileWeights &p_weights);
	static godot::Dictionary sample_profile_modifiers(const ProfileWeights &p_weights);
	ProfileWeights resolve_profile_weights(godot::Vector3 p_position) const;
	godot::Dictionary make_modifier_weights(const godot::Ref<godot::Resource> &modifier) const;
	godot::Dictionary snapshot_weights(const godot::Dictionary &weights, const godot::Ref<godot::Resource> &profile) const;
	Channels sample_at_internal(godot::Vector3 p_position, bool p_preserve_radial_cloud_coverage, bool p_include_surface_precipitation,
			bool p_exclude_radial_storms, bool p_starting) const;

protected:
	static void _bind_methods();

public:
	godot::Ref<godot::Resource> get_current_profile() const;
	bool refresh_kit_profile(const godot::Ref<godot::Resource> &p_profile, const godot::Ref<godot::Resource> &p_replacement);
	godot::Ref<godot::Resource> get_dominant_profile_at(godot::Vector3 p_position) const;
	godot::Dictionary get_profile_weights_at(godot::Vector3 p_position) const;
	Channels get_current() const;
	Channels get_view() const;
	godot::Dictionary get_view_modifier_weights() const;
	static double source_wind_strength(godot::Vector2 wind);
	static godot::Ref<godot::Resource> make_native_profile(
			const godot::Dictionary &channels, const godot::String &name, const godot::Ref<godot::Resource> &modifier);

	void apply(const godot::Ref<godot::Resource> &profile);
	void blend_to(const godot::Ref<godot::Resource> &profile, double seconds);
	godot::Ref<godot::Resource> advance_native(double delta);
	void capture_into(const godot::Ref<godot::Resource> &snapshot) const;
	bool restore_from(const godot::Ref<godot::Resource> &snapshot);
	void refresh_view(const godot::Ref<godot::World3D> &world, godot::SceneTree *tree, godot::Camera3D *camera,
			bool preserve_radial_cloud_coverage);
	void refresh_collected_view(godot::Camera3D *p_camera, bool p_preserve_radial_cloud_coverage);
	void collect_zones(const godot::Ref<godot::World3D> &world, godot::SceneTree *tree);
	void begin_play_preset() { zone_influence = 0.0; }
	void advance_play_preset(double p_delta);
	void lock_play_weather_at(godot::Vector3 p_position);
	static int64_t calendar_date_key(const godot::Dictionary &p_date);
	void set_global_monthly_temperature(bool p_active) { global_monthly_temperature = p_active; }
	bool uses_global_monthly_temperature() const { return global_monthly_temperature; }
	bool has_regional_climates() const;
	void advance_zone_climates(double p_delta, double p_hour, double p_step, const godot::Dictionary &p_date, double p_latitude,
			const godot::Dictionary &p_forecast_date, double p_legacy_temperature, double p_global_seasonal_offset,
			double p_global_monthly_temperature, bool p_editor);
	void capture_starting_conditions();
	void reset_starting_conditions();
	Channels sample_starting_at(godot::Vector3 p_position) const;
	godot::Array get_native_radial_storms() const;
	godot::Dictionary sample_modifier_weights_native(godot::Vector3 position) const;
	Channels sample_at(godot::Vector3 position, bool preserve_radial_cloud_coverage, bool include_surface_precipitation,
			bool exclude_radial_storms) const;
};

} // namespace dynamic_sky

#pragma once

#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/variant/aabb.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/vector3.hpp>
#include <godot_cpp/variant/vector4.hpp>

namespace dynamic_sky {

using namespace godot;

class DynamicSkyRainLayerSettings : public Resource {
	GDCLASS(DynamicSkyRainLayerSettings, Resource)

	// Maximum particles in this distance layer. Emission scales with normalized rain raised to 1.7.
	int64_t amount = 8900;
	// Particle lifetime in seconds. Use a lifetime long enough to cross the authored vertical volume.
	double lifetime = 1.53;
	// Local height above the followed camera; middle and far offsets are relative to the near emitter.
	double vertical_offset = 4.1;
	// Inner and outer radii of the horizontal spawn annulus, in meters.
	Vector2 spawn_radii = Vector2(0.0, 13.6);
	// Half the vertical spawn volume, in meters.
	double spawn_half_height = 3.8;
	// Minimum and maximum downward speed in meters per second.
	Vector2 fall_speed_range = Vector2(4.875, 9.0);
	// Minimum and maximum random sprite scale before velocity and exposure stretching.
	Vector2 drop_scale_range = Vector2(0.833, 1.167);
	// Local particle bounds in meters. Enlarge these when extending the spawn volume or travel.
	AABB visibility_aabb = AABB(Vector3(-31, -20, -31), Vector3(62, 31, 62));
	// Unscaled streak width in meters; the shader preserves subpixel opacity as it expands coverage.
	double sprite_width = 0.009;
	// Scattered rain color. Opacity is authored separately.
	Color tint = Color(0.69, 0.75, 0.79, 1.0);
	// Base optical alpha before the streak profile, depth fades, transmission, and storm boost.
	double opacity = 0.34;
	// Near fade start/end and far fade start/end, in view-space meters (X/Y/Z/W).
	Vector4 view_depth_range = Vector4(0.40, 0.85, 8.9, 14.5);
	// Distance over which streaks soften against opaque scene depth.
	double surface_fade_distance = 0.01;
	// Exposure time used to stretch streaks along their projected velocity.
	double shutter_seconds = 0.024;
	// Minimum raster coverage before opacity compensation; affects distant thin streaks.
	double minimum_pixel_width = 1.25;
	// Screen-color displacement across the streak in pixels.
	double refraction_pixels = 0.82;
	// Strength of the sampled opaque backdrop in the drop's transmitted light.
	double transmission_weight = 0.67;
	// Additional opacity multiplier at full storm deflection.
	double storm_opacity_boost = 0.0;
	// Additional exposure-time multiplier at full storm deflection.
	double storm_shutter_boost = 0.0;
	// Chance that a valid hit shows a contact. Near controls the surface sampler; middle controls spray.
	double contact_chance = 0.92;
	// Lift along the surface normal from the reconstructed contact point, in meters.
	double contact_surface_offset = 0.004;
	// Multiplies contact chance by storm strength for this layer's spray sub-emitter.
	bool storm_spray_contact = false;

protected:
	static void _bind_methods();

public:
	void set_amount(int64_t p_value);
	int64_t get_amount() const { return amount; }
	void set_lifetime(double p_value);
	double get_lifetime() const { return lifetime; }
	void set_vertical_offset(double p_value);
	double get_vertical_offset() const { return vertical_offset; }
	void set_spawn_radii(const Vector2 &p_value);
	Vector2 get_spawn_radii() const { return spawn_radii; }
	void set_spawn_half_height(double p_value);
	double get_spawn_half_height() const { return spawn_half_height; }
	void set_fall_speed_range(const Vector2 &p_value);
	Vector2 get_fall_speed_range() const { return fall_speed_range; }
	void set_drop_scale_range(const Vector2 &p_value);
	Vector2 get_drop_scale_range() const { return drop_scale_range; }
	void set_visibility_aabb(const AABB &p_value);
	AABB get_visibility_aabb() const { return visibility_aabb; }
	void set_sprite_width(double p_value);
	double get_sprite_width() const { return sprite_width; }
	void set_tint(const Color &p_value);
	Color get_tint() const { return tint; }
	void set_opacity(double p_value);
	double get_opacity() const { return opacity; }
	void set_view_depth_range(const Vector4 &p_value);
	Vector4 get_view_depth_range() const { return view_depth_range; }
	void set_surface_fade_distance(double p_value);
	double get_surface_fade_distance() const { return surface_fade_distance; }
	void set_shutter_seconds(double p_value);
	double get_shutter_seconds() const { return shutter_seconds; }
	void set_minimum_pixel_width(double p_value);
	double get_minimum_pixel_width() const { return minimum_pixel_width; }
	void set_refraction_pixels(double p_value);
	double get_refraction_pixels() const { return refraction_pixels; }
	void set_transmission_weight(double p_value);
	double get_transmission_weight() const { return transmission_weight; }
	void set_storm_opacity_boost(double p_value);
	double get_storm_opacity_boost() const { return storm_opacity_boost; }
	void set_storm_shutter_boost(double p_value);
	double get_storm_shutter_boost() const { return storm_shutter_boost; }
	void set_contact_chance(double p_value);
	double get_contact_chance() const { return contact_chance; }
	void set_contact_surface_offset(double p_value);
	double get_contact_surface_offset() const { return contact_surface_offset; }
	void set_storm_spray_contact(bool p_value);
	bool get_storm_spray_contact() const { return storm_spray_contact; }
};

class DynamicSkyRainSettings : public Resource {
	GDCLASS(DynamicSkyRainSettings, Resource)

public:
	enum FallDistribution {
		DISTANCE_LAYERS,
		CAMERA_BIASED_VOLUME,
	};
	enum SplashCollision {
		HEIGHTFIELD,
		TRAJECTORY_CACHE,
		FALLING_DROP_CONTACT,
	};

private:
	// Enables rain particles and their contacts without changing weather, sky, wetness, or audio.
	bool enabled = true;
	// Distance Layers uses all three authored bands. Camera-Biased Volume uses the near band's optics and concentrates births ahead of the camera.
	FallDistribution fall_distribution = DISTANCE_LAYERS;
	// Near distance layer. Empty preserves that emitter's authored native values.
	Ref<DynamicSkyRainLayerSettings> near_layer;
	// Middle distance layer and source of Storm Spray contacts. Empty preserves that emitter's authored native values.
	Ref<DynamicSkyRainLayerSettings> middle_layer;
	// Distant distance layer. Empty preserves that emitter's authored native values.
	Ref<DynamicSkyRainLayerSettings> distant_layer;
	// Multiplies the wind's sideways velocity on new drops. Zero removes the prevailing wind's lean.
	double wind_velocity_scale = 1.0;
	// Scales how much strong wind scatters individual drop trajectories. Zero leaves only the slight calm-air variation.
	double velocity_randomization = 1.0;
	// Plays falling rain, splashes, and storm spray in slow or fast motion. This does not change weather, wind, or audio.
	double simulation_speed = 1.0;
	// Adds emissive fill to the falling streaks, tinted by the layer color. Zero uses the regular lighting and transmission.
	double extra_ambient_light = 0.0;
	// Strength of bright glints on occasional drop heads. The glints amplify existing light and transmission.
	double light_sparkle = 0.0;
	// Full-intensity births per second. The normalized rain amount still scales the rate to the power of 1.7.
	int64_t fall_volume_maximum_rate = 20000;
	// Maximum lifetime of a falling drop in seconds. Opaque collisions can end a drop earlier.
	double fall_volume_lifetime = 1.0;
	// Horizontal spawn radius and particle retention distance from the camera or its offset spawn origin.
	double fall_volume_radius = 20.0;
	// Vertical span of drop births. One quarter of the span sits below the spawn origin.
	double fall_volume_height = 6.0;
	// Moves the center of the fall volume along the current camera forward axis.
	double fall_volume_forward_offset = 0.5;
	// Biases drop births toward the forward view. Overhead and downward views blend toward a full circle.
	double fall_volume_forward_bias = 0.9;
	// Larger values concentrate drop births closer to the spawn origin inside the same radius.
	double fall_volume_radial_distribution = 1.0;
	// Starts the near-view fade at this distance in meters, reducing clipped streaks next to the camera.
	double fall_volume_minimum_view_distance = 0.45;
	// Unscaled width of a drop in the camera-biased volume. The near layer's random size range still applies.
	double fall_volume_sprite_width = 0.006;
	// Shows opaque-surface rain contacts without changing falling rain or storm spray.
	bool splashes_enabled = true;
	// Fraction of the usual liquid splashes allowed in every collision mode. Zero disables splashes and their impact normals.
	double splash_frequency = 1.0;
	// Strength of real impact normals on nearby weather materials in Forward+ Falling Drop Contact mode. Zero disables the field.
	double contact_normal_strength = 0.0;
	// Heightfield uses GPU surface probes. Trajectory Cache samples physics hits along camera-biased rain paths. Falling Drop Contact uses visible falling drops and visual collision in Camera-Biased Volume on Forward+ or Mobile, and uses Heightfield otherwise.
	SplashCollision splash_collision = HEIGHTFIELD;
	// Simultaneous splash slots. Heightfield also uses these slots during its surface search.
	int64_t splash_amount = 2400;
	// Number of sampled impact paths retained for Trajectory Cache.
	int64_t splash_cached_paths = 2000;
	// Baseline physics paths sampled per second for Trajectory Cache. Camera motion can raise the replacement rate.
	int64_t splash_paths_per_second = 2000;
	// Physics layers that can stop trajectory-cache rain and supply splash receivers.
	int64_t splash_collision_mask = 1;
	// Distance to check upstream of a trajectory start for roofs or other rain-blocking geometry.
	double splash_ceiling_check = 80.0;
	// Minimum alignment between a receiver normal and incoming rain for a cached hit to produce a splash.
	double splash_minimum_facing_normal = 0.02;
	// Base radial offset for repeated samples around a cached hit. The spread grows with view distance.
	double splash_duplicate_radius = 0.22;
	// Visual duration scale for ripples, crowns, and rebounds. Surface search time is separate.
	double splash_lifetime = 0.34;
	// Unscaled surface ripple width and depth in meters.
	Vector2 ripple_size = Vector2(0.14, 0.14);
	// Color and peak alpha of the quiet ripple and wet flecks around a hit.
	Color ripple_tint = Color(0.70, 0.75, 0.78, 0.36);
	// Dark contact-center color and alpha inside the ripple.
	Color contact_tint = Color(0.18, 0.23, 0.28, 0.18);
	// Unscaled crown sprite dimensions in meters.
	Vector2 crown_size = Vector2(0.075, 0.034);
	// Crown sprite color and peak alpha through its existing atlas.
	Color crown_tint = Color(0.77, 0.82, 0.88, 0.38);
	// Fraction of surface contacts that display an animated crown.
	double crown_visible_fraction = 0.86;
	// Unscaled bounce-droplet dimensions in meters.
	Vector2 bounce_size = Vector2(0.0065, 0.010);
	// Bounce-droplet color and peak alpha.
	Color bounce_tint = Color(0.72, 0.80, 0.89, 0.45);
	// Fraction of surface contacts that launch a rebound droplet.
	double bounce_visible_fraction = 0.86;
	// Minimum and maximum vertical launch speeds in meters per second.
	Vector2 bounce_launch_speed_range = Vector2(0.48, 0.99);
	// Minimum and maximum horizontal bounce speeds in meters per second.
	Vector2 bounce_outward_speed_range = Vector2(0.14, 0.48);
	// Shows storm-contact spray independently of falling rain and its near splashes.
	bool spray_enabled = true;
	// Maximum simultaneous storm spray contacts.
	int64_t spray_amount = 650;
	// Lifetime of storm spray and its ballistic droplets.
	double spray_lifetime = 0.26;
	// Unscaled storm spray plume dimensions in meters.
	Vector2 spray_size = Vector2(0.12, 0.052);
	// Storm spray plume color and peak alpha.
	Color spray_tint = Color(0.68, 0.72, 0.75, 0.065);
	// Color and peak alpha shared by the three ballistic storm droplets.
	Color spray_droplet_tint = Color(0.77, 0.82, 0.86, 0.57);
	// Side lengths in meters of the first, second, and third storm-droplet draw passes.
	Vector3 spray_droplet_sizes = Vector3(0.005, 0.004, 0.0045);

	void set_layer(Ref<DynamicSkyRainLayerSettings> &r_layer, const Ref<DynamicSkyRainLayerSettings> &p_value);
	void layer_changed();

protected:
	static void _bind_methods();
	void _validate_property(PropertyInfo &p_property) const;

public:
	DynamicSkyRainSettings();
	void set_enabled(bool p_value);
	bool get_enabled() const { return enabled; }
	void set_fall_distribution(FallDistribution p_value);
	FallDistribution get_fall_distribution() const { return fall_distribution; }
	void set_near_layer(const Ref<DynamicSkyRainLayerSettings> &p_value);
	Ref<DynamicSkyRainLayerSettings> get_near_layer() const { return near_layer; }
	void set_middle_layer(const Ref<DynamicSkyRainLayerSettings> &p_value);
	Ref<DynamicSkyRainLayerSettings> get_middle_layer() const { return middle_layer; }
	void set_distant_layer(const Ref<DynamicSkyRainLayerSettings> &p_value);
	Ref<DynamicSkyRainLayerSettings> get_distant_layer() const { return distant_layer; }
	void set_wind_velocity_scale(double p_value);
	double get_wind_velocity_scale() const { return wind_velocity_scale; }
	void set_velocity_randomization(double p_value);
	double get_velocity_randomization() const { return velocity_randomization; }
	void set_simulation_speed(double p_value);
	double get_simulation_speed() const { return simulation_speed; }
	void set_extra_ambient_light(double p_value);
	double get_extra_ambient_light() const { return extra_ambient_light; }
	void set_light_sparkle(double p_value);
	double get_light_sparkle() const { return light_sparkle; }
	void set_fall_volume_maximum_rate(int64_t p_value);
	int64_t get_fall_volume_maximum_rate() const { return fall_volume_maximum_rate; }
	void set_fall_volume_lifetime(double p_value);
	double get_fall_volume_lifetime() const { return fall_volume_lifetime; }
	void set_fall_volume_radius(double p_value);
	double get_fall_volume_radius() const { return fall_volume_radius; }
	void set_fall_volume_height(double p_value);
	double get_fall_volume_height() const { return fall_volume_height; }
	void set_fall_volume_forward_offset(double p_value);
	double get_fall_volume_forward_offset() const { return fall_volume_forward_offset; }
	void set_fall_volume_forward_bias(double p_value);
	double get_fall_volume_forward_bias() const { return fall_volume_forward_bias; }
	void set_fall_volume_radial_distribution(double p_value);
	double get_fall_volume_radial_distribution() const { return fall_volume_radial_distribution; }
	void set_fall_volume_minimum_view_distance(double p_value);
	double get_fall_volume_minimum_view_distance() const { return fall_volume_minimum_view_distance; }
	void set_fall_volume_sprite_width(double p_value);
	double get_fall_volume_sprite_width() const { return fall_volume_sprite_width; }
	void set_splashes_enabled(bool p_value);
	bool get_splashes_enabled() const { return splashes_enabled; }
	void set_splash_frequency(double p_value);
	double get_splash_frequency() const { return splash_frequency; }
	void set_contact_normal_strength(double p_value);
	double get_contact_normal_strength() const { return contact_normal_strength; }
	void set_splash_collision(SplashCollision p_value);
	SplashCollision get_splash_collision() const { return splash_collision; }
	void set_splash_amount(int64_t p_value);
	int64_t get_splash_amount() const { return splash_amount; }
	void set_splash_cached_paths(int64_t p_value);
	int64_t get_splash_cached_paths() const { return splash_cached_paths; }
	void set_splash_paths_per_second(int64_t p_value);
	int64_t get_splash_paths_per_second() const { return splash_paths_per_second; }
	void set_splash_collision_mask(int64_t p_value);
	int64_t get_splash_collision_mask() const { return splash_collision_mask; }
	void set_splash_ceiling_check(double p_value);
	double get_splash_ceiling_check() const { return splash_ceiling_check; }
	void set_splash_minimum_facing_normal(double p_value);
	double get_splash_minimum_facing_normal() const { return splash_minimum_facing_normal; }
	void set_splash_duplicate_radius(double p_value);
	double get_splash_duplicate_radius() const { return splash_duplicate_radius; }
	void set_splash_lifetime(double p_value);
	double get_splash_lifetime() const { return splash_lifetime; }
	void set_ripple_size(const Vector2 &p_value);
	Vector2 get_ripple_size() const { return ripple_size; }
	void set_ripple_tint(const Color &p_value);
	Color get_ripple_tint() const { return ripple_tint; }
	void set_contact_tint(const Color &p_value);
	Color get_contact_tint() const { return contact_tint; }
	void set_crown_size(const Vector2 &p_value);
	Vector2 get_crown_size() const { return crown_size; }
	void set_crown_tint(const Color &p_value);
	Color get_crown_tint() const { return crown_tint; }
	void set_crown_visible_fraction(double p_value);
	double get_crown_visible_fraction() const { return crown_visible_fraction; }
	void set_bounce_size(const Vector2 &p_value);
	Vector2 get_bounce_size() const { return bounce_size; }
	void set_bounce_tint(const Color &p_value);
	Color get_bounce_tint() const { return bounce_tint; }
	void set_bounce_visible_fraction(double p_value);
	double get_bounce_visible_fraction() const { return bounce_visible_fraction; }
	void set_bounce_launch_speed_range(const Vector2 &p_value);
	Vector2 get_bounce_launch_speed_range() const { return bounce_launch_speed_range; }
	void set_bounce_outward_speed_range(const Vector2 &p_value);
	Vector2 get_bounce_outward_speed_range() const { return bounce_outward_speed_range; }
	void set_spray_enabled(bool p_value);
	bool get_spray_enabled() const { return spray_enabled; }
	void set_spray_amount(int64_t p_value);
	int64_t get_spray_amount() const { return spray_amount; }
	void set_spray_lifetime(double p_value);
	double get_spray_lifetime() const { return spray_lifetime; }
	void set_spray_size(const Vector2 &p_value);
	Vector2 get_spray_size() const { return spray_size; }
	void set_spray_tint(const Color &p_value);
	Color get_spray_tint() const { return spray_tint; }
	void set_spray_droplet_tint(const Color &p_value);
	Color get_spray_droplet_tint() const { return spray_droplet_tint; }
	void set_spray_droplet_sizes(const Vector3 &p_value);
	Vector3 get_spray_droplet_sizes() const { return spray_droplet_sizes; }
};

class DynamicSkySnowSettings : public Resource {
	GDCLASS(DynamicSkySnowSettings, Resource)

	// Shows falling flakes and their impact particles independently of snow accumulation, fog, and audio.
	bool enabled = true;
	// Falling particles emitted per second at full snow intensity before camera-motion compensation.
	double spawn_rate = 20000.0;
	// Longest lifetime of a cached falling trajectory before geometry clips its endpoint.
	double maximum_lifetime_seconds = 3.0;
	// Radius of the horizontal spawn disc and the camera/spawn-origin particle culling spheres.
	double spawn_radius_meters = 20.0;
	// Vertical span of the disc. One quarter lies below its origin and three quarters above it.
	double spawn_height_meters = 6.0;
	// Distance the disc origin leads the camera along its forward direction.
	double camera_forward_offset_meters = 0.5;
	// Exponent controlling how the source angular distribution favors the horizontal camera forward.
	double forward_bias = 0.9;
	// Exponent controlling the source distribution between the inner and outer spawn radii.
	double spawn_distribution = 1.0;
	// Number of reusable world-space trajectories available to the visible snow emitter.
	int64_t cached_path_count = 2000;
	// Cached trajectories refreshed per second before camera-motion compensation.
	double cached_paths_per_second = 2000.0;
	// Distance traced backward along a trajectory to reject spawn points sheltered by upstream geometry.
	double ceiling_check_meters = 80.0;
	// Static world physics layers used to clip cached paths and reject covered spawn points.
	int64_t collision_mask = 1;
	// Maximum horizontal wind speed used by snow trajectories. Zero makes the average trajectory vertical.
	double wind_velocity_scale = 15.0;
	// Scales directional variation of new flakes. Zero removes the random direction while keeping some speed variation.
	double velocity_randomization = 1.0;
	// Playback speed of falling and stuck particles. One preserves the authored timing.
	double simulation_speed = 1.0;
	// Unstretched sprite side length before the source random size multiplier from one to 2.4.
	double sprite_size_meters = 0.01;
	// Color multiplier for falling flakes. Use Flake Opacity to change transparency.
	Color flake_tint = Color(1.0, 1.0, 1.0, 1.0);
	// Opacity multiplier for falling flakes at all times and in every weather.
	double flake_opacity = 1.0;
	// Adds emissive fill to falling flakes using the active environment's fog light color and energy.
	double extra_ambient_light = 0.0;
	// Maximum rendered flake height divided by its width. Zero uses the full velocity stretch.
	double maximum_visual_stretch = 0.0;
	// Distance in meters where close flakes reach their full opacity. Set to zero to use the hard near cutoff.
	double near_feather_end_meters = 0.0;
	// Blur strength in pixels for flakes well beyond the focus distance. Zero disables material blur.
	double dof_blur_pixels = 0.0;
	// Distance at which airborne flakes stay sharp when particle depth of field is enabled.
	double dof_focus_distance_meters = 10.0;
	// Draws airborne flakes after temporal antialiasing and camera depth of field on supported Forward+ builds.
	// Defaults to ordinary transparency. The flake material keeps its own blur and opaque-depth rejection.
	bool render_after_depth_of_field = false;
	// Lifetime of a stuck flake at normal simulation speed. The rig's Snow Contact Enabled switch controls its emission.
	double surface_stick_duration = 1.5;
	// Airborne flake opacity during strong daylight blizzards. One keeps the authored flake opacity.
	double blizzard_daytime_opacity = 1.0;
	// Additional opacity multiplier over the distant veil, blended across opaque receiver depths from 7 to 42 meters.
	double blizzard_distant_receiver_opacity = 1.0;
	// Extends the near-field feather to this distance during strong daylight blizzards. Zero uses the regular near cutoff.
	double blizzard_near_feather_end_meters = 0.0;

protected:
	static void _bind_methods();
	void _validate_property(PropertyInfo &p_property) const;

public:
	void set_enabled(bool p_value);
	bool get_enabled() const { return enabled; }
	void set_spawn_rate(double p_value);
	double get_spawn_rate() const { return spawn_rate; }
	void set_maximum_lifetime_seconds(double p_value);
	double get_maximum_lifetime_seconds() const { return maximum_lifetime_seconds; }
	void set_spawn_radius_meters(double p_value);
	double get_spawn_radius_meters() const { return spawn_radius_meters; }
	void set_spawn_height_meters(double p_value);
	double get_spawn_height_meters() const { return spawn_height_meters; }
	void set_camera_forward_offset_meters(double p_value);
	double get_camera_forward_offset_meters() const { return camera_forward_offset_meters; }
	void set_forward_bias(double p_value);
	double get_forward_bias() const { return forward_bias; }
	void set_spawn_distribution(double p_value);
	double get_spawn_distribution() const { return spawn_distribution; }
	void set_cached_path_count(int64_t p_value);
	int64_t get_cached_path_count() const { return cached_path_count; }
	void set_cached_paths_per_second(double p_value);
	double get_cached_paths_per_second() const { return cached_paths_per_second; }
	void set_ceiling_check_meters(double p_value);
	double get_ceiling_check_meters() const { return ceiling_check_meters; }
	void set_collision_mask(int64_t p_value);
	int64_t get_collision_mask() const { return collision_mask; }
	void set_wind_velocity_scale(double p_value);
	double get_wind_velocity_scale() const { return wind_velocity_scale; }
	void set_velocity_randomization(double p_value);
	double get_velocity_randomization() const { return velocity_randomization; }
	void set_simulation_speed(double p_value);
	double get_simulation_speed() const { return simulation_speed; }
	void set_sprite_size_meters(double p_value);
	double get_sprite_size_meters() const { return sprite_size_meters; }
	void set_flake_tint(const Color &p_value);
	Color get_flake_tint() const { return flake_tint; }
	void set_flake_opacity(double p_value);
	double get_flake_opacity() const { return flake_opacity; }
	void set_extra_ambient_light(double p_value);
	double get_extra_ambient_light() const { return extra_ambient_light; }
	void set_maximum_visual_stretch(double p_value);
	double get_maximum_visual_stretch() const { return maximum_visual_stretch; }
	void set_near_feather_end_meters(double p_value);
	double get_near_feather_end_meters() const { return near_feather_end_meters; }
	void set_dof_blur_pixels(double p_value);
	double get_dof_blur_pixels() const { return dof_blur_pixels; }
	void set_dof_focus_distance_meters(double p_value);
	double get_dof_focus_distance_meters() const { return dof_focus_distance_meters; }
	void set_render_after_depth_of_field(bool p_value);
	bool get_render_after_depth_of_field() const { return render_after_depth_of_field; }
	void set_surface_stick_duration(double p_value);
	double get_surface_stick_duration() const { return surface_stick_duration; }
	void set_blizzard_daytime_opacity(double p_value);
	double get_blizzard_daytime_opacity() const { return blizzard_daytime_opacity; }
	void set_blizzard_distant_receiver_opacity(double p_value);
	double get_blizzard_distant_receiver_opacity() const { return blizzard_distant_receiver_opacity; }
	void set_blizzard_near_feather_end_meters(double p_value);
	double get_blizzard_near_feather_end_meters() const { return blizzard_near_feather_end_meters; }
};

void register_precipitation_settings_types();

} // namespace dynamic_sky

VARIANT_ENUM_CAST(dynamic_sky::DynamicSkyRainSettings::FallDistribution);
VARIANT_ENUM_CAST(dynamic_sky::DynamicSkyRainSettings::SplashCollision);

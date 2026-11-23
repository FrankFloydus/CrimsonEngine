/**************************************************************************/
/*  weather_preset.h                                                      */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#pragma once

#include "core/io/resource.h"
#include "core/math/vector4.h"
#include "core/variant/typed_array.h"
#include "scene/resources/curve.h"
#include "scene/resources/gradient.h"
#include "scene/resources/texture.h"

class WeatherCloudLayer : public Resource {
	GDCLASS(WeatherCloudLayer, Resource);

public:
	enum Pattern {
		PATTERN_LEGACY,
		PATTERN_HIGH_VEIL,
		PATTERN_BROKEN,
		PATTERN_DENSE,
		PATTERN_HORIZON,
		PATTERN_GRAIN,
	};

private:
	Ref<Texture2D> texture;
	uint64_t texture_revision = 0;
	Ref<Gradient> tint;
	Ref<Curve> opacity_over_day;
	Vector2 wind = Vector2(0.004, 0.0015);
	Vector2 projection_scale;
	Vector2 horizon_band;
	real_t coverage = 0.45;
	real_t opacity = 0.7;
	real_t scale = 1.0;
	real_t rotation_degrees = 0.0;
	Pattern pattern = PATTERN_LEGACY;
	bool use_texture_rgba = false;

	void _on_texture_changed();

protected:
	static void _bind_methods();

public:
	void set_texture(const Ref<Texture2D> &p_texture);
	Ref<Texture2D> get_texture() const { return texture; }
	uint64_t get_texture_revision() const { return texture_revision; }
	void set_tint(const Ref<Gradient> &p_tint);
	Ref<Gradient> get_tint() const { return tint; }
	void set_opacity_over_day(const Ref<Curve> &p_track);
	Ref<Curve> get_opacity_over_day() const { return opacity_over_day; }
	void set_wind(const Vector2 &p_wind);
	Vector2 get_wind() const { return wind; }
	void set_coverage(real_t p_coverage);
	real_t get_coverage() const { return coverage; }
	void set_opacity(real_t p_opacity);
	real_t get_opacity() const { return opacity; }
	void set_scale(real_t p_scale);
	real_t get_scale() const { return scale; }
	void set_projection_scale(const Vector2 &p_scale);
	Vector2 get_projection_scale() const { return projection_scale; }
	void set_rotation_degrees(real_t p_degrees);
	real_t get_rotation_degrees() const { return rotation_degrees; }
	void set_use_texture_rgba(bool p_enabled);
	bool get_use_texture_rgba() const { return use_texture_rgba; }
	void set_pattern(Pattern p_pattern);
	Pattern get_pattern() const { return pattern; }
	void set_horizon_band(const Vector2 &p_band);
	Vector2 get_horizon_band() const { return horizon_band; }
	Color sample_tint(real_t p_day_phase) const;
	real_t sample_opacity(real_t p_day_phase) const;
};

VARIANT_ENUM_CAST(WeatherCloudLayer::Pattern);

class WeatherPreset : public Resource {
	GDCLASS(WeatherPreset, Resource);

	Ref<Gradient> sky_top;
	Ref<Gradient> sky_lower;
	Ref<Gradient> sky_horizon;
	Ref<Gradient> sun_color;
	Ref<Gradient> world_light_color;
	Ref<Gradient> sun_disc_color;
	Ref<Gradient> sun_glare_color;
	Ref<Gradient> stars_color;
	Ref<Gradient> moon_color;
	Ref<Gradient> ambient_color;
	Ref<Gradient> fog_color;
	Ref<Gradient> fog_far_color;
	Ref<Curve> sun_energy;
	Ref<Curve> ambient_energy;
	Ref<Curve> fog_density;
	Ref<Gradient> night_key_color;
	Ref<Curve> night_key_energy;
	TypedArray<Gradient> ambient_directional_tracks;
	Ref<Gradient> water_color_multiplier;
	Ref<Curve> image_space_contrast;
	Ref<Curve> image_space_exposure;
	TypedArray<WeatherCloudLayer> cloud_layers;
	real_t sun_glare_strength = 0.0;
	real_t stars_visibility = 1.0;
	Vector2 fog_depth_range;
	real_t fog_depth_opacity = 0.95;
	Vector4 outdoor_fog_day = Vector4(0.0, 0.0, 1.0, 1.0);
	Vector4 outdoor_fog_night = Vector4(0.0, 0.0, 1.0, 1.0);
	real_t rain_intensity = 0.0;
	real_t snow_intensity = 0.0;
	real_t thunder_intensity = 0.0;
	Vector2 precipitation_wind;
	real_t rain_fall_speed = 13.4;
	real_t snow_fall_speed = 1.95;
	bool precipitation_use_incoming_wind_direction = false;
	real_t precipitation_wind_direction_variation = 0.0;
	real_t precipitation_fade_in_start = 0.0;
	real_t precipitation_fade_out_end = 1.0;

	bool _uses_track(const Resource *p_track) const;
	template <typename Track>
	void _set_track(Ref<Track> &r_track, const Ref<Track> &p_track);

protected:
	static void _bind_methods();

public:
	struct Sample {
		Color sky_top = Color(0.26, 0.52, 0.85);
		Color sky_horizon = Color(0.60, 0.74, 0.87);
		Color sky_lower = sky_top.lerp(sky_horizon, 0.52f);
		Color sun_color = Color(1.0, 0.95, 0.86);
		Color world_light_color = Color(0, 0, 0);
		Color sun_disc_color = sun_color;
		Color sun_glare_color = Color(0.0, 0.0, 0.0);
		Color stars_color = Color(1.0, 1.0, 1.0);
		Color moon_color = Color(0.87, 0.90, 1.0);
		real_t sun_glare_strength = 0.0;
		Color ambient_color = Color(0.75, 0.81, 0.90);
		Color fog_color = Color(0.60, 0.74, 0.87);
		Color fog_far_color = fog_color;
		real_t sun_energy = 0.0;
		real_t ambient_energy = 0.35;
		real_t fog_density = 0.00025;
		Color night_key_color = Color(0.55, 0.65, 0.83);
		real_t night_key_energy = 0.18;
		Color ambient_directions[6];
		Color water_color_multiplier = Color(1, 1, 1);
		real_t image_space_contrast = -1.0;
		real_t image_space_exposure = 1.0;
	};

	void set_sky_top(const Ref<Gradient> &p_track);
	Ref<Gradient> get_sky_top() const { return sky_top; }
	void set_sky_lower(const Ref<Gradient> &p_track);
	Ref<Gradient> get_sky_lower() const { return sky_lower; }
	void set_sky_horizon(const Ref<Gradient> &p_track);
	Ref<Gradient> get_sky_horizon() const { return sky_horizon; }
	void set_sun_color(const Ref<Gradient> &p_track);
	Ref<Gradient> get_sun_color() const { return sun_color; }
	// The climate key track stores full radiance in source-color encoding.
	void set_world_light_color(const Ref<Gradient> &p_track);
	Ref<Gradient> get_world_light_color() const { return world_light_color; }
	void set_sun_disc_color(const Ref<Gradient> &p_track);
	Ref<Gradient> get_sun_disc_color() const { return sun_disc_color; }
	void set_sun_glare_color(const Ref<Gradient> &p_track);
	Ref<Gradient> get_sun_glare_color() const { return sun_glare_color; }
	void set_stars_color(const Ref<Gradient> &p_track);
	Ref<Gradient> get_stars_color() const { return stars_color; }
	void set_moon_color(const Ref<Gradient> &p_track);
	Ref<Gradient> get_moon_color() const { return moon_color; }
	void set_sun_glare_strength(real_t p_strength);
	real_t get_sun_glare_strength() const { return sun_glare_strength; }
	void set_ambient_color(const Ref<Gradient> &p_track);
	Ref<Gradient> get_ambient_color() const { return ambient_color; }
	void set_fog_color(const Ref<Gradient> &p_track);
	Ref<Gradient> get_fog_color() const { return fog_color; }
	void set_fog_far_color(const Ref<Gradient> &p_track);
	Ref<Gradient> get_fog_far_color() const { return fog_far_color; }

	void set_sun_energy(const Ref<Curve> &p_track);
	Ref<Curve> get_sun_energy() const { return sun_energy; }
	void set_ambient_energy(const Ref<Curve> &p_track);
	Ref<Curve> get_ambient_energy() const { return ambient_energy; }
	void set_fog_density(const Ref<Curve> &p_track);
	Ref<Curve> get_fog_density() const { return fog_density; }
	void set_night_key_color(const Ref<Gradient> &p_track);
	Ref<Gradient> get_night_key_color() const { return night_key_color; }
	void set_night_key_energy(const Ref<Curve> &p_track);
	Ref<Curve> get_night_key_energy() const { return night_key_energy; }
	void set_ambient_directional_tracks(const TypedArray<Gradient> &p_tracks);
	TypedArray<Gradient> get_ambient_directional_tracks() const { return ambient_directional_tracks; }
	void set_water_color_multiplier(const Ref<Gradient> &p_track);
	Ref<Gradient> get_water_color_multiplier() const { return water_color_multiplier; }
	void set_image_space_contrast(const Ref<Curve> &p_track);
	Ref<Curve> get_image_space_contrast() const { return image_space_contrast; }
	void set_image_space_exposure(const Ref<Curve> &p_track);
	Ref<Curve> get_image_space_exposure() const { return image_space_exposure; }
	void set_cloud_layers(const TypedArray<WeatherCloudLayer> &p_layers);
	TypedArray<WeatherCloudLayer> get_cloud_layers() const { return cloud_layers; }
	void set_stars_visibility(real_t p_visibility);
	real_t get_stars_visibility() const { return stars_visibility; }
	void set_fog_depth_range(const Vector2 &p_range);
	Vector2 get_fog_depth_range() const { return fog_depth_range; }
	void set_fog_depth_opacity(real_t p_opacity);
	real_t get_fog_depth_opacity() const { return fog_depth_opacity; }
	// Components are near distance, far distance, power, and opacity cap. The zero vector disables this phase.
	void set_outdoor_fog_day(const Vector4 &p_fog);
	Vector4 get_outdoor_fog_day() const { return outdoor_fog_day; }
	void set_outdoor_fog_night(const Vector4 &p_fog);
	Vector4 get_outdoor_fog_night() const { return outdoor_fog_night; }
	void set_rain_intensity(real_t p_intensity);
	real_t get_rain_intensity() const { return rain_intensity; }
	void set_snow_intensity(real_t p_intensity);
	real_t get_snow_intensity() const { return snow_intensity; }
	void set_thunder_intensity(real_t p_intensity);
	real_t get_thunder_intensity() const { return thunder_intensity; }
	void set_precipitation_wind(const Vector2 &p_wind);
	Vector2 get_precipitation_wind() const { return precipitation_wind; }
	void set_rain_fall_speed(real_t p_speed);
	real_t get_rain_fall_speed() const { return rain_fall_speed; }
	void set_snow_fall_speed(real_t p_speed);
	real_t get_snow_fall_speed() const { return snow_fall_speed; }
	void set_precipitation_use_incoming_wind_direction(bool p_enabled);
	bool is_precipitation_using_incoming_wind_direction() const { return precipitation_use_incoming_wind_direction; }
	void set_precipitation_wind_direction_variation(real_t p_degrees);
	real_t get_precipitation_wind_direction_variation() const { return precipitation_wind_direction_variation; }
	void set_precipitation_fade_in_start(real_t p_progress);
	real_t get_precipitation_fade_in_start() const { return precipitation_fade_in_start; }
	void set_precipitation_fade_out_end(real_t p_progress);
	real_t get_precipitation_fade_out_end() const { return precipitation_fade_out_end; }

	// Day phase 0 is midnight and 0.5 is noon.
	Sample sample(real_t p_day_phase) const;
};

/**************************************************************************/
/*  weather_preset.cpp                                                    */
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

#include "weather_preset.h"

#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"

namespace {
Color sample_color(const Ref<Gradient> &p_track, float p_phase, const Color &p_fallback) {
	if (p_track.is_null() || p_track->get_point_count() == 0) {
		return p_fallback;
	}
	return p_track->get_color_at_offset(p_phase);
}

real_t sample_value(const Ref<Curve> &p_track, real_t p_phase, real_t p_fallback) {
	if (p_track.is_null() || p_track->get_point_count() == 0) {
		return p_fallback;
	}
	const real_t time = Math::lerp(p_track->get_min_domain(), p_track->get_max_domain(), p_phase);
	const real_t value = p_track->sample(time);
	return Math::is_finite(value) ? MAX(value, real_t(0.0)) : p_fallback;
}

bool is_valid_outdoor_fog(const Vector4 &p_fog) {
	return p_fog.is_finite() && p_fog.x >= 0.0 && p_fog.w >= 0.0 && p_fog.w <= 1.0 &&
			(p_fog.y == 0.0 ? p_fog.z >= 0.0 : (p_fog.y > p_fog.x && p_fog.z > 0.0));
}
} // namespace

void WeatherCloudLayer::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_texture", "texture"), &WeatherCloudLayer::set_texture);
	ClassDB::bind_method(D_METHOD("get_texture"), &WeatherCloudLayer::get_texture);
	ClassDB::bind_method(D_METHOD("get_texture_revision"), &WeatherCloudLayer::get_texture_revision);
	ClassDB::bind_method(D_METHOD("set_tint", "tint"), &WeatherCloudLayer::set_tint);
	ClassDB::bind_method(D_METHOD("get_tint"), &WeatherCloudLayer::get_tint);
	ClassDB::bind_method(D_METHOD("set_opacity_over_day", "track"), &WeatherCloudLayer::set_opacity_over_day);
	ClassDB::bind_method(D_METHOD("get_opacity_over_day"), &WeatherCloudLayer::get_opacity_over_day);
	ClassDB::bind_method(D_METHOD("set_wind", "wind"), &WeatherCloudLayer::set_wind);
	ClassDB::bind_method(D_METHOD("get_wind"), &WeatherCloudLayer::get_wind);
	ClassDB::bind_method(D_METHOD("set_coverage", "coverage"), &WeatherCloudLayer::set_coverage);
	ClassDB::bind_method(D_METHOD("get_coverage"), &WeatherCloudLayer::get_coverage);
	ClassDB::bind_method(D_METHOD("set_opacity", "opacity"), &WeatherCloudLayer::set_opacity);
	ClassDB::bind_method(D_METHOD("get_opacity"), &WeatherCloudLayer::get_opacity);
	ClassDB::bind_method(D_METHOD("set_scale", "scale"), &WeatherCloudLayer::set_scale);
	ClassDB::bind_method(D_METHOD("get_scale"), &WeatherCloudLayer::get_scale);
	ClassDB::bind_method(D_METHOD("set_projection_scale", "scale"), &WeatherCloudLayer::set_projection_scale);
	ClassDB::bind_method(D_METHOD("get_projection_scale"), &WeatherCloudLayer::get_projection_scale);
	ClassDB::bind_method(D_METHOD("set_rotation_degrees", "degrees"), &WeatherCloudLayer::set_rotation_degrees);
	ClassDB::bind_method(D_METHOD("get_rotation_degrees"), &WeatherCloudLayer::get_rotation_degrees);
	ClassDB::bind_method(D_METHOD("set_use_texture_rgba", "enabled"), &WeatherCloudLayer::set_use_texture_rgba);
	ClassDB::bind_method(D_METHOD("get_use_texture_rgba"), &WeatherCloudLayer::get_use_texture_rgba);
	ClassDB::bind_method(D_METHOD("set_pattern", "pattern"), &WeatherCloudLayer::set_pattern);
	ClassDB::bind_method(D_METHOD("get_pattern"), &WeatherCloudLayer::get_pattern);
	ClassDB::bind_method(D_METHOD("set_horizon_band", "band"), &WeatherCloudLayer::set_horizon_band);
	ClassDB::bind_method(D_METHOD("get_horizon_band"), &WeatherCloudLayer::get_horizon_band);

	BIND_ENUM_CONSTANT(PATTERN_LEGACY);
	BIND_ENUM_CONSTANT(PATTERN_HIGH_VEIL);
	BIND_ENUM_CONSTANT(PATTERN_BROKEN);
	BIND_ENUM_CONSTANT(PATTERN_DENSE);
	BIND_ENUM_CONSTANT(PATTERN_HORIZON);
	BIND_ENUM_CONSTANT(PATTERN_GRAIN);

	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "texture", PROPERTY_HINT_RESOURCE_TYPE, "Texture2D"), "set_texture", "get_texture");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "use_texture_rgba"), "set_use_texture_rgba", "get_use_texture_rgba");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "pattern", PROPERTY_HINT_ENUM, "Legacy,High Veil,Broken,Dense,Horizon,Grain"), "set_pattern", "get_pattern");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "tint", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_tint", "get_tint");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "opacity_over_day", PROPERTY_HINT_RESOURCE_TYPE, "Curve"), "set_opacity_over_day", "get_opacity_over_day");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "wind", PROPERTY_HINT_RANGE, "-1,1,0.0001"), "set_wind", "get_wind");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "coverage", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_coverage", "get_coverage");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "opacity", PROPERTY_HINT_RANGE, "0,2,0.01"), "set_opacity", "get_opacity");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "scale", PROPERTY_HINT_RANGE, "0.1,10,0.01,or_greater"), "set_scale", "get_scale");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "projection_scale", PROPERTY_HINT_RANGE, "0,10,0.01,or_greater"), "set_projection_scale", "get_projection_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "rotation_degrees", PROPERTY_HINT_RANGE, "-360,360,0.1,or_less,or_greater,degrees"), "set_rotation_degrees", "get_rotation_degrees");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "horizon_band", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_horizon_band", "get_horizon_band");
}

void WeatherCloudLayer::set_texture(const Ref<Texture2D> &p_texture) {
	if (texture == p_texture) {
		return;
	}

	const Callable changed = callable_mp(this, &WeatherCloudLayer::_on_texture_changed);
	if (texture.is_valid()) {
		texture->disconnect_changed(changed);
	}
	texture = p_texture;
	if (texture.is_valid()) {
		texture->connect_changed(changed);
	}
	_on_texture_changed();
}

void WeatherCloudLayer::_on_texture_changed() {
	++texture_revision;
	emit_changed();
}

void WeatherCloudLayer::set_tint(const Ref<Gradient> &p_tint) {
	const Callable changed = callable_mp(static_cast<Resource *>(this), &Resource::emit_changed);
	if (tint.is_valid()) {
		tint->disconnect_changed(changed);
	}
	tint = p_tint;
	if (tint.is_valid()) {
		tint->connect_changed(changed);
	}
	emit_changed();
}

void WeatherCloudLayer::set_opacity_over_day(const Ref<Curve> &p_track) {
	const Callable changed = callable_mp(static_cast<Resource *>(this), &Resource::emit_changed);
	if (opacity_over_day.is_valid()) {
		opacity_over_day->disconnect_changed(changed);
	}
	opacity_over_day = p_track;
	if (opacity_over_day.is_valid()) {
		opacity_over_day->connect_changed(changed);
	}
	emit_changed();
}

void WeatherCloudLayer::set_wind(const Vector2 &p_wind) {
	ERR_FAIL_COND(!p_wind.is_finite());
	wind = p_wind;
	emit_changed();
}

void WeatherCloudLayer::set_coverage(real_t p_coverage) {
	ERR_FAIL_COND(!Math::is_finite(p_coverage));
	coverage = CLAMP(p_coverage, 0.0, 1.0);
	emit_changed();
}

void WeatherCloudLayer::set_opacity(real_t p_opacity) {
	ERR_FAIL_COND(!Math::is_finite(p_opacity));
	opacity = CLAMP(p_opacity, 0.0, 2.0);
	emit_changed();
}

void WeatherCloudLayer::set_scale(real_t p_scale) {
	ERR_FAIL_COND(!Math::is_finite(p_scale));
	scale = MAX(p_scale, real_t(0.1));
	emit_changed();
}

void WeatherCloudLayer::set_projection_scale(const Vector2 &p_scale) {
	ERR_FAIL_COND(!p_scale.is_finite());
	projection_scale = p_scale.max(Vector2());
	emit_changed();
}

void WeatherCloudLayer::set_rotation_degrees(real_t p_degrees) {
	ERR_FAIL_COND(!Math::is_finite(p_degrees));
	rotation_degrees = p_degrees;
	emit_changed();
}

void WeatherCloudLayer::set_use_texture_rgba(bool p_enabled) {
	use_texture_rgba = p_enabled;
	emit_changed();
}

void WeatherCloudLayer::set_pattern(Pattern p_pattern) {
	ERR_FAIL_COND(p_pattern < PATTERN_LEGACY || p_pattern > PATTERN_GRAIN);
	pattern = p_pattern;
	emit_changed();
}

void WeatherCloudLayer::set_horizon_band(const Vector2 &p_band) {
	ERR_FAIL_COND(!p_band.is_finite());
	const real_t lower = CLAMP(MIN(p_band.x, p_band.y), 0.0, 1.0);
	const real_t upper = CLAMP(MAX(p_band.x, p_band.y), 0.0, 1.0);
	ERR_FAIL_COND_MSG(lower == upper && upper > 0.0, "The horizon band needs distinct sky heights. Set both to zero to disable it.");
	horizon_band = Vector2(lower, upper);
	emit_changed();
}

Color WeatherCloudLayer::sample_tint(real_t p_day_phase) const {
	return sample_color(tint, p_day_phase, Color(1, 1, 1));
}

real_t WeatherCloudLayer::sample_opacity(real_t p_day_phase) const {
	return CLAMP(sample_value(opacity_over_day, p_day_phase, 1.0) * opacity, 0.0, 2.0);
}

void WeatherPreset::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_sky_top", "track"), &WeatherPreset::set_sky_top);
	ClassDB::bind_method(D_METHOD("get_sky_top"), &WeatherPreset::get_sky_top);
	ClassDB::bind_method(D_METHOD("set_sky_lower", "track"), &WeatherPreset::set_sky_lower);
	ClassDB::bind_method(D_METHOD("get_sky_lower"), &WeatherPreset::get_sky_lower);
	ClassDB::bind_method(D_METHOD("set_sky_horizon", "track"), &WeatherPreset::set_sky_horizon);
	ClassDB::bind_method(D_METHOD("get_sky_horizon"), &WeatherPreset::get_sky_horizon);
	ClassDB::bind_method(D_METHOD("set_sun_color", "track"), &WeatherPreset::set_sun_color);
	ClassDB::bind_method(D_METHOD("get_sun_color"), &WeatherPreset::get_sun_color);
	ClassDB::bind_method(D_METHOD("set_world_light_color", "track"), &WeatherPreset::set_world_light_color);
	ClassDB::bind_method(D_METHOD("get_world_light_color"), &WeatherPreset::get_world_light_color);
	ClassDB::bind_method(D_METHOD("set_sun_disc_color", "track"), &WeatherPreset::set_sun_disc_color);
	ClassDB::bind_method(D_METHOD("get_sun_disc_color"), &WeatherPreset::get_sun_disc_color);
	ClassDB::bind_method(D_METHOD("set_sun_glare_color", "track"), &WeatherPreset::set_sun_glare_color);
	ClassDB::bind_method(D_METHOD("get_sun_glare_color"), &WeatherPreset::get_sun_glare_color);
	ClassDB::bind_method(D_METHOD("set_sun_glare_strength", "strength"), &WeatherPreset::set_sun_glare_strength);
	ClassDB::bind_method(D_METHOD("get_sun_glare_strength"), &WeatherPreset::get_sun_glare_strength);
	ClassDB::bind_method(D_METHOD("set_stars_color", "track"), &WeatherPreset::set_stars_color);
	ClassDB::bind_method(D_METHOD("get_stars_color"), &WeatherPreset::get_stars_color);
	ClassDB::bind_method(D_METHOD("set_moon_color", "track"), &WeatherPreset::set_moon_color);
	ClassDB::bind_method(D_METHOD("get_moon_color"), &WeatherPreset::get_moon_color);
	ClassDB::bind_method(D_METHOD("set_ambient_color", "track"), &WeatherPreset::set_ambient_color);
	ClassDB::bind_method(D_METHOD("get_ambient_color"), &WeatherPreset::get_ambient_color);
	ClassDB::bind_method(D_METHOD("set_fog_color", "track"), &WeatherPreset::set_fog_color);
	ClassDB::bind_method(D_METHOD("get_fog_color"), &WeatherPreset::get_fog_color);
	ClassDB::bind_method(D_METHOD("set_fog_far_color", "track"), &WeatherPreset::set_fog_far_color);
	ClassDB::bind_method(D_METHOD("get_fog_far_color"), &WeatherPreset::get_fog_far_color);
	ClassDB::bind_method(D_METHOD("set_sun_energy", "track"), &WeatherPreset::set_sun_energy);
	ClassDB::bind_method(D_METHOD("get_sun_energy"), &WeatherPreset::get_sun_energy);
	ClassDB::bind_method(D_METHOD("set_ambient_energy", "track"), &WeatherPreset::set_ambient_energy);
	ClassDB::bind_method(D_METHOD("get_ambient_energy"), &WeatherPreset::get_ambient_energy);
	ClassDB::bind_method(D_METHOD("set_fog_density", "track"), &WeatherPreset::set_fog_density);
	ClassDB::bind_method(D_METHOD("get_fog_density"), &WeatherPreset::get_fog_density);
	ClassDB::bind_method(D_METHOD("set_night_key_color", "track"), &WeatherPreset::set_night_key_color);
	ClassDB::bind_method(D_METHOD("get_night_key_color"), &WeatherPreset::get_night_key_color);
	ClassDB::bind_method(D_METHOD("set_night_key_energy", "track"), &WeatherPreset::set_night_key_energy);
	ClassDB::bind_method(D_METHOD("get_night_key_energy"), &WeatherPreset::get_night_key_energy);
	ClassDB::bind_method(D_METHOD("set_ambient_directional_tracks", "tracks"), &WeatherPreset::set_ambient_directional_tracks);
	ClassDB::bind_method(D_METHOD("get_ambient_directional_tracks"), &WeatherPreset::get_ambient_directional_tracks);
	ClassDB::bind_method(D_METHOD("set_water_color_multiplier", "track"), &WeatherPreset::set_water_color_multiplier);
	ClassDB::bind_method(D_METHOD("get_water_color_multiplier"), &WeatherPreset::get_water_color_multiplier);
	ClassDB::bind_method(D_METHOD("set_image_space_contrast", "track"), &WeatherPreset::set_image_space_contrast);
	ClassDB::bind_method(D_METHOD("get_image_space_contrast"), &WeatherPreset::get_image_space_contrast);
	ClassDB::bind_method(D_METHOD("set_image_space_exposure", "track"), &WeatherPreset::set_image_space_exposure);
	ClassDB::bind_method(D_METHOD("get_image_space_exposure"), &WeatherPreset::get_image_space_exposure);
	ClassDB::bind_method(D_METHOD("set_cloud_layers", "layers"), &WeatherPreset::set_cloud_layers);
	ClassDB::bind_method(D_METHOD("get_cloud_layers"), &WeatherPreset::get_cloud_layers);
	ClassDB::bind_method(D_METHOD("set_stars_visibility", "visibility"), &WeatherPreset::set_stars_visibility);
	ClassDB::bind_method(D_METHOD("get_stars_visibility"), &WeatherPreset::get_stars_visibility);
	ClassDB::bind_method(D_METHOD("set_fog_depth_range", "range"), &WeatherPreset::set_fog_depth_range);
	ClassDB::bind_method(D_METHOD("get_fog_depth_range"), &WeatherPreset::get_fog_depth_range);
	ClassDB::bind_method(D_METHOD("set_fog_depth_opacity", "opacity"), &WeatherPreset::set_fog_depth_opacity);
	ClassDB::bind_method(D_METHOD("get_fog_depth_opacity"), &WeatherPreset::get_fog_depth_opacity);
	ClassDB::bind_method(D_METHOD("set_outdoor_fog_day", "fog"), &WeatherPreset::set_outdoor_fog_day);
	ClassDB::bind_method(D_METHOD("get_outdoor_fog_day"), &WeatherPreset::get_outdoor_fog_day);
	ClassDB::bind_method(D_METHOD("set_outdoor_fog_night", "fog"), &WeatherPreset::set_outdoor_fog_night);
	ClassDB::bind_method(D_METHOD("get_outdoor_fog_night"), &WeatherPreset::get_outdoor_fog_night);
	ClassDB::bind_method(D_METHOD("set_rain_intensity", "intensity"), &WeatherPreset::set_rain_intensity);
	ClassDB::bind_method(D_METHOD("get_rain_intensity"), &WeatherPreset::get_rain_intensity);
	ClassDB::bind_method(D_METHOD("set_snow_intensity", "intensity"), &WeatherPreset::set_snow_intensity);
	ClassDB::bind_method(D_METHOD("get_snow_intensity"), &WeatherPreset::get_snow_intensity);
	ClassDB::bind_method(D_METHOD("set_thunder_intensity", "intensity"), &WeatherPreset::set_thunder_intensity);
	ClassDB::bind_method(D_METHOD("get_thunder_intensity"), &WeatherPreset::get_thunder_intensity);
	ClassDB::bind_method(D_METHOD("set_precipitation_wind", "wind"), &WeatherPreset::set_precipitation_wind);
	ClassDB::bind_method(D_METHOD("get_precipitation_wind"), &WeatherPreset::get_precipitation_wind);
	ClassDB::bind_method(D_METHOD("set_rain_fall_speed", "speed"), &WeatherPreset::set_rain_fall_speed);
	ClassDB::bind_method(D_METHOD("get_rain_fall_speed"), &WeatherPreset::get_rain_fall_speed);
	ClassDB::bind_method(D_METHOD("set_snow_fall_speed", "speed"), &WeatherPreset::set_snow_fall_speed);
	ClassDB::bind_method(D_METHOD("get_snow_fall_speed"), &WeatherPreset::get_snow_fall_speed);
	ClassDB::bind_method(D_METHOD("set_precipitation_use_incoming_wind_direction", "enabled"), &WeatherPreset::set_precipitation_use_incoming_wind_direction);
	ClassDB::bind_method(D_METHOD("is_precipitation_using_incoming_wind_direction"), &WeatherPreset::is_precipitation_using_incoming_wind_direction);
	ClassDB::bind_method(D_METHOD("set_precipitation_wind_direction_variation", "degrees"), &WeatherPreset::set_precipitation_wind_direction_variation);
	ClassDB::bind_method(D_METHOD("get_precipitation_wind_direction_variation"), &WeatherPreset::get_precipitation_wind_direction_variation);
	ClassDB::bind_method(D_METHOD("set_precipitation_fade_in_start", "progress"), &WeatherPreset::set_precipitation_fade_in_start);
	ClassDB::bind_method(D_METHOD("get_precipitation_fade_in_start"), &WeatherPreset::get_precipitation_fade_in_start);
	ClassDB::bind_method(D_METHOD("set_precipitation_fade_out_end", "progress"), &WeatherPreset::set_precipitation_fade_out_end);
	ClassDB::bind_method(D_METHOD("get_precipitation_fade_out_end"), &WeatherPreset::get_precipitation_fade_out_end);

	ADD_GROUP("Sky", "sky_");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "sky_top", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_sky_top", "get_sky_top");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "sky_lower", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_sky_lower", "get_sky_lower");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "sky_horizon", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_sky_horizon", "get_sky_horizon");

	ADD_GROUP("Sun", "sun_");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "sun_color", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_sun_color", "get_sun_color");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "sun_energy", PROPERTY_HINT_RESOURCE_TYPE, "Curve"), "set_sun_energy", "get_sun_energy");

	ADD_GROUP("Celestial", "");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "sun_disc_color", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_sun_disc_color", "get_sun_disc_color");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "sun_glare_color", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_sun_glare_color", "get_sun_glare_color");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sun_glare_strength", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_sun_glare_strength", "get_sun_glare_strength");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "stars_color", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_stars_color", "get_stars_color");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "stars_visibility", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_stars_visibility", "get_stars_visibility");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "moon_color", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_moon_color", "get_moon_color");

	ADD_GROUP("World Lighting", "world_light_");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "world_light_color", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_world_light_color", "get_world_light_color");

	ADD_GROUP("Night Lighting", "night_");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "night_key_color", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_night_key_color", "get_night_key_color");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "night_key_energy", PROPERTY_HINT_RESOURCE_TYPE, "Curve"), "set_night_key_energy", "get_night_key_energy");

	ADD_GROUP("Ambient Light", "ambient_");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "ambient_color", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_ambient_color", "get_ambient_color");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "ambient_energy", PROPERTY_HINT_RESOURCE_TYPE, "Curve"), "set_ambient_energy", "get_ambient_energy");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "ambient_directional_tracks", PROPERTY_HINT_ARRAY_TYPE, "Gradient"), "set_ambient_directional_tracks", "get_ambient_directional_tracks");

	ADD_GROUP("Fog", "fog_");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "fog_color", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_fog_color", "get_fog_color");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "fog_far_color", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_fog_far_color", "get_fog_far_color");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "fog_density", PROPERTY_HINT_RESOURCE_TYPE, "Curve"), "set_fog_density", "get_fog_density");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "fog_depth_range", PROPERTY_HINT_RANGE, "0,20000,1,or_greater,suffix:m"), "set_fog_depth_range", "get_fog_depth_range");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "fog_depth_opacity", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_fog_depth_opacity", "get_fog_depth_opacity");

	ADD_GROUP("Outdoor Fog", "outdoor_fog_");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR4, "outdoor_fog_day"), "set_outdoor_fog_day", "get_outdoor_fog_day");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR4, "outdoor_fog_night"), "set_outdoor_fog_night", "get_outdoor_fog_night");

	ADD_GROUP("Image Space", "image_space_");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "image_space_contrast", PROPERTY_HINT_RESOURCE_TYPE, "Curve"), "set_image_space_contrast", "get_image_space_contrast");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "image_space_exposure", PROPERTY_HINT_RESOURCE_TYPE, "Curve"), "set_image_space_exposure", "get_image_space_exposure");

	ADD_GROUP("", "");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "water_color_multiplier", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_water_color_multiplier", "get_water_color_multiplier");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "cloud_layers", PROPERTY_HINT_ARRAY_TYPE, "WeatherCloudLayer"), "set_cloud_layers", "get_cloud_layers");

	ADD_GROUP("Precipitation", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "rain_intensity", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_rain_intensity", "get_rain_intensity");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "snow_intensity", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_snow_intensity", "get_snow_intensity");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "thunder_intensity", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_thunder_intensity", "get_thunder_intensity");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "precipitation_wind", PROPERTY_HINT_RANGE, "-40,40,0.1,suffix:m/s"), "set_precipitation_wind", "get_precipitation_wind");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "rain_fall_speed", PROPERTY_HINT_RANGE, "0.01,40,0.01,or_greater,suffix:m/s"), "set_rain_fall_speed", "get_rain_fall_speed");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "snow_fall_speed", PROPERTY_HINT_RANGE, "0.01,40,0.01,or_greater,suffix:m/s"), "set_snow_fall_speed", "get_snow_fall_speed");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "precipitation_use_incoming_wind_direction"), "set_precipitation_use_incoming_wind_direction", "is_precipitation_using_incoming_wind_direction");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "precipitation_wind_direction_variation", PROPERTY_HINT_RANGE, "0,90,0.01,degrees"), "set_precipitation_wind_direction_variation", "get_precipitation_wind_direction_variation");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "precipitation_fade_in_start", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_precipitation_fade_in_start", "get_precipitation_fade_in_start");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "precipitation_fade_out_end", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_precipitation_fade_out_end", "get_precipitation_fade_out_end");
}

bool WeatherPreset::_uses_track(const Resource *p_track) const {
	if (sky_top.ptr() == p_track || sky_lower.ptr() == p_track || sky_horizon.ptr() == p_track || sun_color.ptr() == p_track ||
			world_light_color.ptr() == p_track || sun_disc_color.ptr() == p_track || sun_glare_color.ptr() == p_track || stars_color.ptr() == p_track || moon_color.ptr() == p_track ||
			ambient_color.ptr() == p_track || fog_color.ptr() == p_track || fog_far_color.ptr() == p_track ||
			sun_energy.ptr() == p_track || ambient_energy.ptr() == p_track || fog_density.ptr() == p_track ||
			night_key_color.ptr() == p_track || night_key_energy.ptr() == p_track ||
			water_color_multiplier.ptr() == p_track || image_space_contrast.ptr() == p_track || image_space_exposure.ptr() == p_track) {
		return true;
	}
	for (int i = 0; i < ambient_directional_tracks.size(); ++i) {
		if (Ref<Gradient>(ambient_directional_tracks[i]).ptr() == p_track) {
			return true;
		}
	}
	return false;
}

template <typename Track>
void WeatherPreset::_set_track(Ref<Track> &r_track, const Ref<Track> &p_track) {
	if (r_track == p_track) {
		return;
	}

	// A track can be shared by several properties of this preset.
	const Callable relay = callable_mp(static_cast<Resource *>(this), &Resource::emit_changed);
	const Ref<Track> previous = r_track;
	const bool already_connected = p_track.is_valid() && _uses_track(p_track.ptr());
	r_track = p_track;
	if (previous.is_valid() && !_uses_track(previous.ptr())) {
		previous->disconnect_changed(relay);
	}
	if (r_track.is_valid() && !already_connected) {
		r_track->connect_changed(relay);
	}
	emit_changed();
}

void WeatherPreset::set_sky_top(const Ref<Gradient> &p_track) {
	_set_track(sky_top, p_track);
}

void WeatherPreset::set_sky_lower(const Ref<Gradient> &p_track) {
	_set_track(sky_lower, p_track);
}

void WeatherPreset::set_sky_horizon(const Ref<Gradient> &p_track) {
	_set_track(sky_horizon, p_track);
}

void WeatherPreset::set_sun_color(const Ref<Gradient> &p_track) {
	_set_track(sun_color, p_track);
}

void WeatherPreset::set_world_light_color(const Ref<Gradient> &p_track) {
	_set_track(world_light_color, p_track);
}

void WeatherPreset::set_sun_disc_color(const Ref<Gradient> &p_track) {
	_set_track(sun_disc_color, p_track);
}

void WeatherPreset::set_sun_glare_color(const Ref<Gradient> &p_track) {
	_set_track(sun_glare_color, p_track);
}

void WeatherPreset::set_stars_color(const Ref<Gradient> &p_track) {
	_set_track(stars_color, p_track);
}

void WeatherPreset::set_moon_color(const Ref<Gradient> &p_track) {
	_set_track(moon_color, p_track);
}

void WeatherPreset::set_sun_glare_strength(real_t p_strength) {
	ERR_FAIL_COND(!Math::is_finite(p_strength));
	const real_t strength = CLAMP(p_strength, 0.0, 1.0);
	if (sun_glare_strength != strength) {
		sun_glare_strength = strength;
		emit_changed();
	}
}

void WeatherPreset::set_ambient_color(const Ref<Gradient> &p_track) {
	_set_track(ambient_color, p_track);
}

void WeatherPreset::set_fog_color(const Ref<Gradient> &p_track) {
	_set_track(fog_color, p_track);
}

void WeatherPreset::set_fog_far_color(const Ref<Gradient> &p_track) {
	_set_track(fog_far_color, p_track);
}

void WeatherPreset::set_sun_energy(const Ref<Curve> &p_track) {
	_set_track(sun_energy, p_track);
}

void WeatherPreset::set_ambient_energy(const Ref<Curve> &p_track) {
	_set_track(ambient_energy, p_track);
}

void WeatherPreset::set_fog_density(const Ref<Curve> &p_track) {
	_set_track(fog_density, p_track);
}

void WeatherPreset::set_night_key_color(const Ref<Gradient> &p_track) {
	_set_track(night_key_color, p_track);
}

void WeatherPreset::set_night_key_energy(const Ref<Curve> &p_track) {
	_set_track(night_key_energy, p_track);
}

void WeatherPreset::set_water_color_multiplier(const Ref<Gradient> &p_track) {
	_set_track(water_color_multiplier, p_track);
}

void WeatherPreset::set_image_space_contrast(const Ref<Curve> &p_track) {
	_set_track(image_space_contrast, p_track);
}

void WeatherPreset::set_image_space_exposure(const Ref<Curve> &p_track) {
	_set_track(image_space_exposure, p_track);
}

void WeatherPreset::set_ambient_directional_tracks(const TypedArray<Gradient> &p_tracks) {
	const Callable relay = callable_mp(static_cast<Resource *>(this), &Resource::emit_changed);
	const TypedArray<Gradient> previous = ambient_directional_tracks;
	ambient_directional_tracks = p_tracks.duplicate();
	for (int i = 0; i < previous.size(); ++i) {
		const Ref<Gradient> track = previous[i];
		if (track.is_valid() && !_uses_track(track.ptr()) && track->is_connected(CoreStringName(changed), relay)) {
			track->disconnect_changed(relay);
		}
	}
	for (int i = 0; i < ambient_directional_tracks.size(); ++i) {
		const Ref<Gradient> track = ambient_directional_tracks[i];
		if (track.is_valid() && !track->is_connected(CoreStringName(changed), relay)) {
			track->connect_changed(relay);
		}
	}
	emit_changed();
}

void WeatherPreset::set_cloud_layers(const TypedArray<WeatherCloudLayer> &p_layers) {
	const Callable relay = callable_mp(static_cast<Resource *>(this), &Resource::emit_changed);
	for (int i = 0; i < cloud_layers.size(); ++i) {
		const Ref<WeatherCloudLayer> layer = cloud_layers[i];
		if (layer.is_valid() && layer->is_connected(CoreStringName(changed), relay)) {
			layer->disconnect_changed(relay);
		}
	}
	cloud_layers = p_layers.duplicate();
	for (int i = 0; i < cloud_layers.size(); ++i) {
		const Ref<WeatherCloudLayer> layer = cloud_layers[i];
		if (layer.is_valid() && !layer->is_connected(CoreStringName(changed), relay)) {
			layer->connect_changed(relay);
		}
	}
	emit_changed();
}

void WeatherPreset::set_fog_depth_range(const Vector2 &p_range) {
	ERR_FAIL_COND(!p_range.is_finite());
	fog_depth_range = p_range.y > 0.0 ? Vector2(MAX(p_range.x, 0.0), MAX(p_range.y, MAX(p_range.x, 0.0) + 1.0)) : Vector2();
	emit_changed();
}

void WeatherPreset::set_stars_visibility(real_t p_visibility) {
	ERR_FAIL_COND(!Math::is_finite(p_visibility));
	stars_visibility = CLAMP(p_visibility, 0.0, 1.0);
	emit_changed();
}

void WeatherPreset::set_fog_depth_opacity(real_t p_opacity) {
	ERR_FAIL_COND(!Math::is_finite(p_opacity));
	fog_depth_opacity = CLAMP(p_opacity, 0.0, 1.0);
	emit_changed();
}

void WeatherPreset::set_outdoor_fog_day(const Vector4 &p_fog) {
	ERR_FAIL_COND_MSG(!is_valid_outdoor_fog(p_fog), "Outdoor fog needs finite values, ordered nonnegative distances, positive power, and an opacity cap between 0 and 1. Set Far to zero to leave the day profile unset.");
	outdoor_fog_day = p_fog;
	emit_changed();
}

void WeatherPreset::set_outdoor_fog_night(const Vector4 &p_fog) {
	ERR_FAIL_COND_MSG(!is_valid_outdoor_fog(p_fog), "Outdoor fog needs finite values, ordered nonnegative distances, positive power, and an opacity cap between 0 and 1. Set Far to zero to leave the night profile unset.");
	outdoor_fog_night = p_fog;
	emit_changed();
}

void WeatherPreset::set_rain_intensity(real_t p_intensity) {
	ERR_FAIL_COND(!Math::is_finite(p_intensity));
	rain_intensity = CLAMP(p_intensity, 0.0, 1.0);
	emit_changed();
}

void WeatherPreset::set_snow_intensity(real_t p_intensity) {
	ERR_FAIL_COND(!Math::is_finite(p_intensity));
	snow_intensity = CLAMP(p_intensity, 0.0, 1.0);
	emit_changed();
}

void WeatherPreset::set_thunder_intensity(real_t p_intensity) {
	ERR_FAIL_COND(!Math::is_finite(p_intensity));
	thunder_intensity = CLAMP(p_intensity, 0.0, 1.0);
	emit_changed();
}

void WeatherPreset::set_precipitation_wind(const Vector2 &p_wind) {
	ERR_FAIL_COND(!p_wind.is_finite());
	precipitation_wind = p_wind;
	emit_changed();
}

void WeatherPreset::set_rain_fall_speed(real_t p_speed) {
	ERR_FAIL_COND(!Math::is_finite(p_speed));
	rain_fall_speed = MAX(real_t(0.01), p_speed);
	emit_changed();
}

void WeatherPreset::set_snow_fall_speed(real_t p_speed) {
	ERR_FAIL_COND(!Math::is_finite(p_speed));
	snow_fall_speed = MAX(real_t(0.01), p_speed);
	emit_changed();
}

void WeatherPreset::set_precipitation_use_incoming_wind_direction(bool p_enabled) {
	precipitation_use_incoming_wind_direction = p_enabled;
	emit_changed();
}

void WeatherPreset::set_precipitation_wind_direction_variation(real_t p_degrees) {
	ERR_FAIL_COND(!Math::is_finite(p_degrees));
	precipitation_wind_direction_variation = CLAMP(p_degrees, 0.0, 90.0);
	emit_changed();
}

void WeatherPreset::set_precipitation_fade_in_start(real_t p_progress) {
	ERR_FAIL_COND(!Math::is_finite(p_progress));
	precipitation_fade_in_start = CLAMP(p_progress, 0.0, 1.0);
	emit_changed();
}

void WeatherPreset::set_precipitation_fade_out_end(real_t p_progress) {
	ERR_FAIL_COND(!Math::is_finite(p_progress));
	precipitation_fade_out_end = CLAMP(p_progress, 0.0, 1.0);
	emit_changed();
}

WeatherPreset::Sample WeatherPreset::sample(real_t p_day_phase) const {
	const real_t phase = Math::is_finite(p_day_phase) ? Math::fposmod(p_day_phase, real_t(1.0)) : real_t(0.0);
	const real_t sun_height = Math::sin((phase - 0.25) * Math::TAU);
	const real_t daylight = Math::smoothstep(real_t(-0.12), real_t(0.35), sun_height);
	const real_t twilight = 1.0 - Math::smoothstep(real_t(0.0), real_t(0.24), Math::abs(sun_height));
	const Color night_sky(0.014, 0.024, 0.055);
	const Color night_horizon(0.04, 0.055, 0.087);
	const Color night_ambient(0.28, 0.37, 0.52);
	const Color twilight_horizon(0.44, 0.26, 0.26);
	const Color twilight_sun(1.0, 0.61, 0.42);
	Sample value;
	const Color fallback_horizon = night_horizon.lerp(value.sky_horizon, daylight).lerp(twilight_horizon, twilight);
	value.sky_top = sample_color(sky_top, phase, night_sky.lerp(value.sky_top, daylight));
	value.sky_horizon = sample_color(sky_horizon, phase, fallback_horizon);
	value.sky_lower = sample_color(sky_lower, phase, value.sky_top.lerp(value.sky_horizon, 0.52f));
	value.sun_color = sample_color(sun_color, phase, value.sun_color.lerp(twilight_sun, twilight));
	value.world_light_color = sample_color(world_light_color, phase, value.world_light_color);
	value.sun_disc_color = sample_color(sun_disc_color, phase, value.sun_color);
	value.sun_glare_color = sample_color(sun_glare_color, phase, value.sun_glare_color);
	value.stars_color = sample_color(stars_color, phase, value.stars_color);
	value.moon_color = sample_color(moon_color, phase, value.moon_color);
	value.sun_glare_strength = sun_glare_strength;
	value.ambient_color = sample_color(ambient_color, phase, night_ambient.lerp(value.ambient_color, daylight));
	value.fog_color = sample_color(fog_color, phase, fallback_horizon);
	value.fog_far_color = sample_color(fog_far_color, phase, value.fog_color);
	value.sun_energy = sample_value(sun_energy, phase, MAX(real_t(0.0), sun_height));
	value.ambient_energy = sample_value(ambient_energy, phase, Math::lerp(real_t(0.09), value.ambient_energy, daylight));
	value.fog_density = sample_value(fog_density, phase, Math::lerp(real_t(0.0004), value.fog_density, daylight));
	value.night_key_color = sample_color(night_key_color, phase, value.night_key_color);
	value.night_key_energy = sample_value(night_key_energy, phase, value.night_key_energy);
	value.water_color_multiplier = sample_color(water_color_multiplier, phase, value.water_color_multiplier);
	value.image_space_contrast = sample_value(image_space_contrast, phase, value.image_space_contrast);
	value.image_space_exposure = sample_value(image_space_exposure, phase, value.image_space_exposure);

	// Order follows signed world axes: +X, -X, +Y, -Y, +Z, -Z.
	constexpr float ambient_weights[6] = { 0.96, 0.83, 1.3, 0.52, 0.88, 1.02 };
	for (int i = 0; i < 6; ++i) {
		const Ref<Gradient> track = i < ambient_directional_tracks.size() ? Ref<Gradient>(ambient_directional_tracks[i]) : Ref<Gradient>();
		const Color tint = sample_color(track, phase, value.ambient_color);
		const float energy = value.ambient_energy * (track.is_valid() ? 1.0f : ambient_weights[i]);
		Color radiance = tint.srgb_to_linear() * energy;
		radiance.a = 1.0;
		value.ambient_directions[i] = radiance.linear_to_srgb();
	}
	return value;
}

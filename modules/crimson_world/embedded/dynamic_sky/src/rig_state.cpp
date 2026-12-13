#include "sky_rig.hpp"

#include "celestial.hpp"
#include "climate_resources.hpp"
#include "live_weather.hpp"
#include "radial.hpp"
#include "weather_snapshot.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/math.hpp>
#include <cmath>

namespace dynamic_sky {

using namespace godot;

namespace {

using Channels = TypedDictionary<StringName, Variant>;

constexpr int SKY_ATMOSPHERE = 0;
constexpr int SIMPLIFIED_COLOR = 1;
constexpr int REAL_SECONDS = 0;
constexpr int SIMULATED_HOUR = 1;
constexpr int SIMULATED_DAY = 2;
constexpr auto RADIAL_STORM_SCENE = "res://addons/dynamic_sky/weather/radial_storm.tscn";

} // namespace

void SkyRigNative::set_weather(const Ref<Resource> &profile, double seconds) {
	auto *weather = get_weather_simulation();
	if (!weather || profile.is_null() || play_weather_locked) {
		return;
	}
	if (seconds > 0.0 && is_node_ready() && !Engine::get_singleton()->is_editor_hint()) {
		if (weather->get_current().is_empty()) {
			weather->apply(call("_starting_profile"));
		}
		weather->blend_to(profile, seconds);
		return;
	}
	weather->apply(profile);
	if (!is_node_ready()) {
		set("start_weather", profile);
		return;
	}
	refresh_view_weather();
	update_sky(false);
	apply_weather_effects(0.0);
	emit_signal("weather_transition_finished", profile);
}

Channels SkyRigNative::get_weather_state() {
	const auto *weather = get_weather_simulation();
	if (weather && !weather->get_current().is_empty()) {
		return weather->get_current().duplicate();
	}
	const Ref<Resource> starting_profile = call("_starting_profile");
	return starting_profile.is_valid() ? Channels(Dictionary(starting_profile->call("sample"))) : Channels();
}

Channels SkyRigNative::get_weather_at(Vector3 position) {
	auto *weather = get_weather_simulation();
	if (!is_inside_tree() || !weather || weather->get_current().is_empty()) {
		return get_weather_state();
	}
	weather->collect_zones(get_world_3d(), get_tree());
	return weather->sample_at(position, uses_radial_cloud_field(), false, false).duplicate();
}

double SkyRigNative::get_temperature_at(Vector3 position) {
	return get_clear_temperature() + double(get_weather_at(position).get(StringName("temperature_offset"), 0.0));
}

int64_t SkyRigNative::cloud_mode() {
	sync_environment_resources();
	const Ref<ShaderMaterial> material = get("_sky_material");
	const Variant mode = material.is_valid() ? material->get_shader_parameter("cloud_mode") : Variant();
	return mode.get_type() == Variant::NIL ? VOLUMETRIC : int64_t(mode);
}

int64_t SkyRigNative::color_mode() {
	sync_environment_resources();
	const Ref<ShaderMaterial> material = get("_sky_material");
	const Variant mode = material.is_valid() ? material->get_shader_parameter("sky_color_mode") : Variant();
	return mode.get_type() == Variant::NIL ? SKY_ATMOSPHERE : int64_t(mode);
}

bool SkyRigNative::space_mode() {
	if (cloud_mode() == SPACE) {
		return true;
	}
	const Ref<ShaderMaterial> material = get("_sky_material");
	return material.is_valid() && material->get_shader_parameter("celestial_mode") == Variant(1);
}

void SkyRigNative::set_cloud_mode(int64_t mode) {
	if (mode < VOLUMETRIC || mode > SPACE) {
		return;
	}
	if (int64_t(get("cloud_mode")) != mode) {
		set("cloud_mode", mode);
		return;
	}
	sync_environment_resources();
	const Ref<ShaderMaterial> material = get("_sky_material");
	if (material.is_valid()) {
		set_sky_parameter("cloud_mode", mode);
		apply_sky();
		apply_weather_effects(0.0);
	}
}

void SkyRigNative::set_color_mode(int64_t mode) {
	if (mode < SKY_ATMOSPHERE || mode > SIMPLIFIED_COLOR) {
		return;
	}
	if (int64_t(get("color_mode")) != mode) {
		set("color_mode", mode);
		return;
	}
	sync_environment_resources();
	const Ref<ShaderMaterial> material = get("_sky_material");
	if (material.is_valid()) {
		set_sky_parameter("sky_color_mode", mode);
		apply_sky();
	}
}

void SkyRigNative::set_volumetric_quality(int64_t quality) {
	if (quality >= 0 && quality <= 1) {
		set("volumetric_quality", quality);
	}
}

Ref<Resource> SkyRigNative::capture_native_state() {
	Ref<DynamicSkySnapshot> snapshot;
	snapshot.instantiate();
	snapshot->set("time_of_day", get("time_of_day"));
	snapshot->set("day_offset", get_calendar_day_offset());
	snapshot->set("day_length_seconds", get("day_length_seconds"));
	snapshot->set("use_system_time", get("use_system_time"));
	snapshot->set("cloud_offset", Vector2(get("_cloud_offset_x"), get("_cloud_offset_z")));
	snapshot->set("cloud_motion_seconds", get("_cloud_motion_seconds"));
	snapshot->set("wisp_motion", get("_wisp_motion"));
	snapshot->set("cloud_clock_hours", absolute_hour() - double(get("_cloud_clock_origin")));
	snapshot->set("cloud_startup_offsets", get("_cloud_startup_offsets"));
	snapshot->set("wind_phase", get_wind_phase());
	snapshot->set("wind_direction_elapsed_seconds", get_wind_direction_elapsed());
	snapshot->set("rainbow_moisture", get("_rainbow_moisture"));
	snapshot->set("cloud_mode", cloud_mode());
	snapshot->set("color_mode", color_mode());
	const Ref<ShaderMaterial> material = get("_sky_material");
	if (material.is_valid()) {
		const Variant quality = material->get_shader_parameter("volumetric_quality");
		if (quality.get_type() != Variant::NIL) {
			snapshot->set("volumetric_quality", int(quality));
		}
	}
	if (const auto *weather = get_weather_simulation()) {
		weather->capture_into(snapshot);
	}
	const Ref<Resource> current = snapshot->get("current_weather");
	if (current.is_null()) {
		const Ref<Resource> starting_profile = call("_starting_profile");
		if (starting_profile.is_valid()) {
			snapshot->set("current_weather", starting_profile->duplicate());
		}
	}
	return snapshot;
}

bool SkyRigNative::restore_state(const Ref<Resource> &snapshot) {
	sync_environment_resources();
	const Ref<ShaderMaterial> material = get("_sky_material");
	auto *weather = get_weather_simulation();
	if (snapshot.is_null() || material.is_null() || !weather || !is_node_ready()) {
		return false;
	}
	const double time_of_day = snapshot->get("time_of_day");
	const double wind_phase = snapshot->get("wind_phase");
	const double day_length = snapshot->get("day_length_seconds");
	const Vector2 offset = snapshot->get("cloud_offset");
	const double motion = snapshot->get("cloud_motion_seconds");
	const Vector3 wisp = snapshot->get("wisp_motion");
	const double clock_hours = snapshot->get("cloud_clock_hours");
	const Vector3 startup_offsets = snapshot->get("cloud_startup_offsets");
	const double rainbow = snapshot->get("rainbow_moisture");
	const int64_t cloud = snapshot->get("cloud_mode");
	const int64_t color = snapshot->get("color_mode");
	const int64_t quality = snapshot->get("volumetric_quality");
	double wind_direction_elapsed = snapshot->get("wind_direction_elapsed_seconds");
	if (!std::isfinite(time_of_day) || !std::isfinite(wind_phase) || !std::isfinite(wind_direction_elapsed) ||
			!std::isfinite(day_length) || day_length < 0.0 || !offset.is_finite() || !std::isfinite(motion) || motion < 0.0 ||
			!wisp.is_finite() || !std::isfinite(clock_hours) || !startup_offsets.is_finite() || !std::isfinite(rainbow) ||
			rainbow < 0.0 || rainbow > 2.0 || cloud < VOLUMETRIC || cloud > SPACE || color < SKY_ATMOSPHERE ||
			color > SIMPLIFIED_COLOR || quality < 0 || quality > 1 || !weather->restore_from(snapshot)) {
		return false;
	}
	const int64_t day = snapshot->get("day_offset");
	set("_calendar_day_offset", day);
	set("day_length_seconds", day_length);
	set("use_system_time", snapshot->get("use_system_time"));
	set("_cloud_offset_x", offset.x);
	set("_cloud_offset_z", offset.y);
	set("_cloud_motion_seconds", motion);
	set("_wisp_motion", wisp);
	set("_cloud_clock_origin", double(day) * 24.0 + Math::fposmod(time_of_day, 24.0) - clock_hours);
	set("_cloud_startup_offsets", startup_offsets);
	set("_wind_phase", wind_phase);
	if (wind_direction_elapsed < 0.0) {
		const auto wind = get_wind_settings();
		wind_direction_elapsed = wind.is_valid() ? wind_phase * double(wind->get("gust_period_seconds")) : 0.0;
	}
	set("_wind_direction_elapsed", wind_direction_elapsed);
	set("_rainbow_moisture", rainbow);
	set("_flash_remaining", 0.0);
	set("_lightning_budget", 0.0);
	set("cloud_mode", cloud);
	set("color_mode", color);
	set_volumetric_quality(quality);
	Object *strikes = get("_strikes");
	if (strikes && !Engine::get_singleton()->is_editor_hint()) {
		strikes->call("clear_flash");
	}
	set("_advancing_clock", true);
	set("time_of_day", time_of_day);
	set("_advancing_clock", false);
	reset_sky_clock();
	synchronize_monthly_schedule();
	refresh_view_weather();
	update_sky(false);
	apply_weather_effects(0.0);
	return true;
}

int64_t SkyRigNative::get_calendar_day_offset() const {
	return get("_calendar_day_offset");
}

void SkyRigNative::set_calendar_day_offset(int64_t day) {
	set("_calendar_day_offset", day);
	celestial_changed();
}

Vector3 SkyRigNative::simple_sun_direction(double hour) {
	const auto *clock = get_sky_clock();
	const double solar_hour = clock ? clock->simple_sun_hour(hour, get_native_clock_settings()) : hour;
	const double angle = (solar_hour - 12.0) * Math::TAU / 24.0;
	const double inclination = Math::deg_to_rad(double(get("latitude")));
	const double noon = std::cos(angle);
	return Vector3(-std::sin(angle), noon * std::cos(inclination), noon * std::sin(inclination)).
			rotated(Vector3(0, 1, 0), Math::deg_to_rad(double(get("north_rotation"))));
}

Dictionary SkyRigNative::get_astronomy_sample() {
	Dictionary state = get("_astronomy_state");
	if (state.is_empty()) {
		const Ref<Resource> astronomy = get("astronomy");
		if (astronomy.is_valid()) {
			state = astronomy->call("sample", get("time_of_day"), get("latitude"), get("north_rotation"), get_calendar_day_offset());
			set("_astronomy_state", state);
		}
	}
	return state;
}

Vector3 SkyRigNative::base_sun_direction() {
	const Dictionary sample = get_astronomy_sample();
	return sample.is_empty() ? simple_sun_direction(get("time_of_day")) : Vector3(sample[StringName("sun_direction")]);
}

Vector3 SkyRigNative::resolve_sun_direction(Vector3 direction) {
	const Ref<Resource> celestial = get("celestial_settings");
	return celestial.is_valid() ? Vector3(celestial->call("resolve_sun_direction", direction)) : direction;
}

Vector3 SkyRigNative::get_sun_direction() {
	return resolve_sun_direction(base_sun_direction());
}

Vector3 SkyRigNative::get_moon_direction() {
	const Dictionary state = get_astronomy_sample();
	const bool simple_moon = state.is_empty();
	const Vector3 base = simple_moon ? simple_sun_direction(double(get("time_of_day")) - get_simple_lunar_phase() * 24.0) :
			Vector3(state[StringName("moon_direction")]);
	const Ref<Resource> celestial = get("celestial_settings");
	if (celestial.is_valid()) {
		return celestial->call("resolve_moon_direction", base, get_sun_direction(), get("latitude"), get("north_rotation"), simple_moon);
	}
	return base;
}

double SkyRigNative::get_moon_phase() {
	const Dictionary state = get_astronomy_sample();
	const double phase = state.is_empty() ? get_simple_lunar_phase() : double(state[StringName("moon_phase")]);
	const Ref<Resource> celestial = get("celestial_settings");
	return celestial.is_valid() ? double(celestial->call("resolve_moon_phase", phase)) : phase;
}

SkyClockNative *SkyRigNative::get_sky_clock() const {
	return Object::cast_to<SkyClockNative>(get("_clock"));
}

SkyRadialStormSchedulerNative *SkyRigNative::get_radial_storm_scheduler() const {
	return Object::cast_to<SkyRadialStormSchedulerNative>(get("_radial_storm_scheduler"));
}

Ref<DynamicSkyAstronomy> SkyRigNative::get_native_astronomy() const {
	return get("astronomy");
}

Ref<DynamicSkyClockSettings> SkyRigNative::get_native_clock_settings() const {
	return get("clock_settings");
}

Dictionary SkyRigNative::sample_system_clock() {
	auto *clock = get_sky_clock();
	return clock ? clock->system_sample(get_native_astronomy(), Math::NaN, Math::NaN) : Dictionary();
}

void SkyRigNative::reset_sky_clock() {
	if (auto *clock = get_sky_clock()) {
		clock->reset(get_calendar_day_offset(), get("time_of_day"), get_native_astronomy(), bool(get("use_system_time")));
	}
}

void SkyRigNative::synchronize_system_time() {
	const Dictionary sample = sample_system_clock();
	if (sample.is_empty()) {
		return;
	}
	set("_advancing_clock", true);
	set("_calendar_day_offset", sample[StringName("day_offset")]);
	set("time_of_day", sample[StringName("hour")]);
	set("_advancing_clock", false);
	redraw_authored_sky();
}

double SkyRigNative::absolute_hour() const {
	return double(get_calendar_day_offset()) * 24.0 + double(get("time_of_day"));
}

bool SkyRigNative::uses_separate_day_night_schedule() const {
	const Ref<Resource> astronomy = get("astronomy");
	const Ref<Resource> settings = get("clock_settings");
	return astronomy.is_null() && settings.is_valid() && bool(settings->get("enabled")) &&
			!Math::is_zero_approx(Math::fposmod(double(settings->get("dusk_hour")) - double(settings->get("dawn_hour")), 24.0));
}

double SkyRigNative::clock_speed() const {
	const Ref<Resource> settings = get("clock_settings");
	return settings.is_valid() && bool(settings->get("enabled")) ? double(settings->get("time_speed")) : 1.0;
}

double SkyRigNative::next_clock_hour(double current_hour, double delta) {
	if (uses_separate_day_night_schedule()) {
		const auto *clock = get_sky_clock();
		return clock ? clock->advance_simulation(current_hour, delta, get_native_clock_settings()) : current_hour;
	}
	const double day_length = get("day_length_seconds");
	return day_length > 0.0 ? current_hour + delta * clock_speed() * 24.0 / day_length : current_hour;
}

double SkyRigNative::sun_height_at(double hour) {
	const double local_hour = Math::fposmod(hour, 24.0);
	const Ref<Resource> astronomy = get("astronomy");
	Vector3 direction;
	if (astronomy.is_valid()) {
		const Dictionary sample = astronomy->call("sample", local_hour, get("latitude"), get("north_rotation"), int64_t(std::floor(hour / 24.0)));
		direction = sample[StringName("sun_direction")];
	} else {
		direction = simple_sun_direction(local_hour);
	}
	return resolve_sun_direction(direction).y;
}

void SkyRigNative::dispatch_clock_events(const Array &events) {
	for (const Variant &entry : events) {
		const Dictionary event = entry;
		const StringName type = event[StringName("type")];
		const auto day = event.get(StringName("day_offset"), 0);
		if (type == StringName("hourly")) {
			emit_signal("civil_hour_changed", int64_t(std::round(double(event[StringName("hour")]))), day);
		} else if (type == StringName("date_changed")) {
			emit_signal("civil_date_changed", event[StringName("date")]);
		} else if (type == StringName("sunrise") || type == StringName("sunset")) {
			emit_signal(type, day, event[StringName("hour")]);
		} else if (type == StringName("midnight")) {
			emit_signal(type, day);
		}
	}
}

Dictionary SkyRigNative::civil_date_at(double p_absolute_hour) {
	const double day_number = std::floor(p_absolute_hour / 24.0);
	if (!std::isfinite(day_number) || std::abs(day_number) >= double(INT64_MAX / 86'400)) {
		return {};
	}
	const int64_t day = int64_t(day_number);
	const Ref<DynamicSkyAstronomy> astronomy = get_native_astronomy();
	const Vector3i origin = astronomy.is_valid() ? Vector3i(astronomy->get_year(), astronomy->get_month(), astronomy->get_day()) : Vector3i();
	const bool wall_clock = get("use_system_time");
	if (forecast_calendar_date.is_empty() || forecast_calendar_day != day || forecast_calendar_origin != origin || forecast_calendar_wall_clock != wall_clock) {
		forecast_calendar_day = day;
		forecast_calendar_origin = origin;
		forecast_calendar_wall_clock = wall_clock;
		forecast_calendar_date = Dictionary();
		if (astronomy.is_valid()) {
			forecast_calendar_date = astronomy->get_civil_date(day);
		} else if (auto *clock = get_sky_clock()) {
			forecast_calendar_date = clock->civil_date(day);
		}
	}
	return forecast_calendar_date;
}

void SkyRigNative::synchronize_monthly_schedule() {
	scheduled_monthly_climate = 0;
	scheduled_civil_date = 0;
	scheduled_monthly_weather.unref();
	const Ref<DynamicSkyClimate> climate = get("climate");
	if (climate.is_valid() && climate->get_automatic_weather_enabled() && climate->has_monthly_forecast()) {
		const Dictionary date = civil_date_at(absolute_hour());
		scheduled_monthly_climate = climate->get_instance_id();
		scheduled_civil_date = SkyWeatherStateNative::calendar_date_key(date);
		scheduled_monthly_weather = climate->get_monthly_weather(date);
	}
}

Ref<Resource> SkyRigNative::advance_climate(double delta, double clock_step, SkyWeatherStateNative &weather) {
	const Ref<DynamicSkyClimate> climate = get("climate");
	if (climate.is_null() || !climate->get_automatic_weather_enabled()) {
		scheduled_monthly_climate = 0;
		scheduled_monthly_weather.unref();
		return {};
	}
	Ref<Resource> profile;
	bool return_to_legacy = false;
	if (climate->has_monthly_forecast()) {
		const Dictionary date = civil_date_at(absolute_hour() + clock_step);
		const int64_t day = SkyWeatherStateNative::calendar_date_key(date);
		if (scheduled_monthly_climate != climate->get_instance_id() || scheduled_civil_date != day) {
			const bool had_monthly_weather = scheduled_monthly_weather.is_valid();
			scheduled_monthly_climate = climate->get_instance_id();
			scheduled_civil_date = day;
			scheduled_monthly_weather = climate->get_monthly_weather(date);
			profile = scheduled_monthly_weather;
			return_to_legacy = had_monthly_weather && profile.is_null();
		} else if (scheduled_monthly_weather.is_valid()) {
			return {};
		}
	} else {
		return_to_legacy = scheduled_monthly_weather.is_valid();
		scheduled_monthly_climate = 0;
		scheduled_monthly_weather.unref();
	}
	const double hour = get("time_of_day");
	const double forward_step = Math::max(clock_step, 0.0);
	if (profile.is_null()) {
		if (delta <= 0.0 && !return_to_legacy) {
			return {};
		}
		const Ref<RandomNumberGenerator> rng = get("_climate_rng");
		if (!return_to_legacy) {
			switch (climate->get_schedule()) {
				case REAL_SECONDS: {
					double remaining = get("_climate_time_remaining");
					if (remaining <= 0.0) {
						remaining = climate->sample_interval(rng);
					}
					remaining -= delta;
					set("_climate_time_remaining", remaining);
					if (remaining > 0.0) {
						return {};
					}
					break;
				}
				case SIMULATED_HOUR:
					if (std::floor(hour) == std::floor(hour + forward_step)) {
						return {};
					}
					break;
				case SIMULATED_DAY:
					if (hour + forward_step < 24.0) {
						return {};
					}
					break;
			}
		}
		profile = climate->sample_weather_blended(season_weights_at(hour + (return_to_legacy ? clock_step : forward_step)), rng);
	}
	if (profile.is_null()) {
		return {};
	}
	if (scheduled_monthly_weather.is_valid() && weather.get_current_profile() == profile) {
		return {};
	}
	const double duration = climate->get_blend_seconds();
	const bool calendar_jump = (scheduled_monthly_weather.is_valid() || return_to_legacy) && clock_step < 0.0;
	if (duration > 0.0 && delta > 0.0 && !calendar_jump) {
		set_weather(profile, duration);
		return {};
	}
	// An automatic immediate change is applied with this frame's other weather updates.
	weather.apply(profile);
	return profile;
}

void SkyRigNative::advance_regional_weather(SkyWeatherStateNative &r_weather, double p_delta, double p_clock_step) {
	const double hour = absolute_hour();
	const double upcoming_hour = hour + p_clock_step;
	const double civil_hour = Math::fposmod(upcoming_hour, 24.0);
	const Ref<DynamicSkyClimate> climate = get("climate");
	const double monthly = climate.is_valid() && climate->has_monthly_forecast() ? climate->get_monthly_temperature(civil_date_at(upcoming_hour), civil_hour) : Math::NaN;
	r_weather.set_global_monthly_temperature(std::isfinite(monthly));
	if (!r_weather.has_regional_climates()) {
		return;
	}
	const Dictionary forecast_date = civil_date_at(upcoming_hour);
	const Dictionary legacy_date = get_native_astronomy().is_valid() ? forecast_date : Dictionary();
	const double latitude = get("latitude");
	const double baseline = climate.is_valid() ? climate->get_temperature_offset(climate->get_season_weights(legacy_date, civil_hour, latitude)) : 0.0;
	const double ambient = legacy_diurnal_temperature(p_clock_step == 0.0 ? get_sun_direction().y : sun_height_at(upcoming_hour));
	r_weather.advance_zone_climates(p_delta, hour, p_clock_step, legacy_date, latitude, forecast_date, ambient, baseline,
			monthly, Engine::get_singleton()->is_editor_hint());
}

Vector4 SkyRigNative::season_weights_at(double hour) {
	const Ref<Resource> climate = get("climate");
	if (climate.is_null()) {
		return Vector4(0, 1, 0, 0);
	}
	Dictionary date;
	const Ref<Resource> astronomy = get("astronomy");
	if (astronomy.is_valid()) {
		const int64_t day = get_calendar_day_offset() + int64_t(std::floor(hour / 24.0));
		date = astronomy->call("get_civil_date", day);
	}
	return climate->call("get_season_weights", date, Math::fposmod(hour, 24.0), get("latitude"));
}

Vector4 SkyRigNative::get_season_weights() {
	return season_weights_at(get("time_of_day"));
}

double SkyRigNative::legacy_diurnal_temperature(double p_sun_height) {
	const double daylight = Math::smoothstep(-0.15, 0.72, p_sun_height);
	return Math::lerp(double(get("night_temperature")), double(get("day_temperature")), daylight);
}

double SkyRigNative::get_clear_temperature() {
	const Ref<DynamicSkyClimate> climate = get("climate");
	if (climate.is_valid() && climate->has_monthly_forecast()) {
		const double monthly = climate->get_monthly_temperature(civil_date_at(absolute_hour()), get("time_of_day"));
		if (std::isfinite(monthly)) {
			return monthly;
		}
	}
	const double seasonal_offset = climate.is_valid() ? climate->get_temperature_offset(get_season_weights()) : 0.0;
	return legacy_diurnal_temperature(get_sun_direction().y) + seasonal_offset;
}

void SkyRigNative::spawn_scheduled_radial_storm(double hour) {
	const auto *weather = get_weather_simulation();
	auto *scheduler = get_radial_storm_scheduler();
	const Ref<Resource> settings = get("radial_storm_spawning");
	if (!weather || !scheduler || settings.is_null()) {
		return;
	}
	const auto *camera = get_viewport()->get_camera_3d();
	const Vector3 point = camera ? camera->get_global_position() : get_global_position();
	Vector2 wind = weather->get_current()[StringName("wind")];
	if (wind.is_zero_approx()) {
		wind = Vector2(0, 1);
	}
	const Ref<Resource> wind_settings = get_wind_settings();
	if (wind_settings.is_valid()) {
		const Vector3 steady = SkyWindNative::sample_wind(wind_settings, wind, 0.0, point, get_wind_phase(), this, get_wind_direction_elapsed());
		wind = Vector2(steady.x, steady.z);
	}
	Dictionary date;
	const Ref<Resource> astronomy = get("astronomy");
	if (astronomy.is_valid()) {
		date = astronomy->call("get_civil_date", int64_t(std::floor(hour / 24.0)));
	} else if (bool(get("use_system_time"))) {
		const Dictionary sample = sample_system_clock();
		date = sample.get(StringName("date"), Dictionary());
	}
	const int season = SkyRadialStormSchedulerNative::get_season(settings, date, Math::fposmod(hour, 24.0), get("latitude"));
	if (scheduled_radial_storm_scene.is_null()) {
		scheduled_radial_storm_scene = ResourceLoader::get_singleton()->load(RADIAL_STORM_SCENE, "PackedScene");
	}
	scheduler->spawn(this, point, wind, season, scheduled_radial_storm_scene);
}

} // namespace dynamic_sky

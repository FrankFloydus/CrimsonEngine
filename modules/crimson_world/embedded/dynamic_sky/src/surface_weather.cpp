#include "surface_weather.hpp"
#include "surface_resources.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/core/class_db.hpp>

namespace dynamic_sky {
using namespace godot;

namespace {
constexpr const char *surface_parameter = "weather_surface";
constexpr const char *surface_property = "instance_shader_parameters/weather_surface";
const Vector2 airborne_precipitation(-1, -1);
const Vector2 unit_rates(1, 1);
const Vector3 full_coverage(1, 1, 1);
} // namespace

void register_surface_weather_types() {
	ClassDB::register_internal_class<SkySurfaceStateNative>();
	ClassDB::register_internal_class<SkyMaterialWeatherBindingNative>();
}

void SkySurfaceStateNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_geometry", "geometry"), &SkySurfaceStateNative::set_geometry);
	ClassDB::bind_method(D_METHOD("get_geometry"), &SkySurfaceStateNative::get_geometry);
	ClassDB::bind_method(D_METHOD("apply_weather", "accumulation", "response", "rain", "snow", "dust", "delta", "temperature", "snow_limit", "precipitation", "dust_wash"),
			&SkySurfaceStateNative::apply_weather);
	ClassDB::bind_method(D_METHOD("show_preview", "state"), &SkySurfaceStateNative::show_preview);
	ClassDB::bind_method(D_METHOD("clear_preview"), &SkySurfaceStateNative::clear_preview);
	ClassDB::bind_static_method("SkySurfaceStateNative",
			D_METHOD("calculate", "accumulation", "rain", "snow", "dust", "delta", "temperature", "response", "snow_limit", "precipitation", "dust_wash", "rate_multipliers"),
			&SkySurfaceStateNative::calculate);
	ClassDB::bind_static_method("SkySurfaceStateNative", D_METHOD("sample_preview", "profile", "temperature", "response", "rate_multipliers"),
			&SkySurfaceStateNative::sample_preview);
	ClassDB::bind_static_method("SkySurfaceStateNative", D_METHOD("sample_rates", "response", "sun_elevation", "cloud_coverage", "wind_speed"),
			&SkySurfaceStateNative::sample_rates);
	ClassDB::bind_static_method("SkySurfaceStateNative", D_METHOD("can_preview", "geometry", "property_path", "restoring"), &SkySurfaceStateNative::can_preview);
}

void SkySurfaceStateNative::set_geometry(GeometryInstance3D *geometry) {
	const ObjectID id = geometry ? ObjectID(geometry->get_instance_id()) : ObjectID();
	if (geometry_id == id) {
		return;
	}
	if (Engine::get_singleton()->is_editor_hint()) {
		clear_preview();
	} else if (GeometryInstance3D *old = get_geometry()) {
		old->set_instance_shader_parameter(surface_parameter, Vector4());
	}
	geometry_id = id;
}

GeometryInstance3D *SkySurfaceStateNative::get_geometry() const {
	return Object::cast_to<GeometryInstance3D>(ObjectDB::get_instance(geometry_id));
}

Vector4 SkySurfaceStateNative::apply_weather(Vector3 accumulation, Object *response, double rain, double snow, double dust, double delta, double temperature,
		double snow_limit, Vector2 precipitation, double dust_wash) {
	const Vector4 state = calculate(accumulation, rain, snow, dust, delta, temperature, response, snow_limit, precipitation, dust_wash, unit_rates);
	GeometryInstance3D *geometry = get_geometry();
	if (geometry && geometry->get_instance_shader_parameter(surface_parameter) != Variant(state)) {
		geometry->set_instance_shader_parameter(surface_parameter, state);
	}
	return state;
}

Vector4 SkySurfaceStateNative::calculate(Vector3 accumulation, double rain, double snow, double dust, double delta,
		double temperature, Object *response, double snow_limit, Vector2 precipitation, double dust_wash, Vector2 rates) {
	if (!response) {
		return Vector4(accumulation.x, accumulation.y, accumulation.z, rain);
	}
	const double exposure = response->get("exposure");
	const double rain_here = Math::clamp(rain * exposure, 0.0, 1.0);
	const Vector2 accumulation_precipitation = precipitation.x < 0.0 ? Vector2(rain, snow) : precipitation;
	const double wetting_rain = Math::clamp(accumulation_precipitation.x * exposure, 0.0, 1.0);
	const double snow_here = Math::clamp(accumulation_precipitation.y * exposure, 0.0, 1.0);
	const double dust_here = Math::clamp(dust * exposure, 0.0, 1.0);

	const double settles = 1.0 - Math::smoothstep(0.5, 5.0, temperature);
	const auto *material_settings = Object::cast_to<DynamicSkyMaterialWeatherSettings>(response);
	const double wetness_limit = material_settings ? material_settings->get_maximum_wetness() : 1.0;
	const double material_snow_limit = material_settings ? material_settings->get_maximum_snow_coverage() : 1.0;
	const double dust_limit = material_settings ? material_settings->get_maximum_dust_coverage() : 1.0;
	if (material_settings && !material_settings->get_simulate_material_changes()) {
		return Vector4(Math::min(wetting_rain, wetness_limit), snow_here * settles * Math::min(snow_limit, material_snow_limit),
				Math::min(dust_here * (1.0 - wetting_rain), dust_limit), rain_here);
	}
	const double snow_gain = Math::min(snow_here * settles * delta / Math::max(double(response->get("snow_seconds")), 0.1),
			Math::max(Math::min(snow_limit, material_snow_limit) - accumulation.y, 0.0));
	const double warm_melt = material_settings ? material_settings->get_snow_melt_speed_above_freezing() : 1.0;
	const double cold_melt = material_settings ? material_settings->get_snow_melt_speed_below_freezing() : 0.0;
	const double thaw = Math::clamp(temperature / 8.0, 0.0, 4.0) * warm_melt + 3.0 * wetting_rain + cold_melt * (1.0 - Math::smoothstep(-2.0, 0.0, temperature));
	const double snow_loss = thaw / Math::max(double(response->get("thaw_seconds")), 0.1);
	const double before_snow = Math::min(double(accumulation.y), material_snow_limit);
	const double snow_cover = Math::clamp(before_snow + snow_gain - snow_loss * delta, 0.0, material_snow_limit);

	double wetness = accumulation.x;
	if (wetting_rain > 0.0) {
		wetness = Math::move_toward(wetness, wetness_limit, wetting_rain * delta / Math::max(double(response->get("wetting_seconds")), 0.1));
	} else {
		const double temperature_evaporation = Math::lerp(0.36, 1.82, Math::smoothstep(-8.0, 38.0, temperature));
		const Variant influence = response->get("drying_temperature_influence");
		const double influence_weight = influence.get_type() == Variant::NIL ? 1.0 : Math::clamp(double(influence), 0.0, 1.0);
		const double evaporation = Math::lerp(1.0, temperature_evaporation, influence_weight);
		const double drying_rate = evaporation * rates.x / Math::max(double(response->get("drying_seconds")), 0.1);
		wetness = Math::move_toward(wetness, 0.0, delta * drying_rate);
	}
	const double melt_wetness = material_settings ? material_settings->get_snow_melt_wetness() : 1.0;
	wetness = Math::clamp(wetness + Math::max(before_snow - snow_cover, 0.0) * melt_wetness, 0.0, wetness_limit);

	const double dust_gain = dust_here / Math::max(double(response->get("dust_seconds")), 0.1);
	double dust_loss = wetting_rain * dust_wash / Math::max(double(response->get("wash_seconds")), 0.1);
	if (dust_here <= 0.0 && wetting_rain <= 0.0) {
		const double clear_seconds = response->get("clear_dust_seconds");
		if (clear_seconds > 0.0) {
			dust_loss = rates.y / Math::max(clear_seconds, 0.1);
		}
	}
	const double dust_cover = Math::clamp(accumulation.z + delta * (dust_gain - dust_loss), 0.0, dust_limit);
	return Vector4(wetness, snow_cover, dust_cover, rain_here);
}

Vector4 SkySurfaceStateNative::sample_preview(Object *profile, double base_temperature, Object *response, Vector2 rates) {
	if (!profile || !response) {
		return Vector4();
	}
	const Variant coating = response->get("preview_starting_coating");
	const Vector3 initial = coating.get_type() == Variant::VECTOR3 ? Vector3(coating).clamp(Vector3(), full_coverage) : Vector3();
	const double rain = profile->get("rain");
	const double snow = profile->get("snow");
	const double dust = profile->get("dust");
	const double snow_limit = profile->get("snow_coverage_limit");
	const double wash = profile->get("rain_dust_wash");
	const double temperature = base_temperature + double(profile->get("temperature_offset"));
	Vector4 state(initial.x, initial.y, initial.z, Math::clamp(rain * double(response->get("exposure")), 0.0, 1.0));
	const Variant duration = response->get("preview_seconds");
	const int seconds = duration.get_type() == Variant::NIL ? 30 : Math::clamp(int(duration), 0, 300);
	for (int second = 0; second < seconds; ++second) {
		state = calculate(Vector3(state.x, state.y, state.z), rain, snow, dust, 1.0, temperature, response, snow_limit, airborne_precipitation, wash, rates);
	}
	return state;
}

Vector2 SkySurfaceStateNative::sample_rates(Object *response, double sun_elevation, double clouds, double wind_speed) {
	if (!response) {
		return unit_rates;
	}
	const double sunlight = Math::smoothstep(0.0, 0.24, sun_elevation) * (1.0 - Math::smoothstep(0.40, 0.70, clouds));
	const double wind = Math::clamp(wind_speed / Math::max(double(response->get("dust_clear_windy_mps")), 0.001), 0.0, 1.0);
	return Vector2(
			Math::lerp(double(response->get("drying_speed_shaded")), double(response->get("drying_speed_sunlit")), sunlight),
			Math::lerp(double(response->get("dust_clear_speed_calm")), double(response->get("dust_clear_speed_windy")), wind));
}

bool SkySurfaceStateNative::can_preview(GeometryInstance3D *geometry, const StringName &name, bool restoring) {
	if (!geometry) {
		return false;
	}
	const TypedArray<Dictionary> properties = geometry->get_property_list();
	for (int64_t index = 0; index < properties.size(); ++index) {
		const Dictionary property = properties[index];
		if (StringName(property["name"]) == name) {
			return int(property["type"]) == Variant::VECTOR4 && (int(property["usage"]) & PROPERTY_USAGE_STORAGE) == 0;
		}
	}
	return restoring;
}

void SkySurfaceStateNative::show_preview(Vector4 state) {
	if (!Engine::get_singleton()->is_editor_hint()) {
		return;
	}
	GeometryInstance3D *geometry = get_geometry();
	if (!can_preview(geometry, surface_property, false)) {
		clear_preview();
		return;
	}
	const Variant current = geometry->get_instance_shader_parameter(surface_parameter);
	if (current == Variant(state)) {
		return;
	}
	if (previous_preview.get_type() == Variant::NIL || current != Variant(preview)) {
		previous_preview = current;
	}
	preview = state;
	RenderingServer::get_singleton()->instance_geometry_set_shader_parameter(geometry->get_instance(), surface_parameter, state);
}

void SkySurfaceStateNative::clear_preview() {
	GeometryInstance3D *geometry = get_geometry();
	if (previous_preview.get_type() != Variant::NIL && can_preview(geometry, surface_property, true) &&
			geometry->get_instance_shader_parameter(surface_parameter) == Variant(preview)) {
		RenderingServer::get_singleton()->instance_geometry_set_shader_parameter(geometry->get_instance(), surface_parameter, previous_preview);
	}
	previous_preview = Variant();
}

} // namespace dynamic_sky

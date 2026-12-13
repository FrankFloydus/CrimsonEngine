#include "surface_weather.hpp"
#include "surface_resources.hpp"

#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/class_db.hpp>

namespace dynamic_sky {

using namespace godot;

void DynamicSkySurface::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_geometry", "geometry"), &DynamicSkySurface::set_geometry);
	ClassDB::bind_method(D_METHOD("get_geometry"), &DynamicSkySurface::get_geometry);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "geometry", PROPERTY_HINT_NODE_TYPE, "GeometryInstance3D"), "set_geometry", "get_geometry");
#define BIND_SURFACE_VALUE(m_variant, m_name, m_hint, m_hint_string) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &DynamicSkySurface::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &DynamicSkySurface::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_variant, #m_name, m_hint, m_hint_string), "set_" #m_name, "get_" #m_name)
	BIND_SURFACE_VALUE(FLOAT, exposure, PROPERTY_HINT_RANGE, "0,1,0.01");
	ADD_GROUP("Response Times", "");
	BIND_SURFACE_VALUE(FLOAT, wetting_seconds, PROPERTY_HINT_RANGE, "0.1,600,0.1,or_greater,suffix:s");
	BIND_SURFACE_VALUE(FLOAT, drying_seconds, PROPERTY_HINT_RANGE, "0.1,1200,0.1,or_greater,suffix:s");
	BIND_SURFACE_VALUE(FLOAT, drying_temperature_influence, PROPERTY_HINT_RANGE, "0,1,0.01");
	BIND_SURFACE_VALUE(FLOAT, snow_seconds, PROPERTY_HINT_RANGE, "0.1,600,0.1,or_greater,suffix:s");
	BIND_SURFACE_VALUE(FLOAT, thaw_seconds, PROPERTY_HINT_RANGE, "0.1,1200,0.1,or_greater,suffix:s");
	BIND_SURFACE_VALUE(FLOAT, dust_seconds, PROPERTY_HINT_RANGE, "0.1,600,0.1,or_greater,suffix:s");
	BIND_SURFACE_VALUE(FLOAT, wash_seconds, PROPERTY_HINT_RANGE, "0.1,1200,0.1,or_greater,suffix:s");
	BIND_SURFACE_VALUE(FLOAT, clear_dust_seconds, PROPERTY_HINT_RANGE, "0,1200,0.1,or_greater,suffix:s");
	ADD_GROUP("Editor Preview", "");
	BIND_SURFACE_VALUE(INT, preview_seconds, PROPERTY_HINT_RANGE, "0,300,1,suffix:s");
	BIND_SURFACE_VALUE(VECTOR3, preview_starting_coating, PROPERTY_HINT_NONE, "");
#undef BIND_SURFACE_VALUE

	ADD_SIGNAL(MethodInfo("snow_coverage_changed", PropertyInfo(Variant::FLOAT, "coverage")));
	ClassDB::bind_method(D_METHOD("apply_weather", "rain", "snow", "dust", "delta", "temperature", "snow_coverage_limit", "surface_precipitation", "rain_dust_wash"),
			&DynamicSkySurface::apply_weather, DEFVAL(0.0), DEFVAL(1.0), DEFVAL(Vector2(-1, -1)), DEFVAL(1.0));
	ClassDB::bind_method(D_METHOD("preview_weather", "profile", "base_temperature"), &DynamicSkySurface::preview_weather);
	ClassDB::bind_method(D_METHOD("clear_weather_preview"), &DynamicSkySurface::clear_weather_preview);
	ClassDB::bind_method(D_METHOD("get_accumulation"), &DynamicSkySurface::get_accumulation);
	ClassDB::bind_method(D_METHOD("get_surface_geometry"), &DynamicSkySurface::get_surface_geometry);
	ClassDB::bind_method(D_METHOD("get_surface_world"), &DynamicSkySurface::get_surface_world);
	ClassDB::bind_method(D_METHOD("get_surface_position"), &DynamicSkySurface::get_surface_position);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("calculate_weather_state", "accumulation", "rain", "snow", "dust", "delta", "temperature", "response", "snow_coverage_limit", "surface_precipitation", "rain_dust_wash", "rate_multipliers"),
			&SkySurfaceStateNative::calculate, DEFVAL(1.0), DEFVAL(Vector2(-1, -1)), DEFVAL(1.0), DEFVAL(Vector2(1, 1)));
	ClassDB::bind_static_method(get_class_static(), D_METHOD("preview_weather_state", "profile", "base_temperature", "response", "rate_multipliers"),
			&SkySurfaceStateNative::sample_preview, DEFVAL(Vector2(1, 1)));
	ClassDB::bind_static_method(get_class_static(), D_METHOD("can_preview_weather_parameter", "geometry", "property_path", "restoring"), &SkySurfaceStateNative::can_preview, DEFVAL(false));
}

void DynamicSkySurface::_ready() {
	if (surface_state.is_null()) {
		surface_state.instantiate();
	}
	surface_state->set_geometry(resolve_geometry());
	add_to_group("dynamic_sky_surfaces");
}

void DynamicSkySurface::_exit_tree() {
	clear_weather_preview();
}

PackedStringArray DynamicSkySurface::_get_configuration_warnings() const {
	PackedStringArray warnings;
	if (resolve_geometry() == nullptr) {
		warnings.append("Assign a geometry target or add this node under a MeshInstance3D.");
	}
	return warnings;
}

void DynamicSkySurface::set_geometry(GeometryInstance3D *p_geometry) {
	geometry_id = p_geometry == nullptr ? ObjectID() : ObjectID(p_geometry->get_instance_id());
	if (surface_state.is_valid()) {
		surface_state->set_geometry(resolve_geometry());
	}
	update_configuration_warnings();
}

GeometryInstance3D *DynamicSkySurface::get_geometry() const {
	return Object::cast_to<GeometryInstance3D>(ObjectDB::get_instance(geometry_id));
}

GeometryInstance3D *DynamicSkySurface::resolve_geometry() const {
	GeometryInstance3D *geometry = get_geometry();
	return geometry == nullptr ? Object::cast_to<GeometryInstance3D>(get_parent()) : geometry;
}

void DynamicSkySurface::apply_weather(double p_rain, double p_snow, double p_dust, double p_delta, double p_temperature,
		double p_snow_limit, Vector2 p_precipitation, double p_dust_wash) {
	if (surface_state.is_null()) {
		surface_state.instantiate();
	}
	const Vector4 result = surface_state->apply_weather(accumulation, this, p_rain, p_snow, p_dust, p_delta, p_temperature, p_snow_limit, p_precipitation, p_dust_wash);
	set_accumulation(Vector3(result.x, result.y, result.z));
}

void DynamicSkySurface::set_accumulation(Vector3 p_accumulation) {
	starting_coating_initialized = true;
	const real_t previous_snow = accumulation.y;
	accumulation = p_accumulation;
	if (previous_snow != accumulation.y) {
		emit_signal("snow_coverage_changed", accumulation.y);
	}
}

Vector3 SkySurfaceStateNative::get_starting_coating(const DynamicSkyMaterialWeatherSettings &p_settings,
		const Dictionary &p_conditions, double p_exposure) {
	if (!bool(p_settings.get("enabled"))) {
		return {};
	}
	Vector3 coating;
	switch (p_settings.get_startup_coating_mode()) {
		case 1:
			coating = Vector3(p_conditions.get(StringName("rain"), 0.0),
					MIN(double(p_conditions.get(StringName("snow"), 0.0)), double(p_conditions.get(StringName("snow_coverage_limit"), 1.0))),
					p_conditions.get(StringName("dust"), 0.0));
			break;
		case 2:
			coating = p_settings.get_startup_coating();
			break;
	}
	const Vector3 maximum(p_settings.get_maximum_wetness(), p_settings.get_maximum_snow_coverage(), p_settings.get_maximum_dust_coverage());
	return (coating * CLAMP(p_exposure, 0.0, 1.0)).clamp(Vector3(), maximum);
}

void DynamicSkySurface::seed_starting_coating(const DynamicSkyMaterialWeatherSettings &p_settings, const Dictionary &p_conditions) {
	if (!starting_coating_initialized) {
		set_accumulation(SkySurfaceStateNative::get_starting_coating(p_settings, p_conditions, exposure));
	}
}

void DynamicSkySurface::preview_weather(const Ref<Resource> &p_profile, double p_base_temperature) {
	if (surface_state.is_null()) {
		return;
	}
	if (p_profile.is_null()) {
		clear_weather_preview();
		return;
	}
	surface_state->show_preview(get_preview_weather_state(p_profile, p_base_temperature));
}

Vector4 DynamicSkySurface::get_preview_weather_state(const Ref<Resource> &p_profile, double p_base_temperature) {
	return SkySurfaceStateNative::sample_preview(p_profile.ptr(), p_base_temperature, this, Vector2(1, 1));
}

void DynamicSkySurface::clear_weather_preview() {
	if (surface_state.is_valid()) {
		surface_state->clear_preview();
	}
}

Vector3 DynamicSkySurface::get_accumulation() const {
	return accumulation;
}

GeometryInstance3D *DynamicSkySurface::get_surface_geometry() const {
	return surface_state.is_valid() ? surface_state->get_geometry() : nullptr;
}

Ref<World3D> DynamicSkySurface::get_surface_world() const {
	GeometryInstance3D *geometry = get_surface_geometry();
	return geometry != nullptr && geometry->is_inside_tree() ? geometry->get_world_3d() : Ref<World3D>();
}

Vector3 DynamicSkySurface::get_surface_position() const {
	GeometryInstance3D *geometry = get_surface_geometry();
	return geometry != nullptr ? geometry->get_global_position() : Vector3();
}

} // namespace dynamic_sky

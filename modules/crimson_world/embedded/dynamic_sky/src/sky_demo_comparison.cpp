#include "sky_demos.hpp"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/canvas_layer.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/h_slider.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

namespace dynamic_sky {

namespace {

constexpr double SOURCE_FULL_WIND_METERS_PER_SECOND = 15.0;

bool get_source_state(const Ref<Resource> &p_profile, Vector3 &r_state) {
	if (p_profile.is_null() || !p_profile->has_meta("source_material_state")) {
		return false;
	}
	const Variant value = p_profile->get_meta("source_material_state", Variant());
	if (value.get_type() != Variant::VECTOR3 || !Vector3(value).is_finite()) {
		return false;
	}
	r_state = Vector3(value).clamp(Vector3(), Vector3(1, 1, 1));
	return true;
}

template <typename T>
T *find_node(Node *p_parent, const char *p_path) {
	return Object::cast_to<T>(p_parent->get_node_or_null(NodePath(p_path)));
}

} // namespace

void DynamicSkyComparisonSurface::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_source_state", "state"), &DynamicSkyComparisonSurface::set_source_state);
	ClassDB::bind_method(D_METHOD("clear_source_state"), &DynamicSkyComparisonSurface::clear_source_state);
}

void DynamicSkyComparisonSurface::set_source_state(Vector3 p_state) {
	use_source_state = true;
	set_accumulation(p_state);
	update_source_uniform();
}

void DynamicSkyComparisonSurface::clear_source_state() {
	use_source_state = false;
}

void DynamicSkyComparisonSurface::apply_weather(double p_rain, double p_snow, double p_dust, double p_delta, double p_temperature,
		double p_snow_limit, Vector2 p_precipitation, double p_dust_wash) {
	airborne_rain = CLAMP(p_rain * get_exposure(), 0.0, 1.0);
	if (use_source_state) {
		update_source_uniform();
		return;
	}
	DynamicSkySurface::apply_weather(p_rain, p_snow, p_dust, p_delta, p_temperature, p_snow_limit, p_precipitation, p_dust_wash);
}

void DynamicSkyComparisonSurface::update_source_uniform() {
	GeometryInstance3D *surface = get_surface_geometry();
	const Vector3 coverage = get_accumulation();
	const Vector4 value(coverage.x, coverage.y, coverage.z, airborne_rain);
	if (surface != nullptr && surface->get_instance_shader_parameter("weather_surface") != Variant(value)) {
		surface->set_instance_shader_parameter("weather_surface", value);
	}
}

Vector4 DynamicSkyComparisonSurface::get_preview_weather_state(const Ref<Resource> &p_profile, double p_base_temperature) {
	Vector3 coverage;
	if (get_source_state(p_profile, coverage)) {
		return Vector4(coverage.x, coverage.y, coverage.z, CLAMP(double(p_profile->get("rain")) * get_exposure(), 0.0, 1.0));
	}
	return DynamicSkySurface::get_preview_weather_state(p_profile, p_base_temperature);
}

void DynamicSkyComparisonDemo::_bind_methods() {
#define BIND_DEMO_FIELD(m_type, m_name, m_hint, m_hint_text) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &DynamicSkyComparisonDemo::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &DynamicSkyComparisonDemo::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_text), "set_" #m_name, "get_" #m_name)
	BIND_DEMO_FIELD(INT, comparison_msaa, PROPERTY_HINT_ENUM, "Disabled,2x,4x,8x");
	BIND_DEMO_FIELD(FLOAT, preview_day_length_seconds, PROPERTY_HINT_RANGE, "1,3600,1,suffix:s");
	BIND_DEMO_FIELD(FLOAT, weather_transition_seconds, PROPERTY_HINT_RANGE, "0,30,0.1,suffix:s");
	BIND_DEMO_FIELD(FLOAT, camera_speed, PROPERTY_HINT_RANGE, "1,30,0.1,suffix:m/s");
	BIND_DEMO_FIELD(FLOAT, look_sensitivity, PROPERTY_HINT_RANGE, "0.01,0.5,0.01");
	ADD_GROUP("Source Snow and Wetness", "");
	BIND_DEMO_FIELD(BOOL, simulate_source_material_timing, PROPERTY_HINT_NONE, "");
	BIND_DEMO_FIELD(FLOAT, source_snow_build_seconds, PROPERTY_HINT_RANGE, "0.1,600,0.1,or_greater,suffix:s");
	BIND_DEMO_FIELD(FLOAT, source_snow_melt_seconds, PROPERTY_HINT_RANGE, "0.1,1200,0.1,or_greater,suffix:s");
	BIND_DEMO_FIELD(FLOAT, source_wetting_seconds, PROPERTY_HINT_RANGE, "0.1,600,0.1,or_greater,suffix:s");
	BIND_DEMO_FIELD(FLOAT, source_drying_seconds, PROPERTY_HINT_RANGE, "0.1,1200,0.1,or_greater,suffix:s");
	BIND_DEMO_FIELD(FLOAT, source_snow_melt_wetness, PROPERTY_HINT_RANGE, "0,1,0.01");
	ADD_GROUP("Source Orbit", "");
	BIND_DEMO_FIELD(BOOL, animate_small_sphere, PROPERTY_HINT_NONE, "");
	BIND_DEMO_FIELD(FLOAT, sphere_orbit_radius, PROPERTY_HINT_RANGE, "0.1,10,0.01,suffix:m");
	BIND_DEMO_FIELD(FLOAT, sphere_orbit_speed, PROPERTY_HINT_RANGE, String::utf8("1,360,1,suffix:°/s"));
#undef BIND_DEMO_FIELD
	ClassDB::bind_method(D_METHOD("select_view", "path"), &DynamicSkyComparisonDemo::select_view);
	ClassDB::bind_method(D_METHOD("set_small_sphere_orbit_time", "seconds"), &DynamicSkyComparisonDemo::set_small_sphere_orbit_time);
	ClassDB::bind_method(D_METHOD("set_comparison_weather", "profile", "seconds"), &DynamicSkyComparisonDemo::set_comparison_weather, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("_on_reference_selected", "index"), &DynamicSkyComparisonDemo::reference_selected);
	ClassDB::bind_method(D_METHOD("_on_weather_selected", "index"), &DynamicSkyComparisonDemo::weather_selected);
	ClassDB::bind_method(D_METHOD("_on_time_changed", "value"), &DynamicSkyComparisonDemo::time_changed);
	ClassDB::bind_method(D_METHOD("_on_run_clock_toggled", "enabled"), &DynamicSkyComparisonDemo::run_clock_toggled);
}

void DynamicSkyComparisonDemo::_ready() {
	if (Engine::get_singleton()->is_editor_hint()) {
		set_process(false);
		set_physics_process(false);
		set_process_input(false);
		set_process_unhandled_input(false);
		return;
	}
	sky = find_node<Node>(this, "DynamicSky");
	flight.camera = find_node<Camera3D>(this, "Camera3D");
	reference_views = find_node<Node3D>(this, "ReferenceViews");
	landscape = find_node<MeshInstance3D>(this, "Terrain/Landscape");
	small_sphere = find_node<MeshInstance3D>(this, "Props/Sphere2");
	controls = find_node<CanvasLayer>(this, "Controls");
	weather_menu = find_node<OptionButton>(this, "%WeatherPreset");
	view_menu = find_node<OptionButton>(this, "%ReferenceView");
	time_slider = find_node<HSlider>(this, "%TimeSlider");
	time_readout = find_node<Label>(this, "%TimeReadout");
	comparison_surfaces[0] = find_node<DynamicSkyComparisonSurface>(this, "Terrain/Landscape/WeatherResponse");
	comparison_surfaces[1] = find_node<DynamicSkyComparisonSurface>(this, "Props/Sphere/WeatherResponse");
	ERR_FAIL_NULL(sky);
	if (comparison_msaa != Viewport::MSAA_DISABLED) {
		Viewport *viewport = get_viewport();
		previous_viewport_msaa = viewport->get_msaa_3d();
		applied_viewport_msaa = comparison_msaa;
		viewport->set_msaa_3d(applied_viewport_msaa);
	}
	sky->connect("weather_transition_finished", callable_mp(this, &DynamicSkyComparisonDemo::apply_profile_material));
	apply_profile_material(sky->get("start_weather"));
	populate_demo_weather(sky, weather_menu);
	if (view_menu != nullptr && reference_views != nullptr) {
		for (int index = 0; index < reference_views->get_child_count(); ++index) {
			const Camera3D *view = Object::cast_to<Camera3D>(reference_views->get_child(index));
			if (view != nullptr) {
				view_menu->add_item(String(view->get_name()).to_snake_case().capitalize(), index);
			}
		}
	}
	show_demo_time(sky, time_slider, time_readout);
}

void DynamicSkyComparisonDemo::_process(double p_delta) {
	if (sky == nullptr) {
		return;
	}
	if (source_timing_active) {
		const Vector3 sun = sky->call("get_sun_direction");
		advance_source_wet_snow(sky->call("get_weather_state"), sun.y > 0.0, p_delta);
	}
	if (material_blend_seconds > 0.0) {
		material_blend_elapsed += p_delta;
		const double weight = Math::smoothstep(0.0, material_blend_seconds, material_blend_elapsed);
		set_source_material_state(material_blend_from.lerp(material_blend_to, weight));
	} else if (source_timing_active) {
		set_source_material_state(material_blend_to);
	}
	if (controls != nullptr && controls->is_visible() && double(sky->get("day_length_seconds")) > 0.0) {
		show_demo_time(sky, time_slider, time_readout);
	}
	flight.advance(p_delta, camera_speed);
}

void DynamicSkyComparisonDemo::_physics_process(double p_delta) {
	if (animate_small_sphere && small_sphere != nullptr) {
		sphere_orbit_time += p_delta;
		apply_sphere_orbit();
	}
	if (comparison_surfaces[0] != nullptr && comparison_surfaces[0]->get_accumulation().x > 0.0) {
		update_pool_wind();
	}
}

void DynamicSkyComparisonDemo::update_pool_wind() {
	if (sky == nullptr || landscape == nullptr) {
		return;
	}
	const Vector3 wind = sky->call("get_wind_at", landscape->get_global_position());
	const double source_wind = Math::sqrt(CLAMP(wind.length() / SOURCE_FULL_WIND_METERS_PER_SECOND, 0.0, 1.0));
	if (!Math::is_equal_approx(source_wind, pool_wind)) {
		pool_wind = source_wind;
		landscape->set_instance_shader_parameter("comparison_pool_wind", source_wind);
	}
}

void DynamicSkyComparisonDemo::_exit_tree() {
	flight.release();
	Viewport *viewport = get_viewport();
	if (applied_viewport_msaa != Viewport::MSAA_DISABLED && viewport != nullptr && viewport->get_msaa_3d() == applied_viewport_msaa) {
		viewport->set_msaa_3d(previous_viewport_msaa);
	}
	applied_viewport_msaa = Viewport::MSAA_DISABLED;
}

void DynamicSkyComparisonDemo::_notification(int p_what) {
	if (p_what == NOTIFICATION_APPLICATION_FOCUS_OUT) {
		flight.release();
	}
}

void DynamicSkyComparisonDemo::_input(const Ref<InputEvent> &p_event) {
	const Ref<InputEventKey> key = p_event;
	if (controls != nullptr && key.is_valid() && key->get_physical_keycode() == KEY_TAB && key->is_pressed() && !key->is_echo()) {
		controls->set_visible(!controls->is_visible());
		get_viewport()->set_input_as_handled();
		return;
	}
	if (flight.input(p_event, look_sensitivity)) {
		get_viewport()->set_input_as_handled();
	}
}

void DynamicSkyComparisonDemo::_unhandled_input(const Ref<InputEvent> &p_event) {
	if (flight.capture(p_event)) {
		get_viewport()->set_input_as_handled();
	}
}

bool DynamicSkyComparisonDemo::select_view(const NodePath &p_path) {
	const Camera3D *reference = Object::cast_to<Camera3D>(get_node_or_null(p_path));
	if (reference == nullptr || reference->get_parent() != reference_views || flight.camera == nullptr) {
		return false;
	}
	flight.camera->set_global_transform(reference->get_global_transform());
	flight.camera->set_keep_aspect_mode(reference->get_keep_aspect_mode());
	flight.camera->set_fov(reference->get_fov());
	flight.camera->set_near(reference->get_near());
	flight.camera->set_far(reference->get_far());
	flight.camera->reset_physics_interpolation();
	return true;
}

void DynamicSkyComparisonDemo::set_small_sphere_orbit_time(double p_seconds) {
	sphere_orbit_time = MAX(p_seconds, 0.0);
	if (small_sphere != nullptr) {
		apply_sphere_orbit();
		small_sphere->reset_physics_interpolation();
	}
}

void DynamicSkyComparisonDemo::set_comparison_weather(const Ref<Resource> &p_profile, double p_seconds) {
	if (sky == nullptr || p_profile.is_null()) {
		return;
	}
	Vector3 state;
	material_blend_seconds = 0.0;
	source_timing_active = false;
	source_timed_transition.unref();
	if (p_seconds > 0.0 && get_source_state(p_profile, state) && comparison_surfaces[0] != nullptr) {
		material_blend_from = comparison_surfaces[0]->get_accumulation();
		material_blend_to = state;
		material_blend_elapsed = 0.0;
		material_blend_seconds = p_seconds;
		if (simulate_source_material_timing) {
			source_timing_active = true;
			source_timed_transition = p_profile;
			source_wet_snow = Vector2(material_blend_from.x, material_blend_from.y);
		}
	} else if (p_seconds > 0.0) {
		apply_profile_material(p_profile);
	}
	sky->call("set_weather", p_profile, p_seconds);
}

void DynamicSkyComparisonDemo::apply_profile_material(const Ref<Resource> &p_profile) {
	material_blend_seconds = 0.0;
	if (source_timed_transition.is_null() || p_profile != source_timed_transition) {
		source_timing_active = false;
		source_timed_transition.unref();
	}
	if (get_source_state(p_profile, material_blend_to)) {
		set_source_material_state(material_blend_to);
	} else {
		for (DynamicSkyComparisonSurface *surface : comparison_surfaces) {
			if (surface != nullptr) {
				surface->clear_source_state();
			}
		}
	}
}

void DynamicSkyComparisonDemo::advance_source_wet_snow(const Dictionary &p_weather, bool p_sun_up, double p_delta) {
	const double rain = CLAMP(double(p_weather[StringName("rain")]), 0.0, 1.0);
	const double snow = CLAMP(double(p_weather[StringName("snow")]), 0.0, 1.0);
	const double previous_snow = source_wet_snow.y;
	double melting_seconds = 0.0;
	if (snow > 0.0) {
		source_wet_snow.y = MIN(1.0, previous_snow + snow * p_delta / MAX(source_snow_build_seconds, 0.001));
	} else {
		const double melt_duration = MAX(source_snow_melt_seconds, 0.001);
		melting_seconds = MIN(p_delta, previous_snow * melt_duration);
		source_wet_snow.y = MAX(0.0, previous_snow - melting_seconds / melt_duration);
	}
	if (rain > 0.0) {
		source_wet_snow.x = MIN(1.0, source_wet_snow.x + rain * p_delta / MAX(source_wetting_seconds, 0.001));
		return;
	}
	if (source_snow_melt_wetness > 0.0) {
		const double melted = previous_snow - source_wet_snow.y;
		source_wet_snow.x = MIN(1.0, source_wet_snow.x + MAX(melted, 0.0) * 2.0 * source_snow_melt_wetness);
	} else {
		melting_seconds = 0.0;
	}
	const double clouds = p_weather[StringName("cloud_coverage")];
	const double sunlight = p_sun_up ? 1.0 - CLAMP(Math::inverse_lerp(0.3, 0.7, clouds), 0.0, 1.0) : 0.0;
	const double drying_rate = Math::lerp(0.3, 1.0, sunlight) / MAX(source_drying_seconds, 0.001);
	source_wet_snow.x = MAX(0.0, source_wet_snow.x - (p_delta - melting_seconds) * drying_rate);
}

void DynamicSkyComparisonDemo::set_source_material_state(Vector3 p_state) {
	if (source_timing_active) {
		p_state.x = source_wet_snow.x;
		p_state.y = source_wet_snow.y;
	}
	for (DynamicSkyComparisonSurface *surface : comparison_surfaces) {
		if (surface != nullptr) {
			surface->set_source_state(p_state);
		}
	}
}

void DynamicSkyComparisonDemo::apply_sphere_orbit() {
	const double phase = Math::deg_to_rad(Math::fposmod(sphere_orbit_time * sphere_orbit_speed, 360.0));
	small_sphere->set_position(Vector3(Math::sin(phase) * sphere_orbit_radius, 0.16, -Math::cos(phase) * sphere_orbit_radius));
}

void DynamicSkyComparisonDemo::reference_selected(int p_index) {
	if (reference_views != nullptr && view_menu != nullptr && p_index >= 0 && p_index < view_menu->get_item_count()) {
		Node *view = reference_views->get_child(view_menu->get_item_id(p_index));
		if (view != nullptr) {
			select_view(get_path_to(view));
		}
	}
}

void DynamicSkyComparisonDemo::weather_selected(int p_index) {
	set_comparison_weather(select_demo_weather(sky, weather_menu, p_index), weather_transition_seconds);
}

void DynamicSkyComparisonDemo::time_changed(double p_value) {
	if (sky != nullptr) {
		sky->set("time_of_day", p_value);
		show_demo_time(sky, time_slider, time_readout);
	}
}

void DynamicSkyComparisonDemo::run_clock_toggled(bool p_enabled) {
	if (sky != nullptr) {
		sky->set("day_length_seconds", p_enabled ? preview_day_length_seconds : 0.0);
	}
}

} // namespace dynamic_sky

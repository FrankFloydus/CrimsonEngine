#include "sky_rig.hpp"

#include "climate_resources.hpp"
#include "radial.hpp"

#include "live_weather.hpp"
#include "rendering_helpers.hpp"
#include "weather_profile.hpp"

#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/sky.hpp>
#include <godot_cpp/classes/world_environment.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

namespace dynamic_sky {

using namespace godot;

namespace {

constexpr auto RIG_GROUP = "dynamic_sky_worlds";

bool editor_hint() {
	return Engine::get_singleton()->is_editor_hint();
}

void connect_once(Object *emitter, const StringName &signal, const Callable &method) {
	if (emitter && !emitter->is_connected(signal, method)) {
		emitter->connect(signal, method);
	}
}

Dictionary environment_values(const Ref<Resource> &resource) {
	Dictionary values;
	if (resource.is_null()) {
		return values;
	}
	// PackedScene can apply local-to-scene values to the existing resources in place.
	for (const Variant &entry : resource->get_property_list()) {
		const Dictionary property = entry;
		if (!(int64_t(property[StringName("usage")]) & PROPERTY_USAGE_STORAGE)) {
			continue;
		}
		const StringName name = property[StringName("name")];
		Variant value = resource->get(name);
		if (value.get_type() == Variant::OBJECT) {
			const Ref<Resource> child = value;
			if (child.is_valid() && (Object::cast_to<Environment>(child.ptr()) || Object::cast_to<Sky>(child.ptr()) ||
											Object::cast_to<ShaderMaterial>(child.ptr()))) {
				value = environment_values(child);
			}
		} else if (value.get_type() == Variant::ARRAY) {
			value = Array(value).duplicate(true);
		} else if (value.get_type() == Variant::DICTIONARY) {
			value = Dictionary(value).duplicate(true);
		}
		values[name] = value;
	}
	return values;
}

} // namespace

void SkyRigNative::enter_rig(const Dictionary &bindings, const Array &scalar_fields) {
	set("_applying_effect_authoring", true);
	const Ref<Resource> configuration = get("configuration");
	if (configuration.is_valid()) {
		for (const Variant &field : bindings.keys()) {
			const StringName name = field;
			set(name, configuration->get(name));
		}
		for (const Variant &field : scalar_fields) {
			const StringName name = field;
			set(name, configuration->get(name));
		}
	}
	set("_applying_effect_authoring", false);
	apply_effect_authoring(bindings);
}

void SkyRigNative::capture_scene_environment() {
	if (bool(get("_template_environment_captured"))) {
		return;
	}
	const auto *world = Object::cast_to<WorldEnvironment>(get_node_or_null(NodePath("WorldEnvironment")));
	const Ref<Environment> environment = world ? world->get_environment() : Ref<Environment>();
	set("_template_environment", environment);
	set("_template_environment_values", environment_values(environment));
	set("_template_environment_captured", true);
}

Ref<Resource> SkyRigNative::apply_play_environment() {
	if (editor_hint()) {
		return {};
	}
	const String request = OS::get_singleton()->get_environment("CRIMSON_PLAY_ENVIRONMENT");
	if (request.is_empty()) {
		return {};
	}
	const Variant parsed = JSON::parse_string(request);
	if (parsed.get_type() != Variant::DICTIONARY) {
		UtilityFunctions::push_warning("Invalid Creation Kit play environment.");
		return {};
	}
	const Dictionary options = parsed;
	const Variant hour = options.get("time", Variant());
	if ((hour.get_type() == Variant::FLOAT || hour.get_type() == Variant::INT) && double(hour) >= 0.0 && double(hour) < 24.0) {
		set("use_system_time", false);
		set("time_of_day", hour);
	}
	play_time_locked = options.get("lock_time", false);
	play_weather_locked = options.get("lock_weather", false);
	const String path = options.get("weather", "");
	Ref<DynamicSkyWeather> preset;
	if (!path.is_empty()) {
		if (path.begins_with("res://") && path.simplify_path() == path) {
			preset = ResourceLoader::get_singleton()->load(path, "DynamicSkyWeather");
		}
		if (preset.is_null()) {
			UtilityFunctions::push_warning("Cannot load Creation Kit weather preset, using World: ", path);
		}
	}
	// All siblings, including StreamingWorld, must finish placing the player first.
	play_capture_observer = play_weather_locked && preset.is_null();
	return preset;
}

void SkyRigNative::initialize_rig() {
	const auto *world = Object::cast_to<WorldEnvironment>(get_node_or_null(NodePath("WorldEnvironment")));
	if (world) {
		const Ref<Environment> scene_environment = world->get_environment();
		set("_scene_environment", scene_environment);
		const bool captured = get("_template_environment_captured");
		const Ref<Environment> template_environment = get("_template_environment");
		const Dictionary template_values = get("_template_environment_values");
		set("_has_scene_environment_override",
				captured && (scene_environment != template_environment || environment_values(scene_environment) != template_values));
	}
	set("_template_environment", Variant());
	Dictionary captured_values = get("_template_environment_values");
	captured_values.clear();
	set("_applying_startup_configuration", true);
	call("_apply_configuration");
	set("_applying_startup_configuration", false);
	sync_environment_resources();
	const auto *sun = Object::cast_to<DirectionalLight3D>(get("_sun"));
	const auto *moon = Object::cast_to<DirectionalLight3D>(get("_moon"));
	const auto *lightning = Object::cast_to<DirectionalLight3D>(get("_lightning"));
	auto *weather = get_weather_simulation();
	const Ref<ShaderMaterial> material = get("_sky_material");
	if (!sun || !moon || !lightning || !weather || material.is_null()) {
		set("_sky_material", Variant());
		UtilityFunctions::push_warning("DynamicSky needs the children and resources from dynamic_sky.tscn.");
		set_process(false);
		return;
	}
	apply_authored_render_modes();
	set("_sheet_light_base_color", lightning->get_color());
	synchronize_particle_draw_distance();
	const Ref<Resource> play_preset = apply_play_environment();
	const bool system_time = get("use_system_time");
	if (system_time) {
		synchronize_system_time();
	}
	reset_sky_clock();
	weather->reset_starting_conditions();
	weather->apply(play_preset.is_valid() ? play_preset : Ref<Resource>(call("_starting_profile")));
	if (play_preset.is_valid()) {
		weather->begin_play_preset();
	}
	synchronize_monthly_schedule();
	const Ref<Resource> clouds = get("cloud_settings");
	Dictionary cloud_parameters = get("_cloud_authored_parameters");
	cloud_parameters.assign(clouds.is_valid() ? Dictionary(clouds->call("get_shader_parameters")) : Dictionary());
	refresh_cloud_startup_offsets();
	const bool editor = editor_hint();
	if (!editor) {
		if (Object *binding = get("_material_weather")) {
			binding->call("bind", this);
		}
	}
	const Ref<Resource> rainbow = get("rainbow_settings");
	connect_once(rainbow.ptr(), "changed", Callable(this, "_rainbow_settings_changed"));
	if (Object *exposure = get("_exposure")) {
		exposure->set("settings", get("exposure_settings"));
	}
	set("_cloud_clock_origin", absolute_hour());
	connect_once(get("_modifiers"), "changed", Callable(this, "_apply_sky"));
	if (!editor) {
		add_to_group(RIG_GROUP);
		connect_once(get("_strikes"), "struck", Callable(this, "_on_lightning_struck"));
		if (Object *airborne = get("_airborne")) {
			airborne->call("bind_environment", get("_environment"));
		}
	}
	refresh_view_weather();
	apply_sky();
	apply_weather_effects(0.0);
	set_process(!editor || system_time);
	SkyLiveWeatherNative::attach_kit_preview(this);
	if (!editor) {
		SkyLiveWeatherNative::attach(this);
	}
}

void SkyRigNative::exit_rig() {
	SkyLiveWeatherNative::detach_kit_preview(this);
	if (!editor_hint()) {
		SkyLiveWeatherNative::detach(this);
	}
	if (auto *scheduler = get_radial_storm_scheduler()) {
		scheduler->stop();
	}
	if (Object *lighting = get("_planet_lighting")) {
		lighting->call("clear");
	}
	restore_authored_sky_parameters();
	if (Object *adapter = get("_editor_sky_material")) {
		adapter->call("clear");
	}
	restore_authored_height_fog();
	restore_authored_volumetric_fog();
	restore_atmospheric_lighting();
	clear_interior();
	if (Object *binding = get("_material_weather")) {
		binding->call("unbind");
	}
	if (editor_hint()) {
		if (Object *preview = get("_preview_material_weather")) {
			preview->call("clear");
		}
	}
	apply_underwater_fog_mask(false);
}

void SkyRigNative::apply_effect_authoring(const Dictionary &bindings) {
	Dictionary fallbacks = get("_effect_fallbacks");
	for (const Variant &field : bindings.keys()) {
		const Array binding = bindings[field];
		Node *component = get_node_or_null(binding[0]);
		if (!component) {
			continue;
		}
		const StringName name = field;
		const Ref<Resource> authored = get(name);
		connect_once(authored.ptr(), "changed", Callable(this, "_effect_settings_changed"));
		const StringName target = binding[1];
		if (!target.is_empty()) {
			if (!fallbacks.has(field)) {
				fallbacks[field] = component->get(target);
			}
			const Variant value = authored.is_valid() ? Variant(authored) : fallbacks[field];
			if (component->get(target) != value) {
				component->set(target, value);
			}
		} else if (authored.is_valid()) {
			Dictionary values = fallbacks.get(field, Dictionary());
			bool changed = false;
			for (const Variant &entry : authored->get_property_list()) {
				const Dictionary property = entry;
				const int64_t usage = property[StringName("usage")];
				const StringName property_name = property[StringName("name")];
				if (!(usage & PROPERTY_USAGE_STORAGE) || property_name == StringName("script") || String(property_name).begins_with("resource_")) {
					continue;
				}
				const Variant previous = component->get(property_name);
				if (!values.has(property_name)) {
					values[property_name] = previous;
				}
				const Variant next = authored->get(property_name);
				if (previous != next) {
					component->set(property_name, next);
					changed = true;
				}
			}
			fallbacks[field] = values;
			if (changed && name == StringName("cloud_shadow_settings")) {
				component->call("request_refresh");
			}
		} else if (fallbacks.has(field)) {
			const Dictionary values = fallbacks[field];
			for (const Variant &property : values.keys()) {
				component->set(property, values[property]);
			}
		}
	}
	if (Node *precipitation = get_node_or_null(NodePath("Precipitation"))) {
		precipitation->set("camera_override", get("precipitation_camera"));
		precipitation->set("surface_collision_enabled", get("precipitation_surface_collision"));
		precipitation->set("enable_snow_contact", get("snow_contact_enabled"));
	}
	if (Node *screen = get_node_or_null(NodePath("ScreenWeather"))) {
		screen->set("camera_override", get("screen_camera"));
	}
	if (Node *shake = get_node_or_null(NodePath("WindCameraShake"))) {
		shake->set("camera_override", get("wind_shake_camera"));
		shake->set("sky_rig", this);
		shake->set("enabled", get("wind_shake_enabled"));
	}
	if (Node *debris = get_node_or_null(NodePath("WindDebris"))) {
		debris->set("camera_override", get("wind_debris_camera"));
	}
	if (Node *audio = get_node_or_null(NodePath("WeatherAudio"))) {
		audio->set("listener_override", get("audio_listener"));
	}
	if (Node *strikes = get_node_or_null(NodePath("LightningStrikes"))) {
		strikes->set("observer", get("lightning_observer"));
	}
	if (is_node_ready()) {
		synchronize_particle_draw_distance();
	}
	synchronize_preview_effect_settings();
}

void SkyRigNative::apply_configuration(const Array &reference_fields) {
	const Ref<Resource> configuration = get("configuration");
	if (configuration.is_null()) {
		return;
	}
	const Dictionary authored = configuration->call("get_scalar_values");
	const Dictionary previous = get("_configuration_values");
	for (const Variant &field : authored.keys()) {
		if (!previous.has(field) || previous[field] != authored[field]) {
			set(field, authored[field]);
		}
	}
	set("_configuration_values", authored);
	Dictionary references = get("_configuration_references");
	for (const Variant &field : reference_fields) {
		const Variant value = configuration->get(field);
		if (!references.has(field) || references[field] != value) {
			if (value.get_type() == Variant::ARRAY) {
				set(field, Array(value).duplicate());
				references[field] = Array(value).duplicate();
			} else {
				set(field, value);
				references[field] = value;
			}
		}
	}
	const StringName environment_name("environment");
	const Ref<Environment> configured = configuration->get(environment_name);
	if (!references.has(environment_name) || references[environment_name] != Variant(configured)) {
		auto *world = Object::cast_to<WorldEnvironment>(get_node_or_null(NodePath("WorldEnvironment")));
		const Ref<Environment> target = configured.is_valid() ? configured : Ref<Environment>(get("_scene_environment"));
		if (world && target.is_valid() && (!bool(get("_applying_startup_configuration")) || !bool(get("_has_scene_environment_override")))) {
			world->set_environment(target);
		}
		references[environment_name] = configured;
	}
	sync_environment_resources();
	call("_apply_effect_authoring");
	const int64_t quality = get("volumetric_quality");
	if (quality >= 0) {
		set_sky_parameter("volumetric_quality", quality);
	}
	const auto *weather = get_weather_simulation();
	if (is_node_ready() && weather && !weather->get_current().is_empty()) {
		refresh_view_weather();
		apply_sky();
		apply_weather_effects(0.0);
	}
	notify_property_list_changed();
}

void SkyRigNative::sync_environment_resources() {
	const bool editor = editor_hint();
	if (editor && !is_inside_tree()) {
		return;
	}
	const auto *world = Object::cast_to<WorldEnvironment>(get_node_or_null(NodePath("WorldEnvironment")));
	const Ref<Environment> active_environment = world ? world->get_environment() : Ref<Environment>();
	const Ref<Sky> active_sky = active_environment.is_valid() ? active_environment->get_sky() : Ref<Sky>();
	const Ref<ShaderMaterial> active_material = active_sky.is_valid() ? Ref<ShaderMaterial>(active_sky->get_material()) : Ref<ShaderMaterial>();
	Object *adapter = get("_editor_sky_material");
	const bool preview_needs_rebind = editor && adapter && active_material.is_valid() && active_material->get_shader().is_valid() &&
			!bool(adapter->call("is_bound_to", active_sky, active_material, this));
	const Ref<Environment> previous = get("_environment");
	if (active_environment == previous && Variant(active_sky) == get("_native_sky") &&
			Variant(active_material) == get("_native_sky_material") && !preview_needs_rebind) {
		return;
	}
	if (Object *modifiers = get("_modifiers")) {
		modifiers->call("restore_base");
	}
	restore_authored_sky_parameters();
	if (adapter) {
		adapter->call("clear");
	}
	apply_underwater_fog_mask(false);
	if (!editor) {
		if (Object *airborne = get("_airborne")) {
			airborne->call("bind_environment", active_environment);
		}
	}
	if (active_environment != previous) {
		restore_authored_height_fog();
		restore_authored_volumetric_fog();
		restore_atmospheric_lighting();
		if (Object *exposure = get("_exposure")) {
			exposure->call("clear_exposure_bias");
		}
	}
	set("_environment", active_environment);
	set("_native_sky", active_sky);
	set("_native_sky_material", active_material);
	set("_sky_material", editor && adapter ? adapter->call("bind", active_sky, active_material, this) : Variant(active_material));
	apply_authored_render_modes();
}

void SkyRigNative::apply_authored_render_modes() {
	const int64_t cloud = get("cloud_mode");
	const int64_t color = get("color_mode");
	const int64_t quality = get("volumetric_quality");
	if (cloud >= 0) {
		set_sky_parameter("cloud_mode", cloud);
	}
	if (color >= 0) {
		set_sky_parameter("sky_color_mode", color);
	}
	if (quality >= 0) {
		set_sky_parameter("volumetric_quality", quality);
	}
}

Ref<Resource> SkyRigNative::resolve_starting_profile(const Ref<Resource> &fallback) {
	Ref<Resource> base = get("start_weather");
	if (base.is_null()) {
		base = fallback;
	}
	const Ref<DynamicSkyClimate> climate = get("climate");
	if (climate.is_valid() && climate->get_automatic_weather_enabled() && climate->has_monthly_forecast()) {
		const Ref<DynamicSkyWeather> monthly = climate->get_monthly_weather(civil_date_at(absolute_hour()));
		if (monthly.is_valid()) {
			const Ref<Resource> overrides = get("start_weather_overrides");
			return bool(get("override_start_weather")) && overrides.is_valid() ? Ref<Resource>(overrides->call("resolve", SkyLiveWeatherNative::preview_profile(monthly))) : Ref<Resource>(monthly);
		}
	}
	const Ref<Resource> overrides = get("start_weather_overrides");
	if (!bool(get("override_start_weather")) || overrides.is_null()) {
		return base;
	}
	Ref<Resource> resolved = get("_resolved_start_weather");
	if (resolved.is_null()) {
		resolved = overrides->call("resolve", SkyLiveWeatherNative::preview_profile(base));
		set("_resolved_start_weather", resolved);
	}
	return resolved;
}

void SkyRigNative::start_weather_changed() {
	set("_resolved_start_weather", Variant());
	if (is_node_ready() && editor_hint()) {
		if (auto *weather = get_weather_simulation()) {
			const Ref<Resource> profile = call("_starting_profile");
			weather->apply(profile);
			set("_preview_material_refresh", 0.0);
			refresh_view_weather();
			apply_sky();
			emit_signal("editor_weather_authored", profile);
		}
	}
}

void SkyRigNative::celestial_changed() {
	Dictionary astronomy = get("_astronomy_state");
	astronomy.clear();
	set("_preview_material_refresh", 0.0);
	if (bool(get("_advancing_clock"))) {
		return;
	}
	reset_sky_clock();
	Ref<Resource> forecast_profile;
	if (is_node_ready() && !bool(get("_applying_startup_configuration"))) {
		if (auto *weather = get_weather_simulation()) {
			forecast_profile = advance_climate(0.0, 0.0, *weather);
		}
	}
	redraw_authored_sky();
	if (forecast_profile.is_valid()) {
		apply_weather_effects(0.0);
		emit_signal("weather_transition_finished", forecast_profile);
	}
}

void SkyRigNative::redraw_authored_sky() {
	if (is_node_ready() && !bool(get("_applying_startup_configuration"))) {
		apply_sky();
	}
}

void SkyRigNative::clock_settings_changed() {
	if (is_node_ready()) {
		notify_property_list_changed();
	}
	celestial_changed();
}

void SkyRigNative::cloud_authoring_changed() {
	const Ref<Resource> clouds = get("cloud_settings");
	Dictionary parameters = get("_cloud_authored_parameters");
	parameters.assign(clouds.is_valid() ? Dictionary(clouds->call("get_shader_parameters")) : Dictionary());
	refresh_cloud_startup_offsets();
	redraw_authored_sky();
}

void SkyRigNative::refresh_cloud_startup_offsets() {
	const Ref<Resource> clouds = get("cloud_settings");
	set("_cloud_startup_offsets", clouds.is_valid() ? clouds->call("startup_offsets", !editor_hint(), get("_cloud_run_seed")) : Variant(Vector3()));
}

void SkyRigNative::planets_changed() {
	set("_planet_parameters_dirty", true);
	const Array planets = get("additional_planets");
	bool follows_celestials = false;
	for (const Variant &entry : planets) {
		const Ref<Resource> planet = entry;
		if (planet.is_valid() && int(planet->get("placement")) == 1 && int(planet->get("relative_target")) != 0) {
			follows_celestials = true;
			break;
		}
	}
	set("_planets_follow_celestials", follows_celestials);
	redraw_authored_sky();
}

void SkyRigNative::update_planet_parameters(Vector3 sun, Vector3 moon) {
	const bool anchors_moved = bool(get("_planets_follow_celestials")) &&
			(Vector3(get("_planet_sun_direction")) != sun || Vector3(get("_planet_moon_direction")) != moon);
	if (!bool(get("_planet_parameters_dirty")) && !anchors_moved) {
		return;
	}
	const Dictionary resolved = SkyPlanetResolverNative::resolve(get("additional_planets"), sun, moon);
	set("_planet_parameters_dirty", false);
	set("_planet_sun_direction", sun);
	set("_planet_moon_direction", moon);
	set("_planet_parameters", resolved[StringName("parameters")]);
	if (Object *lighting = get("_planet_lighting")) {
		lighting->call("set_sources", resolved[StringName("lights")]);
	}
	const Variant warnings = resolved[StringName("warnings")];
	if (get("_planet_warnings") != warnings) {
		set("_planet_warnings", warnings);
		if (editor_hint() && is_inside_tree()) {
			update_configuration_warnings();
		}
	}
}

double SkyRigNative::get_authored_sky_number(const StringName &parameter, double fallback) const {
	const Dictionary bases = get("_sky_parameter_bases");
	const Ref<ShaderMaterial> material = get("_sky_material");
	const Variant value = bases.get(parameter, material.is_valid() ? material->get_shader_parameter(parameter) : Variant());
	return value.get_type() == Variant::NIL ? fallback : double(value);
}

void SkyRigNative::apply_authored_sky_parameters(Vector3 sun, double coverage, const Dictionary &lighting) {
	const Dictionary authored = get("_cloud_authored_parameters");
	Dictionary parameters = authored.duplicate();
	parameters.merge(get("_planet_parameters"));
	parameters.merge(lighting);
	const Ref<Resource> clouds = get("cloud_settings");
	if (clouds.is_valid()) {
		const double elapsed_hours = absolute_hour() - double(get("_cloud_clock_origin"));
		const StringName phase("cloud_formation_phase");
		const StringName yaw("static_cloud_yaw_degrees");
		const double base_phase = get_authored_sky_number(phase, 0.37);
		const double base_yaw = get_authored_sky_number(yaw, 0.0);
		const double next_phase = clouds->call("formation_phase_at", get("_cloud_startup_offsets"), parameters.get(phase, base_phase),
				get("_cloud_motion_seconds"), elapsed_hours);
		const double next_yaw = clouds->call("static_yaw_at", parameters.get(yaw, base_yaw),
				get("_cloud_motion_seconds"), elapsed_hours);
		if (parameters.has(phase) || !Math::is_equal_approx(next_phase, base_phase)) {
			parameters[phase] = next_phase;
		}
		if (parameters.has(yaw) || !Math::is_equal_approx(next_yaw, base_yaw)) {
			parameters[yaw] = next_yaw;
		}
	}
	const Ref<Resource> celestial = get("celestial_settings");
	const Ref<Resource> look = get("look_settings");
	if (celestial.is_valid()) {
		parameters.merge(celestial->call("get_shader_parameters", sun));
	}
	if (look.is_valid()) {
		parameters.merge(look->call("get_shader_parameters", coverage));
	}
	Dictionary bases = get("_sky_parameter_bases");
	for (const Variant &parameter : bases.keys()) {
		if (!parameters.has(parameter)) {
			set_sky_parameter(parameter, bases[parameter]);
			bases.erase(parameter);
		}
	}
	const Ref<ShaderMaterial> material = get("_sky_material");
	for (const Variant &parameter : parameters.keys()) {
		if (!bases.has(parameter)) {
			bases[parameter] = material->get_shader_parameter(parameter);
		}
		set_sky_parameter(parameter, parameters[parameter]);
	}
}

void SkyRigNative::restore_authored_sky_parameters() {
	Dictionary bases = get("_sky_parameter_bases");
	for (const Variant &parameter : bases.keys()) {
		set_sky_parameter(parameter, bases[parameter]);
	}
	bases.clear();
}

void SkyRigNative::rainbow_settings_changed() {
	if (!is_node_ready()) {
		return;
	}
	const Ref<Resource> rainbow = get("rainbow_settings");
	if (rainbow.is_null() || !bool(rainbow->get("enabled"))) {
		set("_rainbow_moisture", 0.0);
	}
	apply_sky();
}

} // namespace dynamic_sky

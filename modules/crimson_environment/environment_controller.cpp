/**************************************************************************/
/*  environment_controller.cpp                                            */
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

#include "environment_controller.h"

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "scene/3d/light_3d.h"
#include "scene/3d/world_environment.h"
#include "scene/main/viewport.h"
#include "scene/resources/3d/sky_material.h"
#include "scene/resources/3d/world_3d.h"
#include "scene/resources/environment.h"
#include "scene/resources/sky.h"
#include "servers/rendering/rendering_server.h"

void EnvironmentController::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_world_environment_path", "path"), &EnvironmentController::set_world_environment_path);
	ClassDB::bind_method(D_METHOD("get_world_environment_path"), &EnvironmentController::get_world_environment_path);
	ClassDB::bind_method(D_METHOD("set_sun_path", "path"), &EnvironmentController::set_sun_path);
	ClassDB::bind_method(D_METHOD("get_sun_path"), &EnvironmentController::get_sun_path);
	ClassDB::bind_method(D_METHOD("set_weather_presets", "presets"), &EnvironmentController::set_weather_presets);
	ClassDB::bind_method(D_METHOD("get_weather_presets"), &EnvironmentController::get_weather_presets);
	ClassDB::bind_method(D_METHOD("set_initial_weather", "index"), &EnvironmentController::set_initial_weather);
	ClassDB::bind_method(D_METHOD("get_initial_weather"), &EnvironmentController::get_initial_weather);
	ClassDB::bind_method(D_METHOD("set_start_hour", "hour"), &EnvironmentController::set_start_hour);
	ClassDB::bind_method(D_METHOD("get_start_hour"), &EnvironmentController::get_start_hour);
	ClassDB::bind_method(D_METHOD("set_game_minutes_per_second", "rate"), &EnvironmentController::set_game_minutes_per_second);
	ClassDB::bind_method(D_METHOD("get_game_minutes_per_second"), &EnvironmentController::get_game_minutes_per_second);
	ClassDB::bind_method(D_METHOD("set_sun_path_azimuth_degrees", "degrees"), &EnvironmentController::set_sun_path_azimuth_degrees);
	ClassDB::bind_method(D_METHOD("get_sun_path_azimuth_degrees"), &EnvironmentController::get_sun_path_azimuth_degrees);
	ClassDB::bind_method(D_METHOD("set_noon_sun_elevation_degrees", "degrees"), &EnvironmentController::set_noon_sun_elevation_degrees);
	ClassDB::bind_method(D_METHOD("get_noon_sun_elevation_degrees"), &EnvironmentController::get_noon_sun_elevation_degrees);

	ClassDB::bind_method(D_METHOD("set_current_hour", "hour"), &EnvironmentController::set_current_hour);
	ClassDB::bind_method(D_METHOD("get_current_hour"), &EnvironmentController::get_current_hour);
	ClassDB::bind_method(D_METHOD("set_weather", "index"), &EnvironmentController::set_weather);
	ClassDB::bind_method(D_METHOD("play_weather_transition", "from", "to", "seconds"), &EnvironmentController::play_weather_transition);
	ClassDB::bind_method(D_METHOD("get_weather_transition_progress"), &EnvironmentController::get_weather_transition_progress);
	ClassDB::bind_method(D_METHOD("is_weather_transition_playing"), &EnvironmentController::is_weather_transition_playing);

	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "world_environment_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "WorldEnvironment"), "set_world_environment_path", "get_world_environment_path");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "sun_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "DirectionalLight3D"), "set_sun_path", "get_sun_path");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "weather_presets", PROPERTY_HINT_ARRAY_TYPE, "WeatherPreset"), "set_weather_presets", "get_weather_presets");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "initial_weather", PROPERTY_HINT_RANGE, "0,16,1,or_greater"), "set_initial_weather", "get_initial_weather");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "start_hour", PROPERTY_HINT_RANGE, "0,23.99,0.01,suffix:h"), "set_start_hour", "get_start_hour");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "game_minutes_per_second", PROPERTY_HINT_RANGE, "0,60,0.01,or_greater"), "set_game_minutes_per_second", "get_game_minutes_per_second");
	ADD_GROUP("Sun", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sun_path_azimuth_degrees", PROPERTY_HINT_RANGE, "-180,180,0.1,suffix:°"), "set_sun_path_azimuth_degrees", "get_sun_path_azimuth_degrees");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "noon_sun_elevation_degrees", PROPERTY_HINT_RANGE, "1,89,0.1,suffix:°"), "set_noon_sun_elevation_degrees", "get_noon_sun_elevation_degrees");
	ADD_SIGNAL(MethodInfo("preview_settings_changed"));
}

void EnvironmentController::_validate_property(PropertyInfo &p_property) const {
	if (p_property.name != "initial_weather") {
		return;
	}
	PackedStringArray choices;
	for (int i = 0; i < weather_presets.size(); ++i) {
		const Ref<WeatherPreset> preset = weather_presets[i];
		if (preset.is_valid()) {
			String label = preset->get_name();
			if (label.is_empty()) {
				label = preset->get_path().get_file().get_basename();
			}
			if (label.is_empty()) {
				label = vformat(RTR("Weather %d"), i + 1);
			}
			choices.push_back(label.replace(",", " ").replace(":", " ") + ":" + itos(i));
		}
	}
	if (!choices.is_empty()) {
		p_property.hint = PROPERTY_HINT_ENUM;
		p_property.hint_string = String(",").join(choices);
	}
}

void EnvironmentController::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_READY: {
			if (!Engine::get_singleton()->is_editor_hint()) {
				_reset_state();
				_apply_state();
				set_process_internal(true);
			}
		} break;
		case NOTIFICATION_INTERNAL_PROCESS: {
			_tick(get_process_delta_time());
		} break;
		case NOTIFICATION_EXIT_TREE: {
			set_process_internal(false);
			_stop_rendering(true);
			preview_active = false;
			preview_clock_running = false;
		} break;
	}
}

bool EnvironmentController::_start_rendering() {
	const WorldEnvironment *environment_node = Object::cast_to<WorldEnvironment>(get_node_or_null(world_environment_path));
	DirectionalLight3D *sun = Object::cast_to<DirectionalLight3D>(get_node_or_null(sun_path));
	if (!environment_node || !sun || !sun->is_inside_tree() || environment_node->get_environment().is_null()) {
		return false;
	}
	const Ref<World3D> world = get_viewport()->find_world_3d();
	if (world.is_null() || world->get_environment() != environment_node->get_environment()) {
		return false;
	}

	// Drive temporary rendering objects so scrubbing cannot save a light transform
	// or overwrite an Environment or Sky resource shared with another scene.
	authored_environment = world->get_environment();
	render_environment = authored_environment->duplicate();
	const Ref<Sky> authored_sky = authored_environment->get_sky();
	Ref<Sky> sky;
	if (authored_sky.is_valid()) {
		sky = authored_sky->duplicate();
		const Ref<ProceduralSkyMaterial> procedural = authored_sky->get_material();
		if (procedural.is_valid()) {
			render_sky = procedural->duplicate();
		}
	} else {
		sky.instantiate();
	}
	if (render_sky.is_null()) {
		render_sky.instantiate();
	}
	sky->set_material(render_sky);
	sky->set_process_mode(Sky::PROCESS_MODE_REALTIME);
	sky->set_radiance_size(Sky::RADIANCE_SIZE_256);
	render_environment->set_background(Environment::BG_SKY);
	render_environment->set_sky(sky);
	render_environment->set_ambient_source(Environment::AMBIENT_SOURCE_COLOR);
	render_environment->set_ambient_light_sky_contribution(0.0);
	// Weather fog shades the landscape. The authored horizon supplies its sky color.
	render_environment->set_fog_sky_affect(0.0);

	render_sun = Object::cast_to<DirectionalLight3D>(sun->duplicate(0));
	for (int i = render_sun->get_child_count() - 1; i >= 0; --i) {
		memdelete(render_sun->get_child(i));
	}
	render_sun->set_name(SNAME("EnvironmentSun"));
	add_child(render_sun, false, INTERNAL_MODE_BACK);
	authored_sun_id = sun->get_instance_id();
	RenderingServer::get_singleton()->instance_set_visible(sun->get_instance(), false);

	render_world = world;
	render_world->set_environment(render_environment);
	return true;
}

void EnvironmentController::_stop_rendering(bool p_exiting_tree) {
	if (render_world.is_valid() && render_world->get_environment() == render_environment) {
		render_world->set_environment(authored_environment);
	}
	if (DirectionalLight3D *sun = ObjectDB::get_instance<DirectionalLight3D>(authored_sun_id)) {
		RenderingServer::get_singleton()->instance_set_visible(sun->get_instance(), sun->is_visible_in_tree());
	}
	if (render_sun) {
		render_sun->hide();
		if (!p_exiting_tree) {
			remove_child(render_sun);
		}
		render_sun->queue_free();
		render_sun = nullptr;
	}
	authored_sun_id = ObjectID();
	render_sky.unref();
	render_environment.unref();
	authored_environment.unref();
	render_world.unref();
}

void EnvironmentController::_reset_state() {
	current_hour = start_hour;
	weather_to = initial_weather;
	if (!_valid_weather(weather_to)) {
		for (int i = 0; i < weather_presets.size(); ++i) {
			if (_valid_weather(i)) {
				weather_to = i;
				break;
			}
		}
	}
	weather_from = weather_to;
	transition_progress = 1.0;
	transition_seconds = 0.0;
	state_dirty = true;
}

bool EnvironmentController::_valid_weather(int p_index) const {
	return p_index >= 0 && p_index < weather_presets.size() && Ref<WeatherPreset>(weather_presets[p_index]).is_valid();
}

void EnvironmentController::_apply_state() {
	state_dirty = false;
	if (!is_inside_tree() || (Engine::get_singleton()->is_editor_hint() && !preview_active) || !_valid_weather(weather_from) || !_valid_weather(weather_to)) {
		return;
	}
	if (render_environment.is_null() && !_start_rendering()) {
		return;
	}

	const Ref<WeatherPreset> from = weather_presets[weather_from];
	const Ref<WeatherPreset> to = weather_presets[weather_to];
	const real_t day_phase = current_hour / 24.0;
	const WeatherPreset::Sample a = from->sample(day_phase);
	const WeatherPreset::Sample b = from == to ? a : to->sample(day_phase);
	const real_t weight = transition_progress;

	const Color top = a.sky_top.lerp(b.sky_top, weight);
	const Color horizon = a.sky_horizon.lerp(b.sky_horizon, weight);
	const Color sun_color = a.sun_color.lerp(b.sun_color, weight);
	const float sun_energy = Math::lerp(a.sun_energy, b.sun_energy, weight);
	const float fog_density = Math::lerp(a.fog_density, b.fog_density, weight);
	render_sky->set_sky_top_color(top);
	render_sky->set_sky_horizon_color(horizon);
	render_sky->set_ground_bottom_color(top);
	render_sky->set_ground_horizon_color(horizon);
	render_environment->set_ambient_light_color(a.ambient_color.lerp(b.ambient_color, weight));
	render_environment->set_ambient_light_energy(Math::lerp(a.ambient_energy, b.ambient_energy, weight));
	render_environment->set_fog_light_color(a.fog_color.lerp(b.fog_color, weight));
	render_environment->set_fog_density(fog_density);
	render_environment->set_fog_enabled(fog_density > 0.0f);

	const real_t angle = (current_hour - 6.0) / 24.0 * Math::TAU;
	const real_t elevation = Math::deg_to_rad(noon_sun_elevation_degrees);
	const Vector3 noon(0.0, Math::sin(elevation), -Math::cos(elevation));
	const Vector3 east(1.0, 0.0, 0.0);
	const Basis orientation(Vector3(0, 1, 0), Math::deg_to_rad(sun_path_azimuth_degrees));
	const Vector3 direction = orientation.xform(east * Math::cos(angle) + noon * Math::sin(angle));
	render_sun->set_global_basis(Basis::looking_at(-direction));
	render_sun->set_color(sun_color);
	render_sun->set_param(Light3D::PARAM_ENERGY, sun_energy);
}

void EnvironmentController::_tick(double p_delta) {
	const bool clock_running = !Engine::get_singleton()->is_editor_hint() || preview_clock_running;
	if (clock_running && game_minutes_per_second > 0.0) {
		current_hour = Math::fposmod(current_hour + p_delta * game_minutes_per_second / 60.0, 24.0);
		state_dirty = true;
	}
	if (transition_seconds > 0.0) {
		transition_progress = MIN(transition_progress + p_delta / transition_seconds, 1.0);
		if (transition_progress >= 1.0) {
			transition_seconds = 0.0;
		}
		state_dirty = true;
	}
	if (render_world.is_valid() && render_world->get_environment() != render_environment) {
		_stop_rendering();
		state_dirty = true;
	}
	if (state_dirty) {
		_apply_state();
	}
}

void EnvironmentController::_set_weather_pair(int p_from, int p_to, double p_progress, double p_duration) {
	if (!_valid_weather(p_from) || !_valid_weather(p_to) || !Math::is_finite(p_progress) || !Math::is_finite(p_duration)) {
		return;
	}
	weather_from = p_from;
	weather_to = p_to;
	transition_progress = CLAMP(p_progress, 0.0, 1.0);
	transition_seconds = MAX(p_duration, 0.0);
	_apply_state();
}

void EnvironmentController::set_world_environment_path(const NodePath &p_path) {
	if (p_path != world_environment_path) {
		_stop_rendering();
		world_environment_path = p_path;
		state_dirty = true;
		update_configuration_warnings();
	}
}

void EnvironmentController::set_sun_path(const NodePath &p_path) {
	if (p_path != sun_path) {
		_stop_rendering();
		sun_path = p_path;
		state_dirty = true;
		update_configuration_warnings();
	}
}

void EnvironmentController::_on_preset_changed() {
	state_dirty = true;
}

void EnvironmentController::set_weather_presets(const TypedArray<WeatherPreset> &p_presets) {
	const Callable changed = callable_mp(this, &EnvironmentController::_on_preset_changed);
	for (int i = 0; i < weather_presets.size(); ++i) {
		const Ref<WeatherPreset> preset = weather_presets[i];
		if (preset.is_valid() && preset->is_connected(CoreStringName(changed), changed)) {
			preset->disconnect(CoreStringName(changed), changed);
		}
	}
	weather_presets = p_presets;
	for (int i = 0; i < weather_presets.size(); ++i) {
		const Ref<WeatherPreset> preset = weather_presets[i];
		if (preset.is_valid() && !preset->is_connected(CoreStringName(changed), changed)) {
			preset->connect(CoreStringName(changed), changed);
		}
	}
	if (!_valid_weather(weather_from) || !_valid_weather(weather_to)) {
		const double hour = current_hour;
		_reset_state();
		current_hour = hour;
	}
	if (!_valid_weather(weather_from)) {
		_stop_rendering();
	}
	state_dirty = true;
	update_configuration_warnings();
	notify_property_list_changed();
	emit_signal(SNAME("preview_settings_changed"));
}

void EnvironmentController::set_initial_weather(int p_index) {
	initial_weather = MAX(p_index, 0);
	update_configuration_warnings();
	emit_signal(SNAME("preview_settings_changed"));
}

void EnvironmentController::set_start_hour(double p_hour) {
	ERR_FAIL_COND(!Math::is_finite(p_hour));
	start_hour = Math::fposmod(p_hour, 24.0);
}

void EnvironmentController::set_game_minutes_per_second(double p_rate) {
	ERR_FAIL_COND(!Math::is_finite(p_rate) || p_rate < 0.0);
	game_minutes_per_second = p_rate;
}

void EnvironmentController::set_sun_path_azimuth_degrees(double p_degrees) {
	ERR_FAIL_COND(!Math::is_finite(p_degrees));
	sun_path_azimuth_degrees = p_degrees;
	state_dirty = true;
}

void EnvironmentController::set_noon_sun_elevation_degrees(double p_degrees) {
	ERR_FAIL_COND(!Math::is_finite(p_degrees));
	noon_sun_elevation_degrees = CLAMP(p_degrees, 1.0, 89.0);
	state_dirty = true;
}

void EnvironmentController::set_current_hour(double p_hour) {
	ERR_FAIL_COND(!Math::is_finite(p_hour));
	current_hour = Math::fposmod(p_hour, 24.0);
	_apply_state();
}

void EnvironmentController::set_weather(int p_index) {
	_set_weather_pair(p_index, p_index, 1.0, 0.0);
}

void EnvironmentController::play_weather_transition(int p_from, int p_to, double p_seconds) {
	_set_weather_pair(p_from, p_to, p_seconds > 0.0 ? 0.0 : 1.0, p_seconds);
}

void EnvironmentController::begin_preview() {
	if (preview_active || !is_inside_tree() || !Engine::get_singleton()->is_editor_hint()) {
		return;
	}
	preview_active = true;
	preview_clock_running = false;
	_reset_state();
	_apply_state();
	set_process_internal(true);
}

void EnvironmentController::clear_preview() {
	if (!preview_active) {
		return;
	}
	preview_active = false;
	preview_clock_running = false;
	set_process_internal(false);
	_reset_state();
	_stop_rendering();
}

void EnvironmentController::set_preview_hour(double p_hour) {
	begin_preview();
	set_current_hour(p_hour);
}

void EnvironmentController::set_preview_clock_running(bool p_running) {
	begin_preview();
	preview_clock_running = p_running;
}

void EnvironmentController::set_preview_weather(int p_index) {
	begin_preview();
	set_weather(p_index);
}

void EnvironmentController::play_preview_weather_transition(int p_from, int p_to, double p_seconds) {
	begin_preview();
	play_weather_transition(p_from, p_to, p_seconds);
}

void EnvironmentController::scrub_preview_weather_transition(int p_from, int p_to, double p_progress) {
	begin_preview();
	_set_weather_pair(p_from, p_to, p_progress, 0.0);
}

PackedStringArray EnvironmentController::get_configuration_warnings() const {
	PackedStringArray warnings = Node::get_configuration_warnings();
	if (is_inside_tree()) {
		const WorldEnvironment *environment_node = Object::cast_to<WorldEnvironment>(get_node_or_null(world_environment_path));
		if (!environment_node || environment_node->get_environment().is_null()) {
			warnings.push_back(RTR("Assign a WorldEnvironment node with an Environment resource."));
		}
		if (!Object::cast_to<DirectionalLight3D>(get_node_or_null(sun_path))) {
			warnings.push_back(RTR("Assign a DirectionalLight3D node to use as the sun."));
		}
	}
	if (!_valid_weather(initial_weather)) {
		warnings.push_back(RTR("Add a WeatherPreset and select its index as Initial Weather."));
	}
	return warnings;
}

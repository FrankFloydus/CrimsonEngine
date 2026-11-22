/**************************************************************************/
/*  crimson_streaming_valley.cpp                                         */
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

#include "crimson_streaming_valley.h"

#include "crimson_valley_geometry.h"

#include "core/config/engine.h"
#include "core/input/input.h"
#include "core/input/input_event.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/light_3d.h"
#include "scene/3d/physics/character_body_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/3d/world_environment.h"
#include "scene/main/scene_tree.h"
#include "scene/main/viewport.h"
#include "scene/resources/3d/capsule_shape_3d.h"
#include "scene/resources/3d/sky_material.h"
#include "scene/resources/environment.h"
#include "scene/resources/sky.h"
#include "servers/display/display_server.h"

namespace {

constexpr double CELL_SIZE = CrimsonValleyGeometry::CELL_SIZE;
constexpr int64_t FAR_REGION_CELL_X = CrimsonValleyGeometry::FAR_REGION_CELLS;
constexpr real_t SPAWN_X = 30.0;
constexpr real_t SPAWN_Z = 60.0;
constexpr real_t WALK_SPEED = 6.0;
constexpr real_t TEST_SPEED = 20.0;
constexpr real_t TEST_END_X = 670.0;
constexpr real_t REBASE_DISTANCE = 250.0;
constexpr real_t RUIN_DETAIL_ENTER = 185.0;
constexpr real_t RUIN_DETAIL_EXIT = 215.0;

} // namespace

void CrimsonStreamingValley::_bind_methods() {
	ClassDB::bind_method(D_METHOD("teleport_to_test_area", "far"), &CrimsonStreamingValley::teleport_to_test_area);
	ClassDB::bind_method(D_METHOD("set_test_walk", "enabled"), &CrimsonStreamingValley::set_test_walk);
	ClassDB::bind_method(D_METHOD("get_diagnostics"), &CrimsonStreamingValley::get_diagnostics);
}

void CrimsonStreamingValley::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_READY: {
			if (Engine::get_singleton()->is_editor_hint()) {
				return;
			}
			_setup_world();
			running = true;
			set_physics_process(true);
			set_process_unhandled_input(graphical);
		} break;
		case NOTIFICATION_PHYSICS_PROCESS: {
			if (running) {
				_physics_step(get_physics_process_delta_time());
			}
		} break;
		case NOTIFICATION_EXIT_TREE: {
			if (running) {
				streamer.shutdown();
				running = false;
				if (graphical) {
					Input::get_singleton()->set_mouse_mode(Input::MouseMode::MOUSE_MODE_VISIBLE);
				}
			}
		} break;
	}
}

void CrimsonStreamingValley::_setup_world() {
	graphical = DisplayServer::get_singleton()->get_name() != "headless";

	Ref<ProceduralSkyMaterial> sky_material;
	sky_material.instantiate();
	sky_material->set_sky_top_color(Color(0.24, 0.43, 0.67));
	sky_material->set_sky_horizon_color(Color(0.78, 0.85, 0.87));
	sky_material->set_ground_horizon_color(Color(0.72, 0.78, 0.79));
	sky_material->set_ground_bottom_color(Color(0.27, 0.31, 0.36));
	Ref<Sky> sky;
	sky.instantiate();
	sky->set_material(sky_material);
	Ref<Environment> environment;
	environment.instantiate();
	environment->set_background(Environment::BG_SKY);
	environment->set_sky(sky);
	environment->set_ambient_source(Environment::AMBIENT_SOURCE_COLOR);
	environment->set_ambient_light_color(Color(0.67, 0.77, 0.89));
	environment->set_ambient_light_energy(0.53);
	environment->set_fog_enabled(true);
	environment->set_fog_light_color(Color(0.71, 0.80, 0.84));
	environment->set_fog_density(0.00028);
	WorldEnvironment *world_environment = memnew(WorldEnvironment);
	world_environment->set_environment(environment);
	add_child(world_environment);

	DirectionalLight3D *sun = memnew(DirectionalLight3D);
	sun->set_color(Color(1.0, 0.91, 0.75));
	sun->set_param(Light3D::PARAM_ENERGY, 1.20);
	sun->set_shadow(true);
	sun->set_rotation_degrees(Vector3(-46, -31, 0));
	add_child(sun);

	Node3D *terrain_root = memnew(Node3D);
	terrain_root->set_name("Terrain");
	add_child(terrain_root);
	streamer.setup(terrain_root);
	props.setup(this);

	player = memnew(CharacterBody3D);
	player->set_name("FirstPersonPlayer");
	player->set_floor_snap_length(0.60);
	player->set_floor_max_angle(Math::deg_to_rad(48.0));
	add_child(player);

	Ref<CapsuleShape3D> capsule;
	capsule.instantiate();
	capsule->set_radius(0.32);
	capsule->set_height(1.80);
	CollisionShape3D *body_shape = memnew(CollisionShape3D);
	body_shape->set_shape(capsule);
	body_shape->set_position(Vector3(0, 0.91, 0));
	player->add_child(body_shape);

	camera = memnew(Camera3D);
	camera->set_position(Vector3(0, 1.66, 0));
	camera->set_fov(76);
	camera->set_near(0.08);
	camera->set_far(1800.0);
	player->add_child(camera);
	camera->make_current();

	if (graphical) {
		hud.setup(this);
		Input::get_singleton()->set_mouse_mode(Input::MouseMode::MOUSE_MODE_CAPTURED);
	}
}

int64_t CrimsonStreamingValley::_cell_x(real_t p_scene_x) const {
	return origin_x + int64_t(Math::floor(double(p_scene_x) / CELL_SIZE));
}

int64_t CrimsonStreamingValley::_cell_z(real_t p_scene_z) const {
	return origin_z + int64_t(Math::floor(double(p_scene_z) / CELL_SIZE));
}

void CrimsonStreamingValley::_start_region(bool p_far) {
	far_region = p_far;
	origin_x = p_far ? FAR_REGION_CELL_X : 0;
	origin_z = 0;
	streamer.set_destination(origin_x, origin_z);
	streamer.set_origin(origin_x, origin_z);

	const float ground = CrimsonValleyGeometry::ground_height(origin_x, origin_z, SPAWN_X, SPAWN_Z);
	player->set_position(Vector3(SPAWN_X, ground + 0.7, SPAWN_Z));
	player->set_rotation(Vector3(0, -Math::PI / 2.0, 0));
	player->set_velocity(Vector3());
	pitch = -0.025;
	camera->set_rotation(Vector3(pitch, 0, 0));
	player->reset_physics_interpolation();

	spawn_ready = false;
	had_ground_contact = false;
	jumping = false;
	test_walk = false;
	interact_requested = false;
	if (ruin) {
		ruin->hide();
		ruin->queue_free();
	}
	ruin_detail = false;
	ruin = CrimsonValleyGeometry::instantiate_ruin(false);
	_place_ruin();
	add_child(ruin);

	props.update(far_region, false, origin_x, origin_z);
	hud_refresh = 0.0;
}

void CrimsonStreamingValley::_physics_step(double p_delta) {
	if (pending_region >= 0) {
		_start_region(pending_region == 1);
		pending_region = -1;
	} else if (!ruin) {
		_start_region(false);
	}

	const Vector3 position = player->get_position();
	const int64_t cell_x = _cell_x(position.x);
	const int64_t cell_z = _cell_z(position.z);
	streamer.update(cell_x, cell_z);
	const bool has_ground = streamer.has_collision(cell_x, cell_z);
	if (!spawn_ready && has_ground) {
		spawn_ready = true;
	}
	props.update(far_region, streamer.has_collision((far_region ? FAR_REGION_CELL_X : 0) + CrimsonValleyProps::CELL_X, CrimsonValleyProps::CELL_Z), origin_x, origin_z);

	if (spawn_ready) {
		Input *input = Input::get_singleton();
		const bool keyboard = graphical && input->get_mouse_mode() == Input::MouseMode::MOUSE_MODE_CAPTURED;
		Vector3 horizontal;
		if (test_walk) {
			const int64_t region_base = far_region ? FAR_REGION_CELL_X : 0;
			if ((origin_x - region_base) * CELL_SIZE + position.x >= TEST_END_X) {
				test_walk = false;
			} else {
				horizontal.x = TEST_SPEED;
			}
		} else if (keyboard) {
			const real_t sideways = int(input->is_physical_key_pressed(Key::D)) - int(input->is_physical_key_pressed(Key::A));
			const real_t forwards = int(input->is_physical_key_pressed(Key::W)) - int(input->is_physical_key_pressed(Key::S));
			horizontal = (player->get_transform().basis.get_column(0) * sideways - player->get_transform().basis.get_column(2) * forwards).limit_length(1) * WALK_SPEED;
		}

		const Vector3 step = horizontal * p_delta;
		if (!horizontal.is_zero_approx() && !streamer.has_collision(_cell_x(position.x + step.x), _cell_z(position.z + step.z))) {
			horizontal = Vector3();
			streaming_wait_ticks++;
		}

		const bool was_on_floor = player->is_on_floor();
		real_t vertical_speed = player->get_velocity().y;
		if (!was_on_floor) {
			vertical_speed = MAX(real_t(-45), vertical_speed - real_t(20.0 * p_delta));
		} else {
			vertical_speed = 0;
		}
		if (!test_walk && keyboard && was_on_floor && input->is_physical_key_pressed(Key::SPACE)) {
			jumping = true;
			vertical_speed = 5.4;
		}
		player->set_velocity(Vector3(horizontal.x, vertical_speed, horizontal.z));
		player->move_and_slide();

		if (!player->is_on_floor() && had_ground_contact && was_on_floor && !jumping && has_ground) {
			player->apply_floor_snap();
			if (!player->is_on_floor()) {
				ground_misses++;
			}
		}
		if (player->is_on_floor()) {
			had_ground_contact = true;
			jumping = false;
		}
		if (interact_requested) {
			props.interact(player->get_position());
			interact_requested = false;
		}
		_shift_origin();
		_update_ruin();
	}

	hud_refresh -= p_delta;
	if (graphical && hud_refresh <= 0) {
		_refresh_hud();
		hud_refresh = 0.10;
	}
}

void CrimsonStreamingValley::_shift_origin() {
	const Vector3 position = player->get_position();
	if (MAX(Math::abs(position.x), Math::abs(position.z)) < REBASE_DISTANCE) {
		return;
	}

	const int64_t new_origin_x = _cell_x(position.x);
	const int64_t new_origin_z = _cell_z(position.z);
	const Vector3 offset((new_origin_x - origin_x) * CELL_SIZE, 0, (new_origin_z - origin_z) * CELL_SIZE);
	origin_x = new_origin_x;
	origin_z = new_origin_z;
	streamer.set_origin(origin_x, origin_z);
	player->set_position(position - offset);
	player->reset_physics_interpolation();
	_place_ruin();
	ruin->reset_physics_interpolation();
	props.update(far_region, streamer.has_collision((far_region ? FAR_REGION_CELL_X : 0) + CrimsonValleyProps::CELL_X, CrimsonValleyProps::CELL_Z), origin_x, origin_z);
	get_tree()->flush_transform_notifications();
	origin_shifts++;
}

void CrimsonStreamingValley::_place_ruin() {
	const int64_t region_base = far_region ? FAR_REGION_CELL_X : 0;
	const int64_t ruin_cell_x = int64_t(Math::floor(CrimsonValleyGeometry::RUIN_X / CELL_SIZE));
	const int64_t ruin_cell_z = int64_t(Math::floor(CrimsonValleyGeometry::RUIN_Z / CELL_SIZE));
	const float height = CrimsonValleyGeometry::ground_height(region_base + ruin_cell_x, ruin_cell_z,
			CrimsonValleyGeometry::RUIN_X - ruin_cell_x * CELL_SIZE, CrimsonValleyGeometry::RUIN_Z - ruin_cell_z * CELL_SIZE);
	ruin->set_position(Vector3((region_base - origin_x) * CELL_SIZE + CrimsonValleyGeometry::RUIN_X,
			height, -origin_z * CELL_SIZE + CrimsonValleyGeometry::RUIN_Z));
}

void CrimsonStreamingValley::_update_ruin() {
	const Vector3 delta = player->get_position() - ruin->get_position();
	const real_t distance_squared = delta.x * delta.x + delta.z * delta.z;
	const bool want_detail = distance_squared <= (ruin_detail ? RUIN_DETAIL_EXIT * RUIN_DETAIL_EXIT : RUIN_DETAIL_ENTER * RUIN_DETAIL_ENTER);
	if (want_detail == ruin_detail) {
		return;
	}
	Node3D *previous = ruin;
	ruin = CrimsonValleyGeometry::instantiate_ruin(want_detail);
	_place_ruin();
	add_child(ruin);
	previous->hide();
	previous->queue_free();
	ruin_detail = want_detail;
	lod_switches++;
}

void CrimsonStreamingValley::_refresh_hud() {
	const Vector3 position = player->get_position();
	const int64_t current_x = _cell_x(position.x);
	const int64_t current_z = _cell_z(position.z);
	PackedInt32Array cells;
	cells.resize(49);
	for (int z = -3; z <= 3; z++) {
		for (int x = -3; x <= 3; x++) {
			const int state = streamer.get_cell_state(current_x + x, current_z + z);
			cells.set((z + 3) * 7 + x + 3, x == 0 && z == 0 && state == 3 ? 4 : state);
		}
	}
	hud.update(get_diagnostics(), cells);
}

void CrimsonStreamingValley::unhandled_input(const Ref<InputEvent> &p_event) {
	if (!running || !graphical) {
		return;
	}

	Input *input = Input::get_singleton();
	const Ref<InputEventMouseMotion> motion = p_event;
	if (motion.is_valid() && input->get_mouse_mode() == Input::MouseMode::MOUSE_MODE_CAPTURED) {
		const Vector2 change = motion->get_relative() * 0.0022;
		player->rotate_y(-change.x);
		pitch = CLAMP(pitch - change.y, real_t(-1.52), real_t(1.52));
		camera->set_rotation(Vector3(pitch, 0, 0));
		return;
	}

	const Ref<InputEventMouseButton> button = p_event;
	if (button.is_valid() && button->is_pressed() && button->get_button_index() == MouseButton::LEFT) {
		input->set_mouse_mode(Input::MouseMode::MOUSE_MODE_CAPTURED);
		return;
	}

	const Ref<InputEventKey> key = p_event;
	if (key.is_null() || !key->is_pressed() || key->is_echo()) {
		return;
	}
	const Key action = key->get_physical_keycode() == Key::NONE ? key->get_keycode() : key->get_physical_keycode();
	switch (action) {
		case Key::KEY_1:
			teleport_to_test_area(false);
			break;
		case Key::KEY_2:
			teleport_to_test_area(true);
			break;
		case Key::T:
			set_test_walk(!test_walk);
			break;
		case Key::F3:
			hud.toggle();
			break;
		case Key::E:
			interact_requested = true;
			break;
		case Key::ESCAPE:
			input->set_mouse_mode(Input::MouseMode::MOUSE_MODE_VISIBLE);
			break;
		default:
			return;
	}
	get_viewport()->set_input_as_handled();
}

void CrimsonStreamingValley::teleport_to_test_area(bool p_far) {
	pending_region = p_far ? 1 : 0;
}

void CrimsonStreamingValley::set_test_walk(bool p_enabled) {
	test_walk = p_enabled;
}

Dictionary CrimsonStreamingValley::get_diagnostics() const {
	const Vector3 position = player ? player->get_position() : Vector3();
	Dictionary diagnostics;
	diagnostics["location"] = far_region ? "far" : "near";
	diagnostics["cell_x"] = _cell_x(position.x);
	diagnostics["cell_z"] = _cell_z(position.z);
	diagnostics["origin_x"] = origin_x;
	diagnostics["origin_z"] = origin_z;
	diagnostics["world_x"] = origin_x * CELL_SIZE + position.x;
	diagnostics["world_z"] = origin_z * CELL_SIZE + position.z;
	diagnostics["live_cells"] = streamer.get_live_count();
	diagnostics["ready_cells"] = streamer.get_ready_count();
	diagnostics["pending_cells"] = streamer.get_pending_count();
	diagnostics["cell_loads"] = streamer.get_load_count();
	diagnostics["cell_unloads"] = streamer.get_unload_count();
	diagnostics["origin_shifts"] = origin_shifts;
	diagnostics["lod_switches"] = lod_switches;
	diagnostics["ruin_detail"] = ruin_detail;
	diagnostics["ground_misses"] = ground_misses;
	diagnostics["grounded"] = player && player->is_on_floor();
	diagnostics["ready"] = spawn_ready && pending_region < 0;
	diagnostics["streaming_wait_ticks"] = streaming_wait_ticks;
	diagnostics["test_walk"] = test_walk;
	diagnostics["interaction_hint"] = player ? props.get_hint(position) : String();
	diagnostics["door_open"] = props.is_door_open();
	diagnostics["item_collected"] = props.is_item_collected();
	return diagnostics;
}

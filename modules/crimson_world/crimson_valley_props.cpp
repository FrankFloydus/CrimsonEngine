/**************************************************************************/
/*  crimson_valley_props.cpp                                              */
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

#include "crimson_valley_props.h"

#include "crimson_valley_geometry.h"

#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/3d/physics/static_body_3d.h"
#include "scene/resources/3d/box_shape_3d.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/material.h"

namespace {

constexpr real_t INTERACTION_DISTANCE_SQUARED = 3.0 * 3.0;
constexpr real_t GATE_X = 50.0;
constexpr real_t GATE_Z = 77.0;
constexpr real_t ITEM_X = 48.0;
constexpr real_t ITEM_Z = 70.0;

Ref<StandardMaterial3D> make_material(const Color &p_color, float p_roughness) {
	Ref<StandardMaterial3D> material;
	material.instantiate();
	material->set_albedo(p_color);
	material->set_roughness(p_roughness);
	return material;
}

MeshInstance3D *add_box(Node3D *p_parent, const Vector3 &p_position, const Vector3 &p_size, const Ref<StandardMaterial3D> &p_material) {
	Ref<BoxMesh> box;
	box.instantiate();
	box->set_size(p_size);
	MeshInstance3D *mesh = memnew(MeshInstance3D);
	mesh->set_mesh(box);
	mesh->set_material_override(p_material);
	mesh->set_position(p_position);
	p_parent->add_child(mesh);
	return mesh;
}

void add_crystal_half(Node3D *p_parent, real_t p_offset, real_t p_top_radius, real_t p_bottom_radius, const Ref<StandardMaterial3D> &p_material) {
	Ref<CylinderMesh> crystal;
	crystal.instantiate();
	crystal->set_top_radius(p_top_radius);
	crystal->set_bottom_radius(p_bottom_radius);
	crystal->set_height(0.34);
	crystal->set_radial_segments(6);
	crystal->set_rings(0);
	MeshInstance3D *mesh = memnew(MeshInstance3D);
	mesh->set_mesh(crystal);
	mesh->set_material_override(p_material);
	mesh->set_position(Vector3(0, p_offset, 0));
	p_parent->add_child(mesh);
}

} // namespace

void CrimsonValleyProps::setup(Node3D *p_parent) {
	parent = p_parent;
}

void CrimsonValleyProps::_build_props(const Vector3 &p_position) {
	root = memnew(Node3D);
	root->set_name("WaystationProps");
	root->set_position(p_position);

	const Ref<StandardMaterial3D> stone = make_material(Color(0.39, 0.38, 0.32), 0.94);
	const Ref<StandardMaterial3D> light_stone = make_material(Color(0.57, 0.53, 0.45), 0.94);
	const Ref<StandardMaterial3D> dark_wood = make_material(Color(0.25, 0.14, 0.075), 0.9);
	const Ref<StandardMaterial3D> warm_wood = make_material(Color(0.37, 0.22, 0.11), 0.84);
	const Ref<StandardMaterial3D> iron = make_material(Color(0.17, 0.19, 0.19), 0.5);
	iron->set_metallic(0.55);

	door_base = memnew(Node3D);
	door_base->set_name("WaystationGate");
	door_base->set_position(Vector3(GATE_X, CrimsonValleyGeometry::ground_height(CELL_X, CELL_Z, GATE_X, GATE_Z), GATE_Z));
	root->add_child(door_base);
	for (int side : { -1, 1 }) {
		const real_t pillar_z = side * 1.48;
		add_box(door_base, Vector3(0, 0.12, pillar_z), Vector3(0.88, 0.44, 0.87), light_stone);
		for (int course = 0; course < 5; course++) {
			const real_t width = 0.72 - 0.035 * course;
			MeshInstance3D *block = add_box(door_base, Vector3(0, 0.40 + course * 0.33, pillar_z), Vector3(width, 0.37, width), course % 2 ? light_stone : stone);
			block->set_rotation(Vector3(0, (course % 2 ? 0.045 : -0.035) * side, 0));
		}
		add_box(door_base, Vector3(0, 2.02, pillar_z), Vector3(0.75, 0.24, 0.75), light_stone);
	}
	add_box(door_base, Vector3(0, 2.16, 0), Vector3(0.45, 0.23, 3.52), dark_wood);

	door_hinge = memnew(Node3D);
	door_hinge->set_position(Vector3(0, 0.0, -1.17));
	door_base->add_child(door_hinge);
	for (int slat = 0; slat < 7; slat++) {
		const real_t height = 1.57 + (slat % 3) * 0.03;
		add_box(door_hinge, Vector3(0, 0.19 + height * 0.5, (slat + 0.5) * 0.33), Vector3(0.115, height, 0.31), slat % 2 ? warm_wood : dark_wood);
	}
	add_box(door_hinge, Vector3(-0.08, 0.48, 1.15), Vector3(0.14, 0.16, 2.32), warm_wood);
	add_box(door_hinge, Vector3(-0.08, 1.42, 1.15), Vector3(0.14, 0.16, 2.32), warm_wood);
	MeshInstance3D *brace = add_box(door_hinge, Vector3(-0.08, 0.95, 1.15), Vector3(0.13, 0.13, 2.47), warm_wood);
	brace->set_rotation(Vector3(-0.40, 0, 0));
	add_box(door_hinge, Vector3(-0.15, 1.02, 2.13), Vector3(0.18, 0.20, 0.16), iron);

	StaticBody3D *gate_body = memnew(StaticBody3D);
	door_hinge->add_child(gate_body);
	Ref<BoxShape3D> gate_shape;
	gate_shape.instantiate();
	gate_shape->set_size(Vector3(0.27, 1.57, 2.29));
	CollisionShape3D *gate_collision = memnew(CollisionShape3D);
	gate_collision->set_shape(gate_shape);
	gate_collision->set_position(Vector3(0, 0.98, 1.15));
	gate_body->add_child(gate_collision);

	item_base = memnew(Node3D);
	item_base->set_name("WaystonePedestal");
	item_base->set_position(Vector3(ITEM_X, CrimsonValleyGeometry::ground_height(CELL_X, CELL_Z, ITEM_X, ITEM_Z), ITEM_Z));
	root->add_child(item_base);
	add_box(item_base, Vector3(0, 0.11, 0), Vector3(0.88, 0.36, 0.88), stone);
	add_box(item_base, Vector3(0, 0.48, 0), Vector3(0.53, 0.65, 0.53), light_stone);
	add_box(item_base, Vector3(0, 0.87, 0), Vector3(0.73, 0.19, 0.73), stone);
	add_box(item_base, Vector3(0, 0.97, 0), Vector3(0.43, 0.10, 0.43), iron);
	item = memnew(Node3D);
	item->set_name("Waystone");
	item->set_position(Vector3(0, 1.43, 0));
	item_base->add_child(item);
	Ref<StandardMaterial3D> aqua = make_material(Color(0.20, 0.76, 0.65), 0.28);
	aqua->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
	aqua->set_emission(Color(0.25, 0.81, 0.64));
	aqua->set_emission_energy_multiplier(0.65);
	add_crystal_half(item, 0.17, 0.035, 0.25, aqua);
	add_crystal_half(item, -0.17, 0.25, 0.04, aqua);
	_apply_state();
	parent->add_child(root);
}

void CrimsonValleyProps::_unload_props() {
	if (!root) {
		return;
	}
	parent->remove_child(root);
	root->queue_free();
	root = nullptr;
	door_base = nullptr;
	door_hinge = nullptr;
	item_base = nullptr;
	item = nullptr;
}

void CrimsonValleyProps::_apply_state() {
	const State &state = regions[region_index];
	door_hinge->set_rotation(Vector3(0, state.door_open ? Math::deg_to_rad(101.0) : 0.0, 0));
	item->set_visible(!state.item_collected);
}

void CrimsonValleyProps::update(bool p_far, bool p_cell_live, int64_t p_origin_x, int64_t p_origin_z) {
	const int next_region = p_far ? 1 : 0;
	if (next_region != region_index || !p_cell_live) {
		_unload_props();
	}
	region_index = next_region;
	if (!p_cell_live) {
		return;
	}
	const int64_t cell_x = CELL_X + (p_far ? CrimsonValleyGeometry::FAR_REGION_CELLS : 0);
	const Vector3 position((cell_x - p_origin_x) * CrimsonValleyGeometry::CELL_SIZE, 0, (CELL_Z - p_origin_z) * CrimsonValleyGeometry::CELL_SIZE);
	if (!root) {
		_build_props(position);
	} else if (root->get_position() != position) {
		root->set_position(position);
		root->reset_physics_interpolation();
	}
}

CrimsonValleyProps::Interaction CrimsonValleyProps::_find_interaction(const Vector3 &p_player_position) const {
	if (!root) {
		return Interaction::NONE;
	}
	const real_t door_distance_squared = p_player_position.distance_squared_to(door_base->get_global_position());
	if (!regions[region_index].item_collected) {
		const real_t item_distance_squared = p_player_position.distance_squared_to(item_base->get_global_position());
		if (item_distance_squared <= INTERACTION_DISTANCE_SQUARED && item_distance_squared < door_distance_squared) {
			return Interaction::ITEM;
		}
	}
	return door_distance_squared <= INTERACTION_DISTANCE_SQUARED ? Interaction::DOOR : Interaction::NONE;
}

String CrimsonValleyProps::get_hint(const Vector3 &p_player_position) const {
	switch (_find_interaction(p_player_position)) {
		case Interaction::DOOR:
			return is_door_open() ? "E  Close gate" : "E  Open gate";
		case Interaction::ITEM:
			return "E  Take waystone";
		case Interaction::NONE:
			return String();
	}
	return String();
}

bool CrimsonValleyProps::interact(const Vector3 &p_player_position) {
	State &state = regions[region_index];
	switch (_find_interaction(p_player_position)) {
		case Interaction::DOOR:
			state.door_open = !state.door_open;
			break;
		case Interaction::ITEM:
			state.item_collected = true;
			break;
		case Interaction::NONE:
			return false;
	}
	_apply_state();
	return true;
}

bool CrimsonValleyProps::is_door_open() const {
	return regions[region_index].door_open;
}

bool CrimsonValleyProps::is_item_collected() const {
	return regions[region_index].item_collected;
}

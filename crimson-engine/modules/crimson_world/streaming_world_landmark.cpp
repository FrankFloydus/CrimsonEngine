/**************************************************************************/
/*  streaming_world_landmark.cpp                                        */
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

#include "streaming_world_landmark.h"

#include "streaming_world.h"

#include "core/config/engine.h"
#include "core/io/resource_loader.h"
#include "core/object/class_db.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/multimesh_instance_3d.h"
#include "scene/resources/mesh.h"
#include "scene/resources/multimesh.h"
#include "scene/resources/packed_scene.h"

void StreamingWorldDistantScene::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_detailed_scene_path", "path"), &StreamingWorldDistantScene::set_detailed_scene_path);
	ClassDB::bind_method(D_METHOD("get_detailed_scene_path"), &StreamingWorldDistantScene::get_detailed_scene_path);
	ClassDB::bind_method(D_METHOD("get_authored_position"), &StreamingWorldDistantScene::get_authored_position);
	ClassDB::bind_method(D_METHOD("is_using_distant_mesh"), &StreamingWorldDistantScene::is_using_distant_mesh);
	ClassDB::bind_method(D_METHOD("is_detail_loaded"), &StreamingWorldDistantScene::is_detail_loaded);

	ADD_PROPERTY(PropertyInfo(Variant::STRING, "detailed_scene_path", PROPERTY_HINT_FILE, "*.tscn,*.scn"), "set_detailed_scene_path", "get_detailed_scene_path");
}

void StreamingWorldDistantScene::_notification(int p_what) {
	if (p_what == NOTIFICATION_READY) {
		_refresh_distant_mesh();
	}
}

void StreamingWorldDistantScene::_distant_resource_changed() {
	if (is_inside_tree()) {
		_refresh_distant_mesh();
	}
	update_configuration_warnings();
}

void StreamingWorldDistantScene::set_detailed_scene_path(const String &p_path) {
	if (detailed_scene_path == p_path) {
		return;
	}
	detailed_scene_path = p_path;
	if (near_cell_attached && is_inside_tree() && !Engine::get_singleton()->is_editor_hint()) {
		_refresh_detailed_scene();
	}
	update_configuration_warnings();
}

void StreamingWorldDistantScene::_refresh_distant_mesh() {
	if (!distant_instance && !_has_distant_resource()) {
		return;
	}
	const bool create_distant_instance = !distant_instance;
	distant_instance = _prepare_distant_instance(distant_instance);
	if (create_distant_instance) {
		distant_instance->set_name("DistantMesh");
		distant_instance->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		distant_instance->set_gi_mode(GeometryInstance3D::GI_MODE_DISABLED);
		add_child(distant_instance, false, INTERNAL_MODE_BACK);
	}
	distant_instance->set_visible(_has_distant_resource() && !is_detail_loaded());
}

void StreamingWorldDistantScene::_unload_detailed_scene() {
	Node3D *detail = ObjectDB::get_instance<Node3D>(detailed_instance_id);
	detailed_instance_id = ObjectID();
	if (detail && detail->get_parent() == this) {
		remove_child(detail);
		detail->queue_free();
	}
}

void StreamingWorldDistantScene::_refresh_detailed_scene() {
	_unload_detailed_scene();
	if (near_cell_attached && !detailed_scene_path.is_empty()) {
		const Ref<PackedScene> scene = ResourceLoader::load(detailed_scene_path, "PackedScene");
		if (scene.is_valid()) {
			Node *root = scene->instantiate();
			Node3D *detail = Object::cast_to<Node3D>(root);
			if (detail) {
				detail->set_name("DetailedScene");
				add_child(detail, false, INTERNAL_MODE_BACK);
				detailed_instance_id = detail->get_instance_id();
			} else if (root) {
				memdelete(root);
				WARN_PRINT(vformat("Streaming world detail scene must have a Node3D root: %s", detailed_scene_path));
			}
		}
	}
	_refresh_distant_mesh();
}

Vector3 StreamingWorldDistantScene::get_authored_position() const {
	return has_runtime_position ? authored_position : get_position();
}

void StreamingWorldDistantScene::apply_streaming_state(const Vector3 &p_origin_offset, bool p_near_cell_attached) {
	if (!has_runtime_position) {
		authored_position = get_position();
		has_runtime_position = true;
	}
	if (origin_offset != p_origin_offset) {
		origin_offset = p_origin_offset;
		set_position(authored_position - origin_offset);
		reset_physics_interpolation();
	}
	if (near_cell_attached != p_near_cell_attached) {
		near_cell_attached = p_near_cell_attached;
		_refresh_detailed_scene();
	}
}

bool StreamingWorldDistantScene::is_using_distant_mesh() const {
	return distant_instance && distant_instance->is_visible_in_tree() && _has_distant_resource();
}

bool StreamingWorldDistantScene::is_detail_loaded() const {
	const Node3D *detail = ObjectDB::get_instance<Node3D>(detailed_instance_id);
	return detail && detail->get_parent() == this && !detail->is_queued_for_deletion();
}

PackedStringArray StreamingWorldDistantScene::get_configuration_warnings() const {
	PackedStringArray warnings = Node3D::get_configuration_warnings();
	if (!Object::cast_to<StreamingWorld>(get_parent())) {
		warnings.push_back(RTR("Place this node directly under a StreamingWorld node."));
	}
	if (!_has_distant_resource()) {
		warnings.push_back(RTR("Assign a distant resource so this node is visible outside the detailed cell range."));
	}
	if (!detailed_scene_path.is_empty() && !ResourceLoader::exists(detailed_scene_path, "PackedScene")) {
		warnings.push_back(RTR("The detailed scene path must point to a saved 3D scene."));
	}
	return warnings;
}

void StreamingWorldLandmark::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_distant_mesh", "mesh"), &StreamingWorldLandmark::set_distant_mesh);
	ClassDB::bind_method(D_METHOD("get_distant_mesh"), &StreamingWorldLandmark::get_distant_mesh);

	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "distant_mesh", PROPERTY_HINT_RESOURCE_TYPE, "Mesh"), "set_distant_mesh", "get_distant_mesh");
}

void StreamingWorldLandmark::set_distant_mesh(const Ref<Mesh> &p_mesh) {
	if (distant_mesh == p_mesh) {
		return;
	}
	distant_mesh = p_mesh;
	_distant_resource_changed();
}

Ref<Mesh> StreamingWorldLandmark::get_distant_mesh() const {
	return distant_mesh;
}

bool StreamingWorldLandmark::_has_distant_resource() const {
	return distant_mesh.is_valid();
}

GeometryInstance3D *StreamingWorldLandmark::_prepare_distant_instance(GeometryInstance3D *p_instance) const {
	MeshInstance3D *instance = p_instance ? static_cast<MeshInstance3D *>(p_instance) : memnew(MeshInstance3D);
	instance->set_mesh(distant_mesh);
	return instance;
}

void StreamingWorldVegetation::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_distant_multimesh", "multimesh"), &StreamingWorldVegetation::set_distant_multimesh);
	ClassDB::bind_method(D_METHOD("get_distant_multimesh"), &StreamingWorldVegetation::get_distant_multimesh);

	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "distant_multimesh", PROPERTY_HINT_RESOURCE_TYPE, "MultiMesh"), "set_distant_multimesh", "get_distant_multimesh");
}

void StreamingWorldVegetation::set_distant_multimesh(const Ref<MultiMesh> &p_multimesh) {
	if (distant_multimesh == p_multimesh) {
		return;
	}
	distant_multimesh = p_multimesh;
	_distant_resource_changed();
}

Ref<MultiMesh> StreamingWorldVegetation::get_distant_multimesh() const {
	return distant_multimesh;
}

bool StreamingWorldVegetation::_has_distant_resource() const {
	return distant_multimesh.is_valid();
}

GeometryInstance3D *StreamingWorldVegetation::_prepare_distant_instance(GeometryInstance3D *p_instance) const {
	MultiMeshInstance3D *instance = p_instance ? static_cast<MultiMeshInstance3D *>(p_instance) : memnew(MultiMeshInstance3D);
	instance->set_multimesh(distant_multimesh);
	return instance;
}

#include "cave_editor.h"

#include "cave_editor_ui.h"
#include "cave_fit.h"
#include "cave_node.h"
#include "cave_sculpt.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/collision_shape3d.hpp>
#include <godot_cpp/classes/csg_shape3d.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_selection.hpp>
#include <godot_cpp/classes/editor_undo_redo_manager.hpp>
#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/shape3d.hpp>

#include <cmath>
#include <vector>

namespace godot {
namespace {

struct SceneBounds {
	AABB box;
	bool found = false;

	void include(const AABB &local_box, const Transform3D &target_from_node) {
		if (!local_box.is_finite() || !target_from_node.is_finite() || local_box.size.length_squared() <= 0.0f) {
			return;
		}
		const AABB next = target_from_node.xform(local_box);
		if (!next.is_finite()) {
			return;
		}
		box = found ? box.merge(next) : next;
		found = true;
	}
};

SceneBounds scene_bounds(Node3D *target) {
	SceneBounds visible;
	SceneBounds collisions;
	const Transform3D target_from_world = target->get_global_transform().affine_inverse();
	std::vector<Node *> pending{ target };
	while (!pending.empty()) {
		Node *node = pending.back();
		pending.pop_back();
		if (Object::cast_to<CaveFit>(node) || Object::cast_to<CaveSculpt>(node) || Object::cast_to<Cave>(node)) {
			continue;
		}
		if (auto *mesh = Object::cast_to<MeshInstance3D>(node); mesh && mesh->is_visible_in_tree() && mesh->get_mesh().is_valid()) {
			visible.include(mesh->get_aabb(), target_from_world * mesh->get_global_transform());
		} else if (auto *csg = Object::cast_to<CSGShape3D>(node); csg && csg->is_visible_in_tree() && (csg == target || csg->is_root_shape())) {
			visible.include(csg->get_aabb(), target_from_world * csg->get_global_transform());
		} else if (auto *collision = Object::cast_to<CollisionShape3D>(node); collision && !collision->is_disabled()) {
			const Ref<Shape3D> shape = collision->get_shape();
			const Ref<ArrayMesh> mesh = shape.is_valid() ? shape->get_debug_mesh() : Ref<ArrayMesh>();
			if (mesh.is_valid()) {
				collisions.include(mesh->get_aabb(), target_from_world * collision->get_global_transform());
			}
		}
		for (int index = 0; index < node->get_child_count(); ++index) {
			pending.push_back(node->get_child(index));
		}
	}
	return visible.found ? visible : collisions;
}

void select_fit(EditorInterface *editor, CaveFit *fit) {
	auto *selection = editor->get_selection();
	selection->clear();
	selection->add_node(fit);
	editor->edit_node(fit);
}

} // namespace

void CaveEditor::_fit_selected_scene() {
	auto *editor = EditorInterface::get_singleton();
	if (!editor) {
		return;
	}
	const auto status = [this](const String &message) {
		if (toolbar) {
			toolbar->set_status(message);
		}
	};

	const TypedArray<Node> selection = editor->get_selection()->get_selected_nodes();
	auto *target = selection.size() == 1 ? Object::cast_to<Node3D>(selection[0]) : nullptr;
	if (!target || !_in_edited_scene(target) || Object::cast_to<Cave>(target) ||
			Object::cast_to<CaveSculpt>(target) || Object::cast_to<CaveFit>(target)) {
		status("Select a placed 3D scene beneath the Cave.");
		return;
	}
	Cave *cave_node = nullptr;
	for (Node *parent = target->get_parent(); parent; parent = parent->get_parent()) {
		if ((cave_node = Object::cast_to<Cave>(parent))) {
			break;
		}
	}
	if (!cave_node || !_in_edited_scene(cave_node)) {
		status("Place the scene beneath the Cave before fitting.");
		return;
	}

	for (int index = 0; index < target->get_child_count(); ++index) {
		if (auto *existing = Object::cast_to<CaveFit>(target->get_child(index))) {
			_change_tool(SELECT);
			select_fit(editor, existing);
			status("Edit the scene's existing Cave Clearance.");
			return;
		}
	}
	const Transform3D transform = target->get_global_transform();
	if (!transform.is_finite() || std::abs(transform.basis.determinant()) <= 1e-10f) {
		status("Give the placed scene a usable 3D transform before fitting.");
		return;
	}
	const SceneBounds bounds = scene_bounds(target);
	if (!bounds.found) {
		status("The selected scene has no mesh or collision bounds to fit.");
		return;
	}

	auto *fit = memnew(CaveFit);
	fit->set_name("Cave Clearance");
	fit->set_position(bounds.box.get_center());
	fit->set_dimensions(bounds.box.size);
	auto *undo = get_undo_redo();
	undo->create_action("Fit Cave to Scene", UndoRedo::MERGE_DISABLE, cave_node);
	undo->add_do_method(target, "add_child", fit, true);
	undo->add_do_method(fit, "set_owner", editor->get_edited_scene_root());
	undo->add_do_reference(fit);
	undo->add_undo_method(target, "remove_child", fit);
	undo->commit_action();
	_change_tool(SELECT);
	select_fit(editor, fit);
	status("Cave Clearance added. Adjust its dimensions and padding in the Inspector.");
}

} // namespace godot


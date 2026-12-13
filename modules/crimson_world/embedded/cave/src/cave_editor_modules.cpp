#include "cave_editor.h"

#include "cave_editor_ui.h"
#include "cave_graph.h"
#include "cave_node.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/editor_file_dialog.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

namespace godot {

void CaveEditor::_open_module_picker() {
	if (scene_module_picker == nullptr || _cave() == nullptr || watched_graph.is_null()
			|| _find(watched_graph->get_points(), selected_point) < 0) {
		return;
	}
	scene_anchor = selected_point;
	scene_module_picker->popup_centered_ratio(0.72f);
}

void CaveEditor::_attach_module_file(const String &path) {
	const String anchor = scene_anchor;
	scene_anchor = String();
	Cave *cave_node = _cave();
	if (cave_node == nullptr || anchor.is_empty()) {
		return;
	}
	const auto fail = [this](const String &message) {
		if (toolbar != nullptr) {
			toolbar->set_status(String("Could not attach scene. ") + message);
		}
		_sync_graph_dock();
	};
	const Ref<CaveGraph> graph = cave_node->get_graph();
	const TypedArray<Dictionary> points = graph.is_valid() ? graph->get_points() : TypedArray<Dictionary>();
	const int anchor_index = _find(points, anchor);
	if (anchor_index < 0) {
		fail("Select a valid waypoint other than Entry.");
		return;
	}
	const Dictionary point = points[anchor_index];
	const Variant position_value = point.get("position", Variant());
	if (position_value.get_type() != Variant::VECTOR3 || !Vector3(position_value).is_finite()
			|| point.get("role", String()) == String("entry")) {
		fail("Select a valid waypoint other than Entry.");
		return;
	}
	const Vector3 position = position_value;
	const TypedArray<Dictionary> passages = graph->get_passages();
	Vector3 approach;
	int approach_count = 0;
	for (int64_t index = 0; index < passages.size(); ++index) {
		const Dictionary passage = passages[index];
		const Variant route_value = passage.get("points", Variant());
		if (route_value.get_type() != Variant::PACKED_STRING_ARRAY) {
			continue;
		}
		const PackedStringArray route = route_value;
		for (int64_t step = 0; step < route.size(); ++step) {
			if (route[step] != anchor) {
				continue;
			}
			if (int(passage.get("mode", cave::TUNNEL)) == cave::SCENE) {
				fail("That waypoint already belongs to a scene.");
				return;
			}
			for (const int64_t neighbor : {step - 1, step + 1}) {
				if (neighbor < 0 || neighbor >= route.size()) {
					continue;
				}
				++approach_count;
				const int entry = _find(points, route[neighbor]);
				if (entry >= 0 && approach.is_zero_approx()) {
					const Variant neighbor_position = Dictionary(points[entry]).get("position", Variant());
					if (neighbor_position.get_type() == Variant::VECTOR3 && Vector3(neighbor_position).is_finite()) {
						Vector3 direction = Vector3(neighbor_position) - position;
						direction.y = 0;
						if (direction.is_finite()) {
							approach = direction;
						}
					}
				}
			}
		}
	}
	if (approach_count > 1) {
		fail("Attach at a passage end, or create a spur off this junction.");
		return;
	}

	const Node *scene_root = EditorInterface::get_singleton()->get_edited_scene_root();
	if (path == cave_node->get_scene_file_path() || (scene_root != nullptr && path == scene_root->get_scene_file_path())) {
		fail("Choose a separate scene containing two connection sockets.");
		return;
	}
	ResourceLoader *loader = ResourceLoader::get_singleton();
	Ref<PackedScene> scene;
	if (loader->exists(path, "PackedScene")) {
		scene = loader->load(path, "PackedScene");
	}
	if (scene.is_null()) {
		fail("The selected file is not a Godot scene.");
		return;
	}
	cave::Module module;
	String error;
	if (!CaveGraph::describe_module(scene, module, error) || module.sockets.size() != 2) {
		fail(error.is_empty() ? String("Choose a scene with two valid connection sockets.") : error);
		return;
	}

	Basis rotation;
	if (!approach.is_zero_approx()) {
		const Vector3 up(0, 1, 0);
		Vector3 forward = -module.sockets[0].basis.get_column(2);
		forward.y = 0;
		if (forward.is_zero_approx()) {
			fail("The first socket needs a horizontal facing direction to align with the passage.");
			return;
		}
		rotation = Basis(up, forward.signed_angle_to(approach, up));
	}
	const Transform3D placement(rotation, position - rotation.xform(module.sockets[0].origin));
	const Vector3 exit_position = placement.xform(module.sockets[1].origin);
	if (!placement.is_finite() || !exit_position.is_finite() || position.is_equal_approx(exit_position)) {
		fail("The two scene sockets need distinct, finite positions.");
		return;
	}

	TypedArray<Dictionary> next_points(points.duplicate(true));
	const String exit_id = _next_id(next_points, "point");
	Dictionary exit;
	exit["id"] = exit_id;
	exit["role"] = String("poi");
	exit["title"] = path.get_file().get_basename() + String(" Socket 2");
	exit["position"] = exit_position;
	next_points.append(exit);

	TypedArray<Dictionary> next_passages(passages.duplicate(true));
	PackedStringArray socket_ids;
	socket_ids.append(anchor);
	socket_ids.append(exit_id);
	Dictionary passage;
	passage["id"] = _next_id(next_passages, "passage");
	passage["mode"] = cave::SCENE;
	passage["points"] = socket_ids;
	passage["module_scene"] = scene;
	passage["module_transform"] = placement;
	next_passages.append(passage);

	Ref<CaveGraph> edited;
	edited.instantiate();
	edited->set_points(next_points);
	edited->set_passages(next_passages);
	edited->set_rock_edits(TypedArray<Dictionary>(graph->get_rock_edits().duplicate(true)));
	if (_commit_graph("Attach Cave Scene", edited)) {
		_select_segment(next_passages.size() - 1, 0);
	}
}

} // namespace godot


#include "cave_editor.h"

#include "cave_editor_ui.h"
#include "cave_node.h"
#include "cave_shelf.h"

#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_undo_redo_manager.hpp>
#include <godot_cpp/classes/input_event_mouse.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/sphere_mesh.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/undo_redo.hpp>
#include <godot_cpp/core/object.hpp>

#include <algorithm>
#include <cmath>

namespace godot {
namespace {

constexpr float DEFAULT_PROTRUSION = 0.85f;
constexpr float MIN_PROTRUSION = 0.15f;
constexpr float MAX_PROTRUSION = 4.0f;
constexpr float MIN_SAMPLE_SPACING = 0.095f;
constexpr float MAX_SAMPLE_SPACING = 0.95f;
constexpr int MAX_GESTURE_SAMPLES = 192;
constexpr char DRAW_HINT[] = "Drag across a cave wall to draw a shelf. Esc exits.";

bool is_navigation(const InputEventMouse &event) {
	const auto buttons = event.get_button_mask();
	return event.is_alt_pressed() || event.is_ctrl_pressed() || event.is_meta_pressed() ||
			event.is_shift_pressed() || (buttons != 0 && buttons != MOUSE_BUTTON_MASK_LEFT);
}

MultiMeshInstance3D *shelf_preview(Cave *cave) {
	Ref<StandardMaterial3D> material;
	material.instantiate();
	material->set_albedo(Color(0.82f, 0.65f, 0.38f, 0.13f));
	material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	material->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
	material->set_depth_draw_mode(BaseMaterial3D::DEPTH_DRAW_DISABLED);
	Ref<SphereMesh> sphere;
	sphere.instantiate();
	sphere->set_radius(0.5f);
	sphere->set_height(1.0f);
	sphere->set_radial_segments(16);
	sphere->set_rings(8);
	sphere->set_material(material);
	Ref<MultiMesh> mesh;
	mesh.instantiate();
	mesh->set_transform_format(MultiMesh::TRANSFORM_3D);
	mesh->set_mesh(sphere);
	auto *preview = memnew(MultiMeshInstance3D);
	preview->set_name("_CaveShelfPreview");
	preview->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	preview->set_multimesh(mesh);
	cave->add_child(preview, false, Node::INTERNAL_MODE_BACK);
	return preview;
}

} // namespace

void CaveEditor::_clear_shelf() {
	if (auto *preview = Object::cast_to<MultiMeshInstance3D>(ObjectDB::get_instance(shelf_preview_instance))) {
		preview->hide();
		preview->queue_free();
	}
	shelf_preview_instance = 0;
	shelf_points.clear();
	shelf_normals.clear();
	shelf_drawing = false;
	shelf_pulling = false;
	shelf_protrusion = DEFAULT_PROTRUSION;
}

int32_t CaveEditor::_shelf_input(Camera3D *camera, const Ref<InputEvent> &event) {
	Cave *cave = _cave();
	if (!cave || !camera || !_in_edited_scene(cave)) {
		return AFTER_GUI_INPUT_PASS;
	}
	const auto status = [this](const String &message) {
		if (toolbar) {
			toolbar->set_status(message);
		}
	};
	const auto pull_status = [&]() {
		status("Protrusion " + String::num(shelf_protrusion, 2) +
				" m. Move the pointer to adjust. Click to place. Esc exits.");
	};
	const auto add_point = [&](const Vector2 &screen) {
		if (shelf_points.size() >= MAX_GESTURE_SAMPLES) {
			return false;
		}
		const Ray ray = _local_ray(cave, camera, screen);
		const Dictionary hit = cave->pick_surface(ray.origin, ray.direction);
		if (hit.is_empty()) {
			return false;
		}
		const Vector3 point = hit["position"];
		const Vector3 normal = hit["normal"];
		if (!point.is_finite() || !normal.is_finite() || normal.is_zero_approx() || std::abs(normal.y) > 0.86f) {
			return false;
		}
		if (!shelf_points.is_empty()) {
			const int64_t end = shelf_points.size() - 1;
			const float distance = point.distance_to(shelf_points[end]);
			if (distance < MIN_SAMPLE_SPACING || distance > MAX_SAMPLE_SPACING || normal.dot(shelf_normals[end]) < -0.16f) {
				return false;
			}
		}
		shelf_points.push_back(point);
		shelf_normals.push_back(normal);
		return true;
	};
	const auto refresh_preview = [&]() {
		auto *preview = Object::cast_to<MultiMeshInstance3D>(ObjectDB::get_instance(shelf_preview_instance));
		if (!preview) {
			preview = shelf_preview(cave);
			shelf_preview_instance = preview->get_instance_id();
		}
		auto *draft = memnew(CaveShelf);
		draft->set_stroke(shelf_points, shelf_normals);
		draft->set_protrusion(shelf_protrusion);
		std::vector<cave::RockEdit> stamps;
		draft->append_rock_edits(Transform3D(), stamps);
		memdelete(draft);
		const Ref<MultiMesh> mesh = preview->get_multimesh();
		if (mesh->get_instance_count() != static_cast<int>(stamps.size())) {
			mesh->set_instance_count(static_cast<int>(stamps.size()));
		}
		for (size_t index = 0; index < stamps.size(); ++index) {
			const cave::RockEdit &stamp = stamps[index];
			const Basis size = stamp.local_from_cave.transposed().scaled_local(stamp.size);
			mesh->set_instance_transform(static_cast<int>(index), Transform3D(size, stamp.position));
		}
	};

	const auto finish_stroke = [&](bool extended, bool keep_partial) {
		shelf_drawing = false;
		if (shelf_points.size() < 2) {
			if (!keep_partial) {
				_clear_shelf();
			}
			status(DRAW_HINT);
			return;
		}
		shelf_pulling = true;
		if (extended) {
			refresh_preview();
		}
		pull_status();
	};

	const Ref<InputEventMouseMotion> motion = event;
	if (motion.is_valid() && (shelf_drawing || shelf_pulling)) {
		const auto buttons = motion->get_button_mask();
		if (shelf_drawing && !buttons.has_flag(MOUSE_BUTTON_MASK_LEFT)) {
			// The authoring release can happen outside the viewport while navigating.
			finish_stroke(false, true);
			return AFTER_GUI_INPUT_PASS;
		}
		if (is_navigation(*motion.ptr())) {
			return AFTER_GUI_INPUT_PASS;
		}
		if (shelf_drawing) {
			const Vector2 screen = motion->get_position();
			const Vector2 previous = screen - motion->get_relative();
			const int samples = std::clamp(int(std::ceil(previous.distance_to(screen) / 11.0f)), 1, 20);
			bool extended = false;
			for (int index = 1; index <= samples; ++index) {
				extended = add_point(previous.lerp(screen, float(index) / samples)) || extended;
			}
			if (extended) {
				refresh_preview();
			}
		} else {
			const int64_t end = shelf_points.size() - 1;
			const Vector3 point = shelf_points[end];
			const Vector3 off_wall = point + shelf_normals[end] * 0.65f;
			const Vector2 axis = camera->unproject_position(cave->to_global(off_wall)) -
					camera->unproject_position(cave->to_global(point));
			const Vector2 direction = axis.length_squared() >= 36.0f ? axis.normalized() : Vector2(1, 0);
			const float adjustment = motion->get_relative().dot(direction) * 0.008f;
			const float next = std::clamp(shelf_protrusion + adjustment, MIN_PROTRUSION, MAX_PROTRUSION);
			if (next != shelf_protrusion) {
				shelf_protrusion = next;
				refresh_preview();
				pull_status();
			}
		}
		return AFTER_GUI_INPUT_STOP;
	}
	const Ref<InputEventMouseButton> button = event;
	if (button.is_null() || button->get_button_index() != MOUSE_BUTTON_LEFT) {
		return AFTER_GUI_INPUT_PASS;
	}
	const bool navigating = is_navigation(*button.ptr());
	if (!button->is_pressed()) {
		if (!shelf_drawing) {
			return AFTER_GUI_INPUT_PASS;
		}
		finish_stroke(!navigating && add_point(button->get_position()), navigating);
		return navigating ? AFTER_GUI_INPUT_PASS : AFTER_GUI_INPUT_STOP;
	}
	if (navigating) {
		return AFTER_GUI_INPUT_PASS;
	}
	if (!shelf_pulling) {
		const bool extended = add_point(button->get_position());
		if (extended || !shelf_points.is_empty()) {
			shelf_drawing = true;
			if (extended) {
				refresh_preview();
			}
			status("Release to set the stroke, then adjust the protrusion. Esc exits.");
		} else {
			status("Start the stroke on a visible cave wall.");
		}
		return AFTER_GUI_INPUT_STOP;
	}

	EditorInterface *editor = EditorInterface::get_singleton();
	EditorUndoRedoManager *undo = get_undo_redo();
	if (!editor || !undo || !editor->get_edited_scene_root()) {
		return AFTER_GUI_INPUT_STOP;
	}
	auto *shelf = memnew(CaveShelf);
	shelf->set_name("RockShelf");
	const Vector3 pivot = shelf_points[0];
	PackedVector3Array local_points;
	local_points.resize(shelf_points.size());
	for (int64_t index = 0; index < shelf_points.size(); ++index) {
		local_points.set(index, shelf_points[index] - pivot);
	}
	shelf->set_position(pivot);
	shelf->set_stroke(local_points, shelf_normals);
	shelf->set_protrusion(shelf_protrusion);
	undo->create_action("Place Rock Shelf", UndoRedo::MERGE_DISABLE, cave);
	undo->add_do_method(cave, "add_child", shelf, true);
	undo->add_do_method(shelf, "set_owner", editor->get_edited_scene_root());
	undo->add_do_reference(shelf);
	undo->add_undo_method(cave, "remove_child", shelf);
	undo->commit_action();
	_clear_shelf();
	status(DRAW_HINT);
	return AFTER_GUI_INPUT_STOP;
}

} // namespace godot

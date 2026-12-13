#include "crimson_terrain_river_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_river.h"
#include "crimson_terrain.h"
#include "streaming_world.h"

#include "core/input/input_event.h"
#include "core/io/resource_loader.h"
#include "core/math/math_funcs.h"
#include "core/math/plane.h"
#include "editor/editor_data.h"
#include "editor/editor_interface.h"
#include "editor/editor_undo_redo_manager.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/path_3d.h"
#include "scene/gui/button.h"
#include "scene/gui/check_button.h"
#include "scene/gui/label.h"
#include "scene/gui/spin_box.h"
#include "scene/resources/3d/world_3d.h"
#include "scene/resources/curve.h"
#include "scene/resources/packed_scene.h"
#include "servers/physics_3d/direct_states/physics_direct_space_state_3d.h"

namespace {

constexpr const char *WATERFALL_SCENE = "res://world/environment/water_fx/waterfall/waterfall_starter.tscn";
constexpr const char *ROCK_FOAM_SCENE = "res://world/environment/water_fx/river/rock_contact.tscn";
constexpr real_t MIN_WATERFALL_DROP = 0.20;

Node3D *selected_watercourse(Node *p_scene) {
	const List<Node *> selected = EditorInterface::get_singleton()->get_selection()->get_full_selected_node_list();
	if (selected.size() != 1) {
		return nullptr;
	}
	Node *node = selected.front()->get();
	if (node != p_scene && !p_scene->is_ancestor_of(node)) {
		return nullptr;
	}
	for (; node; node = node->get_parent()) {
		if (River *river = Object::cast_to<River>(node)) {
			return river;
		}
		if (Path3D *legacy = Object::cast_to<Path3D>(node); legacy && legacy->has_method(SNAME("get_river_surface")) && legacy->has_method(SNAME("get_path_flow_direction"))) {
			return legacy;
		}
		if (node == p_scene) {
			break;
		}
	}
	return nullptr;
}

Dictionary sample_watercourse(Node3D *p_watercourse, const Vector3 &p_point) {
	if (River *river = Object::cast_to<River>(p_watercourse)) {
		return river->sample_course(p_point);
	}
	if (Path3D *legacy = Object::cast_to<Path3D>(p_watercourse)) {
		const Ref<Curve3D> curve = legacy->get_curve();
		if (curve.is_valid() && curve->get_point_count() >= 2) {
			Dictionary sample;
			sample["position"] = legacy->to_global(curve->get_closest_point(legacy->to_local(p_point)));
			sample["direction"] = legacy->call(SNAME("get_path_flow_direction"), p_point);
			return sample;
		}
	}
	return Dictionary();
}

} // namespace

bool CrimsonTerrainRiverEditor::_has_water_effect(WaterEffect p_effect) {
	return ResourceLoader::exists(p_effect == WaterEffect::WATERFALL ? WATERFALL_SCENE : ROCK_FOAM_SCENE, "PackedScene");
}

void CrimsonTerrainRiverEditor::_on_water_effect_controls_visibility_changed(Control *p_controls) {
	if (!p_controls->is_visible_in_tree()) {
		_finish_water_effect();
	}
}

void CrimsonTerrainRiverEditor::_on_water_snap_surface_toggled(bool p_enabled) {
	water_plane_height->set_editable(!p_enabled);
}

void CrimsonTerrainRiverEditor::_begin_water_effect(int p_effect) {
	_finish_water_effect();
	if (drawing) {
		_set_water_effect_status(TTRC("Finish drawing the river before placing an effect."));
		return;
	}
	Node3D *scene = Object::cast_to<Node3D>(_scene());
	if (!active || !scene) {
		_set_water_effect_status(TTRC("Open a 3D terrain scene to place water."));
		return;
	}
	Node3D *parent = scene;
	for (Node *node = _terrain(); node && node != scene; node = node->get_parent()) {
		if (StreamingWorld *world = Object::cast_to<StreamingWorld>(node); world && world->get_owner() == scene) {
			parent = world;
			break;
		}
	}
	water_effect_parent_id = parent->get_instance_id();
	if (Node3D *river = selected_watercourse(scene)) {
		water_effect_river_id = river->get_instance_id();
	}
	water_effect = WaterEffect(p_effect);
	cancel_water_effect->set_disabled(false);
	_set_water_effect_status(water_effect == WaterEffect::WATERFALL ? TTRC("Click the waterfall crest in the 3D view.") : TTRC("Click a rock at the waterline."));
}

void CrimsonTerrainRiverEditor::_finish_water_effect() {
	water_effect = WaterEffect::NONE;
	water_effect_parent_id = ObjectID();
	water_effect_river_id = ObjectID();
	waterfall_has_crest = false;
	cancel_water_effect->set_disabled(true);
	water_effect_status->hide();
}

void CrimsonTerrainRiverEditor::_set_water_effect_status(const String &p_status) {
	water_effect_status->set_text(p_status);
	water_effect_status->show();
}

EditorPlugin::AfterGUIInput CrimsonTerrainRiverEditor::_forward_water_effect_input(Camera3D *p_camera, const Ref<InputEvent> &p_event) {
	const Ref<InputEventKey> key = p_event;
	if (key.is_valid() && key->is_pressed() && !key->is_echo() && key->get_keycode() == Key::ESCAPE) {
		_finish_water_effect();
		return EditorPlugin::AFTER_GUI_INPUT_STOP;
	}
	const Ref<InputEventMouseButton> click = p_event;
	if (click.is_null() || !click->is_pressed() || click->get_button_index() != MouseButton::LEFT || click->is_alt_pressed()) {
		return EditorPlugin::AFTER_GUI_INPUT_PASS;
	}
	Node *scene = _scene();
	Node3D *parent = ObjectDB::get_instance<Node3D>(water_effect_parent_id);
	if (!scene || !parent || (parent != scene && parent->get_owner() != scene)) {
		_finish_water_effect();
		return EditorPlugin::AFTER_GUI_INPUT_PASS;
	}

	Vector3 position;
	if (!_pick_water_effect_position(p_camera, click->get_position(), position)) {
		_set_water_effect_status(TTRC("No surface under the cursor. Turn off Snap to Surface to use Plane Y."));
	} else if (water_effect == WaterEffect::WATERFALL) {
		_place_waterfall(parent, position);
	} else {
		_place_rock_foam(parent, position);
	}
	return EditorPlugin::AFTER_GUI_INPUT_STOP;
}

bool CrimsonTerrainRiverEditor::_pick_water_effect_position(Camera3D *p_camera, const Vector2 &p_cursor, Vector3 &r_point) const {
	const Vector3 origin = p_camera->project_ray_origin(p_cursor);
	const Vector3 direction = p_camera->project_ray_normal(p_cursor);
	if (!water_snap_surface->is_pressed()) {
		return Plane(Vector3::UP, water_plane_height->get_value()).intersects_ray(origin, direction, &r_point);
	}
	const real_t far = p_camera->get_far();
	real_t distance_squared = far * far;
	bool hit = false;
	const Ref<World3D> world = p_camera->get_world_3d();
	if (PhysicsDirectSpaceState3D *space = world.is_valid() ? world->get_direct_space_state() : nullptr) {
		PhysicsServer3DTypes::RayParameters ray;
		ray.from = origin;
		ray.to = origin + direction * far;
		PhysicsServer3DTypes::RayResult result;
		if (space->intersect_ray(ray, result)) {
			r_point = result.position;
			distance_squared = origin.distance_squared_to(r_point);
			hit = true;
		}
	}
	Vector3 terrain_point;
	if (Terrain *terrain = _terrain(); terrain && terrain->raycast_editor(origin, direction, terrain_point) && origin.distance_squared_to(terrain_point) <= distance_squared) {
		r_point = terrain_point;
		hit = true;
	}
	if (hit && water_effect == WaterEffect::WATERFALL) {
		r_point.y += water_surface_offset->get_value();
	}
	return hit;
}

void CrimsonTerrainRiverEditor::_place_waterfall(Node3D *p_parent, const Vector3 &p_point) {
	if (!waterfall_has_crest) {
		waterfall_crest = p_point;
		waterfall_has_crest = true;
		_set_water_effect_status(TTRC("Click the toe at the bottom of the fall."));
		return;
	}
	if (waterfall_crest.y - p_point.y < MIN_WATERFALL_DROP) {
		_set_water_effect_status(TTRC("Place the toe at least 20 cm below the crest."));
		return;
	}
	Node3D *waterfall = _instantiate_water_effect(WATERFALL_SCENE);
	if (!waterfall) {
		return;
	}
	waterfall->set_position(p_parent->to_local(waterfall_crest));
	if (!waterfall->has_method(SNAME("set_endpoints")) || !bool(waterfall->call(SNAME("set_endpoints"), Vector3(), p_parent->to_local(p_point) - waterfall->get_position()))) {
		memdelete(waterfall);
		_set_water_effect_status(TTRC("Could not place the waterfall. Choose a valid toe below the crest."));
		return;
	}
	_add_water_effect(waterfall, p_parent, TTRC("Place Waterfall"));
	_set_water_effect_status(TTRC("Waterfall placed. Move the Crest and Toe markers to adjust it."));
}

void CrimsonTerrainRiverEditor::_place_rock_foam(Node3D *p_parent, Vector3 p_point) {
	Node3D *contact = _instantiate_water_effect(ROCK_FOAM_SCENE);
	if (!contact) {
		return;
	}
	Vector3 flow = Vector3::BACK;
	Node *scene = _scene();
	if (Node3D *river = ObjectDB::get_instance<Node3D>(water_effect_river_id); river && (river == scene || scene->is_ancestor_of(river))) {
		const Dictionary sample = sample_watercourse(river, p_point);
		if (!sample.is_empty()) {
			const Vector3 center = sample["position"];
			const Vector3 downstream = sample["direction"];
			p_point.y = center.y;
			flow = downstream.normalized();
			if (river == scene || river->get_owner() == scene) {
				p_parent = river;
			}
			contact->set(SNAME("flow_speed"), river->get(SNAME("flow_speed")));
		}
	}
	Basis basis;
	if (!flow.is_zero_approx() && Math::abs(flow.dot(Vector3::UP)) < 0.999) {
		basis = Basis::looking_at(flow, Vector3::UP, true);
	}
	contact->set_transform(p_parent->get_global_transform().affine_inverse() * Transform3D(basis, p_point));
	_add_water_effect(contact, p_parent, TTRC("Place Rock Foam"));
	_set_water_effect_status(TTRC("Rock foam placed."));
}

Node3D *CrimsonTerrainRiverEditor::_instantiate_water_effect(const String &p_path) {
	Ref<PackedScene> prefab;
	if (ResourceLoader::exists(p_path, "PackedScene")) {
		prefab = ResourceLoader::load(p_path, "PackedScene");
	}
	Node *node = prefab.is_valid() ? prefab->instantiate() : nullptr;
	if (Node3D *effect = Object::cast_to<Node3D>(node)) {
		return effect;
	}
	if (node) {
		memdelete(node);
	}
	_set_water_effect_status(TTRC("This water component could not be loaded."));
	return nullptr;
}

void CrimsonTerrainRiverEditor::_add_water_effect(Node3D *p_node, Node3D *p_parent, const String &p_action) {
	Node *scene = _scene();
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(p_action, UndoRedo::MERGE_DISABLE, scene);
	undo->add_do_method(p_parent, SNAME("add_child"), p_node, true);
	undo->add_do_method(p_node, SNAME("set_owner"), scene);
	undo->add_do_reference(p_node);
	undo->add_undo_method(p_parent, SNAME("remove_child"), p_node);
	undo->commit_action();
	_finish_water_effect();
	EditorInterface *editor = EditorInterface::get_singleton();
	EditorSelection *selection = editor->get_selection();
	selection->clear();
	selection->add_node(p_node);
	editor->edit_node(p_node);
}

#endif

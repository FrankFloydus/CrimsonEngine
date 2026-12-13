#include "cave_editor.h"

#include "cave_editor_ui.h"
#include "cave_node.h"
#include "cave_sculpt.h"

#include <godot_cpp/classes/editor_undo_redo_manager.hpp>
#include <godot_cpp/classes/immediate_mesh.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/undo_redo.hpp>
#include <godot_cpp/core/object.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace godot {
namespace {

constexpr real_t full_turn = 6.28318530718;
constexpr real_t profile_min = 0.05;
constexpr real_t profile_max = 2.5;
constexpr real_t pick_radius = 10.0;

const char *grip_shader = R"(
shader_type spatial;
render_mode unshaded, cull_disabled, shadows_disabled, fog_disabled;
varying vec3 tint;

void vertex() {
	vec4 center = MODELVIEW_MATRIX * vec4(0.0, 0.0, 0.0, 1.0);
	float clip_w = (PROJECTION_MATRIX * center).w;
	vec2 units_per_pixel = 2.0 * clip_w / (VIEWPORT_SIZE * vec2(PROJECTION_MATRIX[0][0], PROJECTION_MATRIX[1][1]));
	float angle = INSTANCE_CUSTOM.a * 6.28318530718;
	float c = cos(angle);
	float s = sin(angle);
	vec2 pixels = mat2(vec2(c, s), vec2(-s, c)) * VERTEX.xy;
	POSITION = PROJECTION_MATRIX * (center + vec4(pixels * units_per_pixel, 1.25 * units_per_pixel.y, 0.0));
	tint = INSTANCE_CUSTOM.rgb * UV.x;
}

void fragment() {
	ALBEDO = tint;
}
)";

struct Grip {
	Vector3 world;
	Vector3 axis;
	real_t reach = 0.0;
	real_t value = 0.0;
	real_t angle = 0.0;
	Vector2 screen_axis;
	real_t pixels_per_scale = 36.0;
	int index = 0;
	bool positive = true;
};

struct Drag {
	Grip grip;
	StringName property;
	Variant original;
	std::vector<Vector2> profile;
	Vector2 start;
	bool active() const { return !property.is_empty(); }
};

Ref<ImmediateMesh> make_grip_mesh(bool pillar) {
	Ref<ImmediateMesh> mesh;
	mesh.instantiate();
	mesh->surface_begin(Mesh::PRIMITIVE_TRIANGLES);
	const auto triangle = [&](const Vector2 &a, const Vector2 &b, const Vector2 &c, real_t light) {
		mesh->surface_set_uv(Vector2(light, 0));
		mesh->surface_add_vertex(Vector3(a.x, a.y, 0));
		mesh->surface_add_vertex(Vector3(b.x, b.y, 0));
		mesh->surface_add_vertex(Vector3(c.x, c.y, 0));
	};
	if (pillar) {
		for (int i = 0; i < 16; ++i) {
			const Vector2 a = Vector2(1, 0).rotated(full_turn * i / 16);
			const Vector2 b = Vector2(1, 0).rotated(full_turn * (i + 1) / 16);
			triangle(a * 6.7, b * 6.7, b * 5.9, 0.34);
			triangle(a * 6.7, b * 5.9, a * 5.9, 0.34);
			triangle(a * 5.9, b * 5.9, b * 3.8, 0.93);
			triangle(a * 5.9, b * 3.8, a * 3.8, 0.93);
		}
	} else {
		triangle(Vector2(-4.6, 5.2), Vector2(-4.6, -5.2), Vector2(6.9, 0), 0.30);
		triangle(Vector2(-3.3, 3.5), Vector2(-3.3, 0), Vector2(4.8, 0), 0.95);
		triangle(Vector2(-3.3, 0), Vector2(-3.3, -3.5), Vector2(4.8, 0), 0.72);
	}
	mesh->surface_end();
	return mesh;
}

Vector3 axis_direction(int axis, bool positive) {
	Vector3 direction;
	direction[axis] = positive ? 1.0 : -1.0;
	return direction;
}

Vector3 horizontal(Vector3 at, const Vector3 &fallback) {
	at.y = 0;
	return at.length_squared() > 1e-6 ? at.normalized() : fallback;
}

Vector3 pillar_center(const CaveSculpt &sculpt, real_t height) {
	const real_t size = sculpt.get_size().y;
	const Vector2 lean = sculpt.get_lean().limit_length(std::min<real_t>(4.0, size * 0.75));
	return Vector3(lean.x, size, lean.y) * (height - 0.5);
}

std::vector<Vector2> pillar_profile(const CaveSculpt &sculpt) {
	auto profile = sculpt.get_rock_edit(Transform3D()).profile;
	if (profile.empty()) {
		profile = { Vector2(0, 1), Vector2(0.5, sculpt.get_waist()), Vector2(1, 1) };
	}
	return profile;
}

PackedVector2Array pack_profile(const std::vector<Vector2> &source) {
	PackedVector2Array result;
	result.resize(static_cast<int64_t>(source.size()));
	for (int64_t index = 0; index < result.size(); ++index) {
		result.set(index, source[index]);
	}
	return result;
}

real_t cave_surface_depth(Cave &cave, const Vector3 &origin, const Vector3 &direction) {
	const Transform3D cave_from_world = cave.get_global_transform().affine_inverse();
	const Dictionary hit = cave.pick_surface(cave_from_world.xform(origin),
			cave_from_world.basis.xform(direction).normalized());
	return hit.is_empty() ? -1.0 : (cave.to_global(hit["position"]) - origin).dot(direction);
}

real_t world_units_per_pixel(Camera3D &camera, const Vector3 &world) {
	const Vector3 up = camera.get_camera_transform().basis.get_column(1);
	const real_t units = camera.unproject_position(world + up).distance_to(camera.unproject_position(world));
	return units > 1e-6 ? 1.0 / units : 0.035;
}

bool place_grip(Grip &grip, Cave &cave, CaveSculpt &sculpt, Camera3D &camera, const Vector3 &location) {
	grip.world = sculpt.to_global(location);
	if (camera.is_position_behind(grip.world)) {
		return false;
	}
	const Vector2 screen = camera.unproject_position(grip.world);
	const Vector3 origin = camera.project_ray_origin(screen);
	const Vector3 direction = camera.project_ray_normal(screen);
	const real_t depth = (grip.world - origin).dot(direction);
	const real_t bedrock = cave_surface_depth(cave, origin, direction);
	if (bedrock >= 0 && depth > bedrock - 0.015) {
		const real_t tolerance = sculpt.affects_cave() ? 0.24 : 0.035;
		if (depth - bedrock > tolerance) {
			return false;
		}
		const real_t lift = std::clamp<real_t>(world_units_per_pixel(camera, grip.world) * 3.5, 0.03, 0.18);
		grip.world = origin + direction * (bedrock - lift);
	}
	const Vector2 delta = camera.unproject_position(sculpt.to_global(location + grip.axis * grip.reach)) - screen;
	const Vector2 visual = delta.length_squared() > 18.0 ? delta : Vector2(0, grip.positive ? -1.0 : 1.0);
	grip.screen_axis = visual.normalized();
	grip.pixels_per_scale = std::max<real_t>(36.0, delta.length());
	grip.angle = std::fmod(std::atan2(visual.y, visual.x) / full_turn + 1.0, 1.0);
	return true;
}

bool triangle_occludes(const Vector3 &origin, const Vector3 &ray, real_t depth, const Vector3 &a,
		const Vector3 &b, const Vector3 &c) {
	const Vector3 side = c - a;
	const Vector3 edge = b - a;
	const Vector3 p = ray.cross(side);
	const real_t determinant = edge.dot(p);
	if (Math::abs(determinant) < 1e-7) {
		return false;
	}
	const Vector3 relative = origin - a;
	const real_t u = relative.dot(p) / determinant;
	if (u < 0.0 || u > 1.0) {
		return false;
	}
	const Vector3 q = relative.cross(edge);
	const real_t v = ray.dot(q) / determinant;
	const real_t hit = side.dot(q) / determinant;
	return v >= 0.0 && u + v <= 1.0 && hit > 0.0 && hit < depth;
}

bool boulder_occludes(CaveSculpt &sculpt, const Vector3 &origin, const Vector3 &direction, real_t depth) {
	if (sculpt.affects_cave()) {
		return false;
	}
	const Ref<ArrayMesh> mesh = sculpt.get_boulder_mesh();
	if (mesh.is_null()) {
		return false;
	}
	const Transform3D inverse = sculpt.get_global_transform().affine_inverse();
	const Vector3 local_origin = inverse.xform(origin);
	const Vector3 local_direction = inverse.basis.xform(direction);
	if (!mesh->get_aabb().intersects_ray(local_origin, local_direction)) {
		return false;
	}
	const PackedVector3Array triangles = mesh->get_faces();
	for (int64_t i = 0; i + 2 < triangles.size(); i += 3) {
		if (triangle_occludes(local_origin, local_direction, depth, triangles[i], triangles[i + 1], triangles[i + 2])) {
			return true;
		}
	}
	return false;
}

real_t initial_radius(const CaveSculpt &sculpt, const std::vector<Vector2> &profile, real_t height) {
	if (sculpt.get_pillar_profile().is_empty()) {
		const real_t progress = std::clamp<real_t>((Math::abs(2.0 * height - 1.0) - 0.22) / 0.72, 0.0, 1.0);
		return sculpt.get_waist() + (1.0 - sculpt.get_waist()) * progress * progress * (3.0 - 2.0 * progress);
	}
	const auto next = std::upper_bound(profile.begin(), profile.end(), height,
			[](real_t t, const Vector2 &key) { return t < key.x; });
	if (next == profile.begin()) {
		return next->y;
	}
	const Vector2 previous = *(next - 1);
	return next == profile.end() ? previous.y : Math::lerp(previous.y, next->y, (height - previous.x) / (next->x - previous.x));
}

bool insert_profile_station(Cave &cave, CaveSculpt &sculpt, Camera3D &camera, const Vector2 &screen,
		EditorUndoRedoManager &undo) {
	const Vector3 origin = camera.project_ray_origin(screen);
	const Vector3 direction = camera.project_ray_normal(screen);
	const real_t depth = cave_surface_depth(cave, origin, direction);
	if (depth < 0) {
		return false;
	}
	const Vector3 hit = sculpt.to_local(origin + direction * depth);
	const Vector3 size = sculpt.get_size();
	const real_t height = hit.y / size.y + 0.5;
	if (height <= 0.03 || height >= 0.97) {
		return false;
	}
	const Vector3 offset = hit - pillar_center(sculpt, height);
	const Vector3 radial(offset.x / size.x, 0, offset.z / size.z);
	if (radial.is_zero_approx() || sculpt.get_pillar_handle_position(height, radial).distance_to(hit) > 0.22) {
		return false;
	}
	auto profile = pillar_profile(sculpt);
	if (std::any_of(profile.begin(), profile.end(), [&](const Vector2 &station) { return Math::abs(station.x - height) < 0.04; })) {
		return false;
	}
	profile.emplace_back(height, initial_radius(sculpt, profile, height));
	std::sort(profile.begin(), profile.end(), [](const Vector2 &a, const Vector2 &b) { return a.x < b.x; });
	undo.create_action("Add Pillar Profile Station", UndoRedo::MERGE_DISABLE, &cave);
	undo.add_do_property(&sculpt, "pillar_profile", pack_profile(profile));
	undo.add_undo_property(&sculpt, "pillar_profile", sculpt.get_pillar_profile());
	undo.commit_action();
	return true;
}

} // namespace

struct CaveEditorShapeHandleState {
	uint64_t target = 0;
	uint64_t display = 0;
	bool pillar = false;
	std::vector<Grip> grips;
	Drag drag;
};

void CaveEditor::_clear_shape_handles() {
	if (!shape_handles) {
		return;
	}
	const auto state = std::move(shape_handles);
	if (state->drag.active()) {
		if (auto *sculpt = Object::cast_to<CaveSculpt>(ObjectDB::get_instance(state->target))) {
			sculpt->set(state->drag.property, state->drag.original);
		}
	}
	if (auto *display = Object::cast_to<MultiMeshInstance3D>(ObjectDB::get_instance(state->display))) {
		display->hide();
		display->queue_free();
	}
}

void CaveEditor::_update_shape_handles(Camera3D *camera) {
	Cave *cave = _cave();
	auto *sculpt = Object::cast_to<CaveSculpt>(_target());
	const bool pillar = sculpt != nullptr && sculpt->get_shape() == CaveSculpt::PILLAR;
	if (cave == nullptr || sculpt == nullptr || tool != SELECT || !sculpt->is_visible_in_tree() ||
			(!pillar && sculpt->get_shape() != CaveSculpt::BOULDER)) {
		_clear_shape_handles();
		return;
	}
	if (camera == nullptr || !camera->is_inside_tree()) {
		return;
	}
	if (!shape_handles || shape_handles->target != sculpt->get_instance_id() || shape_handles->pillar != pillar) {
		_clear_shape_handles();
		shape_handles = std::make_shared<CaveEditorShapeHandleState>();
		shape_handles->target = sculpt->get_instance_id();
		shape_handles->pillar = pillar;
	}
	auto &state = *shape_handles;
	state.grips.clear();
	const Transform3D from_world = sculpt->get_global_transform().affine_inverse();
	const Transform3D camera_world = camera->get_camera_transform();
	const Vector3 right = horizontal(from_world.basis.xform(camera_world.basis.get_column(0)), Vector3(1, 0, 0));
	const Vector3 front = horizontal(camera->get_projection() == Camera3D::PROJECTION_ORTHOGONAL ?
			from_world.basis.xform(camera_world.basis.get_column(2)) : from_world.xform(camera_world.origin), Vector3(0, 0, 1));
	if (pillar) {
		const auto profile = pillar_profile(*sculpt);
		for (int i = 0; i < static_cast<int>(profile.size()); ++i) {
			const real_t height = profile[i].x;
			for (const bool positive : { false, true }) {
				const Vector3 radial = (right * (positive ? 0.96 : -0.96) + front * 0.28).normalized();
				const Vector3 surface = sculpt->get_pillar_handle_position(height, radial);
				const Vector3 offset = surface - pillar_center(*sculpt, height);
				Grip grip;
				grip.index = i;
				grip.positive = positive;
				grip.axis = offset.normalized();
				grip.value = profile[i].y;
				grip.reach = offset.length() / grip.value;
				const real_t inner = (std::clamp<real_t>(height, 0.09, 0.91) - height) * sculpt->get_size().y;
				if (place_grip(grip, *cave, *sculpt, *camera, surface + grip.axis * 0.07 + Vector3(0, inner, 0))) {
					state.grips.push_back(grip);
				}
			}
		}
	} else {
		for (int axis = 0; axis < 3; ++axis) {
			for (const bool positive : { false, true }) {
				Grip grip;
				grip.index = axis;
				grip.positive = positive;
				grip.axis = axis_direction(axis, positive);
				grip.value = (positive ? sculpt->get_boulder_positive() : sculpt->get_boulder_negative())[axis];
				Vector3 surface = sculpt->get_boulder_handle_position(axis, positive);
				Vector3 direction = grip.axis;
				if (axis == 1 && !positive) {
					direction = (front * 0.80 + grip.axis * 0.60).normalized();
					surface = sculpt->get_boulder_surface_position(direction);
				}
				grip.reach = Math::abs(surface[axis]) / grip.value;
				if (place_grip(grip, *cave, *sculpt, *camera, surface + direction * 0.07)) {
					state.grips.push_back(grip);
				}
			}
		}
	}
	auto *display = Object::cast_to<MultiMeshInstance3D>(ObjectDB::get_instance(state.display));
	if (state.grips.empty()) {
		if (display) {
			display->hide();
		}
		return;
	}
	if (!display) {
		Ref<Shader> shader;
		shader.instantiate();
		shader->set_code(grip_shader);
		Ref<ShaderMaterial> material;
		material.instantiate();
		material->set_shader(shader);
		Ref<MultiMesh> mesh;
		mesh.instantiate();
		mesh->set_transform_format(MultiMesh::TRANSFORM_3D);
		mesh->set_use_custom_data(true);
		mesh->set_mesh(make_grip_mesh(pillar));
		display = memnew(MultiMeshInstance3D);
		display->set_name("_CaveShapeGrips");
		display->set_multimesh(mesh);
		display->set_material_override(material);
		display->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		cave->add_child(display, false, Node::INTERNAL_MODE_BACK);
		state.display = display->get_instance_id();
	}
	const Ref<MultiMesh> mesh = display->get_multimesh();
	const int count = static_cast<int>(state.grips.size());
	if (mesh->get_instance_count() != count) {
		mesh->set_instance_count(count);
	}
	const Color axis_colors[] = { Color(0.89, 0.57, 0.50), Color(0.57, 0.79, 0.55), Color(0.54, 0.70, 0.89) };
	for (int i = 0; i < count; ++i) {
		const Grip &grip = state.grips[i];
		const bool held = state.drag.active() && grip.index == state.drag.grip.index &&
				(pillar || grip.positive == state.drag.grip.positive);
		const Color tint = (held ? Color(1.0, 0.83, 0.57) : (pillar ? Color(0.81, 0.76, 0.65) : axis_colors[grip.index])).srgb_to_linear();
		mesh->set_instance_transform(i, Transform3D(Basis(), cave->to_local(grip.world)));
		mesh->set_instance_custom_data(i, Color(tint.r, tint.g, tint.b, pillar ? 0.0 : grip.angle));
	}
	display->show();
}

int32_t CaveEditor::_shape_handle_input(Camera3D *camera, const Ref<InputEvent> &event) {
	Cave *cave = _cave();
	auto *sculpt = Object::cast_to<CaveSculpt>(_target());
	if (!cave || !sculpt || !camera || tool != SELECT ||
			(sculpt->get_shape() != CaveSculpt::BOULDER && sculpt->get_shape() != CaveSculpt::PILLAR)) {
		return AFTER_GUI_INPUT_PASS;
	}
	const Ref<InputEventMouseButton> click = event;
	if (shape_handles && shape_handles->drag.active()) {
		Drag &drag = shape_handles->drag;
		const Ref<InputEventKey> key = event;
		const bool escape = key.is_valid() && key->is_pressed() && key->get_keycode() == KEY_ESCAPE;
		const bool right = click.is_valid() && click->is_pressed() && click->get_button_index() == MOUSE_BUTTON_RIGHT;
		const bool released = click.is_valid() && !click->is_pressed() && click->get_button_index() == MOUSE_BUTTON_LEFT;
		if (escape || right || released) {
			const StringName property = drag.property;
			const Variant original = drag.original;
			drag = Drag();
			if (released) {
				const Variant next = sculpt->get(property);
				if (next != original) {
					auto *undo = get_undo_redo();
					undo->create_action(sculpt->get_shape() == CaveSculpt::PILLAR ? "Shape Pillar Profile" : "Mould Boulder",
							UndoRedo::MERGE_DISABLE, cave);
					undo->add_do_property(sculpt, property, next);
					undo->add_undo_property(sculpt, property, original);
					undo->commit_action(false);
				}
			} else {
				sculpt->set(property, original);
			}
			_update_shape_handles(camera);
			if (toolbar) {
				toolbar->set_status(String());
			}
			return AFTER_GUI_INPUT_STOP;
		}
		if (const Ref<InputEventMouseMotion> motion = event; motion.is_valid()) {
			const Vector2 screen = motion->get_position();
			const real_t scale_delta = (screen - drag.start).dot(drag.grip.screen_axis) / drag.grip.pixels_per_scale;
			const bool pillar = shape_handles->pillar;
			const real_t value = std::clamp<real_t>(drag.grip.value + scale_delta,
					pillar ? profile_min : cave::MIN_BOULDER_SIDE_SCALE, pillar ? profile_max : cave::MAX_BOULDER_SIDE_SCALE);
			Variant next = drag.original;
			if (Math::abs(value - drag.grip.value) > 0.002) {
				if (pillar) {
					auto profile = drag.profile;
					profile[drag.grip.index].y = value;
					next = pack_profile(profile);
				} else {
					Vector3 sides = next;
					sides[drag.grip.index] = value;
					next = sides;
				}
			}
			if (next != sculpt->get(drag.property)) {
				sculpt->set(drag.property, next);
			}
			if (toolbar) {
				String label = pillar ? String("Pillar radius") : String("Boulder radius ") +
						(drag.grip.positive ? "+" : "-") + String(drag.grip.index == 0 ? "X" : (drag.grip.index == 1 ? "Y" : "Z"));
				toolbar->set_status(label + String::utf8("  ×") + String::num(value, 2));
			}
			_update_shape_handles(camera);
			return AFTER_GUI_INPUT_STOP;
		}
		return AFTER_GUI_INPUT_PASS;
	}
	if (click.is_null() || click->get_button_index() != MOUSE_BUTTON_LEFT || !click->is_pressed() ||
			click->is_alt_pressed() || click->is_ctrl_pressed() || click->is_meta_pressed()) {
		return AFTER_GUI_INPUT_PASS;
	}
	const bool pillar = sculpt->get_shape() == CaveSculpt::PILLAR;
	const Vector2 screen = click->get_position();
	if (click->is_shift_pressed()) {
		if (pillar && click->is_double_click() && insert_profile_station(*cave, *sculpt, *camera, screen, *get_undo_redo())) {
			_update_shape_handles(camera);
			return AFTER_GUI_INPUT_STOP;
		}
		return AFTER_GUI_INPUT_PASS;
	}
	_update_shape_handles(camera);
	if (!shape_handles) {
		return AFTER_GUI_INPUT_PASS;
	}
	const Vector3 origin = camera->project_ray_origin(screen);
	const Vector3 direction = camera->project_ray_normal(screen);
	const real_t shell_depth = cave_surface_depth(*cave, origin, direction);
	const Grip *hit = nullptr;
	real_t nearest = pick_radius * pick_radius;
	for (const Grip &grip : shape_handles->grips) {
		const real_t distance = camera->unproject_position(grip.world).distance_squared_to(screen);
		if (distance >= nearest || grip.reach <= 0.005) {
			continue;
		}
		const real_t depth = (grip.world - origin).dot(direction);
		const real_t margin = std::clamp<real_t>(world_units_per_pixel(*camera, grip.world) * 2.0, 0.015, 0.12);
		if ((shell_depth >= 0 && shell_depth < depth - margin) || boulder_occludes(*sculpt, origin, direction, depth - margin)) {
			continue;
		}
		hit = &grip;
		nearest = distance;
	}
	if (hit == nullptr) {
		return AFTER_GUI_INPUT_PASS;
	}
	Drag &drag = shape_handles->drag;
	drag.grip = *hit;
	drag.property = pillar ? "pillar_profile" : (hit->positive ? "boulder_positive" : "boulder_negative");
	drag.original = sculpt->get(drag.property);
	if (pillar) {
		drag.profile = pillar_profile(*sculpt);
	}
	drag.start = screen;
	_update_shape_handles(camera);
	return AFTER_GUI_INPUT_STOP;
}

} // namespace godot

#include "cave_graph.h"

#include <godot_cpp/classes/box_shape3d.hpp>
#include <godot_cpp/classes/collision_shape3d.hpp>
#include <godot_cpp/classes/curve3d.hpp>
#include <godot_cpp/classes/marker3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/memory.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace godot {
namespace {

constexpr double MIN_SEGMENT_RUN = 0.45;
constexpr double MIN_STAIR_RISE = 0.12;
constexpr double MIN_STAIR_WIDTH = 0.9;
constexpr double MAX_SLOPE_DEGREES = 34.0;
constexpr double MAX_GRADE = 0.6745085168424267; // tan(34 degrees)
constexpr double SOCKET_TOLERANCE = 0.03;
const Vector2 NEUTRAL_PROFILE(1, 1);

bool fail(String &error, const String &message) {
	error = message;
	return false;
}

std::string identifier(const String &value) {
	const CharString utf8 = value.utf8();
	return std::string(utf8.get_data(), utf8.length());
}

String label(const std::string &value) {
	return String::utf8(value.data(), value.size());
}

bool finite_number(const Variant &value) {
	return (value.get_type() == Variant::INT || value.get_type() == Variant::FLOAT)
			&& std::isfinite(static_cast<double>(value));
}

bool positive_number(const Variant &value) {
	return finite_number(value) && static_cast<double>(value) > 0.0;
}

float section_scale(const Variant &value) {
	return finite_number(value) ? static_cast<float>(std::clamp(static_cast<double>(value), 0.5, 2.5)) : 1.0f;
}

bool valid_size(const Vector3 &size) {
	return size.is_finite() && std::min({ size.x, size.y, size.z }) > 0.0;
}

bool usable_transform(const Transform3D &value) {
	if (!value.is_finite()) {
		return false;
	}
	const double determinant = value.basis.determinant();
	return std::isfinite(determinant) && determinant != 0.0 && value.affine_inverse().is_finite();
}

bool read_module_boxes(Node3D *root, const String &name, const Transform3D &placement, bool required,
		std::vector<cave::Box> &boxes, String &error) {
	Node *node = root->get_node_or_null(NodePath(name));
	if (!required && node == nullptr) {
		return true;
	}
	auto *group = Object::cast_to<Node3D>(node);
	if (group == nullptr || group->is_set_as_top_level()) {
		return fail(error, "Add a local Node3D named " + name + " at the module root.");
	}
	if (required && group->get_child_count() == 0) {
		return fail(error, "Add at least one disabled box helper to Clearances.");
	}
	const Transform3D group_transform = placement * group->get_transform();
	for (int index = 0; index < group->get_child_count(); ++index) {
		Node *child = group->get_child(index);
		auto *helper = Object::cast_to<CollisionShape3D>(child);
		const Ref<BoxShape3D> shape = helper == nullptr ? Ref<BoxShape3D>() : Ref<BoxShape3D>(helper->get_shape());
		const String helper_name = child->get_name();
		const String description = "Helper '" + helper_name + "' in " + name;
		if (helper == nullptr || shape.is_null()) {
			return fail(error, description + String(" needs a CollisionShape3D with a BoxShape3D."));
		}
		if (!helper->is_disabled()) {
			return fail(error, "Disable helper '" + helper_name + "' in " + name + " so it cannot affect gameplay collision.");
		}
		const Transform3D transform = group_transform * helper->get_transform();
		if (helper->is_set_as_top_level() || !usable_transform(transform)) {
			return fail(error, description + String(" needs a finite, invertible local transform."));
		}
		const Vector3 size = shape->get_size();
		if (!valid_size(size)) {
			return fail(error, "Give box '" + helper_name + "' in " + name + " positive, finite dimensions.");
		}
		boxes.push_back({ transform, size });
	}
	return true;
}

bool read_module_route(Node3D *root, const Transform3D &placement, cave::Module &module, String &error) {
	module.walk_route.push_back(module.sockets.front().origin);
	if (Node *node = root->get_node_or_null(NodePath("WalkRoute"))) {
		auto *group = Object::cast_to<Node3D>(node);
		if (group == nullptr || group->is_set_as_top_level()) {
			return fail(error, "WalkRoute must be a local Node3D under the module root.");
		}
		const Transform3D transform = placement * group->get_transform();
		for (int index = 0; index < group->get_child_count(); ++index) {
			auto *marker = Object::cast_to<Marker3D>(group->get_child(index));
			if (marker == nullptr || marker->is_set_as_top_level()) {
				return fail(error, "WalkRoute must contain only ordered local Marker3D waypoints.");
			}
			const Vector3 point = transform.xform(marker->get_position());
			if (!point.is_finite()) {
				return fail(error, "WalkRoute waypoint '" + String(marker->get_name()) + "' needs a finite position.");
			}
			if (!module.walk_route.back().is_equal_approx(point)) {
				module.walk_route.push_back(point);
			}
		}
	}
	const Vector3 finish = module.sockets.back().origin;
	if (module.walk_route.size() > 1 && module.walk_route.back().is_equal_approx(finish)) {
		module.walk_route.back() = finish;
	} else if (module.walk_route.back() != finish) {
		module.walk_route.push_back(finish);
	}
	return true;
}

bool read_module_helpers(Node *probe, const Transform3D &placement, cave::Module &module, String &error) {
	auto *root = Object::cast_to<Node3D>(probe);
	if (root == nullptr || root->is_set_as_top_level()) {
		return fail(error, "The module scene needs a local Node3D root.");
	}
	auto *connections = Object::cast_to<Node3D>(root->get_node_or_null(NodePath("Connections")));
	if (connections == nullptr || connections->is_set_as_top_level()) {
		return fail(error, "Add a local Node3D named Connections at the module root.");
	}
	if (connections->get_child_count() != 2) {
		return fail(error, "Place exactly two ordered Marker3D children under Connections.");
	}
	const Transform3D connection_transform = placement * connections->get_transform();
	for (int index = 0; index < connections->get_child_count(); ++index) {
		auto *marker = Object::cast_to<Marker3D>(connections->get_child(index));
		if (marker == nullptr) {
			return fail(error, "Connections must contain only Marker3D sockets.");
		}
		const String socket_name = "Socket '" + String(marker->get_name()) + "'";
		const Transform3D socket = connection_transform * marker->get_transform();
		if (marker->is_set_as_top_level() || !usable_transform(socket)) {
			return fail(error, socket_name + String(" needs a finite local transform."));
		}
		const Vector3 forward = -socket.basis.get_column(2).normalized();
		if (std::abs(forward.y) > 0.10) {
			return fail(error, socket_name + String(" needs its local -Z axis pointing horizontally out to the cave."));
		}
		const Variant width = marker->get_meta("width", 2.15);
		const Variant height = marker->get_meta("height", 2.55);
		if (!positive_number(width) || !positive_number(height)) {
			return fail(error, socket_name + String(" needs positive, finite width and height metadata."));
		}
		const Vector2 profile(static_cast<double>(width), static_cast<double>(height));
		if (!profile.is_finite() || std::min(profile.x, profile.y) <= 0.0) {
			return fail(error, socket_name + String(" has width or height outside the supported range."));
		}
		module.sockets.push_back(socket);
		module.socket_profiles.push_back(profile);
	}
	return read_module_boxes(root, "Clearances", placement, true, module.clearances, error)
			&& read_module_boxes(root, "RockContacts", placement, false, module.contacts, error)
			&& read_module_route(root, placement, module, error);
}

bool describe_scene_module(const Ref<PackedScene> &scene, const Transform3D &placement,
		const String &passage_id, cave::Module &result, String &error) {
	if (scene.is_null() || !scene->can_instantiate()) {
		return fail(error, "Choose a valid PackedScene for this module.");
	}
	if (!usable_transform(placement)) {
		return fail(error, "Give this module a finite, invertible placement transform.");
	}
	Node *probe = scene->instantiate();
	if (probe == nullptr) {
		return fail(error, "This module scene could not be instantiated.");
	}
	cave::Module described_module;
	const bool described = read_module_helpers(probe, placement, described_module, error);
	memdelete(probe);
	if (!described) {
		return false;
	}
	if (described_module.sockets.front().origin.is_equal_approx(described_module.sockets.back().origin)) {
		return fail(error, passage_id.is_empty() ? String("Separate the two Connections markers in the module.")
												 : "Separate the two Connections markers in '" + passage_id + "'.");
	}
	result = std::move(described_module);
	return true;
}

bool compile_module(const Dictionary &source, const std::vector<Vector3> &points, cave::Passage &passage,
		Ref<PackedScene> &scene, Transform3D &placement, String &error) {
	scene = source.get("module_scene", Variant());
	if (scene.is_null()) {
		return fail(error, "Assign a PackedScene to the Scene passage.");
	}
	const Variant transform = source.get("module_transform", Variant());
	if (transform.get_type() != Variant::TRANSFORM3D || !Transform3D(transform).is_finite()) {
		return fail(error, "Place the Scene module with a finite 3D transform.");
	}
	placement = transform;
	if (!describe_scene_module(scene, placement, label(passage.id), passage.module, error)) {
		return false;
	}
	for (int index = 0; index < 2; ++index) {
		const double distance = points[index].distance_to(passage.module.sockets[index].origin);
		if (distance > SOCKET_TOLERANCE) {
			return fail(error, "Align point '" + label(passage.ids[index]) + "' to socket "
							+ String::num_int64(index + 1) + " of '" + label(passage.id) + "' ("
							+ String::num(distance, 2) + " m apart).");
		}
	}
	passage.path = passage.module.walk_route;
	return true;
}

String stair_rise_message(const String &name) {
	return "Give the landings of " + name + " at least 0.12 m of elevation difference, or use Tunnel terrain.";
}

String short_segment_message(const String &name) {
	return "Space nearby points in " + name + " at least 0.45 m apart horizontally.";
}

String steep_segment_message(const String &name, double angle, double required_run) {
	return name + String(" is too steep for the player (") + String::num(angle, 1)
			+ String::utf8("°, limit 34°). Increase the horizontal run to ")
			+ String::num(required_run, 2) + " m or reduce the elevation difference.";
}

Dictionary segment_issue(const char *code, const String &message, const String &passage_id, int64_t passage_index,
		int64_t segment_index, const String &from_id, const String &to_id) {
	Dictionary issue;
	issue["code"] = String(code);
	issue["error"] = message;
	issue["message"] = message;
	issue["passage_index"] = passage_index;
	issue["segment_index"] = segment_index;
	issue["passage_id"] = passage_id;
	issue["from_id"] = from_id;
	issue["to_id"] = to_id;
	return issue;
}

bool validate_run(const cave::Passage &passage, const std::vector<Vector3> &points, String &error) {
	const String name = label(passage.id);
	if (passage.mode == cave::STAIRS) {
		if (points.size() > 2) {
			return fail(error, name + String(" is a straight flight. Place a landing between two flights to turn."));
		}
		if (std::abs(static_cast<double>(points.front().y) - points.back().y) < MIN_STAIR_RISE) {
			return fail(error, stair_rise_message(name));
		}
	}
	for (size_t index = 1; index < points.size(); ++index) {
		const Vector3 difference = points[index] - points[index - 1];
		const double run = Vector2(difference.x, difference.z).length();
		if (run < MIN_SEGMENT_RUN) {
			return fail(error, short_segment_message(name));
		}
		const double rise = std::abs(difference.y);
		if (rise / run > MAX_GRADE) {
			const double angle = Math::rad_to_deg(std::atan2(rise, run));
			return fail(error, steep_segment_message(name, angle, rise / MAX_GRADE));
		}
	}
	return true;
}

bool sample_run(const std::vector<Vector3> &points, const std::vector<Vector2> &profiles,
		const cave::BuildInput &input, cave::Passage &passage, String &error) {
	std::vector<Vector3> handles;
	handles.reserve(points.size());
	for (size_t index = 0; index < points.size(); ++index) {
		const Vector3 previous = points[index == 0 ? 0 : index - 1];
		const Vector3 next = points[std::min(index + 1, points.size() - 1)];
		handles.push_back((next - previous) / 6.0f);
	}
	passage.path.push_back(points.front());
	if (!profiles.empty()) {
		passage.profiles.push_back(profiles.front());
	}
	Ref<Curve3D> section;
	section.instantiate();
	section->set_bake_interval(0.12f);
	for (size_t end = 1; end < points.size(); ++end) {
		if (input.cancelled()) {
			return false;
		}
		// Avoid allocating an unbounded baked curve for inputs that cannot fit the density grid.
		const Vector3 span = (points[end] - points[end - 1]).abs();
		const double minimum_dimension = std::max({ span.x, span.y, span.z }) / static_cast<double>(input.step);
		if (!std::isfinite(minimum_dimension) || minimum_dimension > input.max_samples) {
			return fail(error, "The cave bounds are too large for this test. Bring points closer or narrow the passages.");
		}
		section->clear_points();
		section->add_point(points[end - 1], Vector3(), handles[end - 1]);
		section->add_point(points[end], -handles[end], Vector3());
		const double length = section->get_baked_length();
		const int samples = std::max(2, static_cast<int>(std::round(length / 0.32)));
		for (int index = 1; index < samples; ++index) {
			passage.path.push_back(section->sample_baked(length * index / samples, true));
			if (!profiles.empty()) {
				passage.profiles.push_back(profiles[end - 1].lerp(profiles[end], static_cast<double>(index) / samples));
			}
		}
		passage.path.push_back(points[end]);
		if (!profiles.empty()) {
			passage.profiles.push_back(profiles[end]);
		}
	}
	return true;
}

struct Point {
	Variant position;
	Vector2 profile;
};

struct PassageSource {
	cave::Passage passage;
	std::vector<Vector3> positions;
	std::vector<Vector2> profiles;
	Dictionary source;
};

bool read_passage_settings(const Dictionary &source, cave::Passage &passage, String &error) {
	if (passage.mode == cave::SCENE) {
		return true;
	}
	struct Setting {
		const char *key;
		const char *display;
		double fallback;
		float cave::Passage::*field;
	};
	const Setting settings[] = {
		{ "width_scale", "width scale", 1.0, &cave::Passage::width_scale },
		{ "ceiling_scale", "ceiling scale", 1.0, &cave::Passage::ceiling_scale },
		{ "stair_width", "stair width", 1.65, &cave::Passage::stair_width },
	};
	for (const Setting &setting : settings) {
		const Variant value = source.get(setting.key, setting.fallback);
		if (!positive_number(value)) {
			return fail(error, "Passage '" + label(passage.id) + "' needs a positive, finite " + setting.display + ".");
		}
		const float scale = static_cast<double>(value);
		if (!std::isfinite(scale) || scale <= 0.0f) {
			return fail(error, "The cave bounds are too large for this test. Bring points closer or narrow the passages.");
		}
		passage.*(setting.field) = scale;
	}
	return true;
}

void read_rock_edits(const TypedArray<Dictionary> &source, std::vector<cave::RockEdit> &edits) {
	std::unordered_set<std::string> ids;
	for (int64_t index = 0; index < source.size(); ++index) {
		const Dictionary settings = source[index];
		const Variant id_value = settings.get("id", Variant());
		const Variant operation = settings.get("operation", Variant());
		const Variant position = settings.get("position", Variant());
		const Variant size = settings.get("size", Variant());
		const Variant blend = settings.get("blend", 0.4);
		const Variant shape = settings.get("shape", cave::ELLIPSOID);
		if (id_value.get_type() != Variant::STRING || String(id_value).is_empty()
				|| operation.get_type() != Variant::INT || shape.get_type() != Variant::INT
				|| position.get_type() != Variant::VECTOR3 || !Vector3(position).is_finite()
				|| size.get_type() != Variant::VECTOR3 || !valid_size(size) || !finite_number(blend)) {
			continue;
		}
		const int64_t operation_number = operation;
		const int64_t shape_number = shape;
		if ((operation_number != cave::CARVE && operation_number != cave::ADD_ROCK)
				|| shape_number < cave::ELLIPSOID || shape_number > cave::DOORWAY
				|| (shape_number != cave::ELLIPSOID
						&& operation_number != (shape_number == cave::DOORWAY ? cave::CARVE : cave::ADD_ROCK))) {
			continue;
		}

		cave::RockEdit edit;
		edit.operation = operation_number;
		edit.shape = shape_number;
		edit.position = position;
		edit.size = Vector3(size).clampf(0.4f, 24.0f);
		edit.blend = std::clamp(static_cast<double>(blend), 0.0, 1.5);
		if (edit.shape != cave::ELLIPSOID) {
			const Variant yaw = settings.get("yaw", 0.0);
			if (!finite_number(yaw)) {
				continue;
			}
			edit.yaw = Math::wrapf(static_cast<double>(yaw), -Math::PI, Math::PI);
		}
		if (edit.shape == cave::PILLAR) {
			const Variant lean = settings.get("lean", Vector2());
			const Variant waist = settings.get("waist", 0.68);
			if (lean.get_type() != Variant::VECTOR2 || !Vector2(lean).is_finite() || !finite_number(waist)) {
				continue;
			}
			edit.lean = Vector2(lean).limit_length(std::min(4.0f, edit.size.y * 0.75f));
			edit.waist = std::clamp(static_cast<double>(waist), 0.35, 1.0);
		}
		if (edit.shape == cave::PILLAR) {
			const Variant profile_value = settings.get("profile", settings.get("pillar_profile", Variant()));
			if (profile_value.get_type() == Variant::PACKED_VECTOR2_ARRAY) {
				const PackedVector2Array profile = profile_value;
				std::map<float, float> keys;
				for (int64_t point = 0; point < profile.size(); ++point) {
					const Vector2 control = profile[point];
					if (control.is_finite()) {
						keys[std::clamp(control.x, 0.0f, 1.0f)] = std::clamp(control.y, 0.05f, 2.5f);
					}
				}
				edit.profile.reserve(keys.size());
				for (const auto &[progress, radius] : keys) {
					edit.profile.emplace_back(progress, radius);
				}
			}
		}
		const Variant form = settings.get("doorway_form", cave::ARCH);
		if (form.get_type() == Variant::INT) {
			edit.doorway_form = std::clamp<int64_t>(form, cave::ARCH, cave::ROUND);
		}
		const Variant rise = settings.get("arch_rise", 0.0);
		if (finite_number(rise)) {
			edit.arch_rise = std::clamp(static_cast<double>(rise), 0.0, 24.0);
		}
		const Variant resolution = settings.get("resolution", settings.get("boulder_resolution", 24));
		if (resolution.get_type() == Variant::INT) {
			edit.resolution = std::clamp<int64_t>(resolution, 8, 64);
		}
		const Variant roughness = settings.get("roughness", 1.0);
		if (finite_number(roughness)) {
			edit.roughness = std::clamp(static_cast<double>(roughness), 0.0, 2.0);
		}
		const Variant slot = settings.get("material_slot", -1);
		if (slot.get_type() == Variant::INT) {
			edit.material_slot = std::clamp<int64_t>(slot, -1, std::numeric_limits<int>::max());
		}
		if (ids.insert(identifier(id_value)).second) {
			edits.push_back(std::move(edit));
		}
	}
}

} // namespace

void CaveGraph::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_points"), &CaveGraph::get_points);
	ClassDB::bind_method(D_METHOD("set_points", "points"), &CaveGraph::set_points);
	ClassDB::bind_method(D_METHOD("get_passages"), &CaveGraph::get_passages);
	ClassDB::bind_method(D_METHOD("set_passages", "passages"), &CaveGraph::set_passages);
	ClassDB::bind_method(D_METHOD("get_rock_edits"), &CaveGraph::get_rock_edits);
	ClassDB::bind_method(D_METHOD("set_rock_edits", "rock_edits"), &CaveGraph::set_rock_edits);
	ClassDB::bind_method(D_METHOD("validate_layout"), &CaveGraph::validate_layout);
	ClassDB::bind_method(D_METHOD("get_segment_issues"), &CaveGraph::get_segment_issues);
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "points", PROPERTY_HINT_ARRAY_TYPE, "Dictionary"), "set_points", "get_points");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "passages", PROPERTY_HINT_ARRAY_TYPE, "Dictionary"), "set_passages", "get_passages");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "rock_edits", PROPERTY_HINT_ARRAY_TYPE, "Dictionary"), "set_rock_edits", "get_rock_edits");
}

void CaveGraph::set_points(const TypedArray<Dictionary> &value) {
	points = value;
	emit_changed();
}

void CaveGraph::set_passages(const TypedArray<Dictionary> &value) {
	passages = value;
	emit_changed();
}

void CaveGraph::set_rock_edits(const TypedArray<Dictionary> &value) {
	rock_edits = value;
	emit_changed();
}

bool CaveGraph::describe_module(const Ref<PackedScene> &scene, cave::Module &result, String &error) {
	error = String();
	return describe_scene_module(scene, Transform3D(), String(), result, error);
}

Dictionary CaveGraph::validate_layout() const {
	cave::BuildInput input;
	std::vector<Ref<PackedScene>> scenes;
	std::vector<Transform3D> placements;
	String error;
	Dictionary result;
	if (compile(input, scenes, placements, error)) {
		result["valid"] = true;
	} else {
		result["error"] = error;
	}
	return result;
}

TypedArray<Dictionary> CaveGraph::get_segment_issues() const {
	TypedArray<Dictionary> issues;
	std::unordered_map<std::string, Vector3> positions;
	positions.reserve(points.size());
	for (int64_t index = 0; index < points.size(); ++index) {
		const Dictionary point = points[index];
		const Variant id = point.get("id", Variant());
		const Variant position = point.get("position", Variant());
		if (id.get_type() == Variant::STRING && !String(id).strip_edges().is_empty()) {
			positions.emplace(identifier(id), position.get_type() == Variant::VECTOR3
							? Vector3(position) : Vector3(INFINITY, INFINITY, INFINITY));
		}
	}

	for (int64_t passage_index = 0; passage_index < passages.size(); ++passage_index) {
		const Dictionary passage = passages[passage_index];
		const Variant route_value = passage.get("points", Variant());
		const Variant mode_value = passage.get("mode", cave::TUNNEL);
		if (route_value.get_type() != Variant::PACKED_STRING_ARRAY || mode_value.get_type() != Variant::INT) {
			continue;
		}
		const int64_t mode = mode_value;
		if (mode < cave::TUNNEL || mode >= cave::SCENE) {
			continue;
		}
		const PackedStringArray route = route_value;
		const String passage_id = passage.get("id", "");
		for (int64_t segment_index = 0; segment_index + 1 < route.size(); ++segment_index) {
			const String from_id = route[segment_index];
			const String to_id = route[segment_index + 1];
			const auto from = positions.find(identifier(from_id));
			const auto to = positions.find(identifier(to_id));
			if (from_id == to_id || from == positions.end() || to == positions.end()
					|| !from->second.is_finite() || !to->second.is_finite()) {
				continue;
			}
			const double landing_rise = std::abs(static_cast<double>(to->second.y) - from->second.y);
			if (mode == cave::STAIRS && route.size() == 2 && landing_rise < MIN_STAIR_RISE) {
				Dictionary issue = segment_issue("stair_rise", stair_rise_message(passage_id), passage_id,
						passage_index, segment_index, from_id, to_id);
				issue["rise_m"] = landing_rise;
				issue["required_rise_m"] = MIN_STAIR_RISE;
				issues.append(issue);
			}

			const Vector3 delta = to->second - from->second;
			const double run = Vector2(delta.x, delta.z).length();
			const double rise = std::abs(delta.y);
			if (run < MIN_SEGMENT_RUN) {
				Dictionary issue = segment_issue("short_segment", short_segment_message(passage_id), passage_id,
						passage_index, segment_index, from_id, to_id);
				issue["run_m"] = run;
				issue["required_run_m"] = MIN_SEGMENT_RUN;
				issues.append(issue);
			}
			if (run > 0.0 && rise / run > MAX_GRADE) {
				const double angle = Math::rad_to_deg(std::atan2(rise, run));
				const double required_run = rise / MAX_GRADE;
				Dictionary issue = segment_issue("steep_segment", steep_segment_message(passage_id, angle, required_run), passage_id,
						passage_index, segment_index, from_id, to_id);
				issue["run_m"] = run;
				issue["required_run_m"] = required_run;
				issue["slope_degrees"] = angle;
				issue["limit_degrees"] = MAX_SLOPE_DEGREES;
				issues.append(issue);
			}
		}
	}
	return issues;
}

bool CaveGraph::compile(cave::BuildInput &output, std::vector<Ref<PackedScene>> &scenes,
		std::vector<Transform3D> &placements, String &error) const {
	error = String();
	std::unordered_map<std::string, Point> points_by_id;
	std::string entry_id;
	for (int64_t index = 0; index < points.size(); ++index) {
		const Dictionary point = points[index];
		const Variant id_value = point.get("id", Variant());
		if (id_value.get_type() != Variant::STRING || String(id_value).strip_edges().is_empty()) {
			return fail(error, "Every cave point needs a nonempty ID.");
		}
		const std::string id = identifier(id_value);
		if (points_by_id.find(id) != points_by_id.end()) {
			return fail(error, "Cave point '" + label(id) + "' is repeated.");
		}
		const Variant role = point.get("role", "poi");
		if (role.get_type() != Variant::STRING || (String(role) != "poi" && String(role) != "entry")) {
			return fail(error, "Cave point '" + label(id) + "' must be Entry or Point of Interest.");
		}
		if (String(role) == "entry") {
			if (!entry_id.empty()) {
				return fail(error, "Set exactly one cave point to Entry.");
			}
			entry_id = id;
		}
		points_by_id.emplace(id, Point{ point.get("position", Variant()),
										 Vector2(section_scale(point.get("width_scale", 1.0)), section_scale(point.get("ceiling_scale", 1.0))) });
	}
	if (entry_id.empty()) {
		return fail(error, "Mark one cave point as Entry.");
	}

	std::unordered_set<std::string> socket_ids;
	for (int64_t index = 0; index < passages.size(); ++index) {
		const Dictionary source = passages[index];
		const Variant mode = source.get("mode", cave::TUNNEL);
		const Variant ids = source.get("points", Variant());
		if (mode.get_type() == Variant::INT && static_cast<int64_t>(mode) == cave::SCENE
				&& ids.get_type() == Variant::PACKED_STRING_ARRAY) {
			const PackedStringArray route = ids;
			for (int64_t point_index = 0; point_index < route.size(); ++point_index) {
				socket_ids.insert(identifier(route[point_index]));
			}
		}
	}
	std::unordered_set<std::string> passage_ids;
	std::unordered_map<std::string, std::vector<size_t>> routes_at_point;
	std::vector<PassageSource> compiled;
	int64_t entry_passage = -1;
	for (int64_t index = 0; index < passages.size(); ++index) {
		const Dictionary source = passages[index];
		const Variant raw_id = source.get("id", Variant());
		if (raw_id.get_type() != Variant::STRING || String(raw_id).strip_edges().is_empty()) {
			return fail(error, "Every cave passage needs a nonempty ID.");
		}
		PassageSource &entry = compiled.emplace_back();
		entry.source = source;
		cave::Passage &passage = entry.passage;
		passage.id = identifier(raw_id);
		const String name = label(passage.id);
		if (!passage_ids.insert(passage.id).second) {
			return fail(error, "Cave passage '" + name + "' is repeated.");
		}
		const Variant route_value = source.get("points", Variant());
		if (route_value.get_type() != Variant::PACKED_STRING_ARRAY || PackedStringArray(route_value).size() < 2) {
			return fail(error, "Passage '" + name + "' needs at least two points.");
		}
		const PackedStringArray route = route_value;
		const Variant mode = source.get("mode", cave::TUNNEL);
		const int64_t mode_number = mode.get_type() == Variant::INT ? static_cast<int64_t>(mode) : -1;
		if (mode_number < cave::TUNNEL || mode_number > cave::SCENE) {
			return fail(error, "Passage '" + name + "' needs a valid passage mode.");
		}
		passage.mode = mode_number;
		if (passage.mode == cave::SCENE && route.size() != 2) {
			return fail(error, "Scene passage '" + name + "' must connect exactly two socket points.");
		}
		if (!read_passage_settings(source, passage, error)) {
			return false;
		}

		const bool profiles_supported = passage.mode == cave::TUNNEL || passage.mode == cave::CHAMBER;
		bool varying_profiles = false;
		bool reverse_entry = false;
		for (int64_t point_index = 0; point_index < route.size(); ++point_index) {
			const std::string id = identifier(route[point_index]);
			const auto point = points_by_id.find(id);
			if (point == points_by_id.end()) {
				return fail(error, "Passage '" + name + "' refers to a missing point '" + label(id) + "'.");
			}
			if (!passage.ids.empty() && passage.ids.back() == id) {
				return fail(error, "Passage '" + name + "' repeats the same point twice in a row.");
			}
			if (point->second.position.get_type() != Variant::VECTOR3 || !Vector3(point->second.position).is_finite()) {
				return fail(error, "Point '" + label(id) + "' needs a finite 3D position.");
			}
			passage.ids.push_back(id);
			entry.positions.emplace_back(point->second.position);
			if (profiles_supported) {
				const Vector2 profile = socket_ids.find(id) != socket_ids.end() ? NEUTRAL_PROFILE : point->second.profile;
				entry.profiles.push_back(profile);
				varying_profiles = varying_profiles || profile != NEUTRAL_PROFILE;
			}
			routes_at_point[id].push_back(index);
			if (id == entry_id) {
				if (passage.mode == cave::SCENE) {
					return fail(error, "Connect Entry to a generated passage before Scene passage '" + name + "'.");
				}
				const bool at_end = point_index == route.size() - 1;
				if (entry_passage >= 0 || (point_index != 0 && !at_end)) {
					return fail(error, "Entry must appear once, at an endpoint of a single passage.");
				}
				entry_passage = index;
				reverse_entry = at_end;
			}
		}
		if (!varying_profiles) {
			entry.profiles.clear();
		}
		if (reverse_entry) {
			std::reverse(passage.ids.begin(), passage.ids.end());
			std::reverse(entry.positions.begin(), entry.positions.end());
			std::reverse(entry.profiles.begin(), entry.profiles.end());
		}
	}
	if (entry_passage < 0) {
		return fail(error, "Connect Entry to one passage at an endpoint.");
	}

	std::vector<bool> visited(compiled.size());
	std::unordered_set<std::string> visited_points;
	std::vector<size_t> queue{ static_cast<size_t>(entry_passage) };
	visited[entry_passage] = true;
	for (size_t head = 0; head < queue.size(); ++head) {
		for (const std::string &id : compiled[queue[head]].passage.ids) {
			if (!visited_points.insert(id).second) {
				continue;
			}
			for (const size_t neighbor : routes_at_point.at(id)) {
				if (!visited[neighbor]) {
					visited[neighbor] = true;
					queue.push_back(neighbor);
				}
			}
		}
	}
	for (size_t index = 0; index < compiled.size(); ++index) {
		if (!visited[index]) {
			return fail(error, "Passage '" + label(compiled[index].passage.id) + "' does not connect to Entry.");
		}
	}
	std::rotate(compiled.begin(), compiled.begin() + entry_passage, compiled.begin() + entry_passage + 1);

	std::vector<cave::Passage> result;
	std::vector<Ref<PackedScene>> resolved_scenes(compiled.size());
	std::vector<Transform3D> resolved_placements(compiled.size());
	result.reserve(compiled.size());
	for (size_t index = 0; index < compiled.size(); ++index) {
		PassageSource &entry = compiled[index];
		cave::Passage &passage = entry.passage;
		if (passage.mode == cave::SCENE) {
			if (!compile_module(entry.source, entry.positions, passage, resolved_scenes[index], resolved_placements[index], error)) {
				return false;
			}
		} else {
			if (passage.mode == cave::STAIRS && entry.positions.size() == 2
					&& static_cast<double>(entry.source.get("stair_width", 1.65)) < MIN_STAIR_WIDTH) {
				return fail(error, label(passage.id) + " needs a stair width of at least 0.9 m.");
			}
			if (!validate_run(passage, entry.positions, error)
					|| !sample_run(entry.positions, entry.profiles, output, passage, error)) {
				return false;
			}
		}
		result.push_back(std::move(passage));
	}

	std::vector<cave::RockEdit> result_edits;
	read_rock_edits(rock_edits, result_edits);
	output.passages = std::move(result);
	output.rock_edits = std::move(result_edits);
	scenes = std::move(resolved_scenes);
	placements = std::move(resolved_placements);
	return true;
}

} // namespace godot

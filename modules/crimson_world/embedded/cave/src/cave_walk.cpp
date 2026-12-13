#include "cave_walk.h"

#include "cave_node.h"
#include "cave_sculpt.h"
#include "cave_stairs.h"

#include <godot_cpp/classes/capsule_shape3d.hpp>
#include <godot_cpp/classes/character_body3d.hpp>
#include <godot_cpp/classes/collision_shape3d.hpp>
#include <godot_cpp/classes/concave_polygon_shape3d.hpp>
#include <godot_cpp/classes/physics_body3d.hpp>
#include <godot_cpp/classes/physics_server3d.hpp>
#include <godot_cpp/classes/physics_test_motion_parameters3d.hpp>
#include <godot_cpp/classes/physics_test_motion_result3d.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/core/memory.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <unordered_map>
#include <utility>

namespace cave {
namespace {

using namespace godot;

std::string id_key(const String &name) {
	const CharString utf8 = name.utf8();
	return std::string(utf8.get_data(), utf8.length());
}

struct Link {
	size_t target = 0;
	size_t passage = 0;
	size_t first = 0;
	size_t last = 0;
	double distance = 0.0;
};

bool build_route(const CaveGraph &graph, const BuildInput &compiled, const String &from, const String &to,
		std::vector<Vector3> &route) {
	std::unordered_map<std::string, size_t> indices;
	std::vector<Vector3> positions;
	const TypedArray<Dictionary> points = graph.get_points();
	for (int64_t index = 0; index < points.size(); ++index) {
		const Dictionary point = points[index];
		indices.emplace(id_key(point.get("id", String())), positions.size());
		positions.push_back(point.get("position", Vector3()));
	}
	const auto start = indices.find(id_key(from));
	const auto finish = indices.find(id_key(to));
	if (start == indices.end() || finish == indices.end() || start == finish) {
		return false;
	}
	std::vector<std::vector<Link>> links(positions.size());
	for (size_t index = 0; index < compiled.passages.size(); ++index) {
		const Passage &passage = compiled.passages[index];
		size_t first = 0;
		for (size_t segment = 1; segment < passage.ids.size(); ++segment) {
			const size_t before = indices.at(passage.ids[segment - 1]);
			const size_t after = indices.at(passage.ids[segment]);
			size_t last = passage.path.size() - 1;
			if (segment + 1 < passage.ids.size()) {
				auto found = std::find(passage.path.begin() + first + 1, passage.path.end(), positions[after]);
				if (found == passage.path.end()) {
					return false;
				}
				last = found - passage.path.begin();
			}
			double distance = 0.0;
			for (size_t at = first + 1; at <= last; ++at) {
				distance += passage.path[at - 1].distance_to(passage.path[at]);
			}
			links[before].push_back({ after, index, first, last, distance });
			links[after].push_back({ before, index, last, first, distance });
			first = last;
		}
	}

	using Search = std::pair<double, size_t>;
	std::priority_queue<Search, std::vector<Search>, std::greater<Search>> pending;
	std::vector<double> distances(positions.size(), std::numeric_limits<double>::infinity());
	std::vector<size_t> previous(positions.size(), positions.size());
	std::vector<Link> segments(positions.size());
	distances[start->second] = 0.0;
	pending.emplace(0.0, start->second);
	while (!pending.empty()) {
		const auto [distance, point] = pending.top();
		pending.pop();
		if (distance > distances[point]) {
			continue;
		}
		if (point == finish->second) {
			break;
		}
		for (const Link &link : links[point]) {
			const double candidate = distance + link.distance;
			if (candidate < distances[link.target]) {
				distances[link.target] = candidate;
				previous[link.target] = point;
				segments[link.target] = link;
				pending.emplace(candidate, link.target);
			}
		}
	}
	if (previous[finish->second] == positions.size()) {
		return false;
	}

	std::vector<Link> ordered;
	for (size_t point = finish->second; point != start->second; point = previous[point]) {
		ordered.push_back(segments[point]);
	}
	for (auto edge = ordered.rbegin(); edge != ordered.rend(); ++edge) {
		const auto &path = compiled.passages[edge->passage].path;
		const int step = edge->first < edge->last ? 1 : -1;
		for (int64_t index = edge->first;; index += step) {
			if (route.empty() || !route.back().is_equal_approx(path[index])) {
				route.push_back(path[index]);
			}
			if (index == static_cast<int64_t>(edge->last)) {
				break;
			}
		}
	}
	return route.size() >= 2;
}

struct PlayerSpec {
	Ref<CapsuleShape3D> capsule;
	Transform3D shape_transform;
	Basis body_basis;
	Vector3 up{ 0, 1, 0 };
	float floor_cosine = 1.0f;
	float floor_snap = 0.0f;
	float margin = 0.001f;
	uint32_t mask = 1;
};

PlayerSpec read_player(Cave &cave, const Transform3D &cave_world) {
	PlayerSpec spec;
	auto *player = Object::cast_to<CharacterBody3D>(cave.get_node_or_null("Player"));
	Node *probe = nullptr;
	auto *loader = ResourceLoader::get_singleton();
	const String stock_path = "res://scenes/player/player.tscn";
	if (player == nullptr && loader->exists(stock_path, "PackedScene")) {
		const Ref<PackedScene> stock = loader->load(stock_path, "PackedScene");
		if (stock.is_valid()) {
			probe = stock->instantiate();
			player = Object::cast_to<CharacterBody3D>(probe);
		}
	}
	if (player != nullptr) {
		spec.body_basis = player->is_inside_tree() ? player->get_global_basis() : cave_world.basis * player->get_basis();
		spec.up = player->get_up_direction().normalized();
		spec.floor_cosine = std::cos(player->get_floor_max_angle());
		spec.floor_snap = player->get_floor_snap_length();
		spec.margin = player->get_safe_margin();
		spec.mask = player->get_collision_mask();
		for (int index = 0; index < player->get_child_count(true); ++index) {
			auto *shape = Object::cast_to<CollisionShape3D>(player->get_child(index, true));
			if (shape != nullptr && !shape->is_disabled() && Ref<CapsuleShape3D>(shape->get_shape()).is_valid()) {
				spec.capsule = shape->get_shape();
				spec.shape_transform = shape->get_transform();
				break;
			}
		}
	}
	if (probe != nullptr) {
		memdelete(probe);
	}
	return spec;
}

struct Motion {
	Vector3 travel;
	Vector3 normal;
	Vector3 point;
	bool hit = false;
};

class WalkSpace {
	PhysicsServer3D &physics = *PhysicsServer3D::get_singleton();
	RID space;
	RID body;
	std::vector<RID> statics;
	std::vector<Ref<Shape3D>> retained_shapes;
	Ref<PhysicsTestMotionParameters3D> parameters;
	Ref<PhysicsTestMotionResult3D> result;
	const PlayerSpec &spec;

	RID add_body(const Transform3D &at, uint32_t layer) {
		const RID id = physics.body_create();
		physics.body_set_mode(id, PhysicsServer3D::BODY_MODE_STATIC);
		physics.body_set_collision_layer(id, layer);
		physics.body_set_state(id, PhysicsServer3D::BODY_STATE_TRANSFORM, at);
		statics.push_back(id);
		return id;
	}

	void add_shape(const RID &id, const Ref<Shape3D> &shape, const Transform3D &at) {
		if (shape.is_valid()) {
			physics.body_add_shape(id, shape->get_rid(), at);
			retained_shapes.push_back(shape);
		}
	}

public:
	explicit WalkSpace(const PlayerSpec &player) : spec(player) {
		space = physics.space_create();
		physics.space_set_active(space, true);
		body = physics.body_create();
		physics.body_set_mode(body, PhysicsServer3D::BODY_MODE_KINEMATIC);
		physics.body_set_collision_layer(body, 0);
		physics.body_set_collision_mask(body, spec.mask);
		physics.body_add_shape(body, spec.capsule->get_rid(), spec.shape_transform);
		physics.body_set_space(body, space);
		parameters.instantiate();
		parameters->set_margin(spec.margin);
		parameters->set_max_collisions(4);
		result.instantiate();
	}

	~WalkSpace() {
		physics.free_rid(body);
		for (const RID &id : statics) {
			physics.free_rid(id);
		}
		physics.free_rid(space);
	}

	void add_mesh(const Ref<ArrayMesh> &mesh, const Transform3D &at) {
		if (mesh.is_null() || (spec.mask & 1u) == 0) {
			return;
		}
		const Ref<ConcavePolygonShape3D> shape = mesh->create_trimesh_shape();
		if (shape.is_valid()) {
			const RID id = add_body(at, 1);
			add_shape(id, shape, Transform3D());
			physics.body_set_space(id, space);
		}
	}

	void collect(Node &node, const Transform3D &parent, const Node *skip, bool include_boulders) {
		if (&node == skip || Object::cast_to<CharacterBody3D>(&node) != nullptr) {
			return;
		}
		Transform3D at = parent;
		if (const auto *spatial = Object::cast_to<Node3D>(&node)) {
			at = spatial->is_inside_tree() ? spatial->get_global_transform() : parent * spatial->get_transform();
		}
		if (auto *sculpt = Object::cast_to<CaveSculpt>(&node)) {
			if (include_boulders && sculpt->get_shape() == CaveSculpt::BOULDER && !sculpt->get_blend_with_cave()) {
				add_mesh(sculpt->get_boulder_mesh(), at);
				return;
			}
		}
		if (auto *collider = Object::cast_to<PhysicsBody3D>(&node)) {
			const uint32_t layer = collider->get_collision_layer();
			if ((layer & spec.mask) != 0) {
				const RID id = add_body(at, layer);
				const PackedInt32Array owners = collider->get_shape_owners();
				for (int64_t index = 0; index < owners.size(); ++index) {
					const uint32_t owner = owners[index];
					if (!collider->is_shape_owner_disabled(owner)) {
						for (int shape = 0; shape < collider->shape_owner_get_shape_count(owner); ++shape) {
							add_shape(id, collider->shape_owner_get_shape(owner, shape), collider->shape_owner_get_transform(owner));
						}
					}
				}
				physics.body_set_space(id, space);
			}
		}
		for (int index = 0; index < node.get_child_count(true); ++index) {
			collect(*node.get_child(index, true), at, skip, include_boulders);
		}
	}

	Motion test(const Vector3 &feet, const Vector3 &movement) {
		parameters->set_from(Transform3D(spec.body_basis, feet));
		parameters->set_motion(movement);
		if (!physics.body_test_motion(body, parameters, result)) {
			return { movement, Vector3(), Vector3(), false };
		}
		int contact = 0;
		for (int index = 1; index < result->get_collision_count(); ++index) {
			if (movement.dot(result->get_collision_normal(index)) < movement.dot(result->get_collision_normal(contact))) {
				contact = index;
			}
		}
		return { result->get_travel(), result->get_collision_normal(contact), result->get_collision_point(contact), true };
	}
};

void add_procedural_ramps(const BuildInput &input, Cave &cave, const Transform3D &world, WalkSpace &space) {
	const Node3D *generated = cave.get_generated();
	for (const Passage &passage : input.passages) {
		if (passage.mode != STAIRS || passage.path.size() < 2) {
			continue;
		}
		const String staircase_name = String::utf8(passage.id.c_str()).validate_node_name();
		if (generated != nullptr && generated->has_node(NodePath(staircase_name + String("Geometry/WalkRamp")))) {
			continue;
		}
		Node3D *staircase = make_stairs(passage.path.front(), passage.path.back(), passage.stair_width, Ref<Material>(), true);
		space.collect(*staircase, world, nullptr, false);
		memdelete(staircase);
	}
}

String blockage(const Motion &motion, const Vector3 &feet, const PlayerSpec &spec, bool low_ledge = false) {
	const float normal_y = motion.normal.dot(spec.up);
	const float contact_height = (motion.point - feet).dot(spec.up);
	if (normal_y < -0.28f || contact_height > spec.capsule->get_height() * 0.72f) {
		return "The upper capsule hits the ceiling or an overhang.";
	}
	if (normal_y > 0.18f && normal_y < spec.floor_cosine) {
		const double angle = Math::rad_to_deg(std::acos(std::clamp(normal_y, -1.0f, 1.0f)));
		const double limit = Math::rad_to_deg(std::acos(std::clamp(spec.floor_cosine, -1.0f, 1.0f)));
		return String("The floor slope reaches ") + String::num(angle, 1) + String::utf8("° (player limit ")
				+ String::num(limit, 0) + String::utf8("°).");
	}
	if (low_ledge) {
		return "A ledge or step blocks the base of the capsule.";
	}
	return "Rock or a scene collider blocks the capsule along this route.";
}

bool follow_step(WalkSpace &space, const PlayerSpec &spec, const Vector3 &target, Vector3 &feet,
		Vector3 &floor_normal, String &error) {
	const Vector3 horizontal = (target - feet).slide(spec.up);
	Vector3 movement = horizontal;
	const float floor_up = floor_normal.dot(spec.up);
	if (floor_up >= spec.floor_cosine && floor_up > 0.01f) {
		movement -= spec.up * (floor_normal.dot(horizontal) / floor_up);
	}
	Motion obstruction;
	for (int attempt = 0; attempt < 4 && movement.length_squared() > 0.000001f; ++attempt) {
		const Motion motion = space.test(feet, movement);
		feet += motion.travel;
		if (!motion.hit) {
			break;
		}
		if (!obstruction.hit || obstruction.normal.dot(spec.up) >= spec.floor_cosine) {
			obstruction = motion;
		}
		movement = (movement - motion.travel).slide(motion.normal);
	}
	const Vector3 pending = (target - feet).slide(spec.up);
	if (pending.length() > 0.035f) {
		const bool low_contact = obstruction.hit
				&& std::abs(obstruction.normal.dot(spec.up)) < 0.18f
				&& (obstruction.point - feet).dot(spec.up) < spec.capsule->get_radius() + 0.04f;
		// A full-height wall also contacts the capsule base. Confirm space above a possible step.
		const bool low_ledge = low_contact && !space.test(feet + spec.up * 0.55f, pending.normalized() * 0.15f).hit;
		error = blockage(obstruction, feet, spec, low_ledge);
		return false;
	}

	const Vector3 raised = feet + spec.up * 0.01f;
	const Motion support = space.test(raised, -spec.up * std::max(spec.floor_snap + 0.015f, 0.11f));
	if (!support.hit || support.normal.dot(spec.up) < spec.floor_cosine - 0.002f) {
		error = support.hit ? blockage(support, feet, spec) : String("The capsule loses floor support here.");
		return false;
	}
	feet = raised + support.travel;
	floor_normal = support.normal;
	// Reject a different floor in a vertically stacked passage even if it supports the capsule.
	if (std::abs((feet - target).dot(spec.up)) > 0.5f) {
		error = "The supporting floor diverges from the selected route's elevation.";
		return false;
	}
	return true;
}

} // namespace

WalkResult check_walk_route(godot::Cave &cave, const godot::String &from, const godot::String &to) {
	WalkResult result;
	const Ref<CaveGraph> graph = cave.get_graph();
	if (graph.is_null() || from.is_empty() || to.is_empty() || from == to) {
		result.message = "Select two different cave waypoints.";
		return result;
	}
	if (!cave.is_preview_current() || cave.get_full_mesh().is_null()) {
		result.message = "Rebuild the current cave before checking this route.";
		return result;
	}
	BuildInput input;
	std::vector<Ref<PackedScene>> scenes;
	std::vector<Transform3D> placements;
	if (!graph->compile(input, scenes, placements, result.message)) {
		return result;
	}
	std::vector<Vector3> route;
	if (!build_route(*graph.ptr(), input, from, to, route)) {
		result.message = "These waypoints are not connected by an authored route.";
		return result;
	}
	const Transform3D world = cave.is_inside_tree() ? cave.get_global_transform() : cave.get_transform();
	const Transform3D local = world.affine_inverse();
	const PlayerSpec spec = read_player(cave, world);
	if (spec.capsule.is_null()) {
		result.message = "The Player scene needs a capsule collision shape to check this route.";
		return result;
	}
	WalkSpace space(spec);
	space.add_mesh(cave.get_full_mesh(), world);
	const Node3D *generated = cave.get_generated();
	Node *bedrock = generated != nullptr ? generated->get_node_or_null("CaveBedrock") : nullptr;
	space.collect(cave, Transform3D(), bedrock, true);
	add_procedural_ramps(input, cave, world, space);

	Vector3 feet = world.xform(route.front()) + spec.up * 0.25f;
	const Motion initial = space.test(feet, -spec.up * 0.75f);
	size_t index = 1;
	if (!initial.hit || initial.normal.dot(spec.up) < spec.floor_cosine - 0.002f) {
		result.message = initial.hit ? String("A surface blocks the capsule at the starting waypoint.")
									 : String("The starting waypoint has no floor the capsule can stand on.");
		result.stop = route.front();
	} else {
		feet += initial.travel;
		Vector3 floor_normal = initial.normal;
		result.passed_points.append(local.xform(feet));
		for (; index < route.size() && result.message.is_empty(); ++index) {
			const Vector3 start = world.xform(route[index - 1]);
			const Vector3 end = world.xform(route[index]);
			const int steps = std::max(1, int(std::ceil(start.distance_to(end) / 0.075f)));
			for (int step = 1; step <= steps; ++step) {
				const Vector3 target = start.lerp(end, real_t(step) / steps);
				const Vector3 before = feet;
				const bool pass = follow_step(space, spec, target, feet, floor_normal, result.message);
				result.distance += before.distance_to(feet);
				if (!pass) {
					result.stop = local.xform(feet);
					break;
				}
				result.passed_points.append(local.xform(feet));
			}
			if (!result.message.is_empty()) {
				break;
			}
		}
	}
	result.passed = result.message.is_empty();
	if (result.passed) {
		result.message = "The player capsule cleared " + String::num(result.distance, 1) + " m of route.";
	} else {
		result.message = "Stopped at " + String::num(result.distance, 1) + " m. " + result.message;
		result.has_stop = true;
		result.remaining_points.append(result.stop);
		for (; index < route.size(); ++index) {
			result.remaining_points.append(route[index]);
		}
	}
	return result;
}

} // namespace cave

#include "cave_workshop.h"

#include "cave_density.h"
#include "cave_pick.h"
#include "cave_surface.h"
#include "cave_workshop_brush.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/character_body3d.hpp>
#include <godot_cpp/classes/collision_shape3d.hpp>
#include <godot_cpp/classes/concave_polygon_shape3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/spot_light3d.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/static_body3d.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <future>
#include <limits>
#include <numeric>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace godot {
namespace {

using Clock = std::chrono::steady_clock;
constexpr double PREVIEW_DELAY = 0.020;
constexpr float STATION_SPACING = 0.36f;
constexpr float MINIMUM_RUN = 0.08f;
constexpr size_t MAX_ROUTE_SAMPLES = 12000;
const Vector3 UP(0, 1, 0);

struct Point {
	CaveWorkshopPoint *node;
	Vector3 floor;
	Vector2 dimensions;
};

float horizontal_distance_squared(const Vector3 &a, const Vector3 &b) {
	const float x = a.x - b.x;
	const float z = a.z - b.z;
	return x * x + z * z;
}

uint64_t pair_key(uint32_t first, uint32_t second) {
	return (uint64_t(first) << 32) | second;
}

void clean_roof_cutaway(cave::Surface &surface, const cave::BuildInput &input, const Vector3 &grid_origin) {
	auto &indices = surface.cutaway;
	const uint32_t face_count = uint32_t(indices.size() / 3);
	if (face_count == 0) {
		return;
	}

	// Use shared edges so a scrap touching a floor triangle at one vertex stays separate.
	std::vector<uint32_t> parents(face_count);
	std::iota(parents.begin(), parents.end(), 0u);
	const auto component = [&parents](uint32_t face) {
		while (parents[face] != face) {
			parents[face] = parents[parents[face]];
			face = parents[face];
		}
		return face;
	};
	{
		struct RoofEdge {
			uint32_t upper_vertex;
			uint32_t first_face;
			uint32_t next;
		};
		constexpr uint32_t no_edge = std::numeric_limits<uint32_t>::max();
		// Only edges starting at the same vertex need a lookup. Indexed cave meshes
		// have few edges per vertex, so contiguous adjacency avoids a heap node per edge.
		std::vector<uint32_t> first_edge(surface.vertices.size(), no_edge);
		std::vector<RoofEdge> edges;
		edges.reserve(size_t(face_count) * 2);
		for (uint32_t face = 0; face < face_count; ++face) {
			if ((face & 1023) == 0 && input.cancelled()) {
				return;
			}
			for (uint32_t side = 0; side < 3; ++side) {
				const uint32_t a = indices[face * 3 + side];
				const uint32_t b = indices[face * 3 + (side + 1) % 3];
				const uint32_t upper = std::max(a, b);
				uint32_t &head = first_edge[std::min(a, b)];
				uint32_t edge = head;
				while (edge != no_edge && edges[edge].upper_vertex != upper) {
					edge = edges[edge].next;
				}
				if (edge == no_edge) {
					edge = static_cast<uint32_t>(edges.size());
					edges.push_back({ upper, face, head });
					head = edge;
				} else {
					parents[component(face)] = component(edges[edge].first_face);
				}
			}
		}
	}
	std::vector<float> area(face_count);
	for (uint32_t face = 0; face < face_count; ++face) {
		const Vector3 &a = surface.vertices[indices[face * 3]];
		const Vector3 &b = surface.vertices[indices[face * 3 + 1]];
		const Vector3 &c = surface.vertices[indices[face * 3 + 2]];
		parents[face] = component(face);
		area[parents[face]] += float(std::abs((b - a).cross(c - a).y)) * 0.5f;
	}

	// Keep broad ledges and detached rock tops. Small components must lie under a drawn
	// route near its floor, so separate passages at different elevations are supported.
	constexpr float substantial_area = 0.50f;
	constexpr float floor_radius = 0.45f;
	const auto grid_cell = [&grid_origin](const Vector3 &point) {
		return Vector2i(int(std::floor(point.x - grid_origin.x)), int(std::floor(point.z - grid_origin.z)));
	};
	std::unordered_map<uint64_t, std::vector<Vector3>> floors;
	for (const cave::Passage &passage : input.passages) {
		for (const Vector3 &point : passage.path) {
			const Vector2i cell = grid_cell(point);
			floors[pair_key(uint32_t(cell.x), uint32_t(cell.y))].push_back(point);
		}
	}
	const auto near_floor = [&](const Vector3 &point) {
		const Vector2i cell = grid_cell(point);
		for (int x = cell.x - 1; x <= cell.x + 1; ++x) {
			for (int z = cell.y - 1; z <= cell.y + 1; ++z) {
				const auto found = floors.find(pair_key(uint32_t(x), uint32_t(z)));
				if (found == floors.end()) {
					continue;
				}
				for (const Vector3 &floor : found->second) {
					if (std::abs(point.y - floor.y) < 0.45f &&
							horizontal_distance_squared(point, floor) < floor_radius * floor_radius) {
						return true;
					}
				}
			}
		}
		return false;
	};
	std::vector<uint8_t> keep(face_count);
	for (uint32_t face = 0; face < face_count; ++face) {
		if ((face & 1023) == 0 && input.cancelled()) {
			return;
		}
		const uint32_t root = parents[face];
		if (keep[root] || area[root] >= substantial_area) {
			keep[root] = true;
			continue;
		}
		const Vector3 center = (surface.vertices[indices[face * 3]] + surface.vertices[indices[face * 3 + 1]] +
				surface.vertices[indices[face * 3 + 2]]) / 3.0f;
		keep[root] = near_floor(center);
	}
	size_t retained = 0;
	for (uint32_t face = 0; face < face_count; ++face) {
		if (keep[parents[face]]) {
			for (uint32_t side = 0; side < 3; ++side) {
				indices[retained++] = indices[face * 3 + side];
			}
		}
	}
	// Extremely small edits can leave no qualifying faces. Preserve the previous
	// subset in that case so Cutaway can still show those scenes.
	if (retained != 0) {
		indices.resize(retained);
	}
}

bool sample_route(const std::vector<Point> &points, const std::vector<size_t> &route, cave::Passage &passage) {
	passage.path.push_back(points[route.front()].floor);
	passage.profiles.push_back(points[route.front()].dimensions);
	for (size_t i = 1; i < route.size(); ++i) {
		const Point &start = points[route[i - 1]];
		const Point &end = points[route[i]];
		const Vector3 back = points[route[i > 1 ? i - 2 : 0]].floor;
		const Vector3 ahead = points[route[std::min(i + 1, route.size() - 1)]].floor;
		const float run = std::sqrt(horizontal_distance_squared(start.floor, end.floor));
		const float length = start.floor.distance_to(end.floor);
		const double samples_needed = std::ceil(double(length) / STATION_SPACING);
		if (!std::isfinite(samples_needed) || samples_needed + passage.path.size() > MAX_ROUTE_SAMPLES) {
			return false;
		}
		// Bound handles on both sides of a station so tight turns stay near the drawn route.
		const Vector3 out = ((end.floor - back) / 6.0f).limit_length(run * 0.32f);
		const Vector3 in = ((ahead - start.floor) / 6.0f).limit_length(run * 0.32f);
		const int samples = std::max(2, int(samples_needed));
		for (int step = 1; step <= samples; ++step) {
			const float t = float(step) / float(samples);
			Vector3 center = start.floor.bezier_interpolate(start.floor + out, end.floor - in, end.floor, t);
			center.y = start.floor.y + (end.floor.y - start.floor.y) * t;
			passage.path.push_back(center);
			passage.profiles.push_back(start.dimensions.lerp(end.dimensions, t));
		}
	}
	return true;
}

template <typename Packed, typename Value>
Packed pack(const std::vector<Value> &source) {
	Packed packed;
	packed.resize(source.size());
	std::copy(source.begin(), source.end(), packed.ptrw());
	return packed;
}

Ref<ArrayMesh> make_mesh(const cave::Surface &surface, const std::vector<int32_t> &indices) {
	if (indices.empty()) {
		return {};
	}
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = pack<PackedVector3Array>(surface.vertices);
	arrays[Mesh::ARRAY_NORMAL] = pack<PackedVector3Array>(surface.normals);
	arrays[Mesh::ARRAY_COLOR] = pack<PackedColorArray>(surface.colors);
	arrays[Mesh::ARRAY_INDEX] = pack<PackedInt32Array>(indices);
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	return mesh;
}

Ref<Material> default_stone() {
	auto *loader = ResourceLoader::get_singleton();
	const String shader_path = "res://world/caves/cave_stone.gdshader";
	if (loader->exists(shader_path, "Shader")) {
		Ref<Shader> shader = loader->load(shader_path, "Shader");
		if (shader.is_valid()) {
			Ref<ShaderMaterial> material;
			material.instantiate();
			material->set_shader(shader);
			const char *textures[][2] = {
				{ "bedrock_color", "bedrock_A.jpg" }, { "bedrock_normal", "bedrock_N.png" },
				{ "bedrock_arm", "bedrock_ORM.jpg" }, { "ground_color", "ground_A.jpg" },
				{ "ground_normal", "ground_N.png" }, { "ground_arm", "ground_ORM.jpg" },
			};
			bool complete = true;
			for (const auto &entry : textures) {
				const String path = String("res://textures/surfaces/caves/") + entry[1];
				if (!loader->exists(path, "Texture2D")) {
					complete = false;
					break;
				}
				const Ref<Texture2D> texture = loader->load(path, "Texture2D");
				if (texture.is_null()) {
					complete = false;
					break;
				}
				material->set_shader_parameter(entry[0], texture);
			}
			if (complete) {
				return material;
			}
		}
	}
	Ref<StandardMaterial3D> fallback;
	fallback.instantiate();
	fallback->set_albedo(Color(0.43, 0.35, 0.28));
	fallback->set_roughness(0.9);
	return fallback;
}

StringName watched_signal(Node *node) {
	if (Object::cast_to<CaveWorkshopPoint>(node)) {
		return "point_changed";
	}
	if (Object::cast_to<CaveWorkshopBrush>(node)) {
		return "brush_changed";
	}
	return {};
}

} // namespace

void CaveWorkshopPoint::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_width", "metres"), &CaveWorkshopPoint::set_width);
	ClassDB::bind_method(D_METHOD("get_width"), &CaveWorkshopPoint::get_width);
	ClassDB::bind_method(D_METHOD("set_height", "metres"), &CaveWorkshopPoint::set_height);
	ClassDB::bind_method(D_METHOD("get_height"), &CaveWorkshopPoint::get_height);
	ClassDB::bind_method(D_METHOD("set_previous", "point"), &CaveWorkshopPoint::set_previous);
	ClassDB::bind_method(D_METHOD("get_previous"), &CaveWorkshopPoint::get_previous);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "width", PROPERTY_HINT_RANGE, "0.6,32,0.05,suffix:m"),
			"set_width", "get_width");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "height", PROPERTY_HINT_RANGE, "0.65,24,0.05,suffix:m"),
			"set_height", "get_height");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "previous", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "CaveWorkshopPoint"),
			"set_previous", "get_previous");
	ADD_SIGNAL(MethodInfo("point_changed"));
}

void CaveWorkshopPoint::_notification(int what) {
	if (what == NOTIFICATION_ENTER_TREE) {
		set_notify_transform(true);
	} else if (what == NOTIFICATION_TRANSFORM_CHANGED) {
		changed(false);
	}
}

void CaveWorkshopPoint::changed(bool dimensions) {
	if (is_inside_tree()) {
		if (dimensions) {
			update_gizmos();
		}
		emit_signal("point_changed");
	}
}

void CaveWorkshopPoint::set_width(double value) {
	if (std::isfinite(value)) {
		const double next = std::clamp(value, 0.6, 32.0);
		if (!Math::is_equal_approx(width, next)) {
			width = next;
			changed(true);
		}
	}
}

void CaveWorkshopPoint::set_height(double value) {
	if (std::isfinite(value)) {
		const double next = std::clamp(value, 0.65, 24.0);
		if (!Math::is_equal_approx(height, next)) {
			height = next;
			changed(true);
		}
	}
}

void CaveWorkshopPoint::set_previous(const NodePath &value) {
	if (value != previous) {
		previous = value;
		changed(true);
	}
}

struct CaveWorkshop::Build {
	cave::Surface surface;
	std::unique_ptr<cave::CaveRayMesh> picker;
	std::vector<Vector3> spawn_route;
	String error;
	double milliseconds = 0.0;
};

struct CaveWorkshop::Preview {
	bool pending = false;
	double delay = 0.0;
	uint64_t requested = 0;
	uint64_t running = 0;
	uint64_t installed = 0;
	std::shared_ptr<std::atomic_bool> cancel;
	std::future<std::unique_ptr<Build>> worker;
	std::unique_ptr<cave::CaveRayMesh> picker;
	Ref<ArrayMesh> full;
	Ref<ArrayMesh> open;
	Ref<Material> default_material;
	Transform3D spawn;
	String error;
	Node3D *generated = nullptr;
	MeshInstance3D *skin = nullptr;
	CollisionShape3D *collision = nullptr;
};

CaveWorkshop::CaveWorkshop() : preview(std::make_unique<Preview>()) {}
CaveWorkshop::~CaveWorkshop() = default;

void CaveWorkshop::_bind_methods() {
	ClassDB::bind_method(D_METHOD("request_preview", "immediate"), &CaveWorkshop::request_preview, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("is_preview_current"), &CaveWorkshop::is_preview_current);
	ClassDB::bind_method(D_METHOD("get_preview_error"), &CaveWorkshop::get_preview_error);
	ClassDB::bind_method(D_METHOD("get_preview_mesh"), &CaveWorkshop::get_preview_mesh);
	ClassDB::bind_method(D_METHOD("get_full_mesh"), &CaveWorkshop::get_full_mesh);
	ClassDB::bind_method(D_METHOD("get_generated"), &CaveWorkshop::get_generated);
	ClassDB::bind_method(D_METHOD("pick_surface", "origin", "direction"), &CaveWorkshop::pick_surface);
	ClassDB::bind_method(D_METHOD("get_spawn_transform"), &CaveWorkshop::get_spawn_transform);
	ClassDB::bind_method(D_METHOD("set_seed", "seed"), &CaveWorkshop::set_seed);
	ClassDB::bind_method(D_METHOD("get_seed"), &CaveWorkshop::get_seed);
	ClassDB::bind_method(D_METHOD("set_cutaway", "enabled"), &CaveWorkshop::set_cutaway);
	ClassDB::bind_method(D_METHOD("get_cutaway"), &CaveWorkshop::get_cutaway);
	ClassDB::bind_method(D_METHOD("set_rock_material", "material"), &CaveWorkshop::set_rock_material);
	ClassDB::bind_method(D_METHOD("get_rock_material"), &CaveWorkshop::get_rock_material);
	ADD_PROPERTY(PropertyInfo(Variant::INT, "seed"), "set_seed", "get_seed");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "rock_material", PROPERTY_HINT_RESOURCE_TYPE, "Material"),
			"set_rock_material", "get_rock_material");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "cutaway", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_EDITOR),
			"set_cutaway", "get_cutaway");
	ADD_SIGNAL(MethodInfo("preview_finished", PropertyInfo(Variant::BOOL, "success"), PropertyInfo(Variant::STRING, "message")));
	ADD_SIGNAL(MethodInfo("preview_view_changed"));
}

void CaveWorkshop::_ready() {
	active = true;
	// Older Workshop scenes saved a cutaway flag. Always open the editor on the full cave.
	cutaway = false;
	set_process(false);
	watch_children();
	if (Engine::get_singleton()->is_editor_hint()) {
		request_preview(true);
	} else {
		start(false);
		set_process(false);
	}
}

void CaveWorkshop::_exit_tree() {
	active = false;
	if (preview->cancel) {
		preview->cancel->store(true, std::memory_order_relaxed);
	}
	if (preview->worker.valid()) {
		preview->worker.wait();
		preview->worker = {};
	}
	preview->pending = false;
	preview->cancel.reset();
	for (uint64_t id : authored_order) {
		if (auto *node = Object::cast_to<Node>(ObjectDB::get_instance(id))) {
			const StringName signal = watched_signal(node);
			const Callable changed = callable_mp(this, &CaveWorkshop::on_edit_changed);
			if (node->is_connected(signal, changed)) {
				node->disconnect(signal, changed);
			}
		}
	}
	authored_order.clear();
	request_ready();
}

void CaveWorkshop::_notification(int what) {
	if (what == NOTIFICATION_CHILD_ORDER_CHANGED && active) {
		watch_children();
	}
}

void CaveWorkshop::watch_children() {
	std::vector<uint64_t> next;
	for (int i = 0; i < get_child_count(); ++i) {
		Node *node = get_child(i);
		const StringName signal = watched_signal(node);
		if (signal.is_empty()) {
			continue;
		}
		next.push_back(node->get_instance_id());
		const Callable changed = callable_mp(this, &CaveWorkshop::on_edit_changed);
		if (!node->is_connected(signal, changed)) {
			node->connect(signal, changed);
		}
	}
	if (authored_order == next) {
		return;
	}
	const std::unordered_set<uint64_t> still_present(next.begin(), next.end());
	for (uint64_t id : authored_order) {
		if (still_present.count(id) != 0) {
			continue;
		}
		if (auto *node = Object::cast_to<Node>(ObjectDB::get_instance(id))) {
			const StringName signal = watched_signal(node);
			const Callable changed = callable_mp(this, &CaveWorkshop::on_edit_changed);
			if (node->is_connected(signal, changed)) {
				node->disconnect(signal, changed);
			}
		}
	}
	authored_order = std::move(next);
	request_preview();
}

void CaveWorkshop::on_edit_changed() {
	request_preview();
}

void CaveWorkshop::request_preview(bool immediate) {
	if (!active) {
		return;
	}
	++preview->requested;
	if (!preview->pending || immediate) {
		preview->delay = immediate ? 0.0 : PREVIEW_DELAY;
	}
	preview->pending = true;
	set_process(true);
}

bool CaveWorkshop::capture(cave::BuildInput &input, String &error) const {
	input.seed = seed;
	input.workshop = true;
	std::vector<Point> points;
	std::unordered_map<Node *, size_t> indices;
	for (int i = 0; i < get_child_count(); ++i) {
		Node *child = get_child(i);
		if (auto *point = Object::cast_to<CaveWorkshopPoint>(child)) {
			if (!point->get_position().is_finite()) {
				continue;
			}
			indices[point] = points.size();
			points.push_back({ point, point->get_position(), Vector2(point->get_width(), point->get_height()) });
		} else if (auto *brush = Object::cast_to<CaveWorkshopBrush>(child)) {
			const auto transform = brush->get_transform();
			if (transform.is_finite() && std::abs(transform.basis.determinant()) > 1e-8f) {
				input.rock_edits.push_back(brush->get_rock_edit(transform));
			}
		}
	}
	std::vector<std::vector<size_t>> children(points.size());
	std::vector<bool> has_incoming(points.size(), false);
	for (size_t i = 0; i < points.size(); ++i) {
		const NodePath previous = points[i].node->get_previous();
		if (previous.is_empty()) {
			continue;
		}
		const auto from = indices.find(points[i].node->get_node_or_null(previous));
		if (from != indices.end() && horizontal_distance_squared(points[from->second].floor, points[i].floor) >=
				MINIMUM_RUN * MINIMUM_RUN) {
			children[from->second].push_back(i);
			has_incoming[i] = true;
		}
	}
	std::vector<std::pair<size_t, size_t>> heads;
	for (size_t i = 0; i < children.size(); ++i) {
		if (!has_incoming[i]) {
			for (size_t next : children[i]) {
				heads.emplace_back(i, next);
			}
		}
	}
	for (size_t i = 0; i < heads.size(); ++i) {
		std::vector<size_t> route = {heads[i].first, heads[i].second};
		// Continue through the first child and start independent side passages at each fork.
		while (!children[route.back()].empty()) {
			const size_t junction = route.back();
			for (size_t side = 1; side < children[junction].size(); ++side) {
				heads.emplace_back(junction, children[junction][side]);
			}
			route.push_back(children[junction].front());
		}
		cave::Passage passage;
		passage.id = "Workshop passage " + std::to_string(i + 1);
		if (!sample_route(points, route, passage)) {
			error = "The passage is too long for the preview. Bring its points closer.";
			return false;
		}
		input.passages.push_back(std::move(passage));
	}
	if (input.passages.empty()) {
		error = "Draw two connected points to make a passage.";
		return false;
	}
	return true;
}

std::unique_ptr<CaveWorkshop::Build> CaveWorkshop::build(cave::BuildInput input, bool make_cutaway) {
	auto result = std::make_unique<Build>();
	const auto begin = Clock::now();
	try {
		const auto field = cave::sample_density(input);
		if (!field.error.empty()) {
			result->error = String::utf8(field.error.c_str());
			return result;
		}
		if (!input.cancelled()) {
			result->surface = cave::extract_surface(field, input.cancel);
		}
		if (input.cancelled()) {
			return result;
		}
		if (result->surface.indices.empty()) {
			result->error = "No cave surface was generated.";
			return result;
		}
		if (make_cutaway) {
			clean_roof_cutaway(result->surface, input, field.origin);
		} else {
			result->surface.cutaway.clear();
		}
		result->picker = std::make_unique<cave::CaveRayMesh>();
		result->picker->build(result->surface, input.cancel);
		result->spawn_route = std::move(input.passages.front().path);
	} catch (const std::exception &failure) {
		result->error = String::utf8(failure.what());
	}
	result->milliseconds = std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
	return result;
}

void CaveWorkshop::start(bool asynchronous) {
	preview->pending = false;
	preview->running = preview->requested;
	cave::BuildInput input;
	String error;
	if (!capture(input, error)) {
		fail_preview(error, input.passages.empty() && error.begins_with("Draw"));
		return;
	}
	if (!asynchronous) {
		auto built = build(std::move(input), false);
		if (built->error.is_empty()) {
			install(*built, preview->running);
		} else {
			fail_preview(built->error, false);
		}
		return;
	}
	preview->cancel = std::make_shared<std::atomic_bool>(false);
	input.cancel = preview->cancel.get();
	const bool editor = Engine::get_singleton()->is_editor_hint();
	try {
		preview->worker = std::async(std::launch::async,
				[input = std::move(input), guard = preview->cancel, editor]() mutable {
					return build(std::move(input), editor);
				});
	} catch (const std::exception &failure) {
		preview->cancel.reset();
		fail_preview(String::utf8(failure.what()), false);
	}
}

void CaveWorkshop::_process(double delta) {
	if (preview->worker.valid() && preview->worker.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
		auto result = preview->worker.get();
		preview->cancel.reset();
		if (result->error.is_empty()) {
			install(*result, preview->running);
		} else if (!preview->pending) {
			fail_preview(result->error, false);
		}
	}
	if (preview->pending) {
		preview->delay -= delta;
		if (preview->delay <= 0.0 && !preview->worker.valid()) {
			start(true);
		}
	}
	if (!preview->pending && !preview->worker.valid()) {
		set_process(false);
	}
}

void CaveWorkshop::fail_preview(const String &error, bool empty) {
	if (empty) {
		preview->full.unref();
		preview->open.unref();
		preview->picker.reset();
		if (preview->skin) {
			preview->skin->set_mesh(Ref<Mesh>());
		}
		if (preview->collision) {
			preview->collision->set_shape(Ref<Shape3D>());
		}
	}
	preview->error = error;
	emit_signal("preview_finished", false, error);
}

void CaveWorkshop::install(Build &result, uint64_t revision) {
	const bool editor = Engine::get_singleton()->is_editor_hint();
	preview->full = make_mesh(result.surface, result.surface.indices);
	preview->open = make_mesh(result.surface, result.surface.cutaway);
	preview->picker = std::move(result.picker);
	const bool first_build = preview->skin == nullptr;
	if (first_build) {
		preview->generated = memnew(Node3D);
		preview->generated->set_name("GeneratedWorkshop");
		preview->skin = memnew(MeshInstance3D);
		preview->skin->set_name("CaveSurface");
		preview->generated->add_child(preview->skin);
		if (!editor) {
			auto *body = memnew(StaticBody3D);
			body->set_name("CaveCollision");
			preview->collision = memnew(CollisionShape3D);
			body->add_child(preview->collision);
			preview->generated->add_child(body);
		}
		add_child(preview->generated, false, Node::INTERNAL_MODE_BACK);
	}
	if (rock_material.is_null() && preview->default_material.is_null()) {
		preview->default_material = default_stone();
	}
	preview->skin->set_material_override(rock_material.is_valid() ? rock_material : preview->default_material);
	show_editor_mesh();
	if (preview->collision) {
		preview->collision->set_shape(cave::make_collision_shape(result.surface));
	}
	preview->installed = revision;
	preview->error = String();
	if (!editor && first_build) {
		set_spawn(result);
	}
	const String message = "Built in " + String::num_int64(int64_t(std::lround(result.milliseconds))) + " ms";
	emit_signal("preview_finished", true, message);
}

void CaveWorkshop::show_editor_mesh() {
	if (preview->skin) {
		preview->skin->set_mesh(get_preview_mesh());
	}
}

void CaveWorkshop::set_spawn(const Build &result) {
	const auto &route = result.spawn_route;
	if (route.size() < 2 || !preview->picker) {
		return;
	}
	Vector3 spawn = route[route.size() / 2] + UP * 0.14f;
	float travelled = 0.0f;
	for (size_t i = 1; i < route.size(); ++i) {
		travelled += route[i].distance_to(route[i - 1]);
		if (travelled < 1.35f && i + 1 < route.size()) {
			continue;
		}
		const auto floor = preview->picker->pick(route[i] + UP * 1.15f, -UP, false, true);
		if (floor.valid && floor.normal.y > 0.45f && floor.distance < 1.8f) {
			spawn = floor.position + UP * 0.14f;
			break;
		}
	}
	preview->spawn = Transform3D(Basis(), spawn);
	if (auto *player = Object::cast_to<CharacterBody3D>(get_node_or_null("Player"))) {
		player->set_position(spawn);
		player->set_velocity(Vector3());
		player->reset_physics_interpolation();
		if (auto *camera = Object::cast_to<Camera3D>(player->get_node_or_null("Camera3D"));
				camera && !camera->has_node("WorkshopHeadlamp")) {
			auto *lamp = memnew(SpotLight3D);
			lamp->set_name("WorkshopHeadlamp");
			lamp->set_color(Color(1.0, 0.92, 0.81));
			lamp->set_param(Light3D::PARAM_ENERGY, 2.4f);
			lamp->set_param(Light3D::PARAM_RANGE, 16.0f);
			lamp->set_param(Light3D::PARAM_SPOT_ANGLE, 52.0f);
			camera->add_child(lamp);
			lamp->set_position(Vector3(0.18f, -0.13f, -0.04f));
		}
	}
}

bool CaveWorkshop::is_preview_current() const {
	return preview->full.is_valid() && preview->installed == preview->requested;
}

String CaveWorkshop::get_preview_error() const { return preview->error; }
Ref<ArrayMesh> CaveWorkshop::get_full_mesh() const { return preview->full; }
Node3D *CaveWorkshop::get_generated() const { return preview->generated; }
Transform3D CaveWorkshop::get_spawn_transform() const { return preview->spawn; }

Ref<ArrayMesh> CaveWorkshop::get_preview_mesh() const {
	return cutaway && preview->open.is_valid() ? preview->open : preview->full;
}

Dictionary CaveWorkshop::pick_surface(const Vector3 &origin, const Vector3 &direction) const {
	Dictionary result;
	if (preview->picker && origin.is_finite() && direction.is_finite() && !direction.is_zero_approx()) {
		const auto hit = preview->picker->pick(origin, direction.normalized(), cutaway && preview->open.is_valid(), true);
		if (hit.valid) {
			result["position"] = hit.position;
			result["normal"] = hit.normal;
			result["distance"] = hit.distance;
		}
	}
	return result;
}

void CaveWorkshop::set_seed(int64_t value) {
	if (value != seed) {
		seed = value;
		request_preview();
	}
}

void CaveWorkshop::set_cutaway(bool value) {
	if (cutaway != value) {
		cutaway = value;
		show_editor_mesh();
		emit_signal("preview_view_changed");
	}
}

void CaveWorkshop::set_rock_material(const Ref<Material> &value) {
	rock_material = value;
	if (preview->skin) {
		if (rock_material.is_null() && preview->default_material.is_null()) {
			preview->default_material = default_stone();
		}
		preview->skin->set_material_override(rock_material.is_valid() ? rock_material : preview->default_material);
	}
}

Ref<Material> CaveWorkshop::get_rock_material() const { return rock_material; }

} // namespace godot

#include "cave_node.h"

#include "cave_density.h"
#include "cave_edit_surface.h"
#include "cave_fit.h"
#include "cave_pick.h"
#include "cave_sculpt.h"
#include "cave_section.h"
#include "cave_shelf.h"
#include "cave_stairs.h"
#include "cave_surface.h"
#include "cave_walk.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/character_body3d.hpp>
#include <godot_cpp/classes/collision_shape3d.hpp>
#include <godot_cpp/classes/concave_polygon_shape3d.hpp>
#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/resource_saver.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/spot_light3d.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/static_body3d.hpp>
#include <godot_cpp/classes/world_environment.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <exception>
#include <iterator>
#include <utility>

using namespace godot;

namespace {
using Clock = std::chrono::steady_clock;
using Indices = std::vector<std::vector<int32_t>>;
const Vector3 HEADLAMP_OFFSET(0.23, -0.14, -0.06);
constexpr double PREVIEW_SETTLE = 0.025;

double elapsed_ms(Clock::time_point start) {
	return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

template <typename Packed, typename T>
Packed packed_copy(const std::vector<T> &source) {
	Packed values;
	if (!source.empty()) {
		values.resize(source.size());
		std::copy(source.begin(), source.end(), values.ptrw());
	}
	return values;
}

Ref<ArrayMesh> make_mesh(const cave::Surface &surface, const std::vector<int32_t> &indices,
		const Indices &groups, const Ref<Material> &stone, const std::vector<Ref<Material>> &materials) {
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	const auto add_surface = [&](const cave::Surface &data, const std::vector<int32_t> &triangles,
									 const Ref<Material> &material, const std::vector<Vector2> &uv = {}) {
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = packed_copy<PackedVector3Array>(data.vertices);
		arrays[Mesh::ARRAY_NORMAL] = packed_copy<PackedVector3Array>(data.normals);
		arrays[Mesh::ARRAY_COLOR] = packed_copy<PackedColorArray>(data.colors);
		arrays[Mesh::ARRAY_INDEX] = packed_copy<PackedInt32Array>(triangles);
		if (!uv.empty()) {
			arrays[Mesh::ARRAY_TEX_UV] = packed_copy<PackedVector2Array>(uv);
		}
		mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
		mesh->surface_set_material(mesh->get_surface_count() - 1, material);
	};
	if (groups.empty()) {
		add_surface(surface, indices, stone);
		return mesh;
	}
	if (!groups.front().empty()) {
		add_surface(surface, groups.front(), stone);
	}
	std::vector<int32_t> remapped(surface.vertices.size(), -1);
	for (size_t i = 1; i < groups.size(); ++i) {
		const std::vector<int32_t> &group = groups[i];
		if (group.empty()) {
			continue;
		}
		cave::Surface patch;
		std::vector<Vector2> uv;
		patch.indices.reserve(group.size());
		for (int32_t id : group) {
			int32_t &mapped = remapped[id];
			if (mapped < 0) {
				mapped = int32_t(patch.vertices.size());
				const Vector3 point = surface.vertices[id];
				const Vector3 normal = surface.normals[id];
				patch.vertices.push_back(point);
				patch.normals.push_back(normal);
				patch.colors.push_back(surface.colors[id]);
				// UVs let ordinary Godot materials work alongside triplanar rock materials.
				const Vector3 axes = normal.abs();
				const Vector2 projected = axes.y > std::max(axes.x, axes.z) ? Vector2(point.x, point.z) :
						Vector2(axes.x > axes.z ? point.z : point.x, point.y);
				uv.push_back(projected * 0.48f);
			}
			patch.indices.push_back(mapped);
		}
		add_surface(patch, patch.indices, materials[i - 1], uv);
		for (int32_t id : group) {
			remapped[id] = -1;
		}
	}
	return mesh;
}

Indices group_materials(const cave::Surface &surface, const std::vector<int32_t> &indices,
		const cave::BuildInput &input) {
	int slots = 0;
	for (const cave::RockEdit &edit : input.rock_edits) {
		slots = std::max(slots, edit.material_slot + 1);
	}
	if (!slots) {
		return {};
	}
	Indices groups(slots + 1);
	groups[0].reserve(indices.size());
	const std::vector<int> material_slots = cave::surface_materials(input, surface, indices);
	if (material_slots.size() != indices.size() / 3) {
		return {};
	}
	for (size_t i = 0; i + 2 < indices.size(); i += 3) {
		if ((i % 3072) == 0 && input.cancelled()) {
			return {};
		}
		const int slot = std::clamp(material_slots[i / 3], -1, slots - 1);
		auto &group = groups[slot + 1];
		group.insert(group.end(), { indices[i], indices[i + 1], indices[i + 2] });
	}
	return groups;
}

struct PlanMask {
	int width = 0, depth = 0;
	Rect2 bounds;
	std::vector<uint8_t> texels;
};

PlanMask make_plan_mask(const cave::DensityField &field, const cave::BuildInput &input) {
	const Vector3i size = field.dimensions;
	if (size.x <= 0 || size.y <= 0 || size.z <= 0) {
		return {};
	}
	PlanMask plan;
	plan.width = size.x;
	plan.depth = size.z;
	plan.bounds = Rect2(Vector2(field.origin.x, field.origin.z) - Vector2(0.5, 0.5) * field.step,
			Vector2(size.x, size.z) * field.step);
	plan.texels.resize(size_t(size.x) * size.z * 4);
	const Color low(0.24, 0.41, 0.45), high(0.39, 0.58, 0.60);
	const size_t slice = size_t(size.x) * size.y;
	for (int z = 0; z < size.z; ++z) {
		if (input.cancelled()) {
			return {};
		}
		const size_t layer = size_t(z) * slice;
		for (int x = 0; x < size.x; ++x) {
			for (int y = 0; y < size.y; ++y) {
				if (field.values[layer + size_t(y) * size.x + x] <= 0) {
					continue;
				}
				const float height = std::clamp((field.origin.y + field.step * y + 6.0f) / 9.0f, 0.0f, 1.0f);
				const Color tint = low.lerp(high, height);
				auto *pixel = plan.texels.data() + (size_t(z) * size.x + x) * 4;
				pixel[0] = uint8_t(std::lround(tint.r * 255));
				pixel[1] = uint8_t(std::lround(tint.g * 255));
				pixel[2] = uint8_t(std::lround(tint.b * 255));
				pixel[3] = 255;
				break;
			}
		}
	}
	return plan;
}

SpotLight3D *make_lamp() {
	auto *light = memnew(SpotLight3D);
	light->set_name("Headlamp");
	light->set_color(Color(1.0, 0.92, 0.82));
	light->set_param(Light3D::PARAM_ENERGY, 1.68);
	light->set_param(Light3D::PARAM_RANGE, 14.0);
	light->set_param(Light3D::PARAM_SPOT_ANGLE, 56.0);
	light->set_param(Light3D::PARAM_SPOT_ATTENUATION, 0.73);
	light->set_shadow(true);
	return light;
}

void attach_environment(Node *parent, const Ref<Environment> &environment) {
	if (environment.is_null()) {
		return;
	}
	auto *world = memnew(WorldEnvironment);
	world->set_name("CaveEnvironment");
	world->set_environment(environment);
	parent->add_child(world);
}

struct FillLight {
	const char *start;
	const char *end;
	int mode;
	float progress;
	float offset;
	float elevation;
	Color color;
	float energy;
	float reach;
};

void add_fill_lights(Node3D *parent, const std::vector<cave::Passage> &passages) {
	const FillLight lamps[] = {
		{ "Mouth", "MainEnd", cave::TUNNEL, .06f, .89f, 1.20f, Color(1, .79, .62), .86f, 5.6f },
		{ "Mouth", "MainEnd", cave::TUNNEL, .23f, -.61f, 1.31f, Color(.74, .81, .87), 1.16f, 6.f },
		{ "Mouth", "MainEnd", cave::TUNNEL, .37f, .95f, 1.52f, Color(.89, .87, .77), 1.24f, 8.6f },
		{ "Mouth", "MainEnd", cave::TUNNEL, .62f, -.78f, 1.50f, Color(.81, .85, .77), 1.f, 8.f },
		{ "Mouth", "MainEnd", cave::TUNNEL, .91f, .76f, 1.23f, Color(.89, .76, .66), 1.02f, 7.f },
		{ "FirstJunction", "UpperLanding", cave::TUNNEL, .79f, -.47f, 1.31f, Color(.73, .81, .86), .83f, 6.f },
		{ "SecondJunction", "SideBEnd", cave::TUNNEL, .75f, .53f, 1.37f, Color(.92, .80, .67), .92f, 6.2f },
		{ "UpperLanding", "LowerLanding", cave::STAIRS, .25f, .85f, 1.07f, Color(1, .82, .63), 1.25f, 5.4f },
		{ "LowerLanding", "ChamberEnd", cave::CHAMBER, .30f, -.84f, 1.62f, Color(.70, .80, .91), 1.40f, 6.3f },
		{ "LowerLanding", "ChamberEnd", cave::CHAMBER, .75f, 1.07f, 1.81f, Color(.82, .87, .78), .99f, 6.2f },
	};
	for (const FillLight &lamp : lamps) {
		for (const cave::Passage &passage : passages) {
			if (passage.mode != lamp.mode || passage.ids.size() < 2 || passage.path.size() < 3) {
				continue;
			}
			const bool reverse = passage.ids.front() == lamp.end && passage.ids.back() == lamp.start;
			if (!reverse && (passage.ids.front() != lamp.start || passage.ids.back() != lamp.end)) {
				continue;
			}
			const int last = int(passage.path.size()) - 1;
			const int station = std::clamp(int(std::lround(lamp.progress * last)), 1, last - 1);
			const int i = reverse ? last - station : station;
			const int forward = reverse ? -1 : 1;
			const Vector3 right = (passage.path[i + forward] - passage.path[i - forward])
										  .cross(Vector3(0, 1, 0)).normalized();
			auto *light = memnew(OmniLight3D);
			light->set_color(lamp.color);
			light->set_param(Light3D::PARAM_ENERGY, lamp.energy);
			light->set_param(Light3D::PARAM_RANGE, lamp.reach);
			light->set_param(Light3D::PARAM_ATTENUATION, 1.35);
			light->set_shadow(true);
			light->set_position(passage.path[i] + right * lamp.offset + Vector3(0, lamp.elevation, 0));
			parent->add_child(light);
			break;
		}
	}
}

Dictionary hit_dictionary(const cave::Hit &hit) {
	Dictionary result;
	if (hit.valid) {
		result["position"] = hit.position;
		result["normal"] = hit.normal;
		result["distance"] = hit.distance;
	}
	return result;
}

void add_mesh_collision(MeshInstance3D *mesh, const StringName &name, const Ref<ConcavePolygonShape3D> &shape = {}) {
	auto *body = memnew(StaticBody3D);
	body->set_name(name);
	auto *collision = memnew(CollisionShape3D);
	collision->set_name("CollisionShape3D");
	collision->set_shape(shape.is_valid() ? shape : mesh->get_mesh()->create_trimesh_shape());
	body->add_child(collision);
	mesh->add_child(body);
}

void add_passage_geometry(Node3D *parent, const cave::Passage &passage, const Ref<PackedScene> &scene,
		const Transform3D &placement, const Ref<Material> &material, bool editor) {
	const String name = String::utf8(passage.id.c_str()).validate_node_name();
	if (passage.mode == cave::SCENE && scene.is_valid()) {
		Node *instance = scene->instantiate();
		if (auto *module = Object::cast_to<Node3D>(instance)) {
			module->set_name(name + String("Module"));
			module->set_transform(placement);
			if (editor) {
				module->set_process_mode(Node::PROCESS_MODE_DISABLED);
			}
			parent->add_child(module);
		} else if (instance) {
			memdelete(instance);
		}
	} else if (passage.mode == cave::STAIRS && passage.path.size() >= 2) {
		if (auto *stairs = cave::make_stairs(passage.path.front(), passage.path.back(), passage.stair_width, material, !editor)) {
			stairs->set_name(name + String("Geometry"));
			parent->add_child(stairs);
		}
	}
}

StringName edit_signal(Node *node) {
	if (Object::cast_to<CaveSculpt>(node)) {
		return "sculpt_changed";
	}
	if (Object::cast_to<CaveSection>(node)) {
		return "section_changed";
	}
	if (Object::cast_to<CaveShelf>(node)) {
		return "shelf_changed";
	}
	if (Object::cast_to<CaveFit>(node)) {
		return "fit_changed";
	}
	return {};
}

bool contributes_to_shell(Node *node) {
	auto *sculpt = Object::cast_to<CaveSculpt>(node);
	return !sculpt || sculpt->affects_cave();
}

void strip_authoring_nodes(Node *parent) {
	for (int i = parent->get_child_count() - 1; i >= 0; --i) {
		Node *child = parent->get_child(i);
		if (Object::cast_to<Cave>(child) || !edit_signal(child).is_empty()) {
			memdelete(child);
		} else {
			strip_authoring_nodes(child);
		}
	}
}

void own_baked_nodes(Node *parent, Node *root) {
	for (int i = 0; i < parent->get_child_count(); ++i) {
		Node *child = parent->get_child(i);
		if (!child->get_owner()) {
			child->set_owner(root);
		}
		own_baked_nodes(child, root);
	}
}
} // namespace

struct Cave::Build {
	cave::Surface surface;
	std::shared_ptr<cave::EditSurfaceSnapshot> edit_surface;
	std::vector<cave::Passage> passages;
	std::vector<std::vector<float>> floor_offsets;
	Indices full_groups, open_groups;
	PlanMask plan;
	std::unique_ptr<cave::CaveRayMesh> picker;
	std::string error;
	double density_ms = 0;
	double surface_ms = 0;
	double picking_ms = 0;
	size_t samples = 0;
};

struct Cave::Draw {
	std::vector<Ref<PackedScene>> scenes;
	std::vector<Transform3D> placements;
	std::vector<Ref<Material>> materials;
	std::vector<cave::RockEdit> fitted_edits;
	double plan_ms = 0;
};

Cave::Cave() = default;
Cave::~Cave() = default;

void Cave::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_graph"), &Cave::get_graph);
	ClassDB::bind_method(D_METHOD("set_graph", "graph"), &Cave::set_graph);
	ClassDB::bind_method(D_METHOD("get_cave_seed"), &Cave::get_cave_seed);
	ClassDB::bind_method(D_METHOD("set_cave_seed", "seed"), &Cave::set_cave_seed);
	ClassDB::bind_method(D_METHOD("get_cave_environment"), &Cave::get_cave_environment);
	ClassDB::bind_method(D_METHOD("set_cave_environment", "environment"), &Cave::set_cave_environment);
	ClassDB::bind_method(D_METHOD("is_live_preview"), &Cave::is_live_preview);
	ClassDB::bind_method(D_METHOD("set_live_preview", "enabled"), &Cave::set_live_preview);
	ClassDB::bind_method(D_METHOD("get_cutaway"), &Cave::get_cutaway);
	ClassDB::bind_method(D_METHOD("set_cutaway", "enabled"), &Cave::set_cutaway);
	ClassDB::bind_method(D_METHOD("request_preview", "immediate"), &Cave::request_preview, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("regenerate_cave"), &Cave::regenerate_cave);
	ClassDB::bind_method(D_METHOD("validate_layout"), &Cave::validate_layout);
	ClassDB::bind_method(D_METHOD("benchmark"), &Cave::benchmark);
	ClassDB::bind_method(D_METHOD("get_preview_paths"), &Cave::get_preview_paths);
	ClassDB::bind_method(D_METHOD("get_test_paths"), &Cave::get_test_paths);
	ClassDB::bind_method(D_METHOD("get_test_route"), &Cave::get_test_route);
	ClassDB::bind_method(D_METHOD("get_preview_error"), &Cave::get_preview_error);
	ClassDB::bind_method(D_METHOD("get_plan_mask"), &Cave::get_plan_mask);
	ClassDB::bind_method(D_METHOD("get_plan_bounds"), &Cave::get_plan_bounds);
	ClassDB::bind_method(D_METHOD("bake_to_scene", "path"), &Cave::bake_to_scene);
	ClassDB::bind_method(D_METHOD("inspect_walk_route", "from_waypoint", "to_waypoint"), &Cave::inspect_walk_route);
	ClassDB::bind_method(D_METHOD("is_preview_current"), &Cave::is_preview_current);
	ClassDB::bind_method(D_METHOD("pick_surface", "origin", "direction"), &Cave::pick_surface);
	ClassDB::bind_method(D_METHOD("find_support", "origin", "direction"), &Cave::find_support);

	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "graph", PROPERTY_HINT_RESOURCE_TYPE, "CaveGraph"), "set_graph", "get_graph");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "cave_seed"), "set_cave_seed", "get_cave_seed");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "cave_environment", PROPERTY_HINT_RESOURCE_TYPE, "Environment"), "set_cave_environment", "get_cave_environment");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "live_preview", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_live_preview", "is_live_preview");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "cutaway", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_cutaway", "get_cutaway");
	ADD_SIGNAL(MethodInfo("preview_finished", PropertyInfo(Variant::BOOL, "success"), PropertyInfo(Variant::STRING, "message")));
}

void Cave::_ready() {
	set_process(false);
	const bool editor = Engine::get_singleton()->is_editor_hint();
	if (editor) {
		get_tree()->connect("node_added", callable_mp(this, &Cave::watch_edit_added));
		get_tree()->connect("node_removed", callable_mp(this, &Cave::watch_edit_removed));
		const auto watch_existing = [&](auto &&self, Node *parent) -> void {
			for (int i = 0; i < parent->get_child_count(); ++i) {
				Node *child = parent->get_child(i);
				if (!Object::cast_to<Cave>(child)) {
					watch_edit_added(child);
					self(self, child);
				}
			}
		};
		watch_existing(watch_existing, this);
		if (graph.is_valid() && !graph->get_passages().is_empty()) {
			request_preview(true);
		}
		return;
	}
	if (graph.is_valid() && !graph->get_passages().is_empty() && !regenerate_cave()) {
		if (auto *player = Object::cast_to<Node3D>(get_node_or_null("Player"))) {
			player->set_process_mode(Node::PROCESS_MODE_DISABLED);
			Input::get_singleton()->set_mouse_mode(Input::MOUSE_MODE_VISIBLE);
		}
		if (auto *hint = Object::cast_to<Label>(get_node_or_null("Controls/Hint"))) {
			hint->set_text(preview_error);
		}
		UtilityFunctions::push_warning(preview_error);
	}
}

void Cave::_exit_tree() {
	if (Engine::get_singleton()->is_editor_hint()) {
		get_tree()->disconnect("node_added", callable_mp(this, &Cave::watch_edit_added));
		get_tree()->disconnect("node_removed", callable_mp(this, &Cave::watch_edit_removed));
		for (const auto &entry : edit_contribution) {
			if (auto *node = Object::cast_to<Node>(ObjectDB::get_instance(entry.first))) {
				const Callable changed = callable_mp(this, &Cave::on_authored_edit).bind(entry.first);
				node->disconnect(edit_signal(node), changed);
			}
		}
		edit_contribution.clear();
	}
	build_pending = false;
	if (cancel) {
		cancel->store(true, std::memory_order_relaxed);
	}
	if (worker.valid()) {
		worker.wait();
		worker = {};
	}
	cancel.reset();
	draw.reset();
	authoring_active = false;
}

void Cave::set_graph(const Ref<CaveGraph> &value) {
	if (value == graph) {
		return;
	}
	const Callable changed = callable_mp(this, &Cave::on_edited);
	if (graph.is_valid()) {
		graph->disconnect("changed", changed);
	}
	graph = value;
	if (graph.is_valid()) {
		graph->connect("changed", changed);
	}
	on_edited();
}

void Cave::set_cave_seed(int64_t value) {
	if (value != cave_seed) {
		cave_seed = value;
		on_edited();
	}
}

void Cave::set_cave_environment(const Ref<Environment> &value) {
	if (value != cave_environment) {
		cave_environment = value;
		on_edited();
	}
}

void Cave::set_authoring_active(bool enabled) {
	authoring_active = enabled;
	if (enabled && live_preview && !generated && !build_pending && !worker.valid() &&
			graph.is_valid() && !graph->get_passages().is_empty()) {
		request_preview(true);
	}
}

void Cave::set_live_preview(bool enabled) {
	if (enabled == live_preview) {
		return;
	}
	live_preview = enabled;
	if (enabled) {
		request_preview(true);
	} else {
		build_pending = false;
		if (cancel) {
			cancel->store(true, std::memory_order_relaxed);
		}
		++revision;
	}
}

void Cave::set_cutaway(bool enabled) {
	cutaway = enabled;
	if (bedrock && Engine::get_singleton()->is_editor_hint()) {
		bedrock->set_mesh(local_cutaway_mesh.is_valid() ? local_cutaway_mesh : get_editor_shell_mesh());
	}
}

void Cave::set_local_cutaway_mesh(const Ref<ArrayMesh> &mesh, const cave::LocalClip &clip) {
	if (bedrock && Engine::get_singleton()->is_editor_hint()) {
		local_cutaway_mesh = mesh;
		local_clip = std::make_unique<cave::LocalClip>(clip);
		bedrock->set_mesh(mesh);
	}
}

void Cave::clear_local_cutaway_mesh() {
	local_cutaway_mesh.unref();
	local_clip.reset();
	if (bedrock && Engine::get_singleton()->is_editor_hint()) {
		bedrock->set_mesh(get_editor_shell_mesh());
	}
}

void Cave::set_preview_camera(const Transform3D &camera) {
	preview_camera = camera;
	has_preview_camera = true;
	if (preview_lamp) {
		preview_lamp->set_transform(get_global_transform().affine_inverse() * camera *
				Transform3D(Basis(), HEADLAMP_OFFSET));
		preview_lamp->show();
	}
}

void Cave::watch_edit_added(Node *node) {
	const StringName signal = edit_signal(node);
	if (signal.is_empty()) {
		return;
	}
	Node *parent = node->get_parent();
	while (parent && parent != generated && !Object::cast_to<Cave>(parent)) {
		parent = parent->get_parent();
	}
	if (parent != this) {
		return;
	}
	const uint64_t id = node->get_instance_id();
	const bool contributes = contributes_to_shell(node);
	if (edit_contribution.emplace(id, contributes).second) {
		node->connect(signal, callable_mp(this, &Cave::on_authored_edit).bind(id));
		if (contributes) {
			on_edited();
		}
	}
}

void Cave::watch_edit_removed(Node *node) {
	const uint64_t id = node->get_instance_id();
	const auto previous = edit_contribution.find(id);
	if (previous == edit_contribution.end()) {
		return;
	}
	const bool contributed = previous->second;
	edit_contribution.erase(previous);
	node->disconnect(edit_signal(node), callable_mp(this, &Cave::on_authored_edit).bind(id));
	if (contributed) {
		on_edited();
	}
}

void Cave::on_authored_edit(uint64_t id) {
	const auto previous = edit_contribution.find(id);
	auto *node = Object::cast_to<Node>(ObjectDB::get_instance(id));
	if (previous != edit_contribution.end() && node) {
		const bool affects_cave = contributes_to_shell(node);
		const bool regenerate = previous->second || affects_cave;
		previous->second = affects_cave;
		if (regenerate) {
			on_edited();
		}
	}
}

void Cave::on_edited() {
	if (is_inside_tree() && Engine::get_singleton()->is_editor_hint()) {
		if (live_preview) {
			request_preview(false);
		} else {
			++revision;
		}
	}
}

void Cave::request_preview(bool immediate) {
	if (!is_inside_tree() || !Engine::get_singleton()->is_editor_hint()) {
		return;
	}
	++revision;
	if (immediate && cancel) {
		cancel->store(true, std::memory_order_relaxed);
	}
	if (!build_pending || immediate) {
		delay_remaining = immediate ? 0.0 : PREVIEW_SETTLE;
	}
	build_pending = true;
	set_process(true);
}

bool Cave::prepare(cave::BuildInput &input, Draw &draw_info, String &error) const {
	const auto start = Clock::now();
	input.seed = cave_seed;
	if (graph.is_null()) {
		error = "Assign a CaveGraph or use Draw Passage to create the layout.";
		return false;
	}
	if (!graph->compile(input, draw_info.scenes, draw_info.placements, error)) {
		return false;
	}
	for (auto &legacy : input.rock_edits) {
		legacy.material_slot = -1;
	}
	collect_edits(const_cast<Cave *>(this), Transform3D(), input, draw_info);
	input.rock_edits.insert(input.rock_edits.end(),
			std::make_move_iterator(draw_info.fitted_edits.begin()), std::make_move_iterator(draw_info.fitted_edits.end()));
	draw_info.plan_ms = elapsed_ms(start);
	return true;
}

void Cave::collect_edits(Node *parent, const Transform3D &to_cave, cave::BuildInput &input, Draw &draw_info) const {
	const auto material_slot = [&](const Ref<Material> &material) {
		if (material.is_null()) {
			return -1;
		}
		const auto found = std::find(draw_info.materials.begin(), draw_info.materials.end(), material);
		const int slot = int(found - draw_info.materials.begin());
		if (found == draw_info.materials.end()) {
			draw_info.materials.push_back(material);
		}
		return slot;
	};
	for (int i = 0; i < parent->get_child_count(); ++i) {
		Node *child = parent->get_child(i);
		if (child == generated || Object::cast_to<Cave>(child)) {
			continue;
		}
		Transform3D transform = to_cave;
		if (auto *spatial = Object::cast_to<Node3D>(child)) {
			transform = spatial->is_set_as_top_level() && spatial->is_inside_tree()
					? get_global_transform().affine_inverse() * spatial->get_global_transform()
					: to_cave * spatial->get_transform();
		}
		if (auto *sculpt = Object::cast_to<CaveSculpt>(child)) {
			if (sculpt->affects_cave()) {
				cave::RockEdit edit = sculpt->get_rock_edit(transform);
				edit.material_slot = material_slot(sculpt->get_material());
				edit.editor_owner = sculpt->get_instance_id();
				input.rock_edits.push_back(std::move(edit));
			}
		} else if (auto *section = Object::cast_to<CaveSection>(child)) {
			cave::SectionEdit edit = section->get_section_edit(transform);
			edit.editor_owner = section->get_instance_id();
			input.section_edits.push_back(std::move(edit));
		} else if (auto *shelf = Object::cast_to<CaveShelf>(child)) {
			const size_t first = input.rock_edits.size();
			shelf->append_rock_edits(transform, input.rock_edits, material_slot(shelf->get_material()));
			for (size_t stamp = first; stamp < input.rock_edits.size(); ++stamp) {
				input.rock_edits[stamp].editor_owner = shelf->get_instance_id();
			}
		} else if (auto *fit = Object::cast_to<CaveFit>(child)) {
			cave::RockEdit edit = fit->get_rock_edit(transform);
			edit.editor_owner = fit->get_instance_id();
			draw_info.fitted_edits.push_back(std::move(edit));
		}
		collect_edits(child, transform, input, draw_info);
	}
}

bool Cave::get_section_frame(const String &passage, const Vector3 &position, cave::SectionFrame &frame) const {
	cave::BuildInput input;
	Draw plan;
	String error;
	input.seed = cave_seed;
	if (graph.is_null() || !graph->compile(input, plan.scenes, plan.placements, error)) {
		return false;
	}
	return cave::section_frame(input, passage.utf8().get_data(), position, frame);
}

Dictionary Cave::inspect_walk_route(const String &from, const String &to) {
	const cave::WalkResult result = cave::check_walk_route(*this, from, to);
	Dictionary status;
	status["passed"] = result.passed;
	status["message"] = result.message;
	status["has_stop"] = result.has_stop;
	status["stop"] = result.stop;
	status["distance"] = result.distance;
	return status;
}

std::unique_ptr<Cave::Build> Cave::build(cave::BuildInput input, BuildPurpose purpose, bool material_groups) {
	auto result = std::make_unique<Build>();
	const bool preview = purpose == BuildPurpose::PREVIEW;
	try {
		const auto density_start = Clock::now();
		const cave::DensityField field = cave::sample_density(input);
		result->density_ms = elapsed_ms(density_start);
		result->samples = field.values.size();
		if (!field.error.empty() || input.cancelled()) {
			result->error = field.error;
			return result;
		}
		const auto surface_start = Clock::now();
		const auto authored = [](const auto &edit) { return edit.editor_owner != 0; };
		const bool record_edits = preview &&
				(std::any_of(input.rock_edits.begin(), input.rock_edits.end(), authored) ||
						std::any_of(input.section_edits.begin(), input.section_edits.end(), authored));
		result->surface = cave::extract_surface(field, input.cancel, record_edits);
		if (preview && !input.cancelled()) {
			result->plan = make_plan_mask(field, input);
		}
		if (material_groups && !input.cancelled()) {
			result->full_groups = group_materials(result->surface, result->surface.indices, input);
			if (preview) {
				result->open_groups = group_materials(result->surface, result->surface.cutaway, input);
			}
		}
		result->surface_ms = elapsed_ms(surface_start);
		if (input.cancelled()) {
			return result;
		}
		if (result->surface.indices.empty()) {
			result->error = "This layout did not generate a cave surface.";
			return result;
		}
		if (purpose != BuildPurpose::BAKE) {
			const auto picking_start = Clock::now();
			result->picker = std::make_unique<cave::CaveRayMesh>();
			result->picker->build(result->surface, input.cancel);
			result->picking_ms = elapsed_ms(picking_start);
		}
		if (purpose == BuildPurpose::RUNTIME && !input.section_edits.empty()) {
			for (const cave::Passage &passage : input.passages) {
				result->floor_offsets.push_back(cave::section_floor_offsets(input, passage));
			}
		}
		if (record_edits && !input.cancelled()) {
			result->passages = input.passages;
			result->edit_surface = std::make_shared<cave::EditSurfaceSnapshot>();
			result->edit_surface->origin = field.origin;
			result->edit_surface->dimensions = field.dimensions;
			input.cancel = nullptr;
			result->edit_surface->input = std::move(input);
		} else {
			result->passages = std::move(input.passages);
		}
	} catch (const std::exception &error) {
		result->error = error.what();
	}
	return result;
}

void Cave::start_worker() {
	build_pending = false;
	cave::BuildInput input;
	auto plan = std::make_unique<Draw>();
	String error;
	if (!prepare(input, *plan, error)) {
		if (graph.is_null() || graph->get_passages().is_empty()) {
			clear_scene();
		}
		report_failure(error);
		return;
	}
	cancel = std::make_shared<std::atomic_bool>(false);
	input.cancel = cancel.get();
	running_revision = revision;
	draw = std::move(plan);
	try {
		worker = std::async(std::launch::async,
				[input = std::move(input), guard = cancel, has_materials = !draw->materials.empty()]() mutable {
					return build(std::move(input), BuildPurpose::PREVIEW, has_materials);
				});
	} catch (const std::exception &failure) {
		cancel.reset();
		draw.reset();
		report_failure(String::utf8(failure.what()));
	}
}

void Cave::_process(double delta) {
	if (worker.valid() && worker.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
		auto result = worker.get();
		if (!cancel->load(std::memory_order_relaxed) &&
				(running_revision == revision || result->error.empty())) {
			finish(std::move(result), true);
		}
		draw.reset();
		cancel.reset();
	}
	if (build_pending) {
		delay_remaining -= delta;
		if (!worker.valid() && delay_remaining <= 0.0) {
			start_worker();
		}
	}
	if (!build_pending && !worker.valid()) {
		set_process(false);
	}
}

void Cave::report_failure(const String &message) {
	preview_error = message;
	emit_signal("preview_finished", false, message);
}

void Cave::finish(std::unique_ptr<Build> result, bool editor) {
	if (!result->error.empty()) {
		report_failure(String::utf8(result->error.c_str()));
		return;
	}
	const auto start = Clock::now();
	install(*result, editor);
	installed_revision = editor ? running_revision : revision;
	preview_error = "";
	const double total = draw->plan_ms + result->density_ms + result->surface_ms +
			result->picking_ms + elapsed_ms(start);
	emit_signal("preview_finished", true, String("Built in {0} ms").format(Array::make(int64_t(std::lround(total)))));
}

bool Cave::regenerate_cave() {
	if (Engine::get_singleton()->is_editor_hint()) {
		request_preview(true);
		return true;
	}
	cave::BuildInput input;
	draw = std::make_unique<Draw>();
	String error;
	if (!prepare(input, *draw, error)) {
		report_failure(error);
		draw.reset();
		return false;
	}
	finish(build(std::move(input), BuildPurpose::RUNTIME, !draw->materials.empty()), false);
	draw.reset();
	return preview_error.is_empty();
}

Dictionary Cave::bake_to_scene(const String &path) {
	Dictionary status;
	const String save_path = ProjectSettings::get_singleton()->localize_path(path).simplify_path();
	const String format = save_path.get_extension().to_lower();
	if (!save_path.begins_with("res://") || (format != "scn" && format != "tscn")) {
		status["error"] = "Choose a .scn or .tscn scene inside this project.";
		return status;
	}
	if (FileAccess::file_exists(save_path)) {
		status["error"] = "Choose a new filename. Baking leaves existing scene files intact.";
		return status;
	}
	cave::BuildInput input;
	Draw plan;
	String error;
	if (!prepare(input, plan, error)) {
		status["error"] = error;
		return status;
	}
	auto result = build(std::move(input), BuildPurpose::BAKE, !plan.materials.empty());
	if (!result->error.empty()) {
		status["error"] = String::utf8(result->error.c_str());
		return status;
	}
	const Ref<Material> rock = stone_material();
	auto *root = memnew(Node3D);
	root->set_name(save_path.get_file().get_basename().validate_node_name());
	auto *mesh = memnew(MeshInstance3D);
	mesh->set_name("CaveBedrock");
	mesh->set_mesh(make_mesh(result->surface, result->surface.indices, result->full_groups, rock, plan.materials));
	root->add_child(mesh);
	add_mesh_collision(mesh, "BedrockCollision", cave::make_collision_shape(result->surface, result->full_groups));
	for (size_t i = 0; i < result->passages.size(); ++i) {
		add_passage_geometry(root, result->passages[i], plan.scenes[i], plan.placements[i], rock, false);
	}
	const auto add_entities = [&](auto &&self, Node *parent, const Transform3D &parent_transform, bool inside_asset) -> void {
		for (int i = 0; i < parent->get_child_count(); ++i) {
			Node *child = parent->get_child(i);
			if (child == generated || Object::cast_to<Cave>(child)) {
				continue;
			}
			auto *spatial = Object::cast_to<Node3D>(child);
			Transform3D transform = parent_transform;
			if (spatial) {
				transform = spatial->is_set_as_top_level() && spatial->is_inside_tree()
						? get_global_transform().affine_inverse() * spatial->get_global_transform()
						: parent_transform * spatial->get_transform();
			}
			bool covered_by_asset = inside_asset;
			if (auto *sculpt = Object::cast_to<CaveSculpt>(child)) {
				if (!sculpt->affects_cave()) {
					auto *boulder = memnew(MeshInstance3D);
					boulder->set_name(sculpt->get_name());
					boulder->set_transform(transform);
					boulder->set_mesh(sculpt->get_boulder_mesh());
					boulder->set_material_override(sculpt->get_boulder_material());
					root->add_child(boulder, true);
					add_mesh_collision(boulder, "BoulderCollision");
				}
			} else if (!inside_asset && spatial && edit_signal(spatial).is_empty()) {
				for (int j = 0; j < spatial->get_child_count(); ++j) {
					if (Object::cast_to<CaveFit>(spatial->get_child(j))) {
						if (auto *copy = Object::cast_to<Node3D>(spatial->duplicate(
								Node::DUPLICATE_SIGNALS | Node::DUPLICATE_GROUPS | Node::DUPLICATE_SCRIPTS))) {
							strip_authoring_nodes(copy);
							copy->set_as_top_level(false);
							copy->set_transform(transform);
							root->add_child(copy, true);
							covered_by_asset = true;
						}
						break;
					}
				}
			}
			self(self, child, transform, covered_by_asset);
		}
	};
	add_entities(add_entities, this, Transform3D(), false);
	own_baked_nodes(root, root);
	Ref<PackedScene> scene;
	scene.instantiate();
	const Error packing = scene->pack(root);
	memdelete(root);
	const Error saving = packing == OK ? ResourceSaver::get_singleton()->save(scene, save_path) : packing;
	if (saving == OK) {
		status["path"] = save_path;
	} else {
		status["error"] = String("Could not save the baked cave. ") + UtilityFunctions::error_string(saving);
	}
	return status;
}

void Cave::clear_scene() {
	if (generated) {
		remove_child(generated);
		generated->queue_free();
	}
	generated = nullptr;
	bedrock = nullptr;
	preview_lamp = nullptr;
	full_mesh.unref();
	cutaway_mesh.unref();
	local_cutaway_mesh.unref();
	local_clip.reset();
	edit_surface.reset();
	plan_mask.unref();
	plan_bounds = Rect2();
	picking_mesh.reset();
	paths.clear();
	walk_paths.clear();
}

void Cave::install(Build &result, bool editor) {
	const Ref<Material> material = stone_material();
	auto full = make_mesh(result.surface, result.surface.indices, result.full_groups, material, draw->materials);
	Ref<ArrayMesh> open;
	if (editor && !result.surface.cutaway.empty()) {
		open = make_mesh(result.surface, result.surface.cutaway, result.open_groups, material, draw->materials);
	}
	clear_scene();
	full_mesh = full;
	cutaway_mesh = open;
	if (result.edit_surface) {
		result.edit_surface->surface = std::move(result.surface);
		edit_surface = std::move(result.edit_surface);
	}
	picking_mesh = std::move(result.picker);
	if (!result.plan.texels.empty()) {
		const Ref<Image> picture = Image::create_from_data(result.plan.width, result.plan.depth, false,
				Image::FORMAT_RGBA8, packed_copy<PackedByteArray>(result.plan.texels));
		plan_mask = ImageTexture::create_from_image(picture);
		plan_bounds = result.plan.bounds;
	}
	generated = memnew(Node3D);
	generated->set_name("GeneratedCave");
	bedrock = memnew(MeshInstance3D);
	bedrock->set_name("CaveBedrock");
	bedrock->set_mesh(editor && cutaway && open.is_valid() ? open : full);
	generated->add_child(bedrock);
	if (!editor) {
		add_mesh_collision(bedrock, "BedrockCollision", cave::make_collision_shape(result.surface, result.full_groups));
	}
	for (size_t i = 0; i < result.passages.size(); ++i) {
		const cave::Passage &passage = result.passages[i];
		paths.append(packed_copy<PackedVector3Array>(passage.path));
		add_passage_geometry(generated, passage, draw->scenes[i], draw->placements[i], material, editor);
		if (!editor && !passage.path.empty()) {
			PackedVector3Array walk;
			if (passage.mode == cave::SCENE) {
				walk = packed_copy<PackedVector3Array>(passage.path);
			} else {
				const size_t first = i == 0 && passage.path.size() >= 2 ?
						std::min<size_t>(5, passage.path.size() - 2) : 0;
				const auto append_walk = [&](size_t station) {
					Vector3 point = passage.path[station];
					if (passage.mode == cave::STAIRS) {
						walk.append(point);
						return;
					}
					if (!result.floor_offsets.empty() && !result.floor_offsets[i].empty()) {
						point.y += result.floor_offsets[i][station];
					}
					const cave::Hit floor = picking_mesh->pick(point + Vector3(0, .65, 0), Vector3(0, -1, 0), false, true);
					walk.append(floor.valid && floor.distance < 1.6f ? floor.position : point);
				};
				for (size_t station = first; station + 1 < passage.path.size(); ++station) {
					const Vector3 point = passage.path[station];
					const bool junction = std::any_of(result.passages.begin() + 1, result.passages.end(),
							[&](const cave::Passage &branch) {
								return !branch.path.empty() && (branch.path.front() == point || branch.path.back() == point);
							});
					if ((station - first) % 3 == 0 || junction) {
						append_walk(station);
					}
				}
				append_walk(passage.path.size() - 1);
			}
			walk_paths.append(walk);
		}
	}
	if (find_children("*", "WorldEnvironment", true, false).is_empty()) {
		attach_environment(generated, cave_environment);
	}
	add_fill_lights(generated, result.passages);
	if (editor) {
		if (cave_environment.is_valid() && find_children("*", "DirectionalLight3D", true, false).is_empty()) {
			auto *sun = memnew(DirectionalLight3D);
			sun->set_name("DisableEditorSun");
			sun->set_param(Light3D::PARAM_ENERGY, 0);
			generated->add_child(sun);
		}
		preview_lamp = make_lamp();
		generated->add_child(preview_lamp);
		if (has_preview_camera) {
			set_preview_camera(preview_camera);
		} else {
			preview_lamp->hide();
		}
	}
	add_child(generated, false, editor ? Node::INTERNAL_MODE_BACK : Node::INTERNAL_MODE_DISABLED);
	if (!editor) {
		set_spawn();
	}
}

void Cave::set_spawn() {
	if (auto *player = Object::cast_to<CharacterBody3D>(get_node_or_null("Player"))) {
		const PackedVector3Array route = get_test_route();
		if (!route.is_empty()) {
			player->set_position(route[0] + Vector3(0, .12, 0));
			player->set_velocity(Vector3());
			player->reset_physics_interpolation();
		}
		if (auto *camera = Object::cast_to<Camera3D>(player->get_node_or_null("Camera3D"))) {
			if (!camera->has_node("Headlamp")) {
				auto *lamp = make_lamp();
				lamp->set_position(HEADLAMP_OFFSET);
				camera->add_child(lamp);
			}
		}
	}
}

Ref<Material> Cave::stone_material() {
	if (stone.is_valid()) {
		return stone;
	}
	auto *loader = ResourceLoader::get_singleton();
	const String shader_path = "res://world/caves/cave_stone.gdshader";
	Ref<Shader> shader;
	if (loader->exists(shader_path, "Shader")) {
		shader = loader->load(shader_path, "Shader");
	}
	if (shader.is_null()) {
		Ref<StandardMaterial3D> fallback;
		fallback.instantiate();
		fallback->set_albedo(Color(0.43, 0.35, 0.28));
		fallback->set_roughness(0.9);
		stone = fallback;
		return stone;
	}
	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_shader(shader);
	const char *textures[][2] = {
		{ "bedrock_color", "bedrock_A.jpg" }, { "bedrock_normal", "bedrock_N.png" },
		{ "bedrock_arm", "bedrock_ORM.jpg" }, { "ground_color", "ground_A.jpg" },
		{ "ground_normal", "ground_N.png" }, { "ground_arm", "ground_ORM.jpg" },
	};
	for (const auto &file : textures) {
		const String path = String("res://textures/surfaces/caves/") + file[1];
		Ref<Texture2D> texture;
		if (loader->exists(path, "Texture2D")) {
			texture = loader->load(path, "Texture2D");
		}
		Ref<Image> image;
		if (texture.is_valid()) {
			image = texture->get_image();
		} else if (FileAccess::file_exists(path)) {
			image = Image::load_from_file(path);
		}
		if (image.is_null() || image->is_empty()) {
			continue;
		}
		if (!image->has_mipmaps()) {
			image->generate_mipmaps(String(file[0]).ends_with("_normal"));
			texture = ImageTexture::create_from_image(image);
		} else if (texture.is_null()) {
			texture = ImageTexture::create_from_image(image);
		}
		material->set_shader_parameter(file[0], texture);
	}
	stone = material;
	return stone;
}

Dictionary Cave::validate_layout() const {
	if (graph.is_valid()) {
		return graph->validate_layout();
	}
	Dictionary result;
	result["error"] = "Assign a CaveGraph or use Draw Passage to create the layout.";
	return result;
}

Dictionary Cave::benchmark() const {
	Dictionary result;
	cave::BuildInput input;
	Draw plan;
	String error;
	if (!prepare(input, plan, error)) {
		result["error"] = error;
		return result;
	}
	auto measured = build(std::move(input), BuildPurpose::PREVIEW, !plan.materials.empty());
	if (!measured->error.empty()) {
		result["error"] = String::utf8(measured->error.c_str());
		return result;
	}
	result["plan_ms"] = plan.plan_ms;
	result["density_ms"] = measured->density_ms;
	result["surface_ms"] = measured->surface_ms;
	result["pick_index_ms"] = measured->picking_ms;
	result["worker_ms"] = measured->density_ms + measured->surface_ms + measured->picking_ms;
	result["samples"] = int64_t(measured->samples);
	result["vertices"] = int64_t(measured->surface.vertices.size());
	result["triangles"] = int64_t(measured->surface.indices.size() / 3);
	result["cutaway_triangles"] = int64_t(measured->surface.cutaway.size() / 3);
	return result;
}

Dictionary Cave::pick_surface(const Vector3 &origin, const Vector3 &direction) const {
	return picking_mesh ? hit_dictionary(picking_mesh->pick(origin, direction, cutaway && cutaway_mesh.is_valid(), true,
			local_clip.get())) : Dictionary();
}

Dictionary Cave::find_support(const Vector3 &origin, const Vector3 &direction) const {
	return picking_mesh ? hit_dictionary(picking_mesh->pick(origin, direction, false, false)) : Dictionary();
}

PackedVector3Array Cave::get_test_route() const {
	return walk_paths.is_empty() ? PackedVector3Array() : PackedVector3Array(walk_paths[0]);
}

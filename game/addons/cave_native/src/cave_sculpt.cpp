#include "cave_sculpt.h"

#include <godot_cpp/classes/collision_shape3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/static_body3d.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <algorithm>
#include <cmath>

namespace godot {
namespace {
constexpr float MIN_SIZE = 0.4f;
constexpr float MAX_SIZE = 24.0f;
constexpr float MIN_PROFILE_RADIUS = 0.05f;
constexpr float MAX_PROFILE_RADIUS = 2.5f;
constexpr float PI = 3.14159265358979323846f;
constexpr float TAU = 2.0f * PI;
const Vector3 UNIT_BOULDER_SIDES(1, 1, 1);

int shape_operation(int shape, int current) {
	if (shape == cave::DOORWAY) {
		return cave::CARVE;
	}
	return shape == cave::ELLIPSOID ? current : cave::ADD_ROCK;
}

struct MeshData {
	std::vector<Vector3> positions;
	std::vector<Vector3> normals;
	std::vector<Vector2> uvs;
	std::vector<int32_t> indices;

	int32_t vertex(const Vector3 &position, const Vector2 &uv) {
		positions.push_back(position);
		normals.emplace_back();
		uvs.push_back(uv);
		return static_cast<int32_t>(positions.size() - 1);
	}

	void face(int32_t a, int32_t b, int32_t c, const Vector3 &interior) {
		Vector3 normal = (positions[b] - positions[a]).cross(positions[c] - positions[a]);
		const Vector3 face_center = (positions[a] + positions[b] + positions[c]) / 3.0f;
		if (normal.dot(face_center - interior) > 0.0f) {
			// Godot's triangles are clockwise when viewed from outside.
			std::swap(b, c);
			normal = -normal;
		}
		indices.insert(indices.end(), {a, b, c});
		normals[a] -= normal;
		normals[b] -= normal;
		normals[c] -= normal;
	}

	void weld_normal(int32_t a, int32_t b) {
		normals[a] += normals[b];
		normals[b] = normals[a];
	}

	Ref<ArrayMesh> bake() const {
		PackedVector3Array vertices;
		PackedVector3Array vertex_normals;
		PackedVector2Array texcoords;
		PackedInt32Array triangles;
		vertices.resize(positions.size());
		vertex_normals.resize(normals.size());
		texcoords.resize(uvs.size());
		triangles.resize(indices.size());
		for (size_t i = 0; i < positions.size(); ++i) {
			vertices.set(i, positions[i]);
			vertex_normals.set(i, normals[i].normalized());
			texcoords.set(i, uvs[i]);
		}
		for (size_t i = 0; i < indices.size(); ++i) {
			triangles.set(i, indices[i]);
		}

		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = vertices;
		arrays[Mesh::ARRAY_NORMAL] = vertex_normals;
		arrays[Mesh::ARRAY_TEX_UV] = texcoords;
		arrays[Mesh::ARRAY_INDEX] = triangles;
		Ref<ArrayMesh> mesh;
		mesh.instantiate();
		mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
		return mesh;
	}
};

Vector3 boulder_vertex(const Vector3 &direction, const Vector3 &radius, float roughness) {
	Vector3 adjusted = direction;
	if (adjusted.y < 0.0f) {
		adjusted.y *= 0.84f;
	}
	const Vector3 unit = adjusted.normalized();
	const float variation = 0.04f * std::sin(unit.dot(Vector3(4.2f, 2.9f, 3.1f)))
			+ 0.02f * std::cos(unit.dot(Vector3(-2.0f, 5.3f, 2.1f)));
	const Vector3 absolute = adjusted.abs();
	const float plane = std::max({absolute.x, absolute.y, absolute.z});
	const float distance = 0.72f * adjusted.length() + 0.28f * plane;
	Vector3 point = direction * ((0.94f + roughness * variation) / distance);
	point.y = std::max(-1.0f, point.y);
	return point * radius;
}

Vector3 scale_boulder_sides(const Vector3 &vertex, const Vector3 &positive, const Vector3 &negative) {
	return vertex * Vector3(
			vertex.x < 0.0f ? negative.x : positive.x,
			vertex.y < 0.0f ? negative.y : positive.y,
			vertex.z < 0.0f ? negative.z : positive.z);
}

Ref<ArrayMesh> rounded_mesh(const Vector3 &size, int rings, bool boulder, float roughness,
		const Vector3 &positive = UNIT_BOULDER_SIDES, const Vector3 &negative = UNIT_BOULDER_SIDES) {
	MeshData mesh;
	const Vector3 radius = size * 0.5f;
	const int sides = rings * 2;
	const int stride = sides + 1;
	const bool asymmetric = boulder && (positive != UNIT_BOULDER_SIDES || negative != UNIT_BOULDER_SIDES);
	auto add = [&](const Vector3 &direction, const Vector2 &uv) {
		const Vector3 vertex = boulder ? boulder_vertex(direction, radius, roughness) : direction * radius;
		return mesh.vertex(asymmetric ? scale_boulder_sides(vertex, positive, negative) : vertex, uv);
	};
	const int32_t top = add(Vector3(0, 1, 0), Vector2(0.5f, 0));
	for (int ring = 1; ring < rings; ++ring) {
		const float v = static_cast<float>(ring) / rings;
		const float inclination = PI * v;
		const float radial = std::sin(inclination);
		for (int side = 0; side <= sides; ++side) {
			const float u = static_cast<float>(side) / sides;
			const float angle = side == sides ? 0.0f : TAU * u;
			add(Vector3(radial * std::cos(angle), std::cos(inclination), radial * std::sin(angle)), Vector2(u, v));
		}
	}
	const int32_t bottom = add(Vector3(0, -1, 0), Vector2(0.5f, 1));
	for (int side = 0; side < sides; ++side) {
		mesh.face(top, 1 + side, 2 + side, Vector3());
		for (int ring = 0; ring < rings - 2; ++ring) {
			const int32_t index = 1 + ring * stride + side;
			mesh.face(index, index + stride, index + 1, Vector3());
			mesh.face(index + 1, index + stride, index + stride + 1, Vector3());
		}
		const int32_t last = 1 + (rings - 2) * stride + side;
		mesh.face(last, bottom, last + 1, Vector3());
	}
	for (int row = 0; row < rings - 1; ++row) {
		const int32_t first = 1 + row * stride;
		mesh.weld_normal(first, first + sides);
	}
	return mesh.bake();
}

float radius_multiplier(const std::vector<Vector2> &profile, float progress, float waist) {
	if (profile.empty()) {
		const float t = std::clamp((std::abs(2.0f * progress - 1.0f) - 0.22f) / 0.72f, 0.0f, 1.0f);
		return waist + (1.0f - waist) * t * t * (3.0f - 2.0f * t);
	}
	auto upper = std::upper_bound(profile.begin(), profile.end(), progress,
			[](float height, const Vector2 &key) { return height < key.x; });
	if (upper == profile.begin()) {
		return upper->y;
	}
	const Vector2 &lower = *(upper - 1);
	return upper == profile.end() ? lower.y : lower.y + (upper->y - lower.y) * ((progress - lower.x) / (upper->x - lower.x));
}

Vector3 pillar_profile_vertex(const Vector3 &center, const Vector3 &radius, float taper, float height, float angle) {
	const float ribs = 0.94f + 0.035f * std::sin(3.0f * angle + 2.2f * height)
			+ 0.025f * std::cos(5.0f * angle - 1.45f * height);
	const Vector3 contour(radius.x * std::cos(angle), 0, radius.z * std::sin(angle));
	return center + contour * (taper * ribs);
}

Ref<ArrayMesh> pillar_mesh(const cave::RockEdit &edit) {
	MeshData mesh;
	constexpr int sides = 24;
	constexpr int stride = sides + 1;
	std::vector<float> heights;
	for (int i = 0; i <= 16; ++i) {
		heights.push_back(static_cast<float>(i) / 16);
	}
	for (const Vector2 &point : edit.profile) {
		heights.push_back(point.x);
	}
	std::sort(heights.begin(), heights.end());
	heights.erase(std::unique(heights.begin(), heights.end()), heights.end());
	const Vector3 radius = edit.size * 0.5f;
	const Vector3 displacement(edit.lean.x, edit.size.y, edit.lean.y);
	for (float progress : heights) {
		const Vector3 center = displacement * (progress - 0.5f);
		const float height = 2.0f * progress - 1.0f;
		const float taper = radius_multiplier(edit.profile, progress, edit.waist);
		for (int side = 0; side <= sides; ++side) {
			const float u = static_cast<float>(side) / sides;
			const float angle = side == sides ? 0.0f : TAU * u;
			mesh.vertex(pillar_profile_vertex(center, radius, taper, height, angle), Vector2(u, 1.0f - progress));
		}
	}
	for (size_t row = 1; row < heights.size(); ++row) {
		const Vector3 interior = displacement * ((heights[row - 1] + heights[row]) * 0.5f - 0.5f);
		for (int side = 0; side < sides; ++side) {
			const int32_t i = static_cast<int32_t>((row - 1) * stride) + side;
			mesh.face(i, i + stride, i + 1, interior);
			mesh.face(i + 1, i + stride, i + stride + 1, interior);
		}
	}
	const int32_t bottom = mesh.vertex(-displacement * 0.5f, Vector2(0.5f, 1));
	const int32_t top = mesh.vertex(displacement * 0.5f, Vector2(0.5f, 0));
	const int32_t top_row = static_cast<int32_t>((heights.size() - 1) * stride);
	for (int side = 0; side < sides; ++side) {
		mesh.face(bottom, side, side + 1, Vector3());
		mesh.face(top, top_row + side, top_row + side + 1, Vector3());
	}
	for (size_t row = 0; row < heights.size(); ++row) {
		const int32_t i = static_cast<int32_t>(row * stride);
		mesh.weld_normal(i, i + sides);
	}
	return mesh.bake();
}

Ref<ArrayMesh> doorway_mesh(const cave::RockEdit &edit) {
	const Vector3 radius = edit.size * 0.5f;
	std::vector<Vector2> outline;
	if (edit.doorway_form == cave::ROUND) {
		for (int i = 0; i < 32; ++i) {
			const float angle = TAU * i / 32;
			outline.emplace_back(radius.x * std::cos(angle), radius.y * std::sin(angle));
		}
	} else {
		outline.emplace_back(-radius.x, -radius.y);
		outline.emplace_back(radius.x, -radius.y);
		if (edit.doorway_form == cave::SQUARE) {
			outline.emplace_back(radius.x, radius.y);
			outline.emplace_back(-radius.x, radius.y);
		} else {
			const float rise = edit.arch_rise > 0.0f ? std::min(edit.arch_rise, edit.size.y) : std::min(radius.x, radius.y);
			const float spring = radius.y - rise;
			for (int i = 0; i <= 16; ++i) {
				const float angle = PI * i / 16;
				const Vector2 point(radius.x * std::cos(angle), spring + rise * std::sin(angle));
				if (!outline.back().is_equal_approx(point)) {
					outline.push_back(point);
				}
			}
			if (outline.back().is_equal_approx(outline.front())) {
				outline.pop_back();
			}
		}
	}

	MeshData mesh;
	for (float depth : {-radius.z, radius.z}) {
		const int32_t center = mesh.vertex(Vector3(0, 0, depth), Vector2(0.5f, 0.5f));
		for (const Vector2 &point : outline) {
			mesh.vertex(Vector3(point.x, point.y, depth), Vector2(point.x / edit.size.x + 0.5f, 0.5f - point.y / edit.size.y));
		}
		for (size_t i = 0; i < outline.size(); ++i) {
			mesh.face(center, center + 1 + static_cast<int32_t>(i),
					center + 1 + static_cast<int32_t>((i + 1) % outline.size()), Vector3());
		}
	}
	for (size_t i = 0; i < outline.size(); ++i) {
		const Vector2 a = outline[i];
		const Vector2 b = outline[(i + 1) % outline.size()];
		const int32_t start = mesh.vertex(Vector3(a.x, a.y, -radius.z), Vector2(0, 0));
		mesh.vertex(Vector3(b.x, b.y, -radius.z), Vector2(1, 0));
		mesh.vertex(Vector3(a.x, a.y, radius.z), Vector2(0, 1));
		mesh.vertex(Vector3(b.x, b.y, radius.z), Vector2(1, 1));
		mesh.face(start, start + 1, start + 2, Vector3());
		mesh.face(start + 1, start + 3, start + 2, Vector3());
	}
	return mesh.bake();
}

Ref<Material> default_boulder_material() {
	auto *loader = ResourceLoader::get_singleton();
	auto load_texture = [loader](const char *path) -> Ref<Texture2D> {
		if (loader->exists(path, "Texture2D")) {
			return loader->load(path, "Texture2D");
		}
		return Ref<Texture2D>();
	};
	const auto albedo = load_texture("res://world/caves/textures/bedrock_color.jpg");
	const auto normal = load_texture("res://world/caves/textures/bedrock_normal.png");

	Ref<StandardMaterial3D> stone;
	stone.instantiate();
	stone->set_albedo(albedo.is_valid() ? Color(1, 1, 1) : Color(0.40f, 0.44f, 0.43f));
	stone->set_roughness(0.91f);
	stone->set_specular(0.35f);
	stone->set_flag(BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR, true);
	stone->set_flag(BaseMaterial3D::FLAG_UV1_USE_WORLD_TRIPLANAR, true);
	stone->set_flag(BaseMaterial3D::FLAG_USE_TEXTURE_REPEAT, true);
	stone->set_uv1_scale(Vector3(0.48f, 0.48f, 0.48f));
	stone->set_uv1_triplanar_blend_sharpness(4.0f);
	stone->set_texture_filter(BaseMaterial3D::TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC);
	if (albedo.is_valid()) {
		stone->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, albedo);
	}
	if (normal.is_valid()) {
		stone->set_feature(BaseMaterial3D::FEATURE_NORMAL_MAPPING, true);
		stone->set_texture(BaseMaterial3D::TEXTURE_NORMAL, normal);
		stone->set_normal_scale(0.8f);
	}
	return stone;
}

} // namespace

void CaveSculpt::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_operation", "operation"), &CaveSculpt::set_operation);
	ClassDB::bind_method(D_METHOD("get_operation"), &CaveSculpt::get_operation);
	ClassDB::bind_method(D_METHOD("set_shape", "shape"), &CaveSculpt::set_shape);
	ClassDB::bind_method(D_METHOD("get_shape"), &CaveSculpt::get_shape);
	ClassDB::bind_method(D_METHOD("set_size", "size"), &CaveSculpt::set_size);
	ClassDB::bind_method(D_METHOD("get_size"), &CaveSculpt::get_size);
	ClassDB::bind_method(D_METHOD("set_falloff", "falloff"), &CaveSculpt::set_falloff);
	ClassDB::bind_method(D_METHOD("get_falloff"), &CaveSculpt::get_falloff);
	ClassDB::bind_method(D_METHOD("set_pillar_profile", "profile"), &CaveSculpt::set_pillar_profile);
	ClassDB::bind_method(D_METHOD("get_pillar_profile"), &CaveSculpt::get_pillar_profile);
	ClassDB::bind_method(D_METHOD("set_waist", "waist"), &CaveSculpt::set_waist);
	ClassDB::bind_method(D_METHOD("get_waist"), &CaveSculpt::get_waist);
	ClassDB::bind_method(D_METHOD("set_lean", "lean"), &CaveSculpt::set_lean);
	ClassDB::bind_method(D_METHOD("get_lean"), &CaveSculpt::get_lean);
	ClassDB::bind_method(D_METHOD("set_doorway_form", "form"), &CaveSculpt::set_doorway_form);
	ClassDB::bind_method(D_METHOD("get_doorway_form"), &CaveSculpt::get_doorway_form);
	ClassDB::bind_method(D_METHOD("set_arch_rise", "rise"), &CaveSculpt::set_arch_rise);
	ClassDB::bind_method(D_METHOD("get_arch_rise"), &CaveSculpt::get_arch_rise);
	ClassDB::bind_method(D_METHOD("set_boulder_resolution", "resolution"), &CaveSculpt::set_boulder_resolution);
	ClassDB::bind_method(D_METHOD("get_boulder_resolution"), &CaveSculpt::get_boulder_resolution);
	ClassDB::bind_method(D_METHOD("set_boulder_positive", "scales"), &CaveSculpt::set_boulder_positive);
	ClassDB::bind_method(D_METHOD("get_boulder_positive"), &CaveSculpt::get_boulder_positive);
	ClassDB::bind_method(D_METHOD("set_boulder_negative", "scales"), &CaveSculpt::set_boulder_negative);
	ClassDB::bind_method(D_METHOD("get_boulder_negative"), &CaveSculpt::get_boulder_negative);
	ClassDB::bind_method(D_METHOD("get_boulder_handle_position", "axis", "positive"), &CaveSculpt::get_boulder_handle_position);
	ClassDB::bind_method(D_METHOD("get_boulder_surface_position", "direction"), &CaveSculpt::get_boulder_surface_position);
	ClassDB::bind_method(D_METHOD("get_pillar_handle_position", "station", "radial"), &CaveSculpt::get_pillar_handle_position);
	ClassDB::bind_method(D_METHOD("set_roughness", "roughness"), &CaveSculpt::set_roughness);
	ClassDB::bind_method(D_METHOD("get_roughness"), &CaveSculpt::get_roughness);
	ClassDB::bind_method(D_METHOD("set_material", "material"), &CaveSculpt::set_material);
	ClassDB::bind_method(D_METHOD("get_material"), &CaveSculpt::get_material);
	ClassDB::bind_method(D_METHOD("set_blend_with_cave", "enabled"), &CaveSculpt::set_blend_with_cave);
	ClassDB::bind_method(D_METHOD("get_blend_with_cave"), &CaveSculpt::get_blend_with_cave);
	ClassDB::bind_method(D_METHOD("affects_cave"), &CaveSculpt::affects_cave);
	ClassDB::bind_method(D_METHOD("get_preview_mesh"), &CaveSculpt::get_preview_mesh);
	ClassDB::bind_method(D_METHOD("get_boulder_mesh"), &CaveSculpt::get_boulder_mesh);
	ClassDB::bind_method(D_METHOD("_refresh_boulder"), &CaveSculpt::_refresh_boulder);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "shape", PROPERTY_HINT_ENUM, "Ellipsoid,Pillar,Boulder,Doorway"), "set_shape", "get_shape");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "operation", PROPERTY_HINT_ENUM, "Carve,Add Rock"), "set_operation", "get_operation");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "size", PROPERTY_HINT_RANGE, "0.4,24.0,0.05,suffix:m"), "set_size", "get_size");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "falloff", PROPERTY_HINT_RANGE, "0.0,1.5,0.01,suffix:m"), "set_falloff", "get_falloff");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "material", PROPERTY_HINT_RESOURCE_TYPE, "Material"), "set_material", "get_material");
	ADD_GROUP("Pillar", "");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_VECTOR2_ARRAY, "pillar_profile"), "set_pillar_profile", "get_pillar_profile");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "waist", PROPERTY_HINT_RANGE, "0.35,1.0,0.01"), "set_waist", "get_waist");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "lean", PROPERTY_HINT_RANGE, "-4.0,4.0,0.05,suffix:m"), "set_lean", "get_lean");
	ADD_GROUP("Doorway", "");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "doorway_form", PROPERTY_HINT_ENUM, "Arch,Square,Round"), "set_doorway_form", "get_doorway_form");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "arch_rise", PROPERTY_HINT_RANGE, "0.0,24.0,0.05,suffix:m"), "set_arch_rise", "get_arch_rise");
	ADD_GROUP("Boulder", "");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "boulder_resolution", PROPERTY_HINT_RANGE, "8,64,1"), "set_boulder_resolution", "get_boulder_resolution");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "boulder_positive", PROPERTY_HINT_RANGE, "0.25,3.0,0.01"), "set_boulder_positive", "get_boulder_positive");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "boulder_negative", PROPERTY_HINT_RANGE, "0.25,3.0,0.01"), "set_boulder_negative", "get_boulder_negative");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "roughness", PROPERTY_HINT_RANGE, "0.0,2.0,0.05"), "set_roughness", "get_roughness");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "blend_with_cave"), "set_blend_with_cave", "get_blend_with_cave");

	BIND_ENUM_CONSTANT(CARVE);
	BIND_ENUM_CONSTANT(ADD_ROCK);
	BIND_ENUM_CONSTANT(ELLIPSOID);
	BIND_ENUM_CONSTANT(PILLAR);
	BIND_ENUM_CONSTANT(BOULDER);
	BIND_ENUM_CONSTANT(DOORWAY);
	BIND_ENUM_CONSTANT(ARCH);
	BIND_ENUM_CONSTANT(SQUARE);
	BIND_ENUM_CONSTANT(ROUND);
	ADD_SIGNAL(MethodInfo("sculpt_changed"));
}

void CaveSculpt::_validate_property(PropertyInfo &property) const {
	const String name = property.name;
	if (property.usage & PROPERTY_USAGE_GROUP) {
		// Drop unused headings before the Inspector creates their sections.
		if ((name == "Pillar" && shape != PILLAR) || (name == "Doorway" && shape != DOORWAY) ||
				(name == "Boulder" && shape != BOULDER)) {
			property.usage = PROPERTY_USAGE_NONE;
		}
		return;
	}
	if (!(property.usage & PROPERTY_USAGE_EDITOR)) {
		return;
	}

	bool visible = true;
	if (name == "pillar_profile" || name == "lean") {
		visible = shape == PILLAR;
	} else if (name == "waist") {
		visible = shape == PILLAR && pillar_profile.is_empty();
	} else if (name == "doorway_form") {
		visible = shape == DOORWAY;
	} else if (name == "arch_rise") {
		visible = shape == DOORWAY && doorway_form == ARCH;
	} else if (name == "boulder_resolution") {
		visible = shape == BOULDER && !blend_with_cave;
	} else if (name == "roughness" || name == "blend_with_cave" || name == "boulder_positive" || name == "boulder_negative") {
		visible = shape == BOULDER;
	} else if (name == "falloff") {
		visible = shape != BOULDER || blend_with_cave;
	} else if (name == "operation") {
		visible = shape == ELLIPSOID;
	}
	if (!visible) {
		// Keep the authored settings when switching shapes or saving the scene.
		property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

void CaveSculpt::_notification(int what) {
	if (what == NOTIFICATION_READY) {
		set_notify_transform(true);
		changed(false);
	} else if (what == NOTIFICATION_TRANSFORM_CHANGED && is_node_ready()) {
		emit_signal("sculpt_changed");
	}
}

void CaveSculpt::changed(bool geometry) {
	if (geometry) {
		preview_mesh.unref();
		collision_cache.unref();
	}
	if (!is_inside_tree()) {
		return;
	}
	if (!refresh_pending) {
		refresh_pending = true;
		call_deferred("_refresh_boulder");
	}
	update_gizmos();
	emit_signal("sculpt_changed");
}

void CaveSculpt::_refresh_boulder() {
	refresh_pending = false;
	if (!is_inside_tree()) {
		return;
	}
	if (shape != BOULDER || blend_with_cave) {
		clear_boulder();
		return;
	}
	const Ref<ArrayMesh> mesh = get_boulder_mesh();
	if (!visible_boulder) {
		visible_boulder = memnew(MeshInstance3D);
		visible_boulder->set_name("BoulderMesh");
		add_child(visible_boulder, false, Node::INTERNAL_MODE_BACK);
	}
	visible_boulder->set_material_override(get_boulder_material());
	if (visible_boulder->get_mesh().ptr() != mesh.ptr()) {
		visible_boulder->set_mesh(mesh);
	}

	if (!Engine::get_singleton()->is_editor_hint()) {
		if (!boulder_body) {
			boulder_body = memnew(StaticBody3D);
			boulder_body->set_name("BoulderBody");
			add_child(boulder_body, false, Node::INTERNAL_MODE_BACK);
			boulder_collision = memnew(CollisionShape3D);
			boulder_body->add_child(boulder_collision, false, Node::INTERNAL_MODE_BACK);
		}
		if (collision_cache.is_null()) {
			collision_cache = mesh->create_trimesh_shape();
		}
		if (boulder_collision->get_shape().ptr() != collision_cache.ptr()) {
			boulder_collision->set_shape(collision_cache);
		}
	}
}

void CaveSculpt::clear_boulder() {
	if (visible_boulder) {
		remove_child(visible_boulder);
		visible_boulder->queue_free();
		visible_boulder = nullptr;
	}
	if (boulder_body) {
		remove_child(boulder_body);
		boulder_body->queue_free();
		boulder_body = nullptr;
		boulder_collision = nullptr;
	}
}

Ref<Material> CaveSculpt::get_boulder_material() {
	if (material.is_valid()) {
		return material;
	}
	if (fallback_material.is_null()) {
		fallback_material = default_boulder_material();
	}
	return fallback_material;
}

void CaveSculpt::set_operation(int value) {
	const int next = shape_operation(shape, std::clamp(value, static_cast<int>(CARVE), static_cast<int>(ADD_ROCK)));
	if (operation == next) {
		return;
	}
	operation = next;
	notify_property_list_changed();
	changed(false);
}
int CaveSculpt::get_operation() const { return operation; }

void CaveSculpt::set_shape(int value) {
	const int next = std::clamp(value, static_cast<int>(ELLIPSOID), static_cast<int>(DOORWAY));
	if (shape == next) {
		return;
	}
	shape = next;
	operation = shape_operation(shape, operation);
	notify_property_list_changed();
	changed(true);
}
int CaveSculpt::get_shape() const { return shape; }

void CaveSculpt::set_size(Vector3 value) {
	if (!value.is_finite()) {
		return;
	}
	value = value.clampf(MIN_SIZE, MAX_SIZE);
	if (size == value) {
		return;
	}
	size = value;
	changed(true);
}
Vector3 CaveSculpt::get_size() const { return size; }

void CaveSculpt::set_falloff(float value) {
	if (!std::isfinite(value)) {
		return;
	}
	value = std::clamp(value, 0.0f, 1.5f);
	if (falloff == value) {
		return;
	}
	falloff = value;
	changed(false);
}
float CaveSculpt::get_falloff() const { return falloff; }

void CaveSculpt::set_pillar_profile(const PackedVector2Array &value) {
	const bool toggled = pillar_profile.is_empty() != value.is_empty();
	pillar_profile = value;
	if (toggled) {
		notify_property_list_changed();
	}
	changed(true);
}
PackedVector2Array CaveSculpt::get_pillar_profile() const { return pillar_profile; }

void CaveSculpt::set_waist(float value) {
	if (!std::isfinite(value)) {
		return;
	}
	value = std::clamp(value, 0.35f, 1.0f);
	if (waist == value) {
		return;
	}
	waist = value;
	changed(true);
}
float CaveSculpt::get_waist() const { return waist; }

void CaveSculpt::set_lean(Vector2 value) {
	if (!value.is_finite()) {
		return;
	}
	value = value.limit_length(4.0f);
	if (lean == value) {
		return;
	}
	lean = value;
	changed(true);
}
Vector2 CaveSculpt::get_lean() const { return lean; }

void CaveSculpt::set_doorway_form(int value) {
	const int next = std::clamp(value, static_cast<int>(ARCH), static_cast<int>(ROUND));
	if (doorway_form == next) {
		return;
	}
	doorway_form = next;
	notify_property_list_changed();
	changed(true);
}
int CaveSculpt::get_doorway_form() const { return doorway_form; }

void CaveSculpt::set_arch_rise(float value) {
	if (!std::isfinite(value)) {
		return;
	}
	value = std::clamp(value, 0.0f, MAX_SIZE);
	if (arch_rise == value) {
		return;
	}
	arch_rise = value;
	changed(true);
}
float CaveSculpt::get_arch_rise() const { return arch_rise; }

void CaveSculpt::set_boulder_resolution(int value) {
	const int next = std::clamp(value, 8, 64);
	if (boulder_resolution == next) {
		return;
	}
	boulder_resolution = next;
	changed(true);
}
int CaveSculpt::get_boulder_resolution() const { return boulder_resolution; }

void CaveSculpt::set_boulder_positive(const Vector3 &value) {
	if (!value.is_finite()) {
		return;
	}
	const Vector3 scales = value.clampf(cave::MIN_BOULDER_SIDE_SCALE, cave::MAX_BOULDER_SIDE_SCALE);
	if (boulder_positive != scales) {
		boulder_positive = scales;
		changed(true);
	}
}

Vector3 CaveSculpt::get_boulder_positive() const { return boulder_positive; }

void CaveSculpt::set_boulder_negative(const Vector3 &value) {
	if (!value.is_finite()) {
		return;
	}
	const Vector3 scales = value.clampf(cave::MIN_BOULDER_SIDE_SCALE, cave::MAX_BOULDER_SIDE_SCALE);
	if (boulder_negative != scales) {
		boulder_negative = scales;
		changed(true);
	}
}

Vector3 CaveSculpt::get_boulder_negative() const { return boulder_negative; }

Vector3 CaveSculpt::get_boulder_handle_position(int axis, bool positive) const {
	if (axis < 0 || axis > 2) {
		return Vector3();
	}
	Vector3 direction;
	direction[axis] = positive ? 1.0f : -1.0f;
	return get_boulder_surface_position(direction);
}

Vector3 CaveSculpt::get_boulder_surface_position(const Vector3 &direction) const {
	if (!direction.is_finite() || direction.is_zero_approx()) {
		return Vector3();
	}
	const Vector3 point = boulder_vertex(direction.normalized(), size * 0.5f, roughness);
	return scale_boulder_sides(point, boulder_positive, boulder_negative);
}

Vector3 CaveSculpt::get_pillar_handle_position(float station, const Vector3 &radial) const {
	if (!std::isfinite(station) || !radial.is_finite()) {
		return Vector3();
	}
	const cave::RockEdit edit = get_rock_edit(Transform3D());
	const float progress = std::clamp(station, 0.0f, 1.0f);
	const Vector3 center = Vector3(edit.lean.x, edit.size.y, edit.lean.y) * (progress - 0.5f);
	const float angle = std::atan2(radial.z, radial.x);
	return pillar_profile_vertex(center, edit.size * 0.5f,
			radius_multiplier(edit.profile, progress, edit.waist), 2.0f * progress - 1.0f, angle);
}

void CaveSculpt::set_roughness(float value) {
	if (!std::isfinite(value)) {
		return;
	}
	value = std::clamp(value, 0.0f, 2.0f);
	if (roughness == value) {
		return;
	}
	roughness = value;
	changed(true);
}
float CaveSculpt::get_roughness() const { return roughness; }

void CaveSculpt::set_material(const Ref<Material> &value) {
	if (material == value) {
		return;
	}
	material = value;
	changed(false);
}
Ref<Material> CaveSculpt::get_material() const { return material; }

void CaveSculpt::set_blend_with_cave(bool value) {
	if (blend_with_cave == value) {
		return;
	}
	blend_with_cave = value;
	notify_property_list_changed();
	changed(false);
}
bool CaveSculpt::get_blend_with_cave() const { return blend_with_cave; }

bool CaveSculpt::affects_cave() const {
	return shape != BOULDER || blend_with_cave;
}

std::vector<Vector2> CaveSculpt::sanitized_profile() const {
	std::vector<Vector2> keys;
	for (int64_t i = 0; i < pillar_profile.size(); ++i) {
		const Vector2 point = pillar_profile[i];
		if (point.is_finite()) {
			keys.emplace_back(std::clamp(point.x, 0.0f, 1.0f), std::clamp(point.y, MIN_PROFILE_RADIUS, MAX_PROFILE_RADIUS));
		}
	}
	std::stable_sort(keys.begin(), keys.end(), [](const Vector2 &a, const Vector2 &b) { return a.x < b.x; });
	std::vector<Vector2> profile;
	for (const Vector2 &key : keys) {
		if (!profile.empty() && profile.back().x == key.x) {
			profile.back() = key;
		} else {
			profile.push_back(key);
		}
	}
	return profile;
}

cave::RockEdit CaveSculpt::get_rock_edit(const Transform3D &cave_from_sculpt) const {
	cave::RockEdit edit;
	edit.operation = operation;
	edit.shape = shape;
	edit.position = cave_from_sculpt.origin;
	const Basis &basis = cave_from_sculpt.basis;
	const Vector3 right = basis.get_column(0);
	const Vector3 up = basis.get_column(1);
	const Vector3 forward = basis.get_column(2);
	const Vector3 scale(right.length(), up.length(), forward.length());
	edit.size = (size * scale).clampf(MIN_SIZE, MAX_SIZE);
	edit.use_orientation = true;
	if (basis.is_finite() && std::abs(basis.determinant()) > 1e-9f) {
		edit.local_from_cave = basis.orthonormalized().transposed();
	}
	edit.blend = falloff;
	edit.yaw = std::hypot(forward.x, forward.z) > 1e-5f
			? std::atan2(forward.x, forward.z)
			: std::atan2(-right.z, right.x);
	edit.doorway_form = doorway_form;
	edit.arch_rise = arch_rise * scale.y;
	edit.resolution = boulder_resolution;
	edit.roughness = roughness;
	edit.boulder_positive = boulder_positive;
	edit.boulder_negative = boulder_negative;
	if (shape == PILLAR) {
		const Vector2 local_lean = lean.limit_length(std::min(4.0f, size.y * 0.75f));
		edit.lean = Vector2(local_lean.x * edit.size.x / size.x, local_lean.y * edit.size.z / size.z);
		edit.waist = waist;
		edit.profile = sanitized_profile();
	}
	return edit;
}

Ref<ArrayMesh> CaveSculpt::get_preview_mesh() {
	if (preview_mesh.is_valid()) {
		return preview_mesh;
	}
	switch (shape) {
		case PILLAR:
			preview_mesh = pillar_mesh(get_rock_edit(Transform3D()));
			break;
		case BOULDER:
			preview_mesh = rounded_mesh(size, boulder_resolution, true, roughness, boulder_positive, boulder_negative);
			break;
		case DOORWAY:
			preview_mesh = doorway_mesh(get_rock_edit(Transform3D()));
			break;
		default:
			preview_mesh = rounded_mesh(size, 12, false, 0.0f);
			break;
	}
	return preview_mesh;
}

Ref<ArrayMesh> CaveSculpt::get_boulder_mesh() {
	return shape == BOULDER ? get_preview_mesh() : Ref<ArrayMesh>();
}


} // namespace godot

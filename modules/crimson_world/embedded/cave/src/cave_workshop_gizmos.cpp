#include "cave_workshop_gizmos.h"

#include "cave_workshop.h"
#include "cave_workshop_brush.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_selection.hpp>
#include <godot_cpp/classes/editor_undo_redo_manager.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/undo_redo.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace godot {
namespace {

constexpr int WIDTH_NEGATIVE = 0, WIDTH_POSITIVE = 1, HEIGHT = 2;
constexpr int PROFILE_START = 3, PROFILE_GRIPS = 3;
constexpr int PROFILE_WIDTH = 0, PROFILE_DEPTH = 1, PROFILE_CENTER = 2;
constexpr int STATION_START = 1024;
constexpr real_t TAU = 6.28318530718;
const Vector3 UP(0, 1, 0), X(1, 0, 0), Z(0, 0, 1);

enum class GripSymbol { HORIZONTAL, VERTICAL, DIAMOND, SQUARE, DOT };

struct Grip {
	Vector3 at;
	Vector3 from;
	Vector3 axis;
	const char *material;
	double units_per_metre = 1.0;
};

void line(PackedVector3Array &vertices, const Vector3 &from, const Vector3 &to) {
	if (!from.is_equal_approx(to)) {
		vertices.push_back(from);
		vertices.push_back(to);
	}
}

Ref<ImageTexture> marker_texture(bool diamond) {
	constexpr int size = 24;
	const auto image = Image::create_empty(size, size, false, Image::FORMAT_RGBA8);
	for (int y = 0; y < size; ++y) {
		for (int x = 0; x < size; ++x) {
			const float dx = std::abs(x + 0.5f - size * 0.5f);
			const float dy = std::abs(y + 0.5f - size * 0.5f);
			const float distance = diamond ? (dx + dy) * 0.85f : std::hypot(dx, dy);
			const float alpha = std::clamp(10.5f - distance, 0.0f, 1.0f);
			const float fill = 1.0f - std::clamp(distance - 8.5f, 0.0f, 1.0f);
			const float tone = 0.17f + 0.83f * fill;
			image->set_pixel(x, y, Color(tone, tone, tone, alpha));
		}
	}
	return ImageTexture::create_from_image(image);
}

Ref<ImageTexture> grip_texture(GripSymbol symbol) {
	constexpr int size = 21;
	const auto image = Image::create_empty(size, size, false, Image::FORMAT_RGBA8);
	for (int y = 0; y < size; ++y) {
		for (int x = 0; x < size; ++x) {
			const float dx = std::abs(float(x - size / 2));
			const float dy = std::abs(float(y - size / 2));
			float distance = 0;
			switch (symbol) {
				case GripSymbol::HORIZONTAL: distance = std::hypot(std::max(dx - 4.0f, 0.0f), dy) / 3.6f; break;
				case GripSymbol::VERTICAL: distance = std::hypot(dx, std::max(dy - 4.0f, 0.0f)) / 3.6f; break;
				case GripSymbol::DIAMOND: distance = (dx + dy) / 7.2f; break;
				case GripSymbol::SQUARE: distance = std::max(dx, dy) / 4.9f; break;
				case GripSymbol::DOT: distance = std::hypot(dx, dy) / 4.2f; break;
			}
			const float alpha = std::clamp((1.16f - distance) * 5.0f, 0.0f, 1.0f);
			const float tone = 1.0f - 0.8f * std::clamp((distance - 0.80f) * 5.0f, 0.0f, 1.0f);
			image->set_pixel(x, y, Color(tone, tone, tone, alpha));
		}
	}
	return ImageTexture::create_from_image(image);
}

Vector3 horizontal(Vector3 direction) {
	direction.y = 0;
	return direction.normalized();
}

std::pair<Vector3, Vector3> point_axes(const CaveWorkshopPoint &point) {
	Transform3D workshop;
	for (const Node *parent = point.get_parent(); parent; parent = parent->get_parent()) {
		if (const auto *cave = Object::cast_to<CaveWorkshop>(parent)) {
			workshop = cave->get_global_transform();
			break;
		}
	}
	const Basis point_basis = point.get_global_basis();
	if (std::abs(workshop.basis.determinant()) < 1e-8 || std::abs(point_basis.determinant()) < 1e-8) {
		return {X, UP};
	}
	const Transform3D workshop_from_world = workshop.affine_inverse();
	Vector3 incoming, outgoing;
	const Vector3 at = workshop_from_world.xform(point.get_global_position());
	if (!point.get_previous().is_empty()) {
		if (const auto *previous = Object::cast_to<CaveWorkshopPoint>(point.get_node_or_null(point.get_previous()))) {
			incoming = horizontal(at - workshop_from_world.xform(previous->get_global_position()));
		}
	}
	if (const Node *parent = point.get_parent()) {
		for (int i = 0; i < parent->get_child_count(); ++i) {
			const auto *next = Object::cast_to<CaveWorkshopPoint>(parent->get_child(i));
			if (next && !next->get_previous().is_empty() && next->get_node_or_null(next->get_previous()) == &point) {
				outgoing = horizontal(workshop_from_world.xform(next->get_global_position()) - at);
				if (!outgoing.is_zero_approx()) {
					break;
				}
			}
		}
	}
	Vector3 forward = (incoming + outgoing).normalized();
	if (forward.is_zero_approx()) {
		forward = incoming.is_zero_approx() ? -Z : incoming;
	}
	const Basis local = point_basis.inverse() * workshop.basis;
	return { local.xform(forward.cross(UP)), local.xform(UP) };
}

Grip point_grip(const CaveWorkshopPoint &point, int id) {
	const auto [axis, up] = point_axes(point);
	if (id == HEIGHT) {
		// Stand the height handle just outside the arch so it remains distinct from the waypoint.
		const Vector3 top = up * point.get_height();
		const Vector3 anchor = top + axis * 0.22;
		return {anchor, top, up, "height"};
	}
	const Vector3 side = id == WIDTH_NEGATIVE ? -axis : axis;
	const Vector3 at = side * (point.get_width() * 0.5) + up * 0.13;
	return {at, side * (point.get_width() * 0.5), side, "width", 2.0};
}

Vector3 profile_point(const CaveWorkshopBrush &brush, double t, real_t x, real_t z) {
	const Vector2 center = brush.get_profile_center(t);
	const Vector2 radius = brush.get_profile_radii(t);
	return Vector3(center.x + radius.x * x, (t - 0.5) * brush.get_size().y, center.y + radius.y * z);
}

Grip brush_grip(const CaveWorkshopBrush &brush, int id) {
	const Vector3 size = brush.get_size();
	if (id < PROFILE_START) {
		if (id == 1) {
			const Vector3 cap = profile_point(brush, 1.0, 0, 0);
			return {cap + UP * 0.18 + X * 0.22, cap, UP, "height", 2.0};
		}
		const Vector3 axis = id == 0 ? X : Z;
		const Vector3 base = profile_point(brush, 0.0, id == 0 ? 1 : 0, id == 2 ? 1 : 0);
		const Vector3 at = axis * (size[id] * 0.5 + 0.18) - UP * (size.y * 0.5 + 0.18);
		return {at, base, axis, id == 0 ? "width" : "depth", 2.0};
	}
	const PackedVector3Array sections = brush.get_sections();
	const Vector3 section = sections[(id - PROFILE_START) / PROFILE_GRIPS];
	const real_t t = section.x;
	const int kind = (id - PROFILE_START) % PROFILE_GRIPS;
	if (kind == PROFILE_CENTER) {
		const real_t diagonal = brush.get_shape() == CaveWorkshopBrush::BOX ? -1.0 : -0.70710678;
		return {profile_point(brush, t, diagonal, diagonal), profile_point(brush, t, 0, 0),
			Vector3(), "offset"};
	}
	const bool width = kind == PROFILE_WIDTH;
	const Vector2 radii = brush.get_profile_radii(t);
	const double scale = width ? section.y : section.z;
	const double radius = width ? radii.x : radii.y;
	const Vector3 side = profile_point(brush, t, width ? 1 : 0, width ? 0 : 1);
	return {side, profile_point(brush, t, 0, 0), width ? X : Z, width ? "profile_width" : "profile_depth",
		scale / std::max(0.02, radius)};
}

void add_ring(PackedVector3Array &lines, const CaveWorkshopBrush &brush, double t) {
	if (brush.get_shape() == CaveWorkshopBrush::BOX) {
		const std::array<Vector3, 4> corners = {
			profile_point(brush, t, -1, -1), profile_point(brush, t, 1, -1),
			profile_point(brush, t, 1, 1), profile_point(brush, t, -1, 1)
		};
		for (size_t i = 0; i < corners.size(); ++i) {
			line(lines, corners[i], corners[(i + 1) % corners.size()]);
		}
		return;
	}
	constexpr int steps = 32;
	Vector3 previous = profile_point(brush, t, 1, 0);
	for (int i = 1; i <= steps; ++i) {
		const real_t angle = TAU * i / steps;
		const Vector3 next = profile_point(brush, t, std::cos(angle), std::sin(angle));
		line(lines, previous, next);
		previous = next;
	}
}

PackedVector3Array size_outline(const CaveWorkshopBrush &brush) {
	const PackedVector3Array sections = brush.get_sections();
	std::vector<double> levels = {0.0, 1.0};
	PackedVector3Array lines;
	for (int i = 0; i < sections.size(); ++i) {
		levels.push_back(sections[i].x);
	}
	if (brush.get_shape() == CaveWorkshopBrush::SPHERE) {
		for (int i = 1; i < 24; ++i) {
			levels.push_back(double(i) / 24.0);
		}
	} else {
		add_ring(lines, brush, 0.0);
		add_ring(lines, brush, 1.0);
	}
	std::sort(levels.begin(), levels.end());
	levels.erase(std::unique(levels.begin(), levels.end()), levels.end());
	const std::array<Vector2, 4> edges = brush.get_shape() == CaveWorkshopBrush::BOX
		? std::array<Vector2, 4>{{{1, 1}, {-1, 1}, {-1, -1}, {1, -1}}}
		: std::array<Vector2, 4>{{{1, 0}, {-1, 0}, {0, -1}, {0, 1}}};
	for (const Vector2 &edge : edges) {
		for (size_t i = 1; i < levels.size(); ++i) {
			line(lines, profile_point(brush, levels[i - 1], edge.x, edge.y),
				profile_point(brush, levels[i], edge.x, edge.y));
		}
	}
	return lines;
}

bool is_selected(const Node3D *node) {
	const auto *editor = EditorInterface::get_singleton();
	if (!editor || !editor->get_selection()) {
		return false;
	}
	const TypedArray<Node> selected = editor->get_selection()->get_selected_nodes();
	return selected.has(node);
}

StringName handle_property(Node3D *node, int id) {
	if (Object::cast_to<CaveWorkshopPoint>(node) && id >= 0 && id <= HEIGHT) {
		return id == HEIGHT ? StringName("height") : StringName("width");
	}
	const auto *brush = Object::cast_to<CaveWorkshopBrush>(node);
	if (!brush || id < 0) {
		return {};
	}
	if (id < PROFILE_START) {
		return "size";
	}
	if ((id - PROFILE_START) / PROFILE_GRIPS >= brush->get_sections().size()) {
		return {};
	}
	return (id - PROFILE_START) % PROFILE_GRIPS == PROFILE_CENTER ? StringName("centers") : StringName("sections");
}

double axis_distance(const Camera3D &camera, const Transform3D &world, const Vector3 &at,
		const Vector3 &axis, const Vector2 &screen) {
	const Vector3 base = world.xform(at);
	const Vector3 scaled_axis = world.basis.xform(axis);
	const Vector3 ray = camera.project_ray_normal(screen);
	const Vector3 relative = camera.project_ray_origin(screen) - base;
	const real_t dot = ray.dot(scaled_axis);
	const real_t norm_squared = scaled_axis.length_squared();
	const real_t divisor = norm_squared - dot * dot;
	if (divisor > 0.035 * norm_squared) {
		return (relative.dot(scaled_axis) - relative.dot(ray) * dot) / divisor;
	}
	const Vector2 anchor = camera.unproject_position(base);
	const Vector2 projected = camera.unproject_position(base + scaled_axis) - anchor;
	if (projected.length_squared() >= 36.0) {
		return (screen - anchor).dot(projected) / projected.length_squared();
	}
	const Vector3 view_up = camera.get_camera_transform().basis.get_column(1).normalized();
	const double pixels = camera.unproject_position(base + view_up * std::sqrt(norm_squared)).distance_to(anchor);
	return (anchor.y - screen.y) / std::max(12.0, pixels);
}

Vector2 profile_offset(const Camera3D &camera, const Transform3D &world, const Vector3 &at, const Vector2 &screen) {
	const Transform3D local = world.affine_inverse();
	const Vector3 position = local.xform(camera.project_ray_origin(screen));
	const Vector3 direction = local.basis.xform(camera.project_ray_normal(screen));
	const double denominator = direction.normalized().dot(UP);
	if (std::abs(denominator) > 0.12) {
		const Vector3 hit = position + direction * ((at.y - position.y) / direction.y) - at;
		return Vector2(hit.x, hit.z);
	}
	const Vector2 start = camera.unproject_position(world.xform(at));
	const double pixels_x = start.distance_squared_to(camera.unproject_position(world.xform(at + X)));
	const double pixels_z = start.distance_squared_to(camera.unproject_position(world.xform(at + Z)));
	return pixels_x >= pixels_z ? Vector2(axis_distance(camera, world, at, X, screen), 0) :
		Vector2(0, axis_distance(camera, world, at, Z, screen));
}

} // namespace

void CaveWorkshopGizmos::_bind_methods() {}

void CaveWorkshopGizmos::set_authoring_target(Node3D *node) {
	const uint64_t next = node && _has_gizmo(node) ? uint64_t(node->get_instance_id()) : 0;
	if (authoring_target == next) {
		return;
	}
	auto *previous = Object::cast_to<Node3D>(ObjectDB::get_instance(authoring_target));
	authoring_target = next;
	if (previous) {
		previous->update_gizmos();
	}
	if (authoring_target) {
		node->update_gizmos();
	}
}

void CaveWorkshopGizmos::set_brush_mode(CaveWorkshopBrush *brush, BrushMode mode, int preferred_section) {
	const uint64_t instance = brush ? brush->get_instance_id() : 0;
	int section = instance == brush_instance ? active_section : -1;
	if (brush && mode == PROFILE) {
		const int count = int(brush->get_sections().size());
		if (count > 0) {
			section = std::clamp(preferred_section >= 0 ? preferred_section :
					(section >= 0 ? section : count / 2), 0, count - 1);
		} else {
			section = -1;
		}
	}
	if (instance == brush_instance && mode == brush_mode && section == active_section) {
		return;
	}
	auto *previous = Object::cast_to<CaveWorkshopBrush>(ObjectDB::get_instance(brush_instance));
	brush_instance = instance;
	brush_mode = mode;
	active_section = section;
	if (previous && previous != brush) {
		previous->update_gizmos();
	}
	if (brush) {
		brush->update_gizmos();
	}
}

String CaveWorkshopGizmos::_get_gizmo_name() const {
	return "Cave Workshop";
}

bool CaveWorkshopGizmos::_has_gizmo(Node3D *node) const {
	return Object::cast_to<CaveWorkshopPoint>(node) || Object::cast_to<CaveWorkshopBrush>(node);
}

void CaveWorkshopGizmos::_prepare_materials() {
	if (materials_ready) {
		return;
	}
	materials_ready = true;
	const auto dot = marker_texture(false);
	const auto diamond = marker_texture(true);
	create_icon_material("point", dot, false, Color(0.93, 0.95, 1.0));
	create_icon_material("point_selected", dot, true, Color(1.0, 0.54, 0.22));
	create_icon_material("cutter", diamond, false, Color(1.0, 0.68, 0.52));
	create_icon_material("adder", diamond, false, Color(0.57, 0.95, 0.77));
	create_material("cross_section", Color(1.0, 0.65, 0.39, 0.54), false, true);
	create_material("cutter_outline", Color(1.0, 0.67, 0.50, 0.42), false, true);
	create_material("adder_outline", Color(0.51, 0.94, 0.70, 0.42), false, true);
	create_material("active_ring", Color(0.78, 0.94, 1.0, 0.80), false, true);
	create_material("grip_rail", Color(0.90, 0.92, 1.0, 0.31), false, true);
	const auto prepare_grip = [this](const String &name, const Color &tint, GripSymbol symbol) {
		create_handle_material(name, false, grip_texture(symbol));
		get_material(name)->set_albedo(tint);
	};
	prepare_grip("width", Color(1.0, 0.57, 0.44), GripSymbol::HORIZONTAL);
	prepare_grip("height", Color(1.0, 0.86, 0.43), GripSymbol::VERTICAL);
	prepare_grip("depth", Color(0.49, 0.81, 1.0), GripSymbol::DIAMOND);
	prepare_grip("profile_width", Color(1.0, 0.57, 0.44), GripSymbol::HORIZONTAL);
	prepare_grip("profile_depth", Color(0.49, 0.81, 1.0), GripSymbol::DIAMOND);
	prepare_grip("offset", Color(0.50, 0.95, 0.69), GripSymbol::SQUARE);
	prepare_grip("station", Color(0.71, 0.76, 0.83), GripSymbol::DOT);
	prepare_grip("station_active", Color(1.0, 0.83, 0.39), GripSymbol::DOT);
}

void CaveWorkshopGizmos::_redraw(const Ref<EditorNode3DGizmo> &gizmo) {
	gizmo->clear();
	_prepare_materials();
	Node3D *node = gizmo->get_node_3d();
	const bool selected = is_selected(node);
	const bool editing = selected && node->get_instance_id() == authoring_target;
	PackedVector3Array leaders;
	const auto add_grip = [&](int id, const Grip &grip) {
		PackedVector3Array position;
		position.push_back(grip.at);
		PackedInt32Array index;
		index.push_back(id);
		gizmo->add_handles(position, get_material(grip.material, gizmo), index);
		line(leaders, grip.from, grip.at);
	};
	if (auto *point = Object::cast_to<CaveWorkshopPoint>(node)) {
		gizmo->add_unscaled_billboard(get_material(selected ? "point_selected" : "point", gizmo), 0.011);
		if (!editing) {
			return;
		}
		const auto [axis, up] = point_axes(*point);
		const double width = point->get_width() * 0.5;
		const double height = point->get_height();
		PackedVector3Array outline;
		Vector3 previous = axis * width;
		for (int i = 1; i <= 24; ++i) {
			const real_t radians = TAU * i / 48.0;
			const Vector3 next = axis * (width * std::cos(radians)) + up * (height * std::sin(radians));
			line(outline, previous, next);
			previous = next;
		}
		line(outline, -axis * width, axis * width);
		gizmo->add_lines(outline, get_material("cross_section", gizmo));
		for (const int id : {WIDTH_NEGATIVE, WIDTH_POSITIVE, HEIGHT}) {
			add_grip(id, point_grip(*point, id));
		}
	} else if (auto *brush = Object::cast_to<CaveWorkshopBrush>(node)) {
		gizmo->add_unscaled_billboard(get_material(brush->is_cutter() ? "cutter" : "adder", gizmo), 0.013);
		if (!editing || brush->get_instance_id() != brush_instance || brush_mode == TRANSFORM) {
			return;
		}
		if (brush_mode == SIZE) {
			gizmo->add_lines(size_outline(*brush),
					get_material(brush->is_cutter() ? "cutter_outline" : "adder_outline", gizmo));
			for (int id = 0; id < PROFILE_START; ++id) {
				add_grip(id, brush_grip(*brush, id));
			}
		} else {
			const PackedVector3Array sections = brush->get_sections();
			const int count = int(sections.size());
			if (count == 0) {
				active_section = -1;
				return;
			}
			active_section = std::clamp(active_section >= 0 ? active_section : count / 2, 0, count - 1);
			const Vector3 size = brush->get_size();
			real_t rail_x = -size.x * 0.5;
			for (int i = 0; i < count; ++i) {
				const real_t station = sections[i].x;
				rail_x = std::min(rail_x, profile_point(*brush, station, -1, 0).x);
			}
			rail_x -= std::clamp(size.x * 0.14f, real_t(0.26), real_t(0.62));
			const auto rail_station = [&](int i) {
				return Vector3(rail_x, (sections[i].x - 0.5f) * size.y, 0);
			};
			line(leaders, rail_station(0), rail_station(count - 1));
			for (int i = 0; i < count; ++i) {
				const Vector3 at = rail_station(i);
				add_grip(STATION_START + i, {at, at, Vector3(), i == active_section ? "station_active" : "station"});
			}
			const real_t station = sections[active_section].x;
			PackedVector3Array ring;
			add_ring(ring, *brush, station);
			gizmo->add_lines(ring, get_material("active_ring", gizmo));
			line(leaders, rail_station(active_section), profile_point(*brush, station, -1, 0));
			for (int kind = 0; kind < PROFILE_GRIPS; ++kind) {
				const int id = PROFILE_START + active_section * PROFILE_GRIPS + kind;
				add_grip(id, brush_grip(*brush, id));
			}
		}
	}
	gizmo->add_lines(leaders, get_material("grip_rail", gizmo));
}

String CaveWorkshopGizmos::_get_handle_name(const Ref<EditorNode3DGizmo> &gizmo, int32_t id, bool) const {
	if (Object::cast_to<CaveWorkshopPoint>(gizmo->get_node_3d())) {
		return id == HEIGHT ? "Passage Height" : "Passage Width";
	}
	if (id >= STATION_START) {
		return String("Select Section ") + String::num_int64(1 + id - STATION_START);
	}
	switch (id) {
		case 0: return "Brush Width";
		case 1: return "Brush Height";
		case 2: return "Brush Depth";
		default: break;
	}
	const char *label = (id - PROFILE_START) % PROFILE_GRIPS == PROFILE_WIDTH ? " Width" :
		(id - PROFILE_START) % PROFILE_GRIPS == PROFILE_DEPTH ? " Depth" : " Offset";
	return String("Section ") + String::num_int64(1 + (id - PROFILE_START) / PROFILE_GRIPS) + label;
}

Variant CaveWorkshopGizmos::_get_handle_value(const Ref<EditorNode3DGizmo> &gizmo, int32_t id, bool) const {
	Node3D *node = gizmo->get_node_3d();
	if (id >= STATION_START) {
		return id - STATION_START + 1;
	}
	if (const StringName property = handle_property(node, id); !property.is_empty()) {
		return node->get(property);
	}
	return {};
}

void CaveWorkshopGizmos::_begin_handle_action(const Ref<EditorNode3DGizmo> &gizmo, int32_t id, bool) {
	drag = {};
	Node3D *node = gizmo->get_node_3d();
	if (!node || node->get_instance_id() != authoring_target) {
		return;
	}
	if (id >= STATION_START) {
		if (auto *brush = Object::cast_to<CaveWorkshopBrush>(node);
				brush && brush_mode == PROFILE && brush->get_instance_id() == brush_instance &&
				id - STATION_START < brush->get_sections().size()) {
			set_brush_mode(brush, PROFILE, id - STATION_START);
		}
		return;
	}
	const StringName property = handle_property(node, id);
	if (property.is_empty()) {
		return;
	}
	const auto *point = Object::cast_to<CaveWorkshopPoint>(node);
	const Grip grip = point ? point_grip(*point, id) : brush_grip(*Object::cast_to<CaveWorkshopBrush>(node), id);
	drag = {node->get_instance_id(), id, grip.at, grip.axis, node->get(property), grip.units_per_metre};
}

void CaveWorkshopGizmos::_set_handle(const Ref<EditorNode3DGizmo> &gizmo, int32_t id, bool secondary,
		Camera3D *camera, const Vector2 &screen) {
	Node3D *node = gizmo->get_node_3d();
	if (!node || !camera || node->get_instance_id() != authoring_target || id >= STATION_START) {
		return;
	}
	if (drag.node != node->get_instance_id() || drag.id != id) {
		_begin_handle_action(gizmo, id, secondary);
	}
	const StringName property = handle_property(node, id);
	const Transform3D world = node->get_global_transform();
	if (property.is_empty() || std::abs(world.basis.determinant()) < 1e-8) {
		return;
	}
	if (property == StringName("centers")) {
		auto *brush = Object::cast_to<CaveWorkshopBrush>(node);
		const Vector2 movement = profile_offset(*camera, world, drag.at, screen);
		if (!movement.is_finite()) {
			return;
		}
		PackedVector2Array offsets = drag.before;
		const int index = (id - PROFILE_START) / PROFILE_GRIPS;
		const Vector3 size = brush->get_size();
		if (index >= offsets.size()) {
			return;
		}
		offsets.set(index, offsets[index] + Vector2(movement.x / size.x, movement.y / size.z) * 2.0);
		brush->set_centers(offsets);
		return;
	}
	const double change = axis_distance(*camera, world, drag.at, drag.axis, screen) * drag.units_per_metre;
	if (!std::isfinite(change)) {
		return;
	}
	if (property == StringName("sections")) {
		PackedVector3Array sections = drag.before;
		const int index = (id - PROFILE_START) / PROFILE_GRIPS;
		if (index < sections.size()) {
			Vector3 section = sections[index];
			const int axis = (id - PROFILE_START) % PROFILE_GRIPS == PROFILE_WIDTH ? 1 : 2;
			section[axis] += change;
			sections.set(index, section);
			node->set(property, sections);
		}
	} else if (property == StringName("size")) {
		Vector3 size = drag.before;
		size[id] += change;
		node->set(property, size);
	} else {
		node->set(property, double(drag.before) + change);
	}
}

void CaveWorkshopGizmos::_commit_handle(const Ref<EditorNode3DGizmo> &gizmo, int32_t id, bool secondary,
		const Variant &restore, bool cancel) {
	drag = {};
	if (id >= STATION_START) {
		return;
	}
	Node3D *node = gizmo->get_node_3d();
	const StringName property = handle_property(node, id);
	if (property.is_empty()) {
		return;
	}
	if (cancel) {
		node->set(property, restore);
		return;
	}
	const Variant edited = node->get(property);
	if (edited == restore) {
		return;
	}
	auto *editor = EditorInterface::get_singleton();
	if (!editor) {
		return;
	}
	auto *undo = editor->get_editor_undo_redo();
	undo->create_action(String("Adjust ") + _get_handle_name(gizmo, id, secondary), UndoRedo::MERGE_DISABLE, node);
	undo->add_do_property(node, property, edited);
	undo->add_undo_property(node, property, restore);
	undo->commit_action(false);
}

} // namespace godot

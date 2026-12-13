#include "crimson_river.h"

#include "crimson_river_rock_fx.h"
#include "crimson_waterfall_crossflow.h"
#include "crimson_terrain.h"
#include "crimson_water_surface_material.h"
#include "crimson_waterfall_visual.h"
#include "streaming_world.h"

#ifdef TOOLS_ENABLED
#include "core/config/engine.h"
#endif
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/reflection_probe.h"
#include "scene/main/viewport.h"
#include "scene/resources/environment.h"
#include "servers/display/display_server.h"
#include "servers/rendering/rendering_server.h"
#include "scene/resources/mesh.h"
#include "scene/resources/material.h"

namespace {
constexpr int CROSS_SEGMENTS = 6;
constexpr int ROWS_PER_CHUNK = 25;
constexpr real_t ROW_SPACING = 1.5;

struct RiverRow {
	Vector3 position;
	real_t width;
	real_t distance;
	Vector3 waterfall_join_tangent;
	Vector2 rapid_flow;
	Vector2 impact_flow;
	real_t speed_multiplier = 1.0;
};

StreamingWorld *find_streaming_world(const Node *p_node) {
	for (Node *ancestor = p_node->get_parent(); ancestor; ancestor = ancestor->get_parent()) {
		if (StreamingWorld *world = Object::cast_to<StreamingWorld>(ancestor)) {
			return world;
		}
	}
	return nullptr;
}

Vector2 horizontal(const Vector3 &p_position) {
	return Vector2(p_position.x, p_position.z);
}

Vector2 rapid_flow_at(real_t p_speed, real_t p_grade, real_t p_to_drop, real_t p_drop, real_t p_from_impact, real_t p_previous_drop) {
	const real_t approach_length = CLAMP(p_drop * 2.5 + 5.0, 5.0, 27.0);
	const real_t runout_length = CLAMP(p_previous_drop * 3.1 + 6.0, 6.0, 39.0);
	const real_t approach = 1.0 - Math::smoothstep(real_t(0.0), approach_length, p_to_drop);
	const real_t runout = 1.0 - Math::smoothstep(real_t(0.0), runout_length, p_from_impact);
	const real_t approach_head = MIN(p_drop * 0.09, 0.95) * approach;
	const real_t runout_head = MIN(p_previous_drop * 0.21, 1.85) * runout;
	const real_t grade_head = Math::smoothstep(real_t(0.018), real_t(0.16), p_grade) * 0.42;
	const real_t head = approach_head + runout_head + grade_head;
	// Convert a fraction of the available head to speed, with a cap for the visible surface current.
	const real_t reference_speed = MAX(p_speed, 1.0);
	const real_t multiplier = MIN(Math::sqrt(1.0 + 19.62 * head / (reference_speed * reference_speed)), 4.0);
	const real_t current_strength = Math::smoothstep(real_t(0.40), real_t(1.40), p_speed);
	return Vector2(multiplier, Math::smoothstep(real_t(0.03), real_t(1.58), head) * current_strength);
}

void assign_rapid_flow(Vector<RiverRow> &r_rows, real_t p_flow_speed, real_t p_previous_drop,
		real_t p_next_drop, real_t p_impact_strength, real_t &r_phase) {
	if (r_rows.is_empty()) {
		return;
	}
	const real_t start = r_rows[0].distance;
	const real_t end = r_rows[r_rows.size() - 1].distance;
	for (int i = 0; i < r_rows.size(); ++i) {
		RiverRow &row = r_rows.write[i];
		const Vector3 reach = r_rows[MIN(i + 1, r_rows.size() - 1)].position - r_rows[MAX(i - 1, 0)].position;
		const real_t grade = -reach.y / MAX(horizontal(reach).length(), 0.01);
		const Vector2 flow = rapid_flow_at(p_flow_speed, grade, end - row.distance, p_next_drop, row.distance - start, p_previous_drop);
		row.speed_multiplier = flow.x;
		if (i > 0) {
			const RiverRow &previous = r_rows[i - 1];
			r_phase += (row.distance - previous.distance) * 0.5 * (1.0 / previous.speed_multiplier + 1.0 / flow.x);
		}
		row.rapid_flow = Vector2(r_phase, flow.y);
		if (p_impact_strength > 0.0) {
			row.impact_flow = Vector2(row.distance - start, p_impact_strength);
		}
	}
}

Vector3 waterfall_join_tangent(const Vector3 &p_reach, const Vector2 &p_chord) {
	const real_t length = horizontal(p_reach).length();
	if (length <= 0.01) {
		return Vector3(p_chord.x, 0.0, p_chord.y);
	}
	const Vector3 tangent = p_reach / length;
	if (!p_chord.is_zero_approx() && horizontal(tangent).dot(p_chord) <= 0.15) {
		return Vector3(p_chord.x, tangent.y, p_chord.y);
	}
	return tangent;
}

void add_river_mesh(Node3D *p_parent, const Vector<RiverRow> &p_rows, int p_start, int p_end, const Ref<ShaderMaterial> &p_material, real_t p_visibility_distance) {
	const int row_size = CROSS_SEGMENTS + 1;
	const int vertex_count = (p_end - p_start + 1) * row_size;
	PackedVector3Array vertices;
	PackedVector3Array normals;
	PackedVector2Array uv;
	PackedVector2Array uv2;
	PackedFloat32Array lateral_metres;
	PackedFloat32Array rapid_flow;
	PackedFloat32Array impact_flow;
	PackedInt32Array indices;
	vertices.resize(vertex_count);
	normals.resize(vertex_count);
	uv.resize(vertex_count);
	uv2.resize(vertex_count);
	lateral_metres.resize(vertex_count);
	rapid_flow.resize(vertex_count * 2);
	if (p_rows[p_start].impact_flow.y > 0.0 && p_rows[p_start].impact_flow.x < 15.0) {
		impact_flow.resize(vertex_count * 2);
	}
	indices.resize((p_end - p_start) * CROSS_SEGMENTS * 6);
	Vector3 *position = vertices.ptrw();
	Vector3 *normal = normals.ptrw();
	Vector2 *coordinates = uv.ptrw();
	Vector2 *heading = uv2.ptrw();
	float *wave_coordinate = lateral_metres.ptrw();
	float *flow = rapid_flow.ptrw();
	float *impact = impact_flow.is_empty() ? nullptr : impact_flow.ptrw();
	int32_t *index = indices.ptrw();

	const Vector3 origin = p_rows[p_start].position;
	for (int i = p_start; i <= p_end; ++i) {
		const RiverRow &row = p_rows[i];
		const Vector3 delta = p_rows[MIN(i + 1, p_rows.size() - 1)].position - p_rows[MAX(i - 1, 0)].position;
		const Vector3 tangent = row.waterfall_join_tangent.is_zero_approx() ? delta : row.waterfall_join_tangent;
		const Vector2 direction = horizontal(tangent).normalized();
		const Vector3 right(direction.y, 0.0, -direction.x);
		const Vector3 up = tangent.cross(right).normalized();

		for (int j = 0; j <= CROSS_SEGMENTS; ++j) {
			const real_t lateral = real_t(j) / CROSS_SEGMENTS;
			const real_t transverse = (lateral - 0.5) * row.width;
			*position++ = row.position - origin + right * transverse;
			*wave_coordinate++ = transverse;
			*flow++ = row.rapid_flow.x;
			*flow++ = row.rapid_flow.y;
			if (impact) {
				*impact++ = row.impact_flow.x;
				*impact++ = row.impact_flow.y;
			}
			*normal++ = up;
			*coordinates++ = Vector2(lateral, row.distance);
			*heading++ = direction;
		}
	}

	for (int i = 0; i < p_end - p_start; ++i) {
		for (int j = 0; j < CROSS_SEGMENTS; ++j) {
			const int first = i * row_size + j;
			const int next = first + row_size;
			*index++ = first;
			*index++ = first + 1;
			*index++ = next;
			*index++ = first + 1;
			*index++ = next + 1;
			*index++ = next;
		}
	}

	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = vertices;
	arrays[Mesh::ARRAY_NORMAL] = normals;
	arrays[Mesh::ARRAY_TEX_UV] = uv;
	arrays[Mesh::ARRAY_TEX_UV2] = uv2;
	arrays[Mesh::ARRAY_CUSTOM0] = lateral_metres;
	arrays[Mesh::ARRAY_CUSTOM1] = rapid_flow;
	arrays[Mesh::ARRAY_INDEX] = indices;
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	uint64_t wave_coordinate_format = (uint64_t(Mesh::ARRAY_CUSTOM_R_FLOAT) << Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT) |
			(uint64_t(Mesh::ARRAY_CUSTOM_RG_FLOAT) << Mesh::ARRAY_FORMAT_CUSTOM1_SHIFT);
	if (!impact_flow.is_empty()) {
		arrays[Mesh::ARRAY_CUSTOM2] = impact_flow;
		wave_coordinate_format |= uint64_t(Mesh::ARRAY_CUSTOM_RG_FLOAT) << Mesh::ARRAY_FORMAT_CUSTOM2_SHIFT;
	}
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays, Array(), Dictionary(), wave_coordinate_format);
	MeshInstance3D *surface = memnew(MeshInstance3D);
	surface->set_name("RiverSurface");
	surface->set_mesh(mesh);
	surface->set_material_override(p_material);
	surface->set_position(origin);
	surface->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	surface->set_gi_mode(GeometryInstance3D::GI_MODE_DISABLED);
	surface->set_visibility_range_end(p_visibility_distance);
	p_parent->add_child(surface);
}

void add_river_reach(Node3D *p_parent, const Vector<RiverRow> &p_rows, const Ref<ShaderMaterial> &p_material, real_t p_visibility_distance) {
	for (int start = 0; start + 1 < p_rows.size(); start += ROWS_PER_CHUNK - 1) {
		add_river_mesh(p_parent, p_rows, start, MIN(start + ROWS_PER_CHUNK - 1, p_rows.size() - 1), p_material, p_visibility_distance);
	}
}

struct RockContact {
	Node3D *rock = nullptr;
	Vector3 position;
	Transform3D frame;
	real_t distance_squared = 0.0;
	real_t lateral = 0.0;
	real_t half_width = 0.0;
	real_t speed = 0.0;
	Vector2 reach_clearance;
};

void find_rock_reach(const Vector<RiverRow> &p_rows, real_t p_flow_speed, Vector<RockContact> &r_contacts) {
	for (RockContact &contact : r_contacts) {
		for (int i = 1; i < p_rows.size(); ++i) {
			const RiverRow &before = p_rows[i - 1];
			const RiverRow &after = p_rows[i];
			const Vector3 delta = after.position - before.position;
			const Vector2 delta_xz = horizontal(delta);
			if (delta_xz.length_squared() < 0.0001) {
				continue;
			}
			const Vector2 relative = horizontal(contact.position - before.position);
			const real_t t = CLAMP(relative.dot(delta_xz) / delta_xz.length_squared(), 0.0, 1.0);
			const Vector3 center = before.position.lerp(after.position, t);
			const real_t distance = horizontal(contact.position - center).length_squared();
			if (distance >= contact.distance_squared) {
				continue;
			}
			const Vector3 direction = delta.normalized();
			const Vector3 right = Vector3(0, 1, 0).cross(direction).normalized();
			const Vector3 up = direction.cross(right);
			contact.distance_squared = distance;
			contact.frame = Transform3D(Basis(right, up, direction), center);
			contact.lateral = right.dot(contact.position - center);
			contact.half_width = Math::lerp(before.width, after.width, t) * 0.5;
			contact.speed = p_flow_speed * Math::lerp(before.speed_multiplier, after.speed_multiplier, t);
			const real_t phase = Math::lerp(before.distance, after.distance, t);
			contact.reach_clearance = Vector2(phase - p_rows[0].distance, p_rows[p_rows.size() - 1].distance - phase);
		}
	}
}

struct WaterlineBounds {
	Vector2 minimum = Vector2(INFINITY, INFINITY);
	Vector2 maximum = Vector2(-INFINITY, -INFINITY);

	void add(const Vector3 &p_point) {
		const Vector2 point = horizontal(p_point);
		minimum = minimum.min(point);
		maximum = maximum.max(point);
	}
};

void find_rock_waterline(const Node *p_node, const Transform3D &p_world_to_water, WaterlineBounds &r_bounds) {
	if (const MeshInstance3D *instance = Object::cast_to<MeshInstance3D>(p_node)) {
		const Ref<Mesh> mesh = instance->get_mesh();
		if (mesh.is_valid() && instance->is_visible_in_tree()) {
			const Transform3D to_water = p_world_to_water * instance->get_global_transform();
			const AABB box = to_water.xform(mesh->get_aabb());
			if (box.position.y < 0.0 && box.get_end().y > 0.0) {
				for (const Face3 &face : mesh->get_faces()) {
					const Vector3 vertices[] = {
						to_water.xform(face.vertex[0]), to_water.xform(face.vertex[1]), to_water.xform(face.vertex[2]),
					};
					for (int edge = 0; edge < 3; ++edge) {
						const Vector3 &a = vertices[edge];
						const Vector3 &b = vertices[(edge + 1) % 3];
						if ((a.y < 0.0) != (b.y < 0.0)) {
							r_bounds.add(a.lerp(b, a.y / (a.y - b.y)));
						}
					}
				}
			}
		}
	}
	for (int i = 0; i < p_node->get_child_count(); ++i) {
		find_rock_waterline(p_node->get_child(i), p_world_to_water, r_bounds);
	}
}

void add_rock_contacts(Node3D *p_parent, const Vector<RockContact> &p_contacts, const Ref<Texture2D> &p_foam) {
	const Transform3D river_transform = p_parent->get_global_transform();
	for (const RockContact &contact : p_contacts) {
		if (contact.speed < 0.35 || Math::abs(contact.lateral) > contact.half_width + 3.0) {
			continue;
		}
		WaterlineBounds bounds;
		find_rock_waterline(contact.rock, (river_transform * contact.frame).affine_inverse(), bounds);
		if (!bounds.minimum.is_finite() || bounds.maximum.x <= -contact.half_width || bounds.minimum.x >= contact.half_width) {
			continue;
		}
		const Vector2 center = (bounds.minimum + bounds.maximum) * 0.5;
		const Vector2 radius = (bounds.maximum - bounds.minimum) * 0.5;
		const Vector2 banks(contact.half_width + center.x, contact.half_width - center.x);
		if (Math::abs(center.x) < contact.half_width) {
			Transform3D frame = contact.frame;
			frame.origin = frame.xform(Vector3(center.x, 0.0, center.y));
			const Vector2 reach = contact.reach_clearance + Vector2(center.y, -center.y);
			const uint32_t seed = contact.rock->get_name().hash();
			add_crimson_river_rock_fx(p_parent, frame, radius, banks, reach, contact.speed, seed);
			const real_t width = MIN(real_t(3.4) * radius.x, real_t(2.0) * MIN(banks.x, banks.y));
			const real_t run = MIN(reach.y, real_t(3.2));
			if (contact.speed >= 2.7 && width >= 2.7 * radius.x && run > radius.y + 0.45) {
				add_crimson_waterfall_crossflow(p_parent, frame, width, run, contact.speed, p_foam, seed, true);
			}
		}
	}
}
} // namespace

void River::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_points", "points"), &River::set_points);
	ClassDB::bind_method(D_METHOD("get_points"), &River::get_points);
	ClassDB::bind_method(D_METHOD("sample_course", "global_point"), &River::sample_course);
	ClassDB::bind_method(D_METHOD("set_widths", "widths"), &River::set_widths);
	ClassDB::bind_method(D_METHOD("get_widths"), &River::get_widths);
	ClassDB::bind_method(D_METHOD("set_use_point_nodes", "enabled"), &River::set_use_point_nodes);
	ClassDB::bind_method(D_METHOD("is_using_point_nodes"), &River::is_using_point_nodes);
	ClassDB::bind_method(D_METHOD("get_point_edit_node", "index"), &River::get_point_edit_node);
	ClassDB::bind_method(D_METHOD("set_waterfall_segments", "segments"), &River::set_waterfall_segments);
	ClassDB::bind_method(D_METHOD("get_waterfall_segments"), &River::get_waterfall_segments);
	ClassDB::bind_method(D_METHOD("set_waterfall_effect_layout", "layout"), &River::set_waterfall_effect_layout);
	ClassDB::bind_method(D_METHOD("get_waterfall_effect_layout"), &River::get_waterfall_effect_layout);
	ClassDB::bind_method(D_METHOD("set_authored_water", "path"), &River::set_authored_water);
	ClassDB::bind_method(D_METHOD("get_authored_water"), &River::get_authored_water);
	ClassDB::bind_method(D_METHOD("set_rock_contacts", "contacts"), &River::set_rock_contacts);
	ClassDB::bind_method(D_METHOD("get_rock_contacts"), &River::get_rock_contacts);
	ClassDB::bind_method(D_METHOD("set_default_width", "width"), &River::set_default_width);
	ClassDB::bind_method(D_METHOD("get_default_width"), &River::get_default_width);
	ClassDB::bind_method(D_METHOD("set_flow_speed", "speed"), &River::set_flow_speed);
	ClassDB::bind_method(D_METHOD("get_flow_speed"), &River::get_flow_speed);
	ClassDB::bind_method(D_METHOD("set_water_profile", "profile"), &River::set_water_profile);
	ClassDB::bind_method(D_METHOD("get_water_profile"), &River::get_water_profile);
	ClassDB::bind_method(D_METHOD("set_surface_weather", "tint", "rain", "solar_direction", "solar_radiance"), &River::set_surface_weather);
	ClassDB::bind_method(D_METHOD("set_surface_weather_wind", "velocity"), &River::set_surface_weather_wind);
	ClassDB::bind_method(D_METHOD("clear_surface_weather_override"), &River::clear_surface_weather_override);
	ClassDB::bind_method(D_METHOD("set_cascade_foam_texture", "texture"), &River::set_cascade_foam_texture);
	ClassDB::bind_method(D_METHOD("get_cascade_foam_texture"), &River::get_cascade_foam_texture);
	ClassDB::bind_method(D_METHOD("set_cascade_mist_atlas", "texture"), &River::set_cascade_mist_atlas);
	ClassDB::bind_method(D_METHOD("get_cascade_mist_atlas"), &River::get_cascade_mist_atlas);
	ClassDB::bind_method(D_METHOD("set_visibility_distance", "distance"), &River::set_visibility_distance);
	ClassDB::bind_method(D_METHOD("get_visibility_distance"), &River::get_visibility_distance);

	ADD_PROPERTY(PropertyInfo(Variant::PACKED_VECTOR3_ARRAY, "points"), "set_points", "get_points");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_FLOAT32_ARRAY, "widths", PROPERTY_HINT_NONE, "Full width in meters at each point. Missing entries use Default Width."), "set_widths", "get_widths");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "use_point_nodes", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_use_point_nodes", "is_using_point_nodes");
	ADD_SIGNAL(MethodInfo("course_changed"));

	ADD_PROPERTY(PropertyInfo(Variant::PACKED_INT32_ARRAY, "waterfall_segments", PROPERTY_HINT_NONE, "Zero-based index of the upstream point of each waterfall."), "set_waterfall_segments", "get_waterfall_segments");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "waterfall_effect_layout", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Node3D"), "set_waterfall_effect_layout", "get_waterfall_effect_layout");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "authored_water", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Node3D"), "set_authored_water", "get_authored_water");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "rock_contacts", PROPERTY_HINT_ARRAY_TYPE, "NodePath"), "set_rock_contacts", "get_rock_contacts");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "default_width", PROPERTY_HINT_RANGE, "0.5,100,0.1,or_greater,suffix:m"), "set_default_width", "get_default_width");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "flow_speed", PROPERTY_HINT_RANGE, "0,10,0.05,or_greater,suffix:m/s"), "set_flow_speed", "get_flow_speed");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "water_profile", PROPERTY_HINT_RESOURCE_TYPE, "WaterProfile"), "set_water_profile", "get_water_profile");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "cascade_foam_texture", PROPERTY_HINT_RESOURCE_TYPE, "Texture2D"), "set_cascade_foam_texture", "get_cascade_foam_texture");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "cascade_mist_atlas", PROPERTY_HINT_RESOURCE_TYPE, "Texture2D"), "set_cascade_mist_atlas", "get_cascade_mist_atlas");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "visibility_distance", PROPERTY_HINT_RANGE, "25,2000,1,or_greater,suffix:m"), "set_visibility_distance", "get_visibility_distance");
}

void River::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE) {
		if (StreamingWorld *world = find_streaming_world(this)) {
			world->connect(SNAME("origin_shifted"), callable_mp(this, &River::_set_origin_offset));
			world->connect(SNAME("world_cells_changed"), callable_mp(this, &River::_mark_reflection_dirty));
		}
		_queue_rebuild();
		const bool graphical = DisplayServer::get_singleton()->get_name() != "headless";
		scene_reflections_supported = graphical && RenderingServer::get_singleton()->get_current_rendering_method() == "forward_plus";
		set_process_internal(graphical);
	} else if (p_what == NOTIFICATION_CHILD_ORDER_CHANGED) {
		point_nodes_changed();
	} else if (p_what == NOTIFICATION_INTERNAL_PROCESS) {
		const double delta = get_process_delta_time();
		_advance_surface_weather_wind(delta);
		if (scene_reflections_supported) {
			reflection_check_cooldown -= delta;
			if (reflection_check_cooldown <= 0.0) {
				reflection_check_cooldown = 0.30;
				_update_reflection_probe();
			}
		}
	} else if (p_what == NOTIFICATION_EXIT_TREE) {
		set_process_internal(false);
		_set_reflection_receivers(false);
		_set_weather_source(nullptr);
		if (StreamingWorld *world = find_streaming_world(this)) {
			world->disconnect(SNAME("origin_shifted"), callable_mp(this, &River::_set_origin_offset));
			world->disconnect(SNAME("world_cells_changed"), callable_mp(this, &River::_mark_reflection_dirty));
		}
	}
}

void River::set_points(const PackedVector3Array &p_points) {
	ERR_FAIL_COND(p_points.size() > MAX_CONTROL_POINTS);
	for (int i = 0; i < p_points.size(); ++i) {
		ERR_FAIL_COND(!p_points[i].is_finite());
		ERR_FAIL_COND(i > 0 && p_points[i].distance_to(p_points[i - 1]) > MAX_SEGMENT_LENGTH);
	}
	if (use_point_nodes) {
		const Vector<RiverPoint *> markers = get_point_edit_nodes();
		ERR_FAIL_COND_MSG(markers.size() != p_points.size(), "Change the river point nodes to edit the number of sections.");
		setting_point_transforms = true;
		for (int i = 0; i < markers.size(); ++i) {
			if (markers[i]->get_position() != p_points[i]) {
				markers[i]->set_position(p_points[i]);
			}
		}
		setting_point_transforms = false;
		point_nodes_changed();
	} else if (points != p_points) {
		points = p_points;
		_course_changed();
	}
}

void River::set_widths(const PackedFloat32Array &p_widths) {
	for (float width : p_widths) {
		ERR_FAIL_COND(!Math::is_finite(width) || width < 0.5f);
	}
	if (use_point_nodes) {
		const Vector<RiverPoint *> markers = get_point_edit_nodes();
		setting_point_transforms = true;
		for (int i = 0; i < markers.size(); ++i) {
			const real_t width = i < p_widths.size() ? p_widths[i] : default_width;
			const real_t scale_width = markers[i]->get_section_width();
			if (!Math::is_equal_approx(width, scale_width)) {
				markers[i]->set_section_width(width);
			}
		}
		setting_point_transforms = false;
		point_nodes_changed();
	} else if (widths != p_widths) {
		widths = p_widths;
		_course_changed();
	}
}

void River::set_waterfall_segments(const PackedInt32Array &p_segments) {
	waterfall_segments = p_segments;
	_queue_rebuild();
}

void River::set_waterfall_effect_layout(const NodePath &p_layout) {
	waterfall_effect_layout = p_layout;
	_queue_rebuild();
}

void River::set_authored_water(const NodePath &p_path) {
	if (authored_water == p_path) {
		return;
	}
	authored_water = p_path;
	_queue_rebuild();
}

void River::set_rock_contacts(const TypedArray<NodePath> &p_contacts) {
	rock_contacts = p_contacts;
	_queue_rebuild();
}

void River::set_default_width(real_t p_width) {
	ERR_FAIL_COND(!Math::is_finite(p_width) || p_width < 0.5);
	default_width = p_width;
	_queue_rebuild();
}

void River::set_flow_speed(real_t p_speed) {
	ERR_FAIL_COND(!Math::is_finite(p_speed) || p_speed < 0.0);
	flow_speed = p_speed;
	_queue_rebuild();
}

void River::set_cascade_mist_atlas(const Ref<Texture2D> &p_texture) {
	if (cascade_mist_atlas == p_texture) {
		return;
	}
	cascade_mist_atlas = p_texture;
	_queue_rebuild();
}

void River::set_cascade_foam_texture(const Ref<Texture2D> &p_texture) {
	if (cascade_foam_texture == p_texture) {
		return;
	}
	cascade_foam_texture = p_texture;
	_queue_rebuild();
}

void River::set_water_profile(const Ref<WaterProfile> &p_profile) {
	if (water_profile == p_profile) {
		return;
	}
	const Callable update = callable_mp(this, &River::_update_profile);
	if (water_profile.is_valid()) {
		water_profile->disconnect_changed(update);
	}
	water_profile = p_profile;
	if (water_profile.is_valid()) {
		water_profile->connect_changed(update);
	}
	_update_profile();
}

void River::set_visibility_distance(real_t p_distance) {
	ERR_FAIL_COND(!Math::is_finite(p_distance) || p_distance < 25.0);
	visibility_distance = p_distance;
	_queue_rebuild();
}

real_t River::_width_at(int p_index) const {
	return p_index < widths.size() ? widths[p_index] : default_width;
}

Vector3 River::CourseSegment::position_at(real_t p_progress) const {
	if (p_progress == 0.0) {
		return from;
	}
	if (p_progress == 1.0) {
		return to;
	}
	if (waterfall) {
		return from.lerp(to, p_progress);
	}
	const Vector2 start = horizontal(from);
	const Vector2 finish = horizontal(to);
	const Vector2 center = start.bezier_interpolate(start + start_handle, finish - end_handle, finish, p_progress);
	return Vector3(center.x, Math::lerp(from.y, to.y, p_progress), center.y);
}

River::CourseSegment River::get_course_segment(int p_index) const {
	ERR_FAIL_INDEX_V(p_index, points.size() - 1, CourseSegment());
	CourseSegment segment;
	segment.from = points[p_index];
	segment.to = points[p_index + 1];
	segment.from_width = _width_at(p_index);
	segment.to_width = _width_at(p_index + 1);
	segment.waterfall = waterfall_segments.has(p_index) && segment.from.y > segment.to.y + 0.15;
	const Vector2 start = horizontal(segment.from);
	const Vector2 finish = horizontal(segment.to);
	const Vector2 reach = finish - start;
	const real_t length = reach.length();
	if (length >= 0.01) {
		segment.steps = MAX(1, int(Math::ceil(length / ROW_SPACING)));
		if (!segment.waterfall) {
			const Vector2 before = p_index > 0 && !waterfall_segments.has(p_index - 1) ? horizontal(points[p_index - 1]) : start - reach;
			const Vector2 after = p_index + 2 < points.size() && !waterfall_segments.has(p_index + 1) ? horizontal(points[p_index + 2]) : finish + reach;
			segment.start_handle = (finish - before).normalized() * length / 3.0;
			segment.end_handle = (after - start).normalized() * length / 3.0;
		}
	}
	return segment;
}

Dictionary River::sample_course(const Vector3 &p_global_point) const {
	Dictionary result;
	if (!p_global_point.is_finite()) {
		return result;
	}
	const Transform3D transform = is_inside_tree() ? get_global_transform() : get_transform();
	real_t nearest_distance = Math::INF;
	for (int i = 0; i + 1 < points.size(); ++i) {
		const CourseSegment segment = get_course_segment(i);
		Vector3 previous = segment.from;
		Vector3 world_previous = transform.xform(previous);
		for (int j = 1; j <= segment.steps; ++j) {
			const real_t end = real_t(j) / segment.steps;
			const Vector3 current = segment.position_at(end);
			const Vector3 world_current = transform.xform(current);
			const Vector2 reach = horizontal(world_current - world_previous);
			const real_t length_squared = reach.length_squared();
			if (length_squared > CMP_EPSILON2) {
				const Vector2 offset = horizontal(p_global_point - world_previous);
				const real_t along = CLAMP(offset.dot(reach) / length_squared, real_t(0.0), real_t(1.0));
				const real_t distance_squared = (offset - reach * along).length_squared();
				if (distance_squared < nearest_distance) {
					nearest_distance = distance_squared;
					const real_t progress = (j - 1 + along) / segment.steps;
					const Vector2 direction = reach / Math::sqrt(length_squared);
					const Vector2 local_direction = horizontal(current - previous).normalized();
					const Vector3 right(local_direction.y, 0.0, -local_direction.x);
					const real_t width_scale = Math::abs(horizontal(transform.basis.xform(right)).cross(direction));
					result["position"] = world_previous.lerp(world_current, along);
					result["direction"] = Vector3(direction.x, 0.0, direction.y);
					result["width"] = segment.width_at(progress) * width_scale;
					result["segment"] = i;
					result["progress"] = progress;
				}
			}
			previous = current;
			world_previous = world_current;
		}
	}
	return result;
}

void River::_queue_rebuild() {
	if (is_inside_tree() && !rebuild_pending) {
		rebuild_pending = true;
		callable_mp(this, &River::_rebuild).call_deferred();
	}
}

void River::_update_profile() {
	for (const Ref<ShaderMaterial> &material : surface_materials) {
		configure_crimson_water_surface_profile(material, water_profile);
	}
}

void River::_set_origin_offset(const Vector3 &p_offset) {
	_mark_reflection_dirty();
	Vector3 offset = p_offset;
	if (const StreamingWorld *world = find_streaming_world(this)) {
		// The offset is in StreamingWorld space, including for a river nested
		// under a rotated or scaled path.
		offset = world->get_global_basis().xform(p_offset);
	}
	for (const Ref<ShaderMaterial> &material : surface_materials) {
		material->set_shader_parameter(SNAME("water_authored_origin"), horizontal(offset));
	}
}

void River::_mark_reflection_dirty() {
	reflection_capture_dirty = true;
}

void River::_set_reflection_receivers(bool p_enabled) {
	if (reflection_receivers_active == p_enabled) {
		return;
	}
	reflection_receivers_active = p_enabled;
	const uint32_t layer = p_enabled ? RIVER_REFLECTION_LAYER : 1u;
	for (ObjectID id : authored_surface_ids) {
		if (MeshInstance3D *surface = ObjectDB::get_instance<MeshInstance3D>(id)) {
			surface->set_layer_mask((surface->get_layer_mask() & ~(RIVER_REFLECTION_LAYER | 1u)) | layer);
		}
	}
	if (!generated) {
		return;
	}
	for (int i = 0; i < generated->get_child_count(); ++i) {
		Node *child = generated->get_child(i);
		if (MeshInstance3D *surface = Object::cast_to<MeshInstance3D>(child)) {
			surface->set_layer_mask(layer);
		} else if (MeshInstance3D *transition = Object::cast_to<MeshInstance3D>(child->get_node_or_null(NodePath("RiverTransition")))) {
			transition->set_layer_mask(layer);
		}
	}
}

void River::_update_reflection_probe() {
	Node3D *water_root = authored_water.is_empty() ? generated : Object::cast_to<Node3D>(get_node_or_null(authored_water));
	ReflectionProbe *probe = authored_water.is_empty() ? reflection_probe :
			(water_root ? Object::cast_to<ReflectionProbe>(water_root->get_node_or_null(NodePath("WaterReflectionProbe"))) : nullptr);
	const Terrain *terrain = ObjectDB::get_instance<Terrain>(weather_source);
	const Camera3D *camera = terrain ? terrain->get_water_camera() : get_viewport()->get_camera_3d();
	Vector3 reach;
	real_t closest = 38.0 * 38.0;
	uint32_t cull_mask = 0;
	if (water_root && (authored_water.is_empty() || probe) && water_profile.is_valid() && is_visible_in_tree() && water_root->is_visible_in_tree() &&
			camera && (camera->get_cull_mask() & RIVER_REFLECTION_LAYER) && (camera->get_cull_mask() & 1u) &&
			(!terrain || terrain->get_water_scene_reflections())) {
		const Vector3 eye = to_local(camera->get_camera_transform().origin);
		const Vector2 eye_xz = horizontal(eye);
		for (int i = 0; i + 1 < points.size(); ++i) {
			if (waterfall_segments.has(i)) {
				continue;
			}
			const Vector2 delta = horizontal(points[i + 1] - points[i]);
			const real_t length_sq = delta.length_squared();
			if (length_sq < 0.0001) {
				continue;
			}
			const real_t t = CLAMP((eye_xz - horizontal(points[i])).dot(delta) / length_sq, 0.0, 1.0);
			const Vector3 candidate = points[i].lerp(points[i + 1], t);
			const real_t distance_sq = eye_xz.distance_squared_to(horizontal(candidate));
			if (distance_sq < closest && eye.y >= candidate.y && eye.y - candidate.y < 23.0) {
				closest = distance_sq;
				reach = candidate;
				cull_mask = camera->get_cull_mask() & ~(WATER_REFLECTION_LAYER | RIVER_REFLECTION_LAYER | (1u << 18));
			}
		}
	}

	// Keep the reflection atlas slot free when there is no nearby visible reach.
	_set_reflection_receivers(cull_mask != 0);
	if (!cull_mask) {
		if (probe) {
			probe->hide();
		}
		return;
	}
	if (!probe) {
		reflection_probe = memnew(ReflectionProbe);
		reflection_probe->set_name(SNAME("RiverReflectionProbe"));
		reflection_probe->set_size(Vector3(96.0, 28.0, 96.0));
		reflection_probe->set_blend_distance(12.0);
		reflection_probe->set_max_distance(135.0);
		reflection_probe->set_mesh_lod_threshold(3.0);
		reflection_probe->set_enable_box_projection(true);
		reflection_probe->set_ambient_mode(ReflectionProbe::AMBIENT_DISABLED);
		reflection_probe->set_reflection_mask(RIVER_REFLECTION_LAYER);
		reflection_probe->hide();
		add_child(reflection_probe, false, INTERNAL_MODE_BACK);
		probe = reflection_probe;
	}
	const Vector3 center = reach + Vector3(0.0, 0.65, 0.0);
	Ref<Environment> environment = camera->get_environment();
	if (environment.is_null()) {
		environment = get_world_3d()->get_environment();
	}
	const Color light = environment.is_valid()
			? environment->get_ambient_light_color() + environment->get_fog_light_color() * environment->get_fog_light_energy() * 0.5
			: Color();
	const Color difference = light - captured_reflection_light;
	const bool light_changed = MAX(Math::abs(difference.r), MAX(Math::abs(difference.g), Math::abs(difference.b))) > 0.065f;
	const Vector3 center_in_world = to_global(center);
	const bool moved = probe->get_global_position().distance_squared_to(center_in_world) > 9.0 * 9.0;
	if (reflection_capture_dirty || !probe->is_visible() || moved || light_changed || probe->get_cull_mask() != cull_mask) {
		probe->set_cull_mask(cull_mask);
		probe->set_global_position(center_in_world);
		probe->reset_physics_interpolation();
		probe->show();
		probe->set_update_mode(ReflectionProbe::UPDATE_ONCE);
		captured_reflection_light = light;
		reflection_capture_dirty = false;
	}
}

void River::_set_weather_parameter(const StringName &p_parameter, const Variant &p_value) {
	for (const Ref<ShaderMaterial> &material : surface_materials) {
		material->set_shader_parameter(p_parameter, p_value);
	}
}

void River::set_surface_weather(const Color &p_tint, real_t p_rain, const Vector3 &p_solar_direction, const Color &p_solar_radiance) {
	const real_t rain = Math::is_finite(p_rain) ? CLAMP(p_rain, 0.0, 1.0) : 0.0;
	const Vector3 direction = p_solar_direction.is_finite() ? p_solar_direction.normalized() : Vector3();
	if (has_surface_weather_override && surface_weather.tint == p_tint && surface_weather.rain == rain &&
			surface_weather.solar_direction == direction && surface_weather.solar_radiance == p_solar_radiance) {
		return;
	}
	has_surface_weather_override = true;
	surface_weather = { p_tint, rain, direction, p_solar_radiance };
	_apply_surface_weather_values();
}

void River::set_surface_weather_wind(const Vector3 &p_velocity) {
	ERR_FAIL_COND(!p_velocity.is_finite());
	if (has_surface_weather_wind_override && surface_weather_wind == p_velocity) {
		return;
	}
	has_surface_weather_wind_override = true;
	surface_weather_wind = p_velocity;
}

void River::clear_surface_weather_override() {
	if (!has_surface_weather_override && !has_surface_weather_wind_override) {
		return;
	}
	has_surface_weather_override = false;
	has_surface_weather_wind_override = false;
	surface_weather = SurfaceWeather();
	surface_weather_wind = Vector3();
	_apply_surface_weather();
}

void River::_apply_surface_weather_values() {
	_set_weather_parameter(SNAME("weather_water_tint"), surface_weather.tint);
	_set_weather_parameter(SNAME("weather_rain_intensity"), surface_weather.rain);
	_set_weather_parameter(SNAME("water_solar_direction"), surface_weather.solar_direction);
	const Color &radiance = surface_weather.solar_radiance;
	_set_weather_parameter(SNAME("water_solar_radiance"), Vector3(radiance.r, radiance.g, radiance.b));
}

void River::_apply_surface_weather() {
	const Terrain *terrain = ObjectDB::get_instance<Terrain>(weather_source);
	if (terrain) {
		for (const Ref<ShaderMaterial> &material : surface_materials) {
			terrain->configure_water_surface_weather(material);
		}
	}
	if (!terrain || has_surface_weather_override) {
		_apply_surface_weather_values();
	}
	_apply_surface_weather_wind();
}

void River::_on_terrain_weather_changed(const StringName &p_parameter, const Variant &p_value) {
	if (has_surface_weather_override && (p_parameter == SNAME("weather_water_tint") || p_parameter == SNAME("weather_rain_intensity") ||
			p_parameter == SNAME("water_solar_direction") || p_parameter == SNAME("water_solar_radiance"))) {
		return;
	}
	_set_weather_parameter(p_parameter, p_value);
}

void River::_on_terrain_weather_wind_changed(const Vector3 &p_velocity) {
	terrain_weather_wind = p_velocity;
}

void River::_advance_surface_weather_wind(double p_delta) {
	const Vector2 planar = horizontal(has_surface_weather_wind_override ? surface_weather_wind : terrain_weather_wind).limit_length(48.0);
	const Vector3 target(planar.x, planar.y, planar.length());
	if (target.is_zero_approx() && render_weather_wind.is_zero_approx()) {
		return;
	}

	// Match the standing-water response and keep the phase continuous across wind samples.
	const real_t response = 1.0 - Math::exp(-p_delta * 3.2);
	render_weather_wind = render_weather_wind.lerp(target, response);
	if (render_weather_wind.is_equal_approx(target)) {
		render_weather_wind = target;
	}
	weather_wind_phase = (weather_wind_phase + Vector2(render_weather_wind.x, render_weather_wind.y) * (p_delta * 0.025)).posmod(1.0);
	_apply_surface_weather_wind();
}

void River::_apply_surface_weather_wind() {
	_set_weather_parameter(SNAME("weather_water_wind"), render_weather_wind);
	_set_weather_parameter(SNAME("weather_water_wind_phase"), weather_wind_phase);
}

void River::_set_weather_source(Terrain *p_terrain) {
	const ObjectID next = p_terrain ? p_terrain->get_instance_id() : ObjectID();
	if (weather_source == next) {
		return;
	}
	const Callable change = callable_mp(this, &River::_on_terrain_weather_changed);
	const Callable wind_change = callable_mp(this, &River::_on_terrain_weather_wind_changed);
	if (Terrain *previous = ObjectDB::get_instance<Terrain>(weather_source)) {
		previous->disconnect(SNAME("water_surface_weather_changed"), change);
		previous->disconnect(SNAME("water_surface_weather_wind_changed"), wind_change);
	}
	weather_source = next;
	terrain_weather_wind = p_terrain ? p_terrain->get_water_weather_wind() : Vector3();
	if (p_terrain) {
		p_terrain->connect(SNAME("water_surface_weather_changed"), change);
		p_terrain->connect(SNAME("water_surface_weather_wind_changed"), wind_change);
	}
}

void River::_bind_authored_surfaces(Node3D *p_root) {
	if (p_root->is_in_group(SNAME("crimson_river_surface"))) {
		if (MeshInstance3D *surface = Object::cast_to<MeshInstance3D>(p_root)) {
			authored_surface_ids.push_back(surface->get_instance_id());
			const Ref<ShaderMaterial> material = surface->get_material_override();
			if (material.is_valid() && !surface_materials.has(material)) {
				surface_materials.push_back(material);
			}
		}
	}
	for (int i = 0; i < p_root->get_child_count(); ++i) {
		if (Node3D *child = Object::cast_to<Node3D>(p_root->get_child(i))) {
			_bind_authored_surfaces(child);
		}
	}
}

void River::_configure_surface_environment() {
	const StreamingWorld *world = find_streaming_world(this);
	_set_origin_offset(world ? world->get_origin_offset() : Vector3());
	Terrain *terrain = world ? world->get_heightfield_terrain() : nullptr;
	_set_weather_source(terrain);
	_apply_surface_weather();
}

void River::_rebuild() {
	rebuild_pending = false;
	_set_reflection_receivers(false);
	_mark_reflection_dirty();
	if (!is_inside_tree()) {
		return;
	}
#ifdef TOOLS_ENABLED
	if (Engine::get_singleton()->is_editor_hint()) {
		update_gizmos();
	}
#endif
	if (generated) {
		remove_child(generated);
		generated->queue_free();
		generated = nullptr;
	}
	authored_surface_ids.clear();
	surface_materials.clear();
	if (!authored_water.is_empty()) {
		water_material.unref();
		if (reflection_probe) {
			reflection_probe->hide();
		}
		Node3D *visuals = Object::cast_to<Node3D>(get_node_or_null(authored_water));
		if (!visuals || visuals == this) {
			_set_weather_source(nullptr);
			ERR_FAIL_MSG("River authored_water must point to an authored Node3D subtree.");
		}
		_bind_authored_surfaces(visuals);
		_update_profile();
		_configure_surface_environment();
		return;
	}
	if (points.size() < 2) {
		_set_weather_source(nullptr);
		water_material.unref();
		return;
	}
	if (water_material.is_null()) {
		water_material = make_crimson_water_surface_material();
		water_material->set_name("River Surface");
		water_material->set_shader_parameter(SNAME("water_surface_river"), true);
	}
	surface_materials.push_back(water_material);
	_update_profile();
	water_material->set_shader_parameter(SNAME("water_river_flow_speed"), flow_speed);
	water_material->set_shader_parameter(SNAME("water_river_foam_mask"), cascade_foam_texture);
	water_material->set_shader_parameter(SNAME("water_river_foam_mask_enabled"), cascade_foam_texture.is_valid());
	_configure_surface_environment();
	generated = memnew(Node3D);
	generated->set_name("GeneratedWater");
	add_child(generated, false, INTERNAL_MODE_BACK);

	const Color foam_tint(0.81, 0.88, 0.87);
	Vector<RockContact> contacts;
	const Transform3D world_to_river = get_global_transform().affine_inverse();
	const Node3D *effect_layout = waterfall_effect_layout.is_empty() ? nullptr :
			Object::cast_to<Node3D>(get_node_or_null(waterfall_effect_layout));
	const int effect_segment = effect_layout ? int(effect_layout->get_meta(SNAME("waterfall_segment"), -1)) : -1;
	for (int i = 0; i < rock_contacts.size(); ++i) {
		const NodePath path = rock_contacts[i];
		Node3D *rock = Object::cast_to<Node3D>(get_node_or_null(path));
		if (!rock || rock == this) {
			continue;
		}
		RockContact contact;
		contact.rock = rock;
		contact.position = world_to_river.xform(rock->get_global_position());
		contact.distance_squared = INFINITY;
		contacts.push_back(contact);
	}
	Vector<RiverRow> rows;
	Vector3 receiving_tangent;
	real_t accumulated = 0.0;
	real_t flow_phase = 0.0;
	real_t previous_drop = 0.0;
	real_t previous_impact_strength = 0.0;
	const int segment_count = points.size() - 1;
	for (int i = 0; i < segment_count; ++i) {
		const CourseSegment segment = get_course_segment(i);
		const Vector3 &from = segment.from;
		const Vector3 &to = segment.to;
		if (segment.waterfall) {
			const Vector2 reach = horizontal(to - from);
			const bool has_inlet = i > 0 && rows.size() >= 2 && rows[rows.size() - 1].position == from;
			const bool next_is_waterfall = i + 2 < points.size() && waterfall_segments.has(i + 1) && to.y > points[i + 2].y + 0.15;
			const bool has_outlet = i + 2 < points.size() && !next_is_waterfall && horizontal(points[i + 2] - to).length() >= 0.01;
			const Vector3 previous = has_inlet ? from - points[i - 1] : Vector3(reach.x, 0.0, reach.y);
			const Vector3 next = has_outlet ? points[i + 2] - to : Vector3(reach.x, 0.0, reach.y);
			const Vector2 chord = reach.normalized();
			const Vector3 upstream = waterfall_join_tangent(previous, chord);
			const Vector3 downstream = waterfall_join_tangent(next, chord);
			// Reuse the fall's cross-section at the river endpoints so the
			// outer vertices meet even when the neighboring reach bends.
			if (has_inlet) {
				rows.write[rows.size() - 1].waterfall_join_tangent = upstream;
			}
			const real_t drop = from.y - to.y;
			assign_rapid_flow(rows, flow_speed, previous_drop, drop, previous_impact_strength, flow_phase);
			if (!contacts.is_empty()) {
				find_rock_reach(rows, flow_speed, contacts);
			}
			const Vector2 crest = !rows.is_empty()
					? Vector2(rows[rows.size() - 1].speed_multiplier, rows[rows.size() - 1].rapid_flow.y)
					: rapid_flow_at(flow_speed, 0.0, 0.0, drop, 0.0, 0.0);
			const real_t outlet_grade = -next.y / MAX(horizontal(next).length(), 0.01);
			const Vector2 outlet = rapid_flow_at(flow_speed, outlet_grade, 0.0, 0.0, 0.0, drop);
			const real_t length = from.distance_to(to);
			const real_t toe_phase = flow_phase + length * 0.5 * (1.0 / crest.x + 1.0 / outlet.x);
			add_river_reach(generated, rows, water_material, visibility_distance);
			rows.clear();
			receiving_tangent = has_outlet ? downstream : Vector3();
			const bool placed_impact = effect_segment == i;
			const real_t impact_strength = has_outlet && crimson_waterfall_uses_surface_impact(drop) ?
					(placed_impact ? real_t(2.0) : real_t(1.0)) : real_t(0.0);
			const CrimsonWaterfallTransition transition = { water_material, accumulated, visibility_distance, has_inlet, has_outlet,
				Vector3(flow_phase, crest.y, crest.x), Vector3(toe_phase, outlet.y, outlet.x),
				impact_strength, placed_impact ? effect_layout : nullptr,
				placed_impact ? world_to_river * effect_layout->get_global_transform() : Transform3D() };
			if (Node3D *fall = create_crimson_waterfall_visual(from, to, downstream, _width_at(i), flow_speed, foam_tint, i, _width_at(i + 1),
						upstream, cascade_foam_texture, transition, cascade_mist_atlas)) {
				fall->set_name("Waterfall");
				generated->add_child(fall);
			}
			accumulated += length;
			flow_phase = toe_phase;
			previous_drop = drop;
			previous_impact_strength = impact_strength;
			continue;
		}
		if (segment.steps == 0) {
			continue;
		}
		if (rows.is_empty()) {
			rows.push_back({ from, segment.from_width, accumulated, receiving_tangent });
			receiving_tangent = Vector3();
		}
		for (int j = 1; j <= segment.steps; ++j) {
			const real_t t = real_t(j) / segment.steps;
			const Vector3 position = segment.position_at(t);
			accumulated += rows[rows.size() - 1].position.distance_to(position);
			rows.push_back({ position, segment.width_at(t), accumulated, Vector3() });
		}
	}
	assign_rapid_flow(rows, flow_speed, previous_drop, 0.0, previous_impact_strength, flow_phase);
	if (!contacts.is_empty()) {
		find_rock_reach(rows, flow_speed, contacts);
		add_rock_contacts(generated, contacts, cascade_foam_texture);
	}
	add_river_reach(generated, rows, water_material, visibility_distance);
}

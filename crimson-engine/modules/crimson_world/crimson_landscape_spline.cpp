#include "crimson_landscape_spline.h"

#include "crimson_terrain.h"

#include "core/config/engine.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "scene/3d/mesh_instance_3d.h"

namespace {
void queue_parent_spline_update(Node *p_node) {
	if (CrimsonLandscapeSpline *graph = Object::cast_to<CrimsonLandscapeSpline>(p_node->get_parent())) {
		graph->queue_update();
	}
}

Vector3 spline_forward(const Basis &p_basis) {
	return -p_basis.get_column(2).normalized();
}

Basis spline_orientation(const Vector3 &p_direction) {
	const Vector3 up = Math::abs(p_direction.normalized().y) > 0.999 ? Vector3(0, 0, 1) : Vector3(0, 1, 0);
	return Basis::looking_at(p_direction, up);
}

real_t spline_roll(const Basis &p_basis) {
	const Vector3 direction = spline_forward(p_basis);
	const Vector3 flat_right = direction.cross(Vector3(0, 1, 0)).normalized();
	return flat_right.signed_angle_to(p_basis.get_column(0).normalized(), direction);
}

#ifdef TOOLS_ENABLED
double evaluate_polynomial(const double *p_coefficients, int p_degree, double p_t) {
	double value = p_coefficients[p_degree];
	for (int power = p_degree - 1; power >= 0; --power) {
		value = value * p_t + p_coefficients[power];
	}
	return value;
}

void unit_interval_roots(const double *p_coefficients, int p_degree, Vector<double> &r_roots) {
	if (p_degree <= 0) {
		return;
	}
	if (p_coefficients[p_degree] == 0.0) {
		unit_interval_roots(p_coefficients, p_degree - 1, r_roots);
		return;
	}
	if (p_degree == 1) {
		const double t = -p_coefficients[0] / p_coefficients[1];
		if (t > 0.0 && t < 1.0) {
			r_roots.push_back(t);
		}
		return;
	}
	double derivative[5] = {};
	double scale = 0.0;
	for (int power = 1; power <= p_degree; ++power) {
		derivative[power - 1] = power * p_coefficients[power];
		scale += Math::abs(p_coefficients[power]);
	}
	Vector<double> boundaries;
	unit_interval_roots(derivative, p_degree - 1, boundaries);
	boundaries.push_back(1.0);
	double from = 0.0;
	double previous = p_coefficients[0];
	for (double to : boundaries) {
		const double next = evaluate_polynomial(p_coefficients, p_degree, to);
		if (previous * next < 0.0) {
			double lo = from;
			double hi = to;
			for (int step = 0; step < 48; ++step) {
				const double middle = (lo + hi) * 0.5;
				const double sample = evaluate_polynomial(p_coefficients, p_degree, middle);
				if (previous * sample > 0.0) {
					lo = middle;
				} else {
					hi = middle;
				}
			}
			r_roots.push_back((lo + hi) * 0.5);
		}
		if (to < 1.0 && Math::abs(next) <= scale * 1e-12) {
			r_roots.push_back(to);
		}
		from = to;
		previous = next;
	}
}

real_t nearest_curve_parameter(const CrimsonLandscapeSplineCurve &p_curve, const Vector3 &p_hit) {
	const Vector3 origin = p_curve.from - p_hit;
	const Vector3 linear = p_curve.tangent_start;
	const Vector3 displacement = p_curve.to - p_curve.from;
	const Vector3 quadratic = displacement * 3.0 - linear * 2.0 - p_curve.tangent_end;
	const Vector3 cubic = displacement * -2.0 + linear + p_curve.tangent_end;
	const double coefficients[] = {
		origin.dot(linear),
		linear.dot(linear) + 2.0 * origin.dot(quadratic),
		3.0 * (quadratic.dot(linear) + cubic.dot(origin)),
		4.0 * cubic.dot(linear) + 2.0 * quadratic.dot(quadratic),
		5.0 * cubic.dot(quadratic),
		3.0 * cubic.dot(cubic),
	};
	Vector<double> candidates;
	unit_interval_roots(coefficients, 5, candidates);
	const real_t from_distance = p_curve.from.distance_squared_to(p_hit);
	const real_t end_distance = p_curve.to.distance_squared_to(p_hit);
	real_t result = end_distance < from_distance ? 1.0 : 0.0;
	real_t distance = MIN(from_distance, end_distance);
	for (double candidate : candidates) {
		const real_t new_distance = p_curve.at(candidate).distance_squared_to(p_hit);
		if (new_distance < distance) {
			result = candidate;
			distance = new_distance;
		}
	}
	return result;
}
#endif

void spline_cross_section(Vector3 (&r_edges)[4], const Vector3 &p_center, const Vector3 &p_right, real_t p_half_width, const Vector2 &p_falloff) {
	r_edges[0] = p_center - p_right * (p_half_width + p_falloff.x);
	r_edges[1] = p_center - p_right * p_half_width;
	r_edges[2] = p_center + p_right * p_half_width;
	r_edges[3] = p_center + p_right * (p_half_width + p_falloff.y);
}

// An offset curve can run backward through a tight turn. A folded
// boundary cannot define the strip from the centerline to its feather.
void remove_spline_edge_fold(CrimsonLandscapeSpline::Section *p_sections, int p_count, bool p_layer, int p_edge) {
	const auto edge = [&](int p_index) -> Vector3 & {
		return (p_layer ? p_sections[p_index].layer_edges : p_sections[p_index].height_edges)[p_edge];
	};
	for (int index = 0; index + 1 < p_count;) {
		const auto is_reversed = [&](int p_index) {
			return (p_sections[p_index + 1].center - p_sections[p_index].center).dot(edge(p_index + 1) - edge(p_index)) < 0.0;
		};
		if (!is_reversed(index)) {
			++index;
			continue;
		}
		int first = index;
		int last = index + 1;
		while (last + 1 < p_count && is_reversed(last)) {
			++last;
		}
		while (first > 0 && (edge(first) - edge(first - 1)).dot(edge(last) - edge(first - 1)) < 0.0) {
			--first;
		}
		while (last + 1 < p_count && (edge(last) - edge(last + 1)).dot(edge(first) - edge(last + 1)) < 0.0) {
			++last;
		}
		if (first == 0 && last == p_count - 1) {
			return;
		}
		Vector3 collapse;
		if (first == 0) {
			collapse = edge(first++);
		} else if (last == p_count - 1) {
			collapse = edge(last--);
		} else {
			const Vector3 a = edge(first - 1);
			const Vector3 b = edge(last + 1);
			const Vector3 d = edge(first) - a;
			const Vector3 e = edge(last) - b;
			const Vector2 a_span(d.x, d.z);
			const Vector2 b_span(e.x, e.z);
			const real_t denominator = b_span.cross(a_span);
			collapse = Math::abs(denominator) > 0.0001 ? a + d * (b_span.cross(Vector2(b.x - a.x, b.z - a.z)) / denominator) : b.lerp(edge(last), 0.5);
		}
		for (int row = first; row <= last; ++row) {
			edge(row).x = collapse.x;
			edge(row).z = collapse.z;
		}
		index = MAX(index + 1, last + 1);
	}
}
} // namespace

Vector3 CrimsonLandscapeSplineCurve::at(real_t p_t) const {
	const real_t squared = p_t * p_t;
	const real_t cubed = squared * p_t;
	return from * (2 * cubed - 3 * squared + 1) + tangent_start * (cubed - 2 * squared + p_t) +
			to * (-2 * cubed + 3 * squared) + tangent_end * (cubed - squared);
}

Vector3 CrimsonLandscapeSplineCurve::derivative(real_t p_t) const {
	const real_t squared = p_t * p_t;
	return (from - to) * (6 * squared - 6 * p_t) + tangent_start * (3 * squared - 4 * p_t + 1) +
			tangent_end * (3 * squared - 2 * p_t);
}

real_t CrimsonLandscapeSplineCurve::approximate_length(real_t p_from, real_t p_to) const {
	real_t distance = 0.0;
	Vector3 previous = at(p_from);
	for (int i = 1; i <= 4; ++i) {
		const Vector3 next = at(Math::lerp(p_from, p_to, i * real_t(0.25)));
		distance += previous.distance_to(next);
		previous = next;
	}
	return distance;
}

CrimsonLandscapeSplineSocket::CrimsonLandscapeSplineSocket() {
	set_notify_local_transform(true);
}

void CrimsonLandscapeSplineSocket::_notification(int p_what) {
	if (p_what == NOTIFICATION_LOCAL_TRANSFORM_CHANGED || p_what == NOTIFICATION_PATH_RENAMED) {
		if (Node *parent = get_parent()) {
			queue_parent_spline_update(parent);
		}
	}
}

void CrimsonLandscapeSplinePoint::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_static_mesh", "mesh"), &CrimsonLandscapeSplinePoint::set_static_mesh);
	ClassDB::bind_method(D_METHOD("get_static_mesh"), &CrimsonLandscapeSplinePoint::get_static_mesh);
	ClassDB::bind_method(D_METHOD("set_mesh_scale", "scale"), &CrimsonLandscapeSplinePoint::set_mesh_scale);
	ClassDB::bind_method(D_METHOD("get_mesh_scale"), &CrimsonLandscapeSplinePoint::get_mesh_scale);
	ClassDB::bind_method(D_METHOD("set_mesh_vertical_offset", "offset"), &CrimsonLandscapeSplinePoint::set_mesh_vertical_offset);
	ClassDB::bind_method(D_METHOD("get_mesh_vertical_offset"), &CrimsonLandscapeSplinePoint::get_mesh_vertical_offset);
	ClassDB::bind_method(D_METHOD("set_mesh_collision", "enabled"), &CrimsonLandscapeSplinePoint::set_mesh_collision);
	ClassDB::bind_method(D_METHOD("has_mesh_collision"), &CrimsonLandscapeSplinePoint::has_mesh_collision);
	ClassDB::bind_method(D_METHOD("set_mesh_casts_shadow", "enabled"), &CrimsonLandscapeSplinePoint::set_mesh_casts_shadow);
	ClassDB::bind_method(D_METHOD("is_mesh_casting_shadow"), &CrimsonLandscapeSplinePoint::is_mesh_casting_shadow);
	ClassDB::bind_method(D_METHOD("set_raise_terrain", "enabled"), &CrimsonLandscapeSplinePoint::set_raise_terrain);
	ClassDB::bind_method(D_METHOD("is_raising_terrain"), &CrimsonLandscapeSplinePoint::is_raising_terrain);
	ClassDB::bind_method(D_METHOD("set_lower_terrain", "enabled"), &CrimsonLandscapeSplinePoint::set_lower_terrain);
	ClassDB::bind_method(D_METHOD("is_lowering_terrain"), &CrimsonLandscapeSplinePoint::is_lowering_terrain);
	ClassDB::bind_method(D_METHOD("set_paint_layer", "target"), &CrimsonLandscapeSplinePoint::set_paint_layer);
	ClassDB::bind_method(D_METHOD("get_paint_layer"), &CrimsonLandscapeSplinePoint::get_paint_layer);
	ClassDB::bind_method(D_METHOD("set_width", "half_width"), &CrimsonLandscapeSplinePoint::set_width);
	ClassDB::bind_method(D_METHOD("get_width"), &CrimsonLandscapeSplinePoint::get_width);
	ClassDB::bind_method(D_METHOD("set_side_falloff", "falloff"), &CrimsonLandscapeSplinePoint::set_side_falloff);
	ClassDB::bind_method(D_METHOD("get_side_falloff"), &CrimsonLandscapeSplinePoint::get_side_falloff);
	ClassDB::bind_method(D_METHOD("set_end_falloff", "falloff"), &CrimsonLandscapeSplinePoint::set_end_falloff);
	ClassDB::bind_method(D_METHOD("get_end_falloff"), &CrimsonLandscapeSplinePoint::get_end_falloff);
	ClassDB::bind_method(D_METHOD("set_layer_width_ratio", "ratio"), &CrimsonLandscapeSplinePoint::set_layer_width_ratio);
	ClassDB::bind_method(D_METHOD("get_layer_width_ratio"), &CrimsonLandscapeSplinePoint::get_layer_width_ratio);
	ClassDB::bind_method(D_METHOD("set_side_factors", "factors"), &CrimsonLandscapeSplinePoint::set_side_factors);
	ClassDB::bind_method(D_METHOD("get_side_factors"), &CrimsonLandscapeSplinePoint::get_side_factors);
	ClassDB::bind_method(D_METHOD("set_layer_side_factors", "factors"), &CrimsonLandscapeSplinePoint::set_layer_side_factors);
	ClassDB::bind_method(D_METHOD("get_layer_side_factors"), &CrimsonLandscapeSplinePoint::get_layer_side_factors);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "half_width", PROPERTY_HINT_RANGE, "0,100,0.01,or_greater,suffix:m"), "set_width", "get_width");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "side_falloff", PROPERTY_HINT_RANGE, "0,100,0.01,or_greater,suffix:m"), "set_side_falloff", "get_side_falloff");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "end_falloff", PROPERTY_HINT_RANGE, "0,100,0.01,or_greater,suffix:m"), "set_end_falloff", "get_end_falloff");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "layer_width_ratio", PROPERTY_HINT_RANGE, "0,2,0.01,or_greater"), "set_layer_width_ratio", "get_layer_width_ratio");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "side_factors", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_side_factors", "get_side_factors");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "layer_side_factors", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_layer_side_factors", "get_layer_side_factors");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "raise_terrain"), "set_raise_terrain", "is_raising_terrain");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "lower_terrain"), "set_lower_terrain", "is_lowering_terrain");
	ADD_PROPERTY(PropertyInfo(Variant::STRING_NAME, "paint_layer"), "set_paint_layer", "get_paint_layer");
	ADD_GROUP("Spline Mesh", "mesh_");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "mesh_static", PROPERTY_HINT_RESOURCE_TYPE, "Mesh"), "set_static_mesh", "get_static_mesh");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "mesh_scale"), "set_mesh_scale", "get_mesh_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "mesh_vertical_offset", PROPERTY_HINT_RANGE, "-100,100,0.01,or_less,or_greater,suffix:m"), "set_mesh_vertical_offset", "get_mesh_vertical_offset");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "mesh_collision"), "set_mesh_collision", "has_mesh_collision");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "mesh_casts_shadow"), "set_mesh_casts_shadow", "is_mesh_casting_shadow");
}

void CrimsonLandscapeSplinePoint::set_width(real_t p_value) {
	ERR_FAIL_COND(!Math::is_finite(p_value));
	width = MAX(0.0, p_value);
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplinePoint::set_layer_width_ratio(real_t p_value) {
	ERR_FAIL_COND(!Math::is_finite(p_value));
	layer_width_ratio = MAX(0.0, p_value);
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplinePoint::set_side_falloff(real_t p_value) {
	ERR_FAIL_COND(!Math::is_finite(p_value));
	side_falloff = MAX(0.0, p_value);
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplinePoint::set_end_falloff(real_t p_value) {
	ERR_FAIL_COND(!Math::is_finite(p_value));
	end_falloff = MAX(0.0, p_value);
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplinePoint::set_side_factors(const Vector2 &p_value) {
	ERR_FAIL_COND(!p_value.is_finite());
	side_factors = p_value.clamp(Vector2(), Vector2(1, 1));
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplinePoint::set_layer_side_factors(const Vector2 &p_value) {
	ERR_FAIL_COND(!p_value.is_finite());
	layer_side_factors = p_value.clamp(Vector2(), Vector2(1, 1));
	queue_parent_spline_update(this);
}

CrimsonLandscapeSplinePoint::CrimsonLandscapeSplinePoint() {
	set_notify_local_transform(true);
	connect(SNAME("child_order_changed"), callable_mp(this, &CrimsonLandscapeSplinePoint::_sockets_changed));
}

void CrimsonLandscapeSplinePoint::_sockets_changed() {
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplinePoint::_notification(int p_what) {
	if (p_what == NOTIFICATION_LOCAL_TRANSFORM_CHANGED) {
		queue_parent_spline_update(this);
	}
}

void CrimsonLandscapeSplinePoint::set_static_mesh(const Ref<Mesh> &p_mesh) {
	static_mesh = p_mesh;
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplinePoint::set_mesh_scale(const Vector3 &p_scale) {
	ERR_FAIL_COND(!p_scale.is_finite());
	mesh_scale = p_scale;
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplinePoint::set_mesh_vertical_offset(real_t p_offset) {
	ERR_FAIL_COND(!Math::is_finite(p_offset));
	mesh_vertical_offset = p_offset;
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplinePoint::set_mesh_collision(bool p_enabled) {
	mesh_collision = p_enabled;
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplinePoint::set_mesh_casts_shadow(bool p_enabled) {
	mesh_casts_shadow = p_enabled;
	queue_parent_spline_update(this);
}

real_t CrimsonLandscapeSplinePoint::get_spline_roll() const {
	return spline_roll(get_basis());
}

StringName CrimsonLandscapeSplinePoint::choose_connection_socket(const Vector3 &p_destination) const {
	if (static_mesh.is_null()) {
		return StringName();
	}
	const real_t distance_to_point = p_destination.distance_to(get_position());
	real_t best_score = -Math::INF;
	StringName best;
	for (int i = 0; i < get_child_count(); ++i) {
		const CrimsonLandscapeSplineSocket *socket = Object::cast_to<CrimsonLandscapeSplineSocket>(get_child(i));
		if (!socket) {
			continue;
		}
		const Transform3D connection = get_connection_transform(socket->get_name());
		const Vector3 delta = p_destination - connection.origin;
		const real_t score = (distance_to_point - delta.length()) * Math::abs(spline_forward(connection.basis).dot(delta));
		if (score > best_score) {
			best = socket->get_name();
			best_score = score;
		}
	}
	return best;
}

const CrimsonLandscapeSplineSocket *CrimsonLandscapeSplinePoint::_get_connection_socket(const StringName &p_socket) const {
	if (static_mesh.is_null() || p_socket.is_empty()) {
		return nullptr;
	}
	const CrimsonLandscapeSplineSocket *socket = Object::cast_to<CrimsonLandscapeSplineSocket>(get_node_or_null(NodePath(p_socket)));
	return socket && socket->get_parent() == this ? socket : nullptr;
}

Basis CrimsonLandscapeSplinePoint::get_connection_local_basis(const StringName &p_socket) const {
	const CrimsonLandscapeSplineSocket *socket = _get_connection_socket(p_socket);
	return socket ? socket->get_basis().orthonormalized() : Basis();
}

Transform3D CrimsonLandscapeSplinePoint::get_connection_transform(const StringName &p_socket) const {
	const CrimsonLandscapeSplineSocket *socket = _get_connection_socket(p_socket);
	if (!socket) {
		return get_transform();
	}
	const Basis rotation = get_basis().orthonormalized();
	return Transform3D(rotation * socket->get_basis(), get_position() + rotation.xform(socket->get_position() * mesh_scale));
}

void CrimsonLandscapeSplinePoint::set_raise_terrain(bool p_enabled) {
	raise_terrain = p_enabled;
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplinePoint::set_lower_terrain(bool p_enabled) {
	lower_terrain = p_enabled;
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplinePoint::set_paint_layer(const StringName &p_target) {
	paint_layer = p_target;
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplinePoint::rebuild_static_mesh() {
	MeshInstance3D *instance = ObjectDB::get_instance<MeshInstance3D>(mesh_preview);
	if (static_mesh.is_null()) {
		if (instance) {
			remove_child(instance);
			memdelete(instance);
			mesh_preview = ObjectID();
			mesh_preview_collision = ObjectID();
		}
		return;
	}
	if (!instance) {
		instance = memnew(MeshInstance3D);
		instance->set_name("SplineControlMesh");
		add_child(instance, false, INTERNAL_MODE_BACK);
		mesh_preview = instance->get_instance_id();
	}
	const bool mesh_changed = instance->get_mesh() != static_mesh;
	if (mesh_changed) {
		instance->set_mesh(static_mesh);
	}
	instance->set_scale(mesh_scale);
	instance->set_cast_shadows_setting(mesh_casts_shadow ? GeometryInstance3D::SHADOW_CASTING_SETTING_ON : GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	Node *collision = ObjectDB::get_instance<Node>(mesh_preview_collision);
	if (collision && (mesh_changed || !mesh_collision)) {
		instance->remove_child(collision);
		memdelete(collision);
		collision = nullptr;
		mesh_preview_collision = ObjectID();
	}
	if (!collision && mesh_collision) {
		if (Node *body = instance->create_trimesh_collision_node()) {
			instance->add_child(body, false, INTERNAL_MODE_BACK);
			mesh_preview_collision = body->get_instance_id();
		}
	}
}

void CrimsonLandscapeSplinePoint::inherit_profile(const CrimsonLandscapeSplinePoint &p_source) {
	width = p_source.width;
	layer_width_ratio = p_source.layer_width_ratio;
	side_falloff = p_source.side_falloff;
	end_falloff = p_source.end_falloff;
	side_factors = p_source.side_factors;
	layer_side_factors = p_source.layer_side_factors;
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplineSegment::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_mesh_entries", "meshes"), &CrimsonLandscapeSplineSegment::set_mesh_entries);
	ClassDB::bind_method(D_METHOD("get_mesh_entries"), &CrimsonLandscapeSplineSegment::get_mesh_entries);
	ClassDB::bind_method(D_METHOD("set_mesh_seed", "seed"), &CrimsonLandscapeSplineSegment::set_mesh_seed);
	ClassDB::bind_method(D_METHOD("get_mesh_seed"), &CrimsonLandscapeSplineSegment::get_mesh_seed);
	ClassDB::bind_method(D_METHOD("set_mesh_collision", "enabled"), &CrimsonLandscapeSplineSegment::set_mesh_collision);
	ClassDB::bind_method(D_METHOD("has_mesh_collision"), &CrimsonLandscapeSplineSegment::has_mesh_collision);
	ClassDB::bind_method(D_METHOD("set_mesh_casts_shadow", "enabled"), &CrimsonLandscapeSplineSegment::set_mesh_casts_shadow);
	ClassDB::bind_method(D_METHOD("is_mesh_casting_shadow"), &CrimsonLandscapeSplineSegment::is_mesh_casting_shadow);
	ClassDB::bind_method(D_METHOD("set_start_path", "path"), &CrimsonLandscapeSplineSegment::set_start_path);
	ClassDB::bind_method(D_METHOD("get_start_path"), &CrimsonLandscapeSplineSegment::get_start_path);
	ClassDB::bind_method(D_METHOD("set_end_path", "path"), &CrimsonLandscapeSplineSegment::set_end_path);
	ClassDB::bind_method(D_METHOD("get_end_path"), &CrimsonLandscapeSplineSegment::get_end_path);
	ClassDB::bind_method(D_METHOD("set_start_socket", "name"), &CrimsonLandscapeSplineSegment::set_start_socket);
	ClassDB::bind_method(D_METHOD("get_start_socket"), &CrimsonLandscapeSplineSegment::get_start_socket);
	ClassDB::bind_method(D_METHOD("set_end_socket", "name"), &CrimsonLandscapeSplineSegment::set_end_socket);
	ClassDB::bind_method(D_METHOD("get_end_socket"), &CrimsonLandscapeSplineSegment::get_end_socket);
	ClassDB::bind_method(D_METHOD("get_connection_transform", "end"), &CrimsonLandscapeSplineSegment::get_connection_transform);
	ClassDB::bind_method(D_METHOD("set_tangent_lengths", "lengths"), &CrimsonLandscapeSplineSegment::set_tangent_lengths);
	ClassDB::bind_method(D_METHOD("get_tangent_lengths"), &CrimsonLandscapeSplineSegment::get_tangent_lengths);
	ClassDB::bind_method(D_METHOD("set_raise_terrain", "enabled"), &CrimsonLandscapeSplineSegment::set_raise_terrain);
	ClassDB::bind_method(D_METHOD("is_raising_terrain"), &CrimsonLandscapeSplineSegment::is_raising_terrain);
	ClassDB::bind_method(D_METHOD("set_lower_terrain", "enabled"), &CrimsonLandscapeSplineSegment::set_lower_terrain);
	ClassDB::bind_method(D_METHOD("is_lowering_terrain"), &CrimsonLandscapeSplineSegment::is_lowering_terrain);
	ClassDB::bind_method(D_METHOD("set_paint_layer", "target"), &CrimsonLandscapeSplineSegment::set_paint_layer);
	ClassDB::bind_method(D_METHOD("get_paint_layer"), &CrimsonLandscapeSplineSegment::get_paint_layer);
	ClassDB::bind_method(D_METHOD("get_endpoint", "index"), &CrimsonLandscapeSplineSegment::get_endpoint);
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "start_path", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_start_path", "get_start_path");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "end_path", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_end_path", "get_end_path");
	ADD_PROPERTY(PropertyInfo(Variant::STRING_NAME, "start_socket"), "set_start_socket", "get_start_socket");
	ADD_PROPERTY(PropertyInfo(Variant::STRING_NAME, "end_socket"), "set_end_socket", "get_end_socket");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "tangent_lengths", PROPERTY_HINT_RANGE, "-1000,1000,0.01,or_less,or_greater,suffix:m"), "set_tangent_lengths", "get_tangent_lengths");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "raise_terrain"), "set_raise_terrain", "is_raising_terrain");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "lower_terrain"), "set_lower_terrain", "is_lowering_terrain");
	ADD_PROPERTY(PropertyInfo(Variant::STRING_NAME, "paint_layer"), "set_paint_layer", "get_paint_layer");
	ADD_GROUP("Spline Meshes", "mesh_");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "mesh_entries", PROPERTY_HINT_ARRAY_TYPE, "CrimsonLandscapeSplineMesh"), "set_mesh_entries", "get_mesh_entries");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "mesh_seed"), "set_mesh_seed", "get_mesh_seed");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "mesh_collision"), "set_mesh_collision", "has_mesh_collision");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "mesh_casts_shadow"), "set_mesh_casts_shadow", "is_mesh_casting_shadow");
}

CrimsonLandscapeSplineSegment::CrimsonLandscapeSplineSegment() {
	mesh_seed = Math::rand() & 0x7fffffffU;
}

void CrimsonLandscapeSplineSegment::_notification(int p_what) {
	if (p_what == NOTIFICATION_UNPARENTED) {
		if (Node *preview = ObjectDB::get_instance<Node>(mesh_preview)) {
			preview->queue_free();
			mesh_preview = ObjectID();
		}
	}
}

void CrimsonLandscapeSplineSegment::_mesh_entry_changed() {
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplineSegment::set_mesh_entries(const TypedArray<CrimsonLandscapeSplineMesh> &p_meshes) {
	const Callable changed = callable_mp(this, &CrimsonLandscapeSplineSegment::_mesh_entry_changed);
	for (int i = 0; i < mesh_entries.size(); ++i) {
		const Ref<CrimsonLandscapeSplineMesh> entry = mesh_entries[i];
		if (entry.is_valid() && entry->is_connected(CoreStringName(changed), changed)) {
			entry->disconnect_changed(changed);
		}
	}
	mesh_entries = p_meshes;
	for (int i = 0; i < mesh_entries.size(); ++i) {
		const Ref<CrimsonLandscapeSplineMesh> entry = mesh_entries[i];
		if (entry.is_valid() && !entry->is_connected(CoreStringName(changed), changed)) {
			entry->connect_changed(changed);
		}
	}
	_mesh_entry_changed();
}

void CrimsonLandscapeSplineSegment::set_mesh_seed(int64_t p_seed) {
	mesh_seed = p_seed;
	_mesh_entry_changed();
}

void CrimsonLandscapeSplineSegment::set_mesh_collision(bool p_enabled) {
	mesh_collision = p_enabled;
	_mesh_entry_changed();
}

void CrimsonLandscapeSplineSegment::set_mesh_casts_shadow(bool p_enabled) {
	mesh_casts_shadow = p_enabled;
	_mesh_entry_changed();
}

void CrimsonLandscapeSplineSegment::clear_generated_meshes() {
	if (Node *preview = ObjectDB::get_instance<Node>(mesh_preview)) {
		while (preview->get_child_count(true) > 0) {
			Node *child = preview->get_child(0, true);
			preview->remove_child(child);
			memdelete(child);
		}
	}
}

void CrimsonLandscapeSplineSegment::add_generated_mesh(const Ref<ArrayMesh> &p_mesh, const Vector3 &p_position) {
	CrimsonLandscapeSpline *graph = Object::cast_to<CrimsonLandscapeSpline>(get_parent());
	ERR_FAIL_NULL(graph);
	Node3D *preview = ObjectDB::get_instance<Node3D>(mesh_preview);
	if (!preview) {
		preview = memnew(Node3D);
		preview->set_name(get_name());
		graph->get_generated_mesh_root()->add_child(preview);
		mesh_preview = preview->get_instance_id();
	}
	MeshInstance3D *instance = memnew(MeshInstance3D);
	instance->set_mesh(p_mesh);
	instance->set_position(p_position);
	instance->set_cast_shadows_setting(mesh_casts_shadow ? GeometryInstance3D::SHADOW_CASTING_SETTING_ON : GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	preview->add_child(instance, false, INTERNAL_MODE_BACK);
	if (mesh_collision) {
		if (Node *body = instance->create_trimesh_collision_node()) {
			instance->add_child(body, false, INTERNAL_MODE_BACK);
		}
	}
}

void CrimsonLandscapeSplineSegment::set_tangent_lengths(const Vector2 &p_value) {
	ERR_FAIL_COND(!p_value.is_finite());
	tangent_lengths = p_value;
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplineSegment::set_start_path(const NodePath &p_path) {
	start_path = p_path;
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplineSegment::set_end_path(const NodePath &p_path) {
	end_path = p_path;
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplineSegment::set_start_socket(const StringName &p_socket) {
	start_socket = p_socket;
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplineSegment::set_end_socket(const StringName &p_socket) {
	end_socket = p_socket;
	queue_parent_spline_update(this);
}

Transform3D CrimsonLandscapeSplineSegment::get_connection_transform(int p_index) const {
	const CrimsonLandscapeSplinePoint *point = get_endpoint(p_index);
	return point ? point->get_connection_transform(p_index == 0 ? start_socket : end_socket) : Transform3D();
}

real_t CrimsonLandscapeSplineSegment::get_connection_roll(int p_index) const {
	return spline_roll(get_connection_transform(p_index).basis);
}

void CrimsonLandscapeSplineSegment::set_raise_terrain(bool p_value) {
	raise_terrain = p_value;
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplineSegment::set_lower_terrain(bool p_value) {
	lower_terrain = p_value;
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSplineSegment::set_paint_layer(const StringName &p_value) {
	paint_layer = p_value;
	queue_parent_spline_update(this);
}

CrimsonLandscapeSplinePoint *CrimsonLandscapeSplineSegment::get_endpoint(int p_index) const {
	ERR_FAIL_INDEX_V(p_index, 2, nullptr);
	Node *parent = get_parent();
	const NodePath &path = p_index == 0 ? start_path : end_path;
	if (!parent || path.is_empty()) {
		return nullptr;
	}
	CrimsonLandscapeSplinePoint *point = Object::cast_to<CrimsonLandscapeSplinePoint>(get_node_or_null(path));
	return point && point->get_parent() == parent ? point : nullptr;
}

void CrimsonLandscapeSplineSegment::inherit_profile(const CrimsonLandscapeSplineSegment &p_source) {
	raise_terrain = p_source.raise_terrain;
	lower_terrain = p_source.lower_terrain;
	paint_layer = p_source.paint_layer;
	mesh_collision = p_source.mesh_collision;
	mesh_casts_shadow = p_source.mesh_casts_shadow;
	set_mesh_entries(p_source.mesh_entries);
	queue_parent_spline_update(this);
}

void CrimsonLandscapeSpline::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_resolution", "spacing"), &CrimsonLandscapeSpline::set_resolution);
	ClassDB::bind_method(D_METHOD("get_resolution"), &CrimsonLandscapeSpline::get_resolution);
	ClassDB::bind_method(D_METHOD("add_control_point", "local_position"), &CrimsonLandscapeSpline::add_control_point);
	ClassDB::bind_method(D_METHOD("connect_control_points", "start", "end"), &CrimsonLandscapeSpline::connect_control_points);
	ClassDB::bind_method(D_METHOD("get_control_points"), &CrimsonLandscapeSpline::get_control_points);
	ClassDB::bind_method(D_METHOD("get_segments"), &CrimsonLandscapeSpline::get_segments);
	ClassDB::bind_method(D_METHOD("sample_segment", "segment"), &CrimsonLandscapeSpline::sample_segment);
#ifdef TOOLS_ENABLED
	ClassDB::bind_method(D_METHOD("apply_to_terrain"), &CrimsonLandscapeSpline::apply_to_terrain);
#endif
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "resolution", PROPERTY_HINT_RANGE, "0.01,50,0.01,or_greater,suffix:m"), "set_resolution", "get_resolution");
}

void CrimsonLandscapeSpline::set_resolution(real_t p_value) {
	ERR_FAIL_COND(!Math::is_finite(p_value) || p_value <= 0.0);
	resolution = p_value;
	queue_update();
}

CrimsonLandscapeSpline::CrimsonLandscapeSpline() {
	set_notify_local_transform(true);
	connect(SNAME("child_order_changed"), callable_mp(this, &CrimsonLandscapeSpline::queue_update));
}

void CrimsonLandscapeSpline::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE || p_what == NOTIFICATION_LOCAL_TRANSFORM_CHANGED) {
		queue_update();
	}
#ifdef TOOLS_ENABLED
	if (p_what == NOTIFICATION_ENTER_TREE || p_what == NOTIFICATION_EXIT_TREE) {
		if (CrimsonTerrain *terrain = get_terrain()) {
			const Callable changed = callable_mp(this, &CrimsonLandscapeSpline::queue_update);
			if (p_what == NOTIFICATION_ENTER_TREE && !terrain->is_connected(SNAME("landscape_spline_height_layer_changed"), changed)) {
				terrain->connect(SNAME("landscape_spline_height_layer_changed"), changed);
			} else if (p_what == NOTIFICATION_EXIT_TREE) {
				if (terrain->is_connected(SNAME("landscape_spline_height_layer_changed"), changed)) {
					terrain->disconnect(SNAME("landscape_spline_height_layer_changed"), changed);
				}
				terrain->queue_landscape_spline_layer_update();
			}
		}
	}
#endif
}

void CrimsonLandscapeSpline::queue_update() {
	if (!update_queued && is_inside_tree()) {
		update_queued = true;
		callable_mp(this, &CrimsonLandscapeSpline::_flush_update).call_deferred();
	}
}

void CrimsonLandscapeSpline::_flush_update() {
	update_queued = false;
	if (!is_inside_tree()) {
		return;
	}
	for (int i = 0; i < get_child_count(); ++i) {
		Node *child = get_child(i);
		if (CrimsonLandscapeSplinePoint *point = Object::cast_to<CrimsonLandscapeSplinePoint>(child)) {
			point->rebuild_static_mesh();
		} else if (CrimsonLandscapeSplineSegment *segment = Object::cast_to<CrimsonLandscapeSplineSegment>(child)) {
			rebuild_landscape_spline_segment_meshes(*this, *segment);
		}
	}
#ifdef TOOLS_ENABLED
	if (CrimsonTerrain *terrain = get_terrain()) {
		terrain->queue_landscape_spline_layer_update();
	}
#endif
}

Node3D *CrimsonLandscapeSpline::get_generated_mesh_root() {
	Node3D *preview = ObjectDB::get_instance<Node3D>(generated_mesh_root);
	if (!preview) {
		preview = memnew(Node3D);
		preview->set_name("SplineMeshes");
		add_child(preview, false, INTERNAL_MODE_BACK);
		generated_mesh_root = preview->get_instance_id();
	}
	return preview;
}

CrimsonLandscapeSplinePoint *CrimsonLandscapeSpline::add_control_point(const Vector3 &p_local_position) {
	ERR_FAIL_COND_V(!p_local_position.is_finite(), nullptr);
	CrimsonLandscapeSplinePoint *point = memnew(CrimsonLandscapeSplinePoint);
	point->set_name("ControlPoint");
	point->set_position(p_local_position);
	add_child(point, true);
	if (Node *owner = get_owner()) {
		point->set_owner(owner);
	}
	return point;
}

CrimsonLandscapeSplineSegment *CrimsonLandscapeSpline::connect_control_points(CrimsonLandscapeSplinePoint *p_start, CrimsonLandscapeSplinePoint *p_end) {
	if (!p_start || !p_end || p_start == p_end || p_start->get_parent() != this || p_end->get_parent() != this) {
		return nullptr;
	}
	const Vector<CrimsonLandscapeSplineSegment *> existing = get_connections(p_start);
	for (const CrimsonLandscapeSplineSegment *edge : existing) {
		if (edge->get_endpoint(0) == p_end || edge->get_endpoint(1) == p_end) {
			return nullptr;
		}
	}
	const StringName first_socket = p_start->choose_connection_socket(p_end->get_position());
	const Transform3D first_connection = p_start->get_connection_transform(first_socket);
	const StringName last_socket = p_end->choose_connection_socket(first_connection.origin);
	const Transform3D last_connection = p_end->get_connection_transform(last_socket);
	const Vector3 direction = last_connection.origin - first_connection.origin;
	const real_t length = direction.length();
	if (!Math::is_finite(length) || length <= CMP_EPSILON) {
		return nullptr;
	}
	CrimsonLandscapeSplineSegment *segment = memnew(CrimsonLandscapeSplineSegment);
	segment->set_name("Segment");
	add_child(segment, true);
	segment->set_start_path(segment->get_path_to(p_start));
	segment->set_end_path(segment->get_path_to(p_end));
	segment->set_start_socket(first_socket);
	segment->set_end_socket(last_socket);
	segment->set_tangent_lengths(Vector2(first_socket.is_empty() && spline_forward(first_connection.basis).dot(direction) < 0.0 ? -length : length,
			last_socket.is_empty() && spline_forward(last_connection.basis).dot(-direction) < 0.0 ? -length : length));
	if (!existing.is_empty()) {
		segment->inherit_profile(*existing[0]);
	} else {
		const Vector<CrimsonLandscapeSplineSegment *> other = get_connections(p_end);
		if (other.size() > 1) {
			segment->inherit_profile(*other[0]);
		}
	}
	if (Node *owner = get_owner()) {
		segment->set_owner(owner);
	}
	return segment;
}

void CrimsonLandscapeSpline::orient_control_point(CrimsonLandscapeSplinePoint *p_point) {
	const Vector<CrimsonLandscapeSplineSegment *> edges = get_connections(p_point);
	if (!p_point || edges.is_empty()) {
		return;
	}
	const Vector3 rotation = p_point->get_basis().get_euler_normalized();
	Vector3 total;
	int valid = 0;
	for (const CrimsonLandscapeSplineSegment *segment : edges) {
		const int index = segment->get_endpoint(0) == p_point ? 0 : 1;
		const CrimsonLandscapeSplinePoint *other = segment->get_endpoint(1 - index);
		if (!other) {
			continue;
		}
		const Transform3D near = segment->get_connection_transform(index);
		const Transform3D far = segment->get_connection_transform(1 - index);
		const Vector3 offset = far.origin - near.origin;
		const Vector3 direction_rotation(
				Math::atan2(offset.y, Vector2(offset.x, offset.z).length()),
				offset.x == 0 && offset.z == 0 ? 0 : Math::atan2(-offset.x, -offset.z),
				0);
		const StringName socket = index == 0 ? segment->get_start_socket() : segment->get_end_socket();
		Basis local_basis = p_point->get_connection_local_basis(socket);
		if (segment->get_tangent_lengths()[index] < 0.0) {
			local_basis = local_basis * Basis(Vector3(0, 1, 0), Math::PI);
		}
		const Vector3 target = (Basis::from_euler(direction_rotation) * local_basis.transposed()).get_euler();
		for (int axis = 0; axis < 3; ++axis) {
			total[axis] += Math::angle_difference(rotation[axis], target[axis]);
		}
		++valid;
	}
	if (valid > 0) {
		const Basis oriented = Basis::from_euler(rotation + total / valid);
		p_point->set_rotation(oriented.get_euler(p_point->get_rotation_order()));
	}
}

TypedArray<CrimsonLandscapeSplinePoint> CrimsonLandscapeSpline::get_control_points() const {
	TypedArray<CrimsonLandscapeSplinePoint> points;
	for (int i = 0; i < get_child_count(); ++i) {
		if (CrimsonLandscapeSplinePoint *point = Object::cast_to<CrimsonLandscapeSplinePoint>(get_child(i))) {
			points.push_back(point);
		}
	}
	return points;
}

TypedArray<CrimsonLandscapeSplineSegment> CrimsonLandscapeSpline::get_segments() const {
	TypedArray<CrimsonLandscapeSplineSegment> segments;
	for (int i = 0; i < get_child_count(); ++i) {
		if (CrimsonLandscapeSplineSegment *segment = Object::cast_to<CrimsonLandscapeSplineSegment>(get_child(i))) {
			segments.push_back(segment);
		}
	}
	return segments;
}

Vector<CrimsonLandscapeSplineSegment *> CrimsonLandscapeSpline::get_connections(const CrimsonLandscapeSplinePoint *p_point) const {
	Vector<CrimsonLandscapeSplineSegment *> connections;
	if (!p_point || p_point->get_parent() != this) {
		return connections;
	}
	for (int i = 0; i < get_child_count(); ++i) {
		CrimsonLandscapeSplineSegment *segment = Object::cast_to<CrimsonLandscapeSplineSegment>(get_child(i));
		if (segment && (segment->get_endpoint(0) == p_point || segment->get_endpoint(1) == p_point)) {
			connections.push_back(segment);
		}
	}
	return connections;
}

bool CrimsonLandscapeSpline::get_segment_curve(const CrimsonLandscapeSplineSegment *p_segment, CrimsonLandscapeSplineCurve &r_curve) const {
	if (!p_segment || p_segment->get_parent() != this) {
		return false;
	}
	const CrimsonLandscapeSplinePoint *start = p_segment->get_endpoint(0);
	const CrimsonLandscapeSplinePoint *end = p_segment->get_endpoint(1);
	if (!start || !end) {
		return false;
	}
	const Vector2 tangents = p_segment->get_tangent_lengths();
	const Transform3D first = p_segment->get_connection_transform(0);
	const Transform3D last = p_segment->get_connection_transform(1);
	r_curve = { first.origin, last.origin, spline_forward(first.basis) * tangents.x, -spline_forward(last.basis) * tangents.y };
	return true;
}

Vector<CrimsonLandscapeSpline::Section> CrimsonLandscapeSpline::evaluate_segment(const CrimsonLandscapeSplineSegment *p_segment) const {
	Vector<Section> sections;
	CrimsonLandscapeSplineCurve curve;
	if (!get_segment_curve(p_segment, curve)) {
		return sections;
	}
	const CrimsonLandscapeSplinePoint *start = p_segment->get_endpoint(0);
	const CrimsonLandscapeSplinePoint *end = p_segment->get_endpoint(1);
	if (!start || !end) {
		return sections;
	}
	const Vector2 tangents = p_segment->get_tangent_lengths();
	const real_t length = curve.approximate_length(0.0, 1.0);
	if (length <= CMP_EPSILON || !Math::is_finite(length)) {
		return sections;
	}
	const int steps = int(CLAMP(Math::ceil(length / resolution), 1.0, 1000.0));
	ERR_FAIL_COND_V(sections.resize(steps + 1) != OK, sections);
	real_t start_fade = get_connections(start).size() == 1 ? start->get_end_falloff() / length : 0.0;
	real_t end_fade = get_connections(end).size() == 1 ? end->get_end_falloff() / length : 0.0;
	const real_t fade_limit = MAX(1.0, start_fade + end_fade);
	start_fade /= fade_limit;
	end_fade /= fade_limit;
	const real_t start_roll = p_segment->get_connection_roll(0) * (tangents.x > 0.0 ? 1.0 : -1.0);
	const real_t end_roll = p_segment->get_connection_roll(1) * (tangents.y > 0.0 ? -1.0 : 1.0);
	const Vector2 start_sides = start->get_side_factors() * start->get_side_falloff();
	const Vector2 end_sides = end->get_side_factors() * end->get_side_falloff();
	const Vector2 start_layer_sides = start->get_layer_side_factors() * start->get_side_falloff();
	const Vector2 end_layer_sides = end->get_layer_side_factors() * end->get_side_falloff();
	Section *outputs = sections.ptrw();
	for (int i = 0; i <= steps; ++i) {
		const real_t t = real_t(i) / steps;
		const real_t eased = 0.5 - 0.5 * Math::cos(t * Math::PI);
		const Vector3 center = curve.at(t);
		const Vector3 tangent = curve.derivative(t).normalized();
		const real_t roll = Math::lerp(start_roll, end_roll, eased);
		const Vector3 lateral = tangent.cross(Vector3(0, 1, 0)).normalized();
		const Vector3 right = tangent.is_zero_approx() ? Vector3() : lateral.rotated(tangent, roll);
		Section &sample = outputs[i];
		sample.center = center;
		sample.end_alpha = MIN(start_fade > 0.0 ? t / start_fade : 1.0, end_fade > 0.0 ? (1.0 - t) / end_fade : 1.0);
		spline_cross_section(sample.height_edges, center, right, Math::lerp(start->get_width(), end->get_width(), eased), start_sides.lerp(end_sides, eased));
		const real_t first_layer_width = start->get_width() * start->get_layer_width_ratio();
		const real_t last_layer_width = end->get_width() * end->get_layer_width_ratio();
		spline_cross_section(sample.layer_edges, center, right, Math::lerp(first_layer_width, last_layer_width, eased), start_layer_sides.lerp(end_layer_sides, eased));
	}
	for (int side = 0; side < 4; ++side) {
		remove_spline_edge_fold(outputs, sections.size(), false, side);
		remove_spline_edge_fold(outputs, sections.size(), true, side);
	}
	return sections;
}

Vector<CrimsonLandscapeSpline::Section> CrimsonLandscapeSpline::evaluate_junction(const CrimsonLandscapeSplinePoint *p_point) const {
	Vector<Section> sections;
	if (!p_point || p_point->get_static_mesh().is_null()) {
		return sections;
	}
	struct AngularSection {
		real_t yaw;
		Section profile;
		bool operator<(const AngularSection &p_other) const { return yaw < p_other.yaw; }
	};
	Vector<AngularSection> sorted;
	const Vector3 origin = p_point->get_position();
	const Vector2 height_side = p_point->get_side_factors() * p_point->get_side_falloff();
	const Vector2 paint_side = p_point->get_layer_side_factors() * p_point->get_side_falloff();
	for (const CrimsonLandscapeSplineSegment *segment : get_connections(p_point)) {
		const int end = segment->get_endpoint(0) == p_point ? 0 : 1;
		const Transform3D connection = segment->get_connection_transform(end);
		const Vector3 direction = spline_forward(connection.basis);
		const Vector3 right = direction.cross(Vector3(0, 1, 0)).normalized().rotated(direction, segment->get_connection_roll(end));
		const Vector3 offset = connection.origin - origin;
		AngularSection entry{ Math::atan2(offset.z, offset.x), {} };
		entry.profile.center = connection.origin;
		spline_cross_section(entry.profile.height_edges, connection.origin, right, p_point->get_width(), height_side);
		spline_cross_section(entry.profile.layer_edges, connection.origin, right, p_point->get_width() * p_point->get_layer_width_ratio(), paint_side);
		sorted.push_back(entry);
	}
	sorted.sort();
	for (const AngularSection &entry : sorted) {
		sections.push_back(entry.profile);
	}
	return sections;
}

PackedVector3Array CrimsonLandscapeSpline::sample_segment(const CrimsonLandscapeSplineSegment *p_segment) const {
	PackedVector3Array result;
	const Vector<Section> values = evaluate_segment(p_segment);
	ERR_FAIL_COND_V(result.resize(values.size()) != OK, result);
	Vector3 *out = result.ptrw();
	for (const Section &sample : values) {
		*out++ = sample.center;
	}
	return result;
}

CrimsonTerrain *CrimsonLandscapeSpline::get_terrain() const {
	return Object::cast_to<CrimsonTerrain>(get_parent());
}

#ifdef TOOLS_ENABLED
CrimsonLandscapeSplinePoint *CrimsonLandscapeSpline::split_segment(CrimsonLandscapeSplineSegment *p_segment, const Vector3 &p_local_hit, CrimsonLandscapeSplineSegment **r_new_segment) {
	ERR_FAIL_COND_V(!p_segment || p_segment->get_parent() != this || !r_new_segment || !p_local_hit.is_finite(), nullptr);
	CrimsonLandscapeSplinePoint *from = p_segment->get_endpoint(0);
	CrimsonLandscapeSplinePoint *to = p_segment->get_endpoint(1);
	ERR_FAIL_COND_V(!from || !to, nullptr);
	const Vector2 lengths = p_segment->get_tangent_lengths();
	CrimsonLandscapeSplineCurve curve;
	ERR_FAIL_COND_V(!get_segment_curve(p_segment, curve), nullptr);
	const real_t split = nearest_curve_parameter(curve, p_local_hit);
	if (split <= CMP_EPSILON || split >= 1.0 - CMP_EPSILON) {
		return nullptr;
	}
	const Vector3 tangent = curve.derivative(split);
	const real_t length = tangent.length();
	CrimsonLandscapeSplinePoint *point = add_control_point(curve.at(split));
	ERR_FAIL_NULL_V(point, nullptr);
	const real_t roll = Math::lerp(from->get_spline_roll(), to->get_spline_roll(), split);
	if (length > CMP_EPSILON) {
		point->set_basis(spline_orientation(tangent).rotated(tangent / length, roll));
	}
	point->set_width(Math::lerp(from->get_width(), to->get_width(), split));
	point->set_side_falloff(Math::lerp(from->get_side_falloff(), to->get_side_falloff(), split));
	point->set_end_falloff(Math::lerp(from->get_end_falloff(), to->get_end_falloff(), split));
	point->set_layer_width_ratio(Math::lerp(from->get_layer_width_ratio(), to->get_layer_width_ratio(), split));
	point->set_side_factors(from->get_side_factors().lerp(to->get_side_factors(), split));
	point->set_layer_side_factors(from->get_layer_side_factors().lerp(to->get_layer_side_factors(), split));
	CrimsonLandscapeSplineSegment *tail = memnew(CrimsonLandscapeSplineSegment);
	tail->set_name("Segment");
	add_child(tail, true);
	if (Node *owner = get_owner()) {
		tail->set_owner(owner);
	}
	tail->inherit_profile(*p_segment);
	tail->set_start_path(tail->get_path_to(point));
	tail->set_end_path(tail->get_path_to(to));
	tail->set_end_socket(p_segment->get_end_socket());
	tail->set_tangent_lengths(Vector2(length * (1.0 - split), lengths.y * (1.0 - split)));
	p_segment->set_end_path(p_segment->get_path_to(point));
	p_segment->set_end_socket(StringName());
	p_segment->set_tangent_lengths(Vector2(lengths.x * split, -length * split));
	*r_new_segment = tail;
	return point;
}

void CrimsonLandscapeSpline::apply_to_terrain() {
	if (CrimsonTerrain *terrain = get_terrain()) {
		if (terrain->get_landscape_spline_height_layer() != 0) {
			terrain->queue_landscape_spline_layer_update();
		} else {
			terrain->apply_landscape_editor_spline(this);
		}
	}
}
#endif

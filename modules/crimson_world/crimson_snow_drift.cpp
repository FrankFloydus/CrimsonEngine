#include "crimson_snow_drift.h"

#include "core/io/resource_loader.h"
#include "core/math/math_funcs.h"
#include "core/math/random_pcg.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"

namespace {

constexpr real_t INNER_PROBE = 2.0;
constexpr real_t OUTER_PROBE = 8.0;
constexpr int MAX_STATIONS = 384;
constexpr int DRIFT_COLUMNS = 20;

struct DriftStation {
	Vector3 point;
	Vector3 outward;
	Vector2 grades;
	Vector2 outer_grades;
	real_t extent = 0;
	real_t margin = 0;
	real_t distance = 0;
	real_t wind = 0;
	real_t end_weight = 0;
};

Vector2 horizontal(const Vector3 &p_vector) {
	return Vector2(p_vector.x, p_vector.z);
}

Vector<DriftStation> sample_stations(const PackedVector3Array &p_points, const PackedVector2Array &p_grades,
		const PackedVector2Array &p_outer_grades, SnowDrift::DriftSide p_side, real_t p_width, real_t p_softness,
		const Vector3 &p_wind, real_t p_phase) {
	Vector<DriftStation> result;
	if (p_points.size() < 2) {
		return result;
	}
	real_t cumulative[CliffScree::MAX_STROKE_POINTS] = {};
	Vector2 grade_sum;
	real_t wind_side = 0;
	const bool measured = p_grades.size() == p_points.size();
	const bool measured_outer = p_outer_grades.size() == p_points.size();
	for (int index = 1; index < p_points.size(); ++index) {
		const Vector3 delta = p_points[index] - p_points[index - 1];
		const real_t length = horizontal(delta).length();
		cumulative[index] = cumulative[index - 1] + length;
		wind_side += delta.cross(Vector3::UP).dot(p_wind);
		if (measured) {
			grade_sum += (p_grades[index - 1] + p_grades[index]) * (length * 0.5);
		}
	}
	const real_t length = cumulative[p_points.size() - 1];
	if (length < 0.05) {
		return result;
	}
	const real_t slope_difference = grade_sum.x - grade_sum.y;
	const real_t level_tolerance = length * 0.001;
	const bool auto_left = Math::abs(slope_difference) <= level_tolerance ? wind_side < -level_tolerance : slope_difference > 0;
	const bool left = p_side == SnowDrift::SIDE_LEFT || (p_side == SnowDrift::SIDE_AUTO && auto_left);
	const int sections = int(CLAMP(Math::ceil(length / 0.28), 4.0, double(MAX_STATIONS - 1)));
	const real_t step = length / sections;
	const real_t end_length = MIN(length * 0.42, p_width * (0.25 + p_softness * 0.45));
	result.resize(sections + 1);
	DriftStation *stations = result.ptrw();
	int segment = 1;
	for (int index = 0; index <= sections; ++index) {
		const real_t distance = step * index;
		while (segment < p_points.size() - 1 && cumulative[segment] <= distance) {
			++segment;
		}
		const real_t span = cumulative[segment] - cumulative[segment - 1];
		const real_t t = span > CMP_EPSILON ? CLAMP((distance - cumulative[segment - 1]) / span, 0.0, 1.0) : 1.0;
		DriftStation &station = stations[index];
		station.point = p_points[segment - 1].lerp(p_points[segment], t);
		station.grades = measured ? p_grades[segment - 1].lerp(p_grades[segment], t) : Vector2();
		station.outer_grades = measured_outer ? p_outer_grades[segment - 1].lerp(p_outer_grades[segment], t) : station.grades;
		if (left) {
			SWAP(station.grades.x, station.grades.y);
			SWAP(station.outer_grades.x, station.outer_grades.y);
		}
		station.distance = distance;
		station.end_weight = Math::smoothstep(real_t(0), end_length, MIN(distance, length - distance));
	}
	const int window = CLAMP(int(p_width * 0.3 / step), 1, 14);
	for (int index = 0; index <= sections; ++index) {
		DriftStation &station = stations[index];
		Vector3 tangent = stations[MIN(index + window, sections)].point - stations[MAX(index - window, 0)].point;
		tangent.y = 0;
		if (tangent.is_zero_approx()) {
			tangent = index > 0 ? Vector3::UP.cross(stations[index - 1].outward) * (left ? -1.0 : 1.0) : Vector3(1, 0, 0);
		}
		station.outward = tangent.normalized().cross(Vector3::UP) * (left ? -1.0 : 1.0);
		station.wind = p_wind.dot(station.outward);
		const real_t ripples = Math::sin(station.distance * 0.93 + p_phase) * 0.08 + Math::sin(station.distance * 2.3 + p_phase * 2.0) * 0.035;
		station.extent = p_width * (1.0 + ripples + station.wind * 0.24) * Math::lerp(real_t(0.08), real_t(1.0), Math::sqrt(station.end_weight));
		station.margin = MIN(station.extent * 0.15, real_t(0.28));
	}
	for (int index = 0; index <= sections; ++index) {
		DriftStation &station = stations[index];
		const DriftStation &before = stations[MAX(index - 1, 0)];
		const DriftStation &after = stations[MIN(index + 1, sections)];
		const Vector3 tangent = Vector3::UP.cross(station.outward) * (left ? -1.0 : 1.0);
		const real_t curvature = (after.outward - before.outward).dot(tangent) / (after.distance - before.distance);
		if (curvature < -CMP_EPSILON) {
			station.extent = MIN(station.extent, -0.68 / curvature);
		} else if (curvature > CMP_EPSILON) {
			station.margin = MIN(station.margin, 0.68 / curvature);
		}
	}
	return result;
}

Vector3 ground_point(const DriftStation &p_station, real_t p_u) {
	const real_t run = Math::lerp(-p_station.margin, p_station.extent, p_u);
	const int side = run >= 0 ? 0 : 1;
	const real_t near_grade = CLAMP(p_station.grades[side], -3.0, 3.0);
	const real_t far_grade = CLAMP((p_station.outer_grades[side] * OUTER_PROBE - near_grade * INNER_PROBE) / (OUTER_PROBE - INNER_PROBE), -3.0, 3.0);
	const real_t distance = Math::abs(run);
	const real_t lift = MIN(distance, INNER_PROBE) * near_grade + MAX(real_t(0), distance - INNER_PROBE) * far_grade;
	return p_station.point + p_station.outward * run + Vector3(0, lift, 0);
}

real_t snow_edge_weight(real_t p_u, real_t p_softness) {
	const real_t edge_start = 0.91 - p_softness * 0.33;
	return Math::smoothstep(real_t(0), real_t(0.15), p_u) * (1.0 - Math::smoothstep(edge_start, real_t(1), p_u));
}

real_t snow_profile(const DriftStation &p_station, real_t p_u, real_t p_softness, real_t p_phase) {
	const real_t swell = Math::sin(p_station.distance * 1.32 + p_phase) * 0.10 + Math::sin(p_station.distance * 3.68 + p_phase * 0.67) * 0.042;
	const real_t crest = 0.22 + p_station.wind * 0.075 + swell * 0.28;
	const real_t rise = Math::smoothstep(real_t(0), crest, p_u);
	const real_t fall = MAX(real_t(0), 1.0 - p_u) / (1.0 - crest);
	const real_t exponent = 1.25 + p_softness * 1.65;
	const real_t profile = p_u < crest ? rise : Math::pow(fall, exponent) * (1.0 + (1.0 - fall) * exponent);
	return profile * (1.0 + swell + 0.14 * p_station.wind) * p_station.end_weight;
}

struct SurfaceBuilder {
	Vector<Vector3> positions;
	Vector<Vector3> normals;
	Vector<Vector2> uvs;
	Vector<int> indices;

	void vertex(const Vector3 &p_position) {
		positions.push_back(p_position);
		normals.push_back(Vector3());
		uvs.push_back(horizontal(p_position));
	}

	void triangle(int p_a, int p_b, int p_c, const Vector3 &p_exterior = Vector3::UP) {
		Vector3 normal = (positions[p_c] - positions[p_a]).cross(positions[p_b] - positions[p_a]);
		if (normal.length_squared() <= CMP_EPSILON2) {
			return;
		}
		if (normal.dot(p_exterior) < 0) {
			SWAP(p_b, p_c);
			normal = -normal;
		}
		indices.push_back(p_a);
		indices.push_back(p_b);
		indices.push_back(p_c);
		Vector3 *sums = normals.ptrw();
		sums[p_a] += normal;
		sums[p_b] += normal;
		sums[p_c] += normal;
	}

	Ref<ArrayMesh> build(const Ref<Material> &p_material) {
		if (indices.is_empty()) {
			return Ref<ArrayMesh>();
		}
		Vector<float> tangents;
		tangents.resize(positions.size() * 4);
		Vector3 *normal_data = normals.ptrw();
		float *tangent_data = tangents.ptrw();
		for (int i = 0; i < normals.size(); ++i) {
			Vector3 &normal = normal_data[i];
			if (normal.is_zero_approx()) {
				normal = Vector3::UP;
			}
			normal.normalize();
			const Vector3 axis = Math::abs(normal.x) > 0.95 ? Vector3(0, 0, 1) : Vector3(1, 0, 0);
			const Vector3 tangent = (axis - normal * axis.dot(normal)).normalized();
			tangent_data[i * 4] = tangent.x;
			tangent_data[i * 4 + 1] = tangent.y;
			tangent_data[i * 4 + 2] = tangent.z;
			tangent_data[i * 4 + 3] = -1.0f;
		}
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = positions;
		arrays[Mesh::ARRAY_NORMAL] = normals;
		arrays[Mesh::ARRAY_TANGENT] = tangents;
		arrays[Mesh::ARRAY_TEX_UV] = uvs;
		arrays[Mesh::ARRAY_INDEX] = indices;
		Ref<ArrayMesh> output;
		output.instantiate();
		output->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
		output->surface_set_material(0, p_material);
		return output;
	}
};

} // namespace

void SnowDrift::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_drift_side", "side"), &SnowDrift::set_drift_side);
	ClassDB::bind_method(D_METHOD("get_drift_side"), &SnowDrift::get_drift_side);
	ClassDB::bind_method(D_METHOD("set_width", "width"), &SnowDrift::set_width);
	ClassDB::bind_method(D_METHOD("get_width"), &SnowDrift::get_width);
	ClassDB::bind_method(D_METHOD("set_depth", "depth"), &SnowDrift::set_depth);
	ClassDB::bind_method(D_METHOD("get_depth"), &SnowDrift::get_depth);
	ClassDB::bind_method(D_METHOD("set_wind_direction", "degrees"), &SnowDrift::set_wind_direction);
	ClassDB::bind_method(D_METHOD("get_wind_direction"), &SnowDrift::get_wind_direction);
	ClassDB::bind_method(D_METHOD("set_edge_softness", "softness"), &SnowDrift::set_edge_softness);
	ClassDB::bind_method(D_METHOD("get_edge_softness"), &SnowDrift::get_edge_softness);
	ClassDB::bind_method(D_METHOD("set_surface_material", "material"), &SnowDrift::set_surface_material);
	ClassDB::bind_method(D_METHOD("get_surface_material"), &SnowDrift::get_surface_material);
	ClassDB::bind_method(D_METHOD("get_custom_surface_material"), &SnowDrift::get_custom_surface_material);
	ClassDB::bind_method(D_METHOD("sample_footprint", "world_point"), &SnowDrift::sample_footprint);
	ClassDB::bind_method(D_METHOD("get_footprint_bounds"), &SnowDrift::get_footprint_bounds);

	BIND_ENUM_CONSTANT(SIDE_AUTO);
	BIND_ENUM_CONSTANT(SIDE_RIGHT);
	BIND_ENUM_CONSTANT(SIDE_LEFT);

	ADD_GROUP("Snow Drift", "");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "drift_side", PROPERTY_HINT_ENUM, "Auto,Right,Left"), "set_drift_side", "get_drift_side");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "width", PROPERTY_HINT_RANGE, "0.2,16,0.05,suffix:m"), "set_width", "get_width");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "depth", PROPERTY_HINT_RANGE, "0.03,3,0.01,suffix:m"), "set_depth", "get_depth");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wind_direction", PROPERTY_HINT_RANGE, "0,360,1,degrees"), "set_wind_direction", "get_wind_direction");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "edge_softness", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_edge_softness", "get_edge_softness");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "surface_material", PROPERTY_HINT_RESOURCE_TYPE, "Material", PROPERTY_USAGE_EDITOR), "set_surface_material", "get_surface_material");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "custom_drift_material", PROPERTY_HINT_RESOURCE_TYPE, "Material", PROPERTY_USAGE_STORAGE), "set_surface_material", "get_custom_surface_material");
	ADD_PROPERTY_DEFAULT("surface_material", Variant());
}

void SnowDrift::_validate_property(PropertyInfo &p_property) const {
	if (p_property.name == "height" || p_property.name == "ledge_depth" || p_property.name == "layer_count" ||
			p_property.name == "breakup" || p_property.name == "apron_width" || p_property.name == "rock_density" ||
			p_property.name == "downhill_side" || p_property.name == "preset" || p_property.name == "cliff_material" || p_property.name == "generate_collision") {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

bool SnowDrift::_set(const StringName &p_name, const Variant &p_value) {
	if (p_name != SNAME("drift_preset") || p_value.get_type() != Variant::INT) {
		return false;
	}
	// Older scenes used preset 1 for ice. Retire its stroke after all scene properties are loaded.
	retire_legacy_stroke = int(p_value) == 1;
	_queue_rebuild();
	return true;
}

bool SnowDrift::_get(const StringName &p_name, Variant &r_value) const {
	if (p_name != SNAME("drift_preset") || !retire_legacy_stroke) {
		return false;
	}
	r_value = 1;
	return true;
}

void SnowDrift::_get_property_list(List<PropertyInfo> *p_list) const {
	if (retire_legacy_stroke) {
		// Preserve the marker if a legacy scene is repacked off-tree before its first refresh.
		p_list->push_back(PropertyInfo(Variant::INT, "drift_preset", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE | PROPERTY_USAGE_INTERNAL));
	}
}

void SnowDrift::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE && retire_legacy_stroke) {
		// Remove any serialized mesh before a terrain-linked stroke's deferred refresh.
		refresh_mesh();
	}
}

void SnowDrift::set_drift_side(DriftSide p_side) {
	ERR_FAIL_COND(p_side < SIDE_AUTO || p_side > SIDE_LEFT);
	if (drift_side != p_side) {
		drift_side = p_side;
		_queue_rebuild();
	}
}

void SnowDrift::set_width(real_t p_width) {
	ERR_FAIL_COND(!Math::is_finite(p_width));
	const real_t value = CLAMP(p_width, 0.2, 16.0);
	if (width != value) {
		width = value;
		_queue_rebuild();
	}
}

void SnowDrift::set_depth(real_t p_depth) {
	ERR_FAIL_COND(!Math::is_finite(p_depth));
	const real_t value = CLAMP(p_depth, 0.03, 3.0);
	if (depth != value) {
		depth = value;
		_queue_rebuild();
	}
}

void SnowDrift::set_wind_direction(real_t p_direction) {
	ERR_FAIL_COND(!Math::is_finite(p_direction));
	const real_t value = CLAMP(p_direction, 0.0, 360.0);
	if (wind_direction != value) {
		wind_direction = value;
		_queue_rebuild();
	}
}

void SnowDrift::set_edge_softness(real_t p_softness) {
	ERR_FAIL_COND(!Math::is_finite(p_softness));
	const real_t value = CLAMP(p_softness, 0.0, 1.0);
	if (edge_softness != value) {
		edge_softness = value;
		_queue_rebuild();
	}
}

void SnowDrift::set_surface_material(const Ref<Material> &p_material) {
	const Ref<Material> custom = p_material == stock_material ? Ref<Material>() : p_material;
	if (surface_material != custom) {
		surface_material = custom;
		_observe_surface_material(surface_material.is_valid() ? surface_material : stock_material);
		_queue_rebuild();
		notify_property_list_changed();
	}
}

void SnowDrift::_observe_surface_material(const Ref<Material> &p_material) {
	if (observed_surface_material == p_material) {
		return;
	}
	const Callable changed = callable_mp(this, &SnowDrift::_surface_material_changed);
	if (observed_surface_material.is_valid()) {
		observed_surface_material->disconnect_changed(changed);
	}
	observed_surface_material = p_material;
	if (observed_surface_material.is_valid()) {
		observed_surface_material->connect_changed(changed);
	}
}

void SnowDrift::_surface_material_changed() {
	if (stock_material.is_valid() && observed_surface_material == stock_material) {
		// The Inspector edits this node's copy. Persist it through the custom material slot.
		surface_material = stock_material;
		stock_material.unref();
		notify_property_list_changed();
	}
	_queue_rebuild();
}

const char *SnowDrift::get_stock_surface_material_path() {
	return "res://world/materials/landscape/snow_and_frozen_marsh/powder_snow/powder_snow.tres";
}

Ref<Material> SnowDrift::get_surface_material() {
	if (surface_material.is_valid()) {
		return surface_material;
	}
	if (stock_material.is_null()) {
		const String path = get_stock_surface_material_path();
		Ref<WeatherMaterial3D> stock;
		if (ResourceLoader::exists(path, "WeatherMaterial3D")) {
			const Ref<WeatherMaterial3D> source = ResourceLoader::load(path, "WeatherMaterial3D");
			if (source.is_valid()) {
				stock = source->duplicate();
				const Ref<SnowProjection> projection = source->get_authored_snow_projection();
				if (projection.is_valid()) {
					Ref<SnowProjection> local_projection = projection->duplicate();
					local_projection->set_local_to_scene(true);
					stock->set_authored_snow_projection(local_projection);
				}
			}
		}
		if (stock.is_null()) {
			stock.instantiate();
			stock->set_name("Powder Snow");
			stock->set_albedo(Color(0.88, 0.91, 0.94));
			stock->set_roughness(0.83f);
			stock->set_specular(0.19f);
		}
		stock->set_local_to_scene(true);
		stock_material = stock;
		_observe_surface_material(stock_material);
	}
	return stock_material;
}

Ref<Material> SnowDrift::_get_render_material() {
	const Ref<Material> material = get_surface_material();
	const Ref<BaseMaterial3D> pbr = material;
	if (pbr.is_valid() && pbr->get_transparency() != BaseMaterial3D::TRANSPARENCY_DISABLED) {
		Ref<BaseMaterial3D> variant = pbr->duplicate();
		variant->set_transparency(BaseMaterial3D::TRANSPARENCY_DISABLED);
		return variant;
	}
	return material;
}

void SnowDrift::_append_footprint(const Vector3 &p_a, const Vector3 &p_b, const Vector3 &p_c, const Vector3 &p_transverse, const Vector3 &p_end_weight) {
	const Vector2 a = horizontal(p_a);
	const Vector2 b = horizontal(p_b);
	const Vector2 c = horizontal(p_c);
	const real_t area = (b - a).cross(c - a);
	if (Math::abs(area) <= CMP_EPSILON2) {
		return;
	}
	if (footprint.is_empty()) {
		footprint_bounds = AABB(p_a, Vector3());
	}
	footprint_bounds.expand_to(p_a);
	footprint_bounds.expand_to(p_b);
	footprint_bounds.expand_to(p_c);
	const Rect2 bounds = Rect2(a, Vector2()).expand(b).expand(c).grow(CMP_EPSILON);
	footprint.push_back({ a, b - a, c - a, p_transverse, p_end_weight, Vector3(p_a.y, p_b.y, p_c.y), bounds, real_t(1) / area });
}

void SnowDrift::_build_footprint_tree(int p_first, int p_limit) {
	const int index = footprint_nodes.size();
	footprint_nodes.push_back({ footprint[p_first].bounds, p_first, p_limit, -1 });
	if (p_limit - p_first <= 16) {
		for (int i = p_first + 1; i < p_limit; ++i) {
			footprint_nodes.write[index].bounds = footprint_nodes[index].bounds.merge(footprint[i].bounds);
		}
		return;
	}
	const int middle = (p_first + p_limit) / 2;
	_build_footprint_tree(p_first, middle);
	const int right_child = footprint_nodes.size();
	_build_footprint_tree(middle, p_limit);
	footprint_nodes.write[index].right_child = right_child;
	footprint_nodes.write[index].bounds = footprint_nodes[index + 1].bounds.merge(footprint_nodes[right_child].bounds);
}

real_t SnowDrift::_sample_footprint_node(int p_index, const Vector3 &p_local_point, real_t p_tolerance) const {
	const FootprintNode &node = footprint_nodes[p_index];
	const Vector2 point = horizontal(p_local_point);
	if (!node.bounds.has_point(point)) {
		return 0;
	}
	if (node.right_child >= 0) {
		return MAX(_sample_footprint_node(p_index + 1, p_local_point, p_tolerance), _sample_footprint_node(node.right_child, p_local_point, p_tolerance));
	}
	real_t weight = 0;
	for (int index = node.first; index < node.limit; ++index) {
		const FootprintTriangle &triangle = footprint[index];
		if (!triangle.bounds.has_point(point)) {
			continue;
		}
		const Vector2 offset = point - triangle.origin;
		const real_t b = offset.cross(triangle.edge_c) * triangle.inverse_area;
		const real_t c = triangle.edge_b.cross(offset) * triangle.inverse_area;
		const real_t a = 1.0 - b - c;
		if (a < -CMP_EPSILON || b < -CMP_EPSILON || c < -CMP_EPSILON) {
			continue;
		}
		const Vector3 barycentric(a, b, c);
		const real_t height_delta = Math::abs(barycentric.dot(triangle.ground_height) - p_local_point.y);
		if (height_delta > p_tolerance) {
			continue;
		}
		const real_t transverse = CLAMP(barycentric.dot(triangle.transverse), 0.0, 1.0);
		const real_t edge = snow_edge_weight(transverse, edge_softness);
		const real_t height_weight = 1.0 - Math::smoothstep(p_tolerance * real_t(0.65), p_tolerance, height_delta);
		weight = MAX(weight, edge * height_weight * barycentric.dot(triangle.end_weight));
	}
	return weight;
}

AABB SnowDrift::get_footprint_bounds() const {
	if (footprint_nodes.is_empty()) {
		return AABB();
	}
	const Transform3D placement = is_inside_tree() ? get_global_transform() : get_transform();
	return placement.xform(footprint_bounds);
}

real_t SnowDrift::sample_footprint(const Vector3 &p_world_point) const {
	if (footprint_nodes.is_empty() || !p_world_point.is_finite()) {
		return 0;
	}
	const Transform3D placement = is_inside_tree() ? get_global_transform() : get_transform();
	if (Math::is_zero_approx(placement.basis.determinant())) {
		return 0;
	}
	const real_t tolerance = CLAMP(width * 0.28, 0.35, 1.25);
	return _sample_footprint_node(0, placement.affine_inverse().xform(p_world_point), tolerance);
}

void SnowDrift::refresh_mesh() {
	set_process_internal(false);
	footprint.clear();
	footprint_nodes.clear();
	footprint_bounds = AABB();
	if (retire_legacy_stroke) {
		retire_legacy_stroke = false;
		set_stroke_support(NodePath());
		set_stroke(PackedVector3Array(), PackedVector2Array());
		if (is_inside_tree()) {
			set_process_internal(false);
			_set_mesh(Ref<Mesh>(), false);
		}
		return;
	}
	RandomPCG random{ uint64_t(get_seed()) };
	const real_t phase = random.randf() * Math::TAU;
	const real_t heading = Math::deg_to_rad(wind_direction);
	const Vector3 wind(Math::sin(heading), 0.0, Math::cos(heading));
	const Vector<DriftStation> stations = sample_stations(get_points(), get_grades(), get_outer_grades(), drift_side, width, edge_softness, wind, phase);
	if (stations.is_empty()) {
		_set_mesh(Ref<Mesh>(), false);
		return;
	}
	SurfaceBuilder surface;
	const real_t edge_embed = CLAMP(0.025 + depth * 0.09 + width * 0.006, 0.03, 0.16);
	for (int row = 0; row < stations.size(); ++row) {
		const DriftStation &station = stations[row];
		for (int column = 0; column <= DRIFT_COLUMNS; ++column) {
			const real_t u = real_t(column) / DRIFT_COLUMNS;
			const real_t interior_weight = snow_edge_weight(u, edge_softness) * station.end_weight;
			Vector3 point = ground_point(station, u);
			// Taper the opaque surface into the sampled ground on both sides and at both tips.
			point.y += depth * snow_profile(station, u, edge_softness, phase) - edge_embed * (1.0 - interior_weight);
			surface.vertex(point);
			if (row > 0 && column > 0) {
				const int next = row * (DRIFT_COLUMNS + 1) + column;
				const int previous = next - (DRIFT_COLUMNS + 1);
				surface.triangle(previous - 1, previous, next);
				surface.triangle(previous - 1, next, next - 1);
			}
		}
		if (row > 0) {
			const DriftStation &previous = stations[row - 1];
			// Preserve the cross-slope break in the 2 m grade probe in the paint height interpolation.
			const real_t cuts[] = { 0.0, 0.25, 0.5, 0.75, 1.0 };
			for (int column = 1; column < 5; ++column) {
				const real_t u0 = cuts[column - 1];
				const real_t u1 = cuts[column];
				const Vector3 a = ground_point(previous, u0);
				const Vector3 b = ground_point(previous, u1);
				const Vector3 c = ground_point(station, u1);
				const Vector3 d = ground_point(station, u0);
				_append_footprint(a, b, c, Vector3(u0, u1, u1), Vector3(previous.end_weight, previous.end_weight, station.end_weight));
				_append_footprint(a, c, d, Vector3(u0, u1, u0), Vector3(previous.end_weight, station.end_weight, station.end_weight));
			}
		}
	}
	const Ref<ArrayMesh> output = surface.build(_get_render_material());
	if (output.is_valid()) {
		footprint_bounds = footprint.is_empty() ? output->get_aabb() : footprint_bounds.merge(output->get_aabb());
	}
	if (!footprint.is_empty()) {
		_build_footprint_tree(0, footprint.size());
	}
	_set_mesh(output, false);
}

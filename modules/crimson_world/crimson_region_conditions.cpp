/**************************************************************************/
/*  crimson_region_conditions.cpp                                       */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "crimson_region_conditions.h"

#ifdef TOOLS_ENABLED
#include "crimson_region_field.h"
#include "crimson_region_noise.h"

#include "core/io/image.h"
#include "core/math/geometry_2d.h"
#include "core/object/class_db.h"
#include "core/templates/hash_set.h"

#include <algorithm>

bool CrimsonRegionFalloff::parse_mode(const Variant &p_value, Mode &r_mode) {
	if (p_value.get_type() != Variant::STRING) {
		return false;
	}
	const String mode = p_value;
	if (mode == "centered") {
		r_mode = CENTERED;
	} else if (mode == "inside") {
		r_mode = INSIDE;
	} else if (mode == "outside") {
		r_mode = OUTSIDE;
	} else {
		return false;
	}
	return true;
}

namespace {
using CrimsonRegionNoise::noise;

enum Getter { SLOPE, HEIGHT, INSIDE, BOUNDARY, CORNER, WEIGHT, PARENT, OBJECT, NOISE, GETTER_COUNT };
enum Op { LT, LE, EQ, NE, GE, GT, BETWEEN, ALL, ANY, INFLUENCE };
constexpr int MAX_TERMS = 128;
constexpr int MAX_DEPTH = 8;
constexpr const char *OPS[] = { "<", "<=", "==", "!=", ">=", ">", "between" };

struct Descriptor {
	const char *id;
	const char *aliases;
	const char *description;
	const char *unit;
	bool geometry;
	bool object_only;
};

constexpr Descriptor GETTERS[GETTER_COUNT] = {
	{ "GetSlope", "grade inclination angle", "Terrain inclination in degrees.", "\xc2\xb0", true, false },
	{ "GetTerrainHeight", "altitude elevation", "Terrain height above the world origin.", "m", true, false },
	{ "IsInsideRegion", "polygon membership area", "Inside the region before falloff and priority.", "", true, false },
	{ "GetDistanceToRegionBoundary", "distance edge border perimeter", "Horizontal distance to the merged outline.", "m", true, false },
	{ "GetDistanceToRegionCorner", "distance vertex angle", "Horizontal distance to a fixed region corner or the nearest significant corner.", "m", true, false },
	{ "GetLandscapeTextureWeight", "surface material coverage", "Generated Texture Set coverage before footprints and manual paint.", "%", false, true },
	{ "GetDistanceToParent", "distance child placement", "Horizontal distance to this candidate's immediate parent.", "m", false, true },
	{ "GetDistanceToObject", "distance nearby reference", "Distance to the nearest instance of an earlier rule within the search radius.", "m", false, true },
	{ "GetNoiseValue", "pattern random field", "Continuous noise in world space with a stable rule seed.", "%", false, false },
};

Array parameters(int p_getter) {
	Array result;
	if (p_getter == BOUNDARY || p_getter == CORNER || p_getter == INSIDE) {
		result.push_back(Dictionary{ { "id", "region" }, { "type", "region" }, { "label", "Region" }, { "default", "" } });
	} else if (p_getter == WEIGHT) {
		result.push_back(Dictionary{ { "id", "texture" }, { "type", "texture" }, { "label", "Texture Set" }, { "default", "" } });
	} else if (p_getter == OBJECT) {
		result.push_back(Dictionary{ { "id", "source" }, { "type", "source" }, { "label", "Object rule" }, { "default", "" } });
		result.push_back(Dictionary{ { "id", "radius" }, { "type", "number" }, { "label", "Search radius" }, { "min", 0.1 }, { "max", 4096 }, { "default", 10 }, { "unit", "m" } });
	} else if (p_getter == NOISE) {
		result.push_back(Dictionary{ { "id", "scale" }, { "type", "number" }, { "label", "Noise scale" }, { "min", 0.1 }, { "max", 4096 }, { "default", 18 }, { "unit", "m" } });
	}
	return result;
}

double number(const Dictionary &p_row, const String &p_key, double p_default = Math::NaN) {
	const Variant value = p_row.get(p_key, p_default);
	return value.is_num() && Math::is_finite(double(value)) ? double(value) : Math::NaN;
}

bool flag(const Dictionary &p_row, const String &p_key) {
	return p_row.get(p_key, false).get_type() == Variant::BOOL;
}

bool valid_string(const Dictionary &p_row, const String &p_key) {
	return p_row.get(p_key, "").get_type() == Variant::STRING;
}

// A balanced tree of line segments (zero length for point references).
// One immutable index per source per plan. Search prunes disjoint bounds,
// even when many instances would fall in a single large grid bucket.
struct SpatialIndex {
	struct Segment {
		Vector2 a, b;
	};
	struct Node {
		Rect2 box;
		int start = 0;
		int count = 0;
		int left = -1;
		int right = -1;
	};
	Vector<Segment> segments;
	Vector<Node> nodes;

	int build(int p_start, int p_count) {
		Node node;
		node.box = Rect2(segments[p_start].a, Vector2());
		for (int i = p_start; i < p_start + p_count; ++i) {
			node.box.expand_to(segments[i].a);
			node.box.expand_to(segments[i].b);
		}
		if (p_count <= 8) {
			node.start = p_start;
			node.count = p_count;
		} else {
			const int axis = node.box.size.x >= node.box.size.y ? 0 : 1;
			Segment *first = segments.ptrw() + p_start;
			const int half = p_count / 2;
			std::nth_element(first, first + half, first + p_count, [axis](const Segment &a, const Segment &b) {
				return a.a[axis] + a.b[axis] < b.a[axis] + b.b[axis];
			});
			node.left = build(p_start, half);
			node.right = build(p_start + half, p_count - half);
		}
		nodes.push_back(node);
		return nodes.size() - 1;
	}

	void finish() {
		if (!segments.is_empty()) {
			build(0, segments.size());
		}
	}

	double lower_bound(int p_index, Vector2 p_point) const {
		const Rect2 &box = nodes[p_index].box;
		return p_point.distance_squared_to(p_point.clamp(box.position, box.get_end()));
	}

	double nearest(int p_index, Vector2 p_point, double p_best) const {
		const Node &node = nodes[p_index];
		if (node.count > 0) {
			for (int i = node.start; i < node.start + node.count; ++i) {
				const Segment &edge = segments[i];
				const Vector2 q = edge.a == edge.b ? edge.a : Geometry2D::get_closest_point_to_segment(p_point, edge.a, edge.b);
				p_best = MIN(p_best, double(p_point.distance_squared_to(q)));
			}
			return p_best;
		}
		const double left = lower_bound(node.left, p_point);
		const double right = lower_bound(node.right, p_point);
		if (MIN(left, right) < p_best) {
			p_best = nearest(left < right ? node.left : node.right, p_point, p_best);
		}
		if (MAX(left, right) < p_best) {
			p_best = nearest(left < right ? node.right : node.left, p_point, p_best);
		}
		return p_best;
	}

	double distance(Vector2 p_point, double p_radius = Math::INF) const {
		if (nodes.is_empty()) {
			return Math::NaN;
		}
		const double bound = p_radius * p_radius;
		const double best = nearest(nodes.size() - 1, p_point, bound + 1.0);
		return best <= bound ? Math::sqrt(best) : Math::NaN;
	}
};

struct Outline {
	Vector<PackedVector2Array> polygons;
	SpatialIndex edges;
	SpatialIndex corners;

	bool read(const Dictionary &p_region) {
		const Variant extra = p_region.get("areas", Array());
		if (extra.get_type() != Variant::ARRAY || Array(extra).size() >= 128) {
			return false;
		}
		const Array areas = extra;
		for (int i = -1; i < areas.size(); ++i) {
			const Variant points = i == -1 ? p_region.get("points", Variant()) : areas[i];
			PackedVector2Array polygon;
			if (points.get_type() == Variant::PACKED_VECTOR2_ARRAY) {
				polygon = points;
			} else if (points.get_type() == Variant::ARRAY) {
				const Array values = points;
				for (const Variant &v : values) {
					if (v.get_type() == Variant::VECTOR2) {
						polygon.push_back(v);
					} else if (v.get_type() == Variant::ARRAY) {
						const Array pair = v;
						if (pair.size() != 2 || !pair[0].is_num() || !pair[1].is_num()) {
							return false;
						}
						polygon.push_back(Vector2(pair[0], pair[1]));
					} else {
						return false;
					}
				}
			}
			if (polygon.size() < 3 || polygon.size() > 512) {
				return false;
			}
			for (const Vector2 &v : polygon) {
				if (!v.is_finite() || MAX(Math::abs(v.x), Math::abs(v.y)) > 1e12) {
					return false;
				}
			}
			if (Geometry2D::is_polygon_clockwise(polygon)) {
				polygon.reverse();
			}
			polygons.push_back(polygon);
		}
		Vector<PackedVector2Array> contours;
		Vector<PackedVector2Array> holes;
		Geometry2D::merge_many_polygons(polygons, contours, holes);
		contours.append_array(holes);
		for (const PackedVector2Array &loop : contours) {
			PackedVector2Array vertices;
			for (int i = 0; i < loop.size(); ++i) {
				const Vector2 v = loop[i];
				edges.segments.push_back({ v, loop[(i + 1) % loop.size()] });
				if (vertices.is_empty() || v.distance_to(vertices[vertices.size() - 1]) >= 0.1) {
					vertices.push_back(v);
				}
			}
			int n = vertices.size();
			if (n > 1 && vertices[0].distance_to(vertices[n - 1]) < 0.1) {
				--n;
			}
			for (int i = 0; i < n && n >= 3; ++i) {
				const Vector2 v = vertices[i];
				const Vector2 incoming = v - vertices[(i + n - 1) % n];
				const Vector2 outgoing = vertices[(i + 1) % n] - v;
				if (Math::abs(incoming.angle_to(outgoing)) >= Math::deg_to_rad(30.0)) {
					corners.segments.push_back({ v, v });
				}
			}
		}
		edges.finish();
		corners.finish();
		return !edges.nodes.is_empty();
	}

	bool inside(Vector2 p_point) const {
		for (const PackedVector2Array &polygon : polygons) {
			if (Geometry2D::is_point_in_polygon(p_point, polygon)) {
				return true;
			}
		}
		return false;
	}
};

struct Mask {
	PackedByteArray pixels;
	Vector2i size;

	double weight(Vector2 p_uv) const {
		if (pixels.is_empty()) {
			return 0.0;
		}
		const Vector2 p = p_uv.clamp(Vector2(), Vector2(1, 1)) * Vector2(size - Vector2i(1, 1));
		const int x = int(p.x);
		const int z = int(p.y);
		const int next = MIN(x + 1, size.x - 1);
		const uint8_t *a = pixels.ptr() + z * size.x;
		const uint8_t *b = pixels.ptr() + MIN(z + 1, size.y - 1) * size.x;
		return Math::lerp(Math::lerp(double(a[x]), double(a[next]), double(p.x - x)),
					   Math::lerp(double(b[x]), double(b[next]), double(p.x - x)), double(p.y - z)) / 255.0;
	}
};

struct Term {
	int fixed_corner = -1;
	Getter getter = SLOPE;
	Op op = LE;
	int index = -1;
	int count = 0;
	double arg = 0.0;
	double low = 0.0;
	double high = 0.0;
	double strength = 1.0;
	double falloff = 0.0;
	CrimsonRegionFalloff::Mode falloff_mode = CrimsonRegionFalloff::CENTERED;
	bool invert = false;
	bool smooth = false;

	double factor(double p_raw) const {
		if (!Math::is_finite(p_raw)) {
			return op == INFLUENCE ? 1.0 - strength : double(invert);
		}
		if (falloff > 0.0) {
			// A negated comparison reverses the eligible side before placing the ramp.
			double distance = p_raw - low;
			if (op == LT || op == LE) {
				distance = -distance;
			} else if (op == BETWEEN) {
				distance = MIN(distance, high - p_raw);
			}
			return CrimsonRegionFalloff::ramp(invert ? -distance : distance, falloff, falloff_mode);
		}
		bool pass = false;
		switch (op) {
			case LT: pass = p_raw < low; break;
			case LE: pass = p_raw <= low; break;
			case EQ: pass = Math::is_equal_approx(p_raw, low, 1e-6); break;
			case NE: pass = !Math::is_equal_approx(p_raw, low, 1e-6); break;
			case GE: pass = p_raw >= low; break;
			case GT: pass = p_raw > low; break;
			case BETWEEN: pass = p_raw >= low && p_raw <= high; break;
			case INFLUENCE: {
				double t = high == low ? double(p_raw >= high) : CLAMP((p_raw - low) / (high - low), 0.0, 1.0);
				if (smooth) {
					t = t * t * (3.0 - 2.0 * t);
				}
				return 1.0 - strength + strength * (invert ? 1.0 - t : t);
			}
			default: break;
		}
		return pass != invert;
	}
};

struct Inputs {
	Array rows;
	Array rules;
	int region;
	int rule;
	bool objects;
	bool child;
	Dictionary masks;
	Dictionary sources;
	Vector<int> order;
	HashMap<int, int> outlines;
	HashMap<String, int> nearby;
	HashMap<String, int> weights;
	int visited = 0;

	bool visit(int p_parent) {
		for (int i = 0; i < rules.size(); ++i) {
			if (rules[i].get_type() != Variant::DICTIONARY) {
				return false;
			}
			const double parent = number(rules[i], "parent", -1.0);
			if (!(parent >= -1 && parent < i && parent == Math::floor(parent))) {
				return false;
			}
			if (parent == p_parent) {
				order.push_back(i);
				if (!visit(i)) {
					return false;
				}
			}
		}
		return true;
	}
};
} // namespace

CrimsonRegionConditionRegistry::CrimsonRegionConditionRegistry() {
	contexts.resize(GETTER_COUNT);
	PackedStringArray all;
	PackedStringArray geometry;
	for (const Descriptor &getter : GETTERS) {
		all.push_back(getter.id);
		if (getter.geometry) {
			geometry.push_back(getter.id);
		}
	}
	register_context("Terrain Generation", all);
	register_context("World Geometry", geometry);
}

bool CrimsonRegionConditionRegistry::register_context(const String &p_name, const PackedStringArray &p_getters) {
	if (p_name.strip_edges().is_empty() || p_getters.is_empty()) {
		return false;
	}
	for (const PackedStringArray &names : contexts) {
		if (names.has(p_name)) {
			return false;
		}
	}
	Vector<int> requested;
	for (const String &id : p_getters) {
		int i = 0;
		while (i < GETTER_COUNT && id != GETTERS[i].id) {
			++i;
		}
		if (i == GETTER_COUNT || requested.has(i)) {
			return false;
		}
		requested.push_back(i);
	}
	for (int i : requested) {
		contexts.write[i].push_back(p_name);
	}
	return true;
}

Array CrimsonRegionConditionPlan::catalog() {
	return CrimsonRegionConditionRegistry().catalog();
}

Array CrimsonRegionConditionRegistry::catalog() const {
	Array result;
	for (int i = 0; i < GETTER_COUNT; ++i) {
		const Descriptor &getter = GETTERS[i];
		Array names;
		for (const String &name : contexts[i]) {
			names.push_back(name);
		}
		Dictionary row;
		row["id"] = getter.id;
		row["aliases"] = getter.aliases;
		row["description"] = getter.description;
		row["type"] = i == INSIDE ? "bool" : "number";
		row["unit"] = String::utf8(getter.unit);
		row["contexts"] = names;
		if (i != INSIDE) {
			row["min"] = i == HEIGHT ? -1000000.0 : 0.0;
			row["max"] = i == SLOPE ? 90.0 : i == WEIGHT || i == NOISE ? 1.0 : 1000000.0;
		}
		row["parameters"] = parameters(i);
		row["object_only"] = getter.object_only;
		row["child_only"] = i == PARENT;
		row["continuous"] = i != PARENT;
		row["subjects"] = Array{ i == PARENT ? "candidate" : "sample" };
		row["requires"] = i == WEIGHT ? "generated_masks" : i == PARENT ? "parent" : i == OBJECT ? "earlier_rule" : i == NOISE ? "seed" : i == SLOPE || i == HEIGHT ? "heightfield" : "regions";
		row["phases"] = getter.object_only ? Array{ "objects" } : Array{ "textures", "objects" };
		result.push_back(row);
	}
	return result;
}

struct CrimsonRegionConditionPlan::Data {
	Vector<Term> program;
	Vector<int> leaves;
	Vector<String> references;
	Vector<SpatialIndex> sources;
	Vector<Outline> outlines;
	Vector<Mask> masks;
	Rect2 bounds;
	uint32_t seed = 0;
	double scale = 18.0;
	double strength = 0.0;
	double irregularity = 0.5;
	bool slope = false;
	bool inside_falloff = false;

	String argument(Term &r_term, const Dictionary &p_args, Inputs &r_inputs) {
		switch (r_term.getter) {
			case INSIDE:
			case BOUNDARY:
			case CORNER: {
				if (!valid_string(p_args, "region")) {
					return "Expected a region ID.";
				}
				const String id = p_args.get("region", "");
				int target = r_inputs.region;
				if (!id.is_empty()) {
					target = -1;
					for (int i = 0; i < r_inputs.rows.size(); ++i) {
						if (r_inputs.rows[i].get_type() == Variant::DICTIONARY && Dictionary(r_inputs.rows[i]).get("id", "") == Variant(id)) {
							target = i;
							break;
						}
					}
				}
				if (target < 0) {
					return vformat("Unknown region '%s'.", id);
				}
				if (!r_inputs.outlines.has(target)) {
					Outline outline;
					if (!outline.read(r_inputs.rows[target])) {
						return "Invalid region geometry.";
					}
					r_inputs.outlines.insert(target, outlines.size());
					outlines.push_back(outline);
				}
				r_term.index = r_inputs.outlines[target];
				if (r_term.getter == CORNER && p_args.has("corner")) {
					const auto &vertices = outlines[r_term.index].corners.segments;
					const Variant choice = p_args["corner"];
					const bool first = choice.get_type() == Variant::STRING && String(choice) == "first";
					Vector2 wanted;
					if (!first) {
						if (choice.get_type() != Variant::ARRAY || Array(choice).size() != 2) {
							return "Choose a fixed corner (X/Z) or nearest corner.";
						}
						const Array pair = choice;
						if (!pair[0].is_num() || !pair[1].is_num()) {
							return "Expected numeric corner coordinates.";
						}
						wanted = Vector2(pair[0], pair[1]);
					}
					for (int i = 0; i < vertices.size(); ++i) {
						if (first ? (r_term.fixed_corner < 0 || vertices[i].a < vertices[r_term.fixed_corner].a) : vertices[i].a.distance_to(wanted) < 0.01) {
							r_term.fixed_corner = i;
						}
					}
					if (r_term.fixed_corner < 0) {
						return "Fixed corner unavailable. Choose a new corner or use Nearest.";
					}
				}
			} break;
			case WEIGHT: {
				const String path = p_args.get("texture", "");
				if (!valid_string(p_args, "texture") || path.strip_edges().is_empty() || !bounds.is_finite() || !bounds.has_area()) {
					return "Choose a Texture Set and provide valid terrain bounds.";
				}
				if (!r_inputs.weights.has(path)) {
					Mask mask;
					if (r_inputs.masks.has(path)) {
						const Ref<Image> image = r_inputs.masks[path];
						if (image.is_null() || image->is_empty() || image->get_format() != Image::FORMAT_R8) {
							return "Expected an R8 generated Texture Set mask.";
						}
						mask.size = image->get_size();
						mask.pixels = image->get_data();
					}
					r_inputs.weights.insert(path, masks.size());
					masks.push_back(mask);
				}
				r_term.index = r_inputs.weights[path];
			} break;
			case OBJECT: {
				const String id = p_args.get("source", "");
				r_term.arg = number(p_args, "radius", 10.0);
				if (!valid_string(p_args, "source") || id.strip_edges().is_empty() || !(r_term.arg >= 0.1 && r_term.arg <= 4096.0)) {
					return "Choose an earlier object rule and a search radius of 0.1 to 4096 m.";
				}
				if (!r_inputs.nearby.has(id)) {
					bool found = false;
					for (int i : r_inputs.order) {
						if (i == r_inputs.rule) {
							break;
						}
						if (Dictionary(r_inputs.rules[i]).get("rule_id", "") == Variant(id)) {
							found = true;
							break;
						}
					}
					if (!found) {
						return vformat("Source '%s' must be an earlier rule in branch generation order.", id);
					}
					const Variant points = r_inputs.sources.get(id, PackedVector2Array());
					if (points.get_type() != Variant::PACKED_VECTOR2_ARRAY) {
						return "Expected a packed array of accepted source positions.";
					}
					SpatialIndex index;
					const PackedVector2Array positions = points;
					for (Vector2 v : positions) {
						if (!v.is_finite()) {
							return "Invalid accepted source position.";
						}
						index.segments.push_back({ v, v });
					}
					index.finish();
					r_inputs.nearby.insert(id, sources.size());
					sources.push_back(index);
				}
				r_term.index = r_inputs.nearby[id];
			} break;
			case NOISE: {
				r_term.arg = number(p_args, "scale", 18.0);
				if (!(r_term.arg >= 0.1 && r_term.arg <= 4096.0)) {
					return "Noise scale must be between 0.1 and 4096 m.";
				}
			} break;
			default: break;
		}
		return String();
	}

	String compile(const Array &p_items, bool p_influence, int p_depth, bool p_active, Inputs &r_inputs, int &r_count) {
		if (p_depth > MAX_DEPTH || p_items.size() > MAX_TERMS - r_inputs.visited) {
			return "Use at most 128 terms and 8 group levels.";
		}
		r_inputs.visited += p_items.size();
		for (int i = 0; i < p_items.size(); ++i) {
			if (p_items[i].get_type() != Variant::DICTIONARY) {
				return "Expected a condition or influence record.";
			}
			const Dictionary item = p_items[i];
			if (!flag(item, "enabled") || !flag(item, "not") || !flag(item, "descending")) {
				return "Expected boolean enabled, not and descending flags.";
			}
			const bool active = p_active && bool(item.get("enabled", true));
			Term term;
			term.invert = item.get(p_influence ? "descending" : "not", false);
			if (item.has("falloff") || item.has("falloff_mode")) {
				if (p_influence || item.has("group")) {
					return "Falloff is only available on numeric comparisons.";
				}
				term.falloff = number(item, "falloff", 0.0);
				if (!(term.falloff >= 0.0) || !CrimsonRegionFalloff::parse_mode(item.get("falloff_mode", "centered"), term.falloff_mode)) {
					return "Use a finite non-negative falloff and Inside, Centered or Outside mode.";
				}
			}
			if (item.has("group")) {
				const String group = item["group"];
				const Variant items = item.get("items", Variant());
				if (p_influence || (group != "all" && group != "any") || items.get_type() != Variant::ARRAY || Array(items).is_empty()) {
					return "Expected an All or Any group with at least one item.";
				}
				term.op = group == "all" ? ALL : ANY;
				const String error = compile(items, false, p_depth + 1, active, r_inputs, term.count);
				if (!error.is_empty()) {
					return vformat("Group %d: %s", i + 1, error);
				}
				if (term.count == 0) {
					continue;
				}
			} else {
				const String name = item.get("function", "");
				int getter = 0;
				while (getter < GETTER_COUNT && name != GETTERS[getter].id) {
					++getter;
				}
				if (getter == GETTER_COUNT || (GETTERS[getter].object_only && !r_inputs.objects) || (getter == PARENT && !r_inputs.child)) {
					return vformat("Function '%s' is unavailable for this rule.", name);
				}
				term.getter = Getter(getter);
				const Variant args = item.get("args", Dictionary());
				if (args.get_type() != Variant::DICTIONARY) {
					return "Expected typed function arguments.";
				}
				const String error = argument(term, args, r_inputs);
				if (!error.is_empty()) {
					return vformat("%s: %s", name, error);
				}
				if (p_influence) {
					const String curve = item.get("curve", "linear");
					term.op = INFLUENCE;
					term.low = number(item, "low");
					term.high = number(item, "high");
					term.strength = number(item, "strength", 1.0);
					term.smooth = curve == "smooth";
					if (getter == INSIDE || (!term.smooth && curve != "linear") || !(term.strength >= 0.0 && term.strength <= 1.0)) {
						return "Use a numeric getter, Linear or Smooth and strength from 0 to 1.";
					}
				} else if (getter == INSIDE) {
					if (!item.has("value") || !flag(item, "value")) {
						return "Expected True or False for IsInsideRegion.";
					}
					term.op = EQ;
					term.low = term.high = double(bool(item["value"]));
				} else {
					const String op = item.get("op", "");
					int index = 0;
					while (index <= BETWEEN && op != OPS[index]) {
						++index;
					}
					if (index > BETWEEN) {
						return vformat("Unknown comparison '%s'.", op);
					}
					term.op = Op(index);
					term.low = number(item, "value");
					term.high = term.op == BETWEEN ? number(item, "high") : term.low;
				}
				if (term.falloff > 0.0 && (term.op == EQ || term.op == NE)) {
					return "Falloff requires a numeric limit or Between interval.";
				}
				if (term.falloff > (getter == HEIGHT ? 2000000.0 : 1000000.0) ||
						(getter == SLOPE && term.falloff > 90.0) || ((getter == NOISE || getter == WEIGHT) && term.falloff > 1.0)) {
					return vformat("%s: falloff exceeds the function's range.", name);
				}
				if (!(term.low <= term.high) || term.low < (getter == HEIGHT ? -1000000.0 : 0.0) || term.high > 1000000.0 ||
						(getter == SLOPE && term.high > 90.0) || ((getter == NOISE || getter == WEIGHT) && term.high > 1.0)) {
					return vformat("%s: check the value and upper limit.", name);
				}
				if (active) {
					const Dictionary params = args;
					references.push_back(params.get(getter == OBJECT ? "source" : (getter == WEIGHT ? "texture" : "region"), ""));
					leaves.push_back(program.size());
					slope |= getter == SLOPE;
					inside_falloff |= term.falloff > 0.0 && term.falloff_mode == CrimsonRegionFalloff::INSIDE;
				}
			}
			if (active) {
				program.push_back(term);
				++r_count;
			}
		}
		return String();
	}

	String prepare(const Dictionary &p_rule, Inputs &r_inputs) {
		const Variant conditions = p_rule.get("conditions", Array());
		const Variant influences = p_rule.get("influences", Array());
		const Variant distribution = p_rule.get("distribution", Dictionary());
		if (conditions.get_type() != Variant::ARRAY || influences.get_type() != Variant::ARRAY || distribution.get_type() != Variant::DICTIONARY) {
			return "Expected arrays of conditions and influences and a distribution record.";
		}
		if (p_rule.has("distribution")) {
			const Dictionary profile = distribution;
			const String mode = profile.get("mode", "");
			if (mode != "uniform" && mode != "patches") {
				return "Choose Uniform or Patches.";
			}
			scale = number(profile, "scale", 18.0);
			irregularity = number(profile, "irregularity", 0.5);
			strength = number(profile, "strength", 1.0);
			if (!(scale >= 0.1 && scale <= 4096.0 && irregularity >= 0.0 && irregularity <= 1.0 && strength >= 0.0 && strength <= 1.0)) {
				return "Patch size must be 0.1 to 4096 m, strength and irregularity 0 to 1.";
			}
			if (mode == "uniform") {
				strength = 0.0;
			}
		}
		int count = 0;
		const String error = compile(conditions, false, 0, true, r_inputs, count);
		return error.is_empty() ? compile(influences, true, 0, true, r_inputs, count) : error;
	}

	double raw(const Term &p_term, Vector2 p_point, double p_height, double p_slope, double p_parent) const {
		switch (p_term.getter) {
			case SLOPE: return p_slope;
			case HEIGHT: return p_height;
			case INSIDE: return outlines[p_term.index].inside(p_point);
			case BOUNDARY: return outlines[p_term.index].edges.distance(p_point);
			case CORNER: {
				const SpatialIndex &corners = outlines[p_term.index].corners;
				return p_term.fixed_corner < 0 ? corners.distance(p_point) : p_point.distance_to(corners.segments[p_term.fixed_corner].a);
			}
			case WEIGHT: return masks[p_term.index].weight((p_point - bounds.position) / bounds.size);
			case PARENT: return p_parent >= 0.0 ? p_parent : Math::NaN;
			case OBJECT: return sources[p_term.index].distance(p_point, p_term.arg);
			case NOISE: return noise(p_point.x / p_term.arg, p_point.y / p_term.arg, seed ^ 0x4b5a959eU);
			default: return Math::NaN;
		}
	}

	double patches(Vector2 p_point) const {
		if (strength == 0.0) {
			return 1.0;
		}
		double x = p_point.x / scale;
		double y = p_point.y / scale;
		if (irregularity > 0.0) {
			const double u = x * 2.71;
			const double v = y * 2.71;
			x += irregularity * (noise(u, v, seed ^ 0x9e3779b9U) - 0.5);
			y += irregularity * (noise(u, v, seed ^ 0xc2b2ae35U) - 0.5);
		}
		const double t = Math::smoothstep(0.35, 0.65, double(noise(x, y, seed)));
		return 1.0 - strength + strength * t;
	}

	double evaluate(Vector2 p_point, double p_height, double p_slope, double p_parent, Dictionary *r_trace = nullptr, const Term *p_selected = nullptr, double *r_selected = nullptr) const {
		if (!p_point.is_finite() || !Math::is_finite(p_height) || !Math::is_finite(p_slope) ||
				MAX(Math::abs(p_point.x), Math::abs(p_point.y)) > 1e17) {
			if (r_trace) {
				(*r_trace)["error"] = "Invalid sample position, height or slope.";
			}
			return -1;
		}
		double stack[MAX_TERMS];
		int top = 0;
		double factor = 1.0;
		for (const Term &term : program) {
			if (term.op == ALL || term.op == ANY) {
				// All multiplies restrictions. Any takes the strongest match, so
				// overlapping alternatives never double a rule's contribution.
				double result = term.op == ALL ? 1.0 : 0.0;
				for (int i = 0; i < term.count; ++i) {
					const double pass = stack[--top];
					result = term.op == ALL ? result * pass : MAX(result, pass);
				}
				stack[top++] = term.invert ? 1.0 - result : result;
				continue;
			}
			const double value = raw(term, p_point, p_height, p_slope, p_parent);
			const bool missing = term.getter == PARENT && !(p_parent >= 0.0);
			const double weight = missing ? 0.0 : term.factor(value);
			if (p_selected == &term) {
				*r_selected = weight;
			}
			if (r_trace) {
				Dictionary entry;
				entry["function"] = GETTERS[term.getter].id;
				entry["raw"] = Math::is_finite(value) ? Variant(value) : Variant();
				entry["match"] = Math::is_finite(value);
				entry["factor"] = weight;
				entry["influence"] = term.op == INFLUENCE;
				Array terms = (*r_trace)["terms"];
				terms.push_back(entry);
			}
			if (missing) {
				if (r_trace) {
					(*r_trace)["error"] = "Missing parent distance.";
				}
				return -1;
			}
			if (term.op == INFLUENCE) {
				factor *= weight;
			} else {
				stack[top++] = weight;
			}
		}
		double conditions = 1.0;
		for (int i = 0; i < top; ++i) {
			conditions *= stack[i];
		}
		const bool allowed = conditions > 0.0;
		if (!allowed && !r_trace && !r_selected) {
			return -1;
		}
		const double distribution = patches(p_point);
		if (r_selected && !p_selected) {
			*r_selected = distribution;
		}
		if (r_trace) {
			(*r_trace)["allowed"] = allowed;
			(*r_trace)["influence"] = factor;
			(*r_trace)["distribution"] = distribution;
			(*r_trace)["factor"] = conditions * factor * distribution;
		}
		return allowed ? conditions * factor * distribution : -1;
	}
};

Dictionary CrimsonRegionConditionPlan::prepare(const Array &p_rows, int p_region, int p_rule, bool p_objects, const Rect2 &p_bounds, const Dictionary &p_masks, const Dictionary &p_sources) {
	Dictionary result;
	result["ok"] = false;
	if (p_region < 0 || p_region >= p_rows.size() || p_rows[p_region].get_type() != Variant::DICTIONARY) {
		result["error"] = "Invalid condition region.";
		return result;
	}
	const Dictionary row = p_rows[p_region];
	const Variant list = row.get(p_objects ? "objects" : "textures", Variant());
	if (list.get_type() != Variant::ARRAY || p_rule < 0 || p_rule >= Array(list).size() || Array(list).size() > (p_objects ? 32 : 16)) {
		result["error"] = "Invalid condition rule or rule count.";
		return result;
	}
	const Array rules = list;
	Inputs inputs;
	inputs.rows = p_rows;
	inputs.rules = rules;
	inputs.region = p_region;
	inputs.rule = p_rule;
	inputs.objects = p_objects;
	inputs.masks = p_masks;
	inputs.sources = p_sources;
	if (!inputs.visit(-1)) {
		result["error"] = "Invalid rule hierarchy.";
		return result;
	}
	HashSet<String> ids;
	for (const Variant &v : rules) {
		const Dictionary sibling = v;
		if (sibling.has("rule_id")) {
			const String id = sibling["rule_id"];
			if (!valid_string(sibling, "rule_id") || id.strip_edges().is_empty() || ids.has(id)) {
				result["error"] = "Expected a unique, nonempty rule ID.";
				return result;
			}
			ids.insert(id);
		}
	}
	const Dictionary rule = rules[p_rule];
	inputs.child = number(rule, "parent", -1.0) >= 0;
	const double seed = number(row, "seed", 0.0);
	if (!(seed >= INT32_MIN && seed <= UINT32_MAX && seed == Math::floor(seed))) {
		result["error"] = "Invalid region seed.";
		return result;
	}
	const String identity = rule.get("rule_id", String::num_int64(p_rule));
	Ref<CrimsonRegionConditionPlan> plan;
	plan.instantiate();
	plan->data = memnew(Data);
	plan->data->bounds = p_bounds;
	plan->data->seed = hash_fmix32(uint32_t(int64_t(seed)) ^ String(row.get("id", "")).hash() ^ identity.hash());
	const String error = plan->data->prepare(rule, inputs);
	result["error"] = error;
	if (error.is_empty()) {
		result["ok"] = true;
		result["plan"] = plan;
	}
	return result;
}

double CrimsonRegionConditionPlan::sample(Vector2 p_point, double p_height, double p_slope, double p_parent_distance) const {
	return data->evaluate(p_point, p_height, p_slope, p_parent_distance);
}

PackedFloat32Array CrimsonRegionConditionPlan::sample_batch(const PackedVector2Array &p_points, const PackedFloat32Array &p_heights, const PackedFloat32Array &p_slopes, const PackedFloat32Array &p_parent_distances) const {
	PackedFloat32Array result;
	if (p_points.size() != p_heights.size() || p_points.size() != p_slopes.size() ||
			(!p_parent_distances.is_empty() && p_points.size() != p_parent_distances.size())) {
		return result;
	}
	result.resize(p_points.size());
	float *out = result.ptrw();
	for (int i = 0; i < p_points.size(); ++i) {
		out[i] = sample(p_points[i], p_heights[i], p_slopes[i], p_parent_distances.is_empty() ? -1.0 : p_parent_distances[i]);
	}
	return result;
}

PackedVector2Array CrimsonRegionConditionPlan::preview_batch(const PackedVector2Array &p_points, const PackedFloat32Array &p_heights, const PackedFloat32Array &p_slopes, const PackedFloat32Array &p_parent_distances, int p_term) const {
	PackedVector2Array result;
	if (p_points.size() != p_heights.size() || p_points.size() != p_slopes.size() ||
			(!p_parent_distances.is_empty() && p_points.size() != p_parent_distances.size())) {
		return result;
	}
	const Term *term = p_term >= 0 && p_term < data->leaves.size() ? &data->program[data->leaves[p_term]] : nullptr;
	result.resize(p_points.size());
	Vector2 *out = result.ptrw();
	for (int i = 0; i < p_points.size(); ++i) {
		double selected_factor = 1.0;
		const double parent = p_parent_distances.is_empty() ? -1.0 : p_parent_distances[i];
		const double combined = data->evaluate(p_points[i], p_heights[i], p_slopes[i], parent, nullptr, term, term || p_term == -2 ? &selected_factor : nullptr);
		out[i] = Vector2(combined, selected_factor);
	}
	return result;
}

// A bounded, display-only sample of the active leaf. Authoring and placement
// continue to use full resolution. Coordinates here are absolute world X/Z.
Dictionary CrimsonRegionConditionPlan::visual_guide(int p_term, const PackedFloat32Array &p_heights, Vector2i p_size) const {
	if (!data || p_term < 0 || p_term >= data->leaves.size()) {
		return {};
	}
	const Term &term = data->program[data->leaves[p_term]];
	const Descriptor &getter = GETTERS[term.getter];
	Dictionary guide;
	guide["function"] = getter.id;
	guide["unit"] = String::utf8(getter.unit);
	guide["reference"] = data->references[p_term];
	guide["op"] = term.op == INFLUENCE ? "influence" : OPS[term.op];
	guide["low"] = term.low;
	guide["high"] = term.high;
	guide["invert"] = term.invert;
	guide["strength"] = term.strength;
	guide["smooth"] = term.smooth;
	guide["falloff"] = term.falloff;
	guide["falloff_mode"] = term.falloff_mode == CrimsonRegionFalloff::INSIDE ? "inside" : (term.falloff_mode == CrimsonRegionFalloff::OUTSIDE ? "outside" : "centered");
	guide["arg"] = term.arg;
	const Rect2 box = data->bounds;
	const SpatialIndex *index = nullptr;
	if (term.getter == CORNER || term.getter == INSIDE || term.getter == BOUNDARY) {
		const Outline &outline = data->outlines[term.index];
		index = term.getter == CORNER ? &outline.corners : &outline.edges;
		if (term.getter == CORNER) {
			// Use the very same merged boundary as the distance queries.
			PackedFloat32Array edges;
			for (const auto &edge : outline.edges.segments) {
				if (edges.size() >= 4096 * 4) {
					break;
				}
				edges.push_back(edge.a.x);
				edges.push_back(edge.a.y);
				edges.push_back(edge.b.x);
				edges.push_back(edge.b.y);
			}
			guide["outline"] = edges;
		}
	} else if (term.getter == OBJECT) {
		index = &data->sources[term.index];
	}
	if (term.fixed_corner >= 0) {
		const Vector2 origin = index->segments[term.fixed_corner].a;
		guide["origin"] = Array{ origin.x, origin.y };
	}
	if (index) {
		PackedFloat32Array refs;
		const Rect2 reach = box.grow(term.arg + 0.001);
		for (const auto &edge : index->segments) {
			if (term.getter == OBJECT && !reach.has_point(edge.a)) {
				continue;
			}
			if (refs.size() >= 4096 * 4) {
				guide["truncated"] = true;
				break;
			}
			refs.push_back(edge.a.x);
			refs.push_back(edge.a.y);
			refs.push_back(edge.b.x);
			refs.push_back(edge.b.y);
		}
		guide["refs"] = refs;
	}
	if (term.getter == PARENT || term.getter == CORNER || term.getter == INSIDE || term.getter == OBJECT) {
		return guide;
	}
	if (!box.has_area() || p_size.x < 2 || p_size.y < 2 || int64_t(p_size.x) * p_size.y > INT32_MAX) {
		return guide;
	}
	const int pad = (int64_t(p_size.x) + 2) * (int64_t(p_size.y) + 2) == p_heights.size() ? 1 : 0;
	if (!pad && int64_t(p_size.x) * p_size.y != p_heights.size()) {
		return guide;
	}
	const CrimsonRegionField::HeightField field{ p_heights.ptr(), p_size.x + 2 * pad, p_size.y + 2 * pad, pad,
		(p_size.x - 1) / double(box.size.x), (p_size.y - 1) / double(box.size.y) };
	constexpr int side = 65;
	const Vector2 step = box.size / (side - 1);
	PackedFloat32Array samples;
	samples.resize(side * side);
	float *values = samples.ptrw();
	for (int z = 0; z < side; ++z) {
		for (int x = 0; x < side; ++x) {
			const auto terrain = field.evaluate(x, z, Vector2i(side, side), term.getter == SLOPE);
			const double slope = Math::rad_to_deg(Math::atan(Math::sqrt(terrain.grade_squared)));
			values[z * side + x] = data->raw(term, box.position + Vector2(x, z) * step, terrain.height, slope, -1.0);
		}
	}
	guide["side"] = side;
	guide["samples"] = samples;
	// Interpolate the actual thresholds, including both ends of an influence.
	for (int level = 0; level < (term.high == term.low ? 1 : 2); ++level) {
		const float threshold = level ? term.high : term.low;
		PackedFloat32Array lines;
		for (int z = 0; z < side - 1; ++z) {
			for (int x = 0; x < side - 1; ++x) {
				const int i = z * side + x;
				const float v[] = { values[i], values[i + 1], values[i + side + 1], values[i + side] };
				const Vector2 corners[] = { Vector2(x, z), Vector2(x + 1, z), Vector2(x + 1, z + 1), Vector2(x, z + 1) };
				const bool above = (v[0] + v[1] + v[2] + v[3]) * 0.25f >= threshold;
				const int start = above == (v[0] >= threshold) ? 0 : 1;
				for (int k = 0; k < 4; ++k) {
					const int a = (k + start) % 4;
					const int b = (a + 1) % 4;
					if ((v[a] >= threshold) == (v[b] >= threshold)) {
						continue;
					}
					const Vector2 point = box.position + step * corners[a].lerp(corners[b], (threshold - v[a]) / (v[b] - v[a]));
					lines.push_back(point.x);
					lines.push_back(point.y);
				}
			}
		}
		guide[level ? "end_lines" : "start_lines"] = lines;
	}
	return guide;
}

Dictionary CrimsonRegionConditionPlan::inspect(Vector2 p_point, double p_height, double p_slope, double p_parent_distance) const {
	Dictionary trace;
	trace["terms"] = Array();
	trace["allowed"] = false;
	trace["factor"] = 0.0;
	trace["distribution"] = 1.0;
	data->evaluate(p_point, p_height, p_slope, p_parent_distance, &trace);
	return trace;
}

bool CrimsonRegionConditionPlan::needs_slope() const {
	return data->slope;
}

bool CrimsonRegionConditionPlan::has_inside_falloff() const {
	return data->inside_falloff;
}

double CrimsonRegionConditionPlan::selected(int p_term, Vector2 p_point, double p_height, double p_slope) const {
	if (p_term == -2) {
		return data->patches(p_point);
	}
	if (p_term < 0 || p_term >= data->leaves.size()) {
		return 0.0;
	}
	const Term &term = data->program[data->leaves[p_term]];
	return term.factor(data->raw(term, p_point, p_height, p_slope, -1.0));
}

CrimsonRegionConditionPlan::~CrimsonRegionConditionPlan() {
	if (data) {
		memdelete(data);
	}
}

void CrimsonRegionConditionPlan::_bind_methods() {
	ClassDB::bind_method(D_METHOD("sample", "point", "height", "slope", "parent_distance"), &CrimsonRegionConditionPlan::sample);
	ClassDB::bind_method(D_METHOD("sample_batch", "points", "heights", "slopes", "parent_distances"), &CrimsonRegionConditionPlan::sample_batch);
	ClassDB::bind_method(D_METHOD("preview_batch", "points", "heights", "slopes", "parent_distances", "term"), &CrimsonRegionConditionPlan::preview_batch);
	ClassDB::bind_method(D_METHOD("visual_guide", "term", "heights", "size"), &CrimsonRegionConditionPlan::visual_guide);
	ClassDB::bind_method(D_METHOD("inspect", "point", "height", "slope", "parent_distance"), &CrimsonRegionConditionPlan::inspect);
	ClassDB::bind_method(D_METHOD("needs_slope"), &CrimsonRegionConditionPlan::needs_slope);
}
#endif

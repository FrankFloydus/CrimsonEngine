#include "crimson_landscape_spline_mesh.h"

#include "crimson_landscape_spline.h"

#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/material.h"

void CrimsonLandscapeSplineMesh::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_mesh", "mesh"), &CrimsonLandscapeSplineMesh::set_mesh);
	ClassDB::bind_method(D_METHOD("get_mesh"), &CrimsonLandscapeSplineMesh::get_mesh);
	ClassDB::bind_method(D_METHOD("set_materials", "materials"), &CrimsonLandscapeSplineMesh::set_materials);
	ClassDB::bind_method(D_METHOD("get_materials"), &CrimsonLandscapeSplineMesh::get_materials);
	ClassDB::bind_method(D_METHOD("set_center_adjust", "offset"), &CrimsonLandscapeSplineMesh::set_center_adjust);
	ClassDB::bind_method(D_METHOD("get_center_adjust"), &CrimsonLandscapeSplineMesh::get_center_adjust);
	ClassDB::bind_method(D_METHOD("set_scale", "scale"), &CrimsonLandscapeSplineMesh::set_scale);
	ClassDB::bind_method(D_METHOD("get_scale"), &CrimsonLandscapeSplineMesh::get_scale);
	ClassDB::bind_method(D_METHOD("set_forward_axis", "axis"), &CrimsonLandscapeSplineMesh::set_forward_axis);
	ClassDB::bind_method(D_METHOD("get_forward_axis"), &CrimsonLandscapeSplineMesh::get_forward_axis);
	ClassDB::bind_method(D_METHOD("set_up_axis", "axis"), &CrimsonLandscapeSplineMesh::set_up_axis);
	ClassDB::bind_method(D_METHOD("get_up_axis"), &CrimsonLandscapeSplineMesh::get_up_axis);
	ClassDB::bind_method(D_METHOD("set_center_horizontally", "enabled"), &CrimsonLandscapeSplineMesh::set_center_horizontally);
	ClassDB::bind_method(D_METHOD("is_centering_horizontally"), &CrimsonLandscapeSplineMesh::is_centering_horizontally);
	ClassDB::bind_method(D_METHOD("set_scale_to_width", "enabled"), &CrimsonLandscapeSplineMesh::set_scale_to_width);
	ClassDB::bind_method(D_METHOD("is_scaling_to_width"), &CrimsonLandscapeSplineMesh::is_scaling_to_width);
	ClassDB::bind_method(D_METHOD("set_preserve_vertical_scale", "enabled"), &CrimsonLandscapeSplineMesh::set_preserve_vertical_scale);
	ClassDB::bind_method(D_METHOD("is_preserving_vertical_scale"), &CrimsonLandscapeSplineMesh::is_preserving_vertical_scale);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "mesh", PROPERTY_HINT_RESOURCE_TYPE, "Mesh"), "set_mesh", "get_mesh");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "materials", PROPERTY_HINT_ARRAY_TYPE, "Material"), "set_materials", "get_materials");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "center_horizontally"), "set_center_horizontally", "is_centering_horizontally");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "center_adjust", PROPERTY_HINT_NONE, "suffix:m"), "set_center_adjust", "get_center_adjust");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "scale_to_width"), "set_scale_to_width", "is_scaling_to_width");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "preserve_vertical_scale"), "set_preserve_vertical_scale", "is_preserving_vertical_scale");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "scale"), "set_scale", "get_scale");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "forward_axis", PROPERTY_HINT_ENUM, "X,Y,Z"), "set_forward_axis", "get_forward_axis");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "up_axis", PROPERTY_HINT_ENUM, "X,Y,Z"), "set_up_axis", "get_up_axis");
}

void CrimsonLandscapeSplineMesh::set_mesh(const Ref<Mesh> &p_mesh) {
	if (mesh == p_mesh) {
		return;
	}
	const Callable changed = callable_mp(static_cast<Resource *>(this), &Resource::emit_changed);
	if (mesh.is_valid()) {
		mesh->disconnect_changed(changed);
	}
	mesh = p_mesh;
	if (mesh.is_valid()) {
		mesh->connect_changed(changed);
	}
	emit_changed();
}

void CrimsonLandscapeSplineMesh::set_materials(const TypedArray<Material> &p_materials) {
	materials = p_materials;
	emit_changed();
}

void CrimsonLandscapeSplineMesh::set_center_adjust(const Vector2 &p_offset) {
	ERR_FAIL_COND(!p_offset.is_finite());
	center_adjust = p_offset;
	emit_changed();
}

void CrimsonLandscapeSplineMesh::set_scale(const Vector3 &p_scale) {
	ERR_FAIL_COND(!p_scale.is_finite());
	scale = p_scale;
	emit_changed();
}

void CrimsonLandscapeSplineMesh::set_forward_axis(int p_axis) {
	ERR_FAIL_INDEX(p_axis, 3);
	forward_axis = p_axis;
	emit_changed();
}

void CrimsonLandscapeSplineMesh::set_up_axis(int p_axis) {
	ERR_FAIL_INDEX(p_axis, 3);
	up_axis = p_axis;
	emit_changed();
}

void CrimsonLandscapeSplineMesh::set_center_horizontally(bool p_enabled) {
	center_horizontally = p_enabled;
	emit_changed();
}

void CrimsonLandscapeSplineMesh::set_scale_to_width(bool p_enabled) {
	scale_to_width = p_enabled;
	emit_changed();
}

void CrimsonLandscapeSplineMesh::set_preserve_vertical_scale(bool p_enabled) {
	preserve_vertical_scale = p_enabled;
	emit_changed();
}

bool CrimsonLandscapeSplineMesh::is_usable() const {
	if (mesh.is_null() || forward_axis == up_axis || scale.abs()[scale.abs().min_axis_index()] <= CMP_EPSILON) {
		return false;
	}
	const Vector3 size = mesh->get_aabb().size;
	return size[forward_axis] > CMP_EPSILON && (!scale_to_width || size[get_side_axis()] > CMP_EPSILON);
}

namespace {
Vector3 scale_for_width(const CrimsonLandscapeSplineMesh &p_entry, const AABB &p_bounds, real_t p_width) {
	Vector3 scale = p_entry.get_scale();
	if (p_entry.is_scaling_to_width()) {
		scale *= p_width * 2.0 / p_bounds.size[p_entry.get_side_axis()];
		if (p_entry.is_preserving_vertical_scale()) {
			scale[p_entry.get_up_axis()] = p_entry.get_scale()[p_entry.get_up_axis()];
		}
	}
	return scale;
}

real_t cosine_fraction(real_t p_t) {
	return 0.5 - 0.5 * Math::cos(p_t * Math::PI);
}

struct MeshRun {
	Ref<CrimsonLandscapeSplineMesh> entry;
	real_t start;
};

struct MeshSlice {
	Vector3 scale;
	Vector2 offset;
	real_t roll = 0.0;
};

MeshSlice make_slice(const CrimsonLandscapeSplineMesh &p_entry, const AABB &p_bounds, real_t p_width, real_t p_roll, real_t p_vertical_offset) {
	const Vector3 scale = scale_for_width(p_entry, p_bounds, p_width);
	Vector2 offset = p_entry.get_center_adjust();
	if (p_entry.is_centering_horizontally()) {
		offset.x -= p_bounds.get_center()[p_entry.get_side_axis()];
	}
	offset *= Vector2(scale[p_entry.get_side_axis()], scale[p_entry.get_up_axis()]);
	offset.y += p_vertical_offset;
	return { scale, offset.rotated(p_roll), p_roll };
}

Ref<ArrayMesh> deform_mesh(const CrimsonLandscapeSplineMesh &p_entry, const CrimsonLandscapeSplineCurve &p_curve, real_t p_first, real_t p_last,
		const MeshSlice &p_start, const MeshSlice &p_end, const Vector3 &p_origin) {
	Ref<ArrayMesh> result;
	result.instantiate();
	const Ref<Mesh> source = p_entry.get_mesh();
	const AABB bounds = source->get_aabb();
	const int forward_axis = p_entry.get_forward_axis();
	const int up_axis = p_entry.get_up_axis();
	const int side_axis = p_entry.get_side_axis();
	const bool reverse = p_entry.get_scale()[forward_axis] < 0.0;
	const TypedArray<Material> overrides = p_entry.get_materials();
	for (int surface = 0; surface < source->get_surface_count(); ++surface) {
		Array arrays = source->surface_get_arrays(surface);
		if (arrays.size() != Mesh::ARRAY_MAX || arrays[Mesh::ARRAY_VERTEX].get_type() != Variant::PACKED_VECTOR3_ARRAY) {
			continue;
		}
		PackedVector3Array vertices = arrays[Mesh::ARRAY_VERTEX];
		PackedVector3Array normals = arrays[Mesh::ARRAY_NORMAL];
		PackedFloat32Array tangents = arrays[Mesh::ARRAY_TANGENT];
		Vector3 *vertex_data = vertices.ptrw();
		Vector3 *normal_data = normals.size() == vertices.size() ? normals.ptrw() : nullptr;
		float *tangent_data = tangents.size() == vertices.size() * 4 ? tangents.ptrw() : nullptr;
		for (int i = 0; i < vertices.size(); ++i) {
			Vector3 source_vertex = vertex_data[i];
			const real_t ratio = (source_vertex[forward_axis] - bounds.position[forward_axis]) / bounds.size[forward_axis];
			const real_t along = reverse ? 1.0 - ratio : ratio;
			const real_t t = Math::lerp(p_first, p_last, along);
			const Vector3 direction = p_curve.derivative(t).normalized();
			const Vector3 along_axis = direction.is_zero_approx() ? (p_curve.to - p_curve.from).normalized() : direction;
			const Vector3 reference = Math::abs(along_axis.y) > 0.9999 ? Vector3(0, 0, 1) : Vector3(0, 1, 0);
			const Vector3 level_side = along_axis.cross(reference).normalized();
			const Vector3 level_up = level_side.cross(along_axis);
			const real_t roll = Math::lerp(p_start.roll, p_end.roll, along);
			const Vector3 up = level_up.rotated(along_axis, roll);
			Vector3 side = level_side.rotated(along_axis, roll);
			Basis slice;
			slice.set_column(forward_axis, reverse ? -along_axis : along_axis);
			slice.set_column(up_axis, up);
			slice.set_column(side_axis, side);
			if (slice.determinant() < 0.0) {
				side = -side;
				slice.set_column(side_axis, side);
			}
			const Vector3 scale = p_start.scale.lerp(p_end.scale, along);
			const Vector2 offset = p_start.offset.lerp(p_end.offset, along);
			slice.set_column(up_axis, up * scale[up_axis]);
			slice.set_column(side_axis, side * scale[side_axis]);
			source_vertex[forward_axis] = 0.0;
			vertex_data[i] = p_curve.at(t) - p_origin + slice.xform(source_vertex) + level_side * offset.x + level_up * offset.y;
			const real_t determinant = slice.determinant();
			if (normal_data && Math::abs(determinant) > CMP_EPSILON) {
				normal_data[i] = slice.inverse().transposed().xform(normal_data[i]).normalized();
			}
			if (tangent_data) {
				float *axis = tangent_data + 4 * i;
				const Vector3 transformed = slice.xform(Vector3(axis[0], axis[1], axis[2])).normalized();
				axis[0] = transformed.x;
				axis[1] = transformed.y;
				axis[2] = transformed.z;
				axis[3] *= determinant < 0.0 ? -1.0 : 1.0;
			}
		}
		arrays[Mesh::ARRAY_VERTEX] = vertices;
		if (normal_data) {
			arrays[Mesh::ARRAY_NORMAL] = normals;
		}
		if (tangent_data) {
			arrays[Mesh::ARRAY_TANGENT] = tangents;
		}
		const int index = result->get_surface_count();
		result->add_surface_from_arrays(source->surface_get_primitive_type(surface), arrays, TypedArray<Array>(), source->surface_get_lods(surface), source->surface_get_format(surface));
		if (result->get_surface_count() > index) {
			const Ref<Material> override_material = surface < overrides.size() ? Ref<Material>(overrides[surface]) : Ref<Material>();
			result->surface_set_material(index, override_material.is_valid() ? override_material : source->surface_get_material(surface));
		}
	}
	return result;
}
} // namespace

void rebuild_landscape_spline_segment_meshes(const CrimsonLandscapeSpline &p_graph, CrimsonLandscapeSplineSegment &p_segment) {
	p_segment.clear_generated_meshes();
	const TypedArray<CrimsonLandscapeSplineMesh> meshes = p_segment.get_mesh_entries();
	Vector<Ref<CrimsonLandscapeSplineMesh>> choices;
	for (int i = 0; i < meshes.size(); ++i) {
		const Ref<CrimsonLandscapeSplineMesh> entry = meshes[i];
		if (entry.is_valid() && entry->is_usable()) {
			choices.push_back(entry);
		}
	}
	CrimsonLandscapeSplineCurve curve;
	if (choices.is_empty() || !p_graph.get_segment_curve(&p_segment, curve)) {
		return;
	}
	const real_t length = curve.approximate_length(0.0, 1.0);
	if (length <= CMP_EPSILON || !Math::is_finite(length)) {
		return;
	}
	const CrimsonLandscapeSplinePoint *start = p_segment.get_endpoint(0);
	const CrimsonLandscapeSplinePoint *end = p_segment.get_endpoint(1);
	const Vector2 tangents = p_segment.get_tangent_lengths();
	const real_t start_roll = p_segment.get_connection_roll(0) * (tangents.x > 0.0 ? 1.0 : -1.0);
	const real_t end_roll = p_segment.get_connection_roll(1) * (tangents.y > 0.0 ? -1.0 : 1.0);
	Vector<MeshRun> layout;
	real_t fill = 0.0;
	uint32_t seed = p_segment.get_mesh_seed();
	while (fill < 1.0 && layout.size() < 20) {
		seed = seed * 196314165U + 907633515U;
		const int choice = int((uint64_t(seed >> 9) * choices.size()) >> 23);
		const Ref<CrimsonLandscapeSplineMesh> &entry = choices[choice];
		const AABB bounds = entry->get_mesh()->get_aabb();
		const real_t width = Math::lerp(start->get_width(), end->get_width(), cosine_fraction(fill));
		const real_t scaled_length = Math::abs(bounds.size[entry->get_forward_axis()] * scale_for_width(*entry.ptr(), bounds, width)[entry->get_forward_axis()]);
		if (scaled_length <= CMP_EPSILON || !Math::is_finite(scaled_length)) {
			break;
		}
		real_t fraction = scaled_length / length;
		if (fill + fraction <= 1.0) {
			for (int pass = 0; pass < 2; ++pass) {
				const real_t measured = curve.approximate_length(fill, fill + fraction);
				if (measured > CMP_EPSILON) {
					fraction *= scaled_length / measured;
				}
			}
		}
		if (!layout.is_empty() && 1.0 - fill < fill + fraction - 1.0) {
			break;
		}
		layout.push_back({ entry, fill });
		fill += fraction;
	}
	for (int index = 0; index < layout.size(); ++index) {
		const MeshRun &branch = layout[index];
		const real_t first = branch.start / fill;
		const real_t last = index + 1 < layout.size() ? layout[index + 1].start / fill : 1.0;
		const Vector3 center = curve.at(first).lerp(curve.at(last), 0.5);
		const AABB bounds = branch.entry->get_mesh()->get_aabb();
		const auto section = [&](real_t p_t) {
			const real_t blend = cosine_fraction(p_t);
			return make_slice(*branch.entry.ptr(), bounds, Math::lerp(start->get_width(), end->get_width(), blend),
					Math::lerp(start_roll, end_roll, blend), Math::lerp(start->get_mesh_vertical_offset(), end->get_mesh_vertical_offset(), blend));
		};
		const Ref<ArrayMesh> mesh = deform_mesh(*branch.entry.ptr(), curve, first, last, section(first), section(last), center);
		if (mesh->get_surface_count() > 0) {
			p_segment.add_generated_mesh(mesh, center);
		}
	}
}

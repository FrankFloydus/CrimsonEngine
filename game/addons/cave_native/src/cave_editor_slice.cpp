#include "cave_editor.h"

#include "cave_editor_ui.h"
#include "cave_graph.h"
#include "cave_node.h"
#include "cave_slice.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <exception>
#include <future>
#include <limits>
#include <memory>

namespace godot {
namespace {

constexpr double default_depth = 2.0;
constexpr double maximum_depth = 32.0;
const Vector3 up(0, 1, 0);

template <typename Value, typename Packed>
std::vector<Value> unpack(const Packed &packed) {
	if (packed.is_empty()) {
		return {};
	}
	return std::vector<Value>(packed.ptr(), packed.ptr() + packed.size());
}

struct JobResult {
	cave::LocalClip clip;
	uint64_t revision = 0;
	std::vector<cave::SliceOutput> surfaces;
};

bool equal_clip(const cave::LocalClip &left, const cave::LocalClip &right) {
	for (size_t index = 0; index < left.planes.size(); ++index) {
		if (!left.planes[index].is_equal_approx(right.planes[index])) {
			return false;
		}
	}
	return true;
}

} // namespace

struct CaveEditorSlice {
	double depth = default_depth;
	String passage_id;
	Vector3 toward_camera;
	Ref<ArrayMesh> source_mesh;
	std::shared_ptr<const std::vector<cave::SliceInput>> source;
	std::vector<Array> source_arrays;
	std::vector<Ref<Material>> materials;
	std::future<std::unique_ptr<JobResult>> worker;
	std::shared_ptr<std::atomic_bool> cancel;
	cave::LocalClip clip;
	bool requested = false;
	bool pending = false;
	uint64_t revision = 0;

	void load_source(const Ref<ArrayMesh> &mesh) {
		source_mesh = mesh;
		source_arrays.clear();
		materials.clear();
		auto input = std::make_shared<std::vector<cave::SliceInput>>();
		for (int surface = 0; surface < mesh->get_surface_count(); ++surface) {
			const Array arrays = mesh->surface_get_arrays(surface);
			cave::SliceInput entry;
			entry.vertices = unpack<Vector3>(PackedVector3Array(arrays[Mesh::ARRAY_VERTEX]));
			if (arrays[Mesh::ARRAY_NORMAL].get_type() == Variant::PACKED_VECTOR3_ARRAY) {
				entry.normals = unpack<Vector3>(PackedVector3Array(arrays[Mesh::ARRAY_NORMAL]));
			}
			if (arrays[Mesh::ARRAY_COLOR].get_type() == Variant::PACKED_COLOR_ARRAY) {
				entry.colors = unpack<Color>(PackedColorArray(arrays[Mesh::ARRAY_COLOR]));
			}
			if (arrays[Mesh::ARRAY_TEX_UV].get_type() == Variant::PACKED_VECTOR2_ARRAY) {
				entry.uvs = unpack<Vector2>(PackedVector2Array(arrays[Mesh::ARRAY_TEX_UV]));
			}
			if (arrays[Mesh::ARRAY_INDEX].get_type() == Variant::PACKED_INT32_ARRAY) {
				entry.indices = unpack<int32_t>(PackedInt32Array(arrays[Mesh::ARRAY_INDEX]));
			}
			if (entry.indices.empty()) {
				entry.indices.resize(entry.vertices.size());
				for (size_t index = 0; index < entry.vertices.size(); ++index) {
					entry.indices[index] = static_cast<int32_t>(index);
				}
			}
			input->push_back(std::move(entry));
			source_arrays.push_back(arrays);
			materials.push_back(mesh->surface_get_material(surface));
		}
		source = std::move(input);
	}

	void start_job() {
		pending = false;
		cancel = std::make_shared<std::atomic_bool>(false);
		worker = std::async(std::launch::async, [input = source, next_clip = clip, next_revision = revision, cancelled = cancel] {
			auto result = std::make_unique<JobResult>();
			result->clip = next_clip;
			result->revision = next_revision;
			result->surfaces.resize(input->size());
			for (size_t index = 0; index < input->size(); ++index) {
				if (!cave::slice_surface((*input)[index], next_clip, result->surfaces[index], *cancelled)) {
					return std::unique_ptr<JobResult>();
				}
			}
			return result;
		});
	}

	Ref<ArrayMesh> pack(const JobResult &result) const {
		Ref<ArrayMesh> mesh;
		mesh.instantiate();
		for (size_t index = 0; index < result.surfaces.size(); ++index) {
			const cave::SliceOutput &surface = result.surfaces[index];
			if (surface.indices.empty()) {
				continue;
			}
			Array arrays = source_arrays[index].duplicate(false);
			if (!surface.extra_vertices.empty()) {
				PackedVector3Array vertices = arrays[Mesh::ARRAY_VERTEX];
				PackedVector3Array normals;
				PackedColorArray colors;
				PackedVector2Array uvs;
				const int64_t original = vertices.size();
				const int64_t expanded = original + surface.extra_vertices.size();
				const cave::SliceInput &original_surface = (*source)[index];
				const bool has_normals = original_surface.normals.size() == size_t(original);
				const bool has_colors = original_surface.colors.size() == size_t(original);
				const bool has_uvs = original_surface.uvs.size() == size_t(original);
				vertices.resize(expanded);
				if (has_normals) {
					normals = arrays[Mesh::ARRAY_NORMAL];
					normals.resize(expanded);
				}
				if (has_colors) {
					colors = arrays[Mesh::ARRAY_COLOR];
					colors.resize(expanded);
				}
				if (has_uvs) {
					uvs = arrays[Mesh::ARRAY_TEX_UV];
					uvs.resize(expanded);
				}
				auto *vertex_data = vertices.ptrw();
				auto *normal_data = has_normals ? normals.ptrw() : nullptr;
				auto *color_data = has_colors ? colors.ptrw() : nullptr;
				auto *uv_data = has_uvs ? uvs.ptrw() : nullptr;
				for (size_t i = 0; i < surface.extra_vertices.size(); ++i) {
					const size_t vertex = original + i;
					const cave::SliceVertex &value = surface.extra_vertices[i];
					vertex_data[vertex] = value.position;
					if (normal_data != nullptr) {
						normal_data[vertex] = value.normal.normalized();
					}
					if (color_data != nullptr) {
						color_data[vertex] = value.color;
					}
					if (uv_data != nullptr) {
						uv_data[vertex] = value.uv;
					}
				}
				arrays[Mesh::ARRAY_VERTEX] = vertices;
				if (has_normals) {
					arrays[Mesh::ARRAY_NORMAL] = normals;
				}
				if (has_colors) {
					arrays[Mesh::ARRAY_COLOR] = colors;
				}
				if (has_uvs) {
					arrays[Mesh::ARRAY_TEX_UV] = uvs;
				}
			}
			PackedInt32Array indices;
			indices.resize(surface.indices.size());
			std::copy(surface.indices.begin(), surface.indices.end(), indices.ptrw());
			arrays[Mesh::ARRAY_INDEX] = indices;
			const int slot = mesh->get_surface_count();
			mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
			if (mesh->get_surface_count() > slot) {
				mesh->surface_set_material(slot, materials[index]);
			}
		}
		return mesh;
	}
};

namespace {

bool passage_clip(const Ref<CaveGraph> &graph, const Dictionary &passage, int segment, const Vector3 &toward_camera,
		double depth, cave::LocalClip &output) {
	const PackedStringArray route = passage.get("points", PackedStringArray());
	if (graph.is_null() || route.size() < 2) {
		return false;
	}
	Dictionary waypoints;
	const TypedArray<Dictionary> source_points = graph->get_points();
	for (int index = 0; index < source_points.size(); ++index) {
		const Dictionary point = source_points[index];
		waypoints[point.get("id", String())] = point;
	}
	std::vector<Vector3> positions;
	positions.reserve(route.size());
	real_t point_width = 1.0f;
	real_t point_ceiling = 1.0f;
	for (int point_index = 0; point_index < route.size(); ++point_index) {
		const Dictionary point = waypoints.get(route[point_index], Dictionary());
		const Variant position = point.get("position", Variant());
		if (position.get_type() != Variant::VECTOR3 || !Vector3(position).is_finite()) {
			return false;
		}
		positions.push_back(position);
		const real_t width = point.get("width_scale", 1.0);
		const real_t ceiling = point.get("ceiling_scale", 1.0);
		if (std::isfinite(width)) {
			point_width = std::max(point_width, width);
		}
		if (std::isfinite(ceiling)) {
			point_ceiling = std::max(point_ceiling, ceiling);
		}
	}
	const size_t selected = std::clamp(segment, 0, int(positions.size()) - 2);
	const Vector3 pivot = (positions[selected] + positions[selected + 1]) * 0.5f;
	Vector3 along = positions[selected + 1] - positions[selected];
	along.y = 0.0f;
	if (along.length_squared() < 1e-8f) {
		along = Vector3(0, 0, -1);
	}
	along.normalize();
	const std::array<Vector3, 3> axes{ along, up.cross(along), up };

	const int mode = passage.get("mode", cave::TUNNEL);
	const real_t preferred_width = mode == cave::STAIRS ?
			real_t(passage.get("stair_width", 1.65)) * 0.5f + 0.8f :
			real_t(passage.get("width_scale", 1.0)) * point_width * (mode == cave::CHAMBER ? 3.15f : 2.12f);
	const real_t preferred_roof = real_t(passage.get("ceiling_scale", 1.0)) * point_ceiling *
			(mode == cave::CHAMBER ? 4.32f : 3.28f);
	const real_t half_width = std::isfinite(preferred_width) ?
			std::clamp(preferred_width, real_t(0.9), real_t(16)) : real_t(2.12);
	const real_t roof = std::isfinite(preferred_roof) ?
			std::clamp(preferred_roof, real_t(2.2), real_t(18)) : real_t(3.28);
	const std::array<real_t, 3> positive_padding{ std::max(half_width * 0.65f, real_t(1.3)), half_width + 1.1f, roof + 1.05f };
	const std::array<real_t, 3> negative_padding{ positive_padding[0], positive_padding[1], 1.05f };
	for (size_t axis = 0; axis < axes.size(); ++axis) {
		real_t low = std::numeric_limits<real_t>::infinity();
		real_t high = -low;
		for (const Vector3 &point : positions) {
			const real_t value = axes[axis].dot(point);
			low = std::min(low, value);
			high = std::max(high, value);
		}
		output.planes[axis * 2] = Plane(axes[axis], high + positive_padding[axis]);
		output.planes[axis * 2 + 1] = Plane(-axes[axis], -low + negative_padding[axis]);
	}
	const real_t face_width = half_width * Vector2(toward_camera.x, toward_camera.z).length();
	const real_t face_height = toward_camera.y * (toward_camera.y > 0.0f ? roof : 0.95f);
	const real_t outer = toward_camera.dot(pivot) + std::hypot(face_width, face_height);
	output.planes[6] = Plane(-toward_camera, real_t(depth) - outer);
	return true;
}

} // namespace

bool CaveEditor::_local_cutaway_active() const {
	return local_slice != nullptr;
}

double CaveEditor::_local_cutaway_distance() const {
	return local_slice != nullptr ? local_slice->depth : default_depth;
}

void CaveEditor::_toggle_local_cutaway() {
	if (local_slice != nullptr) {
		_clear_local_cutaway();
	} else if (_cave() != nullptr && !_active_passage().is_empty()) {
		local_slice = std::make_shared<CaveEditorSlice>();
		_refresh_local_cutaway();
	}
	_update_toolbar();
}

void CaveEditor::_set_local_cutaway_distance(double depth) {
	if (local_slice == nullptr || !std::isfinite(depth)) {
		return;
	}
	local_slice->depth = std::clamp(depth, 0.0, maximum_depth);
	_refresh_local_cutaway();
}

void CaveEditor::_refresh_local_cutaway() {
	if (local_slice == nullptr) {
		return;
	}
	Cave *cave = _cave();
	const Dictionary passage = _active_passage();
	if (cave == nullptr || passage.is_empty()) {
		_clear_local_cutaway();
		return;
	}
	CaveEditorSlice &slice = *local_slice;
	if (slice.depth == 0.0) {
		if (slice.cancel != nullptr) {
			slice.cancel->store(true, std::memory_order_relaxed);
		}
		++slice.revision;
		slice.pending = false;
		slice.requested = false;
		cave->clear_local_cutaway_mesh();
		return;
	}
	if (slice.passage_id != selected_passage) {
		slice.passage_id = selected_passage;
		const Camera3D *camera = Object::cast_to<Camera3D>(ObjectDB::get_instance(last_camera));
		if (camera == nullptr) {
			if (EditorInterface *editor = EditorInterface::get_singleton()) {
				if (SubViewport *viewport = editor->get_editor_viewport_3d(0)) {
					camera = viewport->get_camera_3d();
				}
			}
		}
		slice.toward_camera = camera != nullptr ?
				cave->get_global_transform().affine_inverse().basis.xform(camera->get_camera_transform().basis.get_column(2)).normalized() :
				up;
		if (slice.toward_camera.length_squared() < 0.8f) {
			slice.toward_camera = up;
		}
	}
	const Ref<ArrayMesh> source_mesh = cave->get_editor_shell_mesh();
	if (source_mesh.is_null()) {
		return;
	}
	cave::LocalClip clip;
	if (!passage_clip(watched_graph, passage, selected_segment, slice.toward_camera, slice.depth, clip)) {
		_clear_local_cutaway();
		return;
	}
	const bool refresh_source = source_mesh != slice.source_mesh;
	if (!refresh_source && slice.requested && equal_clip(clip, slice.clip)) {
		return;
	}
	if (refresh_source) {
		slice.load_source(source_mesh);
	}
	slice.clip = clip;
	slice.requested = true;
	slice.pending = true;
	++slice.revision;
	if (slice.cancel != nullptr) {
		slice.cancel->store(true, std::memory_order_relaxed);
	}
	set_process(true);
	_poll_local_cutaway();
}

void CaveEditor::_clear_local_cutaway() {
	if (local_slice == nullptr) {
		return;
	}
	if (local_slice->cancel != nullptr) {
		local_slice->cancel->store(true, std::memory_order_relaxed);
	}
	if (local_slice->worker.valid()) {
		local_slice->worker.wait();
	}
	local_slice.reset();
	if (Cave *cave = _cave()) {
		cave->clear_local_cutaway_mesh();
	}
}

void CaveEditor::_poll_local_cutaway() {
	if (local_slice == nullptr) {
		return;
	}
	CaveEditorSlice &slice = *local_slice;
	if (slice.worker.valid() && slice.worker.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
		return;
	}
	try {
		if (slice.worker.valid()) {
			const std::unique_ptr<JobResult> result = slice.worker.get();
			slice.cancel.reset();
			if (result != nullptr && result->revision == slice.revision) {
				if (Cave *cave = _cave()) {
					cave->set_local_cutaway_mesh(slice.pack(*result), result->clip);
				}
			}
		}
		if (slice.pending) {
			slice.start_job();
		}
	} catch (const std::exception &) {
		_clear_local_cutaway();
		_update_toolbar();
		if (toolbar != nullptr) {
			toolbar->set_status("Could not build the local cutaway.");
		}
	}
}

} // namespace godot

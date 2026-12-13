/**************************************************************************/
/*  jolt_concave_polygon_shape_3d.cpp                                     */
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

#include "jolt_concave_polygon_shape_3d.h"

#include "jolt_terrain_shape_prebuild.h"

#include "../jolt_physics_server_3d.h"
#include "../jolt_project_settings.h"
#include "../misc/jolt_type_conversions.h"

#include "core/object/worker_thread_pool.h"
#include "core/string/print_string.h"
#include "scene/resources/3d/concave_polygon_shape_3d.h"
#include "servers/physics_3d/physics_server_3d.h"

#include <Jolt/Physics/Collision/Shape/MeshShape.h>

namespace {

JPH::ShapeSettings::ShapeResult build_concave_faces(const PackedVector3Array &p_faces) {
	JPH::TriangleList jolt_faces;
	jolt_faces.reserve(size_t(p_faces.size() / 3));

	const Vector3 *faces_begin = p_faces.ptr();
	const Vector3 *faces_end = faces_begin + p_faces.size();
	JPH::uint32 triangle_index = 0;

	for (const Vector3 *vertex = faces_begin; vertex != faces_end; vertex += 3) {
		const Vector3 *v0 = vertex + 0;
		const Vector3 *v1 = vertex + 1;
		const Vector3 *v2 = vertex + 2;

		// Jolt uses a different winding order, so we swizzle the vertices to account for that.
		jolt_faces.emplace_back(
				JPH::Float3((float)v2->x, (float)v2->y, (float)v2->z),
				JPH::Float3((float)v1->x, (float)v1->y, (float)v1->z),
				JPH::Float3((float)v0->x, (float)v0->y, (float)v0->z),
				0,
				triangle_index++);
	}

	JPH::MeshShapeSettings shape_settings(jolt_faces);
	shape_settings.mActiveEdgeCosThresholdAngle = JoltProjectSettings::active_edge_threshold_cos;
	shape_settings.mPerTriangleUserData = JoltProjectSettings::enable_ray_cast_face_index;
	return shape_settings.Create();
}

} // namespace

JPH::ShapeRefC JoltConcavePolygonShape3D::_build() const {
	const int vertex_count = (int)faces.size();
	if (unlikely(vertex_count == 0)) {
		return nullptr;
	}
	ERR_FAIL_COND_V_MSG(vertex_count < 3, nullptr, vformat("Failed to build Jolt Physics concave polygon shape with %s. It must have a vertex count of at least 3. This shape belongs to %s.", to_string(), _owners_to_string()));
	ERR_FAIL_COND_V_MSG(vertex_count % 3 != 0, nullptr, vformat("Failed to build Jolt Physics concave polygon shape with %s. It must have a vertex count that is divisible by 3. This shape belongs to %s.", to_string(), _owners_to_string()));

	const JPH::ShapeSettings::ShapeResult shape_result = build_concave_faces(faces);
	ERR_FAIL_COND_V_MSG(shape_result.HasError(), nullptr, vformat("Failed to build Jolt Physics concave polygon shape with %s. It returned the following error: '%s'. This shape belongs to %s.", to_string(), to_godot(shape_result.GetError()), _owners_to_string()));

	return shape_result.Get();
}

bool JoltConcavePolygonShape3D::cache_prebuilt(const PackedVector3Array &p_faces, const JPH::ShapeRefC &p_shape) {
	MutexLock lock(jolt_ref_mutex);
	if (jolt_ref != nullptr) {
		return true;
	}
	if (faces.ptr() != p_faces.ptr() && faces != p_faces) {
		return false;
	}
	jolt_ref = p_shape;
	return true;
}

struct JoltTerrainShapePrebuild {
	Ref<ConcavePolygonShape3D> resource;
	PackedVector3Array faces;
	JPH::ShapeRefC built;
	WorkerThreadPool::TaskID task = WorkerThreadPool::INVALID_TASK_ID;

	static void build(void *p_data) {
		JoltTerrainShapePrebuild &prebuild = *static_cast<JoltTerrainShapePrebuild *>(p_data);
		const JPH::ShapeSettings::ShapeResult result = build_concave_faces(prebuild.faces);
		if (!result.HasError()) {
			prebuild.built = result.Get();
		}
	}
};

bool jolt_can_prebuild_terrain_shape() {
	const JoltPhysicsServer3D *server = JoltPhysicsServer3D::get_singleton();
	return server && !server->is_on_separate_thread();
}

JoltTerrainShapePrebuild *jolt_begin_terrain_shape_prebuild(const Ref<ConcavePolygonShape3D> &p_shape, bool p_startup) {
	if (!jolt_can_prebuild_terrain_shape() || p_shape.is_null() || p_shape->is_local_to_scene()) {
		return nullptr;
	}
	const PackedVector3Array faces = p_shape->get_faces();
	const int max_face_vertices = p_startup ? 6 * 512 * 512 : 6 * 128 * 128;
	if (faces.size() < 3 || faces.size() > max_face_vertices || faces.size() % 3 != 0) {
		return nullptr;
	}
	auto *prebuild = memnew(JoltTerrainShapePrebuild);
	prebuild->resource = p_shape;
	prebuild->faces = faces;
	// Only the immutable vertex snapshot leaves the main thread.
	prebuild->task = WorkerThreadPool::get_singleton()->add_native_task(JoltTerrainShapePrebuild::build, prebuild, false, "Jolt terrain collision");
	return prebuild;
}

bool jolt_finish_terrain_shape_prebuild(JoltTerrainShapePrebuild *&r_prebuild, bool p_discard, bool *r_cached, bool p_wait) {
	if (!r_prebuild) {
		return true;
	}
	WorkerThreadPool *pool = WorkerThreadPool::get_singleton();
	if (!p_discard && !p_wait && !pool->is_task_completed(r_prebuild->task)) {
		return false;
	}
	const Error task_result = pool->wait_for_task_completion(r_prebuild->task);
	bool cached = false;
	if (!p_discard && task_result == OK && r_prebuild->built != nullptr && jolt_can_prebuild_terrain_shape()) {
		const RID rid = r_prebuild->resource->get_rid();
		// Flush queued shape data from the background resource load before inspecting its cache.
		PhysicsServer3D::get_singleton()->shape_get_type(rid);
		auto *shape = static_cast<JoltConcavePolygonShape3D *>(JoltPhysicsServer3D::get_singleton()->get_shape(rid));
		cached = shape && shape->cache_prebuilt(r_prebuild->faces, r_prebuild->built);
		print_verbose(vformat("Terrain collision prebuild %s for %s", cached ? "cached" : "discarded", r_prebuild->resource->get_path()));
	}
	if (r_cached) {
		*r_cached = cached;
	}
	memdelete(r_prebuild);
	r_prebuild = nullptr;
	return true;
}

AABB JoltConcavePolygonShape3D::_calculate_aabb() const {
	AABB result;

	for (int i = 0; i < faces.size(); ++i) {
		const Vector3 &vertex = faces[i];

		if (i == 0) {
			result.position = vertex;
		} else {
			result.expand_to(vertex);
		}
	}

	return result;
}

Variant JoltConcavePolygonShape3D::get_data() const {
	Dictionary data;
	data["faces"] = faces;
	data["backface_collision"] = back_face_collision;
	return data;
}

void JoltConcavePolygonShape3D::set_data(const Variant &p_data) {
	ERR_FAIL_COND(p_data.get_type() != Variant::DICTIONARY);

	const Dictionary data = p_data;

	const Variant maybe_faces = data.get("faces", Variant());
	ERR_FAIL_COND(maybe_faces.get_type() != Variant::PACKED_VECTOR3_ARRAY);

	const Variant maybe_back_face_collision = data.get("backface_collision", Variant());
	ERR_FAIL_COND(maybe_back_face_collision.get_type() != Variant::BOOL);

	const PackedVector3Array next_faces = maybe_faces;
	const bool next_back_face_collision = maybe_back_face_collision;
	// Debug visualization changes can resend shape data during scene instantiation.
	if (back_face_collision == next_back_face_collision && (faces.ptr() == next_faces.ptr() || faces == next_faces)) {
		return;
	}

	faces = next_faces;
	back_face_collision = next_back_face_collision;

	aabb = _calculate_aabb();

	destroy();
}

String JoltConcavePolygonShape3D::to_string() const {
	return vformat("{vertex_count=%d}", faces.size());
}

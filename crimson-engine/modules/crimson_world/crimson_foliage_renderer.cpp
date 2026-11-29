/**************************************************************************/
/*  crimson_foliage_renderer.cpp                                         */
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

#include "crimson_foliage_renderer.h"

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/3d/legacy_specular_material_3d.h"
#include "scene/resources/3d/world_3d.h"
#include "servers/physics_3d/physics_server_3d.h"
#include "servers/rendering/rendering_server.h"

namespace {

constexpr int TRANSFORM_FLOATS = 12;

void write_transform(float *r_destination, const Transform3D &p_transform) {
	for (int row = 0; row < 3; row++) {
		const Vector3 &basis_row = p_transform.basis.rows[row];
		r_destination[row * 4 + 0] = basis_row.x;
		r_destination[row * 4 + 1] = basis_row.y;
		r_destination[row * 4 + 2] = basis_row.z;
		r_destination[row * 4 + 3] = p_transform.origin[row];
	}
}

bool is_placement_bucket(const Variant *p_bucket) {
	if (!p_bucket || p_bucket->get_type() != Variant::PACKED_VECTOR3_ARRAY) {
		return false;
	}
	const PackedVector3Array placements = *p_bucket;
	return !placements.is_empty() && placements.size() % CrimsonFoliageRenderer::PLACEMENT_STRIDE == 0;
}

} // namespace

CrimsonFoliageRenderer::~CrimsonFoliageRenderer() {
	clear();
}

Transform3D CrimsonFoliageRenderer::_get_chunk_transform(const Node3D &p_owner, const Vector3 &p_chunk_origin) const {
	return p_owner.get_global_transform() * Transform3D(Basis(), p_chunk_origin - origin_offset);
}

void CrimsonFoliageRenderer::_free_mesh(MeshBatch &r_batch) {
	if (!r_batch.instance.is_valid()) {
		return;
	}
	if (RenderingServer *rendering = RenderingServer::get_singleton()) {
		rendering->free_rid(r_batch.instance);
		rendering->free_rid(r_batch.multimesh);
	}
	batch_count--;
	r_batch = MeshBatch();
}

void CrimsonFoliageRenderer::_free_collision(TypeBatch &r_batch) {
	if (!r_batch.collision_body.is_valid()) {
		return;
	}
	if (PhysicsServer3D *physics = PhysicsServer3D::get_singleton()) {
		physics->free_rid(r_batch.collision_body);
	}
	collision_count -= r_batch.collision_count;
	r_batch.collision_body = RID();
	r_batch.collision_count = 0;
}

void CrimsonFoliageRenderer::_free_type(TypeBatch &r_batch) {
	for (MeshBatch &mesh : r_batch.meshes) {
		_free_mesh(mesh);
	}
	r_batch.meshes.clear();
	_free_collision(r_batch);
	instance_count -= r_batch.instance_count;
	r_batch.instance_count = 0;
}

void CrimsonFoliageRenderer::clear() {
	for (KeyValue<Vector2i, Chunk> &chunk : chunks) {
		for (KeyValue<int, TypeBatch> &type : chunk.value.types) {
			_free_type(type.value);
		}
	}
	chunks.clear();
	collision_shapes.clear();
}

void CrimsonFoliageRenderer::sync_chunk(Node3D &p_owner, Vector2i p_chunk, real_t p_chunk_size, const Dictionary &p_buckets, const TypedArray<CrimsonFoliageType> &p_types, bool p_force_update) {
	Chunk *chunk = chunks.getptr(p_chunk);
	if (chunk) {
		for (auto it = chunk->types.begin(); it != chunk->types.end();) {
			const auto current = it;
			++it;
			const int index = current->key;
			if (index >= p_types.size() || !is_placement_bucket(p_buckets.getptr(index)) || Ref<CrimsonFoliageType>(p_types[index]).is_null()) {
				_free_type(current->value);
				chunk->types.remove(current);
			}
		}
	}

	if (!p_owner.is_inside_world() || p_buckets.is_empty() || !RenderingServer::get_singleton()) {
		if (chunk && chunk->types.is_empty()) {
			chunks.erase(p_chunk);
		}
		return;
	}
	const Ref<World3D> world = p_owner.get_world_3d();
	ERR_FAIL_COND(world.is_null());

	const Vector3 chunk_origin((p_chunk.x + real_t(0.5)) * p_chunk_size, 0, (p_chunk.y + real_t(0.5)) * p_chunk_size);
	if (chunk && chunk->origin != chunk_origin) {
		chunk->origin = chunk_origin;
		p_force_update = true;
	}

	for (const KeyValue<Variant, Variant> &entry : p_buckets) {
		if (entry.key.get_type() != Variant::INT) {
			continue;
		}
		const int64_t index = entry.key;
		if (index < 0 || index >= p_types.size() || !is_placement_bucket(&entry.value)) {
			continue;
		}
		const Ref<CrimsonFoliageType> type = p_types[index];
		if (type.is_null()) {
			continue;
		}
		if (!chunk) {
			chunk = &chunks[p_chunk];
			chunk->origin = chunk_origin;
		}
		TypeBatch &batch = chunk->types[int(index)];
		const PackedVector3Array placements = entry.value;
		// Packed arrays share storage until written. Untouched species can retain their previous GPU buffer.
		if (!p_force_update && batch.type == type && batch.placements.size() == placements.size() && batch.placements.ptr() == placements.ptr()) {
			continue;
		}
		_sync_type(p_owner, world, chunk->origin, type, placements, batch);
		if (batch.meshes.is_empty()) {
			chunk->types.erase(int(index));
		}
	}

	if (chunk && chunk->types.is_empty()) {
		chunks.erase(p_chunk);
	}
}

void CrimsonFoliageRenderer::_sync_type(Node3D &p_owner, const Ref<World3D> &p_world, const Vector3 &p_chunk_origin, const Ref<CrimsonFoliageType> &p_type, const PackedVector3Array &p_placements, TypeBatch &r_batch) {
	r_batch.type = p_type;
	r_batch.placements = p_placements;
	const Vector<CrimsonFoliageType::VisualPart> &parts = p_type->get_visual_parts();
	if (parts.is_empty()) {
		_free_type(r_batch);
		return;
	}

	const AABB mesh_bounds = p_type->get_bounds();
	AABB chunk_bounds;
	LocalVector<Transform3D> transforms;
	transforms.reserve(p_placements.size() / PLACEMENT_STRIDE);
	const Vector3 *placements = p_placements.ptr();
	for (int i = 0; i < p_placements.size(); i += PLACEMENT_STRIDE) {
		const real_t seed = placements[i + 2].x;
		if (!placements[i].is_finite() || !placements[i + 1].is_finite() || !Math::is_finite(seed) || seed < 0 || seed > 0xffffff) {
			continue;
		}
		const Transform3D plant = p_type->make_transform(placements[i] - p_chunk_origin, placements[i + 1], uint32_t(seed));
		if (!plant.is_finite()) {
			continue;
		}
		const AABB plant_bounds = plant.xform(mesh_bounds);
		chunk_bounds = transforms.is_empty() ? plant_bounds : chunk_bounds.merge(plant_bounds);
		transforms.push_back(plant);
	}

	if (transforms.is_empty()) {
		_free_type(r_batch);
		return;
	}

	RenderingServer *rendering = RenderingServer::get_singleton();
	const Transform3D chunk_transform = _get_chunk_transform(p_owner, p_chunk_origin);
	const bool is_visible = p_owner.is_visible_in_tree();
	const int count = transforms.size();
	const float cull_distance = p_type->get_cull_distance();
	const float margin = MIN(cull_distance * 0.1f, 12.0f);
	const Vector3 largest_plant_scale = p_type->get_scale_min().abs().max(p_type->get_scale_max().abs());
	const real_t scale_limit = largest_plant_scale[largest_plant_scale.max_axis_index()];
	const Vector3 owner_scale = chunk_transform.basis.get_scale_abs();
	const real_t owner_scale_ratio = owner_scale[owner_scale.max_axis_index()] / MAX(owner_scale[owner_scale.min_axis_index()], CMP_EPSILON);
	Vector<float> buffer;

	while (r_batch.meshes.size() > uint32_t(parts.size())) {
		_free_mesh(r_batch.meshes[r_batch.meshes.size() - 1]);
		r_batch.meshes.remove_at(r_batch.meshes.size() - 1);
	}
	r_batch.meshes.resize(parts.size());

	for (int i = 0; i < parts.size(); i++) {
		const CrimsonFoliageType::VisualPart &part = parts[i];
		MeshBatch &batch = r_batch.meshes[i];

		if (!batch.instance.is_valid()) {
			batch.multimesh = rendering->multimesh_create();
			batch.instance = rendering->instance_create();
			rendering->instance_set_base(batch.instance, batch.multimesh);
			rendering->instance_set_scenario(batch.instance, p_world->get_scenario());
			batch_count++;
		}
		if (batch.capacity < count || batch.capacity / 3 > count) {
			batch.capacity = Math::next_power_of_2(uint32_t(count));
			rendering->multimesh_allocate_data(batch.multimesh, batch.capacity, RSE::MULTIMESH_TRANSFORM_3D);
		}
		if (batch.mesh != part.mesh) {
			rendering->multimesh_set_mesh(batch.multimesh, part.mesh->get_rid());
			batch.mesh = part.mesh;
		}
		if (batch.material_override != part.material_override) {
			rendering->instance_geometry_set_material_override(batch.instance, part.material_override.is_valid() ? part.material_override->get_rid() : RID());
			batch.material_override = part.material_override;
		}
		if (batch.material_overlay != part.material_overlay) {
			rendering->instance_geometry_set_material_overlay(batch.instance, part.material_overlay.is_valid() ? part.material_overlay->get_rid() : RID());
			batch.material_overlay = part.material_overlay;
		}

		ERR_FAIL_COND(buffer.resize(batch.capacity * TRANSFORM_FLOATS) != OK);
		float *rows = buffer.ptrw();
		if (part.transform == Transform3D()) {
			for (int plant = 0; plant < count; plant++) {
				write_transform(rows + plant * TRANSFORM_FLOATS, transforms[plant]);
			}
		} else {
			for (int plant = 0; plant < count; plant++) {
				write_transform(rows + plant * TRANSFORM_FLOATS, transforms[plant] * part.transform);
			}
		}
		for (int slot = count; slot < batch.capacity; slot++) {
			write_transform(rows + slot * TRANSFORM_FLOATS, Transform3D());
		}
		rendering->multimesh_set_buffer(batch.multimesh, buffer);
		rendering->multimesh_set_visible_instances(batch.multimesh, count);
		float wind_margin = 0.0f;
		const Ref<LegacySpecularMaterial3D> override_material = part.material_override;
		if (override_material.is_valid()) {
			wind_margin = override_material->get_wind_cull_margin();
		} else if (part.material_override.is_null()) {
			for (int surface = 0; surface < part.mesh->get_surface_count(); surface++) {
				const Ref<LegacySpecularMaterial3D> material = part.mesh->surface_get_material(surface);
				if (material.is_valid()) {
					wind_margin = MAX(wind_margin, material->get_wind_cull_margin());
				}
			}
		}
		const Vector3 part_scale = part.transform.basis.get_scale_abs();
		const real_t authored_margin = part.extra_cull_margin * part_scale[part_scale.max_axis_index()];
		const real_t weather_margin = wind_margin * part_scale.y * owner_scale_ratio;
		const real_t padding = MAX(authored_margin, weather_margin) * scale_limit;
		rendering->multimesh_set_custom_aabb(batch.multimesh, chunk_bounds.grow(0.05 + padding));
		rendering->instance_set_transform(batch.instance, chunk_transform);
		rendering->instance_set_visible(batch.instance, is_visible);
		rendering->instance_geometry_set_visibility_range(batch.instance, 0, cull_distance - margin, 0, margin, RSE::VISIBILITY_RANGE_FADE_SELF);
		rendering->instance_geometry_set_lod_bias(batch.instance, p_type->get_lod_bias());
		rendering->instance_geometry_set_cast_shadows_setting(batch.instance, p_type->get_cast_shadows() ? part.shadow_casting : RSE::SHADOW_CASTING_SETTING_OFF);
	}

	instance_count += count - r_batch.instance_count;
	r_batch.instance_count = count;
	_sync_collision(p_owner, p_world, chunk_transform, transforms, *p_type.ptr(), r_batch);
}

void CrimsonFoliageRenderer::_sync_collision(Node3D &p_owner, const Ref<World3D> &p_world, const Transform3D &p_chunk_transform, const LocalVector<Transform3D> &p_transforms, const CrimsonFoliageType &p_type, TypeBatch &r_batch) {
	const float radius = p_type.get_collision_radius();
	PhysicsServer3D *physics = PhysicsServer3D::get_singleton();
	if (radius <= 0 || !physics || Engine::get_singleton()->is_editor_hint()) {
		_free_collision(r_batch);
		return;
	}

	const float height = MAX(p_type.get_collision_height(), radius * 2.0f);
	Ref<CapsuleShape3D> &shape = collision_shapes[p_type.get_instance_id()];
	if (shape.is_null()) {
		shape.instantiate();
	}
	if (shape->get_radius() != radius) {
		shape->set_radius(radius);
	}
	if (shape->get_height() != height) {
		shape->set_height(height);
	}

	if (r_batch.collision_body.is_valid()) {
		// Build the compound before reinserting it in the active physics space.
		physics->body_set_space(r_batch.collision_body, RID());
		physics->body_clear_shapes(r_batch.collision_body);
	} else {
		r_batch.collision_body = physics->body_create();
		if (!r_batch.collision_body.is_valid()) {
			return;
		}
		physics->body_set_mode(r_batch.collision_body, PS3DE::BODY_MODE_STATIC);
		physics->body_set_collision_layer(r_batch.collision_body, 1);
		physics->body_set_collision_mask(r_batch.collision_body, 0);
		physics->body_attach_object_instance_id(r_batch.collision_body, p_owner.get_instance_id());
	}

	const Vector3 contact = p_type.get_auto_ground_contact() ? p_type.get_contact_point() : Vector3();
	for (const Transform3D &plant : p_transforms) {
		const Basis orientation = plant.basis.orthonormalized();
		// Capsules need uniform scale for both physics backends. Match the wider horizontal scale.
		const real_t scale = MAX(plant.basis.get_column(0).length(), plant.basis.get_column(2).length());
		const Vector3 center = plant.xform(contact) + orientation.get_column(1) * (height * scale * 0.5);
		physics->body_add_shape(r_batch.collision_body, shape->get_rid(), Transform3D(orientation.scaled_local(Vector3(scale, scale, scale)), center));
	}
	physics->body_set_state(r_batch.collision_body, PS3DE::BODY_STATE_TRANSFORM, p_chunk_transform);
	physics->body_set_space(r_batch.collision_body, p_world->get_space());
	collision_count += int(p_transforms.size()) - r_batch.collision_count;
	r_batch.collision_count = p_transforms.size();
}

void CrimsonFoliageRenderer::update_transform(const Node3D &p_owner) {
	RenderingServer *rendering = RenderingServer::get_singleton();
	PhysicsServer3D *physics = PhysicsServer3D::get_singleton();
	if (!p_owner.is_inside_tree() || !rendering) {
		return;
	}
	for (const KeyValue<Vector2i, Chunk> &chunk : chunks) {
		const Transform3D transform = _get_chunk_transform(p_owner, chunk.value.origin);
		for (const KeyValue<int, TypeBatch> &type : chunk.value.types) {
			for (const MeshBatch &mesh : type.value.meshes) {
				rendering->instance_set_transform(mesh.instance, transform);
				rendering->instance_teleport(mesh.instance);
			}
			if (physics && type.value.collision_body.is_valid()) {
				physics->body_set_state(type.value.collision_body, PS3DE::BODY_STATE_TRANSFORM, transform);
			}
		}
	}
}

void CrimsonFoliageRenderer::update_visibility(const Node3D &p_owner) {
	if (RenderingServer *rendering = RenderingServer::get_singleton()) {
		const bool visible = p_owner.is_visible_in_tree();
		for (const KeyValue<Vector2i, Chunk> &chunk : chunks) {
			for (const KeyValue<int, TypeBatch> &type : chunk.value.types) {
				for (const MeshBatch &mesh : type.value.meshes) {
					rendering->instance_set_visible(mesh.instance, visible);
				}
			}
		}
	}
}

void CrimsonFoliageRenderer::set_origin_offset(const Node3D &p_owner, const Vector3 &p_local_offset) {
	if (origin_offset != p_local_offset) {
		origin_offset = p_local_offset;
		update_transform(p_owner);
	}
}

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
#include "core/templates/hash_set.h"
#include "scene/3d/multimesh_instance_3d.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/3d/world_3d.h"
#include "scene/resources/weather_material_3d.h"
#include "servers/physics_3d/physics_server_3d.h"
#include "servers/rendering/rendering_server.h"

namespace {

constexpr int TRANSFORM_FLOATS = 12;
constexpr int CUSTOM_FLOATS = 4;
constexpr uint32_t MAX_PLACEMENT_SEED = 0xffffff;
constexpr real_t MAX_WIND_SPEED = 35.0;

bool has_wind_weights(const FoliageType::VisualPart &p_part) {
	const StringName marker = SNAME("_dynamic_sky_foliage_vertex_weights");
	if (p_part.material_override.is_valid()) {
		return bool(p_part.material_override->get_meta(marker, false));
	}
	for (int surface = 0; surface < p_part.mesh->get_surface_count(); surface++) {
		const Ref<Material> material = p_part.mesh->surface_get_material(surface);
		if (material.is_valid() && bool(material->get_meta(marker, false))) {
			return true;
		}
	}
	return false;
}

float get_wind_margin(const Ref<Material> &p_material) {
	const Ref<WeatherMaterial3D> weather_material = p_material;
	if (weather_material.is_valid()) {
		const Vector4 settings = weather_material->get_foliage_wind();
		return settings.z * MAX_WIND_SPEED * (1.0 + settings.w);
	}
	const Ref<ShaderMaterial> shader_material = p_material;
	if (shader_material.is_valid()) {
		const Variant amplitude = shader_material->get_shader_parameter(SNAME("wind_meters"));
		if (amplitude.get_type() == Variant::FLOAT) {
			// The card shader caps the gust envelope at four times the base displacement.
			return MAX(0.0f, float(amplitude)) * 4.12f;
		}
	}
	return 0.0f;
}

void write_transform(float *r_destination, const Transform3D &p_transform) {
	for (int row = 0; row < 3; row++) {
		const Vector3 &basis_row = p_transform.basis.rows[row];
		r_destination[row * 4 + 0] = basis_row.x;
		r_destination[row * 4 + 1] = basis_row.y;
		r_destination[row * 4 + 2] = basis_row.z;
		r_destination[row * 4 + 3] = p_transform.origin[row];
	}
}

bool is_valid_placement(const Vector3 *p_record) {
	const real_t seed = p_record[2].x;
	return p_record[0].is_finite() && p_record[1].is_finite() && Math::is_finite(seed) && seed >= 0 && seed <= MAX_PLACEMENT_SEED;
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
	if (MultiMeshInstance3D *instance = ObjectDB::get_instance<MultiMeshInstance3D>(r_batch.instance)) {
		memdelete(instance);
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

int CrimsonFoliageRenderer::get_placement_transform_id(const Vector3 &p_record_data) {
	return p_record_data.y >= 1 && p_record_data.y <= MAX_PLACEMENT_TRANSFORM_ID ? int(p_record_data.y) : 0;
}

Transform3D CrimsonFoliageRenderer::make_placement_transform(const FoliageType &p_type, const Vector3 &p_anchor, const Vector3 &p_normal, const Vector3 &p_record_data,
		const Dictionary &p_transforms, const Basis &p_transform_basis) {
	const int id = get_placement_transform_id(p_record_data);
	if (const Variant *transform = id > 0 ? p_transforms.getptr(id) : nullptr) {
		const Transform3D offset = *transform;
		return Transform3D(p_transform_basis * offset.basis, p_anchor + p_transform_basis.xform(offset.origin));
	}
	return p_type.make_transform(p_anchor, p_normal, uint32_t(p_record_data.x));
}

void CrimsonFoliageRenderer::sync_chunk(Node3D &p_owner, Vector2i p_chunk, real_t p_chunk_size, const Dictionary &p_buckets, const TypedArray<FoliageType> &p_types, const Dictionary &p_transforms, bool p_force_update, const Basis &p_transform_basis) {
	Chunk *chunk = chunks.getptr(p_chunk);
	if (chunk) {
		for (auto it = chunk->types.begin(); it != chunk->types.end();) {
			const auto current = it;
			++it;
			const int index = current->key;
			if (index >= p_types.size() || !is_placement_bucket(p_buckets.getptr(index)) || Ref<FoliageType>(p_types[index]).is_null()) {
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
		const Ref<FoliageType> type = p_types[index];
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
		_sync_type(p_owner, world, chunk->origin, type, placements, p_transforms, p_transform_basis, batch);
		if (batch.meshes.is_empty()) {
			chunk->types.erase(int(index));
		}
	}

	if (chunk && chunk->types.is_empty()) {
		chunks.erase(p_chunk);
	}
}

void CrimsonFoliageRenderer::_sync_type(Node3D &p_owner, const Ref<World3D> &p_world, const Vector3 &p_chunk_origin, const Ref<FoliageType> &p_type, const PackedVector3Array &p_placements, const Dictionary &p_transforms, const Basis &p_transform_basis, TypeBatch &r_batch) {
	r_batch.type = p_type;
	r_batch.placements = p_placements;
	const Vector<FoliageType::VisualPart> &parts = p_type->get_visual_parts();
	if (parts.is_empty()) {
		_free_type(r_batch);
		return;
	}

	const AABB mesh_bounds = p_type->get_bounds();
	bool use_wind_seed = false;
	for (const FoliageType::VisualPart &part : parts) {
		if (part.tree_wind_mode != FoliageType::TREE_WIND_GENERIC || has_wind_weights(part)) {
			use_wind_seed = true;
			break;
		}
	}
	const int stride = TRANSFORM_FLOATS + (use_wind_seed ? CUSTOM_FLOATS : 0);
	AABB chunk_bounds;
	LocalVector<Transform3D> transforms;
	transforms.reserve(p_placements.size() / PLACEMENT_STRIDE);
	LocalVector<uint32_t> placement_seeds;
	if (use_wind_seed) {
		placement_seeds.reserve(p_placements.size() / PLACEMENT_STRIDE);
	}
	const Vector3 *placements = p_placements.ptr();
	for (int i = 0; i < p_placements.size(); i += PLACEMENT_STRIDE) {
		if (!is_valid_placement(placements + i)) {
			continue;
		}
		const Transform3D plant = make_placement_transform(*p_type.ptr(), placements[i] - p_chunk_origin, placements[i + 1], placements[i + 2], p_transforms, p_transform_basis);
		if (!plant.is_finite()) {
			continue;
		}
		const AABB plant_bounds = plant.xform(mesh_bounds);
		chunk_bounds = transforms.is_empty() ? plant_bounds : chunk_bounds.merge(plant_bounds);
		transforms.push_back(plant);
		if (use_wind_seed) {
			placement_seeds.push_back(uint32_t(placements[i + 2].x));
		}
	}

	if (transforms.is_empty()) {
		_free_type(r_batch);
		return;
	}

	const Transform3D chunk_transform = _get_chunk_transform(p_owner, p_chunk_origin);
	const Transform3D local_transform(Basis(), p_chunk_origin - origin_offset);
	const int count = transforms.size();
	const float cull_distance = p_type->get_cull_distance();
	const float margin = MIN(cull_distance * 0.1f, 12.0f);
	const Vector3 largest_plant_scale = p_type->get_scale_min().abs().max(p_type->get_scale_max().abs());
	const real_t scale_limit = largest_plant_scale[largest_plant_scale.max_axis_index()];
	const Vector3 owner_scale = chunk_transform.basis.get_scale_abs();
	const real_t smallest_owner_axis = MAX(owner_scale[owner_scale.min_axis_index()], CMP_EPSILON);
	Vector<float> buffer;
	Transform3D buffer_transform;

	while (r_batch.meshes.size() > uint32_t(parts.size())) {
		_free_mesh(r_batch.meshes[r_batch.meshes.size() - 1]);
		r_batch.meshes.remove_at(r_batch.meshes.size() - 1);
	}
	r_batch.meshes.resize(parts.size());

	for (int i = 0; i < parts.size(); i++) {
		const FoliageType::VisualPart &part = parts[i];
		MeshBatch &batch = r_batch.meshes[i];

		MultiMeshInstance3D *instance = ObjectDB::get_instance<MultiMeshInstance3D>(batch.instance);
		const bool is_new = instance == nullptr;
		if (is_new) {
			if (batch.instance.is_valid()) {
				_free_mesh(batch);
			}
			instance = memnew(MultiMeshInstance3D);
			batch.instance = instance->get_instance_id();
			batch.multimesh.instantiate();
			batch.multimesh->set_transform_format(MultiMesh::TRANSFORM_3D);
			instance->set_multimesh(batch.multimesh);
			instance->set_physics_interpolation_mode(Node::PHYSICS_INTERPOLATION_MODE_OFF);
			instance->set_meta(SNAME("_crimson_foliage_batch"), true);
			batch_count++;
		}
		const StringName tree_wind_marker = SNAME("_crimson_catalogue_tree_wind");
		if (int(instance->get_meta(tree_wind_marker, FoliageType::TREE_WIND_GENERIC)) != part.tree_wind_mode) {
			if (part.tree_wind_mode == FoliageType::TREE_WIND_GENERIC) {
				instance->remove_meta(tree_wind_marker);
			} else {
				instance->set_meta(tree_wind_marker, part.tree_wind_mode);
			}
		}
		if (batch.multimesh->is_using_custom_data() != use_wind_seed) {
			batch.multimesh->set_instance_count(0);
			batch.multimesh->set_use_custom_data(use_wind_seed);
		}
		int capacity = batch.multimesh->get_instance_count();
		if (capacity < count || capacity / 3 > count) {
			capacity = Math::next_power_of_2(uint32_t(count));
			batch.multimesh->set_instance_count(capacity);
		}
		if (batch.mesh != part.mesh) {
			batch.multimesh->set_mesh(part.mesh);
			batch.mesh = part.mesh;
		}
		if (batch.material_override != part.material_override) {
			instance->set_material_override(part.material_override);
			batch.material_override = part.material_override;
		}
		if (batch.material_overlay != part.material_overlay) {
			instance->set_material_overlay(part.material_overlay);
			batch.material_overlay = part.material_overlay;
		}

		// Trunk and crown parts often use the same local transform and capacity.
		if (buffer.size() != capacity * stride || buffer_transform != part.transform) {
			ERR_FAIL_COND(buffer.resize(capacity * stride) != OK);
			buffer_transform = part.transform;
			float *rows = buffer.ptrw();
			if (part.transform == Transform3D()) {
				for (int plant = 0; plant < count; plant++) {
					write_transform(rows + plant * stride, transforms[plant]);
				}
			} else {
				for (int plant = 0; plant < count; plant++) {
					write_transform(rows + plant * stride, transforms[plant] * part.transform);
				}
			}
			for (int slot = count; slot < capacity; slot++) {
				write_transform(rows + slot * stride, Transform3D());
			}
			if (use_wind_seed) {
				// Share the persisted seed across all mesh parts and streaming origins.
				for (int plant = 0; plant < capacity; plant++) {
					float *custom = rows + plant * stride + TRANSFORM_FLOATS;
					custom[0] = plant < count ? float(placement_seeds[plant]) / float(MAX_PLACEMENT_SEED) : 0.0f;
					custom[1] = 0.0f;
					custom[2] = 0.0f;
					custom[3] = 1.0f;
				}
			}
		}
		float wind_margin = get_wind_margin(part.material_override);
		if (part.material_override.is_null()) {
			for (int surface = 0; surface < part.mesh->get_surface_count(); surface++) {
				wind_margin = MAX(wind_margin, get_wind_margin(part.mesh->surface_get_material(surface)));
			}
		}
		const Vector3 part_scale = part.transform.basis.get_scale_abs();
		const real_t authored_margin = part.extra_cull_margin * part_scale[part_scale.max_axis_index()] * scale_limit;
		// Wind bends in world meters, including plants whose instance scale is below one.
		const real_t weather_margin = wind_margin / smallest_owner_axis;
		const real_t padding = MAX(authored_margin, weather_margin);
		const AABB batch_bounds = chunk_bounds.grow(0.05 + padding);
		if (batch.multimesh->get_custom_aabb() != batch_bounds) {
			// Install the known bounds before the upload to avoid a second scan
			// of every transform in the rendering backend on the first update.
			batch.multimesh->set_custom_aabb(batch_bounds);
		}
		batch.multimesh->set_buffer(buffer);
		batch.multimesh->set_visible_instance_count(count);
		if (instance->get_transform() != local_transform) {
			instance->set_transform(local_transform);
		}
		instance->set_visibility_range_end(cull_distance - margin);
		instance->set_visibility_range_end_margin(margin);
		instance->set_visibility_range_fade_mode(GeometryInstance3D::VISIBILITY_RANGE_FADE_SELF);
		instance->set_lod_bias(p_type->get_lod_bias());
		instance->set_cast_shadows_setting(p_type->get_cast_shadows() ? GeometryInstance3D::ShadowCastingSetting(part.shadow_casting) : GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		if (is_new) {
			// The sky discovers this batch without serializing an editor-visible node for every chunk.
			p_owner.add_child(instance, false, Node::INTERNAL_MODE_BACK);
		}
	}

	instance_count += count - r_batch.instance_count;
	r_batch.instance_count = count;
	_sync_collision(p_owner, p_world, chunk_transform, transforms, *p_type.ptr(), r_batch);
}

#ifdef TOOLS_ENABLED
namespace {

struct DragPreviewInstance {
	Transform3D transform;
	real_t seed;
};

Ref<MultiMesh> make_drag_preview_mesh(const MultiMesh &p_original, const Transform3D &p_part,
		const LocalVector<DragPreviewInstance> &p_instances) {
	Ref<MultiMesh> result;
	result.instantiate();
	result->set_transform_format(MultiMesh::TRANSFORM_3D);
	result->set_use_custom_data(p_original.is_using_custom_data());
	result->set_mesh(p_original.get_mesh());
	result->set_custom_aabb(p_original.get_custom_aabb());
	if (p_instances.is_empty()) {
		return result;
	}

	const bool use_seed = result->is_using_custom_data();
	const int stride = TRANSFORM_FLOATS + (use_seed ? CUSTOM_FLOATS : 0);
	Vector<float> buffer;
	ERR_FAIL_COND_V(buffer.resize(p_instances.size() * stride) != OK, Ref<MultiMesh>());
	float *destination = buffer.ptrw();
	for (const DragPreviewInstance &instance : p_instances) {
		write_transform(destination, instance.transform * p_part);
		if (use_seed) {
			destination[TRANSFORM_FLOATS + 0] = float(instance.seed) / float(MAX_PLACEMENT_SEED);
			destination[TRANSFORM_FLOATS + 1] = 0.0f;
			destination[TRANSFORM_FLOATS + 2] = 0.0f;
			destination[TRANSFORM_FLOATS + 3] = 1.0f;
		}
		destination += stride;
	}
	result->set_instance_count(p_instances.size());
	result->set_buffer(buffer);
	return result;
}

} // namespace

void CrimsonFoliageRenderer::create_drag_preview(const EditorSelectionChunks &p_selection, const Dictionary &p_transforms, const Basis &p_attachment_basis,
		bool p_mesh_receiver, Node3D &p_group, LocalVector<DragPreviewBatch> &r_batches) const {
	for (const KeyValue<Vector2i, EditorSelectionTypes> &selected_chunk : p_selection) {
		const Chunk *chunk = chunks.getptr(selected_chunk.key);
		if (!chunk) {
			continue;
		}
		for (const KeyValue<int, EditorSelectionKeys> &selected_type : selected_chunk.value) {
			const TypeBatch *batch = chunk->types.getptr(selected_type.key);
			if (!batch || batch->type.is_null()) {
				continue;
			}
			HashSet<Vector4> selected_records;
			for (const KeyValue<Vector4, Vector3> &selected : selected_type.value) {
				const Vector3 point = p_attachment_basis.xform(selected.value);
				selected_records.insert(Vector4(point.x, p_mesh_receiver ? point.y : real_t(0), point.z, selected.key.w));
			}
			LocalVector<DragPreviewInstance> stationary;
			LocalVector<DragPreviewInstance> moving;
			const Vector3 *records = batch->placements.ptr();
			for (int64_t index = 0; index < batch->placements.size(); index += PLACEMENT_STRIDE) {
				const Vector3 *record = records + index;
				if (!is_valid_placement(record)) {
					continue;
				}
				const Transform3D transform = make_placement_transform(*batch->type.ptr(), record[0] - chunk->origin, record[1], record[2], p_transforms, p_attachment_basis);
				if (!transform.is_finite()) {
					continue;
				}
				const Vector4 key(record[0].x, p_mesh_receiver ? record[0].y : real_t(0), record[0].z, record[2].x);
				(selected_records.has(key) ? moving : stationary).push_back({ transform, record[2].x });
			}
			if (moving.is_empty()) {
				continue;
			}
			const Vector<FoliageType::VisualPart> &parts = batch->type->get_visual_parts();
			for (int part = 0; part < parts.size() && part < int(batch->meshes.size()); ++part) {
				const MeshBatch &mesh = batch->meshes[part];
				MultiMeshInstance3D *source = ObjectDB::get_instance<MultiMeshInstance3D>(mesh.instance);
				if (!source || !source->is_visible_in_tree() || mesh.multimesh.is_null()) {
					continue;
				}
				Ref<MultiMesh> moving_mesh = make_drag_preview_mesh(*mesh.multimesh.ptr(), parts[part].transform, moving);
				Ref<MultiMesh> stationary_mesh = make_drag_preview_mesh(*mesh.multimesh.ptr(), parts[part].transform, stationary);
				if (moving_mesh.is_null() || stationary_mesh.is_null()) {
					continue;
				}
				MultiMeshInstance3D *preview = memnew(MultiMeshInstance3D);
				preview->set_multimesh(moving_mesh);
				preview->set_material_override(source->get_material_override());
				preview->set_material_overlay(source->get_material_overlay());
				preview->set_layer_mask(source->get_layer_mask());
				preview->set_cast_shadows_setting(source->get_cast_shadows_setting());
				preview->set_lod_bias(source->get_lod_bias());
				preview->set_visibility_range_end(source->get_visibility_range_end());
				preview->set_visibility_range_end_margin(source->get_visibility_range_end_margin());
				preview->set_visibility_range_fade_mode(source->get_visibility_range_fade_mode());
				preview->set_physics_interpolation_mode(Node::PHYSICS_INTERPOLATION_MODE_OFF);
				preview->set_meta(SNAME("_crimson_foliage_batch"), true);
				const StringName tree_wind_marker = SNAME("_crimson_catalogue_tree_wind");
				if (source->has_meta(tree_wind_marker)) {
					preview->set_meta(tree_wind_marker, source->get_meta(tree_wind_marker));
				}
				const StringName render_mesh_marker = SNAME("_dynamic_sky_multimesh_render_mesh");
				if (source->has_meta(render_mesh_marker)) {
					const Ref<Mesh> weather_mesh = source->get_meta(render_mesh_marker);
					if (weather_mesh.is_valid()) {
						RenderingServer::get_singleton()->multimesh_set_mesh(moving_mesh->get_rid(), weather_mesh->get_rid());
						RenderingServer::get_singleton()->multimesh_set_mesh(stationary_mesh->get_rid(), weather_mesh->get_rid());
					}
				}
				p_group.add_child(preview, false, Node::INTERNAL_MODE_BACK);
				preview->set_global_transform(source->get_global_transform());
				source->set_multimesh(stationary_mesh);
				r_batches.push_back({ mesh.instance, mesh.multimesh, stationary_mesh });
			}
		}
	}
}

void CrimsonFoliageRenderer::restore_drag_preview(const LocalVector<DragPreviewBatch> &p_batches) {
	for (const DragPreviewBatch &batch : p_batches) {
		MultiMeshInstance3D *node = ObjectDB::get_instance<MultiMeshInstance3D>(batch.original_node);
		if (node && node->get_multimesh() == batch.stationary_mesh) {
			node->set_multimesh(batch.original_mesh);
		}
	}
}
#endif

void CrimsonFoliageRenderer::_sync_collision(Node3D &p_owner, const Ref<World3D> &p_world, const Transform3D &p_chunk_transform, const LocalVector<Transform3D> &p_transforms, const FoliageType &p_type, TypeBatch &r_batch) {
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
	PhysicsServer3D *physics = PhysicsServer3D::get_singleton();
	if (!p_owner.is_inside_tree()) {
		return;
	}
	for (const KeyValue<Vector2i, Chunk> &chunk : chunks) {
		const Transform3D transform = _get_chunk_transform(p_owner, chunk.value.origin);
		const Transform3D local_transform(Basis(), chunk.value.origin - origin_offset);
		for (const KeyValue<int, TypeBatch> &type : chunk.value.types) {
			for (const MeshBatch &mesh : type.value.meshes) {
				if (MultiMeshInstance3D *instance = ObjectDB::get_instance<MultiMeshInstance3D>(mesh.instance)) {
					instance->set_transform(local_transform);
				}
			}
			if (physics && type.value.collision_body.is_valid()) {
				physics->body_set_state(type.value.collision_body, PS3DE::BODY_STATE_TRANSFORM, transform);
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

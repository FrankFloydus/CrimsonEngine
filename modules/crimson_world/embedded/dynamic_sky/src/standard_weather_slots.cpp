#include "surface_materials.hpp"

#include "material_bridge.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

namespace dynamic_sky {
namespace {

using Bridge = SkyWeatherMaterialBridgeNative;
using MultiSlots = SkyMultimeshWeatherSlotsNative;
using Slots = SkyStandardWeatherSlotsNative;
using Slot = SkyWeatherMaterialSlotNative;
const char *BATCH = "_crimson_foliage_batch";
const char *RENDER_MESH = "_dynamic_sky_multimesh_render_mesh";

} // namespace

void MultiSlots::_bind_methods() {
	ClassDB::bind_static_method(get_class_static(), D_METHOD("get_materials", "geometry"), &MultiSlots::get_materials);
	ClassDB::bind_method(D_METHOD("refresh", "geometry", "catalog", "allow_weather", "hour"), &MultiSlots::refresh);
	ClassDB::bind_method(D_METHOD("apply_time", "hour"), &MultiSlots::apply_time);
	ClassDB::bind_method(D_METHOD("release_geometry", "id"), &MultiSlots::release_geometry);
	ClassDB::bind_method(D_METHOD("prune", "visited"), &MultiSlots::prune);
	ClassDB::bind_method(D_METHOD("clear"), &MultiSlots::clear);
}

MultiSlots::~SkyMultimeshWeatherSlotsNative() {
	clear();
}

Array MultiSlots::get_materials(MultiMeshInstance3D *p_geometry) {
	Array materials;
	const Ref<MultiMesh> multimesh = p_geometry ? p_geometry->get_multimesh() : Ref<MultiMesh>();
	if (multimesh.is_null()) {
		return materials;
	}
	const Ref<Mesh> mesh = p_geometry->has_meta(RENDER_MESH) ? Ref<Mesh>(p_geometry->get_meta(RENDER_MESH)) : multimesh->get_mesh();
	if (mesh.is_valid()) {
		for (int index = 0; index < mesh->get_surface_count(); ++index) {
			const Ref<Material> material = mesh->surface_get_material(index);
			if (material.is_valid()) {
				materials.push_back(material);
			}
		}
	}
	return materials;
}

void MultiSlots::refresh(MultiMeshInstance3D *p_geometry, const Ref<Resource> &p_catalog, bool p_allow_weather, double p_hour) {
	if (!p_geometry) {
		return;
	}
	const uint64_t id = p_geometry->get_instance_id();
	const Ref<MultiMesh> multimesh = p_geometry->get_multimesh();
	const Ref<Mesh> source = multimesh.is_valid() ? multimesh->get_mesh() : Ref<Mesh>();
	const bool managed = bool(p_geometry->get_meta(BATCH, false)) || bool(p_geometry->get_meta("_crimson_directional_batch", false));
	if (!managed || p_geometry->get_material_override().is_valid() || source.is_null()) {
		release_geometry(id);
		return;
	}
	const uint64_t source_id = source->get_instance_id();
	Batch *batch = batches.getptr(id);
	if (batch && (batch->multimesh != multimesh || batch->source_id != source_id)) {
		release_geometry(id);
		batch = nullptr;
	}
	RenderMesh *entry = meshes.getptr(source_id);
	if (!entry) {
		entry = &meshes[source_id];
		entry->source = source;
		source->connect("changed", callable_mp(this, &MultiSlots::mark_geometry_changed).bind(int64_t(source_id)));
	}
	const int64_t frame = Engine::get_singleton()->get_process_frames();
	if (entry->geometry_changed || frame != entry->last_frame || p_catalog != entry->catalog || p_allow_weather != entry->allow_weather) {
		if (entry->geometry_changed) {
			entry->variant.unref();
			entry->surfaces.clear();
			entry->geometry_changed = false;
		}
		entry->last_frame = frame;
		entry->catalog = p_catalog;
		entry->allow_weather = p_allow_weather;
		sync_surfaces(*entry, p_hour);
	}
	if (entry->surfaces.is_empty()) {
		if (batch) {
			release_geometry(id);
		} else if (entry->users == 0) {
			release_entry(source_id);
		}
		return;
	}
	if (!batch) {
		batch = &batches[id];
		batch->multimesh = multimesh;
		batch->source_id = source_id;
		++entry->users;
	}
	RenderingServer *server = RenderingServer::get_singleton();
	const RID render_rid = entry->variant->get_rid();
	if (server->multimesh_get_mesh(multimesh->get_rid()) != render_rid) {
		server->multimesh_set_mesh(multimesh->get_rid(), render_rid);
	}
	batch->assigned_variant = entry->variant;
	p_geometry->set_meta(RENDER_MESH, entry->variant);
}

void MultiSlots::sync_surfaces(RenderMesh &r_entry, double p_hour) {
	for (int index = 0; index < r_entry.source->get_surface_count(); ++index) {
		const Ref<Material> source = r_entry.source->surface_get_material(index);
		const Ref<ShaderMaterial> *cached = r_entry.surfaces.getptr(index);
		Ref<ShaderMaterial> material = cached ? *cached : Ref<ShaderMaterial>();
		if (!Bridge::needs_weather_slot(source, r_entry.allow_weather)) {
			material.unref();
		} else if (material.is_null()) {
			material = Bridge::create_render_material(source, r_entry.catalog);
		} else if (!Bridge::sync_render_material(source, material, r_entry.catalog)) {
			material.unref();
		}
		if (material.is_valid()) {
			if (r_entry.variant.is_null()) {
				r_entry.variant = r_entry.source->duplicate();
			}
			if (r_entry.variant.is_null()) {
				continue;
			}
			Bridge::set_parameter(material, "dynamic_sky_weather_enabled", r_entry.allow_weather && bool(source->get("weather_enabled")));
			DynamicSkyMaterialTimeStyle::apply_to(source, material, p_hour);
			r_entry.surfaces.insert(index, material);
			if (r_entry.variant->surface_get_material(index) != material) {
				r_entry.variant->surface_set_material(index, material);
			}
		} else if (r_entry.variant.is_valid() && r_entry.variant->surface_get_material(index) != source) {
			r_entry.surfaces.erase(index);
			r_entry.variant->surface_set_material(index, source);
		}
	}
}

void MultiSlots::mark_geometry_changed(int64_t p_source_id) {
	if (RenderMesh *entry = meshes.getptr(p_source_id)) {
		entry->geometry_changed = true;
	}
}

void MultiSlots::apply_time(double p_hour) {
	for (const auto &mesh : meshes) {
		const RenderMesh &entry = mesh.value;
		if (entry.geometry_changed) {
			continue;
		}
		for (const auto &surface : entry.surfaces) {
			DynamicSkyMaterialTimeStyle::apply_to(entry.source->surface_get_material(surface.key), surface.value, p_hour);
		}
	}
}

void MultiSlots::release_geometry(int64_t p_id) {
	const Batch *found_batch = batches.getptr(p_id);
	if (!found_batch) {
		return;
	}
	const Batch batch = *found_batch;
	batches.erase(p_id);
	RenderingServer *server = RenderingServer::get_singleton();
	const RID multimesh_rid = batch.multimesh->get_rid();
	if (server && server->multimesh_get_mesh(multimesh_rid) == batch.assigned_variant->get_rid()) {
		const Ref<Mesh> source = batch.multimesh->get_mesh();
		server->multimesh_set_mesh(multimesh_rid, source.is_valid() ? source->get_rid() : RID());
	}
	if (auto *geometry = Object::cast_to<MultiMeshInstance3D>(ObjectDB::get_instance(ObjectID(uint64_t(p_id))))) {
		if (geometry->has_meta(RENDER_MESH) && Ref<Mesh>(geometry->get_meta(RENDER_MESH)) == batch.assigned_variant) {
			geometry->remove_meta(RENDER_MESH);
		}
	}
	RenderMesh *entry = meshes.getptr(batch.source_id);
	if (entry && --entry->users == 0) {
		release_entry(batch.source_id);
	}
}

void MultiSlots::release_entry(uint64_t p_source_id) {
	if (RenderMesh *entry = meshes.getptr(p_source_id)) {
		const Callable callback = callable_mp(this, &MultiSlots::mark_geometry_changed).bind(int64_t(p_source_id));
		if (entry->source->is_connected("changed", callback)) {
			entry->source->disconnect("changed", callback);
		}
		meshes.erase(p_source_id);
	}
}

void MultiSlots::prune(const Dictionary &p_visited) {
	for (auto it = batches.begin(); it != batches.end();) {
		const int64_t id = it->key;
		++it;
		if (!p_visited.has(id)) {
			release_geometry(id);
		}
	}
}

void MultiSlots::clear() {
	while (!batches.is_empty()) {
		release_geometry(batches.begin()->key);
	}
	while (!meshes.is_empty()) {
		release_entry(meshes.begin()->key);
	}
}

void Slots::_bind_methods() {
	ClassDB::bind_static_method(get_class_static(), D_METHOD("collect_multimesh_surface_materials", "geometry"), &Slots::get_multimesh_surface_materials);
	ClassDB::bind_method(D_METHOD("refresh", "geometry", "catalog", "allow_weather", "hour"), &Slots::refresh);
	ClassDB::bind_method(D_METHOD("apply_time", "hour"), &Slots::apply_time);
	ClassDB::bind_method(D_METHOD("release_geometry", "id"), &Slots::release_geometry);
	ClassDB::bind_method(D_METHOD("prune", "visited"), &Slots::prune);
	ClassDB::bind_method(D_METHOD("clear"), &Slots::clear);
}

Slots::SkyStandardWeatherSlotsNative() {
	multimesh_slots.instantiate();
}

Slots::~SkyStandardWeatherSlotsNative() {
	clear();
}

Array Slots::get_multimesh_surface_materials(MultiMeshInstance3D *p_geometry) {
	return MultiSlots::get_materials(p_geometry);
}

void Slots::refresh(GeometryInstance3D *p_geometry, const Ref<Resource> &p_catalog, bool p_allow_weather, double p_hour) {
	if (!p_geometry) {
		return;
	}
	if (auto *multimesh = Object::cast_to<MultiMeshInstance3D>(p_geometry)) {
		multimesh_slots->refresh(multimesh, p_catalog, p_allow_weather, p_hour);
	}
	const uint64_t id = p_geometry->get_instance_id();
	const uint64_t user = get_instance_id();
	HashMap<int, Ref<Slot>> current;
	if (const auto *previous = slots.getptr(id)) {
		current = *previous;
	}
	HashMap<int, Ref<Slot>> next;
	const Array indices = Slot::get_indices(p_geometry);
	for (int item = 0; item < indices.size(); ++item) {
		const int index = indices[item];
		if (const Ref<Slot> *slot = current.getptr(index)) {
			if ((*slot)->is_current() && (*slot)->sync_standard(p_catalog, p_allow_weather, p_hour)) {
				next.insert(index, *slot);
				continue;
			}
			(*slot)->release(user);
			current.erase(index);
		}
		const Ref<Slot> slot = Slot::acquire_standard(p_geometry, index, user, p_catalog, p_allow_weather, p_hour);
		if (slot.is_valid()) {
			next.insert(index, slot);
		}
	}
	for (const auto &slot : current) {
		if (!next.has(slot.key)) {
			slot.value->release(user);
		}
	}
	if (next.is_empty()) {
		slots.erase(id);
	} else {
		slots.insert(id, next);
	}
}

void Slots::apply_time(double p_hour) {
	if (last_hour == p_hour) {
		return;
	}
	last_hour = p_hour;
	multimesh_slots->apply_time(p_hour);
	for (const auto &geometry : slots) {
		for (const auto &slot : geometry.value) {
			slot.value->apply_time_style(p_hour);
		}
	}
}

void Slots::release_geometry(int64_t p_id) {
	multimesh_slots->release_geometry(p_id);
	if (auto *geometry = slots.getptr(p_id)) {
		for (const auto &slot : *geometry) {
			slot.value->release(get_instance_id());
		}
		slots.erase(p_id);
	}
}

void Slots::prune(const Dictionary &p_visited) {
	multimesh_slots->prune(p_visited);
	for (auto it = slots.begin(); it != slots.end();) {
		const int64_t id = it->key;
		++it;
		if (!p_visited.has(id)) {
			release_geometry(id);
		}
	}
}

void Slots::clear() {
	multimesh_slots->clear();
	while (!slots.is_empty()) {
		release_geometry(slots.begin()->key);
	}
	last_hour = std::numeric_limits<double>::quiet_NaN();
}

void register_surface_material_types() {
	ClassDB::register_internal_class<SkyWeatherMaterialSlotNative>();
	ClassDB::register_internal_class<SkyMultimeshWeatherSlotsNative>();
	ClassDB::register_internal_class<SkyStandardWeatherSlotsNative>();
	ClassDB::register_internal_class<SkyRadialMaterialFieldNative>();
	ClassDB::register_internal_class<SkyMaterialWeatherPreviewNative>();
}

void clear_surface_material_types() {
	SkyWeatherMaterialSlotNative::clear_registry();
}

} // namespace dynamic_sky

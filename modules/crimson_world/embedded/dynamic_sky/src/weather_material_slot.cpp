#include "surface_materials.hpp"

#include "material_bridge.hpp"

#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

namespace dynamic_sky {
namespace {

using Slot = SkyWeatherMaterialSlotNative;
using Bridge = SkyWeatherMaterialBridgeNative;
using SlotsByIndex = HashMap<int, Ref<Slot>>;
HashMap<uint64_t, SlotsByIndex> standard_slots;

StringName slot_key(int p_index) {
	return p_index == Slot::WHOLE_OVERRIDE ? StringName("_dynamic_sky_weather_material_slot_override") :
			StringName(String("_dynamic_sky_weather_material_slot_") + String::num_int64(p_index));
}

GeometryInstance3D *find_geometry(ObjectID p_id) {
	return Object::cast_to<GeometryInstance3D>(ObjectDB::get_instance(p_id));
}

} // namespace

void Slot::_bind_methods() {
	ClassDB::bind_static_method(get_class_static(), D_METHOD("get_indices", "geometry"), &Slot::get_indices);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("get_authored", "geometry", "index"), &Slot::get_authored);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("get_effective", "geometry", "index"), &Slot::get_effective);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("acquire", "geometry", "index", "user"), &Slot::acquire);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("acquire_standard", "geometry", "index", "user", "catalog", "allow_weather", "hour"), &Slot::acquire_standard);
	ClassDB::bind_method(D_METHOD("get_authored_material"), &Slot::get_authored_material);
	ClassDB::bind_method(D_METHOD("get_local_material"), &Slot::get_local_material);
	ClassDB::bind_method(D_METHOD("is_current"), &Slot::is_current);
	ClassDB::bind_method(D_METHOD("sync_standard", "catalog", "allow_weather", "hour"), &Slot::sync_standard);
	ClassDB::bind_method(D_METHOD("apply_time_style", "hour"), &Slot::apply_time_style);
	ClassDB::bind_method(D_METHOD("release", "user"), &Slot::release);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "authored", PROPERTY_HINT_RESOURCE_TYPE, "ShaderMaterial", PROPERTY_USAGE_NONE), "", "get_authored_material");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "local", PROPERTY_HINT_RESOURCE_TYPE, "ShaderMaterial", PROPERTY_USAGE_NONE), "", "get_local_material");
}

Ref<Slot> Slot::get_registered(GeometryInstance3D *p_geometry, int p_index) {
	if (const SlotsByIndex *slots = standard_slots.getptr(p_geometry->get_instance_id())) {
		if (const Ref<Slot> *slot = slots->getptr(p_index)) {
			return *slot;
		}
	}
	const StringName key = slot_key(p_index);
	return p_geometry->has_meta(key) ? Ref<Slot>(p_geometry->get_meta(key)) : Ref<Slot>();
}

bool Slot::can_use(GeometryInstance3D *p_geometry, int p_index) {
	if (!p_geometry) {
		return false;
	}
	if (p_index == WHOLE_OVERRIDE) {
		return true;
	}
	MeshInstance3D *mesh_instance = Object::cast_to<MeshInstance3D>(p_geometry);
	if (!mesh_instance || get_renderer_default(p_geometry, WHOLE_OVERRIDE).is_valid()) {
		return false;
	}
	const Ref<Mesh> mesh = mesh_instance->get_mesh();
	return mesh.is_valid() && p_index >= 0 && p_index < mesh->get_surface_count();
}

Array Slot::get_indices(GeometryInstance3D *p_geometry) {
	Array indices;
	if (!p_geometry) {
		return indices;
	}
	if (get_renderer_default(p_geometry, WHOLE_OVERRIDE).is_valid()) {
		indices.push_back(WHOLE_OVERRIDE);
	} else if (auto *mesh_instance = Object::cast_to<MeshInstance3D>(p_geometry)) {
		const Ref<Mesh> mesh = mesh_instance->get_mesh();
		if (mesh.is_valid()) {
			for (int index = 0; index < mesh->get_surface_count(); ++index) {
				indices.push_back(index);
			}
		}
	}
	return indices;
}

Ref<Material> Slot::get_assignment(GeometryInstance3D *p_geometry, int p_index) {
	if (p_index == WHOLE_OVERRIDE) {
		return p_geometry->get_material_override();
	}
	auto *mesh = Object::cast_to<MeshInstance3D>(p_geometry);
	return mesh ? mesh->get_surface_override_material(p_index) : Ref<Material>();
}

Ref<Material> Slot::get_renderer_default(GeometryInstance3D *p_geometry, int p_index) {
	if (p_index == WHOLE_OVERRIDE && p_geometry->has_method("get_formation_renderer_override")) {
		return p_geometry->call("get_formation_renderer_override");
	}
	if (p_geometry->has_method("has_cliff_surface_overrides") && bool(p_geometry->call("has_cliff_surface_overrides"))) {
		return p_index == WHOLE_OVERRIDE ? Ref<Material>() : Ref<Material>(p_geometry->call("get_effective_cliff_material", p_index));
	}
	return get_assignment(p_geometry, p_index);
}

Ref<Material> Slot::get_dry_material(GeometryInstance3D *p_geometry, int p_index) {
	const Ref<Material> override = get_renderer_default(p_geometry, p_index);
	if (override.is_valid() || p_index == WHOLE_OVERRIDE) {
		return override;
	}
	const auto *mesh_instance = Object::cast_to<MeshInstance3D>(p_geometry);
	const Ref<Mesh> mesh = mesh_instance ? mesh_instance->get_mesh() : Ref<Mesh>();
	return mesh.is_valid() && p_index >= 0 && p_index < mesh->get_surface_count() ? mesh->surface_get_material(p_index) : Ref<Material>();
}

void Slot::set_assignment(GeometryInstance3D *p_geometry, int p_index, const Ref<Material> &p_material) {
	if (p_index == WHOLE_OVERRIDE) {
		p_geometry->set_material_override(p_material);
	} else if (auto *mesh = Object::cast_to<MeshInstance3D>(p_geometry)) {
		mesh->set_surface_override_material(p_index, p_material);
	}
}

void Slot::set_renderer_assignment(GeometryInstance3D *p_geometry, int p_index, const Ref<Material> &p_material) {
	if (!p_geometry) {
		return;
	}
	RenderingServer *server = RenderingServer::get_singleton();
	const RID material = p_material.is_valid() ? p_material->get_rid() : RID();
	if (p_index == WHOLE_OVERRIDE) {
		server->instance_geometry_set_material_override(p_geometry->get_instance(), material);
	} else {
		server->instance_set_surface_override_material(p_geometry->get_instance(), p_index, material);
	}
}

Ref<ShaderMaterial> Slot::get_authored(GeometryInstance3D *p_geometry, int p_index) {
	if (!can_use(p_geometry, p_index)) {
		return Ref<ShaderMaterial>();
	}
	const Ref<Slot> slot = get_registered(p_geometry, p_index);
	if (slot.is_valid()) {
		if (slot->is_current() && !slot->users.is_empty()) {
			return slot->authored;
		}
		slot->restore();
	}
	return Ref<ShaderMaterial>(get_dry_material(p_geometry, p_index));
}

Ref<Material> Slot::get_effective(GeometryInstance3D *p_geometry, int p_index) {
	if (!p_geometry) {
		return Ref<Material>();
	}
	const Ref<Slot> slot = get_registered(p_geometry, p_index);
	if (slot.is_valid() && slot->standard_source.is_valid() && slot->is_current()) {
		return slot->local;
	}
	return get_dry_material(p_geometry, p_index);
}

Ref<Slot> Slot::acquire(MeshInstance3D *p_geometry, int p_index, int64_t p_user) {
	const Ref<ShaderMaterial> material = get_authored(p_geometry, p_index);
	if (material.is_null()) {
		return Ref<Slot>();
	}
	Ref<Slot> slot = get_registered(p_geometry, p_index);
	if (slot.is_null()) {
		slot.instantiate();
		slot->geometry_id = ObjectID(p_geometry->get_instance_id());
		slot->original_mesh = p_geometry->get_mesh();
		slot->index = p_index;
		slot->previous_assignment = get_assignment(p_geometry, p_index);
		slot->authored = material;
		slot->local = material->duplicate();
		slot->users.insert(p_user);
		p_geometry->set_meta(slot_key(p_index), slot);
		set_assignment(p_geometry, p_index, slot->local);
	} else {
		slot->users.insert(p_user);
	}
	return slot;
}

Ref<Slot> Slot::acquire_standard(GeometryInstance3D *p_geometry, int p_index, int64_t p_user, const Ref<Resource> &p_catalog, bool p_allow_weather, double p_hour) {
	if (!can_use(p_geometry, p_index)) {
		return Ref<Slot>();
	}
	const Ref<Material> source = get_dry_material(p_geometry, p_index);
	if (!Bridge::needs_weather_slot(source, p_allow_weather)) {
		return Ref<Slot>();
	}
	const Ref<Slot> previous = get_registered(p_geometry, p_index);
	if (previous.is_valid()) {
		if (previous->is_current()) {
			return previous->standard_owner == p_user ? previous : Ref<Slot>();
		}
		previous->restore();
	}
	const Ref<ShaderMaterial> material = Bridge::create_render_material(source, p_catalog);
	if (material.is_null()) {
		return Ref<Slot>();
	}
	Ref<Slot> slot;
	slot.instantiate();
	slot->geometry_id = ObjectID(p_geometry->get_instance_id());
	if (const auto *mesh_instance = Object::cast_to<MeshInstance3D>(p_geometry)) {
		slot->original_mesh = mesh_instance->get_mesh();
	}
	slot->index = p_index;
	slot->standard_source = source;
	slot->standard_owner = p_user;
	slot->authored = material;
	slot->local = material->duplicate();
	slot->users.insert(p_user);
	standard_slots[slot->geometry_id].insert(p_index, slot);
	p_geometry->connect("tree_exiting", callable_mp(slot.ptr(), &Slot::restore_standard));
	slot->set_weather_enabled(p_allow_weather);
	slot->apply_time_style(p_hour);
	set_renderer_assignment(p_geometry, p_index, slot->local);
	return slot;
}

bool Slot::is_current() const {
	GeometryInstance3D *geometry = find_geometry(geometry_id);
	if (!can_use(geometry, index) || get_registered(geometry, index).ptr() != this) {
		return false;
	}
	const auto *mesh_instance = Object::cast_to<MeshInstance3D>(geometry);
	const bool same_mesh = index == WHOLE_OVERRIDE || (mesh_instance && mesh_instance->get_mesh() == original_mesh);
	if (standard_source.is_valid()) {
		return same_mesh && get_dry_material(geometry, index) == standard_source && Bridge::needs_render_material(standard_source);
	}
	return same_mesh && get_assignment(geometry, index) == local &&
			(index == WHOLE_OVERRIDE || previous_assignment.is_valid() || original_mesh->surface_get_material(index) == authored);
}

void Slot::release(int64_t p_user) {
	users.erase(p_user);
	if (users.is_empty() || (standard_source.is_valid() && p_user == standard_owner)) {
		restore();
	}
}

void Slot::restore() {
	const Ref<Slot> keep_alive(this);
	if (standard_source.is_valid()) {
		restore_standard();
		return;
	}
	auto *geometry = Object::cast_to<MeshInstance3D>(find_geometry(geometry_id));
	if (!geometry || get_registered(geometry, index).ptr() != this) {
		return;
	}
	const bool indexed_assignment = index >= 0 && index < geometry->get_surface_override_material_count();
	const bool still_owned = (index == WHOLE_OVERRIDE || indexed_assignment) && get_assignment(geometry, index) == local;
	const Callable retry = callable_mp(this, &Slot::restore_after_mesh_change);
	if (still_owned && indexed_assignment && geometry->get_mesh().is_null()) {
		// The node keeps its indexed assignments until a mesh is available again.
		if (!geometry->is_connected("property_list_changed", retry)) {
			geometry->connect("property_list_changed", retry);
		}
		return;
	}
	if (geometry->is_connected("property_list_changed", retry)) {
		geometry->disconnect("property_list_changed", retry);
	}
	geometry->remove_meta(slot_key(index));
	if (still_owned) {
		set_assignment(geometry, index, previous_assignment);
	}
}

void Slot::restore_after_mesh_change() {
	restore();
}

void Slot::restore_standard() {
	const Ref<Slot> keep_alive(this);
	SlotsByIndex *slots = standard_slots.getptr(geometry_id);
	if (!slots || !slots->has(index) || (*slots)[index].ptr() != this) {
		return;
	}
	slots->erase(index);
	if (slots->is_empty()) {
		standard_slots.erase(geometry_id);
	}
	GeometryInstance3D *geometry = find_geometry(geometry_id);
	if (!geometry) {
		return;
	}
	const Callable callback = callable_mp(this, &Slot::restore_standard);
	if (geometry->is_connected("tree_exiting", callback)) {
		geometry->disconnect("tree_exiting", callback);
	}
	const auto *mesh_instance = Object::cast_to<MeshInstance3D>(geometry);
	const Ref<Mesh> mesh = mesh_instance ? mesh_instance->get_mesh() : Ref<Mesh>();
	if (index == WHOLE_OVERRIDE || (mesh.is_valid() && index >= 0 && index < mesh->get_surface_count())) {
		set_renderer_assignment(geometry, index, get_renderer_default(geometry, index));
	}
}

void Slot::set_weather_enabled(bool p_allow_weather) {
	const bool enabled = p_allow_weather && bool(standard_source->get("weather_enabled"));
	Bridge::set_parameter(authored, "dynamic_sky_weather_enabled", enabled);
	Bridge::set_parameter(local, "dynamic_sky_weather_enabled", enabled);
}

bool Slot::sync_standard(const Ref<Resource> &p_catalog, bool p_allow_weather, double p_hour) {
	if (!Bridge::needs_weather_slot(standard_source, p_allow_weather) || !Bridge::sync_render_material(standard_source, local, p_catalog)) {
		return false;
	}
	if (authored->get_shader() != local->get_shader()) {
		authored->set_shader(local->get_shader());
	}
	set_weather_enabled(p_allow_weather);
	apply_time_style(p_hour);
	// Assigning the authored material again can reset its renderer slot.
	set_renderer_assignment(find_geometry(geometry_id), index, local);
	return true;
}

void Slot::apply_time_style(double p_hour) {
	if (standard_source.is_valid()) {
		DynamicSkyMaterialTimeStyle::apply_to(standard_source, local, p_hour);
	}
}

void Slot::clear_registry() {
	standard_slots.clear();
}

} // namespace dynamic_sky

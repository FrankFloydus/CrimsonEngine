#include "rain_contact_field.hpp"

#include <unordered_set>

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

namespace dynamic_sky {
using namespace godot;

namespace {
constexpr const char *draw_shader_path = "res://addons/dynamic_sky/precipitation/rain/contact_normals/rain_contact_field_draw.gdshader";
constexpr double field_size_metres = 8.0;
constexpr double receiver_margin_metres = 0.25;
constexpr double height_range_metres = 12.0;
constexpr const char *field_parameter = "rain_contact_field";
constexpr const char *gain_parameter = "rain_contact_gain";
constexpr const char *mapping_parameter = "rain_contact_mapping";
constexpr int whole_override = -1;

template <typename T>
T *resolve(ObjectID id) {
	return Object::cast_to<T>(ObjectDB::get_instance(id));
}

bool accepts_field(const Ref<ShaderMaterial> &material) {
	if (material.is_null() || material->get_shader().is_null() || material->get_shader_parameter(field_parameter).get_type() != Variant::NIL ||
			material->get_shader_parameter("dynamic_sky_weather_enabled") == Variant(false)) {
		return false;
	}
	bool valid_gain = false;
	bool valid_mapping = false;
	bool valid_field = false;
	const TypedArray<Dictionary> uniforms = material->get_shader()->get_shader_uniform_list();
	for (int64_t index = 0; index < uniforms.size(); ++index) {
		const Dictionary property = uniforms[index];
		const StringName name = property["name"];
		const int type = property["type"];
		valid_gain |= name == StringName(gain_parameter) && type == Variant::FLOAT;
		valid_mapping |= name == StringName(mapping_parameter) && type == Variant::VECTOR4;
		valid_field |= name == StringName(field_parameter) && type == Variant::OBJECT;
	}
	return valid_gain && valid_mapping && valid_field;
}

Vector4 observer_mapping(Transform3D view, int field_pixels) {
	const double step = field_size_metres / field_pixels;
	const Vector3 heading = view.basis.get_column(2);
	const Vector2 direction = Vector2(-heading.x, -heading.z).normalized();
	const Vector2 center = Vector2(view.origin.x, view.origin.z) + direction * 1.75;
	return Vector4(Math::snapped(double(center.x), step), Math::snapped(double(center.y), step), 1.0 / field_size_metres,
			Math::snapped(double(view.origin.y), 0.125));
}
} // namespace

void register_rain_contact_types() {
	ClassDB::register_class<SkyRainContactFieldNative>();
}

void SkyRainContactFieldNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("update_contacts", "source", "observer", "candidates", "strength"), &SkyRainContactFieldNative::update_contacts);
	ClassDB::bind_method(D_METHOD("deactivate"), &SkyRainContactFieldNative::deactivate);
}

void SkyRainContactFieldNative::_ready() {
	if (Engine::get_singleton()->is_editor_hint()) {
		return;
	}
	auto *field = Object::cast_to<SubViewport>(get_node_or_null(NodePath("Field")));
	auto *camera = Object::cast_to<Camera3D>(get_node_or_null(NodePath("Field/Camera3D")));
	if (!field || !camera) {
		return;
	}
	field_id = ObjectID(field->get_instance_id());
	camera_id = ObjectID(camera->get_instance_id());
	const Ref<Shader> shader = ResourceLoader::get_singleton()->load(draw_shader_path);
	atlas_material.instantiate();
	atlas_material->set_shader(shader);
	atlas_material->set_shader_parameter("metres_per_texel", field_size_metres / Math::max(1, field->get_size().x));
	field->connect("tree_exiting", callable_mp(this, &SkyRainContactFieldNative::release_alias));
}

void SkyRainContactFieldNative::_exit_tree() {
	deactivate();
}

bool SkyRainContactFieldNative::can_activate(GPUParticles3D *source, Camera3D *observer, double intensity) const {
	return intensity > 0.0 && is_node_ready() && source && observer && source->is_inside_tree() && observer->is_inside_tree() &&
			source->get_world_3d() == get_world_3d() && observer->get_world_3d() == get_world_3d() && !source->get_use_local_coordinates() &&
			source->get_draw_order() == GPUParticles3D::DRAW_ORDER_INDEX && source->get_transform_align() == GPUParticles3D::TRANSFORM_ALIGN_DISABLED;
}

void SkyRainContactFieldNative::update_contacts(GPUParticles3D *source, Camera3D *observer, const TypedArray<MeshInstance3D> &candidates, double intensity) {
	auto *field = resolve<SubViewport>(field_id);
	auto *camera = resolve<Camera3D>(camera_id);
	if (!field || !camera || !can_activate(source, observer, intensity) || candidates.is_empty()) {
		deactivate();
		return;
	}
	const ObjectID id(source->get_instance_id());
	if (source_id != id) {
		deactivate();
		source_id = id;
	}
	const Vector4 next_mapping = observer_mapping(observer->get_camera_transform(), Math::max(1, field->get_size().x));
	const bool changed = next_mapping != mapping || !Math::is_equal_approx(intensity, strength);
	mapping = next_mapping;
	strength = intensity;
	const double half = field_size_metres * 0.5 + receiver_margin_metres;
	const Vector3 minimum(mapping.x - half, mapping.w - height_range_metres, mapping.y - half);
	const AABB bounds(minimum, Vector3(half * 2.0, height_range_metres * 2.0, half * 2.0));
	reconcile_receivers(candidates, bounds, changed);
	if (receivers.empty()) {
		deactivate();
		return;
	}
	RenderingServer *renderer = RenderingServer::get_singleton();
	if (!alias.is_valid()) {
		alias = renderer->instance_create2(source->get_base(), field->find_world_3d()->get_scenario());
		renderer->instance_geometry_set_material_override(alias, atlas_material->get_rid());
		renderer->instance_geometry_set_cast_shadows_setting(alias, RenderingServer::SHADOW_CASTING_SETTING_OFF);
		field->set_update_mode(SubViewport::UPDATE_ALWAYS);
	}
	if (changed) {
		camera->set_global_position(Vector3(mapping.x, mapping.w + 13.0, mapping.y));
		atlas_material->set_shader_parameter("height_origin_m", mapping.w);
	}
	renderer->instance_set_transform(alias, source->get_global_transform());
}

void SkyRainContactFieldNative::deactivate() {
	for (auto &entry : receivers) {
		restore_receiver(entry.second);
	}
	receivers.clear();
	release_alias();
	source_id = ObjectID();
	mapping = Vector4();
	strength = 0.0;
	if (auto *field = resolve<SubViewport>(field_id)) {
		field->set_update_mode(SubViewport::UPDATE_DISABLED);
	}
}

void SkyRainContactFieldNative::reconcile_receivers(const TypedArray<MeshInstance3D> &candidates, const AABB &bounds, bool changed) {
	std::unordered_set<uint64_t> seen;
	const Ref<World3D> world = get_world_3d();
	for (int64_t index = 0; index < candidates.size(); ++index) {
		Object *candidate = candidates[index];
		auto *geometry = Object::cast_to<MeshInstance3D>(candidate);
		if (!geometry || !geometry->is_inside_tree() || geometry->get_world_3d() != world ||
				!geometry->is_visible_in_tree() || !bounds.intersects(geometry->get_global_transform().xform(geometry->get_aabb().grow(0.01)))) {
			continue;
		}
		const Ref<Mesh> mesh = geometry->get_mesh();
		const Ref<Material> material = geometry->get_material_override();
		if (mesh.is_null() || (material.is_valid() && !material->is_class("WeatherMaterial3D"))) {
			continue;
		}
		const uint64_t id = geometry->get_instance_id();
		if (!seen.insert(id).second) {
			continue;
		}
		Receiver &receiver = receivers[id];
		if (receiver.mesh != mesh) {
			restore_receiver(receiver);
			receiver.mesh = mesh;
		}
		reconcile_slots(geometry, receiver, changed);
		if (receiver.slots.empty()) {
			receivers.erase(id);
		}
	}
	for (auto entry = receivers.begin(); entry != receivers.end();) {
		if (seen.count(entry->first) == 0) {
			restore_receiver(entry->second);
			entry = receivers.erase(entry);
		} else {
			++entry;
		}
	}
}

void SkyRainContactFieldNative::reconcile_slots(MeshInstance3D *geometry, Receiver &receiver, bool changed) {
	const bool override = geometry->get_material_override().is_valid();
	const int start = override ? whole_override : 0;
	const int end = override ? 0 : receiver.mesh->get_surface_count();
	for (auto entry = receiver.slots.begin(); entry != receiver.slots.end();) {
		if (entry->first < start || entry->first >= end) {
			clear_slot(entry->second);
			entry = receiver.slots.erase(entry);
		} else {
			++entry;
		}
	}
	for (int index = start; index < end; ++index) {
		const auto existing = receiver.slots.find(index);
		if (existing != receiver.slots.end()) {
			const Ref<SkyWeatherMaterialSlotNative> slot = existing->second;
			if (slot->is_current()) {
				if (changed) {
					apply_mapping(slot->get_local_material());
				}
				continue;
			}
			clear_slot(slot);
			receiver.slots.erase(existing);
		}
		const Ref<ShaderMaterial> authored = SkyWeatherMaterialSlotNative::get_authored(geometry, index);
		if (!accepts_field(authored)) {
			continue;
		}
		const int64_t user = int64_t(get_instance_id());
		const Ref<SkyWeatherMaterialSlotNative> slot = SkyWeatherMaterialSlotNative::acquire(geometry, index, user);
		if (slot.is_null()) {
			continue;
		}
		const Ref<ShaderMaterial> local = slot->get_local_material();
		if (local.is_null() || local->get_shader_parameter(field_parameter).get_type() != Variant::NIL) {
			slot->release(user);
			continue;
		}
		if (auto *field = resolve<SubViewport>(field_id)) {
			local->set_shader_parameter(field_parameter, field->get_texture());
			apply_mapping(local);
			receiver.slots.emplace(index, slot);
		} else {
			slot->release(user);
		}
	}
}

void SkyRainContactFieldNative::apply_mapping(const Ref<ShaderMaterial> &material) {
	if (material.is_null()) {
		return;
	}
	if (material->get_shader_parameter(gain_parameter) != Variant(strength)) {
		material->set_shader_parameter(gain_parameter, strength);
	}
	if (material->get_shader_parameter(mapping_parameter) != Variant(mapping)) {
		material->set_shader_parameter(mapping_parameter, mapping);
	}
}

void SkyRainContactFieldNative::restore_receiver(Receiver &receiver) {
	for (const auto &entry : receiver.slots) {
		clear_slot(entry.second);
	}
	receiver.slots.clear();
}

void SkyRainContactFieldNative::clear_slot(const Ref<SkyWeatherMaterialSlotNative> &slot) {
	const Ref<ShaderMaterial> local = slot->get_local_material();
	const Ref<ShaderMaterial> authored = slot->get_authored_material();
	if (local.is_valid() && authored.is_valid()) {
		for (const char *parameter : { gain_parameter, field_parameter, mapping_parameter }) {
			local->set_shader_parameter(parameter, authored->get_shader_parameter(parameter));
		}
	}
	slot->release(int64_t(get_instance_id()));
}

void SkyRainContactFieldNative::release_alias() {
	if (alias.is_valid()) {
		RenderingServer::get_singleton()->free_rid(alias);
		alias = RID();
	}
}

} // namespace dynamic_sky

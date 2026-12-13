#include "surface_materials.hpp"

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/core/class_db.hpp>

#include <algorithm>

namespace dynamic_sky {
namespace {

using Field = SkyRadialMaterialFieldNative;
using Slot = SkyWeatherMaterialSlotNative;
constexpr int MAX_CELLS = 8;
constexpr int WIDTH = 1 + MAX_CELLS * 3;
constexpr double RECONCILE_SECONDS = 0.25;
const char *FIELD = "dynamic_sky_radial_material_field";
const char *ENABLED = "dynamic_sky_radial_material_enabled";

float dust_wash(Node3D *p_storm) {
	const Ref<Resource> profile = p_storm->get("weather");
	if (profile.is_null() || double(profile->get("rain")) <= 0.0 || bool(p_storm->get("use_custom_material_state"))) {
		return 1.0f;
	}
	if (profile->has_meta("source_material_state")) {
		const Variant source = profile->get_meta("source_material_state");
		if (source.get_type() == Variant::VECTOR3 && Vector3(source).is_finite()) {
			return 1.0f;
		}
	}
	// The radial target is absolute and has no accumulation time to accelerate.
	return std::clamp(float(profile->get("rain_dust_wash")), 0.0f, 1.0f);
}

bool accepts(const Ref<ShaderMaterial> &p_material) {
	if (p_material.is_null() || p_material->get_shader().is_null() || p_material->get_shader_parameter(FIELD).get_type() != Variant::NIL ||
			p_material->get_shader_parameter("dynamic_sky_weather_enabled") == Variant(false)) {
		return false;
	}
	const Array uniforms = p_material->get_shader()->get_shader_uniform_list();
	for (int index = 0; index < uniforms.size(); ++index) {
		const Dictionary uniform = uniforms[index];
		if (StringName(uniform["name"]) == StringName(FIELD) && int(uniform["type"]) == Variant::OBJECT) {
			return true;
		}
	}
	return false;
}

MeshInstance3D *get_candidate(const Variant &p_item) {
	if (p_item.get_type() == Variant::INT) {
		return Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(ObjectID(uint64_t(p_item))));
	}
	Object *reference = p_item;
	if (reference && reference->has_method("get_ref")) {
		reference = reference->call("get_ref");
	}
	return Object::cast_to<MeshInstance3D>(reference);
}

} // namespace

void Field::_bind_methods() {
	ClassDB::bind_method(D_METHOD("update", "host", "weather", "candidates", "delta", "active"), &Field::update);
	ClassDB::bind_method(D_METHOD("manages_accumulation", "geometry"), &Field::manages_accumulation);
	ClassDB::bind_method(D_METHOD("clear"), &Field::clear);
}

Field::~SkyRadialMaterialFieldNative() {
	clear();
}

void Field::update(Node3D *p_host, const Ref<RefCounted> &p_weather, const Dictionary &p_candidates, double p_delta, bool p_active) {
	const Array storms = p_active && p_weather.is_valid() ? Array(p_weather->call("get_radial_storms")) : Array();
	if (!p_host || storms.is_empty()) {
		clear();
		return;
	}
	const Ref<World3D> host_world = p_host->get_world_3d();
	if (host_world != world) {
		clear();
		world = host_world;
	}
	const Vector3 host_position = p_host->get_global_position();
	const Vector2 origin(host_position.x, host_position.z);
	PackedVector4Array rows;
	rows.append(Vector4(origin.x, origin.y, 0.0, 0.0));
	int count = 0;
	for (int index = storms.size() - 1; index >= 0 && count < MAX_CELLS; --index) {
		Object *object = storms[index];
		Node3D *storm = Object::cast_to<Node3D>(object);
		if (!storm || !bool(storm->get("apply_material_state"))) {
			continue;
		}
		const Vector3 position = storm->get_global_position();
		if (!position.is_finite()) {
			continue;
		}
		const float radius = storm->get("outer_radius");
		const Vector3 target = storm->call("get_material_state");
		// Keep the highest-priority valid cells and composite them in ascending order.
		rows.insert(1, Vector4(dust_wash(storm), 0.0, 0.0, 0.0));
		rows.insert(1, Vector4(target.x, target.y, target.z, float(storm->call("get_effective_alpha"))));
		rows.insert(1, Vector4(position.x - origin.x, position.z - origin.y, radius, radius * float(storm->get("inner_radius_fraction"))));
		++count;
	}
	rows.set(0, Vector4(origin.x, origin.y, count, 0.0));
	rows.resize(WIDTH);
	const bool presence_changed = payload.is_empty() || payload[0].z != count;
	if (count > 0 && rows != payload) {
		upload(rows);
	}
	payload = rows;
	elapsed += std::max(p_delta, 0.0);
	if (presence_changed || elapsed >= RECONCILE_SECONDS) {
		elapsed = 0.0;
		reconcile(p_candidates, count > 0);
	}
}

bool Field::manages_accumulation(GeometryInstance3D *p_geometry) const {
	return p_geometry && compatible.has(p_geometry->get_instance_id());
}

void Field::upload(const PackedVector4Array &p_rows) {
	if (image.is_null()) {
		image = Image::create_empty(WIDTH, 1, false, Image::FORMAT_RGBAF);
	}
	for (int index = 0; index < WIDTH; ++index) {
		const Vector4 row = p_rows[index];
		image->set_pixel(index, 0, Color(row.x, row.y, row.z, row.w));
	}
	if (texture.is_null()) {
		texture = ImageTexture::create_from_image(image);
	} else {
		texture->update(image);
	}
}

void Field::reconcile(const Dictionary &p_candidates, bool p_use_field) {
	HashMap<uint64_t, Ref<Slot>> active;
	compatible.clear();
	const Array candidates = p_candidates.values();
	for (int candidate = 0; candidate < candidates.size(); ++candidate) {
		MeshInstance3D *geometry = get_candidate(candidates[candidate]);
		if (!geometry || !geometry->is_inside_tree() || geometry->get_world_3d() != world || geometry->get_mesh().is_null()) {
			continue;
		}
		const Array indices = Slot::get_indices(geometry);
		for (int material = 0; material < indices.size(); ++material) {
			const int index = indices[material];
			if (!accepts(Slot::get_authored(geometry, index))) {
				continue;
			}
			if (!p_use_field) {
				compatible.insert(geometry->get_instance_id());
				continue;
			}
			const Ref<Slot> slot = Slot::acquire(geometry, index, get_instance_id());
			if (slot.is_null()) {
				continue;
			}
			const Ref<ShaderMaterial> local = slot->get_local_material();
			const Variant bound_texture = local->get_shader_parameter(FIELD);
			if (bound_texture.get_type() != Variant::NIL && bound_texture != Variant(texture)) {
				slot->release(get_instance_id());
				continue;
			}
			compatible.insert(geometry->get_instance_id());
			if (bound_texture.get_type() == Variant::NIL) {
				local->set_shader_parameter(FIELD, texture);
				local->set_shader_parameter(ENABLED, true);
			}
			active.insert(slot->get_instance_id(), slot);
		}
	}
	for (const auto &slot : bound) {
		if (!active.has(slot.key)) {
			release(slot.value);
		}
	}
	bound = active;
}

void Field::release(const Ref<Slot> &p_slot) {
	const Ref<ShaderMaterial> local = p_slot->get_local_material();
	if (local->get_shader_parameter(FIELD) == Variant(texture)) {
		local->set_shader_parameter(ENABLED, false);
		local->set_shader_parameter(FIELD, Variant());
	}
	p_slot->release(get_instance_id());
}

void Field::clear() {
	for (const auto &slot : bound) {
		release(slot.value);
	}
	bound.clear();
	compatible.clear();
	payload.clear();
	world.unref();
	elapsed = RECONCILE_SECONDS;
}

} // namespace dynamic_sky

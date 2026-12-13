#pragma once

#include <unordered_map>

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/gpu_particles3d.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include "surface_materials.hpp"

namespace dynamic_sky {

class SkyRainContactFieldNative : public godot::Node3D {
	GDCLASS(SkyRainContactFieldNative, godot::Node3D)

	struct Receiver {
		godot::Ref<godot::Mesh> mesh;
		std::unordered_map<int, godot::Ref<SkyWeatherMaterialSlotNative>> slots;
	};

	std::unordered_map<uint64_t, Receiver> receivers;
	godot::ObjectID field_id;
	godot::ObjectID camera_id;
	godot::ObjectID source_id;
	godot::RID alias;
	godot::Vector4 mapping;
	double strength = 0.0;
	godot::Ref<godot::ShaderMaterial> atlas_material;

	bool can_activate(godot::GPUParticles3D *source, godot::Camera3D *observer, double intensity) const;
	void reconcile_receivers(const godot::TypedArray<godot::MeshInstance3D> &candidates, const godot::AABB &bounds, bool changed);
	void reconcile_slots(godot::MeshInstance3D *geometry, Receiver &receiver, bool changed);
	void apply_mapping(const godot::Ref<godot::ShaderMaterial> &material);
	void restore_receiver(Receiver &receiver);
	void clear_slot(const godot::Ref<SkyWeatherMaterialSlotNative> &slot);
	void release_alias();

protected:
	static void _bind_methods();

public:
	void _ready() override;
	void _exit_tree() override;
	void update_contacts(godot::GPUParticles3D *source, godot::Camera3D *observer, const godot::TypedArray<godot::MeshInstance3D> &candidates, double intensity);
	void deactivate();
};

void register_rain_contact_types();

} // namespace dynamic_sky

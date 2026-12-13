#pragma once

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/variant/vector4.hpp>

namespace dynamic_sky {

class SkyWindNative : public godot::RefCounted {
	GDCLASS(SkyWindNative, godot::RefCounted)

	static godot::Vector2 resolve_direction(const godot::Ref<godot::Resource> &settings, godot::Vector2 weather_direction, godot::Node3D *rig);
	static double direction_variation_angle(const godot::Ref<godot::Resource> &settings, double elapsed_seconds);

protected:
	static void _bind_methods();

public:
	static double phase_speed(const godot::Ref<godot::Resource> &settings);
	static godot::Vector3 sample_wind(const godot::Ref<godot::Resource> &settings, godot::Vector2 base_wind, double gustiness,
			godot::Vector3 position, double phase, godot::Node3D *rig, double direction_elapsed_seconds = -1.0);
	static godot::Vector4 sample_wind_and_gust(const godot::Ref<godot::Resource> &settings, godot::Vector2 base_wind,
			double gustiness, godot::Vector3 position, double phase, godot::Node3D *rig, double direction_elapsed_seconds = -1.0);
};

} // namespace dynamic_sky

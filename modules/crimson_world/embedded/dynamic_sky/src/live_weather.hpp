#pragma once

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/resource.hpp>

namespace dynamic_sky {

using namespace godot;

inline constexpr const char *LIVE_WEATHER_CHANNEL = "dynamic_sky_live";

bool has_script_class(const Object *p_object, const StringName &p_class);
Ref<Resource> instantiate_resource_script(const char *p_path);

class SkyLiveWeatherNative : public RefCounted {
	GDCLASS(SkyLiveWeatherNative, RefCounted)
protected:
	static void _bind_methods();
public:
	static void attach(Node *p_rig);
	static void detach(Node *p_rig);
	static void attach_kit_preview(Node *p_rig);
	static void detach_kit_preview(Node *p_rig);
	static Dictionary pack(const Ref<Resource> &p_profile);
	static Dictionary pack_json(const Ref<Resource> &p_profile);
	static Ref<Resource> unpack(const Dictionary &p_payload);
	static const Ref<Resource> &preview_profile(const Ref<Resource> &p_profile);
};

void register_live_weather_types();
void shutdown_live_weather();

} // namespace dynamic_sky

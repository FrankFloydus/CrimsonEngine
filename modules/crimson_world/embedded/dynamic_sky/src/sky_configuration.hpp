#pragma once

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/variant/typed_dictionary.hpp>

namespace dynamic_sky {

using namespace godot;

class SkyConfigurationNative : public RefCounted {
	GDCLASS(SkyConfigurationNative, RefCounted)
protected:
	static void _bind_methods();
public:
	static TypedDictionary<StringName, Variant> get_scalar_values(const Ref<Resource> &p_configuration);
	static void initialize(const Ref<Resource> &p_configuration, const Ref<Resource> &p_factory_weather);
	static void validate_property(const Ref<Resource> &p_configuration, Dictionary p_property);
	static bool should_hide_property(const Resource *p_configuration, const StringName &p_field);
	static void watch_resource(const Ref<Resource> &p_previous, const Ref<Resource> &p_next, const Callable &p_child_changed);
};

void register_sky_configuration_types();

} // namespace dynamic_sky

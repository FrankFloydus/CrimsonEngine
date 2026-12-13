#include "weather_snapshot.hpp"

#include <godot_cpp/core/class_db.hpp>

namespace dynamic_sky {

void DynamicSkySnapshot::_bind_methods() {
#define BIND_SNAPSHOT_PROPERTY(m_type, m_name, m_value, m_variant, m_hint, m_hint_string, m_usage) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &DynamicSkySnapshot::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &DynamicSkySnapshot::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_variant, #m_name, m_hint, m_hint_string, m_usage), "set_" #m_name, "get_" #m_name);
	SNAPSHOT_PROPERTIES(BIND_SNAPSHOT_PROPERTY)
#undef BIND_SNAPSHOT_PROPERTY
}

#undef SNAPSHOT_PROPERTIES

void register_weather_snapshot_types() {
	ClassDB::register_class<DynamicSkySnapshot>();
}

} // namespace dynamic_sky

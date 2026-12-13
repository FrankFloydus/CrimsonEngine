#pragma once

#include "sky_rig.hpp"
#include "weather_snapshot.hpp"

#include <type_traits>
#include <vector>

namespace dynamic_sky {

enum class RigField : size_t;

class DynamicSky : public SkyRigNative {
	GDCLASS(DynamicSky, SkyRigNative)

	std::vector<godot::Variant> fields;
	godot::Dictionary state;
	bool resources_initialized = false;

	void initialize_resources();
	const godot::Variant &get_field(RigField field) const;
	void set_field(RigField field, const godot::Variant &value);
	void watch_resource(const godot::Variant &previous, const godot::Variant &next, const char *method);
	void apply_root_configuration();
	void apply_root_effect_authoring();
	void on_effect_settings_changed();
	void on_climate_settings_changed();
	godot::Ref<DynamicSkyWeather> starting_profile();

	template <RigField Field, typename Type>
	Type get_authored_property() const {
		const godot::Variant &value = get_field(Field);
		if constexpr (std::is_pointer_v<Type>) {
			return godot::Object::cast_to<std::remove_pointer_t<Type>>(static_cast<godot::Object *>(value));
		} else {
			return Type(value);
		}
	}

	template <RigField Field, typename Type>
	void set_authored_property(Type value) {
		set_field(Field, godot::Variant(value));
	}

protected:
	static void _bind_methods();
	bool _get(const godot::StringName &name, godot::Variant &value) const;
	bool _set(const godot::StringName &name, const godot::Variant &value);
	void _validate_property(godot::PropertyInfo &property) const;
	void _notification(int what);

public:
	DynamicSky();
	void _enter_tree() override;
	void _ready() override;
	void _exit_tree() override;
	godot::PackedStringArray _get_configuration_warnings() const override;
	godot::Ref<DynamicSkySnapshot> capture_state();
};

void register_dynamic_sky_node();

} // namespace dynamic_sky

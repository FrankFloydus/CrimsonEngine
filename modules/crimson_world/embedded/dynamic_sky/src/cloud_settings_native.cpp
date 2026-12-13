#include "cloud_settings.hpp"
#include "rendering_helpers.hpp"

#include <godot_cpp/classes/random_number_generator.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/packed_vector4_array.hpp>

namespace dynamic_sky {

namespace {

constexpr int MAX_EXTRA_LAYERS = 4;
constexpr double OFFSET_PERIOD = 128.0;
constexpr int MANUAL_HEADING = 1;

void copy_parameters(SkyParameters &r_values, const Ref<Resource> &p_settings, std::initializer_list<const char *> p_keys) {
	for (const char *key : p_keys) {
		const StringName name(key);
		r_values[name] = p_settings->get(name);
	}
}

void copy_assigned_textures(SkyParameters &r_values, const Ref<Resource> &p_settings, std::initializer_list<const char *> p_keys) {
	for (const char *key : p_keys) {
		const StringName name(key);
		const Ref<Resource> texture = p_settings->get(name);
		if (texture.is_valid()) {
			r_values[name] = texture;
		}
	}
}

} // namespace

void SkyCloudSettingsNative::_bind_methods() {
	ClassDB::bind_static_method("SkyCloudSettingsNative", D_METHOD("get_motion_wind", "settings", "weather_wind"), &SkyCloudSettingsNative::get_motion_wind);
	ClassDB::bind_static_method("SkyCloudSettingsNative", D_METHOD("startup_offsets", "settings", "allow_random_seed", "run_seed"), &SkyCloudSettingsNative::startup_offsets);
	ClassDB::bind_static_method("SkyCloudSettingsNative", D_METHOD("cloud_offset_at", "settings", "initial", "travel_offset", "clock_hours", "wrap_offset"), &SkyCloudSettingsNative::cloud_offset_at);
	ClassDB::bind_static_method("SkyCloudSettingsNative", D_METHOD("formation_phase_at", "settings", "initial", "authored_phase", "elapsed_seconds", "clock_hours"), &SkyCloudSettingsNative::formation_phase_at);
	ClassDB::bind_static_method("SkyCloudSettingsNative", D_METHOD("static_yaw_at", "settings", "authored_yaw", "elapsed_seconds", "clock_hours"), &SkyCloudSettingsNative::static_yaw_at);
	ClassDB::bind_static_method("SkyCloudSettingsNative", D_METHOD("get_shader_parameters", "settings"), &SkyCloudSettingsNative::get_shader_parameters);
}

Vector2 SkyCloudSettingsNative::get_motion_wind(const Ref<Resource> &p_settings, const Vector2 &p_wind) {
	const double speed_scale = p_settings->get("cloud_speed_scale");
	if (int(p_settings->get("motion_source")) == MANUAL_HEADING) {
		const double heading = Math::deg_to_rad(double(p_settings->get("manual_heading_degrees")));
		return Vector2(Math::sin(heading), -Math::cos(heading)) * double(p_settings->get("manual_speed_mps")) * speed_scale;
	}
	return p_wind * speed_scale;
}

Vector3 SkyCloudSettingsNative::startup_offsets(const Ref<Resource> &p_settings, bool p_allow_random, int64_t p_seed) {
	const Vector2 initial = p_settings->get("starting_cloud_offset");
	Vector3 offset(initial.x, initial.y, 0.0);
	if (p_allow_random && bool(p_settings->get("randomize_starting_formation"))) {
		Ref<RandomNumberGenerator> random;
		random.instantiate();
		const int64_t formation_seed = p_settings->get("formation_seed");
		random->set_seed(formation_seed != 0 ? formation_seed : p_seed);
		const double x = random->randf() * OFFSET_PERIOD;
		const double y = random->randf() * OFFSET_PERIOD;
		offset += Vector3(x, y, random->randf());
	}
	return offset;
}

Vector2 SkyCloudSettingsNative::cloud_offset_at(const Ref<Resource> &p_settings, const Vector3 &p_initial,
		const Vector2 &p_travel, double p_hours, bool p_wrap) {
	const Vector2 drift = p_settings->get("clock_drift_per_hour");
	const Vector2 offset = Vector2(p_initial.x, p_initial.y) + p_travel - drift * p_hours;
	return p_wrap ? offset.posmod(OFFSET_PERIOD) : offset;
}

double SkyCloudSettingsNative::formation_phase_at(const Ref<Resource> &p_settings, const Vector3 &p_initial,
		double p_authored, double p_seconds, double p_hours) {
	return Math::fposmod(p_authored + double(p_settings->get("formation_start_phase")) + p_initial.z +
			double(p_settings->get("formation_cycles_per_second")) * p_seconds +
			double(p_settings->get("formation_cycles_per_hour")) * p_hours, 1.0);
}

double SkyCloudSettingsNative::static_yaw_at(const Ref<Resource> &p_settings, double p_authored, double p_seconds, double p_hours) {
	return p_authored + Math::fposmod(double(p_settings->get("static_rotation_degrees_per_second")) * p_seconds +
			double(p_settings->get("static_rotation_degrees_per_hour")) * p_hours, 360.0);
}

SkyParameters SkyCloudSettingsNative::get_shader_parameters(const Ref<Resource> &p_settings) {
	SkyParameters values;
	if (bool(p_settings->get("override_volume_shape"))) {
		copy_parameters(values, p_settings, { "cloud_base_km", "cloud_thickness_km", "cloud_extinction",
			"cloud_formation_texture_scale", "cloud_formation_z_shift", "cloud_erosion_scale", "cloud_erosion_intensity",
			"cloud_high_frequency_amount", "cloud_macro_variation", "cloud_macro_scale", "cloud_clear_base_variation",
			"cloud_overcast_base_variation" });
		copy_assigned_textures(values, p_settings, { "cloud_formation", "cloud_profile", "cloud_erosion_volume" });
	}
	if (bool(p_settings->get("override_2d_shape"))) {
		copy_parameters(values, p_settings, { "dynamic_2d_base_km", "dynamic_2d_scale", "dynamic_2d_pattern_phase",
			"dynamic_2d_opacity", "dynamic_2d_upper_separation_km", "dynamic_2d_upper_opacity",
			"dynamic_2d_lower_edge_softness", "dynamic_2d_upper_edge_softness", "dynamic_2d_horizon_softness",
			"dynamic_2d_horizon_density", "dynamic_2d_zenith_density" });
		copy_assigned_textures(values, p_settings, { "dynamic_2d_cloud_map" });
		if (values.has(StringName("dynamic_2d_cloud_map"))) {
			values[StringName("dynamic_2d_density_gain")] = 1.0;
			values[StringName("dynamic_2d_packed_density")] = false;
		}
	}
	if (bool(p_settings->get("override_static_shape"))) {
		copy_parameters(values, p_settings, { "static_cloud_yaw_degrees", "static_cloud_altitude_km", "static_cloud_scale", "static_cloud_opacity" });
		copy_assigned_textures(values, p_settings, { "static_cloud_dome_map", "static_overcast_texture" });
		values[StringName("static_overcast_strength")] = values.has(StringName("static_overcast_texture")) ?
				p_settings->get("static_overcast_strength") : Variant(0.0);
	}
	if (bool(p_settings->get("override_wisps"))) {
		copy_parameters(values, p_settings, { "clear_wisp_amount" });
		copy_assigned_textures(values, p_settings, { "clear_wisp_texture", "dynamic_2d_wisp_texture" });
		if (values.has(StringName("clear_wisp_texture")) && !values.has(StringName("dynamic_2d_wisp_texture"))) {
			values[StringName("dynamic_2d_wisp_texture")] = Variant();
		}
	}
	if (bool(p_settings->get("override_cloud_tints"))) {
		copy_parameters(values, p_settings, { "cloud_light", "cloud_shadow" });
	}
	if (bool(p_settings->get("override_cloud_fill"))) {
		copy_parameters(values, p_settings, { "cloud_fill_day", "cloud_fill_twilight", "cloud_fill_night" });
	}

	const Array layers = p_settings->get("additional_layers");
	PackedVector4Array shapes;
	PackedVector4Array styles;
	for (int index = 0; index < layers.size(); ++index) {
		const Ref<Resource> layer = layers[index];
		if (layer.is_null() || !bool(layer->get("enabled"))) {
			continue;
		}
		const double coverage = layer->get("coverage");
		const double extinction = layer->get("extinction_scale");
		if (coverage <= 0.0 || extinction <= 0.0) {
			continue;
		}
		shapes.append(Vector4(layer->get("base_km"), layer->get("thickness_km"), layer->get("formation_scale"), extinction));
		styles.append(Vector4(layer->get("formation_phase_offset"), bool(layer->get("inherit_weather_coverage")) ? -1.0 : coverage, coverage, 0.0));
		if (shapes.size() == MAX_EXTRA_LAYERS) {
			break;
		}
	}
	values[StringName("extra_cloud_layer_count")] = shapes.size();
	shapes.resize(MAX_EXTRA_LAYERS);
	styles.resize(MAX_EXTRA_LAYERS);
	values[StringName("extra_cloud_layer_shapes")] = shapes;
	values[StringName("extra_cloud_layer_styles")] = styles;
	return values;
}

#define BIND_CLOUD_VALUE(m_class, m_type, m_name, m_hint, m_hint_text) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &m_class::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &m_class::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_text), "set_" #m_name, "get_" #m_name)

void DynamicSkyVolumetricCloudLayer::_bind_methods() {
	BIND_CLOUD_VALUE(DynamicSkyVolumetricCloudLayer, BOOL, enabled, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_VALUE(DynamicSkyVolumetricCloudLayer, FLOAT, base_km, PROPERTY_HINT_RANGE, "0.1,16.0,0.05,suffix:km");
	BIND_CLOUD_VALUE(DynamicSkyVolumetricCloudLayer, FLOAT, thickness_km, PROPERTY_HINT_RANGE, "0.1,6.0,0.05,suffix:km");
	BIND_CLOUD_VALUE(DynamicSkyVolumetricCloudLayer, FLOAT, formation_scale, PROPERTY_HINT_RANGE, "0.1,8.0,0.05");
	BIND_CLOUD_VALUE(DynamicSkyVolumetricCloudLayer, FLOAT, extinction_scale, PROPERTY_HINT_RANGE, "0.0,4.0,0.01");
	BIND_CLOUD_VALUE(DynamicSkyVolumetricCloudLayer, FLOAT, formation_phase_offset, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_CLOUD_VALUE(DynamicSkyVolumetricCloudLayer, BOOL, inherit_weather_coverage, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_VALUE(DynamicSkyVolumetricCloudLayer, FLOAT, coverage, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
}

void DynamicSkyCloudSettings::_bind_methods() {
	ADD_GROUP("Motion", "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, INT, motion_source, PROPERTY_HINT_ENUM, "Weather Wind,Manual Heading");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, cloud_speed_scale, PROPERTY_HINT_RANGE, "0.0,8.0,0.01,or_greater");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, manual_speed_mps, PROPERTY_HINT_RANGE, "0.0,60.0,0.1,or_greater,suffix:m/s");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, manual_heading_degrees, PROPERTY_HINT_RANGE, "0.0,360.0,0.1,degrees");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, VECTOR2, starting_cloud_offset, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, formation_start_phase, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, formation_cycles_per_second, PROPERTY_HINT_RANGE, "-1.0,1.0,0.001,suffix:cycles/s");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, BOOL, randomize_starting_formation, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, INT, formation_seed, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, BOOL, preview_cloud_movement, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, VECTOR2, clock_drift_per_hour, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, formation_cycles_per_hour, PROPERTY_HINT_RANGE, "-2.0,2.0,0.001,suffix:cycles/h");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, static_rotation_degrees_per_second, PROPERTY_HINT_RANGE, "-30.0,30.0,0.01,suffix:deg/s");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, static_rotation_degrees_per_hour, PROPERTY_HINT_RANGE, "-180.0,180.0,0.1,suffix:deg/h");
	ADD_GROUP("Volumetric Shape", "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, BOOL, override_volume_shape, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, cloud_base_km, PROPERTY_HINT_RANGE, "0.3,5.0,0.05,suffix:km");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, cloud_thickness_km, PROPERTY_HINT_RANGE, "0.3,6.0,0.05,suffix:km");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, cloud_extinction, PROPERTY_HINT_RANGE, "0.3,12.0,0.05");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, OBJECT, cloud_formation, PROPERTY_HINT_RESOURCE_TYPE, "Texture3D");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, OBJECT, cloud_profile, PROPERTY_HINT_RESOURCE_TYPE, "Texture2D");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, cloud_formation_texture_scale, PROPERTY_HINT_RANGE, "0.2,4.0,0.05");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, cloud_formation_z_shift, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, OBJECT, cloud_erosion_volume, PROPERTY_HINT_RESOURCE_TYPE, "Texture3D");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, cloud_erosion_scale, PROPERTY_HINT_RANGE, "0.1,3.0,0.05");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, cloud_erosion_intensity, PROPERTY_HINT_RANGE, "0.0,3.0,0.05");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, cloud_high_frequency_amount, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, cloud_macro_variation, PROPERTY_HINT_RANGE, "0.0,0.5,0.01");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, cloud_macro_scale, PROPERTY_HINT_RANGE, "0.2,4.0,0.05");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, cloud_clear_base_variation, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, cloud_overcast_base_variation, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	ADD_GROUP("Dynamic 2D", "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, BOOL, override_2d_shape, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, OBJECT, dynamic_2d_cloud_map, PROPERTY_HINT_RESOURCE_TYPE, "Texture2D");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, dynamic_2d_base_km, PROPERTY_HINT_RANGE, "0.25,8.0,0.05,suffix:km");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, dynamic_2d_scale, PROPERTY_HINT_RANGE, "0.25,4.0,0.05");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, VECTOR2, dynamic_2d_pattern_phase, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, dynamic_2d_opacity, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, dynamic_2d_upper_separation_km, PROPERTY_HINT_RANGE, "0.1,6.0,0.05,suffix:km");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, dynamic_2d_upper_opacity, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, dynamic_2d_lower_edge_softness, PROPERTY_HINT_RANGE, "0.05,4.0,0.05");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, dynamic_2d_upper_edge_softness, PROPERTY_HINT_RANGE, "0.05,4.0,0.05");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, dynamic_2d_horizon_softness, PROPERTY_HINT_RANGE, "0.05,3.0,0.05");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, dynamic_2d_horizon_density, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, dynamic_2d_zenith_density, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	ADD_GROUP("Static Dome", "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, BOOL, override_static_shape, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, OBJECT, static_cloud_dome_map, PROPERTY_HINT_RESOURCE_TYPE, "Texture2D");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, static_cloud_yaw_degrees, PROPERTY_HINT_RANGE, "-180.0,180.0,0.1,degrees");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, static_cloud_altitude_km, PROPERTY_HINT_RANGE, "0.3,8.0,0.05,suffix:km");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, static_cloud_scale, PROPERTY_HINT_RANGE, "0.2,6.0,0.05");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, static_cloud_opacity, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, OBJECT, static_overcast_texture, PROPERTY_HINT_RESOURCE_TYPE, "Texture2D");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, static_overcast_strength, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	ADD_GROUP("Clear Wisps", "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, BOOL, override_wisps, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, OBJECT, clear_wisp_texture, PROPERTY_HINT_RESOURCE_TYPE, "Texture2D");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, OBJECT, dynamic_2d_wisp_texture, PROPERTY_HINT_RESOURCE_TYPE, "Texture2D");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, FLOAT, clear_wisp_amount, PROPERTY_HINT_RANGE, "0.0,0.5,0.01");
	ADD_GROUP("Cloud Lighting", "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, BOOL, override_cloud_tints, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, COLOR, cloud_light, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, COLOR, cloud_shadow, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, BOOL, override_cloud_fill, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, COLOR, cloud_fill_day, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, COLOR, cloud_fill_twilight, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, COLOR, cloud_fill_night, PROPERTY_HINT_NONE, "");
	ADD_GROUP("Additional Volumetric Layers", "");
	BIND_CLOUD_VALUE(DynamicSkyCloudSettings, ARRAY, additional_layers, PROPERTY_HINT_ARRAY_TYPE, "DynamicSkyVolumetricCloudLayer");
	BIND_ENUM_CONSTANT(WEATHER_WIND);
	BIND_ENUM_CONSTANT(MANUAL_HEADING);
	BIND_CONSTANT(MAX_EXTRA_LAYERS);
	ClassDB::bind_method(D_METHOD("get_motion_wind", "weather_wind"), &DynamicSkyCloudSettings::get_motion_wind);
	ClassDB::bind_method(D_METHOD("startup_offsets", "allow_random_seed", "run_seed"), &DynamicSkyCloudSettings::startup_offsets, DEFVAL(true), DEFVAL(0));
	ClassDB::bind_method(D_METHOD("cloud_offset_at", "initial", "travel_offset", "clock_hours", "wrap_offset"), &DynamicSkyCloudSettings::cloud_offset_at, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("formation_phase_at", "initial", "authored_phase", "elapsed_seconds", "clock_hours"), &DynamicSkyCloudSettings::formation_phase_at);
	ClassDB::bind_method(D_METHOD("static_yaw_at", "authored_yaw", "elapsed_seconds", "clock_hours"), &DynamicSkyCloudSettings::static_yaw_at);
	ClassDB::bind_method(D_METHOD("get_shader_parameters"), &DynamicSkyCloudSettings::get_shader_parameters);
}
#undef BIND_CLOUD_VALUE

void DynamicSkyCloudSettings::set_additional_layers(const TypedArray<DynamicSkyVolumetricCloudLayer> &p_layers) {
	const Callable changed(this, "emit_changed");
	for (int index = 0; index < additional_layers.size(); ++index) {
		const Ref<DynamicSkyVolumetricCloudLayer> layer = additional_layers[index];
		if (layer.is_valid() && layer->is_connected("changed", changed)) {
			layer->disconnect("changed", changed);
		}
	}
	additional_layers = TypedArray<DynamicSkyVolumetricCloudLayer>(p_layers.duplicate());
	for (int index = 0; index < additional_layers.size(); ++index) {
		const Ref<DynamicSkyVolumetricCloudLayer> layer = additional_layers[index];
		if (layer.is_valid() && !layer->is_connected("changed", changed)) {
			layer->connect("changed", changed);
		}
	}
	emit_changed();
}

Vector2 DynamicSkyCloudSettings::get_motion_wind(const Vector2 &p_wind) {
	return SkyCloudSettingsNative::get_motion_wind(Ref<Resource>(this), p_wind);
}

Vector3 DynamicSkyCloudSettings::startup_offsets(bool p_allow_random, int64_t p_seed) {
	return SkyCloudSettingsNative::startup_offsets(Ref<Resource>(this), p_allow_random, p_seed);
}

Vector2 DynamicSkyCloudSettings::cloud_offset_at(const Vector3 &p_initial, const Vector2 &p_travel, double p_hours, bool p_wrap) {
	return SkyCloudSettingsNative::cloud_offset_at(Ref<Resource>(this), p_initial, p_travel, p_hours, p_wrap);
}

double DynamicSkyCloudSettings::formation_phase_at(const Vector3 &p_initial, double p_authored, double p_seconds, double p_hours) {
	return SkyCloudSettingsNative::formation_phase_at(Ref<Resource>(this), p_initial, p_authored, p_seconds, p_hours);
}

double DynamicSkyCloudSettings::static_yaw_at(double p_authored, double p_seconds, double p_hours) {
	return SkyCloudSettingsNative::static_yaw_at(Ref<Resource>(this), p_authored, p_seconds, p_hours);
}

SkyParameters DynamicSkyCloudSettings::get_shader_parameters() {
	return SkyCloudSettingsNative::get_shader_parameters(Ref<Resource>(this));
}

void register_cloud_settings_types() {
	ClassDB::register_internal_class<SkyCloudSettingsNative>();
	ClassDB::register_class<DynamicSkyVolumetricCloudLayer>();
	ClassDB::register_class<DynamicSkyCloudSettings>();
}

} // namespace dynamic_sky

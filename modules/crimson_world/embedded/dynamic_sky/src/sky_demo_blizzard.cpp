#include "sky_demos.hpp"

#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/sky.hpp>
#include <godot_cpp/classes/world_environment.hpp>

namespace dynamic_sky {

namespace {

constexpr const char *HAZE_WEIGHT = "daylight_visibility_haze_weight";
constexpr const char *HAZE_HORIZON = "daylight_visibility_horizon_radiance";
constexpr const char *HAZE_ZENITH = "daylight_visibility_zenith_radiance";
constexpr const char *HORIZON_FOG_RADIANCE = "horizon_fog_radiance";
constexpr double TWILIGHT_SUN_HEIGHT = 0.113039;
constexpr double MORNING_SUN_HEIGHT = 0.700629;
constexpr double NOON_SUN_HEIGHT = 0.866025;
constexpr double EVENING_MOON_HEIGHT = 0.515132;
constexpr double LATE_NIGHT_MOON_HEIGHT = 0.858616;
constexpr int CLOUD_DYNAMIC_2D = 3;
constexpr int WIND_FOG_SOURCE_SNOW = 3;
constexpr int WIND_FOG_SOURCE_SNOW_AND_DUST = 4;

class TrackedOverride {
	ObjectID target_id;
	StringName property;
	bool uniform = false;
	Variant authored;
	Variant last_write;
	bool has_write = false;

	Variant read(Object *p_target) const {
		return uniform ? Object::cast_to<ShaderMaterial>(p_target)->get_shader_parameter(property) : p_target->get(property);
	}
	void write(Object *p_target, const Variant &p_value) const {
		if (uniform) {
			Object::cast_to<ShaderMaterial>(p_target)->set_shader_parameter(property, p_value);
		} else {
			p_target->set(property, p_value);
		}
	}

public:
	Variant base(Object *p_target, const StringName &p_property, bool p_uniform = false, bool p_fresh = false) {
		const ObjectID next(p_target->get_instance_id());
		if (next != target_id) {
			restore();
			target_id = next;
			property = p_property;
			uniform = p_uniform;
		}
		const Variant current = read(p_target);
		if (p_fresh || !has_write || current != last_write) {
			authored = current;
		}
		return authored;
	}
	void apply(const Variant &p_value) {
		Object *target = ObjectDB::get_instance(target_id);
		if (target == nullptr) {
			return;
		}
		if (read(target) != p_value) {
			write(target, p_value);
		}
		last_write = read(target);
		has_write = true;
	}
	void restore() {
		Object *target = ObjectDB::get_instance(target_id);
		if (target != nullptr && has_write && read(target) == last_write) {
			write(target, authored);
		}
		target_id = ObjectID();
		has_write = false;
	}
};

ObjectID node_id(Node *p_node) {
	return p_node != nullptr ? ObjectID(p_node->get_instance_id()) : ObjectID();
}

void apply_shadow(DirectionalLight3D *p_light, TrackedOverride &p_opacity, TrackedOverride &p_enabled, double p_weight) {
	const double opacity = p_opacity.base(p_light, "shadow_opacity");
	const bool enabled = p_enabled.base(p_light, "shadow_enabled");
	p_opacity.apply(opacity * (1.0 - p_weight));
	p_enabled.apply(enabled && p_weight < 1.0);
}

} // namespace

class DynamicSkyBlizzardCalibration : public Node {
	GDCLASS(DynamicSkyBlizzardCalibration, Node)

	ObjectID rig_id;
	bool enabled = true;
	double sun_energy_ratio = 0.06125;
	double sun_angular_diameter = 5.0;
	double exposure_ratio = 0.5;
	double twilight_exposure_ratio = 0.33;
	Vector2 night_exposure_ratios = Vector2(0.70, 0.97);
	double moon_energy_ratio = 0.065;
	Vector3 twilight_fog_radiance_ratio = Vector3(1.46, 1.04, 0.78);
	Vector3 night_fog_radiance_ratio = Vector3(1.60, 1.08, 1.0);
	double ssil_radius_ratio = 0.13;
	double ssil_intensity_ratio = 0.22;
	double sdfgi_energy_ratio = 0.98;
	Vector3 distance_fog_radiance_ratio = Vector3(0.97, 0.91, 1.10);
	Vector3 mist_radiance_ratio = Vector3(0.5122, 0.403, 0.72324);
	ObjectID blowing_snow_ground_id;
	double blowing_snow_extinction = 0.05;
	double blowing_snow_scale_height = 3.3;
	Vector2 blowing_snow_radiance_ratios = Vector2(0.80, 1.065);
	double sky_haze_weight = 0.62;
	Vector3 sky_horizon_morning_radiance = Vector3(0.245, 0.298, 0.525);
	Vector3 sky_horizon_noon_radiance = Vector3(0.26, 0.341, 0.575);
	Vector3 sky_zenith_morning_radiance = Vector3(0.315, 0.387, 0.56);
	Vector3 sky_zenith_noon_radiance = Vector3(0.375, 0.443, 0.65);

	ObjectID active_rig_id;
	ObjectID sun_id;
	ObjectID moon_id;
	ObjectID world_environment_id;
	ObjectID mist_id;
	Ref<Shader> visibility_shader;
	bool supports_sky_haze = false;
	bool has_calibration = false;
	TrackedOverride sun_energy;
	TrackedOverride sun_angle;
	TrackedOverride shadow_opacity;
	TrackedOverride shadow_enabled;
	TrackedOverride moon_energy;
	TrackedOverride moon_shadow_opacity;
	TrackedOverride moon_shadow_enabled;
	TrackedOverride exposure;
	TrackedOverride ssil_radius;
	TrackedOverride ssil_intensity;
	TrackedOverride sdfgi_energy;
	TrackedOverride fog_color;
	TrackedOverride mist_color;
	TrackedOverride blowing_snow_density;
	TrackedOverride blowing_snow_radiance;
	TrackedOverride fog_horizon;
	TrackedOverride haze_weight;
	TrackedOverride haze_horizon;
	TrackedOverride haze_zenith;

	void update();
	void apply_indirect_light(Environment *p_environment, double p_weight);
	void apply_distance_airlight(Environment *p_environment, Vector3 p_ratio, double p_weight);
	void apply_mist(Environment *p_environment, double p_blizzard, double p_weight, double p_solar_mix, double p_sun_height);
	void apply_sky_haze(Environment *p_environment, double p_blizzard, double p_solar_mix);
	void restore_mist();
	void restore_sky_haze();
	void restore();

	void set_rig(Node3D *p_rig) { rig_id = node_id(p_rig); }
	Node3D *get_rig() const { return Object::cast_to<Node3D>(ObjectDB::get_instance(rig_id)); }
	void set_blowing_snow_ground(Node3D *p_ground) { blowing_snow_ground_id = node_id(p_ground); }
	Node3D *get_blowing_snow_ground() const { return Object::cast_to<Node3D>(ObjectDB::get_instance(blowing_snow_ground_id)); }
	void set_enabled(bool p_enabled);
	bool get_enabled() const { return enabled; }
#define BLIZZARD_ACCESSOR(m_type, m_name) \
	void set_##m_name(m_type p_value) { m_name = p_value; } \
	m_type get_##m_name() const { return m_name; }
	BLIZZARD_ACCESSOR(double, sun_energy_ratio)
	BLIZZARD_ACCESSOR(double, sun_angular_diameter)
	BLIZZARD_ACCESSOR(double, exposure_ratio)
	BLIZZARD_ACCESSOR(double, twilight_exposure_ratio)
	BLIZZARD_ACCESSOR(Vector2, night_exposure_ratios)
	BLIZZARD_ACCESSOR(double, moon_energy_ratio)
	BLIZZARD_ACCESSOR(Vector3, twilight_fog_radiance_ratio)
	BLIZZARD_ACCESSOR(Vector3, night_fog_radiance_ratio)
	BLIZZARD_ACCESSOR(double, ssil_radius_ratio)
	BLIZZARD_ACCESSOR(double, ssil_intensity_ratio)
	BLIZZARD_ACCESSOR(double, sdfgi_energy_ratio)
	BLIZZARD_ACCESSOR(Vector3, distance_fog_radiance_ratio)
	BLIZZARD_ACCESSOR(Vector3, mist_radiance_ratio)
	BLIZZARD_ACCESSOR(double, blowing_snow_extinction)
	BLIZZARD_ACCESSOR(double, blowing_snow_scale_height)
	BLIZZARD_ACCESSOR(Vector2, blowing_snow_radiance_ratios)
	BLIZZARD_ACCESSOR(double, sky_haze_weight)
	BLIZZARD_ACCESSOR(Vector3, sky_horizon_morning_radiance)
	BLIZZARD_ACCESSOR(Vector3, sky_horizon_noon_radiance)
	BLIZZARD_ACCESSOR(Vector3, sky_zenith_morning_radiance)
	BLIZZARD_ACCESSOR(Vector3, sky_zenith_noon_radiance)
#undef BLIZZARD_ACCESSOR

protected:
	static void _bind_methods();

public:
	void _ready() override;
	void _process(double p_delta) override;
	void _exit_tree() override;
};

void DynamicSkyBlizzardCalibration::_bind_methods() {
#define BIND_BLIZZARD_VALUE(m_variant, m_name, m_hint, m_hint_string) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &DynamicSkyBlizzardCalibration::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &DynamicSkyBlizzardCalibration::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_variant, #m_name, m_hint, m_hint_string), "set_" #m_name, "get_" #m_name)
	BIND_BLIZZARD_VALUE(OBJECT, rig, PROPERTY_HINT_NODE_TYPE, "Node3D");
	BIND_BLIZZARD_VALUE(BOOL, enabled, PROPERTY_HINT_NONE, "");
	ADD_GROUP("Source Daylight", "");
	BIND_BLIZZARD_VALUE(FLOAT, sun_energy_ratio, PROPERTY_HINT_RANGE, "0,1,0.00001");
	BIND_BLIZZARD_VALUE(FLOAT, sun_angular_diameter, PROPERTY_HINT_RANGE, String::utf8("0,20,0.05,suffix:°"));
	BIND_BLIZZARD_VALUE(FLOAT, exposure_ratio, PROPERTY_HINT_RANGE, "0.05,2,0.01");
	ADD_GROUP("Twilight and Night", "");
	BIND_BLIZZARD_VALUE(FLOAT, twilight_exposure_ratio, PROPERTY_HINT_RANGE, "0.05,2,0.01");
	BIND_BLIZZARD_VALUE(VECTOR2, night_exposure_ratios, PROPERTY_HINT_NONE, "");
	BIND_BLIZZARD_VALUE(FLOAT, moon_energy_ratio, PROPERTY_HINT_RANGE, "0,1,0.005");
	BIND_BLIZZARD_VALUE(VECTOR3, twilight_fog_radiance_ratio, PROPERTY_HINT_NONE, "");
	BIND_BLIZZARD_VALUE(VECTOR3, night_fog_radiance_ratio, PROPERTY_HINT_NONE, "");
	ADD_GROUP("Indirect Light", "");
	BIND_BLIZZARD_VALUE(FLOAT, ssil_radius_ratio, PROPERTY_HINT_RANGE, "0.01,1,0.01");
	BIND_BLIZZARD_VALUE(FLOAT, ssil_intensity_ratio, PROPERTY_HINT_RANGE, "0,1,0.01");
	BIND_BLIZZARD_VALUE(FLOAT, sdfgi_energy_ratio, PROPERTY_HINT_RANGE, "0,1,0.01");
	ADD_GROUP("Fog Radiance", "");
	BIND_BLIZZARD_VALUE(VECTOR3, distance_fog_radiance_ratio, PROPERTY_HINT_NONE, "");
	BIND_BLIZZARD_VALUE(VECTOR3, mist_radiance_ratio, PROPERTY_HINT_NONE, "");
	ADD_GROUP("Blowing Snow Layer", "");
	BIND_BLIZZARD_VALUE(OBJECT, blowing_snow_ground, PROPERTY_HINT_NODE_TYPE, "Node3D");
	BIND_BLIZZARD_VALUE(FLOAT, blowing_snow_extinction, PROPERTY_HINT_RANGE, "0,0.15,0.001");
	BIND_BLIZZARD_VALUE(FLOAT, blowing_snow_scale_height, PROPERTY_HINT_RANGE, "0.1,12,0.1,suffix:m");
	BIND_BLIZZARD_VALUE(VECTOR2, blowing_snow_radiance_ratios, PROPERTY_HINT_NONE, "");
	ADD_GROUP("Visible Sky", "");
	BIND_BLIZZARD_VALUE(FLOAT, sky_haze_weight, PROPERTY_HINT_RANGE, "0,1,0.01");
	BIND_BLIZZARD_VALUE(VECTOR3, sky_horizon_morning_radiance, PROPERTY_HINT_NONE, "");
	BIND_BLIZZARD_VALUE(VECTOR3, sky_horizon_noon_radiance, PROPERTY_HINT_NONE, "");
	BIND_BLIZZARD_VALUE(VECTOR3, sky_zenith_morning_radiance, PROPERTY_HINT_NONE, "");
	BIND_BLIZZARD_VALUE(VECTOR3, sky_zenith_noon_radiance, PROPERTY_HINT_NONE, "");
#undef BIND_BLIZZARD_VALUE
}

void DynamicSkyBlizzardCalibration::set_enabled(bool p_enabled) {
	enabled = p_enabled;
	if (is_node_ready() && !Engine::get_singleton()->is_editor_hint()) {
		if (!enabled) {
			restore();
		}
		set_process(enabled);
	}
}

void DynamicSkyBlizzardCalibration::_ready() {
	const bool active = enabled && !Engine::get_singleton()->is_editor_hint();
	set_process(active);
	if (active) {
		update();
	}
}

void DynamicSkyBlizzardCalibration::_process(double) {
	Node3D *rig = get_rig();
	if (rig == nullptr) {
		restore();
	} else if (rig->is_processing()) {
		update();
	}
}

void DynamicSkyBlizzardCalibration::_exit_tree() {
	restore();
}

void DynamicSkyBlizzardCalibration::update() {
	Node3D *rig = get_rig();
	if (rig == nullptr) {
		return;
	}
	if (rig_id != active_rig_id) {
		restore();
		active_rig_id = rig_id;
		sun_id = node_id(rig->get_node_or_null(NodePath("Sun")));
		moon_id = node_id(rig->get_node_or_null(NodePath("Moon")));
		world_environment_id = node_id(rig->get_node_or_null(NodePath("WorldEnvironment")));
		mist_id = node_id(rig->get_node_or_null(NodePath("AirborneWeather/PostProcessWindFog")));
	}
	DirectionalLight3D *sun = Object::cast_to<DirectionalLight3D>(ObjectDB::get_instance(sun_id));
	WorldEnvironment *world = Object::cast_to<WorldEnvironment>(ObjectDB::get_instance(world_environment_id));
	if (sun == nullptr || world == nullptr) {
		return;
	}
	const Ref<Environment> environment = world->get_environment();
	if (environment.is_null()) {
		restore();
		return;
	}
	const Dictionary weather = rig->call("get_weather_state");
	const double severity = MIN(double(weather[StringName("cloud_coverage")]), MIN(double(weather[StringName("snow")]), double(weather[StringName("fog_amount")])));
	const double other_precipitation = MAX(double(weather[StringName("rain")]), double(weather[StringName("dust")]));
	const double blizzard = Math::smoothstep(0.75, 1.0, severity) * (1.0 - Math::smoothstep(0.0, 0.2, other_precipitation));
	if (blizzard <= 0.0) {
		restore();
		return;
	}
	has_calibration = true;
	const double sun_height = Vector3(rig->call("get_sun_direction")).y;
	const double weight = blizzard * Math::smoothstep(0.03, 0.35, sun_height);
	const double night = 1.0 - Math::smoothstep(-0.28, TWILIGHT_SUN_HEIGHT, sun_height);
	const double midday = Math::smoothstep(TWILIGHT_SUN_HEIGHT, 0.55, sun_height);
	const double moon_height = Vector3(rig->call("get_moon_direction")).y;
	const double lunar_mix = CLAMP(Math::inverse_lerp(EVENING_MOON_HEIGHT, LATE_NIGHT_MOON_HEIGHT, moon_height), 0.0, 1.0);
	const double night_exposure = Math::lerp(double(night_exposure_ratios.x), double(night_exposure_ratios.y), lunar_mix);
	const double reference_exposure = Math::lerp(Math::lerp(twilight_exposure_ratio, night_exposure, night), exposure_ratio, midday);
	const double authored_sun_energy = sun_energy.base(sun, "light_energy", false, true);
	sun_energy.apply(authored_sun_energy * Math::lerp(1.0, sun_energy_ratio, blizzard));
	const double authored_sun_angle = sun_angle.base(sun, "light_angular_distance");
	sun_angle.apply(Math::lerp(authored_sun_angle, sun_angular_diameter, weight));
	apply_shadow(sun, shadow_opacity, shadow_enabled, blizzard);
	if (DirectionalLight3D *moon = Object::cast_to<DirectionalLight3D>(ObjectDB::get_instance(moon_id))) {
		const double authored_moon_energy = moon_energy.base(moon, "light_energy", false, true);
		const double moon_scale = int(rig->call("get_cloud_mode")) == CLOUD_DYNAMIC_2D ? 1.0 : moon_energy_ratio;
		moon_energy.apply(authored_moon_energy * Math::lerp(1.0, moon_scale, blizzard));
		apply_shadow(moon, moon_shadow_opacity, moon_shadow_enabled, blizzard);
	}
	const double authored_exposure = exposure.base(environment.ptr(), "tonemap_exposure");
	exposure.apply(authored_exposure * Math::lerp(1.0, reference_exposure, blizzard));
	apply_indirect_light(environment.ptr(), blizzard);
	const double solar_mix = CLAMP(Math::inverse_lerp(MORNING_SUN_HEIGHT, NOON_SUN_HEIGHT, sun_height), 0.0, 1.0);
	const Vector3 fog_ratio = twilight_fog_radiance_ratio.lerp(night_fog_radiance_ratio, night).lerp(distance_fog_radiance_ratio, midday);
	apply_distance_airlight(environment.ptr(), fog_ratio, blizzard);
	apply_mist(environment.ptr(), blizzard, weight, solar_mix, sun_height);
	apply_sky_haze(environment.ptr(), blizzard, solar_mix);
}

void DynamicSkyBlizzardCalibration::apply_indirect_light(Environment *p_environment, double p_weight) {
	const double radius = ssil_radius.base(p_environment, "ssil_radius");
	const double intensity = ssil_intensity.base(p_environment, "ssil_intensity");
	const double energy = sdfgi_energy.base(p_environment, "sdfgi_energy");
	ssil_radius.apply(radius * Math::lerp(1.0, ssil_radius_ratio, p_weight));
	ssil_intensity.apply(intensity * Math::lerp(1.0, ssil_intensity_ratio, p_weight));
	sdfgi_energy.apply(energy * Math::lerp(1.0, sdfgi_energy_ratio, p_weight));
}

void DynamicSkyBlizzardCalibration::apply_distance_airlight(Environment *p_environment, Vector3 p_ratio, double p_weight) {
	if (!bool(p_environment->get("fog_enabled"))) {
		fog_color.restore();
		fog_horizon.restore();
		return;
	}
	// Dynamic Sky resolves the base fog color each frame before this comparison pass.
	const Color authored = fog_color.base(p_environment, "fog_light_color", false, true);
	const Color linear = authored.srgb_to_linear();
	const Vector3 rgb(linear.r, linear.g, linear.b);
	const Vector3 airlight = rgb.lerp(rgb * p_ratio, p_weight);
	fog_color.apply(Color(airlight.x, airlight.y, airlight.z, authored.a).linear_to_srgb());
}

void DynamicSkyBlizzardCalibration::apply_mist(Environment *p_environment, double p_blizzard, double p_weight, double p_solar_mix, double p_sun_height) {
	MeshInstance3D *mist = Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(mist_id));
	const Ref<Resource> settings = get_rig()->get("wind_fog_settings");
	const int mode = settings.is_valid() ? int(settings->get("mode")) : -1;
	if (mist == nullptr || !mist->is_visible() || (mode != WIND_FOG_SOURCE_SNOW && mode != WIND_FOG_SOURCE_SNOW_AND_DUST)) {
		restore_mist();
		return;
	}
	const Ref<ShaderMaterial> material = mist->get_material_override();
	if (material.is_null()) {
		restore_mist();
		return;
	}
	const Variant value = mist_color.base(material.ptr(), "fog_radiance", true, true);
	if (value.get_type() == Variant::VECTOR3) {
		const Vector3 radiance = value;
		const Vector3 source_scale = Vector3(0.89645, 0.89412, 0.87493).lerp(Vector3(1, 1, 1), p_solar_mix);
		mist_color.apply(radiance.lerp(radiance * mist_radiance_ratio * source_scale, p_weight));
	}
	const Node3D *ground = get_blowing_snow_ground();
	if (!bool(p_environment->get("fog_enabled")) || ground == nullptr) {
		blowing_snow_density.restore();
		blowing_snow_radiance.restore();
		return;
	}
	blowing_snow_density.base(material.ptr(), "blizzard_mist_layer", true);
	blowing_snow_density.apply(Vector3(blowing_snow_extinction * p_blizzard, blowing_snow_scale_height, ground->get_global_position().y));
	const Color ambient = Color(p_environment->get("fog_light_color")).srgb_to_linear() * double(p_environment->get("fog_light_energy"));
	const double daylight = Math::smoothstep(-0.15, 0.35, p_sun_height);
	const double scale = Math::lerp(double(blowing_snow_radiance_ratios.x), double(blowing_snow_radiance_ratios.y), daylight);
	blowing_snow_radiance.base(material.ptr(), "blizzard_mist_radiance", true);
	blowing_snow_radiance.apply(Vector3(ambient.r, ambient.g, ambient.b) * scale);
}

void DynamicSkyBlizzardCalibration::restore_mist() {
	mist_color.restore();
	blowing_snow_density.restore();
	blowing_snow_radiance.restore();
}

void DynamicSkyBlizzardCalibration::apply_sky_haze(Environment *p_environment, double p_blizzard, double p_solar_mix) {
	const Ref<Sky> sky = p_environment->get_sky();
	const Ref<ShaderMaterial> material = sky.is_valid() ? Ref<ShaderMaterial>(sky->get_material()) : Ref<ShaderMaterial>();
	const Ref<Shader> shader = material.is_valid() ? material->get_shader() : Ref<Shader>();
	if (shader != visibility_shader) {
		visibility_shader = shader;
		supports_sky_haze = false;
		if (shader.is_valid()) {
			const TypedArray<Dictionary> uniforms = shader->get_shader_uniform_list();
			for (int index = 0; index < uniforms.size(); ++index) {
				const Dictionary uniform = uniforms[index];
				if (StringName(uniform["name"]) == StringName(HAZE_WEIGHT)) {
					supports_sky_haze = true;
					break;
				}
			}
		}
	}
	if (!supports_sky_haze) {
		restore_sky_haze();
		return;
	}
	if (bool(p_environment->get("fog_enabled")) && double(p_environment->get("fog_density")) > 0.0) {
		// Match distance scattering between shallow sky rays and terrain.
		const double scale = double(p_environment->get("fog_light_energy")) / MAX(double(p_environment->get("background_energy_multiplier")), 0.001);
		const Color fog = Color(p_environment->get("fog_light_color")).srgb_to_linear() * scale;
		fog_horizon.base(material.ptr(), HORIZON_FOG_RADIANCE, true, true);
		fog_horizon.apply(Vector3(fog.r, fog.g, fog.b));
	} else {
		fog_horizon.restore();
	}
	haze_weight.base(material.ptr(), HAZE_WEIGHT, true);
	haze_horizon.base(material.ptr(), HAZE_HORIZON, true);
	haze_zenith.base(material.ptr(), HAZE_ZENITH, true);
	haze_weight.apply(sky_haze_weight * p_blizzard);
	haze_horizon.apply(sky_horizon_morning_radiance.lerp(sky_horizon_noon_radiance, p_solar_mix));
	haze_zenith.apply(sky_zenith_morning_radiance.lerp(sky_zenith_noon_radiance, p_solar_mix));
}

void DynamicSkyBlizzardCalibration::restore_sky_haze() {
	fog_horizon.restore();
	haze_weight.restore();
	haze_horizon.restore();
	haze_zenith.restore();
}

void DynamicSkyBlizzardCalibration::restore() {
	if (!has_calibration) {
		return;
	}
	has_calibration = false;
	sun_energy.restore();
	sun_angle.restore();
	shadow_opacity.restore();
	shadow_enabled.restore();
	moon_energy.restore();
	moon_shadow_opacity.restore();
	moon_shadow_enabled.restore();
	exposure.restore();
	ssil_radius.restore();
	ssil_intensity.restore();
	sdfgi_energy.restore();
	fog_color.restore();
	restore_mist();
	restore_sky_haze();
}

void register_sky_blizzard_calibration() {
	ClassDB::register_class<DynamicSkyBlizzardCalibration>();
}

} // namespace dynamic_sky

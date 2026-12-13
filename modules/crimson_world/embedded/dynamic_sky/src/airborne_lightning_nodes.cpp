#include "airborne_lightning_nodes.hpp"

#include "dust.hpp"

#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>

namespace dynamic_sky {

#define BIND_SETTING(m_class, m_type, m_name, m_hint, m_hint_string, m_usage) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &m_class::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &m_class::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_string, m_usage), "set_" #m_name, "get_" #m_name)

void DynamicSkyLightning::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_glow_environment", "sun_elevation", "cloud_base_m", "cloud_top_m", "wind", "intensity_scale"),
			&DynamicSkyLightning::set_glow_environment, DEFVAL(1000000.0), DEFVAL(Vector2()), DEFVAL(1.0));
	ClassDB::bind_method(D_METHOD("get_intensity_scale", "sun_elevation", "ambient_brightness"),
			&DynamicSkyLightning::get_intensity_scale, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("strike_near_observer", "sheet_only"), &DynamicSkyLightning::strike_near_observer, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("copy_preview_settings_from", "source"), &DynamicSkyLightning::copy_preview_settings_from);
	ClassDB::bind_method(D_METHOD("preview_near_observer", "view", "sheet_only"), &DynamicSkyLightning::preview_near_observer, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("strike_at", "world_position"), &DynamicSkyLightning::strike_at);
	ClassDB::bind_method(D_METHOD("get_flash_position"), &DynamicSkyLightning::get_flash_position);
	ClassDB::bind_method(D_METHOD("get_full_flash_intensity"), &DynamicSkyLightning::get_full_flash_intensity);
	ClassDB::bind_method(D_METHOD("clear_flash"), &DynamicSkyLightning::clear_flash);
	ADD_SIGNAL(MethodInfo("struck", PropertyInfo(Variant::VECTOR3, "world_position"), PropertyInfo(Variant::FLOAT, "intensity")));

	ADD_GROUP("Placement", "");
	BIND_SETTING(DynamicSkyLightning, OBJECT, observer, PROPERTY_HINT_NODE_TYPE, "Node3D", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyLightning, INT, ground_mask, PROPERTY_HINT_LAYERS_3D_PHYSICS, "", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyLightning, FLOAT, near_distance, PROPERTY_HINT_RANGE, "500.0,6000.0,10.0,or_greater,suffix:m", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyLightning, FLOAT, far_distance, PROPERTY_HINT_RANGE, "500.0,6000.0,10.0,or_greater,suffix:m", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyLightning, FLOAT, strike_angle, PROPERTY_HINT_RANGE, "0.0,180.0,1.0,degrees", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyLightning, FLOAT, ground_search_depth, PROPERTY_HINT_RANGE, "1.0,3000.0,1.0,or_greater,suffix:m", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyLightning, FLOAT, cloud_to_cloud_fraction, PROPERTY_HINT_RANGE, "0.0,1.0,0.01", PROPERTY_USAGE_DEFAULT);
	ADD_GROUP("Bolt", "");
	BIND_SETTING(DynamicSkyLightning, FLOAT, cloud_base_height, PROPERTY_HINT_RANGE, "250.0,4000.0,10.0,or_greater,suffix:m", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyLightning, FLOAT, channel_depth, PROPERTY_HINT_RANGE, "30.0,650.0,5.0,or_greater,suffix:m", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyLightning, FLOAT, bolt_radius, PROPERTY_HINT_RANGE, "0.1,15.0,0.05,or_greater,suffix:m", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyLightning, INT, branch_count, PROPERTY_HINT_RANGE, "0,8", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyLightning, FLOAT, intensity, PROPERTY_HINT_RANGE, "0.1,3.0,0.05", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyLightning, FLOAT, impact_light_energy, PROPERTY_HINT_RANGE, "0.0,32.0,0.1,or_greater", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyLightning, FLOAT, flash_glow_intensity, PROPERTY_HINT_RANGE, "0.0,8.0,0.05,or_greater", PROPERTY_USAGE_DEFAULT);
	ADD_GROUP("Timing", "");
	BIND_SETTING(DynamicSkyLightning, FLOAT, leader_duration, PROPERTY_HINT_RANGE, "0.0,0.2,0.005,suffix:s", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyLightning, FLOAT, return_duration, PROPERTY_HINT_RANGE, "0.05,4.0,0.005,or_greater,suffix:s", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyLightning, FLOAT, cloud_ray_intensity, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_SETTING(DynamicSkyLightning, OBJECT, cloud_ray_envelope, PROPERTY_HINT_RESOURCE_TYPE, "Curve", PROPERTY_USAGE_NONE);
	BIND_SETTING(DynamicSkyLightning, COLOR, effect_tint, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_SETTING(DynamicSkyLightning, BOOL, light_source_enabled, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_SETTING(DynamicSkyLightning, COLOR, light_source_tint, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_SETTING(DynamicSkyLightning, BOOL, cast_shadows, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_SETTING(DynamicSkyLightning, BOOL, sheet_cast_shadows, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_SETTING(DynamicSkyLightning, BOOL, preview_flashes, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_SETTING(DynamicSkyLightning, FLOAT, daytime_flash_intensity, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_SETTING(DynamicSkyLightning, FLOAT, nighttime_flash_intensity, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_SETTING(DynamicSkyLightning, FLOAT, ambient_light_scale, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
}

DynamicSkyLightning::DynamicSkyLightning() {
	native.instantiate();
}

void DynamicSkyLightning::_ready() {
	native->ready(this);
}

void DynamicSkyLightning::_process(double p_delta) {
	native->advance(this, p_delta);
}

void DynamicSkyLightning::_physics_process(double p_delta) {
	native->physics_advance(this);
}

void DynamicSkyLightning::set_observer(Node3D *p_value) {
	observer_id = p_value ? ObjectID(p_value->get_instance_id()) : ObjectID();
}

Node3D *DynamicSkyLightning::get_observer() const {
	return Object::cast_to<Node3D>(ObjectDB::get_instance(observer_id));
}

void DynamicSkyLightning::set_glow_environment(double p_sun_elevation, double p_cloud_base_m, double p_cloud_top_m,
		const Vector2 &p_wind, double p_intensity_scale) {
	native->set_glow_environment(this, p_sun_elevation, p_cloud_base_m, p_cloud_top_m, p_wind, p_intensity_scale);
}

double DynamicSkyLightning::get_intensity_scale(double p_sun_elevation, double p_ambient_brightness) {
	return native->get_intensity_scale(this, p_sun_elevation, p_ambient_brightness);
}

void DynamicSkyLightning::strike_near_observer(bool p_sheet_only) {
	native->strike_near_observer(this, p_sheet_only);
}

void DynamicSkyLightning::copy_preview_settings_from(DynamicSkyLightning *p_source) {
	if (preview_fields.is_empty()) {
		preview_fields = Array::make(
				StringName("near_distance"), StringName("far_distance"), StringName("strike_angle"),
				StringName("cloud_base_height"), StringName("channel_depth"), StringName("bolt_radius"),
				StringName("branch_count"), StringName("intensity"), StringName("impact_light_energy"),
				StringName("flash_glow_intensity"), StringName("leader_duration"), StringName("return_duration"),
				StringName("cloud_ray_intensity"), StringName("cloud_ray_envelope"), StringName("effect_tint"),
				StringName("light_source_enabled"), StringName("light_source_tint"), StringName("cast_shadows"),
				StringName("sheet_cast_shadows"), StringName("preview_flashes"), StringName("daytime_flash_intensity"),
				StringName("nighttime_flash_intensity"), StringName("ambient_light_scale"));
	}
	native->copy_preview_settings_from(this, p_source, preview_fields);
}

void DynamicSkyLightning::preview_near_observer(Camera3D *p_view, bool p_sheet_only) {
	native->preview_near_observer(this, p_view, p_sheet_only);
}

void DynamicSkyLightning::strike_at(const Vector3 &p_world_position) {
	native->strike_at(this, p_world_position);
}

Vector3 DynamicSkyLightning::get_flash_position() const {
	return native->get_flash_position();
}

double DynamicSkyLightning::get_full_flash_intensity() const {
	return native->get_full_flash_intensity();
}

void DynamicSkyLightning::clear_flash() {
	native->clear_flash(this);
}

void DynamicSkyLightning::set_cloud_ray_intensity(double p_value) {
	cloud_ray_intensity = p_value;
	native->refresh_ray_intensity(this);
}

void DynamicSkyLightning::set_cloud_ray_envelope(const Ref<Curve> &p_value) {
	cloud_ray_envelope = p_value;
	native->refresh_ray_envelope(this);
}

void DynamicSkyLightning::set_effect_tint(const Color &p_value) {
	effect_tint = p_value;
	native->apply_effect_tint(this);
}

void DynamicSkyLightning::set_light_source_tint(const Color &p_value) {
	light_source_tint = p_value;
	native->apply_light_appearance(this);
}

void DynamicSkyLightning::set_cast_shadows(bool p_value) {
	cast_shadows = p_value;
	native->apply_light_appearance(this);
}

void DynamicSkyLightning::set_preview_flashes(bool p_value) {
	preview_flashes = p_value;
	native->preview_setting_changed(this);
}

void DynamicSkyLightningCloudRays::_bind_methods() {
	ClassDB::bind_method(D_METHOD("begin", "cloud_position", "strike_duration", "noise_phase"), &DynamicSkyLightningCloudRays::begin);
	ClassDB::bind_method(D_METHOD("set_environment", "cloud_top_m", "wind"), &DynamicSkyLightningCloudRays::set_environment);
	ClassDB::bind_method(D_METHOD("set_effect_tint", "tint"), &DynamicSkyLightningCloudRays::set_effect_tint);
	ClassDB::bind_method(D_METHOD("clear"), &DynamicSkyLightningCloudRays::clear);

	BIND_SETTING(DynamicSkyLightningCloudRays, FLOAT, intensity, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_SETTING(DynamicSkyLightningCloudRays, OBJECT, envelope, PROPERTY_HINT_RESOURCE_TYPE, "Curve", PROPERTY_USAGE_NONE);
	BIND_SETTING(DynamicSkyLightningCloudRays, BOOL, editor_preview, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
}

DynamicSkyLightningCloudRays::DynamicSkyLightningCloudRays() {
	native.instantiate();
}

void DynamicSkyLightningCloudRays::_ready() {
	const String path = "res://addons/dynamic_sky/lightning/cloud_ray_envelope.tres";
	ResourceLoader *loader = ResourceLoader::get_singleton();
	if (loader->exists(path, "Curve")) {
		default_envelope = loader->load(path, "Curve");
	}
	native->ready(this);
}

void DynamicSkyLightningCloudRays::_process(double p_delta) {
	native->advance(this, p_delta, default_envelope);
}

void DynamicSkyLightningCloudRays::set_intensity(double p_value) {
	intensity = Math::max(p_value, 0.0);
	if (intensity == 0.0 && is_node_ready()) {
		clear();
	}
}

void DynamicSkyLightningCloudRays::begin(const Vector3 &p_cloud_position, double p_strike_duration, double p_noise_phase) {
	native->begin(this, p_cloud_position, p_strike_duration, p_noise_phase);
}

void DynamicSkyLightningCloudRays::set_environment(double p_cloud_top_m, const Vector2 &p_wind) {
	native->set_environment(this, p_cloud_top_m, p_wind);
}

void DynamicSkyLightningCloudRays::set_effect_tint(const Vector3 &p_tint) {
	native->set_effect_tint(p_tint);
}

void DynamicSkyLightningCloudRays::clear() {
	native->clear(this);
}

void DynamicSkyAirborneWeather::_bind_methods() {
	BIND_SETTING(DynamicSkyAirborneWeather, OBJECT, wind_fog_settings, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWindFogSettings", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, FLOAT, rain_density, PROPERTY_HINT_RANGE, "0.0,0.12,0.001", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, FLOAT, snow_density, PROPERTY_HINT_RANGE, "0.0,0.12,0.001", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, FLOAT, dust_density, PROPERTY_HINT_RANGE, "0.0,0.16,0.001", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, FLOAT, dust_ambient_scattering, PROPERTY_HINT_RANGE, "0.0,0.6,0.01", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, FLOAT, dry_wind_density, PROPERTY_HINT_RANGE, "0.0,0.04,0.001", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, INT, shelter_mask, PROPERTY_HINT_LAYERS_3D_PHYSICS, "", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, FLOAT, roof_probe_height, PROPERTY_HINT_RANGE, "0.0,40.0,0.1,suffix:m", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, FLOAT, ground_probe_depth, PROPERTY_HINT_RANGE, "0.0,100.0,1.0,suffix:m", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, COLOR, rain_color, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, COLOR, snow_color, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, COLOR, dust_color, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT);
	ADD_GROUP("Dust Particles", "");
	BIND_SETTING(DynamicSkyAirborneWeather, BOOL, dust_particles_enabled, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, COLOR, dust_particle_tint, PROPERTY_HINT_COLOR_NO_ALPHA, "", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, FLOAT, dust_card_size, PROPERTY_HINT_RANGE, String::utf8("0.1,3.0,0.01,suffix:×"), PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, FLOAT, dust_grain_size, PROPERTY_HINT_RANGE, String::utf8("0.1,3.0,0.01,suffix:×"), PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, FLOAT, dust_wind_velocity, PROPERTY_HINT_RANGE, "0.0,28.0,0.1,suffix:m/s", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, FLOAT, dust_velocity_randomization, PROPERTY_HINT_RANGE, String::utf8("0.0,2.0,0.01,suffix:×"), PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, FLOAT, dust_particle_time_scale, PROPERTY_HINT_RANGE, String::utf8("0.1,2.0,0.01,suffix:×"), PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, FLOAT, dust_particle_alpha, PROPERTY_HINT_RANGE, "0.0,1.0,0.01", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, FLOAT, night_billow_opacity, PROPERTY_HINT_RANGE, "0.0,1.0,0.01", PROPERTY_USAGE_DEFAULT);
	BIND_SETTING(DynamicSkyAirborneWeather, FLOAT, dust_particle_density_scale, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_SETTING(DynamicSkyAirborneWeather, BOOL, editor_preview, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_SETTING(DynamicSkyAirborneWeather, BOOL, particles_visible, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
}

double DynamicSkyAirborneWeather::get_dust_particle_density_scale() const {
	const auto *particles = Object::cast_to<SkySandstormNative>(get_node_or_null(NodePath("SandstormParticles")));
	return particles ? particles->get_density_scale() : 1.0;
}

void DynamicSkyAirborneWeather::set_dust_particle_density_scale(double p_value) {
	if (auto *particles = Object::cast_to<SkySandstormNative>(get_node_or_null(NodePath("SandstormParticles")))) {
		particles->set_density_scale(p_value);
	}
	if (auto *particles = Object::cast_to<SkySourceDustNative>(get_node_or_null(NodePath("SourceDustParticles")))) {
		particles->set_density_scale(p_value);
	}
}

void DynamicSkyAirborneWeather::copy_visual_settings_from(const DynamicSkyAirborneWeather &p_source) {
	wind_fog_settings = p_source.wind_fog_settings;
	rain_density = p_source.rain_density;
	snow_density = p_source.snow_density;
	dust_density = p_source.dust_density;
	dust_ambient_scattering = p_source.dust_ambient_scattering;
	dry_wind_density = p_source.dry_wind_density;
	shelter_mask = p_source.shelter_mask;
	roof_probe_height = p_source.roof_probe_height;
	ground_probe_depth = p_source.ground_probe_depth;
	rain_color = p_source.rain_color;
	snow_color = p_source.snow_color;
	dust_color = p_source.dust_color;
	dust_particles_enabled = p_source.dust_particles_enabled;
	dust_particle_tint = p_source.dust_particle_tint;
	dust_card_size = p_source.dust_card_size;
	dust_grain_size = p_source.dust_grain_size;
	dust_wind_velocity = p_source.dust_wind_velocity;
	dust_velocity_randomization = p_source.dust_velocity_randomization;
	dust_particle_time_scale = p_source.dust_particle_time_scale;
	dust_particle_alpha = p_source.dust_particle_alpha;
	night_billow_opacity = p_source.night_billow_opacity;
	set_dust_particle_density_scale(p_source.get_dust_particle_density_scale());
}

void register_airborne_lightning_nodes_types() {
	ClassDB::register_class<DynamicSkyLightning>();
	ClassDB::register_class<DynamicSkyLightningCloudRays>();
	ClassDB::register_class<DynamicSkyAirborneWeather>();
}

#undef BIND_SETTING

} // namespace dynamic_sky

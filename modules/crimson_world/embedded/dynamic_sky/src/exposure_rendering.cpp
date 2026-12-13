#include "exposure.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/fog_volume.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/texture.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/packed_vector4_array.hpp>

#include <algorithm>

namespace dynamic_sky {

namespace {

constexpr double LUMINANCE_PER_SENSITIVITY = 0.125;
constexpr const char *BRIGHT_SCENE_SPEED = "auto_exposure_bright_scene_speed";
constexpr const char *EV_ADAPTATION = "is_auto_exposure_using_ev_adaptation";
constexpr const char *CLOUD_FIELD_TEXTURES[] = { "cloud_formation", "cloud_erosion_volume", "cloud_profile" };
constexpr const char *CLOUD_FIELD_PARAMETERS[] = {
	"sun_direction", "cloud_coverage", "cloud_offset", "cloud_base_km", "cloud_thickness_km",
	"cloud_extinction", "low_cloud_scale", "cloud_formation_texture_scale",
	"cloud_formation_phase", "cloud_formation_z_shift", "cloud_erosion_scale",
	"cloud_erosion_intensity", "cloud_macro_variation", "cloud_macro_scale",
	"cloud_clear_base_variation", "cloud_overcast_base_variation",
	"radial_cloud_cell_count", "radial_cloud_cells", "radial_cloud_cell_values",
};

bool forward_plus() {
	return RenderingServer::get_singleton()->get_current_rendering_method() == StringName("forward_plus");
}

Ref<Environment> observer_environment(Camera3D *p_camera) {
	if (p_camera == nullptr || !p_camera->is_inside_tree()) {
		return {};
	}
	Ref<Environment> environment = p_camera->get_environment();
	if (environment.is_null()) {
		const Ref<World3D> world = p_camera->get_world_3d();
		if (world.is_valid()) {
			environment = world->get_environment();
			if (environment.is_null()) {
				environment = world->get_fallback_environment();
			}
		}
	}
	return environment;
}

void set_tonemap_exposure(const Ref<Environment> &p_environment, double p_multiplier) {
	const Environment::ToneMapper mode = p_environment->get_tonemapper();
	const double white = mode == Environment::TONE_MAPPER_AGX ? p_environment->get_tonemap_agx_white() : p_environment->get_tonemap_white();
	// Override the renderer while preserving the authored Environment and camera resources.
	RenderingServer::get_singleton()->environment_set_tonemap(p_environment->get_rid(), RenderingServer::EnvironmentToneMapper(mode), p_multiplier, white);
}

Variant cloud_field_parameter(const Ref<ShaderMaterial> &p_material, const StringName &p_parameter) {
	const Variant value = p_material->get_shader_parameter(p_parameter);
	if (value.get_type() != Variant::NIL) {
		return value;
	}
	return RenderingServer::get_singleton()->shader_get_parameter_default(p_material->get_shader()->get_rid(), p_parameter);
}

void set_fog_parameter(const Ref<ShaderMaterial> &p_material, const StringName &p_parameter, const Variant &p_value) {
	if (p_material->get_shader_parameter(p_parameter) != p_value) {
		p_material->set_shader_parameter(p_parameter, p_value);
	}
}

bool radial_cloud_reaches(const Ref<ShaderMaterial> &p_material, const Vector2 &p_point_km, double p_reach_km) {
	const Variant count = p_material->get_shader_parameter("radial_cloud_cell_count");
	if (count.get_type() != Variant::INT || int64_t(count) <= 0) {
		return false;
	}
	const Variant raw_cells = p_material->get_shader_parameter("radial_cloud_cells");
	const Variant raw_values = p_material->get_shader_parameter("radial_cloud_cell_values");
	if (raw_cells.get_type() != Variant::PACKED_VECTOR4_ARRAY || raw_values.get_type() != Variant::PACKED_VECTOR4_ARRAY) {
		return false;
	}
	const PackedVector4Array cells = raw_cells;
	const PackedVector4Array values = raw_values;
	const int64_t max_index = std::min({ int64_t(count), cells.size(), values.size() });
	for (int64_t index = 0; index < max_index; ++index) {
		const Vector4 cell = cells[index];
		const Vector4 coverage = values[index];
		const double radius = cell.z + p_reach_km;
		if (cell.z > 0.0 && coverage.x > 0.0 && coverage.y > 0.0 && p_point_km.distance_squared_to(Vector2(cell.x, cell.y)) <= radius * radius) {
			return true;
		}
	}
	return false;
}

} // namespace

double SkyWeatherExposureNative::get_night_storm_weight(double p_rain, double p_sun_height) const {
	if (!enabled() || !forward_plus()) {
		return 0.0;
	}
	const Ref<Resource> night_storm = settings->get("night_storm");
	if (night_storm.is_null()) {
		return 0.0;
	}
	const Ref<CameraAttributesPractical> camera_template = night_storm->get("camera_attributes");
	if (camera_template.is_valid() && !camera_template->has_method(EV_ADAPTATION)) {
		return 0.0;
	}
	return Math::smoothstep(0.75, 0.95, p_rain) * (1.0 - Math::smoothstep(-0.20, -0.05, p_sun_height));
}

void SkyWeatherExposureNative::update_camera_exposure(Camera3D *p_camera, double p_dust, double p_sun_height, double p_storm_weight,
		double p_delta, double p_cloud_coverage, double p_fog_amount, double p_interior_bias) {
	update_exposure_bias(observer_environment(p_camera), p_dust, p_sun_height, p_cloud_coverage, p_fog_amount, p_interior_bias);
	Ref<CameraAttributesPractical> camera_template;
	if (enabled()) {
		camera_template = settings->get("dust_night_exposure");
	}
	double weight = Math::smoothstep(0.40, 0.92, p_dust) * (1.0 - Math::smoothstep(-0.26, -0.06, p_sun_height));
	bool storm = false;
	if (camera_template.is_null() || !camera_template->is_auto_exposure_enabled() || weight <= 0.0001) {
		Ref<Resource> storm_settings;
		if (enabled()) {
			storm_settings = settings->get("night_storm");
		}
		camera_template = storm_settings.is_valid() ? Ref<CameraAttributesPractical>(storm_settings->get("camera_attributes")) : Ref<CameraAttributesPractical>();
		weight = p_storm_weight;
		storm = camera_template.is_valid() && camera_template->has_method(EV_ADAPTATION) && bool(camera_template->call(EV_ADAPTATION));
		if (!storm) {
			camera_template.unref();
		}
	}
	if (p_camera == nullptr || !p_camera->is_inside_tree() || weight <= 0.0001 ||
			camera_template.is_null() || !camera_template->is_auto_exposure_enabled() || !forward_plus()) {
		clear_camera_exposure();
		return;
	}
	if (exposure_camera != ObjectID(p_camera->get_instance_id()) || exposure_camera_template != camera_template || night_storm_camera != storm) {
		clear_camera_exposure();
	}
	const Ref<CameraAttributes> authored = p_camera->get_attributes();
	const Ref<World3D> world = p_camera->get_world_3d();
	if ((authored.is_valid() && authored.ptr() != exposure_camera_attributes.ptr()) ||
			(world.is_valid() && world->get_camera_attributes().is_valid())) {
		clear_camera_exposure();
		return;
	}
	if (exposure_camera_attributes.is_null()) {
		exposure_camera = p_camera->get_instance_id();
		exposure_camera_template = camera_template;
		exposure_camera_attributes = camera_template->duplicate();
		night_storm_camera = storm;
	}
	// Equal bounds at the metered gray produce unity gain at the beginning of the blend.
	const double neutral = double(camera_template->get_auto_exposure_scale()) * camera_template->get_exposure_sensitivity() / LUMINANCE_PER_SENSITIVITY;
	const double minimum = Math::lerp(neutral, double(camera_template->get_auto_exposure_min_sensitivity()), weight);
	const double maximum = Math::lerp(neutral, double(camera_template->get_auto_exposure_max_sensitivity()), weight);
	if (!Math::is_equal_approx(double(exposure_camera_attributes->get_auto_exposure_min_sensitivity()), minimum)) {
		exposure_camera_attributes->set_auto_exposure_min_sensitivity(minimum);
	}
	if (!Math::is_equal_approx(double(exposure_camera_attributes->get_auto_exposure_max_sensitivity()), maximum)) {
		exposure_camera_attributes->set_auto_exposure_max_sensitivity(maximum);
	}
	if (night_storm_camera) {
		flash_hold_remaining = std::max(0.0, flash_hold_remaining - p_delta);
		const double speed = flash_hold_remaining > 0.0 ? 0.0 : double(camera_template->get(BRIGHT_SCENE_SPEED));
		if (!Math::is_equal_approx(double(exposure_camera_attributes->get(BRIGHT_SCENE_SPEED)), speed)) {
			exposure_camera_attributes->set(BRIGHT_SCENE_SPEED, speed);
		}
	}
	if (Engine::get_singleton()->is_editor_hint()) {
		// Attach directly to the renderer so editor previews leave the saved camera untouched.
		RenderingServer::get_singleton()->camera_set_camera_attributes(p_camera->get_camera_rid(), exposure_camera_attributes->get_rid());
	} else if (p_camera->get_attributes().is_null()) {
		p_camera->set_attributes(exposure_camera_attributes);
	}
}

void SkyWeatherExposureNative::update_exposure_bias(const Ref<Environment> &p_environment, double p_dust, double p_sun_height,
		double p_cloud_coverage, double p_fog_amount, double p_interior_bias) {
	const double weather_bias = enabled() ? double(settings->call("get_exposure_bias", p_sun_height, p_cloud_coverage, p_fog_amount, p_dust)) : 0.0;
	const double bias = weather_bias + p_interior_bias;
	if (p_environment.is_null() || Math::is_zero_approx(bias)) {
		clear_exposure_bias();
		return;
	}
	if (bias_environment != p_environment) {
		clear_exposure_bias();
		bias_environment = p_environment;
	}
	set_tonemap_exposure(p_environment, p_environment->get_tonemap_exposure() * Math::pow(2.0, bias));
}

void SkyWeatherExposureNative::clear_exposure_bias() {
	if (bias_environment.is_valid()) {
		set_tonemap_exposure(bias_environment, bias_environment->get_tonemap_exposure());
		bias_environment.unref();
	}
}

void SkyWeatherExposureNative::hold_night_storm_exposure() {
	Camera3D *camera = Object::cast_to<Camera3D>(ObjectDB::get_instance(exposure_camera));
	if (!night_storm_camera || camera == nullptr || !enabled() || camera->get_attributes().ptr() != exposure_camera_attributes.ptr()) {
		return;
	}
	const Ref<Resource> storm_settings = settings->get("night_storm");
	if (storm_settings.is_null()) {
		return;
	}
	const double duration = std::max(0.0, double(storm_settings->get("flash_hold_seconds")));
	if (duration > 0.0) {
		flash_hold_remaining = duration;
		exposure_camera_attributes->set(BRIGHT_SCENE_SPEED, 0.0);
	}
}

Vector2 SkyWeatherExposureNative::get_night_storm_grade(Camera3D *p_camera, double p_weight) const {
	if (!night_storm_camera || !enabled() || p_camera == nullptr || exposure_camera != ObjectID(p_camera->get_instance_id()) ||
			p_camera->get_attributes().ptr() != exposure_camera_attributes.ptr()) {
		return {};
	}
	const Ref<Resource> storm_settings = settings->get("night_storm");
	if (storm_settings.is_null()) {
		return {};
	}
	const Ref<Environment> environment = observer_environment(p_camera);
	if (environment.is_valid() && (environment->is_adjustment_enabled() || environment->get_background() == Environment::BG_CANVAS)) {
		return {};
	}
	return Vector2(p_weight * double(storm_settings->get("shadow_grade_strength")), double(storm_settings->get("shadow_toe_end")));
}

void SkyWeatherExposureNative::clear_camera_exposure() {
	Camera3D *camera = Object::cast_to<Camera3D>(ObjectDB::get_instance(exposure_camera));
	if (camera != nullptr) {
		const Ref<CameraAttributes> authored = camera->get_attributes();
		if (Engine::get_singleton()->is_editor_hint()) {
			RenderingServer::get_singleton()->camera_set_camera_attributes(camera->get_camera_rid(), authored.is_valid() ? authored->get_rid() : RID());
		} else if (authored.ptr() == exposure_camera_attributes.ptr()) {
			camera->set_attributes({});
		}
	}
	exposure_camera = ObjectID();
	exposure_camera_template.unref();
	exposure_camera_attributes.unref();
	night_storm_camera = false;
	flash_hold_remaining = 0.0;
}

void SkyWeatherExposureNative::update_cloud_interior(Node3D *p_owner, Camera3D *p_camera, const Ref<ShaderMaterial> &p_sky_material,
		const Ref<Environment> &p_environment, const Vector3 &p_rig_origin, bool p_volumetric_view, const Ref<Shader> &p_fog_shader, double p_fog_length) {
	if (!enabled() || !p_volumetric_view || p_owner == nullptr || p_camera == nullptr || !p_camera->is_inside_tree() ||
			p_sky_material.is_null() || p_sky_material->get_shader().is_null() || p_fog_shader.is_null() || !forward_plus()) {
		hide_cloud_interior();
		return;
	}
	const double fog_strength = settings->get("cloud_interior_fog_strength");
	Ref<Environment> environment = p_camera->get_environment();
	if (environment.is_null()) {
		environment = p_environment;
	}
	if (fog_strength <= 0.0 || environment.is_null() || (p_fog_length <= 0.0 && !environment->is_volumetric_fog_enabled())) {
		hide_cloud_interior();
		return;
	}
	const Variant base = cloud_field_parameter(p_sky_material, "cloud_base_km");
	const Variant thickness = cloud_field_parameter(p_sky_material, "cloud_thickness_km");
	const Variant coverage = cloud_field_parameter(p_sky_material, "cloud_coverage");
	if (base.get_type() != Variant::FLOAT || thickness.get_type() != Variant::FLOAT || coverage.get_type() != Variant::FLOAT || double(thickness) <= 0.0) {
		hide_cloud_interior();
		return;
	}

	const double fog_length = std::min(p_fog_length > 0.0 ? p_fog_length : double(environment->get_volumetric_fog_length()), double(p_camera->get_far()));
	Vector2 view_extent = p_camera->get_camera_projection().get_viewport_half_extents();
	if (p_camera->get_projection() != Camera3D::PROJECTION_ORTHOGONAL) {
		view_extent *= fog_length / std::max(double(p_camera->get_near()), 0.001);
	}
	// Preserve the calibrated margin around the frustum for temporal fog reprojection.
	const double reach = std::max(double(Vector3(view_extent.x, view_extent.y, fog_length).length()), fog_length * 1.875);
	const Vector3 observer = p_camera->get_global_position();
	const Vector3 relative_km = (observer - p_rig_origin) * 0.001;
	const double horizontal_km = Vector2(relative_km.x, relative_km.z).length();
	const double reach_km = reach * 0.001;
	// Bound the same curvature adjustment as the sky field throughout the visible reach.
	const double lower_radius = std::max(horizontal_km - reach_km, 0.0);
	const double upper_radius = horizontal_km + reach_km;
	const double lower_altitude = relative_km.y - reach_km + lower_radius * lower_radius / 12742.0;
	const double upper_altitude = relative_km.y + reach_km + upper_radius * upper_radius / 12742.0;
	if (upper_altitude <= double(base) || lower_altitude >= double(base) + double(thickness) ||
			(double(coverage) <= 0.0 && !radial_cloud_reaches(p_sky_material, Vector2(relative_km.x, relative_km.z), reach_km))) {
		hide_cloud_interior();
		return;
	}
	for (const char *parameter : CLOUD_FIELD_TEXTURES) {
		const Ref<Texture> texture = cloud_field_parameter(p_sky_material, parameter);
		if (texture.is_null()) {
			hide_cloud_interior();
			return;
		}
	}

	FogVolume *volume = Object::cast_to<FogVolume>(ObjectDB::get_instance(cloud_interior_volume));
	if (volume == nullptr) {
		Ref<ShaderMaterial> material;
		material.instantiate();
		material->set_shader(p_fog_shader);
		volume = memnew(FogVolume);
		volume->set_name("CloudInteriorFog");
		volume->set_as_top_level(true);
		volume->set_shape(RenderingServer::FOG_VOLUME_SHAPE_BOX);
		volume->set_material(material);
		p_owner->add_child(volume, false, Node::INTERNAL_MODE_BACK);
		cloud_interior_volume = volume->get_instance_id();
	}
	const Ref<ShaderMaterial> fog_material = volume->get_material();
	for (const char *parameter : CLOUD_FIELD_TEXTURES) {
		set_fog_parameter(fog_material, parameter, cloud_field_parameter(p_sky_material, parameter));
	}
	for (const char *parameter : CLOUD_FIELD_PARAMETERS) {
		set_fog_parameter(fog_material, parameter, cloud_field_parameter(p_sky_material, parameter));
	}
	set_fog_parameter(fog_material, "cloud_rig_origin_m", p_rig_origin);
	set_fog_parameter(fog_material, "cloud_interior_strength", std::clamp(fog_strength, 0.0, 1.0));
	const double diameter = reach * 2.0;
	const Vector3 size(diameter, diameter, diameter);
	if (volume->get_size() != size) {
		volume->set_size(size);
	}
	volume->set_global_position(observer);
	volume->show();
}

void SkyWeatherExposureNative::hide_cloud_interior() {
	FogVolume *volume = Object::cast_to<FogVolume>(ObjectDB::get_instance(cloud_interior_volume));
	if (volume != nullptr) {
		volume->hide();
	}
}

} // namespace dynamic_sky

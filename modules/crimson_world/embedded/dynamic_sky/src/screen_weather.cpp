#include "weather_receivers.hpp"

#include <godot_cpp/classes/back_buffer_copy.hpp>
#include <godot_cpp/classes/color_rect.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

namespace dynamic_sky {

using namespace godot;

namespace {

constexpr double PROBE_INTERVAL = 0.15;
constexpr std::array<Vector2, 5> PROBE_OFFSETS = {
	Vector2(), Vector2(-0.38, -0.22), Vector2(0.38, -0.22), Vector2(-0.38, 0.22), Vector2(0.38, 0.22),
};

double finite_or(double p_value, double p_fallback) {
	return Math::is_finite(p_value) ? p_value : p_fallback;
}

double unit_interval(double p_value) {
	return Math::clamp(p_value, 0.0, 1.0);
}

bool optics_enabled(const Ref<DynamicSkyScreenSettings> &p_settings) {
	return p_settings.is_valid() && p_settings->get_enabled() &&
			(p_settings->get_sun_shafts_enabled() || p_settings->get_moon_shafts_enabled() || p_settings->get_lens_flare_enabled());
}

Vector3 project_celestial_source(Camera3D *p_camera, const Vector3 &p_direction) {
	auto *viewport = p_camera->get_viewport();
	if (!p_direction.is_finite() || p_direction.y <= -0.02 ||
			!viewport || p_direction.dot(-p_camera->get_global_basis().get_column(2)) <= 0.035) {
		return Vector3();
	}
	const Vector2 extent = viewport->get_visible_rect().size;
	if (extent.x <= 0.0 || extent.y <= 0.0) {
		return Vector3();
	}
	const Vector2 uv = p_camera->unproject_position(p_camera->get_global_position() + p_direction * 1000.0) / extent;
	const double edge = MAX(0.0, MAX(MAX(-uv.x, uv.x - 1.0), MAX(-uv.y, uv.y - 1.0)));
	const double strength = (1.0 - Math::smoothstep(0.0, 0.32, edge)) * Math::smoothstep(-0.02, 0.035, double(p_direction.y));
	return Vector3(uv.x, uv.y, strength);
}

} // namespace

void SkyScreenWeatherNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "owner"), &SkyScreenWeatherNative::setup);
	ClassDB::bind_method(D_METHOD("apply_weather", "owner", "rain", "snow", "dust", "wind", "temperature", "delta", "active", "night_grade"),
			&SkyScreenWeatherNative::apply_weather);
	ClassDB::bind_method(D_METHOD("sample_shelter", "owner", "delta"), &SkyScreenWeatherNative::sample_shelter);
	ClassDB::bind_method(D_METHOD("reset", "owner"), &SkyScreenWeatherNative::reset);
	ClassDB::bind_method(D_METHOD("wet_on_emerge", "owner"), &SkyScreenWeatherNative::wet_on_emerge);
	ClassDB::bind_method(D_METHOD("get_lens_state"), &SkyScreenWeatherNative::get_lens_state);
}

void SkyScreenWeatherNative::setup(Node *p_owner) {
	copy_id = receiver::id(p_owner->get_node_or_null(NodePath("BackBufferCopy")));
	auto *effect = Object::cast_to<ColorRect>(p_owner->get_node_or_null(NodePath("Lens")));
	effect_id = receiver::id(effect);
	material = effect ? Ref<ShaderMaterial>(effect->get_material()) : Ref<ShaderMaterial>();
	set_copy_enabled(false);
	p_owner->set_physics_process(false);
}

void SkyScreenWeatherNative::apply_weather(Node *p_owner, double p_rain, double p_snow, double p_dust, Vector2 p_wind,
		double p_temperature, double p_delta, bool p_active, Vector2 p_night_grade) {
	if (!p_owner->is_node_ready()) {
		return;
	}
	if (!p_active) {
		reset(p_owner);
		return;
	}
	auto *camera = receiver::camera_override(p_owner);
	if (!camera) {
		camera = receiver::viewport_camera(p_owner);
	}
	if (!camera) {
		reset(p_owner);
		return;
	}
	const Ref<Resource> settings = p_owner->get("settings");
	if (settings.is_null() || !bool(settings->get("enabled"))) {
		reset(p_owner);
		if (p_night_grade.x > 0.001) {
			set_copy_enabled(true);
			receiver::write_shader(material, "wetness", 0.0);
			receiver::write_shader(material, "frost", 0.0);
			receiver::write_shader(material, "heat", 0.0);
			receiver::write_shader(material, "sun_shaft_source", Vector4());
			receiver::write_shader(material, "moon_shaft_source", Vector4());
			receiver::write_shader(material, "sun_flare_source", Vector4());
			write_night_grade(p_owner, p_night_grade);
		}
		return;
	}
	if (receiver::id(camera) != camera_id) {
		camera_id = receiver::id(camera);
		probe_elapsed = PROBE_INTERVAL;
		exposure = 1.0;
		exposure_target = 1.0;
	}
	p_owner->set_physics_process(true);

	const double step = MAX(finite_or(p_delta, 0.0), 0.0);
	const double rain = unit_interval(finite_or(p_rain, 0.0));
	const double snow = unit_interval(finite_or(p_snow, 0.0));
	const double dust = unit_interval(finite_or(p_dust, 0.0));
	const double temperature = finite_or(p_temperature, 18.0);
	const Vector2 wind = p_wind.is_finite() ? p_wind : Vector2();
	exposure = Math::lerp(exposure, exposure_target, 1.0 - Math::exp(-step * 8.0));
	const double upward_view = MAX(-camera->get_global_basis().get_column(2).y, 0.0);
	const double lens_rain = rain * exposure * unit_interval(0.72 + upward_view * 0.45 + wind.length() * 0.012);
	const double wet_target = lens_rain * unit_interval(settings->get("maximum_wetness"));
	if (bool(settings->get("droplets_enabled"))) {
		const double wetting = lens_rain / MAX(double(settings->get("wetting_seconds")), 0.1);
		const double drying = Math::lerp(0.24, 2.0, Math::smoothstep(-8.0, 40.0, temperature)) /
				MAX(double(settings->get("drying_seconds")), 0.1);
		wetness = Math::move_toward(wetness, wet_target, step * (wet_target > wetness ? wetting : drying));
	} else {
		wetness = 0.0;
	}
	advance_frost(settings, snow, step);

	const double heat_start = settings->get("heat_start_temperature");
	const double heat_full = settings->get("heat_full_temperature");
	const double hot = unit_interval((temperature - heat_start) / MAX(heat_full - heat_start, 0.1));
	const double heat_target = hot * (1.0 - MAX(rain, snow)) * (1.0 - dust * 0.75) * exposure;
	heat = Math::move_toward(heat, bool(settings->get("heat_enabled")) ? heat_target : 0.0, step * 1.5);
	advance_lens(camera, wind, step);
	write_material(p_owner, camera, settings, p_night_grade);
}

void SkyScreenWeatherNative::reset(Node *p_owner) {
	wetness = 0.0;
	frost = 0.0;
	frost_texture_offset = Vector2();
	heat = 0.0;
	camera_id = ObjectID();
	exposure = 1.0;
	exposure_target = 1.0;
	probe_elapsed = 0.0;
	travel = Vector2();
	p_owner->set_physics_process(false);
	set_copy_enabled(false);
}

void SkyScreenWeatherNative::wet_on_emerge(Node *p_owner) {
	const Ref<Resource> settings = p_owner->get("settings");
	if (settings.is_valid() && bool(settings->get("enabled")) && bool(settings->get("droplets_enabled"))) {
		wetness = unit_interval(settings->get("maximum_wetness"));
	}
}

Vector4 SkyScreenWeatherNative::get_lens_state() const {
	return Vector4(wetness, frost, heat, exposure);
}

void SkyScreenWeatherNative::advance_frost(const Ref<Resource> &p_settings, double p_snow, double p_delta) {
	if (!bool(p_settings->get("frost_enabled"))) {
		frost = 0.0;
		frost_texture_offset = Vector2();
		return;
	}
	const double shelter = Math::lerp(unit_interval(p_settings->get("frost_interior_multiplier")), 1.0, exposure);
	const double contribution = MAX(double(p_settings->get("frost_from_snow")), 0.0);
	const double manual = p_settings->get("frost_manual");
	const double target = unit_interval(p_snow * contribution + manual) * shelter;
	const double duration = p_settings->get(target > frost ? "freezing_seconds" : "thawing_seconds");
	const double previous = frost;
	frost = Math::move_toward(frost, target, p_delta / MAX(duration, 0.1));
	if (previous <= 0.0 && frost > 0.0) {
		if (bool(p_settings->get("frost_randomize_offset"))) {
			const double x = UtilityFunctions::randf();
			frost_texture_offset = Vector2(x, UtilityFunctions::randf());
		} else {
			frost_texture_offset = Vector2();
		}
	}
}

void SkyScreenWeatherNative::sample_shelter(Node *p_owner, double p_delta) {
	auto *camera = receiver::object<Camera3D>(camera_id);
	const Ref<Resource> settings = p_owner->get("settings");
	if (!camera || !camera->is_inside_tree() || settings.is_null()) {
		return;
	}
	probe_elapsed += p_delta;
	if (probe_elapsed < PROBE_INTERVAL) {
		return;
	}
	probe_elapsed = 0.0;
	exposure_target = 1.0;
	const uint32_t mask = settings->get("shelter_mask");
	const double roof_height = settings->get("roof_probe_height");
	if (!mask || roof_height <= 0.0) {
		return;
	}

	const TypedArray<RID> excluded = receiver::camera_exclusions(camera);
	const Vector3 camera_position = camera->get_global_position();
	const Vector3 reach(0.0, roof_height, 0.0);
	int count = 0;
	for (const Vector2 offset : PROBE_OFFSETS) {
		const Vector3 origin = camera_position + Vector3(offset.x, 0.0, offset.y);
		if (receiver::blocked(camera, origin, origin + reach, mask, excluded, false)) {
			++count;
		}
	}
	exposure_target = 1.0 - double(count) / double(PROBE_OFFSETS.size());
}

void SkyScreenWeatherNative::advance_lens(Camera3D *p_camera, Vector2 p_wind, double p_delta) {
	const Basis basis = p_camera->get_global_basis();
	const Vector3 down(0.0, -1.0, 0.0);
	const Vector2 gravity(down.dot(basis.get_column(0)), -down.dot(basis.get_column(1)));
	const Vector3 wind(p_wind.x, 0.0, p_wind.y);
	const Vector2 film_wind(wind.dot(basis.get_column(0)), -wind.dot(basis.get_column(1)));
	travel = (travel + (gravity * 0.038 + film_wind * 0.0007) * p_delta).posmod(64.0);
}

void SkyScreenWeatherNative::set_copy_enabled(bool p_enabled) {
	if (auto *effect = receiver::object<ColorRect>(effect_id)) {
		effect->set_visible(p_enabled);
	}
	if (auto *copy = receiver::object<BackBufferCopy>(copy_id)) {
		copy->set_copy_mode(p_enabled ? BackBufferCopy::COPY_MODE_VIEWPORT : BackBufferCopy::COPY_MODE_DISABLED);
	}
}

void SkyScreenWeatherNative::write_night_grade(Node *p_owner, Vector2 p_grade) {
	receiver::write_shader(material, "night_grade", p_grade);
	auto *viewport = p_owner->get_viewport();
	receiver::write_shader(material, "night_grade_linear_buffer", viewport && viewport->is_using_hdr_2d());
}

bool SkyScreenWeatherNative::write_optics(Node *p_owner, Camera3D *p_camera, const Ref<DynamicSkyScreenSettings> &p_settings) {
	Vector4 sun_shaft;
	Vector4 moon_shaft;
	Vector4 sun_flare;
	if (p_camera && optics_enabled(p_settings)) {
		Node *rig = p_owner->get_parent();
		if (rig && rig->has_method("get_sun_direction")) {
			if (p_settings->get_sun_shafts_enabled() || p_settings->get_lens_flare_enabled()) {
				const Vector3 sun = project_celestial_source(p_camera, rig->call("get_sun_direction"));
				if (p_settings->get_sun_shafts_enabled()) {
					sun_shaft = Vector4(sun.x, sun.y, sun.z * p_settings->get_sun_shafts_strength(), p_settings->get_sun_shafts_threshold());
					receiver::write_shader(material, "sun_shaft_limit", p_settings->get_sun_shafts_max_brightness());
					receiver::write_shader(material, "sun_shaft_tint", p_settings->get_sun_shafts_tint());
				}
				if (p_settings->get_lens_flare_enabled()) {
					sun_flare = Vector4(sun.x, sun.y, sun.z * p_settings->get_lens_flare_strength(), p_settings->get_lens_flare_threshold());
					receiver::write_shader(material, "sun_flare_tint", p_settings->get_lens_flare_tint());
					receiver::write_shader(material, "sun_flare_scale", p_settings->get_lens_flare_scale());
					receiver::write_shader(material, "sun_flare_style", p_settings->get_lens_flare_style());
				}
			}
			if (p_settings->get_moon_shafts_enabled()) {
				const Vector3 moon = project_celestial_source(p_camera, rig->call("get_moon_direction"));
				moon_shaft = Vector4(moon.x, moon.y, moon.z * p_settings->get_moon_shafts_strength(), p_settings->get_moon_shafts_threshold());
				receiver::write_shader(material, "moon_shaft_limit", p_settings->get_moon_shafts_max_brightness());
				receiver::write_shader(material, "moon_shaft_tint", p_settings->get_moon_shafts_tint());
			}
		}
	}
	receiver::write_shader(material, "sun_shaft_source", sun_shaft);
	receiver::write_shader(material, "moon_shaft_source", moon_shaft);
	receiver::write_shader(material, "sun_flare_source", sun_flare);
	return MAX(sun_shaft.z, MAX(moon_shaft.z, sun_flare.z)) > 0.001;
}

void SkyScreenWeatherNative::show_optics_preview(Node *p_owner, Camera3D *p_camera, const Ref<DynamicSkyScreenSettings> &p_settings) {
	set_copy_enabled(write_optics(p_owner, p_camera, p_settings));
	if (auto *viewport = p_camera ? p_camera->get_viewport() : nullptr) {
		receiver::write_shader(material, "night_grade_linear_buffer", viewport->is_using_hdr_2d());
	}
}

void SkyScreenWeatherNative::write_material(Node *p_owner, Camera3D *p_camera, const Ref<Resource> &p_settings, Vector2 p_grade) {
	const Variant frost_texture = p_settings->get("frost_texture");
	const double visible_frost = static_cast<Object *>(frost_texture) != nullptr
			? unit_interval(frost * double(p_settings->get("frost_intensity")))
			: 0.0;
	const bool active = write_optics(p_owner, p_camera, Ref<DynamicSkyScreenSettings>(p_settings)) ||
			MAX(double(p_grade.x), MAX(wetness, MAX(visible_frost, heat))) > 0.001;
	set_copy_enabled(active);
	if (!active) {
		return;
	}
	write_night_grade(p_owner, p_grade);

	double horizon = -2.0;
	const Vector3 forward = -p_camera->get_global_basis().get_column(2);
	const Vector3 horizontal(forward.x, 0.0, forward.z);
	if (p_camera->get_projection() == Camera3D::PROJECTION_PERSPECTIVE && horizontal.length_squared() > 0.001) {
		const Vector3 point = p_camera->get_global_position() + horizontal.normalized() * 100.0;
		const Vector2 viewport_size = p_owner->get_viewport()->get_visible_rect().size;
		horizon = p_camera->unproject_position(point).y / MAX(double(viewport_size.y), 1.0);
	}
	const auto write = [this](const StringName &p_key, const Variant &p_value) {
		receiver::write_shader(material, p_key, p_value);
	};
	write("wetness", wetness);
	write("frost", visible_frost);
	write("heat", heat);
	write("droplet_travel", travel);
	write("horizon", horizon);
	write("droplet_scale", Math::clamp(double(p_settings->get("droplet_scale")), 0.25, 3.0));
	write("droplet_refraction", MAX(double(p_settings->get("droplet_refraction_pixels")), 0.0) / 1080.0);
	write("frost_opacity", unit_interval(p_settings->get("frost_opacity")));
	write("frost_scale", Math::clamp(double(p_settings->get("frost_scale")), 0.25, 12.0));
	write("frost_refraction", MAX(double(p_settings->get("frost_refraction_pixels")), 0.0) / 1080.0);
	write("frost_distortion_alpha", unit_interval(p_settings->get("frost_distortion_alpha")));
	write("frost_tint", p_settings->get("frost_tint"));
	write("frost_falloff", Vector4(unit_interval(p_settings->get("frost_falloff_shape")), MAX(double(p_settings->get("frost_falloff_exponent")), 0.1),
			unit_interval(p_settings->get("frost_center_mask")), unit_interval(p_settings->get("frost_edge_mask"))));
	write("frost_scatter", MAX(double(p_settings->get("frost_scatter")), 0.0));
	write("frost_sharpness", MAX(double(p_settings->get("frost_sharpness")), 1.0));
	write("frost_texture_offset", bool(p_settings->get("frost_randomize_offset")) ? frost_texture_offset : Vector2());
	write("frost_texture", frost_texture);
	write("heat_refraction", MAX(double(p_settings->get("heat_refraction_pixels")), 0.0) / 1080.0);
	write("heat_horizon_width", Math::clamp(double(p_settings->get("heat_horizon_width")), 0.04, 0.5));
}

DynamicSkyScreenWeather::DynamicSkyScreenWeather() {
	driver.instantiate();
}

void DynamicSkyScreenWeather::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_settings", "value"), &DynamicSkyScreenWeather::set_settings);
	ClassDB::bind_method(D_METHOD("get_settings"), &DynamicSkyScreenWeather::get_settings);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "settings", PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyScreenSettings"), "set_settings", "get_settings");
	ClassDB::bind_method(D_METHOD("set_camera_override", "value"), &DynamicSkyScreenWeather::set_camera_override);
	ClassDB::bind_method(D_METHOD("get_camera_override"), &DynamicSkyScreenWeather::get_camera_override);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "camera_override", PROPERTY_HINT_NODE_TYPE, "Camera3D"), "set_camera_override", "get_camera_override");
	ClassDB::bind_method(D_METHOD("apply_weather", "rain", "snow", "dust", "wind", "temperature", "delta", "active", "night_grade"),
			&DynamicSkyScreenWeather::apply_weather, DEFVAL(true), DEFVAL(Vector2()));
	ClassDB::bind_method(D_METHOD("reset"), &DynamicSkyScreenWeather::reset);
	ClassDB::bind_method(D_METHOD("wet_on_emerge"), &DynamicSkyScreenWeather::wet_on_emerge);
	ClassDB::bind_method(D_METHOD("get_lens_state"), &DynamicSkyScreenWeather::get_lens_state);
}

void DynamicSkyScreenWeather::_ready() {
	if (Engine::get_singleton()->is_editor_hint()) {
		set_physics_process(false);
		return;
	}
	driver->setup(this);
}

void DynamicSkyScreenWeather::_physics_process(double p_delta) {
	driver->sample_shelter(this, p_delta);
}

void DynamicSkyScreenWeather::apply_weather(double p_rain, double p_snow, double p_dust, Vector2 p_wind, double p_temperature,
		double p_delta, bool p_active, Vector2 p_night_grade) {
	if (!Engine::get_singleton()->is_editor_hint()) {
		driver->apply_weather(this, p_rain, p_snow, p_dust, p_wind, p_temperature, p_delta, p_active, p_night_grade);
	}
}

void DynamicSkyScreenWeather::reset() {
	if (!Engine::get_singleton()->is_editor_hint()) {
		driver->reset(this);
	}
}

void DynamicSkyScreenWeather::preview_optics(Camera3D *p_camera) {
	auto *layer = receiver::object<CanvasLayer>(preview_layer);
	if (!p_camera || !optics_enabled(settings)) {
		if (layer) {
			layer->set_visible(false);
			layer->queue_free();
			preview_layer = ObjectID();
			preview_driver.unref();
		}
		return;
	}
	if (!layer) {
		const auto *authored = Object::cast_to<ColorRect>(get_node_or_null(NodePath("Lens")));
		const Ref<ShaderMaterial> authored_material = authored ? Ref<ShaderMaterial>(authored->get_material()) : Ref<ShaderMaterial>();
		if (authored_material.is_null()) {
			return;
		}
		layer = memnew(CanvasLayer);
		layer->set_name("CelestialOpticsPreview");
		layer->set_layer(get_layer());
		layer->set_custom_viewport(p_camera->get_viewport());
		auto *copy = memnew(BackBufferCopy);
		copy->set_name("BackBufferCopy");
		copy->set_copy_mode(BackBufferCopy::COPY_MODE_DISABLED);
		layer->add_child(copy);
		auto *pass = memnew(ColorRect);
		pass->set_name("Lens");
		pass->set_material(Ref<Material>(authored_material->duplicate()));
		pass->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
		pass->set_visible(false);
		layer->add_child(pass);
		add_child(layer, false, Node::INTERNAL_MODE_BACK);
		pass->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
		preview_layer = receiver::id(layer);
		preview_driver.instantiate();
		preview_driver->setup(layer);
	} else if (layer->get_custom_viewport() != p_camera->get_viewport()) {
		layer->set_custom_viewport(p_camera->get_viewport());
	}
	preview_driver->show_optics_preview(this, p_camera, settings);
}

void DynamicSkyScreenWeather::wet_on_emerge() {
	if (!Engine::get_singleton()->is_editor_hint()) {
		driver->wet_on_emerge(this);
	}
}

Vector4 DynamicSkyScreenWeather::get_lens_state() const {
	return driver->get_lens_state();
}

} // namespace dynamic_sky

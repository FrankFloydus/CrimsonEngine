#include "sky_rig.hpp"

#include "atmosphere_settings.hpp"
#include "celestial.hpp"
#include "modifier.hpp"

#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/core/math.hpp>
#include <cmath>

namespace dynamic_sky {

using namespace godot;

namespace {

constexpr int SKY_ATMOSPHERE = 0;
constexpr int SOURCE_SNOW_AND_DUST = 4;
constexpr double MIN_PROJECTOR_ELEVATION = 0.035;
constexpr double CLOUD_OFFSET_PERIOD = 128.0;

void point_light(DirectionalLight3D *light, Vector3 direction) {
	const Vector3 up = std::abs(direction.y) > 0.99 ? Vector3(0, 0, -1) : Vector3(0, 1, 0);
	const Basis basis = Basis::looking_at(-direction, up);
	if (!light->get_global_basis().is_equal_approx(basis)) {
		light->set_global_basis(basis);
	}
}

bool uses_source_dust(const Ref<Resource> &settings) {
	return settings.is_valid() && int(settings->get("mode")) == SOURCE_SNOW_AND_DUST;
}

Vector3 rgb(Color color) {
	return Vector3(color.r, color.g, color.b);
}

} // namespace

void SkyRigNative::update_cloud_projector(Camera3D *camera, double delta) {
	Object *projector = get("_cloud_shadows");
	if (!projector) {
		return;
	}
	auto *sun = Object::cast_to<DirectionalLight3D>(get("_sun"));
	auto *moon = Object::cast_to<DirectionalLight3D>(get("_moon"));
	auto *target = sun;
	const bool sun_can_project = sun && sun->get_param(Light3D::PARAM_ENERGY) > 0.0 &&
			sun->get_global_basis().get_column(2).y > MIN_PROJECTOR_ELEVATION;
	if (cloud_mode() == DYNAMIC_2D && !sun_can_project && moon && moon->get_param(Light3D::PARAM_ENERGY) > 0.0) {
		target = moon;
	}
	const bool projected = projector->call("apply_sky", target, get("_sky_material"), get_global_position(), camera, delta);
	set("_cloud_projector_active", projected && target == sun);
}

void SkyRigNative::apply_sky() {
	update_sky(true);
}

void SkyRigNative::update_sky(bool refresh_weather) {
	const bool editor = Engine::get_singleton()->is_editor_hint();
	if (editor && !is_inside_tree()) {
		return;
	}
	if (refresh_weather) {
		sync_environment_resources();
	}
	const auto *weather = get_weather_simulation();
	const Ref<ShaderMaterial> material = get("_sky_material");
	Object *planet_lighting = get("_planet_lighting");
	if (material.is_null() || !weather || weather->get_current().is_empty()) {
		if (planet_lighting) {
			planet_lighting->call("clear");
		}
		return;
	}
	if (refresh_weather) {
		refresh_view_weather();
	}
	Object *modifiers = get("_modifiers");
	if (modifiers) {
		modifiers->call("restore_base");
	}
	refresh_editor_material_parameters();
	const Ref<Environment> environment = get("_environment");
	auto *sun = Object::cast_to<DirectionalLight3D>(get("_sun"));
	auto *moon = Object::cast_to<DirectionalLight3D>(get("_moon"));
	if (environment.is_null() || !sun || !moon) {
		return;
	}

	const Vector3 sun_direction = get_sun_direction();
	const Vector3 moon_direction = get_moon_direction();
	const double moon_phase = get_moon_phase();
	const Ref<Resource> celestial = get("celestial_settings");
	double lunar_illumination = 0.5 * (1.0 - std::cos(Math::TAU * moon_phase));
	if (celestial.is_valid()) {
		lunar_illumination = celestial->call("get_moon_light_fraction", lunar_illumination);
	}
	const double elevation = sun_direction.y;
	const bool space = space_mode();
	const Dictionary view = get("_view_weather");
	const double coverage = view[StringName("cloud_coverage")];
	update_planet_parameters(sun_direction, moon_direction);
	const double dust = space ? 0.0 : double(view[StringName("dust")]);
	const double daylight_dust = daylight_dust_weight(dust, elevation);
	const double moonlit_dust = moonlit_dust_weight(dust, elevation);
	const int64_t active_cloud_mode = cloud_mode();
	const bool dynamic_cloud_lighting = !space && active_cloud_mode == DYNAMIC_2D;
	const bool static_cloud_lighting = !space && active_cloud_mode == STATIC;
	const bool blocks_light = !space && active_cloud_mode != CLEAR;
	const double static_opacity = static_cloud_lighting ? Math::clamp(get_cloud_layer_value("static_cloud_opacity", 1.0), 0.0, 1.0) : 0.0;
	const double attenuation_coverage = static_cloud_lighting ? coverage * static_opacity : coverage;
	const double overcast = Math::clamp((coverage - 0.4) / 0.3, 0.0, 1.0);
	double cloud_attenuation = blocks_light ? Math::lerp(1.0, 0.22, attenuation_coverage * attenuation_coverage) : 1.0;
	if (dynamic_cloud_lighting) {
		// Dynamic 2D adds a uniform overcast dimmer to its projected shadows.
		const double overcast_transmission = Math::lerp(0.125, 0.175, Math::clamp(elevation / 0.78, 0.0, 1.0));
		cloud_attenuation = Math::lerp(1.0, overcast_transmission, overcast * overcast);
	}
	const double dust_attenuation = std::pow(1.0 - dust * 0.93, 1.6);
	const Variant planet_outputs = planet_lighting ? planet_lighting->call("apply", this, space, cloud_attenuation, dust_attenuation) :
			Variant(TypedDictionary<StringName, Variant>());
	apply_authored_sky_parameters(sun_direction, coverage, planet_outputs);
	const double projector_weight = bool(get("_cloud_projector_active")) ? Math::smoothstep(0.035, 0.13, elevation) : 0.0;
	const double geometry_transmission = dynamic_cloud_lighting ? 1.0 - Math::smoothstep(0.675, 0.688, coverage) : 1.0;
	// The static projector supplies local variation. The closed deck also attenuates the entire beam.
	const double static_transmission = cloud_attenuation * (1.0 - static_opacity * Math::smoothstep(0.58, 0.70, coverage));
	double cloud_transmission = Math::lerp(cloud_attenuation, 1.0, projector_weight);
	if (dynamic_cloud_lighting) {
		cloud_transmission = cloud_attenuation * geometry_transmission;
	} else if (static_cloud_lighting) {
		cloud_transmission = static_transmission;
	}
	const Ref<Resource> wind_fog = effective_wind_fog_settings();
	const bool source_dust = uses_source_dust(wind_fog);
	// Dust shadows remove part of the incoming beam. Fog scattering is resolved separately.
	const double direct_dust_transmission = source_dust ? 1.0 - dust : dust_attenuation;
	double sun_attenuation = direct_dust_transmission * cloud_transmission;
	double broken_bank_weight = 0.0;
	const bool atmosphere = color_mode() == SKY_ATMOSPHERE;
	if (dynamic_cloud_lighting && atmosphere && elevation > 0.0 && bool(material->get_shader_parameter("dynamic_2d_packed_density"))) {
		const double broken_banks = Math::smoothstep(0.32, 0.50, coverage) * (1.0 - Math::smoothstep(0.50, 0.69, coverage));
		broken_bank_weight = broken_banks * (1.0 - Math::smoothstep(0.035, 0.27, dust));
		const double air_mass = 1.0 / Math::max(elevation, 0.04);
		const double beam_transmission = Math::min(1.0, 1.082 * std::exp(-0.14 * air_mass));
		sun_attenuation *= Math::lerp(1.0, beam_transmission, broken_bank_weight);
	}

	double flash = 0.0;
	bool full_strike = false;
	auto *strikes = Object::cast_to<Node>(get(editor ? "_preview_lightning" : "_strikes"));
	double flash_scale = 1.0;
	Color flash_tint(1, 1, 1, 1);
	if (strikes) {
		flash_scale = strikes->call("get_intensity_scale", elevation, environment->get_ambient_light_energy());
		flash_tint = Color(strikes->get("effect_tint")).srgb_to_linear();
		if (space) {
			strikes->call("clear_flash");
			set("_flash_remaining", 0.0);
		} else {
			full_strike = strikes->is_processing();
			if (full_strike) {
				const double base = get_global_position().y + 1000.0 * get_cloud_layer_value("cloud_base_km", 0.60);
				const double top = base + 1000.0 * get_cloud_layer_value("cloud_thickness_km", 0.70);
				strikes->call("set_glow_environment", elevation, base, top, view[StringName("wind")], flash_scale);
			}
		}
	}
	const double lightning_energy = get("lightning_energy");
	if (lightning_energy > 0.0 && !space) {
		if (full_strike) {
			flash = strikes->call("get_full_flash_intensity");
		} else {
			const double fade = Math::clamp(double(get("_flash_remaining")) / Math::max(double(get("lightning_duration")), 0.05), 0.0, 1.0);
			flash = double(get("_flash_intensity")) * std::pow(fade, 2.4) * flash_scale;
		}
	}

	point_light(sun, sun_direction);
	point_light(moon, moon_direction);
	const Ref<Resource> look = get("look_settings");
	const double brightness = look.is_valid() ? double(look->call("get_lighting_brightness", elevation, coverage)) : 1.0;
	const bool solar_enabled = celestial.is_null() || bool(celestial->get("sun_light_enabled"));
	const bool lunar_enabled = celestial.is_null() || bool(celestial->get("moon_light_enabled"));
	const double sun_energy = get("sun_energy");
	const double moon_energy = get("moon_energy");
	double dust_fog_weight = 0.0;
	Color dust_fog_color_linear(0, 0, 0, 1);
	if (source_dust && dust > 0.30 && atmosphere && double(view[StringName("fog_density")]) > 0.0) {
		const Ref<Resource> dust_fog_lighting = wind_fog->get("dust_fog_lighting");
		if (dust_fog_lighting.is_valid()) {
			dust_fog_weight = Math::smoothstep(0.30, 0.70, dust);
			dust_fog_color_linear = dust_fog_lighting->call("sample_radiance", elevation, moon_direction.y,
					solar_enabled ? sun_energy : 0.0, lunar_enabled ? moon_energy * lunar_illumination : 0.0, get("dust_fog_color"));
		}
	}
	sun->set_param(Light3D::PARAM_ENERGY, solar_enabled ? sun_energy * brightness *
			Math::smoothstep(-0.01, 0.24, elevation) * sun_attenuation : 0.0);
	const Color solar_color = Color(get("sunset_light_color")).lerp(get("daylight_color"), Math::smoothstep(0.0, 0.36, elevation));
	const Color lunar_color = get("moon_light_color");
	sun->set_color(look.is_valid() ? Color(look->call("get_lighting_color", solar_color)) : solar_color);
	moon->set_color(look.is_valid() ? Color(look->call("get_lighting_color", lunar_color)) : lunar_color);
	const double night = 1.0 - Math::smoothstep(-0.18, 0.12, elevation);
	double moon_transmission = static_cloud_lighting ? static_transmission : cloud_attenuation;
	if (dynamic_cloud_lighting) {
		const double overcast_minimum = Math::lerp(0.125, 0.175, Math::clamp((std::abs(elevation) - 0.10) / 0.60, 0.0, 1.0));
		const double heavy_fog = Math::clamp(2.0 * (double(view[StringName("fog_amount")]) - 0.5), 0.0, 1.0);
		moon_transmission = geometry_transmission * Math::lerp(1.0, overcast_minimum, overcast * overcast) *
				Math::lerp(1.0, 0.5 * overcast_minimum, heavy_fog);
	}
	if (source_dust || !dynamic_cloud_lighting) {
		moon_transmission *= direct_dust_transmission;
	}
	double lunar_energy = lunar_enabled ? moon_energy * brightness * Math::smoothstep(0.0, 0.33, double(moon_direction.y)) *
			lunar_illumination * night * moon_transmission : 0.0;
	const double night_storm = space ? 0.0 : night_storm_weight(weather->get_view()[StringName("rain")], elevation);
	const Ref<Resource> exposure_settings = get("exposure_settings");
	const Ref<Resource> night_settings = exposure_settings.is_valid() ? Ref<Resource>(exposure_settings->get("night_storm")) : Ref<Resource>();
	double night_storm_irradiance = 1.0;
	if (night_storm > 0.0 && night_settings.is_valid()) {
		lunar_energy *= Math::lerp(1.0, double(night_settings->get("moon_irradiance")), night_storm);
		night_storm_irradiance = Math::lerp(1.0, double(night_settings->get("sky_irradiance")), night_storm);
	}
	moon->set_param(Light3D::PARAM_ENERGY, lunar_energy);
	set_sky_parameter("night_storm_irradiance", night_storm_irradiance);
	auto *sheet = Object::cast_to<DirectionalLight3D>(get(editor ? "_preview_sheet_light" : "_lightning"));
	if (sheet && strikes) {
		const auto *lightning = Object::cast_to<DirectionalLight3D>(get("_lightning"));
		const Color sheet_color = editor && lightning ? lightning->get_color() : Color(get("_sheet_light_base_color"));
		sheet->set_color(sheet_color * Color(strikes->get("light_source_tint")));
		sheet->set_shadow(strikes->get("sheet_cast_shadows"));
		sheet->set_param(Light3D::PARAM_ENERGY, !full_strike && bool(strikes->get("light_source_enabled")) ? lightning_energy * flash : 0.0);
	}

	const double horizon_fog = apply_distance_fog(environment.ptr(), view, space, coverage, dust, elevation, daylight_dust,
			moonlit_dust, dust_fog_color_linear, dust_fog_weight, broken_bank_weight);
	set_sky_parameter("sun_direction", sun_direction);
	set_sky_parameter("moon_direction", moon_direction);
	set_sky_parameter("moon_phase", moon_phase);
	const Dictionary astronomy = get("_astronomy_state");
	set_sky_parameter("star_rotation", astronomy.get(StringName("star_rotation"), Basis()));
	set_sky_parameter("cloud_coverage", coverage);
	set_sky_parameter("atmospheric_fog_amount", view[StringName("fog_amount")]);
	const double daylight_transport = !space && active_cloud_mode == VOLUMETRIC && atmosphere ?
			double(view[StringName("daylight_cloud_transport")]) * Math::smoothstep(0.03, 0.35, elevation) : 0.0;
	set_sky_parameter("daylight_cloud_transport", daylight_transport);
	if (daylight_transport > 0.0) {
		set_sky_parameter("daylight_cloud_distant_sky", SkyCloudDaylightTransportNative::sample(elevation));
	}
	apply_radial_cloud_field();
	const bool wrap_cloud_offset = active_cloud_mode != DYNAMIC_2D;
	const double offset_x = get("_cloud_offset_x");
	const double offset_z = get("_cloud_offset_z");
	Vector2 cloud_offset(offset_x, offset_z);
	if (wrap_cloud_offset) {
		cloud_offset = Vector2(Math::fposmod(offset_x, CLOUD_OFFSET_PERIOD), Math::fposmod(offset_z, CLOUD_OFFSET_PERIOD));
	}
	const Ref<Resource> cloud_settings = get("cloud_settings");
	if (cloud_settings.is_valid()) {
		cloud_offset = cloud_settings->call("cloud_offset_at", get("_cloud_startup_offsets"), cloud_offset,
				absolute_hour() - double(get("_cloud_clock_origin")), wrap_cloud_offset);
	}
	set_sky_parameter("cloud_offset", cloud_offset);
	if (active_cloud_mode == DYNAMIC_2D) {
		set_sky_parameter("dynamic_2d_wisp_motion", get("_wisp_motion"));
	}
	set_sky_parameter("dust_density", dust);
	set_sky_parameter("daylight_dust_scattering_scale", Math::lerp(1.0, 1.68, daylight_dust));
	set_sky_parameter("lightning_flash", Math::min(flash, 1.0));
	set_sky_parameter("lightning_effect_tint", rgb(flash_tint));
	auto *camera = weather_camera();
	Vector3 flash_from_camera;
	Vector3 observer_position;
	if (camera) {
		const Vector3 origin = camera->get_global_position();
		observer_position = (origin - get_global_position()) * 0.001;
		if (flash > 0.0) {
			flash_from_camera = (Vector3(get("_flash_world_position")) - origin) * 0.001;
		}
	}
	set_sky_parameter("cloud_observer_position_km", observer_position);
	set_sky_parameter("lightning_direction", flash_from_camera.normalized());
	set_sky_parameter("lightning_position_km", flash_from_camera);
	if (modifiers) {
		TypedDictionary<DynamicSkyModifier, double> weights;
		weights.assign(weather->get_view_modifier_weights());
		modifiers->call("apply_outputs", get("time_of_day"), material, environment, sun, moon, weights);
	}
	apply_atmospheric_lighting(sun, moon, environment);
	if (editor) {
		apply_authored_volumetric_fog(camera, elevation);
	}
	apply_horizon_fog(environment.ptr(), horizon_fog);
	const double moonlit_sky = Math::max(moonlit_dust, 0.0);
	if (moonlit_sky > 0.0) {
		set_sky_parameter("moonlit_dust_fog_radiance", rgb(environment->get_fog_light_color().srgb_to_linear() * environment->get_fog_light_energy()));
	}
	set_sky_parameter("moonlit_dust_fog_weight", moonlit_sky);
	apply_rainbow(camera);
	Object *exposure = get("_exposure");
	if (editor && exposure && !camera) {
		exposure->call("update_exposure_bias", environment, dust, elevation, coverage, view[StringName("fog_amount")]);
	}
}

double SkyRigNative::daylight_dust_weight(double dust, double elevation) {
	const Ref<Resource> settings = effective_wind_fog_settings();
	const Dictionary view = get("_view_weather");
	if (!uses_source_dust(settings) || !bool(settings->get("calibrate_daylight_dust")) ||
			color_mode() != SKY_ATMOSPHERE || double(view[StringName("fog_density")]) <= 0.0) {
		return 0.0;
	}
	return Math::smoothstep(0.30, 0.70, dust) * Math::smoothstep(0.08, 0.32, elevation);
}

double SkyRigNative::moonlit_dust_weight(double dust, double sun_elevation) {
	const Ref<Resource> celestial = get("celestial_settings");
	if (dust <= 0.30 || sun_elevation >= -0.15 || (celestial.is_valid() && !bool(celestial->get("moon_light_enabled")))) {
		return 0.0;
	}
	const Ref<Resource> settings = effective_wind_fog_settings();
	const Dictionary view = get("_view_weather");
	if (!uses_source_dust(settings) || color_mode() != SKY_ATMOSPHERE || double(view[StringName("fog_density")]) <= 0.0) {
		return 0.0;
	}
	const double moon_elevation = get_moon_direction().y;
	const double phase = get_moon_phase();
	const double illumination = 0.5 * (1.0 - std::cos(Math::TAU * phase));
	// The source's scattering starts rapidly near the horizon and rises more slowly overhead.
	const double scatter = std::sqrt(Math::clamp(moon_elevation, 0.0, 1.0)) *
			Math::smoothstep(0.0, 0.18, moon_elevation) * illumination;
	const double response = Math::clamp((scatter - 0.72) / 0.206, -1.0, 1.0);
	const double night = 1.0 - Math::smoothstep(-0.38, -0.15, sun_elevation);
	return response * night * Math::smoothstep(0.30, 0.70, dust);
}

double SkyRigNative::apply_distance_fog(Environment *environment, const Dictionary &view, bool space, double coverage,
		double dust, double elevation, double daylight_dust, double moonlit_dust, Color dust_fog_color_linear,
		double dust_fog_weight, double broken_bank_weight) {
	const auto interior = active_interior_settings();
	const double indoor_density = interior.is_valid() ? Math::lerp(1.0, interior->get_fog_density_multiplier(), interior_weight) : 1.0;
	const double density = double(view[StringName("fog_density")]) * indoor_density;
	environment->set_fog_enabled(!space && density > 0.0);
	environment->set_fog_density(density);
	apply_weather_height_fog();
	double storm = 0.0;
	double blizzard = 0.0;
	const double fog_amount = view[StringName("fog_amount")];
	if (environment->is_fog_enabled()) {
		const double heavy_overcast = Math::smoothstep(0.85, 1.0, coverage) * (1.0 - dust);
		blizzard = Math::smoothstep(0.65, 1.0, fog_amount) * double(view[StringName("snow")]) * heavy_overcast;
		storm = Math::smoothstep(0.32, 0.65, fog_amount) * double(view[StringName("rain")]) * heavy_overcast * (1.0 - blizzard);
	}
	const double daylight = Math::smoothstep(-0.15, 0.27, elevation);
	const double overcast = Math::smoothstep(0.55, 1.0, coverage);
	const Color fog_daylight = Color(get("day_fog_color")).lerp(get("overcast_fog_color"), overcast);
	Color fog_color = Color(get("night_fog_color")).lerp(fog_daylight, daylight);
	const double dust_illumination = Math::lerp(0.16, 1.0, daylight);
	fog_color = fog_color.lerp(Color(get("dust_fog_color")) * dust_illumination, dust);
	const Ref<Resource> settings = effective_wind_fog_settings();
	if (uses_source_dust(settings)) {
		const double night_dust = Math::smoothstep(0.30, 0.70, dust) * (1.0 - daylight);
		if (night_dust > 0.0) {
			const Color linear = fog_color.srgb_to_linear();
			const Vector3 chroma = Vector3(1.048197, 0.970968, 1.145661) * linear.get_luminance() * (1.0 + 0.16 * moonlit_dust);
			fog_color = linear.lerp(Color(chroma.x, chroma.y, chroma.z, linear.a), night_dust).linear_to_srgb();
		}
	}
	const double storm_daylight = Math::smoothstep(-0.08, 0.32, elevation);
	const double storm_dimming = storm * storm_daylight;
	if (storm_dimming > 0.0) {
		const double alpha = fog_color.a;
		fog_color = (fog_color.srgb_to_linear() * Math::lerp(1.0, 0.62, storm_dimming)).linear_to_srgb();
		fog_color.a = alpha;
	}
	if (daylight_dust > 0.0) {
		const Color linear = fog_color.srgb_to_linear();
		const double irradiance = Math::lerp(0.52, 0.60, Math::smoothstep(0.34, 0.71, elevation));
		const Color daylight_fog = linear * Color(0.74605, 0.73285, 0.80466, 1.0) * irradiance;
		fog_color = linear.lerp(daylight_fog, daylight_dust).linear_to_srgb();
	}
	if (dust_fog_weight > 0.0) {
		const double alpha = fog_color.a;
		fog_color = fog_color.srgb_to_linear().lerp(dust_fog_color_linear, dust_fog_weight).linear_to_srgb();
		fog_color.a = alpha;
	}
	const Ref<Resource> look = get("look_settings");
	if (look.is_valid()) {
		fog_color = look->call("adjust_fog_color", fog_color, get("time_of_day"), elevation, coverage, fog_amount);
	}
	if (environment->is_fog_enabled() && broken_bank_weight > 0.0) {
		// Reduce diffuse light under the bank while retaining the authored optical depth.
		const double bank_daylight = broken_bank_weight * Math::smoothstep(0.025, 0.20, elevation);
		const double alpha = fog_color.a;
		fog_color = (fog_color.srgb_to_linear() * Math::lerp(1.0, 0.18, bank_daylight)).linear_to_srgb();
		fog_color.a = alpha;
	}
	environment->set_fog_light_color(fog_color);
	const double weather_veil = (1.0 - std::exp(-density * 125.0)) * 0.93;
	double sky_affect = Math::max(weather_veil, dust * 0.91);
	const double daytime_veil = dust_fog_weight * Math::smoothstep(-0.12, 0.015, elevation);
	sky_affect = Math::lerp(sky_affect, 1.0, Math::max(daylight_dust, daytime_veil));
	environment->set_fog_sky_affect(Math::lerp(sky_affect, Math::max(sky_affect, 0.76), blizzard));
	double aerial_mix = Math::lerp(0.58, 0.06, Math::smoothstep(0.003, 0.016, density));
	aerial_mix = Math::lerp(aerial_mix, Math::min(aerial_mix, 0.28), storm);
	aerial_mix = Math::lerp(aerial_mix, Math::min(aerial_mix, 0.12), blizzard);
	environment->set_fog_aerial_perspective(color_mode() == SKY_ATMOSPHERE ? (1.0 - dust) * aerial_mix : 0.0);

	double strength = Math::lerp(0.83, 0.94, storm_daylight) * storm + 0.90 * blizzard;
	strength = Math::lerp(strength, 0.94, daylight_dust);
	if (strength > 0.0) {
		Vector2 limits = Vector2(0.13, 0.54).lerp(Vector2(0.19, 0.58), storm_dimming);
		if (daylight_dust > 0.0) {
			limits = limits.lerp(Vector2(-0.025, 0.030), daylight_dust);
		}
		set_sky_parameter("horizon_fog_direction_y_range", limits);
	}
	return strength;
}

void SkyRigNative::apply_horizon_fog(Environment *environment, double strength) {
	const bool active = strength > 0.0 && environment->is_fog_enabled() && environment->get_fog_density() > 0.0;
	if (active) {
		Color radiance = environment->get_fog_light_color().srgb_to_linear() * environment->get_fog_light_energy();
		radiance /= Math::max(environment->get_bg_energy_multiplier(), 0.001f);
		set_sky_parameter("horizon_fog_radiance", rgb(radiance));
	}
	set_sky_parameter("horizon_fog_strength", active ? strength : 0.0);
}

} // namespace dynamic_sky

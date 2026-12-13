#include "rendering_helpers.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/texture3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/packed_vector4_array.hpp>

namespace dynamic_sky {

namespace {

constexpr const char *BLIT_MATERIAL = "res://addons/dynamic_sky/rendering/cloud_shadows/cloud_shadow_material.tres";
constexpr const char *STATIC_FIELD = "res://addons/dynamic_sky/rendering/cloud_modes/dynamic_2d_cloud_map.png";
constexpr const char *STOCK_DENSITY = "res://addons/dynamic_sky/rendering/cloud_modes/dynamic_2d_cloud_density.png";
constexpr const char *STOCK_FIELDS = "res://addons/dynamic_sky/rendering/cloud_modes/dynamic_2d_cloud_fields.png";
constexpr const char *DRAWABLE_TEXTURE = "DrawableTexture2D";
constexpr const char *PROJECTOR_SIZE = "directional_projector_size";
constexpr double METERS_TO_KILOMETERS = 0.001;
constexpr double MIN_SUN_ELEVATION = 0.035;
constexpr double IMMEDIATE_ROTATION_COSINE = 0.995;
constexpr int MAX_RADIAL_CLOUD_CELLS = 8;
enum CloudMode { VOLUMETRIC = 0, STATIC = 1, DYNAMIC_2D = 3 };

Variant read_parameter(const Ref<ShaderMaterial> &p_material, const StringName &p_name) {
	const Variant value = p_material->get_shader_parameter(p_name);
	return value.get_type() == Variant::NIL ?
			RenderingServer::get_singleton()->shader_get_parameter_default(p_material->get_shader()->get_rid(), p_name) : value;
}

void copy_shader_parameters(SkyParameters &r_values, const Ref<ShaderMaterial> &p_material, std::initializer_list<const char *> p_keys) {
	for (const char *entry : p_keys) {
		const StringName parameter(entry);
		r_values[parameter] = read_parameter(p_material, parameter);
	}
}

RenderingServer::LightParam projector_size_parameter() {
	return RenderingServer::LightParam(ClassDB::class_get_integer_constant("RenderingServer", "LIGHT_PARAM_DIRECTIONAL_PROJECTOR_SIZE"));
}

Vector3 projector_center(const Vector3 &p_origin, const Vector3 &p_observer, const Basis &p_basis, double p_texel) {
	const Vector3 offset = p_observer - p_origin;
	const Vector3 right = p_basis.get_column(0);
	const Vector3 up = p_basis.get_column(1);
	return p_origin + right * Math::snapped(offset.dot(right), p_texel) + up * Math::snapped(offset.dot(up), p_texel);
}

} // namespace

DynamicSkyCloudShadowSettings::DynamicSkyCloudShadowSettings() {
	set_local_to_scene(true);
}

void DynamicSkyCloudShadowSettings::_bind_methods() {
#define BIND_CLOUD_SHADOW_SETTING(m_type, m_name, m_hint, m_hint_string) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &DynamicSkyCloudShadowSettings::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &DynamicSkyCloudShadowSettings::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_string), "set_" #m_name, "get_" #m_name)

	BIND_CLOUD_SHADOW_SETTING(BOOL, enabled, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_SHADOW_SETTING(FLOAT, map_size_meters, PROPERTY_HINT_RANGE, "250,20000,50,suffix:m");
	BIND_CLOUD_SHADOW_SETTING(INT, resolution, PROPERTY_HINT_RANGE, "64,512,32");
	BIND_CLOUD_SHADOW_SETTING(FLOAT, updates_per_second, PROPERTY_HINT_RANGE, "1,30,1,suffix:Hz");
	BIND_CLOUD_SHADOW_SETTING(INT, samples_per_ray, PROPERTY_HINT_RANGE, "4,24,1");
	BIND_CLOUD_SHADOW_SETTING(FLOAT, shadow_strength, PROPERTY_HINT_RANGE, "0,1,0.01");

#undef BIND_CLOUD_SHADOW_SETTING
}

void DynamicSkyCloudShadows::_bind_methods() {
#define BIND_CLOUD_SHADOW_PROPERTY(m_type, m_name, m_hint, m_hint_string) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &DynamicSkyCloudShadows::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &DynamicSkyCloudShadows::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_string), "set_" #m_name, "get_" #m_name)

	BIND_CLOUD_SHADOW_PROPERTY(BOOL, enabled, PROPERTY_HINT_NONE, "");
	BIND_CLOUD_SHADOW_PROPERTY(FLOAT, map_size_meters, PROPERTY_HINT_RANGE, "250,20000,50,suffix:m");
	BIND_CLOUD_SHADOW_PROPERTY(INT, resolution, PROPERTY_HINT_RANGE, "64,512,32");
	BIND_CLOUD_SHADOW_PROPERTY(FLOAT, updates_per_second, PROPERTY_HINT_RANGE, "1,30,1,suffix:Hz");
	BIND_CLOUD_SHADOW_PROPERTY(INT, samples_per_ray, PROPERTY_HINT_RANGE, "4,24,1");
	BIND_CLOUD_SHADOW_PROPERTY(FLOAT, shadow_strength, PROPERTY_HINT_RANGE, "0,1,0.01");

#undef BIND_CLOUD_SHADOW_PROPERTY

	ClassDB::bind_method(D_METHOD("request_refresh"), &DynamicSkyCloudShadows::request_refresh);
	ClassDB::bind_method(D_METHOD("apply_sky", "sun", "sky_material", "rig_origin", "camera", "delta"), &DynamicSkyCloudShadows::apply_sky);
	ClassDB::bind_method(D_METHOD("clear_editor_projection"), &DynamicSkyCloudShadows::clear_editor_projection);
}

void DynamicSkyCloudShadows::_ready() {
	native_support = supports_projector();
}

void DynamicSkyCloudShadows::_exit_tree() {
	release_projector();
}

void DynamicSkyCloudShadows::set_enabled(bool p_enabled) {
	enabled = p_enabled;
	if (!enabled) {
		release_projector();
	}
	if (is_inside_tree() && Engine::get_singleton()->is_editor_hint()) {
		update_configuration_warnings();
	}
}

PackedStringArray DynamicSkyCloudShadows::_get_configuration_warnings() const {
	PackedStringArray warnings;
	if (enabled && !supports_projector()) {
		warnings.append("Cloud Shadows requires Forward+ and a Godot build with directional projectors.");
	}
	return warnings;
}

void DynamicSkyCloudShadows::request_refresh() {
	elapsed = Math::max(elapsed, 1.0 / Math::max(updates_per_second, 1.0));
}

bool DynamicSkyCloudShadows::apply_sky(DirectionalLight3D *p_sun, const Ref<ShaderMaterial> &p_material,
		const Vector3 &p_origin, Camera3D *p_camera, double p_delta) {
	const bool editor = Engine::get_singleton()->is_editor_hint();
	if (!enabled || !native_support || !p_sun || !p_sun->is_inside_tree() ||
			p_material.is_null() || p_material->get_shader().is_null()) {
		release_projector();
		return false;
	}
	if (editor && (!p_sun->get_base().is_valid() || !p_sun->get_instance().is_valid())) {
		release_projector();
		return false;
	}

	const Basis basis = p_sun->get_global_basis().orthonormalized();
	const Vector3 sunlight = basis.get_column(2);
	const Variant mode_value = p_material->get_shader_parameter("cloud_mode");
	const int mode = mode_value.get_type() == Variant::NIL ? VOLUMETRIC : int(mode_value);
	const Variant celestial_mode = p_material->get_shader_parameter("celestial_mode");
	const double strength = shadow_strength;
	if (sunlight.y <= MIN_SUN_ELEVATION || strength <= 0.0 || int(celestial_mode) == 1 ||
			(mode != VOLUMETRIC && mode != STATIC && mode != DYNAMIC_2D) || (editor && mode != DYNAMIC_2D)) {
		release_projector();
		return false;
	}

	const Variant coverage = read_parameter(p_material, "cloud_coverage");
	int radial_count = 0;
	PackedVector4Array radial_cells;
	PackedVector4Array radial_values;
	bool radial_can_add = false;
	if (mode == VOLUMETRIC) {
		const Variant count = p_material->get_shader_parameter("radial_cloud_cell_count");
		const Variant geometry = p_material->get_shader_parameter("radial_cloud_cells");
		const Variant values = p_material->get_shader_parameter("radial_cloud_cell_values");
		if (count.get_type() == Variant::INT && int(count) > 0 &&
				geometry.get_type() == Variant::PACKED_VECTOR4_ARRAY && values.get_type() == Variant::PACKED_VECTOR4_ARRAY) {
			radial_cells = geometry;
			radial_values = values;
			radial_count = Math::min(Math::clamp(int(count), 0, MAX_RADIAL_CLOUD_CELLS),
				int(Math::min(radial_cells.size(), radial_values.size())));
			for (int index = 0; index < radial_count; ++index) {
				if (radial_cells[index].z > 0.0 && radial_values[index].x > 0.0 && radial_values[index].y > 0.0) {
					radial_can_add = true;
					break;
				}
			}
		}
	}
	const Ref<Texture3D> noise = p_material->get_shader_parameter("cloud_noise");
	const Ref<Texture2D> weather = p_material->get_shader_parameter("cloud_weather");
	const Ref<Texture3D> formation = p_material->get_shader_parameter("cloud_formation");
	const Ref<Texture3D> erosion = p_material->get_shader_parameter("cloud_erosion_volume");
	const Ref<Texture2D> profile = p_material->get_shader_parameter("cloud_profile");
	const Ref<Texture2D> sheet = p_material->get_shader_parameter("dynamic_2d_cloud_map");
	if (coverage.get_type() == Variant::NIL || (double(coverage) <= 0.0 && !radial_can_add) ||
			(mode == VOLUMETRIC && (noise.is_null() || weather.is_null() || formation.is_null() || erosion.is_null() || profile.is_null())) ||
			(mode != VOLUMETRIC && sheet.is_null())) {
		release_projector();
		return false;
	}

	const int pixels = Math::clamp(resolution, 64, 512);
	const double size = Math::clamp(map_size_meters, 250.0, 20000.0);
	const Vector3 observer = p_camera && p_camera->is_inside_tree() ? p_camera->get_global_position() : p_origin;
	const Vector3 center = projector_center(p_origin, observer, basis, size / pixels);
	const bool needs_texture = texture.is_null() || texture->get_width() != pixels;
	const bool changing_sun = sun_id != ObjectID(p_sun->get_instance_id());
	const bool refresh = needs_texture || changing_sun || (!editor && p_sun->get_projector() != texture) ||
			mode != drawn_mode || drawn_size != size || radial_count != drawn_radial_count ||
			sunlight.dot(drawn_basis.get_column(2)) < IMMEDIATE_ROTATION_COSINE ||
			basis.get_column(0).dot(drawn_basis.get_column(0)) < IMMEDIATE_ROTATION_COSINE ||
			center.distance_squared_to(drawn_center) > size * size * 0.0625;
	elapsed += Math::max(p_delta, 0.0);
	const double interval = 1.0 / Math::clamp(updates_per_second, 1.0, 30.0);
	if (!refresh && elapsed < interval) {
		if (editor) {
			apply_editor_projection(p_sun, basis, drawn_center, drawn_size);
		}
		return true;
	}
	elapsed = refresh ? 0.0 : Math::fposmod(elapsed, interval);

	if (!prepare_blit_material()) {
		release_projector();
		return false;
	}
	if (changing_sun) {
		release_projector();
		sun_id = ObjectID(p_sun->get_instance_id());
		editor_projection = editor;
		if (!editor) {
			previous_texture = p_sun->get_projector();
			previous_size = p_sun->get(PROJECTOR_SIZE);
			previous_position = p_sun->get_position();
		}
	}
	if (needs_texture) {
		texture = ClassDB::instantiate(DRAWABLE_TEXTURE);
		if (texture.is_null()) {
			release_projector();
			return false;
		}
		const int format = ClassDB::class_get_integer_constant(DRAWABLE_TEXTURE, "DRAWABLE_FORMAT_RGBA8");
		texture->call("setup", pixels, pixels, format, Color(1, 1, 1), false);
	}

	SkyParameters parameters;
	parameters[StringName("projector_center_km")] = (center - p_origin) * METERS_TO_KILOMETERS;
	parameters[StringName("projector_right")] = basis.get_column(0);
	parameters[StringName("projector_up")] = basis.get_column(1);
	parameters[StringName("sun_direction")] = sunlight;
	parameters[StringName("projector_size_km")] = size * METERS_TO_KILOMETERS;
	parameters[StringName("shadow_strength")] = Math::clamp(strength, 0.0, 1.0);
	parameters[StringName("cloud_coverage")] = coverage;
	parameters[StringName("shadow_cloud_mode")] = mode;
	parameters[StringName("radial_cloud_cell_count")] = radial_count;
	switch (mode) {
		case VOLUMETRIC: {
			if (radial_count > 0) {
				parameters[StringName("radial_cloud_cells")] = radial_cells;
				parameters[StringName("radial_cloud_cell_values")] = radial_values;
			}
			parameters[StringName("samples_per_ray")] = Math::clamp(samples_per_ray, 4, 24);
			parameters[StringName("cloud_noise")] = noise;
			parameters[StringName("cloud_weather")] = weather;
			parameters[StringName("cloud_formation")] = formation;
			parameters[StringName("cloud_erosion_volume")] = erosion;
			parameters[StringName("cloud_profile")] = profile;
			copy_shader_parameters(parameters, p_material, { "cloud_offset", "cloud_base_km", "cloud_thickness_km",
				"cloud_extinction", "low_cloud_scale", "cloud_formation_texture_scale", "cloud_formation_phase",
				"cloud_formation_z_shift", "cloud_erosion_scale", "cloud_erosion_intensity", "cloud_high_frequency_amount",
				"cloud_macro_variation", "cloud_macro_scale", "cloud_clear_base_variation", "cloud_overcast_base_variation" });
		} break;
		case STATIC: {
			const String path = sheet->get_path();
			const Ref<Texture2D> field = path == STOCK_DENSITY || path == STOCK_FIELDS ?
					Ref<Texture2D>(ResourceLoader::get_singleton()->load(STATIC_FIELD, "Texture2D")) : sheet;
			parameters[StringName("dynamic_2d_cloud_map")] = field;
			parameters[StringName("dynamic_2d_packed_density")] = false;
			copy_shader_parameters(parameters, p_material, { "static_cloud_altitude_km", "static_cloud_scale",
				"static_cloud_yaw_degrees", "static_cloud_opacity" });
		} break;
		case DYNAMIC_2D: {
			parameters[StringName("dynamic_2d_cloud_map")] = sheet;
			copy_shader_parameters(parameters, p_material, { "cloud_offset", "dynamic_2d_base_km", "dynamic_2d_scale",
				"dynamic_2d_pattern_phase", "dynamic_2d_opacity", "dynamic_2d_lower_edge_softness",
				"dynamic_2d_density_gain", "dynamic_2d_packed_density" });
		} break;
	}

	bool redraw = refresh;
	const Array keys = parameters.keys();
	for (int index = 0; index < keys.size(); ++index) {
		const StringName parameter = keys[index];
		if (blit_material->get_shader_parameter(parameter) != parameters[parameter]) {
			blit_material->set_shader_parameter(parameter, parameters[parameter]);
			redraw = true;
		}
	}
	if (redraw) {
		texture->call("blit_rect", Rect2i(0, 0, pixels, pixels), Variant(), Color(1, 1, 1), 0, blit_material);
		drawn_basis = basis;
		drawn_center = center;
		drawn_size = size;
		drawn_mode = mode;
		drawn_radial_count = radial_count;
		if (!editor) {
			p_sun->set_global_position(center);
			p_sun->set(PROJECTOR_SIZE, size);
			if (p_sun->get_projector() != texture) {
				p_sun->set_projector(texture);
			}
		}
	}
	if (editor) {
		apply_editor_projection(p_sun, basis, drawn_center, drawn_size);
	}
	return true;
}

void DynamicSkyCloudShadows::clear_editor_projection() {
	if (editor_projection) {
		release_projector();
	}
}

void DynamicSkyCloudShadows::apply_editor_projection(DirectionalLight3D *p_sun, const Basis &p_basis, const Vector3 &p_center, double p_size) {
	// Override renderer RIDs without serializing the temporary projector in the edited scene.
	RenderingServer *renderer = RenderingServer::get_singleton();
	renderer->light_set_projector(p_sun->get_base(), texture->get_rid());
	renderer->light_set_param(p_sun->get_base(), projector_size_parameter(), p_size);
	renderer->instance_set_transform(p_sun->get_instance(), Transform3D(p_basis, p_center));
}

bool DynamicSkyCloudShadows::supports_projector() {
	RenderingServer *renderer = RenderingServer::get_singleton();
	if (!renderer || renderer->get_current_rendering_method() != StringName("forward_plus") ||
			!renderer->get_rendering_device() || !ClassDB::class_exists(DRAWABLE_TEXTURE)) {
		return false;
	}
	const TypedArray<Dictionary> properties = ClassDB::class_get_property_list("DirectionalLight3D", true);
	for (int index = 0; index < properties.size(); ++index) {
		const Dictionary property = properties[index];
		if (StringName(property.get("name", StringName())) == StringName(PROJECTOR_SIZE)) {
			return true;
		}
	}
	return false;
}

bool DynamicSkyCloudShadows::prepare_blit_material() {
	if (blit_material.is_null()) {
		const Ref<ShaderMaterial> authored = ResourceLoader::get_singleton()->load(BLIT_MATERIAL, "ShaderMaterial");
		if (authored.is_null() || authored->get_shader().is_null()) {
			return false;
		}
		blit_material = authored->duplicate();
	}
	return blit_material.is_valid();
}

void DynamicSkyCloudShadows::release_projector() {
	DirectionalLight3D *sun = Object::cast_to<DirectionalLight3D>(ObjectDB::get_instance(sun_id));
	if (sun) {
		if (editor_projection) {
			const Ref<Texture2D> authored = sun->get_projector();
			RenderingServer *renderer = RenderingServer::get_singleton();
			if (sun->get_base().is_valid()) {
				renderer->light_set_projector(sun->get_base(), authored.is_valid() ? authored->get_rid() : RID());
				renderer->light_set_param(sun->get_base(), projector_size_parameter(), sun->get(PROJECTOR_SIZE));
			}
			if (sun->get_instance().is_valid() && sun->is_inside_tree()) {
				renderer->instance_set_transform(sun->get_instance(), sun->get_global_transform());
			}
		} else if (texture.is_valid() && sun->get_projector() == texture) {
			sun->set_projector(previous_texture);
			sun->set(PROJECTOR_SIZE, previous_size);
			sun->set_position(previous_position);
		}
	}
	editor_projection = false;
	sun_id = ObjectID();
	previous_texture.unref();
}

} // namespace dynamic_sky

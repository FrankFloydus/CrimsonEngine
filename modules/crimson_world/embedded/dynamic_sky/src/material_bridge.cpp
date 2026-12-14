#include "material_bridge.hpp"
#include "weather_resources.hpp"

#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/templates/hash_map.hpp>

#include <algorithm>
#include <cmath>

namespace dynamic_sky {
namespace {

const char *CATALOG = "res://addons/dynamic_sky/surfaces/deposits/deposit_catalog.tres";
const char *PARAMETERS = "_dynamic_sky_native_parameters";
const char *WIND_HEIGHT_PROFILES = "res://vegetation/_shared/wind_height_weights/profiles.tres";
const char *WIND_HEIGHT_OVERRIDE = "_dynamic_sky_foliage_height_weights";
const char *MODEL_ROOT_SETTING = "dread/creation_kit/model_root";
const char *FOLIAGE_LIGHTING = "_crimson_foliage_soft_lighting";

bool has_foliage_lighting(const Ref<Material> &p_source) {
	if (!p_source->has_meta(FOLIAGE_LIGHTING)) {
		return false;
	}
	const Variant settings = p_source->get_meta(FOLIAGE_LIGHTING);
	if (settings.get_type() != Variant::DICTIONARY || Dictionary(settings).is_empty()) {
		return false;
	}
	static const int alpha_scissor = ClassDB::class_get_integer_constant("BaseMaterial3D", "TRANSPARENCY_ALPHA_SCISSOR");
	return int(p_source->get("transparency")) == alpha_scissor;
}

float foliage_lighting_value(const Dictionary &p_settings, const char *p_name, float p_default, float p_maximum) {
	const Variant value = p_settings.get(p_name, p_default);
	if (value.get_type() != Variant::FLOAT && value.get_type() != Variant::INT) {
		return p_default;
	}
	const double number = value;
	return std::isfinite(number) ? float(std::clamp(number, 0.0, double(p_maximum))) : p_default;
}


Ref<Resource> wind_height_profiles;

Ref<Texture2D> get_wind_profile(const Dictionary &p_profiles, const String &p_key) {
	Ref<Texture2D> profile = p_profiles.get(p_key, Variant());
	if (profile.is_null() && p_key.contains("-")) {
		profile = p_profiles.get(p_key.replace("-", "_"), Variant());
	}
	if (profile.is_null() && p_key.contains("_")) {
		profile = p_profiles.get(p_key.replace("_", "-"), Variant());
	}
	return profile;
}

Ref<Texture2D> get_wind_height_weights(const Ref<Material> &p_source) {
	if (p_source->has_meta(WIND_HEIGHT_OVERRIDE)) {
		const Ref<Texture2D> assigned = p_source->get_meta(WIND_HEIGHT_OVERRIDE);
		if (assigned.is_valid()) {
			return assigned;
		}
	}
	if (bool(p_source->get_meta("_dynamic_sky_foliage_vertex_weights", false))) {
		return Ref<Texture2D>();
	}

	// Imported mesh surfaces keep their original, stable path even when painted into a MultiMesh.
	const String path = p_source->get_path().get_slice("::", 0).simplify_path();
	const String extension = path.get_extension().to_lower();
	if (extension != "gltf" && extension != "glb") {
		return Ref<Texture2D>();
	}
	const String legacy_root = "res://vegetation/";
	const String configured = ProjectSettings::get_singleton()->get_setting(MODEL_ROOT_SETTING, "res://models");
	const String root = configured.strip_edges().simplify_path();
	const bool valid_root = root.begins_with("res://") && root != "res://.." && !root.begins_with("res://../");
	const String model_root = (valid_root ? root : String("res://models")).path_join("vegetation/");
	const bool in_model_root = path.begins_with(model_root.path_join("plants/")) || path.begins_with(model_root.path_join("trees/"));
	if (!in_model_root && !path.begins_with(legacy_root)) {
		return Ref<Texture2D>();
	}
	const PackedStringArray parts = path.trim_prefix(in_model_root ? model_root : legacy_root).split("/", false);
	const int category_index = in_model_root ? 0 : 1;
	if (parts.size() != category_index + 3 || (parts[category_index] != "trees" && parts[category_index] != "plants")) {
		return Ref<Texture2D>();
	}
	if (wind_height_profiles.is_null()) {
		ResourceLoader *loader = ResourceLoader::get_singleton();
		if (!loader->exists(WIND_HEIGHT_PROFILES)) {
			return Ref<Texture2D>();
		}
		wind_height_profiles = loader->load(WIND_HEIGHT_PROFILES);
	}
	if (wind_height_profiles.is_null()) {
		return Ref<Texture2D>();
	}

	const Dictionary profiles = wind_height_profiles->get_meta("profiles", Dictionary());
	const String category = parts[category_index];
	const String family = parts[category_index + 1];
	const String species = category.path_join(family);
	const String specimen = species.path_join(parts[category_index + 2].get_basename());
	const Ref<Texture2D> specimen_weights = get_wind_profile(profiles, specimen);
	if (specimen_weights.is_valid()) {
		return specimen_weights;
	}
	const Ref<Texture2D> species_weights = get_wind_profile(profiles, species);
	if (species_weights.is_valid()) {
		return species_weights;
	}
	const String group = category == "trees" && family.contains("palm") ? String("palms") : category;
	return Ref<Texture2D>(profiles.get(group, Variant()));
}

// The current shader generator supplies the PBR material's original passes and parameters.
// These additional blocks operate on the generated shader's vertex and fragment values.
const char *FOLIAGE_WIND_DECLARATIONS = R"glsl(
instance uniform vec3 dynamic_sky_material_wind_velocity : instance_index(13) = vec3(0.0);
instance uniform int dynamic_sky_material_tree_wind : instance_index(14) = 0;
uniform vec4 dynamic_sky_material_foliage;
uniform float dynamic_sky_material_foliage_speed = 1.0;
uniform sampler2D dynamic_sky_material_wind_height_weights : filter_linear, repeat_disable;
uniform bool dynamic_sky_material_has_wind_height_weights = false;
uniform vec3 dynamic_sky_material_wind_height_channels = vec3(0.0);
uniform float dynamic_sky_material_palm_trunk_end = 0.0;

float dynamic_sky_plant_height(float y, vec4 settings) {
	return clamp((y - settings.x) / max(abs(settings.y), 0.01) * sign(settings.y), 0.0, 1.0);
}

vec3 dynamic_sky_plant_height_weights(float height) {
	return clamp(textureLod(dynamic_sky_material_wind_height_weights, vec2(height, 0.5), 0.0).rgb,
		vec3(0.0), vec3(1.0));
}

float dynamic_sky_authored_trunk_weight(float y, float plant_height) {
	// The trunk channel uses the length of the trunk itself. The crown and fruit
	// use the same end weight as the uppermost trunk vertices.
	if (dynamic_sky_material_tree_wind == 4) {
		return dynamic_sky_plant_height_weights(1.0).z;
	}
	float height = plant_height;
	if (dynamic_sky_material_palm_trunk_end > dynamic_sky_material_foliage.x) {
		height = clamp((y - dynamic_sky_material_foliage.x) /
			max(dynamic_sky_material_palm_trunk_end - dynamic_sky_material_foliage.x, 0.01), 0.0, 1.0);
	}
	return dynamic_sky_plant_height_weights(height).z * step(0.0001, height);
}
)glsl";
const char *FOLIAGE_WIND_VERTEX = R"glsl(
	if (dynamic_sky_material_tree_wind != 1) {
		float foliage_time = TIME * dynamic_sky_material_foliage_speed;
#ifdef DYNAMIC_SKY_WIND_AUTHORED_WEIGHTS
		vec3 weights = CUSTOM0.xyz;
		if (dynamic_sky_material_has_wind_height_weights && dot(dynamic_sky_material_wind_height_channels, vec3(1.0)) > 0.0) {
			float height = dynamic_sky_plant_height(VERTEX.y, dynamic_sky_material_foliage);
			weights.xy *= mix(vec2(1.0), dynamic_sky_plant_height_weights(height).xy,
				dynamic_sky_material_wind_height_channels.xy);
			if (dynamic_sky_material_wind_height_channels.z > 0.5 && (dynamic_sky_material_tree_wind == 3 || dynamic_sky_material_tree_wind == 4)) {
				weights.z = dynamic_sky_authored_trunk_weight(VERTEX.y, height);
			}
		}
		VERTEX = dynamic_sky_bend_palm(VERTEX, MODEL_MATRIX, foliage_time, weights,
			dynamic_sky_material_wind_velocity, dynamic_sky_material_foliage, INSTANCE_CUSTOM, INSTANCE_ID);
#else
		float normalized_height = dynamic_sky_plant_height(VERTEX.y, dynamic_sky_material_foliage);
		vec3 height_weights = vec3(1.0);
		if (dynamic_sky_material_has_wind_height_weights) {
			height_weights = dynamic_sky_plant_height_weights(normalized_height);
		}
		if (dynamic_sky_material_tree_wind == 3 || dynamic_sky_material_tree_wind == 4) {
			float trunk_weight = dynamic_sky_material_has_wind_height_weights ? height_weights.z : smoothstep(0.0, 0.8, normalized_height);
			trunk_weight *= step(0.0001, normalized_height);
			vec3 palm_weights = vec3(0.0, 0.0, trunk_weight);
			if (dynamic_sky_material_tree_wind == 4) {
				palm_weights.xy = dynamic_sky_catalogue_crown_weights(VERTEX, dynamic_sky_material_foliage.y) * height_weights.xy;
				palm_weights.z = 1.0;
			}
			if (dynamic_sky_material_wind_height_channels.z > 0.5) {
				palm_weights.z = dynamic_sky_authored_trunk_weight(VERTEX.y, normalized_height);
			}
			VERTEX = dynamic_sky_bend_palm(VERTEX, MODEL_MATRIX, foliage_time, palm_weights,
				dynamic_sky_material_wind_velocity, dynamic_sky_material_foliage, INSTANCE_CUSTOM, INSTANCE_ID);
		} else if (dynamic_sky_material_tree_wind == 2) {
			vec2 crown_weights = dynamic_sky_catalogue_crown_weights(VERTEX, dynamic_sky_material_foliage.y) * height_weights.xy;
			float crown_time = dynamic_sky_seeded_foliage_time(MODEL_MATRIX, foliage_time, INSTANCE_CUSTOM, INSTANCE_ID);
			VERTEX = dynamic_sky_bend_weighted_foliage(VERTEX, MODEL_MATRIX, crown_time, crown_weights,
				dynamic_sky_material_wind_velocity, dynamic_sky_material_foliage);
		} else if (dynamic_sky_material_tree_wind == 0) {
			bool from_default = dot(dynamic_sky_material_wind_height_channels, vec3(1.0)) == 0.0;
			float stem_height_weight = dynamic_sky_material_has_wind_height_weights && (from_default || dynamic_sky_material_wind_height_channels.x > 0.5) ? height_weights.x : -1.0;
			float flutter_mask = dynamic_sky_material_wind_height_channels.y > 0.5 ? height_weights.y : 1.0;
			VERTEX = dynamic_sky_bend_foliage_with_height_weight(VERTEX, MODEL_MATRIX, foliage_time, flutter_mask,
				dynamic_sky_material_wind_velocity, dynamic_sky_material_foliage, stem_height_weight, INSTANCE_CUSTOM, INSTANCE_ID);
		}
#endif
	}
)glsl";
const char *AUTHORED_SNOW_VERTEX = R"glsl(
	authored_snow_world_offset = mat3(MODEL_MATRIX) * VERTEX;
	authored_snow_object_metres = VERTEX * vec3(length(MODEL_MATRIX[0].xyz),
		length(MODEL_MATRIX[1].xyz), length(MODEL_MATRIX[2].xyz));
)glsl";
const char *AUTHORED_SNOW_FRAGMENT = R"glsl(
	apply_authored_snow_projection(ds_deposit_normal, mat3(VIEW_MATRIX), COLOR.a,
		ALBEDO, NORMAL, ROUGHNESS, METALLIC, SPECULAR);
)glsl";
const char *DEPOSIT_FRAGMENT = R"glsl(
	if (any(notEqual(dynamic_sky_material_style_tint, vec3(1.0)))
			|| any(notEqual(dynamic_sky_material_style_pbr, vec4(0.0, 0.0, 0.0, 1.0)))) {
		dynamic_sky_apply_time_style(ALBEDO, ROUGHNESS, METALLIC, SPECULAR, EMISSION);
	}
	if (dynamic_sky_weather_enabled@SNOW_CONDITION@) {
		vec3 ds_deposit_position = (INV_VIEW_MATRIX * vec4(VERTEX, 1.0)).xyz;
		vec4 ds_deposit_weather = dynamic_sky_radial_weather_at(ds_deposit_position, dynamic_sky_weather);
		if (any(greaterThan(ds_deposit_weather.xyz, vec3(0.0)))@SNOW_CONDITION@) {
			vec3 ds_deposit_normal = normalize(mat3(INV_VIEW_MATRIX) * NORMAL);
			@NORMAL_INPUT@
			@SNOW_FRAGMENT@
			@STACK_FRAGMENT@
			APPLY_DYNAMIC_SKY_DEPOSITS(ds_deposit_position, ds_deposit_normal, ds_deposit_weather);
			@NORMAL_OUTPUT@
		}
	}
)glsl";
const char *NORMAL_MAP_INPUT = R"glsl(
			vec3 ds_base_normal = NORMAL;
			vec2 ds_map_xy = NORMAL_MAP.xy * 2.0 - 1.0;
			float ds_map_z = sqrt(max(0.0, 1.0 - dot(ds_map_xy, ds_map_xy)));
			vec3 ds_native_normal = normalize(mix(
				ds_base_normal, TANGENT * ds_map_xy.x + BINORMAL * ds_map_xy.y + ds_base_normal * ds_map_z, NORMAL_MAP_DEPTH
			));
			NORMAL = ds_native_normal;
)glsl";
const char *NORMAL_MAP_OUTPUT = R"glsl(
			if (all(equal(NORMAL, ds_native_normal))) {
				NORMAL = ds_base_normal;
			} else {
				mat3 ds_base_frame = mat3(TANGENT, BINORMAL, ds_base_normal);
				vec3 ds_deposit_map = vec3(0.0, 0.0, -1.0);
				if (abs(determinant(ds_base_frame)) > 0.00001) {
					ds_deposit_map = normalize(inverse(ds_base_frame) * NORMAL);
				}
				if (ds_deposit_map.z >= 0.0) {
					NORMAL = ds_base_normal;
					NORMAL_MAP = vec3(ds_deposit_map.xy * 0.5 + 0.5, 1.0);
					NORMAL_MAP_DEPTH = 1.0;
				} else {
					NORMAL_MAP_DEPTH = 0.0;
				}
			}
)glsl";

HashMap<Vector3i, ObjectID> cached_shaders;

bool writes_normal_map(const String &p_code) {
	constexpr int target_length = 10;
	for (int64_t start = p_code.find("NORMAL_MAP"); start >= 0; start = p_code.find("NORMAL_MAP", start + target_length)) {
		int64_t end = start + target_length;
		while (end < p_code.length() && (p_code[end] == ' ' || p_code[end] == '\t' || p_code[end] == '\n' || p_code[end] == '\r')) {
			++end;
		}
		if (end < p_code.length() && p_code[end] == '=') {
			return true;
		}
	}
	return false;
}

Ref<Shader> get_weather_shader(const Ref<Material> &p_source, RID p_shader, bool p_wind, bool p_snow, bool p_foliage_lighting) {
	const uint64_t id = p_shader.get_id();
	const bool stack = p_source->has_meta("_dread_stack_inputs");
	const bool authored_weights = p_wind && bool(p_source->get_meta("_dynamic_sky_foliage_vertex_weights", false));
	const Vector3i key(int32_t(id), int32_t(id >> 32),
			int(p_wind) | (int(p_snow) << 1) | (int(authored_weights) << 2) | (int(p_foliage_lighting) << 3) | (int(stack) << 4));
	if (cached_shaders.has(key)) {
		if (auto *shader = Object::cast_to<Shader>(ObjectDB::get_instance(cached_shaders[key]))) {
			return Ref<Shader>(shader);
		}
	}
	RenderingServer *server = RenderingServer::get_singleton();
	const String source_code = server->shader_get_code(p_shader);
	const bool normal_map = writes_normal_map(source_code);
	String fragment = String(DEPOSIT_FRAGMENT)
			.replace("@SNOW_CONDITION@", stack ? " || true" : (p_snow ? " || authored_snow_coverage.x > 0.0" : ""))
			.replace("@NORMAL_INPUT@", normal_map ? NORMAL_MAP_INPUT : "")
			.replace("@SNOW_FRAGMENT@", p_snow ? AUTHORED_SNOW_FRAGMENT : "")
			.replace("@STACK_FRAGMENT@", stack ? "DREAD_STACK_FRAGMENT(ds_deposit_weather)" : "")
			.replace("@NORMAL_OUTPUT@", normal_map ? NORMAL_MAP_OUTPUT : "");
	String library = "#include \"res://addons/dynamic_sky/surfaces/deposits/weather_deposits.gdshaderinc\"\n"
			"#include \"res://addons/dynamic_sky/surfaces/material_time_style.gdshaderinc\"";
	if (p_foliage_lighting) {
		library += "\n#include \"res://addons/dynamic_sky/surfaces/foliage_lighting.gdshaderinc\"";
		// Capture the original plant's tint and finish before weather deposits change the surface.
		String lighting = "\n\tSPECULAR *= vegetation_specular_strength;\n"
				"\tvegetation_transmission_mask = clamp(ALBEDO, vec3(0.0), vec3(1.0));\n"
				"\tif (vegetation_has_soft_mask) {\n";
		if (source_code.contains("vec2 base_uv =")) {
			lighting += "\t\tvegetation_transmission_mask = texture(vegetation_soft_mask, base_uv).rgb;\n";
		} else {
			lighting += "\t\tvegetation_transmission_mask = vegetation_mask_triplanar(uv1_triplanar_pos, uv1_power_normal, uv1_rotation);\n";
		}
		lighting += "\t}\n\tvegetation_transmission_mask *= vegetation_soft_strength;\n";
		fragment = lighting + fragment + "\n\tvegetation_material_specular = SPECULAR;\n";
	}
	String vertex;
	if (p_wind) {
		library = String("#define DYNAMIC_SKY_PLANT_DEPOSITS\n") + library;
		// Anchor snow to the unbent plant so the grain follows wind and streaming rebases.
		vertex += "\n\tdynamic_sky_deposit_anchor = vec4(mat3(MODEL_MATRIX) * VERTEX, INSTANCE_CUSTOM.x);\n";
		library += "\n#define DYNAMIC_SKY_WIND_BEND_ONLY\n#include \"res://addons/dynamic_sky/weather/wind/foliage_wind.gdshaderinc\"\n";
		if (authored_weights) {
			library += "#define DYNAMIC_SKY_WIND_AUTHORED_WEIGHTS\n";
		}
		library += FOLIAGE_WIND_DECLARATIONS;
		vertex += FOLIAGE_WIND_VERTEX;
	}
	if (p_snow) {
		library += "\n#include \"res://addons/dynamic_sky/surfaces/deposits/authored_snow_projection.gdshaderinc\"";
		vertex += AUTHORED_SNOW_VERTEX;
	}
	// Layered surfaces keep the native wind, normal mapping and lighting paths.
	// Permanent layers must also run when weather is disabled or clear.
	if (stack) {
		library += "\n#include \"res://shaders/materials/mesh_layers.gdshaderinc\"";
		vertex = String("\n\tDREAD_STACK_VERTEX\n") + vertex;
	}
	const Ref<Shader> shader = vertex.is_empty() ? p_source->call("make_weather_shader", library, fragment) : p_source->call("make_weather_shader", library, fragment, vertex);
	if (shader.is_null()) {
		return Ref<Shader>();
	}
	Array parameter_names;
	const Array properties = server->get_shader_parameter_list(p_shader);
	for (int index = 0; index < properties.size(); ++index) {
		Dictionary parameter = properties[index];
		if ((int64_t(parameter["usage"]) & PROPERTY_USAGE_GROUP) == 0) {
			parameter_names.push_back(parameter["name"]);
		}
	}
	shader->set_meta(PARAMETERS, parameter_names);
	for (auto it = cached_shaders.begin(); it != cached_shaders.end();) {
		const auto candidate = it;
		++it;
		if (!ObjectDB::get_instance(candidate->value)) {
			cached_shaders.remove(candidate);
		}
	}
	cached_shaders.insert(key, ObjectID(shader->get_instance_id()));
	return shader;
}

using Bridge = SkyWeatherMaterialBridgeNative;

void sync_authored_snow(const Ref<ShaderMaterial> &p_material, const Ref<Resource> &p_projection, bool p_cliff) {
	if (p_projection.is_null()) {
		return;
	}
	const Ref<Texture2D> noise = p_projection->get("noise_texture");
	const Ref<Texture2D> normal = p_projection->get("normal_texture");
	const Ref<Texture2D> detail = p_projection->get("detail_normal_texture");
	Bridge::set_parameter(p_material, "authored_snow_direction", p_projection->get("direction"));
	Bridge::set_parameter(p_material, "authored_snow_roughness_channel", p_projection->get_meta("_directional_roughness_channel", 0));
	Bridge::set_parameter(p_material, "authored_snow_coverage", Vector4(
			p_projection->get("coverage"), std::cos(Math::deg_to_rad(double(p_projection->get("maximum_slope_degrees")))),
			p_projection->get("edge_softness"), p_projection->get("base_fade_metres")));
	Bridge::set_parameter(p_material, "authored_snow_noise", noise);
	Bridge::set_parameter(p_material, "authored_snow_has_noise", noise.is_valid());
	Bridge::set_parameter(p_material, "authored_snow_noise_settings", Vector2(p_projection->get("noise_repeat_metres"), p_projection->get("noise_strength")));
	Bridge::set_parameter(p_material, "authored_snow_albedo", p_projection->get("albedo_texture"));
	Bridge::set_parameter(p_material, "authored_snow_color", p_projection->get("albedo_color"));
	Bridge::set_parameter(p_material, "authored_snow_normal", normal);
	Bridge::set_parameter(p_material, "authored_snow_detail", detail);
	Bridge::set_parameter(p_material, "authored_snow_has_normals", Vector2(normal.is_valid(), detail.is_valid()));
	Bridge::set_parameter(p_material, "authored_snow_relief", Vector4(
			p_projection->get("texture_repeat_metres"), p_projection->get("normal_strength"),
			p_projection->get("detail_repeat_metres"), p_projection->get("detail_normal_strength")));
	Bridge::set_parameter(p_material, "authored_snow_roughness", p_projection->get("roughness_texture"));
	Bridge::set_parameter(p_material, "authored_snow_optics", Vector2(p_projection->get("roughness"), p_projection->get("specular")));
	Bridge::set_parameter(p_material, "authored_snow_cliff", p_cliff);
}

} // namespace

void SkyWeatherMaterialBridgeNative::_bind_methods() {
	ClassDB::bind_static_method(get_class_static(), D_METHOD("is_bridge_supported", "material"), &Bridge::is_bridge_supported);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("needs_render_material", "material"), &Bridge::needs_render_material);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("has_foliage_wind", "material"), &Bridge::has_foliage_wind);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("has_authored_snow", "material"), &Bridge::has_authored_snow);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("create_render_material", "source", "catalog"), &Bridge::create_render_material, DEFVAL(Ref<Resource>()));
	ClassDB::bind_static_method(get_class_static(), D_METHOD("sync_render_material", "source", "render_material", "catalog"), &Bridge::sync_render_material, DEFVAL(Ref<Resource>()));
}

bool Bridge::is_bridge_supported(const Ref<Material> &p_source) {
	return p_source.is_valid() && p_source->is_class("WeatherMaterial3D") && p_source->has_method("get_shader_rid") &&
			p_source->has_method("get_texture_by_name") && p_source->has_method("make_weather_shader");
}

bool Bridge::has_foliage_wind(const Ref<Material> &p_source) {
	if (!is_bridge_supported(p_source) || !p_source->has_method("get_foliage_wind")) {
		return false;
	}
	const Vector4 settings = p_source->get("foliage_wind");
	return settings.y != 0.0 && settings.z > 0.0;
}

bool Bridge::has_authored_snow(const Ref<Material> &p_source) {
	return is_bridge_supported(p_source) && p_source->has_method("get_authored_snow_projection") &&
			Ref<Resource>(p_source->get("authored_snow_projection")).is_valid();
}

bool Bridge::needs_render_material(const Ref<Material> &p_source) {
	return is_bridge_supported(p_source) && (p_source->has_meta("_dread_stack_inputs") || bool(p_source->get("weather_enabled")) ||
			Ref<Resource>(p_source->get("time_of_day_style")).is_valid() || has_foliage_wind(p_source) ||
			has_authored_snow(p_source) || has_foliage_lighting(p_source));
}

bool Bridge::needs_weather_slot(const Ref<Material> &p_source, bool p_allow_weather) {
	return needs_render_material(p_source) && (p_source->has_meta("_dread_stack_inputs") || p_allow_weather || Ref<Resource>(p_source->get("time_of_day_style")).is_valid() ||
			has_foliage_wind(p_source) || has_authored_snow(p_source) || has_foliage_lighting(p_source));
}

void Bridge::set_parameter(const Ref<ShaderMaterial> &p_material, const StringName &p_parameter, const Variant &p_value) {
	if (p_material->get_shader_parameter(p_parameter) != p_value) {
		p_material->set_shader_parameter(p_parameter, p_value);
	}
}

Ref<ShaderMaterial> Bridge::create_render_material(const Ref<Material> &p_source, const Ref<Resource> &p_catalog) {
	Ref<ShaderMaterial> material;
	material.instantiate();
	if (!sync_render_material(p_source, material, p_catalog)) {
		return Ref<ShaderMaterial>();
	}
	material->set_name(p_source->get_name());
	return material;
}

bool Bridge::sync_render_material(const Ref<Material> &p_source, const Ref<ShaderMaterial> &p_material, const Ref<Resource> &p_catalog) {
	if (p_material.is_null() || !needs_render_material(p_source)) {
		return false;
	}
	const RID source_rid = p_source->get_rid();
	const RID native_shader = p_source->call("get_shader_rid");
	if (!native_shader.is_valid()) {
		return false;
	}
	const bool foliage_wind = has_foliage_wind(p_source);
	const bool authored_snow = has_authored_snow(p_source);
	const bool foliage_lighting = has_foliage_lighting(p_source);
	const Ref<Shader> shader = get_weather_shader(p_source, native_shader, foliage_wind, authored_snow, foliage_lighting);
	if (shader.is_null()) {
		return false;
	}
	if (p_material->get_shader() != shader) {
		p_material->set_shader(shader);
	}
	if (p_material->get_next_pass() != p_source->get_next_pass()) {
		p_material->set_next_pass(p_source->get_next_pass());
	}
	if (p_material->get_render_priority() != p_source->get_render_priority()) {
		p_material->set_render_priority(p_source->get_render_priority());
	}
	RenderingServer *server = RenderingServer::get_singleton();
	const Array parameters = shader->get_meta(PARAMETERS);
	for (int index = 0; index < parameters.size(); ++index) {
		const StringName parameter = parameters[index];
		const Ref<Texture2D> texture = p_source->call("get_texture_by_name", parameter);
		set_parameter(p_material, parameter, texture.is_valid() ? Variant(texture) : server->material_get_param(source_rid, parameter));
	}
	if (foliage_wind) {
		set_parameter(p_material, "dynamic_sky_material_foliage", p_source->get("foliage_wind"));
		set_parameter(p_material, "dynamic_sky_material_foliage_speed", p_source->get("foliage_wind_speed"));
		const Ref<Texture2D> height_weights = get_wind_height_weights(p_source);
		set_parameter(p_material, "dynamic_sky_material_wind_height_weights", height_weights.is_valid() ? Variant(height_weights) : Variant());
		set_parameter(p_material, "dynamic_sky_material_has_wind_height_weights", height_weights.is_valid());
		set_parameter(p_material, "dynamic_sky_material_wind_height_channels", p_source->get_meta("_dynamic_sky_foliage_height_channels", Vector3()));
		set_parameter(p_material, "dynamic_sky_material_palm_trunk_end", p_source->get_meta("_dynamic_sky_foliage_palm_trunk_end", 0.0));
	}
	if (foliage_lighting) {
		const Dictionary settings = p_source->get_meta(FOLIAGE_LIGHTING);
		const Ref<Texture2D> mask = settings.get("mask", Variant());
		set_parameter(p_material, "vegetation_soft_rolloff", foliage_lighting_value(settings, "rolloff", 5.0f, 10.0f));
		set_parameter(p_material, "vegetation_soft_strength", foliage_lighting_value(settings, "amount", 1.0f, 1.0f));
		set_parameter(p_material, "vegetation_direct_strength", foliage_lighting_value(settings, "direct_strength", 1.0f, 1.0f));
		set_parameter(p_material, "vegetation_specular_strength", foliage_lighting_value(settings, "specular_strength", 0.0f, 1.0f));
		set_parameter(p_material, "vegetation_has_soft_mask", mask.is_valid());
		set_parameter(p_material, "vegetation_soft_mask", mask.is_valid() ? Variant(mask) : Variant());
	}
	if (authored_snow) {
		sync_authored_snow(p_material, p_source->get("authored_snow_projection"), p_source->has_meta("_crimson_cliff_snow"));
	}
	if (p_source->has_meta("_dread_stack_inputs")) {
		const Dictionary inputs = p_source->get_meta("_dread_stack_inputs");
		const Array keys = inputs.keys();
		for (int i = 0; i < keys.size(); ++i) {
			const StringName uniform = keys[i];
			if (String(uniform).begins_with("ms_")) {
				set_parameter(p_material, uniform, inputs[keys[i]]);
			}
		}
	}
	p_material->set_meta("_dread_native_deposits", true);
	const bool enabled = p_source->get("weather_enabled");
	set_parameter(p_material, "dynamic_sky_weather_enabled", enabled);
	if (enabled) {
		const Ref<Resource> catalog = p_catalog.is_valid() ? p_catalog : ResourceLoader::get_singleton()->load(CATALOG);
		if (catalog.is_valid()) {
			const Dictionary uniforms = SkyWeatherResourcesNative::apply_deposit_catalog(catalog, p_source);
			const Array names = uniforms.keys();
			for (int index = 0; index < names.size(); ++index) {
				const StringName name = names[index];
				set_parameter(p_material, name, uniforms[name]);
			}
		}
	}
	return true;
}

void DynamicSkyMaterialTimeStyle::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &DynamicSkyMaterialTimeStyle::set_enabled);
	ClassDB::bind_method(D_METHOD("get_enabled"), &DynamicSkyMaterialTimeStyle::get_enabled);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "get_enabled");
	ClassDB::bind_method(D_METHOD("set_bands", "bands"), &DynamicSkyMaterialTimeStyle::set_bands);
	ClassDB::bind_method(D_METHOD("get_bands"), &DynamicSkyMaterialTimeStyle::get_bands);
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "bands", PROPERTY_HINT_ARRAY_TYPE, "DynamicSkyMaterialTimeBand"), "set_bands", "get_bands");
	ClassDB::bind_method(D_METHOD("band_at", "hour"), &DynamicSkyMaterialTimeStyle::band_at);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("apply_to", "source", "render_material", "hour"), &DynamicSkyMaterialTimeStyle::apply_to);
}

void DynamicSkyMaterialTimeStyle::set_enabled(bool p_enabled) {
	enabled = p_enabled;
	emit_changed();
}

void DynamicSkyMaterialTimeStyle::set_bands(const TypedArray<DynamicSkyMaterialTimeBand> &p_bands) {
	const Callable changed(this, "emit_changed");
	for (int index = 0; index < bands.size(); ++index) {
		const Ref<DynamicSkyMaterialTimeBand> band = bands[index];
		if (band.is_valid() && band->is_connected("changed", changed)) {
			band->disconnect("changed", changed);
		}
	}
	bands = TypedArray<DynamicSkyMaterialTimeBand>(p_bands.duplicate());
	for (int index = 0; index < bands.size(); ++index) {
		const Ref<DynamicSkyMaterialTimeBand> band = bands[index];
		if (band.is_valid() && !band->is_connected("changed", changed)) {
			band->connect("changed", changed);
		}
	}
	emit_changed();
}

Ref<DynamicSkyMaterialTimeBand> DynamicSkyMaterialTimeStyle::band_at(double p_hour) const {
	if (enabled) {
		const double hour = Math::fposmod(p_hour, 24.0);
		for (int index = bands.size() - 1; index >= 0; --index) {
			const Ref<DynamicSkyMaterialTimeBand> band = bands[index];
			if (band.is_valid() && band->includes_hour(hour)) {
				return band;
			}
		}
	}
	return Ref<DynamicSkyMaterialTimeBand>();
}

void DynamicSkyMaterialTimeStyle::apply_to(const Ref<Material> &p_source, const Ref<ShaderMaterial> &p_material, double p_hour) {
	if (p_source.is_null() || p_material.is_null()) {
		return;
	}
	const Ref<Resource> style = p_source->get("time_of_day_style");
	Ref<Resource> band;
	if (auto *native_style = Object::cast_to<DynamicSkyMaterialTimeStyle>(style.ptr())) {
		band = native_style->band_at(p_hour);
	} else if (style.is_valid() && style->has_method("band_at")) {
		band = style->call("band_at", p_hour);
	}
	Vector3 tint(1, 1, 1);
	Vector4 pbr(0, 0, 0, 1);
	if (const Ref<DynamicSkyMaterialTimeBand> native_band = band; native_band.is_valid()) {
		const Color linear = native_band->get_band_tint().srgb_to_linear();
		tint = Vector3(linear.r, linear.g, linear.b);
		pbr = native_band->get_band_pbr();
	} else if (band.is_valid()) {
		const Color linear = Color(band->get("albedo_tint")).srgb_to_linear();
		tint = Vector3(linear.r, linear.g, linear.b);
		pbr = Vector4(band->get("roughness_offset"), band->get("metallic_offset"), band->get("specular_offset"), band->get("emission_scale"));
	}
	Bridge::set_parameter(p_material, "dynamic_sky_material_style_tint", tint);
	Bridge::set_parameter(p_material, "dynamic_sky_material_style_pbr", pbr);
}

void register_material_bridge_types() {
	ClassDB::register_internal_class<SkyWeatherMaterialBridgeNative>();
	ClassDB::register_class<DynamicSkyMaterialTimeStyle>();
}

void clear_material_shader_cache() {
	cached_shaders.clear();
	wind_height_profiles.unref();
}

} // namespace dynamic_sky

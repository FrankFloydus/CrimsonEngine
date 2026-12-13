#include "crimson_plant_variation_library.h"

#include "crimson_foliage_type.h"
#include "crimson_plant_variation_generator.h"
#include "crimson_weather_material.h"

#include "core/config/project_settings.h"
#include "core/io/file_access.h"
#include "core/io/json.h"
#include "core/io/resource_loader.h"
#include "core/io/resource_saver.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/mutex.h"
#include "core/os/time.h"
#include "core/templates/hash_map.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/curve_texture.h"
#include "scene/resources/shader.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/packed_scene.h"

namespace {

constexpr const char *LIBRARY_ROOT = "res://vegetation/";
constexpr const char *MANIFEST_PATH = "res://vegetation/manifest.json";
constexpr const char *MODEL_ROOT_SETTING = "dread/creation_kit/model_root";
constexpr const char *DEFAULT_MODEL_ROOT = "res://models";

constexpr const char *WIND_PROFILE_PATH = "res://vegetation/_shared/wind_height_weights/profiles.tres";
constexpr const char *WIND_HEIGHT_CHANNELS[] = { "bend", "flutter", "trunk" };

struct PlantWindProfile {
	Dictionary defaults;
	Dictionary points;
	Array channels;
	Ref<CurveXYZTexture> native_default;
	Ref<CurveXYZTexture> override_texture;
	Vector3 changed_channels;
};

Ref<CurveXYZTexture> get_wind_profile(const Dictionary &p_profiles, const String &p_key) {
	Ref<CurveXYZTexture> profile = p_profiles.get(p_key, Variant());
	if (profile.is_null() && p_key.contains("-")) {
		profile = p_profiles.get(p_key.replace("-", "_"), Variant());
	}
	if (profile.is_null() && p_key.contains("_")) {
		profile = p_profiles.get(p_key.replace("_", "-"), Variant());
	}
	return profile;
}

Ref<CurveXYZTexture> find_plant_wind_profile(const Dictionary &p_asset, bool p_palm) {
	if (!ResourceLoader::exists(WIND_PROFILE_PATH)) {
		return Ref<CurveXYZTexture>();
	}
	const Ref<Resource> catalog = ResourceLoader::load(WIND_PROFILE_PATH);
	if (catalog.is_null()) {
		return Ref<CurveXYZTexture>();
	}
	const Dictionary profiles = catalog->get_meta(SNAME("profiles"), Dictionary());
	const String category = p_asset.get("category", "plants");
	const String species = category.path_join(p_asset.get("typeFolder", ""));
	const String path = p_asset.get("relativePath", "");
	const String specimen = species.path_join(path.get_file().get_basename());
	Ref<CurveXYZTexture> profile = get_wind_profile(profiles, specimen);
	if (profile.is_null()) {
		profile = get_wind_profile(profiles, species);
	}
	if (profile.is_null()) {
		profile = profiles.get(p_palm ? String("palms") : category, Variant());
	}
	return profile;
}

Array get_wind_points(const Ref<Curve> &p_curve) {
	Array points;
	auto append = [&](const Vector2 &p_point) {
		Array pair;
		pair.push_back(p_point.x);
		pair.push_back(p_point.y);
		points.push_back(pair);
	};
	if (p_curve.is_valid() && p_curve->get_point_count() >= 2) {
		for (int i = 0; i < p_curve->get_point_count(); i++) {
			append(p_curve->get_point_position(i));
		}
	} else {
		append(Vector2());
		append(Vector2(0.5, 0.25));
		append(Vector2(1.0, 1.0));
	}
	return points;
}

bool set_wind_curve_points(const Array &p_points, const Ref<Curve> &p_curve) {
	if (p_points.size() < 2 || p_points.size() > 32) {
		return false;
	}
	real_t previous_height = -1.0;
	for (int i = 0; i < p_points.size(); i++) {
		if (p_points[i].get_type() != Variant::ARRAY) {
			return false;
		}
		const Array point = p_points[i];
		if (point.size() != 2 || !point[0].is_num() || !point[1].is_num()) {
			return false;
		}
		const real_t height = point[0];
		const real_t weight = point[1];
		if (!Math::is_finite(height) || !Math::is_finite(weight) || height < 0.0 || height > 1.0 || weight < 0.0 || weight > 1.0 || height <= previous_height ||
				(i == 0 && (height != 0.0 || weight != 0.0)) || (i == p_points.size() - 1 && height != 1.0)) {
			return false;
		}
		p_curve->add_point(Vector2(height, weight), 0.0, 0.0, Curve::TANGENT_LINEAR, Curve::TANGENT_LINEAR);
		previous_height = height;
	}
	return true;
}

bool build_plant_wind_profile(const Dictionary &p_asset, const Variant &p_override, bool p_palm, PlantWindProfile &r_profile, String &r_error) {
	if (p_override.get_type() != Variant::DICTIONARY) {
		r_error = TTR("Wind height weights must be a set of named curves.");
		return false;
	}
	const Dictionary overrides = p_override;
	for (const Variant &key : overrides.get_key_list()) {
		if (key != String("bend") && key != String("flutter") && !(p_palm && key == String("trunk"))) {
			r_error = TTR("The selected plant does not support one of these wind weight channels.");
			return false;
		}
	}

	r_profile.native_default = find_plant_wind_profile(p_asset, p_palm);
	Ref<Curve> curves[3];
	if (r_profile.native_default.is_valid()) {
		curves[0] = r_profile.native_default->get_curve_x();
		curves[1] = r_profile.native_default->get_curve_y();
		curves[2] = r_profile.native_default->get_curve_z();
	}
	for (int i = 0; i < (p_palm ? 3 : 2); i++) {
		const String channel = WIND_HEIGHT_CHANNELS[i];
		const Array defaults = get_wind_points(curves[i]);
		r_profile.channels.push_back(channel);
		r_profile.defaults[channel] = defaults;
		r_profile.points[channel] = defaults;
		if (!overrides.has(channel)) {
			continue;
		}
		const Variant value = overrides[channel];
		Ref<Curve> replacement;
		replacement.instantiate();
		replacement->set_bake_resolution(256);
		if (value.get_type() != Variant::ARRAY || !set_wind_curve_points(value, replacement)) {
			r_error = vformat(TTR("%s needs 2 to 32 ordered height and weight pairs from 0 to 1. Start at height 0, weight 0, and end at height 1."), channel.capitalize());
			return false;
		}
		const Array normalized = get_wind_points(replacement);
		if (normalized != defaults) {
			r_profile.changed_channels[i] = 1.0;
			r_profile.points[channel] = normalized;
			curves[i] = replacement;
		}
	}
	if (r_profile.changed_channels != Vector3()) {
		r_profile.override_texture.instantiate();
		r_profile.override_texture->set_name("Plant Wind Height Weights");
		r_profile.override_texture->set_width(256);
		r_profile.override_texture->set_curve_x(curves[0]);
		r_profile.override_texture->set_curve_y(curves[1]);
		r_profile.override_texture->set_curve_z(curves[2]);
	}
	return true;
}

struct PlantManifest {
	uint64_t modified_time = 0;
	int64_t size = -1;
	Array assets;
	Array catalogue;
};

Mutex plant_manifest_mutex;
PlantManifest *plant_manifest = nullptr;

Array build_catalogue(const Array &p_assets);

Array read_library_assets() {
	const Ref<FileAccess> file = FileAccess::open(MANIFEST_PATH, FileAccess::READ);
	if (file.is_null()) {
		return Array();
	}
	const Variant data = JSON::parse_string(file->get_as_text());
	if (data.get_type() != Variant::DICTIONARY) {
		return Array();
	}
	const Dictionary manifest = data;
	const Variant assets = manifest.get("assets", Array());
	return assets.get_type() == Variant::ARRAY ? Array(assets) : Array();
}

Array library_manifest(bool p_catalogue) {
	MutexLock lock(plant_manifest_mutex);
	if (!FileAccess::exists(MANIFEST_PATH)) {
		if (plant_manifest) {
			memdelete(plant_manifest);
			plant_manifest = nullptr;
		}
		return Array();
	}
	const uint64_t modified_time = FileAccess::get_modified_time(MANIFEST_PATH);
	const int64_t size = FileAccess::get_size(MANIFEST_PATH);
	if (!plant_manifest) {
		plant_manifest = memnew(PlantManifest);
	}
	if (plant_manifest->modified_time != modified_time || plant_manifest->size != size) {
		plant_manifest->assets = read_library_assets();
		plant_manifest->catalogue = build_catalogue(plant_manifest->assets);
		plant_manifest->modified_time = modified_time;
		plant_manifest->size = size;
	}
	return p_catalogue ? plant_manifest->catalogue : plant_manifest->assets;
}

struct PlantMesh {
	const MeshInstance3D *instance;
	Transform3D transform;
	bool visible;
};

void collect_meshes(Node *p_node, const Transform3D &p_parent, bool p_visible, Vector<PlantMesh> &r_meshes) {
	Transform3D transform = p_parent;
	bool visible = p_visible;
	if (const Node3D *spatial = Object::cast_to<Node3D>(p_node)) {
		transform *= spatial->get_transform();
		visible = visible && spatial->is_visible();
	}
	if (const MeshInstance3D *mesh = Object::cast_to<MeshInstance3D>(p_node)) {
		if (mesh->get_mesh().is_valid()) {
			r_meshes.push_back({ mesh, transform, visible });
		}
	}
	for (int i = 0; i < p_node->get_child_count(); ++i) {
		collect_meshes(p_node->get_child(i), transform, visible, r_meshes);
	}
}

int triangle_count(const Ref<ArrayMesh> &p_mesh, int p_surface) {
	if (p_mesh->surface_get_primitive_type(p_surface) != Mesh::PRIMITIVE_TRIANGLES) {
		return 0;
	}
	const int index_count = p_mesh->surface_get_array_index_len(p_surface);
	return (index_count == 0 ? p_mesh->surface_get_array_len(p_surface) : index_count) / 3;
}

bool conifer(const String &p_preset) {
	return p_preset.contains("pine") || p_preset.contains("fir") || p_preset.contains("spruce") || p_preset.contains("hemlock");
}

bool deciduous_winter(const String &p_preset) {
	return p_preset == "birch" || p_preset == "aspen" || p_preset == "oak" || p_preset == "willow" ||
			p_preset == "ancestors-glade-flowering-tree" || p_preset == "reach-woodland-and-cliff-tree" ||
			p_preset == "bald-cypress";
}

bool uses_cactus_assembly(const String &p_preset) {
	return p_preset == "saguaro-and-branched-columnar-cactus" || p_preset == "ball-and-barrel-cacti";
}

bool stem(const String &p_role) {
	const String role = p_role.to_lower();
	return role.contains("stem") || role.contains("wood") || role.contains("bark") || role.contains("trunk") ||
			role == "branches" || role == "roots";
}

Ref<ShaderMaterial> cutout_variation_material(const Ref<Material> &p_source, float p_height_scale, bool p_weather_enabled, bool p_wind_enabled) {
	const Ref<ShaderMaterial> original = p_source;
	const Ref<Shader> shader = original.is_valid() ? original->get_shader() : Ref<Shader>();
	if (shader.is_null() || shader->get_path().get_file() != "foliage_cutout.gdshader") {
		return Ref<ShaderMaterial>();
	}
	Ref<ShaderMaterial> result = original->duplicate();
	if (result.is_null()) {
		return result;
	}
	const Variant authored_height = original->get_shader_parameter(SNAME("plant_height"));
	const float height = authored_height.get_type() == Variant::NIL ? 0.5f : float(authored_height);
	const Variant authored_wind = original->get_shader_parameter(SNAME("wind_meters"));
	const float wind = authored_wind.get_type() == Variant::NIL ? 0.04f : float(authored_wind);
	result->set_shader_parameter(SNAME("plant_height"), height * p_height_scale);
	result->set_shader_parameter(SNAME("wind_meters"), p_wind_enabled ? wind * p_height_scale : 0.0f);
	result->set_shader_parameter(SNAME("receive_weather"), p_weather_enabled);
	return result;
}

Ref<WeatherMaterial3D> variation_material(const Ref<Material> &p_source, const String &p_label, bool p_stem, bool p_cast_only,
		const String &p_preset, const String &p_season, const Dictionary &p_asset, float p_height_scale, bool p_weather_enabled, bool p_wind_enabled) {
	const Ref<BaseMaterial3D> base = p_source;
	Ref<WeatherMaterial3D> result = crimson_copy_weather_material(base);
	if (base.is_null()) {
		const Ref<ShaderMaterial> shader = p_source;
		if (shader.is_valid()) {
			const Ref<Texture2D> foliage_texture = shader->get_shader_parameter(SNAME("foliage_texture"));
			if (foliage_texture.is_valid()) {
				result->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, foliage_texture);
				result->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
				result->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA_SCISSOR);
				result->set_alpha_scissor_threshold(shader->get_shader_parameter(SNAME("alpha_cutoff")));
			}
		}
		result->set_roughness(0.9f);
		result->set_specular(0.25f);
	}

	// Copy the imported material profile even when the source needs conversion to WeatherMaterial3D.
	const StringName lighting_metadata = SNAME("_crimson_foliage_soft_lighting");
	if (p_cast_only) {
		result->remove_meta(lighting_metadata);
	} else if (p_source.is_valid() && p_source->has_meta(lighting_metadata)) {
		result->set_meta(lighting_metadata, p_source->get_meta(lighting_metadata));
	}
	result->set_name(p_label);
	result->set_weather_enabled(p_weather_enabled);
	Vector4 settings = result->get_foliage_wind();
	if (settings.y != 0.0f && settings.z > 0.0f) {
		settings.x *= p_height_scale;
		settings.y *= p_height_scale;
		settings.z *= p_height_scale;
	} else {
		const Dictionary wind = p_asset.get("wind", Dictionary());
		const float response = wind.get("windStrength", 0.0f);
		const float height = float(p_asset.get("height", 1.0f)) * p_height_scale;
		if (Math::is_finite(response) && response > 0.0f && Math::is_finite(height) && height > 0.0f) {
			const bool tree = String(p_asset.get("category", "")) == "trees";
			const float bend = response * height * (tree ? 0.012f : 0.0285714f);
			const float flutter = wind.get("windFlutter", 0.25f);
			settings = Vector4(0.0, height, bend, Math::is_finite(flutter) ? flutter : 0.25f);
			const float speed = wind.get("windSpeed", 1.0f);
			if (Math::is_finite(speed)) {
				result->set_foliage_wind_speed(speed);
			}
		}
	}
	result->set_foliage_wind(p_wind_enabled ? settings : Vector4());

	if (!p_cast_only && !p_stem) {
		if (p_season == "autumn" && deciduous_winter(p_preset)) {
			result->set_albedo(result->get_albedo() * Color(1.0f, 0.76f, 0.49f, 1.0f));
		}
		result->set_feature(BaseMaterial3D::FEATURE_BACKLIGHT, true);
		const float transmittance = conifer(p_preset) ? 0.08f : p_preset == "aspen" ? 0.16f : 0.23f;
		result->set_backlight(Color(transmittance, transmittance, transmittance));
	}
	if (!p_cast_only && result->get_transparency() == BaseMaterial3D::TRANSPARENCY_ALPHA_SCISSOR) {
		if (p_preset.contains("pine")) {
			result->set_alpha_scissor_threshold(112.0f / 255.0f);
		} else if (p_preset == "aspen") {
			result->set_alpha_scissor_threshold(80.0f / 255.0f);
		}
	}
	return result;
}

Array build_catalogue(const Array &p_assets) {
	Dictionary entries;
	for (const Variant &item : p_assets) {
		if (item.get_type() != Variant::DICTIONARY) {
			continue;
		}
		const Dictionary asset = item;
		if (String(asset.get("seasonFolder", "")) != "normal") {
			continue;
		}
		const String preset = asset.get("preset", "");
		const String source_path = CrimsonPlantVariationLibrary::resolve_source_path(asset.get("relativePath", ""));
		if (preset.is_empty() || source_path.is_empty()) {
			continue;
		}
		Dictionary row = entries.get(preset, Dictionary());
		if (row.is_empty()) {
			row["preset"] = preset;
			row["label"] = asset.get("label", preset.capitalize());
			row["category"] = asset.get("category", "plants");
			row["height"] = asset.get("height", 1.0);
			row["preview_scene"] = source_path;
			row["forms"] = Array();
			entries[preset] = row;
		}
		const String form = asset.get("variant", "");
		if (!form.is_empty()) {
			Array forms = row["forms"];
			bool found = false;
			for (const Variant &option : forms) {
				if (String(Dictionary(option)["id"]) == form) {
					found = true;
					break;
				}
			}
			if (!found) {
				Dictionary option;
				option["id"] = form;
				option["label"] = asset.get("variantLabel", form.capitalize());
				option["preview_scene"] = source_path;
				forms.push_back(option);
			}
		}
	}
	Array keys = entries.keys();
	keys.sort();
	Array catalogue;
	for (const Variant &key : keys) {
		catalogue.push_back(entries[key]);
	}
	return catalogue;
}

bool matches_plant_asset(const Dictionary &p_asset, const String &p_preset, const String &p_form, const String &p_appearance) {
	return String(p_asset.get("preset", "")) == p_preset && String(p_asset.get("seasonFolder", "")) == p_appearance &&
			(p_form.is_empty() || String(p_asset.get("variant", "")) == p_form);
}

} // namespace

String CrimsonPlantVariationLibrary::get_model_vegetation_root() {
	const String configured = ProjectSettings::get_singleton()->get_setting(MODEL_ROOT_SETTING, DEFAULT_MODEL_ROOT);
	const String root = configured.strip_edges().simplify_path();
	if (!root.begins_with("res://") || root == "res://.." || root.begins_with("res://../")) {
		return String(DEFAULT_MODEL_ROOT).path_join("vegetation");
	}
	return root.path_join("vegetation");
}

String CrimsonPlantVariationLibrary::resolve_source_path(const String &p_relative_path) {
	if (p_relative_path.is_empty() || p_relative_path.is_absolute_path() || p_relative_path.contains(":")) {
		return String();
	}
	const String path = String(LIBRARY_ROOT).path_join(p_relative_path).simplify_path();
	if (path == "res://" || path == "res://.." || path.begins_with("res://../")) {
		return String();
	}
	return path;
}

String CrimsonPlantVariationLibrary::source_asset_stem(const String &p_path) {
	const String model_root = get_model_vegetation_root() + "/";
	const String legacy_normal_root = String(LIBRARY_ROOT).path_join("normal/");
	const String path = p_path.simplify_path();
	if (path.begins_with(legacy_normal_root)) {
		return path.trim_prefix(legacy_normal_root).get_basename().replace("-", "_");
	}
	if (path.begins_with(model_root)) {
		return path.trim_prefix(model_root).get_basename().replace("-", "_");
	}
	if (path.begins_with(LIBRARY_ROOT)) {
		return path.trim_prefix(LIBRARY_ROOT).get_basename();
	}
	return String();
}

Array CrimsonPlantVariationLibrary::catalogue() {
	return library_manifest(true).duplicate(true);
}

Array CrimsonPlantVariationLibrary::source_assets() {
	return library_manifest(false).duplicate(true);
}

bool CrimsonPlantVariationLibrary::has_appearance(const String &p_preset, const String &p_form, const String &p_appearance) {
	for (const Variant &item : library_manifest(false)) {
		if (item.get_type() == Variant::DICTIONARY && matches_plant_asset(item, p_preset, p_form, p_appearance)) {
			return true;
		}
	}
	return false;
}

void CrimsonPlantVariationLibrary::clear_cache() {
	MutexLock lock(plant_manifest_mutex);
	if (plant_manifest) {
		memdelete(plant_manifest);
		plant_manifest = nullptr;
	}
}

Node3D *CrimsonPlantVariationLibrary::generate(const Dictionary &p_options, Dictionary &r_stats, String &r_error) {
	r_stats.clear();
	r_error.clear();
	const String preset = p_options.get("preset", "");
	const String form = p_options.get("form", "");
	const String appearance = p_options.get("appearance", "normal");
	const String season = p_options.get("season", "summer");
	const uint64_t seed = int64_t(p_options.get("seed", 2156));
	const float fraction = p_options.get("card_fraction", 0.45f);
	const float height = p_options.get("height_scale", 1.0f);
	const float spread = p_options.get("spread", 1.0f);
	const bool weather_enabled = p_options.get("receive_weather", true);
	const bool wind_enabled = p_options.get("wind_enabled", true);
	// These opaque plants hold their bodies, joints and areoles in separate meshes.
	const bool solid_cactus = uses_cactus_assembly(preset);
	if (!Math::is_finite(fraction) || !Math::is_finite(height) || !Math::is_finite(spread)) {
		r_error = TTR("Height, spread and foliage budget must be finite.");
		return nullptr;
	}

	Array choices;
	for (const Variant &item : library_manifest(false)) {
		if (item.get_type() == Variant::DICTIONARY && matches_plant_asset(item, preset, form, appearance)) {
			choices.push_back(item);
		}
	}
	if (choices.is_empty()) {
		r_error = TTR("No Flora mesh matches this species, form and appearance.");
		return nullptr;
	}
	const Dictionary selected = choices[int(seed % choices.size())];
	const String source_path = resolve_source_path(selected.get("relativePath", ""));
	if (source_path.is_empty()) {
		r_error = TTR("The selected Flora source must point to a resource inside the project.");
		return nullptr;
	}
	const bool is_tree = String(selected.get("category", "")) == "trees";
	const bool is_palm = is_tree && String(selected.get("typeFolder", "")).contains("palm");
	PlantWindProfile wind_profile;
	if (!build_plant_wind_profile(selected, p_options.get("wind_height_weights", Dictionary()), is_palm, wind_profile, r_error)) {
		return nullptr;
	}
	const Ref<PackedScene> packed = ResourceLoader::load(source_path, "PackedScene");
	if (packed.is_null()) {
		r_error = vformat(TTR("Could not load %s."), source_path);
		return nullptr;
	}
	Node *source_root = packed->instantiate();
	if (!source_root) {
		r_error = TTR("The selected Flora resource could not be instantiated.");
		return nullptr;
	}
	const bool preserve_assembly = solid_cactus || bool(source_root->get_meta(SNAME("preserve_plant_assembly"), false));
	Vector<PlantMesh> meshes;
	collect_meshes(source_root, Transform3D(), true, meshes);
	CrimsonPlantVariationGenerator::CactusDeformation cactus_shape{};
	if (solid_cactus && !meshes.is_empty()) {
		AABB bounds = meshes[0].transform.xform(meshes[0].instance->get_aabb());
		for (int i = 1; i < meshes.size(); ++i) {
			bounds.merge_with(meshes[i].transform.xform(meshes[i].instance->get_aabb()));
		}
		cactus_shape = CrimsonPlantVariationGenerator::make_cactus_deformation(seed, bounds, preset == "saguaro-and-branched-columnar-cactus");
	}

	Node3D *result = memnew(Node3D);
	result->set_name(String(selected.get("label", preset.capitalize())).validate_node_name());
	result->set_meta("flora_variation", p_options.duplicate(true));
	result->set_meta("flora_source", source_path);
	result->set_meta("wind_height_weights", wind_profile.points);
	result->set_meta("wind_height_defaults", wind_profile.defaults);
	const Array source_tags = selected.get("tags", Array());
	PackedStringArray tags;
	for (const Variant &tag : source_tags) {
		if (tag.get_type() == Variant::STRING) {
			tags.push_back(tag);
		}
	}
	if (!tags.is_empty()) {
		result->set_meta(SNAME("flora_tags"), tags);
	}
	HashMap<const Node *, Ref<ArrayMesh>> shadow_geometry;
	int source_triangles = 0;
	int output_triangles = 0;
	int source_leaf_triangles = 0;
	int output_leaf_triangles = 0;
	uint64_t visible_mesh_index = 0;
	bool has_wind_response = false;

	for (int i = 0; i < meshes.size(); ++i) {
		const MeshInstance3D *instance = meshes[i].instance;
		const Ref<ArrayMesh> source_mesh = instance->get_mesh();
		if (source_mesh.is_null()) {
			continue;
		}
		const GeometryInstance3D::ShadowCastingSetting cast_mode = instance->get_cast_shadows_setting();
		const bool cast_only = cast_mode == GeometryInstance3D::SHADOW_CASTING_SETTING_SHADOWS_ONLY;
		const uint64_t variation_seed = cast_only ? seed : seed + visible_mesh_index++;
		const Dictionary extras = instance->get_meta(SNAME("extras"), Dictionary());
		const String authored_role = source_mesh->get_surface_count() == 1 ? String(extras.get("role", "")) : String();
		Vector<Ref<Material>> materials;
		for (int s = 0; s < source_mesh->get_surface_count(); ++s) {
			const Ref<Material> effective = instance->get_active_material(s);
			materials.push_back(effective);
			source_triangles += triangle_count(source_mesh, s);
		}
		int source_canopy = 0;
		int output_canopy = 0;
		Ref<ArrayMesh> generated;
		if (cast_only) {
			const MeshInstance3D *parent = Object::cast_to<MeshInstance3D>(instance->get_parent());
			if (parent && parent->get_mesh() == source_mesh && instance->get_transform() == Transform3D()) {
				// An alpha-only companion must use the exact same retained cards as its parent.
				const Ref<ArrayMesh> *parent_geometry = shadow_geometry.getptr(parent);
				if (parent_geometry) {
					generated = (*parent_geometry)->duplicate();
				}
			}
		}
		if (generated.is_null()) {
			generated = CrimsonPlantVariationGenerator::generate(source_mesh, variation_seed, fraction, height, spread, source_canopy, output_canopy,
					materials, !preserve_assembly && !cast_only, solid_cactus ? &cactus_shape : nullptr, meshes[i].transform);
		}
		if (generated.is_null()) {
			continue;
		}
		source_leaf_triangles += source_canopy;
		output_leaf_triangles += output_canopy;
		const bool leafless = season == "winter" && deciduous_winter(preset);
		Ref<ArrayMesh> finished;
		if (leafless) {
			finished.instantiate();
		} else {
			finished = generated;
		}
		float wind_margin = 0.0f;
		bool wood_only = true;
		for (int s = 0; s < generated->get_surface_count(); ++s) {
			const Ref<Material> &source_material = materials[s];
			const String material_name = source_material.is_valid() ? source_material->get_name() : String();
			String surface_name = generated->surface_get_name(s);
			const bool is_stem = authored_role.is_empty() ? (stem(surface_name) || stem(material_name)) : stem(authored_role);
			if (surface_name.is_empty()) {
				surface_name = material_name.is_empty() ? authored_role : material_name;
			}
			if (leafless && !is_stem) {
				output_leaf_triangles -= triangle_count(generated, s);
				continue;
			}
			if (leafless) {
				finished->add_surface_from_arrays(generated->surface_get_primitive_type(s), generated->surface_get_arrays(s));
				finished->surface_set_name(finished->get_surface_count() - 1, surface_name);
			}
			const int output_surface = leafless ? finished->get_surface_count() - 1 : s;
			wood_only = wood_only && is_stem;
			if (const Ref<ShaderMaterial> cutout = cutout_variation_material(source_material, height, weather_enabled, wind_enabled); cutout.is_valid()) {
				if (wind_profile.override_texture.is_valid()) {
					cutout->set_shader_parameter(SNAME("wind_height_weights"), wind_profile.override_texture);
					cutout->set_shader_parameter(SNAME("wind_height_channels"), wind_profile.changed_channels);
				}
				has_wind_response = has_wind_response || float(cutout->get_shader_parameter(SNAME("wind_meters"))) > 0.0f;
				finished->surface_set_material(output_surface, cutout);
				wind_margin = MAX(wind_margin, instance->get_extra_cull_margin() * MAX(height, 1.0f));
			} else {
				const Ref<WeatherMaterial3D> material = variation_material(source_material, surface_name, is_stem || solid_cactus, cast_only, preset, season, selected, height, weather_enabled, wind_enabled);
				if (wind_profile.override_texture.is_valid()) {
					material->set_meta(SNAME("_dynamic_sky_foliage_height_weights"), wind_profile.override_texture);
					material->set_meta(SNAME("_dynamic_sky_foliage_height_channels"), wind_profile.changed_channels);
					if (is_palm && is_stem && wind_profile.changed_channels.z > 0.5) {
						material->set_meta(SNAME("_dynamic_sky_foliage_palm_trunk_end"), finished->get_aabb().get_end().y);
					}
				} else if (is_palm && wind_profile.native_default.is_valid() && !bool(material->get_meta(SNAME("_dynamic_sky_foliage_vertex_weights"), false)) && !material->has_meta(SNAME("_dynamic_sky_foliage_height_weights"))) {
					material->set_meta(SNAME("_dynamic_sky_foliage_height_weights"), wind_profile.native_default);
				}
				const Vector4 settings = material->get_foliage_wind();
				has_wind_response = has_wind_response || (settings.y != 0.0 && settings.z > 0.0);
				finished->surface_set_material(output_surface, material);
				wind_margin = MAX(wind_margin, float(material->get_foliage_wind().z * (1.0f + material->get_foliage_wind().w) * 35.0f));
			}
			output_triangles += triangle_count(finished, output_surface);
		}
		if (finished->get_surface_count() == 0) {
			continue;
		}
		if (cast_mode == GeometryInstance3D::SHADOW_CASTING_SETTING_OFF && source_mesh->get_surface_count() == 1) {
			shadow_geometry.insert(instance, finished);
		}
		MeshInstance3D *copy = memnew(MeshInstance3D);
		copy->set_name(instance->get_name());
		copy->set_mesh(finished);
		copy->set_transform(meshes[i].transform);
		copy->set_visible(meshes[i].visible);
		copy->set_cast_shadows_setting(cast_mode);
		const StringName tree_wind_marker = SNAME("_crimson_catalogue_tree_wind");
		if (instance->has_meta(tree_wind_marker)) {
			copy->set_meta(tree_wind_marker, instance->get_meta(tree_wind_marker));
		} else if (is_palm) {
			copy->set_meta(tree_wind_marker, wood_only ? FoliageType::TREE_WIND_PALM_TRUNK : FoliageType::TREE_WIND_PALM_CROWN);
		}
		copy->set_layer_mask(instance->get_layer_mask());
		copy->set_extra_cull_margin(MAX(wind_margin, instance->get_extra_cull_margin()));
		result->add_child(copy, true);
		copy->set_owner(result);
	}
	memdelete(source_root);
	if (result->get_child_count() == 0) {
		memdelete(result);
		r_error = TTR("The selected source did not produce a plant mesh.");
		return nullptr;
	}
	r_stats["source_triangles"] = source_triangles;
	r_stats["output_triangles"] = output_triangles;
	r_stats["source_foliage_triangles"] = source_leaf_triangles;
	r_stats["output_foliage_triangles"] = MAX(0, output_leaf_triangles);
	r_stats["wind_height_weights"] = wind_profile.points;
	r_stats["wind_height_defaults"] = wind_profile.defaults;
	const Array channels = has_wind_response ? wind_profile.channels : Array();
	result->set_meta("wind_height_channels", channels);
	r_stats["wind_height_channels"] = channels;
	return result;
}

Error CrimsonPlantVariationLibrary::save(Node3D *p_generated, const String &p_path) {
	ERR_FAIL_NULL_V(p_generated, ERR_INVALID_PARAMETER);
	ERR_FAIL_COND_V(!p_path.begins_with("res://") || p_path.simplify_path() != p_path, ERR_INVALID_PARAMETER);
	Ref<PackedScene> scene;
	scene.instantiate();
	const Error packed = scene->pack(p_generated);
	if (packed != OK) {
		return packed;
	}
	scene->set_name(p_generated->get_name());
	if (p_path.get_extension() == "tscn") {
		return ResourceSaver::save(scene, p_path);
	}
	if (p_path.get_extension() == "tres") {
		Ref<FoliageType> type;
		type.instantiate();
		const Dictionary recipe = p_generated->get_meta(SNAME("flora_variation"), Dictionary());
		if (uses_cactus_assembly(recipe.get("preset", String()))) {
			type->set_auto_ground_contact(false);
		}
		type->set_tags(p_generated->get_meta(SNAME("flora_tags"), PackedStringArray()));
		type->set_name(p_generated->get_name());
		type->set_source(scene);
		return ResourceSaver::save(type, p_path);
	}
	return ERR_FILE_UNRECOGNIZED;
}

namespace {

constexpr int PLANT_CACHE_VERSION = 3;
constexpr int CAVE_VINE_CACHE_VERSION = 3;

struct PlantRange {
	const char *name;
	double initial;
	double minimum;
	double maximum;
	double step;
	const char *suffix;
	bool integral = false;

	Variant value(double p_value) const {
		const double clamped = CLAMP(p_value, minimum, maximum);
		return integral ? Variant(int64_t(clamped)) : Variant(clamped);
	}
};

constexpr PlantRange VINE_RANGES[] = {
	{ "vine_length", 1.8, 0.1, 25.0, 0.01, "m" },
	{ "vine_width", 2.0, 0.0, 30.0, 0.01, "m" },
	{ "vine_depth", 0.25, 0.0, 10.0, 0.01, "m" },
	{ "strand_count", 24, 1, 128, 1, "", true },
	{ "stem_radius", 0.018, 0.002, 0.2, 0.001, "m" },
	{ "length_variation", 0.55, 0.0, 1.0, 0.01, "" },
	{ "curl", 0.48, 0.0, 1.0, 0.01, "" },
	{ "taper", 0.85, 0.0, 1.0, 0.01, "" },
	{ "branch_density", 0.55, 0.0, 1.0, 0.01, "" },
	{ "leaf_density", 0.0, 0.0, 1.0, 0.01, "" },
	{ "segments", 12, 3, 32, 1, "", true },
	{ "radial_sides", 5, 3, 10, 1, "", true },
};

constexpr PlantRange LIBRARY_RANGES[] = {
	{ "card_budget", 45.0, 1.0, 100.0, 1.0, "%" },
	{ "height_scale", 1.0, 0.25, 3.0, 0.01, "" },
	{ "spread", 1.0, 0.3, 3.0, 0.01, "" },
};

const PlantRange *find_plant_range(const StringName &p_name) {
	for (const PlantRange &range : VINE_RANGES) {
		if (p_name == range.name) {
			return &range;
		}
	}
	for (const PlantRange &range : LIBRARY_RANGES) {
		if (p_name == range.name) {
			return &range;
		}
	}
	return nullptr;
}

StringName family_form_key(const String &p_family) {
	return StringName("form:" + p_family);
}

String choice_hint(const String &p_id, const String &p_label) {
	return ";" + p_id.replace(";", "").replace("/", "") + "/" + p_label.replace(";", " ").replace("/", " - ");
}

Node3D *make_cave_plant(const Ref<Mesh> &p_mesh) {
	Node3D *result = memnew(Node3D);
	result->set_name("CaveVines");
	MeshInstance3D *instance = memnew(MeshInstance3D);
	instance->set_name("VineMesh");
	instance->set_mesh(p_mesh);
	result->add_child(instance);
	instance->set_owner(result);
	return result;
}

} // namespace

void PlantFormation::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_plant_type", "type"), &PlantFormation::set_plant_type);
	ClassDB::bind_method(D_METHOD("get_plant_type"), &PlantFormation::get_plant_type);
	ClassDB::bind_method(D_METHOD("set_seed", "seed"), &PlantFormation::set_seed);
	ClassDB::bind_method(D_METHOD("get_seed"), &PlantFormation::get_seed);
	ClassDB::bind_method(D_METHOD("refresh_plant"), &PlantFormation::refresh_plant);
	ClassDB::bind_method(D_METHOD("get_generated_plant"), &PlantFormation::get_generated_plant);
	ClassDB::bind_method(D_METHOD("get_generation_error"), &PlantFormation::get_generation_error);
	ClassDB::bind_method(D_METHOD("save_plant_scene", "path"), &PlantFormation::save_plant_scene);
	ClassDB::bind_method(D_METHOD("_set_overrides", "overrides"), &PlantFormation::_set_overrides);
	ClassDB::bind_method(D_METHOD("_get_overrides"), &PlantFormation::_get_overrides);
	ClassDB::bind_method(D_METHOD("_set_baked_plant", "plant"), &PlantFormation::_set_baked_plant);
	ClassDB::bind_method(D_METHOD("_get_baked_plant"), &PlantFormation::_get_baked_plant);

	BIND_CONSTANT(CAVE_VINES);
	BIND_CONSTANT(PLANT_LIBRARY);

	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "plant_overrides", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_overrides", "_get_overrides");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "baked_plant", PROPERTY_HINT_RESOURCE_TYPE, "PackedScene", PROPERTY_USAGE_STORAGE), "_set_baked_plant", "_get_baked_plant");
	ADD_GROUP("Generation", "");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "plant_type", PROPERTY_HINT_ENUM, "Cave Vines,Plant Library"), "set_plant_type", "get_plant_type");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "seed", PROPERTY_HINT_RANGE, "1,2147483647,1,exp"), "set_seed", "get_seed");
}

void PlantFormation::set_plant_type(int p_type) {
	ERR_FAIL_COND(p_type != CAVE_VINES && p_type != PLANT_LIBRARY);
	if (plant_type != p_type) {
		plant_type = p_type;
		if (Node3D *plant = get_generated_plant()) {
			plant->hide();
			update_gizmos();
		}
		if (plant_type == CAVE_VINES && is_inside_tree()) {
			_prepare_vine_materials();
		}
		_queue_rebuild();
		notify_property_list_changed();
	}
}

int PlantFormation::get_plant_type() const {
	return plant_type;
}

void PlantFormation::set_seed(int64_t p_seed) {
	const int64_t sanitized_seed = CLAMP(p_seed, int64_t(1), int64_t(2147483647));
	if (seed != sanitized_seed) {
		seed = sanitized_seed;
		_queue_rebuild();
	}
}

int64_t PlantFormation::get_seed() const {
	return seed;
}

void PlantFormation::_set_overrides(const Dictionary &p_overrides) {
	overrides = p_overrides.duplicate(true);
	_queue_rebuild();
	notify_property_list_changed();
}

Dictionary PlantFormation::_get_overrides() const {
	return overrides.duplicate(true);
}

void PlantFormation::_set_baked_plant(const Ref<PackedScene> &p_plant) {
	baked_plant = p_plant;
}

Ref<PackedScene> PlantFormation::_get_baked_plant() const {
	return baked_plant;
}

void PlantFormation::_queue_rebuild() {
	if (is_inside_tree()) {
		rebuild_at = plant_type == CAVE_VINES ? 0 : Time::get_singleton()->get_ticks_msec() + 85;
		set_process_internal(true);
	}
}

void PlantFormation::_prepare_vine_materials() {
	if (root_material.is_null()) {
		root_material = CrimsonPlantVariationGenerator::create_cave_vine_root_material();
		root_material->set_local_to_scene(true);
	}
	if (leaf_material.is_null()) {
		leaf_material = CrimsonPlantVariationGenerator::create_cave_vine_leaf_material();
		leaf_material->set_local_to_scene(true);
	}
}

void PlantFormation::_apply_materials(Node3D *p_plant) const {
	if (!p_plant || p_plant->get_child_count() == 0) {
		return;
	}
	MeshInstance3D *instance = Object::cast_to<MeshInstance3D>(p_plant->get_child(0));
	if (instance && instance->get_surface_override_material_count() > 0) {
		instance->set_surface_override_material(0, root_material);
		if (instance->get_surface_override_material_count() > 1) {
			instance->set_surface_override_material(1, leaf_material);
		}
		float margin = 0.0f;
		for (int surface = 0; surface < instance->get_surface_override_material_count(); ++surface) {
			const Ref<WeatherMaterial3D> material = instance->get_surface_override_material(surface);
			if (material.is_valid()) {
				const Vector4 wind = material->get_foliage_wind();
				margin = MAX(margin, float(wind.z * (1.0f + wind.w) * 35.0f));
			}
		}
		instance->set_extra_cull_margin(margin);
	}
}

String PlantFormation::_get_family() const {
	if (overrides.has(SNAME("family"))) {
		return overrides[SNAME("family")];
	}
	if (baked_plant.is_valid()) {
		const Dictionary recipe = baked_plant->get_meta(SNAME("plant_recipe"), Dictionary());
		const String family = recipe.get(SNAME("preset"), String());
		if (!family.is_empty()) {
			return family;
		}
	}
	const Array entries = library_manifest(true);
	return entries.is_empty() ? String() : String(Dictionary(entries[0])["preset"]);
}

Dictionary PlantFormation::_get_recipe() const {
	Dictionary recipe;
	recipe[SNAME("plant_type")] = plant_type;
	recipe[SNAME("seed")] = seed;
	if (plant_type == CAVE_VINES) {
		for (const PlantRange &range : VINE_RANGES) {
			recipe[range.name] = overrides.get(range.name, range.value(range.initial));
		}
	} else {
		const String family = _get_family();
		recipe[SNAME("preset")] = family;
		recipe[SNAME("form")] = overrides.get(family_form_key(family), String());
		recipe[SNAME("appearance")] = overrides.get(SNAME("appearance"), "normal");
		recipe[SNAME("season")] = overrides.get(SNAME("season"), "summer");
		const double budget = overrides.get(SNAME("card_budget"), 45.0);
		recipe[SNAME("card_fraction")] = budget / 100.0;
		recipe[SNAME("height_scale")] = overrides.get(SNAME("height_scale"), 1.0);
		recipe[SNAME("spread")] = overrides.get(SNAME("spread"), 1.0);
		recipe[SNAME("receive_weather")] = overrides.get(SNAME("receive_weather"), true);
		recipe[SNAME("wind_enabled")] = overrides.get(SNAME("wind_enabled"), true);
		const Dictionary weights = overrides.get(SNAME("wind_height_weights"), Dictionary());
		if (!weights.is_empty()) {
			recipe[SNAME("wind_height_weights")] = weights;
		}
	}
	return recipe;
}

bool PlantFormation::_has_baked_recipe(const Dictionary &p_recipe) const {
	const int version = plant_type == CAVE_VINES ? CAVE_VINE_CACHE_VERSION : PLANT_CACHE_VERSION;
	return baked_plant.is_valid() && int(baked_plant->get_meta(SNAME("plant_cache_version"), 0)) == version &&
			baked_plant->get_meta(SNAME("plant_recipe"), Dictionary()) == p_recipe && baked_plant->can_instantiate();
}

Node3D *PlantFormation::_generate_plant(const Dictionary &p_recipe, String &r_error) {
	r_error.clear();
	if (_has_baked_recipe(p_recipe)) {
		Node *cached = baked_plant->instantiate();
		Node3D *result = Object::cast_to<Node3D>(cached);
		if (result) {
			if (plant_type == CAVE_VINES) {
				_apply_materials(result);
			}
			return result;
		}
		if (cached) {
			memdelete(cached);
		}
	}
	if (plant_type == PLANT_LIBRARY) {
		Dictionary stats;
		return CrimsonPlantVariationLibrary::generate(p_recipe, stats, r_error);
	}

	Ref<ArrayMesh> mesh = CrimsonPlantVariationGenerator::generate_cave_vines(p_recipe, root_material, leaf_material);
	if (mesh.is_null() || mesh->get_surface_count() == 0) {
		r_error = TTR("Could not generate the cave vines.");
		return nullptr;
	}
	// Keep the mesh shareable among instances and bind the editable node materials on each instance.
	for (int surface = 0; surface < mesh->get_surface_count(); ++surface) {
		mesh->surface_set_material(surface, Ref<Material>());
	}
	Node3D *result = make_cave_plant(mesh);
	_apply_materials(result);
	return result;
}

void PlantFormation::refresh_plant() {
	set_process_internal(false);
	const Dictionary recipe = _get_recipe();
	Node3D *generated_plant = get_generated_plant();
	// Node duplication copies ownerless children, but the duplicate has its own generated ID.
	Vector<Node *> copied_previews;
	for (Node *child : iterate_children()) {
		if (child != generated_plant && !child->get_owner() && child->has_meta(SNAME("_crimson_generated_plant"))) {
			copied_previews.push_back(child);
		}
	}
	for (Node *preview : copied_previews) {
		memdelete(preview);
	}
	if (generated_plant && displayed_recipe == recipe) {
		generated_plant->show();
		return;
	}
	if (plant_type == CAVE_VINES) {
		_prepare_vine_materials();
	}
	Node3D *plant = _generate_plant(recipe, generation_error);
	if (generated_plant) {
		memdelete(generated_plant);
	}
	generated_plant_id = plant ? plant->get_instance_id() : ObjectID();
	displayed_recipe = recipe;
	if (plant) {
		plant->set_meta(SNAME("_crimson_generated_plant"), true);
		add_child(plant);
	}
	update_gizmos();
	update_configuration_warnings();
}

Node3D *PlantFormation::get_generated_plant() const {
	Node3D *plant = ObjectDB::get_instance<Node3D>(generated_plant_id);
	return plant && plant->get_parent() == this ? plant : nullptr;
}

String PlantFormation::get_generation_error() const {
	return generation_error;
}

PackedStringArray PlantFormation::get_configuration_warnings() const {
	PackedStringArray warnings = Node3D::get_configuration_warnings();
	if (!generation_error.is_empty()) {
		warnings.push_back(generation_error);
	}
	return warnings;
}

Error PlantFormation::_bake_plant() {
	const Dictionary recipe = _get_recipe();
	if (_has_baked_recipe(recipe)) {
		return OK;
	}
	Node3D *plant = get_generated_plant();
	const bool needs_temporary_plant = !plant || displayed_recipe != recipe;
	if (needs_temporary_plant) {
		// The editor sends PRE_SAVE while the scene subtree is locked against child changes.
		if (plant_type == CAVE_VINES) {
			_prepare_vine_materials();
		}
		plant = _generate_plant(recipe, generation_error);
	}
	if (!plant) {
		baked_plant.unref();
		return ERR_CANT_CREATE;
	}
	Ref<PackedScene> packed;
	packed.instantiate();
	Node3D *geometry = plant;
	if (plant_type == CAVE_VINES) {
		// The node stores its materials separately, so changing them leaves this shared geometry valid.
		const MeshInstance3D *instance = plant->get_child_count() > 0 ? Object::cast_to<MeshInstance3D>(plant->get_child(0)) : nullptr;
		if (!instance || instance->get_mesh().is_null()) {
			if (needs_temporary_plant) {
				memdelete(plant);
			}
			return ERR_CANT_CREATE;
		}
		geometry = make_cave_plant(instance->get_mesh());
	}
	const Error error = packed->pack(geometry);
	if (geometry != plant) {
		memdelete(geometry);
	}
	if (needs_temporary_plant) {
		memdelete(plant);
	}
	if (error != OK) {
		return error;
	}
	packed->set_meta(SNAME("plant_cache_version"), plant_type == CAVE_VINES ? CAVE_VINE_CACHE_VERSION : PLANT_CACHE_VERSION);
	packed->set_meta(SNAME("plant_recipe"), recipe);
	baked_plant = packed;
	return OK;
}

Error PlantFormation::save_plant_scene(const String &p_path) {
	ERR_FAIL_COND_V(!p_path.begins_with("res://") || p_path.simplify_path() != p_path || p_path.get_extension().to_lower() != "tscn", ERR_INVALID_PARAMETER);
	const Error baked = _bake_plant();
	if (baked != OK) {
		return baked;
	}
	PlantFormation *asset = memnew(PlantFormation);
	asset->set_name(get_name());
	asset->set_rotation_order(get_rotation_order());
	asset->set_transform(Transform3D(get_transform().basis, Vector3()));
	asset->set_visible(is_visible());
	asset->plant_type = plant_type;
	asset->seed = seed;
	asset->overrides = overrides.duplicate(true);
	asset->root_material = root_material;
	asset->leaf_material = leaf_material;
	asset->baked_plant = baked_plant;
	const Error result = CrimsonPlantVariationLibrary::save(asset, p_path);
	memdelete(asset);
	return result;
}

void PlantFormation::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE:
		case NOTIFICATION_SCENE_INSTANTIATED:
			refresh_plant();
			break;
		case NOTIFICATION_EDITOR_PRE_SAVE:
			_bake_plant();
			break;
		case NOTIFICATION_INTERNAL_PROCESS:
			if (Time::get_singleton()->get_ticks_msec() >= rebuild_at) {
				refresh_plant();
			}
			break;
		case NOTIFICATION_EXIT_TREE:
			set_process_internal(false);
			break;
	}
}

bool PlantFormation::_set(const StringName &p_name, const Variant &p_value) {
	if (p_name == SNAME("root_material") || p_name == SNAME("leaf_material")) {
		Ref<Material> &target = p_name == SNAME("root_material") ? root_material : leaf_material;
		target = p_value;
		Node3D *generated_plant = get_generated_plant();
		const bool displaying_vines = generated_plant && int(displayed_recipe.get(SNAME("plant_type"), -1)) == CAVE_VINES;
		if (plant_type == CAVE_VINES && (is_inside_tree() || displaying_vines)) {
			_prepare_vine_materials();
			if (displaying_vines) {
				_apply_materials(generated_plant);
			}
		}
		return true;
	}
	StringName key = p_name;
	Variant value = p_value;
	if (const PlantRange *range = find_plant_range(p_name)) {
		const double number = p_value;
		if (!Math::is_finite(number)) {
			return false;
		}
		value = range->value(number);
	} else if (p_name == SNAME("form")) {
		key = family_form_key(_get_family());
	} else if (p_name == SNAME("appearance")) {
		const String selected = p_value;
		if (selected != "normal" && selected != "snowy") {
			return false;
		}
	} else if (p_name == SNAME("season")) {
		const String selected = p_value;
		if (selected != "summer" && selected != "autumn" && selected != "winter") {
			return false;
		}
	} else if (p_name == SNAME("receive_weather") || p_name == SNAME("wind_enabled")) {
		value = bool(p_value);
	} else if (p_name == SNAME("wind_height_weights")) {
		if (p_value.get_type() != Variant::DICTIONARY) {
			return false;
		}
		value = Dictionary(p_value).duplicate(true);
	} else if (p_name != SNAME("family")) {
		return false;
	}
	if (overrides.get(key, Variant()) != value) {
		overrides[key] = value;
		_queue_rebuild();
		if (p_name == SNAME("family")) {
			notify_property_list_changed();
		}
	}
	return true;
}

bool PlantFormation::_get(const StringName &p_name, Variant &r_value) const {
	if (p_name == SNAME("root_material")) {
		r_value = root_material;
	} else if (p_name == SNAME("leaf_material")) {
		r_value = leaf_material;
	} else if (p_name == SNAME("family")) {
		r_value = _get_family();
	} else if (p_name == SNAME("form")) {
		r_value = overrides.get(family_form_key(_get_family()), String());
	} else if (p_name == SNAME("appearance")) {
		r_value = overrides.get(p_name, "normal");
	} else if (p_name == SNAME("season")) {
		r_value = overrides.get(p_name, "summer");
	} else if (p_name == SNAME("receive_weather") || p_name == SNAME("wind_enabled")) {
		r_value = overrides.get(p_name, true);
	} else if (p_name == SNAME("wind_height_weights")) {
		r_value = overrides.get(p_name, Dictionary());
	} else if (const PlantRange *range = find_plant_range(p_name)) {
		r_value = overrides.get(p_name, range->value(range->initial));
	} else {
		return false;
	}
	return true;
}

void PlantFormation::_get_property_list(List<PropertyInfo> *p_list) const {
	auto range_property = [&](const PlantRange &p_range) {
		const String hint = vformat("%s,%s,%s", String::num(p_range.minimum), String::num(p_range.maximum), String::num(p_range.step));
		const String suffix = *p_range.suffix ? vformat(",suffix:%s", String(p_range.suffix)) : String();
		p_list->push_back(PropertyInfo(p_range.integral ? Variant::INT : Variant::FLOAT, p_range.name, PROPERTY_HINT_RANGE, hint + suffix, PROPERTY_USAGE_EDITOR));
	};
	if (plant_type == CAVE_VINES) {
		p_list->push_back(PropertyInfo(Variant::NIL, TTRC("Cave Vines"), PROPERTY_HINT_NONE, "", PROPERTY_USAGE_GROUP));
		for (const PlantRange &range : VINE_RANGES) {
			range_property(range);
		}
	}
	const uint32_t material_usage = plant_type == CAVE_VINES ? PROPERTY_USAGE_DEFAULT : PROPERTY_USAGE_STORAGE;
	const String materials = "BaseMaterial3D,ShaderMaterial";
	p_list->push_back(PropertyInfo(Variant::OBJECT, "root_material", PROPERTY_HINT_RESOURCE_TYPE, materials, material_usage));
	p_list->push_back(PropertyInfo(Variant::OBJECT, "leaf_material", PROPERTY_HINT_RESOURCE_TYPE, materials, material_usage));

	if (plant_type == PLANT_LIBRARY) {
		p_list->push_back(PropertyInfo(Variant::NIL, TTRC("Plant Library"), PROPERTY_HINT_NONE, "", PROPERTY_USAGE_GROUP));
		String family_hint;
		String form_hint = choice_hint("", TTR("Any Form"));
		const String family = _get_family();
		for (const Variant &entry : library_manifest(true)) {
			const Dictionary row = entry;
			const String id = row["preset"];
			family_hint += choice_hint(id, row["label"]);
			if (id == family) {
				const Array forms = row["forms"];
				for (const Variant &variant : forms) {
					const Dictionary form = variant;
					form_hint += choice_hint(form["id"], form["label"]);
				}
			}
		}
		p_list->push_back(PropertyInfo(Variant::STRING, "family", PROPERTY_HINT_ENUM, family_hint, PROPERTY_USAGE_EDITOR));
		p_list->push_back(PropertyInfo(Variant::STRING, "form", PROPERTY_HINT_ENUM, form_hint, PROPERTY_USAGE_EDITOR));
		p_list->push_back(PropertyInfo(Variant::STRING, "appearance", PROPERTY_HINT_ENUM, ";normal/Normal;snowy/Snowy", PROPERTY_USAGE_EDITOR));
		p_list->push_back(PropertyInfo(Variant::STRING, "season", PROPERTY_HINT_ENUM, ";summer/Summer;autumn/Autumn;winter/Winter", PROPERTY_USAGE_EDITOR));
		for (const PlantRange &range : LIBRARY_RANGES) {
			range_property(range);
		}
		p_list->push_back(PropertyInfo(Variant::BOOL, "receive_weather", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_EDITOR));
		p_list->push_back(PropertyInfo(Variant::BOOL, "wind_enabled", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_EDITOR));
		p_list->push_back(PropertyInfo(Variant::DICTIONARY, "wind_height_weights", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_EDITOR));
	}
}

bool PlantFormation::_property_can_revert(const StringName &p_name) const {
	Variant value;
	return _property_get_revert(p_name, value);
}

bool PlantFormation::_property_get_revert(const StringName &p_name, Variant &r_value) const {
	if (const PlantRange *range = find_plant_range(p_name)) {
		r_value = range->value(range->initial);
	} else if (p_name == SNAME("form")) {
		r_value = String();
	} else if (p_name == SNAME("appearance")) {
		r_value = "normal";
	} else if (p_name == SNAME("season")) {
		r_value = "summer";
	} else if (p_name == SNAME("receive_weather") || p_name == SNAME("wind_enabled")) {
		r_value = true;
	} else if (p_name == SNAME("wind_height_weights")) {
		r_value = Dictionary();
	} else {
		return false;
	}
	return true;
}

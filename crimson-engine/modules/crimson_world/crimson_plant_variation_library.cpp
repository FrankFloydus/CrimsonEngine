#include "crimson_plant_variation_library.h"

#include "crimson_foliage_type.h"
#include "crimson_plant_variation_generator.h"

#include "core/io/file_access.h"
#include "core/io/json.h"
#include "core/io/resource_loader.h"
#include "core/io/resource_saver.h"
#include "core/math/math_funcs.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/3d/legacy_specular_material_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/packed_scene.h"

namespace {

constexpr const char *LIBRARY_ROOT = "res://vegetation/";
constexpr const char *MANIFEST_PATH = "res://vegetation/manifest.json";

Array library_assets() {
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

void collect_meshes(Node *p_node, const Transform3D &p_parent, Vector<Pair<MeshInstance3D *, Transform3D>> &r_meshes) {
	Transform3D transform = p_parent;
	if (const Node3D *spatial = Object::cast_to<Node3D>(p_node)) {
		transform *= spatial->get_transform();
	}
	if (MeshInstance3D *mesh = Object::cast_to<MeshInstance3D>(p_node)) {
		if (mesh->get_mesh().is_valid()) {
			r_meshes.push_back({ mesh, transform });
		}
	}
	for (int i = 0; i < p_node->get_child_count(); ++i) {
		collect_meshes(p_node->get_child(i), transform, r_meshes);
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

bool stem(const String &p_role) {
	return p_role.to_lower().contains("stem") || p_role.to_lower().contains("wood") || p_role.to_lower().contains("bark");
}

Ref<LegacySpecularMaterial3D> variation_material(const Ref<Material> &p_source, const String &p_role, const String &p_preset, const String &p_season,
		const Dictionary &p_asset, float p_height_scale) {
	const Ref<LegacySpecularMaterial3D> existing = p_source;
	Ref<LegacySpecularMaterial3D> result;
	if (existing.is_valid()) {
		result = existing->duplicate();
	} else {
		result.instantiate();
		result->set_specular_enabled(false);
		const Ref<BaseMaterial3D> source = p_source;
		if (source.is_valid()) {
			result->set_albedo_color(source->get_albedo());
			result->set_albedo_texture(source->get_texture(BaseMaterial3D::TEXTURE_ALBEDO));
			result->set_vertex_color_use_as_albedo(source->get_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR));
			result->set_normal_enabled(source->get_feature(BaseMaterial3D::FEATURE_NORMAL_MAPPING));
			result->set_normal_texture(source->get_texture(BaseMaterial3D::TEXTURE_NORMAL));
			result->set_normal_scale(source->get_normal_scale());
			result->set_uv1_scale(source->get_uv1_scale());
			result->set_uv1_offset(source->get_uv1_offset());
			result->set_two_sided(source->get_cull_mode() == BaseMaterial3D::CULL_DISABLED);
			result->set_alpha_scissor_enabled(source->get_transparency() == BaseMaterial3D::TRANSPARENCY_ALPHA_SCISSOR);
			result->set_alpha_scissor_threshold(source->get_alpha_scissor_threshold());

			if (source->get_feature(BaseMaterial3D::FEATURE_EMISSION)) {
				result->set_emission_enabled(true);
				result->set_emission_color(source->get_emission());
				result->set_emission_texture(source->get_texture(BaseMaterial3D::TEXTURE_EMISSION));
				result->set_emission_energy(source->get_emission_energy_multiplier());
			}
		}

		const Dictionary wind = p_asset.get("wind", Dictionary());
		const float response = wind.get("windStrength", 0.0f);
		if (Math::is_finite(response) && response > 0.0f) {
			const bool tree = String(p_asset.get("category", "")) == "trees";
			result->set_wind_enabled(true);
			result->set_wind_strength(response * (tree ? 0.12f : 0.2857142857f));
			result->set_wind_plant_height(p_asset.get("height", 1.0f));
			result->set_wind_speed(wind.get("windSpeed", 1.0f));
		}
	}
	result->set_name(p_role);
	if (result->is_wind_enabled()) {
		result->set_wind_plant_height(result->get_wind_plant_height() * p_height_scale);
		result->set_wind_root_height(result->get_wind_root_height() * p_height_scale);
	}

	if (!stem(p_role)) {
		if (p_season == "autumn" && deciduous_winter(p_preset)) {
			result->set_albedo_color(result->get_albedo_color() * Color(1.0f, 0.76f, 0.49f, 1.0f));
		}
		result->set_foliage_soft_lighting_enabled(true);
		result->set_foliage_soft_lighting_mask(result->get_albedo_texture());
		const float rolloff = conifer(p_preset) ? 8.0f : p_preset == "aspen" ? 2.0f : 0.2f;
		result->set_foliage_soft_lighting_rolloff(rolloff);
	}
	if (result->is_alpha_scissor_enabled()) {
		if (p_preset.contains("pine")) {
			result->set_alpha_scissor_threshold(112.0f / 255.0f);
		} else if (p_preset == "aspen") {
			result->set_alpha_scissor_threshold(80.0f / 255.0f);
		}
	}
	return result;
}

} // namespace

Array CrimsonPlantVariationLibrary::catalogue() {
	Dictionary entries;
	for (const Variant &item : library_assets()) {
		if (item.get_type() != Variant::DICTIONARY) {
			continue;
		}
		const Dictionary asset = item;
		if (String(asset.get("seasonFolder", "")) != "normal") {
			continue;
		}
		const String preset = asset.get("preset", "");
		if (preset.is_empty()) {
			continue;
		}
		Dictionary row = entries.get(preset, Dictionary());
		if (row.is_empty()) {
			row["preset"] = preset;
			row["label"] = asset.get("label", preset.capitalize());
			row["category"] = asset.get("category", "plants");
			row["height"] = asset.get("height", 1.0);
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
	if (!Math::is_finite(fraction) || !Math::is_finite(height) || !Math::is_finite(spread)) {
		r_error = "Height, spread and foliage budget must be finite.";
		return nullptr;
	}

	Array choices;
	for (const Variant &item : library_assets()) {
		if (item.get_type() != Variant::DICTIONARY) {
			continue;
		}
		const Dictionary row = item;
		if (String(row.get("preset", "")) == preset && String(row.get("seasonFolder", "")) == appearance &&
				(form.is_empty() || String(row.get("variant", "")) == form)) {
			choices.push_back(row);
		}
	}
	if (choices.is_empty()) {
		r_error = "No Flora mesh matches this species, form and appearance.";
		return nullptr;
	}
	const Dictionary selected = choices[int(seed % choices.size())];
	const String source_path = String(LIBRARY_ROOT).path_join(selected["relativePath"]);
	const Ref<PackedScene> packed = ResourceLoader::load(source_path, "PackedScene");
	if (packed.is_null()) {
		r_error = "Crimson could not load " + source_path;
		return nullptr;
	}
	Node *source_root = packed->instantiate();
	if (!source_root) {
		r_error = "The selected Flora resource could not be instantiated.";
		return nullptr;
	}
	Vector<Pair<MeshInstance3D *, Transform3D>> meshes;
	collect_meshes(source_root, Transform3D(), meshes);

	Node3D *result = memnew(Node3D);
	result->set_name(String(selected.get("label", preset.capitalize())).validate_node_name());
	result->set_meta("flora_variation", p_options.duplicate(true));
	result->set_meta("flora_source", source_path);
	const Array surface_info = selected.get("surfaces", Array());
	int source_triangles = 0;
	int output_triangles = 0;
	int source_leaf_triangles = 0;
	int output_leaf_triangles = 0;

	for (int i = 0; i < meshes.size(); ++i) {
		const MeshInstance3D *instance = meshes[i].first;
		const Ref<ArrayMesh> source_mesh = instance->get_mesh();
		if (source_mesh.is_null()) {
			continue;
		}
		Vector<Ref<Material>> materials;
		for (int s = 0; s < source_mesh->get_surface_count(); ++s) {
			const Ref<Material> effective = instance->get_active_material(s);
			materials.push_back(effective);
			source_triangles += triangle_count(source_mesh, s);
		}
		int source_canopy = 0;
		int output_canopy = 0;
		Ref<ArrayMesh> generated = CrimsonPlantVariationGenerator::generate(source_mesh, seed + uint64_t(i), fraction, height, spread, source_canopy, output_canopy, materials);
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
		for (int s = 0; s < generated->get_surface_count(); ++s) {
			String role = generated->surface_get_name(s);
			if (meshes.size() == 1 && s < surface_info.size()) {
				const Dictionary authored_surface = surface_info[s];
				role = authored_surface.get("name", role);
			}
			if (leafless && !stem(role)) {
				output_leaf_triangles -= triangle_count(generated, s);
				continue;
			}
			if (leafless) {
				finished->add_surface_from_arrays(generated->surface_get_primitive_type(s), generated->surface_get_arrays(s));
				finished->surface_set_name(finished->get_surface_count() - 1, role);
			}
			const int output_surface = leafless ? finished->get_surface_count() - 1 : s;
			const Ref<LegacySpecularMaterial3D> material = variation_material(generated->surface_get_material(s), role, preset, season, selected, height);
			finished->surface_set_material(output_surface, material);
			wind_margin = MAX(wind_margin, material->get_wind_cull_margin());
			output_triangles += triangle_count(finished, output_surface);
		}
		if (finished->get_surface_count() == 0) {
			continue;
		}
		MeshInstance3D *copy = memnew(MeshInstance3D);
		copy->set_name(instance->get_name());
		copy->set_mesh(finished);
		copy->set_transform(meshes[i].second);
		copy->set_extra_cull_margin(wind_margin);
		result->add_child(copy, true);
		copy->set_owner(result);
	}
	memdelete(source_root);
	if (result->get_child_count() == 0) {
		memdelete(result);
		r_error = "The selected source did not produce a plant mesh.";
		return nullptr;
	}
	r_stats["source_triangles"] = source_triangles;
	r_stats["output_triangles"] = output_triangles;
	r_stats["source_foliage_triangles"] = source_leaf_triangles;
	r_stats["output_foliage_triangles"] = MAX(0, output_leaf_triangles);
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
		Ref<CrimsonFoliageType> type;
		type.instantiate();
		type->set_name(p_generated->get_name());
		type->set_source(scene);
		return ResourceSaver::save(type, p_path);
	}
	return ERR_FILE_UNRECOGNIZED;
}

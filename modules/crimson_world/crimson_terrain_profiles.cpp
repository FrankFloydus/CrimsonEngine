#include "crimson_terrain_profiles.h"

#include "crimson_terrain.h"
#include "crimson_terrain_profile_textures.h"
#include "crimson_terrain_region_mask.h"
#ifdef TOOLS_ENABLED
#include "streaming_world.h"

#include "core/os/thread.h"
#endif

#include "scene/resources/image_texture.h"
#include "scene/resources/weather_material_3d.h"

const Node *crimson_terrain_region_map(const Terrain &p_terrain) {
	const Node *partition = p_terrain.get_parent();
	const Node *level = partition ? partition->get_parent() : nullptr;
	return level ? level->get_node_or_null(NodePath("ClimateRegions")) : nullptr;
}

namespace {
// One row per profile. Columns 0..8 contain its rules. Each surface then
// uses five texels, keeping the sampler count independent of the region count.
constexpr int RULE_COLUMNS = 9;
constexpr int SLOT_COLUMNS = 5;
constexpr int SLOT_COUNT = 8;

struct ProfileBinding : RefCounted {
	CrimsonRegionMask mask;
	Vector<Ref<TerrainAutoMaterial>> profiles;
	Vector<Ref<BaseMaterial3D>> surfaces;
	CrimsonProfileTextures textures;
	Ref<ImageTexture> parameters;
	Vector2 origin;
	int count = 0;
	bool generated = false;
	ObjectID source;
	ObjectID region_node;
#ifdef TOOLS_ENABLED
	Ref<TerrainAutoMaterial> kit_default;
#endif
};

// A generated paint layer stores one of the same PBR descriptors used by
// the legacy automatic material, without allocating a procedural profile.
void write_surface(const Ref<Image> &p_table, int p_row, int p_column, const Ref<BaseMaterial3D> &p_material, Vector<Ref<BaseMaterial3D>> &r_materials) {
	int index = r_materials.find(p_material);
	if (index < 0) {
		index = r_materials.size();
		r_materials.push_back(p_material);
	}
	const Ref<WeatherMaterial3D> weather = p_material;
	const Vector3 scale = p_material->get_uv1_scale();
	const Vector3 offset = p_material->get_uv1_offset();
	const bool normal = p_material->get_feature(BaseMaterial3D::FEATURE_NORMAL_MAPPING) && p_material->get_texture(BaseMaterial3D::TEXTURE_NORMAL).is_valid();
	const bool relief = !normal && bool(p_material->get_meta(SNAME("crimson_terrain_normal_from_diffuse"), false));
	const float angle = weather.is_valid() ? -weather->get_uv1_rotation() : 0;
	const Color tint = p_material->get_albedo().srgb_to_linear();
	p_table->set_pixel(p_column, p_row, Color(scale.x, scale.y, scale.z, index));
	p_table->set_pixel(p_column + 1, p_row, Color(tint.r, tint.g, tint.b, normal ? p_material->get_normal_scale() : 0));
	p_table->set_pixel(p_column + 2, p_row, Color(p_material->get_roughness(), p_material->get_metallic(),
			p_material->get_specular_mode() == BaseMaterial3D::SPECULAR_DISABLED ? 0 : p_material->get_specular(), weather.is_valid() && weather->is_weather_enabled()));
	p_table->set_pixel(p_column + 3, p_row, Color(offset.x, offset.y, offset.z, p_material->get_flag(BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR)));
	p_table->set_pixel(p_column + 4, p_row, Color(Math::cos(angle), Math::sin(angle), relief, bool(p_material->get_meta(SNAME("crimson_terrain_height_alpha"), false))));
}

void write_profile(const Ref<Image> &p_table, int p_row, const Ref<TerrainAutoMaterial> &p_profile, Vector<Ref<BaseMaterial3D>> &r_materials) {
	const TerrainAutoMaterial &profile = **p_profile;
	const Dictionary d = profile.get_details();
	const auto read = [&](const char *p_key) { return float(d[p_key]); };
	const Vector2 slope = profile.get_slope_degrees();
	const Vector2 height = profile.get_rock_elevation();
	const Vector2 distance = profile.get_far_blend();
	p_table->set_pixel(0, p_row, Color(slope.x, slope.y, profile.get_pattern_scale(), profile.get_transition_breakup()));
	p_table->set_pixel(1, p_row, Color(height.x, height.y, profile.is_rock_elevation_enabled(), profile.get_ground_cover_amount()));
	p_table->set_pixel(2, p_row, Color(profile.get_shore_height(), read("shore_fade"), read("shore_noise"), read("shore_max_angle")));
	p_table->set_pixel(3, p_row, Color(read("soil_angle"), read("soil_fade"), read("soil_patches"), read("wetness")));
	p_table->set_pixel(4, p_row, Color(read("scree_angle"), read("scree_width"), read("scree_amount"), read("rock_b_amount")));
	p_table->set_pixel(5, p_row, Color(read("strata_amount"), read("strata_scale"), read("strata_warp"), profile.get_macro_variation()));
	p_table->set_pixel(6, p_row, Color(read("snow_line"), read("snow_fade"), read("snow_noise"), read("snow_max_angle")));
	p_table->set_pixel(7, p_row, Color(distance.x, distance.y, profile.get_height_blend(), read("snow_cover")));
	const Ref<BaseMaterial3D> slots[SLOT_COUNT] = {
		profile.get_base_material(), profile.get_ground_cover_material(), profile.get_soil_material(), profile.get_mud_material(),
		profile.get_scree_material(), profile.get_rock_material(), profile.get_rock_b_material(), profile.get_snow_material()
	};
	int enabled = 0;
	for (int i = 0; i < SLOT_COUNT; ++i) {
		const Ref<BaseMaterial3D> &m = slots[i];
		if (m.is_null()) {
			continue;
		}
		enabled |= 1 << i;
		write_surface(p_table, p_row, RULE_COLUMNS + SLOT_COLUMNS * i, m, r_materials);
	}
	p_table->set_pixel(8, p_row, Color(enabled, 0, 0, 0));
}

bool upload_surface_table(ProfileBinding &r_binding, const Ref<Image> &p_table, const Vector<Ref<BaseMaterial3D>> &p_surfaces) {
	if (p_surfaces.is_empty()) {
		return false;
	}
	if (r_binding.surfaces != p_surfaces) {
		const CrimsonProfileTextures textures = crimson_profile_textures(p_surfaces);
		if (textures.albedo.is_null() || textures.surface.is_null()) {
			return false;
		}
		r_binding.textures = textures;
		r_binding.surfaces = p_surfaces;
	}
	if (r_binding.parameters.is_valid() && r_binding.parameters->get_height() == p_table->get_height() && r_binding.parameters->get_width() == p_table->get_width()) {
		r_binding.parameters->update(p_table);
	} else {
		r_binding.parameters = ImageTexture::create_from_image(p_table);
	}
	r_binding.count = p_table->get_height();
	return true;
}

bool load_generated_paint(ProfileBinding &r_binding, const Ref<Resource> &p_data) {
	// An unpainted partition in a generated world still uses the manual
	// palette. It must not be re-rasterized from the editable region map.
	r_binding.generated = true;
	if (p_data.is_null()) {
		return true;
	}
	const Variant weights = p_data->get_meta(SNAME("weights"), Array());
	const Variant materials = p_data->get_meta(SNAME("materials"), Array());
	const Variant uv = p_data->get_meta(SNAME("uv"), false);
	if (weights.get_type() != Variant::ARRAY || materials.get_type() != Variant::ARRAY || uv.get_type() != Variant::VECTOR4) {
		return false;
	}
	const Array images = weights;
	const Array layers = materials;
	const Vector4 transform = uv;
	if (!transform.is_finite() || images.is_empty() || images.size() != layers.size() || images.size() > Image::MAX_HEIGHT) {
		return false;
	}
	Vector<Ref<Image>> masks;
	Vector<Ref<BaseMaterial3D>> surfaces;
	const Ref<Image> table = Image::create_empty(SLOT_COLUMNS, images.size(), false, Image::FORMAT_RGBAF);
	if (table.is_null()) {
		return false;
	}
	for (int i = 0; i < images.size(); ++i) {
		const Ref<Image> image = images[i];
		const Ref<BaseMaterial3D> material = layers[i];
		if (image.is_null() || image->is_empty() || image->get_format() != Image::FORMAT_R8 || material.is_null() ||
				(i > 0 && (image->get_size() != masks[0]->get_size() || image->has_mipmaps() != masks[0]->has_mipmaps()))) {
			return false;
		}
		masks.push_back(image);
		write_surface(table, i, 0, material, surfaces);
	}
	Ref<Texture2DArray> texture;
	texture.instantiate();
	if (texture->create_from_images(masks) != OK || !upload_surface_table(r_binding, table, surfaces)) {
		return false;
	}
	r_binding.mask.weights = texture;
	r_binding.mask.uv = transform;
	return true;
}

// Each resident material shares this small rules texture. Keep its identity
// and the rasterized region weights stable while a slider is dragged.
bool update_profile_table(ProfileBinding &r_binding, const String &p_path = String(), const Ref<TerrainAutoMaterial> &p_override = Ref<TerrainAutoMaterial>()) {
	const int rows = r_binding.profiles.size();
	if (!rows) {
		r_binding.count = 0;
		r_binding.parameters.unref();
		r_binding.textures = {};
		r_binding.surfaces.clear();
		return true;
	}
	Vector<Ref<BaseMaterial3D>> surfaces;
	Ref<Image> table = Image::create_empty(RULE_COLUMNS + SLOT_COUNT * SLOT_COLUMNS, rows, false, Image::FORMAT_RGBAF);
	for (int row = 0; row < rows; ++row) {
		const Ref<TerrainAutoMaterial> &source = r_binding.profiles[row];
		const bool replace = p_override.is_valid() && source->get_path() == p_path;
		write_profile(table, row, replace ? p_override : source, surfaces);
	}
	return upload_surface_table(r_binding, table, surfaces);
}

void bind_profile_table(const Ref<ShaderMaterial> &p_ground, const ProfileBinding &p_binding) {
	if (p_binding.generated) {
		p_ground->set_shader_parameter(SNAME("terrain_auto_enabled"), false);
	}
	p_ground->set_shader_parameter(SNAME("terrain_generated_count"), p_binding.generated ? p_binding.count : 0);
	p_ground->set_shader_parameter(SNAME("terrain_profile_count"), p_binding.generated ? 0 : p_binding.count);
	p_ground->set_shader_parameter(SNAME("terrain_region_count"), p_binding.count ? p_binding.mask.profiles.size() : 0);
	p_ground->set_shader_parameter(SNAME("terrain_profile_origin"), p_binding.origin);
	p_ground->set_shader_parameter(SNAME("terrain_region_uv"), p_binding.mask.uv);
	p_ground->set_shader_parameter(SNAME("terrain_profile_rules"), p_binding.parameters);
	p_ground->set_shader_parameter(SNAME("terrain_profile_albedo"), p_binding.textures.albedo);
	p_ground->set_shader_parameter(SNAME("terrain_profile_surface"), p_binding.textures.surface);
	p_ground->set_shader_parameter(SNAME("terrain_region_weights"), p_binding.mask.weights);
}

#ifdef TOOLS_ENABLED
bool update_kit_profiles(ProfileBinding &r_binding, const Ref<TerrainAutoMaterial> &p_local, const String &p_path, const Ref<TerrainAutoMaterial> &p_draft) {
	r_binding.source = p_local.is_valid() ? p_local->get_instance_id() : ObjectID();
	r_binding.profiles = r_binding.mask.profiles;
	const Ref<TerrainAutoMaterial> &fallback = p_local.is_valid() ? p_local : r_binding.kit_default;
	if (fallback.is_valid() && fallback->get_base_material().is_valid()) {
		r_binding.profiles.push_back(fallback);
	}
	return update_profile_table(r_binding, p_path, p_draft);
}
#endif
} // namespace

bool Terrain::_uses_generated_paint(const Ref<ShaderMaterial> &p_ground) const {
#ifdef TOOLS_ENABLED
	if (p_ground != preview_material && kit_region_surfaces.is_valid()) {
		return static_cast<ProfileBinding *>(kit_region_surfaces.ptr())->generated;
	}
#endif
	const Node *map = crimson_terrain_region_map(*this);
	return map && map->has_meta(SNAME("terrain_generated_paint"));
}

void Terrain::configure_automatic_profiles(const Ref<ShaderMaterial> &p_ground) const {
	const Node3D *partition = Object::cast_to<Node3D>(get_parent());
	const Vector3 placement = partition ? partition->get_position() : Vector3();
	const Vector2 origin(placement.x, placement.z);
#ifdef TOOLS_ENABLED
	// New streamed cells and palette refreshes use the current draft too.
	// Keep the authored ground used by the baker outside this cache.
	ProfileBinding *preview = p_ground == preview_material ? nullptr : static_cast<ProfileBinding *>(kit_region_surfaces.ptr());
	if (preview && preview->generated) {
		preview->origin = origin;
		bind_profile_table(p_ground, *preview);
		return;
	}
	if (p_ground->has_meta(SNAME("_terrain_kit_borders")) && auto_terrain_material.is_null()) {
		// Manual paint uses the world profile's distant repeats even when the
		// profile table supplies all automatic shading. Restore the terrain's
		// own settings when the preview explicitly removes that default.
		const Ref<TerrainAutoMaterial> fallback = preview ? preview->kit_default : get_world_auto_material();
		p_ground->set_shader_parameter(SNAME("terrain_auto_enabled"), fallback.is_valid() || auto_material_enabled);
		p_ground->set_shader_parameter(SNAME("terrain_far_blend"), fallback.is_valid() ? fallback->get_far_blend() : auto_far_blend);
	}
	if (preview) {
		const ObjectID local = auto_terrain_material.is_valid() ? auto_terrain_material->get_instance_id() : ObjectID();
		if (preview->source != local) {
			update_kit_profiles(*preview, auto_terrain_material, kit_profile_path, kit_profile_draft);
		}
		preview->origin = origin;
		bind_profile_table(p_ground, *preview);
		return;
	}
#endif
	const Node *map = crimson_terrain_region_map(*this);
	const ObjectID region_node = map ? map->get_instance_id() : ObjectID();
	ProfileBinding *binding = static_cast<ProfileBinding *>(automatic_surfaces.ptr());
	if (map && map->has_meta(SNAME("terrain_generated_paint"))) {
		const Variant saved = map->get_meta(SNAME("terrain_generated_paint"));
		const Ref<Resource> data = saved.get_type() == Variant::DICTIONARY ? Ref<Resource>(Dictionary(saved).get(storage_path, Variant())) : Ref<Resource>();
		const ObjectID source = data.is_valid() ? data->get_instance_id() : ObjectID();
		if (!binding || !binding->generated || binding->source != source || binding->region_node != region_node) {
			Ref<ProfileBinding> next;
			next.instantiate();
			next->source = source;
			next->region_node = region_node;
			if (!load_generated_paint(**next, data)) {
				ERR_PRINT(vformat("Invalid generated terrain paint for %s.", storage_path));
			}
			automatic_surfaces = next;
			binding = next.ptr();
		}
		binding->origin = origin;
		bind_profile_table(p_ground, *binding);
		return;
	}
	const Ref<TerrainAutoMaterial> effective = auto_terrain_material.is_valid() ? auto_terrain_material : get_world_auto_material();
	const ObjectID source = effective.is_valid() ? effective->get_instance_id() : ObjectID();
	if (!binding || binding->generated || binding->source != source || binding->region_node != region_node || binding->origin != origin) {
		Ref<ProfileBinding> next;
		next.instantiate();
		next->source = source;
		next->region_node = region_node;
		next->origin = origin;
		if (map && map->has_meta(SNAME("terrain_auto_regions"))) {
			next->mask = build_crimson_region_mask(map->get_meta(SNAME("terrain_auto_regions")), Rect2(origin, Vector2(get_cell_count()) * get_cell_size()));
		}
		next->profiles = next->mask.profiles;
		if (effective.is_valid() && effective->get_base_material().is_valid()) {
			next->profiles.push_back(effective);
		}
#ifdef TOOLS_ENABLED
		update_profile_table(**next, kit_profile_path, kit_profile_draft);
#else
		update_profile_table(**next);
#endif
		automatic_surfaces = next;
		binding = next.ptr();
	}
	bind_profile_table(p_ground, *binding);
}

#ifdef TOOLS_ENABLED
// The form owns an off-tree scratch Terrain. Reuse the production ground
// shader, profile packing and texture cache without loading a level or bake.
Ref<ShaderMaterial> Terrain::get_auto_material_sample(const Ref<TerrainAutoMaterial> &p_profile) {
	ERR_FAIL_COND_V(get_parent() || is_inside_tree() || auto_terrain_material.is_valid(), Ref<ShaderMaterial>());
	ERR_FAIL_COND_V(p_profile.is_null() || p_profile->get_base_material().is_null(), Ref<ShaderMaterial>());
	const Ref<ShaderMaterial> ground = _get_ground_material();
	ERR_FAIL_COND_V(automatic_surfaces.is_null(), Ref<ShaderMaterial>());
	ProfileBinding *binding = static_cast<ProfileBinding *>(automatic_surfaces.ptr());
	const CrimsonProfileTextures previous = binding->textures;
	binding->profiles = { p_profile };
	if (!update_profile_table(*binding)) {
		return Ref<ShaderMaterial>();
	}
	if (previous.albedo != binding->textures.albedo || previous.surface != binding->textures.surface) {
		configure_automatic_profiles(ground);
	}
	return ground;
}

bool Terrain::preview_generated_paint(const Ref<Resource> &p_data) {
	if (!Thread::is_main_thread() || !is_inside_tree()) {
		return false;
	}
	StreamingWorld *world = Object::cast_to<StreamingWorld>(get_parent());
	if (!world || !world->has_meta(SNAME("creation_kit_preview"))) {
		return false;
	}
	// Validate the full result before changing any resident surface. Even a
	// cleared result must override a previous generation on future cell loads.
	Ref<ProfileBinding> next;
	next.instantiate();
	if (!load_generated_paint(**next, p_data)) {
		return false;
	}
	kit_region_surfaces = next;
	for (const Ref<ShaderMaterial> &ground : world->get_kit_ground_materials()) {
		configure_automatic_profiles(ground);
	}
	return true;
}

bool Terrain::preview_region_materials(const Array &p_weights, const Array &p_profiles, const Vector4 &p_uv, const Ref<TerrainAutoMaterial> &p_world_default, bool p_active) {
	if (!Thread::is_main_thread() || !is_inside_tree()) {
		return false;
	}
	StreamingWorld *world = Object::cast_to<StreamingWorld>(get_parent());
	if (!world || !world->has_meta(SNAME("creation_kit_preview"))) {
		return false;
	}
	ProfileBinding *preview = static_cast<ProfileBinding *>(kit_region_surfaces.ptr());
	ProfileBinding *regular = static_cast<ProfileBinding *>(automatic_surfaces.ptr());
	if ((preview && preview->generated) || (regular && regular->generated)) {
		return !p_active;
	}
	if (!p_active) {
		if (!preview) {
			return true;
		}
		// The profile form may have edited or restored a draft while this
		// region preview was visible. Reuse the saved map and its weights.
		if (regular && !update_profile_table(*regular, kit_profile_path, kit_profile_draft)) {
			return false;
		}
		kit_region_surfaces.unref();
	} else {
		if (p_weights.size() != p_profiles.size() || !p_uv.is_finite() ||
				(p_world_default.is_valid() && p_world_default->get_base_material().is_null())) {
			return false;
		}
		Vector<Ref<Image>> images;
		Vector<Ref<TerrainAutoMaterial>> profiles;
		for (int i = 0; i < p_weights.size(); ++i) {
			const Ref<Image> image = p_weights[i];
			const Ref<TerrainAutoMaterial> profile = p_profiles[i];
			if (image.is_null() || image->is_empty() || image->get_format() != Image::FORMAT_R8 || image->has_mipmaps() ||
					(i > 0 && image->get_size() != images[0]->get_size()) || profile.is_null() || profile->get_base_material().is_null()) {
				return false;
			}
			images.push_back(image);
			profiles.push_back(profile);
		}
		// Each raster row has its own coverage. Never collapse regions that
		// happen to use the same material. A moved boundary needs only uploads.
		if (preview && preview->mask.profiles == profiles && preview->kit_default == p_world_default &&
				preview->mask.uv == p_uv && (images.is_empty() ||
						(preview->mask.weights->get_width() == images[0]->get_width() && preview->mask.weights->get_height() == images[0]->get_height()))) {
			for (int i = 0; i < images.size(); ++i) {
				preview->mask.weights->update_layer(images[i], i);
			}
			return true;
		}
		Ref<ProfileBinding> next;
		next.instantiate();
		next->mask.profiles = profiles;
		next->mask.uv = p_uv;
		next->kit_default = p_world_default;
		if (!images.is_empty()) {
			next->mask.weights.instantiate();
			if (next->mask.weights->create_from_images(images) != OK) {
				return false;
			}
		}
		// Reuse the expensive texture arrays across topology changes too.
		const ProfileBinding *previous = preview ? preview : regular;
		if (previous) {
			next->surfaces = previous->surfaces;
			next->textures = previous->textures;
		}
		if (!update_kit_profiles(**next, auto_terrain_material, kit_profile_path, kit_profile_draft)) {
			return false;
		}
		kit_region_surfaces = next;
	}
	for (const Ref<ShaderMaterial> &ground : world->get_kit_ground_materials()) {
		configure_automatic_profiles(ground);
	}
	return true;
}

bool Terrain::preview_auto_material(const String &p_path, const Ref<TerrainAutoMaterial> &p_draft) {
	StreamingWorld *world = Object::cast_to<StreamingWorld>(get_parent());
	ProfileBinding *binding = static_cast<ProfileBinding *>((kit_region_surfaces.is_valid() ? kit_region_surfaces : automatic_surfaces).ptr());
	if (!world || !world->has_meta(SNAME("creation_kit_preview")) || !is_inside_tree() || !binding ||
			p_path.get_base_dir() != "res://world/auto_materials" || p_path.get_extension() != "tres" ||
			p_path != p_path.simplify_path() || !p_path.get_file().get_basename().is_valid_filename() ||
			(p_draft.is_valid() && p_draft->get_base_material().is_null())) {
		return false;
	}
	bool assigned = false;
	for (const Ref<TerrainAutoMaterial> &profile : binding->profiles) {
		if (profile->get_path() == p_path) {
			assigned = true;
			break;
		}
	}
	if (!assigned) {
		// A boundary can temporarily move outside this partition. Keep the
		// current form draft until it is explicitly saved or restored.
		if (p_draft.is_valid()) {
			kit_profile_path = p_path;
			kit_profile_draft = p_draft;
		} else if (kit_profile_path == p_path) {
			kit_profile_path.clear();
			kit_profile_draft.unref();
		}
		return false;
	}
	// A save/restore for a different record must not dismiss the active draft.
	const bool keep_draft = p_draft.is_null() && kit_profile_draft.is_valid() && kit_profile_path != p_path;
	const CrimsonProfileTextures previous = binding->textures;
	Ref<TerrainAutoMaterial> replacement = keep_draft ? kit_profile_draft : p_draft;
	if (replacement.is_null()) {
		// A saved record is reloaded by the worker before it clears the draft.
		// Never replace the assigned resource, modify history or mark terrain dirty.
		replacement = ResourceCache::get_ref(p_path);
	}
	if (!update_profile_table(*binding, keep_draft ? kit_profile_path : p_path, replacement)) {
		return false;
	}
	if (!keep_draft) {
		kit_profile_path = p_draft.is_valid() ? p_path : String();
		kit_profile_draft = p_draft;
	}
	if (previous.albedo != binding->textures.albedo || previous.surface != binding->textures.surface) {
		for (const Ref<ShaderMaterial> &material : world->get_kit_ground_materials()) {
			configure_automatic_profiles(material);
		}
	}
	return true;
}
#endif

Ref<ShaderMaterial> crimson_persistent_ground(const Ref<ShaderMaterial> &p_ground) {
	// Profile textures and masks are shared runtime caches. StreamingWorld
	// reconstructs them from the external records after any region change.
	if (int(p_ground->get_shader_parameter(SNAME("terrain_profile_count"))) == 0 &&
			int(p_ground->get_shader_parameter(SNAME("terrain_generated_count"))) == 0) {
		return p_ground;
	}
	Ref<ShaderMaterial> saved = p_ground->duplicate();
	saved->set_shader_parameter(SNAME("terrain_generated_count"), 0);
	saved->set_shader_parameter(SNAME("terrain_profile_count"), 0);
	saved->set_shader_parameter(SNAME("terrain_region_count"), 0);
	for (const char *key : { "terrain_profile_rules", "terrain_profile_albedo", "terrain_profile_surface", "terrain_region_weights" }) {
		saved->set_shader_parameter(key, Variant());
	}
	return saved;
}

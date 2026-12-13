#include "crimson_foliage_asset_picker.h"

#ifdef TOOLS_ENABLED

#include "crimson_plant_variation_library.h"

#include "core/config/project_settings.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/templates/hash_set.h"
#include "editor/file_system/editor_file_system.h"
#include "editor/themes/editor_scale.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/item_list.h"
#include "scene/gui/label.h"
#include "scene/gui/line_edit.h"
#include "scene/gui/scroll_bar.h"
#include "scene/resources/texture.h"

namespace {

constexpr const char *ASSET_FOLDERS_SETTING = "dread/foliage/asset_folders";
constexpr const char *LEGACY_ASSET_FOLDERS_SETTING = "crimson/foliage/asset_folders";

bool matches_foliage_search(const String &p_text, const PackedStringArray &p_words) {
	for (const String &word : p_words) {
		if (!p_text.contains(word)) {
			return false;
		}
	}
	return true;
}

void find_foliage_assets(EditorFileSystemDirectory *p_directory, const HashSet<String> &p_roots, bool p_inside_root, HashMap<String, String> &r_names) {
	const bool inside_root = p_inside_root || p_roots.has(p_directory->get_path());
	for (int i = 0; i < p_directory->get_file_count(); ++i) {
		const StringName type = ClassDB::get_compatibility_remapped_class(p_directory->get_file_type(i));
		if (type == SNAME("FoliageType") || (inside_root && (type == SNAME("PackedScene") || ClassDB::is_parent_class(type, SNAME("Mesh"))))) {
			const String path = p_directory->get_file_path(i);
			r_names.insert(path, path.get_file().get_basename().capitalize());
		}
	}
	for (int i = 0; i < p_directory->get_subdir_count(); ++i) {
		find_foliage_assets(p_directory->get_subdir(i), p_roots, inside_root, r_names);
	}
}

} // namespace

CrimsonFoliageAssetPicker::CrimsonFoliageAssetPicker(const Callable &p_asset_selected, const Callable &p_browse_files, const Callable &p_previews_requested) :
		asset_selected(p_asset_selected),
		browse_files(p_browse_files),
		previews_requested(p_previews_requested) {
	const PackedStringArray default_folders{ CrimsonPlantVariationLibrary::get_model_vegetation_root(), "res://vegetation", "res://world/foliage" };
	ProjectSettings *settings = ProjectSettings::get_singleton();
	if (!settings->has_setting(ASSET_FOLDERS_SETTING) && settings->has_setting(LEGACY_ASSET_FOLDERS_SETTING)) {
		settings->set_setting(ASSET_FOLDERS_SETTING, settings->get_setting(LEGACY_ASSET_FOLDERS_SETTING));
	}
	GLOBAL_DEF_BASIC(ASSET_FOLDERS_SETTING, default_folders);
	set_name("FoliageAssetPicker");
	set_title(TTRC("Add Foliage"));
	VBoxContainer *content = memnew(VBoxContainer);
	content->add_theme_constant_override(SNAME("separation"), 6 * EDSCALE);
	add_child(content);

	search = memnew(LineEdit);
	search->set_name("FoliagePickerSearch");
	search->set_placeholder(TTRC("Find foliage assets"));
	search->set_accessibility_name(TTRC("Search available foliage assets"));
	search->set_clear_button_enabled(true);
	search->connect(SceneStringName(text_changed), callable_mp(this, &CrimsonFoliageAssetPicker::_refresh_results));
	search->connect(SNAME("text_submitted"), callable_mp(this, &CrimsonFoliageAssetPicker::_submit));
	content->add_child(search);

	results = memnew(ItemList);
	results->set_name("FoliagePickerResults");
	results->set_accessibility_name(TTRC("Available foliage assets"));
	results->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	results->set_fixed_icon_size(Size2i(44, 44) * EDSCALE);
	results->set_icon_mode(ItemList::ICON_MODE_LEFT);
	results->connect(SNAME("item_activated"), callable_mp(this, &CrimsonFoliageAssetPicker::_activate));
	results->connect(SceneStringName(resized), callable_mp(this, &CrimsonFoliageAssetPicker::_request_previews));
	results->get_v_scroll_bar()->connect(SceneStringName(value_changed), callable_mp(this, &CrimsonFoliageAssetPicker::_request_previews).unbind(1));
	content->add_child(results);

	empty = memnew(Label);
	empty->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);
	content->add_child(empty);

	HBoxContainer *actions = memnew(HBoxContainer);
	content->add_child(actions);
	Button *browse = memnew(Button(TTRC("Browse Project Files")));
	browse->set_name("BrowseFoliageProjectFiles");
	browse->connect(SceneStringName(pressed), callable_mp(this, &CrimsonFoliageAssetPicker::_browse));
	actions->add_child(browse);
	Control *spacer = memnew(Control);
	spacer->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	actions->add_child(spacer);
	Button *add = memnew(Button(TTRC("Add")));
	add->set_name("ConfirmFoliageAsset");
	add->connect(SceneStringName(pressed), callable_mp(this, &CrimsonFoliageAssetPicker::_submit).bind(String()));
	actions->add_child(add);
}

void CrimsonFoliageAssetPicker::open(Control *p_anchor) {
	const PackedStringArray asset_folders = GLOBAL_GET(ASSET_FOLDERS_SETTING);
	const String model_root = CrimsonPlantVariationLibrary::get_model_vegetation_root();
	const String legacy_vegetation_root = "res://vegetation";
	const String legacy_normal_root = legacy_vegetation_root.path_join("normal");
	HashSet<String> roots;
	for (const String &directory : asset_folders) {
		const String path = directory.strip_edges().simplify_path();
		if (path.begins_with("res://")) {
			roots.insert(path.ends_with("/") ? path : path + "/");
		}
		if (path == legacy_vegetation_root || path == legacy_normal_root) {
			roots.insert(model_root + "/");
		} else if (path.begins_with(legacy_normal_root + "/")) {
			const String tail = path.trim_prefix(legacy_normal_root + "/");
			roots.insert(model_root.path_join(tail) + "/");
			roots.insert(model_root.path_join(tail.replace("-", "_")) + "/");
		}
	}
	HashMap<String, String> names;
	if (EditorFileSystemDirectory *root = EditorFileSystem::get_singleton()->get_filesystem()) {
		find_foliage_assets(root, roots, false, names);
	}
	for (const Variant &item : CrimsonPlantVariationLibrary::source_assets()) {
		if (item.get_type() != Variant::DICTIONARY) {
			continue;
		}
		const Dictionary row = item;
		const String path = CrimsonPlantVariationLibrary::resolve_source_path(row.get("relativePath", ""));
		if (path.is_empty()) {
			continue;
		}
		if (String *name = names.getptr(path)) {
			*name = make_catalogue_name(row);
		}
		const String scene_path = path.get_basename() + ".tscn";
		if (String *scene_name = names.getptr(scene_path)) {
			*scene_name = make_catalogue_name(row);
			if (scene_path != path) {
				if (String *import_name = names.getptr(path)) {
					*import_name = vformat(TTR("%s (Imported)"), *scene_name);
				}
			}
		}
	}
	assets.clear();
	for (const KeyValue<String, String> &entry : names) {
		assets.push_back({ entry.value, entry.key, (entry.value + " " + entry.key).to_lower() });
	}
	const auto order_assets = [](const Asset &p_a, const Asset &p_b) {
		const int order = p_a.name.naturalnocasecmp_to(p_b.name);
		return order == 0 ? p_a.path < p_b.path : order < 0;
	};
	assets.sort_custom<decltype(order_assets)>(order_assets);

	search->clear();
	_refresh_results(String());
	const Rect2 anchor = p_anchor->get_global_rect();
	const Size2i popup_size(340 * EDSCALE, 420 * EDSCALE);
	popup_on_parent(Rect2i(Vector2i(anchor.get_end()) - Vector2i(popup_size.x, 0), popup_size));
	search->grab_focus();
	_request_previews();
}

String CrimsonFoliageAssetPicker::make_catalogue_name(const Dictionary &p_row) {
	const String relative_path = p_row.get("relativePath", "");
	String name = p_row.get("label", "");
	if (name.is_empty()) {
		return relative_path.get_file().get_basename().capitalize();
	}
	const String form = p_row.get("variantLabel", "");
	if (!form.is_empty()) {
		name += " (" + form + ")";
	}
	const PackedStringArray filename_parts = relative_path.get_file().get_basename().replace("-", "_").rsplit("_", false, 1);
	if (filename_parts.size() == 2 && filename_parts[1].is_valid_int()) {
		name += " " + filename_parts[1];
	}
	if (String(p_row.get("seasonFolder", "")) == "snowy") {
		name = vformat(TTR("%s (Snowy)"), name);
	}
	return name;
}

void CrimsonFoliageAssetPicker::_refresh_results(const String &p_filter) {
	const PackedStringArray words = p_filter.to_lower().split(" ", false);
	const Ref<Texture2D> fallback = results->get_editor_theme_icon(SNAME("Mesh"));
	results->clear();
	for (const Asset &asset : assets) {
		if (!matches_foliage_search(asset.search_text, words)) {
			continue;
		}
		const Ref<Texture2D> *thumbnail = previews.getptr(asset.path);
		const int index = results->add_item(asset.name, thumbnail && thumbnail->is_valid() ? *thumbnail : fallback);
		results->set_item_metadata(index, asset.path);
		results->set_item_tooltip(index, asset.path);
	}
	const bool found = results->get_item_count() > 0;
	if (found) {
		results->select(0);
		results->get_v_scroll_bar()->set_value(0);
	}
	empty->set_text(assets.is_empty() ? TTR("No foliage catalogue assets are available.") : TTR("No assets match your search."));
	empty->set_visible(!found);
	_request_previews();
}

void CrimsonFoliageAssetPicker::_activate(int p_index) {
	const String path = results->get_item_metadata(p_index);
	hide();
	asset_selected.call(PackedStringArray{ path });
}

void CrimsonFoliageAssetPicker::_submit(const String &p_text) {
	const Vector<int> selected = results->get_selected_items();
	if (!selected.is_empty()) {
		_activate(selected[0]);
	}
}

void CrimsonFoliageAssetPicker::_browse() {
	hide();
	browse_files.call();
}

void CrimsonFoliageAssetPicker::_request_previews() {
	if (is_visible()) {
		previews_requested.call();
	}
}

String CrimsonFoliageAssetPicker::get_next_preview_path() const {
	if (!is_visible()) {
		return String();
	}
	results->force_update_list_size();
	const real_t scroll = results->get_v_scroll_bar()->get_value();
	const Rect2 visible_area(Vector2(0, scroll), results->get_size());
	for (int i = 0; i < results->get_item_count(); ++i) {
		const Rect2 item = results->get_item_rect(i);
		if (item.position.y > visible_area.get_end().y) {
			break;
		}
		if (visible_area.intersects(item)) {
			const String path = results->get_item_metadata(i);
			if (!previews.has(path)) {
				return path;
			}
		}
	}
	return String();
}

void CrimsonFoliageAssetPicker::set_preview(const String &p_path, const Ref<Texture2D> &p_preview) {
	previews.insert(p_path, p_preview);
	if (p_preview.is_valid()) {
		for (int i = 0; i < results->get_item_count(); ++i) {
			if (String(results->get_item_metadata(i)) == p_path) {
				results->set_item_icon(i, p_preview);
				break;
			}
		}
	}
}

#endif // TOOLS_ENABLED

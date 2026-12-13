#pragma once

#ifdef TOOLS_ENABLED

#include "scene/gui/popup.h"

class ItemList;
class Label;
class LineEdit;
class Texture2D;

class CrimsonFoliageAssetPicker : public PopupPanel {
	struct Asset {
		String name;
		String path;
		String search_text;
	};

	Vector<Asset> assets;
	HashMap<String, Ref<Texture2D>> previews;
	LineEdit *search = nullptr;
	ItemList *results = nullptr;
	Label *empty = nullptr;
	Callable asset_selected;
	Callable browse_files;
	Callable previews_requested;

	void _refresh_results(const String &p_filter);
	void _activate(int p_index);
	void _submit(const String &p_text);
	void _browse();
	void _request_previews();

public:
	CrimsonFoliageAssetPicker(const Callable &p_asset_selected, const Callable &p_browse_files, const Callable &p_previews_requested);
	static String make_catalogue_name(const Dictionary &p_row);
	void open(Control *p_anchor);
	String get_next_preview_path() const;
	void set_preview(const String &p_path, const Ref<Texture2D> &p_preview);
};

#endif // TOOLS_ENABLED

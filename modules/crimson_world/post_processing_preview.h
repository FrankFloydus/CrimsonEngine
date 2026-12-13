#pragma once

#ifdef TOOLS_ENABLED

#include "editor/plugins/editor_plugin.h"

class ColorRect;
class MenuButton;

class PostProcessingPreviewEditorPlugin : public EditorPlugin {
	GDCLASS(PostProcessingPreviewEditorPlugin, EditorPlugin);

	enum MenuAction {
		PREVIEW_IN_3D,
		EDIT_MATERIAL,
	};

	struct Preview {
		ObjectID layer;
		ObjectID pass;
	};

	MenuButton *menu = nullptr;
	ObjectID source_pass;
	Vector<Preview> previews;
	bool preview_enabled = false;
	bool refresh_queued = false;

	void _on_menu_action(int p_id);
	void _queue_refresh();
	void _refresh_source();
	static ColorRect *_find_source_pass(Node *p_scene);
	void _update_previews();
	void _sync_previews();
	void _clear_previews();

protected:
	void _notification(int p_what);
};

#endif // TOOLS_ENABLED

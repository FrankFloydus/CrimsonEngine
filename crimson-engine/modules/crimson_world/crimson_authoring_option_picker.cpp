#include "crimson_authoring_option_picker.h"

#ifdef TOOLS_ENABLED

#include "core/object/callable_mp.h"
#include "editor/themes/editor_scale.h"

void CrimsonAuthoringOptionPicker::_fit_popup_to_parent() {
	PopupMenu *menu = get_popup();
	const Rect2i working_rect = menu->get_usable_parent_rect();
	Size2i max_size = (Size2(560, 320) * EDSCALE).round();
	if (working_rect.has_area()) {
		max_size = max_size.min(working_rect.size);
	}
	menu->set_max_size(max_size);
}

CrimsonAuthoringOptionPicker::CrimsonAuthoringOptionPicker() {
	set_fit_to_longest_item(false);
	set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	set_search_bar_enabled(true);
	get_popup()->set_clamp_to_embedder(true);
	get_popup()->connect("about_to_popup", callable_mp(this, &CrimsonAuthoringOptionPicker::_fit_popup_to_parent));
}

#endif // TOOLS_ENABLED

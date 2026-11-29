#include "crimson_authoring_window.h"

#ifdef TOOLS_ENABLED

#include "scene/main/window.h"

#ifdef WINDOWS_ENABLED
#include "servers/display/display_server.h"

#include <windows.h>
#endif

void show_crimson_authoring_window(Window *p_window, const Size2i &p_size) {
	if (p_window->is_visible()) {
		p_window->grab_focus();
		return;
	}
	p_window->popup_centered_clamped(p_size);

#ifdef WINDOWS_ENABLED
	if (p_window->is_embedded()) {
		return;
	}
	// Windows assigns a native owner to Godot's transient dialogs only
	// when they are exclusive. These tools need to stay over their editor
	// while the editor's FileSystem dock continues to accept input.
	DisplayServer *display = DisplayServer::get_singleton();
	const HWND tool = reinterpret_cast<HWND>(uintptr_t(display->window_get_native_handle(DisplayServerEnums::WINDOW_HANDLE, p_window->get_window_id())));
	const HWND editor = reinterpret_cast<HWND>(uintptr_t(display->window_get_native_handle(DisplayServerEnums::WINDOW_HANDLE, DisplayServerEnums::MAIN_WINDOW_ID)));
	if (!tool || !editor || tool == editor || GetWindow(tool, GW_OWNER) == editor) {
		return;
	}
	SetLastError(ERROR_SUCCESS);
	const LONG_PTR previous_owner = SetWindowLongPtrW(tool, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(editor));
	ERR_FAIL_COND_MSG(previous_owner == 0 && GetLastError() != ERROR_SUCCESS, "Could not associate the authoring window with the editor window.");
#endif
}

#endif

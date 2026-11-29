#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/input_event.hpp>

#include "cave_editor.h"
#include "cave_editor_ui.h"
#include "cave_fit.h"
#include "cave_graph.h"
#include "cave_node.h"
#include "cave_sculpt.h"
#include "cave_section.h"
#include "cave_shelf.h"
#include "cave_waypoint_edit.h"
#include "cave_workshop.h"
#include "cave_workshop_brush.h"
#include "cave_workshop_editor.h"
#include "cave_workshop_gizmos.h"

#include <godot_cpp/classes/editor_plugin_registration.hpp>
#include <godot_cpp/godot.hpp>

using namespace godot;

static void initialize_cave(ModuleInitializationLevel level) {
	if (level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_CLASS(CaveGraph);
		GDREGISTER_CLASS(Cave);
		GDREGISTER_CLASS(CaveSculpt);
		GDREGISTER_CLASS(CaveSection);
		GDREGISTER_CLASS(CaveShelf);
		GDREGISTER_CLASS(CaveFit);
		GDREGISTER_CLASS(CaveWorkshop);
		GDREGISTER_CLASS(CaveWorkshopPoint);
		GDREGISTER_ABSTRACT_CLASS(CaveWorkshopBrush);
		GDREGISTER_CLASS(CaveCutter);
		GDREGISTER_CLASS(CaveAdder);
	}
	if (level == MODULE_INITIALIZATION_LEVEL_EDITOR) {
		GDREGISTER_INTERNAL_CLASS(CavePillarProfileEditor);
		GDREGISTER_INTERNAL_CLASS(CaveSculptInspector);
		GDREGISTER_INTERNAL_CLASS(CaveWaypointEdit);
		GDREGISTER_INTERNAL_CLASS(CaveWaypointInspector);
		GDREGISTER_INTERNAL_CLASS(CaveEditorUI);
		GDREGISTER_INTERNAL_CLASS(CaveEditor);
		GDREGISTER_INTERNAL_CLASS(CaveWorkshopGizmos);
		GDREGISTER_INTERNAL_CLASS(CaveWorkshopEditor);
		EditorPlugins::add_by_type<CaveEditor>();
		EditorPlugins::add_by_type<CaveWorkshopEditor>();
	}
}

static void uninitialize_cave(ModuleInitializationLevel level) {
	if (level == MODULE_INITIALIZATION_LEVEL_EDITOR) {
		EditorPlugins::remove_by_type<CaveWorkshopEditor>();
		EditorPlugins::remove_by_type<CaveEditor>();
	}
}

extern "C" GDExtensionBool GDE_EXPORT cave_native_init(
		GDExtensionInterfaceGetProcAddress get_proc_address,
		GDExtensionClassLibraryPtr library, GDExtensionInitialization *initialization) {
	GDExtensionBinding::InitObject binding(get_proc_address, library, initialization);
	binding.register_initializer(initialize_cave);
	binding.register_terminator(uninitialize_cave);
	binding.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
	return binding.init();
}

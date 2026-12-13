#include <godot_cpp/godot.hpp>

void initialize_embedded_cave(godot::ModuleInitializationLevel p_level);
void uninitialize_embedded_cave(godot::ModuleInitializationLevel p_level);
void initialize_embedded_dynamic_sky(godot::ModuleInitializationLevel p_level);
void uninitialize_embedded_dynamic_sky(godot::ModuleInitializationLevel p_level);

namespace {

void initialize_world(godot::ModuleInitializationLevel p_level) {
	initialize_embedded_cave(p_level);
	initialize_embedded_dynamic_sky(p_level);
}

void uninitialize_world(godot::ModuleInitializationLevel p_level) {
	uninitialize_embedded_dynamic_sky(p_level);
	uninitialize_embedded_cave(p_level);
}

} // namespace

extern "C" GDExtensionBool crimson_world_library_init(GDExtensionInterfaceGetProcAddress p_get_proc_address, GDExtensionClassLibraryPtr p_library, GDExtensionInitialization *r_initialization) {
	godot::GDExtensionBinding::InitObject init(p_get_proc_address, p_library, r_initialization);
	init.register_initializer(initialize_world);
	init.register_terminator(uninitialize_world);
	init.set_minimum_library_initialization_level(godot::MODULE_INITIALIZATION_LEVEL_SCENE);
	return init.init();
}

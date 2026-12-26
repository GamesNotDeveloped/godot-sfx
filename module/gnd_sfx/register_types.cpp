// gnd_sfx linked into the engine: the same library as the GDExtension's, loaded from its entry function
#include "register_types.h"

#include "core/extension/gdextension_function_loader.h"
#include "core/extension/gdextension_manager.h"

extern "C" GDExtensionBool gndsfx_library_init(GDExtensionInterfaceGetProcAddress p_get_proc_address, GDExtensionClassLibraryPtr p_library, GDExtensionInitialization *r_initialization);

void initialize_gnd_sfx_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SERVERS) {
		Ref<GDExtensionFunctionLoader> loader;
		loader.instantiate();
		loader->set_initialization_function(&gndsfx_library_init);
		GDExtensionManager::get_singleton()->load_extension_with_loader("libgodot://gnd_sfx", loader);
	}
}

void uninitialize_gnd_sfx_module(ModuleInitializationLevel p_level) {
}

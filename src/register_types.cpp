#include "sfx_mixer_stream.hpp"
#include "sfx_occluder.hpp"
#include "sfx_occlusion_listener.hpp"
#include "sfx_player.hpp"

#include <gdextension_interface.h>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/godot.hpp>

using namespace godot;

static void initialize(ModuleInitializationLevel p_level) {
    if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
        return;
    }
    GDREGISTER_CLASS(SfxGeneratorPlayback);
    GDREGISTER_CLASS(SfxTrack);
    GDREGISTER_CLASS(SfxClip);
    GDREGISTER_CLASS(SfxRegion);
    GDREGISTER_CLASS(SfxRandomClip);
    GDREGISTER_CLASS(SfxAutomation);
    GDREGISTER_CLASS(SfxParameterModulation);
    GDREGISTER_CLASS(SfxSpatialConfig);
    GDREGISTER_CLASS(SfxParameterTrigger);
    GDREGISTER_CLASS(SfxEvent);
    GDREGISTER_CLASS(SfxParameter);
    GDREGISTER_CLASS(SfxDerivedParameter);
    GDREGISTER_CLASS(SfxBank);
    GDREGISTER_ABSTRACT_CLASS(SfxStreamLoopSupport);
    GDREGISTER_CLASS(SfxPlaybackRuntime);
    GDREGISTER_CLASS(SfxMixer);
    GDREGISTER_CLASS(SfxPlayer);
    GDREGISTER_CLASS(SfxPlayer3D);
    GDREGISTER_CLASS(SfxOccluderMaterial);
    GDREGISTER_CLASS(SfxOccluder3D);
    GDREGISTER_CLASS(SfxOcclusionListener3D);
    GDREGISTER_ABSTRACT_CLASS(GndSfxServer);
    GDREGISTER_INTERNAL_CLASS(SfxMixerStreamPlayback);
    GDREGISTER_INTERNAL_CLASS(SfxMixerStream);
    GndSfxServer::register_settings();
    Engine::get_singleton()->register_singleton(GndSfxServer::SINGLETON, memnew(GndSfxServer));
}

static void uninitialize(ModuleInitializationLevel p_level) {
    if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
        GndSfxServer *server = GndSfxServer::get_singleton();
        server->stop(); // the library reloaded in the editor
        Engine::get_singleton()->unregister_singleton(GndSfxServer::SINGLETON);
        memdelete(server);
    }
}

extern "C" GDExtensionBool GDE_EXPORT gndsfx_library_init(GDExtensionInterfaceGetProcAddress p_get_proc_address,
        GDExtensionClassLibraryPtr p_library, GDExtensionInitialization *r_initialization) {
    GDExtensionBinding::InitObject init_obj(p_get_proc_address, p_library, r_initialization);
    init_obj.register_initializer(initialize);
    init_obj.register_terminator(uninitialize);
    init_obj.register_startup_callback([]() { GndSfxServer::get_singleton()->start(); });
    init_obj.register_frame_callback([]() { GndSfxServer::get_singleton()->frame(); });
    init_obj.register_shutdown_callback([]() { GndSfxServer::get_singleton()->stop(); });
    init_obj.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
    return init_obj.init();
}

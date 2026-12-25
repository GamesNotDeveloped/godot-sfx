@tool
extends EditorPlugin

## The editor side of gnd_sfx: the inspector of automations and the occluders' shapes. The classes, the project settings and
## the server that plays (the Engine singleton GndSfxServer) come from the GDExtension
## (gnd_sfx.gdextension), nothing of it is in the scene tree.

const OLD_AUTOLOAD := "GndSfxServer"

var _automation_inspector_plugin: EditorInspectorPlugin
var _occluder_gizmo_plugin: EditorNode3DGizmoPlugin


func _enter_tree() -> void:
    # the GDScript version of the addon registered the server as an autoload
    if ProjectSettings.has_setting("autoload/" + OLD_AUTOLOAD):
        remove_autoload_singleton(OLD_AUTOLOAD)
    _automation_inspector_plugin = SfxAutomationInspectorPlugin.new()
    add_inspector_plugin(_automation_inspector_plugin)
    _occluder_gizmo_plugin = SfxOccluderGizmoPlugin.new()
    add_node_3d_gizmo_plugin(_occluder_gizmo_plugin)
    EditorInterface.get_resource_filesystem().resources_reimported.connect(_on_resources_reimported)


func _on_resources_reimported(_paths: PackedStringArray) -> void:
    GndSfxServer.recordings_reload()


func _exit_tree() -> void:
    EditorInterface.get_resource_filesystem().resources_reimported.disconnect(_on_resources_reimported)
    if _automation_inspector_plugin:
        remove_inspector_plugin(_automation_inspector_plugin)
        _automation_inspector_plugin = null
    if _occluder_gizmo_plugin:
        remove_node_3d_gizmo_plugin(_occluder_gizmo_plugin)
        _occluder_gizmo_plugin = null

@tool
extends EditorPlugin

## The editor side of gnd_sfx. The classes and project settings come from the GDExtension
## (gnd_sfx.gdextension). Enabled, it adds the server every player is ticked by: the GndSfx
## autoload, a GndSfxServer node (an autoload may not be named as a class is).

const AUTOLOAD := "GndSfx"
const SERVER_SCENE := "res://addons/gnd_sfx/gnd_sfx_server.tscn"
const OLD_AUTOLOAD := "GndSfxServer"

var _automation_inspector_plugin: EditorInspectorPlugin


func _enter_tree() -> void:
    # the GDScript version of the addon registered the server as an autoload
    if ProjectSettings.has_setting("autoload/" + OLD_AUTOLOAD):
        remove_autoload_singleton(OLD_AUTOLOAD)
    # a project the plugin was enabled in before 0.4.0 gets its server as the editor opens
    if not ProjectSettings.has_setting("autoload/" + AUTOLOAD):
        add_autoload_singleton(AUTOLOAD, SERVER_SCENE)
    _automation_inspector_plugin = SfxAutomationInspectorPlugin.new()
    add_inspector_plugin(_automation_inspector_plugin)


func _disable_plugin() -> void:
    remove_autoload_singleton(AUTOLOAD)


func _exit_tree() -> void:
    if _automation_inspector_plugin:
        remove_inspector_plugin(_automation_inspector_plugin)
        _automation_inspector_plugin = null

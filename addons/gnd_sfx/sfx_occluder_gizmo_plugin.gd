@tool
class_name SfxOccluderGizmoPlugin
extends EditorNode3DGizmoPlugin

## Draws the shape of an SfxOccluder3D in the editor


func _init() -> void:
    create_material("occluder", Color(1.0, 0.6, 0.1))


func _get_gizmo_name() -> String:
    return "SfxOccluder3D"


func _has_gizmo(node: Node3D) -> bool:
    return node is SfxOccluder3D


func _redraw(gizmo: EditorNode3DGizmo) -> void:
    gizmo.clear()
    var shape: Shape3D = gizmo.get_node_3d().shape
    var mesh := shape.get_debug_mesh() if shape else null
    if mesh and mesh.get_surface_count():
        var lines: PackedVector3Array = mesh.surface_get_arrays(0)[Mesh.ARRAY_VERTEX]
        gizmo.add_lines(lines, get_material("occluder", gizmo))
        gizmo.add_collision_segments(lines)

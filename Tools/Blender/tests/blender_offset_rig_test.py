"""Blender-side check: Rigify rig follows an off-origin character.

Run with:
    blender -b --factory-startup --python-exit-code 1 --python blender_offset_rig_test.py

Regression: Rigify generates the rig at the world origin, so a
character imported/moved away from the origin got a rig teleported
to the middle while the mesh stayed put.
"""

import sys
from pathlib import Path

import bpy
from mathutils import Vector

TESTS_DIR = Path(__file__).resolve().parent
REPO_ROOT = TESTS_DIR.parents[2]
ADDON_DIR = REPO_ROOT / "Tools" / "Blender" / "io_import_scene_ueviewer"
for path in (str(TESTS_DIR), str(ADDON_DIR)):
    if path not in sys.path:
        sys.path.insert(0, path)

import blender_rigify_test as fixture  # noqa: E402
import rig_builder  # noqa: E402


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    arm = fixture._build_skeleton()
    mesh = fixture._build_mesh(arm)

    # Character away from the origin, rotated, in its own collection.
    collection = bpy.data.collections.new("Test")
    bpy.context.scene.collection.children.link(collection)
    for obj in (arm, mesh):
        for coll in list(obj.users_collection):
            coll.objects.unlink(obj)
        collection.objects.link(obj)
    arm.location = Vector((-3.0, 2.0, 0.5))
    arm.rotation_euler = (0.0, 0.0, 0.6)
    bpy.context.view_layer.update()
    pelvis_world_before = (
        arm.matrix_world @ arm.data.bones["Bip001Pelvis"].head_local)
    mesh_world_before = mesh.matrix_world.translation.copy()

    rig = rig_builder.generate_rigify_rig(arm, bpy.context)
    bpy.context.view_layer.update()

    assert (rig.location - Vector((-3.0, 2.0, 0.5))).length < 1e-5, rig.location[:]
    assert abs(rig.rotation_euler.z - 0.6) < 1e-5, rig.rotation_euler[:]
    pelvis_world_after = (
        rig.matrix_world @ rig.data.bones["ORG-Pelvis"].head_local)
    assert (pelvis_world_after - pelvis_world_before).length < 1e-5, (
        pelvis_world_before[:], pelvis_world_after[:])
    assert (mesh.matrix_world.translation - mesh_world_before).length < 1e-5
    assert mesh.parent == rig
    assert [c.name for c in rig.users_collection] == ["Test"]

    # Face panel also lands on the character, not at the origin.
    rig_builder.create_face_panel(rig, bpy.context)
    bpy.context.view_layer.update()
    head_world = rig.matrix_world @ rig.data.bones["ORG-head"].head_local
    panel_world = rig.matrix_world @ rig.data.bones["FacePanel"].head_local
    assert (panel_world - head_world).length < 0.2, (
        head_world[:], panel_world[:])
    assert panel_world.x < -2.5 and panel_world.y > 1.5, panel_world[:]

    print("OFFSET RIG TEST OK")


if __name__ == "__main__":
    main()

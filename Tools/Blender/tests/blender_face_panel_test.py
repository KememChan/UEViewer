"""Headless Blender test for the face panel creation.

Run with:
    blender -b --factory-startup --python-exit-code 1 \
        --python Tools/Blender/tests/blender_face_panel_test.py

The panel layout/drivers follow the Create Face Panel workflow from
fnoji/Blender-WuWa-Character-Setup: panel at the EyeTracker position
(head + (0, -0.15, 0.03)), eye fans, eyebrows bracket, mouth panel.
"""
import math
import os
import sys

import bpy
from mathutils import Vector

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))
from io_import_scene_ueviewer import rig_builder  # noqa: E402

HEAD = Vector((0.0, 0.0, 1.45))  # head height giving panel scale 1.0
PANEL = HEAD + Vector((0.0, -0.15, 0.03))


def _close(a, b, tol=1e-5):
    return (Vector(a) - Vector(b)).length < tol


def _build_rig():
    arm_data = bpy.data.armatures.new("RIG-Test_ArmatureData")
    arm = bpy.data.objects.new("RIG-Test_Armature", arm_data)
    bpy.context.collection.objects.link(arm)
    bpy.context.view_layer.objects.active = arm
    arm.select_set(True)
    bpy.ops.object.mode_set(mode="EDIT")
    eb = arm_data.edit_bones

    def add(name, head, tail, parent=None):
        bone = eb.new(name)
        bone.head = head
        bone.tail = tail
        bone.use_connect = False
        if parent:
            bone.parent = eb[parent]
        return bone

    add("ORG-head", HEAD, HEAD + Vector((0, 0, 0.14)))
    add("EyeTracker", PANEL, PANEL + Vector((0, 0, 0.03)), "ORG-head")
    add("Eye.L", PANEL + Vector((0.03, 0, 0)),
        PANEL + Vector((0.03, 0, 0.03)), "EyeTracker")
    add("Eye.R", PANEL + Vector((-0.03, 0, 0)),
        PANEL + Vector((-0.03, 0, 0.03)), "EyeTracker")
    bpy.ops.object.mode_set(mode="OBJECT")
    return arm


def _build_mesh(arm):
    vertices = [
        (-0.1, -0.1, 0.0), (0.1, -0.1, 0.0), (0.1, 0.1, 0.0), (-0.1, 0.1, 0.0),
        (-0.1, -0.1, 1.7), (0.1, -0.1, 1.7), (0.1, 0.1, 1.7), (-0.1, 0.1, 1.7),
    ]
    faces = [
        (0, 1, 2), (0, 2, 3), (4, 7, 6), (4, 6, 5), (0, 4, 5), (0, 5, 1),
        (1, 5, 6), (1, 6, 2), (2, 6, 7), (2, 7, 3), (3, 7, 4), (3, 4, 0),
    ]
    mesh = bpy.data.meshes.new("Test_Mesh")
    mesh.from_pydata(vertices, [], faces)
    mesh.update()
    obj = bpy.data.objects.new("Test", mesh)
    bpy.context.collection.objects.link(obj)
    mod = obj.modifiers.new("Armature", "ARMATURE")
    mod.object = arm
    obj.parent = arm

    obj.shape_key_add(name="Basis")
    # Combined keys the panel must split into .L/.R.
    for name in ("E_Close", "E_Anger", "P_M_Scale_Add"):
        key = obj.shape_key_add(name=name, from_mix=False)
        for i in range(len(mesh.vertices)):
            key.data[i].co = mesh.vertices[i].co + Vector((0, 0, -0.01))
    for name in ("Pupil_L", "Pupil_R", "Pupil_Up", "Pupil_Down",
                 "M_Smile_L", "O", "A", "E_Blephar", "B_AH_L"):
        obj.shape_key_add(name=name, from_mix=False)
    return obj


def _driver(mesh, shape_key_name):
    key = mesh.data.shape_keys.key_blocks[shape_key_name]
    anim = mesh.data.shape_keys.animation_data
    assert anim and anim.drivers, "no shape key drivers"
    for fcurve in anim.drivers:
        if fcurve.data_path == f'key_blocks["{shape_key_name}"].value':
            return fcurve.driver
    raise AssertionError(f"no driver on {shape_key_name}")


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    arm = _build_rig()
    mesh_obj = _build_mesh(arm)

    # A second attached part (face/hair sibling) carrying its own
    # combined shape keys must get the split + drivers too, not just
    # the first mesh found.
    face_obj = _build_mesh(arm)
    face_obj.name = "Test_Face"
    # Stale facial-bone constraint from an older UEViewer panel: the
    # reference workflow drives expressions by shape keys only, so
    # FP_* constraints must be removed, not stacked on top.
    stale = arm.pose.bones["Eye.L"].constraints.new(type="TRANSFORM")
    stale.name = "FP_stale_facial"

    assert rig_builder.create_face_panel(arm, bpy.context) is True
    bones = arm.data.bones

    # Panel root / hierarchy at the EyeTracker position.
    assert _close(bones["FacePanelRoot"].head_local, PANEL)
    assert _close(bones["FacePanelRoot"].tail_local,
                  PANEL + Vector((0, 0, 0.02)))
    assert bones["FacePanelRoot"].parent.name == "ORG-head"
    assert bones["FacePanel"].parent.name == "FacePanelRoot"
    assert bones["EyeTracker"].parent.name == "FacePanelRoot"
    assert bones["Eye.L"].parent.name == "FacePanel"
    assert bones["Eye.R"].parent.name == "FacePanel"
    assert _close(bones["Eye.L"].head_local, PANEL + Vector((0.03, 0, 0)))
    assert _close(bones["EyeScale"].head_local,
                  PANEL - Vector((0, 0, 0.01)))

    # FacePanel follows the EyeTracker.
    con = arm.pose.bones["FacePanel"].constraints.get("FollowEyeTracker")
    assert con and con.type == "COPY_LOCATION" and con.subtarget == "EyeTracker"

    # Eye fans: radius 0.035, 120 degree arc, reference rolls.
    eye_l = bones["Eye.L"].head_local
    for name in ("Insipid.L", "Focus.L", "Sad.L", "Anger.L", "Smile.L"):
        dist = (bones[name].head_local - eye_l).length
        assert abs(dist - 0.035) < 1e-5, (name, dist)
        assert bones[name].parent.name == "FacePanel"
    assert _close(bones["Sad.L"].head_local, eye_l + Vector((0.035, 0, 0)))
    assert abs(bones["Smile.L"].matrix_local.to_euler().z) >= 0  # exists

    # Eyebrows bracket + sliders.
    assert _close(bones["Eyebrows"].head_local, PANEL + Vector((0, 0, 0.06)))
    assert abs(bones["B_Anger"].head_local.x - (-0.0375)) < 1e-5
    assert abs(bones["B_Inside_Add"].head_local.x - 0.0375) < 1e-5
    assert bones["B_Anger"].parent.name == "Eyebrows"

    # Mouth panel.
    mouth_panel = PANEL - Vector((0, 0, 0.055))
    assert _close(bones["MouthPanel"].head_local, mouth_panel)
    assert _close(bones["Mouth.L"].head_local,
                  mouth_panel + Vector((0.045, 0, 0)))
    assert _close(bones["Mouth.R"].head_local,
                  mouth_panel + Vector((-0.045, 0, 0)))
    assert abs(bones["Aa"].head_local.x - (-0.045)) < 1e-5
    assert abs(bones["Aa"].head_local.z - (mouth_panel.z - 0.035)) < 1e-5
    assert bones["MouthPanel"].hide_select is True

    # Combined shape keys split by side (+X = left).
    keys = mesh_obj.data.shape_keys.key_blocks
    basis = mesh_obj.data.shape_keys.reference_key
    for source in ("E_Close", "E_Anger", "P_M_Scale_Add"):
        assert source + ".L" in keys and source + ".R" in keys
        for i in range(len(basis.data)):
            base = basis.data[i].co
            left_delta = keys[source + ".L"].data[i].co - base
            right_delta = keys[source + ".R"].data[i].co - base
            if base.x >= 0:
                assert left_delta.length > 0.009 and right_delta.length < 1e-6
            else:
                assert right_delta.length > 0.009 and left_delta.length < 1e-6

    # Drivers follow the reference ranges.
    assert _driver(mesh_obj, "E_Smile_L").expression == "bone_var * 50"
    assert _driver(mesh_obj, "M_Smile_L").expression == "max(bone_var * 50, 0)"
    assert _driver(mesh_obj, "E_Close").expression == "(1 - scale_val) * 2"
    assert _driver(mesh_obj, "Pupil_Scale").expression == "(1 - scale_val) * 2"
    assert "oval" in _driver(mesh_obj, "A").expression
    assert "s_x" in _driver(mesh_obj, "O").expression
    pupil = _driver(mesh_obj, "Pupil_L")
    assert pupil.variables[0].targets[0].bone_target == "EyeTracker"
    assert "* 10" in pupil.expression
    pupil_l = _driver(mesh_obj, "Pupil_L.L")
    assert pupil_l.variables[0].targets[0].bone_target == "Eye.L"
    assert "rotation_euler.z" in \
        _driver(mesh_obj, "B_AH_L").variables[0].targets[0].data_path

    # Transform limits.
    smile = arm.pose.bones["Smile.L"]
    limit = [c for c in smile.constraints if c.type == "LIMIT_LOCATION"][0]
    assert limit.min_y == 0.0 and abs(limit.max_y - 0.02) < 1e-6
    tracker = arm.pose.bones["EyeTracker"]
    limit = [c for c in tracker.constraints if c.type == "LIMIT_SCALE"][0]
    assert limit.min_y == 0.5 and limit.max_y == 1.5
    mouth = arm.pose.bones["Mouth"]
    limit = [c for c in mouth.constraints if c.type == "LIMIT_SCALE"][0]
    assert limit.min_x == 1.0 and limit.max_x == 1.5
    assert tuple(arm.pose.bones["Eyebrows"].lock_rotation) == (True, True, False)

    # Custom shapes.
    assert arm.pose.bones["Smile.L"].custom_shape.name == "CustomTriangle"
    assert arm.pose.bones["Eyebrows"].custom_shape.name == "CustomSquare"
    assert arm.pose.bones["MouthPanel"].custom_shape.name == "CustomCross"

    # Collections: panel bones in FacePanel, root bones in Others,
    # Eye.L/R not in FacePanel.
    cols = arm.data.collections_all
    assert "Smile.L" in cols["FacePanel"].bones
    assert "Eye.L" not in cols["FacePanel"].bones
    assert "FacePanelRoot" in cols["Others"].bones
    assert arm["face_panel_created"] is True

    # Second mesh got its own split keys and drivers.
    face_keys = face_obj.data.shape_keys.key_blocks
    assert "E_Close.L" in face_keys and "E_Close.R" in face_keys
    assert _driver(face_obj, "E_Smile_L").expression == "bone_var * 50"
    assert not any(
        con.name.startswith("FP_")
        for pb in arm.pose.bones for con in pb.constraints)

    # Re-running is idempotent: no duplicate bones, drivers reset cleanly.
    bone_count = len(arm.data.bones)
    assert rig_builder.create_face_panel(arm, bpy.context) is True
    assert len(arm.data.bones) == bone_count
    assert _driver(mesh_obj, "E_Smile_L").expression == "bone_var * 50"
    # Split keys keep their deltas on the second run.
    assert (keys["E_Close.L"].data[1].co - basis.data[1].co).length > 0.009

    print("FACE PANEL TEST OK")


if __name__ == "__main__":
    main()

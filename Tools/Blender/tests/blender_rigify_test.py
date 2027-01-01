"""Headless Blender integration test for the Rigify workflow.

Run with:
    blender -b --factory-startup --python-exit-code 1 --python blender_rigify_test.py

The skeleton uses WuWa / io_scene_ueformat Blender space: +X character left,
-Y forward, +Z up.  Toe bones point up along +Z like the real WuWa skeleton
so the heel helper bones are non-degenerate.
"""

import sys
from pathlib import Path

import bpy
from mathutils import Vector

TESTS_DIR = Path(__file__).resolve().parent
REPO_ROOT = TESTS_DIR.parents[2]
ADDON_DIR = REPO_ROOT / "Tools" / "Blender" / "io_import_scene_ueviewer"
if str(ADDON_DIR) not in sys.path:
    sys.path.insert(0, str(ADDON_DIR))

import rig_builder  # noqa: E402


def _add_bone(ebones, name, head, tail, parent=None, connect=False):
    bone = ebones.new(name)
    bone.head = Vector(head)
    bone.tail = Vector(tail)
    if parent:
        bone.parent = ebones[parent]
        bone.use_connect = connect
    return bone


def _build_skeleton():
    arm_data = bpy.data.armatures.new("R2T1TestMd10011_ArmatureData")
    arm = bpy.data.objects.new("R2T1TestMd10011_Armature", arm_data)
    bpy.context.collection.objects.link(arm)
    bpy.context.view_layer.objects.active = arm
    arm.select_set(True)
    bpy.ops.object.mode_set(mode="EDIT")
    eb = arm_data.edit_bones

    _add_bone(eb, "Bip001Pelvis", (0, 0, 1.0), (0, 0, 1.1))
    _add_bone(eb, "Bip001Spine", (0, 0, 1.1), (0, 0, 1.25), "Bip001Pelvis")
    _add_bone(eb, "Bip001Spine1", (0, 0, 1.25), (0, 0, 1.38), "Bip001Spine")
    _add_bone(eb, "Bip001Spine2", (0, 0, 1.38), (0, 0, 1.5), "Bip001Spine1")
    _add_bone(eb, "Bip001Neck", (0, 0, 1.5), (0, 0, 1.58), "Bip001Spine2")
    _add_bone(eb, "Bip001Head", (0, 0, 1.58), (0, 0, 1.72), "Bip001Neck")

    # WuWa / UEFormat space: +X is character left, -Y is forward, +Z is up.
    for side, sx in (("L", 1.0), ("R", -1.0)):
        _add_bone(eb, f"Bip001{side}Clavicle", (0.04 * sx, -0.02, 1.47), (0.16 * sx, -0.06, 1.47), "Bip001Spine2")
        _add_bone(eb, f"Bip001{side}UpperArm", (0.16 * sx, -0.06, 1.47), (0.42 * sx, -0.06, 1.46), f"Bip001{side}Clavicle", True)
        _add_bone(eb, f"Bip001{side}Forearm", (0.42 * sx, -0.06, 1.46), (0.67 * sx, -0.08, 1.45), f"Bip001{side}UpperArm", True)
        _add_bone(eb, f"Bip001{side}Hand", (0.67 * sx, -0.08, 1.45), (0.77 * sx, -0.08, 1.45), f"Bip001{side}Forearm", True)

        # Thumb (0 -> 01 -> 02) and four three-joint fingers (no Finger13).
        _add_bone(eb, f"Bip001{side}Finger0", (0.73 * sx, -0.09, 1.47), (0.77 * sx, -0.11, 1.47), f"Bip001{side}Hand")
        _add_bone(eb, f"Bip001{side}Finger01", (0.77 * sx, -0.11, 1.47), (0.81 * sx, -0.12, 1.47), f"Bip001{side}Finger0", True)
        _add_bone(eb, f"Bip001{side}Finger02", (0.81 * sx, -0.12, 1.47), (0.85 * sx, -0.13, 1.47), f"Bip001{side}Finger01", True)
        for fi, oy in ((1, 0.02), (2, 0.0), (3, -0.02), (4, -0.04)):
            base = f"Bip001{side}Finger{fi}"
            _add_bone(eb, base, (0.75 * sx, oy, 1.47), (0.80 * sx, oy, 1.47), f"Bip001{side}Hand")
            _add_bone(eb, base + "1", (0.80 * sx, oy, 1.47), (0.85 * sx, oy, 1.47), base, True)
            _add_bone(eb, base + "2", (0.85 * sx, oy, 1.47), (0.90 * sx, oy, 1.47), base + "1", True)

        _add_bone(eb, f"Bip001{side}Thigh", (0.09 * sx, 0.01, 1.0), (0.09 * sx, 0.01, 0.55), "Bip001Pelvis")
        _add_bone(eb, f"Bip001{side}Calf", (0.09 * sx, 0.01, 0.55), (0.09 * sx, 0.03, 0.12), f"Bip001{side}Thigh", True)
        _add_bone(eb, f"Bip001{side}Foot", (0.09 * sx, 0.03, 0.12), (0.09 * sx, -0.07, 0.02), f"Bip001{side}Calf", True)
        _add_bone(eb, f"Bip001{side}Toe0", (0.09 * sx, -0.07, 0.02), (0.09 * sx, -0.07, 0.06), f"Bip001{side}Foot", True)

    # Extra helper/secondary bones used by WuWa's post-Rigify grouping.
    _add_bone(eb, "Bip001LThighTwist", (0.13, 0.03, 0.95), (0.13, 0.03, 0.75), "Bip001LThigh")
    _add_bone(eb, "Bip001LUpArmTwist", (0.20, -0.06, 1.49), (0.38, -0.06, 1.49), "Bip001LUpperArm")
    _add_bone(eb, "Bone_Chest001", (0.04, -0.02, 1.38), (0.04, -0.02, 1.46), "Bip001Spine2")
    _add_bone(eb, "Bip001Piao001", (0.06, -0.02, 1.06), (0.06, -0.02, 0.98), "Bip001Pelvis")
    hair_parent = "Bip001Head"
    for i in range(1, 5):
        head = (-0.04, 0.0, 1.62 + 0.04 * (i - 1))
        tail = (-0.04, 0.0, 1.66 + 0.04 * (i - 1))
        name = f"Bone_Hair{i:03d}_M"
        _add_bone(eb, name, head, tail, hair_parent)
        hair_parent = name

    bpy.ops.object.mode_set(mode="OBJECT")
    return arm


def _build_mesh(arm):
    vertices = [
        (0.1, 0.1, 0.0), (0.1, -0.1, 0.0), (-0.1, -0.1, 0.0), (-0.1, 0.1, 0.0),
        (0.1, 0.1, 1.7), (0.1, -0.1, 1.7), (-0.1, -0.1, 1.7), (-0.1, 0.1, 1.7),
    ]
    faces = [
        (2, 1, 0), (3, 2, 0), (6, 7, 4), (5, 6, 4), (5, 4, 0), (1, 5, 0),
        (6, 5, 1), (2, 6, 1), (7, 6, 2), (3, 7, 2), (4, 7, 3), (0, 4, 3),
    ]
    mesh = bpy.data.meshes.new("R2T1TestMd10011_Mesh")
    mesh.from_pydata(vertices, [], faces)
    mesh.update()
    eye_mat = bpy.data.materials.new("M_Eye")
    body_mat = bpy.data.materials.new("M_Body")
    mesh.materials.append(eye_mat)
    mesh.materials.append(body_mat)
    for poly in mesh.polygons:
        poly.material_index = 0  # All faces use the Eye material for connectivity.
    obj = bpy.data.objects.new("R2T1TestMd10011", mesh)
    bpy.context.collection.objects.link(obj)
    mod = obj.modifiers.new("Armature", "ARMATURE")
    mod.object = arm
    obj.parent = arm

    # Shape keys used by the Rigify eye driver stage.
    obj.shape_key_add(name="Basis")
    for key_name in ("Pupil_L", "Pupil_R", "Pupil_Up", "Pupil_Down"):
        key = obj.shape_key_add(name=key_name, from_mix=False)
        for i in range(len(mesh.vertices)):
            key.data[i].co = mesh.vertices[i].co + Vector((-0.002, -0.01, 0.0))

    def add_group(name, weights):
        group = obj.vertex_groups.new(name=name)
        for idx, weight in weights.items():
            group.add([idx], weight, "REPLACE")
        return group

    add_group("Bip001Pelvis", {0: 1.0})
    add_group("Bip001Head", {4: 1.0})
    add_group("Bip001LThighTwist", {0: 0.5})
    add_group("Bip001LUpArmTwist", {1: 1.0})
    add_group("DEF-thigh.L", {0: 0.25})
    add_group("Bone_Chest001", {2: 1.0})
    add_group("Bip001Piao001", {3: 1.0})
    add_group("Bone_Hair001_M", {4: 1.0})
    return obj


def _group_weight(obj, group_name, vertex_index):
    group = obj.vertex_groups.get(group_name)
    if group is None:
        return None
    for elem in obj.data.vertices[vertex_index].groups:
        if elem.group == group.index:
            return elem.weight
    return 0.0


def _membership(rig, bone_name):
    bone = rig.data.bones.get(bone_name)
    if bone is None:
        return []
    return [col.name for col in rig.data.collections if bone_name in col.bones]


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    arm = _build_skeleton()
    mesh_obj = _build_mesh(arm)

    # Guard the fixture itself: left is +X and forward is -Y in WuWa space.
    assert arm.data.bones["Bip001LUpperArm"].head_local.x > 0
    assert arm.data.bones["Bip001RUpperArm"].head_local.x < 0
    foot = arm.data.bones["Bip001LFoot"]
    assert foot.tail_local.y < foot.head_local.y

    rig = rig_builder.generate_rigify_rig(arm, bpy.context)
    assert rig is not None and rig.type == "ARMATURE"
    assert rig.name == "RIG-R2T1TestMd10011_Armature", rig.name
    assert "ORG-Bone_Chest001" in rig.data.bones  # sanity check generated secondary bones
    assert "ORG-Bip001LThighTwist.L" in rig.data.bones

    # Original armature is removed by the WuWa workflow.
    assert "R2T1TestMd10011_Armature" not in bpy.data.objects

    # Collection order and visibility.
    expected_cols = [
        "Torso", "Torso (Tweak)", "Fingers", "Fingers (Details)",
        "Arm.L (IK)", "Arm.R (IK)", "Arm.L (FK)", "Arm.R (FK)",
        "Arm.L (Tweak)", "Arm.R (Tweak)", "Leg.L (IK)", "Leg.R (IK)",
        "Leg.L (FK)", "Leg.R (FK)", "Leg.L (Tweak)", "Leg.R (Tweak)",
        "Hair 1", "Hair 2", "Cloth", "Skirt", "Breast / Tail",
        "Root", "Others", "ORG", "MCH", "DEF",
    ]
    assert [c.name for c in rig.data.collections] == expected_cols, [c.name for c in rig.data.collections]
    for name in ("ORG", "MCH", "DEF", "Torso (Tweak)", "Arm.L (FK)", "Leg.L (Tweak)", "Hair 1", "Skirt", "Breast / Tail"):
        assert rig.data.collections[name].is_visible is False, name
    for name in ("Torso", "Fingers", "Arm.L (IK)", "Leg.R (IK)", "Root"):
        assert rig.data.collections[name].is_visible is True, name

    # Eye controls and widgets.
    eye_tracker = rig.data.bones.get("EyeTracker")
    eye_l = rig.data.bones.get("Eye.L")
    eye_r = rig.data.bones.get("Eye.R")
    assert eye_tracker and eye_l and eye_r
    head_bone = rig.data.bones.get("Bip001Head") or rig.data.bones.get("ORG-head")
    assert head_bone is not None
    assert (eye_tracker.head_local - head_bone.head_local - Vector((0.0, -0.15, 0.03))).length < 1e-5
    assert (eye_l.head_local - eye_tracker.head_local - Vector((0.03, 0.0, 0.0))).length < 1e-5
    assert (eye_r.head_local - eye_tracker.head_local - Vector((-0.03, 0.0, 0.0))).length < 1e-5
    assert eye_l.parent == eye_tracker and eye_r.parent == eye_tracker
    assert _membership(rig, "EyeTracker") == ["Torso"]
    for widget_name in ("WGT-rig_eyes", "WGT-rig_eye.L", "WGT-rig_eye.R"):
        widget = bpy.data.objects.get(widget_name)
        assert widget is not None, widget_name
        assert any(c.name.startswith("WGTS") for c in widget.users_collection), widget_name
        assert all(c.name.startswith("WGTS") for c in widget.users_collection), widget_name
        expected_loc = (
            Vector((-0.3, 0.0, 0.0)) if widget_name.endswith("eye.L") else
            Vector((0.3, 0.0, 0.0)) if widget_name.endswith("eye.R") else
            Vector((0.0, 0.0, 0.0))
        )
        assert (widget.location - expected_loc).length < 1e-5, (widget_name, widget.location[:])
    assert rig.pose.bones["EyeTracker"].custom_shape.name == "WGT-rig_eyes"
    assert rig.pose.bones["Eye.L"].custom_shape.name == "WGT-rig_eye.L"
    assert rig.pose.bones["Eye.R"].custom_shape.name == "WGT-rig_eye.R"

    # Pupil shape-key splitting and drivers.
    keys = mesh_obj.data.shape_keys.key_blocks
    for source_name in ("Pupil_L", "Pupil_R", "Pupil_Up", "Pupil_Down"):
        assert source_name + ".L" in keys and source_name + ".R" in keys
    basis = keys["Basis"]
    key_l = keys["Pupil_L.L"]
    key_r = keys["Pupil_L.R"]
    for i, vertex in enumerate(mesh_obj.data.vertices):
        base = basis.data[i].co
        if base.x >= 0:
            target = key_l.data[i].co
        else:
            target = key_r.data[i].co
        expected = base + Vector((-0.004, -0.02 + 0.001, 0.0))
        assert (target - expected).length < 1e-5, (i, target, expected)
    animation = mesh_obj.data.shape_keys.animation_data
    assert animation is not None
    drivers = {d.data_path: d.driver for d in animation.drivers}
    assert len([p for p in drivers if p.startswith('key_blocks["Pupil_')]) == 12, drivers.keys()
    for source_name, axis in (("Pupil_L", "LOC_X"), ("Pupil_R", "LOC_X"), ("Pupil_Up", "LOC_Y"), ("Pupil_Down", "LOC_Y"),):
        for key_name, bone_name in (
            (source_name, "EyeTracker"),
            (source_name + ".L", "Eye.L"),
            (source_name + ".R", "Eye.R"),
        ):
            path = f'key_blocks["{key_name}"].value'
            assert path in drivers, path
            driver = drivers[path]
            assert driver.type == "SCRIPTED"
            var = driver.variables[0]
            assert var.targets[0].bone_target == bone_name
            assert var.targets[0].transform_type == axis

    # Mesh re-parenting, modifier target, vertex-group resolution, and weight transfer.
    assert mesh_obj.parent == rig
    arm_mods = [m for m in mesh_obj.modifiers if m.type == "ARMATURE"]
    assert arm_mods and arm_mods[0].object == rig
    assert abs(_group_weight(mesh_obj, "DEF-thigh.L", 0) - 0.75) < 1e-6
    assert mesh_obj.vertex_groups.get("ORG-Bip001LThighTwist.L") is None
    assert mesh_obj.vertex_groups.get("ORG-Bip001LThighTwist") is None
    assert _group_weight(mesh_obj, "DEF-upper_arm.L", 1) == 1.0
    assert mesh_obj.vertex_groups.get("ORG-Bip001LUpArmTwist.L") is None
    assert _group_weight(mesh_obj, "DEF-Pelvis", 0) == 1.0
    assert _group_weight(mesh_obj, "DEF-head", 4) == 1.0
    rig_bone_names = {b.name for b in rig.data.bones}
    unresolved = [g.name for g in mesh_obj.vertex_groups if g.name not in rig_bone_names]
    assert not unresolved, unresolved

    # Secondary collection groups.
    assert _membership(rig, "ORG-Bone_Chest001") == ["Breast / Tail"]
    assert _membership(rig, "ORG-Bip001Piao001") == ["Skirt"]
    assert "Hair 2" in _membership(rig, "ORG-Bone_Hair001_M"), _membership(rig, "ORG-Bone_Hair001_M")

    # Toe FK control, collections, and IK/FK driver constraints.
    for side in (".L", ".R"):
        toe_fk = rig.data.bones.get(f"toe_fk{side}")
        assert toe_fk is not None and toe_fk.parent and toe_fk.parent.name == f"foot_fk{side}"
        assert _membership(rig, f"toe_fk{side}") == [f"Leg.{side[1]} (FK)"]
        org_toe = rig.pose.bones[f"ORG-toe_ik{side}"]
        constraints = {c.name: c for c in org_toe.constraints}
        assert "Copy Rotation FK" in constraints
        con = constraints["Copy Rotation FK"]
        assert con.type == "COPY_ROTATION" and con.subtarget == f"toe_fk{side}"
    rig_driver_paths = [d.data_path for d in rig.animation_data.drivers]
    assert any('ORG-toe_ik.L' in p and 'influence' in p for p in rig_driver_paths)
    assert any('ORG-toe_ik.R' in p and 'influence' in p for p in rig_driver_paths)

    # Neck/head tweak helper bones.
    assert "Bip001Neck._fk" in rig.data.bones and "Bip001Head._fk" in rig.data.bones
    assert rig.data.bones["Bip001Neck"].parent.name == "Bip001Neck._fk"
    assert rig.data.bones["Bip001Head"].parent.name == "Bip001Head._fk"
    assert _membership(rig, "Bip001Neck._fk") == ["Torso (Tweak)"]
    assert _membership(rig, "Bip001Head._fk") == ["Torso (Tweak)"]
    assert _membership(rig, "Bip001Neck") == ["Torso"]
    assert _membership(rig, "Bip001Head") == ["Torso"]
    assert rig.pose.bones["Bip001Neck._fk"].custom_shape_transform == rig.pose.bones["Bip001Neck"]
    assert rig.pose.bones["Bip001Head._fk"].custom_shape_transform == rig.pose.bones["Bip001Head"]

    # IK pole VIS bones moved to IK collections.
    for pole, col in (
        ("VIS_upper_arm_ik_pole.L", "Arm.L (IK)"),
        ("VIS_upper_arm_ik_pole.R", "Arm.R (IK)"),
        ("VIS_thigh_ik_pole.L", "Leg.L (IK)"),
        ("VIS_thigh_ik_pole.R", "Leg.R (IK)"),
    ):
        assert _membership(rig, pole) == [col], (pole, _membership(rig, pole))

    # Root/head/neck custom shape settings and display mode.
    assert rig.pose.bones["neck"].custom_shape_translation.y > 0
    assert rig.pose.bones["neck"].custom_shape_scale_xyz[:] == (1.5, 1.5, 1.5)
    assert rig.pose.bones["head"].custom_shape_scale_xyz[:] == (2.0, 2.0, 2.0)
    assert rig.data.display_type == "STICK"
    assert rig.show_in_front is True
    assert all(abs((b.tail_local - b.head_local).length) <= 1.0 + 1e-6 for b in rig.data.bones)

    print("RIGIFY TEST OK")


if __name__ == "__main__":
    main()

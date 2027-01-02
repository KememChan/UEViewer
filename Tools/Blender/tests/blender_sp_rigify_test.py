"""Headless Blender test: Silver Palace skeleton Rigify support.

The fixture mirrors SK_CynthiaDefault_C_Body01 proportions/names
(root > pelvis > spine_01..03 > neck_01 > head, clavicle/upperarm/
lowerarm/hand, thigh/calf/foot/ball, thumb/index/middle/ring/pinky
_01..03, *_twist_01 helpers) in UEFormat Blender space (+X left,
-Y forward, +Z up) at the default 0.02 import scale.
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


def _add(eb, name, head, tail, parent=None, connect=False):
    bone = eb.new(name)
    bone.head = Vector(head)
    bone.tail = Vector(tail)
    if parent:
        bone.parent = eb[parent]
        bone.use_connect = connect
    return bone


def _build():
    arm_data = bpy.data.armatures.new("SK_CynthiaDefault_C_Body01_ArmatureData")
    arm = bpy.data.objects.new("SK_CynthiaDefault_C_Body01_Armature", arm_data)
    bpy.context.collection.objects.link(arm)
    bpy.context.view_layer.objects.active = arm
    arm.select_set(True)
    bpy.ops.object.mode_set(mode="EDIT")
    eb = arm_data.edit_bones

    _add(eb, "root", (0, 0, 0), (0, 0, 0.08))
    _add(eb, "pelvis", (0, -0.01, 1.17), (0, -0.02, 1.36), "root")
    _add(eb, "spine_01", (0, -0.02, 1.36), (0, -0.03, 1.45), "pelvis", True)
    _add(eb, "spine_02", (0, -0.03, 1.45), (0, -0.03, 1.53), "spine_01", True)
    _add(eb, "spine_03", (0, -0.03, 1.53), (0, 0.01, 1.77), "spine_02", True)
    _add(eb, "neck_01", (0, 0.01, 1.77), (0, 0.01, 1.87), "spine_03", True)
    _add(eb, "head", (0, 0.01, 1.87), (0, 0.01, 2.27), "neck_01", True)
    _add(eb, "face_main", (0, -0.05, 1.95), (0, -0.09, 1.95), "head")
    _add(eb, "jaw_01", (0, -0.05, 1.90), (0, -0.09, 1.88), "head")
    _add(eb, "lowerteeth", (0, -0.10, 1.92), (0, -0.13, 1.92), "head")
    for side, sx in (("l", 1.0), ("r", -1.0)):
        _add(eb, f"eyeBall_{side}", (0.05 * sx, -0.09, 2.0),
             (0.05 * sx, -0.13, 2.0), "head")
        for i, x in enumerate((0.02, 0.05, 0.08), start=1):
            _add(eb, f"eyebrow0{i}_{side}", (x * sx, -0.10, 2.08),
                 (x * sx, -0.13, 2.08), "face_main")
        _add(eb, f"upeyelid_{side}", (0.05 * sx, -0.11, 2.03),
             (0.05 * sx, -0.14, 2.03), "face_main")
        _add(eb, f"loweyelid_{side}", (0.05 * sx, -0.11, 1.97),
             (0.05 * sx, -0.14, 1.97), "face_main")
        _add(eb, f"angulusoris_{side}", (0.03 * sx, -0.11, 1.90),
             (0.03 * sx, -0.14, 1.90), "face_main")
        _add(eb, f"lipup_{side}", (0.015 * sx, -0.11, 1.915),
             (0.015 * sx, -0.14, 1.915), "face_main")
        _add(eb, f"lipdown_{side}", (0.015 * sx, -0.11, 1.895),
             (0.015 * sx, -0.14, 1.895), "face_main")
    _add(eb, "lipup_m", (0, -0.11, 1.915), (0, -0.14, 1.915), "face_main")
    _add(eb, "lipdown_m", (0, -0.11, 1.895), (0, -0.14, 1.895), "face_main")
    _add(eb, "jaw_02", (0, -0.08, 1.88), (0, -0.11, 1.86), "face_main")
    # Duplicate Part1 hierarchy carrying the hair, like the real export.
    _add(eb, "Part1_head", (0, -0.05, 1.95), (0, -0.05, 2.20), "neck_01")
    _add(eb, "Part1_dyn_hair_main", (0, 0.05, 2.25), (0, 0.05, 2.35),
         "Part1_head")

    for side, sx in (("l", 1.0), ("r", -1.0)):
        _add(eb, f"clavicle_{side}", (0.02 * sx, 0.01, 1.73),
             (0.13 * sx, 0.02, 1.72), "spine_03")
        _add(eb, f"upperarm_{side}", (0.13 * sx, 0.02, 1.72),
             (0.35 * sx, 0.04, 1.49), f"clavicle_{side}", True)
        _add(eb, f"lowerarm_{side}", (0.35 * sx, 0.04, 1.49),
             (0.56 * sx, 0.04, 1.26), f"upperarm_{side}", True)
        _add(eb, f"hand_{side}", (0.56 * sx, 0.04, 1.26),
             (0.65 * sx, 0.04, 1.16), f"lowerarm_{side}", True)
        _add(eb, f"upperarm_twist_01_{side}", (0.24 * sx, 0.03, 1.61),
             (0.33 * sx, 0.04, 1.51), f"upperarm_{side}")
        _add(eb, f"lowerarm_twist_01_{side}", (0.45 * sx, 0.04, 1.38),
             (0.54 * sx, 0.04, 1.28), f"lowerarm_{side}")
        # Fingers continue the hand direction (down and out).
        for finger, oy in (("thumb", -0.03), ("index", -0.01),
                           ("middle", 0.0), ("ring", 0.01), ("pinky", 0.02)):
            parent = f"hand_{side}"
            base = Vector((0.62 * sx, 0.04 + oy, 1.19))
            step = Vector((0.035 * sx, 0.0, -0.035))
            for joint in (1, 2, 3):
                name = f"{finger}_0{joint}_{side}"
                _add(eb, name, base, base + step, parent, joint > 1)
                base = base + step
                parent = name
        _add(eb, f"thigh_{side}", (0.11 * sx, -0.01, 1.17),
             (0.10 * sx, -0.01, 0.63), "pelvis")
        _add(eb, f"calf_{side}", (0.10 * sx, -0.01, 0.63),
             (0.09 * sx, 0.02, 0.11), f"thigh_{side}", True)
        _add(eb, f"foot_{side}", (0.09 * sx, 0.02, 0.11),
             (0.09 * sx, -0.07, 0.03), f"calf_{side}", True)
        _add(eb, f"ball_{side}", (0.09 * sx, -0.07, 0.03),
             (0.09 * sx, -0.14, 0.03), f"foot_{side}", True)
        _add(eb, f"thigh_twist_01_{side}", (0.11 * sx, -0.01, 0.90),
             (0.10 * sx, -0.01, 0.70), f"thigh_{side}")
        _add(eb, f"calf_twist_01_{side}", (0.10 * sx, 0.0, 0.37),
             (0.09 * sx, 0.01, 0.20), f"calf_{side}")

    bpy.ops.object.mode_set(mode="OBJECT")

    mesh = bpy.data.meshes.new("SK_CynthiaDefault_C_Body01_Mesh")
    mesh.from_pydata(
        [(0.1, 0.1, 0), (0.1, -0.1, 0), (-0.1, -0.1, 0), (-0.1, 0.1, 0),
         (0.1, 0.1, 2.4), (0.1, -0.1, 2.4), (-0.1, -0.1, 2.4), (-0.1, 0.1, 2.4)],
        [], [(2, 1, 0), (3, 2, 0), (6, 7, 4), (5, 6, 4), (5, 4, 0), (1, 5, 0),
             (6, 5, 1), (2, 6, 1), (7, 6, 2), (3, 7, 2), (4, 7, 3), (0, 4, 3)])
    mesh.update()
    obj = bpy.data.objects.new("SK_CynthiaDefault_C_Body01", mesh)
    bpy.context.collection.objects.link(obj)
    mod = obj.modifiers.new("Armature", "ARMATURE")
    mod.object = arm
    obj.parent = arm
    for group_name, weights in (
            ("pelvis", {0: 1.0}), ("head", {4: 1.0}),
            ("upperarm_twist_01_l", {1: 1.0}),
            ("thigh_twist_01_l", {0: 0.5}), ("eyeBall_l", {5: 1.0})):
        group = obj.vertex_groups.new(name=group_name)
        for idx, weight in weights.items():
            group.add([idx], weight, "REPLACE")
    return arm, obj


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    arm, mesh_obj = _build()
    assert rig_builder.is_silver_palace_armature(arm)
    assert rig_builder.is_biped_armature(arm)

    rig = rig_builder.generate_rigify_rig(arm, bpy.context)
    assert rig is not None and rig.type == "ARMATURE"
    names = {b.name for b in rig.data.bones}
    for expected in ("torso", "hips", "chest", "neck", "head",
                     "shoulder.L", "upper_arm_ik.L", "hand_ik.L",
                     "thigh_ik.L", "foot_ik.L", "toe_ik.L",
                     "thumb.01.L", "f_index.01.L",
                     "ORG-Pelvis", "ORG-Spine2", "ORG-upper_arm.L",
                     "ORG-eyeBall_l", "ORG-face_main", "root"):
        assert expected in names, (expected, sorted(names)[:40])
    # Mesh retargeted to the rig with renamed/ORG-prefixed groups and
    # twist weights transferred to DEF- groups like WuWa.
    assert mesh_obj.parent == rig
    groups = {g.name for g in mesh_obj.vertex_groups}
    assert "ORG-Pelvis" in groups, groups
    assert "ORG-eyeBall_l" in groups, groups
    assert "DEF-upper_arm.L" in groups, groups
    assert "DEF-thigh.L" in groups, groups
    # Finger masters sit at each finger base, not collapsed onto the
    # hand tail.
    master_heads = {
        tuple(rig.data.bones[f"f_{finger}.01_master.L"].head_local)
        for finger in ("index", "middle", "ring", "pinky")}
    assert len(master_heads) == 4, master_heads
    index_master = rig.data.bones["f_index.01_master.L"].head_local
    assert abs(index_master.y - 0.03) < 0.01, index_master
    assert abs(index_master.z - 1.19) < 0.01, index_master

    # Hair on the duplicate Part1 hierarchy follows the head control.
    hair = rig.pose.bones["ORG-Part1_dyn_hair_main"]
    bpy.context.view_layer.update()
    hair_before = hair.head.copy()
    rig.pose.bones["head"].rotation_mode = "XYZ"
    rig.pose.bones["head"].rotation_euler.z = 0.8
    bpy.context.view_layer.update()
    assert (hair.head - hair_before).length > 0.02, (hair_before, hair.head)
    rig.pose.bones["head"].rotation_euler.z = 0.0
    bpy.context.view_layer.update()

    # Face panel drives SP face bones (no shape keys on the mesh).
    assert rig_builder.create_face_panel(rig, bpy.context)
    pb = rig.pose.bones
    assert any(c.name.startswith("SPFP_")
               for c in pb["ORG-eyebrow02_l"].constraints)

    def head_z(name):
        bpy.context.view_layer.update()
        return (rig.matrix_world @ pb[name].head).z

    brow0 = head_z("ORG-eyebrow02_l")
    pb["B_Happy"].location.y = 0.02
    assert head_z("ORG-eyebrow02_l") > brow0 + 0.005, brow0
    pb["B_Happy"].location.y = 0.0

    lip0 = head_z("ORG-lipdown_m")
    pb["Mouth"].location.y = 0.02
    assert head_z("ORG-lipdown_m") < lip0 - 0.01, lip0
    pb["Mouth"].location.y = 0.0

    lid0 = head_z("ORG-upeyelid_l")
    pb["Eye.L"].scale.y = 0.5
    assert head_z("ORG-upeyelid_l") < lid0 - 0.01, lid0
    pb["Eye.L"].scale.y = 1.0
    print("SP RIGIFY TEST OK")


if __name__ == "__main__":
    main()

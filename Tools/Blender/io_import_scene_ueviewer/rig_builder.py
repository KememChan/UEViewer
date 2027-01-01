# -*- coding: utf-8 -*-
"""
UEViewer Rig Builder: Rigify Generator & Interactive Face Panel Rigging
Generates full Rigify body rig (Hands, Feet, Spine, Head with IK/FK) and
an interactive on-face Face Panel (Eyebrows, Eyes, Mouth, Expressions)
matching standard Wuthering Waves / Unreal character rigs.
"""

import bpy
import bmesh
import math
import mathutils
from mathutils import Vector, Matrix
from math import pi, cos, sin
from collections import defaultdict, deque

# Required Biped bones for Rigify generation
REQUIRED_BIPED_BONES = [
    "Bip001Pelvis", "Bip001Spine", "Bip001Spine1", "Bip001Spine2",
    "Bip001Neck", "Bip001Head",
    "Bip001LClavicle", "Bip001RClavicle",
    "Bip001LUpperArm", "Bip001RUpperArm",
    "Bip001LForearm", "Bip001RForearm",
    "Bip001LHand", "Bip001RHand",
    "Bip001LThigh", "Bip001RThigh",
    "Bip001LCalf", "Bip001RCalf",
    "Bip001LFoot", "Bip001RFoot",
    "Bip001LToe0", "Bip001RToe0",
    "Bip001LFinger0", "Bip001RFinger0",
]

# Shape keys managed by the Face Panel drivers
ALL_FACE_PANEL_SHAPE_KEYS = [
    "E_Smile_L", "E_Smile_R", "E_Anger.L", "E_Anger.R", "E_Sad.L", "E_Sad.R",
    "E_Focus.L", "E_Focus.R", "E_Insipid.L", "E_Insipid.R",
    "B_Anger", "B_Happy", "B_Cheerful", "B_Sad", "B_Flat", "B_Inside_Add",
    "E_Blephar", "M_Smile_L", "M_Smile_R", "M_Ennui_L", "M_Ennui_R",
    "P_M_Scale_Add.L", "P_M_Scale_Add.R", "P_M_L_Add", "P_M_R_Add",
    "E_Close", "E_Close.L", "E_Close.R", "Pupil_Scale", "E_Stare",
    "E", "I", "A", "U", "O",
    "M_OpenSmall", "M_Laugh", "M_Scared", "M_ScaredTooth", "M_Anger",
    "M_Trapezoid", "M_Nutcracker", "Aa", "M_A", "M_O",
    "B_Up_Add", "B_Down_Add", "B_AH_L", "B_AH_R",
    "Pupil_L", "Pupil_R", "Pupil_Up", "Pupil_Down",
    "Pupil_L.L", "Pupil_L.R", "Pupil_R.L", "Pupil_R.R",
    "Pupil_Up.L", "Pupil_Up.R", "Pupil_Down.L", "Pupil_Down.R",
]


def ensure_rigify_enabled():
    """Ensure Blender's built-in rigify addon is active.

    In background / factory-startup sessions the add-on preference entry may
    not exist yet, so make sure it is registered before enabling Rigify.
    """
    import sys
    import addon_utils
    try:
        addons = bpy.context.preferences.addons
        if addons.get("rigify") is None:
            entry = addons.new()
            entry.module = "rigify"
    except Exception as e:
        print(f"[UEViewer] Could not register rigify preference entry: {e}")

    _, active = addon_utils.check("rigify")
    if not active or "rigify" not in sys.modules:
        try:
            addon_utils.enable("rigify", default_set=True, persistent=False)
        except Exception as e:
            print(f"[UEViewer] Could not enable rigify addon: {e}")
        try:
            if not addon_utils.check("rigify")[1]:
                bpy.ops.preferences.addon_enable(module="rigify")
        except Exception:
            pass
        _, active = addon_utils.check("rigify")
    return bool(active)


def is_biped_armature(armature):
    """Check if the armature has all required Biped bones for Rigify setup."""
    if not armature or armature.type != "ARMATURE":
        return False
    bone_names = {b.name for b in armature.data.bones}
    return all(name in bone_names for name in REQUIRED_BIPED_BONES)


def select_bone(bone, state=True):
    """Safely select a bone across Blender versions."""
    if hasattr(bone, "select"):
        bone.select = state
    if hasattr(bone, "select_set"):
        bone.select_set(state)


def get_local_x(bone):
    return bone.matrix.to_3x3().col[0].normalized()


def angle_between(v1, v2):
    if v1.length == 0 or v2.length == 0:
        return math.pi
    return v1.angle(v2)


LEFT_FINGER_PAIRS = [
    ("Bip001LFinger1", "Bip001LFinger11"),
    ("Bip001LFinger11", "Bip001LFinger12"),
    ("Bip001LFinger12", "Bip001LFinger13"),
    ("Bip001LFinger2", "Bip001LFinger21"),
    ("Bip001LFinger21", "Bip001LFinger22"),
    ("Bip001LFinger22", "Bip001LFinger23"),
    ("Bip001LFinger3", "Bip001LFinger31"),
    ("Bip001LFinger31", "Bip001LFinger32"),
    ("Bip001LFinger32", "Bip001LFinger33"),
    ("Bip001LFinger4", "Bip001LFinger41"),
    ("Bip001LFinger41", "Bip001LFinger42"),
    ("Bip001LFinger42", "Bip001LFinger43"),
]

RIGHT_FINGER_PAIRS = [
    ("Bip001RFinger1", "Bip001RFinger11"),
    ("Bip001RFinger11", "Bip001RFinger12"),
    ("Bip001RFinger12", "Bip001RFinger13"),
    ("Bip001RFinger2", "Bip001RFinger21"),
    ("Bip001RFinger21", "Bip001RFinger22"),
    ("Bip001RFinger22", "Bip001RFinger23"),
    ("Bip001RFinger3", "Bip001RFinger31"),
    ("Bip001RFinger31", "Bip001RFinger32"),
    ("Bip001RFinger32", "Bip001RFinger33"),
    ("Bip001RFinger4", "Bip001RFinger41"),
    ("Bip001RFinger41", "Bip001RFinger42"),
    ("Bip001RFinger42", "Bip001RFinger43"),
]

SKIP_IF_FINGER13 = {
    ("Bip001LFinger1", "Bip001LFinger11"),
    ("Bip001LFinger2", "Bip001LFinger21"),
    ("Bip001LFinger3", "Bip001LFinger31"),
    ("Bip001LFinger4", "Bip001LFinger41"),
    ("Bip001RFinger1", "Bip001RFinger11"),
    ("Bip001RFinger2", "Bip001RFinger21"),
    ("Bip001RFinger3", "Bip001RFinger31"),
    ("Bip001RFinger4", "Bip001RFinger41"),
}

ALIGN_THRESHOLD = math.radians(5)
MOVE_AMOUNT = 0.0001


def align_finger_bones(armature):
    """
    Connects finger bone chains (head to child head) and aligns rolls
    to the hand palm plane so Rigify circle widgets wrap cleanly around
    finger segments and curl on local X.
    """
    ebones = armature.data.edit_bones

    # 1. Connect finger bone heads and tails along each finger chain
    for prefix in ["Bip001LFinger", "Bip001RFinger"]:
        for f in ["0", "1", "2", "3", "4"]:
            f0 = ebones.get(prefix + f)
            f1 = ebones.get(prefix + f + "1")
            f2 = ebones.get(prefix + f + "2")
            f3 = ebones.get(prefix + f + "3")
            chain = [b for b in [f0, f1, f2, f3] if b is not None]
            for i in range(len(chain) - 1):
                chain[i].tail = chain[i + 1].head.copy()
            if len(chain) >= 2:
                last = chain[-1]
                prev = chain[-2]
                last_dir = (prev.tail - prev.head).normalized()
                last.tail = last.head + last_dir * (prev.tail - prev.head).length * 0.8

    # 2. Resize hand bone to palm length and compute palm normal to align rolls
    for side in ["L", "R"]:
        hand_b = ebones.get(f"Bip001{side}Hand")
        index_b = (ebones.get(f"Bip001{side}Finger1") or ebones.get(f"Bip001{side}Finger11"))
        middle_b = (ebones.get(f"Bip001{side}Finger2") or ebones.get(f"Bip001{side}Finger21"))
        pinky_b = (ebones.get(f"Bip001{side}Finger4") or ebones.get(f"Bip001{side}Finger41"))

        # Resize hand bone so it spans the entire palm from wrist to knuckles
        if hand_b and middle_b:
            hand_b.tail = middle_b.head.copy()
        elif hand_b and index_b:
            hand_b.tail = index_b.head.copy()

        palm_norm = Vector((0.0, 0.0, 1.0))
        if hand_b and index_b and pinky_b:
            knuckle_across = (pinky_b.head - index_b.head).normalized()
            hand_along = (hand_b.tail - hand_b.head).normalized()
            calc_norm = hand_along.cross(knuckle_across).normalized()
            if calc_norm.length > 0.1:
                palm_norm = calc_norm

        if hand_b and palm_norm.length > 0.1:
            h_dir = (hand_b.tail - hand_b.head).normalized()
            target_x = h_dir.cross(palm_norm).normalized()
            if side == "R":
                target_x = -target_x
            if target_x.length > 0.1:
                hand_b.align_roll(target_x)

        for f in ["0", "1", "2", "3", "4"]:
            f0 = ebones.get(f"Bip001{side}Finger" + f)
            f1 = ebones.get(f"Bip001{side}Finger" + f + "1")
            f2 = ebones.get(f"Bip001{side}Finger" + f + "2")
            f3 = ebones.get(f"Bip001{side}Finger" + f + "3")
            chain = [b for b in [f0, f1, f2, f3] if b is not None]
            for b in chain:
                f_dir = (b.tail - b.head).normalized()
                target_x = f_dir.cross(palm_norm).normalized()
                if side == "R":
                    target_x = -target_x
                if target_x.length > 0.1:
                    b.align_roll(target_x)

    # 3. Fine-tune any nearly collinear bones so Rigify doesn't fail
    finger13_left = "Bip001LFinger13" in ebones
    finger13_right = "Bip001RFinger13" in ebones
    all_pairs = LEFT_FINGER_PAIRS + RIGHT_FINGER_PAIRS

    def check_alignment():
        for name1, name2 in all_pairs:
            if (finger13_left and (name1, name2) in SKIP_IF_FINGER13) or \
               (finger13_right and (name1, name2) in SKIP_IF_FINGER13):
                continue
            b1 = ebones.get(name1)
            b2 = ebones.get(name2)
            if b1 and b2:
                x1 = get_local_x(b1)
                x2 = get_local_x(b2)
                if angle_between(x1, x2) < ALIGN_THRESHOLD:
                    return True
        return False

    def apply_adjustment():
        if finger13_left or finger13_right:
            outward = [
                "Bip001LFinger11", "Bip001LFinger21", "Bip001LFinger31", "Bip001LFinger41",
                "Bip001RFinger11", "Bip001RFinger21", "Bip001RFinger31", "Bip001RFinger41"
            ]
            inward = [
                "Bip001LFinger13", "Bip001LFinger23", "Bip001LFinger33", "Bip001LFinger43",
                "Bip001RFinger13", "Bip001RFinger23", "Bip001RFinger33", "Bip001RFinger43"
            ]
        else:
            outward = [
                "Bip001LFinger1", "Bip001LFinger2", "Bip001LFinger3", "Bip001LFinger4",
                "Bip001RFinger1", "Bip001RFinger2", "Bip001RFinger3", "Bip001RFinger4"
            ]
            inward = [
                "Bip001LFinger12", "Bip001LFinger22", "Bip001LFinger32", "Bip001LFinger42",
                "Bip001RFinger12", "Bip001RFinger22", "Bip001RFinger32", "Bip001RFinger42"
            ]
        for bn in outward:
            b = ebones.get(bn)
            if b:
                b.tail += get_local_x(b) * MOVE_AMOUNT
        for bn in inward:
            b = ebones.get(bn)
            if b:
                b.tail -= get_local_x(b) * MOVE_AMOUNT

    count = 0
    while check_alignment() and count < 100:
        apply_adjustment()
        count += 1


# -----------------------------------------------------------------------------
# 1. Custom Wireframe Shapes Generator
# -----------------------------------------------------------------------------

def get_or_create_collection(name):
    if name in bpy.data.collections:
        return bpy.data.collections[name]
    coll = bpy.data.collections.new(name)
    bpy.context.scene.collection.children.link(coll)
    coll.hide_viewport = True
    return coll


def create_outline_widget(name, verts_2d, coll):
    full_name = f"Custom{name}"
    if full_name in bpy.data.objects:
        return bpy.data.objects[full_name]
    mesh = bpy.data.meshes.new(full_name)
    obj = bpy.data.objects.new(full_name, mesh)
    coll.objects.link(obj)
    obj.hide_viewport = True
    obj.hide_render = True

    bm = bmesh.new()
    verts = [bm.verts.new((x, y, 0)) for x, y in verts_2d]
    bm.verts.ensure_lookup_table()
    for i in range(len(verts)):
        bm.edges.new((verts[i], verts[(i + 1) % len(verts)]))
    bm.to_mesh(mesh)
    bm.free()
    return obj


def create_lines_widget(name, line_pairs, coll):
    full_name = f"Custom{name}"
    if full_name in bpy.data.objects:
        return bpy.data.objects[full_name]
    mesh = bpy.data.meshes.new(full_name)
    obj = bpy.data.objects.new(full_name, mesh)
    coll.objects.link(obj)
    obj.hide_viewport = True
    obj.hide_render = True

    bm = bmesh.new()
    for (x1, y1), (x2, y2) in line_pairs:
        v1 = bm.verts.new((x1, y1, 0))
        v2 = bm.verts.new((x2, y2, 0))
        bm.edges.new((v1, v2))
    bm.to_mesh(mesh)
    bm.free()
    return obj


def create_capsule_path(bm, radius=0.14, spacing=0.6):
    segments = 16
    left_x = -spacing / 2
    right_x = spacing / 2
    verts = []
    for i in range(segments + 1):
        angle = pi / 2 + pi * i / segments
        verts.append(bm.verts.new((left_x + cos(angle) * radius, sin(angle) * radius, 0)))
    for i in range(segments + 1):
        angle = -pi / 2 + pi * i / segments
        verts.append(bm.verts.new((right_x + cos(angle) * radius, sin(angle) * radius, 0)))
    return verts


def create_double_capsule_widget(name, inner_radius=0.14, outer_radius=0.17, spacing=0.6, coll=None):
    if name in bpy.data.objects:
        return bpy.data.objects[name]
    mesh = bpy.data.meshes.new(name + "_Mesh")
    obj = bpy.data.objects.new(name, mesh)
    if coll:
        coll.objects.link(obj)
    else:
        bpy.context.collection.objects.link(obj)
    obj.hide_viewport = True
    obj.hide_render = True

    bm = bmesh.new()
    v_in = create_capsule_path(bm, inner_radius, spacing)
    for i in range(len(v_in)):
        bm.edges.new((v_in[i], v_in[(i + 1) % len(v_in)]))
    v_out = create_capsule_path(bm, outer_radius, spacing)
    for i in range(len(v_out)):
        bm.edges.new((v_out[i], v_out[(i + 1) % len(v_out)]))
    bm.to_mesh(mesh)
    bm.free()

    obj.rotation_euler[0] = pi / 2
    obj.name = name
    return obj


def create_circle_widget(name, radius=0.1, coll=None, location=(0.0, 0.0, 0.0)):
    if name in bpy.data.objects:
        return bpy.data.objects[name]
    mesh = bpy.data.meshes.new(name + "_Mesh")
    obj = bpy.data.objects.new(name, mesh)
    if coll:
        coll.objects.link(obj)
    else:
        bpy.context.collection.objects.link(obj)
    obj.location = location
    obj.hide_viewport = True
    obj.hide_render = True

    bm = bmesh.new()
    segments = 32
    verts = [bm.verts.new((cos(2 * pi * i / segments) * radius, sin(2 * pi * i / segments) * radius, 0)) for i in range(segments)]
    for i in range(segments):
        bm.edges.new((verts[i], verts[(i + 1) % segments]))
    bm.to_mesh(mesh)
    bm.free()

    obj.rotation_euler[0] = pi / 2
    obj.name = name
    return obj


# -----------------------------------------------------------------------------
# 2. Rigify Rig Generator
# -----------------------------------------------------------------------------

# Twist/helper vertex groups merged into Rigify DEF- deform groups, matching
# the WuWa Rigify workflow.
WUWA_WEIGHT_MAPPINGS = {
    "ORG-Bip001UpArmTwist.L": "DEF-upper_arm.L",
    "ORG-Bip001UpArmTwist1.L": "DEF-upper_arm.L",
    "ORG-Bip001UpArmTwist2.L": "DEF-upper_arm.L.001",
    "ORG-upper_arm.L": "DEF-upper_arm.L.001",
    "ORG-forearm.L": "DEF-forearm.L",
    "ORG-Bip001ForeTwist.L": "DEF-forearm.L.001",
    "ORG-Bip001ForeTwist1.L": "DEF-forearm.L.001",
    "ORG-Bone_HandTwist_L": "DEF-forearm.L.001",
    "ORG-Bip001ForeTwist2.L": "DEF-forearm.L.001",
    "ORG-Bip001_L_Elbow_F": "DEF-upper_arm.L.001",
    "ORG-Bip001_L_Elbow_B": "DEF-upper_arm.L.001",
    "ORG-Bip001UpArmTwist.R": "DEF-upper_arm.R",
    "ORG-Bip001UpArmTwist1.R": "DEF-upper_arm.R",
    "ORG-Bip001UpArmTwist2.R": "DEF-upper_arm.R.001",
    "ORG-upper_arm.R": "DEF-upper_arm.R.001",
    "ORG-forearm.R": "DEF-forearm.R",
    "ORG-Bip001ForeTwist.R": "DEF-forearm.R.001",
    "ORG-Bip001ForeTwist1.R": "DEF-forearm.R.001",
    "ORG-Bone_HandTwist_R": "DEF-forearm.R.001",
    "ORG-Bip001ForeTwist2.R": "DEF-forearm.R.001",
    "ORG-Bip001_R_Elbow_F": "DEF-upper_arm.R.001",
    "ORG-Bip001_R_Elbow_B": "DEF-upper_arm.R.001",
    "ORG-Bip001ThighTwist.L": "DEF-thigh.L",
    "ORG-thigh.L": "DEF-thigh.L.001",
    "ORG-Bip001_L_Calf": "DEF-shin.L",
    "ORG-Bip001_L_Knee_B": "DEF-thigh.L.001",
    "ORG-Bip001_L_Knee_F": "DEF-thigh.L.001",
    "ORG-Bip001ThighTwist1.L": "DEF-thigh.L",
    "ORG-Bip001_L_CalfTwist": "DEF-shin.L.001",
    "ORG-Bip001ThighTwist.R": "DEF-thigh.R",
    "ORG-thigh.R": "DEF-thigh.R.001",
    "ORG-Bip001_R_Calf": "DEF-shin.R",
    "ORG-Bip001_R_Knee_B": "DEF-thigh.R.001",
    "ORG-Bip001_R_Knee_F": "DEF-thigh.R.001",
    "ORG-Bip001ThighTwist1.R": "DEF-thigh.R",
    "ORG-Bip001_R_CalfTwist": "DEF-shin.R.001",
}


def _augment_weight_mapping_variants(mapping):
    """Add names produced by this add-on's Bip001 side-suffix rename logic."""
    variants = dict(mapping)
    for source, target in mapping.items():
        if not source.startswith("ORG-"):
            continue
        name = source[4:]
        for side in ("L", "R"):
            suffix = "." + side
            if not name.startswith("Bip001") or not name.endswith(suffix):
                continue
            stem = name[len("Bip001"):-len(suffix)]
            if not stem or stem.startswith(side + "_"):
                continue
            for candidate in (
                "Bip001" + side + stem + suffix,
                "Bip001" + side + stem,
                "Bip001" + stem,
            ):
                variants.setdefault("ORG-" + candidate, target)
    return variants


WEIGHT_TRANSFER_MAPPING = _augment_weight_mapping_variants(WUWA_WEIGHT_MAPPINGS)


def unlock_bone_transforms(pbone):
    """Match WuWa's helper: make secondary bones editable in pose mode."""
    pbone.lock_location = (False, False, False)
    pbone.lock_rotation_w = False
    pbone.lock_rotation = (False, False, False)
    pbone.lock_scale = (False, False, False)


def move_bone_to_collection(rig_obj, bone, collection_index):
    """Move a bone exclusively into one bone collection (unassign elsewhere)."""
    collections = rig_obj.data.collections
    if collection_index < 0 or collection_index >= len(collections):
        return False
    target = collections[collection_index]
    for col in collections:
        if col == target:
            continue
        try:
            col.unassign(bone)
        except Exception:
            pass
    try:
        target.assign(bone)
    except Exception:
        return False
    return True


def move_pose_bones_to_collection(rig_obj, bone_names, collection_index):
    moved = False
    for name in bone_names:
        if not name:
            continue
        bone = rig_obj.data.bones.get(name)
        if bone and move_bone_to_collection(rig_obj, bone, collection_index):
            moved = True
    return moved


def move_bones_by_keyword(rig_obj, keyword, collection_index, unlock=True):
    collections = rig_obj.data.collections
    if collection_index < 0 or collection_index >= len(collections):
        return 0
    matched = []
    for pbone in rig_obj.pose.bones:
        if keyword in pbone.name:
            matched.append(pbone.name)
            if unlock:
                unlock_bone_transforms(pbone)
    for name in matched:
        bone = rig_obj.data.bones.get(name)
        if bone:
            move_bone_to_collection(rig_obj, bone, collection_index)
    return len(matched)


def get_hair_chain_length(bone):
    root = bone
    while root.parent and "Hair" in root.parent.name:
        root = root.parent
    length = 1
    current = root
    while current.children:
        hair_children = [c for c in current.children if "Hair" in c.name]
        if not hair_children:
            break
        current = hair_children[0]
        length += 1
    return length


def _find_meshes_for_armature(context, armature_obj):
    old_name = armature_obj.name
    meshes = []
    seen = set()

    def add(obj):
        if obj and obj.type == "MESH" and obj.name not in seen:
            seen.add(obj.name)
            meshes.append(obj)

    for obj in context.scene.objects:
        if obj.type != "MESH":
            continue
        attached = obj.parent == armature_obj
        for mod in obj.modifiers:
            if mod.type == "ARMATURE" and (
                mod.object == armature_obj or (mod.object and mod.object.name == old_name)
            ):
                attached = True
                break
        if attached:
            add(obj)
    for mesh_obj in list(meshes):
        seethru = bpy.data.objects.get(mesh_obj.name + "_SEETHRU")
        if seethru and seethru.type == "MESH":
            add(seethru)
    return meshes


def _prefix_vertex_groups(mesh_obj):
    for group in mesh_obj.vertex_groups:
        if not group.name.startswith(("ORG-", "DEF-")):
            group.name = "ORG-" + group.name


def _transfer_weights_to_deform(mesh_obj, rig_obj):
    vgroups = mesh_obj.vertex_groups
    rig_bones = rig_obj.data.bones
    vertices = mesh_obj.data.vertices
    for source, target in WEIGHT_TRANSFER_MAPPING.items():
        if target not in rig_bones:
            continue
        src_grp = vgroups.get(source)
        if src_grp is None:
            continue
        if source == target:
            continue
        tgt_grp = vgroups.get(target)
        if tgt_grp is None:
            tgt_grp = vgroups.new(name=target)
        src_idx = src_grp.index
        tgt_idx = tgt_grp.index
        for vert in vertices:
            src_weight = None
            tgt_weight = 0.0
            for g in vert.groups:
                if g.group == src_idx:
                    src_weight = g.weight if src_weight is None else src_weight + g.weight
                elif g.group == tgt_idx:
                    tgt_weight += g.weight
            if src_weight is not None:
                tgt_grp.add([vert.index], src_weight + tgt_weight, 'REPLACE')
                src_grp.remove([vert.index])
        # The source helper group is now empty; remove it so only deform
        # groups remain on the mesh.
        vgroups.remove(src_grp)


def _resolve_vertex_groups_to_bones(mesh_obj, rig_obj):
    """Map remaining prefixed groups onto Rigify deform/ORG bones.

    Raw UE vertex groups use source bone names (for example Bip001Pelvis).
    Prefer the matching Rigify DEF- bone when one exists, otherwise keep the
    ORG- group used by secondary/helper bones.
    """
    rig_bones = rig_obj.data.bones
    for group in list(mesh_obj.vertex_groups):
        base = group.name
        if base.startswith("ORG-"):
            base = base[4:]
        elif base.startswith("DEF-"):
            base = base[4:]
        if f"DEF-{base}" in rig_bones:
            group.name = f"DEF-{base}"
        elif f"ORG-{base}" in rig_bones:
            group.name = f"ORG-{base}"


def _retarget_mesh_to_rig(mesh_obj, old_armature, rig_obj):
    for mod in mesh_obj.modifiers:
        if mod.type == 'ARMATURE' and mod.object == old_armature:
            mod.object = rig_obj
    world = mesh_obj.matrix_world.copy()
    mesh_obj.parent = rig_obj
    mesh_obj.matrix_parent_inverse = rig_obj.matrix_world.inverted()
    mesh_obj.matrix_world = world


def _split_pupil_shape_keys(mesh_obj):
    if not mesh_obj or not mesh_obj.data.shape_keys:
        return
    target_material_name = None
    for slot in mesh_obj.material_slots:
        if slot.name and "Eye" in slot.name:
            target_material_name = slot.name
            break
    if not target_material_name:
        return

    slots = mesh_obj.material_slots
    polygons = mesh_obj.data.polygons
    relevant_face_vert_indices = set()
    connectivity = defaultdict(set)
    edge_faces = defaultdict(int)

    for poly in polygons:
        if poly.material_index < len(slots) and slots[poly.material_index].name == target_material_name:
            verts = poly.vertices
            for v in verts:
                relevant_face_vert_indices.add(v)
            for i in range(len(verts)):
                for j in range(i + 1, len(verts)):
                    vi, vj = verts[i], verts[j]
                    edge = tuple(sorted((vi, vj)))
                    connectivity[vi].add(vj)
                    connectivity[vj].add(vi)
                    edge_faces[edge] += 1

    if not relevant_face_vert_indices:
        return

    neighbor_depth = 4
    seed_vertices = {v for v, linked in connectivity.items() if len(linked) > 10}
    connected_vertices = set()
    visited = set()
    for seed in seed_vertices:
        queue = deque()
        queue.append((seed, 0))
        visited.add(seed)
        connected_vertices.add(seed)
        while queue:
            current, depth = queue.popleft()
            if depth >= neighbor_depth:
                continue
            for neighbor in connectivity[current]:
                if neighbor not in visited:
                    visited.add(neighbor)
                    connected_vertices.add(neighbor)
                    queue.append((neighbor, depth + 1))

    unconnected_vertices = relevant_face_vert_indices - connected_vertices
    border_vertices = set()
    for edge, count in edge_faces.items():
        if count == 1:
            border_vertices.update(edge)
    movable_unconnected = unconnected_vertices - border_vertices

    offset_connected = Vector((0.0, -0.001, 0.0))
    offset_unconnected = Vector((0.0, 0.001, 0.0))

    shape_keys = mesh_obj.data.shape_keys
    keys = shape_keys.key_blocks
    basis = shape_keys.reference_key
    source_shape_keys = ["Pupil_R", "Pupil_L", "Pupil_Up", "Pupil_Down"]

    for source_name in source_shape_keys:
        source_key = keys.get(source_name)
        if source_key is None:
            continue
        if keys.get(source_name + ".L") is not None and keys.get(source_name + ".R") is not None:
            continue
        key_l = mesh_obj.shape_key_add(name=source_name + ".L", from_mix=False)
        key_r = mesh_obj.shape_key_add(name=source_name + ".R", from_mix=False)
        for i in relevant_face_vert_indices:
            base_co = basis.data[i].co
            source_co = source_key.data[i].co
            delta = source_co - base_co
            if i in connected_vertices:
                offset = offset_connected
            elif i in movable_unconnected:
                offset = offset_unconnected
            else:
                offset = Vector((0.0, 0.0, 0.0))
            # WuWa space uses +X = character left.
            if base_co.x >= 0.0:
                key_l.data[i].co = base_co + delta * 2.0 + offset
            else:
                key_r.data[i].co = base_co + delta * 2.0 + offset


def _add_eye_shape_driver(shape_key, rig_obj, bone_name, transform_axis, expression):
    if shape_key is None:
        return
    try:
        shape_key.driver_remove('value')
    except Exception:
        pass
    driver = shape_key.driver_add('value').driver
    driver.type = 'SCRIPTED'
    var = driver.variables.new()
    var.name = 'bone_' + transform_axis[-1].lower()
    var.type = 'TRANSFORMS'
    target = var.targets[0]
    target.id = rig_obj
    target.bone_target = bone_name
    target.transform_type = transform_axis
    target.transform_space = 'LOCAL_SPACE'
    driver.expression = expression


def _setup_eye_shape_drivers(rig_obj, meshes):
    axis_map = {
        "Pupil_L": "LOC_X",
        "Pupil_R": "LOC_X",
        "Pupil_Up": "LOC_Y",
        "Pupil_Down": "LOC_Y",
    }
    expressions = {
        "Pupil_L": 'max(min((bone_x * 10), 1), 0) if bone_x > 0 else 0',
        "Pupil_R": 'max(min((-bone_x * 10), 1), 0) if bone_x < 0 else 0',
        "Pupil_Up": 'max(min((bone_y * 10), 1), 0) if bone_y > 0 else 0',
        "Pupil_Down": 'max(min((-bone_y * 10), 1), 0) if bone_y < 0 else 0',
    }
    for mesh_obj in meshes:
        if not mesh_obj or not mesh_obj.data.shape_keys:
            continue
        blocks = mesh_obj.data.shape_keys.key_blocks
        for prefix, axis in axis_map.items():
            expr = expressions[prefix]
            _add_eye_shape_driver(blocks.get(prefix), rig_obj, "EyeTracker", axis, expr)
            for suffix in (".L", ".R"):
                _add_eye_shape_driver(
                    blocks.get(prefix + suffix), rig_obj, "Eye" + suffix, axis, expr
                )


def _find_or_create_wgts_collection(context):
    wgts_collection = None
    for col in bpy.data.collections:
        if col.name.startswith("WGTS_RIG-"):
            wgts_collection = col
            break
    if wgts_collection is None:
        for col in bpy.data.collections:
            if col.name.startswith("WGTS"):
                wgts_collection = col
                break
    if wgts_collection is None:
        wgts_collection = bpy.data.collections.new("WGTS_Custom")
        context.scene.collection.children.link(wgts_collection)
    return wgts_collection


def _link_widget_to_collection(obj, collection):
    if collection.objects.get(obj.name) is None:
        collection.objects.link(obj)
    for col in list(obj.users_collection):
        if col != collection:
            col.objects.unlink(obj)


def _setup_eye_tracker(rig_obj, meshes):
    context = bpy.context
    bpy.ops.object.mode_set(mode='EDIT')
    eb = rig_obj.data.edit_bones
    head_eb = eb.get("ORG-head") or eb.get("head")
    if head_eb:
        et_head = head_eb.head + Vector((0.0, -0.15, 0.03))
        eye_tracker = eb.get("EyeTracker") or eb.new("EyeTracker")
        eye_tracker.head = et_head
        eye_tracker.tail = et_head + Vector((0.0, 0.0, 0.03))
        eye_tracker.parent = head_eb
        eye_tracker.use_connect = False
        tail_offset = eye_tracker.tail - eye_tracker.head
        for side, x_off in (("L", 0.03), ("R", -0.03)):
            eye_bone = eb.get("Eye." + side) or eb.new("Eye." + side)
            eye_bone.head = et_head + Vector((x_off, 0.0, 0.0))
            eye_bone.tail = eye_bone.head + tail_offset
            eye_bone.parent = eye_tracker
            eye_bone.use_connect = False
    bpy.ops.object.mode_set(mode='OBJECT')

    wgts_collection = _find_or_create_wgts_collection(context)
    wgts_collection.hide_viewport = True
    eye_widget_l = create_circle_widget(
        "WGT-rig_eye.L", radius=0.1, coll=wgts_collection,
        location=Vector((-0.3, 0.0, 0.0)),
    )
    eye_widget_r = create_circle_widget(
        "WGT-rig_eye.R", radius=0.1, coll=wgts_collection,
        location=Vector((0.3, 0.0, 0.0)),
    )
    eyes_widget = create_double_capsule_widget(
        "WGT-rig_eyes", inner_radius=0.14, outer_radius=0.17,
        spacing=0.6, coll=wgts_collection,
    )
    for widget in (eye_widget_l, eye_widget_r, eyes_widget):
        if widget:
            _link_widget_to_collection(widget, wgts_collection)

    bpy.ops.object.mode_set(mode='POSE')
    pbones = rig_obj.pose.bones
    custom_shapes = {
        "EyeTracker": "WGT-rig_eyes",
        "Eye.L": "WGT-rig_eye.L",
        "Eye.R": "WGT-rig_eye.R",
    }
    for bone_name, shape_name in custom_shapes.items():
        pbone = pbones.get(bone_name)
        shape_obj = bpy.data.objects.get(shape_name)
        if pbone and shape_obj:
            pbone.custom_shape = shape_obj
            pbone.custom_shape_scale_xyz = (4.0, 4.0, 4.0)

    _setup_eye_shape_drivers(rig_obj, meshes)


def _set_collection_visibility(rig_obj, names, visible):
    cols_all = getattr(rig_obj.data, "collections_all", rig_obj.data.collections)
    for cname in names:
        col = cols_all.get(cname)
        if col:
            col.is_visible = visible


def _create_horizontal_tweak_bone(ebones, source_name, new_name):
    src = ebones.get(source_name)
    if not src:
        return None
    tweak = ebones.get(new_name)
    if tweak is None:
        tweak = ebones.new(new_name)
    else:
        tweak.head = src.head.copy()
        tweak.tail = src.tail.copy()
        tweak.roll = src.roll
    tweak.head = src.head.copy()
    direction = src.tail - src.head
    rotated = Matrix.Rotation(-pi / 2.0, 3, 'X') @ direction
    rotated.z = 0.0
    if rotated.length < 1e-8:
        rotated = Vector((direction.x, direction.y, 0.0))
    if rotated.length < 1e-8:
        rotated = Vector((1.0, 0.0, 0.0))
    rotated.normalize()
    tweak.tail = tweak.head + rotated * 0.05
    tweak.roll = src.roll
    tweak.parent = src.parent
    src.use_connect = False
    src.parent = tweak
    return tweak


def generate_rigify_rig(armature_obj, context):
    """
    Transforms the character's Biped skeleton into a full Rigify rig (RIG-<Name>)
    with Hand/Foot IK, limbs, spine, head, bone collections, and re-parents the mesh.
    """
    if not ensure_rigify_enabled():
        raise RuntimeError("Blender built-in 'rigify' add-on could not be enabled. Please enable it in Preferences.")

    if not armature_obj or armature_obj.type != "ARMATURE":
        raise ValueError(f"Target object must be an Armature, got: {armature_obj}")

    if not is_biped_armature(armature_obj):
        missing = [n for n in REQUIRED_BIPED_BONES if n not in armature_obj.data.bones]
        raise ValueError(f"Armature is missing required Biped bones: {', '.join(missing)}")

    # Ensure rest pose before rig generation so animation pose doesn't warp the rig
    if armature_obj.animation_data and armature_obj.animation_data.action:
        armature_obj.animation_data.action = None
    for pb in armature_obj.pose.bones:
        pb.matrix_basis.identity()
    context.view_layer.update()

    # 1. Locate character meshes (including SEETHRU mesh if present)
    orig_armature_name = armature_obj.name
    target_meshes = _find_meshes_for_armature(context, armature_obj)

    # Apply scale on armature
    context.view_layer.objects.active = armature_obj
    armature_obj.select_set(True)
    try:
        bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    except Exception:
        pass

    # 2. Bone chain alignments and adjustments in EDIT mode
    bpy.ops.object.mode_set(mode='EDIT')
    ebones = armature_obj.data.edit_bones

    # Adjust Spine2 length if needed
    spine_bone = ebones.get("Bip001Spine2")
    if spine_bone:
        bone_length = (spine_bone.tail - spine_bone.head).length
        if bone_length < 0.06:
            direction = (spine_bone.tail - spine_bone.head).normalized()
            spine_bone.tail = spine_bone.head + direction * 0.15
            # WuWa sets world Y (forward/back) to the spine head's Y.
            spine_bone.tail.y = spine_bone.head.y
            spine_bone.head.z += 0.03
            spine_bone.tail.z += 0.03

    # Check and adjust finger bone alignment so Rigify doesn't fail
    align_finger_bones(armature_obj)

    finger13_left = "Bip001LFinger13" in ebones
    finger13_right = "Bip001RFinger13" in ebones

    # Connect bone heads & tails
    bone_pairs = [
        ('Bip001Spine1', 'Bip001Spine2'),
        ('Bip001Pelvis', 'Bip001Spine'),
        ('Bip001RThigh', 'Bip001RCalf'),
        ('Bip001LThigh', 'Bip001LCalf'),
        ('Bip001RCalf', 'Bip001RFoot'),
        ('Bip001LCalf', 'Bip001LFoot'),
        ('Bip001LUpperArm', 'Bip001LForearm'),
        ('Bip001RUpperArm', 'Bip001RForearm'),
        ('Bip001LForearm', 'Bip001LHand'),
        ('Bip001RForearm', 'Bip001RHand'),
        ('Bip001LFoot', 'Bip001LToe0'),
        ('Bip001RFoot', 'Bip001RToe0'),
        ('Bip001Neck', 'Bip001Head'),
    ]
    for b1, b2 in bone_pairs:
        if b1 in ebones and b2 in ebones:
            ebones[b1].tail = ebones[b2].head

    # Extend head tail straight up through crown of skull
    if "Bip001Head" in ebones:
        head_b = ebones["Bip001Head"]
        head_scale = (head_b.head.z / 1.45) if abs(head_b.head.z) > 0.1 else 1.0
        extend_z = max(head_b.length * 1.5, 0.16 * head_scale)
        head_b.tail = Vector((head_b.head.x, head_b.head.y, head_b.head.z + extend_z))

    # Twist bone parenting
    twist_bones = {
        'Bip001RForeTwist': 'Bip001RForearm',
        'Bip001LForeTwist': 'Bip001LForearm'
    }
    for twist_bone, correct_parent in twist_bones.items():
        if twist_bone in ebones and correct_parent in ebones:
            eb = ebones[twist_bone]
            if eb.parent != ebones[correct_parent]:
                eb.parent = ebones[correct_parent]

    # Connect use_connect for spine and all finger chains
    spine_chain = [
        'Bip001Spine', 'Bip001Spine1', 'Bip001Spine2',
        'Bip001LForearm', 'Bip001LHand', 'Bip001LFinger01', 'Bip001LFinger02',
        'Bip001LFinger11', 'Bip001LFinger12', 'Bip001LFinger13',
        'Bip001LFinger21', 'Bip001LFinger22', 'Bip001LFinger23',
        'Bip001LFinger31', 'Bip001LFinger32', 'Bip001LFinger33',
        'Bip001LFinger41', 'Bip001LFinger42', 'Bip001LFinger43',
        'Bip001RForearm', 'Bip001RHand', 'Bip001RFinger01', 'Bip001RFinger02',
        'Bip001RFinger11', 'Bip001RFinger12', 'Bip001RFinger13',
        'Bip001RFinger21', 'Bip001RFinger22', 'Bip001RFinger23',
        'Bip001RFinger31', 'Bip001RFinger32', 'Bip001RFinger33',
        'Bip001RFinger41', 'Bip001RFinger42', 'Bip001RFinger43',
        'Bip001LCalf', 'Bip001LFoot', 'Bip001LToe0',
        'Bip001RCalf', 'Bip001RFoot', 'Bip001RToe0',
        'Bip001Head',
    ]
    for bn in spine_chain:
        if bn in ebones:
            ebones[bn].use_connect = True

    # Adjust rolls
    for bn in ['Bip001Pelvis', 'Bip001Spine', 'Bip001Spine1', 'Bip001Spine2', 'Bip001LClavicle', 'Bip001RClavicle']:
        if bn in ebones:
            ebones[bn].roll = 0.0

    # Heel helper bones for Rigify foot roll
    for side, toe_name, foot_name, rot_angle in [
        ('L', 'Bip001LToe0', 'Bip001LFoot', 1.5708),
        ('R', 'Bip001RToe0', 'Bip001RFoot', -1.5708),
    ]:
        heel_name = f"Bip001{side}Heel0"
        if toe_name in ebones and foot_name in ebones:
            toe_eb = ebones[toe_name]
            foot_eb = ebones[foot_name]
            heel_eb = ebones.new(heel_name)
            heel_eb.head = toe_eb.head
            heel_eb.tail = toe_eb.tail
            heel_eb.roll = toe_eb.roll
            rot_mat = Matrix.Rotation(rot_angle, 4, 'Y')
            heel_eb.tail = heel_eb.head + rot_mat @ (heel_eb.tail - heel_eb.head)
            heel_eb.head[1] = foot_eb.head[1]
            heel_eb.tail[1] = foot_eb.head[1]
            heel_eb.parent = foot_eb

    # 3. Setup Bone Collections and UI Rows (Blender 4.0+ / 4.2 / 5.x)
    if hasattr(armature_obj.data, "collections"):
        bpy.ops.object.mode_set(mode='POSE')
        for col in list(armature_obj.data.collections):
            try:
                armature_obj.data.collections.remove(col)
            except Exception:
                pass

        bone_data = [
            ('Torso', 0, 1), ('Torso (Tweak)', 1, 2), ('Fingers', 2, 3), ('Fingers (Details)', 3, 4),
            ('Arm.L (IK)', 4, 5), ('Arm.R (IK)', 5, 5), ('Arm.L (FK)', 6, 6), ('Arm.R (FK)', 7, 6),
            ('Arm.L (Tweak)', 8, 7), ('Arm.R (Tweak)', 9, 7), ('Leg.L (IK)', 10, 8), ('Leg.R (IK)', 11, 8),
            ('Leg.L (FK)', 12, 9), ('Leg.R (FK)', 13, 9), ('Leg.L (Tweak)', 14, 10), ('Leg.R (Tweak)', 15, 10),
            ('Hair 1', 16, 11), ('Hair 2', 17, 11),
            ('Cloth', 18, 12), ('Skirt', 19, 12),
            ('Breast / Tail', 20, 13),
            ('Root', 21, 14),
        ]
        for col_name, idx, row in bone_data:
            try:
                bpy.ops.armature.collection_add()
                new_col = armature_obj.data.collections[-1]
                new_col.name = col_name
                if hasattr(new_col, "rigify_ui_row"):
                    new_col.rigify_ui_row = row
                try:
                    bpy.ops.armature.rigify_collection_set_ui_row(index=idx, row=row)
                except Exception:
                    pass
            except Exception:
                pass

        try:
            bpy.ops.armature.collection_add()
            armature_obj.data.collections[-1].name = 'Others'
        except Exception:
            pass

        for row in [3, 6, 10, 14, 17]:
            try:
                bpy.ops.armature.rigify_collection_add_ui_row(row=row, add=True)
            except Exception:
                pass

        # Move secondary bones into secondary collections
        keywords_and_collections = [
            ("Earrings", 16),
            ("Piao", 18),
            ("Skirt", 19), ("Trousers", 19),
            ("Tail", 20), ("Chest", 20),
            ("Other", 22), ("Weapon", 22), ("Prop", 22), ("Chibang", 22),
            ("Bip001Neck.001", 22), ("Bip001Head.001", 22),
            ("EyeTracker", 0), ("Eye.L", 0), ("Eye.R", 0),
        ]
        for kw, c_idx in keywords_and_collections:
            bpy.ops.pose.select_all(action='DESELECT')
            matched = []
            for pb in armature_obj.pose.bones:
                if kw in pb.name:
                    matched.append(pb)
                    select_bone(armature_obj.data.bones[pb.name], True)
                    pb.lock_location = (False, False, False)
                    pb.lock_rotation_w = False
                    pb.lock_rotation = (False, False, False)
                    pb.lock_scale = (False, False, False)
            if matched:
                try:
                    bpy.ops.armature.move_to_collection(collection_index=c_idx)
                except Exception:
                    pass

    # 4. Assign Rigify Types in POSE mode
    bpy.ops.object.mode_set(mode='POSE')
    pbones = armature_obj.pose.bones

    rig_types = [
        ('Bip001Pelvis', 'spines.basic_spine', None),
        ('Bip001LClavicle', 'basic.super_copy', 'shoulder'),
        ('Bip001RClavicle', 'basic.super_copy', 'shoulder'),
        ('Bip001LUpperArm', 'limbs.arm', None),
        ('Bip001RUpperArm', 'limbs.arm', None),
        ('Bip001LThigh', 'limbs.leg', None),
        ('Bip001RThigh', 'limbs.leg', None),
        ('Bip001RFinger0', 'limbs.super_finger', None),
        ('Bip001LFinger0', 'limbs.super_finger', None),
        ('Bip001Neck', 'basic.super_copy', 'circle'),
        ('Bip001Head', 'basic.super_copy', 'circle'),
    ]
    if finger13_left or finger13_right:
        for side in ['L', 'R']:
            for f_idx in ['11', '21', '31', '41']:
                rig_types.append((f"Bip001{side}Finger{f_idx}", 'limbs.super_finger', None))
    else:
        for side in ['L', 'R']:
            for f_idx in ['1', '2', '3', '4']:
                rig_types.append((f"Bip001{side}Finger{f_idx}", 'limbs.super_finger', None))

    for bname, rtype, wtype in rig_types:
        pb = pbones.get(bname)
        if pb:
            select_bone(armature_obj.data.bones[bname], True)
            armature_obj.data.bones.active = armature_obj.data.bones[bname]
            pb.rigify_type = rtype
            if wtype and hasattr(pb, "rigify_parameters") and pb.rigify_parameters:
                pb.rigify_parameters.super_copy_widget_type = wtype

    # 5. Rename bones to Rigify convention in EDIT mode
    bpy.ops.object.mode_set(mode='EDIT')
    ebones = armature_obj.data.edit_bones

    name_mapping = {
        "Bip001Neck": "neck", "Bip001Head": "head", "Bip001Clavicle": "shoulder",
        "Bip001UpperArm": "upper_arm", "Bip001Forearm": "forearm", "Bip001Hand": "hand",
        "Bip001Thigh": "thigh", "Bip001Calf": "shin", "Bip001Foot": "foot", "Bip001Toe0": "toe_ik",
        "Bip001Spine": "Spine", "Bip001Spine1": "Spine1", "Bip001Spine2": "Spine2", "Bip001Pelvis": "Pelvis",
        "Bip001Finger0": "thumb.01", "Bip001Finger01": "thumb.02", "Bip001Finger02": "thumb.03",
    }
    if finger13_left or finger13_right:
        name_mapping.update({
            "Bip001Finger11": "f_index.01", "Bip001Finger12": "f_index.02", "Bip001Finger13": "f_index.03",
            "Bip001Finger21": "f_middle.01", "Bip001Finger22": "f_middle.02", "Bip001Finger23": "f_middle.03",
            "Bip001Finger31": "f_ring.01", "Bip001Finger32": "f_ring.02", "Bip001Finger33": "f_ring.03",
            "Bip001Finger41": "f_pinky.01", "Bip001Finger42": "f_pinky.02", "Bip001Finger43": "f_pinky.03",
        })
    else:
        name_mapping.update({
            "Bip001Finger1": "f_index.01", "Bip001Finger11": "f_index.02", "Bip001Finger12": "f_index.03",
            "Bip001Finger2": "f_middle.01", "Bip001Finger21": "f_middle.02", "Bip001Finger22": "f_middle.03",
            "Bip001Finger3": "f_ring.01", "Bip001Finger31": "f_ring.02", "Bip001Finger32": "f_ring.03",
            "Bip001Finger4": "f_pinky.01", "Bip001Finger41": "f_pinky.02", "Bip001Finger42": "f_pinky.03",
        })

    renames = {}
    for bone in list(ebones):
        old_name = bone.name
        new_name = old_name
        if new_name.startswith("Bip001R") and not new_name.endswith(".R"):
            new_name += ".R"
        elif new_name.startswith("Bip001L") and not new_name.endswith(".L"):
            new_name += ".L"

        base = new_name
        suffix = ""
        if base.endswith(".L"):
            base = base[:-2]; suffix = ".L"
        elif base.endswith(".R"):
            base = base[:-2]; suffix = ".R"

        if base.startswith("Bip001R"):
            base = base.replace("Bip001R", "Bip001", 1)
        elif base.startswith("Bip001L"):
            base = base.replace("Bip001L", "Bip001", 1)

        if base in name_mapping:
            new_name = name_mapping[base] + suffix
        if new_name != old_name:
            renames[old_name] = new_name

    for old_name, new_name in renames.items():
        if old_name in ebones:
            ebones[old_name].name = new_name

    bpy.ops.object.mode_set(mode='OBJECT')
    bpy.ops.object.select_all(action='DESELECT')
    armature_obj.select_set(True)
    context.view_layer.objects.active = armature_obj
    context.view_layer.update()

    bpy.ops.object.mode_set(mode='POSE')
    for bone in armature_obj.pose.bones:
        for key in list(bone.keys()):
            if key.startswith("_"):
                continue
            val = bone[key]
            if isinstance(val, str) and val in renames:
                bone[key] = renames[val]

    # 6. Generate Rigify Rig
    expected_rig_name = f"RIG-{orig_armature_name}"
    bpy.ops.pose.rigify_generate()

    rig_obj = bpy.data.objects.get(expected_rig_name)
    if not rig_obj:
        for o in context.scene.objects:
            if o.type == "ARMATURE" and o != armature_obj and o.name.startswith("RIG-"):
                rig_obj = o
                break
    if not rig_obj:
        rig_obj = context.active_object

    if not rig_obj or rig_obj.type != "ARMATURE":
        raise RuntimeError("Rigify generation failed to produce a valid rig armature.")

    rig_obj.name = expected_rig_name
    context.view_layer.objects.active = rig_obj
    rig_obj.select_set(True)

    # 7. Post-generation configuration
    bpy.ops.object.mode_set(mode='EDIT')
    eb = rig_obj.data.edit_bones
    neck_edit = eb.get("neck")
    neck_length = (neck_edit.tail - neck_edit.head).length / 2.0 if neck_edit else 0.0
    head_edit = eb.get("head")
    head_length = (head_edit.tail - head_edit.head).length if head_edit else 0.0

    # Enable deform on ORG- bones that are not overridden
    for b in eb:
        if b.name.startswith("ORG-"):
            b.use_deform = True

    # Re-parent twist & secondary limb helper bones to DEF- bones so Tweak Bones directly deform mesh
    twist_parent_pairs = [
        # Arms
        (["Bip001LUpArmTwist.L", "Bip001LUpArmTwist1.L", "Bone_Omuscle01_L", "Bone_Other001_L", "Bone_Other002_L", "Bone_Other003_L"], "DEF-upper_arm.L"),
        (["Bip001LUpArmTwist2.L"], "DEF-upper_arm.L.001"),
        (["Bip001RUpArmTwist.R", "Bip001RUpArmTwist1.R", "Bone_Omuscle01_R", "Bone_Other001_R", "Bone_Other002_R", "Bone_Other003_R"], "DEF-upper_arm.R"),
        (["Bip001RUpArmTwist2.R"], "DEF-upper_arm.R.001"),
        (["Bip001LForeTwist.L", "Bip001_L_Elbow_F", "Bip001_L_Elbow_B"], "DEF-forearm.L"),
        (["Bip001LForeTwist1.L", "Bone_HandTwist_L"], "DEF-forearm.L.001"),
        (["Bip001RForeTwist.R", "Bip001_R_Elbow_F", "Bip001_R_Elbow_B"], "DEF-forearm.R"),
        (["Bip001RForeTwist1.R", "Bone_HandTwist_R"], "DEF-forearm.R.001"),
        # Legs
        (["Bip001LThighTwist.L", "Bip001_Leg_L_M", "Bip001_Leg_L_F", "Bip001_Leg_L_B"], "DEF-thigh.L"),
        (["Bip001LThighTwist1.L"], "DEF-thigh.L.001"),
        (["Bip001RThighTwist.R", "Bip001_Leg_R_M", "Bip001_Leg_R_F", "Bip001_Leg_R_B"], "DEF-thigh.R"),
        (["Bip001RThighTwist1.R"], "DEF-thigh.R.001"),
        (["Bip001_L_Knee_F", "Bip001_L_Knee_B", "Bip001_L_Calf"], "DEF-shin.L"),
        (["Bip001_L_CalfTwist"], "DEF-shin.L.001"),
        (["Bip001_R_Knee_F", "Bip001_R_Knee_B", "Bip001_R_Calf"], "DEF-shin.R"),
        (["Bip001_R_CalfTwist"], "DEF-shin.R.001"),
    ]
    for b_names, target_def in twist_parent_pairs:
        target_eb = eb.get(target_def)
        if not target_eb:
            continue
        for bn in b_names:
            b = eb.get(bn) or eb.get(f"ORG-{bn}")
            if b:
                b.parent = target_eb
                b.use_deform = True
                b.inherit_scale = 'FULL'
    bpy.ops.object.mode_set(mode='OBJECT')

    # Custom shape placement for neck/head controls
    bpy.ops.object.mode_set(mode='POSE')
    pbones = rig_obj.pose.bones
    pb_neck = pbones.get("neck")
    if pb_neck:
        trans = pb_neck.custom_shape_translation.copy()
        trans.y = neck_length
        pb_neck.custom_shape_translation = trans
        pb_neck.custom_shape_scale_xyz = (1.5, 1.5, 1.5)
    pb_head = pbones.get("head")
    if pb_head:
        trans = pb_head.custom_shape_translation.copy()
        trans.y = head_length * 1.2
        pb_head.custom_shape_translation = trans
        pb_head.custom_shape_scale_xyz = (2.0, 2.0, 2.0)

    # IK Stretch / pole properties
    for side in [".L", ".R"]:
        b_name = "upper_arm_parent" + side
        pb = pbones.get(b_name)
        if pb:
            pb["IK_Stretch"] = 0.000
            pb["IK_parent"] = 4
            pb["pole_parent"] = 2
            pb["pole_vector"] = True
    for b_name in ["thigh_parent.L", "thigh_parent.R"]:
        pb = pbones.get(b_name)
        if pb:
            pb["IK_Stretch"] = 0.000
            pb["pole_vector"] = True

    # Mesh updates: ORG- prefix, WuWa weight transfer, modifier/parent retarget
    bpy.ops.object.mode_set(mode='OBJECT')
    for mesh_obj in target_meshes:
        _prefix_vertex_groups(mesh_obj)
        _transfer_weights_to_deform(mesh_obj, rig_obj)
        _resolve_vertex_groups_to_bones(mesh_obj, rig_obj)
        _retarget_mesh_to_rig(mesh_obj, armature_obj, rig_obj)

    # Secondary pupil/eyelid shape keys split by Eye material and connectivity
    for mesh_obj in target_meshes:
        _split_pupil_shape_keys(mesh_obj)

    # Eye tracker bones, widgets and pupil drivers
    _setup_eye_tracker(rig_obj, target_meshes)

    # 8. Post-generation Rigify collection assignment & bone grouping
    bpy.ops.object.mode_set(mode='POSE')
    bones_to_move = {
        0: ["torso", "chest", "shoulder.L", "shoulder.R", "hips", "neck", "head"],
        1: ["Spine_fk", "Spine1_fk", "Spine2_fk", "tweak_Spine1",
            "tweak_Spine2", "tweak_Spine2.001", "tweak_Spine", "tweak_Pelvis", "Pelvis_fk", "tweak_neck"],
        2: ["thumb.01_master.L", "f_index.01_master.L", "f_middle.01_master.L", "f_ring.01_master.L", "f_pinky.01_master.L",
            "thumb.01_master.R", "f_index.01_master.R", "f_middle.01_master.R", "f_ring.01_master.R", "f_pinky.01_master.R",
            "f_index.02_master.L", "f_middle.02_master.L", "f_ring.02_master.L", "f_pinky.02_master.L",
            "f_index.02_master.R", "f_middle.02_master.R", "f_ring.02_master.R", "f_pinky.02_master.R"],
        3: ["thumb.02.L", "thumb.03.L", "thumb.01.L.001", "f_index.01.L", "f_index.02.L", "f_index.03.L", "f_index.01.L.001",
            "f_middle.01.L", "f_middle.02.L", "f_middle.03.L", "f_middle.01.L.001", "f_ring.01.L", "f_ring.02.L", "f_ring.03.L", "f_ring.01.L.001",
            "f_pinky.01.L", "f_pinky.02.L", "f_pinky.03.L", "f_pinky.01.L.001", "thumb.01.L",
            "thumb.02.R", "thumb.03.R", "thumb.01.R.001", "f_index.01.R", "f_index.02.R", "f_index.03.R", "f_index.01.R.001",
            "f_middle.01.R", "f_middle.02.R", "f_middle.03.R", "f_middle.01.R.001", "f_ring.01.R", "f_ring.02.R", "f_ring.03.R", "f_ring.01.R.001",
            "f_pinky.01.R", "f_pinky.02.R", "f_pinky.03.R", "f_pinky.01.R.001", "thumb.01.R",
            "Bip001Finger13.L", "f_index.02.L.001", "Bip001Finger23.L", "f_middle.02.L.001", "Bip001Finger33.L", "f_ring.02.L.001", "Bip001Finger43.L", "f_pinky.02.L.001",
            "Bip001Finger13.R", "f_index.02.R.001", "Bip001Finger23.R", "f_middle.02.R.001", "Bip001Finger33.R", "f_ring.02.R.001", "Bip001Finger43.R", "f_pinky.02.R.001"],
        4: ["upper_arm_parent.L", "upper_arm_ik.L", "hand_ik.L", "upper_arm_ik_target.L"],
        5: ["upper_arm_parent.R", "upper_arm_ik.R", "hand_ik.R", "upper_arm_ik_target.R"],
        6: ["upper_arm_fk.L", "forearm_fk.L", "hand_fk.L"],
        7: ["upper_arm_fk.R", "forearm_fk.R", "hand_fk.R"],
        8: ["upper_arm_tweak.L", "upper_arm_tweak.L.001", "forearm_tweak.L", "forearm_tweak.L.001", "hand_tweak.L"],
        9: ["upper_arm_tweak.R", "upper_arm_tweak.R.001", "forearm_tweak.R", "forearm_tweak.R.001", "hand_tweak.R"],
        10: ["thigh_parent.L", "thigh_ik.L", "foot_heel_ik.L", "foot_spin_ik.L", "toe_ik.L", "foot_ik.L", "thigh_ik_target.L"],
        11: ["thigh_parent.R", "thigh_ik.R", "foot_heel_ik.R", "foot_spin_ik.R", "toe_ik.R", "foot_ik.R", "thigh_ik_target.R"],
        12: ["thigh_fk.L", "shin_fk.L", "foot_fk.L", "toe_fk.L"],
        13: ["thigh_fk.R", "shin_fk.R", "foot_fk.R", "toe_fk.R"],
        14: ["thigh_tweak.L", "thigh_tweak.L.001", "shin_tweak.L", "shin_tweak.L.001", "foot_tweak.L"],
        15: ["thigh_tweak.R", "thigh_tweak.R.001", "shin_tweak.R", "shin_tweak.R.001", "foot_tweak.R"],
    }

    for col_idx, b_names in bones_to_move.items():
        move_pose_bones_to_collection(rig_obj, b_names, col_idx)

    theme_for_groups = {
        0: 'THEME09', 1: 'THEME04', 2: 'THEME14', 3: 'THEME03', 4: 'THEME01', 5: 'THEME01',
        6: 'THEME03', 7: 'THEME03', 8: 'THEME04', 9: 'THEME04', 10: 'THEME01', 11: 'THEME01',
        12: 'THEME03', 13: 'THEME03', 14: 'THEME04', 15: 'THEME04',
    }
    for g_idx, b_names in bones_to_move.items():
        theme = theme_for_groups.get(g_idx)
        if theme:
            for b_name in b_names:
                pb = rig_obj.pose.bones.get(b_name)
                if pb and hasattr(pb, "color"):
                    pb.color.palette = theme

    # Scale root control widget so it cleanly frames the character's feet/stance
    pb_root = rig_obj.pose.bones.get("root")
    if pb_root:
        if hasattr(pb_root, "use_custom_shape_bone_size"):
            pb_root.use_custom_shape_bone_size = False
        if hasattr(pb_root, "custom_shape_scale_xyz"):
            pb_root.custom_shape_scale_xyz = Vector((0.15, 0.15, 0.15))

    # Hair bones handled separately with chain length logic
    hair_bones = [pb for pb in rig_obj.pose.bones if "Hair" in pb.name]
    hair1_names = []
    hair2_names = []
    for pb in hair_bones:
        unlock_bone_transforms(pb)
        arm_bone = rig_obj.data.bones.get(pb.name)
        if arm_bone and get_hair_chain_length(arm_bone) >= 4:
            hair2_names.append(pb.name)
        else:
            hair1_names.append(pb.name)
    if hair1_names:
        move_pose_bones_to_collection(rig_obj, hair1_names, 16)
    if hair2_names:
        move_pose_bones_to_collection(rig_obj, hair2_names, 17)

    # Secondary collections: Hair, Cloth, Skirt, Breast, Others
    keywords_and_collections = [
        ("Earrings", 16),
        ("Piao", 18),
        ("Skirt", 19), ("Trousers", 19),
        ("Tail", 20), ("Other", 22), ("Weapon", 22), ("Prop", 22), ("Chibang", 22),
        ("EyeTracker", 0), ("neck.001", 22), ("head.001", 22), ("Chest", 20),
        ("Eye.L", 0), ("Eye.R", 0),
        ("Bone_Chest001", 20), ("Bone_Chest002", 20), ("Bone_Chest003", 20),
        ("L_ChestBone01", 20), ("L_ChestBone02", 20),
        ("R_ChestBone01", 20), ("R_ChestBone02", 20),
        ("Bip001Neck.001", 22), ("Bip001Head.001", 22),
    ]
    for kw, c_idx in keywords_and_collections:
        move_bones_by_keyword(rig_obj, kw, c_idx, unlock=True)

    # Skirt separation: Piao bones parented to waist bones go into Skirt
    waist_bones = ["Bip001Pelvis", "Bip001Spine", "Bip001Spine1", "Bip001Spine2", "Pelvis", "Spine"]
    piao_skirt_names = []
    for pb in rig_obj.pose.bones:
        if "Piao" in pb.name and pb.parent:
            if any(waist_kw in pb.parent.name for waist_kw in waist_bones):
                piao_skirt_names.append(pb.name)
                unlock_bone_transforms(pb)
    if piao_skirt_names:
        move_pose_bones_to_collection(rig_obj, piao_skirt_names, 19)

    # IK pole targets moved into IK collections
    pole_collection_map = {
        "upper_arm_ik_target.L": 4,
        "upper_arm_ik_target.R": 5,
        "thigh_ik_target.L": 10,
        "thigh_ik_target.R": 11,
        "VIS_upper_arm_ik_pole.L": 4,
        "VIS_upper_arm_ik_pole.R": 5,
        "VIS_thigh_ik_pole.L": 10,
        "VIS_thigh_ik_pole.R": 11,
    }
    for pole_name, col_idx in pole_collection_map.items():
        move_pose_bones_to_collection(rig_obj, [pole_name], col_idx)

    # Theme assignments for eye controls
    for b_name, theme in {"EyeTracker": "THEME01", "Eye.L": "THEME09", "Eye.R": "THEME09"}.items():
        pb = rig_obj.pose.bones.get(b_name)
        if pb and hasattr(pb, "color"):
            pb.color.palette = theme

    # Create FK toe bones (toe_fk.L/R) from ORG-toe_ik bones
    bpy.ops.object.mode_set(mode='EDIT')
    eb = rig_obj.data.edit_bones
    for side in [".L", ".R"]:
        org_toe = eb.get(f"ORG-toe_ik{side}")
        foot_fk = eb.get(f"foot_fk{side}")
        if org_toe and foot_fk:
            new_bone = eb.get(f"toe_fk{side}") or eb.new(f"toe_fk{side}")
            new_bone.head = org_toe.head.copy()
            new_bone.tail = org_toe.tail.copy()
            new_bone.roll = org_toe.roll
            new_bone.parent = foot_fk
            new_bone.use_connect = True
    bpy.ops.object.mode_set(mode='POSE')

    foot_fk_l = rig_obj.pose.bones.get("foot_fk.L")
    for side in [".L", ".R"]:
        toe_fk = rig_obj.pose.bones.get(f"toe_fk{side}")
        if toe_fk and foot_fk_l:
            toe_fk.custom_shape = foot_fk_l.custom_shape
            if hasattr(toe_fk, "color"):
                toe_fk.color.palette = 'THEME03'
    move_pose_bones_to_collection(rig_obj, ["toe_fk.L"], 12)
    move_pose_bones_to_collection(rig_obj, ["toe_fk.R"], 13)

    # Neck / head tweak controls
    bpy.ops.object.mode_set(mode='EDIT')
    eb = rig_obj.data.edit_bones
    neck_src = "ORG-Bip001Neck" if "ORG-Bip001Neck" in eb else ("ORG-neck" if "ORG-neck" in eb else None)
    head_src = "ORG-Bip001Head" if "ORG-Bip001Head" in eb else ("ORG-head" if "ORG-head" in eb else None)
    if neck_src:
        if neck_src != "Bip001Neck":
            eb[neck_src].name = "Bip001Neck"
        _create_horizontal_tweak_bone(eb, "Bip001Neck", "Bip001Neck._fk")
    if head_src:
        if head_src != "Bip001Head":
            eb[head_src].name = "Bip001Head"
        _create_horizontal_tweak_bone(eb, "Bip001Head", "Bip001Head._fk")
    bpy.ops.object.mode_set(mode='POSE')

    spine2_fk = rig_obj.pose.bones.get("Spine2_fk")
    for src_name, tweak_name in (("Bip001Neck", "Bip001Neck._fk"), ("Bip001Head", "Bip001Head._fk")):
        tweak_pb = rig_obj.pose.bones.get(tweak_name)
        if tweak_pb:
            if spine2_fk and spine2_fk.custom_shape:
                tweak_pb.custom_shape = spine2_fk.custom_shape
            src_pb = rig_obj.pose.bones.get(src_name)
            if src_pb:
                tweak_pb.custom_shape_transform = src_pb
    move_pose_bones_to_collection(rig_obj, ["Bip001Neck", "Bip001Head"], 0)
    move_pose_bones_to_collection(rig_obj, ["Bip001Neck._fk", "Bip001Head._fk"], 1)

    # Toe FK/IK switching (IK_FK = 0 -> IK toe, 1 -> FK toe)
    for side in [".L", ".R"]:
        toe_fk_bone = rig_obj.pose.bones.get(f"toe_fk{side}")
        org_toe = rig_obj.pose.bones.get(f"ORG-toe_ik{side}")
        toe_ik_bone = rig_obj.pose.bones.get(f"toe_ik{side}")
        thigh_parent = rig_obj.pose.bones.get(f"thigh_parent{side}")
        if not (toe_fk_bone and org_toe and thigh_parent and toe_ik_bone):
            continue
        for con in org_toe.constraints:
            if con.type == 'COPY_TRANSFORMS' and con.subtarget == f"toe_ik{side}":
                try:
                    con.driver_remove('influence')
                except Exception:
                    pass
                ik_driver = con.driver_add('influence').driver
                ik_driver.type = 'SCRIPTED'
                ik_var = ik_driver.variables.new()
                ik_var.name = 'ik_fk'
                ik_var.type = 'SINGLE_PROP'
                ik_var.targets[0].id = rig_obj
                ik_var.targets[0].data_path = f'pose.bones["thigh_parent{side}"]["IK_FK"]'
                ik_driver.expression = '1 - ik_fk'
                break
        fk_constraint = org_toe.constraints.get('Copy Rotation FK')
        if fk_constraint is None:
            fk_constraint = org_toe.constraints.new('COPY_ROTATION')
        fk_constraint.name = 'Copy Rotation FK'
        fk_constraint.target = rig_obj
        fk_constraint.subtarget = f'toe_fk{side}'
        fk_constraint.target_space = 'LOCAL'
        fk_constraint.owner_space = 'LOCAL'
        try:
            fk_constraint.driver_remove('influence')
        except Exception:
            pass
        driver = fk_constraint.driver_add('influence').driver
        driver.type = 'SCRIPTED'
        var = driver.variables.new()
        var.name = 'ik_fk'
        var.type = 'SINGLE_PROP'
        var.targets[0].id = rig_obj
        var.targets[0].data_path = f'pose.bones["thigh_parent{side}"]["IK_FK"]'
        driver.expression = 'ik_fk'

    # Bone length clamp
    bpy.ops.object.mode_set(mode='EDIT')
    for bone in rig_obj.data.edit_bones:
        if (bone.head - bone.tail).length > 1.0:
            bone.tail = bone.head + (bone.tail - bone.head).normalized() * 0.5
    bpy.ops.object.mode_set(mode='OBJECT')

    rig_obj.data.display_type = 'STICK'
    rig_obj.show_in_front = True

    # Visibility
    _set_collection_visibility(rig_obj, ["ORG"], False)
    _set_collection_visibility(
        rig_obj,
        [
            "Torso (Tweak)", "Fingers (Details)", "Arm.L (FK)", "Arm.R (FK)",
            "Arm.L (Tweak)", "Arm.R (Tweak)", "Leg.L (FK)", "Leg.R (FK)",
            "Leg.L (Tweak)", "Leg.R (Tweak)", "Hair 1", "Hair 2", "Cloth",
            "Skirt", "Breast / Tail", "Others", "ORG", "MCH", "DEF",
        ],
        False,
    )
    _set_collection_visibility(
        rig_obj,
        ["Torso", "Fingers", "Arm.L (IK)", "Arm.R (IK)", "Leg.L (IK)", "Leg.R (IK)", "Root"],
        True,
    )

    # Delete original raw skeleton, like the WuWa workflow
    orig_arm = bpy.data.objects.get(orig_armature_name)
    if orig_arm:
        try:
            bpy.data.objects.remove(orig_arm, do_unlink=True)
        except Exception as e:
            print(f"[UEViewer] Could not remove original armature '{orig_armature_name}': {e}")

    return rig_obj


# -----------------------------------------------------------------------------
# 3. Interactive Face Panel Generator
# -----------------------------------------------------------------------------

def ensure_shape_keys(char_mesh):
    """Initializes Basis and required facial shape keys on mesh so drivers execute cleanly."""
    if not char_mesh:
        return
    if not char_mesh.data.shape_keys:
        char_mesh.shape_key_add(name="Basis")

    existing = {k.name for k in char_mesh.data.shape_keys.key_blocks}
    for sk_name in ALL_FACE_PANEL_SHAPE_KEYS:
        if sk_name not in existing:
            char_mesh.shape_key_add(name=sk_name)


PRESERVED_PUPIL_SHAPE_KEYS = {
    "Pupil_Up", "Pupil_Down", "Pupil_R", "Pupil_L", "Pupil_Scale",
    "Pupil_Up.L", "Pupil_Up.R", "Pupil_Down.L", "Pupil_Down.R",
    "Pupil_R.L", "Pupil_R.R", "Pupil_L.L", "Pupil_L.R",
}

# Combined (both-eye / both-corner) shape keys that the face panel splits
# into per-side keys before wiring the per-side controllers.
FACE_PANEL_SPLIT_SHAPE_KEYS = [
    "E_Close", "E_Anger", "E_Sad", "E_Focus", "E_Insipid", "P_M_Scale_Add",
]


def _shape_key_max_delta(key_block, basis):
    return max(
        ((key_block.data[i].co - basis.data[i].co).length
         for i in range(len(basis.data))),
        default=0.0,
    )


def split_face_panel_shape_keys(char_mesh):
    """Split combined facial shape keys into .L/.R keys by vertex side.

    WuWa space uses +X = character left, so vertices with x >= 0 feed the
    .L key and the rest feed .R. Existing per-side keys with real deltas
    are left alone; empty ones (e.g. created by ensure_shape_keys on an
    earlier run) are refilled from the combined source key.
    """
    if not char_mesh or not char_mesh.data.shape_keys:
        return
    keys = char_mesh.data.shape_keys.key_blocks
    basis = char_mesh.data.shape_keys.reference_key
    for source_name in FACE_PANEL_SPLIT_SHAPE_KEYS:
        source = keys.get(source_name)
        if source is None or _shape_key_max_delta(source, basis) <= 1e-9:
            continue
        sides = {}
        for suffix in (".L", ".R"):
            key = keys.get(source_name + suffix)
            if key is None:
                key = char_mesh.shape_key_add(
                    name=source_name + suffix, from_mix=False)
            sides[suffix] = key
        if all(_shape_key_max_delta(k, basis) > 1e-9
               for k in sides.values()):
            continue
        for i in range(len(basis.data)):
            base_co = basis.data[i].co
            delta = source.data[i].co - base_co
            if base_co.x >= 0.0:
                sides[".L"].data[i].co = base_co + delta
                sides[".R"].data[i].co = base_co
            else:
                sides[".R"].data[i].co = base_co + delta
                sides[".L"].data[i].co = base_co


def _delete_non_preserved_shape_key_drivers(char_mesh):
    if not char_mesh or not char_mesh.data.shape_keys:
        return
    for key_block in char_mesh.data.shape_keys.key_blocks:
        if key_block.name not in PRESERVED_PUPIL_SHAPE_KEYS:
            key_block.driver_remove('value')


def setup_face_panel_drivers(rig_obj, char_mesh, scale=1.0):
    """Wire face panel controllers to shape keys.

    Layout and driver ranges follow the Create Face Panel workflow from
    fnoji/Blender-WuWa-Character-Setup (create_face_panel.py), scaled by
    ``scale`` so centimetre-unit models keep the same relative ranges.
    At scale 1.0 the expressions match that workflow exactly.
    """
    if not char_mesh or not char_mesh.data.shape_keys:
        return
    blocks = char_mesh.data.shape_keys.key_blocks
    pbones = rig_obj.pose.bones
    s = scale if scale else 1.0

    def num(value):
        return f"{value:.6g}"

    def add_driver(shape_key_name, bone_name, expression,
                   data_path=None, transform_type=None, extra_vars=()):
        if bone_name not in pbones or shape_key_name not in blocks:
            return
        shape_key = blocks[shape_key_name]
        shape_key.driver_remove('value')
        driver = shape_key.driver_add('value').driver
        driver.type = 'SCRIPTED'
        var = driver.variables.new()
        if transform_type:
            var.name = 'bone_' + transform_type[-1].lower()
            var.type = 'TRANSFORMS'
            var.targets[0].id = rig_obj
            var.targets[0].bone_target = bone_name
            var.targets[0].transform_type = transform_type
            var.targets[0].transform_space = 'LOCAL_SPACE'
        else:
            var.name = ('scale_val' if data_path.startswith('scale.')
                        else 'z_val')
            var.targets[0].id = rig_obj
            var.targets[0].data_path = (
                f'pose.bones["{bone_name}"].{data_path}')
        for var_name, var_id, var_path in extra_vars:
            extra = driver.variables.new()
            extra.name = var_name
            if var_id is not None:
                extra.targets[0].id_type = 'KEY'
                extra.targets[0].id = var_id
            else:
                extra.targets[0].id = rig_obj
            extra.targets[0].data_path = var_path
        driver.expression = expression
        return var.name

    def loc_driver(shape_key_name, bone_name, axis, expression):
        # Expression is written with the placeholder {v} for the variable.
        if bone_name not in pbones or shape_key_name not in blocks:
            return
        shape_key = blocks[shape_key_name]
        shape_key.driver_remove('value')
        driver = shape_key.driver_add('value').driver
        driver.type = 'SCRIPTED'
        var = driver.variables.new()
        var.name = 'bone_var'
        var.targets[0].id = rig_obj
        var.targets[0].data_path = f'pose.bones["{bone_name}"].location.{axis}'
        driver.expression = expression.format(v='bone_var')

    # 1. Eye-fan, eyebrow and EyeScale sliders: local Y * 50.
    slider_map = {
        "Smile.L": "E_Smile_L", "Smile.R": "E_Smile_R",
        "Anger.L": "E_Anger.L", "Anger.R": "E_Anger.R",
        "Sad.L": "E_Sad.L", "Sad.R": "E_Sad.R",
        "Focus.L": "E_Focus.L", "Focus.R": "E_Focus.R",
        "Insipid.L": "E_Insipid.L", "Insipid.R": "E_Insipid.R",
        "B_Anger": "B_Anger", "B_Happy": "B_Happy",
        "B_Cheerful": "B_Cheerful", "B_Sad": "B_Sad",
        "B_Flat": "B_Flat", "B_Inside_Add": "B_Inside_Add",
        "EyeScale": "E_Blephar",
    }
    for bone_name, shape_key_name in slider_map.items():
        loc_driver(shape_key_name, bone_name, 'y',
                   "{v} * " + num(50.0 / s))

    # 2. Mouth corners: Y smiles/ennui, X scales/stretches.
    for bone_name, smile, ennui, x_pos, x_neg in (
        ("Mouth.L", "M_Smile_L", "M_Ennui_L", "P_M_L_Add", "P_M_Scale_Add.L"),
        ("Mouth.R", "M_Smile_R", "M_Ennui_R", "P_M_Scale_Add.R", "P_M_R_Add"),
    ):
        loc_driver(smile, bone_name, 'y',
                   "max({v} * " + num(50.0 / s) + ", 0)")
        loc_driver(ennui, bone_name, 'y',
                   "max(-{v} * " + num(50.0 / s) + ", 0)")
        loc_driver(x_pos, bone_name, 'x',
                   "max(min({v} / " + num(0.01 * s) + ", 1), 0)")
        loc_driver(x_neg, bone_name, 'x',
                   "max(min(-{v} / " + num(0.01 * s) + ", 1), 0)")

    # 3. Eye close / pupil scale / stare from controller scale.
    for bone_name, shape_key_name, axis in (
        ("EyeTracker", "E_Close", 'y'),
        ("Eye.L", "E_Close.L", 'y'),
        ("Eye.R", "E_Close.R", 'y'),
        ("EyeScale", "Pupil_Scale", 'x'),
    ):
        add_driver(shape_key_name, bone_name, "(1 - scale_val) * 2",
                   data_path=f"scale.{axis}")
    add_driver("E_Stare", "EyeTracker",
               "max(min((scale_val - 1) * 2, 1), 0)", data_path="scale.y")

    # 4. Mouth vowels from the Mouth controller, damped by the O shape,
    #    plus O itself from Mouth scale.
    if "Mouth" in pbones and "O" in blocks:
        shape_keys_id = char_mesh.data.shape_keys
        for shape_key_name, axis, direction in (
            ("E", 'x', -1), ("I", 'x', 1), ("A", 'y', 1), ("U", 'y', -1),
        ):
            if shape_key_name not in blocks:
                continue
            shape_key = blocks[shape_key_name]
            shape_key.driver_remove('value')
            driver = shape_key.driver_add('value').driver
            driver.type = 'SCRIPTED'
            var = driver.variables.new()
            var.name = 'coord'
            var.targets[0].id = rig_obj
            var.targets[0].data_path = f'pose.bones["Mouth"].location.{axis}'
            var_o = driver.variables.new()
            var_o.name = 'oval'
            var_o.targets[0].id_type = 'KEY'
            var_o.targets[0].id = shape_keys_id
            var_o.targets[0].data_path = 'key_blocks["O"].value'
            expr = ("(1 - oval * 0.6) * "
                    f"max(min(({direction} * coord) / {num(0.02 * s)}, 1), 0)")
            if shape_key_name in ("E", "I"):
                var_y = driver.variables.new()
                var_y.name = 'yval'
                var_y.targets[0].id = rig_obj
                var_y.targets[0].data_path = 'pose.bones["Mouth"].location.y'
                expr = ("(1 - oval * 0.6) * "
                        f"(1 - min(abs(yval) / {num(0.02 * s)}, 1)) * "
                        f"max(min(({direction} * coord) / {num(0.02 * s)}, 1), 0)")
            driver.expression = expr
        o_key = blocks["O"]
        o_key.driver_remove('value')
        driver = o_key.driver_add('value').driver
        driver.type = 'SCRIPTED'
        for axis in ('x', 'y', 'z'):
            var = driver.variables.new()
            var.name = f"s_{axis}"
            var.targets[0].id = rig_obj
            var.targets[0].data_path = f'pose.bones["Mouth"].scale.{axis}'
        driver.expression = (
            "max(min(((abs(s_x) + abs(s_y) + abs(s_z)) / 3 - 1) / 0.5, 1), 0)")

    # 5. Mouth expression sliders.
    for bone_name in ("Aa", "M_OpenSmall", "M_Laugh", "M_Scared",
                      "M_ScaredTooth", "M_Anger", "M_Trapezoid",
                      "M_Nutcracker", "M_O", "M_A"):
        loc_driver(bone_name, bone_name, 'y',
                   "max(min({v} / " + num(0.02 * s) + ", 1), 0)")

    # 6. Eyebrows bracket: Y raises/lowers, Z rotation tilts.
    loc_driver("B_Up_Add", "Eyebrows", 'y',
               "max(min({v} / " + num(0.01 * s) + ", 1), 0)")
    loc_driver("B_Down_Add", "Eyebrows", 'y',
               "max(min(-{v} / " + num(0.01 * s) + ", 1), 0)")
    max_radians = math.radians(10)
    for shape_key_name, direction in (("B_AH_L", -1), ("B_AH_R", 1)):
        add_driver(shape_key_name, "Eyebrows",
                   f"max(min(({direction} * z_val) / {max_radians:.5f}, 1), 0)",
                   data_path="rotation_euler.z")

    # 7. Pupil movement: master EyeTracker plus per-eye controllers.
    pupil_map = {
        "Pupil_L": ("LOC_X", "max(min((bone_x * {k}), 1), 0) if bone_x > 0 else 0"),
        "Pupil_R": ("LOC_X", "max(min((-bone_x * {k}), 1), 0) if bone_x < 0 else 0"),
        "Pupil_Up": ("LOC_Y", "max(min((bone_y * {k}), 1), 0) if bone_y > 0 else 0"),
        "Pupil_Down": ("LOC_Y", "max(min((-bone_y * {k}), 1), 0) if bone_y < 0 else 0"),
    }
    for prefix, (axis, expr) in pupil_map.items():
        expression = expr.format(k=num(10.0 / s))
        add_driver(prefix, "EyeTracker", expression, transform_type=axis)
        for suffix in (".L", ".R"):
            add_driver(prefix + suffix, "Eye" + suffix, expression,
                       transform_type=axis)



def setup_facial_bone_constraints(rig_obj, scale=1.0):
    """
    Directly constrains the 29 ORG-Facial_* bones to the Face Panel controllers
    so real-time facial deformation works immediately on PSK skinned models.
    """
    pb = rig_obj.pose.bones

    def add_transform(owner_name, target_name, con_name, from_axis, to_axis, from_range, to_range, owner_space='LOCAL', target_space='LOCAL'):
        b = pb.get(owner_name) or pb.get(f"ORG-{owner_name}")
        if not b or target_name not in pb:
            return
        con = b.constraints.get(con_name) or b.constraints.new(type='TRANSFORM')
        con.name = con_name
        con.target = rig_obj
        con.subtarget = target_name
        con.owner_space = owner_space
        con.target_space = target_space
        con.map_from = 'LOCATION'
        con.map_to = 'LOCATION'
        if hasattr(con, "mix_mode"):
            con.mix_mode = 'ADD'

        if to_axis == 'X': con.map_to_x_from = from_axis
        elif to_axis == 'Y': con.map_to_y_from = from_axis
        elif to_axis == 'Z': con.map_to_z_from = from_axis

        if from_axis == 'X':
            con.from_min_x, con.from_max_x = from_range
        elif from_axis == 'Y':
            con.from_min_y, con.from_max_y = from_range
        elif from_axis == 'Z':
            con.from_min_z, con.from_max_z = from_range

        if to_axis == 'X':
            con.to_min_x, con.to_max_x = to_range
        elif to_axis == 'Y':
            con.to_min_y, con.to_max_y = to_range
        elif to_axis == 'Z':
            con.to_min_z, con.to_max_z = to_range
        con.use_motion_extrapolate = False

    # 1. Eyebrows master bracket (local Y is vertical UP/DOWN)
    # Left: UP is +Y. Right: UP is -Y.
    for code in ["A", "B", "C"]:
        add_transform(f"Facial_EyebrowLine_{code}_01_L", "Eyebrows", f"FP_Eyebrows_Master_L_{code}", 'Y', 'Y',
                      (-0.01 * scale, 0.01 * scale), (-0.005 * scale, 0.005 * scale))
        add_transform(f"Facial_EyebrowLine_{code}_01_R", "Eyebrows", f"FP_Eyebrows_Master_R_{code}", 'Y', 'Y',
                      (-0.01 * scale, 0.01 * scale), (0.005 * scale, -0.005 * scale))

    # 2. Eyebrow sliders
    # B_Happy: raise mid/inner brows
    add_transform("Facial_EyebrowLine_A_01_L", "B_Happy", "FP_B_Happy_L_A", 'Y', 'Y', (0, 0.02 * scale), (0, 0.004 * scale))
    add_transform("Facial_EyebrowLine_B_01_L", "B_Happy", "FP_B_Happy_L_B", 'Y', 'Y', (0, 0.02 * scale), (0, 0.004 * scale))
    add_transform("Facial_EyebrowLine_A_01_R", "B_Happy", "FP_B_Happy_R_A", 'Y', 'Y', (0, 0.02 * scale), (0, -0.004 * scale))
    add_transform("Facial_EyebrowLine_B_01_R", "B_Happy", "FP_B_Happy_R_B", 'Y', 'Y', (0, 0.02 * scale), (0, -0.004 * scale))

    # B_Anger: lower inner, raise outer
    add_transform("Facial_EyebrowLine_A_01_L", "B_Anger", "FP_B_Anger_L_A", 'Y', 'Y', (0, 0.02 * scale), (0, -0.004 * scale))
    add_transform("Facial_EyebrowLine_C_01_L", "B_Anger", "FP_B_Anger_L_C", 'Y', 'Y', (0, 0.02 * scale), (0, 0.003 * scale))
    add_transform("Facial_EyebrowLine_A_01_R", "B_Anger", "FP_B_Anger_R_A", 'Y', 'Y', (0, 0.02 * scale), (0, 0.004 * scale))
    add_transform("Facial_EyebrowLine_C_01_R", "B_Anger", "FP_B_Anger_R_C", 'Y', 'Y', (0, 0.02 * scale), (0, -0.003 * scale))

    # B_Sad: raise inner, lower outer
    add_transform("Facial_EyebrowLine_A_01_L", "B_Sad", "FP_B_Sad_L_A", 'Y', 'Y', (0, 0.02 * scale), (0, 0.004 * scale))
    add_transform("Facial_EyebrowLine_C_01_L", "B_Sad", "FP_B_Sad_L_C", 'Y', 'Y', (0, 0.02 * scale), (0, -0.003 * scale))
    add_transform("Facial_EyebrowLine_A_01_R", "B_Sad", "FP_B_Sad_R_A", 'Y', 'Y', (0, 0.02 * scale), (0, -0.004 * scale))
    add_transform("Facial_EyebrowLine_C_01_R", "B_Sad", "FP_B_Sad_R_C", 'Y', 'Y', (0, 0.02 * scale), (0, 0.003 * scale))

    # B_Cheerful: raise mid and outer
    add_transform("Facial_EyebrowLine_B_01_L", "B_Cheerful", "FP_B_Cheerful_L_B", 'Y', 'Y', (0, 0.02 * scale), (0, 0.003 * scale))
    add_transform("Facial_EyebrowLine_C_01_L", "B_Cheerful", "FP_B_Cheerful_L_C", 'Y', 'Y', (0, 0.02 * scale), (0, 0.003 * scale))
    add_transform("Facial_EyebrowLine_B_01_R", "B_Cheerful", "FP_B_Cheerful_R_B", 'Y', 'Y', (0, 0.02 * scale), (0, -0.003 * scale))
    add_transform("Facial_EyebrowLine_C_01_R", "B_Cheerful", "FP_B_Cheerful_R_C", 'Y', 'Y', (0, 0.02 * scale), (0, -0.003 * scale))

    # B_Flat: flatten brows
    add_transform("Facial_EyebrowLine_B_01_L", "B_Flat", "FP_B_Flat_L", 'Y', 'Y', (0, 0.02 * scale), (0, -0.002 * scale))
    add_transform("Facial_EyebrowLine_B_01_R", "B_Flat", "FP_B_Flat_R", 'Y', 'Y', (0, 0.02 * scale), (0, 0.002 * scale))

    # B_Inside_Add: squeeze brows horizontally
    add_transform("Facial_EyebrowLine_A_01_L", "B_Inside_Add", "FP_B_Inside_Add_L", 'Y', 'X', (0, 0.02 * scale), (0, -0.002 * scale))
    add_transform("Facial_EyebrowLine_A_01_R", "B_Inside_Add", "FP_B_Inside_Add_R", 'Y', 'X', (0, 0.02 * scale), (0, 0.002 * scale))

    # 3. Direct Eye Gaze (Eye.L & Eye.R)
    # Range is ±0.015 * scale in X and Y
    # Left eye:
    add_transform("Facial_EyeLine_C_01_L", "Eye.L", "FP_Eye_C_L_X", 'X', 'X', (-0.015 * scale, 0.015 * scale), (-0.003 * scale, 0.003 * scale))
    add_transform("Facial_EyeLine_C_01_L", "Eye.L", "FP_Eye_C_L_Y", 'Y', 'Y', (-0.015 * scale, 0.015 * scale), (-0.003 * scale, 0.003 * scale))
    add_transform("Facial_EyeLine_D_01_L", "Eye.L", "FP_Eye_D_L_X", 'X', 'X', (-0.015 * scale, 0.015 * scale), (-0.003 * scale, 0.003 * scale))
    add_transform("Facial_EyeLine_D_01_L", "Eye.L", "FP_Eye_D_L_Y", 'Y', 'Y', (-0.015 * scale, 0.015 * scale), (-0.003 * scale, 0.003 * scale))
    add_transform("Facial_EyeLine_A_01_L", "Eye.L", "FP_Eye_LidA_L", 'Y', 'Y', (-0.015 * scale, 0.015 * scale), (-0.0015 * scale, 0.0015 * scale))
    add_transform("Facial_EyeLine_B_01_L", "Eye.L", "FP_Eye_LidB_L", 'Y', 'Y', (-0.015 * scale, 0.015 * scale), (-0.0010 * scale, 0.0010 * scale))

    # Right eye (Y inverted on R facial bones):
    add_transform("Facial_EyeLine_C_01_R", "Eye.R", "FP_Eye_C_R_X", 'X', 'X', (-0.015 * scale, 0.015 * scale), (-0.003 * scale, 0.003 * scale))
    add_transform("Facial_EyeLine_C_01_R", "Eye.R", "FP_Eye_C_R_Y", 'Y', 'Y', (-0.015 * scale, 0.015 * scale), (0.003 * scale, -0.003 * scale))
    add_transform("Facial_EyeLine_D_01_R", "Eye.R", "FP_Eye_D_R_X", 'X', 'X', (-0.015 * scale, 0.015 * scale), (-0.003 * scale, 0.003 * scale))
    add_transform("Facial_EyeLine_D_01_R", "Eye.R", "FP_Eye_D_R_Y", 'Y', 'Y', (-0.015 * scale, 0.015 * scale), (0.003 * scale, -0.003 * scale))
    add_transform("Facial_EyeLine_A_01_R", "Eye.R", "FP_Eye_LidA_R", 'Y', 'Y', (-0.015 * scale, 0.015 * scale), (-0.0015 * scale, 0.0015 * scale))
    add_transform("Facial_EyeLine_B_01_R", "Eye.R", "FP_Eye_LidB_R", 'Y', 'Y', (-0.015 * scale, 0.015 * scale), (0.0010 * scale, -0.0010 * scale))

    # 3b. Master EyeTracker (both eyes gaze together)
    # Left eye:
    add_transform("Facial_EyeLine_C_01_L", "EyeTracker", "FP_Tracker_C_L_X", 'X', 'X', (-0.020 * scale, 0.020 * scale), (-0.003 * scale, 0.003 * scale))
    add_transform("Facial_EyeLine_C_01_L", "EyeTracker", "FP_Tracker_C_L_Y", 'Y', 'Y', (-0.015 * scale, 0.015 * scale), (-0.003 * scale, 0.003 * scale))
    add_transform("Facial_EyeLine_D_01_L", "EyeTracker", "FP_Tracker_D_L_X", 'X', 'X', (-0.020 * scale, 0.020 * scale), (-0.003 * scale, 0.003 * scale))
    add_transform("Facial_EyeLine_D_01_L", "EyeTracker", "FP_Tracker_D_L_Y", 'Y', 'Y', (-0.015 * scale, 0.015 * scale), (-0.003 * scale, 0.003 * scale))
    add_transform("Facial_EyeLine_A_01_L", "EyeTracker", "FP_Tracker_LidA_L", 'Y', 'Y', (-0.015 * scale, 0.015 * scale), (-0.0015 * scale, 0.0015 * scale))
    add_transform("Facial_EyeLine_B_01_L", "EyeTracker", "FP_Tracker_LidB_L", 'Y', 'Y', (-0.015 * scale, 0.015 * scale), (-0.0010 * scale, 0.0010 * scale))

    # Right eye:
    add_transform("Facial_EyeLine_C_01_R", "EyeTracker", "FP_Tracker_C_R_X", 'X', 'X', (-0.020 * scale, 0.020 * scale), (-0.003 * scale, 0.003 * scale))
    add_transform("Facial_EyeLine_C_01_R", "EyeTracker", "FP_Tracker_C_R_Y", 'Y', 'Y', (-0.015 * scale, 0.015 * scale), (0.003 * scale, -0.003 * scale))
    add_transform("Facial_EyeLine_D_01_R", "EyeTracker", "FP_Tracker_D_R_X", 'X', 'X', (-0.020 * scale, 0.020 * scale), (-0.003 * scale, 0.003 * scale))
    add_transform("Facial_EyeLine_D_01_R", "EyeTracker", "FP_Tracker_D_R_Y", 'Y', 'Y', (-0.015 * scale, 0.015 * scale), (0.003 * scale, -0.003 * scale))
    add_transform("Facial_EyeLine_A_01_R", "EyeTracker", "FP_Tracker_LidA_R", 'Y', 'Y', (-0.015 * scale, 0.015 * scale), (-0.0015 * scale, 0.0015 * scale))
    add_transform("Facial_EyeLine_B_01_R", "EyeTracker", "FP_Tracker_LidB_R", 'Y', 'Y', (-0.015 * scale, 0.015 * scale), (0.0010 * scale, -0.0010 * scale))

    # 4. Eye Expressions (Smile, Anger, Sad, Focus, Insipid) & EyeScale
    for side, s_char, y_mult, x_sign in [(".L", "_L", 1.0, 1.0), (".R", "_R", -1.0, -1.0)]:
        add_transform(f"Facial_EyeLine_B_01{s_char}", f"Smile{side}", f"FP_Smile_{side}", 'Y', 'Y', (0.0, 0.02 * scale), (0.0, 0.003 * scale * y_mult))
        add_transform(f"Facial_CheekLine_A_01{s_char}", f"Smile{side}", f"FP_SmileCheek_{side}", 'Y', 'Y', (0.0, 0.02 * scale), (0.0, 0.002 * scale * y_mult))
        add_transform(f"Facial_MouthLine_A_01{s_char}", f"Smile{side}", f"FP_SmileMouth_{side}", 'Y', 'Y', (0.0, 0.02 * scale), (0.0, 0.004 * scale * y_mult))
        add_transform(f"Facial_MouthLine_A_01{s_char}", f"Smile{side}", f"FP_SmileMouthX_{side}", 'Y', 'X', (0.0, 0.02 * scale), (0.0, 0.002 * scale * x_sign))

        add_transform(f"Facial_EyeLine_A_01{s_char}", f"Anger{side}", f"FP_Anger_{side}", 'Y', 'Y', (0.0, 0.02 * scale), (0.0, -0.003 * scale))
        add_transform(f"Facial_EyeLine_A_01{s_char}", f"Sad{side}", f"FP_Sad_{side}", 'Y', 'Y', (0.0, 0.02 * scale), (0.0, -0.002 * scale))
        add_transform(f"Facial_EyeLine_D_01{s_char}", f"Sad{side}", f"FP_SadD_{side}", 'Y', 'Y', (0.0, 0.02 * scale), (0.0, -0.002 * scale * y_mult))
        add_transform(f"Facial_EyeLine_A_01{s_char}", f"Focus{side}", f"FP_FocusA_{side}", 'Y', 'Y', (0.0, 0.02 * scale), (0.0, -0.002 * scale))
        add_transform(f"Facial_EyeLine_B_01{s_char}", f"Focus{side}", f"FP_FocusB_{side}", 'Y', 'Y', (0.0, 0.02 * scale), (0.0, 0.002 * scale * y_mult))
        add_transform(f"Facial_EyeLine_A_01{s_char}", f"Insipid{side}", f"FP_Insipid_{side}", 'Y', 'Y', (0.0, 0.02 * scale), (0.0, -0.003 * scale))

        # EyeScale (blink): upper lid down, lower lid up
        add_transform(f"Facial_EyeLine_A_01{s_char}", "EyeScale", f"FP_EyeScale_A{side}", 'Y', 'Y', (0.0, 0.02 * scale), (0.0, -0.004 * scale))
        add_transform(f"Facial_EyeLine_B_01{s_char}", "EyeScale", f"FP_EyeScale_B{side}", 'Y', 'Y', (0.0, 0.02 * scale), (0.0, 0.003 * scale * y_mult))

    # 5. Main Mouth Controller & Mouth.L/R
    # Moving Mouth down (negative Y: 0 to -0.02*scale) opens the mouth wide:
    add_transform("Facial_MouthLine_B_01_M", "Mouth", "FP_Mouth_Open", 'Y', 'Y', (0.0, -0.02 * scale), (0.0, -0.014 * scale))
    add_transform("Facial_MouthLine_A_01_M", "Mouth", "FP_Mouth_Upper", 'Y', 'Y', (0.0, -0.02 * scale), (0.0, 0.003 * scale))
    add_transform("Facial_FaceLine_A_01_M",  "Mouth", "FP_Mouth_Jaw", 'Y', 'Z', (0.0, -0.02 * scale), (0.0, 0.006 * scale))
    add_transform("Facial_MouthLine_A_01_L", "Mouth", "FP_Mouth_CornerY_L", 'Y', 'Y', (0.0, -0.02 * scale), (0.0, -0.005 * scale))
    add_transform("Facial_MouthLine_A_01_L", "Mouth", "FP_Mouth_CornerX_L", 'Y', 'X', (0.0, -0.02 * scale), (0.0, 0.003 * scale))
    add_transform("Facial_MouthLine_A_01_R", "Mouth", "FP_Mouth_CornerY_R", 'Y', 'Y', (0.0, -0.02 * scale), (0.0, 0.005 * scale))
    add_transform("Facial_MouthLine_A_01_R", "Mouth", "FP_Mouth_CornerX_R", 'Y', 'X', (0.0, -0.02 * scale), (0.0, -0.003 * scale))

    # Mouth shifting horizontally (X -> X):
    add_transform("Facial_MouthLine_B_01_M", "Mouth", "FP_Mouth_ShiftX_B", 'X', 'X', (-0.015 * scale, 0.015 * scale), (-0.005 * scale, 0.005 * scale))
    add_transform("Facial_MouthLine_A_01_M", "Mouth", "FP_Mouth_ShiftX_A", 'X', 'X', (-0.015 * scale, 0.015 * scale), (-0.005 * scale, 0.005 * scale))

    # Mouth corners individual controls:
    add_transform("Facial_MouthLine_A_01_L", "Mouth.L", "FP_MouthCorner_X_L", 'X', 'X', (-0.01 * scale, 0.01 * scale), (-0.005 * scale, 0.005 * scale))
    add_transform("Facial_MouthLine_A_01_L", "Mouth.L", "FP_MouthCorner_Y_L", 'Y', 'Y', (-0.01 * scale, 0.01 * scale), (-0.005 * scale, 0.005 * scale))
    add_transform("Facial_MouthLine_A_01_R", "Mouth.R", "FP_MouthCorner_X_R", 'X', 'X', (-0.01 * scale, 0.01 * scale), (-0.005 * scale, 0.005 * scale))
    add_transform("Facial_MouthLine_A_01_R", "Mouth.R", "FP_MouthCorner_Y_R", 'Y', 'Y', (-0.01 * scale, 0.01 * scale), (0.005 * scale, -0.005 * scale))

    # 6. Chin / Mouth Expression Sliders (Aa, M_OpenSmall, M_Laugh, etc.)
    mouth_sliders = [
        ("Aa", [("Facial_MouthLine_B_01_M", 'Y', (0, -0.014 * scale)), ("Facial_FaceLine_A_01_M", 'Z', (0, 0.006 * scale))]),
        ("M_OpenSmall", [("Facial_MouthLine_B_01_M", 'Y', (0, -0.007 * scale))]),
        ("M_Laugh", [("Facial_MouthLine_B_01_M", 'Y', (0, -0.012 * scale)),
                     ("Facial_MouthLine_A_01_L", 'Y', (0, 0.004 * scale)), ("Facial_MouthLine_A_01_R", 'Y', (0, -0.004 * scale))]),
        ("M_Anger", [("Facial_MouthLine_A_01_M", 'Y', (0, 0.004 * scale)), ("Facial_MouthLine_B_01_M", 'Y', (0, -0.006 * scale)),
                     ("Facial_MouthLine_A_01_L", 'X', (0, 0.003 * scale)), ("Facial_MouthLine_A_01_R", 'X', (0, -0.003 * scale))]),
        ("M_O", [("Facial_MouthLine_B_01_M", 'Y', (0, -0.008 * scale)),
                 ("Facial_MouthLine_A_01_L", 'X', (0, -0.003 * scale)), ("Facial_MouthLine_A_01_R", 'X', (0, 0.003 * scale))]),
        ("M_Trapezoid", [("Facial_MouthLine_B_01_M", 'Y', (0, -0.010 * scale))]),
        ("M_Scared", [("Facial_MouthLine_B_01_M", 'Y', (0, -0.008 * scale)),
                      ("Facial_MouthLine_A_01_L", 'X', (0, -0.002 * scale)), ("Facial_MouthLine_A_01_R", 'X', (0, 0.002 * scale))]),
        ("M_ScaredTooth", [("Facial_MouthLine_A_01_M", 'Y', (0, 0.003 * scale)), ("Facial_MouthLine_B_01_M", 'Y', (0, -0.010 * scale))]),
        ("M_Nutcracker", [("Facial_MouthLine_A_01_M", 'Y', (0, -0.002 * scale)), ("Facial_MouthLine_B_01_M", 'Y', (0, 0.002 * scale))]),
        ("M_A", [("Facial_MouthLine_B_01_M", 'Y', (0, -0.012 * scale))]),
    ]
    for ctrl, targets in mouth_sliders:
        for bname, axis, out_range in targets:
            add_transform(bname, ctrl, f"FP_{ctrl}_{axis}", 'Y', axis, (0.0, 0.02 * scale), out_range)


def create_face_panel(rig_obj, context):
    """Create the interactive face panel on a Rigify rig.

    Bone layout, custom shapes, transform limits and drivers follow the
    Create Face Panel workflow from fnoji/Blender-WuWa-Character-Setup
    (wutheringwaves_setup/create_face_panel.py): the panel is built at
    the EyeTracker position created by the Rigify step, with eye fans,
    an eyebrows bracket with sliders, and a mouth panel. Offsets are
    multiplied by a scale factor derived from head height so
    centimetre-unit models get the same relative panel; at scale 1.0
    the geometry matches that workflow exactly.

    UEViewer additionally constrains the ORG-Facial_* bones to the
    panel controllers (setup_facial_bone_constraints) so skinned
    facial bones deform in real time.
    """
    if not rig_obj or rig_obj.type != "ARMATURE":
        raise ValueError(f"Target must be an Armature, got: {rig_obj}")

    # 1. Identify character mesh, split combined shape keys, make sure
    #    every driven shape key exists.
    char_mesh = None
    for o in context.scene.objects:
        if o.type == "MESH":
            for mod in o.modifiers:
                if mod.type == "ARMATURE" and mod.object == rig_obj:
                    char_mesh = o
                    break
            if char_mesh:
                break
    if char_mesh:
        split_face_panel_shape_keys(char_mesh)
        ensure_shape_keys(char_mesh)

    context.view_layer.objects.active = rig_obj
    rig_obj.select_set(True)
    bpy.ops.object.mode_set(mode='EDIT')
    ebones = rig_obj.data.edit_bones

    head_eb = ebones.get("ORG-head") or ebones.get("head") or ebones.get("Bip001Head")
    if not head_eb:
        head_eb = ebones[0]
    head_pos = head_eb.head.copy()
    scale = (head_pos.z / 1.45) if abs(head_pos.z) > 0.1 else 1.0
    s = scale

    def get_or_new(name, head, tail, parent):
        bone = ebones.get(name) or ebones.new(name)
        bone.head = head
        bone.tail = tail
        bone.use_connect = False
        bone.parent = parent
        return bone

    # 2. Panel root at the EyeTracker position (head + (0, -0.15, 0.03)),
    #    as created by the Rigify eye-tracker step. Keep the existing
    #    EyeTracker position when it is already near that spot so the
    #    panel and tracker coincide exactly.
    panel_pos = head_pos + Vector((0.0, -0.15 * s, 0.03 * s))
    existing_tracker = ebones.get("EyeTracker")
    if existing_tracker and \
            (existing_tracker.head - panel_pos).length < 0.05 * s:
        panel_pos = existing_tracker.head.copy()
    fp_root = get_or_new(
        "FacePanelRoot", panel_pos,
        panel_pos + Vector((0.0, 0.0, 0.02 * s)), head_eb)
    face_panel = get_or_new(
        "FacePanel", panel_pos,
        panel_pos + Vector((0.0, 0.0, 0.01 * s)), fp_root)
    eye_tracker = get_or_new(
        "EyeTracker", panel_pos,
        panel_pos + Vector((0.0, 0.0, 0.03 * s)), fp_root)
    get_or_new(
        "EyeScale",
        panel_pos - Vector((0.0, 0.0, 0.01 * s)),
        panel_pos, face_panel)
    # Eye.L / Eye.R (+X is character left in WuWa space), reparented
    # from the EyeTracker to the FacePanel.
    for side_name, x_off in (("Eye.L", 0.03 * s), ("Eye.R", -0.03 * s)):
        eye_head = panel_pos + Vector((x_off, 0.0, 0.0))
        get_or_new(side_name, eye_head,
                   eye_head + Vector((0.0, 0.0, 0.03 * s)), face_panel)

    # 3. Radial fan bones around each eye.
    fan_names = ["Insipid", "Focus", "Sad", "Anger", "Smile"]
    fan_rolls = {"Smile": 30, "Anger": 60, "Sad": 90,
                 "Focus": 120, "Insipid": 150}
    for suffix, side_mult in ((".L", 1.0), (".R", -1.0)):
        center = ebones["Eye" + suffix].head.copy()
        radius = 0.035 * s
        bone_length = 0.02 * s
        arc_angle = math.radians(120)
        for i, base_name in enumerate(fan_names):
            angle = -arc_angle / 2 + i * (arc_angle / (len(fan_names) - 1))
            head = center + Vector((
                math.cos(angle) * radius * side_mult, 0.0,
                math.sin(angle) * radius))
            tail = head + (head - center).normalized() * bone_length
            bone = get_or_new(base_name + suffix, head, tail, face_panel)
            bone.roll = math.radians(fan_rolls[base_name]) * side_mult

    # 4. Eyebrows bracket and its six sliders.
    eyebrows_head = panel_pos + Vector((0.0, 0.0, 0.06 * s))
    eyebrows = get_or_new(
        "Eyebrows", eyebrows_head,
        eyebrows_head + Vector((0.0, 0.0, 0.01 * s)), face_panel)
    b_names = ["B_Anger", "B_Happy", "B_Cheerful",
               "B_Sad", "B_Flat", "B_Inside_Add"]
    b_spacing = 0.015 * s
    b_start_x = panel_pos.x - b_spacing * (len(b_names) - 1) / 2
    for i, name in enumerate(b_names):
        head = Vector((b_start_x + i * b_spacing,
                       eyebrows_head.y, eyebrows.tail.z))
        get_or_new(name, head, head + Vector((0.0, 0.0, 0.02 * s)),
                   eyebrows)

    # 5. Mouth panel, Mouth controller, corners and expression sliders.
    mouth_panel_head = panel_pos - Vector((0.0, 0.0, 0.055 * s))
    mouth_panel = get_or_new(
        "MouthPanel", mouth_panel_head,
        mouth_panel_head + Vector((0.0, 0.0, 0.01 * s)), face_panel)
    get_or_new("Mouth", mouth_panel_head,
               mouth_panel_head + Vector((0.0, 0.0, 0.02 * s)),
               mouth_panel)
    for side_name, x_off in (("Mouth.L", 0.045 * s),
                             ("Mouth.R", -0.045 * s)):
        head = mouth_panel_head + Vector((x_off, 0.0, 0.0))
        get_or_new(side_name, head, head + Vector((0.0, 0.0, 0.02 * s)),
                   mouth_panel)
    mouth_expressions = ["Aa", "M_OpenSmall", "M_Laugh", "M_Scared",
                         "M_ScaredTooth", "M_Anger", "M_Trapezoid",
                         "M_Nutcracker", "M_O", "M_A"]
    m_spacing = 0.01 * s
    m_start_x = mouth_panel_head.x - (len(mouth_expressions) - 1) * m_spacing / 2
    for i, name in enumerate(mouth_expressions):
        head = Vector((m_start_x + i * m_spacing, mouth_panel_head.y,
                       mouth_panel_head.z - 0.035 * s))
        get_or_new(name, head, head - Vector((0.0, 0.0, 0.02 * s)),
                   mouth_panel)

    # 6. Custom shapes.
    custom_coll = get_or_create_collection("CustomShapes")
    create_outline_widget("Triangle", [(0, 1), (-1, -1), (1, -1)], custom_coll)
    create_outline_widget("Diamond", [(0, 1), (-1, 0), (0, -1), (1, 0)], custom_coll)
    create_outline_widget("Square", [(-1, 1), (1, 1), (1, -1), (-1, -1)], custom_coll)
    create_lines_widget("Cross", [[(-1, 0), (1, 0)], [(0, -1), (0, 1)]], custom_coll)

    bpy.ops.object.mode_set(mode='POSE')
    pbones = rig_obj.pose.bones

    # FacePanel follows the EyeTracker.
    face_panel_pb = pbones.get("FacePanel")
    if face_panel_pb:
        for con in list(face_panel_pb.constraints):
            if con.type == 'COPY_LOCATION' and con.name == "FollowEyeTracker":
                face_panel_pb.constraints.remove(con)
        con = face_panel_pb.constraints.new(type='COPY_LOCATION')
        con.name = "FollowEyeTracker"
        con.target = rig_obj
        con.subtarget = "EyeTracker"

    all_triangles = (
        [name + suffix for suffix in (".L", ".R") for name in fan_names]
        + b_names + mouth_expressions)
    shape_map = {
        "Eyebrows": ("CustomSquare", (4.5, 0.2, 1.0)),
        "EyeScale": ("CustomSquare", (1.0, 0.1, 1.0)),
        "MouthPanel": ("CustomCross", (4.0, 2.5, 1.0)),
        "Mouth.L": ("CustomDiamond", (0.2, 0.2, 1.0)),
        "Mouth.R": ("CustomDiamond", (0.2, 0.2, 1.0)),
    }
    if bpy.data.objects.get("WGT-rig_eyes"):
        shape_map["Mouth"] = ("WGT-rig_eyes", (2.0, 2.0, 1.0))
    else:
        shape_map["Mouth"] = ("CustomDiamond", (0.5, 0.5, 1.0))
    for name in all_triangles:
        shape_map[name] = ("CustomTriangle", (0.2, 0.2, 1.0))

    for bone_name, (shape_name, shape_scale) in shape_map.items():
        pb = pbones.get(bone_name)
        shape_obj = bpy.data.objects.get(shape_name)
        if pb and shape_obj:
            pb.custom_shape = shape_obj
            pb.custom_shape_scale_xyz = shape_scale
    # Drop the previous compact panel's eye widgets; Eye/EyeTracker keep
    # the Rigify eye widgets (WGT-rig_eye.* / WGT-rig_eyes).
    for bone_name in ("Eye.L", "Eye.R", "EyeTracker"):
        pb = pbones.get(bone_name)
        if pb and pb.custom_shape and \
                pb.custom_shape.name.startswith("WGT-FacePanel"):
            pb.custom_shape = None
    for bone_name in list(shape_map) + ["Eye.L", "Eye.R", "EyeTracker"]:
        pb = pbones.get(bone_name)
        if pb and hasattr(pb, "use_custom_shape_bone_size"):
            pb.use_custom_shape_bone_size = True

    # 7. Transform locks and limits for the panel controllers.
    def reset_limits(pb):
        for con in list(pb.constraints):
            if con.type in {'LIMIT_LOCATION', 'LIMIT_ROTATION', 'LIMIT_SCALE'}:
                pb.constraints.remove(con)

    def limit_location(pb, x=None, y=None, z=None):
        con = pb.constraints.new(type='LIMIT_LOCATION')
        for axis, bounds in (('x', x), ('y', y), ('z', z)):
            if bounds is None:
                continue
            setattr(con, f"use_min_{axis}", True)
            setattr(con, f"use_max_{axis}", True)
            setattr(con, f"min_{axis}", bounds[0])
            setattr(con, f"max_{axis}", bounds[1])
        con.owner_space = 'LOCAL'
        con.use_transform_limit = True
        return con

    def limit_scale(pb, x=None, y=None, z=None):
        con = pb.constraints.new(type='LIMIT_SCALE')
        for axis, bounds in (('x', x), ('y', y), ('z', z)):
            if bounds is None:
                continue
            setattr(con, f"use_min_{axis}", True)
            setattr(con, f"use_max_{axis}", True)
            setattr(con, f"min_{axis}", bounds[0])
            setattr(con, f"max_{axis}", bounds[1])
        con.owner_space = 'LOCAL'
        con.use_transform_limit = True
        return con

    for name in all_triangles:
        pb = pbones.get(name)
        if not pb:
            continue
        reset_limits(pb)
        pb.lock_location = (True, False, True)
        pb.lock_rotation = (True, True, True)
        pb.lock_scale = (True, True, True)
        limit_location(pb, y=(0.0, 0.02 * s))

    pb = pbones.get("EyeScale")
    if pb:
        reset_limits(pb)
        pb.lock_location = (True, False, True)
        pb.lock_rotation = (True, True, True)
        pb.lock_scale = (False, True, True)
        limit_location(pb, y=(0.0, 0.01 * s))
        limit_scale(pb, x=(0.5, 1.0))

    pb = pbones.get("Eyebrows")
    if pb:
        reset_limits(pb)
        pb.lock_location = (True, False, True)
        pb.lock_rotation = (True, True, False)
        pb.lock_scale = (True, True, True)
        pb.rotation_mode = 'XYZ'
        limit_location(pb, y=(-0.01 * s, 0.01 * s))
        con = pb.constraints.new(type='LIMIT_ROTATION')
        con.use_limit_z = True
        con.min_z = -math.radians(10)
        con.max_z = math.radians(10)
        con.owner_space = 'LOCAL'
        con.use_transform_limit = True

    pb = pbones.get("Mouth")
    if pb:
        reset_limits(pb)
        pb.lock_location = (False, False, True)
        pb.lock_rotation = (True, True, True)
        pb.lock_scale = (False, False, False)
        limit_location(pb, x=(-0.02 * s, 0.02 * s), y=(-0.02 * s, 0.02 * s))
        limit_scale(pb, x=(1.0, 1.5), y=(1.0, 1.5), z=(1.0, 1.5))

    for name in ("Mouth.L", "Mouth.R"):
        pb = pbones.get(name)
        if not pb:
            continue
        reset_limits(pb)
        pb.lock_location = (False, False, True)
        pb.lock_rotation = (True, True, True)
        pb.lock_scale = (True, True, True)
        limit_location(pb, x=(-0.01 * s, 0.01 * s), y=(-0.01 * s, 0.01 * s))

    pb = pbones.get("EyeTracker")
    if pb:
        reset_limits(pb)
        pb.lock_location = (False, False, True)
        pb.lock_rotation = (True, True, True)
        pb.lock_scale = (True, False, True)
        limit_scale(pb, y=(0.5, 1.5))

    for name in ("Eye.L", "Eye.R"):
        pb = pbones.get(name)
        if not pb:
            continue
        reset_limits(pb)
        pb.lock_location = (False, False, True)
        pb.lock_rotation = (True, True, True)
        pb.lock_scale = (True, False, True)
        limit_scale(pb, y=(0.5, 1.0))

    # 8. Drivers and facial bone constraints.
    _delete_non_preserved_shape_key_drivers(char_mesh)
    setup_face_panel_drivers(rig_obj, char_mesh, scale=s)
    setup_facial_bone_constraints(rig_obj, scale=s)

    # 9. Theme colours and bone collections.
    theme_bones = {
        "THEME01": ["MouthPanel", "Mouth", "Eyebrows"] + b_names,
        "THEME09": ["EyeScale", "Eye.L", "Eye.R"]
                   + [name + suffix for suffix in (".L", ".R")
                      for name in fan_names],
        "THEME03": ["Mouth.L", "Mouth.R"] + mouth_expressions,
    }
    for theme_name, bone_list in theme_bones.items():
        for bone_name in bone_list:
            pb = pbones.get(bone_name)
            if pb and hasattr(pb, "color"):
                pb.color.palette = theme_name

    if hasattr(rig_obj.data, "collections"):
        fp_col = (rig_obj.data.collections.get("FacePanel")
                  or rig_obj.data.collections.new("FacePanel"))
        panel_bones = (
            ["MouthPanel", "Mouth", "Mouth.L", "Mouth.R", "Eyebrows",
             "EyeScale"] + all_triangles)
        for bone_name in panel_bones:
            bone = rig_obj.data.bones.get(bone_name)
            if bone:
                fp_col.assign(bone)
        # Eye.L/R stay with the eye controls; the panel root bones go
        # to Others, matching the reference workflow.
        others_col = (rig_obj.data.collections.get("Others")
                      or rig_obj.data.collections.new("Others"))
        for bone_name in ("FacePanel", "FacePanelRoot"):
            bone = rig_obj.data.bones.get(bone_name)
            if bone:
                if hasattr(fp_col, "unassign"):
                    fp_col.unassign(bone)
                others_col.assign(bone)
        for bone_name in ("Eye.L", "Eye.R"):
            bone = rig_obj.data.bones.get(bone_name)
            if bone and hasattr(fp_col, "unassign"):
                fp_col.unassign(bone)
        fp_col.is_visible = True

    mouth_panel_bone = rig_obj.data.bones.get("MouthPanel")
    if mouth_panel_bone:
        mouth_panel_bone.hide_select = True

    rig_obj.show_in_front = True
    rig_obj["face_panel_created"] = True
    bpy.ops.object.mode_set(mode='OBJECT')
    return True

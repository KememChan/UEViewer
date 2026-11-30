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
    """Ensure Blender's built-in rigify addon is active."""
    import addon_utils
    avail, active = addon_utils.check("rigify")
    if not active:
        try:
            addon_utils.enable("rigify")
            _, active = addon_utils.check("rigify")
        except Exception as e:
            print(f"[UEViewer] Could not enable rigify addon: {e}")
    return active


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


def create_circle_widget(name, radius=0.1, coll=None):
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
    orig_action = None
    if armature_obj.animation_data and armature_obj.animation_data.action:
        orig_action = armature_obj.animation_data.action
        armature_obj.animation_data.action = None
    for pb in armature_obj.pose.bones:
        pb.matrix_basis.identity()
    context.view_layer.update()

    # 1. Locate character mesh
    orig_armature_name = armature_obj.name
    char_mesh = None
    for o in context.scene.objects:
        if o.type == "MESH":
            for mod in o.modifiers:
                if mod.type == "ARMATURE" and mod.object and mod.object.name == orig_armature_name:
                    char_mesh = o
                    break
            if char_mesh:
                break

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
            except Exception as e:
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
            if key.startswith("_"): continue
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

    # 1. Enable deform on ORG- bones that are not overridden
    for b in eb:
        if b.name.startswith("ORG-"):
            b.use_deform = True

    # 2. Re-parent twist & secondary limb helper bones to DEF- bones so Tweak Bones directly deform mesh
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

    # Re-target all meshes parented to old armature
    for o in context.scene.objects:
        if o.type == "MESH":
            for mod in o.modifiers:
                if mod.type == "ARMATURE" and (mod.object == armature_obj or (mod.object and mod.object.name == orig_armature_name)):
                    mod.object = rig_obj
            # Rename vertex groups to DEF- if matching DEF bone, otherwise ORG-
            for vg in list(o.vertex_groups):
                base = vg.name
                if base.startswith("ORG-"):
                    base = base[4:]
                elif base.startswith("DEF-"):
                    base = base[4:]

                if f"DEF-{base}" in rig_obj.data.bones:
                    vg.name = f"DEF-{base}"
                elif f"ORG-{base}" in rig_obj.data.bones:
                    vg.name = f"ORG-{base}"

    # Setup IK pole properties & parents
    for side in [".L", ".R"]:
        b_name = "upper_arm_parent" + side
        if b_name in rig_obj.pose.bones:
            rig_obj.pose.bones[b_name]["IK_Stretch"] = 0.000
            rig_obj.pose.bones[b_name]["IK_parent"] = 4
            rig_obj.pose.bones[b_name]["pole_parent"] = 2
            rig_obj.pose.bones[b_name]["pole_vector"] = True

    for b_name in ["thigh_parent.L", "thigh_parent.R"]:
        if b_name in rig_obj.pose.bones:
            rig_obj.pose.bones[b_name]["IK_Stretch"] = 0.000
            rig_obj.pose.bones[b_name]["pole_vector"] = True

    # Move IK pole bones to IK collections
    bpy.ops.object.mode_set(mode='POSE')
    pole_col_map = {
        "upper_arm_ik_target.L": 4, "upper_arm_ik_target.R": 5,
        "thigh_ik_target.L": 10, "thigh_ik_target.R": 11,
    }
    for pole_name, col_idx in pole_col_map.items():
        pb = rig_obj.pose.bones.get(pole_name)
        if pb:
            bpy.ops.pose.select_all(action='DESELECT')
            select_bone(pb, True)
            try:
                bpy.ops.armature.move_to_collection(collection_index=col_idx)
            except Exception:
                pass
    bpy.ops.object.mode_set(mode='OBJECT')

    # 8. Post-generation Rigify collection assignment & bone grouping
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
        if col_idx < len(rig_obj.data.collections):
            target_col = rig_obj.data.collections[col_idx]
            for b_name in b_names:
                b = rig_obj.data.bones.get(b_name)
                if b:
                    target_col.assign(b)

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

    # Scale root control widget so it cleanly frames the character's feet/stance (~1.14m diameter)
    pb_root = rig_obj.pose.bones.get("root")
    if pb_root:
        if hasattr(pb_root, "use_custom_shape_bone_size"):
            pb_root.use_custom_shape_bone_size = False
        if hasattr(pb_root, "custom_shape_scale_xyz"):
            pb_root.custom_shape_scale_xyz = Vector((0.15, 0.15, 0.15))

    # Position and scale head control widget so it snugly encircles the cranium / forehead
    pb_head = rig_obj.pose.bones.get("head")
    if pb_head:
        b_head = rig_obj.data.bones.get("head")
        head_len = b_head.length if b_head else 1.0
        if hasattr(pb_head, "custom_shape_scale_xyz"):
            pb_head.custom_shape_scale_xyz = Vector((0.75, 0.75, 0.75))
        if hasattr(pb_head, "use_custom_shape_bone_size"):
            pb_head.use_custom_shape_bone_size = False
        if hasattr(pb_head, "custom_shape_translation"):
            pb_head.custom_shape_translation = Vector((0.0, head_len * 0.25, 0.0))

    # Secondary collections: Hair, Cloth, Skirt, Breast, Others
    keywords_and_collections = [
        ("Earrings", 16), ("Piao", 18), ("Skirt", 19), ("Trousers", 19),
        ("Tail", 20), ("Chest", 20),
        ("Other", 22), ("Weapon", 22), ("Prop", 22), ("Chibang", 22),
        ("neck.001", 22), ("head.001", 22),
    ]
    for kw, c_idx in keywords_and_collections:
        if c_idx < len(rig_obj.data.collections):
            target_col = rig_obj.data.collections[c_idx]
            for b in rig_obj.data.bones:
                if kw in b.name:
                    target_col.assign(b)

    # Hair chains sorting by length: <=3 -> Hair 1 (16), >=4 -> Hair 2 (17)
    for b in rig_obj.data.bones:
        if "Hair" in b.name:
            root = b
            while root.parent and "Hair" in root.parent.name:
                root = root.parent
            length = 1
            curr = root
            while curr.children:
                h_children = [c for c in curr.children if "Hair" in c.name]
                if not h_children: break
                curr = h_children[0]
                length += 1
            h_idx = 17 if length >= 4 else 16
            if h_idx < len(rig_obj.data.collections):
                rig_obj.data.collections[h_idx].assign(b)

    # Move skirt bones parented to waist bones
    waist_bones = ["Bip001Pelvis", "Bip001Spine", "Bip001Spine1", "Bip001Spine2", "Pelvis", "Spine"]
    if 19 < len(rig_obj.data.collections):
        skirt_col = rig_obj.data.collections[19]
        for b in rig_obj.data.bones:
            if "Piao" in b.name and b.parent:
                if any(w in b.parent.name for w in waist_bones):
                    skirt_col.assign(b)

    # Hide tweak & secondary collections by default for a clean viewport
    collections_to_hide = [
        "Torso (Tweak)", "Fingers (Details)", "Arm.L (FK)", "Arm.R (FK)", "Arm.L (Tweak)", "Arm.R (Tweak)",
        "Leg.L (FK)", "Leg.R (FK)", "Leg.L (Tweak)", "Leg.R (Tweak)",
        "Hair 1", "Hair 2", "Cloth", "Skirt", "Breast / Tail", "Others", "ORG", "MCH", "DEF"
    ]
    cols_all = getattr(rig_obj.data, "collections_all", rig_obj.data.collections)
    for cname in collections_to_hide:
        c = cols_all.get(cname)
        if c:
            c.is_visible = False

    # Ensure main animation collections are visible
    for cname in ["Torso", "Fingers", "Arm.L (IK)", "Arm.R (IK)", "Leg.L (IK)", "Leg.R (IK)", "Root"]:
        c = cols_all.get(cname)
        if c:
            c.is_visible = True

    # Viewport display
    rig_obj.show_in_front = True

    # Hide original raw skeleton
    armature_obj.hide_viewport = True
    armature_obj.hide_render = True

    if orig_action and armature_obj.animation_data:
        armature_obj.animation_data.action = orig_action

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


def setup_face_panel_drivers(rig_obj, char_mesh, scale=1.0):
    """Sets up drivers for the on-face controller bones on shape keys."""
    if not char_mesh or not char_mesh.data.shape_keys:
        return

    pbones = rig_obj.pose.bones

    # 1. Eyebrow shapes
    b_names = ["B_Anger", "B_Happy", "B_Cheerful", "B_Sad", "B_Flat", "B_Inside_Add"]
    for bname in b_names:
        if bname in pbones and bname in char_mesh.data.shape_keys.key_blocks:
            sk = char_mesh.data.shape_keys.key_blocks[bname]
            sk.driver_remove('value')
            d = sk.driver_add('value').driver
            d.type = 'SCRIPTED'
            var = d.variables.new()
            var.name = 'bone_y'
            var.targets[0].id = rig_obj
            var.targets[0].data_path = f'pose.bones["{bname}"].location.y'
            d.expression = f"max(min(bone_y / {0.02 * scale:.4f}, 1), 0)"

    # 2. Eye expression shapes
    eye_shape_map = {
        "Smile.L": "E_Smile_L", "Smile.R": "E_Smile_R",
        "Anger.L": "E_Anger.L", "Anger.R": "E_Anger.R",
        "Sad.L": "E_Sad.L", "Sad.R": "E_Sad.R",
        "Focus.L": "E_Focus.L", "Focus.R": "E_Focus.R",
        "Insipid.L": "E_Insipid.L", "Insipid.R": "E_Insipid.R",
        "EyeScale": "E_Blephar",
    }
    for bname, sk_name in eye_shape_map.items():
        if bname in pbones and sk_name in char_mesh.data.shape_keys.key_blocks:
            sk = char_mesh.data.shape_keys.key_blocks[sk_name]
            sk.driver_remove('value')
            d = sk.driver_add('value').driver
            d.type = 'SCRIPTED'
            var = d.variables.new()
            var.name = 'bone_y'
            var.targets[0].id = rig_obj
            var.targets[0].data_path = f'pose.bones["{bname}"].location.y'
            d.expression = f"max(min(bone_y / {0.02 * scale:.4f}, 1), 0)"

    # 3. Mouth expression shapes
    mouth_vowels = ["Aa", "M_OpenSmall", "M_Laugh", "M_Scared", "M_ScaredTooth", "M_Anger", "M_Trapezoid", "M_Nutcracker", "M_O", "M_A"]
    for bname in mouth_vowels:
        if bname in pbones and bname in char_mesh.data.shape_keys.key_blocks:
            sk = char_mesh.data.shape_keys.key_blocks[bname]
            sk.driver_remove('value')
            d = sk.driver_add('value').driver
            d.type = 'SCRIPTED'
            var = d.variables.new()
            var.name = 'bone_y'
            var.targets[0].id = rig_obj
            var.targets[0].data_path = f'pose.bones["{bname}"].location.y'
            d.expression = f"max(min(bone_y / {0.02 * scale:.4f}, 1), 0)"

    # 4. Eyebrows master bracket
    if "Eyebrows" in pbones:
        for sk_name, dir_mult in [("B_Up_Add", 1.0), ("B_Down_Add", -1.0)]:
            if sk_name in char_mesh.data.shape_keys.key_blocks:
                sk = char_mesh.data.shape_keys.key_blocks[sk_name]
                sk.driver_remove('value')
                d = sk.driver_add('value').driver
                d.type = 'SCRIPTED'
                var = d.variables.new()
                var.name = 'yval'
                var.targets[0].id = rig_obj
                var.targets[0].data_path = 'pose.bones["Eyebrows"].location.y'
                d.expression = f"max(min(({dir_mult} * yval) / {0.01 * scale:.4f}, 1), 0)"

    # 5. Pupil tracking
    for side in [".L", ".R"]:
        eye_bname = f"Eye{side}"
        if eye_bname in pbones:
            limit_val = 0.05 * scale
            for prefix, axis, expr in [
                ("Pupil_L", "x", f"max(min(val / {limit_val:.4f}, 1), 0) if val > 0 else 0"),
                ("Pupil_R", "x", f"max(min(-val / {limit_val:.4f}, 1), 0) if val < 0 else 0"),
                ("Pupil_Up", "y", f"max(min(val / {limit_val:.4f}, 1), 0) if val > 0 else 0"),
                ("Pupil_Down", "y", f"max(min(-val / {limit_val:.4f}, 1), 0) if val < 0 else 0"),
            ]:
                sk_name = f"{prefix}{side}"
                if sk_name in char_mesh.data.shape_keys.key_blocks:
                    sk = char_mesh.data.shape_keys.key_blocks[sk_name]
                    sk.driver_remove('value')
                    d = sk.driver_add('value').driver
                    d.type = 'SCRIPTED'
                    var = d.variables.new()
                    var.name = 'val'
                    var.targets[0].id = rig_obj
                    var.targets[0].data_path = f'pose.bones["{eye_bname}"].location.{axis}'
                    d.expression = expr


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
        con.use_motion_extrapolate = True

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
    """
    Constructs the exact interactive on-face Face Panel (matching reference screenshot)
    with eye fans, eyebrows bracket, mouth panel, custom bone shapes, and drivers.
    """
    if not rig_obj or rig_obj.type != "ARMATURE":
        raise ValueError(f"Target must be an Armature, got: {rig_obj}")

    # 1. Identify Character Mesh
    char_mesh = None
    for o in context.scene.objects:
        if o.type == "MESH":
            for mod in o.modifiers:
                if mod.type == "ARMATURE" and mod.object == rig_obj:
                    char_mesh = o
                    break
            if char_mesh:
                break

    # Ensure shape keys exist to prevent 'NoneType' crashes
    if char_mesh:
        ensure_shape_keys(char_mesh)

    context.view_layer.objects.active = rig_obj
    rig_obj.select_set(True)
    bpy.ops.object.mode_set(mode='EDIT')
    ebones = rig_obj.data.edit_bones

    # Determine head reference position and scale factor (cm vs m models)
    head_eb = ebones.get("ORG-head") or ebones.get("head") or ebones.get("Bip001Head")
    if not head_eb:
        head_eb = ebones[0]
    head_pos = head_eb.head.copy()
    scale = (head_pos.z / 1.45) if abs(head_pos.z) > 0.1 else 1.0

    # Detect eye position from facial bones if available
    eye_eb_l = ebones.get("ORG-Facial_EyeLine_A_01_L") or ebones.get("Facial_EyeLine_A_01_L")
    eye_eb_r = ebones.get("ORG-Facial_EyeLine_A_01_R") or ebones.get("Facial_EyeLine_A_01_R")
    if eye_eb_l and eye_eb_r:
        eye_center = (eye_eb_l.head + eye_eb_r.head) / 2.0
        eye_half_spacing = abs(eye_eb_l.head.x - eye_eb_r.head.x) / 2.0
        panel_y = min(eye_eb_l.head.y, eye_eb_r.head.y) - (0.035 * scale)
        panel_z = eye_center.z
        panel_x = eye_center.x
    else:
        eye_half_spacing = 0.0305 * scale
        panel_y = head_pos.y - (0.05 * scale)
        panel_z = head_eb.tail.z if hasattr(head_eb, "tail") else (head_pos.z + 0.08 * scale)
        panel_x = head_pos.x

    eye_tracker_pos = Vector((panel_x, panel_y, panel_z))

    # EyeTracker bone
    eye_tracker = ebones.get("EyeTracker") or ebones.new("EyeTracker")
    eye_tracker.head = eye_tracker_pos
    eye_tracker.tail = eye_tracker_pos + Vector((0.0, 0.0, 0.01 * scale))
    eye_tracker.use_connect = False
    eye_tracker.parent = head_eb

    # FacePanelRoot & FacePanel
    fp_root = ebones.get("FacePanelRoot") or ebones.new("FacePanelRoot")
    fp_root.head = eye_tracker.head.copy()
    fp_root.tail = fp_root.head + Vector((0.0, 0.0, 0.01 * scale))
    fp_root.use_connect = False
    fp_root.parent = head_eb

    face_panel = ebones.get("FacePanel") or ebones.new("FacePanel")
    face_panel.head = eye_tracker.head.copy()
    face_panel.tail = face_panel.head + Vector((0.0, 0.0, 0.01 * scale))
    face_panel.use_connect = False
    face_panel.parent = fp_root

    # EyeScale
    eye_scale = ebones.get("EyeScale") or ebones.new("EyeScale")
    eye_scale.head = face_panel.head - Vector((0.0, 0.0, 0.006 * scale))
    eye_scale.tail = eye_scale.head + Vector((0.0, 0.0, 0.006 * scale))
    eye_scale.use_connect = False
    eye_scale.parent = face_panel

    # Eye.L & Eye.R (+X is Left, -X is Right)
    for side_name, x_off in [("Eye.L", eye_half_spacing), ("Eye.R", -eye_half_spacing)]:
        eye_b = ebones.get(side_name) or ebones.new(side_name)
        eye_b.head = face_panel.head + Vector((x_off, 0.0, 0.0))
        eye_b.tail = eye_b.head + Vector((0.0, 0.0, 0.01 * scale))
        eye_b.use_connect = False
        eye_b.parent = face_panel

    # 4. Radial Fan Bones around Eyes
    fan_names_L = ["Insipid.L", "Focus.L", "Sad.L", "Anger.L", "Smile.L"]
    fan_names_R = ["Insipid.R", "Focus.R", "Sad.R", "Anger.R", "Smile.R"]

    for center_name, names, side_mult in [
        ("Eye.L", fan_names_L, 1.0),
        ("Eye.R", fan_names_R, -1.0)
    ]:
        c_bone = ebones.get(center_name)
        if c_bone:
            c_pos = c_bone.head.copy()
            radius = 0.026 * scale
            bone_len = 0.008 * scale
            num_b = len(names)
            arc_angle = math.radians(110)
            angle_start = -arc_angle / 2

            for i, bname in enumerate(names):
                angle = angle_start + i * (arc_angle / (num_b - 1))
                head_x = math.cos(angle) * radius * side_mult
                head_z = math.sin(angle) * radius
                b_head = c_pos + Vector((head_x, 0.0, head_z))
                b_tail = b_head + (b_head - c_pos).normalized() * bone_len

                fb = ebones.get(bname) or ebones.new(bname)
                fb.head = b_head
                fb.tail = b_tail
                fb.parent = face_panel
                fb.use_connect = False

    # 5. Eyebrows Bracket & Top 6 Sliders
    eyebrows_head = face_panel.head + Vector((0.0, 0.0, 0.022 * scale))
    eyebrows_bone = ebones.get("Eyebrows") or ebones.new("Eyebrows")
    eyebrows_bone.head = eyebrows_head
    eyebrows_bone.tail = eyebrows_head + Vector((0.0, 0.0, 0.008 * scale))
    eyebrows_bone.parent = face_panel
    eyebrows_bone.use_connect = False

    b_names = ["B_Anger", "B_Happy", "B_Cheerful", "B_Sad", "B_Flat", "B_Inside_Add"]
    spacing = 0.009 * scale
    start_x = -spacing * (len(b_names) - 1) / 2
    for i, name in enumerate(b_names):
        b = ebones.get(name) or ebones.new(name)
        head = Vector((start_x + i * spacing, eyebrows_head.y, eyebrows_bone.tail.z))
        b.head = head
        b.tail = head + Vector((0.0, 0.0, 0.008 * scale))
        b.parent = eyebrows_bone
        b.use_connect = False

    # 6. Mouth Panel, Controller & Expression Sliders
    mouth_head = face_panel.head - Vector((0.0, 0.0, 0.040 * scale))
    mp_bone = ebones.get("MouthPanel") or ebones.new("MouthPanel")
    mp_bone.head = mouth_head
    mp_bone.tail = mouth_head + Vector((0.0, 0.0, 0.008 * scale))
    mp_bone.parent = face_panel
    mp_bone.use_connect = False

    m_bone = ebones.get("Mouth") or ebones.new("Mouth")
    m_bone.head = mouth_head
    m_bone.tail = mouth_head + Vector((0.0, 0.0, 0.010 * scale))
    m_bone.parent = mp_bone
    m_bone.use_connect = False

    for side_name, x_off in [("Mouth.L", 0.026 * scale), ("Mouth.R", -0.026 * scale)]:
        b = ebones.get(side_name) or ebones.new(side_name)
        b.head = mouth_head + Vector((x_off, 0.0, 0.0))
        b.tail = b.head + Vector((0.0, 0.0, 0.008 * scale))
        b.parent = mp_bone
        b.use_connect = False

    mouth_expressions = ["Aa", "M_OpenSmall", "M_Laugh", "M_Scared", "M_ScaredTooth", "M_Anger", "M_Trapezoid", "M_Nutcracker", "M_O", "M_A"]
    m_spacing = 0.0055 * scale
    m_start_x = mouth_head.x - (len(mouth_expressions) - 1) * m_spacing / 2
    for i, name in enumerate(mouth_expressions):
        b = ebones.get(name) or ebones.new(name)
        head = Vector((m_start_x + i * m_spacing, mouth_head.y, mouth_head.z - 0.018 * scale))
        b.head = head
        b.tail = head - Vector((0.0, 0.0, 0.007 * scale))
        b.parent = mp_bone
        b.use_connect = False

    # 7. Apply Constraints and Custom Shapes in Pose Mode
    custom_coll = get_or_create_collection("CustomShapes")

    triangle_pts = [(0, 1), (-1, -1), (1, -1)]
    diamond_pts = [(0, 1), (-1, 0), (0, -1), (1, 0)]
    square_pts = [(-1, 1), (1, 1), (1, -1), (-1, -1)]
    plus_lines = [[(-1, 0), (1, 0)], [(0, -1), (0, 1)]]

    w_tri = create_outline_widget("Triangle", triangle_pts, custom_coll)
    w_sqr = create_outline_widget("Square", square_pts, custom_coll)
    w_dia = create_outline_widget("Diamond", diamond_pts, custom_coll)
    w_cross = create_lines_widget("Cross", plus_lines, custom_coll)
    w_circ = create_circle_widget("WGT-FacePanel_circle", radius=0.018 * scale, coll=custom_coll)
    w_mouth = create_double_capsule_widget("WGT-FacePanel_mouth", inner_radius=0.007 * scale, outer_radius=0.010 * scale, spacing=0.026 * scale, coll=custom_coll)

    bpy.ops.object.mode_set(mode='POSE')
    pbones = rig_obj.pose.bones

    shape_map = {
        "Eyebrows": ("CustomSquare", (3.0, 0.12, 1.0)),
        "EyeScale": ("CustomSquare", (0.5, 0.08, 1.0)),
        "Eye.L": ("WGT-FacePanel_circle", (1.0, 1.0, 1.0)),
        "Eye.R": ("WGT-FacePanel_circle", (1.0, 1.0, 1.0)),
        "EyeTracker": ("CustomDiamond", (0.03 * scale, 0.03 * scale, 1.0)),
        "MouthPanel": ("CustomCross", (3.5, 2.0, 1.0)),
        "Mouth": ("WGT-FacePanel_mouth", (1.0, 1.0, 1.0)),
        "Mouth.L": ("CustomDiamond", (0.14, 0.14, 1.0)),
        "Mouth.R": ("CustomDiamond", (0.14, 0.14, 1.0)),
    }
    all_triangles = fan_names_L + fan_names_R + b_names + mouth_expressions
    for t_name in all_triangles:
        shape_map[t_name] = ("CustomTriangle", (0.10, 0.10, 1.0))

    for bname, (sname, sscale) in shape_map.items():
        pb = pbones.get(bname)
        shape_obj = bpy.data.objects.get(sname)
        if pb and shape_obj:
            pb.custom_shape = shape_obj
            pb.custom_shape_scale_xyz = sscale

    # Eye, EyeTracker, and Mouth custom shapes use absolute scale (not bone length)
    for direct_bname in ["Eye.L", "Eye.R", "EyeTracker", "Mouth"]:
        pb = pbones.get(direct_bname)
        if pb and hasattr(pb, "use_custom_shape_bone_size"):
            pb.use_custom_shape_bone_size = False

    # 8. Transform limits for interactive posing
    for t_name in all_triangles:
        pb = pbones.get(t_name)
        if pb:
            pb.lock_location = (True, False, True)
            pb.lock_rotation = (True, True, True)
            pb.lock_scale = (True, True, True)
            for c in list(pb.constraints):
                if c.type in {'LIMIT_LOCATION', 'LIMIT_ROTATION', 'LIMIT_SCALE'}:
                    pb.constraints.remove(c)
            con = pb.constraints.new(type='LIMIT_LOCATION')
            con.use_min_y = True; con.use_max_y = True
            con.min_y = 0.0; con.max_y = 0.02 * scale
            con.owner_space = 'LOCAL'
            con.use_transform_limit = True

    # Eye controls transform limits
    for eye_name in ["Eye.L", "Eye.R"]:
        pb_eye = pbones.get(eye_name)
        if pb_eye:
            pb_eye.lock_location = (False, False, True)
            pb_eye.lock_rotation = (True, True, True)
            pb_eye.lock_scale = (True, True, True)
            for c in list(pb_eye.constraints):
                if c.type in {'LIMIT_LOCATION', 'LIMIT_ROTATION', 'LIMIT_SCALE'}:
                    pb_eye.constraints.remove(c)
            con = pb_eye.constraints.new(type='LIMIT_LOCATION')
            con.use_min_x = True; con.use_max_x = True
            con.use_min_y = True; con.use_max_y = True
            con.min_x = -0.015 * scale; con.max_x = 0.015 * scale
            con.min_y = -0.015 * scale; con.max_y = 0.015 * scale
            con.owner_space = 'LOCAL'
            con.use_transform_limit = True

    pb_tracker = pbones.get("EyeTracker")
    if pb_tracker:
        pb_tracker.lock_location = (False, False, True)
        pb_tracker.lock_rotation = (True, True, True)
        pb_tracker.lock_scale = (True, True, True)
        for c in list(pb_tracker.constraints):
            if c.type in {'LIMIT_LOCATION', 'LIMIT_ROTATION', 'LIMIT_SCALE'}:
                pb_tracker.constraints.remove(c)
        con = pb_tracker.constraints.new(type='LIMIT_LOCATION')
        con.use_min_x = True; con.use_max_x = True
        con.use_min_y = True; con.use_max_y = True
        con.min_x = -0.020 * scale; con.max_x = 0.020 * scale
        con.min_y = -0.015 * scale; con.max_y = 0.015 * scale
        con.owner_space = 'LOCAL'
        con.use_transform_limit = True

    # Mouth limits
    pb_mouth = pbones.get("Mouth")
    if pb_mouth:
        pb_mouth.lock_location = (False, False, True)
        pb_mouth.lock_rotation = (True, True, True)
        for c in list(pb_mouth.constraints):
            if c.type in {'LIMIT_LOCATION', 'LIMIT_SCALE'}:
                pb_mouth.constraints.remove(c)
        con = pb_mouth.constraints.new(type='LIMIT_LOCATION')
        con.use_min_x = True; con.use_max_x = True
        con.use_min_y = True; con.use_max_y = True
        con.min_x = -0.015 * scale; con.max_x = 0.015 * scale
        con.min_y = -0.020 * scale; con.max_y = 0.010 * scale
        con.owner_space = 'LOCAL'
        con.use_transform_limit = True

    # Eyebrows bracket limits
    pb_brows = pbones.get("Eyebrows")
    if pb_brows:
        pb_brows.lock_location = (True, False, True)
        pb_brows.lock_rotation = (True, True, False)
        pb_brows.lock_scale = (True, True, True)
        pb_brows.rotation_mode = 'XYZ'
        for c in list(pb_brows.constraints):
            if c.type in {'LIMIT_LOCATION', 'LIMIT_ROTATION'}:
                pb_brows.constraints.remove(c)
        con_l = pb_brows.constraints.new(type='LIMIT_LOCATION')
        con_l.use_min_y = True; con_l.use_max_y = True
        con_l.min_y = -0.010 * scale; con_l.max_y = 0.010 * scale
        con_l.owner_space = 'LOCAL'; con_l.use_transform_limit = True
        con_r = pb_brows.constraints.new(type='LIMIT_ROTATION')
        con_r.use_limit_z = True
        con_r.min_z = -math.radians(10); con_r.max_z = math.radians(10)
        con_r.owner_space = 'LOCAL'; con_r.use_transform_limit = True

    # 9. Setup Drivers and Bone Constraints
    setup_face_panel_drivers(rig_obj, char_mesh, scale=scale)
    setup_facial_bone_constraints(rig_obj, scale=scale)

    # 10. Theme Colors & Bone Collection
    theme_bones = {
        "THEME01": ["MouthPanel", "Mouth", "Eyebrows"] + b_names,
        "THEME09": ["EyeScale", "Eye.L", "Eye.R"] + fan_names_L + fan_names_R,
        "THEME03": ["Mouth.L", "Mouth.R"] + mouth_expressions,
    }
    for theme_name, b_list in theme_bones.items():
        for bn in b_list:
            pb = pbones.get(bn)
            if pb and hasattr(pb, "color"):
                pb.color.palette = theme_name

    # Add to FacePanel bone collection and make visible
    if hasattr(rig_obj.data, "collections"):
        fp_col = rig_obj.data.collections.get("FacePanel") or rig_obj.data.collections.new("FacePanel")
        all_fp_bones = list(shape_map.keys()) + all_triangles + ["FacePanelRoot", "FacePanel"]
        for bn in all_fp_bones:
            b = rig_obj.data.bones.get(bn)
            if b:
                fp_col.assign(b)
        fp_col.is_visible = True

    rig_obj.show_in_front = True
    rig_obj["face_panel_created"] = True
    bpy.ops.object.mode_set(mode='OBJECT')

    return True

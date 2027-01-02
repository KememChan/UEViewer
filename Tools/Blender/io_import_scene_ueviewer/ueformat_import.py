# -*- coding: utf-8 -*-
"""Native .uemodel (UEFormat v10) importer for the UEViewer Blender add-on.

Builds Blender mesh objects (LOD0), UV sets, vertex colors, materials, shape
keys/morph targets, and optional armature/vertex-group skinning using the pure
Python ueformat_reader module.

Coordinate handling matches the io_scene_ueformat / WuWa add-on importer:
Unreal (X forward, Y right, Z up) is mirrored to (X, -Y, Z) with scale
applied. UV V is flipped for Blender image coordinates by default
(flip_v=True).
"""

import os

import math as _math

import bpy

try:
    from . import material_builder
    from . import ueformat_reader
except ImportError:
    import material_builder
    import ueformat_reader


# WuWa model naming/settings, matching Blender-WuWa-Character-Setup's
# Import Model step (which drives the UEFormat add-on with
# import_collision=False, import_morph_targets=True, import_sockets=True,
# import_virtual_bones=False, reorient_bones=True, bone_length=4.0 and
# the UEFormat default scale 0.01, then renames the mesh to the
# character name and the armature to <Character>_Skeleton).
_MODEL_PREFIXES = ("R2T1", "NHT1", "NH_", "MB1", "ML1", "NA0", "NM0")


def get_model_prefix(name):
    if not name:
        return None
    base = name[:-9] if name.endswith("_Skeleton") else name
    for prefix in _MODEL_PREFIXES:
        if base.startswith(prefix):
            return prefix
    return None


def extract_character_name(name):
    import re

    if not name:
        return name
    base = name
    for suffix in ("_Skeleton", "_Armature"):
        if base.endswith(suffix):
            base = base[:-len(suffix)]
            break
    patterns = (
        r"R2T1(.+?)Md\d+(?:_LOD\d+)?$",
        r"MB1(.+?)Md\d+(?:_\w+)?(?:_LOD\d+)?$",
        r"ML1(.+?)Md\d+(?:_\w+)?(?:_LOD\d+)?$",
        r"((?:NA0|NM0).+?)_LOD\d+",
        r"NHT1(.+?)_LOD\d+",
        r"NH_(.+?)_LOD\d+",
    )
    for pattern in patterns:
        match = re.search(pattern, base)
        if match:
            return match.group(1).title()
    return base


def _apply_wuwa_import_layout(context, mesh_obj, arm_obj, base_name):
    """Rename/move a WuWa import like the reference workflow.

    Mesh -> <Character>, armature -> <Character>_Skeleton with a
    ww_model_prefix property, both moved into a <Character> collection,
    armature selected and active for the Rigify step.
    """
    prefix = get_model_prefix(base_name)
    if not prefix:
        return
    character = extract_character_name(base_name)
    # Material setup runs before this rename and may already have
    # created an outline shell recorded against the original model
    # name; retarget it or the outline toggle can no longer find it.
    outline_shells = []
    try:
        for candidate in list(bpy.data.objects):
            if candidate is mesh_obj or candidate is arm_obj:
                continue
            if candidate.get("ueviewer_wuwa_outline") and \
                    candidate.get("ueviewer_wuwa_outline_source") == base_name:
                outline_shells.append(candidate)
    except Exception:
        outline_shells = []
    try:
        if mesh_obj is not None:
            mesh_obj.name = character
            if mesh_obj.data:
                mesh_obj.data.name = character
        if arm_obj is not None:
            arm_obj["ww_model_prefix"] = prefix
            arm_obj.name = character + "_Skeleton"
            if arm_obj.data:
                arm_obj.data.name = character + "_Skeleton"
    except Exception:
        pass
    try:
        collection = bpy.data.collections.get(character)
        if collection is None:
            collection = bpy.data.collections.new(character)
            context.scene.collection.children.link(collection)
            collection.color_tag = "COLOR_01"
        for shell in outline_shells:
            try:
                shell["ueviewer_wuwa_outline_source"] = character
                shell.name = character + "_WUWA_Outline"
            except Exception:
                pass
        for obj in (mesh_obj, arm_obj, *outline_shells):
            if obj is None:
                continue
            if obj.name not in collection.objects:
                collection.objects.link(obj)
            for col in list(obj.users_collection):
                if col != collection:
                    col.objects.unlink(obj)
        layer_col = context.view_layer.layer_collection.children.get(character)
        if layer_col is not None:
            context.view_layer.active_layer_collection = layer_col
    except Exception:
        pass
    try:
        for obj in list(context.selected_objects):
            obj.select_set(False)
        if arm_obj is not None:
            arm_obj.select_set(True)
            context.view_layer.objects.active = arm_obj
    except Exception:
        pass

def _convert_position(pos, scale):
    """UE (x,y,z) -> UEFormat/WuWa Blender space (x,-y,z) * scale."""
    x = float(pos[0]) * scale
    y = float(pos[1]) * scale
    z = float(pos[2]) * scale
    return (x, -y, z)


def _convert_vector(vec, scale=1.0):
    x = float(vec[0]) * scale
    y = float(vec[1]) * scale
    z = float(vec[2]) * scale
    return (x, -y, z)


def _link_object(context, obj):
    collection = getattr(context, "collection", None)
    if collection is None:
        scene = getattr(context, "scene", None) or getattr(bpy.context, "scene", None)
        collection = getattr(scene, "collection", None) if scene else None
    if collection is None:
        collection = bpy.context.scene.collection
    collection.objects.link(obj)


def _apply_uvs(mesh, uv_sets, flip_v=True):
    if not uv_sets:
        return
    loops = mesh.loops
    loop_vertex_indices = [lp.vertex_index for lp in loops]
    loop_count = len(loop_vertex_indices)
    created = []
    for set_index, entry in enumerate(uv_sets):
        if isinstance(entry, (list, tuple)) and len(entry) == 2:
            uv_name, uv_values = entry
        else:
            uv_name, uv_values = ("UV%d" % set_index), entry
        name = uv_name or ("UV%d" % set_index)
        layer = mesh.uv_layers.new(name=name)
        uv_source = list(uv_values or [])
        flat = [0.0] * (loop_count * 2)
        for loop_index, vertex_index in enumerate(loop_vertex_indices):
            if 0 <= vertex_index < len(uv_source):
                u, v = uv_source[vertex_index]
                if flip_v:
                    v = 1.0 - v
                flat[loop_index * 2] = float(u)
                flat[loop_index * 2 + 1] = float(v)
        try:
            layer.data.foreach_set("uv", flat)
        except Exception:
            for loop_index in range(loop_count):
                try:
                    layer.data[loop_index].uv = (
                        flat[loop_index * 2], flat[loop_index * 2 + 1]
                    )
                except Exception:
                    pass
        created.append(layer)
    if created:
        try:
            mesh.uv_layers.active = created[0]
            mesh.uv_layers[0].active_render = True
        except Exception:
            try:
                mesh.uv_layers.active_index = 0
            except Exception:
                pass


def _apply_vertex_colors(mesh, colors):
    if not colors or not hasattr(mesh, "color_attributes"):
        return
    vertex_count = len(mesh.vertices)
    for index, entry in enumerate(colors):
        try:
            channel_name, values = entry
        except Exception:
            continue
        values = list(values or [])
        name = channel_name or ("COL%d" % index)
        flat = [0.0] * (vertex_count * 4)
        for vi in range(vertex_count):
            if vi < len(values):
                rgba = values[vi]
                if len(rgba) >= 4:
                    flat[vi * 4:vi * 4 + 4] = [
                        max(0.0, min(1.0, float(rgba[0]) / 255.0)),
                        max(0.0, min(1.0, float(rgba[1]) / 255.0)),
                        max(0.0, min(1.0, float(rgba[2]) / 255.0)),
                        max(0.0, min(1.0, float(rgba[3]) / 255.0)),
                    ]
        attr = None
        try:
            attr = mesh.color_attributes.new(name=name, type="FLOAT_COLOR", domain="POINT")
            attr.data.foreach_set("color", flat)
        except Exception:
            try:
                if attr is not None:
                    mesh.color_attributes.remove(attr)
            except Exception:
                pass
            try:
                loop_indices = [lp.vertex_index for lp in mesh.loops]
                loop_flat = []
                for vi in loop_indices:
                    base = vi * 4
                    loop_flat.extend(flat[base:base + 4])
                attr = mesh.color_attributes.new(name=name, type="FLOAT_COLOR", domain="CORNER")
                attr.data.foreach_set("color", loop_flat)
            except Exception:
                pass
        if attr is not None:
            try:
                mesh.color_attributes.active_color = attr
            except Exception:
                pass


def _apply_custom_normals(mesh, normals, scale):
    if not normals or len(normals) != len(mesh.vertices):
        return
    converted = []
    for entry in normals:
        if len(entry) >= 4:
            nx, ny, nz = entry[1], entry[2], entry[3]
        else:
            nx, ny, nz = entry[0], entry[1], entry[2]
        vec = _convert_vector((nx, ny, nz), 1.0)
        length = (vec[0] * vec[0] + vec[1] * vec[1] + vec[2] * vec[2]) ** 0.5
        if length > 1e-8:
            vec = (vec[0] / length, vec[1] / length, vec[2] / length)
        else:
            vec = (0.0, 0.0, 1.0)
        converted.append(vec)
    try:
        if hasattr(mesh, "create_normals_split"):
            try:
                mesh.create_normals_split()
            except Exception:
                pass
        mesh.normals_split_custom_set_from_vertices(converted)
        return
    except Exception:
        pass
    try:
        loop_normals = []
        for lp in mesh.loops:
            loop_normals.append(converted[lp.vertex_index])
        mesh.normals_split_custom_set(loop_normals)
    except Exception:
        pass


def _apply_morph_targets(mesh, mesh_obj, morph_targets, base_vertices, vertex_lookup_vertices, scale):
    if not morph_targets:
        return
    try:
        mesh_obj.shape_key_add(name="Basis", from_mix=False)
    except Exception:
        try:
            mesh.shape_key_add(name="Basis", from_mix=False)
        except Exception:
            return
    for index, morph in enumerate(morph_targets):
        name = morph.get("name") or ("Morph_%d" % index)
        try:
            key = mesh_obj.shape_key_add(name=name, from_mix=False)
        except Exception:
            try:
                key = mesh.shape_key_add(name=name, from_mix=False)
            except Exception:
                continue
        try:
            key.value = 0.0
        except Exception:
            pass
        for entry in morph.get("vertices") or []:
            try:
                pos_delta, _normal_delta, vertex_index = entry
            except Exception:
                continue
            vi = int(vertex_index)
            if vi < 0 or vi >= len(base_vertices):
                continue
            try:
                delta = _convert_position(pos_delta, scale)
                base = base_vertices[vi]
                key.data[vi].co = (
                    base[0] + delta[0],
                    base[1] + delta[1],
                    base[2] + delta[2],
                )
            except Exception:
                continue


def _as_int(value, default=-1):
    try:
        return int(value)
    except Exception:
        return default


def _ue_position_to_ueformat(pos, scale):
    """UE (x, y, z) -> UEFormat/WuWa Blender space (x, -y, z) * scale."""
    return _convert_position(pos, scale)


def _ue_quaternion_to_ueformat(rot):
    """Mirror a UE (x, y, z, w) rotation into UEFormat's Blender space."""
    from mathutils import Quaternion

    if not rot or len(rot) < 4:
        return Quaternion((1.0, 0.0, 0.0, 0.0))
    return Quaternion(
        (
            -float(rot[3]),
            float(rot[0]),
            -float(rot[1]),
            float(rot[2]),
        )
    )


def _make_axis_vector(vec):
    from mathutils import Vector

    out = [0.0, 0.0, 0.0]
    x, y, z = float(vec[0]), float(vec[1]), float(vec[2])
    if abs(x) > abs(y):
        if abs(x) > abs(z):
            out[0] = 1.0 if x >= 0 else -1.0
        else:
            out[2] = 1.0 if z >= 0 else -1.0
    elif abs(y) > abs(z):
        out[1] = 1.0 if y >= 0 else -1.0
    else:
        out[2] = 1.0 if z >= 0 else -1.0
    return Vector(out)


def _find_edit_bone(edit_bones, name):
    if not name:
        return None
    try:
        found = edit_bones.get(name)
    except Exception:
        found = None
    if found is not None:
        return found
    lowered = str(name).lower()
    for edit_bone in edit_bones:
        if (getattr(edit_bone, "name", "") or "").lower() == lowered:
            return edit_bone
    return None


def _reorient_bones(armature_data, bone_length, allowed_reorient_children=None):
    """Match io_scene_ueformat's reorient_bones() bone layout pass."""
    from mathutils import Quaternion, Vector

    edit_bones = armature_data.edit_bones
    for bone in edit_bones:
        if bone.get("is_socket"):
            continue
        children = [child for child in bone.children if not child.get("is_socket")]
        if not children and bone.parent is None:
            continue

        target_length = bone_length
        if not children:
            parent_direction = bone.parent.get("reorient_direction") if bone.parent else None
            if parent_direction is None:
                continue
            new_rot = Vector(parent_direction)
            new_rot.rotate(Quaternion(bone["orig_quat"]).conjugated())
            target_rotation = _make_axis_vector(new_rot)
        else:
            avg_child_pos = Vector((0.0, 0.0, 0.0))
            avg_child_length = 0.0
            allowed_children = None
            if allowed_reorient_children is not None:
                allowed_children = allowed_reorient_children.get(bone.name)
            for child in children:
                if allowed_children is not None and child.name not in allowed_children:
                    continue
                pos = Vector(child["orig_loc"])
                avg_child_pos += pos
                avg_child_length += pos.length
            avg_child_pos /= len(children)
            avg_child_length /= len(children)
            target_rotation = _make_axis_vector(avg_child_pos)
            bone["reorient_direction"] = target_rotation
            target_length = avg_child_length

        post_quat = Vector((0.0, 1.0, 0.0)).rotation_difference(target_rotation)
        bone.matrix @= post_quat.to_matrix().to_4x4()
        bone.length = max(0.01, target_length)
        post_quat.rotate(Quaternion(bone["orig_quat"]).conjugated())
        bone["post_quat"] = post_quat


def _build_armature(
    context,
    skeleton,
    name,
    scale,
    reorient_bones=True,
    bone_length=4.0,
    import_sockets=True,
):
    """Build the skeleton exactly like io_scene_ueformat / the WuWa add-on.

    The mesh, bones, sockets and reorientation all use UEFormat's (x, -y, z)
    Blender space so negative-scale bones, parent/child edit propagation and
    Rigify's rest-bone assumptions match the reference importer.
    """
    bones = (skeleton or {}).get("bones") or []
    sockets = (skeleton or {}).get("sockets") or []
    if not bones and not (import_sockets and sockets):
        return None, []
    try:
        bone_length = float(bone_length)
    except Exception:
        bone_length = 4.0
    if bone_length <= 0.0:
        bone_length = 4.0
    scaled_bone_length = bone_length * scale

    arm_data = bpy.data.armatures.new(name + "_Armature")
    arm_obj = bpy.data.objects.new(name + "_Armature", arm_data)
    _link_object(context, arm_obj)
    try:
        arm_data.display_type = "STICK"
    except Exception:
        pass
    try:
        arm_obj.show_in_front = True
    except Exception:
        pass

    previous_active = (
        context.view_layer.objects.active if hasattr(context, "view_layer") else None
    )
    try:
        active_obj = context.view_layer.objects.active
        if active_obj and getattr(active_obj, "mode", "OBJECT") != "OBJECT":
            bpy.ops.object.mode_set(mode="OBJECT")
        for obj in list(getattr(context, "selected_objects", None) or []):
            try:
                obj.select_set(False)
            except Exception:
                pass
        arm_obj.select_set(True)
        context.view_layer.objects.active = arm_obj
    except Exception:
        pass

    try:
        from mathutils import Matrix, Quaternion, Vector

        has_math = True
    except Exception:
        Matrix = Quaternion = Vector = None
        has_math = False

    created = []
    bone_names = []
    edit_bones = arm_data.edit_bones

    if not has_math:
        # Minimal fallback used by the non-Blender test stub.
        try:
            bpy.ops.object.mode_set(mode="EDIT")
        except Exception:
            pass
        for index, bone in enumerate(bones):
            raw_name = bone.get("name") or ("Bone_%d" % index)
            try:
                eb = edit_bones.new(raw_name)
            except Exception:
                eb = None
            if eb is None:
                bone_names.append(raw_name)
                created.append(None)
                continue
            try:
                eb.name = raw_name
            except Exception:
                pass
            bone_names.append(getattr(eb, "name", raw_name))
            created.append(eb)
            head = _convert_position(bone.get("position") or (0.0, 0.0, 0.0), scale)
            try:
                eb.head = head
                eb.tail = (head[0], head[1], head[2] + scaled_bone_length)
            except Exception:
                pass
        for index, bone in enumerate(bones):
            eb = created[index]
            if eb is None:
                continue
            parent_index = _as_int(bone.get("parent_index"), -1)
            if 0 <= parent_index < len(created) and parent_index != index:
                parent_eb = created[parent_index]
                if parent_eb is not None:
                    try:
                        eb.parent = parent_eb
                    except Exception:
                        pass
        try:
            bpy.ops.object.mode_set(mode="OBJECT")
        except Exception:
            pass
        try:
            context.view_layer.objects.active = previous_active
        except Exception:
            pass
        return arm_obj, bone_names

    try:
        bpy.ops.object.mode_set(mode="EDIT")
    except Exception:
        pass

    for index, bone in enumerate(bones):
        raw_name = bone.get("name") or ("Bone_%d" % index)
        try:
            eb = edit_bones.new(raw_name)
        except Exception:
            eb = None
        if eb is None:
            bone_names.append(raw_name)
            created.append(None)
            continue
        try:
            eb.name = raw_name
        except Exception:
            pass
        bone_names.append(getattr(eb, "name", raw_name))
        created.append(eb)

        bone_pos = Vector(
            _ue_position_to_ueformat(bone.get("position") or (0.0, 0.0, 0.0), scale)
        )
        bone_rot = _ue_quaternion_to_ueformat(bone.get("rotation"))
        try:
            raw_scale = bone.get("scale") or (1.0, 1.0, 1.0)
            bone_scale = Vector(
                (float(raw_scale[0]), float(raw_scale[1]), float(raw_scale[2]))
            )
        except Exception:
            bone_scale = Vector((1.0, 1.0, 1.0))
        try:
            eb["orig_loc"] = bone_pos
            eb["orig_quat"] = bone_rot.conjugated()
        except Exception:
            pass
        try:
            eb.length = scaled_bone_length
        except Exception:
            pass

        local_matrix = Matrix.LocRotScale(bone_pos, bone_rot, bone_scale)
        parent_index = _as_int(bone.get("parent_index"), -1)
        if (
            0 <= parent_index < len(created)
            and parent_index != index
            and created[parent_index] is not None
        ):
            parent_eb = created[parent_index]
            try:
                eb.parent = parent_eb
            except Exception:
                pass
            try:
                world_matrix = parent_eb.matrix @ local_matrix
            except Exception:
                world_matrix = local_matrix
        else:
            world_matrix = local_matrix
        try:
            eb.matrix = world_matrix
        except Exception:
            try:
                eb.head = bone_pos
                eb.tail = bone_pos + Vector((0.0, 1.0, 0.0)) * scaled_bone_length
            except Exception:
                pass
        if not reorient_bones:
            try:
                eb["post_quat"] = bone_rot
            except Exception:
                pass

    try:
        bpy.ops.object.mode_set(mode="OBJECT")
    except Exception:
        pass

    if import_sockets and sockets:
        try:
            bpy.ops.object.mode_set(mode="EDIT")
        except Exception:
            pass
        edit_bones = arm_data.edit_bones
        socket_collection = None
        try:
            collections = getattr(arm_data, "collections", None)
            if collections is not None:
                socket_collection = collections.new("Sockets")
        except Exception:
            socket_collection = None
        for socket_index, socket in enumerate(sockets):
            raw_name = socket.get("name") or ("Socket_%d" % socket_index)
            # Some exports (Silver Palace) carry uninitialized socket
            # transforms with astronomical offsets; a socket bone out
            # there blows up armature bounds and viewport framing.
            _pos = socket.get("position") or (0.0, 0.0, 0.0)
            try:
                _bad = any(
                    (not _math.isfinite(float(c))) or abs(float(c)) > 300.0
                    for c in _pos)
            except Exception:
                _bad = True
            if _bad:
                print(f"[UEViewer] Skipping socket {raw_name} with "
                      f"implausible offset {_pos}")
                continue
            try:
                socket_bone = edit_bones.new(raw_name)
            except Exception:
                socket_bone = None
            if socket_bone is None:
                continue
            try:
                socket_bone.name = raw_name
            except Exception:
                pass
            if socket_collection is not None:
                try:
                    socket_collection.assign(socket_bone)
                except Exception:
                    pass
            try:
                socket_bone["is_socket"] = True
            except Exception:
                pass
            parent_name = (
                socket.get("bone") or socket.get("parent_name") or ""
            )
            parent_bone = _find_edit_bone(edit_bones, parent_name)
            if parent_bone is None:
                continue
            try:
                socket_bone.parent = parent_bone
            except Exception:
                pass
            try:
                socket_bone.use_connect = False
            except Exception:
                pass
            try:
                socket_bone.length = scaled_bone_length
            except Exception:
                pass
            socket_pos = Vector(
                _ue_position_to_ueformat(
                    socket.get("position") or (0.0, 0.0, 0.0), scale
                )
            )
            socket_rot = _ue_quaternion_to_ueformat(socket.get("rotation"))
            try:
                socket_bone.matrix = (
                    parent_bone.matrix
                    @ Matrix.Translation(socket_pos)
                    @ socket_rot.to_matrix().to_4x4()
                )
            except Exception:
                pass
        try:
            bpy.ops.object.mode_set(mode="OBJECT")
        except Exception:
            pass

    if bones and reorient_bones:
        try:
            bpy.ops.object.mode_set(mode="EDIT")
            _reorient_bones(arm_data, scaled_bone_length)
        except Exception:
            pass
        try:
            bpy.ops.object.mode_set(mode="OBJECT")
        except Exception:
            pass

    try:
        context.view_layer.objects.active = previous_active
    except Exception:
        pass
    return arm_obj, bone_names


def _apply_bone_colors(mesh_obj, arm_obj, skeleton):
    """Match UEFormat's weighted/leaf/socket pose-bone palette."""
    weighted_groups = set()
    try:
        for vertex in mesh_obj.data.vertices:
            for group in getattr(vertex, "groups", ()) or ():
                if group.weight > 0.0:
                    weighted_groups.add(group.group)
    except Exception:
        weighted_groups = set()
    try:
        for pose_bone in arm_obj.pose.bones:
            vertex_group = mesh_obj.vertex_groups.get(pose_bone.name)
            if vertex_group is None or vertex_group.index not in weighted_groups:
                pose_bone.color.palette = "THEME14"
                continue
            if not pose_bone.children:
                pose_bone.color.palette = "THEME03"
        for socket in (skeleton or {}).get("sockets") or []:
            pose_bone = arm_obj.pose.bones.get(socket.get("name") or "")
            if pose_bone is not None:
                pose_bone.color.palette = "THEME05"
    except Exception:
        pass


def _bind_weights(mesh_obj, arm_obj, skeleton, weights, bone_names):
    if arm_obj is None:
        return
    bones = (skeleton or {}).get("bones") or []
    groups = {}
    for entry in weights or []:
        try:
            bone_index, vertex_index, weight = entry
            bi = int(bone_index)
            vi = int(vertex_index)
            w = float(weight)
        except Exception:
            continue
        if bi < 0 or bi >= len(bones):
            continue
        name = bone_names[bi] if bi < len(bone_names) else None
        if not name:
            continue
        if name not in groups:
            try:
                groups[name] = mesh_obj.vertex_groups.new(name=name)
            except Exception:
                groups[name] = mesh_obj.vertex_groups.get(name)
        vg = groups.get(name)
        if vg is None:
            continue
        try:
            vg.add([vi], w, "ADD")
        except Exception:
            continue
    try:
        mesh_obj.parent = arm_obj
        mesh_obj.matrix_parent_inverse = arm_obj.matrix_world.inverted()
    except Exception:
        pass
    try:
        mod = mesh_obj.modifiers.new(name="Armature", type="ARMATURE")
        mod.object = arm_obj
    except Exception:
        pass
    _apply_bone_colors(mesh_obj, arm_obj, skeleton)


def _setup_materials(mesh_obj, filepath, options, search_dirs, custom_dir):
    if options is None:
        options = material_builder.MaterialOptions()
    if search_dirs is None:
        search_dirs = material_builder.collect_search_directories(filepath, custom_dir=custom_dir)
    if getattr(mesh_obj.data, "uv_layers", None):
        try:
            mesh_obj.data.uv_layers[0].active = True
            mesh_obj.data.uv_layers[0].active_render = True
        except Exception:
            pass
    try:
        material_builder.setup_material_for_object(mesh_obj, search_dirs, options)
    except Exception as exc:
        print(f"[UEViewer] Material setup failed for {mesh_obj.name}: {exc}")
    return search_dirs


def import_uemodel_file(
    context,
    filepath,
    scale=0.01,
    auto_setup_materials=True,
    options=None,
    search_dirs=None,
    custom_dir=None,
    flip_v=True,
    coordinate_mode="ue_to_blender",
    reorient_bones=True,
    bone_length=4.0,
    import_sockets=True,
):
    """Import a UEFormat v9/v10 .uemodel file into Blender and set up materials.

    Returns (new_objs, mesh_objs, armature_obj) matching import_psk_with_external_addon.
    """
    if not os.path.isfile(filepath):
        raise FileNotFoundError("File not found: %s" % filepath)
    model = ueformat_reader.read_uemodel(filepath)
    lods = model.get("lods") or []
    if not lods:
        raise ValueError("UEModel contains no LODs: %s" % filepath)
    lod = lods[0]
    base_name = model.get("name") or os.path.splitext(os.path.basename(filepath))[0]
    try:
        scale = float(scale)
    except (TypeError, ValueError):
        scale = 0.01
    if get_model_prefix(base_name) or get_model_prefix(
            os.path.splitext(os.path.basename(filepath))[0]):
        # Reference WuWa import settings, regardless of add-on prefs:
        # UEFormat default scale, morph targets and sockets on,
        # virtual bones and collision off (never imported here),
        # reoriented bones with length 4.0.
        scale = 0.01
        reorient_bones = True
        bone_length = 4.0
        import_sockets = True

    created_objects = []
    created_meshes = []
    created_armatures = []
    mesh_obj = None
    arm_obj = None
    try:
        vertices = [
            _convert_position(v, scale) for v in (lod.get("vertices") or [])
        ]
        indices = list(lod.get("indices") or [])
        if len(indices) % 3 != 0:
            raise ValueError("UEModel index buffer length is not a multiple of 3")

        sections = lod.get("materials") or []
        # Map original triangle indices to material slots before filtering
        # degenerate triangles so face -> material links stay correct.
        slot_by_triangle = {}
        for slot_index, section in enumerate(sections):
            try:
                _mat_name, _mat_path, first_index, num_faces = section
            except Exception:
                first_index, num_faces = 0, 0
            start_tri = max(0, int(first_index) // 3)
            end_tri = start_tri + max(0, int(num_faces))
            for tri_index in range(start_tri, end_tri):
                slot_by_triangle[tri_index] = slot_index

        faces = []
        face_material_indices = []
        for offset in range(0, len(indices), 3):
            tri_index = offset // 3
            a, b, c = int(indices[offset]), int(indices[offset + 1]), int(indices[offset + 2])
            if a < 0 or b < 0 or c < 0 or a >= len(vertices) or b >= len(vertices) or c >= len(vertices):
                raise ValueError("UEModel contains an out-of-range triangle index")
            if a == b or b == c or a == c:
                continue
            # Keep the source index order, matching io_scene_ueformat/WuWa.
            faces.append((a, b, c))
            face_material_indices.append(slot_by_triangle.get(tri_index, 0))

        mesh = bpy.data.meshes.new(base_name + "_Mesh")
        created_meshes.append(mesh)
        mesh.from_pydata(vertices, [], faces)

        # Material slots and face assignments.
        if sections:
            for slot_index, section in enumerate(sections):
                try:
                    mat_name, mat_path, _first_index, _num_faces = section
                except Exception:
                    mat_name, mat_path = ("MaterialSlot_%d" % slot_index, "")
                mat_name = mat_name or ("MaterialSlot_%d" % slot_index)
                mat = bpy.data.materials.get(mat_name)
                if mat is None:
                    mat = bpy.data.materials.new(mat_name)
                try:
                    mat["ueviewer_material_path"] = mat_path or ""
                except Exception:
                    pass
                mesh.materials.append(mat)
        elif faces:
            mat = bpy.data.materials.get(base_name + "_Material")
            if mat is None:
                mat = bpy.data.materials.new(base_name + "_Material")
            mesh.materials.append(mat)
        if faces:
            try:
                mesh.polygons.foreach_set("material_index", face_material_indices)
            except Exception:
                pass

        try:
            mesh.update()
        except Exception:
            pass
        _apply_custom_normals(mesh, lod.get("normals"), scale)
        _apply_uvs(mesh, lod.get("uv_sets"), flip_v=flip_v)
        _apply_vertex_colors(mesh, lod.get("colors"))
        try:
            mesh.update()
        except Exception:
            pass

        mesh_obj = bpy.data.objects.new(base_name, mesh)
        created_objects.append(mesh_obj)
        _link_object(context, mesh_obj)
        try:
            mesh_obj["ueviewer_uemodel_path"] = model.get("path") or ""
            mesh_obj["ueviewer_source_file"] = filepath
        except Exception:
            pass

        _apply_morph_targets(
            mesh, mesh_obj, lod.get("morph_targets"), vertices, None, scale
        )

        skeleton = model.get("skeleton")
        bone_names = []
        if skeleton and (
            skeleton.get("bones")
            or (import_sockets and skeleton.get("sockets"))
        ):
            arm_obj, bone_names = _build_armature(
                context,
                skeleton,
                base_name,
                scale,
                reorient_bones=reorient_bones,
                bone_length=bone_length,
                import_sockets=import_sockets,
            )
            if arm_obj is not None:
                created_objects.append(arm_obj)
                created_armatures.append(arm_obj)

        if arm_obj is not None:
            _bind_weights(mesh_obj, arm_obj, skeleton, lod.get("weights") or [], bone_names)

        new_objs = []
        for obj in created_objects:
            if obj not in new_objs:
                new_objs.append(obj)
        mesh_objs = [mesh_obj]

        if auto_setup_materials:
            _setup_materials(mesh_obj, filepath, options, search_dirs, custom_dir)

        _apply_wuwa_import_layout(context, mesh_obj, arm_obj, base_name)

        return new_objs, mesh_objs, arm_obj
    except Exception:
        # Clean up partially created datablocks before re-raising.
        for obj in reversed(created_objects):
            try:
                bpy.data.objects.remove(obj, do_unlink=True)
            except Exception:
                pass
        for arm in created_armatures:
            try:
                if arm.data is not None and arm.data.users == 0:
                    bpy.data.armatures.remove(arm.data)
            except Exception:
                pass
        for mesh in created_meshes:
            try:
                if mesh.users == 0:
                    bpy.data.meshes.remove(mesh)
            except Exception:
                pass
        raise

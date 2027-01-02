# -*- coding: utf-8 -*-
"""
Blender Operators for UEViewer Importer & Material Setup
Integrates with the official community Unreal PSK/PSA add-on (io_scene_psk_psa)
to import geometry and skeletons, then automatically sets up UEViewer model viewer
textures, .mat metadata, BC5 normal Z-reconstruction, and DirectX normal flip.
"""

import json
import os
import math
import bpy
from bpy.props import StringProperty, BoolProperty, EnumProperty, FloatProperty, IntProperty, CollectionProperty
from bpy_extras.io_utils import ImportHelper

from . import material_builder
from . import rig_builder


def get_psk_addon_status():
    """
    Checks if the external io_scene_psk_psa add-on is installed and available.
    Returns tuple: (is_available, is_installed, module_name)
    """
    import addon_utils
    found_mod = None
    is_installed = False

    for mod in addon_utils.modules():
        name = mod.__name__
        if "io_scene_psk_psa" in name:
            is_installed = True
            found_mod = name
            break

    if not is_installed:
        return False, False, None

    is_enabled = found_mod in bpy.context.preferences.addons
    has_operator = hasattr(bpy.ops, "psk") and hasattr(bpy.ops.psk, "import_file")

    is_available = is_enabled and has_operator
    return is_available, is_installed, found_mod


def ensure_psk_importer_enabled():
    """Attempts to auto-enable io_scene_psk_psa if installed but disabled."""
    is_avail, is_inst, mod_name = get_psk_addon_status()
    if is_avail:
        return True
    if is_inst and mod_name:
        import addon_utils
        try:
            addon_utils.enable(mod_name, default_set=True)
            return hasattr(bpy.ops, "psk") and hasattr(bpy.ops.psk, "import_file")
        except Exception as e:
            print(f"[UEViewer] Could not enable {mod_name}: {e}")
    return False


def get_psk_psa_modules():
    """
    Finds and imports the underlying io_scene_psk_psa modules directly.
    Works seamlessly across Blender 4.2 LTS (internal reader modules)
    and Blender 5.x / Python 3.13 (external psk_psa_py wheel package).
    Returns (psk_reader, psk_importer, psa_reader, psa_importer, psa_config).
    """
    import addon_utils
    import importlib
    for mod in addon_utils.modules():
        if "io_scene_psk_psa" in mod.__name__:
            base = mod.__name__
            psk_importer = None
            psa_importer = None
            psk_reader = None
            psa_reader = None
            psa_config = None

            # Importers
            try:
                psk_importer = importlib.import_module(base + ".psk.importer")
            except Exception:
                pass
            try:
                psa_importer = importlib.import_module(base + ".psa.importer")
            except Exception:
                pass

            # Readers: check external psk_psa_py first (Blender 5.x+), fallback to internal (Blender 4.2)
            try:
                psa_reader = importlib.import_module("psk_psa_py.psa.reader")
            except Exception:
                try:
                    psa_reader = importlib.import_module(base + ".psa.reader")
                except Exception:
                    pass

            try:
                psk_reader = importlib.import_module("psk_psa_py.psk.reader")
            except Exception:
                try:
                    psk_reader = importlib.import_module(base + ".psk.reader")
                except Exception:
                    pass

            # PSA Config
            try:
                psa_config = importlib.import_module(base + ".psa.config")
            except Exception:
                pass

            return psk_reader, psk_importer, psa_reader, psa_importer, psa_config
    return None, None, None, None, None


def read_psk_data(reader_mod, filepath):
    """
    Reads PSK data compatible with both Blender 4.2 LTS (read_psk(filepath))
    and Blender 5.x / psk_psa_py (read_psk_from_file(filepath)).
    """
    if hasattr(reader_mod, "read_psk_from_file"):
        return reader_mod.read_psk_from_file(filepath)
    if hasattr(reader_mod, "read_psk"):
        try:
            return reader_mod.read_psk(filepath)
        except (TypeError, AttributeError):
            with open(filepath, "rb") as fp:
                return reader_mod.read_psk(fp)
    raise RuntimeError(f"Cannot read PSK file: no reader function in {reader_mod}")


class PsaReaderContext:
    """
    Context manager for PsaReader that works transparently across Blender 4.2 LTS
    (PsaReader(filepath)) and Blender 5.x / psk_psa_py (PsaReader.from_path(filepath) or BinaryIO).
    """
    def __init__(self, reader_mod, filepath):
        self.mod = reader_mod
        self.filepath = filepath
        self.reader = None
        self.fp = None

    def __enter__(self):
        if hasattr(self.mod.PsaReader, "from_path"):
            self.reader = self.mod.PsaReader.from_path(self.filepath)
        else:
            try:
                self.reader = self.mod.PsaReader(self.filepath)
            except (TypeError, AttributeError):
                self.fp = open(self.filepath, "rb")
                self.reader = self.mod.PsaReader(self.fp)
        if hasattr(self.reader, "__enter__"):
            return self.reader.__enter__()
        return self.reader

    def __exit__(self, exc_type, exc_val, exc_tb):
        if hasattr(self.reader, "__exit__"):
            self.reader.__exit__(exc_type, exc_val, exc_tb)
        if self.fp:
            try:
                self.fp.close()
            except Exception:
                pass


def reset_armature_to_rest_pose(arm_obj, context=None):
    """
    Unbinds any active action / action slot and resets all pose bone transforms
    to default rest pose (T-Pose: location=0, rotation=identity, scale=1).
    Works reliably across Blender 4.2 LTS and 5.x.
    """
    if not arm_obj or arm_obj.type != "ARMATURE":
        return

    if arm_obj.animation_data:
        arm_obj.animation_data.action = None
        if hasattr(arm_obj.animation_data, "action_slot"):
            try:
                arm_obj.animation_data.action_slot = None
            except Exception:
                pass

    if arm_obj.pose and arm_obj.pose.bones:
        for pb in arm_obj.pose.bones:
            pb.location = (0.0, 0.0, 0.0)
            pb.rotation_quaternion = (1.0, 0.0, 0.0, 0.0)
            pb.rotation_euler = (0.0, 0.0, 0.0)
            pb.rotation_axis_angle = (0.0, 0.0, 1.0, 0.0)
            pb.scale = (1.0, 1.0, 1.0)

    if context and hasattr(context, "view_layer"):
        try:
            context.view_layer.update()
        except Exception:
            pass


def bind_action_to_armature(armature_obj, action, context=None):
    """
    Binds an Action to an Armature object so it immediately becomes visible
    and active in the Blender Action Editor / Dope Sheet and 3D Viewport.
    Works seamlessly across Blender 4.2 LTS (legacy actions)
    and Blender 5.x (Animation 2025 / Slotted Actions).
    """
    if not armature_obj or not action:
        return

    # Reset pose bone transforms so unkeyed bones from previous poses cleanly revert to rest
    if armature_obj.pose and armature_obj.pose.bones:
        for pb in armature_obj.pose.bones:
            pb.location = (0.0, 0.0, 0.0)
            pb.rotation_quaternion = (1.0, 0.0, 0.0, 0.0)
            pb.rotation_euler = (0.0, 0.0, 0.0)
            pb.rotation_axis_angle = (0.0, 0.0, 1.0, 0.0)
            pb.scale = (1.0, 1.0, 1.0)

    # Ensure animation_data exists
    if not armature_obj.animation_data:
        armature_obj.animation_data_create()

    anim_data = armature_obj.animation_data
    anim_data.action = action

    # Blender 5.x / Slotted Actions support: ensure matching slot is assigned
    if hasattr(anim_data, "action_slot"):
        if not anim_data.action_slot and hasattr(action, "slots") and action.slots:
            target_slot = None
            for slot in action.slots:
                ident = getattr(slot, "identifier", "") or getattr(slot, "name", "")
                if armature_obj.name in ident:
                    target_slot = slot
                    break
            if not target_slot and len(action.slots) > 0:
                target_slot = action.slots[0]
            if target_slot:
                try:
                    anim_data.action_slot = target_slot
                except Exception:
                    pass

    # Ensure action has fake user so it is never dropped
    action.use_fake_user = True

    # Ensure armature is active so Action Editor displays it
    if context and hasattr(context, "view_layer") and hasattr(context.view_layer, "objects"):
        try:
            context.view_layer.objects.active = armature_obj
            armature_obj.select_set(True)
        except Exception:
            pass

    # Adjust scene timeline playback range to match action
    if context and hasattr(context, "scene") and action.frame_range:
        try:
            context.scene.frame_start = int(action.frame_range[0])
            context.scene.frame_end = int(action.frame_range[1])
            context.scene.frame_current = int(action.frame_range[0])
        except Exception:
            pass

    # Force viewport update so pose immediately reflects keyframes
    if context and hasattr(context, "view_layer"):
        try:
            context.view_layer.update()
        except Exception:
            pass


def get_armature_actions(arm_obj):
    """
    Finds all Actions in the scene that belong to or are compatible with the given armature.
    Works seamlessly across Blender 4.2 LTS (bone fcurves) and Blender 5.x (Slotted Actions).
    """
    actions = []
    if not arm_obj or arm_obj.type != "ARMATURE":
        return actions

    arm_name_low = arm_obj.name.lower()
    bone_names = {b.name.lower() for b in arm_obj.data.bones}

    for act in bpy.data.actions:
        matched = False

        # 0. Check explicit custom pose tag
        if act.get("ueviewer_target_armature") == arm_obj.name:
            actions.append(act)
            continue

        # 1. Blender 5.x Slotted Actions: check if any slot belongs to this armature
        if hasattr(act, "slots") and len(act.slots) > 0:
            for s in act.slots:
                ident = (getattr(s, "identifier", "") or getattr(s, "name", "")).lower()
                if arm_name_low in ident:
                    matched = True
                    break
            if matched:
                actions.append(act)
                continue

        # 2. Blender 4.2 / legacy: inspect fcurves for matching bone names
        if hasattr(act, "fcurves") and len(act.fcurves) > 0:
            for fc in act.fcurves:
                dp = fc.data_path.lower()
                if 'pose.bones["' in dp:
                    try:
                        bname = dp.split('pose.bones["')[1].split('"]')[0]
                        if bname in bone_names:
                            matched = True
                            break
                    except IndexError:
                        pass
            if matched:
                actions.append(act)
                continue

        # 3. If there is only one armature in the scene, include all actions
        scene_arms = [o for o in bpy.data.objects if o.type == "ARMATURE"]
        if len(scene_arms) == 1:
            actions.append(act)

    # Sort actions: custom poses first, then clips alphabetically
    actions.sort(key=lambda a: (0 if a.get("ueviewer_is_pose") else 1, a.name.lower()))
    return actions


class UEVIEWER_OT_open_psk_addon_page(bpy.types.Operator):
    """Open the official Blender Extensions page for the PSK/PSA add-on in your web browser"""
    bl_idname = "ueviewer.open_psk_addon_page"
    bl_label = "Get PSK/PSA Importer Add-on"
    bl_description = "Open https://extensions.blender.org/add-ons/io-scene-psk-psa/ in your web browser"
    bl_options = {"INTERNAL"}

    def execute(self, context):
        import webbrowser
        webbrowser.open("https://extensions.blender.org/add-ons/io-scene-psk-psa/")
        self.report({"INFO"}, "Opened https://extensions.blender.org/add-ons/io-scene-psk-psa/ in browser.")
        return {"FINISHED"}


class UEVIEWER_OT_enable_psk_addon(bpy.types.Operator):
    """Enable the installed io_scene_psk_psa add-on"""
    bl_idname = "ueviewer.enable_psk_addon"
    bl_label = "Enable PSK/PSA Add-on"
    bl_description = "Enable the installed Unreal PSK/PSA importer extension"
    bl_options = {"INTERNAL"}

    def execute(self, context):
        if ensure_psk_importer_enabled():
            self.report({"INFO"}, "Successfully enabled Unreal PSK/PSA add-on!")
            return {"FINISHED"}
        self.report({"ERROR"}, "Could not enable io_scene_psk_psa. Please enable it in Preferences.")
        return {"CANCELLED"}


class UEVIEWER_OT_missing_psk_dialog(bpy.types.Operator):
    """Warning dialog shown when the required io_scene_psk_psa add-on is missing"""
    bl_idname = "ueviewer.missing_psk_dialog"
    bl_label = "Missing Required Add-on: Unreal PSK/PSA"
    bl_options = {"INTERNAL"}

    def invoke(self, context, event):
        return context.window_manager.invoke_props_dialog(self, width=480)

    def draw(self, context):
        layout = self.layout
        is_avail, is_inst, mod_name = get_psk_addon_status()

        box = layout.box()
        box.alert = True
        box.label(text="Unreal PSK/PSA Importer Add-on Required!", icon="ERROR")

        col = layout.column(align=True)
        col.label(text="This feature uses the official community PSK/PSA importer to load meshes,")
        col.label(text="then automatically sets up all textures, materials, and shaders.")
        col.separator()

        if is_inst:
            col.label(text="Status: Add-on is installed, but currently DISABLED.", icon="INFO")
            col.separator()
            col.operator("ueviewer.enable_psk_addon", text="Enable PSK/PSA Add-on Now", icon="CHECKMARK")
        else:
            col.label(text="Status: NOT INSTALLED.", icon="CANCEL")
            col.label(text="Please install it from the Blender Extensions directory:")
            col.separator()
            col.operator("ueviewer.open_psk_addon_page", text="Install from extensions.blender.org", icon="URL")

    def execute(self, context):
        return {"FINISHED"}


def apply_shader_tuning_live(context):
    """
    Real-time shader tuning callback triggered whenever any shader property slider changes.
    Updates the shared normal converter group and all target materials in the 3D viewport live.
    """
    if not context or not hasattr(context, "scene"):
        return
    props = getattr(context.scene, "ueviewer_props", None)
    if not props or not getattr(props, "realtime_shader_tuning", True):
        return

    # 1. Update shared normal converter node group (updates all normals across scene live)
    material_builder.get_or_create_normal_converter_group(
        props.invert_normal_y,
        props.reconstruct_normal_z
    )

    # 2. Determine target materials (selected meshes, or all materials if none selected)
    target_mats = set()
    selected_meshes = [o for o in context.selected_objects if o.type == "MESH"]
    if selected_meshes:
        for obj in selected_meshes:
            for slot in obj.material_slots:
                if slot.material:
                    target_mats.add(slot.material)
    else:
        target_mats = set(bpy.data.materials)

    # 3. Update BSDF sockets on materials
    opts = material_builder.options_from_props(props)
    for mat in target_mats:
        material_builder.update_material_shader_params(mat, opts)



def apply_material_features_live(context=None, props=None):
    """Rebuild addon materials immediately when optional feature checkboxes change."""
    if props is None and context is not None:
        if hasattr(context, "scene"):
            props = getattr(context.scene, "ueviewer_props", None)
        elif hasattr(context, "ueviewer_props"):
            props = context.ueviewer_props
    if not props:
        return
    opts = material_builder.options_from_props(props)
    for mat in bpy.data.materials:
        raw_dirs = mat.get("ueviewer_search_dirs")
        if not raw_dirs:
            continue
        try:
            search_dirs = json.loads(raw_dirs)
        except Exception:
            continue
        if not isinstance(search_dirs, list) or not search_dirs:
            continue
        try:
            material_builder.setup_material(mat, search_dirs, opts)
        except Exception as exc:
            print(f"[UEViewer] Material feature update failed for {mat.name}: {exc}")
    # WuWa outline shells live on mesh objects rather than materials, so the
    # outline checkbox needs an object-level create/remove pass as well.
    try:
        try:
            from . import wuwa_material_nodes
        except ImportError:
            import wuwa_material_nodes
        for obj in list(getattr(bpy.data, "objects", []) or []):
            if getattr(obj, "type", None) != "MESH":
                continue
            try:
                wuwa_material_nodes.update_wuwa_outline_shell(obj, opts)
            except Exception as exc:
                print(f"[UEViewer] WuWa outline update failed for {getattr(obj, 'name', '?')}: {exc}")
    except Exception as exc:
        print(f"[UEViewer] WuWa outline sync failed: {exc}")


def frame_viewport_on_objects(context, objects):
    """Centers and frames the 3D viewport on the specified objects.

    Meshes win over armatures: a skeleton can contain far-away socket
    or helper bones, and framing those too zooms the viewport so far
    out that the character is an invisible speck in an empty grid
    (Silver Palace imports looked like "nothing imported").
    """
    if not objects:
        return
    valid_objs = [o for o in objects if o and o.name in context.scene.objects]
    meshes = [o for o in valid_objs if getattr(o, "type", None) == "MESH"]
    if meshes:
        valid_objs = meshes
    if not valid_objs:
        return
    for obj in valid_objs:
        try:
            obj.hide_viewport = False
            obj.hide_set(False)
        except Exception:
            pass
        print(
            "[UEViewer] Framing %s at %s, dimensions %s"
            % (obj.name, tuple(round(c, 3) for c in obj.location),
               tuple(round(c, 3) for c in obj.dimensions)))

    try:
        bpy.ops.object.select_all(action="DESELECT")
    except Exception:
        pass

    for obj in valid_objs:
        try:
            obj.select_set(True)
        except Exception:
            pass

    if valid_objs:
        try:
            context.view_layer.objects.active = valid_objs[0]
        except Exception:
            pass

    screen = getattr(context, "screen", None)
    if not screen or not hasattr(screen, "areas"):
        return

    for area in screen.areas:
        if area.type == "VIEW_3D":
            for region in area.regions:
                if region.type == "WINDOW":
                    if hasattr(context, "temp_override"):
                        try:
                            with context.temp_override(area=area, region=region):
                                bpy.ops.view3d.view_selected(use_all_regions=False)
                            return
                        except Exception:
                            pass
                    try:
                        override = {"area": area, "region": region}
                        bpy.ops.view3d.view_selected(override, use_all_regions=False)
                        return
                    except Exception:
                        pass


def import_psk_with_external_addon(
    filepath,
    context,
    scale=1.0,
    auto_setup_materials=True,
    options=None,
    custom_dir=None,
    search_dirs=None,
):
    """
    Imports PSK/PSKX using the external io_scene_psk_psa add-on,
    then configures UEViewer materials, shaders, and UV channels.
    Returns:
        tuple: (new_objs, mesh_objs, armature_obj)
    """
    if not os.path.isfile(filepath):
        raise FileNotFoundError(f"File not found: {filepath}")

    psk_reader, psk_importer, _, _, _ = get_psk_psa_modules()

    mesh_objs = []
    armature_obj = None
    new_objs = []

    # Method 1: Direct Python API call to io_scene_psk_psa (cleanest, context-independent)
    if psk_reader and psk_importer:
        try:
            psk_data = read_psk_data(psk_reader, filepath)
            name = os.path.splitext(os.path.basename(filepath))[0]

            psk_opts = psk_importer.PskImportOptions()
            psk_opts.scale = scale
            psk_opts.should_import_mesh = True
            psk_opts.should_import_armature = True
            psk_opts.should_import_materials = True
            psk_opts.should_import_extra_uvs = True
            psk_opts.should_import_vertex_colors = True
            psk_opts.should_import_vertex_normals = True
            psk_opts.should_import_shape_keys = True

            before_objs = set(bpy.data.objects)
            result = psk_importer.import_psk(psk_data, context, name, psk_opts)
            created_objs = [o for o in bpy.data.objects if o not in before_objs]

            if result and hasattr(result, "root_object") and result.root_object:
                root = result.root_object
                if root.type == "ARMATURE":
                    armature_obj = root
                    for child in root.children:
                        if child.type == "MESH" and child not in mesh_objs:
                            mesh_objs.append(child)
                elif root.type == "MESH":
                    mesh_objs.append(root)

            for o in created_objs:
                if o not in new_objs:
                    new_objs.append(o)
                if o.type == "MESH" and o not in mesh_objs:
                    mesh_objs.append(o)
                elif o.type == "ARMATURE" and not armature_obj:
                    armature_obj = o
        except Exception as e:
            print(f"[UEViewer] Direct import_psk failed, falling back to operator: {e}")

    # Method 2: Fallback to bpy.ops.psk.import_file if direct import produced no mesh
    if not mesh_objs:
        before_objs = set(bpy.data.objects)
        res = bpy.ops.psk.import_file(
            filepath=filepath,
            scale=scale,
            components='ALL',
            should_import_mesh=True,
            should_import_armature=True,
            should_import_materials=True,
            should_import_extra_uvs=True,
            should_import_vertex_colors=True,
        )
        if res != {"FINISHED"}:
            raise RuntimeError(f"psk.import_file failed with status {res}")

        new_objs = [o for o in bpy.data.objects if o not in before_objs]
        mesh_objs = [o for o in new_objs if o.type == "MESH"]
        armatures = [o for o in new_objs if o.type == "ARMATURE"]
        if armatures:
            armature_obj = armatures[0]

    # Apply geometry scale if specified and not 1.0 (since io_scene_psk_psa does not scale vertices/bones)
    if abs(scale - 1.0) > 1e-5 and (armature_obj or mesh_objs):
        target_roots = []
        if armature_obj:
            target_roots.append(armature_obj)
        for m in mesh_objs:
            if not m.parent and m not in target_roots:
                target_roots.append(m)

        orig_active = context.view_layer.objects.active
        orig_selected = [o for o in context.selected_objects]

        for root in target_roots:
            for o in context.selected_objects:
                o.select_set(False)

            root.scale = (scale, scale, scale)
            context.view_layer.objects.active = root
            root.select_set(True)
            for c in root.children:
                c.select_set(True)

            bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)

            root.select_set(False)
            for c in root.children:
                c.select_set(False)

        for o in orig_selected:
            try:
                o.select_set(True)
            except Exception:
                pass
        context.view_layer.objects.active = orig_active

    if armature_obj:
        armature_obj["ueviewer_scale"] = scale

    # Auto setup materials and UV channels on imported mesh(es)
    if auto_setup_materials and mesh_objs:
        if not options:
            options = material_builder.MaterialOptions()
        if search_dirs is None:
            search_dirs = material_builder.collect_search_directories(filepath, custom_dir=custom_dir)
        for mesh_obj in mesh_objs:
            if mesh_obj.data.uv_layers:
                mesh_obj.data.uv_layers[0].active = True
                mesh_obj.data.uv_layers[0].active_render = True
            material_builder.setup_material_for_object(mesh_obj, search_dirs, options)

    return new_objs, mesh_objs, armature_obj


def import_model_file(
    filepath,
    context,
    scale=0.01,
    auto_setup_materials=True,
    options=None,
    custom_dir=None,
    search_dirs=None,
):
    """Dispatches .uemodel to the native UEFormat importer and PSK/PSKX to the external add-on."""
    ext = os.path.splitext(filepath)[1].lower()
    if ext == ".uemodel":
        try:
            from . import ueformat_import
        except ImportError:
            import ueformat_import
        return ueformat_import.import_uemodel_file(
            context,
            filepath,
            scale=scale,
            auto_setup_materials=auto_setup_materials,
            options=options,
            search_dirs=search_dirs,
            custom_dir=custom_dir,
        )
    if ext in (".psk", ".pskx"):
        if not ensure_psk_importer_enabled():
            raise RuntimeError(
                "Unreal PSK/PSA add-on is required for .psk/.pskx files. Install/enable io_scene_psk_psa."
            )
        return import_psk_with_external_addon(
            filepath,
            context,
            scale=scale,
            auto_setup_materials=auto_setup_materials,
            options=options,
            custom_dir=custom_dir,
            search_dirs=search_dirs,
        )
    raise ValueError(f"Unsupported model format: {filepath}")


def find_target_armature(context, preferred_name=None):
    """
    Finds the most suitable Armature object from active object, selection, or scene.
    Handles situations where the user has selected either the Armature or a mesh rigged to it.
    """
    # 1. Active object if Armature
    act = context.view_layer.objects.active
    if act and act.type == "ARMATURE":
        return act

    # 2. If active object is Mesh, inspect its rigged armature
    if act and act.type == "MESH":
        arm = act.find_armature()
        if arm:
            return arm
        if act.parent and act.parent.type == "ARMATURE":
            return act.parent
        for mod in act.modifiers:
            if mod.type == "ARMATURE" and mod.object:
                return mod.object

    # 3. Selected objects
    for obj in context.selected_objects:
        if obj.type == "ARMATURE":
            return obj
    for obj in context.selected_objects:
        if obj.type == "MESH":
            arm = obj.find_armature()
            if arm:
                return arm
            if obj.parent and obj.parent.type == "ARMATURE":
                return obj.parent

    # 4. If preferred name given, match armature name
    if preferred_name:
        pref_low = preferred_name.lower()
        for obj in context.scene.objects:
            if obj.type == "ARMATURE" and (pref_low in obj.name.lower() or obj.name.lower() in pref_low):
                return obj

    # 5. First armature in active collection or scene
    col_arms = [o for o in context.collection.objects if o.type == "ARMATURE"]
    if col_arms:
        return col_arms[0]

    scene_arms = [o for o in context.scene.objects if o.type == "ARMATURE"]
    if scene_arms:
        return scene_arms[0]

    return None


def scan_folder_for_psa(folder, recursive=True, max_depth=3):
    """
    Finds all .psa animation files in the given folder and subdirectories
    (such as Model/, Animations/, Anims/, SequenceAnim/, DialogAnim/, etc.).
    Returns a sorted list of absolute paths with individual clips first and
    composite skeleton dumps (*_Skeleton.psa) last.
    """
    if not folder or not os.path.isdir(folder):
        return []

    norm_folder = os.path.normpath(folder)
    psa_files = []

    if not recursive:
        try:
            for fname in sorted(os.listdir(norm_folder)):
                if fname.lower().endswith(".psa"):
                    psa_files.append(os.path.join(norm_folder, fname))
        except Exception as e:
            print(f"[UEViewer] Error reading directory {norm_folder}: {e}")
        return psa_files

    base_depth = norm_folder.count(os.sep)
    try:
        for root, dirs, files in os.walk(norm_folder):
            cur_depth = root.count(os.sep) - base_depth
            if cur_depth > max_depth:
                dirs.clear()
                continue
            for fname in files:
                if fname.lower().endswith(".psa"):
                    psa_files.append(os.path.join(root, fname))
    except Exception as e:
        print(f"[UEViewer] Error scanning directory {norm_folder}: {e}")

    # Prioritize individual animation files first (e.g. Cetang01_Loop.psa)
    # Put large composite skeleton dumps (*_skeleton.psa) last so individual clips take precedence
    def sort_key(p):
        fname = os.path.basename(p).lower()
        is_skel = "skeleton" in fname or "_all" in fname
        size = os.path.getsize(p) if os.path.isfile(p) else 0
        return (1 if is_skel else 0, size)

    psa_files.sort(key=sort_key)
    return psa_files


def import_psa_files_optimized(
    psa_paths,
    armature_obj,
    context,
    skip_existing=True,
    smart_filter=True,
    animation_mode="ALL",
    max_animations=None,
    scale=None,
):
    """
    Imports animation sequences from one or more .psa files onto armature_obj.
    Applies high-speed sequence deduplication:
      - Skips sequences already loaded in Blender (avoids duplicate .001 actions).
      - In smart_filter mode, prioritizes individual clips and skips re-importing those
        same sequences from composite skeleton files.
    Returns:
        (total_actions_imported, list_of_action_names)
    """
    if not armature_obj or armature_obj.type != "ARMATURE":
        raise ValueError(f"Target object must be an Armature, got: {armature_obj}")

    if isinstance(psa_paths, str):
        psa_paths = [psa_paths]

    _, _, psa_reader_mod, psa_importer_mod, psa_config_mod = get_psk_psa_modules()
    if not psa_reader_mod or not psa_importer_mod:
        before_acts = set(bpy.data.actions)
        for p in psa_paths:
            if not os.path.isfile(p):
                continue
            try:
                context.view_layer.objects.active = armature_obj
                armature_obj.select_set(True)
                bpy.ops.psa.import_file(filepath=p)
            except Exception as e:
                print(f"[UEViewer] Fallback bpy.ops.psa.import_file failed on {p}: {e}")
        new_acts = [a for a in bpy.data.actions if a not in before_acts]
        if new_acts and armature_obj:
            bind_action_to_armature(armature_obj, new_acts[0], context)
        return len(new_acts), [a.name for a in new_acts]

    imported_sequences = set()
    if skip_existing:
        for act in bpy.data.actions:
            imported_sequences.add(act.name.lower())

    total_actions = 0
    imported_action_names = []
    has_imported_individual = False

    for psa_p in psa_paths:
        if not os.path.isfile(psa_p):
            continue

        fname = os.path.basename(psa_p)
        is_skeleton_dump = "skeleton" in fname.lower() or "_all" in fname.lower()

        try:
            with PsaReaderContext(psa_reader_mod, psa_p) as p_reader:
                avail_seqs = list(p_reader.sequences.keys())
                if not avail_seqs:
                    continue

                if is_skeleton_dump and len(avail_seqs) > 10:
                    is_skeleton_dump = True

                # Filter out sequences that already exist
                if skip_existing or has_imported_individual:
                    needed_seqs = [s for s in avail_seqs if s.lower() not in imported_sequences]
                else:
                    needed_seqs = list(avail_seqs)

                if smart_filter and is_skeleton_dump:
                    if has_imported_individual:
                        # Individual clip files were already loaded; skip the redundant giant skeleton dump!
                        print(f"[UEViewer] Smart filter: Skipping composite skeleton file '{fname}' since individual clips were already loaded.")
                        continue
                    elif animation_mode == "SMART":
                        # Only composite skeleton dump exists, load first 5 sequences for responsiveness
                        limit_cnt = max_animations if (max_animations and max_animations > 0) else 5
                        needed_seqs = needed_seqs[:limit_cnt]

                # Apply animation_mode limits
                if animation_mode == "FIRST":
                    needed_seqs = needed_seqs[:1]
                elif animation_mode == "LIMIT" and max_animations and max_animations > 0:
                    remaining_slots = max(0, max_animations - total_actions)
                    needed_seqs = needed_seqs[:remaining_slots]

                if not needed_seqs:
                    # Nothing new to import from this file, skip immediately
                    continue

                anim_scale = scale if scale is not None else armature_obj.get("ueviewer_scale", 1.0)
                psa_opts = psa_importer_mod.PsaImportOptions(
                    sequence_names=needed_seqs,
                    should_use_config_file=True,
                    should_use_fake_user=True,
                )
                if hasattr(psa_opts, "translation_scale") and anim_scale is not None:
                    psa_opts.translation_scale = anim_scale
                config_path = os.path.splitext(psa_p)[0] + ".config"
                if os.path.isfile(config_path) and psa_config_mod:
                    try:
                        psa_opts.psa_config = psa_config_mod.read_psa_config(psa_opts.sequence_names, config_path)
                    except Exception as cfg_ex:
                        print(f"[UEViewer] Could not read PSA config: {cfg_ex}")

                psa_importer_mod.import_psa(context, p_reader, armature_obj, psa_opts)

                for s in needed_seqs:
                    imported_sequences.add(s.lower())
                    imported_action_names.append(s)
                total_actions += len(needed_seqs)

                if not is_skeleton_dump:
                    has_imported_individual = True

                if animation_mode == "LIMIT" and max_animations and total_actions >= max_animations:
                    break
        except Exception as e:
            print(f"[UEViewer] Error importing PSA {fname}: {e}")

    # Immediately bind the primary action to the armature so it shows in the Action Editor / Dope Sheet
    if armature_obj and imported_action_names:
        first_act = bpy.data.actions.get(imported_action_names[0])
        if first_act:
            bind_action_to_armature(armature_obj, first_act, context)

    return total_actions, imported_action_names


def import_psa_with_external_addon(
    psa_filepath,
    armature_obj,
    context,
    max_actions=None,
    skip_existing=True,
):
    """
    Imports animation sequences from a .psa file onto the given armature_obj
    using io_scene_psk_psa with fast sequence filtering.
    Returns:
        number of actions imported
    """
    total, _ = import_psa_files_optimized(
        [psa_filepath],
        armature_obj,
        context,
        skip_existing=skip_existing,
        smart_filter=True,
        animation_mode="LIMIT" if max_actions else "ALL",
        max_animations=max_actions,
    )
    return total


class UEVIEWER_OT_import_psk(bpy.types.Operator, ImportHelper):
    """Import Unreal PSK/PSKX mesh via io_scene_psk_psa with automatic materials, textures, and studio lighting"""
    bl_idname = "import_scene.ueviewer_psk"
    bl_label = "Import Unreal PSK/PSKX (UEViewer)"
    bl_options = {"REGISTER", "UNDO"}

    filename_ext = ".psk;.pskx"
    filter_glob: StringProperty(default="*.psk;*.pskx", options={"HIDDEN"})

    auto_setup_materials: BoolProperty(
        name="Auto Setup Materials",
        description="Automatically parse .mat files and textures to configure model viewer shaders",
        default=True,
    )
    auto_import_animations: BoolProperty(
        name="Auto Import Animations (.psa)",
        description="Automatically import matching .psa animation files in the same folder onto the skeleton",
        default=False,
    )
    animation_mode: EnumProperty(
        name="Animation Import",
        description="How animations (.psa) should be loaded during import",
        items=[
            ("NONE", "None (Fastest - Model Only)", "Skip PSA animations for blazing-fast, lightweight model import"),
            ("SMART", "Smart / Fast (Deduplicated)", "Auto-detect and import unique sequences, prioritizing individual PSA clips and skipping redundant dumps"),
            ("FIRST", "First Sequence Only", "Import only the first animation sequence (e.g. idle/reference pose)"),
            ("LIMIT", "Limit Sequence Count", "Import up to a maximum number of animation sequences"),
            ("ALL", "All Sequences (Heavy)", "Import every single animation sequence found in the PSA file"),
        ],
        default="NONE",
    )
    max_animations: IntProperty(
        name="Max Animations",
        description="Maximum number of animation sequences to import when in Limit mode",
        default=5,
        min=1,
        max=500,
    )
    auto_frame_view: BoolProperty(
        name="Auto Frame Viewport",
        description="Automatically center and frame the 3D viewport on the imported model",
        default=True,
    )
    import_sibling_meshes: BoolProperty(
        name="Auto Import Sibling Meshes",
        description="Automatically import other .psk/.pskx parts in the same folder (hair, weapons, gear)",
        default=False,
    )
    invert_normal_y: BoolProperty(
        name="Invert Normal Y (DirectX)",
        description="Inverts Green channel of normal maps to convert DirectX to OpenGL / Blender tangent space",
        default=True,
    )
    reconstruct_normal_z: BoolProperty(
        name="Reconstruct Normal Z (BC5)",
        description="Reconstructs Z normal component from X and Y for 2-channel BC5 / RG Unreal normal maps",
        default=True,
    )
    workflow: EnumProperty(
        name="Workflow",
        description="Material shader workflow",
        items=[
            ("AUTO", "Auto Detect", "Automatically detect PBR or Specular workflow from texture names and .mat"),
            ("PBR", "PBR (Roughness/Metallic)", "Forces modern UE4 Principled PBR workflow"),
            ("SPECULAR", "Classic Specular (UE1-UE3)", "Forces classic Blinn-Phong Specular/Shininess workflow"),
        ],
        default="AUTO",
    )
    mesh_scale: FloatProperty(
        name="Scale",
        description="Scale factor applied to imported geometry (1.0 = Unreal cm)",
        default=0.02,
        min=0.001,
        max=1000.0,
    )

    def draw(self, context):
        layout = self.layout
        box = layout.box()
        box.label(text="Model Options:", icon="SETTINGS")
        box.prop(self, "mesh_scale")
        box.prop(self, "auto_setup_materials")
        box.prop(self, "import_sibling_meshes")

        box = layout.box()
        box.label(text="Animations (.psa):", icon="ACTION")
        box.prop(self, "animation_mode")
        if self.animation_mode == "LIMIT":
            box.prop(self, "max_animations")

        box = layout.box()
        box.label(text="Shader & Normal Maps:", icon="SHADING_RENDERED")
        box.prop(self, "workflow")
        box.prop(self, "invert_normal_y")
        box.prop(self, "reconstruct_normal_z")

        box = layout.box()
        box.label(text="Viewport Options:", icon="VIEW3D")
        box.prop(self, "auto_frame_view")

    def invoke(self, context, event):
        # First check if external PSK importer is available
        if not ensure_psk_importer_enabled():
            bpy.ops.ueviewer.missing_psk_dialog("INVOKE_DEFAULT")
            return {"CANCELLED"}

        props = getattr(context.scene, "ueviewer_props", None)
        if props:
            self.auto_setup_materials = props.auto_setup_materials
            self.animation_mode = getattr(props, "animation_import_mode", "NONE")
            self.max_animations = getattr(props, "max_animations", 5)
            self.auto_frame_view = props.auto_frame_view
            self.import_sibling_meshes = props.import_sibling_meshes
            self.mesh_scale = props.mesh_scale
            self.invert_normal_y = props.invert_normal_y
            self.reconstruct_normal_z = props.reconstruct_normal_z
            self.workflow = props.workflow
        context.window_manager.fileselect_add(self)
        return {"RUNNING_MODAL"}

    def execute(self, context):
        if not ensure_psk_importer_enabled():
            self.report(
                {"ERROR"},
                "Unreal PSK/PSA add-on is required! Please install it from https://extensions.blender.org/add-ons/io-scene-psk-psa/ or enable it in Preferences."
            )
            bpy.ops.ueviewer.missing_psk_dialog("INVOKE_DEFAULT")
            return {"CANCELLED"}

        filepath = self.filepath
        if not os.path.isfile(filepath):
            self.report({"ERROR"}, f"File not found: {filepath}")
            return {"CANCELLED"}

        props = getattr(context.scene, "ueviewer_props", None)
        opts = material_builder.options_from_props(props)
        opts.invert_normal_y = self.invert_normal_y
        opts.reconstruct_normal_z = self.reconstruct_normal_z
        opts.workflow = self.workflow

        custom_dir = props.texture_dir if (props and props.texture_dir) else None

        try:
            imported_objs, mesh_objs, arm_obj = import_psk_with_external_addon(
                filepath,
                context,
                scale=self.mesh_scale,
                auto_setup_materials=self.auto_setup_materials,
                options=opts,
                custom_dir=custom_dir,
            )
        except Exception as e:
            self.report({"ERROR"}, f"Failed to load PSK file via io_scene_psk_psa: {e}")
            return {"CANCELLED"}

        folder = os.path.dirname(filepath)
        if props:
            props.last_imported_folder = folder
        if arm_obj:
            arm_obj["ueviewer_folder"] = folder

        # Auto import companion/sibling meshes in same directory
        if self.import_sibling_meshes:
            cur_norm = os.path.normpath(filepath).lower()
            try:
                for fname in sorted(os.listdir(folder)):
                    if fname.lower().endswith((".psk", ".pskx")):
                        full_p = os.path.join(folder, fname)
                        if os.path.normpath(full_p).lower() != cur_norm:
                            try:
                                sib_objs, _, _ = import_psk_with_external_addon(
                                    full_p,
                                    context,
                                    scale=self.mesh_scale,
                                    auto_setup_materials=self.auto_setup_materials,
                                    options=opts,
                                    custom_dir=custom_dir,
                                    )
                                imported_objs.extend(sib_objs)
                            except Exception as ex:
                                print(f"[UEViewer] Sibling mesh import failed for {fname}: {ex}")
            except Exception as ex:
                print(f"[UEViewer] Failed to scan sibling meshes in {folder}: {ex}")

        # Auto import PSA animations if requested
        should_import_anim = False
        max_actions = None
        smart_mode = (self.animation_mode == "SMART")
        if self.animation_mode == "FIRST":
            should_import_anim = True
            max_actions = 1
        elif self.animation_mode == "LIMIT":
            should_import_anim = True
            max_actions = self.max_animations
        elif self.animation_mode in ("ALL", "SMART"):
            should_import_anim = True
            max_actions = None
        elif self.auto_import_animations:
            should_import_anim = True
            max_actions = None

        total_actions = 0
        if should_import_anim and arm_obj:
            psa_files = scan_folder_for_psa(folder, recursive=True)
            if psa_files:
                try:
                    act_cnt, _ = import_psa_files_optimized(
                        psa_files,
                        arm_obj,
                        context,
                        skip_existing=True,
                        smart_filter=smart_mode or (self.animation_mode != "ALL"),
                        animation_mode=self.animation_mode if self.animation_mode in ("FIRST", "LIMIT") else "ALL",
                        max_animations=max_actions,
                    )
                    total_actions += act_cnt
                except Exception as ex:
                    print(f"[UEViewer] Fast PSA import failed: {ex}")

        # Auto Frame Viewport
        if self.auto_frame_view and imported_objs:
            frame_viewport_on_objects(context, imported_objs)

        mesh_name = os.path.splitext(os.path.basename(filepath))[0]
        msg = f"Imported {mesh_name} via io_scene_psk_psa with auto-configured materials"
        if total_actions > 0:
            msg += f" and {total_actions} animation(s)"
        msg += "."
        self.report({"INFO"}, msg)
        return {"FINISHED"}


class UEVIEWER_OT_import_silverpalace(bpy.types.Operator, ImportHelper):
    """Import a Silver Palace character model (.uemodel, .psk, .pskx) with automatic game materials, textures, sibling parts and animations"""
    bl_idname = "import_scene.ueviewer_silverpalace"
    bl_label = "Import Silver Palace Model (UEViewer)"
    bl_options = {"REGISTER", "UNDO"}

    filename_ext = ".uemodel;.psk;.pskx"
    filter_glob: StringProperty(default="*.uemodel;*.psk;*.pskx", options={"HIDDEN"})

    mesh_scale: FloatProperty(
        name="Scale",
        description="Scale factor applied to imported geometry (0.01 = Unreal cm to meters)",
        default=0.01,
        min=0.001,
        max=1000.0,
    )
    auto_setup_materials: BoolProperty(
        name="Auto Setup Game Materials",
        description="Resolve .spmat.json / .props.txt / .mat materials and build Silver Palace material node graphs",
        default=True,
    )
    import_sibling_meshes: BoolProperty(
        name="Auto Import Sibling Meshes",
        description="Also import other .uemodel/.psk/.pskx parts in the same folder (hair, face, weapons, gear)",
        default=False,
    )
    auto_frame_view: BoolProperty(
        name="Auto Frame Viewport",
        description="Automatically center and frame the 3D viewport on the imported model",
        default=True,
    )
    animation_mode: EnumProperty(
        name="Animation Import",
        description="How animations (.psa) should be loaded during import",
        items=[
            ("NONE", "None (Fastest - Model Only)", "Skip PSA animations for blazing-fast, lightweight model import"),
            ("SMART", "Smart / Fast (Deduplicated)", "Auto-detect and import unique sequences, prioritizing individual PSA clips and skipping redundant dumps"),
            ("FIRST", "First Sequence Only", "Import only the first animation sequence (e.g. idle/reference pose)"),
            ("LIMIT", "Limit Sequence Count", "Import up to a maximum number of animation sequences"),
            ("ALL", "All Sequences (Heavy)", "Import every single animation sequence found in the PSA file"),
        ],
        default="SMART",
    )
    max_animations: IntProperty(
        name="Max Animations",
        description="Maximum number of animation sequences to import when in Limit mode",
        default=5,
        min=1,
        max=500,
    )
    invert_normal_y: BoolProperty(
        name="Invert Normal Y (DirectX)",
        description="Inverts Green channel of normal maps to convert DirectX to OpenGL / Blender tangent space",
        default=True,
    )
    reconstruct_normal_z: BoolProperty(
        name="Reconstruct Normal Z (BC5)",
        description="Reconstructs Z normal component from X and Y for 2-channel BC5 / RG Unreal normal maps",
        default=True,
    )

    def draw(self, context):
        layout = self.layout
        box = layout.box()
        box.label(text="Silver Palace Model Options:", icon="SETTINGS")
        box.prop(self, "mesh_scale")
        box.prop(self, "auto_setup_materials")
        box.prop(self, "import_sibling_meshes")
        box.label(text=".uemodel imports natively; .psk/.pskx use io_scene_psk_psa", icon="INFO")

        box = layout.box()
        box.label(text="Animations (.psa):", icon="ACTION")
        box.prop(self, "animation_mode")
        if self.animation_mode == "LIMIT":
            box.prop(self, "max_animations")

        box = layout.box()
        box.label(text="Normal Maps:", icon="SHADING_RENDERED")
        box.prop(self, "invert_normal_y")
        box.prop(self, "reconstruct_normal_z")

        box = layout.box()
        box.label(text="Viewport Options:", icon="VIEW3D")
        box.prop(self, "auto_frame_view")

    def invoke(self, context, event):
        props = getattr(context.scene, "ueviewer_props", None)
        if props:
            self.auto_setup_materials = props.auto_setup_materials
            self.animation_mode = getattr(props, "animation_import_mode", "SMART")
            self.max_animations = getattr(props, "max_animations", 5)
            self.auto_frame_view = props.auto_frame_view
            self.import_sibling_meshes = props.import_sibling_meshes
            self.mesh_scale = getattr(props, "mesh_scale", 0.01) or 0.01
            self.invert_normal_y = props.invert_normal_y
            self.reconstruct_normal_z = getattr(props, "reconstruct_normal_z", True)
        context.window_manager.fileselect_add(self)
        return {"RUNNING_MODAL"}

    def execute(self, context):
        filepath = self.filepath
        if not os.path.isfile(filepath):
            self.report({"ERROR"}, f"File not found: {filepath}")
            return {"CANCELLED"}

        props = getattr(context.scene, "ueviewer_props", None)
        opts = material_builder.options_from_props(props)
        opts.invert_normal_y = self.invert_normal_y
        opts.reconstruct_normal_z = self.reconstruct_normal_z
        opts.workflow = getattr(props, "workflow", "AUTO") if props else "AUTO"

        custom_dir = props.texture_dir if (props and props.texture_dir) else None
        folder = os.path.dirname(filepath)
        try:
            material_builder.clear_caches()
            try:
                from . import sp_material_spec
            except ImportError:
                import sp_material_spec
            if hasattr(sp_material_spec, "clear_caches"):
                sp_material_spec.clear_caches()
        except Exception:
            pass
        search_dirs = material_builder.collect_search_directories(filepath, custom_dir=custom_dir)

        try:
            imported_objs, mesh_objs, arm_obj = import_model_file(
                filepath,
                context,
                scale=self.mesh_scale,
                auto_setup_materials=self.auto_setup_materials,
                options=opts,
                custom_dir=custom_dir,
                search_dirs=search_dirs,
            )
        except Exception as e:
            self.report({"ERROR"}, f"Failed to import {os.path.basename(filepath)}: {e}")
            return {"CANCELLED"}

        if props:
            props.last_imported_folder = folder
        if arm_obj:
            arm_obj["ueviewer_folder"] = folder

        # WuWa .uemodel imports follow the reference workflow: model
        # only, no sibling parts and no auto-imported PSA animation
        # pose on top of the fresh import.
        is_wuwa_uemodel = (
            filepath.lower().endswith(".uemodel")
            and os.path.splitext(os.path.basename(filepath))[0].startswith(
                ("R2T1", "NHT1", "NH_", "MB1", "ML1", "NA0", "NM0"))
        )
        if self.import_sibling_meshes and not is_wuwa_uemodel:
            cur_norm = os.path.normpath(filepath).lower()
            try:
                for fname in sorted(os.listdir(folder)):
                    if not fname.lower().endswith((".uemodel", ".psk", ".pskx")):
                        continue
                    full_p = os.path.join(folder, fname)
                    if os.path.normpath(full_p).lower() == cur_norm:
                        continue
                    try:
                        sib_objs, _, _ = import_model_file(
                            full_p,
                            context,
                            scale=self.mesh_scale,
                            auto_setup_materials=self.auto_setup_materials,
                            options=opts,
                            custom_dir=custom_dir,
                            search_dirs=search_dirs,
                        )
                        imported_objs.extend(sib_objs)
                    except Exception as ex:
                        print(f"[UEViewer] Sibling model import failed for {fname}: {ex}")
            except Exception as ex:
                print(f"[UEViewer] Failed to scan sibling models in {folder}: {ex}")

        total_actions = 0
        if self.animation_mode != "NONE" and arm_obj and not is_wuwa_uemodel:
            psa_files = scan_folder_for_psa(folder, recursive=True)
            if psa_files:
                try:
                    act_cnt, _ = import_psa_files_optimized(
                        psa_files,
                        arm_obj,
                        context,
                        skip_existing=True,
                        smart_filter=(self.animation_mode == "SMART"),
                        animation_mode=self.animation_mode if self.animation_mode in ("FIRST", "LIMIT") else "ALL",
                        max_animations=self.max_animations if self.animation_mode == "LIMIT" else None,
                    )
                    total_actions += act_cnt
                except Exception as ex:
                    print(f"[UEViewer] Fast PSA import failed: {ex}")

        if self.auto_frame_view and imported_objs:
            frame_viewport_on_objects(context, imported_objs)

        material_builder.clear_caches()
        mesh_name = os.path.splitext(os.path.basename(filepath))[0]
        msg = f"Imported Silver Palace model {mesh_name}"
        if total_actions > 0:
            msg += f" and {total_actions} animation(s)"
        msg += "."
        self.report({"INFO"}, msg)
        return {"FINISHED"}


class UEVIEWER_PG_archive_candidate(bpy.types.PropertyGroup):
    """One model found inside an archive, for the selection dialog."""
    name: StringProperty()
    path: StringProperty()
    selected: BoolProperty(name="Import", default=True)


class UEVIEWER_OT_import_archive(bpy.types.Operator, ImportHelper):
    """Smart-import a character pack (.zip/.7z/.rar): extract it, identify
    the models inside, let the user pick when there are several, and
    import with materials/textures. Also used for drag-and-drop."""
    bl_idname = "import_scene.ueviewer_archive"
    bl_label = "Import Character Archive (UEViewer Smart Import)"
    bl_options = {"REGISTER", "UNDO"}

    filename_ext = ".zip;.7z;.rar"
    filter_glob: StringProperty(
        default="*.zip;*.7z;*.rar", options={"HIDDEN"})
    directory: StringProperty(subtype="DIR_PATH", options={"HIDDEN"})
    files: CollectionProperty(
        type=bpy.types.OperatorFileListElement, options={"HIDDEN"})

    # Script API: "ALL" or a candidate index (main model first).
    # Interactive use goes through the candidates checklist below.
    model_choice: StringProperty(default="ALL", options={"HIDDEN"})
    candidates: CollectionProperty(
        type=UEVIEWER_PG_archive_candidate, options={"HIDDEN"})

    def _archive_paths(self):
        try:
            from . import archive_import
        except ImportError:
            import archive_import
        paths = []
        if self.files and self.directory:
            for entry in self.files:
                path = os.path.join(self.directory, entry.name)
                if archive_import.is_archive(path):
                    paths.append(path)
        if not paths and self.filepath:
            paths = [self.filepath]
        return paths

    def invoke(self, context, event):
        archive_paths = self._archive_paths()
        if not archive_paths:
            # No file yet: open the file selector; execute() then
            # re-invokes the selection dialog if needed.
            self._from_file_selector = True
            return super().invoke(context, event)
        if len(archive_paths) == 1:
            try:
                from . import archive_import
            except ImportError:
                import archive_import
            try:
                prepared = archive_import.prepare_archive_import(
                    archive_paths[0])
            except Exception as exc:
                self.report({"ERROR"}, f"Archive import failed: {exc}")
                return {"CANCELLED"}
            self._prepared = prepared
            self._candidates = prepared["candidates"]
            self._character = prepared.get("character") or "Character"
            if len(self._candidates) > 1:
                self.candidates.clear()
                for path in self._candidates:
                    entry = self.candidates.add()
                    stem = os.path.splitext(os.path.basename(path))[0]
                    folder = os.path.basename(os.path.dirname(path))
                    entry.name = (
                        "%s - %s" % (stem, folder) if folder else stem)
                    entry.path = path
                    entry.selected = True
                return context.window_manager.invoke_props_dialog(
                    self, width=420, title="%s has several models"
                    % os.path.basename(archive_paths[0]))
        return self.execute(context)

    def draw(self, context):
        layout = self.layout
        character = getattr(self, "_character", "") or "Character"
        layout.label(
            text="%s (all %d parts) — uncheck to skip"
            % (character, len(self.candidates)), icon="MESH_DATA")
        col = layout.column(align=True)
        for entry in self.candidates:
            row = col.row(align=True)
            row.prop(entry, "selected", text="")
            row.label(text=entry.name, icon="OUTLINER_OB_MESH")

    def execute(self, context):
        try:
            from . import archive_import
        except ImportError:
            import archive_import

        archive_paths = self._archive_paths()
        if not archive_paths:
            self.report({"ERROR"}, "No .zip/.7z/.rar archive selected.")
            return {"CANCELLED"}

        # Coming from the file selector with a multi-model archive:
        # show the selection dialog first (drag-and-drop already did).
        # Direct script calls skip the dialog and use model_choice
        # ("ALL" or a candidate index, main model first).
        if (len(archive_paths) == 1
                and getattr(self, "_from_file_selector", False)
                and not getattr(self, "_prepared", None)):
            return self.invoke(context, None)

        props = getattr(context.scene, "ueviewer_props", None)
        opts = material_builder.options_from_props(props)
        if props:
            opts.invert_normal_y = props.invert_normal_y
            opts.reconstruct_normal_z = props.reconstruct_normal_z
            opts.workflow = getattr(props, "workflow", "AUTO")
        scale = getattr(props, "mesh_scale", 0.01) or 0.01
        auto_materials = getattr(props, "auto_setup_materials", True)
        auto_frame = getattr(props, "auto_frame_view", True)

        imported_any = False
        for archive_path in archive_paths:
            prepared = getattr(self, "_prepared", None)
            if prepared is None or len(archive_paths) > 1:
                try:
                    prepared = archive_import.prepare_archive_import(
                        archive_path)
                except Exception as exc:
                    self.report({"ERROR"}, f"Archive import failed: {exc}")
                    continue
            candidates = prepared["candidates"]
            if len(archive_paths) == 1 and len(self.candidates) > 1:
                model_paths = [
                    entry.path for entry in self.candidates if entry.selected]
                if not model_paths:
                    self.report(
                        {"ERROR"}, "No model selected from the archive.")
                    continue
            elif len(archive_paths) == 1 and len(candidates) > 1:
                if self.model_choice == "ALL":
                    model_paths = list(candidates)
                else:
                    model_paths = [candidates[int(self.model_choice)]]
            else:
                model_paths = [prepared["model"]]
            print(
                "[UEViewer] Archive %s -> importing %s "
                "(%d candidate(s), %d texture(s), %d material file(s))"
                % (os.path.basename(archive_path),
                   ", ".join(os.path.basename(m) for m in model_paths),
                   len(candidates), prepared["textures"],
                   prepared["materials"]))
            imported_groups = []
            for model_path in model_paths:
                search_dirs = material_builder.collect_search_directories(
                    model_path)
                try:
                    material_builder.clear_caches()
                    imported_objs, _mesh_objs, arm_obj = import_model_file(
                        model_path,
                        context,
                        scale=scale,
                        auto_setup_materials=auto_materials,
                        options=opts,
                        search_dirs=search_dirs,
                    )
                except Exception as exc:
                    self.report(
                        {"ERROR"},
                        f"Failed to import {os.path.basename(model_path)} "
                        f"from {os.path.basename(archive_path)}: {exc}")
                    continue
                if props:
                    props.last_imported_folder = os.path.dirname(model_path)
                if arm_obj:
                    arm_obj["ueviewer_folder"] = os.path.dirname(model_path)
                    arm_obj["ueviewer_source_archive"] = archive_path
                imported_groups.append((imported_objs, arm_obj))
                if auto_frame and imported_objs:
                    frame_viewport_on_objects(context, imported_objs)
                imported_any = True
                self.report(
                    {"INFO"},
                    "Smart-imported %s from %s (%d texture(s) found)."
                    % (os.path.basename(model_path),
                       os.path.basename(archive_path), prepared["textures"]))
            if len(imported_groups) > 1:
                _group_archive_parts(
                    context, imported_groups,
                    prepared.get("character") or "Character")
        material_builder.clear_caches()
        return {"FINISHED"} if imported_any else {"CANCELLED"}


def _group_archive_parts(context, imported_groups, character):
    """Group multi-part archive imports (nested-folder packs).

    Parts like Cordelia_Body01/Face01/Hair01/Hat01 each import with
    their own copy of the same skeleton. Retarget every part mesh to
    the first part's armature, drop the duplicate armatures, rename
    the shared one ``<Character>_Skeleton`` and put everything in a
    ``<Character>`` collection so Rigify works on the whole character.
    """
    armatures = [arm for _objs, arm in imported_groups if arm is not None]
    shared = armatures[0] if armatures else None
    if shared is not None:
        shared_bones = {bone.name for bone in shared.data.bones}
        for duplicate in armatures[1:]:
            if {bone.name for bone in duplicate.data.bones} != shared_bones:
                continue
            for obj in list(bpy.data.objects):
                if obj.type != "MESH":
                    continue
                retargeted = False
                for mod in obj.modifiers:
                    if mod.type == "ARMATURE" and mod.object == duplicate:
                        mod.object = shared
                        retargeted = True
                if obj.parent == duplicate:
                    world = obj.matrix_world.copy()
                    obj.parent = shared
                    obj.matrix_parent_inverse = (
                        shared.matrix_world.inverted())
                    obj.matrix_world = world
                    retargeted = True
                if retargeted:
                    print("[UEViewer] Retargeted %s to shared skeleton %s"
                          % (obj.name, shared.name))
            bpy.data.objects.remove(duplicate, do_unlink=True)
        if not shared.name.endswith("_Skeleton"):
            shared.name = character + "_Skeleton"
    collection = bpy.data.collections.get(character)
    if collection is None:
        collection = bpy.data.collections.new(character)
        context.scene.collection.children.link(collection)
    for imported_objs, _arm in imported_groups:
        for obj in imported_objs:
            try:
                if obj.name not in bpy.data.objects:
                    continue
            except ReferenceError:
                continue  # duplicate armature removed above
            if obj.name not in collection.objects:
                collection.objects.link(obj)
            for coll in list(obj.users_collection):
                if coll != collection:
                    coll.objects.unlink(obj)
    context.view_layer.update()


class UEVIEWER_FH_archive(bpy.types.FileHandler):
    """Drag-and-drop .zip/.7z/.rar character packs onto Blender."""
    bl_idname = "UEVIEWER_FH_archive"
    bl_label = "UEViewer Character Archive"
    bl_import_operator = "import_scene.ueviewer_archive"
    bl_file_extensions = ".zip;.7z;.rar"

    @classmethod
    def poll_drop(cls, context):
        # During a drop, context.space_data is set but context.area may
        # be None; checking area made Blender fall back to its built-in
        # extension installer for .zip files ("Archive has no
        # manifest") instead of this handler.
        space = getattr(context, "space_data", None)
        if space is not None:
            return space.type == "VIEW_3D"
        area = getattr(context, "area", None)
        return area is not None and area.type == "VIEW_3D"


class UEVIEWER_OT_import_psa(bpy.types.Operator, ImportHelper):
    """Import Unreal PSA animation sequences onto selected or active Armature via io_scene_psk_psa"""
    bl_idname = "import_scene.ueviewer_psa"
    bl_label = "Import Unreal PSA Animation (UEViewer)"
    bl_options = {"REGISTER", "UNDO"}

    filename_ext = ".psa"
    filter_glob: StringProperty(default="*.psa", options={"HIDDEN"})

    directory: StringProperty(subtype="DIR_PATH")
    files: CollectionProperty(type=bpy.types.OperatorFileListElement)

    auto_detect_folder: BoolProperty(
        name="Auto-Detect Folder Animations",
        description="Automatically scan the selected folder and subfolders for all matching .psa animation files",
        default=True,
    )
    recursive: BoolProperty(
        name="Scan Subfolders",
        description="Recursively scan subdirectories (e.g. Model/, Animations/, SequenceAnim/) for .psa files",
        default=True,
    )
    skip_existing: BoolProperty(
        name="Skip Existing Actions",
        description="Skip animation sequences that already exist in Blender to save time and prevent duplicate .001 actions",
        default=True,
    )
    smart_filter: BoolProperty(
        name="Smart / Fast Mode",
        description="Prioritize individual action clips and skip redundant sequences from giant composite skeleton dumps",
        default=True,
    )
    animation_mode: EnumProperty(
        name="Sequences",
        description="Which animation sequences to import from detected files",
        items=[
            ("ALL", "All Sequences", "Import all unique animation sequences found in the PSA files"),
            ("FIRST", "First Only (Fastest)", "Import only the first animation sequence per file"),
            ("LIMIT", "Limit Sequence Count", "Import up to a maximum number of sequences"),
        ],
        default="ALL",
    )
    max_animations: IntProperty(
        name="Max Sequences",
        description="Maximum sequence count when in Limit mode",
        default=10,
        min=1,
        max=500,
    )

    def draw(self, context):
        layout = self.layout
        box = layout.box()
        box.label(text="PSA Animation Options:", icon="ACTION")
        box.prop(self, "auto_detect_folder")
        if self.auto_detect_folder:
            box.prop(self, "recursive")
        box.prop(self, "smart_filter")
        box.prop(self, "skip_existing")
        box.prop(self, "animation_mode")
        if self.animation_mode == "LIMIT":
            box.prop(self, "max_animations")

    def invoke(self, context, event):
        if not ensure_psk_importer_enabled():
            bpy.ops.ueviewer.missing_psk_dialog("INVOKE_DEFAULT")
            return {"CANCELLED"}

        # If last imported folder is known, point the file browser directly there
        props = getattr(context.scene, "ueviewer_props", None)
        target_arm = find_target_armature(context)
        if target_arm and target_arm.get("ueviewer_folder"):
            fld = target_arm["ueviewer_folder"]
            if os.path.isdir(fld):
                self.directory = fld
        elif props and props.last_imported_folder and os.path.isdir(props.last_imported_folder):
            self.directory = props.last_imported_folder

        context.window_manager.fileselect_add(self)
        return {"RUNNING_MODAL"}

    def execute(self, context):
        import time
        t_start = time.time()

        if not ensure_psk_importer_enabled():
            bpy.ops.ueviewer.missing_psk_dialog("INVOKE_DEFAULT")
            return {"CANCELLED"}

        arm_obj = find_target_armature(context)
        if not arm_obj:
            self.report({"ERROR"}, "No Armature found in scene. Please select an armature or imported model.")
            return {"CANCELLED"}

        # Resolve files / folder
        psa_paths = []
        folder = self.directory
        if not folder and self.filepath:
            folder = os.path.dirname(self.filepath) if os.path.isfile(self.filepath) else self.filepath

        if self.auto_detect_folder and folder and os.path.isdir(folder):
            psa_paths = scan_folder_for_psa(folder, recursive=self.recursive)
        else:
            if self.files and folder:
                for f in self.files:
                    full = os.path.join(folder, f.name)
                    if os.path.isfile(full) and full.lower().endswith(".psa"):
                        psa_paths.append(full)
            if not psa_paths and self.filepath and os.path.isfile(self.filepath):
                psa_paths.append(self.filepath)

        if not psa_paths:
            self.report({"WARNING"}, f"No .psa animation files found in {folder or self.filepath}")
            return {"CANCELLED"}

        count, act_names = import_psa_files_optimized(
            psa_paths,
            arm_obj,
            context,
            skip_existing=self.skip_existing,
            smart_filter=self.smart_filter,
            animation_mode=self.animation_mode,
            max_animations=self.max_animations,
        )

        elapsed = time.time() - t_start
        if count > 0:
            self.report(
                {"INFO"},
                f"Imported {count} animation sequence(s) from {len(psa_paths)} file(s) onto '{arm_obj.name}' in {elapsed:.2f}s."
            )
            return {"FINISHED"}
        else:
            self.report({"WARNING"}, f"No new animation sequences were imported (already loaded or empty).")
            return {"CANCELLED"}


class UEVIEWER_OT_auto_detect_anims(bpy.types.Operator):
    """Auto-detect all .psa animation files in the model's folder and load them onto the active armature"""
    bl_idname = "ueviewer.auto_detect_animations"
    bl_label = "Auto-Detect Folder Animations"
    bl_options = {"REGISTER", "UNDO"}

    directory: StringProperty(
        name="Animation Folder",
        description="Folder to scan for .psa animation files",
        subtype="DIR_PATH",
    )

    def invoke(self, context, event):
        if not ensure_psk_importer_enabled():
            bpy.ops.ueviewer.missing_psk_dialog("INVOKE_DEFAULT")
            return {"CANCELLED"}

        arm_obj = find_target_armature(context)
        cached_folder = None
        if arm_obj and arm_obj.get("ueviewer_folder") and os.path.isdir(arm_obj["ueviewer_folder"]):
            cached_folder = arm_obj["ueviewer_folder"]
        elif hasattr(context.scene, "ueviewer_props"):
            props = context.scene.ueviewer_props
            if props.last_imported_folder and os.path.isdir(props.last_imported_folder):
                cached_folder = props.last_imported_folder

        # If user held Shift or no folder is cached, prompt folder selector dialog
        if event.shift or not cached_folder:
            if cached_folder:
                self.directory = cached_folder
            context.window_manager.fileselect_add(self)
            return {"RUNNING_MODAL"}

        self.directory = cached_folder
        return self.execute(context)

    def execute(self, context):
        import time
        t_start = time.time()

        if not ensure_psk_importer_enabled():
            bpy.ops.ueviewer.missing_psk_dialog("INVOKE_DEFAULT")
            return {"CANCELLED"}

        arm_obj = find_target_armature(context)
        if not arm_obj:
            self.report({"ERROR"}, "No Armature found. Please select an armature or imported model.")
            return {"CANCELLED"}

        folder = self.directory
        if not folder or not os.path.isdir(folder):
            if arm_obj and arm_obj.get("ueviewer_folder") and os.path.isdir(arm_obj["ueviewer_folder"]):
                folder = arm_obj["ueviewer_folder"]
            elif hasattr(context.scene, "ueviewer_props"):
                props_tmp = context.scene.ueviewer_props
                if props_tmp.last_imported_folder and os.path.isdir(props_tmp.last_imported_folder):
                    folder = props_tmp.last_imported_folder

        if not folder or not os.path.isdir(folder):
            self.report({"ERROR"}, f"Invalid animation folder: {folder}")
            return {"CANCELLED"}

        props = getattr(context.scene, "ueviewer_props", None)
        skip_existing = getattr(props, "skip_existing_actions", True)

        psa_files = scan_folder_for_psa(folder, recursive=True)
        if not psa_files:
            self.report({"WARNING"}, f"No .psa animation files found in {folder} or its subdirectories.")
            return {"CANCELLED"}

        anim_mode = getattr(props, "animation_import_mode", "SMART")
        max_anims = getattr(props, "max_animations", 5)
        count, act_names = import_psa_files_optimized(
            psa_files,
            arm_obj,
            context,
            skip_existing=skip_existing,
            smart_filter=True,
            animation_mode=anim_mode,
            max_animations=max_anims,
        )

        elapsed = time.time() - t_start
        if count > 0:
            self.report(
                {"INFO"},
                f"⚡ Auto-detected & imported {count} animation(s) from {len(psa_files)} file(s) onto '{arm_obj.name}' in {elapsed:.2f}s."
            )
            return {"FINISHED"}
        else:
            self.report({"INFO"}, f"All animations in {folder} are already loaded onto '{arm_obj.name}'.")
            return {"FINISHED"}


def _normalized_abs_path(path):
    return os.path.normcase(os.path.abspath(path))


def _ensure_child_collection(parent, name):
    try:
        for child in parent.children:
            if child.name == name:
                return child
    except Exception:
        pass
    collection = bpy.data.collections.new(name)
    try:
        parent.children.link(collection)
    except Exception:
        pass
    return collection


def _ensure_model_collection(root_collection, model_path, root_folder):
    model_dir = os.path.dirname(os.path.abspath(model_path))
    try:
        rel = os.path.relpath(model_dir, os.path.abspath(root_folder))
    except Exception:
        rel = os.path.basename(model_dir)
    parts = []
    if rel and rel not in (".", os.curdir):
        parts = [p for p in rel.split(os.sep) if p and p != "."]
    if not parts:
        parts = [os.path.splitext(os.path.basename(model_path))[0]]
    collection = root_collection
    for part in parts:
        collection = _ensure_child_collection(collection, part)
    return collection


def _collect_model_group(new_objs):
    group = list(new_objs)
    seen = set(group)
    mesh_names = set()
    for obj in group:
        if getattr(obj, "type", None) == "MESH":
            mesh_names.add(getattr(obj, "name", None))
    try:
        all_objects = list(bpy.data.objects)
    except Exception:
        all_objects = []
    for obj in all_objects:
        if obj in seen:
            continue
        try:
            if (obj.get("ueviewer_wuwa_outline") and
                    obj.get("ueviewer_wuwa_outline_source") in mesh_names):
                group.append(obj)
                seen.add(obj)
        except Exception:
            pass
    return group


def _move_objects_to_collection(objects, collection):
    if collection is None:
        return
    for obj in objects:
        try:
            colls = list(obj.users_collection)
        except Exception:
            colls = []
        already = any(coll is collection for coll in colls)
        for coll in colls:
            if coll is collection:
                continue
            try:
                coll.objects.unlink(obj)
            except Exception:
                pass
        if not already:
            try:
                collection.objects.link(obj)
            except Exception:
                pass


def _model_world_bounds(objects):
    try:
        from mathutils import Vector
    except Exception:
        return None
    min_x = min_y = min_z = 1e30
    max_x = max_y = max_z = -1e30
    found = False
    for obj in objects:
        if getattr(obj, "type", None) != "MESH" or getattr(obj, "data", None) is None:
            continue
        try:
            matrix = obj.matrix_world
            for corner in obj.bound_box:
                point = matrix @ Vector((corner[0], corner[1], corner[2]))
                if point.x < min_x: min_x = point.x
                if point.y < min_y: min_y = point.y
                if point.z < min_z: min_z = point.z
                if point.x > max_x: max_x = point.x
                if point.y > max_y: max_y = point.y
                if point.z > max_z: max_z = point.z
                found = True
        except Exception:
            continue
    if not found:
        return None
    return (min_x, min_y, min_z, max_x, max_y, max_z)


def _arrange_model_groups(groups, margin_factor=0.2, min_gap=0.15):
    entries = []
    for group in groups:
        bounds = _model_world_bounds(group)
        if bounds is None:
            continue
        min_x, min_y, _min_z, max_x, max_y, _max_z = bounds
        entries.append((
            group, (min_x + max_x) * 0.5, (min_y + max_y) * 0.5,
            max_x - min_x, max_y - min_y,
        ))
    if len(entries) <= 1:
        return
    max_width = max(entry[3] for entry in entries)
    max_depth = max(entry[4] for entry in entries)
    gap = max(min_gap, max(max_width, max_depth) * margin_factor)
    cell_width = max_width + gap
    cell_depth = max_depth + gap
    columns = max(1, int(math.ceil(math.sqrt(len(entries)))))
    rows = max(1, int(math.ceil(len(entries) / float(columns))))
    for index, (group, center_x, center_y, _width, _depth) in enumerate(entries):
        col = index % columns
        row = index // columns
        target_x = (col - (columns - 1) * 0.5) * cell_width
        target_y = (row - (rows - 1) * 0.5) * cell_depth
        delta_x = target_x - center_x
        delta_y = target_y - center_y
        group_set = set(group)
        for obj in group:
            parent = getattr(obj, "parent", None)
            if parent is not None and parent in group_set:
                continue
            try:
                matrix = obj.matrix_world.copy()
                matrix.translation.x += delta_x
                matrix.translation.y += delta_y
                obj.matrix_world = matrix
            except Exception:
                pass
    try:
        bpy.context.view_layer.update()
    except Exception:
        pass


class UEVIEWER_OT_import_folder(bpy.types.Operator):
    """Batch import every .uemodel/.psk/.pskx model in a folder tree with each model's local textures and materials attached automatically; optionally import .psa animations"""
    bl_idname = "ueviewer.import_folder"
    bl_label = "Import All Models Folder (Auto Textures + PSA)"
    bl_options = {"REGISTER", "UNDO"}

    directory: StringProperty(subtype="DIR_PATH")
    filepath: StringProperty(subtype="FILE_PATH")

    mesh_scale: FloatProperty(
        name="Model Scale",
        description="Scale factor applied to imported geometry (1.0 = Unreal cm)",
        default=0.02,
        min=0.001,
        max=1000.0,
    )
    auto_setup_materials: BoolProperty(
        name="Auto Setup Materials",
        description="Automatically parse .mat files and textures to configure model viewer shaders",
        default=True,
    )
    animation_mode: EnumProperty(
        name="Animation Import",
        description="How animations (.psa) should be loaded during folder import",
        items=[
            ("SMART", "Smart / Fast (Deduplicated)", "Auto-detect and import unique sequences, prioritizing individual PSA clips and skipping redundant dumps"),
            ("NONE", "None (Fastest - Models Only)", "Skip PSA animations for blazing-fast, lightweight model import"),
            ("FIRST", "First Sequence Only", "Import only the first animation sequence (e.g. idle/reference pose)"),
            ("LIMIT", "Limit Sequence Count", "Import up to a maximum number of animation sequences"),
            ("ALL", "All Sequences (Heavy)", "Import every single animation sequence found in the PSA file"),
        ],
        default="SMART",
    )
    max_animations: IntProperty(
        name="Max Animations",
        description="Maximum number of animation sequences to import when in Limit mode",
        default=5,
        min=1,
        max=500,
    )
    auto_frame_view: BoolProperty(
        name="Auto Frame Viewport",
        description="Center and frame 3D viewport on imported models",
        default=True,
    )
    organize_collections: BoolProperty(
        name="Organize Collections",
        description="Create a root collection for the export folder and one child collection per model folder",
        default=True,
    )
    arrange_models: BoolProperty(
        name="Arrange Models Side-by-Side",
        description="Lay imported models out in a grid so every model is visible instead of overlapping at the origin",
        default=True,
    )

    def draw(self, context):
        layout = self.layout
        box = layout.box()
        box.label(text="Folder Import Options:", icon="SETTINGS")
        box.prop(self, "mesh_scale")
        box.prop(self, "auto_setup_materials")
        box.prop(self, "organize_collections")
        box.prop(self, "arrange_models")

        box = layout.box()
        box.label(text="Animations (.psa):", icon="ACTION")
        box.prop(self, "animation_mode")
        if self.animation_mode == "LIMIT":
            box.prop(self, "max_animations")

        box = layout.box()
        box.label(text="Viewport Options:", icon="VIEW3D")
        box.prop(self, "auto_frame_view")

    def invoke(self, context, event):
        props = getattr(context.scene, "ueviewer_props", None)
        if props:
            self.mesh_scale = props.mesh_scale
            self.auto_setup_materials = props.auto_setup_materials
            self.animation_mode = getattr(props, "animation_import_mode", "SMART")
            self.max_animations = getattr(props, "max_animations", 5)
            self.auto_frame_view = props.auto_frame_view

        context.window_manager.fileselect_add(self)
        return {"RUNNING_MODAL"}

    def execute(self, context):
        import time
        t_start = time.time()
        material_builder.clear_caches()

        folder = self.directory
        if not folder and self.filepath:
            folder = os.path.dirname(self.filepath) if os.path.isfile(self.filepath) else self.filepath
        elif folder and os.path.isfile(folder):
            folder = os.path.dirname(folder)

        if not folder or not os.path.isdir(folder):
            self.report({"ERROR"}, f"Invalid folder: {folder}")
            return {"CANCELLED"}

        props = getattr(context.scene, "ueviewer_props", None)
        if props:
            props.last_imported_folder = folder

        # Recursive scan up to depth 3 to find models and animations in subdirectories (Model/, Animations/, etc.)
        psk_files = []
        psa_files = []
        norm_folder = os.path.normpath(folder)
        base_depth = norm_folder.count(os.sep)
        for root, dirs, files in os.walk(norm_folder):
            if root.count(os.sep) - base_depth > 3:
                dirs.clear()
                continue
            for fname in sorted(files):
                low = fname.lower()
                if low.endswith((".uemodel", ".psk", ".pskx")):
                    psk_files.append(os.path.join(root, fname))
                elif low.endswith(".psa"):
                    psa_files.append(os.path.join(root, fname))

        if not psk_files and not psa_files:
            self.report({"WARNING"}, f"No .uemodel, .psk, .pskx, or .psa files found in {folder} or its subdirectories.")
            return {"CANCELLED"}

        if any(f.lower().endswith((".psk", ".pskx")) for f in psk_files) and not ensure_psk_importer_enabled():
            self.report(
                {"ERROR"},
                "Unreal PSK/PSA add-on is required for .psk/.pskx files! Install io_scene_psk_psa or import only .uemodel files."
            )
            bpy.ops.ueviewer.missing_psk_dialog("INVOKE_DEFAULT")
            return {"CANCELLED"}

        # Sort PSA files: individual clips first, composite dumps last
        def psa_sort_key(p):
            fname = os.path.basename(p).lower()
            is_skel = "skeleton" in fname or "_all" in fname
            size = os.path.getsize(p) if os.path.isfile(p) else 0
            return (1 if is_skel else 0, size)
        psa_files.sort(key=psa_sort_key)

        opts = material_builder.options_from_props(props)

        scale = self.mesh_scale
        auto_materials = self.auto_setup_materials
        auto_frame = self.auto_frame_view

        explicit_custom_dir = props.texture_dir if (props and props.texture_dir) else None

        # Shared fallback dirs (for textures/materials stored outside a model's own folder).
        root_search_dirs = material_builder.collect_search_directories(
            folder, custom_dir=explicit_custom_dir,
        )

        root_collection = None
        if bool(getattr(self, "organize_collections", True)):
            root_name = os.path.basename(os.path.normpath(folder)) or "UEViewer Export"
            try:
                scene_collection = context.scene.collection
                for child in scene_collection.children:
                    if child.name == root_name:
                        root_collection = child
                        break
                if root_collection is None:
                    root_collection = bpy.data.collections.new(root_name)
                    scene_collection.children.link(root_collection)
            except Exception as exc:
                print(f"[UEViewer] Could not create export collection: {exc}")
                root_collection = None

        all_imported_objs = []
        model_groups = []
        armatures_by_name = {}
        first_armature = None

        folder_base = os.path.basename(os.path.normpath(folder)).lower()
        psk_files.sort(key=lambda p: (0 if folder_base in os.path.basename(p).lower() else 1, -os.path.getsize(p)))

        import_errors = []

        for fpath in psk_files:
            try:
                # Resolve each model against its own folder first so duplicate
                # texture/material names in sibling export folders never cross over.
                search_dirs = material_builder.collect_search_directories(
                    fpath, custom_dir=explicit_custom_dir,
                )
                seen_dirs = {_normalized_abs_path(d) for d in search_dirs}
                for fallback_dir in root_search_dirs:
                    norm_dir = _normalized_abs_path(fallback_dir)
                    if norm_dir not in seen_dirs:
                        search_dirs.append(fallback_dir)
                        seen_dirs.add(norm_dir)

                new_objs, mesh_objs, arm_obj = import_model_file(
                    fpath,
                    context,
                    scale=scale,
                    auto_setup_materials=auto_materials,
                    options=opts,
                    custom_dir=explicit_custom_dir,
                    search_dirs=search_dirs,
                )
                group = _collect_model_group(new_objs)
                all_imported_objs.extend(group)
                model_groups.append(group)
                if root_collection is not None:
                    model_collection = _ensure_model_collection(
                        root_collection, fpath, folder,
                    )
                    _move_objects_to_collection(group, model_collection)
                base_no_ext = os.path.splitext(os.path.basename(fpath))[0].lower()
                if arm_obj:
                    arm_obj["ueviewer_folder"] = os.path.dirname(fpath)
                    armatures_by_name[base_no_ext] = arm_obj
                    if not first_armature:
                        first_armature = arm_obj
            except Exception as e:
                err_msg = f"Error importing {os.path.basename(fpath)}: {e}"
                print(f"[UEViewer] {err_msg}")
                import_errors.append(err_msg)

        if bool(getattr(self, "arrange_models", True)) and len(model_groups) > 1:
            _arrange_model_groups(model_groups)

        # Handle PSA animations based on animation_mode
        total_actions = 0
        if self.animation_mode != "NONE" and psa_files:
            smart_mode = (self.animation_mode == "SMART")
            arm_to_psas = {}
            for psa_p in psa_files:
                psa_base = os.path.splitext(os.path.basename(psa_p))[0].lower()
                target_arm = None
                for arm_key, arm_val in armatures_by_name.items():
                    if arm_key in psa_base or psa_base in arm_key:
                        target_arm = arm_val
                        break
                if not target_arm:
                    target_arm = first_armature
                if not target_arm:
                    target_arm = find_target_armature(context)

                if target_arm:
                    arm_to_psas.setdefault(target_arm, []).append(psa_p)

            for target_arm, arm_psa_list in arm_to_psas.items():
                try:
                    act_cnt, _ = import_psa_files_optimized(
                        arm_psa_list,
                        target_arm,
                        context,
                        skip_existing=True,
                        smart_filter=smart_mode,
                        animation_mode=self.animation_mode,
                        max_animations=self.max_animations if self.animation_mode == "LIMIT" else None,
                    )
                    total_actions += act_cnt
                except Exception as ex:
                    err_msg = f"Error importing PSAs for {target_arm.name}: {ex}"
                    print(f"[UEViewer] {err_msg}")
                    import_errors.append(err_msg)

        material_builder.clear_caches()

        if not all_imported_objs and total_actions == 0:
            err_summary = "; ".join(import_errors) if import_errors else f"Failed to import any meshes or animations from {folder}"
            self.report({"ERROR"}, err_summary)
            return {"CANCELLED"}

        if auto_frame and all_imported_objs:
            frame_viewport_on_objects(context, all_imported_objs)

        elapsed = time.time() - t_start
        msg = f"Successfully imported {len(psk_files)} model(s)"
        if total_actions > 0:
            msg += f" and {total_actions} animation(s)"
        msg += f" in {elapsed:.2f}s."
        if import_errors:
            msg += f" ({len(import_errors)} warning(s): see Console)"
        self.report({"INFO"}, msg)
        return {"FINISHED"}


class UEVIEWER_OT_setup_materials(bpy.types.Operator):
    """Auto-assign textures and setup shaders matching UEViewer model viewer on mesh(es)"""
    bl_idname = "ueviewer.setup_materials"
    bl_label = "Auto Setup Materials"
    bl_options = {"REGISTER", "UNDO"}

    all_objects: BoolProperty(
        name="Process All Mesh Objects",
        description="Apply shader setup to all mesh objects in scene instead of only selected",
        default=False,
    )

    def execute(self, context):
        props = context.scene.ueviewer_props
        opts = material_builder.options_from_props(props)

        targets = context.scene.objects if self.all_objects else context.selected_objects
        mesh_objs = [o for o in targets if o.type == "MESH"]

        if not mesh_objs:
            self.report({"WARNING"}, "No mesh objects selected to configure.")
            return {"CANCELLED"}

        total_mats = 0
        for obj in mesh_objs:
            search_dirs = material_builder.collect_search_directories(
                bpy.data.filepath,
                custom_dir=props.texture_dir if props.texture_dir else None
            )
            count = material_builder.setup_material_for_object(obj, search_dirs, opts)
            total_mats += count

        self.report({"INFO"}, f"Successfully configured {total_mats} material(s) on {len(mesh_objs)} object(s).")
        return {"FINISHED"}


class UEVIEWER_OT_setup_materials_from_folder(bpy.types.Operator):
    """Pick a UModel export directory to search and automatically apply materials"""
    bl_idname = "ueviewer.setup_materials_from_folder"
    bl_label = "Setup Materials from Folder"
    bl_options = {"REGISTER", "UNDO"}

    directory: StringProperty(subtype="DIR_PATH")

    def invoke(self, context, event):
        context.window_manager.fileselect_add(self)
        return {"RUNNING_MODAL"}

    def execute(self, context):
        folder = self.directory
        if not folder or not os.path.isdir(folder):
            self.report({"ERROR"}, f"Invalid folder: {folder}")
            return {"CANCELLED"}

        context.scene.ueviewer_props.texture_dir = folder
        bpy.ops.ueviewer.setup_materials()
        return {"FINISHED"}


class UEVIEWER_OT_update_shader_settings(bpy.types.Operator):
    """Apply shader tuning and rebuild enabled optional material features"""
    bl_idname = "ueviewer.update_shader_settings"
    bl_label = "Apply Shader Tuning"
    bl_options = {"REGISTER", "UNDO"}

    all_materials: BoolProperty(
        name="All Scene Materials",
        description="Apply tuning/features to all materials in scene instead of only selected objects",
        default=False,
    )

    def execute(self, context):
        props = context.scene.ueviewer_props
        opts = material_builder.options_from_props(props)

        # 1. Update shared normal converter node group
        material_builder.get_or_create_normal_converter_group(
            props.invert_normal_y,
            props.reconstruct_normal_z
        )

        # 2. Collect materials/objects to update
        mats_to_update = set()
        if self.all_materials:
            mats_to_update = set(bpy.data.materials)
            target_objects = [o for o in bpy.data.objects if o.type == "MESH"]
        else:
            target_objects = [o for o in context.selected_objects if o.type == "MESH"]
            for obj in target_objects:
                for slot in obj.material_slots:
                    if slot.material:
                        mats_to_update.add(slot.material)

        if not mats_to_update:
            self.report({"WARNING"}, "No materials found to update.")
            return {"CANCELLED"}

        count = 0
        for mat in mats_to_update:
            search_dirs = None
            raw_dirs = mat.get("ueviewer_search_dirs")
            if raw_dirs:
                try:
                    search_dirs = json.loads(raw_dirs)
                except Exception:
                    search_dirs = None
            rebuilt = False
            if search_dirs is not None:
                try:
                    rebuilt = material_builder.setup_material(mat, search_dirs, opts)
                except Exception as exc:
                    print(f"[UEViewer] Material rebuild failed for {mat.name}: {exc}")
                    rebuilt = False
            if rebuilt:
                count += 1
            elif material_builder.update_material_shader_params(mat, opts):
                count += 1

        try:
            try:
                from . import wuwa_material_nodes
            except ImportError:
                import wuwa_material_nodes
            for obj in target_objects:
                try:
                    wuwa_material_nodes.update_wuwa_outline_shell(obj, opts)
                except Exception as exc:
                    print(f"[UEViewer] WuWa outline update failed for {getattr(obj, 'name', '?')}: {exc}")
        except Exception as exc:
            print(f"[UEViewer] WuWa outline sync failed: {exc}")

        self.report({"INFO"}, f"Updated shader tuning on {count} material(s).")
        return {"FINISHED"}



class UEVIEWER_OT_frame_view(bpy.types.Operator):
    """Frame 3D Viewport to selected object(s)"""
    bl_idname = "ueviewer.frame_view"
    bl_label = "Frame Selected Model"
    bl_options = {"REGISTER"}

    def execute(self, context):
        targets = context.selected_objects
        if not targets and context.active_object:
            targets = [context.active_object]
        if not targets:
            self.report({"WARNING"}, "No objects selected to frame.")
            return {"CANCELLED"}
        frame_viewport_on_objects(context, targets)
        return {"FINISHED"}


class UEVIEWER_OT_toggle_bones_in_front(bpy.types.Operator):
    """Toggle bone visibility in-front for active armature or selected mesh's armature"""
    bl_idname = "ueviewer.toggle_bones_in_front"
    bl_label = "Toggle Bones In-Front"
    bl_options = {"REGISTER", "UNDO"}

    def execute(self, context):
        arm_obj = None
        if context.active_object:
            if context.active_object.type == "ARMATURE":
                arm_obj = context.active_object
            elif context.active_object.type == "MESH" and context.active_object.parent and context.active_object.parent.type == "ARMATURE":
                arm_obj = context.active_object.parent

        if not arm_obj:
            armatures = [o for o in context.scene.objects if o.type == "ARMATURE"]
            if armatures:
                arm_obj = armatures[0]

        if not arm_obj:
            self.report({"WARNING"}, "No armature found in selection or scene.")
            return {"CANCELLED"}

        arm_obj.show_in_front = not arm_obj.show_in_front
        state = "ON" if arm_obj.show_in_front else "OFF"
        self.report({"INFO"}, f"Bones In-Front set to {state} on '{arm_obj.name}'.")
        return {"FINISHED"}


class UEVIEWER_OT_shade_smooth(bpy.types.Operator):
    """Apply smooth shading to selected mesh object(s)"""
    bl_idname = "ueviewer.shade_smooth"
    bl_label = "Shade Smooth Mesh"
    bl_options = {"REGISTER", "UNDO"}

    def execute(self, context):
        selected_meshes = [o for o in context.selected_objects if o.type == "MESH"]
        if not selected_meshes and context.active_object and context.active_object.type == "MESH":
            selected_meshes = [context.active_object]

        if not selected_meshes:
            self.report({"WARNING"}, "No mesh objects selected.")
            return {"CANCELLED"}

        for obj in selected_meshes:
            for poly in obj.data.polygons:
                poly.use_smooth = True
            obj.data.update()
            if hasattr(obj.data, "use_auto_smooth"):
                obj.data.use_auto_smooth = True
                obj.data.auto_smooth_angle = math.radians(60.0)

        self.report({"INFO"}, f"Applied smooth shading to {len(selected_meshes)} mesh(es).")
        return {"FINISHED"}


class UEVIEWER_OT_select_animation(bpy.types.Operator):
    """Switch active animation on the current model to this clip"""
    bl_idname = "ueviewer.select_animation"
    bl_label = "Select Animation"
    bl_options = {"REGISTER", "UNDO"}

    action_name: StringProperty(name="Action Name")

    def execute(self, context):
        arm_obj = find_target_armature(context)
        if not arm_obj:
            self.report({"ERROR"}, "No Armature found. Please select an armature or imported model.")
            return {"CANCELLED"}

        act = bpy.data.actions.get(self.action_name)
        if not act:
            self.report({"ERROR"}, f"Action '{self.action_name}' not found.")
            return {"CANCELLED"}

        bind_action_to_armature(arm_obj, act, context)
        duration = int(act.frame_range[1] - act.frame_range[0]) + 1
        self.report(
            {"INFO"},
            f"Active animation: '{act.name}' ({duration} frames: {int(act.frame_range[0])}..{int(act.frame_range[1])}) on '{arm_obj.name}'."
        )
        return {"FINISHED"}


class UEVIEWER_OT_toggle_animation_play(bpy.types.Operator):
    """Toggle animation playback (Play / Pause) in 3D Viewport"""
    bl_idname = "ueviewer.toggle_animation_play"
    bl_label = "Play / Pause"
    bl_options = {"INTERNAL"}

    def execute(self, context):
        try:
            bpy.ops.screen.animation_play()
        except Exception as e:
            print(f"[UEViewer] animation_play error: {e}")
        return {"FINISHED"}


class UEVIEWER_OT_rewind_animation(bpy.types.Operator):
    """Rewind playhead to start frame"""
    bl_idname = "ueviewer.rewind_animation"
    bl_label = "Rewind"
    bl_options = {"INTERNAL"}

    def execute(self, context):
        context.scene.frame_current = context.scene.frame_start
        return {"FINISHED"}


class UEVIEWER_OT_reset_rest_pose(bpy.types.Operator):
    """Unbind active animation and reset model to default Rest Pose (T-Pose)"""
    bl_idname = "ueviewer.reset_rest_pose"
    bl_label = "Rest Pose"
    bl_options = {"REGISTER", "UNDO"}

    def execute(self, context):
        arm_obj = find_target_armature(context)
        if not arm_obj:
            self.report({"WARNING"}, "No armature found in selection or scene.")
            return {"CANCELLED"}

        reset_armature_to_rest_pose(arm_obj, context)
        self.report({"INFO"}, f"Reset '{arm_obj.name}' to default Rest / T-Pose.")
        return {"FINISHED"}


class UEVIEWER_OT_select_default_pose(bpy.types.Operator):
    """Reset armature to default Rest Pose (T-Pose) and unbind active animation"""
    bl_idname = "ueviewer.select_default_pose"
    bl_label = "Default T-Pose (Rest Pose)"
    bl_options = {"REGISTER", "UNDO"}

    def execute(self, context):
        arm_obj = find_target_armature(context)
        if not arm_obj:
            self.report({"WARNING"}, "No armature found in selection or scene.")
            return {"CANCELLED"}

        reset_armature_to_rest_pose(arm_obj, context)
        self.report({"INFO"}, f"Switched '{arm_obj.name}' to Default T-Pose (Rest Pose).")
        return {"FINISHED"}


class UEVIEWER_OT_save_custom_pose(bpy.types.Operator):
    """Save the current pose of the active armature as a reusable Custom Pose"""
    bl_idname = "ueviewer.save_custom_pose"
    bl_label = "Save Current Pose as Custom Pose"
    bl_options = {"REGISTER", "UNDO"}

    pose_name: StringProperty(
        name="Pose Name",
        description="Name for this custom pose",
        default="Custom_Pose",
    )

    def invoke(self, context, event):
        arm_obj = find_target_armature(context)
        if not arm_obj:
            self.report({"ERROR"}, "No Armature found. Please select an armature or imported model.")
            return {"CANCELLED"}

        base_name = "Custom_Pose"
        existing = {a.name for a in bpy.data.actions}
        if base_name in existing:
            i = 1
            while f"Custom_Pose_{i:02d}" in existing:
                i += 1
            self.pose_name = f"Custom_Pose_{i:02d}"
        else:
            self.pose_name = base_name

        return context.window_manager.invoke_props_dialog(self)

    def draw(self, context):
        layout = self.layout
        layout.prop(self, "pose_name")

    def execute(self, context):
        arm_obj = find_target_armature(context)
        if not arm_obj:
            self.report({"ERROR"}, "No Armature found. Please select an armature or imported model.")
            return {"CANCELLED"}

        p_name = self.pose_name.strip()
        if not p_name:
            p_name = "Custom_Pose"

        act = bpy.data.actions.new(name=p_name)
        act.use_fake_user = True
        act["ueviewer_is_pose"] = True
        act["ueviewer_target_armature"] = arm_obj.name

        # Blender 5.2 slot support
        if hasattr(act, "slots"):
            act.slots.new("OBJECT", arm_obj.name)

        if not arm_obj.animation_data:
            arm_obj.animation_data_create()

        arm_obj.animation_data.action = act
        if hasattr(arm_obj.animation_data, "action_slot") and hasattr(act, "slots") and act.slots:
            try:
                arm_obj.animation_data.action_slot = act.slots[0]
            except Exception:
                pass

        # Keyframe all pose bones at frame 0
        if arm_obj.pose and arm_obj.pose.bones:
            for pb in arm_obj.pose.bones:
                pb.keyframe_insert(data_path="location", frame=0)
                if pb.rotation_mode == "QUATERNION":
                    pb.keyframe_insert(data_path="rotation_quaternion", frame=0)
                elif pb.rotation_mode == "AXIS_ANGLE":
                    pb.keyframe_insert(data_path="rotation_axis_angle", frame=0)
                else:
                    pb.keyframe_insert(data_path="rotation_euler", frame=0)
                pb.keyframe_insert(data_path="scale", frame=0)

        context.scene.frame_current = 0
        context.scene.frame_start = 0
        context.scene.frame_end = 0

        if hasattr(context, "view_layer"):
            try:
                context.view_layer.update()
            except Exception:
                pass

        self.report({"INFO"}, f"Saved custom pose '{act.name}' on '{arm_obj.name}'.")
        return {"FINISHED"}


class UEVIEWER_OT_delete_animation(bpy.types.Operator):
    """Delete this animation clip or custom pose from the Blender file"""
    bl_idname = "ueviewer.delete_animation"
    bl_label = "Delete Animation"
    bl_options = {"REGISTER", "UNDO"}

    action_name: StringProperty(name="Action Name")

    def execute(self, context):
        act = bpy.data.actions.get(self.action_name)
        if not act:
            return {"CANCELLED"}

        arm_obj = find_target_armature(context)
        if arm_obj and arm_obj.animation_data and arm_obj.animation_data.action == act:
            reset_armature_to_rest_pose(arm_obj, context)

        bpy.data.actions.remove(act)
        self.report({"INFO"}, f"Deleted '{self.action_name}'.")
        return {"FINISHED"}


# -----------------------------------------------------------------------------
# Rigify & Face Panel Operators
# -----------------------------------------------------------------------------

class UEVIEWER_OT_generate_rigify_rig(bpy.types.Operator):
    """Generate a full Rigify rig (IK/FK hands, feet, spine, head) for the character armature"""
    bl_idname = "ueviewer.generate_rigify_rig"
    bl_label = "Generate Rigify Rig (IK Body)"
    bl_description = "Generate Rigify IK/FK controls (Hands, Feet, Spine, Head) for the character armature"
    bl_options = {"REGISTER", "UNDO"}

    @classmethod
    def poll(cls, context):
        return find_target_armature(context) is not None

    def execute(self, context):
        arm_obj = find_target_armature(context)
        if not arm_obj:
            self.report({"ERROR"}, "No suitable Armature found in selection or scene.")
            return {"CANCELLED"}

        if not rig_builder.ensure_rigify_enabled():
            self.report({"ERROR"}, "Rigify addon could not be enabled. Please enable Rigify in Blender Preferences.")
            return {"CANCELLED"}

        if not rig_builder.is_biped_armature(arm_obj):
            if arm_obj.name.startswith("RIG-"):
                self.report({"WARNING"}, f"Armature '{arm_obj.name}' is already a Rigify rig.")
                return {"CANCELLED"}
            self.report({"ERROR"}, f"Armature '{arm_obj.name}' does not contain required Biped bones for Rigify.")
            return {"CANCELLED"}

        try:
            rig_obj = rig_builder.generate_rigify_rig(arm_obj, context)
            self.report({"INFO"}, f"Successfully generated Rigify rig '{rig_obj.name}'.")
            return {"FINISHED"}
        except Exception as e:
            self.report({"ERROR"}, f"Rigify generation failed: {e}")
            import traceback
            traceback.print_exc()
            return {"CANCELLED"}


class UEVIEWER_OT_create_face_panel(bpy.types.Operator):
    """Create interactive on-face expression panel (Eyebrows, Eyes, Mouth) in the 3D viewport"""
    bl_idname = "ueviewer.create_face_panel"
    bl_label = "Create Interactive Face Panel"
    bl_description = "Add interactive 3D face panel controls (Eyes, Eyebrows, Mouth) in front of character face"
    bl_options = {"REGISTER", "UNDO"}

    @classmethod
    def poll(cls, context):
        return find_target_armature(context) is not None

    def execute(self, context):
        arm_obj = find_target_armature(context)
        if not arm_obj:
            self.report({"ERROR"}, "No suitable Armature found in selection or scene.")
            return {"CANCELLED"}

        rig_name = f"RIG-{arm_obj.name}"
        target_obj = bpy.data.objects.get(rig_name) or arm_obj

        try:
            success = rig_builder.create_face_panel(target_obj, context)
            if success:
                self.report({"INFO"}, f"Successfully created Face Panel on '{target_obj.name}'.")
                return {"FINISHED"}
            else:
                self.report({"WARNING"}, "Could not create Face Panel.")
                return {"CANCELLED"}
        except Exception as e:
            self.report({"ERROR"}, f"Face Panel creation failed: {e}")
            import traceback
            traceback.print_exc()
            return {"CANCELLED"}


class UEVIEWER_OT_full_rig_and_face(bpy.types.Operator):
    """Generate both Rigify IK body rig and interactive Face Panel in one click"""
    bl_idname = "ueviewer.full_rig_and_face"
    bl_label = "Full Rigify & Face Setup"
    bl_description = "One-click: generate Rigify IK body rig and construct interactive on-face expression panel"
    bl_options = {"REGISTER", "UNDO"}

    @classmethod
    def poll(cls, context):
        return find_target_armature(context) is not None

    def execute(self, context):
        arm_obj = find_target_armature(context)
        if not arm_obj:
            self.report({"ERROR"}, "No suitable Armature found in selection or scene.")
            return {"CANCELLED"}

        if not rig_builder.ensure_rigify_enabled():
            self.report({"ERROR"}, "Rigify addon could not be enabled. Please enable Rigify in Blender Preferences.")
            return {"CANCELLED"}

        try:
            if not arm_obj.name.startswith("RIG-") and rig_builder.is_biped_armature(arm_obj):
                rig_obj = rig_builder.generate_rigify_rig(arm_obj, context)
            else:
                rig_obj = arm_obj

            rig_builder.create_face_panel(rig_obj, context)
            self.report({"INFO"}, f"Successfully completed Full Rig & Face setup on '{rig_obj.name}'.")
            return {"FINISHED"}
        except Exception as e:
            self.report({"ERROR"}, f"Full rig setup failed: {e}")
            import traceback
            traceback.print_exc()
            return {"CANCELLED"}


class UEVIEWER_OT_toggle_rig_collection(bpy.types.Operator):
    """Toggle visibility of bone collection groups (Tweaks, Secondary bones, FK, Face Panel)"""
    bl_idname = "ueviewer.toggle_rig_collection"
    bl_label = "Toggle Rig Collection"
    bl_description = "Toggle visibility of bone collection groups"
    bl_options = {"REGISTER", "UNDO"}

    category: bpy.props.EnumProperty(
        name="Category",
        items=[
            ("TWEAK", "Tweak Bones", "Toggle limb and torso tweak bones and finger details"),
            ("SECONDARY", "Secondary Bones", "Toggle hair, cloth, skirt, breast, tail, and other secondary bones"),
            ("FK", "FK Bones", "Toggle FK arm and leg controls"),
            ("FACE", "Face Panel", "Toggle interactive face expression panel"),
        ],
        default="TWEAK"
    )

    @classmethod
    def poll(cls, context):
        return find_target_armature(context) is not None

    def execute(self, context):
        arm_obj = find_target_armature(context)
        if not arm_obj:
            self.report({"ERROR"}, "No active armature found.")
            return {"CANCELLED"}

        rig_name = f"RIG-{arm_obj.name}" if not arm_obj.name.startswith("RIG-") else arm_obj.name
        rig_obj = bpy.data.objects.get(rig_name) or arm_obj

        collections_map = {
            "TWEAK": ["Torso (Tweak)", "Fingers (Details)", "Arm.L (Tweak)", "Arm.R (Tweak)", "Leg.L (Tweak)", "Leg.R (Tweak)"],
            "SECONDARY": ["Hair 1", "Hair 2", "Cloth", "Skirt", "Breast / Tail", "Others"],
            "FK": ["Arm.L (FK)", "Arm.R (FK)", "Leg.L (FK)", "Leg.R (FK)"],
            "FACE": ["FacePanel"],
        }

        target_names = collections_map.get(self.category, [])
        cols_all = getattr(rig_obj.data, "collections_all", rig_obj.data.collections)
        
        matched = [cols_all.get(name) for name in target_names if cols_all.get(name) is not None]
        if not matched:
            self.report({"WARNING"}, f"No collections found on '{rig_obj.name}' for category '{self.category}'.")
            return {"CANCELLED"}

        any_visible = any(c.is_visible for c in matched)
        new_state = not any_visible
        for c in matched:
            c.is_visible = new_state

        state_str = "Visible" if new_state else "Hidden"
        cat_names = {"TWEAK": "Tweak Bones", "SECONDARY": "Secondary Bones", "FK": "FK Controls", "FACE": "Face Panel"}
        cat_title = cat_names.get(self.category, self.category)
        self.report({"INFO"}, f"{cat_title} set to {state_str}.")
        return {"FINISHED"}




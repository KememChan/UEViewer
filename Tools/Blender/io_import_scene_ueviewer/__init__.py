# -*- coding: utf-8 -*-
"""
UEViewer (UModel) Importer & Material Setup Addon for Blender
Automatically imports PSK/PSKX models, companion meshes, armature skeleton,
and sets up textures, shaders, and 3-point studio lighting matching UEViewer's model viewer.
"""

bl_info = {
    "name": "UEViewer / UModel Importer & Material Setup",
    "author": "Gildor / UEViewer Team",
    "version": (1, 4, 0),
    "blender": (2, 80, 0),
    "location": "3D View > Sidebar > UEViewer & File > Import > Unreal PSK/PSKX (UEViewer)",
    "description": "Auto-imports ActorX PSK/PSKX and UEFormat .uemodel models with 1-click automatic game material, texture, normal map, and studio lighting setup matching UEViewer's model viewer.",
    "category": "Import-Export",
}

import bpy
from bpy.props import (
    StringProperty,
    BoolProperty,
    EnumProperty,
    FloatProperty,
    IntProperty,
    FloatVectorProperty,
    PointerProperty,
)

from . import material_builder
from . import operators
from . import ui


def update_shader_live(self, context):
    """Callback to update shaders, normal maps, and materials in real time."""
    operators.apply_shader_tuning_live(context)


def update_material_features_live(self, context):
    """Callback to rebuild materials immediately when optional feature toggles change."""
    operators.apply_material_features_live(context, props=self)



class UEViewerSceneProperties(bpy.types.PropertyGroup):
    """Global addon settings stored per scene."""

    # 1. Model Import & Auto-Load Suite
    auto_setup_materials: BoolProperty(
        name="Auto Setup Materials & Shaders",
        description="Automatically parse .mat files and textures to configure model viewer shaders upon import",
        default=True,
    )
    auto_import_animations: BoolProperty(
        name="Auto Import Animations (.psa)",
        description="Automatically import matching .psa animation files in the folder onto the skeleton",
        default=True,
    )
    animation_import_mode: EnumProperty(
        name="Animation Import",
        description="How animations (.psa) should be loaded during folder and model imports",
        items=[
            ("SMART", "Smart / Fast (Deduplicated)", "Auto-detect and import unique sequences, prioritizing individual PSA clips and skipping redundant dumps"),
            ("NONE", "None (Fastest - Models Only)", "Skip PSA animations for blazing-fast, lightweight model import"),
            ("FIRST", "First Sequence Only", "Import only the first animation sequence (e.g. idle/reference pose)"),
            ("LIMIT", "Limit Sequence Count", "Import up to a specified maximum number of animation sequences"),
            ("ALL", "All Sequences (Heavy)", "Import every single animation sequence found in the PSA file"),
        ],
        default="SMART",
    )
    max_animations: bpy.props.IntProperty(
        name="Max Animations",
        description="Maximum number of animation sequences to import when in Limit mode",
        default=5,
        min=1,
        max=500,
    )
    auto_detect_folder_psa: BoolProperty(
        name="Auto-Detect Folder Animations",
        description="Scan folder and subdirectories for all matching .psa animation files upon import",
        default=True,
    )
    skip_existing_actions: BoolProperty(
        name="Skip Existing Actions",
        description="Skip animation sequences that already exist in Blender to avoid redundant computation and duplicate .001 actions",
        default=True,
    )
    last_imported_folder: StringProperty(
        name="Last Imported Folder",
        description="Directory of the most recently imported model or folder",
        default="",
        subtype="DIR_PATH",
    )
    auto_frame_view: BoolProperty(
        name="Auto Frame Viewport to Model",
        description="Automatically center and zoom the 3D viewport on the imported model",
        default=True,
    )
    import_sibling_meshes: BoolProperty(
        name="Auto Import Sibling Meshes",
        description="Automatically import other .psk/.pskx parts in the same folder (hair, weapons, gear) rigged to the shared skeleton",
        default=False,
    )
    import_bones: BoolProperty(
        name="Import Skeleton / Bones",
        description="Imports bones and skin weights as Blender Armature",
        default=True,
    )
    mesh_scale: FloatProperty(
        name="Model Scale",
        description="Scale factor applied to imported geometry (1.0 = Unreal cm)",
        default=0.02,
        min=0.001,
        max=1000.0,
    )

    # 2. Texture Directory Override
    texture_dir: StringProperty(
        name="Texture Directory",
        description="Optional custom folder to search for textures and .mat files (defaults to model folder)",
        subtype="DIR_PATH",
        default="",
    )

    # 3. Shader Tuning & Normal Maps
    realtime_shader_tuning: BoolProperty(
        name="Live Real-Time Tuning",
        description="Interactively update materials and normal maps in viewport as sliders are adjusted",
        default=True,
        update=update_shader_live,
    )
    invert_normal_y: BoolProperty(
        name="Invert Normal Y (DirectX)",
        description="Invert green channel on normal maps to match OpenGL / Blender tangent space",
        default=True,
        update=update_shader_live,
    )
    reconstruct_normal_z: BoolProperty(
        name="Reconstruct Normal Z (BC5)",
        description="Reconstruct Z normal component from X and Y for 2-channel BC5 / RG Unreal normal maps",
        default=True,
        update=update_shader_live,
    )
    workflow: EnumProperty(
        name="Workflow",
        description="Material shader workflow",
        items=[
            ("AUTO", "Auto Detect", "Detect PBR or Specular workflow from texture names and .mat metadata"),
            ("PBR", "PBR (Roughness/Metallic)", "Force modern UE4 Principled PBR workflow"),
            ("SPECULAR", "Classic Specular (UE1-3)", "Force classic Blinn-Phong Specular/Shininess workflow"),
        ],
        default="AUTO",
    )
    blend_method: EnumProperty(
        name="Alpha Blend Mode",
        description="Transparency blending method for transparent materials",
        items=[
            ("CLIP", "Alpha Clip", "Fast, crisp cutoff threshold suitable for foliage and hair cards"),
            ("HASHED", "Alpha Hashed", "Dithered transparency avoiding sorting issues in viewport"),
            ("BLEND", "Alpha Blend", "Smooth alpha blending"),
        ],
        default="CLIP",
        update=update_shader_live,
    )
    emissive_mult: FloatProperty(
        name="Emissive Multiplier",
        description="Brightness scale applied to emissive textures",
        default=1.0,
        min=0.0,
        max=50.0,
        update=update_shader_live,
    )
    specular_scale: FloatProperty(
        name="Specular Scale",
        description="Specular reflection scale matching UEViewer's Generic.ush (default 0.25)",
        default=0.25,
        min=0.0,
        max=1.0,
        subtype="FACTOR",
        update=update_shader_live,
    )
    roughness_offset: FloatProperty(
        name="Roughness Offset",
        description="Fine-tune overall material roughness (-0.5 to +0.5)",
        default=0.0,
        min=-0.5,
        max=0.5,
        subtype="FACTOR",
        update=update_shader_live,
    )
    enable_emission: BoolProperty(
        name="Emission / Glow",
        description="Include emissive/glow maps and emission output (off by default)",
        default=False,
        update=update_material_features_live,
    )
    enable_pbr_maps: BoolProperty(
        name="Roughness / Metallic / Specular Maps",
        description="Include roughness, metallic, specular, ORM/MRA and AO maps (off by default)",
        default=False,
        update=update_material_features_live,
    )
    enable_toon_fresnel: BoolProperty(
        name="Toon / Fresnel",
        description="Include toon/Fresnel shading plus hair/face/anisotropy helpers (off by default)",
        default=False,
        update=update_material_features_live,
    )
    enable_wet_rain: BoolProperty(
        name="Wet / Rain",
        description="Include wet mask, rain drop and drips modifiers (off by default)",
        default=False,
        update=update_material_features_live,
    )
    enable_fire_glitter: BoolProperty(
        name="Fire / Glitter",
        description="Include animated fire and glitter sparkle emissive graphs (off by default)",
        default=False,
        update=update_material_features_live,
    )
    enable_matcap: BoolProperty(
        name="Matcap",
        description="Include matcap texture shading (off by default)",
        default=False,
        update=update_material_features_live,
    )
    enable_reactor: BoolProperty(
        name="Reactor",
        description="Include Reactor/FlowLight emissive energy graph (off by default)",
        default=False,
        update=update_material_features_live,
    )
    enable_wuwa_outline: BoolProperty(
        name="WuWa Outline Shell",
        description="Create an inverted-hull outline object for WuWa character meshes (body, hair, face) during material setup",
        default=True,
        update=update_material_features_live,
    )

def menu_func_import(self, context):
    self.layout.operator(operators.UEVIEWER_OT_import_folder.bl_idname, text="Import All Models Folder (UEViewer with Auto Textures)")
    self.layout.operator(operators.UEVIEWER_OT_import_silverpalace.bl_idname, text="Silver Palace Model (UEViewer with Materials) (.uemodel, .psk, .pskx)")
    self.layout.operator(operators.UEVIEWER_OT_import_psk.bl_idname, text="Unreal PSK/PSKX (UEViewer with Materials) (.psk, .pskx)")
    self.layout.operator(operators.UEVIEWER_OT_import_psa.bl_idname, text="Unreal PSA Animation (UEViewer) (.psa)")


classes = (
    UEViewerSceneProperties,
    operators.UEVIEWER_OT_open_psk_addon_page,
    operators.UEVIEWER_OT_enable_psk_addon,
    operators.UEVIEWER_OT_missing_psk_dialog,
    operators.UEVIEWER_OT_import_silverpalace,
    operators.UEVIEWER_PG_archive_candidate,
    operators.UEVIEWER_OT_import_archive,
    operators.UEVIEWER_FH_archive,
    operators.UEVIEWER_OT_import_psk,
    operators.UEVIEWER_OT_import_psa,
    operators.UEVIEWER_OT_auto_detect_anims,
    operators.UEVIEWER_OT_import_folder,
    operators.UEVIEWER_OT_setup_materials,
    operators.UEVIEWER_OT_setup_materials_from_folder,
    operators.UEVIEWER_OT_update_shader_settings,
    operators.UEVIEWER_OT_select_animation,
    operators.UEVIEWER_OT_select_default_pose,
    operators.UEVIEWER_OT_save_custom_pose,
    operators.UEVIEWER_OT_toggle_animation_play,
    operators.UEVIEWER_OT_rewind_animation,
    operators.UEVIEWER_OT_reset_rest_pose,
    operators.UEVIEWER_OT_delete_animation,
    operators.UEVIEWER_OT_generate_rigify_rig,
    operators.UEVIEWER_OT_create_face_panel,
    operators.UEVIEWER_OT_full_rig_and_face,
    operators.UEVIEWER_OT_toggle_rig_collection,
    operators.UEVIEWER_OT_frame_view,
    operators.UEVIEWER_OT_toggle_bones_in_front,
    operators.UEVIEWER_OT_shade_smooth,
    ui.VIEW3D_PT_ueviewer_panel,
)


def register():
    for cls in classes:
        try:
            bpy.utils.register_class(cls)
        except (ValueError, RuntimeError):
            pass

    bpy.types.Scene.ueviewer_props = PointerProperty(type=UEViewerSceneProperties)
    try:
        bpy.types.TOPBAR_MT_file_import.append(menu_func_import)
    except Exception:
        pass


def unregister():
    try:
        bpy.types.TOPBAR_MT_file_import.remove(menu_func_import)
    except Exception:
        pass

    if hasattr(bpy.types.Scene, "ueviewer_props"):
        try:
            del bpy.types.Scene.ueviewer_props
        except Exception:
            pass

    for cls in reversed(classes):
        try:
            bpy.utils.unregister_class(cls)
        except Exception:
            pass


if __name__ == "__main__":
    register()

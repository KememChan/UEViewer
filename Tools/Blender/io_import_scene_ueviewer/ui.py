# -*- coding: utf-8 -*-
"""
Blender User Interface Panels for UEViewer Add-on
Provides a streamlined N-Panel in the 3D Viewport with 1-click model import,
external PSK/PSA add-on detection, shader tuning sliders, and viewport utilities.
"""

import bpy
from . import operators


class VIEW3D_PT_ueviewer_panel(bpy.types.Panel):
    """Sidebar Panel in 3D Viewport for UEViewer model and material management"""
    bl_label = "UEViewer Model & Shader Tools"
    bl_idname = "VIEW3D_PT_ueviewer_panel"
    bl_space_type = "VIEW_3D"
    bl_region_type = "UI"
    bl_category = "UEViewer"

    def draw(self, context):
        layout = self.layout
        props = context.scene.ueviewer_props
        is_avail, is_inst, mod_name = operators.get_psk_addon_status()

        # ---------------------------------------------------------------------
        # 0. External PSK/PSA Importer Dependency Check & Warning
        # ---------------------------------------------------------------------
        if not is_avail:
            box_warn = layout.box()
            box_warn.alert = True
            box_warn.label(text="PSK/PSA Add-on Required!", icon="ERROR")
            if is_inst:
                box_warn.label(text="io_scene_psk_psa is installed but disabled.", icon="INFO")
                box_warn.operator("ueviewer.enable_psk_addon", text="Enable PSK/PSA Add-on", icon="CHECKMARK")
            else:
                box_warn.label(text="Please install 'io_scene_psk_psa' first:", icon="INFO")
                box_warn.operator("ueviewer.open_psk_addon_page", text="Get from extensions.blender.org", icon="URL")
            layout.separator()

        # ---------------------------------------------------------------------
        # 1. Model & Animation Importer (1-Click Ready)
        # ---------------------------------------------------------------------
        box = layout.box()
        if is_avail:
            box.label(text="Model & Animation (io_scene_psk_psa)", icon="IMPORT")
        else:
            box.label(text="Model Importer (Add-on Not Enabled)", icon="CANCEL")

        col = box.column(align=True)
        col.scale_y = 1.3
        col.operator("import_scene.ueviewer_silverpalace", text="Import Silver Palace Model (.uemodel / .psk / .pskx)...", icon="MESH_DATA")
        col.operator("import_scene.ueviewer_archive", text="Smart Import Archive (.zip / .7z / .rar, or drag & drop)...", icon="PACKAGE")
        col.operator("import_scene.ueviewer_psk", text="Import Model (.psk / .pskx)", icon="MESH_DATA")
        col.operator("import_scene.ueviewer_psa", text="Import Animation (.psa)...", icon="ACTION")
        col.operator("ueviewer.auto_detect_animations", text="⚡ Auto-Detect Folder Animations", icon="ANIM_DATA")
        col.separator()
        col.operator("ueviewer.import_folder", text="Import All Models Folder (Auto Textures + PSA)...", icon="FILE_FOLDER")

        box_opts = box.box()
        box_opts.label(text="Auto-Load Settings (1-Click Suite):", icon="CHECKMARK")
        col_opts = box_opts.column(align=True)
        col_opts.prop(props, "auto_setup_materials")
        col_opts.prop(props, "animation_import_mode")
        if getattr(props, "animation_import_mode", "SMART") == "LIMIT":
            col_opts.prop(props, "max_animations")
        col_opts.prop(props, "auto_detect_folder_psa")
        col_opts.prop(props, "skip_existing_actions")
        col_opts.prop(props, "auto_frame_view")
        col_opts.prop(props, "import_sibling_meshes")
        col_opts.prop(props, "mesh_scale")

        # ---------------------------------------------------------------------
        # 2. Animation & Pose Library (Active Model)
        # ---------------------------------------------------------------------
        box_anim = layout.box()
        arm_obj = operators.find_target_armature(context)

        if arm_obj:
            box_anim.label(text=f"Animation & Pose Library: {arm_obj.name}", icon="ARMATURE_DATA")

            # Active clip / pose status
            active_act = arm_obj.animation_data.action if arm_obj.animation_data else None
            if active_act:
                if active_act.get("ueviewer_is_pose"):
                    box_anim.label(text=f"Active Pose: {active_act.name}", icon="POSE_HLT")
                else:
                    dur = int(active_act.frame_range[1] - active_act.frame_range[0]) + 1
                    box_anim.label(
                        text=f"Active Animation: {active_act.name} ({dur}f, {int(active_act.frame_range[0])}..{int(active_act.frame_range[1])})",
                        icon="PLAY",
                    )
            else:
                box_anim.label(text="Active: ⭐ Default T-Pose (Rest Pose)", icon="CHECKMARK")

            # Playback & quick controls bar
            row_ctrl = box_anim.row(align=True)
            row_ctrl.scale_y = 1.15
            row_ctrl.operator("ueviewer.rewind_animation", text="", icon="REW")
            row_ctrl.operator("ueviewer.toggle_animation_play", text="Play / Pause", icon="PLAY")
            row_ctrl.operator("ueviewer.select_default_pose", text="T-Pose", icon="POSE_HLT", depress=(active_act is None))

            # Custom pose creator
            row_save = box_anim.row(align=True)
            row_save.scale_y = 1.2
            row_save.operator("ueviewer.save_custom_pose", text="💾 Save Current Pose as Custom Pose...", icon="PLUS")

            # All actions for this armature
            arm_actions = operators.get_armature_actions(arm_obj)
            custom_poses = [a for a in arm_actions if a.get("ueviewer_is_pose", False)]
            imported_anims = [a for a in arm_actions if not a.get("ueviewer_is_pose", False)]

            col_list = box_anim.column(align=True)
            col_list.separator()
            col_list.label(text="Poses:", icon="POSE_HLT")

            # Default T-Pose (always accessible at top of list)
            row_t = col_list.row(align=True)
            row_t.scale_y = 1.25
            is_t_active = (active_act is None)
            row_t.operator(
                "ueviewer.select_default_pose",
                text="⭐ Default T-Pose (Rest Pose)",
                icon="CHECKMARK" if is_t_active else "RADIOBUT_OFF",
                depress=is_t_active,
            )

            # Custom Poses
            if custom_poses:
                for act in custom_poses:
                    row_pose = col_list.row(align=True)
                    row_pose.scale_y = 1.2
                    is_current = (active_act == act)
                    op_sel = row_pose.operator(
                        "ueviewer.select_animation",
                        text=f"🎭 {act.name}",
                        icon="CHECKMARK" if is_current else "RADIOBUT_OFF",
                        depress=is_current,
                    )
                    op_sel.action_name = act.name

                    op_del = row_pose.operator("ueviewer.delete_animation", text="", icon="X")
                    op_del.action_name = act.name

            # Imported Animations
            if imported_anims:
                col_anims = box_anim.column(align=True)
                col_anims.separator()
                col_anims.label(text=f"Imported Animations ({len(imported_anims)}):", icon="ANIM_DATA")

                for act in imported_anims:
                    row_act = col_anims.row(align=True)
                    row_act.scale_y = 1.2
                    is_current = (active_act == act)
                    dur = int(act.frame_range[1] - act.frame_range[0]) + 1

                    op_sel = row_act.operator(
                        "ueviewer.select_animation",
                        text=f"{act.name}  ({dur}f)",
                        icon="CHECKMARK" if is_current else "RADIOBUT_OFF",
                        depress=is_current,
                    )
                    op_sel.action_name = act.name

                    op_del = row_act.operator("ueviewer.delete_animation", text="", icon="X")
                    op_del.action_name = act.name
            else:
                col_empty = box_anim.column(align=True)
                col_empty.separator()
                col_empty.label(text="No animations loaded for this model.", icon="INFO")
                col_empty.operator("ueviewer.auto_detect_animations", text="⚡ Auto-Detect Folder Animations", icon="ANIM_DATA")
                col_empty.operator("import_scene.ueviewer_psa", text="Import PSA Animation...", icon="ACTION")

        else:
            box_anim.label(text="Animation & Pose Library", icon="ACTION")
            box_anim.label(text="No Armature selected (select model or rig)", icon="INFO")
            col_hint = box_anim.column(align=True)
            col_hint.operator("ueviewer.auto_detect_animations", text="⚡ Auto-Detect Folder Animations", icon="ANIM_DATA")
            col_hint.operator("import_scene.ueviewer_psa", text="Import PSA Animation...", icon="ACTION")

        # ---------------------------------------------------------------------
        # 3. Rigify & Face Rigging
        # ---------------------------------------------------------------------
        box_rig = layout.box()
        box_rig.label(text="Rigify & Face Rigging", icon="POSE_HLT")

        col_rig = box_rig.column(align=True)
        col_rig.scale_y = 1.2
        col_rig.operator("ueviewer.generate_rigify_rig", text="Rigify (IK Body)", icon="ARMATURE_DATA")
        col_rig.operator("ueviewer.create_face_panel", text="Face Setup", icon="OUTLINER_OB_MESH")

        rig_name = f"RIG-{arm_obj.name}" if (arm_obj and not arm_obj.name.startswith("RIG-")) else (arm_obj.name if arm_obj else "")
        target_rig = bpy.data.objects.get(rig_name) if rig_name else None

        if target_rig and hasattr(target_rig.data, "collections"):
            box_disp = box_rig.box()
            box_disp.label(text="Rig Display Controls", icon="HIDE_OFF")
            grid = box_disp.grid_flow(columns=2, align=True)

            cols_all = getattr(target_rig.data, "collections_all", target_rig.data.collections)

            def is_grp_visible(col_names):
                return any(cols_all.get(n) and cols_all.get(n).is_visible for n in col_names)

            tweak_vis = is_grp_visible(["Torso (Tweak)", "Fingers (Details)", "Arm.L (Tweak)", "Leg.L (Tweak)"])
            sec_vis = is_grp_visible(["Hair 1", "Cloth", "Skirt", "Breast / Tail", "Others"])
            fk_vis = is_grp_visible(["Arm.L (FK)", "Leg.L (FK)"])
            face_vis = is_grp_visible(["FacePanel"])

            op = grid.operator("ueviewer.toggle_rig_collection", text="Tweak Bones", icon="CHECKBOX_HLT" if tweak_vis else "CHECKBOX_DEHLT", depress=tweak_vis)
            op.category = "TWEAK"

            op = grid.operator("ueviewer.toggle_rig_collection", text="Secondary Bones", icon="CHECKBOX_HLT" if sec_vis else "CHECKBOX_DEHLT", depress=sec_vis)
            op.category = "SECONDARY"

            op = grid.operator("ueviewer.toggle_rig_collection", text="FK Controls", icon="CHECKBOX_HLT" if fk_vis else "CHECKBOX_DEHLT", depress=fk_vis)
            op.category = "FK"

            op = grid.operator("ueviewer.toggle_rig_collection", text="Face Panel", icon="CHECKBOX_HLT" if face_vis else "CHECKBOX_DEHLT", depress=face_vis)
            op.category = "FACE"

        if arm_obj:
            if arm_obj.name.startswith("RIG-"):
                box_rig.label(text=f"Active Rig: {arm_obj.name}", icon="CHECKMARK")
            else:
                box_rig.label(text=f"Target: {arm_obj.name}", icon="INFO")
        else:
            box_rig.label(text="Select character armature or mesh", icon="INFO")

        # ---------------------------------------------------------------------
        # 4. Material & Texture Tools
        # ---------------------------------------------------------------------
        box = layout.box()
        box.label(text="Material & Texture Tools", icon="MATERIAL")

        col = box.column(align=True)
        col.scale_y = 1.15
        col.operator("ueviewer.setup_materials", text="Auto Setup Selected Mesh", icon="RESTRICT_SELECT_OFF").all_objects = False
        col.operator("ueviewer.setup_materials", text="Auto Setup All Meshes", icon="SCENE_DATA").all_objects = True
        col.operator("ueviewer.setup_materials_from_folder", text="Setup from Folder...", icon="FILE_FOLDER")

        box.separator()
        box.label(text="Custom Search Directory:")
        box.prop(props, "texture_dir", text="")
        box.label(text="Leave blank to auto-locate from model/export root", icon="INFO")

        # ---------------------------------------------------------------------
        # 3. Shader Configuration & Tuning
        # ---------------------------------------------------------------------
        box = layout.box()
        box.label(text="Shader Tuning & Normal Maps", icon="SHADING_RENDERED")

        # Live Real-time toggle
        row_live = box.row(align=True)
        row_live.prop(props, "realtime_shader_tuning", text="Live Real-Time Tuning (Auto-Updates)", icon="RESTRICT_VIEW_OFF" if props.realtime_shader_tuning else "RESTRICT_VIEW_ON")

        col = box.column()
        col.prop(props, "invert_normal_y")
        col.prop(props, "reconstruct_normal_z")
        col.prop(props, "workflow")
        col.prop(props, "blend_method")
        col.prop(props, "emissive_mult")
        col.prop(props, "specular_scale", slider=True)
        col.prop(props, "roughness_offset", slider=True)

        col.separator()
        col.label(text="Optional Material Features (applied automatically):")
        col.prop(props, "enable_emission")
        col.prop(props, "enable_pbr_maps")
        col.prop(props, "enable_toon_fresnel")
        col.prop(props, "enable_wet_rain")
        col.prop(props, "enable_fire_glitter")
        col.prop(props, "enable_matcap")
        col.prop(props, "enable_reactor")
        col.prop(props, "enable_wuwa_outline")

        col.separator()
        row_btn = col.row(align=True)
        row_btn.operator("ueviewer.update_shader_settings", text="Apply to Selected", icon="FILE_REFRESH").all_materials = False
        row_btn.operator("ueviewer.update_shader_settings", text="Apply to All", icon="SCENE_DATA").all_materials = True

        # ---------------------------------------------------------------------
        # 4. Viewport & Rigging Utilities
        # ---------------------------------------------------------------------
        box = layout.box()
        box.label(text="Viewport & Rig Utilities", icon="VIEW3D")

        col = box.column(align=True)
        col.operator("ueviewer.frame_view", text="Frame Selected Model", icon="ZOOM_SELECTED")
        col.operator("ueviewer.toggle_bones_in_front", text="Toggle Bones In-Front", icon="ARMATURE_DATA")
        col.operator("ueviewer.shade_smooth", text="Shade Smooth Mesh", icon="SHADING_SOLID")

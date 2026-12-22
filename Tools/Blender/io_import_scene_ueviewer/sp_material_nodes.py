# -*- coding: utf-8 -*-
"""Minimal Silver Palace material node graph builder for Blender.

Imported materials intentionally contain only:
- the base color / diffuse texture,
- the normal map (with DirectX green inversion / BC5 Z reconstruction),
- alpha transparency.

No emission, toon/fresnel, wet/rain/drips, fire, glitter, matcap, MRA,
anisotropy, reactor or other procedural networks are created.
"""

import bpy

try:
    from . import material_builder
    from . import sp_material_spec as sp
except ImportError:
    import material_builder
    import sp_material_spec as sp

TUNING_GROUP_NAME = "UEViewer_SP_Tuning"


def _new_node(nt, node_type, name=None, label=None, loc=(0, 0)):
    node = nt.nodes.new(node_type)
    if name:
        node.name = name
        node.label = label or name
    elif label:
        node.label = label
    try:
        node.location = loc
    except Exception:
        pass
    return node


def _is_socket(value):
    return value is not None and hasattr(value, "node") and hasattr(value, "links")


def _set_or_link(nt, socket, value):
    if socket is None or value is None:
        return
    if _is_socket(value):
        nt.links.new(value, socket)
    else:
        try:
            socket.default_value = value
        except Exception:
            if isinstance(value, (tuple, list)):
                if len(value) == 3:
                    socket.default_value = (value[0], value[1], value[2], 1.0)
                elif len(value) == 4:
                    socket.default_value = (value[0], value[1], value[2])


def _texture(nt, role, spec, search_dirs, loc=(0, 0)):
    texture_name = spec.find_texture(role)
    if not texture_name:
        return None
    try:
        path = material_builder.find_texture_file(texture_name, search_dirs)
    except Exception:
        path = None
    if not path:
        return None
    try:
        image = material_builder.load_image(path, is_color=(role == sp.ROLE_BASE_MAP))
    except Exception:
        image = None
    if image is None:
        return None
    node = _new_node(nt, "ShaderNodeTexImage", name="SP_Tex_" + role, label=texture_name, loc=loc)
    node.image = image
    try:
        node["ueviewer_sp_role"] = role
    except Exception:
        pass
    return node


def _math(nt, op, a, b=None, clamp=False, name=None, loc=(0, 0)):
    node = _new_node(nt, "ShaderNodeMath", name=name, loc=loc)
    node.operation = op
    try:
        node.use_clamp = clamp
    except Exception:
        pass
    _set_or_link(nt, node.inputs[0], a)
    if b is not None:
        _set_or_link(nt, node.inputs[1], b)
    return node.outputs[0]


def _apply_material_state(material, spec, options, has_alpha):
    try:
        material.use_backface_culling = not bool(spec.two_sided)
    except Exception:
        pass
    masked = bool(spec.is_masked or spec.blend_mode == "masked")
    translucent = spec.blend_mode in (
        "translucent", "additive", "alpha_composite", "dithered_translucent",
    )
    if not has_alpha:
        blend = "OPAQUE"
    elif masked:
        blend = getattr(options, "blend_method", "CLIP") or "CLIP"
    elif translucent:
        blend = "BLEND"
        if getattr(options, "blend_method", "CLIP") not in ("CLIP", None, ""):
            blend = options.blend_method
    else:
        blend = getattr(options, "blend_method", "CLIP") or "CLIP"
    if hasattr(material, "blend_method"):
        try:
            material.blend_method = blend
        except Exception:
            pass
    if hasattr(material, "shadow_method"):
        try:
            material.shadow_method = blend
        except Exception:
            pass
    if hasattr(material, "surface_render_method"):
        try:
            material.surface_render_method = "BLENDED" if blend == "BLEND" else "DITHERED"
        except Exception:
            pass
    try:
        material["ueviewer_sp_default_blend"] = "BLEND" if translucent and not masked else ("CLIP" if masked else "OPAQUE")
        material["ueviewer_sp_has_alpha"] = bool(has_alpha)
    except Exception:
        pass


def build_silverpalace_material(material, spec, search_dirs, options):
    """Build a minimal Principled material: base color texture, normal map, alpha only."""
    if material is None or spec is None:
        return False
    material.use_nodes = True
    nt = material.node_tree
    nt.nodes.clear()

    out_node = _new_node(nt, "ShaderNodeOutputMaterial", name="SP_Output", loc=(600, 0))
    bsdf = _new_node(nt, "ShaderNodeBsdfPrincipled", name="SP_Principled", loc=(200, 0))
    nt.links.new(bsdf.outputs["BSDF"], out_node.inputs["Surface"])
    material_builder.disable_principled_emission(nt, bsdf)

    # Base color texture only.
    base_node = _texture(nt, sp.ROLE_BASE_MAP, spec, search_dirs, loc=(-600, 200))
    base_color_sock = material_builder.get_principled_socket(bsdf, ["Base Color", "BaseColor"])
    if base_node is not None and base_color_sock is not None:
        nt.links.new(base_node.outputs["Color"], base_color_sock)
    elif base_color_sock is not None:
        try:
            base_color_sock.default_value = (0.8, 0.8, 0.8, 1.0)
        except Exception:
            pass

    # Normal map only (no jitter normal or other modulation).
    normal_node = _texture(nt, sp.ROLE_NORMAL_MAP, spec, search_dirs, loc=(-900, -300))
    normal_sock = material_builder.get_principled_socket(bsdf, ["Normal"])
    if normal_node is not None and normal_sock is not None:
        try:
            ng = material_builder.get_or_create_normal_converter_group(
                getattr(options, "invert_normal_y", True),
                getattr(options, "reconstruct_normal_z", True),
            )
            conv = _new_node(nt, "ShaderNodeGroup", name="SP_NormalConverter", loc=(-550, -300))
            conv.node_tree = ng
            nmap = _new_node(nt, "ShaderNodeNormalMap", name="SP_NormalMap", loc=(-200, -300))
            nmap.space = "TANGENT"
            nt.links.new(normal_node.outputs["Color"], conv.inputs["Color"])
            nt.links.new(conv.outputs["Color"], nmap.inputs["Color"])
            nt.links.new(nmap.outputs["Normal"], normal_sock)
        except Exception:
            pass

    # Transparency / alpha only.
    alpha_sock = material_builder.get_principled_socket(bsdf, ["Alpha"])
    masked_or_translucent = bool(
        spec.is_masked or spec.blend_mode in (
            "masked", "translucent", "additive", "alpha_composite", "dithered_translucent",
        )
    )
    has_alpha = False
    if alpha_sock is not None and masked_or_translucent:
        alpha_source = base_node.outputs.get("Alpha") if base_node is not None else None
        if alpha_source is None:
            alpha_source = 1.0
        opacity = float(spec.get_scalar("OpacityStrength", 1.0))
        if opacity != 1.0:
            alpha_source = _math(
                nt, "MULTIPLY", alpha_source, opacity, clamp=True,
                name="SP_OpacityStrength", loc=(-350, 450),
            )
        _set_or_link(nt, alpha_sock, alpha_source)
        has_alpha = True

    _apply_material_state(material, spec, options, has_alpha)

    try:
        material["ueviewer_sp_material"] = 1
        material["ueviewer_sp_master"] = spec.master
        material["ueviewer_sp_blend_mode"] = spec.blend_mode
        material["ueviewer_sp_is_masked"] = bool(spec.is_masked)
        material["ueviewer_sp_two_sided"] = bool(spec.two_sided)
    except Exception:
        pass
    return True


def update_sp_material_tuning(material, options):
    """Update only normal-converter wiring and transparency blend mode."""
    if material is None or not getattr(material, "use_nodes", False) or not material.node_tree:
        return False
    nt = material.node_tree
    updated = False

    try:
        invert_y = getattr(options, "invert_normal_y", True)
        reconstruct_z = getattr(options, "reconstruct_normal_z", True)
        ng = bpy.data.node_groups.get("UEViewer_Normal_Converter")
        if ng is not None:
            material_builder.rebuild_normal_converter_group_nodes(ng, invert_y, reconstruct_z)
            updated = True
        for node in nt.nodes:
            if node.type == "GROUP" and node.name == "SP_NormalConverter":
                if ng is None:
                    ng = material_builder.get_or_create_normal_converter_group(invert_y, reconstruct_z)
                node.node_tree = ng
                updated = True
    except Exception:
        pass

    blend_mode = getattr(options, "blend_method", None)
    has_alpha = bool(material.get("ueviewer_sp_has_alpha", False))
    if has_alpha and blend_mode:
        default_blend = material.get("ueviewer_sp_default_blend", "CLIP")
        blend = blend_mode
        if default_blend == "BLEND" and blend_mode == "CLIP":
            blend = "BLEND"
        if hasattr(material, "blend_method"):
            try:
                material.blend_method = blend
                updated = True
            except Exception:
                pass
        if hasattr(material, "shadow_method"):
            try:
                material.shadow_method = blend
            except Exception:
                pass
        if hasattr(material, "surface_render_method"):
            try:
                material.surface_render_method = "BLENDED" if blend == "BLEND" else "DITHERED"
            except Exception:
                pass
    return updated

# -*- coding: utf-8 -*-
"""Wuthering Waves material node graph builder for Blender.

Builds a Principled BSDF graph from a resolved WuWa SPMaterialSpec:
base/PBR channels, WuWa normal reconstruction (R/G normal XY, B metallic,
A roughness), explicit masked alpha clipping, and a generic parameter-only
fallback. Feature builders for ramp, matcap, hair, face, eye and effects
extend this base graph.
"""

import os
import bpy

try:
    from . import material_builder
    from . import sp_material_spec as sp
    from . import sp_material_nodes as spn
except ImportError:
    import material_builder
    import sp_material_spec as sp
    import sp_material_nodes as spn

# WuWa texture roles loaded as sRGB color data; every other role is linear data.
_WUWA_COLOR_ROLES = {
    sp.ROLE_BASE_MAP,
    sp.ROLE_RAMP,
    sp.ROLE_MATCAP,
    sp.ROLE_EYE_HIGHLIGHT,
    sp.ROLE_SECOND_MAP,
    sp.ROLE_DETAIL_MAP,
    sp.ROLE_FX_MAP,
}

_WUWA_TRANSLUCENT_BLENDS = {
    "translucent",
    "additive",
    "alpha_composite",
    "dithered_translucent",
    "modulate",
    "modulate_and_add",
    "soft_masked",
}

_WUWA_TEXTURE_NODE_SUFFIX = {
    sp.ROLE_BASE_MAP: "base",
    sp.ROLE_NORMAL_MAP: "normal",
}


def _wuwa_texture(nt, role, spec, search_dirs, is_color, loc=(0, 0)):
    """Load one WuWa role texture with correct color space and channel-packed alpha."""
    if nt is None or spec is None or not role:
        return None
    try:
        texture_name = spec.find_texture(role)
    except Exception:
        texture_name = None
    if not texture_name:
        return None
    try:
        path = material_builder.find_texture_file(texture_name, search_dirs)
    except Exception:
        path = None
    if not path:
        return None
    try:
        image = material_builder.load_image(path, is_color=bool(is_color))
    except Exception:
        image = None
    if image is None:
        return None
    if hasattr(image, "colorspace_settings"):
        try:
            image.colorspace_settings.name = "sRGB" if is_color else "Non-Color"
        except Exception:
            pass
    if hasattr(image, "alpha_mode"):
        try:
            image.alpha_mode = "CHANNEL_PACKED"
        except Exception:
            pass
    suffix = _WUWA_TEXTURE_NODE_SUFFIX.get(role, role)
    node = spn._new_node(
        nt, "ShaderNodeTexImage", name="WUWA_Tex_" + suffix,
        label=texture_name, loc=loc,
    )
    node.image = image
    try:
        node["ueviewer_wuwa_role"] = role
    except Exception:
        pass
    return node


def _resolve_wuwa_blend(spec, options):
    """Return (masked, translucent, blend_mode) for a WuWa spec."""
    blend_mode = getattr(spec, "blend_mode", "opaque") or "opaque"
    masked = bool(getattr(spec, "is_masked", False) or blend_mode == "masked")
    translucent = (not masked) and blend_mode in _WUWA_TRANSLUCENT_BLENDS
    return masked, translucent, blend_mode


def _apply_wuwa_material_state(material, spec, options, has_alpha):
    """Apply backface culling, blend/surface state and WuWa marker properties."""
    if material is None or spec is None:
        return
    try:
        material.use_backface_culling = not bool(getattr(spec, "two_sided", False))
    except Exception:
        pass
    masked, translucent, blend_mode = _resolve_wuwa_blend(spec, options)
    clip = max(0.0, min(1.0, float(getattr(spec, "opacity_mask_clip", 0.333))))
    if masked:
        blend = getattr(options, "blend_method", "CLIP") or "CLIP"
        render_method = "DITHERED"
    elif translucent:
        blend = "BLEND"
        render_method = "BLENDED"
    else:
        blend = "OPAQUE"
        render_method = "DITHERED"
    for attr, value in (
        ("blend_method", blend),
        ("shadow_method", blend),
        ("surface_render_method", render_method),
    ):
        if hasattr(material, attr):
            try:
                setattr(material, attr, value)
            except Exception:
                pass
    if masked and hasattr(material, "alpha_threshold"):
        try:
            material.alpha_threshold = clip
        except Exception:
            pass
    try:
        material["ueviewer_wuwa_material"] = 1
        material["ueviewer_wuwa_family"] = getattr(
            spec, "wuwa_family", sp.WUWA_FAMILY_UNKNOWN
        )
        material["ueviewer_wuwa_has_alpha"] = bool(has_alpha)
        material["ueviewer_wuwa_is_masked"] = bool(masked)
        material["ueviewer_wuwa_is_translucent"] = bool(translucent)
        material["ueviewer_wuwa_blend_mode"] = blend_mode
        material["ueviewer_wuwa_opacity_clip"] = clip
        material["ueviewer_wuwa_two_sided"] = bool(getattr(spec, "two_sided", False))
    except Exception:
        pass


def _build_wuwa_base_color(nt, bsdf, spec, search_dirs):
    base_sock = material_builder.get_principled_socket(bsdf, ["Base Color", "BaseColor"])
    base_node = _wuwa_texture(
        nt, sp.ROLE_BASE_MAP, spec, search_dirs, True, loc=(-780, 300),
    )
    if base_node is not None:
        if base_sock is not None:
            spn._set_or_link(nt, base_sock, base_node.outputs["Color"])
        return base_node
    base_value = spec.get_vector("BaseColorTint", None)
    if base_value is None:
        base_value = spec.get_vector("BaseColor", None)
    if base_value is None:
        base_value = (0.8, 0.8, 0.8, 1.0)
    if base_sock is not None:
        spn._set_or_link(nt, base_sock, base_value)
    return None


def _build_wuwa_normal_and_pbr(nt, bsdf, spec, search_dirs, options):
    normal_tex = _wuwa_texture(
        nt, sp.ROLE_NORMAL_MAP, spec, search_dirs, False, loc=(-1120, -320),
    )
    if normal_tex is None:
        return
    sep, r_sock, g_sock, b_sock = spn._separate_color(
        nt, normal_tex.outputs["Color"], name="WUWA_PbrSeparate", loc=(-820, -320),
    )
    # Blender's ShaderNodeSeparateColor has only R/G/B outputs and its Color
    # input drops alpha, so roughness alpha must come from the image node.
    # load_image sets alpha_mode="CHANNEL_PACKED" so this is raw A data.
    a_sock = normal_tex.outputs["Alpha"]

    # DirectX -> OpenGL green inversion. Keep a dedicated node so live tuning
    # can toggle inversion without rebuilding the graph.
    invert_y = bool(getattr(options, "invert_normal_y", True))
    inv = spn._new_node(nt, "ShaderNodeMath", name="WUWA_InvertG", loc=(-640, -420))
    inv.operation = "SUBTRACT" if invert_y else "ADD"
    spn._set_or_link(nt, inv.inputs[0], 1.0 if invert_y else 0.0)
    spn._set_or_link(nt, inv.inputs[1], g_sock)
    g_sig = inv.outputs[0]

    x = spn._math(nt, "MULTIPLY_ADD", r_sock, 2.0, -1.0, name="WUWA_NormalX", loc=(-460, -300))
    y = spn._math(nt, "MULTIPLY_ADD", g_sig, 2.0, -1.0, name="WUWA_NormalY", loc=(-460, -420))
    x2 = spn._math(nt, "MULTIPLY", x, x, name="WUWA_NormalX2", loc=(-300, -300))
    y2 = spn._math(nt, "MULTIPLY", y, y, name="WUWA_NormalY2", loc=(-300, -420))
    sum_xy = spn._math(nt, "ADD", x2, y2, name="WUWA_NormalXY2", loc=(-140, -360))
    one_minus = spn._math(nt, "SUBTRACT", 1.0, sum_xy, name="WUWA_NormalOneMinusXY2", loc=(0, -360))
    clamped = spn._math(nt, "MAXIMUM", one_minus, 0.0001, name="WUWA_NormalZ2Clamp", loc=(140, -360))
    z = spn._math(nt, "SQRT", clamped, name="WUWA_NormalZ", loc=(280, -360))
    z_encoded = spn._math(nt, "MULTIPLY_ADD", z, 0.5, 0.5, name="WUWA_NormalZEncode", loc=(420, -360))
    # R/G are already 0..1 tangent XY (G optionally inverted); Z is reconstructed.
    # B is metallic and must never feed normal Z.
    combined = spn._combine_xyz(
        nt, r_sock, g_sig, z_encoded, name="WUWA_NormalReconstruct", loc=(560, -360),
    )
    normal_map = spn._new_node(nt, "ShaderNodeNormalMap", name="WUWA_NormalMap", loc=(720, -360))
    try:
        normal_map.space = "TANGENT"
    except Exception:
        pass
    spn._set_or_link(nt, normal_map.inputs["Color"], combined)
    normal_sock = material_builder.get_principled_socket(bsdf, ["Normal"])
    if normal_sock is not None:
        spn._set_or_link(nt, normal_sock, normal_map.outputs["Normal"])

    metal_sock = material_builder.get_principled_socket(bsdf, ["Metallic"])
    if metal_sock is not None:
        pbr_rate = spec.get_scalar("PBRRateIntensity", None)
        if pbr_rate is not None:
            metal_sig = spn._math(
                nt, "MULTIPLY", b_sock, float(pbr_rate), clamp=True,
                name="WUWA_PBRRateIntensity", loc=(140, -220),
            )
        else:
            metal_sig = b_sock
        spn._set_or_link(nt, metal_sock, metal_sig)

    rough_sock = material_builder.get_principled_socket(bsdf, ["Roughness"])
    if rough_sock is not None:
        # Shared WuWa formula: roughness = clamp(A, 0.05, 1.0).
        rough_min = spn._math(
            nt, "MAXIMUM", a_sock, 0.05,
            name="WUWA_RoughnessClampMin", loc=(140, -500),
        )
        rough_sig = spn._math(
            nt, "MINIMUM", rough_min, 1.0,
            name="WUWA_RoughnessClampMax", loc=(300, -500),
        )
        spn._set_or_link(nt, rough_sock, rough_sig)


def _build_wuwa_alpha(nt, bsdf, spec, options, base_node):
    masked, translucent, _blend_mode = _resolve_wuwa_blend(spec, options)
    has_alpha = bool(masked or translucent)
    alpha_sock = material_builder.get_principled_socket(bsdf, ["Alpha"])
    if alpha_sock is None:
        return has_alpha
    if not has_alpha:
        try:
            alpha_sock.default_value = 1.0
        except Exception:
            pass
        return False
    alpha_source = base_node.outputs["Alpha"] if base_node is not None else 1.0
    opacity = spec.get_scalar("OpacityIntensity", None)
    if opacity is None:
        opacity = spec.get_scalar("OpacityStrength", None)
    if opacity is None:
        opacity = 1.0
    if float(opacity) != 1.0:
        alpha_source = spn._math(
            nt, "MULTIPLY", alpha_source, float(opacity), clamp=True,
            name="WUWA_OpacityStrength", loc=(-40, 540),
        )
    if masked:
        threshold = max(0.0, min(1.0, float(getattr(spec, "opacity_mask_clip", 0.333))))
        # Explicit greater-than clip keeps masked cloth crisp under Blender 4.2's
        # DITHERED render method instead of letting fractional alpha ghost through.
        alpha_source = spn._math(
            nt, "GREATER_THAN", alpha_source, threshold,
            name="WUWA_AlphaClip", loc=(150, 540),
        )
    spn._set_or_link(nt, alpha_sock, alpha_source)
    return True


def build_wuwa_material(material, spec, search_dirs, options):
    """Build the base WuWa node graph for a resolved SPMaterialSpec."""
    if material is None or spec is None:
        return False
    material.use_nodes = True
    nt = material.node_tree
    nt.nodes.clear()

    out_node = spn._new_node(nt, "ShaderNodeOutputMaterial", name="WUWA_Output", loc=(1100, 0))
    bsdf = spn._new_node(nt, "ShaderNodeBsdfPrincipled", name="WUWA_Principled", loc=(680, 0))
    nt.links.new(bsdf.outputs["BSDF"], out_node.inputs["Surface"])
    material_builder.disable_principled_emission(nt, bsdf)

    base_node = _build_wuwa_base_color(nt, bsdf, spec, search_dirs)
    _build_wuwa_normal_and_pbr(nt, bsdf, spec, search_dirs, options)
    has_alpha = _build_wuwa_alpha(nt, bsdf, spec, options, base_node)
    _apply_wuwa_material_state(material, spec, options, has_alpha)
    return True


def update_wuwa_material_tuning(material, options):
    """Live-update WuWa blend state, alpha threshold and normal green inversion."""
    if material is None or not getattr(material, "use_nodes", False) or not material.node_tree:
        return False
    nt = material.node_tree
    masked = bool(material.get("ueviewer_wuwa_is_masked", False))
    translucent = bool(material.get("ueviewer_wuwa_is_translucent", False))
    if "ueviewer_wuwa_two_sided" in material:
        try:
            material.use_backface_culling = not bool(material.get("ueviewer_wuwa_two_sided", False))
        except Exception:
            pass
    if masked:
        blend = getattr(options, "blend_method", "CLIP") or "CLIP"
        render_method = "DITHERED"
    elif translucent:
        blend = "BLEND"
        render_method = "BLENDED"
    else:
        blend = "OPAQUE"
        render_method = "DITHERED"
    for attr, value in (
        ("blend_method", blend),
        ("shadow_method", blend),
        ("surface_render_method", render_method),
    ):
        if hasattr(material, attr):
            try:
                setattr(material, attr, value)
            except Exception:
                pass
    if masked and hasattr(material, "alpha_threshold"):
        clip = material.get("ueviewer_wuwa_opacity_clip", None)
        if clip is not None:
            try:
                material.alpha_threshold = max(0.0, min(1.0, float(clip)))
            except Exception:
                pass

    invert_y = bool(getattr(options, "invert_normal_y", True))
    for node in nt.nodes:
        if getattr(node, "name", "") == "WUWA_InvertG":
            try:
                node.operation = "SUBTRACT" if invert_y else "ADD"
                node.inputs[0].default_value = 1.0 if invert_y else 0.0
            except Exception:
                pass
    return True

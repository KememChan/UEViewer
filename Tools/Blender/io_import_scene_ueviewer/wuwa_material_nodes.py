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

_WUWA_LIGHT_GROUP_NAME = "UEViewer_WuWa_LightDirection"
# Authoritative viewer default light direction (yaw 45 deg, pitch 35 deg).
DEFAULT_LIGHT_DIRECTION = (0.57922797, 0.57922797, 0.57357644)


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


WUWA_MASK_EDGE_CLIP = 0.02


def _wuwa_effective_mask_clip(spec):
    """Cap the nominal WuWa mask threshold so ~0.4-alpha texel edges do not erode."""
    raw = max(0.0, min(1.0, float(getattr(spec, "opacity_mask_clip", 0.333))))
    return min(raw, WUWA_MASK_EDGE_CLIP)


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
    family = getattr(spec, "wuwa_family", sp.WUWA_FAMILY_UNKNOWN)
    masked, translucent, blend_mode = _resolve_wuwa_blend(spec, options)
    if family == sp.WUWA_FAMILY_STENCIL:
        # Stencil materials are always fully transparent and never occlude.
        masked = False
        translucent = True
    clip = _wuwa_effective_mask_clip(spec)
    if not has_alpha:
        blend = "OPAQUE"
        render_method = "DITHERED"
    elif masked:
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
    base_node = _wuwa_texture(
        nt, sp.ROLE_BASE_MAP, spec, search_dirs, True, loc=(-780, 300),
    )
    if base_node is not None:
        return base_node, base_node.outputs["Color"]
    base_value = spec.get_vector("BaseColorTint", None)
    if base_value is None:
        base_value = spec.get_vector("BaseColor", None)
    if base_value is None:
        base_value = (0.8, 0.8, 0.8, 1.0)
    return None, spn._rgba(base_value, (0.8, 0.8, 0.8, 1.0))


def _build_wuwa_normal_and_pbr(nt, bsdf, spec, search_dirs, options, enable_pbr=True):
    normal_tex = _wuwa_texture(
        nt, sp.ROLE_NORMAL_MAP, spec, search_dirs, False, loc=(-1120, -320),
    )
    if normal_tex is None:
        return None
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

    if enable_pbr:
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
    # Normal Map output is the reconstructed world-space normal used by BSDF;
    # toon/ramp/hair/face lighting must evaluate N from this same post-map normal.
    return normal_map.outputs["Normal"]


def _build_wuwa_alpha(nt, bsdf, spec, options, base_node):
    masked, translucent, _blend_mode = _resolve_wuwa_blend(spec, options)
    # WuWa _D alpha is shading/mask data, not a usable per-texel cutout mask
    # for garment surfaces; keep masked pieces opaque and only blend genuinely
    # translucent materials.
    has_alpha = bool(translucent)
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
    spn._set_or_link(nt, alpha_sock, alpha_source)
    return True


def _wuwa_state_texture(nt, role, spec, state, is_color, loc=(0, 0)):
    textures = state.setdefault("textures", {})
    cached = textures.get(role)
    if cached is not None:
        return cached
    node = _wuwa_texture(
        nt, role, spec, state.get("search_dirs") or [], is_color, loc=loc,
    )
    if node is not None:
        textures[role] = node
    return node


def _get_wuwa_light_group():
    """Return the shared world-space light direction node group."""
    if _WUWA_LIGHT_GROUP_NAME in bpy.data.node_groups:
        return bpy.data.node_groups[_WUWA_LIGHT_GROUP_NAME]
    ng = bpy.data.node_groups.new(_WUWA_LIGHT_GROUP_NAME, "ShaderNodeTree")
    if hasattr(ng, "interface"):
        sock_in = ng.interface.new_socket(
            name="Direction", in_out="INPUT", socket_type="NodeSocketVector",
        )
        try:
            sock_in.default_value = DEFAULT_LIGHT_DIRECTION
        except Exception:
            pass
        ng.interface.new_socket(
            name="Direction", in_out="OUTPUT", socket_type="NodeSocketVector",
        )
    else:
        try:
            sock_in = ng.inputs.new("NodeSocketVector", "Direction")
            sock_in.default_value = DEFAULT_LIGHT_DIRECTION
            ng.outputs.new("NodeSocketVector", "Direction")
        except Exception:
            pass
    group_in = ng.nodes.new("NodeGroupInput")
    group_out = ng.nodes.new("NodeGroupOutput")
    ng.links.new(group_in.outputs["Direction"], group_out.inputs["Direction"])
    return ng


def _ensure_wuwa_world_normal(nt, state):
    """Return the post-normal-map world normal, or geometry normal as fallback."""
    world_normal = state.get("world_normal")
    if world_normal is not None:
        return world_normal
    post_normal_map = state.get("normal_map_normal")
    if post_normal_map is not None:
        state["world_normal"] = post_normal_map
        return post_normal_map
    world_geo = spn._new_node(
        nt, "ShaderNodeNewGeometry", name="WUWA_WorldNormal", loc=(-1800, -560),
    )
    world_normal = world_geo.outputs["Normal"]
    state["world_normal"] = world_normal
    return world_normal


def _ensure_wuwa_lighting(nt, state):
    """Create the shared light direction group input and world-space ndotl chain."""
    if state.get("light_group") is not None and state.get("ndotl01") is not None:
        return state
    group_node = spn._new_node(
        nt, "ShaderNodeGroup", name="WUWA_LightDirection", loc=(-1800, -760),
    )
    group_node.node_tree = _get_wuwa_light_group()
    try:
        group_node.inputs["Direction"].default_value = DEFAULT_LIGHT_DIRECTION
    except Exception:
        pass
    light_dir = group_node.outputs["Direction"]
    world_normal = _ensure_wuwa_world_normal(nt, state)
    dot_node = spn._new_node(
        nt, "ShaderNodeVectorMath", name="WUWA_LightDot", loc=(-1500, -760),
    )
    dot_node.operation = "DOT_PRODUCT"
    spn._set_or_link(nt, dot_node.inputs[0], world_normal)
    spn._set_or_link(nt, dot_node.inputs[1], light_dir)
    light_dot = dot_node.outputs["Value"]
    ndotl01 = spn._math(
        nt, "MULTIPLY_ADD", light_dot, 0.5, 0.5, clamp=True,
        name="WUWA_NdotL01", loc=(-1260, -760),
    )
    state["light_group"] = group_node
    state["light_dir"] = light_dir
    state["world_normal"] = world_normal
    state["ndotl"] = light_dot
    state["ndotl01"] = ndotl01
    return state


def _wuwa_scalar_vec3(nt, scalar, name, loc=(0, 0)):
    return spn._combine_xyz(nt, scalar, scalar, scalar, name=name, loc=loc)


def _wuwa_smoothstep_node(nt, value, edge0, edge1, name, loc=(0, 0)):
    node = spn._new_node(nt, "ShaderNodeMapRange", name=name, loc=loc)
    try:
        node.data_type = "FLOAT"
        node.interpolation_type = "SMOOTHSTEP"
        node.clamp = True
    except Exception:
        pass
    spn._set_or_link(nt, node.inputs["Value"], value)
    spn._set_or_link(nt, node.inputs["From Min"], edge0)
    spn._set_or_link(nt, node.inputs["From Max"], edge1)
    spn._set_or_link(nt, node.inputs["To Min"], 0.0)
    spn._set_or_link(nt, node.inputs["To Max"], 1.0)
    return node.outputs["Result"]


def _build_wuwa_ramp(nt, spec, base_socket, state):
    """Apply the WuWa ramp/toon multiply with region row lookup and FTM gating."""
    recipe = sp.build_wuwa_feature_recipe(spec)
    if not recipe.get("ramp"):
        return base_socket
    if not spec.get_switch("UseRampColor", True):
        return base_socket
    _ensure_wuwa_lighting(nt, state)
    u_lit = state.get("ndotl01")
    if u_lit is None:
        return base_socket

    region_socket = 0.0
    region_tex = _wuwa_state_texture(
        nt, sp.ROLE_REGION_ID, spec, state, False, loc=(-1400, 720),
    )
    if region_tex is not None:
        _region_sep, region_r, _region_g, _region_b = spn._separate_color(
            nt, region_tex.outputs["Color"], name="WUWA_RegionSeparate", loc=(-1200, 720),
        )
        scaled = spn._math(
            nt, "MULTIPLY", region_r, 255.0 / 16.0,
            name="WUWA_RegionScale", loc=(-1000, 720),
        )
        biased = spn._math(
            nt, "ADD", scaled, 0.5, name="WUWA_RegionBias", loc=(-840, 720),
        )
        floored = spn._math(
            nt, "FLOOR", biased, name="WUWA_RegionFloor", loc=(-680, 720),
        )
        region_min = spn._math(
            nt, "MAXIMUM", floored, 0.0, name="WUWA_RegionClampMin", loc=(-520, 720),
        )
        region_socket = spn._math(
            nt, "MINIMUM", region_min, 4.0, name="WUWA_RegionClampMax", loc=(-360, 720),
        )

    type_tex = _wuwa_state_texture(
        nt, sp.ROLE_TYPE_MASK, spec, state, False, loc=(-1400, 560),
    )
    ftm_r = None
    if type_tex is not None:
        _type_sep, ftm_r, _ftm_g, _ftm_b = spn._separate_color(
            nt, type_tex.outputs["Color"], name="WUWA_TypeMaskSeparate", loc=(-1200, 560),
        )

    ramp_index = spec.get_scalar("RampIndex", 0.0)
    try:
        ramp_index = float(ramp_index)
    except (TypeError, ValueError):
        ramp_index = 0.0
    row_socket = spn._math(
        nt, "MAXIMUM", ramp_index, 0.0, name="WUWA_RampIndexMin", loc=(-1000, 420),
    )
    row_socket = spn._math(
        nt, "MINIMUM", row_socket, 4.0, name="WUWA_RampIndexMax", loc=(-840, 420),
    )
    for index in range(5):
        row_value = spec.get_scalar("%d_RampID" % index, None)
        if row_value is None:
            continue
        try:
            row_value = float(row_value)
        except (TypeError, ValueError):
            continue
        equals = spn._math(
            nt, "COMPARE", region_socket, float(index), 0.5,
            name="WUWA_RampRegionEq%d" % index, loc=(-680, 420 - index * 100),
        )
        row_socket = spn._mix_float(
            nt, equals, row_socket, row_value,
            name="WUWA_RampRow%d" % index, loc=(-500, 420 - index * 100),
        )
    row_min = spn._math(
        nt, "MAXIMUM", row_socket, 0.0, name="WUWA_RampRowMin", loc=(-280, 420),
    )
    row_clamped = spn._math(
        nt, "MINIMUM", row_min, 4.0, name="WUWA_RampRowMax", loc=(-120, 420),
    )
    ramp_v = spn._math(
        nt, "MULTIPLY_ADD", row_clamped, -0.2, 0.9,
        name="WUWA_RampV", loc=(60, 420),
    )
    ramp_uv = spn._combine_xyz(
        nt, u_lit, ramp_v, 0.0, name="WUWA_RampUV", loc=(240, 300),
    )

    ramp_tex = _wuwa_state_texture(
        nt, sp.ROLE_RAMP, spec, state, True, loc=(-1400, 240),
    )
    if ramp_tex is not None:
        spn._set_or_link(nt, ramp_tex.inputs["Vector"], ramp_uv)
        try:
            ramp_tex.extension = "EXTEND"
        except Exception:
            pass
        raw_ramp = ramp_tex.outputs["Color"]
    else:
        fallback_u = spn._math(
            nt, "MULTIPLY_ADD", u_lit, 0.75, 0.25,
            name="WUWA_RampFallbackU", loc=(240, 160),
        )
        raw_ramp = spn._combine_xyz(
            nt, fallback_u, fallback_u, fallback_u,
            name="WUWA_RampFallbackColor", loc=(420, 160),
        )
    # rampRGB * 2.0, then base *= mix(1, that, rampAmount).
    ramp_sample = spn._mix_color(
        nt, 1.0, raw_ramp, (2.0, 2.0, 2.0, 1.0), blend_type="MULTIPLY",
        name="WUWA_RampSample", loc=(620, 240),
    )
    ramp_int = spec.get_scalar("RampInt", 0.3)
    try:
        ramp_int = float(ramp_int)
    except (TypeError, ValueError):
        ramp_int = 0.3
    ramp_amount = spn._math(
        nt, "MULTIPLY", ramp_int, 0.75, clamp=True,
        name="WUWA_RampAmount", loc=(620, 80),
    )
    if spec.get_switch("UseTypeMask", False) and ftm_r is not None:
        ramp_amount = spn._math(
            nt, "MULTIPLY", ramp_amount, ftm_r, clamp=True,
            name="WUWA_RampAmountFTM", loc=(800, 80),
        )
    ramp_factor = spn._mix_color(
        nt, ramp_amount, (1.0, 1.0, 1.0, 1.0), ramp_sample, blend_type="MIX",
        name="WUWA_RampFactor", loc=(1000, 200),
    )
    return spn._mix_color(
        nt, 1.0, base_socket, ramp_factor, blend_type="MULTIPLY",
        name="WUWA_RampMix", loc=(1200, 280),
    )


def _build_wuwa_matcap(nt, spec, base_socket, state):
    """Apply the WuWa view-normal matcap blend when enabled and present."""
    recipe = sp.build_wuwa_feature_recipe(spec)
    if not recipe.get("matcap"):
        return base_socket
    if not spec.get_switch("UseMatCap", True):
        return base_socket
    matcap_tex = _wuwa_state_texture(
        nt, sp.ROLE_MATCAP, spec, state, True, loc=(-1400, -160),
    )
    if matcap_tex is None:
        return base_socket

    # Matcap uses the post-normal-map world normal (matching the viewer's
    # reconstructed normal), falling back to geometry normal only when no
    # normal map is present.
    world_normal = _ensure_wuwa_world_normal(nt, state)
    view_xform = spn._new_node(
        nt, "ShaderNodeVectorTransform", name="WUWA_MatcapViewNormal", loc=(-1600, -160),
    )
    try:
        view_xform.vector_type = "NORMAL"
        view_xform.convert_from = "WORLD"
        view_xform.convert_to = "CAMERA"
    except Exception:
        pass
    spn._set_or_link(nt, view_xform.inputs[0], world_normal)
    normal_sep = spn._new_node(
        nt, "ShaderNodeSeparateXYZ", name="WUWA_MatcapNormalXYZ", loc=(-1400, -340),
    )
    spn._set_or_link(nt, normal_sep.inputs["Vector"], view_xform.outputs[0])
    matcap_u = spn._math(
        nt, "MULTIPLY_ADD", normal_sep.outputs["X"], 0.5, 0.5, clamp=True,
        name="WUWA_MatcapU", loc=(-1180, -300),
    )
    matcap_v = spn._math(
        nt, "MULTIPLY_ADD", normal_sep.outputs["Y"], 0.5, 0.5, clamp=True,
        name="WUWA_MatcapV", loc=(-1180, -420),
    )
    matcap_uv = spn._combine_xyz(
        nt, matcap_u, matcap_v, 0.0, name="WUWA_MatcapUV", loc=(-960, -360),
    )
    spn._set_or_link(nt, matcap_tex.inputs["Vector"], matcap_uv)
    try:
        matcap_tex.extension = "EXTEND"
    except Exception:
        pass

    matcap_color = spn._rgba(
        spec.get_vector("MatcapColor", (1.0, 1.0, 1.0, 1.0)), (1.0, 1.0, 1.0, 1.0),
    )
    matcap_sample = spn._mix_color(
        nt, 1.0, matcap_tex.outputs["Color"], matcap_color, blend_type="MULTIPLY",
        name="WUWA_MatcapSample", loc=(-700, -300),
    )
    non_metal = spec.get_scalar("NonMetallicMatCapInt", 0.0) or 0.0
    metal = spec.get_scalar("MetalMatCapInt", 0.0) or 0.0
    try:
        raw_intensity = float(non_metal) if float(non_metal) != 0.0 else float(metal)
    except (TypeError, ValueError):
        raw_intensity = 0.0
    intensity = spn._math(
        nt, "MULTIPLY", raw_intensity, 0.2, clamp=True,
        name="WUWA_MatcapIntensity", loc=(-700, -520),
    )
    amount = spn._math(
        nt, "MULTIPLY", intensity, 0.35, name="WUWA_MatcapAmount", loc=(-520, -520),
    )
    inner = spn._mix_color(
        nt, amount, base_socket, matcap_sample, blend_type="MIX",
        name="WUWA_MatcapInner", loc=(-300, -200),
    )
    return spn._mix_color(
        nt, amount, base_socket, inner, blend_type="MIX",
        name="WUWA_MatcapMix", loc=(-80, -120),
    )


def _build_wuwa_hair(nt, spec, base_socket, state):
    """Apply hair flow-streak highlight and optional gradient tint."""
    recipe = sp.build_wuwa_feature_recipe(spec)
    if not recipe.get("hair_features"):
        return base_socket
    _ensure_wuwa_lighting(nt, state)

    hm_tex = _wuwa_state_texture(
        nt, sp.ROLE_SIGNAL_MASK, spec, state, False, loc=(-1800, 760),
    )
    hn_tex = _wuwa_state_texture(
        nt, sp.ROLE_HAIR_UV, spec, state, False, loc=(-1800, 620),
    )
    hm_color = hm_tex.outputs["Color"] if hm_tex is not None else (1.0, 1.0, 1.0, 1.0)
    hn_color = hn_tex.outputs["Color"] if hn_tex is not None else (0.5, 0.5, 0.0, 1.0)
    _hm_sep, hm_r, _hm_g, hm_b = spn._separate_color(
        nt, hm_color, name="WUWA_HairHM", loc=(-1600, 760),
    )
    _hn_sep, hn_r, hn_g, _hn_b = spn._separate_color(
        nt, hn_color, name="WUWA_HairHN", loc=(-1600, 620),
    )

    flow_u = spn._math(
        nt, "MULTIPLY_ADD", hn_r, 2.0, -1.0, name="WUWA_HairFlowU", loc=(-1400, 680),
    )
    flow_v = spn._math(
        nt, "MULTIPLY_ADD", hn_g, 2.0, -1.0, name="WUWA_HairFlowV", loc=(-1400, 580),
    )
    normal_sep = spn._new_node(
        nt, "ShaderNodeSeparateXYZ", name="WUWA_HairNormalXYZ", loc=(-1600, 420),
    )
    spn._set_or_link(nt, normal_sep.inputs["Vector"], state.get("world_normal"))
    light_sep = spn._new_node(
        nt, "ShaderNodeSeparateXYZ", name="WUWA_HairLightXYZ", loc=(-1600, 300),
    )
    spn._set_or_link(nt, light_sep.inputs["Vector"], state.get("light_dir"))
    nx_flow = spn._math(
        nt, "MULTIPLY_ADD", flow_u, 0.35, normal_sep.outputs["X"],
        name="WUWA_HairFlowNX", loc=(-1200, 500),
    )
    ny_flow = spn._math(
        nt, "MULTIPLY_ADD", flow_v, 0.35, normal_sep.outputs["Y"],
        name="WUWA_HairFlowNY", loc=(-1200, 400),
    )
    flow_normal_raw = spn._combine_xyz(
        nt, nx_flow, ny_flow, 0.0, name="WUWA_HairFlowNormalRaw", loc=(-1000, 460),
    )
    flow_normal = spn._new_node(
        nt, "ShaderNodeVectorMath", name="WUWA_HairFlowNormal", loc=(-820, 460),
    )
    flow_normal.operation = "NORMALIZE"
    spn._set_or_link(nt, flow_normal.inputs[0], flow_normal_raw)

    light_x = spn._math(
        nt, "ADD", light_sep.outputs["X"], 0.0001, name="WUWA_HairLightX", loc=(-1200, 280),
    )
    light_y = spn._math(
        nt, "ADD", light_sep.outputs["Y"], 0.0001, name="WUWA_HairLightY", loc=(-1200, 180),
    )
    flow_light_raw = spn._combine_xyz(
        nt, light_x, light_y, 0.0, name="WUWA_HairFlowLightRaw", loc=(-1000, 240),
    )
    flow_light = spn._new_node(
        nt, "ShaderNodeVectorMath", name="WUWA_HairFlowLight", loc=(-820, 240),
    )
    flow_light.operation = "NORMALIZE"
    spn._set_or_link(nt, flow_light.inputs[0], flow_light_raw)

    streak_dot = spn._new_node(
        nt, "ShaderNodeVectorMath", name="WUWA_HairStreakDot", loc=(-620, 360),
    )
    streak_dot.operation = "DOT_PRODUCT"
    spn._set_or_link(nt, streak_dot.inputs[0], flow_normal.outputs[0])
    spn._set_or_link(nt, streak_dot.inputs[1], flow_light.outputs[0])
    dot_value = streak_dot.outputs["Value"]
    streak = spn._math(
        nt, "MULTIPLY_ADD", dot_value, 0.5, 0.5, clamp=True,
        name="WUWA_HairStreak", loc=(-440, 360),
    )
    smooth = _wuwa_smoothstep_node(
        nt, streak, 0.45, 0.75, name="WUWA_HairStreakSmooth", loc=(-260, 360),
    )
    smooth_weight = spn._math(
        nt, "MULTIPLY_ADD", smooth, 0.65, 0.35,
        name="WUWA_HairSmoothWeight", loc=(-60, 360),
    )
    highlight = spn._math(
        nt, "MULTIPLY", hm_r, smooth_weight, clamp=True,
        name="WUWA_HairHighlight", loc=(120, 360),
    )
    highlight_amount = spn._math(
        nt, "MULTIPLY", highlight, 0.60, clamp=True,
        name="WUWA_HairHighlightAmount", loc=(300, 360),
    )
    shade_inner = spn._math(
        nt, "MULTIPLY_ADD", hm_b, 0.35, 0.65, name="WUWA_HairShadeInner", loc=(120, 160),
    )
    shade_factor = spn._mix_float(
        nt, 0.5, 1.0, shade_inner, name="WUWA_HairShadeFactor", loc=(300, 160),
    )
    shade_vec = _wuwa_scalar_vec3(
        nt, shade_factor, name="WUWA_HairShadeFactorVec", loc=(480, 160),
    )
    shaded = spn._mix_color(
        nt, 1.0, base_socket, shade_vec, blend_type="MULTIPLY",
        name="WUWA_HairShadeMul", loc=(660, 260),
    )
    gain = spn._mix_color(
        nt, 1.0, shaded, (1.35, 1.35, 1.35, 1.0), blend_type="MULTIPLY",
        name="WUWA_HairHighlightGain", loc=(860, 360),
    )
    hm_scaled = spn._math(
        nt, "MULTIPLY", hm_r, 0.20, name="WUWA_HairHMRScale", loc=(660, 100),
    )
    hm_vec = _wuwa_scalar_vec3(
        nt, hm_scaled, name="WUWA_HairHMRVec", loc=(840, 100),
    )
    highlight_add = spn._mix_color(
        nt, 1.0, gain, hm_vec, blend_type="ADD",
        name="WUWA_HairHighlightAdd", loc=(1060, 260),
    )
    result = spn._mix_color(
        nt, highlight_amount, shaded, highlight_add, blend_type="MIX",
        name="WUWA_HairHighlightMix", loc=(1260, 260),
    )

    gradient = spec.get_scalar("UseHairColorGradient", None)
    if gradient is None:
        gradient = 1.0 if spec.get_switch("UseHairColorGradient", False) else 0.0
    try:
        gradient = float(gradient)
    except (TypeError, ValueError):
        gradient = 0.0
    if gradient > 0.0:
        extra = spn._rgba(
            spec.get_vector("ExtraShadowColor", None), (0.4, 0.4, 0.4, 1.0),
        )
        tint_color = spn._rgba(
            spec.get_vector("BaseColorTint", None), (1.0, 1.0, 1.0, 1.0),
        )
        tint = spn._mix_color(
            nt, state.get("ndotl01"), extra, tint_color, blend_type="MIX",
            name="WUWA_HairGradientTint", loc=(1260, 60),
        )
        tinted = spn._mix_color(
            nt, 1.0, result, tint, blend_type="MULTIPLY",
            name="WUWA_HairGradientMul", loc=(1460, 160),
        )
        gradient_amount = spn._math(
            nt, "MULTIPLY", gradient, 1.0, clamp=True,
            name="WUWA_HairGradientAmount", loc=(1260, -100),
        )
        result = spn._mix_color(
            nt, gradient_amount, result, tinted, blend_type="MIX",
            name="WUWA_HairGradientMix", loc=(1660, 160),
        )
    return result


def _build_wuwa_face(nt, spec, base_socket, state):
    """Apply WuWa SDF face shadow threshold and optional SDF color."""
    recipe = sp.build_wuwa_feature_recipe(spec)
    if not (
        recipe.get("face")
        or (recipe.get("signal_mask") and spec.get_switch("UseSDFShadow", False))
    ):
        return base_socket
    _ensure_wuwa_lighting(nt, state)

    signal_tex = _wuwa_state_texture(
        nt, sp.ROLE_SIGNAL_MASK, spec, state, False, loc=(-1800, -1040),
    )
    signal_color = (
        signal_tex.outputs["Color"] if signal_tex is not None else (0.5, 0.5, 0.5, 1.0)
    )
    _sdf_sep, sdf_r, _sdf_g, _sdf_b = spn._separate_color(
        nt, signal_color, name="WUWA_FaceSDF", loc=(-1600, -1040),
    )
    threshold = spn._math(
        nt, "MULTIPLY_ADD", sdf_r, 0.30, 0.35, name="WUWA_FaceThreshold", loc=(-1360, -960),
    )
    smoothness = spec.get_scalar("SDFSmoothness", 0.001)
    try:
        smoothness = float(smoothness)
    except (TypeError, ValueError):
        smoothness = 0.001
    width_raw = spn._math(
        nt, "MULTIPLY_ADD", smoothness, 4.0, 0.08,
        name="WUWA_FaceWidthRaw", loc=(-1360, -1080),
    )
    width_min = spn._math(
        nt, "MAXIMUM", width_raw, 0.03, name="WUWA_FaceWidthMin", loc=(-1160, -1080),
    )
    width = spn._math(
        nt, "MINIMUM", width_min, 0.25, name="WUWA_FaceWidth", loc=(-980, -1080),
    )
    edge_low = spn._math(
        nt, "SUBTRACT", threshold, width, name="WUWA_FaceShadowLo", loc=(-1160, -960),
    )
    edge_high = spn._math(
        nt, "ADD", threshold, width, name="WUWA_FaceShadowHi", loc=(-1160, -860),
    )
    face_shadow = _wuwa_smoothstep_node(
        nt, state.get("ndotl01"), edge_low, edge_high,
        name="WUWA_FaceShadow", loc=(-760, -940),
    )
    factor = spn._mix_float(
        nt, face_shadow, 0.75, 1.0, name="WUWA_FaceShadowMix", loc=(-480, -860),
    )
    factor_vec = _wuwa_scalar_vec3(
        nt, factor, name="WUWA_FaceShadowFactorVec", loc=(-300, -860),
    )
    result = spn._mix_color(
        nt, 1.0, base_socket, factor_vec, blend_type="MULTIPLY",
        name="WUWA_FaceShadowBase", loc=(-100, -760),
    )
    sdf_color = spec.get_vector("SDFColor", None)
    if sdf_color is not None:
        try:
            sdf_nonzero = any(abs(float(c)) > 1e-6 for c in list(sdf_color)[:3])
        except (TypeError, ValueError):
            sdf_nonzero = False
        if sdf_nonzero:
            inverse = spn._math(
                nt, "SUBTRACT", 1.0, face_shadow, name="WUWA_FaceSDFInv", loc=(-300, -1060),
            )
            sdf_scale = spn._math(
                nt, "MULTIPLY", inverse, 0.25, name="WUWA_FaceSDFScale", loc=(-120, -1060),
            )
            sdf_scale_vec = _wuwa_scalar_vec3(
                nt, sdf_scale, name="WUWA_FaceSDFScaleVec", loc=(60, -1060),
            )
            sdf_scaled = spn._mix_color(
                nt, 1.0, spn._rgba(sdf_color, (0.0, 0.0, 0.0, 1.0)), sdf_scale_vec,
                blend_type="MULTIPLY", name="WUWA_FaceSDFColor", loc=(260, -980),
            )
            result = spn._mix_color(
                nt, 1.0, result, sdf_scaled, blend_type="ADD",
                name="WUWA_FaceSDFAdd", loc=(460, -880),
            )
    return result


def _build_wuwa_eye(nt, spec, base_socket, state):
    """Build eye emission from channel-packed EM/HeightLight masks.

    The shared WuWa eye textures are masks, not additive RGB colors: the EM
    sheet is green-screen keyed with iris detail in R/B and the highlight sheet
    stores its shape in R/B with an empty green channel. Adding raw RGB turns
    the eyes neon green/magenta, so chroma-key the green background and keep the
    highlight as a tinted grayscale mask.
    """
    recipe = sp.build_wuwa_feature_recipe(spec)
    if not recipe.get("eye"):
        return base_socket
    em_tex = _wuwa_state_texture(
        nt, sp.ROLE_EYE_EM, spec, state, False, loc=(-200, -520),
    )
    hi_tex = _wuwa_state_texture(
        nt, sp.ROLE_EYE_HIGHLIGHT, spec, state, False, loc=(-200, -760),
    )
    if em_tex is not None:
        _em_sep, em_r, em_g, em_b = spn._separate_color(
            nt, em_tex.outputs["Color"], name="WUWA_EyeEMSeparate", loc=(20, -480),
        )
        em_mask = spn._math(
            nt, "MAXIMUM", em_r, em_b, name="WUWA_EyeEMMask", loc=(200, -420),
        )
        em_g_keyed = spn._math(
            nt, "MINIMUM", em_g, em_mask,
            name="WUWA_EyeEMGreenKey", loc=(380, -560),
        )
        em_color = spn._combine_xyz(
            nt, em_r, em_g_keyed, em_b,
            name="WUWA_EyeEM", loc=(560, -500),
        )
    else:
        em_color = (0.0, 0.0, 0.0, 1.0)
    if hi_tex is not None:
        _hi_sep, hi_r, hi_g, hi_b = spn._separate_color(
            nt, hi_tex.outputs["Color"], name="WUWA_EyeHighlightSeparate", loc=(20, -740),
        )
        hi_mask = spn._math(
            nt, "MAXIMUM", hi_r, hi_b, name="WUWA_EyeHighlightMask", loc=(200, -700),
        )
        height_max = spec.get_scalar("HeightLightMax", 0.45)
        try:
            height_max = float(height_max)
        except (TypeError, ValueError):
            height_max = 0.45
        hi_level = spn._math(
            nt, "MULTIPLY", hi_mask, height_max,
            name="WUWA_EyeHighlightLevel", loc=(380, -700),
        )
        hi_vector = _wuwa_scalar_vec3(
            nt, hi_level, name="WUWA_EyeHighlightVector", loc=(560, -700),
        )
        hi_warm = spn._rgba(
            spec.get_vector("HeightLightColor", None), (0.745, 0.563, 0.533, 1.0),
        )
        hi_color = spn._mix_color(
            nt, 1.0, hi_vector, hi_warm, blend_type="MULTIPLY",
            name="WUWA_EyeHighlight", loc=(740, -700),
        )
    else:
        hi_color = (0.0, 0.0, 0.0, 1.0)
    em_sum = spn._mix_color(
        nt, 1.0, em_color, hi_color, blend_type="ADD",
        name="WUWA_EyeEmissionSum", loc=(980, -600),
    )
    light_emissive = spec.get_scalar("LightEmissiveInt", 1.0)
    try:
        light_emissive = float(light_emissive)
    except (TypeError, ValueError):
        light_emissive = 1.0
    emissive_min = spn._math(
        nt, "MAXIMUM", light_emissive, 1.0,
        name="WUWA_EyeEmissiveMin", loc=(980, -780),
    )
    emission_scale = spn._math(
        nt, "MULTIPLY", emissive_min, 0.35,
        name="WUWA_EyeEmissionScale", loc=(1160, -780),
    )
    emission_vec = _wuwa_scalar_vec3(
        nt, emission_scale, name="WUWA_EyeEmissionScaleVec", loc=(1340, -780),
    )
    eye_emission = spn._mix_color(
        nt, 1.0, em_sum, emission_vec, blend_type="MULTIPLY",
        name="WUWA_EyeEmission", loc=(1520, -640),
    )
    emission_color = spec.get_vector("EmissionColor", None)
    if emission_color is not None:
        try:
            extra_nonzero = any(abs(float(c)) > 1e-6 for c in list(emission_color)[:3])
        except (TypeError, ValueError):
            extra_nonzero = False
        if extra_nonzero:
            eye_emission = spn._mix_color(
                nt, 1.0, eye_emission, spn._rgba(emission_color, (0.0, 0.0, 0.0, 1.0)),
                blend_type="ADD", name="WUWA_EyeEmissionColorAdd", loc=(1720, -640),
            )
    bsdf = state.get("bsdf")
    if bsdf is not None:
        emission_sock = material_builder.get_principled_socket(
            bsdf, ["Emission Color", "Emission"],
        )
        strength_sock = material_builder.get_principled_socket(bsdf, ["Emission Strength"])
        if emission_sock is not None:
            spn._set_or_link(nt, emission_sock, eye_emission)
        if strength_sock is not None:
            try:
                strength_sock.default_value = 1.0
            except Exception:
                pass
            strength_value = spn._value_node(
                nt, "WUWA_EyeEmissionStrength", 1.0, loc=(1720, -900),
            )
            spn._set_or_link(nt, strength_sock, strength_value)
    state.setdefault("emission_sockets", []).append(eye_emission)
    return base_socket


def _ensure_wuwa_uv(nt, state):
    """Return the shared UV socket, creating a TexCoord node only when needed."""
    uv_socket = state.get("uv_socket")
    if uv_socket is not None:
        return uv_socket
    texcoord = spn._new_node(
        nt, "ShaderNodeTexCoord", name="WUWA_TexCoord", loc=(-1800, 40),
    )
    uv_socket = texcoord.outputs["UV"]
    state["uv_socket"] = uv_socket
    return uv_socket


def _ensure_wuwa_time(nt, state):
    """Return the shared time value socket, adding its frame driver on demand."""
    time_socket = state.get("time_socket")
    if time_socket is not None:
        return time_socket
    time_socket = spn._value_node(
        nt, "WUWA_Time", 0.0, loc=(-1800, -120),
    )
    spn._add_time_driver(time_socket)
    state["time_socket"] = time_socket
    return time_socket


def _wuwa_emissive_vector(spec):
    """Return EmissiveColor vector, falling back to the Emissive alias."""
    value = spec.get_vector("EmissiveColor", None)
    if value is None:
        value = spec.get_vector("Emissive", None)
    return value


def _build_wuwa_effect(nt, spec, base_socket, state, enable_emission=True):
    """Build the WuWa effect base/emission graph with optional UV scrolling."""
    base_node = state.get("base_node")
    if base_node is not None:
        result_base = base_node.outputs["Color"]
    else:
        # Base fallback order matches the viewer: EmissiveColor -> Emissive
        # alias -> BaseColor -> neutral 0.8.
        base_color = _wuwa_emissive_vector(spec)
        if base_color is None:
            base_color = spec.get_vector("BaseColor", None)
        if base_color is not None:
            result_base = spn._rgba(base_color, (0.8, 0.8, 0.8, 1.0))
        else:
            result_base = (0.8, 0.8, 0.8, 1.0)
    if not enable_emission:
        return result_base

    fx_map = _wuwa_state_texture(
        nt, sp.ROLE_FX_MAP, spec, state, True, loc=(-1120, 260),
    )

    time_scale_r = spec.get_scalar("timeScaleR", 0.0)
    time_scale_g = spec.get_scalar("timeScaleG", 0.0)
    try:
        time_scale_r = float(time_scale_r)
    except (TypeError, ValueError):
        time_scale_r = 0.0
    try:
        time_scale_g = float(time_scale_g)
    except (TypeError, ValueError):
        time_scale_g = 0.0
    if time_scale_r != 0.0 or time_scale_g != 0.0:
        uv_socket = _ensure_wuwa_uv(nt, state)
        time_socket = _ensure_wuwa_time(nt, state)
        scroll_vector = spn._add_scroll_mapping(
            nt, "WUWA_ScrollMapping", uv_socket,
            (1.0, 1.0), (0.0, 0.0), (time_scale_r, time_scale_g),
            time_socket, loc=(-1420, 120),
        )
        for role, is_color, loc in (
            (sp.ROLE_FX_MAP, True, (-1120, 260)),
            (sp.ROLE_DETAIL_MAP, True, (-1120, 100)),
            (sp.ROLE_NOISE_MASK, False, (-1120, -60)),
        ):
            if role == sp.ROLE_FX_MAP:
                tex_node = fx_map
            else:
                tex_node = _wuwa_state_texture(
                    nt, role, spec, state, is_color, loc=loc,
                )
            if tex_node is not None:
                try:
                    nt.links.new(scroll_vector, tex_node.inputs["Vector"])
                except Exception:
                    pass

    if fx_map is not None:
        emission_source = fx_map.outputs["Color"]
    else:
        emissive_color = _wuwa_emissive_vector(spec)
        if emissive_color is not None:
            emission_source = spn._rgba(emissive_color, (0.0, 0.0, 0.0, 1.0))
        else:
            emission_source = (0.0, 0.0, 0.0, 1.0)
    strength_value_raw = spec.get_scalar("EmissiveStrength", 1.0)
    try:
        strength_value_raw = float(strength_value_raw)
    except (TypeError, ValueError):
        strength_value_raw = 1.0
    strength = spn._math(
        nt, "MAXIMUM", strength_value_raw, 0.0,
        name="WUWA_EffectEmissiveStrength", loc=(120, 160),
    )
    strength_vec = _wuwa_scalar_vec3(
        nt, strength, name="WUWA_EffectEmissionScale", loc=(300, 160),
    )
    emission = spn._mix_color(
        nt, 1.0, emission_source, strength_vec, blend_type="MULTIPLY",
        name="WUWA_EffectEmission", loc=(480, 240),
    )
    bsdf = state.get("bsdf")
    if bsdf is not None:
        emission_sock = material_builder.get_principled_socket(
            bsdf, ["Emission Color", "Emission"],
        )
        strength_sock = material_builder.get_principled_socket(
            bsdf, ["Emission Strength"],
        )
        if emission_sock is not None:
            spn._set_or_link(nt, emission_sock, emission)
        if strength_sock is not None:
            try:
                strength_sock.default_value = 1.0
            except Exception:
                pass
            strength_node = spn._value_node(
                nt, "WUWA_EffectEmissionStrength", 1.0, loc=(480, 60),
            )
            spn._set_or_link(nt, strength_sock, strength_node)
    state.setdefault("emission_sockets", []).append(emission)
    return result_base


def _build_wuwa_outline(nt, spec, base_socket, state):
    """Build a flat outline color (BaseMap or near-black) ignoring PBR/ramp."""
    if getattr(spec, "wuwa_family", None) == sp.WUWA_FAMILY_STENCIL:
        return _build_wuwa_stencil(nt, spec, state)
    base_node = state.get("base_node")
    fallback = (0.02, 0.02, 0.02, 1.0)
    marker = spn._new_node(
        nt, "ShaderNodeRGB", name="WUWA_Outline", loc=(-260, 300),
    )
    try:
        marker.outputs[0].default_value = fallback
    except Exception:
        pass
    if base_node is not None:
        outline_socket = base_node.outputs["Color"]
    else:
        outline_socket = marker.outputs[0]
    bsdf = state.get("bsdf")
    if bsdf is not None:
        metal_sock = material_builder.get_principled_socket(bsdf, ["Metallic"])
        if metal_sock is not None and not metal_sock.is_linked:
            try:
                metal_sock.default_value = 0.0
            except Exception:
                pass
        rough_sock = material_builder.get_principled_socket(bsdf, ["Roughness"])
        if rough_sock is not None and not rough_sock.is_linked:
            try:
                rough_sock.default_value = 1.0
            except Exception:
                pass
        emission_sock = material_builder.get_principled_socket(
            bsdf, ["Emission Color", "Emission"],
        )
        if emission_sock is not None:
            try:
                emission_sock.default_value = (0.0, 0.0, 0.0, 1.0)
            except Exception:
                pass
        strength_sock = material_builder.get_principled_socket(
            bsdf, ["Emission Strength"],
        )
        if strength_sock is not None:
            try:
                strength_sock.default_value = 0.0
            except Exception:
                pass
    return outline_socket


def _build_wuwa_stencil(nt, spec, state):
    """Make a stencil material fully transparent so it never occludes."""
    bsdf = state.get("bsdf")
    if bsdf is None:
        return None
    alpha_sock = material_builder.get_principled_socket(bsdf, ["Alpha"])
    if alpha_sock is not None:
        zero = spn._value_node(nt, "WUWA_StencilAlpha", 0.0, loc=(260, 320))
        spn._set_or_link(nt, alpha_sock, zero)
    base_sock = material_builder.get_principled_socket(bsdf, ["Base Color", "BaseColor"])
    if base_sock is not None:
        try:
            base_sock.default_value = (0.0, 0.0, 0.0, 1.0)
        except Exception:
            pass
    metal_sock = material_builder.get_principled_socket(bsdf, ["Metallic"])
    if metal_sock is not None and not metal_sock.is_linked:
        try:
            metal_sock.default_value = 0.0
        except Exception:
            pass
    rough_sock = material_builder.get_principled_socket(bsdf, ["Roughness"])
    if rough_sock is not None and not rough_sock.is_linked:
        try:
            rough_sock.default_value = 1.0
        except Exception:
            pass
    return None


def _build_wuwa_generic_emission(nt, spec, base_socket, state):
    """Add generic EmissiveColor emission for non-specialized families."""
    family = getattr(spec, "wuwa_family", sp.WUWA_FAMILY_UNKNOWN)
    if family in (
        sp.WUWA_FAMILY_OUTLINE, sp.WUWA_FAMILY_STENCIL,
        sp.WUWA_FAMILY_EFFECT, sp.WUWA_FAMILY_EYE,
    ):
        return base_socket
    emissive = _wuwa_emissive_vector(spec)
    if emissive is None:
        return base_socket
    emission = spn._mix_color(
        nt, 1.0, (0.0, 0.0, 0.0, 1.0),
        spn._rgba(emissive, (0.0, 0.0, 0.0, 1.0)), blend_type="MIX",
        name="WUWA_GenericEmission", loc=(1180, -520),
    )
    bsdf = state.get("bsdf")
    if bsdf is not None:
        emission_sock = material_builder.get_principled_socket(
            bsdf, ["Emission Color", "Emission"],
        )
        strength_sock = material_builder.get_principled_socket(
            bsdf, ["Emission Strength"],
        )
        if emission_sock is not None:
            spn._set_or_link(nt, emission_sock, emission)
        if strength_sock is not None:
            try:
                strength_sock.default_value = 1.0
            except Exception:
                pass
            strength_node = spn._value_node(
                nt, "WUWA_GenericEmissionStrength", 1.0, loc=(1180, -680),
            )
            spn._set_or_link(nt, strength_sock, strength_node)
    state.setdefault("emission_sockets", []).append(emission)
    return base_socket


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

    family = getattr(spec, "wuwa_family", sp.WUWA_FAMILY_UNKNOWN)
    enable_emission = bool(getattr(options, "enable_emission", False))
    enable_pbr = bool(getattr(options, "enable_pbr_maps", False))
    enable_toon = bool(getattr(options, "enable_toon_fresnel", False))
    enable_matcap = bool(getattr(options, "enable_matcap", False))
    state = {
        "textures": {},
        "base_node": None,
        "base_socket": None,
        "bsdf": bsdf,
        "search_dirs": search_dirs,
        "emission_sockets": [],
        "light_group": None,
        "light_dir": None,
        "world_normal": None,
        "normal_map_normal": None,
        "ndotl": None,
        "ndotl01": None,
        "uv_socket": None,
        "time_socket": None,
    }

    if family == sp.WUWA_FAMILY_STENCIL:
        _build_wuwa_stencil(nt, spec, state)
        _apply_wuwa_material_state(material, spec, options, True)
        return True

    base_node, base_socket = _build_wuwa_base_color(nt, bsdf, spec, search_dirs)
    state["base_node"] = base_node
    state["base_socket"] = base_socket
    if base_node is not None:
        state["textures"][sp.ROLE_BASE_MAP] = base_node

    if family == sp.WUWA_FAMILY_OUTLINE:
        base_socket = _build_wuwa_outline(nt, spec, base_socket, state)
        base_sock = material_builder.get_principled_socket(bsdf, ["Base Color", "BaseColor"])
        if base_sock is not None and base_socket is not None:
            spn._set_or_link(nt, base_sock, base_socket)
        has_alpha = _build_wuwa_alpha(nt, bsdf, spec, options, base_node)
        material_builder.disable_principled_emission(nt, bsdf)
        _apply_wuwa_material_state(material, spec, options, has_alpha)
        return True

    if family == sp.WUWA_FAMILY_EFFECT:
        base_socket = _build_wuwa_effect(
            nt, spec, base_socket, state, enable_emission=enable_emission,
        )
        base_sock = material_builder.get_principled_socket(bsdf, ["Base Color", "BaseColor"])
        if base_sock is not None and base_socket is not None:
            spn._set_or_link(nt, base_sock, base_socket)
        has_alpha = _build_wuwa_alpha(nt, bsdf, spec, options, base_node)
        if not state.get("emission_sockets"):
            material_builder.disable_principled_emission(nt, bsdf)
        _apply_wuwa_material_state(material, spec, options, has_alpha)
        return True

    normal_map_normal = _build_wuwa_normal_and_pbr(
        nt, bsdf, spec, search_dirs, options, enable_pbr=enable_pbr,
    )
    state["normal_map_normal"] = normal_map_normal
    if enable_toon:
        base_socket = _build_wuwa_ramp(nt, spec, base_socket, state)
    if enable_matcap:
        base_socket = _build_wuwa_matcap(nt, spec, base_socket, state)
    if enable_toon:
        base_socket = _build_wuwa_hair(nt, spec, base_socket, state)
        base_socket = _build_wuwa_face(nt, spec, base_socket, state)
    if enable_emission:
        base_socket = _build_wuwa_eye(nt, spec, base_socket, state)
        base_socket = _build_wuwa_generic_emission(nt, spec, base_socket, state)
    base_sock = material_builder.get_principled_socket(bsdf, ["Base Color", "BaseColor"])
    if base_sock is not None and base_socket is not None:
        spn._set_or_link(nt, base_sock, base_socket)
    has_alpha = _build_wuwa_alpha(nt, bsdf, spec, options, base_node)
    if not state.get("emission_sockets"):
        material_builder.disable_principled_emission(nt, bsdf)
    _apply_wuwa_material_state(material, spec, options, has_alpha)
    return True


def update_wuwa_material_tuning(material, options):
    """Live-update WuWa blend state, alpha threshold and normal green inversion."""
    if material is None or not getattr(material, "use_nodes", False) or not material.node_tree:
        return False
    nt = material.node_tree
    has_alpha = bool(material.get("ueviewer_wuwa_has_alpha", False))
    masked = bool(material.get("ueviewer_wuwa_is_masked", False))
    translucent = bool(material.get("ueviewer_wuwa_is_translucent", False))
    if "ueviewer_wuwa_two_sided" in material:
        try:
            material.use_backface_culling = not bool(material.get("ueviewer_wuwa_two_sided", False))
        except Exception:
            pass
    if not has_alpha:
        blend = "OPAQUE"
        render_method = "DITHERED"
    elif masked:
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
    if has_alpha and masked and hasattr(material, "alpha_threshold"):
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


# ---------------------------------------------------------------------------
# WuWa inverted-hull outline shell
# ---------------------------------------------------------------------------

_WUWA_OUTLINE_SUFFIX = "_WUWA_Outline"
_WUWA_OUTLINE_MATERIAL_NAME = "UEViewer_WuWa_Outline"
_WUWA_OUTLINE_MODIFIER_NAME = "WUWA_Outline"
_WUWA_OUTLINE_COLOR = (0.02, 0.02, 0.02, 1.0)
_WUWA_OUTLINE_THICKNESS = 0.0015
_WUWA_OUTLINE_PROP = "ueviewer_wuwa_outline"
_WUWA_OUTLINE_SOURCE_PROP = "ueviewer_wuwa_outline_source"
_WUWA_OUTLINE_SKIP_PROP = "ueviewer_wuwa_outline_skip"


def _wuwa_socket(node, collection_name, index, name=None):
    collection = getattr(node, collection_name, None)
    if collection is None:
        return None
    if name:
        try:
            return collection[name]
        except Exception:
            pass
        try:
            for sock in collection:
                if getattr(sock, "name", None) == name:
                    return sock
        except Exception:
            pass
    try:
        return collection[index]
    except Exception:
        return None


def _get_or_create_wuwa_outline_material():
    """Return the shared backfacing-driven transparent/dark outline material.

    Geometry.Backfacing drives a Mix Shader so front faces use a Transparent
    BSDF and back faces use flat dark emission. This works in Cycles and EEVEE
    without relying on EEVEE-only backface culling.
    """
    materials = getattr(getattr(bpy, "data", None), "materials", None)
    if materials is None:
        return None
    material = materials.get(_WUWA_OUTLINE_MATERIAL_NAME)
    if material is None:
        material = materials.new(_WUWA_OUTLINE_MATERIAL_NAME)
    try:
        material.use_nodes = True
    except Exception:
        pass
    nt = getattr(material, "node_tree", None)
    if nt is not None:
        nt.nodes.clear()
        geometry = spn._new_node(
            nt, "ShaderNodeNewGeometry", name="WUWA_OutlineGeometry", loc=(-460, 200),
        )
        transparent = spn._new_node(
            nt, "ShaderNodeBsdfTransparent", name="WUWA_OutlineTransparent", loc=(-200, 220),
        )
        emission = spn._new_node(
            nt, "ShaderNodeEmission", name="WUWA_OutlineEmission", loc=(-200, 20),
        )
        mix = spn._new_node(
            nt, "ShaderNodeMixShader", name="WUWA_OutlineMix", loc=(80, 120),
        )
        output_node = spn._new_node(
            nt, "ShaderNodeOutputMaterial", name="WUWA_OutlineOutput", loc=(320, 120),
        )
        color_socket = _wuwa_socket(emission, "inputs", 0, "Color")
        if color_socket is not None:
            try:
                color_socket.default_value = _WUWA_OUTLINE_COLOR
            except Exception:
                pass
        strength_socket = _wuwa_socket(emission, "inputs", 1, "Strength")
        if strength_socket is not None:
            try:
                strength_socket.default_value = 1.0
            except Exception:
                pass
        backfacing_socket = _wuwa_socket(geometry, "outputs", 1, "Backfacing")
        mix_fac_socket = _wuwa_socket(mix, "inputs", 0, "Fac")
        mix_front_socket = _wuwa_socket(mix, "inputs", 1)
        mix_back_socket = _wuwa_socket(mix, "inputs", 2)
        surface_socket = _wuwa_socket(output_node, "inputs", 0, "Surface")
        if backfacing_socket is not None and mix_fac_socket is not None:
            try:
                nt.links.new(backfacing_socket, mix_fac_socket)
            except Exception:
                pass
        transparent_output = _wuwa_socket(transparent, "outputs", 0, "BSDF")
        if transparent_output is not None and mix_front_socket is not None:
            try:
                nt.links.new(transparent_output, mix_front_socket)
            except Exception:
                pass
        emission_output = _wuwa_socket(emission, "outputs", 0, "Emission")
        if emission_output is not None and mix_back_socket is not None:
            try:
                nt.links.new(emission_output, mix_back_socket)
            except Exception:
                pass
        mix_output = _wuwa_socket(mix, "outputs", 0, "Shader")
        if mix_output is not None and surface_socket is not None:
            try:
                nt.links.new(mix_output, surface_socket)
            except Exception:
                pass
    for attr, value in (
        ("use_backface_culling", False),
        ("use_transparent_shadow", True),
        ("blend_method", "BLEND"),
        ("shadow_method", "BLEND"),
        ("surface_render_method", "BLENDED"),
    ):
        if hasattr(material, attr):
            try:
                setattr(material, attr, value)
            except Exception:
                pass
    try:
        material["ueviewer_wuwa_outline_shell"] = 1
        material["ueviewer_wuwa_family"] = sp.WUWA_FAMILY_OUTLINE
    except Exception:
        pass
    return material


def _copy_wuwa_outline_parent_and_transform(source, outline_obj):
    """Copy parent relation and world transform from the source mesh object."""
    try:
        outline_obj.parent = source.parent
    except Exception:
        pass
    for attr in ("parent_type", "parent_bone"):
        if hasattr(source, attr) and hasattr(outline_obj, attr):
            try:
                setattr(outline_obj, attr, getattr(source, attr))
            except Exception:
                pass
    try:
        outline_obj.matrix_parent_inverse = source.matrix_parent_inverse.copy()
    except Exception:
        pass
    try:
        outline_obj.matrix_world = source.matrix_world.copy()
    except Exception:
        pass


_MODIFIER_COPY_SKIP = {"rna_type", "name", "type", "execution_time", "persistent_uid"}


def _copy_wuwa_modifier_props(source_mod, target_mod):
    """Copy writable modifier settings from source_mod into target_mod."""
    props = getattr(getattr(source_mod, "bl_rna", None), "properties", None)
    if props is not None:
        for prop in props:
            ident = getattr(prop, "identifier", None)
            if not ident or ident in _MODIFIER_COPY_SKIP:
                continue
            if getattr(prop, "is_readonly", False):
                continue
            try:
                value = getattr(source_mod, ident)
            except Exception:
                continue
            try:
                setattr(target_mod, ident, value)
            except Exception:
                pass
        return
    try:
        items = list(vars(source_mod).items())
    except Exception:
        items = []
    for ident, value in items:
        if ident in _MODIFIER_COPY_SKIP or ident.startswith("_"):
            continue
        try:
            setattr(target_mod, ident, value)
        except Exception:
            pass


def _new_wuwa_modifier_copy(outline_obj, source_mod):
    try:
        copied = outline_obj.modifiers.new(
            name=getattr(source_mod, "name", ""), type=getattr(source_mod, "type", ""),
        )
    except Exception:
        return None
    _copy_wuwa_modifier_props(source_mod, copied)
    return copied


def _sync_wuwa_outline_vertex_groups(outline_obj, source):
    """Mirror source object vertex-group names/order onto the outline object."""
    source_groups = getattr(source, "vertex_groups", None)
    if source_groups is None:
        return
    try:
        names = [getattr(vg, "name", "") for vg in source_groups]
    except Exception:
        return
    target_groups = getattr(outline_obj, "vertex_groups", None)
    if target_groups is None:
        return
    try:
        target_names = [getattr(vg, "name", "") for vg in target_groups]
    except Exception:
        target_names = []
    if target_names == names:
        return
    try:
        target_groups.clear()
    except Exception:
        try:
            while len(target_groups):
                target_groups.remove(target_groups[0])
        except Exception:
            return
    for name in names:
        if not name:
            continue
        try:
            target_groups.new(name=name)
        except Exception:
            pass


def _sync_wuwa_outline_modifiers(outline_obj, source):
    """Sync source modifiers by name without discarding outline modifier edits.

    Armature modifier copies are refreshed from the source every call. Other
    source modifiers are copied when missing and preserved (including user
    edits) when already present. Exactly one WUWA_Outline SOLIDIFY modifier is
    kept with the fixed inverted-hull settings.
    """
    try:
        existing_mods = list(outline_obj.modifiers)
    except Exception:
        existing_mods = []
    source_mods = list(getattr(source, "modifiers", []) or [])
    source_armature_names = {
        getattr(mod, "name", None) for mod in source_mods
        if getattr(mod, "type", None) == "ARMATURE"
    }
    by_name = {}
    for mod in existing_mods:
        by_name.setdefault(getattr(mod, "name", ""), []).append(mod)
    for src_mod in source_mods:
        src_name = getattr(src_mod, "name", None)
        if not src_name or src_name == _WUWA_OUTLINE_MODIFIER_NAME:
            continue
        src_type = getattr(src_mod, "type", None)
        matches = by_name.get(src_name, [])
        target = matches[0] if matches else None
        if target is not None and getattr(target, "type", None) != src_type:
            try:
                outline_obj.modifiers.remove(target)
            except Exception:
                pass
            target = None
        if target is not None:
            if src_type == "ARMATURE":
                _copy_wuwa_modifier_props(src_mod, target)
            continue
        target = _new_wuwa_modifier_copy(outline_obj, src_mod)
        if target is not None:
            by_name.setdefault(src_name, []).append(target)
    try:
        for mod in list(outline_obj.modifiers):
            if (getattr(mod, "type", None) == "ARMATURE" and
                    getattr(mod, "name", "") not in source_armature_names):
                try:
                    outline_obj.modifiers.remove(mod)
                except Exception:
                    pass
    except Exception:
        pass
    solid_mods = [
        mod for mod in list(getattr(outline_obj, "modifiers", []) or [])
        if getattr(mod, "name", "") == _WUWA_OUTLINE_MODIFIER_NAME
    ]
    solid = None
    for mod in solid_mods:
        if solid is None and getattr(mod, "type", None) == "SOLIDIFY":
            solid = mod
        else:
            try:
                outline_obj.modifiers.remove(mod)
            except Exception:
                pass
    if solid is None:
        try:
            solid = outline_obj.modifiers.new(
                name=_WUWA_OUTLINE_MODIFIER_NAME, type="SOLIDIFY",
            )
        except Exception:
            return None
    for attr, value in (
        ("thickness", _WUWA_OUTLINE_THICKNESS),
        # Straddle the source surface instead of keeping an unshifted inner
        # layer. The Backfacing shader makes the outer front faces transparent
        # and outer back faces dark; with offset=1 the inner layer stayed
        # coincident with the source mesh and its backfaces painted the whole
        # character black in Eevee.
        ("offset", 0.0),
        ("use_rim", False),
        ("use_flip_normals", False),
        ("material_offset", 0),
    ):
        try:
            setattr(solid, attr, value)
        except Exception:
            pass
    try:
        mods = outline_obj.modifiers
        solid_index = None
        for idx, mod in enumerate(mods):
            if getattr(mod, "name", "") == _WUWA_OUTLINE_MODIFIER_NAME:
                solid_index = idx
                break
        if solid_index is not None and solid_index != len(mods) - 1 and hasattr(mods, "move"):
            mods.move(solid_index, len(mods) - 1)
    except Exception:
        pass
    return solid


def _is_wuwa_outline_shell(candidate, source_name):
    try:
        if getattr(candidate, "type", None) != "MESH":
            return False
        if not candidate.get(_WUWA_OUTLINE_PROP):
            return False
        return str(candidate.get(_WUWA_OUTLINE_SOURCE_PROP, "")) == str(source_name)
    except Exception:
        return False


def _unique_object_name(objects, base_name):
    name = base_name
    suffix = 1
    while suffix <= 10000:
        try:
            if objects.get(name) is None:
                return name
        except Exception:
            return name
        name = "%s.%03d" % (base_name, suffix)
        suffix += 1
    return name


def _find_wuwa_outline_shell(objects, source_name, outline_name):
    try:
        exact = objects.get(outline_name)
    except Exception:
        exact = None
    if exact is not None and _is_wuwa_outline_shell(exact, source_name):
        return exact
    try:
        for candidate in objects:
            if candidate is exact:
                continue
            if _is_wuwa_outline_shell(candidate, source_name):
                return candidate
    except Exception:
        pass
    return None


def remove_wuwa_outline_shells_for_source(source):
    """Remove any generated outline shells belonging to source."""
    if source is None:
        return 0
    source_name = getattr(source, "name", None)
    if not source_name:
        return 0
    objects = getattr(getattr(bpy, "data", None), "objects", None)
    if objects is None:
        return 0
    removed = 0
    try:
        candidates = list(objects)
    except Exception:
        return 0
    for candidate in candidates:
        if candidate is source:
            continue
        if not _is_wuwa_outline_shell(candidate, source_name) and \
                getattr(candidate, "name", None) != source_name + _WUWA_OUTLINE_SUFFIX:
            continue
        try:
            try:
                objects.remove(candidate, do_unlink=True)
            except TypeError:
                objects.remove(candidate)
            removed += 1
        except Exception:
            pass
    return removed


def _is_any_wuwa_outline_shell(candidate):
    try:
        return (
            getattr(candidate, "type", None) == "MESH"
            and bool(candidate.get(_WUWA_OUTLINE_PROP))
        )
    except Exception:
        return False


def _has_wuwa_character_family(obj):
    try:
        for slot in obj.material_slots:
            mat = getattr(slot, "material", None)
            if mat is None:
                continue
            try:
                family = mat.get("ueviewer_wuwa_family", None)
            except Exception:
                family = None
            if family in ("body", "hair", "face"):
                return True
            if not family:
                # Materials set up before the family property existed:
                # fall back to the material name.
                name = (getattr(mat, "name", "") or "").lower()
                if any(k in name for k in ("body", "hair", "bangs", "face")):
                    return True
    except Exception:
        return False
    return False


def update_wuwa_outline_shell(obj, options):
    """Create/refresh or remove the outline shell according to options.

    The off path removes shells unconditionally: gating removal on the
    material family (or on the source name still matching the shell's
    recorded source after a rename) left orphan shells behind and made
    the toggle appear to do nothing.
    """
    if obj is None or getattr(obj, "type", None) != "MESH":
        return None
    enabled = bool(getattr(options, "enable_wuwa_outline", True))
    if _is_any_wuwa_outline_shell(obj):
        if enabled:
            return obj
        objects = getattr(getattr(bpy, "data", None), "objects", None)
        if objects is not None:
            try:
                objects.remove(obj, do_unlink=True)
            except TypeError:
                try:
                    objects.remove(obj)
                except Exception:
                    pass
            except Exception:
                pass
        return None
    if not enabled:
        remove_wuwa_outline_shells_for_source(obj)
        return None
    if not _has_wuwa_character_family(obj):
        return None
    return ensure_wuwa_outline_shell(obj, options)


def ensure_wuwa_outline_shell(obj, options):
    """Create or reuse the inverted-hull outline duplicate for a character mesh.

    Returns the outline object, or None when skipped or unsupported.
    """
    if obj is None:
        return None
    try:
        if obj.get(_WUWA_OUTLINE_SKIP_PROP):
            return None
    except Exception:
        pass
    if getattr(obj, "type", None) != "MESH":
        return None
    data = getattr(bpy, "data", None)
    objects = getattr(data, "objects", None)
    if objects is None:
        return None
    source_name = getattr(obj, "name", None)
    if not source_name:
        return None
    outline_name = source_name + _WUWA_OUTLINE_SUFFIX
    outline_obj = _find_wuwa_outline_shell(objects, source_name, outline_name)
    if outline_obj is None:
        try:
            outline_obj = obj.copy()
        except Exception:
            return None
        try:
            outline_obj.name = _unique_object_name(objects, outline_name)
        except Exception:
            pass

    # Refresh mesh data from the current source on both create and reuse.
    source_mesh = getattr(obj, "data", None)
    if source_mesh is not None:
        try:
            outline_obj.data = source_mesh.copy()
        except Exception:
            pass
    try:
        outline_obj[_WUWA_OUTLINE_PROP] = 1
        outline_obj[_WUWA_OUTLINE_SOURCE_PROP] = source_name
        outline_obj[_WUWA_OUTLINE_SKIP_PROP] = True
    except Exception:
        pass
    # Keep the transparent/dark hull out of shadow and indirect-light paths so
    # Cycles (and Eevee shadow maps) do not let its dark backfaces black out
    # the character behind it.
    for attr in (
        "visible_shadow", "visible_diffuse", "visible_glossy",
        "visible_transmission", "visible_volume_scatter",
    ):
        if hasattr(outline_obj, attr):
            try:
                setattr(outline_obj, attr, False)
            except Exception:
                pass

    material = _get_or_create_wuwa_outline_material()
    mesh = getattr(outline_obj, "data", None)
    if material is not None and mesh is not None:
        try:
            mesh.materials.clear()
            mesh.materials.append(material)
        except Exception:
            pass
        try:
            for poly in mesh.polygons:
                poly.material_index = 0
        except Exception:
            pass
        try:
            for slot in outline_obj.material_slots:
                if getattr(slot, "link", "DATA") != "DATA":
                    slot.link = "DATA"
                if slot.material is not material:
                    slot.material = material
        except Exception:
            pass

    source_collections = list(getattr(obj, "users_collection", []) or [])
    try:
        for coll in list(getattr(outline_obj, "users_collection", []) or []):
            if coll not in source_collections:
                try:
                    coll.objects.unlink(outline_obj)
                except Exception:
                    pass
    except Exception:
        pass
    for coll in source_collections:
        try:
            if outline_obj.name not in coll.objects:
                coll.objects.link(outline_obj)
        except Exception:
            pass

    _copy_wuwa_outline_parent_and_transform(obj, outline_obj)
    _sync_wuwa_outline_vertex_groups(outline_obj, obj)
    _sync_wuwa_outline_modifiers(outline_obj, obj)
    return outline_obj

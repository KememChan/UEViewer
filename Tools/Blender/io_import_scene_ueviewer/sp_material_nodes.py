# -*- coding: utf-8 -*-
"""Silver Palace material node graph builder for Blender.

Builds a Principled BSDF based graph reflecting the resolved SPMaterialSpec:
PBR base/normal/MRA, lighting blend/Fresnel tints, fire, wet/rain/drips,
hair/anisotropy, glitter, face line, matcap and crystal/eye settings.
Exposes live tuning through the UEViewer_SP_Tuning node group.
"""

import os
import bpy

try:
    from . import material_builder
    from . import sp_material_spec as sp
except ImportError:
    import material_builder
    import sp_material_spec as sp

TUNING_GROUP_NAME = "UEViewer_SP_Tuning"

# Roles loaded as sRGB color data vs linear masks/data.
_COLOR_ROLES = {
    sp.ROLE_BASE_MAP,
    sp.ROLE_EMISSIVE_FIRE_MASK,
    sp.ROLE_GLITTER_TEXTURE,
    sp.ROLE_FACE_LINE,
    sp.ROLE_MATCAP,
    sp.ROLE_HAIR_GRADIENT,
    sp.ROLE_REACTOR_CENTRAL_TEX,
    sp.ROLE_REACTOR_FLOW_COLOR,
}

_ALL_ROLES = (
    sp.ROLE_BASE_MAP,
    sp.ROLE_NORMAL_MAP,
    sp.ROLE_MRA_MAP,
    sp.ROLE_LIGHTING_BLEND_MASK,
    sp.ROLE_ANISOTROPY_MASK,
    sp.ROLE_WET_MASK,
    sp.ROLE_EMISSIVE_FIRE_MASK,
    sp.ROLE_GLITTER_MASK,
    sp.ROLE_GLITTER_TEXTURE,
    sp.ROLE_DISTORTION_MAP,
    sp.ROLE_DRIPS_TEX,
    sp.ROLE_RAIN_DROP,
    sp.ROLE_HAIR_GRADIENT,
    sp.ROLE_HAIR_MASK,
    sp.ROLE_CROWN_LIGHT,
    sp.ROLE_JITTER_NORMAL,
    sp.ROLE_HAIR_SHADOW_NOISE,
    sp.ROLE_FACE_LINE,
    sp.ROLE_MATCAP,
    sp.ROLE_REACTOR_CENTRAL_TEX,
    sp.ROLE_REACTOR_REFRACTION_MAP,
    sp.ROLE_REACTOR_FLOW_COLOR,
    sp.ROLE_REACTOR_FLOW_MASK,
)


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
            # Some color sockets in older Blender builds reject alpha forms.
            if isinstance(value, (tuple, list)):
                if len(value) == 3:
                    socket.default_value = (value[0], value[1], value[2], 1.0)
                elif len(value) == 4:
                    socket.default_value = (value[0], value[1], value[2])


def _rgba(value, default=(1.0, 1.0, 1.0, 1.0)):
    if value is None:
        return default
    if isinstance(value, (int, float)):
        return (float(value), float(value), float(value), 1.0)
    vals = list(value)
    if len(vals) >= 4:
        return (float(vals[0]), float(vals[1]), float(vals[2]), float(vals[3]))
    if len(vals) == 3:
        return (float(vals[0]), float(vals[1]), float(vals[2]), 1.0)
    return default


def _vec3(value, default=(0.0, 0.0, 0.0)):
    if value is None:
        return default
    if isinstance(value, (int, float)):
        return (float(value), float(value), float(value))
    vals = list(value)
    if len(vals) >= 3:
        return (float(vals[0]), float(vals[1]), float(vals[2]))
    if len(vals) == 1:
        return (float(vals[0]), float(vals[0]), float(vals[0]))
    return default


def _mix_color(nt, fac, color1, color2, blend_type="MIX", name=None, loc=(0, 0)):
    if hasattr(bpy.types, "ShaderNodeMix"):
        node = _new_node(nt, "ShaderNodeMix", name=name, loc=loc)
        try:
            node.data_type = "RGBA"
            node.blend_type = blend_type
            _set_or_link(nt, node.inputs[0], fac)
            _set_or_link(nt, node.inputs[6], color1)
            _set_or_link(nt, node.inputs[7], color2)
            return node.outputs[2]
        except Exception:
            pass
    node = _new_node(nt, "ShaderNodeMixRGB", name=name, loc=loc)
    try:
        node.blend_type = blend_type
    except Exception:
        pass
    _set_or_link(nt, node.inputs["Fac"], fac)
    _set_or_link(nt, node.inputs["Color1"], color1)
    _set_or_link(nt, node.inputs["Color2"], color2)
    return node.outputs["Color"]


def _mix_float(nt, fac, value1, value2, name=None, loc=(0, 0)):
    if hasattr(bpy.types, "ShaderNodeMix"):
        node = _new_node(nt, "ShaderNodeMix", name=name, loc=loc)
        try:
            node.data_type = "FLOAT"
            _set_or_link(nt, node.inputs[0], fac)
            _set_or_link(nt, node.inputs[2], value1)
            _set_or_link(nt, node.inputs[3], value2)
            return node.outputs[0]
        except Exception:
            pass
    node = _new_node(nt, "ShaderNodeMixRGB", name=name, loc=loc)
    _set_or_link(nt, node.inputs["Fac"], fac)
    _set_or_link(nt, node.inputs["Color1"], value1)
    _set_or_link(nt, node.inputs["Color2"], value2)
    return node.outputs["Color"]


def _math(nt, op, a, b=None, c=None, clamp=False, name=None, loc=(0, 0)):
    node = _new_node(nt, "ShaderNodeMath", name=name, loc=loc)
    node.operation = op
    try:
        node.use_clamp = clamp
    except Exception:
        pass
    _set_or_link(nt, node.inputs[0], a)
    if b is not None:
        _set_or_link(nt, node.inputs[1], b)
    if c is not None:
        _set_or_link(nt, node.inputs[2], c)
    return node.outputs[0]


def _rgb_to_bw(nt, color_socket, name=None, loc=(0, 0)):
    if hasattr(bpy.types, "ShaderNodeRGBToBW"):
        node = _new_node(nt, "ShaderNodeRGBToBW", name=name, loc=loc)
        _set_or_link(nt, node.inputs["Color"], color_socket)
        return node.outputs["Val"]
    sep_class = "ShaderNodeSeparateColor" if hasattr(bpy.types, "ShaderNodeSeparateColor") else "ShaderNodeSeparateRGB"
    sep = _new_node(nt, sep_class, name=name, loc=loc)
    _set_or_link(nt, sep.inputs["Color" if "Color" in sep.inputs else "Image"], color_socket)
    r = sep.outputs["Red" if "Red" in sep.outputs else "R"]
    g = sep.outputs["Green" if "Green" in sep.outputs else "G"]
    b = sep.outputs["Blue" if "Blue" in sep.outputs else "B"]
    add1 = _math(nt, "ADD", r, g)
    add2 = _math(nt, "ADD", add1, b)
    return _math(nt, "MULTIPLY", add2, 0.3333333)


def _separate_color(nt, color_socket, name=None, loc=(0, 0)):
    sep_class = "ShaderNodeSeparateColor" if hasattr(bpy.types, "ShaderNodeSeparateColor") else "ShaderNodeSeparateRGB"
    sep = _new_node(nt, sep_class, name=name, loc=loc)
    _set_or_link(nt, sep.inputs["Color" if "Color" in sep.inputs else "Image"], color_socket)
    r = sep.outputs["Red" if "Red" in sep.outputs else "R"]
    g = sep.outputs["Green" if "Green" in sep.outputs else "G"]
    b = sep.outputs["Blue" if "Blue" in sep.outputs else "B"]
    return sep, r, g, b


def _combine_xyz(nt, x, y, z, name=None, loc=(0, 0)):
    node = _new_node(nt, "ShaderNodeCombineXYZ", name=name, loc=loc)
    _set_or_link(nt, node.inputs["X"], x)
    _set_or_link(nt, node.inputs["Y"], y)
    _set_or_link(nt, node.inputs["Z"], z)
    return node.outputs["Vector"]


def _value_node(nt, name, value, loc=(0, 0)):
    node = _new_node(nt, "ShaderNodeValue", name=name, loc=loc)
    try:
        node.outputs[0].default_value = float(value)
    except Exception:
        pass
    return node.outputs[0]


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
    is_color = role in _COLOR_ROLES
    try:
        image = material_builder.load_image(path, is_color=is_color)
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


def _get_or_create_tuning_group():
    if TUNING_GROUP_NAME in bpy.data.node_groups:
        return bpy.data.node_groups[TUNING_GROUP_NAME]
    ng = bpy.data.node_groups.new(TUNING_GROUP_NAME, "ShaderNodeTree")
    defaults = (
        ("Specular Scale", 0.25),
        ("Roughness Offset", 0.0),
        ("Emissive Multiplier", 1.0),
        ("Time", 0.0),
    )
    if hasattr(ng, "interface"):
        for name, default in defaults:
            sock_in = ng.interface.new_socket(name, in_out="INPUT", socket_type="NodeSocketFloat")
            try:
                sock_in.default_value = default
            except Exception:
                pass
            sock_out = ng.interface.new_socket(name, in_out="OUTPUT", socket_type="NodeSocketFloat")
            try:
                sock_out.default_value = default
            except Exception:
                pass
    else:
        for name, _default in defaults:
            ng.inputs.new("NodeSocketFloat", name)
            ng.outputs.new("NodeSocketFloat", name)
    group_in = ng.nodes.new("NodeGroupInput")
    group_out = ng.nodes.new("NodeGroupOutput")
    for name, default in defaults:
        try:
            src = group_in.outputs.get(name)
            dst = group_out.inputs.get(name)
            if src and dst:
                ng.links.new(src, dst)
        except Exception:
            pass
    return ng


def _add_time_driver(socket):
    try:
        driver = socket.driver_add("default_value").driver
        scene = getattr(bpy.context, "scene", None)
        if scene is not None:
            var = driver.variables.new()
            var.name = "frame_current"
            var.type = "SINGLE_PROP"
            target = var.targets[0]
            target.id_type = "SCENE"
            target.id = scene
            target.data_path = "frame_current"
            driver.expression = "frame_current / 24.0"
        else:
            driver.expression = "frame / 24.0"
    except Exception:
        pass


def _add_scroll_mapping(nt, name, uv_socket, tile_xy, offset_xy, speed_xy, time_socket, loc=(0, 0)):
    """Create Mapping node: UV * tile.xy + offset.xy + time * speed.xy."""
    tile_x, tile_y = float(tile_xy[0]), float(tile_xy[1])
    off_x, off_y = float(offset_xy[0]), float(offset_xy[1])
    speed_x, speed_y = float(speed_xy[0]), float(speed_xy[1])
    time_x = _math(nt, "MULTIPLY", time_socket, speed_x, name=name + "_TimeX")
    time_y = _math(nt, "MULTIPLY", time_socket, speed_y, name=name + "_TimeY")
    loc_x = _math(nt, "ADD", time_x, off_x, name=name + "_OffX")
    loc_y = _math(nt, "ADD", time_y, off_y, name=name + "_OffY")
    offset = _combine_xyz(nt, loc_x, loc_y, 0.0, name=name + "_Offset")
    mapping = _new_node(nt, "ShaderNodeMapping", name=name, loc=loc)
    try:
        mapping.inputs["Scale"].default_value = (tile_x, tile_y, 1.0)
        mapping.inputs["Location"].default_value = (0.0, 0.0, 0.0)
    except Exception:
        pass
    _set_or_link(nt, mapping.inputs["Vector"], uv_socket)
    for link in list(mapping.inputs["Location"].links):
        nt.links.remove(link)
    nt.links.new(offset, mapping.inputs["Location"])
    return mapping.outputs["Vector"]


def _feature_enabled(options, name):
    return bool(getattr(options, name, False))


def _make_state(nt, spec, search_dirs, options, recipe):
    state = {
        "textures": {},
        "emission_sockets": [],
        "time_socket": None,
        "uv_socket": None,
        "alpha_socket": None,
        "has_alpha": False,
        "enable_emission": _feature_enabled(options, "enable_emission"),
    }

    enable_pbr = _feature_enabled(options, "enable_pbr_maps")
    enable_toon = _feature_enabled(options, "enable_toon_fresnel") and bool(
        recipe.get("fresnel") or recipe.get("hair") or recipe.get("face") or recipe.get("eye")
    )
    enable_wet = _feature_enabled(options, "enable_wet_rain") and bool(recipe.get("wet"))
    enable_fire = _feature_enabled(options, "enable_fire_glitter") and bool(
        recipe.get("fire") or recipe.get("glitter")
    )
    enable_matcap = _feature_enabled(options, "enable_matcap") and bool(
        spec.has_role(sp.ROLE_MATCAP)
    )
    enable_reactor = _feature_enabled(options, "enable_reactor") and bool(recipe.get("reactor"))

    active_roles = {sp.ROLE_BASE_MAP, sp.ROLE_NORMAL_MAP}
    if enable_pbr:
        active_roles.add(sp.ROLE_MRA_MAP)
    if enable_toon:
        active_roles.update({
            sp.ROLE_LIGHTING_BLEND_MASK, sp.ROLE_ANISOTROPY_MASK,
            sp.ROLE_HAIR_GRADIENT, sp.ROLE_HAIR_MASK, sp.ROLE_CROWN_LIGHT,
            sp.ROLE_HAIR_SHADOW_NOISE, sp.ROLE_FACE_LINE, sp.ROLE_JITTER_NORMAL,
        })
    if enable_wet:
        active_roles.update({sp.ROLE_WET_MASK, sp.ROLE_DRIPS_TEX, sp.ROLE_RAIN_DROP})
    if enable_fire:
        active_roles.update({
            sp.ROLE_EMISSIVE_FIRE_MASK, sp.ROLE_DISTORTION_MAP,
            sp.ROLE_GLITTER_MASK, sp.ROLE_GLITTER_TEXTURE,
        })
    if enable_matcap:
        active_roles.add(sp.ROLE_MATCAP)
    if enable_reactor:
        active_roles.update({
            sp.ROLE_REACTOR_CENTRAL_TEX, sp.ROLE_REACTOR_REFRACTION_MAP,
            sp.ROLE_REACTOR_FLOW_COLOR, sp.ROLE_REACTOR_FLOW_MASK,
        })

    needs_uv = enable_wet or enable_fire or enable_reactor
    if needs_uv:
        texcoord = _new_node(nt, "ShaderNodeTexCoord", name="SP_TexCoord", loc=(-1500, 0))
        try:
            state["uv_socket"] = texcoord.outputs["UV"]
        except Exception:
            state["uv_socket"] = None

    needs_tuning = enable_pbr or enable_toon or enable_fire or enable_reactor
    if needs_tuning:
        tuning = _new_node(nt, "ShaderNodeGroup", name="SP_Tuning", label="SP Tuning", loc=(-1500, -350))
        tuning.node_tree = _get_or_create_tuning_group()
        for input_name, option_name, default in (
            ("Specular Scale", "specular_scale", 0.25),
            ("Roughness Offset", "roughness_offset", 0.0),
            ("Emissive Multiplier", "emissive_mult", 1.0),
        ):
            sock = tuning.inputs.get(input_name)
            if sock is not None:
                value = getattr(options, option_name, None)
                if value is None and option_name == "emissive_mult":
                    value = getattr(options, "emissive_multiplier", default)
                try:
                    sock.default_value = float(value if value is not None else default)
                except Exception:
                    pass
        state["tuning"] = tuning

    needs_time = enable_wet or enable_fire or enable_reactor
    if needs_time:
        time_socket = _value_node(nt, "SP_Time", 0.0, loc=(-1500, -600))
        _add_time_driver(time_socket)
        state["time_socket"] = time_socket

    # Load only role textures belonging to enabled feature groups.
    y = 700
    for role in _ALL_ROLES:
        if role not in active_roles:
            continue
        node = _texture(nt, role, spec, search_dirs, loc=(-1200, y))
        if node is not None:
            state["textures"][role] = node
        y -= 150
    return state


def _build_toon(nt, spec, base_socket, state):
    """Apply Lighting Blend Mask + Color Offset + Fresnel rim tint."""
    tex = state["textures"]
    lb_socket = None
    lb_node = tex.get(sp.ROLE_LIGHTING_BLEND_MASK)
    if lb_node is not None:
        _sep, r, _g, _b = _separate_color(nt, lb_node.outputs["Color"], name="SP_LBMask", loc=(-950, 500))
        lb_socket = r
    # View-facing factor (approximates the N.V/Fresnel ramp).
    layer = _new_node(nt, "ShaderNodeLayerWeight", name="SP_FresnelLayer", loc=(-1100, -100))
    try:
        layer.inputs["Blend"].default_value = 0.5
    except Exception:
        pass
    facing = layer.outputs["Facing"]
    lit_factor = _math(nt, "SUBTRACT", 1.0, facing, clamp=True, name="SP_ToonLitFactor", loc=(-900, -100))

    light_col = _rgba(spec.get_vector("Color Offset in Light", (1.0, 1.0, 1.0, 1.0)))
    shade_col = _rgba(spec.get_vector("Color Offset in Shade", (1.0, 1.0, 1.0, 1.0)))
    toon_tint = _mix_color(
        nt, lit_factor, shade_col, light_col, blend_type="MIX",
        name="SP_ToonTint", loc=(-700, 250),
    )
    if lb_socket is not None:
        factor = _math(nt, "MULTIPLY", lb_socket, 0.35, name="SP_ToonMaskFactor", loc=(-700, 80))
    else:
        factor = 0.35
    # Subtle neutral-centered multiplication (matching the UEViewer shader).
    mid_col = tuple(0.92 + 0.09 * ((light_col[i] + shade_col[i]) * 0.5) for i in range(3)) + (1.0,)
    toon_mul = _mix_color(nt, 0.35, toon_tint, mid_col, blend_type="MIX", name="SP_ToonMul", loc=(-480, 220))
    base_socket = _mix_color(nt, factor, base_socket, toon_mul, blend_type="MULTIPLY", name="SP_ToonBase", loc=(-250, 300))

    # Fresnel rim contribution (fed to emission blend later). Only add it when
    # the material actually defines Fresnel colors; do not inject warm defaults
    # into materials that never enable the Fresnel feature.
    fres_light_val = spec.get_vector("Fresnel In Light Color")
    fres_shade_val = spec.get_vector("Fresnel In Shade Color")
    if state.get("enable_emission", False) and (fres_light_val is not None or fres_shade_val is not None):
        fres_light = _rgba(fres_light_val, (0.0, 0.0, 0.0, 1.0))
        fres_shade = _rgba(fres_shade_val, (0.0, 0.0, 0.0, 1.0))
        fres_strength = spec.get_scalar("Fresnel Light Strength", 0.55)
        fres_col = _mix_color(nt, lit_factor, fres_shade, fres_light, blend_type="MIX", name="SP_FresnelColor", loc=(-700, -330))
        fres_fac = _math(
            nt, "MULTIPLY", facing, max(0.0, float(fres_strength)) * 0.25,
            clamp=True, name="SP_FresnelStrength", loc=(-700, -520),
        )
        fres_rim = _mix_color(nt, fres_fac, (0.0, 0.0, 0.0, 1.0), fres_col, blend_type="MIX", name="SP_FresnelRim", loc=(-450, -360))
        state["emission_sockets"].append(fres_rim)
    return base_socket


def _build_wet(nt, spec, base_socket, rough_socket, state):
    tex = state["textures"]
    uv = state["uv_socket"]
    time_socket = state["time_socket"]
    wet_socket = None
    wet_node = tex.get(sp.ROLE_WET_MASK)
    if wet_node is not None:
        wet_socket = _rgb_to_bw(nt, wet_node.outputs["Color"], name="SP_WetMaskBW", loc=(-900, -700))
        wet_socket = _math(nt, "MULTIPLY", wet_socket, 0.75, clamp=True, name="SP_WetMaskFactor", loc=(-700, -700))
    drops_sockets = []
    drips_node = tex.get(sp.ROLE_DRIPS_TEX)
    if drips_node is not None and uv is not None:
        drips_tile = _rgba(spec.get_vector("Drips Tilling&Offset", (1.0, 1.0, 0.0, 0.0)))
        # Match the UEViewer shader: XY tiling, ZW initial offset, fixed vertical scroll.
        mapping_vec = _add_scroll_mapping(
            nt, "SP_DripsMapping", uv,
            (drips_tile[0], drips_tile[1]), (drips_tile[2], drips_tile[3]),
            (0.0, -0.05), time_socket, loc=(-1150, -900),
        )
        try:
            nt.links.new(mapping_vec, drips_node.inputs["Vector"])
        except Exception:
            pass
        drops_sockets.append(_rgb_to_bw(nt, drips_node.outputs["Color"], name="SP_DripsBW", loc=(-900, -900)))
    rain_node = tex.get(sp.ROLE_RAIN_DROP)
    if rain_node is not None and uv is not None:
        drop_tile = _rgba(spec.get_vector("Drop Tilling&Offset", (1.0, 1.0, 0.0, 0.0)))
        drop_scale = float(spec.get_scalar("Drop Scale", 0.12))
        scroll = 0.2 + drop_scale
        mapping_vec = _add_scroll_mapping(
            nt, "SP_RainMapping", uv,
            (drop_tile[0], drop_tile[1]), (drop_tile[2], drop_tile[3]),
            (0.02 * scroll, -0.06 * scroll), time_socket, loc=(-1150, -1100),
        )
        try:
            nt.links.new(mapping_vec, rain_node.inputs["Vector"])
        except Exception:
            pass
        drops_sockets.append(_rgb_to_bw(nt, rain_node.outputs["Color"], name="SP_RainBW", loc=(-900, -1100)))
    drops_socket = None
    for i, sock in enumerate(drops_sockets):
        drops_socket = sock if drops_socket is None else _math(nt, "MAXIMUM", drops_socket, sock, name="SP_DropsMax%d" % i, loc=(-600, -950))
    if drops_socket is not None:
        drops_socket = _math(nt, "MULTIPLY", drops_socket, 0.5, clamp=True, name="SP_DropsFactor", loc=(-420, -950))
        if wet_socket is not None:
            wet_socket = _math(nt, "ADD", wet_socket, drops_socket, clamp=True, name="SP_Wetness", loc=(-250, -800))
        else:
            wet_socket = drops_socket
    if wet_socket is not None:
        # Dampen base color slightly, similar to UEViewer wet tone.
        wet_fac = _math(nt, "MULTIPLY", wet_socket, 0.25, clamp=True, name="SP_WetBaseFactor", loc=(-250, -650))
        base_socket = _mix_color(nt, wet_fac, base_socket, (0.6, 0.66, 0.72, 1.0), blend_type="MIX", name="SP_WetBase", loc=(-40, 250))
        if rough_socket is not None:
            # Lerp roughness toward Wet Roughness.
            wet_rough = spec.get_scalar("Wet Roughness", 0.6)
            rough_factor = _math(nt, "MULTIPLY", wet_socket, 0.65, clamp=True, name="SP_WetRoughFactor", loc=(-420, -650))
            rough_shift = _math(nt, "SUBTRACT", wet_rough, rough_socket, name="SP_WetRoughDelta", loc=(-250, -520))
            rough_delta = _math(nt, "MULTIPLY", rough_shift, rough_factor, name="SP_WetRoughScaled", loc=(-80, -520))
            rough_socket = _math(nt, "ADD", rough_socket, rough_delta, clamp=True, name="SP_WetRoughness", loc=(80, -520))
    return base_socket, rough_socket


def _build_fire(nt, spec, state):
    tex = state["textures"]
    master = spec.master
    if master != sp.MASTER_HAIR_FIRE and sp.ROLE_EMISSIVE_FIRE_MASK not in tex:
        return None
    fire_node = tex.get(sp.ROLE_EMISSIVE_FIRE_MASK)
    uv = state["uv_socket"]
    time_socket = state["time_socket"]
    fire_tile = _rgba(spec.get_vector("Fire_TillingRG_SpeedBA", (6.0, 4.0, 0.1, 0.1)))
    fire_uv = uv
    if uv is not None and fire_node is not None:
        fire_uv = _add_scroll_mapping(
            nt, "SP_FireMapping", uv,
            (fire_tile[0], fire_tile[1]), (0.0, 0.0),
            (fire_tile[2], fire_tile[3]), time_socket, loc=(-1150, -1350),
        )
        # Optional distortion map offsets the fire sample.
        distortion_node = tex.get(sp.ROLE_DISTORTION_MAP)
        if distortion_node is not None:
            dist_tile = spec.get_vector("DistortionMap_TillingRG_SpeedBA", (4.0, 2.0, 0.06, 0.15))
            dist_uv = _add_scroll_mapping(
                nt, "SP_DistortionMapping", uv,
                (dist_tile[0], dist_tile[1]), (0.0, 0.0),
                (dist_tile[2], dist_tile[3]), time_socket, loc=(-1150, -1550),
            )
            try:
                nt.links.new(dist_uv, distortion_node.inputs["Vector"])
            except Exception:
                pass
            _sep, dr, dg, _db = _separate_color(nt, distortion_node.outputs["Color"], name="SP_DistortionSeparate", loc=(-900, -1550))
            strength_x = spec.get_scalar("Distortion X Strength", 0.1)
            strength_y = spec.get_scalar("Distortion Y Strength", 0.5)
            dx = _math(nt, "MULTIPLY", _math(nt, "SUBTRACT", dr, 0.5), strength_x, name="SP_DistortX", loc=(-700, -1500))
            dy = _math(nt, "MULTIPLY", _math(nt, "SUBTRACT", dg, 0.5), strength_y, name="SP_DistortY", loc=(-700, -1600))
            dist_offset = _combine_xyz(nt, dx, dy, 0.0, name="SP_DistortOffset", loc=(-520, -1550))
            # fire_uv + dist_offset
            vadd = _new_node(nt, "ShaderNodeVectorMath", name="SP_FireDistortAdd", loc=(-340, -1350))
            vadd.operation = "ADD"
            _set_or_link(nt, vadd.inputs[0], fire_uv)
            _set_or_link(nt, vadd.inputs[1], dist_offset)
            fire_uv = vadd.outputs["Vector"]
        try:
            nt.links.new(fire_uv, fire_node.inputs["Vector"])
        except Exception:
            pass
    fire_value = None
    if fire_node is not None:
        bw = _rgb_to_bw(nt, fire_node.outputs["Color"], name="SP_FireBW", loc=(-900, -1350))
        fire_value = _math(nt, "MULTIPLY", bw, fire_node.outputs["Alpha"], name="SP_FireValue", loc=(-700, -1350))
    else:
        # Procedural fallback for HairFire without a fire texture.
        noise = _new_node(nt, "ShaderNodeTexNoise", name="SP_FireProcedural", loc=(-900, -1350))
        try:
            noise.noise_dimensions = "4D"
            noise.inputs["Scale"].default_value = 3.0
            noise.inputs["Detail"].default_value = 2.0
            if "W" in noise.inputs:
                _set_or_link(nt, noise.inputs["W"], time_socket)
        except Exception:
            pass
        fire_value = noise.outputs["Fac"]

    fire1 = _rgba(spec.get_vector("Fire Color 1", (0.191202, 0.038204, 0.004391, 1.0)))
    fire2 = _rgba(spec.get_vector("Fire Color 2", (0.822786, 0.130136, 0.014444, 1.0)))
    fire3 = _rgba(spec.get_vector("Fire Color 3", (8.0, 1.5, 0.0, 0.0)))
    low_mix = _mix_color(nt, _math(nt, "MULTIPLY", fire_value, 2.0, clamp=True, loc=(-500, -1300)),
                         fire1, fire2, blend_type="MIX", name="SP_FireColorLow", loc=(-300, -1300))
    high_fac = _math(nt, "MULTIPLY", _math(nt, "SUBTRACT", fire_value, 0.45), 2.0, clamp=True, loc=(-500, -1450))
    fire_color = _mix_color(nt, high_fac, low_mix, fire3, blend_type="MIX", name="SP_FireColorRamp", loc=(-100, -1300))

    strength_light = spec.get_scalar("Fire Strength in Light", 1.0)
    strength_shade = spec.get_scalar("Fire Strength in Shade", 1.0)
    if master == sp.MASTER_HAIR_FIRE:
        if spec.get_scalar("Fire Strength in Light") is None and spec.get_scalar("Fire Strength in Shade") is None:
            hair_fire = spec.get_scalar("Fire", 0.03)
            strength_light = hair_fire
            strength_shade = hair_fire
    strength = max(0.0, (float(strength_light) + float(strength_shade)) * 0.5)
    emissive = spec.get_scalar("Fire_Emissive", 1.0)
    fire_strength = _math(nt, "MULTIPLY", fire_value, strength * max(0.0, float(emissive)) * 0.14, name="SP_FireStrength", loc=(100, -1400))
    fire_emit = _mix_color(
        nt, 1.0, fire_color, fire_strength, blend_type="MULTIPLY",
        name="SP_FireEmission", loc=(300, -1300),
    )
    if fire_node is not None and master == sp.MASTER_HAIR_FIRE:
        # HairFire cards are nearly invisible at rest; scale alpha by the Fire parameter.
        fire_alpha = _math(
            nt, "MULTIPLY", fire_node.outputs["Alpha"],
            max(0.0, strength * max(0.0, float(emissive)) * 2.0),
            clamp=True, name="SP_HairFireAlpha", loc=(100, -1550),
        )
        state["alpha_socket"] = fire_alpha
        state["has_alpha"] = True
    return fire_emit


def _build_glitter(nt, spec, state):
    tex = state["textures"]
    uv = state["uv_socket"]
    time_socket = state["time_socket"]
    mask_socket = 1.0
    mask_node = tex.get(sp.ROLE_GLITTER_MASK)
    if mask_node is not None:
        mask_socket = _rgb_to_bw(nt, mask_node.outputs["Color"], name="SP_GlitterMaskBW", loc=(-900, -1750))
    glitter_node = tex.get(sp.ROLE_GLITTER_TEXTURE)
    brightness = None
    if glitter_node is not None:
        tile = _rgba(spec.get_vector("Glitter1 Tilling&Offset", (150.0, 150.0, 0.0, 0.0)))
        speed = spec.get_scalar("Glitter1 Speed", 0.25)
        speed_vector = (speed, -speed * 0.7, 0.0, 0.0)
        if uv is not None:
            g_uv = _add_scroll_mapping(
                nt, "SP_GlitterMapping", uv,
                (tile[0], tile[1]), (tile[2], tile[3]),
                (speed_vector[0], speed_vector[1]),
                time_socket, loc=(-1150, -1750),
            )
            try:
                nt.links.new(g_uv, glitter_node.inputs["Vector"])
            except Exception:
                pass
        brightness = _rgb_to_bw(nt, glitter_node.outputs["Color"], name="SP_GlitterTexBW", loc=(-900, -1950))
    else:
        noise = _new_node(nt, "ShaderNodeTexNoise", name="SP_GlitterProcedural", loc=(-900, -1950))
        try:
            noise.inputs["Scale"].default_value = 12.0
            noise.inputs["Detail"].default_value = 1.0
            if "W" in noise.inputs:
                _set_or_link(nt, noise.inputs["W"], time_socket)
        except Exception:
            pass
        brightness = noise.outputs["Fac"]
    smooth = max(0.01, float(spec.get_scalar("Glitter1 Smooth", 0.15)))
    sparkle = _math(
        nt, "MULTIPLY", _math(nt, "SUBTRACT", brightness, 1.0 - smooth, loc=(-650, -1950)),
        _math(nt, "SUBTRACT", 1.0, brightness, loc=(-650, -2050)),
        clamp=True, name="SP_GlitterSparkle", loc=(-450, -1950),
    )
    layer = _new_node(nt, "ShaderNodeLayerWeight", name="SP_GlitterView", loc=(-900, -2150))
    view = layer.outputs["Facing"]
    strength = float(spec.get_scalar("Glitter Strength", 5.0))
    highlight = float(spec.get_scalar("Glitter Highlight Strength", 10.0))
    factor = _math(
        nt, "MULTIPLY",
        _math(nt, "MULTIPLY", mask_socket, sparkle, loc=(-250, -1850)),
        _math(nt, "MULTIPLY", view, (strength + highlight) * 0.05, loc=(-250, -2000)),
        name="SP_GlitterFactor", loc=(-50, -1900),
    )
    color = _rgba(spec.get_vector("Glitter Color1", (1.0, 0.6, 0.2, 1.0)))
    return _mix_color(nt, factor, (0.0, 0.0, 0.0, 1.0), color, blend_type="MIX", name="SP_GlitterEmission", loc=(150, -1850))


def _build_reactor(nt, spec, state):
    """Build GeneralReactor/FlowLight self-illuminated energy emission."""
    tex = state["textures"]
    uv = state["uv_socket"]
    time_socket = state["time_socket"]
    base_color = _rgba(spec.get_vector("Base Color", (0.0, 0.0, 0.0, 1.0)), (0.0, 0.0, 0.0, 1.0))
    edge_color = _rgba(spec.get_vector("Edge Color Tint", (0.0, 0.0, 0.0, 1.0)), (0.0, 0.0, 0.0, 1.0))
    center_color = _rgba(spec.get_vector("Center Color Tint", (0.37, 0.33, 1.0, 1.0)), (0.37, 0.33, 1.0, 1.0))
    flow_tint_val = spec.get_vector("FlowLightColor")
    flow_tint = _rgba(flow_tint_val, center_color) if flow_tint_val is not None else center_color
    intensity = max(0.0, float(spec.get_scalar("Central Tex Total Intensity", 3.0)))
    flow_intensity = max(intensity * 0.5, 0.5)

    result = _rgba(base_color)
    central_node = tex.get(sp.ROLE_REACTOR_CENTRAL_TEX)
    if central_node is not None:
        tile = _rgba(spec.get_vector("Central Tex Tilling and Offset", (0.0, 0.0, 0.5, 0.5)), (0.0, 0.0, 0.5, 0.5))
        tx = tile[0] if tile[0] > 0.0 else 1.0
        ty = tile[1] if tile[1] > 0.0 else 1.0
        if uv is not None:
            try:
                mapping = _add_scroll_mapping(
                    nt, "SP_ReactorCentralMapping", uv,
                    (tx, ty), (tile[2], tile[3]), (0.0, 0.0), time_socket,
                    loc=(-1300, -1100),
                )
                nt.links.new(mapping, central_node.inputs["Vector"])
            except Exception:
                pass
        lum = _rgb_to_bw(nt, central_node.outputs["Color"], name="SP_ReactorCentralLum", loc=(-1000, -1200))
        mixfac = _math(nt, "MULTIPLY", lum, 2.0, clamp=True, name="SP_ReactorCenterFactor", loc=(-800, -1200))
        tint = _mix_color(nt, mixfac, edge_color, center_color, blend_type="MIX", name="SP_ReactorTint", loc=(-800, -1000))
        central_tinted = _mix_color(
            nt, 1.0, central_node.outputs["Color"], tint, blend_type="MULTIPLY",
            name="SP_ReactorCentralTinted", loc=(-600, -1100),
        )
        scale = _rgba((intensity, intensity, intensity, 1.0), (1.0, 1.0, 1.0, 1.0))
        central_glow = _mix_color(
            nt, 1.0, central_tinted, scale, blend_type="MULTIPLY",
            name="SP_ReactorCentralGlow", loc=(-400, -1100),
        )
        result = _mix_color(
            nt, 1.0, result, central_glow, blend_type="ADD",
            name="SP_ReactorBaseGlow", loc=(-200, -1000),
        )

    flow_node = tex.get(sp.ROLE_REACTOR_FLOW_COLOR)
    if flow_node is not None:
        if uv is not None:
            try:
                flow_mapping = _add_scroll_mapping(
                    nt, "SP_ReactorFlowMapping", uv,
                    (2.0, 2.0), (0.0, 0.0), (0.06, -0.04), time_socket,
                    loc=(-1300, -1250),
                )
                nt.links.new(flow_mapping, flow_node.inputs["Vector"])
            except Exception:
                pass
        flow_col = _mix_color(
            nt, 1.0, flow_node.outputs["Color"], _rgba(flow_tint, center_color),
            blend_type="MULTIPLY", name="SP_ReactorFlowTint", loc=(-600, -1250),
        )
        flow_mask = 1.0
        mask_node = tex.get(sp.ROLE_REACTOR_FLOW_MASK)
        if mask_node is not None:
            if uv is not None:
                try:
                    mask_mapping = _add_scroll_mapping(
                        nt, "SP_ReactorFlowMaskMapping", uv,
                        (1.0, 1.0), (0.0, 0.0), (0.0, 0.05), time_socket,
                        loc=(-1300, -1400),
                    )
                    nt.links.new(mask_mapping, mask_node.inputs["Vector"])
                except Exception:
                    pass
            flow_mask = _rgb_to_bw(nt, mask_node.outputs["Color"], name="SP_ReactorFlowMaskBW", loc=(-1000, -1400))
        flow_masked = _mix_color(
            nt, 1.0, flow_col, flow_mask, blend_type="MULTIPLY",
            name="SP_ReactorFlowMasked", loc=(-400, -1250),
        )
        flow_scale = _rgba((flow_intensity, flow_intensity, flow_intensity, 1.0), (1.0, 1.0, 1.0, 1.0))
        flow_glow = _mix_color(
            nt, 1.0, flow_masked, flow_scale, blend_type="MULTIPLY",
            name="SP_ReactorFlowGlow", loc=(-200, -1250),
        )
        result = _mix_color(
            nt, 1.0, result, flow_glow, blend_type="ADD",
            name="SP_ReactorGlow", loc=(0, -1100),
        )
    return result


def _build_matcap(nt, spec, base_socket, state):
    tex = state["textures"]
    matcap_node = tex.get(sp.ROLE_MATCAP)
    if matcap_node is None:
        return base_socket
    # Sample the matcap using view-space normal XY remapped to 0..1.
    tc = _new_node(nt, "ShaderNodeTexCoord", name="SP_MatcapNormal", loc=(-1400, -2300))
    sep_class = "ShaderNodeSeparateColor" if hasattr(bpy.types, "ShaderNodeSeparateColor") else "ShaderNodeSeparateRGB"
    sep = _new_node(nt, "ShaderNodeSeparateXYZ", name="SP_MatcapNormalXYZ", loc=(-1200, -2300))
    try:
        nt.links.new(tc.outputs["Normal"], sep.inputs["Vector"])
    except Exception:
        try:
            nt.links.new(tc.outputs["Object"], sep.inputs["Vector"])
        except Exception:
            pass
    mx = _math(nt, "MULTIPLY", sep.outputs["X"], 0.5, name="SP_MatcapX", loc=(-1000, -2250))
    mx = _math(nt, "ADD", mx, 0.5, name="SP_MatcapXPlus", loc=(-850, -2250))
    my = _math(nt, "MULTIPLY", sep.outputs["Y"], 0.5, name="SP_MatcapY", loc=(-1000, -2350))
    my = _math(nt, "ADD", my, 0.5, name="SP_MatcapYPlus", loc=(-850, -2350))
    mvec = _combine_xyz(nt, mx, my, 0.0, name="SP_MatcapVector", loc=(-680, -2300))
    try:
        nt.links.new(mvec, matcap_node.inputs["Vector"])
    except Exception:
        pass
    intensity = float(spec.get_scalar("Matcap Intensity", 0.8))
    matcap_color = _mix_color(
        nt, min(1.0, max(0.0, intensity)), (0.0, 0.0, 0.0, 1.0), matcap_node.outputs["Color"],
        blend_type="MIX", name="SP_MatcapIntensity", loc=(-480, -2300),
    )
    ratio = float(spec.get_scalar("Matcap Base2 Ratio", 0.45))
    base_socket = _mix_color(
        nt, max(0.0, min(1.0, ratio)), base_socket, matcap_color,
        blend_type="MIX", name="SP_MatcapMix", loc=(-230, -2300),
    )
    return base_socket


def _build_hair_face(nt, spec, base_socket, state, recipe):
    tex = state["textures"]
    uv = state["uv_socket"]
    # Face line darkening.
    face_line = tex.get(sp.ROLE_FACE_LINE)
    if face_line is not None:
        line_bw = _rgb_to_bw(nt, face_line.outputs["Color"], name="SP_FaceLineBW", loc=(-900, -2500))
        line_dark = _math(nt, "MULTIPLY", line_bw, 0.35, clamp=True, name="SP_FaceLineMask", loc=(-700, -2500))
        line_factor = _math(nt, "SUBTRACT", 1.0, line_dark, clamp=True, name="SP_FaceLineMultiply", loc=(-500, -2500))
        base_socket = _mix_color(
            nt, 1.0, base_socket, line_factor, blend_type="MULTIPLY",
            name="SP_FaceLineApply", loc=(-250, 350),
        )
    # Hair gradient (grayscale modulation).
    hair_grad = tex.get(sp.ROLE_HAIR_GRADIENT)
    if hair_grad is not None:
        grad_bw = _rgb_to_bw(nt, hair_grad.outputs["Color"], name="SP_HairGradientBW", loc=(-900, -2650))
        grad_mul = _math(nt, "MULTIPLY_ADD", grad_bw, 0.6, 0.7, name="SP_HairGradientFactor", loc=(-700, -2650))
        base_socket = _mix_color(
            nt, 0.35, base_socket, grad_mul, blend_type="MULTIPLY",
            name="SP_HairGradient", loc=(-250, 380),
        )
    hair_mask = tex.get(sp.ROLE_HAIR_MASK)
    if hair_mask is not None:
        hm_bw = _rgb_to_bw(nt, hair_mask.outputs["Color"], name="SP_HairMaskBW", loc=(-900, -2800))
        base_socket = _mix_color(
            nt, 0.35, base_socket, hm_bw, blend_type="MULTIPLY",
            name="SP_HairMask", loc=(-250, 410),
        )
    hair_shadow = tex.get(sp.ROLE_HAIR_SHADOW_NOISE)
    if hair_shadow is not None:
        hs_bw = _rgb_to_bw(nt, hair_shadow.outputs["Color"], name="SP_HairShadowBW", loc=(-900, -2950))
        hs_mul = _math(nt, "MULTIPLY_ADD", hs_bw, 0.45, 0.55, name="SP_HairShadowFactor", loc=(-700, -2950))
        base_socket = _mix_color(
            nt, 0.35, base_socket, hs_mul, blend_type="MULTIPLY",
            name="SP_HairShadow", loc=(-250, 440),
        )
    crown = tex.get(sp.ROLE_CROWN_LIGHT)
    if crown is not None and state.get("enable_emission", False):
        crown_emit = _mix_color(
            nt, 0.5, (0.0, 0.0, 0.0, 1.0),
            _rgba(spec.get_vector("AnisotropyHighLight01 Color", (1.0, 0.84, 0.76, 1.0))),
            blend_type="MIX", name="SP_CrownTint", loc=(-700, -3100),
        )
        crown_emit = _mix_color(
            nt, 1.0, crown.outputs["Color"], crown_emit, blend_type="MULTIPLY",
            name="SP_CrownLightEmission", loc=(-450, -3050),
        )
        state["emission_sockets"].append(crown_emit)
    # Anisotropy mask / parameter exposure.
    aniso = tex.get(sp.ROLE_ANISOTROPY_MASK)
    if aniso is not None or recipe.get("aniso"):
        if aniso is not None:
            aniso_bw = _rgb_to_bw(nt, aniso.outputs["Color"], name="SP_AnisoMaskBW", loc=(-900, -3250))
        else:
            aniso_bw = _value_node(nt, "SP_AnisoMaskValue", 0.65, loc=(-900, -3250))
        aniso_sock = material_builder.get_principled_socket(
            state["bsdf"], ["Anisotropic IOR Level", "Anisotropic"]
        )
        if aniso_sock is not None:
            try:
                nt.links.new(aniso_bw, aniso_sock)
            except Exception:
                pass
        aniso_rot_sock = material_builder.get_principled_socket(
            state["bsdf"], ["Anisotropic Rotation"]
        )
        if aniso_rot_sock is not None and not aniso_rot_sock.is_linked:
            try:
                direction = float(spec.get_scalar("Aniso Dirction", -0.5))
                aniso_rot_sock.default_value = (direction + 1.0) * 0.25
            except Exception:
                pass
    return base_socket


def _build_emission(nt, state, bsdf, tuning):
    sockets = [s for s in state.get("emission_sockets", []) if s is not None]
    if not sockets:
        return None
    combined = sockets[0]
    for index, sock in enumerate(sockets[1:]):
        combined = _mix_color(
            nt, 1.0, combined, sock, blend_type="ADD",
            name="SP_EmissionAdd%d" % index, loc=(300, -500 - index * 100),
        )
    emis_color_sock = material_builder.get_principled_socket(bsdf, ["Emission Color", "Emission"])
    emis_strength_sock = material_builder.get_principled_socket(bsdf, ["Emission Strength"])
    if emis_color_sock is not None:
        nt.links.new(combined, emis_color_sock)
    if emis_strength_sock is not None:
        mult = None
        try:
            mult = tuning.outputs.get("Emissive Multiplier")
        except Exception:
            mult = None
        if mult is not None:
            nt.links.new(mult, emis_strength_sock)
        else:
            emis_strength_sock.default_value = 1.0
    return combined


def _apply_material_state(material, spec, options, has_alpha):
    try:
        material.use_backface_culling = not bool(spec.two_sided)
    except Exception:
        pass
    masked = bool(spec.is_masked or spec.blend_mode == "masked")
    translucent = spec.blend_mode in (
        "translucent", "additive", "alpha_composite", "dithered_translucent",
    ) or spec.master in (sp.MASTER_EYE_LENS, sp.MASTER_CRYSTAL_SHOES) and (spec.blend_mode != "opaque")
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
    if masked and hasattr(material, "alpha_threshold"):
        try:
            material.alpha_threshold = max(0.0, min(1.0, float(spec.opacity_mask_clip)))
        except Exception:
            pass
    try:
        material["ueviewer_sp_default_blend"] = "BLEND" if translucent and not masked else ("CLIP" if masked else "OPAQUE")
        material["ueviewer_sp_has_alpha"] = bool(has_alpha)
    except Exception:
        pass


def build_silverpalace_material(material, spec, search_dirs, options):
    """Build a Silver Palace material node graph from SPMaterialSpec.

    Base color texture, normal map, and alpha/transparency are always built.
    Extra feature groups are opt-in through the toggles on MaterialOptions.
    """
    if material is None or spec is None:
        return False
    recipe = sp.build_sp_feature_recipe(spec)
    material.use_nodes = True
    nt = material.node_tree
    nt.nodes.clear()

    out_node = _new_node(nt, "ShaderNodeOutputMaterial", name="SP_Output", loc=(900, 0))
    bsdf = _new_node(nt, "ShaderNodeBsdfPrincipled", name="SP_Principled", loc=(500, 0))
    nt.links.new(bsdf.outputs["BSDF"], out_node.inputs["Surface"])
    material_builder.disable_principled_emission(nt, bsdf)

    state = _make_state(nt, spec, search_dirs, options, recipe)
    state["bsdf"] = bsdf
    tuning = state.get("tuning")
    tex = state["textures"]

    enable_pbr = _feature_enabled(options, "enable_pbr_maps")
    enable_toon = _feature_enabled(options, "enable_toon_fresnel") and bool(
        recipe.get("fresnel") or recipe.get("hair") or recipe.get("face") or recipe.get("eye")
    )
    enable_wet = _feature_enabled(options, "enable_wet_rain") and bool(recipe.get("wet"))
    enable_fire = _feature_enabled(options, "enable_fire_glitter") and bool(
        recipe.get("fire") or recipe.get("glitter")
    )
    enable_matcap = _feature_enabled(options, "enable_matcap") and bool(
        spec.has_role(sp.ROLE_MATCAP)
    )
    enable_reactor = _feature_enabled(options, "enable_reactor") and bool(recipe.get("reactor"))

    # Base color chain.
    base_node = tex.get(sp.ROLE_BASE_MAP)
    if base_node is not None:
        base_socket = base_node.outputs["Color"]
    elif spec.master in (sp.MASTER_HAIR_FIRE, sp.MASTER_REACTOR):
        base_socket = (0.0, 0.0, 0.0, 1.0)
    else:
        base_socket = (0.8, 0.8, 0.8, 1.0)

    if enable_toon and recipe.get("fresnel"):
        base_socket = _build_toon(nt, spec, base_socket, state)
    if enable_toon and (recipe.get("hair") or recipe.get("face")):
        base_socket = _build_hair_face(nt, spec, base_socket, state, recipe)
    if enable_matcap:
        base_socket = _build_matcap(nt, spec, base_socket, state)

    # Normal map chain with normal converter group and optional jitter mix.
    normal_node = tex.get(sp.ROLE_NORMAL_MAP)
    jitter_node = tex.get(sp.ROLE_JITTER_NORMAL)
    normal_color = None
    if normal_node is not None:
        normal_color = normal_node.outputs["Color"]
    if jitter_node is not None:
        if normal_color is not None:
            normal_color = _mix_color(
                nt, 0.15, normal_color, jitter_node.outputs["Color"],
                blend_type="MIX", name="SP_JitterNormalMix", loc=(-650, -2700),
            )
        else:
            normal_color = jitter_node.outputs["Color"]
    normal_sock = material_builder.get_principled_socket(bsdf, ["Normal"])
    if normal_color is not None and normal_sock is not None:
        try:
            ng = material_builder.get_or_create_normal_converter_group(
                getattr(options, "invert_normal_y", True),
                getattr(options, "reconstruct_normal_z", True),
            )
            conv = _new_node(nt, "ShaderNodeGroup", name="SP_NormalConverter", loc=(-350, -2700))
            conv.node_tree = ng
            nt.links.new(normal_color, conv.inputs["Color"])
            nmap = _new_node(nt, "ShaderNodeNormalMap", name="SP_NormalMap", loc=(-120, -2700))
            nmap.space = "TANGENT"
            nt.links.new(conv.outputs["Color"], nmap.inputs["Color"])
            nt.links.new(nmap.outputs["Normal"], normal_sock)
        except Exception:
            pass

    # Optional PBR material maps/properties.
    rough_socket = None
    ao_socket = None
    rough_sock = None
    if enable_pbr:
        metal_sock = material_builder.get_principled_socket(bsdf, ["Metallic"])
        rough_sock = material_builder.get_principled_socket(bsdf, ["Roughness"])
        spec_sock = material_builder.get_principled_socket(bsdf, ["Specular IOR Level", "Specular"])
        mra_node = tex.get(sp.ROLE_MRA_MAP)
        if mra_node is not None:
            _sep, mr, mg, mb = _separate_color(nt, mra_node.outputs["Color"], name="SP_MRASeparate", loc=(-900, 150))
            ao_socket = mb
            if metal_sock is not None:
                nt.links.new(mr, metal_sock)
            rough_base = mg
        else:
            if metal_sock is not None:
                try:
                    metal_sock.default_value = max(0.0, min(1.0, float(spec.get_scalar("Metallic", 0.0))))
                except Exception:
                    pass
            rough_base = _value_node(nt, "SP_BaseRoughness", float(spec.get_scalar("Roughness", 0.55)), loc=(-900, 120))

        rough_offset_sock = None
        try:
            rough_offset_sock = tuning.outputs.get("Roughness Offset")
        except Exception:
            rough_offset_sock = None
        if rough_offset_sock is not None:
            rough_socket = _math(
                nt, "ADD", rough_base, rough_offset_sock, clamp=True,
                name="SP_RoughnessAdd", loc=(-650, 100),
            )
        else:
            rough_socket = rough_base

        if spec_sock is not None:
            spec_scale_sock = None
            try:
                spec_scale_sock = tuning.outputs.get("Specular Scale")
            except Exception:
                spec_scale_sock = None
            if spec_scale_sock is not None:
                try:
                    nt.links.new(spec_scale_sock, spec_sock)
                except Exception:
                    pass
            else:
                spec_sock.default_value = getattr(options, "specular_scale", 0.25)

    # Optional wet/rain modifiers before finalizing base color and roughness.
    if enable_wet:
        base_socket, rough_socket = _build_wet(nt, spec, base_socket, rough_socket, state)

    # Optional AO multiply into base color (part of PBR maps).
    if enable_pbr and ao_socket is not None:
        base_socket = _mix_color(
            nt, 1.0, base_socket, ao_socket, blend_type="MULTIPLY",
            name="SP_AmbientOcclusion", loc=(180, 300),
        )

    base_color_sock = material_builder.get_principled_socket(bsdf, ["Base Color", "BaseColor"])
    if base_color_sock is not None:
        _set_or_link(nt, base_color_sock, base_socket)
    if enable_pbr and rough_sock is not None:
        _set_or_link(nt, rough_sock, rough_socket)

    # Optional Reactor/FlowLight emission.
    if enable_reactor:
        reactor_emit = _build_reactor(nt, spec, state)
        if reactor_emit is not None:
            state["emission_sockets"].append(reactor_emit)

    # Optional Fire and Glitter emission.
    if enable_fire and recipe.get("fire"):
        fire_emit = _build_fire(nt, spec, state)
        if fire_emit is not None:
            state["emission_sockets"].append(fire_emit)
    if enable_fire and recipe.get("glitter"):
        glitter_emit = _build_glitter(nt, spec, state)
        if glitter_emit is not None:
            state["emission_sockets"].append(glitter_emit)

    # Optional Eye fake-shadow darkening (part of toon/stylized features).
    if enable_toon and recipe.get("eye"):
        shadow = float(spec.get_scalar("Matcap Shadow Intensity", 0.5))
        if shadow > 0.0 and base_color_sock is not None:
            try:
                layer = _new_node(nt, "ShaderNodeLayerWeight", name="SP_EyeFakeShadowLayer", loc=(180, -150))
                fac = _math(nt, "MULTIPLY", layer.outputs["Facing"], shadow * 0.25, clamp=True, name="SP_EyeFakeShadowFactor", loc=(360, -150))
                dark = _mix_color(nt, 1.0, base_socket, (0.78, 0.78, 0.78, 1.0), blend_type="MULTIPLY", name="SP_EyeFakeShadowColor", loc=(360, 150))
                mixed = _mix_color(nt, fac, base_socket, dark, blend_type="MIX", name="SP_EyeFakeShadow", loc=(540, 250))
                _set_or_link(nt, base_color_sock, mixed)
            except Exception:
                pass

    _build_emission(nt, state, bsdf, tuning)

    # Transparency / alpha.
    alpha_sock = material_builder.get_principled_socket(bsdf, ["Alpha"])
    masked_or_translucent = bool(
        spec.is_masked or spec.blend_mode in (
            "masked", "translucent", "additive", "alpha_composite", "dithered_translucent",
        )
    )
    has_alpha = False
    if alpha_sock is not None and masked_or_translucent:
        alpha_source = state.get("alpha_socket")
        if alpha_source is None and base_node is not None:
            alpha_source = base_node.outputs.get("Alpha")
        if alpha_source is None:
            alpha_source = 1.0
        opacity = float(spec.get_scalar("OpacityStrength", 1.0))
        if opacity != 1.0:
            alpha_source = _math(
                nt, "MULTIPLY", alpha_source, opacity, clamp=True,
                name="SP_OpacityStrength", loc=(180, 500),
            )
        # Blender 4.2's dithered DITHERED render method keeps fractional alpha
        # (turning WuWa's ~0.4 masked texels into ghostly semi-transparency)
        # instead of applying alpha_threshold. Emit an explicit greater-than
        # clip so masked materials stay crisp/opaque where alpha > threshold.
        if (spec.is_masked or spec.blend_mode == "masked") and getattr(options, "blend_method", "CLIP") == "CLIP":
            threshold = max(0.0, min(1.0, float(getattr(spec, "opacity_mask_clip", 0.333))))
            alpha_source = _math(
                nt, "GREATER_THAN", alpha_source, threshold,
                name="SP_AlphaClip", loc=(0, 480),
            )
        _set_or_link(nt, alpha_sock, alpha_source)
        has_alpha = True
    elif spec.master == sp.MASTER_HAIR_FIRE and state.get("alpha_socket") is not None and alpha_sock is not None:
        try:
            nt.links.new(state["alpha_socket"], alpha_sock)
            has_alpha = True
        except Exception:
            pass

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
    """Update live SP tuning inputs (specular, roughness, emission, normals, blend)."""
    if material is None or not getattr(material, "use_nodes", False) or not material.node_tree:
        return False
    nt = material.node_tree
    updated = False

    # Tuning group values.
    tuning = None
    for node in nt.nodes:
        if node.type == "GROUP" and getattr(node, "node_tree", None) is not None:
            if getattr(node.node_tree, "name", "") == TUNING_GROUP_NAME or node.name == "SP_Tuning":
                tuning = node
                break
    if tuning is not None:
        spec_val = float(getattr(options, "specular_scale", 0.25))
        rough_off = float(getattr(options, "roughness_offset", 0.0))
        emis_mult = float(getattr(options, "emissive_mult", getattr(options, "emissive_multiplier", 1.0)))
        for name, value in (
            ("Specular Scale", spec_val),
            ("Roughness Offset", rough_off),
            ("Emissive Multiplier", emis_mult),
        ):
            sock = tuning.inputs.get(name)
            if sock is not None:
                try:
                    sock.default_value = value
                    updated = True
                except Exception:
                    pass
    else:
        # Also support tests/imports where nodes are named SP_* directly.
        for node in nt.nodes:
            if node.type == "VALUE":
                if node.name == "SP_SpecularScale":
                    node.outputs[0].default_value = float(getattr(options, "specular_scale", 0.25))
                    updated = True
                elif node.name == "SP_RoughnessOffset":
                    node.outputs[0].default_value = float(getattr(options, "roughness_offset", 0.0))
                    updated = True
                elif node.name == "SP_EmissiveMultiplier":
                    node.outputs[0].default_value = float(getattr(options, "emissive_mult", getattr(options, "emissive_multiplier", 1.0)))
                    updated = True

    # Normal converter invert/reconstruct live update.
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

    # Emission strength fallback only for materials that actually have linked emission.
    bsdf = None
    for node in nt.nodes:
        if node.type == "BSDF_PRINCIPLED":
            bsdf = node
            break
    if bsdf is not None:
        emis_color_sock = material_builder.get_principled_socket(bsdf, ["Emission Color", "Emission"])
        emis_strength_sock = material_builder.get_principled_socket(bsdf, ["Emission Strength"])
        emis_mult = float(getattr(options, "emissive_mult", getattr(options, "emissive_multiplier", 1.0)))
        if (emis_strength_sock is not None and not emis_strength_sock.is_linked and
                emis_color_sock is not None and emis_color_sock.is_linked):
            emis_strength_sock.default_value = 1.5 * emis_mult
            updated = True

    # Blend method live override when the material has transparency.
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

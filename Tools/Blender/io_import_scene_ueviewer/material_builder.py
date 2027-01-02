# -*- coding: utf-8 -*-
"""
Material & Shader Builder for Blender
Constructs shader node trees reproducing UEViewer's model viewer appearance.
Supports both UE4/modern PBR and UE1-UE3 classic Blinn-Phong specular materials.
"""

import json
import os
import re
import bpy

try:
    from . import sp_material_spec
except ImportError:
    import sp_material_spec

# Supported texture extensions
IMAGE_EXTS = (".png", ".tga", ".dds", ".jpg", ".jpeg", ".bmp", ".hdr", ".tif", ".tiff")


class MaterialInfo:
    """Holds parsed material metadata and texture file associations."""
    def __init__(self, name):
        self.name = name
        self.diffuse = None
        self.normal = None
        self.specular = None
        self.spec_power = None
        self.opacity = None
        self.emissive = None
        self.cube = None
        self.mask = None
        self.other_textures = []

        # Enriched shader properties
        self.pbr_material = False
        self.specular_from_alpha = False
        self.opacity_from_alpha = False
        self.emissive_color = (1.0, 1.0, 1.0, 1.0)
        self.emissive_channel = None
        self.specular_mask_channel = None
        self.specular_power_channel = None


class MaterialOptions:
    """User-configurable options for shader generation."""
    def __init__(self):
        self.invert_normal_y = True       # Convert DirectX normal map (+Y down) to Blender/OpenGL (+Y up)
        self.workflow = "AUTO"            # AUTO, PBR, SPECULAR
        self.blend_method = "CLIP"        # CLIP, HASHED, BLEND
        self.emissive_multiplier = 1.0    # Brightness multiplier for emissive maps
        self.reconstruct_normal_z = True  # Reconstruct Z for 2-channel BC5 / RG normal maps
        self.specular_scale = 0.25        # Model viewer specular scale
        self.roughness_offset = 0.0       # Global roughness offset (-0.5 to 0.5)
        # Optional material feature groups (all off by default: base color, normal, alpha only).
        self.enable_emission = False
        self.enable_pbr_maps = False
        self.enable_toon_fresnel = False
        self.enable_wet_rain = False
        self.enable_fire_glitter = False
        self.enable_matcap = False
        self.enable_reactor = False
        self.enable_wuwa_outline = True


def options_from_props(props, base=None):
    """Copy persisted scene/addon properties into a MaterialOptions instance."""
    opts = base if base is not None else MaterialOptions()
    if not props:
        return opts
    opts.invert_normal_y = bool(getattr(props, "invert_normal_y", opts.invert_normal_y))
    opts.reconstruct_normal_z = bool(getattr(props, "reconstruct_normal_z", opts.reconstruct_normal_z))
    opts.workflow = getattr(props, "workflow", opts.workflow)
    opts.blend_method = getattr(props, "blend_method", opts.blend_method)
    opts.emissive_multiplier = float(getattr(props, "emissive_mult", opts.emissive_multiplier))
    opts.specular_scale = float(getattr(props, "specular_scale", opts.specular_scale))
    opts.roughness_offset = float(getattr(props, "roughness_offset", opts.roughness_offset))
    opts.enable_emission = bool(getattr(props, "enable_emission", opts.enable_emission))
    opts.enable_pbr_maps = bool(getattr(props, "enable_pbr_maps", opts.enable_pbr_maps))
    opts.enable_toon_fresnel = bool(getattr(props, "enable_toon_fresnel", opts.enable_toon_fresnel))
    opts.enable_wet_rain = bool(getattr(props, "enable_wet_rain", opts.enable_wet_rain))
    opts.enable_fire_glitter = bool(getattr(props, "enable_fire_glitter", opts.enable_fire_glitter))
    opts.enable_matcap = bool(getattr(props, "enable_matcap", opts.enable_matcap))
    opts.enable_reactor = bool(getattr(props, "enable_reactor", opts.enable_reactor))
    opts.enable_wuwa_outline = bool(getattr(props, "enable_wuwa_outline", opts.enable_wuwa_outline))
    return opts


# Global cache for texture indexing across UmodelExport / Game tree
_GLOBAL_TEXTURE_INDEX = {}
_INDEXED_ROOTS = set()
_DIR_IMAGES_CACHE = {}
_SEARCH_DIRS_CACHE = {}


def clear_caches():
    """Cleans up temporary directory and scan caches."""
    _DIR_IMAGES_CACHE.clear()
    _SEARCH_DIRS_CACHE.clear()


def get_directory_images(directory):
    """Returns cached list of (basename, fullpath) for all image files in directory."""
    if not directory or not os.path.isdir(directory):
        return []
    norm = os.path.normcase(os.path.abspath(directory))
    if norm in _DIR_IMAGES_CACHE:
        return _DIR_IMAGES_CACHE[norm]
    images = []
    try:
        for root, _, files in os.walk(directory):
            for f in files:
                base, ext = os.path.splitext(f)
                if ext.lower() in IMAGE_EXTS:
                    images.append((base, os.path.join(root, f)))
    except OSError:
        pass
    _DIR_IMAGES_CACHE[norm] = images
    return images


def normalize_token(name):
    """Clean name for comparison (lowercase without punctuation)."""
    return re.sub(r"[^a-z0-9]", "", name.lower())


def find_export_root(start_dir):
    """
    Finds the root UmodelExport or Game/Engine export directory by walking up the directory tree.
    """
    if not start_dir:
        return None
    curr = os.path.abspath(start_dir) if os.path.isdir(start_dir) else os.path.abspath(os.path.dirname(start_dir))
    found_root = None
    for _ in range(12):
        bname = os.path.basename(curr).lower()
        if bname == "umodelexport":
            return curr
        if os.path.isdir(os.path.join(curr, "Game")) or os.path.isdir(os.path.join(curr, "Engine")):
            found_root = curr
        parent = os.path.dirname(curr)
        if parent == curr:
            break
        curr = parent
    return found_root


def build_texture_index(root_dir):
    """
    Recursively scans root_dir and indexes all texture files for fast O(1) lookup.
    Enables instant discovery of shared textures (e.g. effects, flowmaps, common normals)
    located outside the character's model directory.
    """
    if not root_dir or not os.path.isdir(root_dir):
        return
    norm_root = os.path.normcase(os.path.abspath(root_dir))
    if norm_root in _INDEXED_ROOTS:
        return
    _INDEXED_ROOTS.add(norm_root)

    for dirpath, _, filenames in os.walk(root_dir):
        for fname in filenames:
            base, ext = os.path.splitext(fname)
            if ext.lower() in IMAGE_EXTS:
                key = base.lower()
                if key not in _GLOBAL_TEXTURE_INDEX:
                    _GLOBAL_TEXTURE_INDEX[key] = os.path.join(dirpath, fname)


def collect_search_directories(base_path, custom_dir=None):
    """
    Returns a deduplicated list of candidate directories to search for .mat and textures.
    Includes base folder, subfolders (Textures, Materials, Texture2D), parent folders,
    and indexes the global export root for shared textures.
    """
    cache_key = (
        os.path.normcase(os.path.abspath(base_path)) if base_path else "",
        os.path.normcase(os.path.abspath(custom_dir)) if custom_dir else "",
    )
    if cache_key in _SEARCH_DIRS_CACHE:
        return _SEARCH_DIRS_CACHE[cache_key]

    search_dirs = []
    if custom_dir and os.path.isdir(custom_dir):
        search_dirs.append(os.path.abspath(custom_dir))
        build_texture_index(custom_dir)

    if base_path:
        root = os.path.dirname(base_path) if os.path.isfile(base_path) else base_path
        if os.path.isdir(root):
            search_dirs.append(os.path.abspath(root))
            # Sibling and subfolders commonly exported by UModel
            sub_candidates = ["Texture2D", "Textures", "Materials", "Material", "Texture"]
            for sub in sub_candidates:
                sub_path = os.path.join(root, sub)
                if os.path.isdir(sub_path):
                    search_dirs.append(os.path.abspath(sub_path))

            # Sibling folders in parent directory
            parent = os.path.dirname(root)
            if parent and os.path.isdir(parent):
                search_dirs.append(os.path.abspath(parent))
                for sub in sub_candidates:
                    sub_path = os.path.join(parent, sub)
                    if os.path.isdir(sub_path):
                        search_dirs.append(os.path.abspath(sub_path))

        # Find and index global export root (UmodelExport or Game parent)
        exp_root = find_export_root(base_path)
        if exp_root and os.path.isdir(exp_root):
            build_texture_index(exp_root)
            search_dirs.append(os.path.abspath(exp_root))

    # Remove duplicates while preserving order
    seen = set()
    result = []
    for d in search_dirs:
        norm = os.path.normcase(os.path.abspath(d))
        if norm not in seen and os.path.isdir(d):
            seen.add(norm)
            result.append(d)
    _SEARCH_DIRS_CACHE[cache_key] = result
    return result


def find_mat_file(material_name, search_dirs):
    """Finds <material_name>.mat in search directories (case-insensitive)."""
    target = f"{material_name.lower()}.mat"
    for s_dir in search_dirs:
        try:
            for fname in os.listdir(s_dir):
                if fname.lower() == target:
                    return os.path.join(s_dir, fname)
        except OSError:
            continue
    return None


def parse_mat_file(mat_path, mat_info):
    """Parses .mat file and fills MaterialInfo."""
    if not mat_path or not os.path.isfile(mat_path):
        return

    with open(mat_path, "r", encoding="utf-8", errors="ignore") as f:
        for line in f:
            line = line.strip()
            if not line or "=" not in line or line.startswith("#"):
                continue
            key, val = line.split("=", 1)
            key = key.strip()
            val = val.strip()

            if key == "Diffuse":
                mat_info.diffuse = val
            elif key == "Normal":
                mat_info.normal = val
            elif key == "Specular":
                mat_info.specular = val
            elif key == "SpecPower":
                mat_info.spec_power = val
            elif key == "Opacity":
                mat_info.opacity = val
            elif key == "Emissive":
                mat_info.emissive = val
            elif key == "Cube":
                mat_info.cube = val
            elif key == "Mask":
                mat_info.mask = val
            elif key.startswith("Other["):
                mat_info.other_textures.append(val)
            elif key == "PBRMaterial":
                mat_info.pbr_material = (val == "1" or val.lower() == "true")
            elif key == "SpecularFromAlpha":
                mat_info.specular_from_alpha = (val == "1" or val.lower() == "true")
            elif key == "OpacityFromAlpha":
                mat_info.opacity_from_alpha = (val == "1" or val.lower() == "true")
            elif key == "EmissiveColor":
                try:
                    parts = [float(x.strip()) for x in val.split(",")]
                    if len(parts) >= 3:
                        mat_info.emissive_color = tuple(parts[:4])
                except ValueError:
                    pass
            elif key == "EmissiveChannel":
                mat_info.emissive_channel = val
            elif key == "SpecularMaskChannel":
                mat_info.specular_mask_channel = val
            elif key == "SpecularPowerChannel":
                mat_info.specular_power_channel = val


def find_texture_file(texture_name, search_dirs):
    """
    Finds texture image on disk matching texture_name with any valid extension.
    Checks immediate search directories first, then queries the indexed global export tree.
    """
    if not texture_name:
        return None

    clean_raw = texture_name.replace("'", "").replace('"', "").strip()
    # Strip any Unreal package/path notation, e.g. /Game/.../TexName.TexName or Package.TexName
    base_target = os.path.basename(clean_raw)
    if "." in base_target:
        base_target = base_target.split(".")[-1]
    tex_lower = base_target.lower()

    # 1. Direct match in local search dirs (Model folder, Materials, Textures)
    for s_dir in search_dirs:
        try:
            for fname in os.listdir(s_dir):
                base, ext = os.path.splitext(fname)
                if ext.lower() in IMAGE_EXTS and base.lower() == tex_lower:
                    return os.path.join(s_dir, fname)
        except OSError:
            continue

    # 2. Check global index (covers shared effect, flowmap, and engine textures across UmodelExport)
    if tex_lower in _GLOBAL_TEXTURE_INDEX:
        return _GLOBAL_TEXTURE_INDEX[tex_lower]

    # Try variations without leading 't_' or with 't_'
    if tex_lower.startswith("t_") and tex_lower[2:] in _GLOBAL_TEXTURE_INDEX:
        return _GLOBAL_TEXTURE_INDEX[tex_lower[2:]]
    elif f"t_{tex_lower}" in _GLOBAL_TEXTURE_INDEX:
        return _GLOBAL_TEXTURE_INDEX[f"t_{tex_lower}"]

    # 3. Search subdirectories via cached image list
    for s_dir in search_dirs:
        for base, full_p in get_directory_images(s_dir):
            if base.lower() == tex_lower:
                return full_p
    return None


def heuristic_texture_scan(material_name, search_dirs, mat_info):
    """
    Fallback when .mat file is missing or has empty fields:
    Finds textures matching material name and standard suffix tokens.
    Checks local search directories and indexed global textures.
    """
    mat_tok = normalize_token(material_name)
    clean_mat = re.sub(r"^(mi_|m_|mat_)", "", material_name.lower())
    clean_tok = normalize_token(clean_mat)

    all_images = []
    seen = set()

    for s_dir in search_dirs:
        for base, full_p in get_directory_images(s_dir):
            if full_p not in seen:
                seen.add(full_p)
                all_images.append((base, full_p))

    # Also include candidate images from global index
    for base_low, full_p in _GLOBAL_TEXTURE_INDEX.items():
        if full_p not in seen:
            seen.add(full_p)
            all_images.append((base_low, full_p))

    for base, fullpath in all_images:
        b_low = base.lower()
        b_tok = normalize_token(base)

        # Match material name prefix / containment or token overlap
        is_candidate = (mat_tok in b_tok) or (clean_tok in b_tok) or (b_tok in mat_tok) or (len(all_images) <= 8)

        if is_candidate:
            # Diffuse / Base Color
            if not mat_info.diffuse and any(b_low.endswith(x) for x in ["_d", "_diff", "_diffuse", "_basecolor", "_albedo", "_color", "_bc"]):
                mat_info.diffuse = base
            # Normal
            elif not mat_info.normal and (any(b_low.endswith(x) for x in ["_n", "_norm", "_normal", "_nm"]) or ("_normal_" in b_low)):
                mat_info.normal = base
            # Specular / SpecPower / ORM / Roughness / Metallic
            elif not mat_info.spec_power and any(b_low.endswith(x) for x in ["_orm", "_mra", "_r", "_rough", "_roughness", "_spec", "_s", "_specular"]):
                mat_info.spec_power = base
                if any(x in b_low for x in ["orm", "mra", "rough"]):
                    mat_info.pbr_material = True
            # Emissive
            elif not mat_info.emissive and any(b_low.endswith(x) for x in ["_e", "_emis", "_emissive", "_glow"]):
                mat_info.emissive = base
            # Opacity
            elif not mat_info.opacity and any(b_low.endswith(x) for x in ["_o", "_opac", "_opacity", "_alpha", "_a"]):
                mat_info.opacity = base


def load_image(filepath, is_color=True):
    """Loads an image into Blender with appropriate color space settings."""
    if not filepath or not os.path.isfile(filepath):
        return None
    try:
        img = bpy.data.images.load(filepath, check_existing=True)
        if hasattr(img, "colorspace_settings"):
            img.colorspace_settings.name = "sRGB" if is_color else "Non-Color"
        # Prevent Blender from premultiplying RGB with 0.0 alpha masks common in Unreal textures
        if hasattr(img, "alpha_mode"):
            img.alpha_mode = "CHANNEL_PACKED"
        return img
    except Exception as e:
        print(f"[UEViewer] Failed to load texture {filepath}: {e}")
        return None


def get_principled_socket(bsdf_node, socket_names):
    """Helper to find input socket across different Blender versions."""
    for name in socket_names:
        if name in bsdf_node.inputs:
            return bsdf_node.inputs[name]
    return None


def disable_principled_emission(nt, bsdf_node):
    """Ensure a Principled BSDF does not emit light when emission is disabled."""
    if bsdf_node is None:
        return
    emis_color_sock = get_principled_socket(bsdf_node, ["Emission Color", "Emission"])
    if emis_color_sock is not None:
        try:
            for link in list(emis_color_sock.links):
                nt.links.remove(link)
        except Exception:
            pass
        try:
            emis_color_sock.default_value = (0.0, 0.0, 0.0, 1.0)
        except Exception:
            pass
    emis_strength_sock = get_principled_socket(bsdf_node, ["Emission Strength"])
    if emis_strength_sock is not None:
        try:
            for link in list(emis_strength_sock.links):
                nt.links.remove(link)
        except Exception:
            pass
        try:
            emis_strength_sock.default_value = 0.0
        except Exception:
            pass


def rebuild_normal_converter_group_nodes(ng, invert_y=True, reconstruct_z=True):
    """
    Constructs or updates the internal nodes and links of UEViewer_Normal_Converter:
    Input (Color) -> Separate -> Invert G (optional) -> Reconstruct B (optional) -> Combine -> Output (Color).
    """
    ng.nodes.clear()

    group_in = ng.nodes.new("NodeGroupInput")
    group_in.location = (-600, 0)
    group_out = ng.nodes.new("NodeGroupOutput")
    group_out.location = (800, 0)

    sep_class = "ShaderNodeSeparateColor" if hasattr(bpy.types, "ShaderNodeSeparateColor") else "ShaderNodeSeparateRGB"
    comb_class = "ShaderNodeCombineColor" if hasattr(bpy.types, "ShaderNodeCombineColor") else "ShaderNodeCombineRGB"

    sep = ng.nodes.new(sep_class)
    sep.location = (-400, 0)
    comb = ng.nodes.new(comb_class)
    comb.location = (600, 0)

    sep_in = "Color" if "Color" in sep.inputs else "Image"
    sep_r = "Red" if "Red" in sep.outputs else "R"
    sep_g = "Green" if "Green" in sep.outputs else "G"
    sep_b = "Blue" if "Blue" in sep.outputs else "B"

    comb_out = "Color" if "Color" in comb.outputs else "Image"
    comb_r = "Red" if "Red" in comb.inputs else "R"
    comb_g = "Green" if "Green" in comb.inputs else "G"
    comb_b = "Blue" if "Blue" in comb.inputs else "B"

    # Input -> Separate
    ng.links.new(group_in.outputs["Color"], sep.inputs[sep_in])

    # Red channel (X) passes through directly
    ng.links.new(sep.outputs[sep_r], comb.inputs[comb_r])

    # Green channel (Y): Invert if DirectX (+Y down -> +Y up)
    if invert_y:
        inv_g = ng.nodes.new("ShaderNodeMath")
        inv_g.name = "Invert_Y_Math"
        inv_g.label = "Invert Y (DirectX)"
        inv_g.operation = "SUBTRACT"
        inv_g.inputs[0].default_value = 1.0
        inv_g.location = (-200, 100)
        ng.links.new(sep.outputs[sep_g], inv_g.inputs[1])
        g_sig = inv_g.outputs["Value"]
        ng.links.new(g_sig, comb.inputs[comb_g])
    else:
        g_sig = sep.outputs[sep_g]
        ng.links.new(g_sig, comb.inputs[comb_g])

    # Blue channel (Z): Reconstruct if 2-channel BC5 / RG normal map
    if reconstruct_z:
        # X = R * 2.0 - 1.0
        x_n = ng.nodes.new("ShaderNodeMath")
        x_n.operation = "MULTIPLY_ADD"
        x_n.inputs[1].default_value = 2.0
        x_n.inputs[2].default_value = -1.0
        x_n.location = (-200, -100)
        ng.links.new(sep.outputs[sep_r], x_n.inputs[0])

        # Y = G_sig * 2.0 - 1.0
        y_n = ng.nodes.new("ShaderNodeMath")
        y_n.operation = "MULTIPLY_ADD"
        y_n.inputs[1].default_value = 2.0
        y_n.inputs[2].default_value = -1.0
        y_n.location = (-200, -250)
        ng.links.new(g_sig, y_n.inputs[0])

        # X^2
        x2_n = ng.nodes.new("ShaderNodeMath")
        x2_n.operation = "MULTIPLY"
        x2_n.location = (0, -100)
        ng.links.new(x_n.outputs["Value"], x2_n.inputs[0])
        ng.links.new(x_n.outputs["Value"], x2_n.inputs[1])

        # Y^2
        y2_n = ng.nodes.new("ShaderNodeMath")
        y2_n.operation = "MULTIPLY"
        y2_n.location = (0, -250)
        ng.links.new(y_n.outputs["Value"], y2_n.inputs[0])
        ng.links.new(y_n.outputs["Value"], y2_n.inputs[1])

        # X^2 + Y^2
        sum_n = ng.nodes.new("ShaderNodeMath")
        sum_n.operation = "ADD"
        sum_n.location = (150, -175)
        ng.links.new(x2_n.outputs["Value"], sum_n.inputs[0])
        ng.links.new(y2_n.outputs["Value"], sum_n.inputs[1])

        # 1.0 - (X^2 + Y^2)
        sub_n = ng.nodes.new("ShaderNodeMath")
        sub_n.operation = "SUBTRACT"
        sub_n.inputs[0].default_value = 1.0
        sub_n.location = (280, -175)
        ng.links.new(sum_n.outputs["Value"], sub_n.inputs[1])

        # max(1.0 - (X^2 + Y^2), 0.0001)
        max_n = ng.nodes.new("ShaderNodeMath")
        max_n.operation = "MAXIMUM"
        max_n.inputs[1].default_value = 0.0001
        max_n.location = (380, -175)
        ng.links.new(sub_n.outputs["Value"], max_n.inputs[0])

        # sqrt(...)
        sqrt_n = ng.nodes.new("ShaderNodeMath")
        sqrt_n.name = "Reconstruct_Z_Sqrt"
        sqrt_n.label = "Reconstruct Z (BC5)"
        sqrt_n.operation = "SQRT"
        sqrt_n.location = (460, -175)
        ng.links.new(max_n.outputs["Value"], sqrt_n.inputs[0])

        # B = Z * 0.5 + 0.5
        b_n = ng.nodes.new("ShaderNodeMath")
        b_n.operation = "MULTIPLY_ADD"
        b_n.inputs[1].default_value = 0.5
        b_n.inputs[2].default_value = 0.5
        b_n.location = (530, -175)
        ng.links.new(sqrt_n.outputs["Value"], b_n.inputs[0])

        ng.links.new(b_n.outputs["Value"], comb.inputs[comb_b])
    else:
        ng.links.new(sep.outputs[sep_b], comb.inputs[comb_b])

    # Combine -> Output
    ng.links.new(comb.outputs[comb_out], group_out.inputs["Color"])
    return ng


def get_or_create_normal_converter_group(invert_y=True, reconstruct_z=True):
    """
    Creates or retrieves a reusable Blender ShaderNodeTree that:
    1. Converts DirectX normal map (+Y down) to OpenGL/Blender (+Y up) by inverting the Green channel.
    2. Reconstructs the Z component for 2-channel BC5 / RG normal maps:
       Z = sqrt(max(1.0 - X^2 - Y^2, 0.0001))
       where X = 2*R - 1, Y = 2*G - 1, and encodes back into Blue: B = Z * 0.5 + 0.5.
    This eliminates the zero-Z normal vector bug where normals pointed sideways/inwards,
    causing 100% specular blowout (chrome/metallic look).
    """
    group_name = "UEViewer_Normal_Converter"
    if group_name in bpy.data.node_groups:
        ng = bpy.data.node_groups[group_name]
        rebuild_normal_converter_group_nodes(ng, invert_y, reconstruct_z)
        return ng

    ng = bpy.data.node_groups.new(group_name, "ShaderNodeTree")

    # Sockets for Blender 4.0+ vs Blender 2.80-3.6
    if hasattr(ng, "interface"):
        ng.interface.new_socket("Color", in_out="INPUT", socket_type="NodeSocketColor")
        ng.interface.new_socket("Color", in_out="OUTPUT", socket_type="NodeSocketColor")
    else:
        ng.inputs.new("NodeSocketColor", "Color")
        ng.outputs.new("NodeSocketColor", "Color")

    rebuild_normal_converter_group_nodes(ng, invert_y, reconstruct_z)
    return ng


def build_shader_tree(material, mat_info, search_dirs, options):
    """
    Constructs Blender Principled BSDF node network for UEViewer materials.
    Base color texture, normal map, and alpha/transparency are always built.
    Extra feature groups are opt-in through MaterialOptions toggles.
    """
    material.use_nodes = True
    nt = material.node_tree
    nt.nodes.clear()

    # 1. Output and Principled BSDF nodes
    out_node = nt.nodes.new("ShaderNodeOutputMaterial")
    out_node.location = (600, 0)

    bsdf_node = nt.nodes.new("ShaderNodeBsdfPrincipled")
    bsdf_node.location = (200, 0)
    nt.links.new(bsdf_node.outputs["BSDF"], out_node.inputs["Surface"])
    disable_principled_emission(nt, bsdf_node)

    enable_pbr = bool(getattr(options, "enable_pbr_maps", False))
    enable_emission = bool(getattr(options, "enable_emission", False))

    # Resolve texture files (only resolve extra maps when their toggle is enabled).
    diff_file = find_texture_file(mat_info.diffuse, search_dirs)
    norm_file = find_texture_file(mat_info.normal, search_dirs)
    opac_file = find_texture_file(mat_info.opacity, search_dirs)
    spec_file = spow_file = mask_file = None
    emis_file = None
    if enable_pbr:
        spec_file = find_texture_file(mat_info.specular, search_dirs)
        spow_file = find_texture_file(mat_info.spec_power, search_dirs)
        mask_file = find_texture_file(mat_info.mask, search_dirs)
    if enable_emission:
        emis_file = find_texture_file(mat_info.emissive, search_dirs)

    has_transparency = False
    diffuse_tex_node = None

    # -------------------------------------------------------------------------
    # A. Diffuse / Base Color
    # -------------------------------------------------------------------------
    base_color_sock = get_principled_socket(bsdf_node, ["Base Color", "BaseColor"])
    if diff_file:
        img = load_image(diff_file, is_color=True)
        if img:
            diffuse_tex_node = nt.nodes.new("ShaderNodeTexImage")
            diffuse_tex_node.image = img
            diffuse_tex_node.location = (-600, 200)
            if base_color_sock:
                nt.links.new(diffuse_tex_node.outputs["Color"], base_color_sock)

    # -------------------------------------------------------------------------
    # B. Normal Map (with DirectX -> OpenGL green inversion and BC5 Z reconstruction)
    # -------------------------------------------------------------------------
    normal_sock = get_principled_socket(bsdf_node, ["Normal"])
    if norm_file and normal_sock:
        img = load_image(norm_file, is_color=False)
        if img:
            norm_tex_node = nt.nodes.new("ShaderNodeTexImage")
            norm_tex_node.image = img
            norm_tex_node.location = (-900, -300)

            normal_map_node = nt.nodes.new("ShaderNodeNormalMap")
            normal_map_node.space = "TANGENT"
            normal_map_node.location = (-200, -300)

            ng = get_or_create_normal_converter_group(options.invert_normal_y, options.reconstruct_normal_z)
            group_node = nt.nodes.new("ShaderNodeGroup")
            group_node.node_tree = ng
            group_node.location = (-550, -300)
            nt.links.new(norm_tex_node.outputs["Color"], group_node.inputs["Color"])
            nt.links.new(group_node.outputs["Color"], normal_map_node.inputs["Color"])

            nt.links.new(normal_map_node.outputs["Normal"], normal_sock)

    # -------------------------------------------------------------------------
    # C. Optional Roughness / Metallic / Specular maps
    # -------------------------------------------------------------------------
    if enable_pbr:
        rough_sock = get_principled_socket(bsdf_node, ["Roughness"])
        metal_sock = get_principled_socket(bsdf_node, ["Metallic"])
        spec_sock = get_principled_socket(bsdf_node, ["Specular IOR Level", "Specular"])

        name_low = mat_info.name.lower()
        is_skin_face = any(x in name_low for x in ["face", "skin", "head", "body", "eye"])
        default_roughness = 0.65 if is_skin_face else 0.55

        if metal_sock:
            metal_sock.default_value = 0.0
        if spec_sock:
            spec_sock.default_value = getattr(options, "specular_scale", 0.25)
        if rough_sock:
            r_offset = getattr(options, "roughness_offset", 0.0)
            rough_sock.default_value = max(0.0, min(1.0, default_roughness + r_offset))

        # Determine PBR vs Specular workflow.
        is_pbr = mat_info.pbr_material
        if options.workflow == "PBR":
            is_pbr = True
        elif options.workflow == "SPECULAR":
            is_pbr = False
        elif not is_pbr:
            for path in [spow_file, spec_file, mask_file]:
                if path:
                    p_low = os.path.basename(path).lower()
                    if any(x in p_low for x in ["orm", "mra", "rough", "metal"]):
                        is_pbr = True
                        break

        if is_pbr:
            target_pbr_file = spow_file or mask_file or spec_file
            is_orm = False
            if target_pbr_file:
                t_low = os.path.basename(target_pbr_file).lower()
                is_orm = any(x in t_low for x in ["orm", "mra", "mask", "packed"])

            if target_pbr_file:
                img = load_image(target_pbr_file, is_color=False)
                if img:
                    pbr_tex_node = nt.nodes.new("ShaderNodeTexImage")
                    pbr_tex_node.image = img
                    pbr_tex_node.location = (-600, -50)

                    if is_orm:
                        sep_class = "ShaderNodeSeparateColor" if hasattr(bpy.types, "ShaderNodeSeparateColor") else "ShaderNodeSeparateRGB"
                        sep_pbr = nt.nodes.new(sep_class)
                        sep_pbr.location = (-350, -50)
                        nt.links.new(pbr_tex_node.outputs["Color"], sep_pbr.inputs["Color" if "Color" in sep_pbr.inputs else "Image"])

                        g_out = "Green" if "Green" in sep_pbr.outputs else "G"
                        b_out = "Blue" if "Blue" in sep_pbr.outputs else "B"

                        if rough_sock:
                            nt.links.new(sep_pbr.outputs[g_out], rough_sock)
                        if metal_sock:
                            nt.links.new(sep_pbr.outputs[b_out], metal_sock)
                    else:
                        if rough_sock:
                            nt.links.new(pbr_tex_node.outputs["Color"], rough_sock)
        else:
            if mat_info.specular_from_alpha and diffuse_tex_node and spec_sock:
                nt.links.new(diffuse_tex_node.outputs["Alpha"], spec_sock)
            elif spec_file and spec_sock:
                img = load_image(spec_file, is_color=False)
                if img:
                    spec_tex_node = nt.nodes.new("ShaderNodeTexImage")
                    spec_tex_node.image = img
                    spec_tex_node.location = (-600, -50)
                    nt.links.new(spec_tex_node.outputs["Color"], spec_sock)

            if spow_file and rough_sock:
                img = load_image(spow_file, is_color=False)
                if img:
                    spow_tex_node = nt.nodes.new("ShaderNodeTexImage")
                    spow_tex_node.image = img
                    spow_tex_node.location = (-600, -180)

                    inv_power = nt.nodes.new("ShaderNodeMath")
                    inv_power.operation = "SUBTRACT"
                    inv_power.inputs[0].default_value = 1.0
                    inv_power.location = (-350, -180)

                    nt.links.new(spow_tex_node.outputs["Color"], inv_power.inputs[1])
                    nt.links.new(inv_power.outputs["Value"], rough_sock)

    # -------------------------------------------------------------------------
    # D. Opacity & Transparency
    # -------------------------------------------------------------------------
    alpha_sock = get_principled_socket(bsdf_node, ["Alpha"])
    if alpha_sock:
        if opac_file:
            img = load_image(opac_file, is_color=False)
            if img:
                opac_tex_node = nt.nodes.new("ShaderNodeTexImage")
                opac_tex_node.image = img
                opac_tex_node.location = (-600, 450)
                out_sock = opac_tex_node.outputs["Alpha"] if mat_info.opacity_from_alpha else opac_tex_node.outputs["Color"]
                nt.links.new(out_sock, alpha_sock)
                has_transparency = True
        elif mat_info.opacity_from_alpha and diffuse_tex_node:
            nt.links.new(diffuse_tex_node.outputs["Alpha"], alpha_sock)
            has_transparency = True

    # -------------------------------------------------------------------------
    # E. Optional Emission / Glow
    # -------------------------------------------------------------------------
    emis_color_sock = get_principled_socket(bsdf_node, ["Emission Color", "Emission"])
    emis_strength_sock = get_principled_socket(bsdf_node, ["Emission Strength"])

    if enable_emission and emis_file and emis_color_sock:
        img = load_image(emis_file, is_color=True)
        if img:
            emis_tex_node = nt.nodes.new("ShaderNodeTexImage")
            emis_tex_node.image = img
            emis_tex_node.location = (-600, -450)

            tint = mat_info.emissive_color
            if tint and (tint[0] < 0.99 or tint[1] < 0.99 or tint[2] < 0.99):
                mix_class = "ShaderNodeMix" if hasattr(bpy.types, "ShaderNodeMix") else "ShaderNodeMixRGB"
                tint_node = nt.nodes.new(mix_class)
                tint_node.location = (-350, -450)
                if mix_class == "ShaderNodeMix":
                    tint_node.data_type = "RGBA"
                    tint_node.blend_type = "MULTIPLY"
                    tint_node.inputs[0].default_value = 1.0
                    nt.links.new(emis_tex_node.outputs["Color"], tint_node.inputs[6])
                    tint_node.inputs[7].default_value = (tint[0], tint[1], tint[2], 1.0)
                    nt.links.new(tint_node.outputs[2], emis_color_sock)
                else:
                    tint_node.blend_type = "MULTIPLY"
                    tint_node.inputs["Fac"].default_value = 1.0
                    nt.links.new(emis_tex_node.outputs["Color"], tint_node.inputs["Color1"])
                    tint_node.inputs["Color2"].default_value = (tint[0], tint[1], tint[2], 1.0)
                    nt.links.new(tint_node.outputs["Color"], emis_color_sock)
            else:
                nt.links.new(emis_tex_node.outputs["Color"], emis_color_sock)

            if emis_strength_sock:
                emis_strength_sock.default_value = 1.5 * options.emissive_multiplier

    # -------------------------------------------------------------------------
    # F. Viewport & Transparency Settings
    # -------------------------------------------------------------------------
    if has_transparency:
        if hasattr(material, "blend_method"):
            material.blend_method = options.blend_method
        if hasattr(material, "shadow_method"):
            material.shadow_method = options.blend_method
        if hasattr(material, "surface_render_method"):
            material.surface_render_method = "BLENDED"
    else:
        if hasattr(material, "blend_method"):
            material.blend_method = "OPAQUE"
        if hasattr(material, "shadow_method"):
            material.shadow_method = "OPAQUE"


def setup_material(mat, search_dirs, options):
    """Set up one material from its resolved Silver Palace spec or .mat metadata."""
    if not mat:
        return False

    # Preferred path: resolved Silver Palace game material spec.
    try:
        sp_spec = sp_material_spec.load_sp_material_spec(mat.name, search_dirs)
    except Exception:
        sp_spec = None
    if sp_spec is not None and sp_spec.is_recognized():
        if getattr(sp_spec, "is_wuwa", False):
            try:
                try:
                    from . import wuwa_material_nodes
                except ImportError:
                    import wuwa_material_nodes
                if wuwa_material_nodes.build_wuwa_material(mat, sp_spec, search_dirs, options):
                    try:
                        mat["ueviewer_search_dirs"] = json.dumps(list(search_dirs or []))
                    except Exception:
                        pass
                    return True
            except Exception as exc:
                print(f"[UEViewer] WuWa material setup failed for {mat.name}: {exc}; using legacy path")
        else:
            try:
                try:
                    from . import sp_material_nodes
                except ImportError:
                    import sp_material_nodes
                if sp_material_nodes.build_silverpalace_material(mat, sp_spec, search_dirs, options):
                    try:
                        mat["ueviewer_search_dirs"] = json.dumps(list(search_dirs or []))
                    except Exception:
                        pass
                    return True
            except Exception as exc:
                print(f"[UEViewer] Silver Palace material setup failed for {mat.name}: {exc}; using legacy path")

    mat_info = MaterialInfo(mat.name)
    mat_path = find_mat_file(mat.name, search_dirs)
    if mat_path:
        parse_mat_file(mat_path, mat_info)

    # Run heuristic fallback if primary maps are missing
    heuristic_texture_scan(mat.name, search_dirs, mat_info)

    # Build shader tree
    build_shader_tree(mat, mat_info, search_dirs, options)
    try:
        mat["ueviewer_search_dirs"] = json.dumps(list(search_dirs or []))
    except Exception:
        pass
    return True


def setup_material_for_object(obj, search_dirs, options):
    """
    Scans materials on a Blender object, reads .mat files, finds textures,
    and sets up matching model viewer shaders.
    """
    if not obj or obj.type != "MESH":
        return 0

    count = 0
    has_wuwa_character_family = False
    for slot in obj.material_slots:
        mat = slot.material
        if mat and setup_material(mat, search_dirs, options):
            count += 1
        if mat:
            try:
                family = mat.get("ueviewer_wuwa_family", None)
            except Exception:
                family = None
            if family in ("body", "hair", "face"):
                has_wuwa_character_family = True
    try:
        try:
            from . import wuwa_material_nodes
        except ImportError:
            import wuwa_material_nodes
        if bool(getattr(options, "enable_wuwa_outline", True)):
            if has_wuwa_character_family:
                wuwa_material_nodes.ensure_wuwa_outline_shell(obj, options)
        else:
            # Removal is unconditional so the toggle also cleans up
            # shells whose source materials lost the family property.
            wuwa_material_nodes.remove_wuwa_outline_shells_for_source(obj)
    except Exception as exc:
        print(f"[UEViewer] WuWa outline shell failed for {getattr(obj, 'name', '?')}: {exc}")
    return count


def update_material_shader_params(material, options):
    """
    Updates optional feature values, normal converter wiring, and transparency
    blend mode on an existing material without adding disabled feature graphs.
    """
    if not material or not material.use_nodes or not material.node_tree:
        return False

    # WuWa materials use a dedicated candidate graph and live-tuning path.
    if material.get("ueviewer_wuwa_material", 0):
        try:
            try:
                from . import wuwa_material_nodes
            except ImportError:
                import wuwa_material_nodes
            return wuwa_material_nodes.update_wuwa_material_tuning(material, options)
        except Exception as exc:
            print(f"[UEViewer] WuWa material tuning failed for {material.name}: {exc}")
            return False

    # Silver Palace materials use an explicit SP tuning node group.
    is_sp_material = bool(material.get("ueviewer_sp_material", 0))
    if not is_sp_material:
        for node in material.node_tree.nodes:
            if node.name == "SP_Tuning" or node.name.startswith("SP_"):
                is_sp_material = True
                break
    if is_sp_material:
        try:
            try:
                from . import sp_material_nodes
            except ImportError:
                import sp_material_nodes
            if sp_material_nodes.update_sp_material_tuning(material, options):
                return True
        except Exception as exc:
            print(f"[UEViewer] Silver Palace material tuning failed for {material.name}: {exc}")

    bsdf = None
    for node in material.node_tree.nodes:
        if node.type == "BSDF_PRINCIPLED":
            bsdf = node
            break
    if not bsdf:
        return False

    enable_pbr = bool(getattr(options, "enable_pbr_maps", False))
    enable_emission = bool(getattr(options, "enable_emission", False))
    blend_mode = getattr(options, "blend_method", "CLIP")

    if enable_pbr:
        spec_sock = get_principled_socket(bsdf, ["Specular IOR Level", "Specular"])
        rough_sock = get_principled_socket(bsdf, ["Roughness"])
        spec_val = getattr(options, "specular_scale", 0.25)
        r_offset = getattr(options, "roughness_offset", 0.0)
        if spec_sock and not spec_sock.is_linked:
            spec_sock.default_value = spec_val
        if rough_sock and not rough_sock.is_linked:
            name_low = material.name.lower()
            is_skin = any(x in name_low for x in ["face", "skin", "head", "body", "eye"])
            base_r = 0.65 if is_skin else 0.55
            rough_sock.default_value = max(0.0, min(1.0, base_r + r_offset))

    emis_color_sock = get_principled_socket(bsdf, ["Emission Color", "Emission"])
    emis_strength_sock = get_principled_socket(bsdf, ["Emission Strength"])
    if enable_emission:
        if (emis_color_sock is not None and emis_color_sock.is_linked and
                emis_strength_sock is not None and not emis_strength_sock.is_linked):
            emis_mult = getattr(options, "emissive_mult", getattr(options, "emissive_multiplier", 1.0))
            emis_strength_sock.default_value = 1.5 * emis_mult
    else:
        disable_principled_emission(material.node_tree, bsdf)

    alpha_sock = get_principled_socket(bsdf, ["Alpha"])
    if alpha_sock and alpha_sock.is_linked:
        if hasattr(material, "blend_method"):
            material.blend_method = blend_mode
        if hasattr(material, "shadow_method"):
            material.shadow_method = blend_mode

    normal_map_node = None
    for node in material.node_tree.nodes:
        if node.type == "NORMAL_MAP":
            normal_map_node = node
            break
    if normal_map_node:
        col_in = normal_map_node.inputs.get("Color")
        if col_in and col_in.is_linked:
            from_node = col_in.links[0].from_node
            if from_node.type == "TEX_IMAGE":
                ng = bpy.data.node_groups.get("UEViewer_Normal_Converter")
                if ng:
                    from_sock = col_in.links[0].from_socket
                    group_node = material.node_tree.nodes.new("ShaderNodeGroup")
                    group_node.node_tree = ng
                    group_node.location = (
                        (from_node.location.x + normal_map_node.location.x) / 2,
                        normal_map_node.location.y,
                    )
                    material.node_tree.links.new(from_sock, group_node.inputs["Color"])
                    material.node_tree.links.new(group_node.outputs["Color"], col_in)

    return True

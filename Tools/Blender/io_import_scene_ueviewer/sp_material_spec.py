# -*- coding: utf-8 -*-
"""Pure-Python Silver Palace material specification helpers.

This module intentionally has no bpy dependency so it can be unit-tested with
system Python and reused by the Blender add-on at import time.
"""

from __future__ import annotations

import json
import os
import re
from collections import OrderedDict

# Master kinds (mirror Unreal/UnrealMaterial/SilverPalaceMaterialSpec.h).
MASTER_UNKNOWN = "unknown"
MASTER_GENERIC = "generic"
MASTER_WUWA = "wuwa"
MASTER_REACTOR = "reactor"
MASTER_CHARACTER_PBR = "character_pbr"
MASTER_SKIN = "skin"
MASTER_NEW_HAIR = "new_hair"
MASTER_FACE = "face"
MASTER_EYE = "eye"
MASTER_EYE_MATCAP = "eye_matcap"
MASTER_EYE_LENS = "eye_lens"
MASTER_IRIS_RING = "iris_ring"
MASTER_CRYSTAL_SHOES = "crystal_shoes"
MASTER_HAIR_FIRE = "hair_fire"

MASTER_NAMES = (
    MASTER_GENERIC,
    MASTER_WUWA,
    MASTER_REACTOR,
    MASTER_CHARACTER_PBR,
    MASTER_SKIN,
    MASTER_NEW_HAIR,
    MASTER_FACE,
    MASTER_EYE,
    MASTER_EYE_MATCAP,
    MASTER_EYE_LENS,
    MASTER_IRIS_RING,
    MASTER_CRYSTAL_SHOES,
    MASTER_HAIR_FIRE,
)
ALL_MASTER_NAMES = (MASTER_UNKNOWN,) + MASTER_NAMES
_RECOGNIZED_MASTERS = set(MASTER_NAMES)
MASTER_ALIASES = {name: name for name in MASTER_NAMES}

# Texture roles (mirror ESPTextureRole).
ROLE_NONE = "none"
ROLE_BASE_MAP = "base_map"
ROLE_NORMAL_MAP = "normal_map"
ROLE_MRA_MAP = "mra_map"
ROLE_LIGHTING_BLEND_MASK = "lighting_blend_mask"
ROLE_ANISOTROPY_MASK = "anisotropy_mask"
ROLE_WET_MASK = "wet_mask"
ROLE_EMISSIVE_FIRE_MASK = "emissive_fire_mask"
ROLE_GLITTER_MASK = "glitter_mask"
ROLE_GLITTER_TEXTURE = "glitter_texture"
ROLE_DISTORTION_MAP = "distortion_map"
ROLE_DRIPS_TEX = "drips_tex"
ROLE_SKIN_MASK = "skin_mask"
ROLE_HAIR_GRADIENT = "hair_gradient"
ROLE_HAIR_MASK = "hair_mask"
ROLE_CROWN_LIGHT = "crown_light"
ROLE_JITTER_NORMAL = "jitter_normal"
ROLE_HAIR_SHADOW_NOISE = "hair_shadow_noise"
ROLE_FACE_LINE = "face_line"
ROLE_MATCAP = "matcap"
ROLE_FLOW_MAP = "flow_map"
ROLE_LAVA_NOISE = "lava_noise"
ROLE_RAIN_DROP = "rain_drop"
ROLE_REACTOR_CENTRAL_TEX = "reactor_central_tex"
ROLE_REACTOR_REFRACTION_MAP = "reactor_refraction_map"
ROLE_REACTOR_FLOW_COLOR = "reactor_flow_color"
ROLE_REACTOR_FLOW_MASK = "reactor_flow_mask"

TEXTURE_ROLES = (
    ROLE_NONE,
    ROLE_BASE_MAP,
    ROLE_NORMAL_MAP,
    ROLE_MRA_MAP,
    ROLE_LIGHTING_BLEND_MASK,
    ROLE_ANISOTROPY_MASK,
    ROLE_WET_MASK,
    ROLE_EMISSIVE_FIRE_MASK,
    ROLE_GLITTER_MASK,
    ROLE_GLITTER_TEXTURE,
    ROLE_DISTORTION_MAP,
    ROLE_DRIPS_TEX,
    ROLE_SKIN_MASK,
    ROLE_HAIR_GRADIENT,
    ROLE_HAIR_MASK,
    ROLE_CROWN_LIGHT,
    ROLE_JITTER_NORMAL,
    ROLE_HAIR_SHADOW_NOISE,
    ROLE_FACE_LINE,
    ROLE_MATCAP,
    ROLE_FLOW_MAP,
    ROLE_LAVA_NOISE,
    ROLE_RAIN_DROP,
    ROLE_REACTOR_CENTRAL_TEX,
    ROLE_REACTOR_REFRACTION_MAP,
    ROLE_REACTOR_FLOW_COLOR,
    ROLE_REACTOR_FLOW_MASK,
)
ROLE_NAMES = tuple(r for r in TEXTURE_ROLES if r != ROLE_NONE)
ROLES = TEXTURE_ROLES
MASTERS = MASTER_NAMES

_DISTINCTIVE_ROLES = {
    ROLE_MRA_MAP,
    ROLE_LIGHTING_BLEND_MASK,
    ROLE_ANISOTROPY_MASK,
    ROLE_WET_MASK,
    ROLE_EMISSIVE_FIRE_MASK,
    ROLE_GLITTER_MASK,
    ROLE_GLITTER_TEXTURE,
    ROLE_DISTORTION_MAP,
    ROLE_DRIPS_TEX,
    ROLE_SKIN_MASK,
    ROLE_HAIR_GRADIENT,
    ROLE_HAIR_MASK,
    ROLE_CROWN_LIGHT,
    ROLE_JITTER_NORMAL,
    ROLE_HAIR_SHADOW_NOISE,
    ROLE_FACE_LINE,
    ROLE_MATCAP,
    ROLE_FLOW_MAP,
    ROLE_LAVA_NOISE,
    ROLE_RAIN_DROP,
}

_BLEND_NAMES = {
    "opaque": "opaque",
    "masked": "masked",
    "translucent": "translucent",
    "additive": "additive",
    "modulate": "modulate",
    "alphacomposite": "alpha_composite",
    "ditheredtranslucent": "dithered_translucent",
    "modulateandadd": "modulate_and_add",
    "softmasked": "soft_masked",
}
_BLEND_INDEX = {
    0: "opaque",
    1: "masked",
    2: "translucent",
    3: "additive",
    4: "modulate",
    5: "alpha_composite",
    6: "dithered_translucent",
    7: "modulate_and_add",
    8: "soft_masked",
}
_FLOAT_PATTERN = r"[-+]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][-+]?\d+)?"

# Master classification rules ordered so compound names win over prefixes.
_MASTER_RULES = (
    ("hairfire", MASTER_HAIR_FIRE),
    ("crystalshoes", MASTER_CRYSTAL_SHOES),
    ("crystalshoe", MASTER_CRYSTAL_SHOES),
    ("eyelenses", MASTER_EYE_LENS),
    ("eyelens", MASTER_EYE_LENS),
    ("eyematcap", MASTER_EYE_MATCAP),
    ("irisring", MASTER_IRIS_RING),
    ("eye", MASTER_EYE),
    ("newhair", MASTER_NEW_HAIR),
    ("newreactor", MASTER_REACTOR),
    ("generalreactor", MASTER_REACTOR),
    ("characterpbr", MASTER_CHARACTER_PBR),
    ("skin", MASTER_SKIN),
    ("face", MASTER_FACE),
)

_MATERIAL_FILE_INDEX = {}


def normalize_param_name(name):
    """Trim, lowercase and collapse whitespace in a parameter/object name."""
    if name is None:
        return ""
    text = str(name).strip().lower()
    return re.sub(r"\s+", " ", text)


def is_mobile_param_name(name):
    text = normalize_param_name(name)
    if not text:
        return False
    return ("?mobile?" in text) or text.startswith("mobile ") or text == "mobile"


def normalize_blend_mode(value, default="opaque"):
    if value is None:
        return default
    if isinstance(value, int):
        return _BLEND_INDEX.get(value, default)
    text = str(value).strip().lower()
    if not text:
        return default
    if text.isdigit():
        return _BLEND_INDEX.get(int(text), default)
    if text.startswith("blend_"):
        text = text[6:]
    match = re.match(r"[a-z_]+", text)
    token = match.group(0) if match else text
    token_compact = token.replace("_", "")
    return _BLEND_NAMES.get(token_compact, token or default)


def _master_token_match(name, token):
    start = 0
    while True:
        index = name.find(token, start)
        if index < 0:
            return False
        before_ok = index == 0 or not name[index - 1].isalnum()
        after_index = index + len(token)
        after = name[after_index:]
        if after == "":
            after_ok = True
        else:
            ch = after[0]
            after_ok = (not ch.isalnum()) or ch.isdigit()
        if not after_ok and token == "eyelens" and after == "es":
            after_ok = True
        if before_ok and after_ok:
            return True
        start = index + 1


def classify_master_name(name):
    normalized = normalize_param_name(name)
    if not normalized:
        return None
    for token, master in _MASTER_RULES:
        if _master_token_match(normalized, token):
            return master
    return None


def classify_texture_role(param_name, texture_name=None):
    p = normalize_param_name(param_name)
    t = normalize_param_name(texture_name)

    # Secondary/backface variants must not override the primary texture roles.
    if (
        "backface" in p
        or p in ("normalmap2", "normal map2", "basemap2", "mra map2")
    ):
        return ROLE_NONE

    # Generic auxiliary/secondary slots (including Wuthering Waves' Second_RGB,
    # TypeMask, RegionIDTex, Ramp and R_Noise_A_Mask) must not fall through to
    # the texture-name suffix heuristic and steal BaseMap/NormalMap roles.
    if any(token in p for token in (
        "second", "typemask", "type mask", "regionid", "region id",
        "ramp", "rnoise", "r noise",
    )):
        return ROLE_NONE

    # HairFire short parameter/texture names.
    if any(token in p for token in ("firetex", "fire tex", "fireall", "fire all")):
        return ROLE_EMISSIVE_FIRE_MASK

    if "hair gradient" in p or "hairgradient" in p or "m_gradient" in p or p == "gradient":
        return ROLE_HAIR_GRADIENT
    if "jitter normal" in p or "jitternormal" in p:
        return ROLE_JITTER_NORMAL
    if "hair shadow noise" in p or "hairshadownoise" in p:
        return ROLE_HAIR_SHADOW_NOISE
    if "hair mask" in p or "hairmask" in p:
        return ROLE_HAIR_MASK
    if "crown light" in p or "crownlight" in p:
        return ROLE_CROWN_LIGHT
    if "face line" in p or "faceline" in p:
        return ROLE_FACE_LINE
    if "matcap" in p:
        return ROLE_MATCAP
    if "central tex" in p or "centraltex" in p or "central texture" in p or "centraltexture" in p:
        return ROLE_REACTOR_CENTRAL_TEX
    if "refraction map" in p or "refractionmap" in p:
        return ROLE_REACTOR_REFRACTION_MAP
    if "flowlight" in p or "flow light" in p:
        if "mask" in p:
            return ROLE_REACTOR_FLOW_MASK
        if "color" in p or "colour" in p:
            return ROLE_REACTOR_FLOW_COLOR
    if "flowmap" in p or "flow map" in p:
        return ROLE_FLOW_MAP
    if "distortion" in p or "lava" in p:
        return ROLE_DISTORTION_MAP
    if "drips" in p or "drip" in p:
        return ROLE_DRIPS_TEX
    if ("rain drop" in p or "raindrop" in p or "dropmc" in p or "rainy" in p
            or "rain tex" in p or p == "rain"):
        return ROLE_RAIN_DROP
    if "wet mask" in p or "wetmask" in p or "wet" in p:
        return ROLE_WET_MASK
    if "anisotropy" in p or "aniso" in p:
        return ROLE_ANISOTROPY_MASK
    if "lighting blend" in p or "lightingblend" in p or "lbmask" in p:
        return ROLE_LIGHTING_BLEND_MASK
    if "mra map" in p or "skin mask" in p or "mra" in p or "skinmask" in p:
        return ROLE_MRA_MAP
    if (
        "emissive fire" in p
        or "emissivefire" in p
        or "emissive mask" in p
        or "emissivemask" in p
        or "emissive" in p
        or "emiss" in p
    ):
        return ROLE_EMISSIVE_FIRE_MASK
    if "glitter mask" in p or "glittermask" in p:
        return ROLE_GLITTER_MASK
    if "glitter" in p:
        return ROLE_GLITTER_TEXTURE
    if "normal" in p:
        return ROLE_NORMAL_MAP
    if p == "diff" or any(token in p for token in (
        "basemap", "base map", "basecolor", "base color", "maintex", "main tex",
        "diffuse", "albedo",
    )):
        return ROLE_BASE_MAP

    # Texture-name fallback when parameter names are generic/empty.
    if "gravity" in t:
        return ROLE_REACTOR_CENTRAL_TEX
    if "reactor" in t and "flowlight" in t:
        return ROLE_REACTOR_FLOW_MASK
    if "fx_noise_402" in t or "fx_noise_511" in t:
        return ROLE_REACTOR_FLOW_COLOR
    if "fireall" in t or "fire_all" in t:
        return ROLE_EMISSIVE_FIRE_MASK
    if "fire" in t and "noise" in t:
        return ROLE_DISTORTION_MAP
    if "hairgradient" in t:
        return ROLE_HAIR_GRADIENT
    if "hairmask" in t:
        return ROLE_HAIR_MASK
    if "crownlight" in t:
        return ROLE_CROWN_LIGHT
    if "jitter" in t:
        return ROLE_JITTER_NORMAL
    if "hairshadownoise" in t:
        return ROLE_HAIR_SHADOW_NOISE
    if "faceline" in t:
        return ROLE_FACE_LINE
    if "matcap" in t:
        return ROLE_MATCAP
    if "lbmask" in t:
        return ROLE_LIGHTING_BLEND_MASK
    if "anisomask" in t:
        return ROLE_ANISOTROPY_MASK
    if "wetmask" in t:
        return ROLE_WET_MASK
    if "efmask" in t:
        return ROLE_EMISSIVE_FIRE_MASK
    if "glittermask" in t:
        return ROLE_GLITTER_MASK
    if "glitter" in t:
        return ROLE_GLITTER_TEXTURE
    if "drip" in t:
        return ROLE_DRIPS_TEX
    if "lava" in t or "distortion" in t:
        return ROLE_DISTORTION_MAP
    if "dropmc" in t or "raindrop" in t:
        return ROLE_RAIN_DROP
    if "mra" in t:
        return ROLE_MRA_MAP
    if "normal" in t or t.endswith("_n"):
        return ROLE_NORMAL_MAP
    if t.endswith("_dif") or t.endswith("_d"):
        return ROLE_BASE_MAP
    return ROLE_NONE


def is_silver_palace_signature(ancestor_names, texture_param_names):
    """Return master kind for a strict Silver Palace signature, else None."""
    for ancestor in ancestor_names or []:
        master = classify_master_name(ancestor)
        if master:
            return master
    roles = set()
    for name in texture_param_names or []:
        role = classify_texture_role(name, None)
        if role != ROLE_NONE:
            roles.add(role)
    if len(roles) >= 2 and bool(roles & _DISTINCTIVE_ROLES):
        return MASTER_GENERIC
    return None


def is_root_reference_role_allowed(master, role):
    """Mirror C++ SPIsRootReferenceRoleAllowed for default master textures."""
    if master == MASTER_NEW_HAIR:
        return role in (
            ROLE_HAIR_GRADIENT, ROLE_HAIR_MASK, ROLE_CROWN_LIGHT,
            ROLE_JITTER_NORMAL, ROLE_HAIR_SHADOW_NOISE,
        )
    if master == MASTER_FACE:
        return False
    if master in (MASTER_EYE, MASTER_EYE_MATCAP, MASTER_EYE_LENS, MASTER_IRIS_RING):
        return role in (ROLE_MATCAP, ROLE_FACE_LINE, ROLE_DRIPS_TEX, ROLE_RAIN_DROP)
    if master == MASTER_CRYSTAL_SHOES:
        return role in (
            ROLE_MATCAP, ROLE_GLITTER_TEXTURE, ROLE_GLITTER_MASK,
            ROLE_DRIPS_TEX, ROLE_RAIN_DROP,
        )
    if master == MASTER_HAIR_FIRE:
        return role in (ROLE_DISTORTION_MAP, ROLE_EMISSIVE_FIRE_MASK)
    if master == MASTER_REACTOR:
        return False
    return False


def _object_name_from_path(value):
    if value is None:
        return ""
    text = str(value).strip()
    if not text:
        return ""
    # Strip outer class prefix/quoting such as Texture2D'/Game/...' if present.
    match = re.search(r"'([^']*)'", text)
    if match:
        text = match.group(1)
    text = text.strip().strip("'\"")
    text = text.rstrip("/")
    if not text:
        return ""
    last = text.rsplit("/", 1)[-1]
    if "." in last:
        last = last.split(".", 1)[0]
    return last.strip()


def _texture_name_from_value(value):
    if value is None:
        return ""
    text = str(value).strip()
    if not text or text.lower() == "none":
        return ""
    # Texture values may be a full object path or a bare asset name.
    if "'" in text or "/" in text or "." in text:
        name = _object_name_from_path(text)
        if name:
            return name
    return text.strip("'\"")


def _derive_roles(textures):
    """Resolve one texture per role, preferring non-mobile and later entries."""
    best = {}
    for index, (param, tex) in enumerate(textures.items()):
        if not tex:
            continue
        role = classify_texture_role(param, tex)
        if role == ROLE_NONE:
            continue
        if role == ROLE_MATCAP and "dropmatcap" in normalize_param_name(param):
            continue
        mobile = is_mobile_param_name(param)
        previous = best.get(role)
        if previous is None:
            best[role] = (param, tex, mobile, index)
            continue
        old_mobile = previous[2]
        if (not mobile and old_mobile) or (mobile == old_mobile):
            best[role] = (param, tex, mobile, index)
    return OrderedDict((role, info[1]) for role, info in best.items() if info[1])


def _normalize_textures(textures):
    result = OrderedDict()
    for key, value in (textures or {}).items():
        name = _texture_name_from_value(value)
        if not name:
            continue
        result[normalize_param_name(key)] = name
    return result


def _normalize_roles(roles):
    result = OrderedDict()
    for key, value in (roles or {}).items():
        role = normalize_param_name(key).replace(" ", "_")
        if not role or role == ROLE_NONE:
            continue
        texture = _texture_name_from_value(value)
        if texture:
            result[role] = texture
    return result


def _filter_json_roles(roles, textures):
    result = OrderedDict(roles)
    matcap_tex = result.get(ROLE_MATCAP)
    if matcap_tex:
        # DropMatcap is a rain-drop reflection map, not the eye/face matcap lookup.
        has_real_matcap = any(
            classify_texture_role(param, tex) == ROLE_MATCAP
            and "dropmatcap" not in param
            for param, tex in textures.items()
        )
        if not has_real_matcap and any(
            "dropmatcap" in param and tex == matcap_tex
            for param, tex in textures.items()
        ):
            result.pop(ROLE_MATCAP, None)
    return result


class SPMaterialSpec:
    """Resolved Silver Palace material description (mirrors C++ FSPMaterialSpec)."""

    def __init__(
        self,
        name="",
        master=MASTER_UNKNOWN,
        blend_mode="opaque",
        two_sided=False,
        is_masked=False,
        opacity_mask_clip=0.333,
        textures=None,
        roles=None,
        scalars=None,
        vectors=None,
        ancestors=None,
    ):
        self.name = str(name or "")
        master_value = normalize_param_name(master) or MASTER_UNKNOWN
        self.master = master_value if master_value in ALL_MASTER_NAMES else MASTER_UNKNOWN
        self.blend_mode = normalize_blend_mode(blend_mode)
        self.two_sided = bool(two_sided)
        self.is_masked = bool(is_masked)
        try:
            self.opacity_mask_clip = float(opacity_mask_clip)
        except (TypeError, ValueError):
            self.opacity_mask_clip = 0.333
        self.textures = _normalize_textures(textures)
        self.roles = _normalize_roles(roles) if roles is not None else OrderedDict()
        if roles is None:
            self.roles = _derive_roles(self.textures)
        self.scalars = OrderedDict()
        for key, value in (scalars or {}).items():
            try:
                self.scalars[normalize_param_name(key)] = float(value)
            except (TypeError, ValueError):
                continue
        self.vectors = OrderedDict()
        for key, value in (vectors or {}).items():
            try:
                values = tuple(float(x) for x in list(value)[:4])
            except (TypeError, ValueError):
                continue
            if len(values) == 3:
                values = values + (1.0,)
            if len(values) == 4:
                self.vectors[normalize_param_name(key)] = values
        self.ancestors = [str(a) for a in (ancestors or []) if a]
        # Internal bookkeeping used when merging .props.txt parent chains.
        self.referenced_textures = []
        self.root_referenced_textures = []
        self.raw_is_masked = False
        self.overrides = None
        self.top_properties = {}
        self.class_name = ""
        self.parent_path = ""
        self.format_version = 1

    def is_recognized(self):
        return self.master in _RECOGNIZED_MASTERS

    def has_role(self, role):
        return bool(self.find_texture(role))

    def find_texture(self, role):
        if role is None:
            return None
        key = normalize_param_name(role).replace(" ", "_")
        if not key or key == ROLE_NONE:
            return None
        value = self.roles.get(key)
        if value:
            return value
        # Tolerate callers storing keys with spaces or mixed case.
        for stored_key, stored_value in self.roles.items():
            if normalize_param_name(stored_key).replace(" ", "_") == key and stored_value:
                return stored_value
        return None

    def get_scalar(self, name, default=None):
        key = normalize_param_name(name)
        if not key:
            return default
        for candidate in (key, "?mobile?" + key, "mobile " + key):
            if candidate in self.scalars:
                return self.scalars[candidate]
            for stored_key, value in self.scalars.items():
                if normalize_param_name(stored_key) == candidate:
                    return value
        return default

    def get_vector(self, name, default=None):
        key = normalize_param_name(name)
        if not key:
            return default
        for candidate in (key, "?mobile?" + key, "mobile " + key):
            if candidate in self.vectors:
                return self.vectors[candidate]
            for stored_key, value in self.vectors.items():
                if normalize_param_name(stored_key) == candidate:
                    return value
        return default

    def __repr__(self):
        return "SPMaterialSpec(name=%r, master=%r, roles=%d)" % (
            self.name, self.master, len(self.roles)
        )


def is_wuwa_material_textures(textures):
    """Return True when texture parameter names match Wuthering Waves materials."""
    if not isinstance(textures, dict) or not textures:
        return False
    keys = {normalize_param_name(key) for key in textures.keys()}
    markers = {
        "maintex", "typemask", "regionidtex",
        "normal_roughness_metallic", "second_rgb", "r_noise_a_mask",
    }
    if len(keys & markers) >= 2:
        return True
    return "maintex" in keys and bool(keys & {
        "typemask", "normal_roughness_metallic", "second_rgb",
        "regionidtex", "r_noise_a_mask", "ramp", "em",
        "heightlightmap", "masktex",
    })


def is_wuwa_material_spec(spec):
    if spec is None:
        return False
    if is_wuwa_material_textures(getattr(spec, "textures", None)):
        return True
    for ancestor in getattr(spec, "ancestors", None) or []:
        if "charv2" in normalize_param_name(ancestor):
            return True
    return False


def derive_wuwa_roles(textures):
    """Resolve only Wuthering Waves' primary base/normal/matcap texture slots."""
    normalized = OrderedDict()
    for key, value in (textures or {}).items():
        nk = normalize_param_name(key)
        tv = _texture_name_from_value(value)
        if nk and tv:
            normalized[nk] = tv

    def pick(keys):
        for key in keys:
            value = normalized.get(key)
            if value:
                return value
        return None

    roles = OrderedDict()
    base = pick(("maintex", "main tex", "diffuse", "basemap", "base_map", "basecolor", "base color"))
    normal = pick(("normal_roughness_metallic", "normalmap", "normal map", "normal_map", "normal", "normaltex"))
    matcap = pick(("matcaptex", "matcap", "matcap map"))
    if base:
        roles[ROLE_BASE_MAP] = base
    if normal:
        roles[ROLE_NORMAL_MAP] = normal
    if matcap:
        roles[ROLE_MATCAP] = matcap
    return roles


def finalize_wuwa_spec(spec):
    if spec is None:
        return None
    spec.master = MASTER_WUWA
    spec.roles = derive_wuwa_roles(spec.textures)
    return spec


def parse_spmat_json(path):
    try:
        with open(path, "r", encoding="utf-8") as handle:
            data = json.load(handle)
    except json.JSONDecodeError as error:
        raise ValueError("invalid Silver Palace material JSON: %s" % error)
    if not isinstance(data, dict):
        raise ValueError("Silver Palace material JSON must be an object")
    raw_textures = data.get("textures")
    if raw_textures is None:
        raw_textures = {}
    if not isinstance(raw_textures, dict):
        raise ValueError("Silver Palace material textures must be an object")
    textures = _normalize_textures(raw_textures)
    raw_roles = data.get("roles")
    if raw_roles is not None and not isinstance(raw_roles, dict):
        raise ValueError("Silver Palace material roles must be an object")
    derived_roles = _derive_roles(textures)
    if derived_roles:
        # Re-derive roles from current classifiers so stale sidecars cannot keep
        # obsolete/backface/DropMatcap role assignments.
        roles = derived_roles
    elif raw_roles:
        roles = _filter_json_roles(_normalize_roles(raw_roles), textures)
    else:
        roles = derived_roles
    scalars = data.get("scalars")
    if scalars is None:
        scalars = {}
    vectors = data.get("vectors")
    if vectors is None:
        vectors = {}
    if not isinstance(scalars, dict) or not isinstance(vectors, dict):
        raise ValueError("Silver Palace material scalars/vectors must be objects")
    ancestors = data.get("ancestors") or []
    if not isinstance(ancestors, (list, tuple)):
        raise ValueError("Silver Palace material ancestors must be a list")
    master_raw = normalize_param_name(data.get("master") or "")
    master = master_raw if master_raw in MASTER_NAMES else None
    if not master:
        name_value = str(data.get("name") or "")
        sig_ancestors = list(ancestors)
        if sig_ancestors and name_value and normalize_param_name(sig_ancestors[-1]) == normalize_param_name(name_value):
            sig_ancestors = sig_ancestors[:-1]
        master = is_silver_palace_signature(sig_ancestors, list(textures.keys()))
        if not master:
            master = MASTER_UNKNOWN
    blend_mode = normalize_blend_mode(data.get("blendMode", "opaque"))
    is_masked = bool(data.get("isMasked", False)) or blend_mode == "masked"
    spec = SPMaterialSpec(
        name=str(data.get("name") or ""),
        master=master,
        blend_mode=blend_mode,
        two_sided=bool(data.get("twoSided", False)),
        is_masked=is_masked,
        opacity_mask_clip=data.get("opacityMaskClipValue", 0.333),
        textures=textures,
        roles=roles,
        scalars=scalars,
        vectors=vectors,
        ancestors=ancestors,
    )
    spec.raw_is_masked = bool(data.get("isMasked", False))
    spec.class_name = str(data.get("className") or "")
    spec.parent_path = str(data.get("parentPath") or "")
    try:
        spec.format_version = int(data.get("formatVersion", 1))
    except (TypeError, ValueError):
        spec.format_version = 1
    if is_wuwa_material_spec(spec):
        finalize_wuwa_spec(spec)
    return spec


def _parse_prop_value(key, raw_value):
    value = raw_value.strip()
    if key in ("TwoSided", "bIsMasked") or key.startswith("bOverride_"):
        return value.lower() in ("1", "true", "yes")
    if key == "BlendMode":
        return normalize_blend_mode(value)
    if key == "OpacityMaskClipValue":
        try:
            return float(value.split()[0])
        except (ValueError, IndexError):
            return 0.333
    return value


def _parse_props_own(text):
    own = {
        "parent_name": None,
        "textures": OrderedDict(),
        "scalars": OrderedDict(),
        "vectors": OrderedDict(),
        "top": {},
        "overrides": None,
        "referenced_textures": [],
    }
    match = re.search(r"^\s*Parent\s*=\s*[A-Za-z0-9_]+'([^']*)'", text, re.M)
    if match:
        own["parent_name"] = _object_name_from_path(match.group(1)) or None

    # Top-level UMaterial3 properties appear at column 0 in props dumps.
    for line in text.splitlines():
        if not line or line[0].isspace():
            continue
        field_match = re.match(
            r"^(TwoSided|bIsMasked|BlendMode|OpacityMaskClipValue)\s*=\s*(.*)$",
            line,
        )
        if field_match:
            own["top"][field_match.group(1)] = _parse_prop_value(
                field_match.group(1), field_match.group(2)
            )

    override_match = re.search(r"BasePropertyOverrides\s*=\s*\{(.*?)\}", text, re.S)
    if override_match:
        body = override_match.group(1)
        overrides = {}
        for field in (
            "bOverride_BlendMode", "BlendMode",
            "bOverride_TwoSided", "TwoSided",
            "bOverride_OpacityMaskClipValue", "OpacityMaskClipValue",
        ):
            field_match = re.search(r"\b%s\s*=\s*([^\r\n]+)" % field, body)
            if field_match:
                overrides[field] = _parse_prop_value(field, field_match.group(1))
        if overrides:
            own["overrides"] = overrides

    # Texture parameter values.
    texture_pattern = re.compile(
        r"ParameterInfo\s*=\s*\{\s*Name\s*=\s*([^}]*?)\s*\}\s*"
        r"ParameterValue\s*=\s*Texture[A-Za-z0-9_]*'([^']*)'"
    )
    for match in texture_pattern.finditer(text):
        name = normalize_param_name(match.group(1))
        if not name or name == "none":
            continue
        texture = _texture_name_from_value(match.group(2))
        if texture:
            own["textures"][name] = texture

    # Scalar parameter values.
    scalar_pattern = re.compile(
        r"ParameterInfo\s*=\s*\{\s*Name\s*=\s*([^}]*?)\s*\}\s*"
        r"ParameterValue\s*=\s*(%s)(?![A-Za-z0-9_.])" % _FLOAT_PATTERN
    )
    for match in scalar_pattern.finditer(text):
        name = normalize_param_name(match.group(1))
        if not name or name == "none":
            continue
        try:
            own["scalars"][name] = float(match.group(2))
        except ValueError:
            continue

    # Vector parameter values.
    vector_pattern = re.compile(
        r"ParameterInfo\s*=\s*\{\s*Name\s*=\s*([^}]*?)\s*\}\s*"
        r"ParameterValue\s*=\s*\{\s*R\s*=\s*(%s)\s*,\s*G\s*=\s*(%s)\s*,"
        r"\s*B\s*=\s*(%s)\s*,\s*A\s*=\s*(%s)\s*\}"
        % (_FLOAT_PATTERN, _FLOAT_PATTERN, _FLOAT_PATTERN, _FLOAT_PATTERN)
    )
    for match in vector_pattern.finditer(text):
        name = normalize_param_name(match.group(1))
        if not name or name == "none":
            continue
        try:
            own["vectors"][name] = tuple(float(match.group(i)) for i in range(2, 6))
        except ValueError:
            continue

    ref_pattern = re.compile(
        r"ReferencedTextures\[\d+\]\s*=\s*Texture[A-Za-z0-9_]*'([^']*)'"
    )
    for match in ref_pattern.finditer(text):
        texture = _texture_name_from_value(match.group(1))
        if texture:
            own["referenced_textures"].append(texture)

    return own


def _build_props_spec(material_name, own, parent_spec=None):
    ancestors = []
    if parent_spec is not None:
        ancestors.extend(parent_spec.ancestors or [])
        if parent_spec.name and (not ancestors or ancestors[-1] != parent_spec.name):
            ancestors.append(parent_spec.name)
    elif own.get("parent_name"):
        # Parent file missing from disk: keep the direct parent name so known
        # master signatures (e.g. Material3'/Game/.../M_CharacterPBR') still work.
        ancestors.append(own["parent_name"])
    if material_name:
        if not ancestors or ancestors[-1] != material_name:
            ancestors.append(material_name)

    root_refs = []
    if parent_spec is not None:
        root_refs = list(getattr(parent_spec, "root_referenced_textures", []) or [])
    else:
        root_refs = list(own.get("referenced_textures") or [])

    merged_textures = OrderedDict()
    if ancestors and root_refs:
        root_master = classify_master_name(ancestors[0])
        if root_master:
            for texture in root_refs:
                role = classify_texture_role(texture, texture)
                if role == ROLE_NONE or not is_root_reference_role_allowed(root_master, role):
                    continue
                key = normalize_param_name(texture)
                if key and key not in merged_textures:
                    merged_textures[key] = texture
    if parent_spec is not None:
        for key, value in parent_spec.textures.items():
            if value:
                merged_textures[normalize_param_name(key)] = value
    for key, value in own["textures"].items():
        if value:
            merged_textures[key] = value

    merged_scalars = OrderedDict()
    merged_vectors = OrderedDict()
    if parent_spec is not None:
        merged_scalars.update(parent_spec.scalars)
        merged_vectors.update(parent_spec.vectors)
    merged_scalars.update(own["scalars"])
    merged_vectors.update(own["vectors"])

    blend_mode = parent_spec.blend_mode if parent_spec is not None else "opaque"
    two_sided = parent_spec.two_sided if parent_spec is not None else False
    raw_masked = (
        getattr(parent_spec, "raw_is_masked", False)
        if parent_spec is not None else False
    )
    clip = parent_spec.opacity_mask_clip if parent_spec is not None else 0.333

    top = own.get("top") or {}
    if "BlendMode" in top:
        blend_mode = top["BlendMode"]
    if "TwoSided" in top:
        two_sided = top["TwoSided"]
    if "bIsMasked" in top:
        raw_masked = top["bIsMasked"]
    if "OpacityMaskClipValue" in top:
        clip = top["OpacityMaskClipValue"]

    overrides = own.get("overrides") or {}
    if parent_spec is None:
        # Explicit fallback for a standalone props dump with no parent file: it
        # carries effective values in this block even when the override flags are false.
        if overrides.get("BlendMode") is not None:
            blend_mode = overrides["BlendMode"]
        if overrides.get("TwoSided") is not None:
            two_sided = overrides["TwoSided"]
        if overrides.get("OpacityMaskClipValue") is not None:
            clip = overrides["OpacityMaskClipValue"]
    else:
        if overrides.get("bOverride_BlendMode") and overrides.get("BlendMode") is not None:
            blend_mode = overrides["BlendMode"]
        if overrides.get("bOverride_TwoSided") and overrides.get("TwoSided") is not None:
            two_sided = overrides["TwoSided"]
        if overrides.get("bOverride_OpacityMaskClipValue") and overrides.get("OpacityMaskClipValue") is not None:
            clip = overrides["OpacityMaskClipValue"]

    is_masked = bool(raw_masked) or blend_mode == "masked"

    master = None
    has_parent = (parent_spec is not None) or bool(own.get("parent_name"))
    name_low = (material_name or "").lower()
    leaf_is_instance = has_parent or name_low.startswith("mi_")
    master_candidates = ancestors
    if material_name and leaf_is_instance:
        if ancestors and ancestors[-1] == material_name:
            master_candidates = ancestors[:-1]
        else:
            master_candidates = [a for a in ancestors if a != material_name]
    for ancestor in master_candidates:
        master = classify_master_name(ancestor)
        if master:
            break
    if not master:
        master = is_silver_palace_signature([], list(merged_textures.keys())) or MASTER_UNKNOWN

    roles = _derive_roles(merged_textures)
    spec = SPMaterialSpec(
        name=material_name or "",
        master=master,
        blend_mode=blend_mode,
        two_sided=two_sided,
        is_masked=is_masked,
        opacity_mask_clip=clip,
        textures=merged_textures,
        roles=roles,
        scalars=merged_scalars,
        vectors=merged_vectors,
        ancestors=ancestors,
    )
    spec.raw_is_masked = bool(raw_masked)
    spec.referenced_textures = list(own.get("referenced_textures") or [])
    spec.root_referenced_textures = root_refs
    spec.overrides = overrides or None
    spec.top_properties = dict(top)
    return spec


def parse_props_text(text, parent_loader=None):
    own = _parse_props_own(text or "")
    parent_spec = None
    if own.get("parent_name") and parent_loader is not None:
        try:
            parent_spec = parent_loader(own["parent_name"])
        except Exception:
            parent_spec = None
    return _build_props_spec(None, own, parent_spec)


def parse_mat_text(text):
    textures = OrderedDict()
    other_index = 0
    for raw_line in (text or "").splitlines():
        line = raw_line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, value = line.split("=", 1)
        key = key.strip()
        value = value.strip()
        texture = _texture_name_from_value(value)
        if not texture:
            continue
        key_lower = key.lower()
        if key_lower in (
            "diffuse", "normal", "specular", "specpower", "opacity",
            "emissive", "cube", "mask",
        ):
            textures[normalize_param_name(key)] = texture
        elif key_lower.startswith("other["):
            while ("other%d" % other_index) in textures:
                other_index += 1
            textures["other%d" % other_index] = texture
            other_index += 1
    roles = _derive_roles(textures)
    master = MASTER_GENERIC if (len(roles) >= 2 and bool(set(roles.keys()) & _DISTINCTIVE_ROLES)) else MASTER_UNKNOWN
    spec = SPMaterialSpec(
        name="",
        master=master,
        blend_mode="opaque",
        two_sided=False,
        is_masked=False,
        opacity_mask_clip=0.333,
        textures=textures,
        roles=roles,
        ancestors=[],
    )
    return spec


def _clean_material_name(material_name):
    if material_name is None:
        return ""
    text = str(material_name).strip()
    if not text:
        return ""
    match = re.search(r"'([^']*)'", text)
    if match:
        text = match.group(1)
    text = text.strip().strip("'\"")
    if "/" in text or "\\" in text:
        text = text.replace("\\", "/").rsplit("/", 1)[-1]
    if "." in text:
        base, ext = text.rsplit(".", 1)
        if ext.lower() in ("mat", "props", "txt", "json") or base.lower() == ext.lower() or base:
            text = base
    for suffix in (".props", ".spmat"):
        if text.lower().endswith(suffix):
            text = text[: -len(suffix)]
    return text


def _normalize_search_dirs(search_dirs):
    if search_dirs is None:
        return []
    if isinstance(search_dirs, (str, bytes, os.PathLike)):
        search_dirs = [search_dirs]
    result = []
    seen = set()
    for directory in search_dirs:
        if not directory:
            continue
        try:
            absolute = os.path.abspath(os.fspath(directory))
        except TypeError:
            continue
        key = os.path.normcase(absolute)
        if key not in seen:
            seen.add(key)
            result.append(absolute)
    return result


def _get_material_index(directory):
    key = os.path.normcase(os.path.abspath(directory))
    cached = _MATERIAL_FILE_INDEX.get(key)
    if cached is not None:
        return cached
    index = {}
    try:
        for root, _, files in os.walk(directory):
            for filename in files:
                lower = filename.lower()
                if lower.endswith(".spmat.json") or lower.endswith(".props.txt") or lower.endswith(".mat"):
                    index.setdefault(lower, os.path.join(root, filename))
    except OSError:
        pass
    _MATERIAL_FILE_INDEX[key] = index
    return index


def clear_caches():
    _MATERIAL_FILE_INDEX.clear()


def _find_material_file(filename, search_dirs):
    if not filename:
        return None
    target = filename.lower()
    # Check direct directory entries first (fast path and avoids indexing).
    for directory in search_dirs:
        try:
            for entry in os.listdir(directory):
                if entry.lower() == target:
                    return os.path.join(directory, entry)
        except OSError:
            continue
    for directory in search_dirs:
        if not os.path.isdir(directory):
            continue
        index = _get_material_index(directory)
        if target in index:
            return index[target]
    return None


def _load_material_spec(name, search_dirs, seen):
    key = name.lower()
    if key in seen:
        return None
    seen.add(key)

    json_path = _find_material_file(name + ".spmat.json", search_dirs)
    if json_path:
        try:
            spec = parse_spmat_json(json_path)
        except (OSError, ValueError):
            spec = None
        if spec is not None:
            if not spec.name:
                spec.name = name
            if not spec.ancestors:
                spec.ancestors = [name]
            elif spec.ancestors[-1] != name:
                spec.ancestors.append(name)
            if spec.is_recognized():
                return spec

    props_path = _find_material_file(name + ".props.txt", search_dirs)
    if props_path:
        try:
            with open(props_path, "r", encoding="utf-8", errors="replace") as handle:
                text = handle.read()
        except OSError:
            text = ""
        if text:
            own = _parse_props_own(text)
            parent_spec = None
            if own.get("parent_name"):
                parent_spec = _load_material_spec(own["parent_name"], search_dirs, seen)
            spec = _build_props_spec(name, own, parent_spec)
            if is_wuwa_material_spec(spec):
                finalize_wuwa_spec(spec)
            if spec.is_recognized():
                return spec

    mat_path = _find_material_file(name + ".mat", search_dirs)
    if mat_path:
        try:
            with open(mat_path, "r", encoding="utf-8", errors="replace") as handle:
                text = handle.read()
        except OSError:
            text = ""
        spec = parse_mat_text(text)
        spec.name = name
        if name not in spec.ancestors:
            spec.ancestors.append(name)
        master = classify_master_name(name)
        if master:
            spec.master = master
        if spec.is_recognized():
            return spec
    return None


def load_sp_material_spec(material_name, search_dirs):
    name = _clean_material_name(material_name)
    if not name:
        return None
    directories = _normalize_search_dirs(search_dirs)
    if not directories:
        return None
    return _load_material_spec(name, directories, set())


def build_sp_feature_recipe(spec):
    """Return feature flags and tuning defaults for the Blender/UEViewer builders."""
    if spec is None:
        return {
            "pbr": False, "mra": False, "fresnel": False, "fire": False,
            "wet": False, "aniso": False, "glitter": False, "hair": False,
            "eye": False, "face": False, "crystal": False, "reactor": False,
            "tuning": {
                "specular_scale": 1.0, "roughness_offset": 0.0,
                "emissive_multiplier": 1.0, "invert_normal_y": True,
                "reconstruct_normal_z": True, "blend_method": "OPAQUE",
            },
        }
    roles = set(spec.roles.keys())
    master = spec.master
    has_mra = ROLE_MRA_MAP in roles or ROLE_SKIN_MASK in roles
    fresnel = master in (MASTER_CHARACTER_PBR, MASTER_SKIN) or ROLE_LIGHTING_BLEND_MASK in roles
    fire = ROLE_EMISSIVE_FIRE_MASK in roles or master == MASTER_HAIR_FIRE
    wet = bool(roles & {ROLE_WET_MASK, ROLE_DRIPS_TEX, ROLE_RAIN_DROP})
    aniso = ROLE_ANISOTROPY_MASK in roles or master == MASTER_NEW_HAIR
    glitter = (
        ROLE_GLITTER_MASK in roles or ROLE_GLITTER_TEXTURE in roles
        or master == MASTER_CRYSTAL_SHOES
    )
    hair = master in (MASTER_NEW_HAIR, MASTER_HAIR_FIRE) or bool(roles & {
        ROLE_HAIR_GRADIENT, ROLE_HAIR_MASK, ROLE_CROWN_LIGHT,
        ROLE_JITTER_NORMAL, ROLE_HAIR_SHADOW_NOISE,
    })
    eye = master in (MASTER_EYE, MASTER_EYE_MATCAP, MASTER_EYE_LENS, MASTER_IRIS_RING)
    face = master == MASTER_FACE or ROLE_FACE_LINE in roles
    crystal = master == MASTER_CRYSTAL_SHOES
    reactor = master == MASTER_REACTOR
    pbr = bool(spec.is_recognized() and master != MASTER_UNKNOWN)
    if spec.is_masked or spec.blend_mode == "masked":
        default_blend = "CLIP"
    elif spec.blend_mode in ("translucent", "additive", "alpha_composite", "dithered_translucent"):
        default_blend = "BLEND"
    else:
        default_blend = "OPAQUE"
    return {
        "pbr": pbr,
        "mra": has_mra,
        "fresnel": fresnel,
        "fire": fire,
        "wet": wet,
        "aniso": aniso,
        "glitter": glitter,
        "hair": hair,
        "eye": eye,
        "face": face,
        "crystal": crystal,
        "reactor": reactor,
        "toon": fresnel,
        "roles": dict(spec.roles),
        "tuning": {
            "specular_scale": 1.0,
            "roughness_offset": 0.0,
            "emissive_multiplier": 1.0,
            "invert_normal_y": True,
            "reconstruct_normal_z": True,
            "blend_method": default_blend,
            "glitter_strength": spec.get_scalar("Glitter Strength", 5.0),
            "glitter_highlight_strength": spec.get_scalar("Glitter Highlight Strength", 10.0),
            "fire_strength_light": spec.get_scalar("Fire Strength in Light", 1.0),
            "fire_strength_shade": spec.get_scalar("Fire Strength in Shade", 1.0),
            "wet_roughness": spec.get_scalar("Wet Roughness", 0.6),
        },
    }

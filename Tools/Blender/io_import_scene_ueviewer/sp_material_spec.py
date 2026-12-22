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

# Wuthering Waves family kinds (mirror EWuWaFamily).
WUWA_FAMILY_UNKNOWN = "unknown"
WUWA_FAMILY_GENERIC = "generic"
WUWA_FAMILY_BODY = "body"
WUWA_FAMILY_HAIR = "hair"
WUWA_FAMILY_FACE = "face"
WUWA_FAMILY_EYE = "eye"
WUWA_FAMILY_OUTLINE = "outline"
WUWA_FAMILY_STENCIL = "stencil"
WUWA_FAMILY_WEAPON = "weapon"
WUWA_FAMILY_EFFECT = "effect"
WUWA_FAMILY_NAMES = (
    WUWA_FAMILY_UNKNOWN,
    WUWA_FAMILY_GENERIC,
    WUWA_FAMILY_BODY,
    WUWA_FAMILY_HAIR,
    WUWA_FAMILY_FACE,
    WUWA_FAMILY_EYE,
    WUWA_FAMILY_OUTLINE,
    WUWA_FAMILY_STENCIL,
    WUWA_FAMILY_WEAPON,
    WUWA_FAMILY_EFFECT,
)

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
ROLE_TYPE_MASK = "type_mask"
ROLE_REGION_ID = "region_id"
ROLE_RAMP = "ramp"
ROLE_SIGNAL_MASK = "signal_mask"
ROLE_HAIR_UV = "hair_uv"
ROLE_EYE_EM = "eye_em"
ROLE_EYE_HIGHLIGHT = "eye_highlight"
ROLE_SECOND_MAP = "second_map"
ROLE_NOISE_MASK = "noise_mask"
ROLE_FX_MAP = "fx_map"
ROLE_DETAIL_MAP = "detail_map"
ROLE_DISSOLVE_MAP = "dissolve_map"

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
    ROLE_TYPE_MASK,
    ROLE_REGION_ID,
    ROLE_RAMP,
    ROLE_SIGNAL_MASK,
    ROLE_HAIR_UV,
    ROLE_EYE_EM,
    ROLE_EYE_HIGHLIGHT,
    ROLE_SECOND_MAP,
    ROLE_NOISE_MASK,
    ROLE_FX_MAP,
    ROLE_DETAIL_MAP,
    ROLE_DISSOLVE_MAP,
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


def _as_bool(value, default=False):
    if isinstance(value, bool):
        return value
    if value is None:
        return bool(default)
    if isinstance(value, (int, float)):
        return value != 0
    text = str(value).strip().lower()
    if text in ("1", "true", "yes", "on"):
        return True
    if text in ("0", "false", "no", "off", ""):
        return False
    return bool(default)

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
        wuwa_family=WUWA_FAMILY_UNKNOWN,
        switches=None,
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
        family_value = normalize_param_name(wuwa_family) or WUWA_FAMILY_UNKNOWN
        self.wuwa_family = (
            family_value if family_value in WUWA_FAMILY_NAMES else WUWA_FAMILY_UNKNOWN
        )
        self.switches = OrderedDict()
        if switches:
            items = switches.items() if hasattr(switches, "items") else switches
            for key, value in items:
                switch_name = normalize_param_name(key)
                if not switch_name:
                    continue
                self.switches[switch_name] = _as_bool(value)
        # Internal bookkeeping used when merging .props.txt parent chains.
        self.referenced_textures = []
        self.root_referenced_textures = []
        self.raw_is_masked = False
        self.overrides = None
        self.top_properties = {}
        self.class_name = ""
        self.parent_path = ""
        self.format_version = 1

    @property
    def is_wuwa(self):
        return self.master == MASTER_WUWA

    def is_recognized(self):
        return self.master in _RECOGNIZED_MASTERS

    def get_switch(self, name, default=False):
        key = normalize_param_name(name)
        if not key:
            return bool(default)
        for candidate in (key, "?mobile?" + key, "mobile " + key):
            if candidate in self.switches:
                return bool(self.switches[candidate])
            for stored_key, value in self.switches.items():
                if normalize_param_name(stored_key) == candidate:
                    return bool(value)
        return bool(default)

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


def _wuwa_compact_name(name):
    text = normalize_param_name(name)
    while True:
        if text.startswith("?mobile?"):
            text = text[8:]
        elif text.startswith("mobile "):
            text = text[7:]
        else:
            break
    return "".join(ch for ch in text if ch.isalnum())


def _wuwa_has_fx_token(norm):
    if not norm:
        return False
    if "_fx" in norm or " fx" in norm:
        return True
    for token in re.findall(r"[a-z0-9]+", norm):
        if len(token) >= 2 and token.startswith("fx"):
            return True
    return False


def _wuwa_has_effect_token(norm):
    return (
        "effect" in norm
        or "m_fx" in norm
        or "_fx" in norm
        or "distort" in norm
        or "dissolve" in norm
    )


_WUWA_STRONG_PARAM_MARKERS = {
    "typemask",
    "regionidtex",
    "normalroughnessmetallic",
    "secondrgb",
    "rnoiseamask",
    "hairuvmap",
}


def _wuwa_is_strong_texture_param(param_name):
    return _wuwa_compact_name(param_name) in _WUWA_STRONG_PARAM_MARKERS


def _wuwa_is_known_ancestor(name):
    norm = normalize_param_name(name)
    return (
        "charv2" in norm
        or "m_char_eye" in norm
        or "m_characteroutline" in norm
        or "m_writestencil" in norm
    )


def _wuwa_token_match(name, token):
    norm = normalize_param_name(name)
    token = normalize_param_name(token)
    if not norm or not token:
        return False
    start = 0
    while True:
        index = norm.find(token, start)
        if index < 0:
            return False
        before_ok = index == 0 or not norm[index - 1].isalnum()
        after_index = index + len(token)
        if after_index >= len(norm):
            after_ok = True
        else:
            ch = norm[after_index]
            after_ok = (not ch.isalnum()) or ch.isdigit()
        if before_ok and after_ok:
            return True
        start = index + 1


def _wuwa_is_effect_ancestor(name):
    return _wuwa_token_match(name, "effect") or _wuwa_token_match(name, "fx")


def _classify_wuwa_texture_role_ex(param_name, texture_name=None):
    raw_param = param_name
    raw_texture = _texture_name_from_value(texture_name) if texture_name else ""
    p = normalize_param_name(raw_param)
    t = normalize_param_name(raw_texture)
    pc = _wuwa_compact_name(raw_param)
    tc = _wuwa_compact_name(raw_texture)

    # Explicit parameter names always outrank texture-suffix guesses. M_CharV2_Com
    # root defaults contain many _D textures (T_DefaultColorWhite_D, etc.) that
    # must never replace the material's explicit MainTex/Normal_Roughness_Metallic.
    if pc in ("typemask", "ftm", "ftmtex"):
        return ROLE_TYPE_MASK, True
    if pc in ("regionidtex", "regionid", "rgid"):
        return ROLE_REGION_ID, True
    if pc in ("rnoiseamask", "noisemask", "rnoise"):
        return ROLE_NOISE_MASK, True
    if pc in ("hairuvmap", "hairuv"):
        return ROLE_HAIR_UV, True
    if pc in ("heightlightmap", "heightlight"):
        return ROLE_EYE_HIGHLIGHT, True
    if pc in ("secondrgb", "second", "secondmap"):
        return ROLE_SECOND_MAP, True
    if pc in ("em", "eyeem", "emtex"):
        return ROLE_EYE_EM, True
    if pc in ("matcaptex", "matcap"):
        return ROLE_MATCAP, True
    if pc in ("ramp", "ramptex"):
        return ROLE_RAMP, True
    if pc in ("masktex", "mask", "hairmask"):
        return ROLE_SIGNAL_MASK, True
    if _wuwa_has_fx_token(p):
        return ROLE_FX_MAP, True
    if "dissolve" in p or "dissolve" in pc:
        return ROLE_DISSOLVE_MAP, True
    if "detail" in p or "detail" in pc:
        return ROLE_DETAIL_MAP, True
    if pc in ("normalroughnessmetallic", "normalmap", "normal", "normaltex"):
        return ROLE_NORMAL_MAP, True
    if pc in ("maintex", "basemap", "basecolor", "diffuse", "albedo", "diff"):
        return ROLE_BASE_MAP, True

    # Texture-name tokens are fallback-only and implicit.
    if _wuwa_has_fx_token(t):
        return ROLE_FX_MAP, False
    if "dissolve" in t or "dissolve" in tc:
        return ROLE_DISSOLVE_MAP, False
    if "detail" in t or "detail" in tc:
        return ROLE_DETAIL_MAP, False
    if t.endswith("_rgid"):
        return ROLE_REGION_ID, False
    if t.endswith("_ftm"):
        return ROLE_TYPE_MASK, False
    if t.endswith("_sdf"):
        return ROLE_SIGNAL_MASK, False
    if t.endswith("_hm"):
        return ROLE_SIGNAL_MASK, False
    if t.endswith("_hn"):
        return ROLE_HAIR_UV, False
    if t.endswith("_em"):
        return ROLE_EYE_EM, False
    if t.endswith("_eg"):
        return ROLE_EYE_HIGHLIGHT, False
    if t.endswith("_dif"):
        return ROLE_BASE_MAP, False
    if t.endswith("_d"):
        return ROLE_BASE_MAP, False
    if t.endswith("_n"):
        return ROLE_NORMAL_MAP, False
    return ROLE_NONE, False


def classify_wuwa_texture_role(param_name, texture_name=None):
    return _classify_wuwa_texture_role_ex(param_name, texture_name)[0]


def derive_wuwa_role_bindings(textures):
    """Resolve WuWa role -> (parameter name, texture name) bindings."""
    normalized = OrderedDict()
    for key, value in (textures or {}).items():
        nk = normalize_param_name(key)
        tv = _texture_name_from_value(value)
        if nk and tv:
            normalized[nk] = tv

    best = {}
    for index, (param, texture) in enumerate(normalized.items()):
        role, explicit = _classify_wuwa_texture_role_ex(param, texture)
        if role == ROLE_NONE:
            continue
        mobile = is_mobile_param_name(param)
        previous = best.get(role)
        better = (
            previous is None
            or (explicit and not previous[3])
            or (explicit == previous[3] and (not mobile or previous[2]))
        )
        if better:
            best[role] = (param, texture, mobile, explicit, index)
    return OrderedDict(
        (role, (info[0], info[1])) for role, info in best.items() if info[1]
    )


def derive_wuwa_roles(textures):
    """Resolve all mapped Wuthering Waves texture roles, preferring desktop/later slots."""
    bindings = derive_wuwa_role_bindings(textures)
    return OrderedDict(
        (role, binding[1]) for role, binding in bindings.items()
    )


def _wuwa_is_effect_texture(param_name, texture_name):
    role = classify_wuwa_texture_role(param_name, texture_name)
    return role in (ROLE_FX_MAP, ROLE_DISSOLVE_MAP)


def is_wuwa_material_textures(textures):
    """Return True when texture parameter names carry strong WuWa markers."""
    if not isinstance(textures, dict) or not textures:
        return False
    return any(_wuwa_is_strong_texture_param(key) for key in textures.keys())


def is_wuwa_material_spec(spec):
    if spec is None:
        return False
    if getattr(spec, "master", None) == MASTER_WUWA:
        return True
    ancestors = getattr(spec, "ancestors", None) or []
    for ancestor in ancestors:
        if _wuwa_is_known_ancestor(ancestor):
            return True
    textures = getattr(spec, "textures", None) or {}
    for key in textures.keys():
        if _wuwa_is_strong_texture_param(key):
            return True
    if any(_wuwa_is_effect_ancestor(ancestor) for ancestor in ancestors):
        if any(
            _wuwa_is_effect_texture(param, texture)
            for param, texture in textures.items()
        ):
            return True
        if normalize_blend_mode(getattr(spec, "blend_mode", "opaque")) != "opaque":
            return True
    return False


def classify_wuwa_family(spec):
    if spec is None:
        return WUWA_FAMILY_UNKNOWN
    labels = [getattr(spec, "name", "")] + list(getattr(spec, "ancestors", None) or [])
    norms = [normalize_param_name(label) for label in labels if label]

    for s in norms:
        if "writestencil" in s:
            return WUWA_FAMILY_STENCIL
        if "characteroutline" in s or "hairol_default" in s:
            return WUWA_FAMILY_OUTLINE
        if "char_eye" in s:
            return WUWA_FAMILY_EYE

    if any("weapon" in s for s in norms):
        return WUWA_FAMILY_WEAPON

    roles = getattr(spec, "roles", None) or {}
    textures = getattr(spec, "textures", None) or {}
    switches = getattr(spec, "switches", None) or {}

    # Hair evidence must be explicit on the material/chain, not inherited from
    # shared root defaults (M_CharV2_Com carries default HairUVMap/HairRamp/
    # UseHairColorGradient/HairMaskChannel parameters for every character part).
    # Use labels/ancestors plus active hair-specific switches such as
    # UseHairHighlight / UseHairVCGradient; ignore generic switches like
    # UseUVGradient which body/face also enable. When parsing props, switches
    # originating only from the root material are tracked separately and skipped.
    b_hair = any("hair" in s or "bangs" in s for s in norms)
    if not b_hair:
        explicit_switches = getattr(spec, "explicit_switch_names", None)
        for key, value in switches.items():
            if not value:
                continue
            nk = normalize_param_name(key)
            if explicit_switches is not None and nk not in explicit_switches:
                continue
            if "hair" in nk or "bangs" in nk:
                b_hair = True
                break

    b_face = False
    b_body_chain = any("charv2_body" in s for s in norms)
    if spec.get_switch("UseSDFShadow", False) or spec.get_switch("UseFaceRamp", False):
        b_face = True
    # UseOnlySkinRampColor is also enabled on body subtree parts (e.g. Up/Down);
    # it is only face evidence outside an explicit charv2 body chain.
    if not b_face and not b_body_chain and spec.get_switch("UseOnlySkinRampColor", False):
        b_face = True
    if not b_face and any("face" in s for s in norms):
        b_face = True
    b_has_eye = any("eye" in s for s in norms)
    if not b_has_eye:
        for param, texture in textures.items():
            if "eye" in normalize_param_name(param) or "eye" in normalize_param_name(texture):
                b_has_eye = True
                break
    if not b_face and not b_has_eye:
        signal = roles.get(ROLE_SIGNAL_MASK)
        if signal and "_sdf" in normalize_param_name(signal):
            b_face = True

    b_effect_token = any(_wuwa_has_effect_token(s) for s in norms)
    if not b_effect_token:
        for param, texture in textures.items():
            if (
                _wuwa_has_effect_token(normalize_param_name(param))
                or _wuwa_has_effect_token(normalize_param_name(texture))
            ):
                b_effect_token = True
                break
    b_effect_role = bool(roles.get(ROLE_FX_MAP) or roles.get(ROLE_DISSOLVE_MAP))
    b_character = any(
        "charv2" in s or "m_char_" in s or "character" in s or "wuwa_char" in s
        for s in norms
    )

    if not b_character:
        if (
            b_effect_token
            or b_effect_role
            or normalize_blend_mode(getattr(spec, "blend_mode", "opaque")) != "opaque"
        ):
            return WUWA_FAMILY_EFFECT
        if b_hair:
            return WUWA_FAMILY_HAIR
        if b_face:
            return WUWA_FAMILY_FACE
        return WUWA_FAMILY_GENERIC

    if b_hair:
        return WUWA_FAMILY_HAIR
    if b_face:
        return WUWA_FAMILY_FACE
    return WUWA_FAMILY_BODY


def finalize_wuwa_spec(spec, keep_family=False):
    if spec is None:
        return None
    spec.master = MASTER_WUWA
    spec.roles = derive_wuwa_roles(spec.textures)
    existing_family = getattr(spec, "wuwa_family", WUWA_FAMILY_UNKNOWN)
    if (
        keep_family
        and existing_family in WUWA_FAMILY_NAMES
        and existing_family != WUWA_FAMILY_UNKNOWN
    ):
        # Trust a valid non-unknown wuwaFamily from a formatVersion >= 2
        # sidecar; roles are still re-derived from the current textures.
        spec.wuwa_family = existing_family
    else:
        spec.wuwa_family = classify_wuwa_family(spec)
    if spec.blend_mode == "masked":
        spec.is_masked = True
    return spec


def _wuwa_is_placeholder_texture_name(name):
    norm = normalize_param_name(_texture_name_from_value(name) or "")
    if not norm or norm == "none":
        return True
    return "default" in norm or "placeholder" in norm


def _wuwa_is_genuine_hair_mask_binding(param_name, texture_name):
    p = normalize_param_name(param_name)
    t = normalize_param_name(_texture_name_from_value(texture_name) or "")
    if _wuwa_is_placeholder_texture_name(t):
        return False
    if "sdf" in t or "sdf" in p:
        return False
    pc = _wuwa_compact_name(p)
    ends_hm = t.endswith("_hm")
    hair_param = "hairmask" in pc or ("hair" in p and "mask" in p)
    hair_texture = "hair" in t and (ends_hm or "mask" in t)
    return ends_hm or hair_param or hair_texture


def _wuwa_is_genuine_hair_uv_binding(param_name, texture_name):
    t = normalize_param_name(_texture_name_from_value(texture_name) or "")
    if _wuwa_is_placeholder_texture_name(t):
        return False
    p = normalize_param_name(param_name)
    return t.endswith("_hn") or "hair" in t or "hairuv" in p


def wuwa_hair_features_enabled(spec):
    """Return True when the WuWa hair feature branch should run.

    Hair family always enables hair features. Other families only use the
    role-pair fallback (HairUv + SignalMask) for body/generic/unknown when the
    SignalMask is a genuine _HM/HairMask and HairUv is not an inherited root
    placeholder; face/eye/outline/stencil/effect/weapon are always excluded.
    """
    if spec is None:
        return False
    family = getattr(spec, "wuwa_family", WUWA_FAMILY_UNKNOWN)
    if family == WUWA_FAMILY_HAIR:
        return True
    if family not in (
        WUWA_FAMILY_BODY, WUWA_FAMILY_GENERIC, WUWA_FAMILY_UNKNOWN,
    ):
        return False
    bindings = derive_wuwa_role_bindings(getattr(spec, "textures", None) or {})
    signal = bindings.get(ROLE_SIGNAL_MASK)
    hair_uv = bindings.get(ROLE_HAIR_UV)
    if not signal or not hair_uv:
        return False
    return (
        _wuwa_is_genuine_hair_mask_binding(*signal)
        and _wuwa_is_genuine_hair_uv_binding(*hair_uv)
    )


def build_wuwa_feature_recipe(spec):
    def has_role(role):
        return bool(spec is not None and spec.find_texture(role) is not None)

    family = (
        getattr(spec, "wuwa_family", WUWA_FAMILY_UNKNOWN)
        if spec is not None else WUWA_FAMILY_UNKNOWN
    )
    blend_mode = normalize_blend_mode(getattr(spec, "blend_mode", "opaque"))
    masked = bool(spec is not None and (spec.is_masked or blend_mode == "masked"))
    translucent = bool(
        spec is not None
        and not masked
        and blend_mode in (
            "translucent", "additive", "alpha_composite",
            "dithered_translucent", "modulate", "modulate_and_add",
            "soft_masked",
        )
    )
    return {
        "base_map": has_role(ROLE_BASE_MAP),
        "normal_map": has_role(ROLE_NORMAL_MAP),
        "ramp": has_role(ROLE_RAMP),
        "region_id": has_role(ROLE_REGION_ID),
        "type_mask": has_role(ROLE_TYPE_MASK),
        "signal_mask": has_role(ROLE_SIGNAL_MASK),
        "hair_uv": has_role(ROLE_HAIR_UV),
        "eye_em": has_role(ROLE_EYE_EM),
        "eye_highlight": has_role(ROLE_EYE_HIGHLIGHT),
        "matcap": has_role(ROLE_MATCAP),
        "second_map": has_role(ROLE_SECOND_MAP),
        "noise_mask": has_role(ROLE_NOISE_MASK),
        "fx_map": has_role(ROLE_FX_MAP),
        "detail_map": has_role(ROLE_DETAIL_MAP),
        "dissolve_map": has_role(ROLE_DISSOLVE_MAP),
        "pbr": bool(spec is not None and spec.is_wuwa),
        "masked": masked,
        "translucent": translucent,
        "two_sided": bool(spec is not None and spec.two_sided),
        "hair": family == WUWA_FAMILY_HAIR,
        "hair_features": wuwa_hair_features_enabled(spec),
        "face": family == WUWA_FAMILY_FACE,
        "eye": family == WUWA_FAMILY_EYE,
        "effect": family == WUWA_FAMILY_EFFECT,
        "outline": family == WUWA_FAMILY_OUTLINE,
        "stencil": family == WUWA_FAMILY_STENCIL,
    }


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
    raw_switches = data.get("switches")
    if raw_switches is None:
        raw_switches = {}
    if not isinstance(raw_switches, dict):
        raise ValueError("Silver Palace material switches must be an object")
    raw_family = normalize_param_name(data.get("wuwaFamily") or "")
    wuwa_family = (
        raw_family if raw_family in WUWA_FAMILY_NAMES else WUWA_FAMILY_UNKNOWN
    )
    try:
        format_version = int(data.get("formatVersion", 1))
    except (TypeError, ValueError):
        format_version = 1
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
        wuwa_family=wuwa_family,
        switches=raw_switches,
    )
    spec.raw_is_masked = bool(data.get("isMasked", False))
    spec.class_name = str(data.get("className") or "")
    spec.parent_path = str(data.get("parentPath") or "")
    spec.format_version = format_version
    if (
        spec.master == MASTER_WUWA
        or "wuwaFamily" in data
        or is_wuwa_material_spec(spec)
    ):
        # Sidecar format v2 records the resolved family; trust a valid
        # non-unknown value instead of overwriting it with local reclassification
        # (roles are still re-derived). Older/invalid/missing values fall back.
        trust_family = (
            format_version >= 2
            and spec.wuwa_family in WUWA_FAMILY_NAMES
            and spec.wuwa_family != WUWA_FAMILY_UNKNOWN
        )
        finalize_wuwa_spec(spec, keep_family=trust_family)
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


def _iter_props_array_blocks(text, array_name):
    """Yield each non-container { ... } block assigned to array_name[index]."""
    pattern = re.compile(
        r"\b" + re.escape(array_name) + r"\s*\[\s*\d+\s*\]\s*=\s*\{"
    )
    nested_marker = re.compile(r"\b" + re.escape(array_name) + r"\s*\[")
    for match in pattern.finditer(text):
        start = match.end() - 1
        depth = 0
        index = start
        quote_char = ""
        while index < len(text):
            ch = text[index]
            if quote_char:
                if ch == "\\":
                    index += 2
                    continue
                if ch == quote_char:
                    quote_char = ""
            elif ch in ("'", '"'):
                quote_char = ch
            elif ch == "{":
                depth += 1
            elif ch == "}":
                depth -= 1
                if depth == 0:
                    block = text[start + 1:index]
                    if not nested_marker.search(block):
                        yield block
                    break
            index += 1


def _props_block_name(block):
    match = re.search(
        r"ParameterInfo\s*=\s*\{[^{}]*?\bName\s*=\s*([^}\r\n]+?)\s*\}",
        block,
        re.S,
    )
    if not match:
        match = re.search(
            r"(?<![A-Za-z0-9_])Name\s*=\s*([^\r\n},]+?)\s*"
            r"(?=\s+(?:Texture|Value|bOverride)\s*=|\s*[,}]|$)",
            block,
        )
    if not match:
        return ""
    return match.group(1).strip().strip("'\"")


def _parse_props_bool(text):
    return text.strip().lower() in ("1", "true", "yes", "on")


def _parse_props_own(text):
    own = {
        "parent_name": None,
        "textures": OrderedDict(),
        "scalars": OrderedDict(),
        "vectors": OrderedDict(),
        "wuwa_textures": OrderedDict(),
        "wuwa_scalars": OrderedDict(),
        "wuwa_vectors": OrderedDict(),
        "wuwa_switches": OrderedDict(),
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

    # Root material defaults serialized as Collected* parameter arrays.
    for block in _iter_props_array_blocks(text, "CollectedScalarParameters"):
        content = block.strip()
        name = _props_block_name(content)
        value_match = re.search(
            r"(?<![A-Za-z0-9_])Value\s*=\s*(%s)" % _FLOAT_PATTERN, content
        )
        if not name or not value_match:
            continue
        try:
            own["wuwa_scalars"][normalize_param_name(name)] = float(
                value_match.group(1)
            )
        except ValueError:
            continue

    for block in _iter_props_array_blocks(text, "CollectedVectorParameters"):
        content = block.strip()
        name = _props_block_name(content)
        if not name:
            continue
        components = []
        for channel in ("R", "G", "B", "A"):
            component_match = re.search(
                r"(?<![A-Za-z0-9_])%s\s*=\s*(%s)" % (channel, _FLOAT_PATTERN),
                content,
            )
            if component_match:
                components.append(float(component_match.group(1)))
            elif channel == "A":
                components.append(1.0)
            else:
                components = []
                break
        if len(components) == 4:
            own["wuwa_vectors"][normalize_param_name(name)] = tuple(components)

    for block in _iter_props_array_blocks(text, "CollectedTextureParameters"):
        content = block.strip()
        name = _props_block_name(content)
        if not name:
            continue
        texture_match = re.search(
            r"Texture\s*=\s*(?:Texture[A-Za-z0-9_]*\s*)?'([^']*)'", content
        )
        if not texture_match:
            texture_match = re.search(r"'([^']*)'", content)
        if not texture_match:
            continue
        texture = _texture_name_from_value(texture_match.group(1))
        if texture:
            own["wuwa_textures"][normalize_param_name(name)] = texture

    # Static switch overrides: only entries explicitly flagged bOverride=true apply.
    for block in _iter_props_array_blocks(text, "StaticSwitchParameters"):
        content = block.strip()
        name = _props_block_name(content)
        value_match = re.search(
            r"(?<![A-Za-z0-9_])Value\s*=\s*(true|false|1|0)\b",
            content,
            re.I,
        )
        override_match = re.search(
            r"\bbOverride\s*=\s*(true|false|1|0)\b", content, re.I
        )
        if not name or not value_match or not override_match:
            continue
        if not _parse_props_bool(override_match.group(1)):
            continue
        own["wuwa_switches"][normalize_param_name(name)] = _parse_props_bool(
            value_match.group(1)
        )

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

    detection_textures = OrderedDict(merged_textures)
    for key, value in (own.get("wuwa_textures") or {}).items():
        if value and key not in detection_textures:
            detection_textures[key] = value
    detection_proxy = SPMaterialSpec(
        name=material_name or "",
        master=MASTER_UNKNOWN,
        blend_mode=blend_mode,
        textures=detection_textures,
        ancestors=ancestors,
    )
    is_wuwa_chain = bool(
        (parent_spec is not None and getattr(parent_spec, "is_wuwa", False))
        or is_wuwa_material_spec(detection_proxy)
    )
    merged_switches = OrderedDict()
    is_root_material = (parent_spec is None) and not bool(own.get("parent_name"))
    explicit_switch_names = set()
    if parent_spec is not None:
        parent_explicit = getattr(parent_spec, "explicit_switch_names", None)
        if parent_explicit is not None:
            explicit_switch_names.update(parent_explicit)
        else:
            # Parent specs without provenance (direct/JSON) expose effective switches.
            explicit_switch_names.update(
                normalize_param_name(key)
                for key in (getattr(parent_spec, "switches", None) or {}).keys()
            )
    if is_wuwa_chain:
        # Root Collected* defaults and static switches are WuWa-only. Explicit
        # parent/leaf parameter values always win over root defaults.
        for key, value in (own.get("wuwa_scalars") or {}).items():
            if key not in merged_scalars:
                merged_scalars[key] = value
        for key, value in (own.get("wuwa_vectors") or {}).items():
            if key not in merged_vectors:
                merged_vectors[key] = value
        for key, value in (own.get("wuwa_textures") or {}).items():
            if value and key not in merged_textures:
                merged_textures[key] = value
        if parent_spec is not None:
            merged_switches.update(getattr(parent_spec, "switches", None) or {})
        own_switches = own.get("wuwa_switches") or {}
        merged_switches.update(own_switches)
        if not is_root_material:
            explicit_switch_names.update(
                normalize_param_name(key) for key in own_switches.keys()
            )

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
        switches=merged_switches,
    )
    spec.raw_is_masked = bool(raw_masked)
    spec.referenced_textures = list(own.get("referenced_textures") or [])
    spec.root_referenced_textures = root_refs
    spec.overrides = overrides or None
    spec.top_properties = dict(top)
    spec.explicit_switch_names = explicit_switch_names
    if is_wuwa_material_spec(spec):
        finalize_wuwa_spec(spec)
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

    props_path = _find_material_file(name + ".props.txt", search_dirs)
    json_path = _find_material_file(name + ".spmat.json", search_dirs)
    stale_fallback = None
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
            # Stale pre-v2 WuWa sidecars lack root defaults/switches; prefer
            # re-parsing the .props.txt chain whenever it exists.
            stale_wuwa_sidecar = (
                spec.master == MASTER_WUWA
                and spec.format_version < 2
                and props_path is not None
            )
            if spec.is_recognized():
                if not stale_wuwa_sidecar:
                    return spec
                stale_fallback = spec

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

    if stale_fallback is not None:
        return stale_fallback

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

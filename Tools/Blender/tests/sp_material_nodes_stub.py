import json
import os
import sys
import tempfile
import types
from pathlib import Path

# Lightweight bpy stub sufficient to exercise the SP node builder without Blender.
class FakeSocket:
    def __init__(self, name, node, is_output=False):
        self.name = name
        self.node = node
        self.is_output = is_output
        self.default_value = 0.0
        self.links = []
        self.is_linked = False
        self.drivers = {}
    def __repr__(self):
        return "FakeSocket(%s)" % self.name
    def driver_add(self, path):
        drv = types.SimpleNamespace(expression="", variables=FakeDriverVars())
        self.drivers[path] = drv
        return types.SimpleNamespace(driver=drv)
    def _set_default(self, value):
        self._default = value
    def get(self, name):
        return None

class FakeDriverVars:
    def __init__(self):
        self._items = []
    def new(self):
        v = types.SimpleNamespace(name="", type="", targets=[types.SimpleNamespace()])
        self._items.append(v)
        return v

class FakeSockets:
    def __init__(self, node, names, is_output):
        self._sockets = [FakeSocket(n, node, is_output) for n in names]
        self._keys = list(names)
    def __len__(self):
        return len(self._sockets)
    def __iter__(self):
        return iter(self._sockets)
    def _resolve(self, key):
        if isinstance(key, int):
            return self._sockets[key]
        for name, sock in zip(self._keys, self._sockets):
            if name == key:
                return sock
        return None
    def __getitem__(self, key):
        sock = self._resolve(key)
        if sock is None:
            raise KeyError(key)
        return sock
    def get(self, key, default=None):
        sock = self._resolve(key)
        return sock if sock is not None else default
    def __contains__(self, key):
        return self._resolve(key) is not None

# Socket shapes must match real bpy (Builder). For example,
# ShaderNodeSeparateColor exposes only Red/Green/Blue outputs; its Color input
# drops alpha, so roughness alpha must come from the image node's Alpha output.
NODE_SOCKETS = {
    "ShaderNodeOutputMaterial": (["Surface", "Volume", "Displacement"], []),
    "ShaderNodeBsdfPrincipled": (
        ["Base Color", "Metallic", "Roughness", "IOR", "Alpha", "Normal",
         "Emission Color", "Emission Strength", "Specular IOR Level",
         "Specular", "Anisotropic IOR Level", "Anisotropic", "Anisotropic Rotation"],
        ["BSDF"],
    ),
    "ShaderNodeTexImage": (["Vector"], ["Color", "Alpha"]),
    "ShaderNodeValue": ([], ["Value"]),
    "ShaderNodeMath": (["Value", "Value", "Value"], ["Value"]),
    "ShaderNodeMix": (["Factor", "FactorVec", "A_Float", "B_Float", "A_Vec", "B_Vec", "A_Color", "B_Color"], ["ResultFloat", "ResultVec", "ResultColor"]),
    "ShaderNodeMixRGB": (["Fac", "Color1", "Color2"], ["Color"]),
    "ShaderNodeRGBToBW": (["Color"], ["Val"]),
    "ShaderNodeSeparateColor": (["Color"], ["Red", "Green", "Blue"]),
    "ShaderNodeSeparateXYZ": (["Vector"], ["X", "Y", "Z"]),
    "ShaderNodeCombineXYZ": (["X", "Y", "Z"], ["Vector"]),
    "ShaderNodeMapping": (["Vector", "Location", "Rotation", "Scale"], ["Vector"]),
    "ShaderNodeTexCoord": ([], ["Generated", "Normal", "UV", "Object", "Camera", "Window", "Reflection"]),
    "ShaderNodeLayerWeight": (["Blend", "Normal"], ["Fresnel", "Facing"]),
    "ShaderNodeNormalMap": (["Strength", "Color"], ["Normal"]),
    "ShaderNodeTexNoise": (["Vector", "W", "Scale", "Detail", "Roughness", "Lacunarity", "Distortion"], ["Fac", "Color"]),
    "ShaderNodeVectorMath": (["Vector", "Vector", "Vector"], ["Vector", "Value"]),
    "ShaderNodeTexWhiteNoise": (["Vector", "W"], ["Value", "Color"]),
    "ShaderNodeVectorTransform": (["Vector", "Vector"], ["Vector"]),
    "ShaderNodeNewGeometry": ([], ["Position", "Normal", "Backfacing"]),
    "ShaderNodeMapRange": (["Value", "From Min", "From Max", "To Min", "To Max"], ["Result"]),
    "ShaderNodeBsdfTransparent": (["Color"], ["BSDF"]),
    "ShaderNodeEmission": (["Color", "Strength"], ["Emission"]),
    "ShaderNodeMixShader": (["Fac", "Shader", "Shader"], ["Shader"]),
}
NODE_SOCKETS["ShaderNodeSeparateRGB"] = NODE_SOCKETS["ShaderNodeSeparateColor"]
NODE_SOCKETS["ShaderNodeCombineRGB"] = (["R", "G", "B"], ["Image"])

class FakeNode:
    def __init__(self, tree, node_type, name=None):
        self.tree = tree
        self.type = node_type.replace("ShaderNode", "").upper()
        self.node_type = node_type
        self.name = name or node_type
        self.label = ""
        self.location = (0, 0)
        self.image = None
        self.operation = ""
        self.blend_type = ""
        self.data_type = "FLOAT"
        self.extension = "REPEAT"
        self.interpolation = "Linear"
        self.use_clamp = False
        ins, outs = NODE_SOCKETS.get(node_type, (["Input"], ["Output"]))
        self.inputs = FakeSockets(self, list(ins), False)
        self.outputs = FakeSockets(self, list(outs), True)
        self._node_tree = None
        self.space = "TANGENT"
        self.noise_dimensions = "3D"
        self._props = {}
    @property
    def node_tree(self):
        return self._node_tree
    @node_tree.setter
    def node_tree(self, tree):
        self._node_tree = tree
        if tree is not None and self.type == "GROUP":
            ins = tree.input_names()
            outs = tree.output_names()
            self.inputs = FakeSockets(self, ins, False)
            self.outputs = FakeSockets(self, outs, True)
    def __getitem__(self, key):
        return self._props[key]
    def __setitem__(self, key, value):
        self._props[key] = value

class FakeNodes:
    def __init__(self, tree):
        self.tree = tree
        self._nodes = []
    def clear(self):
        self._nodes.clear()
    def new(self, node_type):
        if node_type == "ShaderNodeGroup":
            node = FakeNode(self.tree, node_type)
            ins, outs = NODE_SOCKETS["ShaderNodeTexImage"]
            node.inputs = FakeSockets(node, [], False)
            node.outputs = FakeSockets(node, [], True)
        elif node_type == "NodeGroupInput":
            node = FakeNode(self.tree, node_type)
            ins, outs = [], self.tree.input_names()
            node.inputs = FakeSockets(node, ins, False)
            node.outputs = FakeSockets(node, outs, True)
        elif node_type == "NodeGroupOutput":
            node = FakeNode(self.tree, node_type)
            ins, outs = self.tree.output_names(), []
            node.inputs = FakeSockets(node, ins, False)
            node.outputs = FakeSockets(node, outs, True)
        else:
            node = FakeNode(self.tree, node_type)
        self._nodes.append(node)
        return node
    def __iter__(self):
        return iter(self._nodes)
    def __len__(self):
        return len(self._nodes)
    def __getitem__(self, key):
        if isinstance(key, int):
            return self._nodes[key]
        for n in self._nodes:
            if n.name == key:
                return n
        raise KeyError(key)

class FakeLink:
    def __init__(self, from_socket, to_socket):
        self.from_socket = from_socket
        self.to_socket = to_socket
        self.from_node = from_socket.node
        self.to_node = to_socket.node

class FakeLinks:
    def __init__(self, tree):
        self._tree = tree
        self._links = []
    def new(self, from_socket, to_socket):
        link = FakeLink(from_socket, to_socket)
        self._links.append(link)
        to_socket.links.append(link)
        to_socket.is_linked = True
        try:
            from_socket.links.append(link)
        except Exception:
            pass
        return link
    def remove(self, link):
        if link in self._links:
            self._links.remove(link)
        if link.to_socket and link in link.to_socket.links:
            link.to_socket.links.remove(link)
        link.to_socket.is_linked = bool(link.to_socket.links)

class FakeInterface:
    def __init__(self, tree):
        self.tree = tree
        self._inputs = []
        self._outputs = []
    def new_socket(self, name, in_out="INPUT", socket_type="NodeSocketFloat"):
        item = types.SimpleNamespace(name=name, default_value=0.0)
        if in_out == "INPUT":
            self._inputs.append(item)
        else:
            self._outputs.append(item)
        return item

class FakeNodeTree:
    def __init__(self, name, tree_type="ShaderNodeTree"):
        self.name = name
        self.bl_idname = tree_type
        self.nodes = FakeNodes(self)
        self.links = FakeLinks(self)
        self.interface = FakeInterface(self)
        self._legacy_inputs = []
        self._legacy_outputs = []
    def input_names(self):
        if hasattr(self, "interface"):
            return [x.name for x in self.interface._inputs]
        return [x.name for x in self._legacy_inputs]
    def output_names(self):
        if hasattr(self, "interface"):
            return [x.name for x in self.interface._outputs]
        return [x.name for x in self._legacy_outputs]

class FakeImages:
    def __init__(self):
        self._images = []
    def load(self, path, check_existing=True):
        img = types.SimpleNamespace(filepath=path, colorspace_settings=types.SimpleNamespace(name="sRGB"), alpha_mode="")
        self._images.append(img)
        return img

class FakeNodeGroups:
    def __init__(self):
        self._groups = {}
    def new(self, name, tree_type):
        ng = FakeNodeTree(name, tree_type)
        self._groups[name] = ng
        return ng
    def __contains__(self, name):
        return name in self._groups
    def __getitem__(self, name):
        return self._groups[name]
    def get(self, name, default=None):
        return self._groups.get(name, default)

class FakeMesh:
    def __init__(self, name="Mesh", version=0, verts=None):
        self.name = name
        self.version = version
        self.verts = list(verts or [])
        self.polygons = [types.SimpleNamespace(material_index=0)]
        self.materials = []
        self.uv_layers = []
    def copy(self):
        new = FakeMesh(self.name, self.version, list(self.verts))
        new.polygons = [
            types.SimpleNamespace(material_index=p.material_index) for p in self.polygons
        ]
        new.materials = list(self.materials)
        return new

class FakeModifier:
    def __init__(self, name, mod_type):
        self.name = name
        self.type = mod_type

class FakeModifiers(list):
    def __init__(self, owner=None):
        super().__init__()
        self.owner = owner
    def new(self, name="", type="ARMATURE"):
        mod = FakeModifier(name, type)
        self.append(mod)
        return mod
    def remove(self, mod):
        try:
            list.remove(self, mod)
        except ValueError:
            pass
    def clear(self):
        list.clear(self)
    def move(self, from_index, to_index):
        mod = self.pop(from_index)
        self.insert(to_index, mod)

class FakeCollectionObjects(list):
    def __init__(self, owner):
        super().__init__()
        self.owner = owner
    def link(self, obj):
        if obj not in self:
            list.append(self, obj)
        if self.owner not in obj.users_collection:
            obj.users_collection.append(self.owner)
    def unlink(self, obj):
        if obj in self:
            list.remove(self, obj)
        if self.owner in obj.users_collection:
            obj.users_collection.remove(self.owner)
    def __contains__(self, item):
        if isinstance(item, str):
            return any(getattr(o, "name", None) == item for o in self)
        return list.__contains__(self, item)

class FakeCollection:
    def __init__(self, name):
        self.name = name
        self.objects = FakeCollectionObjects(self)

class FakeVertexGroup:
    def __init__(self, name):
        self.name = name

class FakeVertexGroups(list):
    def new(self, name=""):
        group = FakeVertexGroup(name)
        self.append(group)
        return group
    def remove(self, group):
        try:
            list.remove(self, group)
        except ValueError:
            pass
    def clear(self):
        list.clear(self)

class FakeObject(dict):
    def __init__(self, name, data=None):
        super().__init__()
        self.name = name
        self.type = "MESH"
        self.data = data if data is not None else FakeMesh(name + "_Mesh")
        self.modifiers = FakeModifiers(self)
        self.vertex_groups = FakeVertexGroups()
        self.parent = None
        self.parent_type = "OBJECT"
        self.parent_bone = ""
        self.matrix_parent_inverse = [[1.0, 0.0], [0.0, 1.0]]
        self.matrix_world = [[1.0, 0.0], [0.0, 1.0]]
        self.users_collection = []
        self.use_nodes = False
        self.visible_shadow = True
        self.visible_diffuse = True
        self.visible_glossy = True
        self.visible_transmission = True
        self.visible_volume_scatter = True
    def __bool__(self):
        return True
    @property
    def material_slots(self):
        mats = getattr(self.data, "materials", [])
        return [types.SimpleNamespace(material=m, link="DATA") for m in mats]
    def copy(self):
        new = FakeObject(self.name, self.data)
        new.type = self.type
        new.parent = self.parent
        new.parent_type = self.parent_type
        new.parent_bone = self.parent_bone
        new.matrix_parent_inverse = [list(row) for row in self.matrix_parent_inverse]
        new.matrix_world = [list(row) for row in self.matrix_world]
        new.modifiers = FakeModifiers(new)
        for mod in self.modifiers:
            copied = new.modifiers.new(mod.name, mod.type)
            for key, value in vars(mod).items():
                if key in ("name", "type"):
                    continue
                setattr(copied, key, value)
        new.vertex_groups = FakeVertexGroups()
        for vg in self.vertex_groups:
            new.vertex_groups.new(vg.name)
        for key, value in dict(self).items():
            new[key] = value
        bpy.data.objects.append(new)
        return new

class FakeObjects(list):
    def get(self, name, default=None):
        for obj in self:
            if getattr(obj, "name", None) == name:
                return obj
        return default

class FakeMaterials(list):
    def get(self, name, default=None):
        for mat in self:
            if getattr(mat, "name", None) == name:
                return mat
        return default
    def new(self, name):
        mat = FakeMaterial(name)
        self.append(mat)
        return mat

class FakeData:
    def __init__(self):
        self.images = FakeImages()
        self.node_groups = FakeNodeGroups()
        self.objects = FakeObjects()
        self.materials = FakeMaterials()

class FakeTypes:
    pass

for tname in list(NODE_SOCKETS.keys()) + ["NodeGroupInput", "NodeGroupOutput", "ShaderNodeGroup"]:
    setattr(FakeTypes, tname, type(tname, (), {}))

bpy = types.ModuleType("bpy")
bpy.types = FakeTypes
bpy.data = FakeData()
bpy.context = types.SimpleNamespace(scene=types.SimpleNamespace(frame_current=1))
sys.modules["bpy"] = bpy

repo = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(repo / "Tools" / "Blender" / "io_import_scene_ueviewer"))
import sp_material_spec as sp
import sp_material_nodes as spn
import wuwa_material_nodes as wn
import material_builder as mb


class FakeMaterial(dict):
    def __init__(self, name):
        super().__init__()
        self.name = name
        self.use_nodes = False
        self.node_tree = FakeNodeTree(name)
        self.blend_method = "OPAQUE"
        self.shadow_method = "OPAQUE"
        self.surface_render_method = "DITHERED"
        self.alpha_threshold = 0.5
        self.use_backface_culling = False
        self.use_transparent_shadow = False

    def __bool__(self):
        return True


class Options:
    invert_normal_y = True
    reconstruct_normal_z = True
    specular_scale = 0.25
    roughness_offset = 0.0
    emissive_multiplier = 1.0
    blend_method = "CLIP"
    workflow = "AUTO"


def _allowed_simple_types():
    return {"OUTPUTMATERIAL", "BSDFPRINCIPLED", "TEXIMAGE", "NORMALMAP", "GROUP", "MATH"}


def _assert_simple_material(mat, label):
    nodes = list(mat.node_tree.nodes)
    types = {n.type for n in nodes}
    disallowed = types - _allowed_simple_types()
    assert not disallowed, f"{label}: unexpected node types {disallowed}"
    bsdf = next(n for n in nodes if n.type == "BSDFPRINCIPLED")
    for sock_name in ("Roughness", "Metallic", "Specular IOR Level", "Specular",
                      "Anisotropic IOR Level", "Anisotropic", "Anisotropic Rotation"):
        sock = bsdf.inputs.get(sock_name)
        if sock is not None:
            assert not sock.is_linked, f"{label}: {sock_name} must not be linked"
    emis_sock = bsdf.inputs.get("Emission Color")
    if emis_sock is not None:
        assert not emis_sock.is_linked, f"{label}: emission color must not be linked"
        assert tuple(emis_sock.default_value[:3]) == (0.0, 0.0, 0.0), f"{label}: emission color not black"
    emis_strength = bsdf.inputs.get("Emission Strength")
    if emis_strength is not None:
        assert not emis_strength.is_linked, f"{label}: emission strength must not be linked"
        assert float(emis_strength.default_value) == 0.0, f"{label}: emission strength must be 0"
    for node in nodes:
        lname = node.name.lower()
        for forbidden in ("fire", "glitter", "reactor", "fresnel", "wet", "rain", "drip",
                          "matcap", "face", "hair", "crown", "tuning", "time", "mra",
                          "jitter", "toon", "aniso", "eye"):
            assert forbidden not in lname, f"{label}: forbidden node {node.name}"
        if node.type == "TEXIMAGE":
            assert node.name in ("SP_Tex_base_map", "SP_Tex_normal_map") or len(nodes) <= 10
    return bsdf


with tempfile.TemporaryDirectory() as td:
    names = ["T_Base_D", "T_Normal_N", "T_MRA", "T_LB", "T_Aniso", "T_Wet", "T_Drips", "T_Rain",
             "T_Fire", "T_Distort", "T_GlitterMask", "T_Glitter", "T_Grad", "T_HairMask",
             "T_Crown", "T_Jitter", "T_HairShadow", "T_FaceLine", "T_Matcap", "T_Opacity_O"]
    for n in names:
        Path(td, n + ".png").write_bytes(b"png")
    spec = sp.SPMaterialSpec(
        name="MI_All", master="character_pbr", blend_mode="masked", two_sided=True,
        is_masked=True, opacity_mask_clip=0.4,
        textures={
            "basemap": "T_Base_D", "normalmap": "T_Normal_N", "mra map": "T_MRA",
            "lighting blend mask": "T_LB", "anisotropy mask": "T_Aniso",
            "wet mask": "T_Wet", "drips tex": "T_Drips", "?mobile?rain drop tex": "T_Rain",
            "emissive fire mask": "T_Fire", "distortion map": "T_Distort",
            "glitter mask": "T_GlitterMask", "glitter texture": "T_Glitter",
            "m_gradient": "T_Grad", "hair mask": "T_HairMask", "crown light": "T_Crown",
            "jitter map": "T_Jitter", "hair shadow noise": "T_HairShadow",
            "face line": "T_FaceLine", "matcap": "T_Matcap",
        },
        roles={
            "base_map": "T_Base_D", "normal_map": "T_Normal_N", "mra_map": "T_MRA",
            "lighting_blend_mask": "T_LB", "anisotropy_mask": "T_Aniso",
            "wet_mask": "T_Wet", "drips_tex": "T_Drips", "rain_drop": "T_Rain",
            "emissive_fire_mask": "T_Fire", "distortion_map": "T_Distort",
            "glitter_mask": "T_GlitterMask", "glitter_texture": "T_Glitter",
            "hair_gradient": "T_Grad", "hair_mask": "T_HairMask", "crown_light": "T_Crown",
            "jitter_normal": "T_Jitter", "hair_shadow_noise": "T_HairShadow",
            "face_line": "T_FaceLine", "matcap": "T_Matcap",
        },
        scalars={"Roughness": 0.6, "Wet Roughness": 0.4, "Fire Strength in Light": 3.0,
                 "Fire Strength in Shade": 2.0, "Glitter Strength": 5.0,
                 "Glitter Highlight Strength": 10.0, "OpacityStrength": 1.2},
        vectors={
            "Color Offset in Light": (0.6, 0.8, 0.8, 1),
            "Color Offset in Shade": (0.2, 0.7, 1, 1),
            "Drips Tilling&Offset": (10, 8, 0.25, 0.5),
            "Drop Tilling&Offset": (150, 120, 0.3, 0.75),
            "Glitter1 Tilling&Offset": (150, 150, 0.4, 0.8),
            "Fresnel In Light Color": (1.0, 0.5, 0.2, 1.0),
            "Fresnel In Shade Color": (0.1, 0.2, 0.4, 1.0),
        },
        ancestors=["M_CharacterPBR", "MI_All"],
    )
    mat = FakeMaterial("MI_All")
    options = Options()
    ok = spn.build_silverpalace_material(mat, spec, [td], options)
    assert ok, "build failed"
    node_names = {n.name for n in mat.node_tree.nodes}
    assert "SP_FresnelRim" not in node_names
    for expected in ("SP_Output", "SP_Principled", "SP_Tex_base_map", "SP_Tex_normal_map",
                     "SP_NormalConverter", "SP_NormalMap", "SP_OpacityStrength", "SP_AlphaClip"):
        assert expected in node_names, "missing node " + expected
    assert mat["ueviewer_sp_material"] == 1
    assert mat["ueviewer_sp_master"] == "character_pbr"
    assert mat.use_backface_culling is False
    assert mat.blend_method == "CLIP"
    assert mat["ueviewer_sp_has_alpha"] is True
    bsdf = _assert_simple_material(mat, "MI_All")
    assert bsdf.inputs["Base Color"].is_linked
    assert bsdf.inputs["Normal"].is_linked
    assert bsdf.inputs["Alpha"].is_linked
    image_nodes = [n for n in mat.node_tree.nodes if n.type == "TEXIMAGE"]
    assert {n.name for n in image_nodes} == {"SP_Tex_base_map", "SP_Tex_normal_map"}
    # Live tuning must only update normal converter and blend mode; no emission.
    node_count_before = len(mat.node_tree.nodes)
    options.invert_normal_y = False
    options.reconstruct_normal_z = False
    options.blend_method = "HASHED"
    assert spn.update_sp_material_tuning(mat, options)
    assert len(mat.node_tree.nodes) == node_count_before
    assert mat.blend_method == "HASHED"
    _assert_simple_material(mat, "MI_All updated")

    # Material_builder dispatch through JSON sidecar also creates simple graph.
    with open(Path(td) / "MI_Dispatch.spmat.json", "w", encoding="utf-8") as f:
        json.dump({
            "formatVersion": 1, "name": "MI_Dispatch", "master": "skin",
            "blendMode": "masked", "twoSided": False, "isMasked": True,
            "opacityMaskClipValue": 0.333, "ancestors": ["M_Skin", "MI_Dispatch"],
            "textures": {"basemap": "T_Base_D", "skin mask": "T_MRA"},
            "roles": {"base_map": "T_Base_D", "mra_map": "T_MRA"},
            "scalars": {}, "vectors": {},
        }, f)
    mat2 = FakeMaterial("MI_Dispatch")
    obj = types.SimpleNamespace(type="MESH", material_slots=[types.SimpleNamespace(material=mat2)])
    count = mb.setup_material_for_object(obj, [td], options)
    assert count == 1
    assert mat2["ueviewer_sp_material"] == 1
    assert mat2["ueviewer_sp_master"] == "skin"
    bsdf2 = _assert_simple_material(mat2, "MI_Dispatch")
    assert bsdf2.inputs["Base Color"].is_linked
    assert bsdf2.inputs["Alpha"].is_linked
    assert mb.update_material_shader_params(mat2, options)
    _assert_simple_material(mat2, "MI_Dispatch updated")

    # HairFire fallback + translucent: no fire/emission graph.
    options.blend_method = "CLIP"
    mat3 = FakeMaterial("MI_Fire")
    spec_fire = sp.SPMaterialSpec(name="MI_Fire", master="hair_fire", blend_mode="translucent", two_sided=True, textures={}, roles={},
                                  scalars={"Fire": 0.03, "Fire_Emissive": 1.0, "OpacityStrength": 1.2},
                                  vectors={"GradientTopColor": (5, 3.4, 0.05, 1), "GradientBottomColor": (2, 0.4, 0, 1)}, ancestors=["M_HairFire"])
    assert spn.build_silverpalace_material(mat3, spec_fire, [td], options)
    assert mat3["ueviewer_sp_master"] == "hair_fire"
    assert mat3.blend_method == "BLEND"
    _assert_simple_material(mat3, "MI_Fire")
    assert not any(n.type == "TEXIMAGE" for n in mat3.node_tree.nodes)

    # Opaque Eye material must not be forced into an alpha path.
    mat_eye = FakeMaterial("MI_EyeOpaque")
    spec_eye = sp.SPMaterialSpec(name="MI_EyeOpaque", master="eye", blend_mode="opaque", is_masked=False,
                                 textures={}, roles={}, scalars={}, vectors={}, ancestors=["M_Eye"])
    assert spn.build_silverpalace_material(mat_eye, spec_eye, [td], options)
    assert mat_eye.blend_method == "OPAQUE", mat_eye.blend_method
    assert not mat_eye.get("ueviewer_sp_has_alpha", False)
    bsdf_eye = _assert_simple_material(mat_eye, "MI_EyeOpaque")
    assert not bsdf_eye.inputs.get("Alpha").is_linked

    # GeneralReactor / FlowLight must not add emissive reactor nodes.
    mat_reactor = FakeMaterial("MI_Reactor")
    spec_reactor = sp.SPMaterialSpec(
        name="MI_Reactor", master="reactor", blend_mode="masked", is_masked=True,
        textures={"Central Tex": "T_Grad", "Refraction Map": "T_Normal_N",
                  "FlowLight_ColorTex": "T_Fire", "FlowLight_Mask": "T_LB"},
        roles={"reactor_central_tex": "T_Grad", "reactor_refraction_map": "T_Normal_N",
               "reactor_flow_color": "T_Fire", "reactor_flow_mask": "T_LB"},
        scalars={"Central Tex Total Intensity": 3.0, "Refraction Strength": 1.0},
        vectors={"Center Color Tint": (0.37, 0.33, 1.0, 1.0),
                 "Edge Color Tint": (0.0, 0.0, 0.0, 1.0),
                 "Central Tex Tilling and Offset": (0.0, 0.0, 0.5, 0.5)},
        ancestors=["M_NewReactor", "MIT_GeneralReactor_FlowLight", "MI_Reactor"],
    )
    assert spn.build_silverpalace_material(mat_reactor, spec_reactor, [td], options)
    reactor_nodes = {n.name for n in mat_reactor.node_tree.nodes}
    assert "SP_ReactorGlow" not in reactor_nodes
    assert not any("reactor" in n.lower() for n in reactor_nodes)
    assert not any("fire" in n.lower() for n in reactor_nodes)
    assert mat_reactor["ueviewer_sp_master"] == "reactor"
    _assert_simple_material(mat_reactor, "MI_Reactor")

    # Legacy/generic path: base texture, normal map, opacity only; no emission/roughness graph.
    mat_generic = FakeMaterial("MI_Generic")
    info = mb.MaterialInfo("MI_Generic")
    info.diffuse = "T_Base_D"
    info.normal = "T_Normal_N"
    info.opacity = "T_Opacity_O"
    info.emissive = "T_Fire"
    info.emissive_color = (1.0, 0.2, 0.1, 1.0)
    info.specular = "T_GlitterMask"
    info.spec_power = "T_MRA"
    info.mask = "T_LB"
    info.pbr_material = True
    mb.build_shader_tree(mat_generic, info, [td], options)
    bsdf_gen = _assert_simple_material(mat_generic, "MI_Generic")
    assert bsdf_gen.inputs["Base Color"].is_linked
    assert bsdf_gen.inputs["Normal"].is_linked
    assert bsdf_gen.inputs["Alpha"].is_linked
    gen_nodes = {n.name for n in mat_generic.node_tree.nodes}
    assert not any("emission" in n.lower() or "fire" in n.lower() for n in gen_nodes)
    assert mat_generic.blend_method == "CLIP"
    feature_names = (
        "enable_emission", "enable_pbr_maps", "enable_toon_fresnel",
        "enable_wet_rain", "enable_fire_glitter", "enable_matcap", "enable_reactor",
    )
    def reset_features():
        for fname in feature_names:
            setattr(options, fname, False)
    def build_with_features(**features):
        reset_features()
        for fname, value in features.items():
            setattr(options, fname, bool(value))
        m = FakeMaterial("MI_Feature_" + "_".join(k for k, v in features.items() if v))
        assert spn.build_silverpalace_material(m, spec, [td], options)
        return m, {n.name for n in m.node_tree.nodes}, next(
            n for n in m.node_tree.nodes if n.type == "BSDFPRINCIPLED"
        )

    # PBR maps toggle.
    m_pbr, names_pbr, bsdf_pbr = build_with_features(enable_pbr_maps=True)
    for expected in ("SP_Tuning", "SP_MRASeparate", "SP_RoughnessAdd", "SP_AmbientOcclusion"):
        assert expected in names_pbr, "pbr toggle missing " + expected
    for forbidden in ("SP_FresnelLayer", "SP_WetMaskBW", "SP_FireMapping", "SP_GlitterMapping",
                      "SP_MatcapMix", "SP_ReactorGlow"):
        assert forbidden not in names_pbr, "pbr toggle unexpectedly has " + forbidden
    assert bsdf_pbr.inputs["Roughness"].is_linked
    assert bsdf_pbr.inputs["Metallic"].is_linked
    assert not bsdf_pbr.inputs["Emission Color"].is_linked

    # Wet/rain toggle (must work without PBR maps).
    m_wet, names_wet, bsdf_wet = build_with_features(enable_wet_rain=True)
    for expected in ("SP_TexCoord", "SP_Time", "SP_WetMaskBW", "SP_DripsMapping", "SP_RainMapping"):
        assert expected in names_wet, "wet toggle missing " + expected
    assert not any(n.startswith("SP_MRASeparate") for n in names_wet)
    assert not bsdf_wet.inputs["Roughness"].is_linked
    assert not bsdf_wet.inputs["Emission Color"].is_linked

    # Toon/Fresnel toggle; emission glow only when emission toggle also enabled.
    m_toon, names_toon, bsdf_toon = build_with_features(enable_toon_fresnel=True)
    for expected in ("SP_FresnelLayer", "SP_ToonBase", "SP_FaceLineBW", "SP_HairGradientBW"):
        assert expected in names_toon, "toon toggle missing " + expected
    assert "SP_FresnelRim" not in names_toon
    assert "SP_CrownLightEmission" not in names_toon
    assert not bsdf_toon.inputs["Emission Color"].is_linked
    m_toon_emit, names_toon_emit, bsdf_toon_emit = build_with_features(
        enable_toon_fresnel=True, enable_emission=True
    )
    assert "SP_FresnelRim" in names_toon_emit
    assert "SP_CrownLightEmission" in names_toon_emit
    assert bsdf_toon_emit.inputs["Emission Color"].is_linked
    assert bsdf_toon_emit.inputs["Emission Strength"].is_linked

    # Fire / Glitter toggle.
    m_fire, names_fire, bsdf_fire = build_with_features(enable_fire_glitter=True)
    for expected in ("SP_TexCoord", "SP_Time", "SP_FireMapping", "SP_FireEmission",
                     "SP_GlitterMapping", "SP_GlitterEmission"):
        assert expected in names_fire, "fire/glitter toggle missing " + expected
    assert bsdf_fire.inputs["Emission Color"].is_linked
    assert not any(n.startswith("SP_MRASeparate") for n in names_fire)

    # Matcap toggle.
    m_matcap, names_matcap, bsdf_matcap = build_with_features(enable_matcap=True)
    assert "SP_MatcapMix" in names_matcap
    assert not any(n.startswith("SP_MRASeparate") for n in names_matcap)
    assert not bsdf_matcap.inputs["Emission Color"].is_linked

    # Reactor toggle (independent of other feature toggles).
    mat_reactor_on = FakeMaterial("MI_ReactorOn")
    reset_features()
    options.enable_reactor = True
    assert spn.build_silverpalace_material(mat_reactor_on, spec_reactor, [td], options)
    reactor_on_nodes = {n.name for n in mat_reactor_on.node_tree.nodes}
    for expected in ("SP_ReactorTint", "SP_ReactorCentralGlow", "SP_ReactorFlowTint", "SP_ReactorGlow"):
        assert expected in reactor_on_nodes, "reactor toggle missing " + expected
    bsdf_reactor = next(n for n in mat_reactor_on.node_tree.nodes if n.type == "BSDFPRINCIPLED")
    assert bsdf_reactor.inputs["Emission Color"].is_linked

    # Generic builder feature toggles: emission and PBR maps.
    reset_features()
    options.enable_emission = True
    mat_em = FakeMaterial("MI_GenericEmission")
    mb.build_shader_tree(mat_em, info, [td], options)
    bsdf_em = next(n for n in mat_em.node_tree.nodes if n.type == "BSDFPRINCIPLED")
    assert bsdf_em.inputs["Emission Color"].is_linked
    assert float(bsdf_em.inputs["Emission Strength"].default_value) > 0.0
    assert not bsdf_em.inputs["Roughness"].is_linked
    reset_features()
    options.enable_pbr_maps = True
    mat_pbr = FakeMaterial("MI_GenericPBR")
    mb.build_shader_tree(mat_pbr, info, [td], options)
    bsdf_pbr_generic = next(n for n in mat_pbr.node_tree.nodes if n.type == "BSDFPRINCIPLED")
    assert bsdf_pbr_generic.inputs["Roughness"].is_linked
    assert bsdf_pbr_generic.inputs["Metallic"].is_linked
    assert not bsdf_pbr_generic.inputs["Emission Color"].is_linked
    assert float(bsdf_pbr_generic.inputs["Emission Strength"].default_value) == 0.0
    reset_features()

with tempfile.TemporaryDirectory() as wd:
    for tex_name in ("T_Body_D", "T_Body_N", "T_Ramp", "T_RGID", "T_FTM", "T_MC",
                     "T_Hair_HM", "T_Hair_HN", "T_Face_SDF", "T_Eye_EM", "T_Eye_EG",
                     "T_Effect_D", "T_Effect_FX", "T_Effect_Dissolve"):
        Path(wd, tex_name + ".png").write_bytes(b"png")
    body_json = {
        "formatVersion": 2,
        "name": "MI_WuWaBody",
        "master": "wuwa",
        "blendMode": "masked",
        "twoSided": True,
        "isMasked": True,
        "opacityMaskClipValue": 0.333,
        "wuwaFamily": "body",
        "ancestors": ["M_CharV2_Com", "MI_WuWaBody"],
        "textures": {
            "MainTex": "T_Body_D",
            "Normal_Roughness_Metallic": "T_Body_N",
            "TypeMask": "T_FTM",
            "RegionIDTex": "T_RGID",
            "Ramp": "T_Ramp",
            "MatCapTex": "T_MC",
        },
        "roles": {
            "base_map": "T_Body_D", "normal_map": "T_Body_N",
            "type_mask": "T_FTM", "region_id": "T_RGID",
            "ramp": "T_Ramp", "matcap": "T_MC",
        },
        "scalars": {"PBRRateIntensity": 0.5},
        "vectors": {},
        "switches": {},
    }
    with open(Path(wd) / "MI_WuWaBody.spmat.json", "w", encoding="utf-8") as f:
        json.dump(body_json, f)
    wuwa_options = Options()
    wuwa_options.invert_normal_y = True
    wuwa_options.blend_method = "CLIP"
    # WuWa full game-style graph assertions: enable the optional feature groups.
    wuwa_options.enable_emission = True
    wuwa_options.enable_pbr_maps = True
    wuwa_options.enable_toon_fresnel = True
    wuwa_options.enable_matcap = True
    mat_wuwa = FakeMaterial("MI_WuWaBody")
    obj_wuwa = types.SimpleNamespace(type="MESH", material_slots=[types.SimpleNamespace(material=mat_wuwa)])
    count_wuwa = mb.setup_material_for_object(obj_wuwa, [wd], wuwa_options)
    assert count_wuwa == 1, count_wuwa
    assert mat_wuwa["ueviewer_wuwa_material"] == 1
    assert mat_wuwa["ueviewer_wuwa_family"] == "body"
    assert mat_wuwa["ueviewer_wuwa_has_alpha"] is False
    wuwa_nodes = {n.name: n for n in mat_wuwa.node_tree.nodes}
    for expected in ("WUWA_Output", "WUWA_Principled", "WUWA_Tex_base", "WUWA_Tex_normal",
                     "WUWA_NormalReconstruct", "WUWA_PbrSeparate"):
        assert expected in wuwa_nodes, "missing WuWa node " + expected
    bsdf_wuwa = wuwa_nodes["WUWA_Principled"]
    assert bsdf_wuwa.inputs["Metallic"].is_linked
    assert bsdf_wuwa.inputs["Roughness"].is_linked
    for expected in ("WUWA_RampSample", "WUWA_RampMix", "WUWA_MatcapSample",
                     "WUWA_MatcapMix", "WUWA_LightDirection", "WUWA_LightDot",
                     "WUWA_NdotL01", "WUWA_Tex_ramp", "WUWA_Tex_region_id",
                     "WUWA_Tex_type_mask", "WUWA_Tex_matcap"):
        assert expected in wuwa_nodes, "missing WuWa body feature node " + expected
    assert wuwa_nodes["WUWA_Tex_ramp"].image.colorspace_settings.name == "sRGB"
    assert wuwa_nodes["WUWA_Tex_region_id"].image.colorspace_settings.name == "Non-Color"
    assert wuwa_nodes["WUWA_Tex_type_mask"].image.colorspace_settings.name == "Non-Color"
    assert wuwa_nodes["WUWA_Tex_matcap"].image.colorspace_settings.name == "sRGB"
    light_node = wuwa_nodes["WUWA_LightDirection"]
    assert light_node.node_tree is not None
    assert light_node.node_tree.name == "UEViewer_WuWa_LightDirection"
    assert "Direction" in light_node.inputs
    assert "Direction" in light_node.outputs
    expected_light = (0.57922797, 0.57922797, 0.57357644)
    assert wn.DEFAULT_LIGHT_DIRECTION == expected_light, wn.DEFAULT_LIGHT_DIRECTION
    assert tuple(round(float(v), 8) for v in light_node.inputs["Direction"].default_value) == expected_light
    assert tuple(round(float(v), 8) for v in light_node.node_tree.interface._inputs[0].default_value) == expected_light
    assert len(light_node.node_tree.links._links) == 1
    assert light_node.node_tree.links._links[0].from_node.node_type == "NodeGroupInput"
    assert light_node.node_tree.links._links[0].to_node.node_type == "NodeGroupOutput"
    dot_node = wuwa_nodes["WUWA_LightDot"]
    assert dot_node.operation == "DOT_PRODUCT"
    assert any(link.from_node is light_node for link in dot_node.inputs[1].links)
    normal_map_node = wuwa_nodes["WUWA_NormalMap"]
    assert dot_node.inputs[0].links[0].from_node is normal_map_node, \
        "ndotl must use post-normal-map world normal"
    assert dot_node.inputs[0].links[0].from_socket is normal_map_node.outputs["Normal"]
    assert "WUWA_WorldNormal" not in wuwa_nodes
    assert bsdf_wuwa.inputs["Base Color"].is_linked
    assert bsdf_wuwa.inputs["Base Color"].links[0].from_node.name == "WUWA_MatcapMix"
    matcap_xform = wuwa_nodes["WUWA_MatcapViewNormal"]
    assert matcap_xform.inputs[0].links[0].from_node is normal_map_node, \
        "matcap normal must come from post-normal-map normal"
    assert matcap_xform.inputs[0].links[0].from_socket is normal_map_node.outputs["Normal"]
    assert "WUWA_MatcapNormalWorld" not in wuwa_nodes
    assert wuwa_nodes["WUWA_Output"].inputs["Surface"].is_linked
    assert bsdf_wuwa.inputs["Normal"].is_linked
    assert not bsdf_wuwa.inputs["Alpha"].is_linked
    assert not bsdf_wuwa.inputs["Emission Color"].is_linked
    assert not wuwa_nodes.get("WUWA_AlphaClip")
    assert mat_wuwa.blend_method == "OPAQUE", mat_wuwa.blend_method
    assert mat_wuwa.surface_render_method == "DITHERED"
    assert mat_wuwa.use_backface_culling is False
    base_image = wuwa_nodes["WUWA_Tex_base"].image
    normal_image = wuwa_nodes["WUWA_Tex_normal"].image
    assert base_image.colorspace_settings.name == "sRGB"
    assert normal_image.colorspace_settings.name == "Non-Color"
    assert base_image.alpha_mode == "CHANNEL_PACKED"
    assert normal_image.alpha_mode == "CHANNEL_PACKED"
    sep_wuwa = wuwa_nodes["WUWA_PbrSeparate"]
    assert list(sep_wuwa.outputs._keys) == ["Red", "Green", "Blue"], list(sep_wuwa.outputs._keys)
    b_sock = sep_wuwa.outputs["Blue"] if "Blue" in sep_wuwa.outputs else sep_wuwa.outputs["B"]
    a_sock = wuwa_nodes["WUWA_Tex_normal"].outputs["Alpha"]
    reconstruct = wuwa_nodes["WUWA_NormalReconstruct"]
    assert not any(link.from_socket is b_sock for link in reconstruct.inputs["Z"].links), \
        "normal B channel must not feed reconstructed Z"
    metal_link = bsdf_wuwa.inputs["Metallic"].links[0]
    assert metal_link.from_node.name == "WUWA_PBRRateIntensity"
    assert metal_link.from_node.operation == "MULTIPLY"
    assert bool(metal_link.from_node.use_clamp) is True
    assert metal_link.from_socket is metal_link.from_node.outputs[0]
    assert metal_link.from_node.inputs[0].links[0].from_socket is b_sock
    assert abs(float(metal_link.from_node.inputs[1].default_value) - 0.5) < 1e-6
    rough_max = bsdf_wuwa.inputs["Roughness"].links[0].from_node
    assert rough_max.name == "WUWA_RoughnessClampMax"
    assert rough_max.operation == "MINIMUM"
    assert abs(float(rough_max.inputs[1].default_value) - 1.0) < 1e-6
    rough_min = rough_max.inputs[0].links[0].from_node
    assert rough_min.name == "WUWA_RoughnessClampMin"
    assert rough_min.operation == "MAXIMUM"
    assert abs(float(rough_min.inputs[1].default_value) - 0.05) < 1e-6
    assert rough_min.inputs[0].links[0].from_socket is a_sock
    count_before_tuning = len(mat_wuwa.node_tree.nodes)
    assert mb.update_material_shader_params(mat_wuwa, wuwa_options)
    assert len(mat_wuwa.node_tree.nodes) == count_before_tuning
    assert all(name in {n.name for n in mat_wuwa.node_tree.nodes} for name in
               ("WUWA_Output", "WUWA_Principled", "WUWA_Tex_base", "WUWA_Tex_normal",
                "WUWA_NormalReconstruct", "WUWA_PbrSeparate"))
    assert bsdf_wuwa.inputs["Base Color"].is_linked
    assert not bsdf_wuwa.inputs["Alpha"].is_linked

    # Optional feature checkboxes rebuild WuWa graphs just like Silver Palace.
    minimal_options = Options()
    minimal_options.invert_normal_y = True
    minimal_options.blend_method = "CLIP"
    mat_min = FakeMaterial("MI_WuWaBody")
    assert mb.setup_material(mat_min, [wd], minimal_options)
    min_nodes = {n.name: n for n in mat_min.node_tree.nodes}
    min_bsdf = min_nodes["WUWA_Principled"]
    assert min_bsdf.inputs["Base Color"].is_linked
    assert min_bsdf.inputs["Normal"].is_linked
    assert not min_bsdf.inputs["Metallic"].is_linked
    assert not min_bsdf.inputs["Roughness"].is_linked
    for absent in ("WUWA_RampMix", "WUWA_MatcapMix", "WUWA_HairHighlight", "WUWA_FaceShadow"):
        assert absent not in min_nodes, "minimal WuWa graph unexpectedly has " + absent
    minimal_options.enable_pbr_maps = True
    assert mb.setup_material(mat_min, [wd], minimal_options)
    min_nodes = {n.name: n for n in mat_min.node_tree.nodes}
    min_bsdf = min_nodes["WUWA_Principled"]
    assert min_bsdf.inputs["Metallic"].is_linked
    assert min_bsdf.inputs["Roughness"].is_linked
    assert "WUWA_RampMix" not in min_nodes and "WUWA_MatcapMix" not in min_nodes
    minimal_options.enable_toon_fresnel = True
    assert mb.setup_material(mat_min, [wd], minimal_options)
    min_nodes = {n.name: n for n in mat_min.node_tree.nodes}
    assert "WUWA_RampMix" in min_nodes and "WUWA_LightDirection" in min_nodes
    assert "WUWA_MatcapMix" not in min_nodes
    minimal_options.enable_matcap = True
    assert mb.setup_material(mat_min, [wd], minimal_options)
    min_nodes = {n.name: n for n in mat_min.node_tree.nodes}
    assert "WUWA_MatcapMix" in min_nodes
    assert min_nodes["WUWA_Principled"].inputs["Base Color"].links[0].from_node.name == "WUWA_MatcapMix"

    param_json = {
        "formatVersion": 2,
        "name": "MI_WuWaParamOnly",
        "master": "wuwa",
        "blendMode": "opaque",
        "twoSided": False,
        "isMasked": False,
        "opacityMaskClipValue": 0.333,
        "wuwaFamily": "generic",
        "ancestors": ["M_WuWaGeneric", "MI_WuWaParamOnly"],
        "textures": {},
        "roles": {},
        "scalars": {},
        "vectors": {"BaseColorTint": [0.2, 0.4, 0.6, 1.0]},
        "switches": {},
    }
    with open(Path(wd) / "MI_WuWaParamOnly.spmat.json", "w", encoding="utf-8") as f:
        json.dump(param_json, f)
    mat_param = FakeMaterial("MI_WuWaParamOnly")
    obj_param = types.SimpleNamespace(type="MESH", material_slots=[types.SimpleNamespace(material=mat_param)])
    assert mb.setup_material_for_object(obj_param, [wd], wuwa_options) == 1
    param_nodes = {n.name: n for n in mat_param.node_tree.nodes}
    assert "WUWA_Principled" in param_nodes
    assert mat_param["ueviewer_wuwa_material"] == 1
    assert mat_param["ueviewer_wuwa_family"] == "generic"
    assert not any(n.type == "TEXIMAGE" for n in mat_param.node_tree.nodes)
    param_base = param_nodes["WUWA_Principled"].inputs["Base Color"]
    assert not param_base.is_linked
    assert tuple(round(float(v), 4) for v in param_base.default_value[:3]) == (0.2, 0.4, 0.6)

    def build_json_material(file_name, payload):
        with open(Path(wd) / file_name, "w", encoding="utf-8") as f:
            json.dump(payload, f)
        material = FakeMaterial(payload["name"])
        obj = types.SimpleNamespace(type="MESH", material_slots=[types.SimpleNamespace(material=material)])
        assert mb.setup_material_for_object(obj, [wd], wuwa_options) == 1
        return material, {n.name: n for n in material.node_tree.nodes}

    hair_json = {
        "formatVersion": 2,
        "name": "MI_WuWaHair",
        "master": "wuwa",
        "blendMode": "opaque",
        "twoSided": False,
        "isMasked": False,
        "opacityMaskClipValue": 0.333,
        "wuwaFamily": "hair",
        "ancestors": ["M_CharV2_Com", "MI_WuWaHair"],
        "textures": {
            "MainTex": "T_Body_D",
            "MaskTex": "T_Hair_HM",
            "TypeMask": "T_FTM",
            "HairUVMap": "T_Hair_HN",
        },
        "roles": {
            "base_map": "T_Body_D", "signal_mask": "T_Hair_HM",
            "type_mask": "T_FTM", "hair_uv": "T_Hair_HN",
        },
        "scalars": {"UseHairColorGradient": 0.54},
        "vectors": {
            "BaseColorTint": [1.0, 1.0, 1.0, 1.0],
            "ExtraShadowColor": [0.4, 0.4, 0.4, 1.0],
        },
        "switches": {"UseHairHighlight": True, "UseHairColorGradient": True},
    }
    mat_hair, hair_nodes = build_json_material("MI_WuWaHair.spmat.json", hair_json)
    assert mat_hair["ueviewer_wuwa_family"] == "hair"
    for expected in ("WUWA_Tex_signal_mask", "WUWA_Tex_hair_uv", "WUWA_HairHM",
                     "WUWA_HairHN", "WUWA_HairHighlight", "WUWA_LightDirection",
                     "WUWA_HairGradientMix"):
        assert expected in hair_nodes, "missing WuWa hair node " + expected
    assert hair_nodes["WUWA_Tex_signal_mask"].image.colorspace_settings.name == "Non-Color"
    assert hair_nodes["WUWA_Tex_hair_uv"].image.colorspace_settings.name == "Non-Color"
    assert hair_nodes["WUWA_HairHM"].outputs._keys == ["Red", "Green", "Blue"]
    assert hair_nodes["WUWA_HairHN"].outputs._keys == ["Red", "Green", "Blue"]
    hair_bsdf = hair_nodes["WUWA_Principled"]
    assert hair_bsdf.inputs["Base Color"].is_linked
    assert hair_bsdf.inputs["Base Color"].links[0].from_node.name == "WUWA_HairGradientMix"
    assert len(hair_bsdf.outputs["BSDF"].links) > 0
    assert hair_nodes["WUWA_Output"].inputs["Surface"].is_linked
    assert "WUWA_WorldNormal" in hair_nodes
    assert hair_nodes["WUWA_WorldNormal"].node_type == "ShaderNodeNewGeometry"
    assert hair_nodes["WUWA_LightDot"].inputs[0].links[0].from_node is hair_nodes["WUWA_WorldNormal"]
    assert tuple(round(float(v), 8) for v in
                 hair_nodes["WUWA_LightDirection"].inputs["Direction"].default_value) == expected_light

    face_json = {
        "formatVersion": 2,
        "name": "MI_WuWaFace",
        "master": "wuwa",
        "blendMode": "opaque",
        "twoSided": False,
        "isMasked": False,
        "opacityMaskClipValue": 0.333,
        "wuwaFamily": "face",
        "ancestors": ["M_CharV2_Com", "MI_WuWaFace"],
        "textures": {
            "MainTex": "T_Body_D",
            "MaskTex": "T_Face_SDF",
            "TypeMask": "T_FTM",
            "Ramp": "T_Ramp",
            "HairUVMap": "T_DefaultColorWhite_Linear_D",
        },
        "roles": {
            "base_map": "T_Body_D", "signal_mask": "T_Face_SDF",
            "type_mask": "T_FTM", "ramp": "T_Ramp",
            "hair_uv": "T_DefaultColorWhite_Linear_D",
        },
        "scalars": {"SDFSmoothness": 0.05, "SDFStart": 0.0},
        "vectors": {"SDFColor": [0.1, 0.05, 0.02, 1.0]},
        "switches": {"UseSDFShadow": True, "UseFaceRamp": True},
    }
    mat_face, face_nodes = build_json_material("MI_WuWaFace.spmat.json", face_json)
    assert mat_face["ueviewer_wuwa_family"] == "face"
    for expected in ("WUWA_FaceSDF", "WUWA_FaceShadow", "WUWA_RampSample",
                     "WUWA_RampMix", "WUWA_Tex_signal_mask", "WUWA_Tex_ramp"):
        assert expected in face_nodes, "missing WuWa face node " + expected
    assert face_nodes["WUWA_Tex_signal_mask"].image.colorspace_settings.name == "Non-Color"
    face_bsdf = face_nodes["WUWA_Principled"]
    assert face_bsdf.inputs["Base Color"].is_linked
    assert face_nodes["WUWA_Output"].inputs["Surface"].is_linked
    assert not any(name.startswith("WUWA_Hair") for name in face_nodes), sorted(face_nodes)

    # Face with a real HairUVMap texture + SDF SignalMask still gets no hair
    # features (face family is always excluded from the hair role fallback).
    face_hairstyle_json = dict(face_json)
    face_hairstyle_json["name"] = "MI_WuWaFaceHairUv"
    face_hairstyle_json["ancestors"] = ["M_CharV2_Com", "MI_WuWaFaceHairUv"]
    face_hairstyle_json["textures"] = dict(face_json["textures"])
    face_hairstyle_json["textures"]["HairUVMap"] = "T_Hair_HN"
    face_hairstyle_json["roles"] = dict(face_json["roles"])
    face_hairstyle_json["roles"]["hair_uv"] = "T_Hair_HN"
    mat_face_hu, face_hu_nodes = build_json_material(
        "MI_WuWaFaceHairUv.spmat.json", face_hairstyle_json
    )
    assert mat_face_hu["ueviewer_wuwa_family"] == "face"
    assert "WUWA_FaceShadow" in face_hu_nodes
    assert not any(name.startswith("WUWA_Hair") for name in face_hu_nodes), sorted(face_hu_nodes)

    eye_json = {
        "formatVersion": 2,
        "name": "MI_WuWaEye",
        "master": "wuwa",
        "blendMode": "opaque",
        "twoSided": False,
        "isMasked": False,
        "opacityMaskClipValue": 0.333,
        "wuwaFamily": "eye",
        "ancestors": ["M_Char_Eye", "MI_WuWaEye"],
        "textures": {
            "MainTex": "T_Body_D",
            "EM": "T_Eye_EM",
            "HeightLightMap": "T_Eye_EG",
            "MaskTex": "T_Face_SDF",
        },
        "roles": {
            "base_map": "T_Body_D", "eye_em": "T_Eye_EM",
            "eye_highlight": "T_Eye_EG", "signal_mask": "T_Face_SDF",
        },
        "scalars": {"LightEmissiveInt": 1.5},
        "vectors": {},
        "switches": {},
    }
    mat_eye, eye_nodes = build_json_material("MI_WuWaEye.spmat.json", eye_json)
    assert mat_eye["ueviewer_wuwa_family"] == "eye"
    for expected in ("WUWA_EyeEMSeparate", "WUWA_EyeEMMask", "WUWA_EyeEMGreenKey",
                     "WUWA_EyeEM", "WUWA_EyeHighlightSeparate", "WUWA_EyeHighlightMask",
                     "WUWA_EyeHighlight", "WUWA_EyeEmission",
                     "WUWA_Tex_eye_em", "WUWA_Tex_eye_highlight", "WUWA_Tex_base"):
        assert expected in eye_nodes, "missing WuWa eye node " + expected
    assert eye_nodes["WUWA_Tex_eye_em"].image.colorspace_settings.name == "Non-Color"
    assert eye_nodes["WUWA_Tex_eye_highlight"].image.colorspace_settings.name == "Non-Color"
    eye_bsdf = eye_nodes["WUWA_Principled"]
    assert eye_bsdf.inputs["Emission Color"].is_linked
    assert eye_bsdf.inputs["Emission Strength"].is_linked
    assert eye_bsdf.inputs["Base Color"].is_linked
    assert eye_bsdf.inputs["Base Color"].links[0].from_node.name == "WUWA_Tex_base"
    assert abs(float(eye_bsdf.inputs["Emission Strength"].default_value) - 1.0) < 1e-6
    # Eye emission is gated by the Emission/Glow toggle; when disabled the
    # eye renders from the natural base texture without neon mask RGB.
    eye_min_opts = Options()
    eye_min_opts.invert_normal_y = True
    eye_min_opts.blend_method = "CLIP"
    assert mb.setup_material(mat_eye, [wd], eye_min_opts)
    eye_min_nodes = {n.name: n for n in mat_eye.node_tree.nodes}
    eye_min_bsdf = eye_min_nodes["WUWA_Principled"]
    assert eye_min_bsdf.inputs["Base Color"].is_linked
    assert not eye_min_bsdf.inputs["Emission Color"].is_linked
    assert "WUWA_Tex_eye_em" not in eye_min_nodes
    assert "WUWA_EyeEmission" not in eye_min_nodes
    eye_min_opts.enable_emission = True
    assert mb.setup_material(mat_eye, [wd], eye_min_opts)
    eye_min_nodes = {n.name: n for n in mat_eye.node_tree.nodes}
    assert eye_min_nodes["WUWA_Principled"].inputs["Emission Color"].is_linked
    assert "WUWA_EyeEMGreenKey" in eye_min_nodes
    assert "WUWA_EyeHighlightMask" in eye_min_nodes

    effect_json = {
        "formatVersion": 2,
        "name": "MI_WuWaEffect",
        "master": "wuwa",
        "blendMode": "translucent",
        "twoSided": True,
        "isMasked": False,
        "opacityMaskClipValue": 0.333,
        "wuwaFamily": "effect",
        "ancestors": ["M_Effect_Fx", "MI_WuWaEffect"],
        "textures": {
            "MainTex": "T_Effect_D",
            "FxMap": "T_Effect_FX",
            "DissolveMap": "T_Effect_Dissolve",
        },
        "roles": {
            "base_map": "T_Effect_D", "fx_map": "T_Effect_FX",
            "dissolve_map": "T_Effect_Dissolve",
        },
        "scalars": {"timeScaleR": 0.25, "EmissiveStrength": 2.0},
        "vectors": {"EmissiveColor": [0.2, 0.4, 0.8, 1.0]},
        "switches": {},
    }
    mat_effect, effect_nodes = build_json_material("MI_WuWaEffect.spmat.json", effect_json)
    assert mat_effect["ueviewer_wuwa_family"] == "effect"
    for expected in ("WUWA_Tex_base", "WUWA_Tex_fx_map", "WUWA_EffectEmission",
                     "WUWA_ScrollMapping", "WUWA_TexCoord", "WUWA_Time"):
        assert expected in effect_nodes, "missing WuWa effect node " + expected
    assert effect_nodes["WUWA_Tex_fx_map"].image.colorspace_settings.name == "sRGB"
    assert effect_nodes["WUWA_Tex_base"].image.colorspace_settings.name == "sRGB"
    assert mat_effect.surface_render_method == "BLENDED"
    assert mat_effect.blend_method == "BLEND"
    assert mat_effect["ueviewer_wuwa_is_translucent"] is True
    effect_bsdf = effect_nodes["WUWA_Principled"]
    assert effect_bsdf.inputs["Base Color"].is_linked
    assert effect_bsdf.inputs["Base Color"].links[0].from_node.name == "WUWA_Tex_base"
    assert effect_bsdf.inputs["Emission Color"].is_linked
    assert effect_bsdf.inputs["Emission Color"].links[0].from_node.name == "WUWA_EffectEmission"
    assert effect_bsdf.inputs["Emission Strength"].is_linked
    assert abs(float(effect_bsdf.inputs["Emission Strength"].default_value) - 1.0) < 1e-6
    assert not effect_bsdf.inputs["Metallic"].is_linked
    assert not effect_bsdf.inputs["Roughness"].is_linked
    assert "WUWA_Tex_normal" not in effect_nodes
    assert "WUWA_RampMix" not in effect_nodes
    scroll_mapping = effect_nodes["WUWA_ScrollMapping"]
    assert scroll_mapping.node_type == "ShaderNodeMapping"
    assert scroll_mapping.inputs["Location"].is_linked
    fx_vec_links = effect_nodes["WUWA_Tex_fx_map"].inputs["Vector"].links
    assert fx_vec_links and fx_vec_links[0].from_node is scroll_mapping
    time_socket = effect_nodes["WUWA_Time"].outputs[0]
    assert "default_value" in time_socket.drivers, "WUWA_Time must have a frame driver"
    time_expression = time_socket.drivers["default_value"].expression
    assert "frame" in time_expression.lower(), time_expression

    effect_fallback_json = {
        "formatVersion": 2,
        "name": "MI_WuWaEffectNoTex",
        "master": "wuwa",
        "blendMode": "translucent",
        "twoSided": False,
        "isMasked": False,
        "opacityMaskClipValue": 0.333,
        "wuwaFamily": "effect",
        "ancestors": ["M_Effect_Fx", "MI_WuWaEffectNoTex"],
        "textures": {},
        "roles": {},
        "scalars": {},
        "vectors": {
            "EmissiveColor": [0.1, 0.2, 0.3, 1.0],
            "BaseColorTint": [1.0, 0.0, 0.0, 1.0],
        },
        "switches": {},
    }
    mat_effect_fb, effect_fb_nodes = build_json_material(
        "MI_WuWaEffectNoTex.spmat.json", effect_fallback_json
    )
    assert mat_effect_fb["ueviewer_wuwa_family"] == "effect"
    assert not any(n.type == "TEXIMAGE" for n in mat_effect_fb.node_tree.nodes)
    assert "WUWA_EffectEmission" in effect_fb_nodes
    assert "WUWA_Time" not in effect_fb_nodes
    assert "WUWA_ScrollMapping" not in effect_fb_nodes
    effect_fb_bsdf = effect_fb_nodes["WUWA_Principled"]
    assert not effect_fb_bsdf.inputs["Base Color"].is_linked
    assert tuple(round(float(v), 4) for v in effect_fb_bsdf.inputs["Base Color"].default_value[:3]) == (0.1, 0.2, 0.3)
    assert effect_fb_bsdf.inputs["Emission Color"].is_linked
    assert effect_fb_bsdf.inputs["Emission Color"].links[0].from_node.name == "WUWA_EffectEmission"
    assert mat_effect_fb.blend_method == "BLEND"
    assert mat_effect_fb.surface_render_method == "BLENDED"

    outline_json = {
        "formatVersion": 2,
        "name": "MI_WuWaOutline",
        "master": "wuwa",
        "blendMode": "opaque",
        "twoSided": True,
        "isMasked": False,
        "opacityMaskClipValue": 0.333,
        "wuwaFamily": "outline",
        "ancestors": ["M_CharacterOutline", "MI_WuWaOutline"],
        "textures": {},
        "roles": {},
        "scalars": {},
        "vectors": {"BaseColorTint": [1.0, 0.0, 0.0, 1.0]},
        "switches": {"UsePBR": True},
    }
    mat_outline, outline_nodes = build_json_material("MI_WuWaOutline.spmat.json", outline_json)
    assert mat_outline["ueviewer_wuwa_family"] == "outline"
    assert "WUWA_Outline" in outline_nodes, "missing WUWA_Outline marker node"
    outline_marker = outline_nodes["WUWA_Outline"]
    assert outline_marker.node_type == "ShaderNodeRGB"
    outline_bsdf = outline_nodes["WUWA_Principled"]
    assert outline_bsdf.inputs["Base Color"].is_linked
    assert outline_bsdf.inputs["Base Color"].links[0].from_node is outline_marker
    outline_color = outline_marker.outputs[0].default_value
    assert tuple(round(float(v), 4) for v in outline_color[:3]) == (0.02, 0.02, 0.02), outline_color
    assert not outline_bsdf.inputs["Metallic"].is_linked
    assert not outline_bsdf.inputs["Roughness"].is_linked
    assert abs(float(outline_bsdf.inputs["Metallic"].default_value) - 0.0) < 1e-6
    assert abs(float(outline_bsdf.inputs["Roughness"].default_value) - 1.0) < 1e-6
    assert not outline_bsdf.inputs["Emission Color"].is_linked
    assert abs(float(outline_bsdf.inputs["Emission Strength"].default_value) - 0.0) < 1e-6
    assert "WUWA_Tex_normal" not in outline_nodes
    assert "WUWA_RampMix" not in outline_nodes
    assert "WUWA_PbrSeparate" not in outline_nodes

    outline_tex_json = dict(outline_json)
    outline_tex_json["name"] = "MI_WuWaOutlineTex"
    outline_tex_json["ancestors"] = ["M_CharacterOutline", "MI_WuWaOutlineTex"]
    outline_tex_json["textures"] = {"MainTex": "T_Body_D"}
    outline_tex_json["roles"] = {"base_map": "T_Body_D"}
    mat_outline_tex, outline_tex_nodes = build_json_material(
        "MI_WuWaOutlineTex.spmat.json", outline_tex_json
    )
    assert "WUWA_Outline" in outline_tex_nodes
    assert "WUWA_Tex_base" in outline_tex_nodes
    outline_tex_bsdf = outline_tex_nodes["WUWA_Principled"]
    assert outline_tex_bsdf.inputs["Base Color"].is_linked
    assert outline_tex_bsdf.inputs["Base Color"].links[0].from_node.name == "WUWA_Tex_base"
    assert not outline_tex_bsdf.inputs["Metallic"].is_linked
    assert not outline_tex_bsdf.inputs["Roughness"].is_linked
    assert "WUWA_Tex_normal" not in outline_tex_nodes

    stencil_json = {
        "formatVersion": 2,
        "name": "MI_WuWaStencil",
        "master": "wuwa",
        "blendMode": "opaque",
        "twoSided": False,
        "isMasked": False,
        "opacityMaskClipValue": 0.333,
        "wuwaFamily": "stencil",
        "ancestors": ["M_WriteStencil", "MI_WuWaStencil"],
        "textures": {},
        "roles": {},
        "scalars": {},
        "vectors": {},
        "switches": {},
    }
    mat_stencil, stencil_nodes = build_json_material("MI_WuWaStencil.spmat.json", stencil_json)
    assert mat_stencil["ueviewer_wuwa_family"] == "stencil"
    assert mat_stencil.blend_method == "BLEND"
    assert mat_stencil.surface_render_method == "BLENDED"
    assert mat_stencil["ueviewer_wuwa_is_translucent"] is True
    assert mat_stencil["ueviewer_wuwa_has_alpha"] is True
    assert not any(n.type == "TEXIMAGE" for n in mat_stencil.node_tree.nodes)
    stencil_bsdf = stencil_nodes["WUWA_Principled"]
    assert stencil_bsdf.inputs["Alpha"].is_linked
    stencil_alpha_src = stencil_bsdf.inputs["Alpha"].links[0].from_node
    assert stencil_alpha_src.type == "VALUE"
    assert abs(float(stencil_alpha_src.outputs[0].default_value) - 0.0) < 1e-6
    assert not stencil_bsdf.inputs["Metallic"].is_linked
    assert not stencil_bsdf.inputs["Roughness"].is_linked

    generic_default_json = {
        "formatVersion": 2,
        "name": "MI_WuWaGenericDefault",
        "master": "wuwa",
        "blendMode": "opaque",
        "twoSided": False,
        "isMasked": False,
        "opacityMaskClipValue": 0.333,
        "wuwaFamily": "generic",
        "ancestors": ["M_WuWaGeneric", "MI_WuWaGenericDefault"],
        "textures": {},
        "roles": {},
        "scalars": {},
        "vectors": {},
        "switches": {},
    }
    mat_generic_default, generic_default_nodes = build_json_material(
        "MI_WuWaGenericDefault.spmat.json", generic_default_json
    )
    assert not any(n.type == "TEXIMAGE" for n in mat_generic_default.node_tree.nodes)
    generic_default_bsdf = generic_default_nodes["WUWA_Principled"]
    assert not generic_default_bsdf.inputs["Base Color"].is_linked
    assert tuple(round(float(v), 4) for v in generic_default_bsdf.inputs["Base Color"].default_value[:3]) == (0.8, 0.8, 0.8)
    assert not generic_default_bsdf.inputs["Emission Color"].is_linked
    assert abs(float(generic_default_bsdf.inputs["Emission Strength"].default_value) - 0.0) < 1e-6
    assert not generic_default_bsdf.inputs["Metallic"].is_linked
    assert not generic_default_bsdf.inputs["Roughness"].is_linked

    generic_emit_json = dict(generic_default_json)
    generic_emit_json["name"] = "MI_WuWaGenericEmit"
    generic_emit_json["ancestors"] = ["M_WuWaGeneric", "MI_WuWaGenericEmit"]
    generic_emit_json["vectors"] = {"EmissiveColor": [0.3, 0.5, 0.7, 1.0]}
    mat_generic_emit, generic_emit_nodes = build_json_material(
        "MI_WuWaGenericEmit.spmat.json", generic_emit_json
    )
    generic_emit_bsdf = generic_emit_nodes["WUWA_Principled"]
    assert not generic_emit_bsdf.inputs["Base Color"].is_linked
    assert tuple(round(float(v), 4) for v in generic_emit_bsdf.inputs["Base Color"].default_value[:3]) == (0.8, 0.8, 0.8)
    assert generic_emit_bsdf.inputs["Emission Color"].is_linked
    assert generic_emit_bsdf.inputs["Emission Strength"].is_linked
    assert abs(float(generic_emit_bsdf.inputs["Emission Strength"].default_value) - 1.0) < 1e-6

    # Genuine body role-pair fallback: body family with a real HairUVMap +
    # _HM hair mask still gets hair features (format v2 family stays body).
    body_hair_roles_json = {
        "formatVersion": 2,
        "name": "MI_WuWaBodyFlowRoles",
        "master": "wuwa",
        "blendMode": "opaque",
        "twoSided": False,
        "isMasked": False,
        "opacityMaskClipValue": 0.333,
        "wuwaFamily": "body",
        "ancestors": ["M_CharV2_Com", "MI_CharV2_Body", "MI_WuWaBodyFlowRoles"],
        "textures": {
            "MainTex": "T_Body_D",
            "MaskTex": "T_Hair_HM",
            "HairUVMap": "T_Hair_HN",
        },
        "roles": {
            "base_map": "T_Body_D", "signal_mask": "T_Hair_HM",
            "hair_uv": "T_Hair_HN",
        },
        "scalars": {"UseHairColorGradient": 0.5},
        "vectors": {},
        "switches": {},
    }
    mat_body_hr, body_hr_nodes = build_json_material(
        "MI_WuWaBodyFlowRoles.spmat.json", body_hair_roles_json
    )
    assert mat_body_hr["ueviewer_wuwa_family"] == "body"
    for expected in ("WUWA_HairHM", "WUWA_HairHN", "WUWA_HairHighlight",
                     "WUWA_HairGradientMix"):
        assert expected in body_hr_nodes, "missing WuWa hair fallback node " + expected

    # Generic Emissive vector alias (EmissiveColor preferred, Emissive fallback).
    generic_alias_json = dict(generic_default_json)
    generic_alias_json["name"] = "MI_WuWaGenericEmissiveAlias"
    generic_alias_json["ancestors"] = ["M_WuWaGeneric", "MI_WuWaGenericEmissiveAlias"]
    generic_alias_json["vectors"] = {"Emissive": [0.2, 0.3, 0.4, 1.0]}
    mat_generic_alias, generic_alias_nodes = build_json_material(
        "MI_WuWaGenericEmissiveAlias.spmat.json", generic_alias_json
    )
    generic_alias_bsdf = generic_alias_nodes["WUWA_Principled"]
    assert generic_alias_bsdf.inputs["Emission Color"].is_linked
    assert generic_alias_bsdf.inputs["Emission Strength"].is_linked

    # Effect Emissive alias: base fallback uses Emissive when EmissiveColor is
    # absent (before BaseColor), and emission uses it too.
    effect_alias_json = {
        "formatVersion": 2,
        "name": "MI_WuWaEffectEmissiveAlias",
        "master": "wuwa",
        "blendMode": "translucent",
        "twoSided": False,
        "isMasked": False,
        "opacityMaskClipValue": 0.333,
        "wuwaFamily": "effect",
        "ancestors": ["M_Effect_Fx", "MI_WuWaEffectEmissiveAlias"],
        "textures": {},
        "roles": {},
        "scalars": {},
        "vectors": {
            "Emissive": [0.4, 0.5, 0.6, 1.0],
            "BaseColor": [1.0, 0.0, 0.0, 1.0],
        },
        "switches": {},
    }
    mat_effect_alias, effect_alias_nodes = build_json_material(
        "MI_WuWaEffectEmissiveAlias.spmat.json", effect_alias_json
    )
    effect_alias_bsdf = effect_alias_nodes["WUWA_Principled"]
    assert not effect_alias_bsdf.inputs["Base Color"].is_linked
    assert tuple(round(float(v), 4) for v in effect_alias_bsdf.inputs["Base Color"].default_value[:3]) == (0.4, 0.5, 0.6)
    assert effect_alias_bsdf.inputs["Emission Color"].is_linked
    assert effect_alias_bsdf.inputs["Emission Color"].links[0].from_node.name == "WUWA_EffectEmission"

    # EmissiveColor takes precedence over the Emissive alias when both exist.
    effect_pref_json = dict(effect_alias_json)
    effect_pref_json["name"] = "MI_WuWaEffectEmissivePref"
    effect_pref_json["ancestors"] = ["M_Effect_Fx", "MI_WuWaEffectEmissivePref"]
    effect_pref_json["vectors"] = {
        "EmissiveColor": [0.1, 0.2, 0.3, 1.0],
        "Emissive": [0.9, 0.9, 0.9, 1.0],
        "BaseColor": [1.0, 0.0, 0.0, 1.0],
    }
    mat_effect_pref, effect_pref_nodes = build_json_material(
        "MI_WuWaEffectEmissivePref.spmat.json", effect_pref_json
    )
    effect_pref_bsdf = effect_pref_nodes["WUWA_Principled"]
    assert tuple(round(float(v), 4) for v in effect_pref_bsdf.inputs["Base Color"].default_value[:3]) == (0.1, 0.2, 0.3)

# ---------------------------------------------------------------------------
# Task 7 outline shell tests (backfacing shader, safe reuse, modifier syncing)
# ---------------------------------------------------------------------------

def _outline_options():
    return Options()

# Critical 1: outline material wiring (front faces transparent, back faces dark).
rig1 = FakeObject("ShellRig1")
rig1.type = "ARMATURE"
rig2 = FakeObject("ShellRig2")
rig2.type = "ARMATURE"

source_mesh = FakeMesh("HeroSourceMesh", version=1, verts=[1, 2, 3])
source_mesh.polygons = [types.SimpleNamespace(material_index=1) for _ in range(3)]
source = FakeObject("Hero", source_mesh)
source.data.materials.append(FakeMaterial("HeroBaseMat"))
source.vertex_groups.new("Root")
source.parent = FakeObject("HeroRigParent")
source.parent_type = "ARMATURE"
source.matrix_parent_inverse = [[0.5, 0.0], [0.0, 0.5]]
source.matrix_world = [[1.0, 0.0], [0.0, 2.0]]

arm_src = source.modifiers.new("Armature", "ARMATURE")
arm_src.object = rig1
arm_src.use_deform_preserve_volume = True
arm_src.use_vertex_groups = True
sub_src = source.modifiers.new("Subdivision", "SUBSURF")
sub_src.levels = 1
sub_src.render_levels = 2
mirror_src = source.modifiers.new("Mirror", "MIRROR")
mirror_src.use_axis = (True, False, False)
mask_src = source.modifiers.new("Mask", "MASK")
mask_src.vertex_group = "HeroMask"

col_a = FakeCollection("HeroCollectionA")
col_b = FakeCollection("HeroCollectionB")
col_a.objects.link(source)
col_b.objects.link(source)
bpy.data.objects.append(source)

shell = wn.ensure_wuwa_outline_shell(source, _outline_options())
assert shell is not None, "outline shell not created"
assert shell.name == "Hero_WUWA_Outline", shell.name
assert shell is not source
assert shell.get("ueviewer_wuwa_outline") == 1
assert shell.get("ueviewer_wuwa_outline_source") == "Hero"
assert shell.get("ueviewer_wuwa_outline_skip") is True
assert shell.data is not source.data
assert shell.data.version == 1 and shell.data.verts == [1, 2, 3]
assert [vg.name for vg in shell.vertex_groups] == ["Root"]
assert set(shell.users_collection) == {col_a, col_b}
assert shell.parent is source.parent and shell.parent_type == "ARMATURE"
assert shell.matrix_parent_inverse == [[0.5, 0.0], [0.0, 0.5]]
assert shell.matrix_world == [[1.0, 0.0], [0.0, 2.0]]
for vis_attr in ("visible_shadow", "visible_diffuse", "visible_glossy", "visible_transmission"):
    assert getattr(shell, vis_attr) is False, vis_attr
assert all(p.material_index == 0 for p in shell.data.polygons)

mod_names = [m.name for m in shell.modifiers]
assert mod_names == ["Armature", "Subdivision", "Mirror", "Mask", "WUWA_Outline"], mod_names
shell_arm = next(m for m in shell.modifiers if m.name == "Armature")
assert shell_arm.object is rig1 and shell_arm.use_deform_preserve_volume is True
shell_sub = next(m for m in shell.modifiers if m.name == "Subdivision")
assert shell_sub.levels == 1 and shell_sub.render_levels == 2
shell_mirror = next(m for m in shell.modifiers if m.name == "Mirror")
assert tuple(shell_mirror.use_axis) == (True, False, False)
shell_mask = next(m for m in shell.modifiers if m.name == "Mask")
assert shell_mask.vertex_group == "HeroMask"
solid = next(m for m in shell.modifiers if m.name == "WUWA_Outline")
assert solid.type == "SOLIDIFY"
assert abs(solid.thickness - 0.0015) < 1e-9
assert abs(solid.offset - 0.0) < 1e-9
assert solid.use_rim is False
assert solid.use_flip_normals is False
assert solid.material_offset == 0

assert len(shell.data.materials) == 1
outline_mat = shell.data.materials[0]
assert outline_mat.name == "UEViewer_WuWa_Outline"
assert outline_mat.use_backface_culling is False
assert outline_mat.use_transparent_shadow is True
assert outline_mat.blend_method == "BLEND"
assert outline_mat.surface_render_method == "BLENDED"
assert outline_mat.get("ueviewer_wuwa_outline_shell") == 1
outline_nodes = {n.name: n for n in outline_mat.node_tree.nodes}
for expected in ("WUWA_OutlineGeometry", "WUWA_OutlineTransparent",
                 "WUWA_OutlineEmission", "WUWA_OutlineMix", "WUWA_OutlineOutput"):
    assert expected in outline_nodes, "missing outline node " + expected
geom_node = outline_nodes["WUWA_OutlineGeometry"]
trans_node = outline_nodes["WUWA_OutlineTransparent"]
emis_node = outline_nodes["WUWA_OutlineEmission"]
mix_node = outline_nodes["WUWA_OutlineMix"]
out_node = outline_nodes["WUWA_OutlineOutput"]
assert geom_node.node_type == "ShaderNodeNewGeometry"
assert trans_node.node_type == "ShaderNodeBsdfTransparent"
assert emis_node.node_type == "ShaderNodeEmission"
assert mix_node.node_type == "ShaderNodeMixShader"
assert mix_node.inputs[0].links and mix_node.inputs[0].links[0].from_node is geom_node
assert mix_node.inputs[0].links[0].from_socket.name == "Backfacing"
assert mix_node.inputs[1].links and mix_node.inputs[1].links[0].from_node is trans_node
assert mix_node.inputs[2].links and mix_node.inputs[2].links[0].from_node is emis_node
assert out_node.inputs["Surface"].links
assert out_node.inputs["Surface"].links[0].from_node is mix_node
assert all(abs(float(v) - 0.02) < 1e-6 for v in emis_node.inputs["Color"].default_value[:3])
assert abs(float(emis_node.inputs["Strength"].default_value) - 1.0) < 1e-6

# Important 3 + 2: reuse refreshes mesh data, updates armature, copies missing
# source modifiers, preserves user modifiers/edits and stays idempotent.
user_mod = shell.modifiers.new("UserBevel", "BEVEL")
user_mod.width = 0.25
shell_sub.levels = 4
source.data = FakeMesh("HeroSourceMesh", version=2, verts=[4, 5, 6])
source.data.polygons = [types.SimpleNamespace(material_index=1) for _ in range(2)]
source.data.materials.append(FakeMaterial("HeroBaseMat2"))
source.vertex_groups.clear()
source.vertex_groups.new("Root")
source.vertex_groups.new("Spine")
source.matrix_world = [[3.0, 0.0], [0.0, 4.0]]
arm_src.object = rig2
arm_src.use_deform_preserve_volume = False
displace_src = source.modifiers.new("Displace", "DISPLACE")
displace_src.strength = 0.5
stale_arm = shell.modifiers.new("StaleArmature", "ARMATURE")
stale_arm.object = rig1

shell_again = wn.ensure_wuwa_outline_shell(source, _outline_options())
assert shell_again is shell
assert shell.data is not source.data
assert shell.data.version == 2 and shell.data.verts == [4, 5, 6]
assert [vg.name for vg in shell.vertex_groups] == ["Root", "Spine"]
assert all(m.name != "StaleArmature" for m in shell.modifiers), "stale armature modifier was not removed"
assert all(p.material_index == 0 for p in shell.data.polygons)
assert shell.matrix_world == [[3.0, 0.0], [0.0, 4.0]]
assert len(shell.data.materials) == 1 and shell.data.materials[0] is outline_mat
assert any(m.name == "UserBevel" and getattr(m, "width", None) == 0.25
           for m in shell.modifiers), "user modifier was removed on reuse"
assert next(m for m in shell.modifiers if m.name == "Subdivision").levels == 4, \
    "user edit to non-armature modifier was overwritten"
shell_arm = next(m for m in shell.modifiers if m.name == "Armature")
assert shell_arm.object is rig2 and shell_arm.use_deform_preserve_volume is False
assert next(m for m in shell.modifiers if m.name == "Displace").strength == 0.5
solid_mods = [m for m in shell.modifiers if m.name == "WUWA_Outline"]
assert len(solid_mods) == 1 and solid_mods[0].type == "SOLIDIFY"
assert [m.name for m in shell.modifiers][-1] == "WUWA_Outline", mod_names
hero_outlines = [o for o in bpy.data.objects
                 if o.get("ueviewer_wuwa_outline_source") == "Hero"]
assert len(hero_outlines) == 1, [o.name for o in hero_outlines]

# Important 2: never hijack an unrelated object occupying the outline name.
coll_unrelated = FakeCollection("UnrelatedCollection")
unrelated_mesh = FakeMesh("UnrelatedMesh", version=9)
unrelated = FakeObject("Victim_WUWA_Outline", unrelated_mesh)
unrelated.parent = FakeObject("UnrelatedParent")
unrelated_keep = unrelated.modifiers.new("KeepMe", "BEVEL")
unrelated_keep.width = 0.7
unrelated_mat = FakeMaterial("UnrelatedMat")
unrelated.data.materials.append(unrelated_mat)
coll_unrelated.objects.link(unrelated)
bpy.data.objects.append(unrelated)

victim = FakeObject("Victim", FakeMesh("VictimMesh", version=1))
victim_col = FakeCollection("VictimCollection")
victim_col.objects.link(victim)
bpy.data.objects.append(victim)
victim_shell = wn.ensure_wuwa_outline_shell(victim, _outline_options())
assert victim_shell is not None
assert victim_shell is not unrelated
assert victim_shell.name == "Victim_WUWA_Outline.001", victim_shell.name
assert victim_shell.parent is None
assert unrelated.parent is not None and unrelated.parent.name == "UnrelatedParent"
assert [m.name for m in unrelated.modifiers] == ["KeepMe"]
assert unrelated.modifiers[0].width == 0.7
assert unrelated.data is unrelated_mesh
assert len(unrelated.data.materials) == 1 and unrelated.data.materials[0] is unrelated_mat
assert victim_shell.get("ueviewer_wuwa_outline_source") == "Victim"
assert victim_shell.data is not victim.data
assert any(m.name == "WUWA_Outline" for m in victim_shell.modifiers)
victim_shell_again = wn.ensure_wuwa_outline_shell(victim, _outline_options())
assert victim_shell_again is victim_shell
victim_outlines = [o for o in bpy.data.objects
                   if o.get("ueviewer_wuwa_outline_source") == "Victim"]
assert len(victim_outlines) == 1, [o.name for o in victim_outlines]

# Marker with a different source name is also not reused.
impostor = FakeObject("Impostor_WUWA_Outline", FakeMesh("ImpostorMesh", version=3))
impostor["ueviewer_wuwa_outline"] = 1
impostor["ueviewer_wuwa_outline_source"] = "SomeOtherMesh"
bpy.data.objects.append(impostor)
impostor_src = FakeObject("Impostor", FakeMesh("ImpostorSrcMesh", version=1))
bpy.data.objects.append(impostor_src)
impostor_shell = wn.ensure_wuwa_outline_shell(impostor_src, _outline_options())
assert impostor_shell is not None and impostor_shell is not impostor
assert impostor_shell.name == "Impostor_WUWA_Outline.001", impostor_shell.name
assert impostor.data.name == "ImpostorMesh"
assert impostor.data.materials == []

# Outline toggle removes existing shells and recreates them when re-enabled.
toggle_mesh = FakeMesh("ToggleHeroMesh", version=1)
toggle_mat = FakeMaterial("MI_ToggleHero")
toggle_mat["ueviewer_wuwa_family"] = "body"
toggle_mesh.materials.append(toggle_mat)
toggle_src = FakeObject("ToggleHero", toggle_mesh)
bpy.data.objects.append(toggle_src)
toggle_on = Options()
toggle_on.enable_wuwa_outline = True
toggle_off = Options()
toggle_off.enable_wuwa_outline = False
toggle_shell = wn.update_wuwa_outline_shell(toggle_src, toggle_on)
assert toggle_shell is not None and toggle_shell.name == "ToggleHero_WUWA_Outline"
assert wn.update_wuwa_outline_shell(toggle_src, toggle_on) is toggle_shell
assert wn.update_wuwa_outline_shell(toggle_src, toggle_off) is None
assert not any(o.get("ueviewer_wuwa_outline_source") == "ToggleHero" for o in bpy.data.objects)
toggle_shell2 = wn.update_wuwa_outline_shell(toggle_src, toggle_on)
assert toggle_shell2 is not None and toggle_shell2 is not toggle_shell
assert toggle_shell2.name == "ToggleHero_WUWA_Outline"
assert impostor.modifiers == []

# Skip marker still prevents shell creation.
skipper = FakeObject("Skipper", FakeMesh("SkipperMesh", version=1))
skipper["ueviewer_wuwa_outline_skip"] = True
bpy.data.objects.append(skipper)
assert wn.ensure_wuwa_outline_shell(skipper, _outline_options()) is None
assert bpy.data.objects.get("Skipper_WUWA_Outline") is None

print("STUB BPY SMOKE OK nodes=", len(mat.node_tree.nodes), "sp_nodes=", len(mat2.node_tree.nodes),
      "outline_nodes=", len(outline_mat.node_tree.nodes))

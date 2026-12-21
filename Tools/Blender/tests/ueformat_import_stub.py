import sys
import tempfile
import types
from pathlib import Path

# Minimal bpy stub for the native .uemodel importer (no Blender required).
class FakeUvData:
    def __init__(self, count):
        self._items = [types.SimpleNamespace(uv=(0.0, 0.0)) for _ in range(count)]
    def __getitem__(self, i):
        return self._items[i]
    def __len__(self):
        return len(self._items)
    def foreach_set(self, prop, values):
        if prop == "uv":
            for i in range(len(self._items)):
                self._items[i].uv = (values[i * 2], values[i * 2 + 1])

class FakeUvLayer:
    def __init__(self, name, loop_count):
        self.name = name
        self.data = FakeUvData(loop_count)
        self.active = False
        self.active_render = False

class FakeUvLayers(list):
    def new(self, name):
        layer = FakeUvLayer(name, self._loop_count if hasattr(self, "_loop_count") else 0)
        self.append(layer)
        return layer

class FakeColorData:
    def __init__(self, count):
        self._items = [types.SimpleNamespace(color=(0, 0, 0, 1)) for _ in range(count)]
    def __len__(self):
        return len(self._items)
    def foreach_set(self, prop, values):
        if prop == "color":
            for i in range(len(self._items)):
                self._items[i].color = tuple(values[i * 4:i * 4 + 4])

class FakeColorAttr:
    def __init__(self, name, domain, count):
        self.name = name
        self.domain = domain
        self.data = FakeColorData(count)

class FakeColorAttrs(list):
    active_color = None
    def new(self, name, type="FLOAT_COLOR", domain="POINT"):
        count = self._point_count if domain == "POINT" else self._corner_count
        attr = FakeColorAttr(name, domain, count)
        self.append(attr)
        return attr
    def remove(self, attr):
        if attr in self:
            self.remove(attr)

class FakePolygons(list):
    def foreach_set(self, prop, values):
        if prop == "material_index":
            for i, p in enumerate(self):
                p.material_index = values[i]

class FakeVertex:
    def __init__(self, co):
        self.co = co

class FakeLoop:
    def __init__(self, vertex_index):
        self.vertex_index = vertex_index

class FakeMesh:
    def __init__(self, name):
        self.name = name
        self.materials = []
        self.vertices = []
        self.loops = []
        self.polygons = FakePolygons()
        self.uv_layers = FakeUvLayers()
        self.color_attributes = FakeColorAttrs()
        self.shape_keys = types.SimpleNamespace(key_blocks=[])
        self.users = 0
        self.custom_normals = None
        self._bpy_type = "MESH"
    def from_pydata(self, verts, edges, faces):
        self.vertices = [FakeVertex(v) for v in verts]
        self.uv_layers._loop_count = sum(len(f) for f in faces)
        self.color_attributes._point_count = len(verts)
        self.color_attributes._corner_count = sum(len(f) for f in faces)
        self.loops = []
        self.polygons.clear()
        for face in faces:
            for vi in face:
                self.loops.append(FakeLoop(vi))
            self.polygons.append(types.SimpleNamespace(material_index=0, vertices=tuple(face)))
    def update(self):
        pass
    def normals_split_custom_set_from_vertices(self, normals):
        self.custom_normals = normals
    def shape_key_add(self, name="Key", from_mix=False):
        key = FakeShapeKey(name, len(self.vertices))
        self.shape_keys.key_blocks.append(key)
        return key

class FakeShapeKey:
    def __init__(self, name, count):
        self.name = name
        self.value = 0.0
        self.data = [types.SimpleNamespace(co=(0, 0, 0)) for _ in range(count)]

class FakeVertexGroup:
    def __init__(self, name):
        self.name = name
        self.weights = {}
    def add(self, indices, weight, mode="REPLACE"):
        for i in indices:
            self.weights[i] = weight

class FakeVertexGroups(list):
    def new(self, name):
        vg = FakeVertexGroup(name)
        self.append(vg)
        return vg
    def get(self, name):
        for vg in self:
            if vg.name == name:
                return vg
        return None

class FakeModifiers(list):
    def new(self, name, type="ARMATURE"):
        mod = types.SimpleNamespace(name=name, type=type, object=None)
        self.append(mod)
        return mod

class FakeMatrix:
    def inverted(self):
        return self

class FakeObject(dict):
    def __init__(self, name, data):
        super().__init__()
        self.name = name
        self.data = data
        self.type = "ARMATURE" if data._bpy_type == "ARMATURE" else "MESH"
        self.vertex_groups = FakeVertexGroups()
        self.modifiers = FakeModifiers()
        self.parent = None
        self.parent_bone = None
        self.parent_type = "OBJECT"
        self.matrix_parent_inverse = FakeMatrix()
        self.matrix_world = FakeMatrix()
        self.empty_display_type = "PLAIN_AXES"
        self.empty_display_size = 0.05
        self.location = (0, 0, 0)
        self.selected = False
    def __bool__(self):
        return True
    def select_set(self, value):
        self.selected = bool(value)
    def shape_key_add(self, name="Key", from_mix=False):
        return self.data.shape_key_add(name, from_mix)

class FakeEditBone:
    def __init__(self, name):
        self.name = name
        self.head = (0, 0, 0)
        self.tail = (0, 0, 0)
        self.parent = None
        self.use_connect = False
    def align_roll(self, vector):
        pass

class FakeEditBones(list):
    def new(self, name):
        eb = FakeEditBone(name)
        self.append(eb)
        return eb
    def get(self, name):
        for eb in self:
            if eb.name == name:
                return eb
        return None

class FakeArmatureData:
    def __init__(self, name):
        self.name = name
        self._bpy_type = "ARMATURE"
        self.edit_bones = FakeEditBones()
        self.users = 0

class FakeCollectionObjects:
    def __init__(self):
        self.items = []
    def link(self, obj):
        self.items.append(obj)
        if obj not in bpy.data.objects._objects:
            bpy.data.objects._objects.append(obj)

class FakeCollection:
    def __init__(self):
        self.objects = FakeCollectionObjects()

class FakeMeshes:
    def __init__(self):
        self._items = []
    def new(self, name):
        m = FakeMesh(name)
        self._items.append(m)
        return m
    def remove(self, mesh):
        if mesh in self._items:
            self._items.remove(mesh)

class FakeObjects:
    def __init__(self):
        self._objects = []
    def new(self, name, data):
        obj = FakeObject(name, data)
        data.users += 1
        return obj
    def get(self, name):
        for o in self._objects:
            if o.name == name:
                return o
        return None
    def remove(self, obj, do_unlink=True):
        if obj in self._objects:
            self._objects.remove(obj)
        if obj.data is not None:
            obj.data.users = max(0, obj.data.users - 1)

class FakeMaterials(dict):
    def new(self, name):
        m = FakeMaterial(name)
        self[name] = m
        return m
    def get(self, name):
        return dict.get(self, name, None)

class FakeMaterial(dict):
    def __init__(self, name):
        super().__init__()
        self.name = name

class FakeArmatures:
    def __init__(self):
        self._items = []
    def new(self, name):
        a = FakeArmatureData(name)
        self._items.append(a)
        return a
    def remove(self, arm):
        if arm in self._items:
            self._items.remove(arm)

class FakeData:
    def __init__(self):
        self.meshes = FakeMeshes()
        self.objects = FakeObjects()
        self.materials = FakeMaterials()
        self.armatures = FakeArmatures()

class FakeOpsObject:
    def mode_set(self, mode="OBJECT"):
        pass

class FakeViewLayer:
    def __init__(self):
        self.objects = types.SimpleNamespace(active=None)

class FakeContext:
    def __init__(self):
        self.collection = FakeCollection()
        self.scene = types.SimpleNamespace(collection=self.collection)
        self.view_layer = FakeViewLayer()
        self.selected_objects = []
        self.object = None

bpy = types.ModuleType("bpy")
bpy.data = FakeData()
bpy.context = FakeContext()
bpy.ops = types.SimpleNamespace(object=FakeOpsObject())
sys.modules["bpy"] = bpy

repo = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(repo / "Tools" / "Blender" / "io_import_scene_ueviewer"))
sys.path.insert(0, str(repo / "Tools" / "Blender" / "tests"))
import test_ueformat_reader as tue
import ueformat_import as ui

# Build a synthetic skeletal model with 2 LODs, skeleton, weights, morphs, UVs/colors.
data = tue.make_uemodel(
    name="SK_Stub", path="/Game/Stub/SK_Stub",
    lods=[tue.make_lod("LOD0", True), tue.make_lod("LOD1", True)],
    skeleton=tue.make_skeleton(True),
)
with tempfile.TemporaryDirectory() as td:
    path = Path(td) / "SK_Stub.uemodel"
    path.write_bytes(data)
    ctx = FakeContext()
    new_objs, mesh_objs, arm = ui.import_uemodel_file(
        ctx, str(path), scale=0.01, auto_setup_materials=False
    )
    assert len(mesh_objs) == 1, mesh_objs
    mesh_obj = mesh_objs[0]
    mesh = mesh_obj.data
    assert len(mesh.vertices) == 4, len(mesh.vertices)
    assert len(mesh.polygons) == 2, len(mesh.polygons)
    # Coordinate conversion + winding reversal check on first triangle.
    v0 = mesh.vertices[0].co
    assert abs(v0[0] - 0.02) < 1e-5 and abs(v0[1] - (-0.01)) < 1e-5 and abs(v0[2] - 0.03) < 1e-5, v0
    assert mesh.polygons[0].vertices == (0, 2, 1), mesh.polygons[0].vertices
    assert len(mesh.uv_layers) == 2, len(mesh.uv_layers)
    assert abs(mesh.uv_layers[0].data[0].uv[1] - 0.0) < 1e-5  # V flipped: 1-1
    assert len(mesh.color_attributes) == 1
    assert len(mesh.materials) == 2
    assert len(mesh.shape_keys.key_blocks) == 3, len(mesh.shape_keys.key_blocks)
    assert arm is not None
    assert len(arm.data.edit_bones) == 3, len(arm.data.edit_bones)
    assert mesh_obj.parent is arm
    assert len(mesh_obj.modifiers) == 1 and mesh_obj.modifiers[0].object is arm
    assert len(mesh_obj.vertex_groups) == 3, [vg.name for vg in mesh_obj.vertex_groups]
    assert mesh_obj.vertex_groups[0].weights.get(0) is not None
    assert len(new_objs) == 2

    # Degenerate triangle in section 0 must not shift section 1 material assignment.
    vertices = tue.i32(4) + tue.vec3(0, 0, 0) + tue.vec3(1, 0, 0) + tue.vec3(0, 1, 0) + tue.vec3(0, 0, 1)
    indices = tue.i32(6) + tue.u32(0) + tue.u32(0) + tue.u32(1) + tue.u32(0) + tue.u32(2) + tue.u32(3)
    materials = tue.i32(2)
    materials += tue.pstr("MatA") + tue.pstr("") + tue.i32(0) + tue.i32(1)
    materials += tue.pstr("MatB") + tue.pstr("") + tue.i32(3) + tue.i32(1)
    deg_attrs = tue.attrset([
        ("VERTICES", vertices), ("INDICES", indices), ("MATERIALS", materials),
    ])
    deg_lod = tue.pstr("LOD0") + deg_attrs
    deg_body = tue.attrset([("LODS", tue.i32(1) + deg_lod)])
    deg_data = tue.make_uemodel(name="SK_Deg", path="/Game/SK_Deg", body=deg_body)
    deg_path = Path(td) / "SK_Deg.uemodel"
    deg_path.write_bytes(deg_data)
    _, deg_meshes, _ = ui.import_uemodel_file(ctx, str(deg_path), scale=0.01, auto_setup_materials=False)
    deg_mesh = deg_meshes[0].data
    assert len(deg_mesh.polygons) == 1, len(deg_mesh.polygons)
    assert deg_mesh.polygons[0].material_index == 1, deg_mesh.polygons[0].material_index

    # Non-multiple-of-3 index buffers are rejected cleanly.
    bad_indices = tue.i32(4) + tue.u32(0) + tue.u32(1) + tue.u32(2) + tue.u32(3)
    bad_lod = tue.pstr("LOD0") + tue.attrset([
        ("VERTICES", vertices), ("INDICES", bad_indices), ("MATERIALS", materials),
    ])
    bad_data = tue.make_uemodel(name="SK_BadIdx", path="/Game/SK_BadIdx", body=tue.attrset([("LODS", tue.i32(1) + bad_lod)]))
    bad_path = Path(td) / "SK_BadIdx.uemodel"
    bad_path.write_bytes(bad_data)
    try:
        ui.import_uemodel_file(ctx, str(bad_path), scale=0.01, auto_setup_materials=False)
        raise AssertionError("expected ValueError for non-multiple-of-3 indices")
    except ValueError:
        pass

    print("IMPORT STUB SMOKE OK verts=", len(mesh.vertices), "faces=", len(mesh.polygons), "bones=", len(arm.data.edit_bones))

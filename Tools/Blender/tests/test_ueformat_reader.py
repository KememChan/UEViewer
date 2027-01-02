import gzip
import math
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ADDON_DIR = Path(__file__).resolve().parent.parent / "io_import_scene_ueviewer"
if str(ADDON_DIR) not in sys.path:
    sys.path.insert(0, str(ADDON_DIR))

import ueformat_reader as ue


def pstr(value):
    data = value.encode("utf-8") if isinstance(value, str) else bytes(value)
    return struct.pack("<i", len(data)) + data


def i32(value):
    return struct.pack("<i", value)


def u32(value):
    return struct.pack("<I", value)


def u16(value):
    return struct.pack("<H", value)


def u8(value):
    return struct.pack("<B", value)


def f32(value):
    return struct.pack("<f", value)


def vec3(x, y, z):
    return f32(x) + f32(y) + f32(z)


def quat(x, y, z, w):
    return f32(x) + f32(y) + f32(z) + f32(w)


def attrset(attrs):
    out = i32(len(attrs))
    for name, data in attrs:
        out += pstr(name) + i32(len(data)) + data
    return out


def make_lod(name="LOD0", with_skin=True):
    vertices = i32(4) + vec3(1, 2, 3) + vec3(4, 5, 6) + vec3(7, 8, 9) + vec3(10, 11, 12)
    normals = i32(4) + b"".join(f32(sign) + vec3(0, 0, 1) for sign in (1, -1, 1, -1))
    tangents = i32(4) + b"".join(vec3(1, 0, 0) for _ in range(4))
    uv0 = [(0.0, 1.0), (0.25, 0.5), (0.5, 0.75), (1.0, 0.0)]
    uv1 = [(0.1, 0.2), (0.3, 0.4), (0.5, 0.6), (0.7, 0.8)]
    texcoords = i32(2)
    for uv_name, uv_list in (("UV0", uv0), ("UV1", uv1)):
        texcoords += pstr(uv_name) + i32(len(uv_list))
        for u, v in uv_list:
            texcoords += f32(u) + f32(v)
    indices = i32(6) + u32(0) + u32(1) + u32(2) + u32(2) + u32(1) + u32(3)
    colors = i32(1) + pstr("COL0") + i32(4) + bytes([255, 0, 0, 255, 0, 255, 0, 128, 0, 0, 255, 64, 10, 20, 30, 40])
    materials = i32(2)
    materials += pstr("MI_One") + pstr("/Game/Mat/MI_One.MI_One") + i32(0) + i32(1)
    materials += pstr("MI_Two") + pstr("/Game/Mat/MI_Two.MI_Two") + i32(3) + i32(1)
    attrs = [
        ("VERTICES", vertices),
        ("NORMALS", normals),
        ("TANGENTS", tangents),
        ("TEXCOORDS", texcoords),
        ("INDICES", indices),
        ("VERTEXCOLORS", colors),
        ("MATERIALS", materials),
    ]
    if with_skin:
        weights = i32(5)
        weights += u16(0) + i32(0) + f32(1.0)
        weights += u16(1) + i32(0) + f32(0.5)
        weights += u16(0) + i32(1) + f32(1.0)
        weights += u16(2) + i32(2) + f32(0.25)
        weights += u16(1) + i32(3) + f32(0.75)
        attrs.append(("WEIGHTS", weights))
        morphs = i32(2)
        morphs += pstr("Smile") + i32(2)
        morphs += vec3(0.1, 0.2, 0.3) + vec3(0.0, 0.0, 1.0) + u32(1)
        morphs += vec3(0.4, 0.5, 0.6) + vec3(0.0, 1.0, 0.0) + u32(3)
        morphs += pstr("Blink") + i32(1)
        morphs += vec3(-0.1, 0.0, 0.0) + vec3(0.0, 0.0, -1.0) + u32(2)
        attrs.append(("MORPHTARGETS", morphs))
    return pstr(name) + attrset(attrs)


def make_skeleton(with_sockets=True):
    attrs = [
        ("METADATA", pstr("/Game/Char/Skeleton.Skeleton")),
    ]
    bones = i32(3)
    bones += pstr("Root") + i32(-1) + vec3(0, 0, 0) + quat(0, 0, 0, 1) + vec3(1, 1, 1)
    bones += pstr("Spine") + i32(0) + vec3(0, 0, 10) + quat(0, 0, 0, 1) + vec3(1, 1, 1)
    bones += pstr("Head") + i32(1) + vec3(0, 0, 20) + quat(0, 0.70710678, 0, 0.70710678) + vec3(1, 1, 1)
    attrs.append(("BONES", bones))
    if with_sockets:
        sockets = i32(1)
        sockets += pstr("HandSocket") + pstr("Head") + vec3(1, 2, 3) + quat(0, 0, 0, 1) + vec3(1, 2, 3)
        attrs.append(("SOCKETS", sockets))
        virtual_bones = i32(2)
        virtual_bones += pstr("Root") + pstr("Head") + pstr("VB_Head")
        virtual_bones += pstr("Spine") + pstr("Head") + pstr("VB_SpineHead")
        attrs.append(("VIRTUALBONES", virtual_bones))
    return attrset(attrs)


def attr_v9(name, count, payload):
    return pstr(name) + i32(count) + i32(len(payload)) + payload


def attrset_v9(attrs):
    return b"".join(attr_v9(name, count, payload) for name, count, payload in attrs)


def make_lod_v9(name="LOD0"):
    vertices = i32(2) + vec3(1, 2, 3) + vec3(4, 5, 6)
    normals = f32(1) + vec3(0, 0, 1) + f32(-1) + vec3(0, 1, 0)
    tangents = vec3(1, 0, 0) + vec3(0, 1, 0)
    texcoords = b"".join(
        i32(2) + f32(u0) + f32(v0) + f32(u1) + f32(v1)
        for u0, v0, u1, v1 in ((0.1, 0.2, 0.3, 0.4), (0.5, 0.6, 0.7, 0.8))
    )
    indices = u32(0) + u32(1) + u32(2)
    colors = pstr("COL0") + i32(2) + bytes([255, 0, 0, 255, 0, 255, 0, 128])
    materials = pstr("MI_One") + pstr("/Game/Mat/MI_One.MI_One") + i32(0) + i32(1)
    weights = u16(0) + i32(0) + f32(1.0)
    morphs = (
        pstr("Smile") + i32(1)
        + vec3(0.1, 0.2, 0.3) + vec3(0.0, 0.0, 1.0) + u32(1)
    )
    attrs = attrset_v9([
        ("VERTICES", 2, vertices[4:]),
        ("NORMALS", 2, normals),
        ("TANGENTS", 2, tangents),
        ("TEXCOORDS", 2, texcoords),
        ("INDICES", 3, indices),
        ("VERTEXCOLORS", 1, colors),
        ("MATERIALS", 1, materials),
        ("WEIGHTS", 1, weights),
        ("MORPHTARGETS", 1, morphs),
    ])
    return pstr(name) + i32(len(attrs)) + attrs


def make_skeleton_v9():
    meta = attr_v9("METADATA", 1, pstr("/Game/Char/Skeleton.Skeleton"))
    bone_root = pstr("Root") + i32(-1) + vec3(0, 0, 0) + quat(0, 0, 0, 1)
    bone_head = pstr("Head") + i32(0) + vec3(0, 0, 20) + quat(0, 0.70710678, 0, 0.70710678)
    bones = attr_v9("BONES", 2, bone_root + bone_head)
    sockets = attr_v9(
        "SOCKETS", 1,
        pstr("HandSocket") + pstr("Head") + vec3(1, 2, 3) + quat(0, 0, 0, 1) + vec3(1, 2, 3),
    )
    virtual_bones = attr_v9(
        "VIRTUALBONES", 1,
        pstr("Root") + pstr("Head") + pstr("VB_Head"),
    )
    return b"".join([meta, bones, sockets, virtual_bones])


def make_uemodel_v9(name="SK_V9"):
    lod = make_lod_v9("LOD0")
    lods = attr_v9("LODS", 1, lod)
    skeleton = attr_v9("SKELETON", 1, make_skeleton_v9())
    body = lods + skeleton
    return b"UEFORMAT" + pstr("UEMODEL") + u8(9) + pstr(name) + u8(0) + body



def zstd_compress(data):
    """Compress with whatever zstd route is available, or return None."""
    try:
        import zstandard
        return zstandard.ZstdCompressor().compress(data)
    except ImportError:
        pass
    try:
        from compression import zstd
        return zstd.compress(data)
    except ImportError:
        pass
    try:
        import ctypes
        import ctypes.util
        lib_name = ctypes.util.find_library("zstd")
        if not lib_name:
            return None
        lib = ctypes.CDLL(lib_name)
        lib.ZSTD_compressBound.restype = ctypes.c_size_t
        lib.ZSTD_compressBound.argtypes = [ctypes.c_size_t]
        lib.ZSTD_compress.restype = ctypes.c_size_t
        lib.ZSTD_compress.argtypes = [
            ctypes.c_void_p, ctypes.c_size_t,
            ctypes.c_void_p, ctypes.c_size_t, ctypes.c_int]
        lib.ZSTD_isError.restype = ctypes.c_uint
        lib.ZSTD_isError.argtypes = [ctypes.c_size_t]
        bound = lib.ZSTD_compressBound(len(data))
        dst = ctypes.create_string_buffer(bound)
        src_buf = ctypes.create_string_buffer(data, len(data))
        result = lib.ZSTD_compress(dst, bound, src_buf, len(data), 3)
        if lib.ZSTD_isError(result):
            return None
        return dst.raw[:result]
    except Exception:
        return None

def make_uemodel(name="SK_Test", path="/Game/Char/SK_Test.SK_Test", version=10, compress=False, body=None, lods=None, skeleton=None):
    if body is None:
        if lods is None:
            lods = [make_lod("LOD0", True), make_lod("LOD1", True)]
        lods_data = i32(len(lods)) + b"".join(lods)
        attrs = [("LODS", lods_data)]
        if skeleton is not None:
            attrs.append(("SKELETON", skeleton))
        body = attrset(attrs)
    out = b"UEFORMAT" + pstr("UEMODEL") + u8(version) + pstr(name) + pstr(path)
    if compress:
        comp = gzip.compress(body, mtime=0)
        out += u8(1) + pstr("GZIP") + i32(len(body)) + i32(len(comp)) + comp
    else:
        out += u8(0) + body
    return out


class TestUEModelReader(unittest.TestCase):
    def assertClose(self, actual, expected, places=5):
        self.assertAlmostEqual(actual, expected, places=places)

    def test_static_and_skeletal_structure(self):
        data = make_uemodel(name="SK_Hero", path="/Game/Hero/SK_Hero.SK_Hero", lods=[make_lod("LOD0", False)], skeleton=None)
        model = ue.parse_uemodel_bytes(data)
        self.assertEqual(model["name"], "SK_Hero")
        self.assertEqual(model["path"], "/Game/Hero/SK_Hero.SK_Hero")
        self.assertEqual(model["version"], 10)
        self.assertFalse(model["compressed"])
        self.assertIsNone(model["skeleton"])
        self.assertEqual(len(model["lods"]), 1)
        lod = model["lods"][0]
        self.assertEqual(lod["name"], "LOD0")
        self.assertEqual(len(lod["vertices"]), 4)
        self.assertEqual(lod["vertices"][1], (4.0, 5.0, 6.0))
        self.assertEqual(lod["vertices"][3], (10.0, 11.0, 12.0))
        self.assertEqual(len(lod["normals"]), 4)
        self.assertEqual(lod["normals"][0], (1.0, 0.0, 0.0, 1.0))
        self.assertEqual(lod["normals"][1], (-1.0, 0.0, 0.0, 1.0))
        self.assertEqual(lod["tangents"][0], (1.0, 0.0, 0.0))
        self.assertEqual([uv[0] for uv in lod["uv_sets"]], ["UV0", "UV1"])
        self.assertEqual(lod["uv_sets"][0][1][2], (0.5, 0.75))
        self.assertAlmostEqual(lod["uv_sets"][1][1][3][0], 0.7, places=5)
        self.assertAlmostEqual(lod["uv_sets"][1][1][3][1], 0.8, places=5)
        self.assertEqual(lod["indices"], [0, 1, 2, 2, 1, 3])
        self.assertEqual(lod["colors"][0][0], "COL0")
        self.assertEqual(lod["colors"][0][1][1], (0, 255, 0, 128))
        self.assertEqual(lod["materials"], [
            ("MI_One", "/Game/Mat/MI_One.MI_One", 0, 1),
            ("MI_Two", "/Game/Mat/MI_Two.MI_Two", 3, 1),
        ])
        self.assertEqual(lod["weights"], [])
        self.assertEqual(lod["morph_targets"], [])

        data2 = make_uemodel(lods=[make_lod("LOD0", True), make_lod("LOD1", True)], skeleton=make_skeleton(True))
        model2 = ue.parse_uemodel_bytes(data2)
        self.assertEqual(len(model2["lods"]), 2)
        self.assertEqual([l["name"] for l in model2["lods"]], ["LOD0", "LOD1"])
        lod0 = model2["lods"][0]
        self.assertEqual(len(lod0["weights"]), 5)
        self.assertEqual(lod0["weights"][1][0], 1)
        self.assertEqual(lod0["weights"][1][1], 0)
        self.assertAlmostEqual(lod0["weights"][1][2], 0.5)
        self.assertEqual(len(lod0["morph_targets"]), 2)
        mt = lod0["morph_targets"][0]
        self.assertEqual(mt["name"], "Smile")
        for actual, expected in zip(mt["vertices"][0][0], (0.1, 0.2, 0.3)):
            self.assertAlmostEqual(actual, expected, places=5)
        self.assertEqual(mt["vertices"][0][1], (0.0, 0.0, 1.0))
        self.assertEqual(mt["vertices"][0][2], 1)
        skel = model2["skeleton"]
        self.assertEqual(skel["metadata"], "/Game/Char/Skeleton.Skeleton")
        self.assertEqual(len(skel["bones"]), 3)
        self.assertEqual(skel["bones"][0]["name"], "Root")
        self.assertEqual(skel["bones"][0]["parent_index"], -1)
        self.assertEqual(skel["bones"][1]["name"], "Spine")
        self.assertEqual(skel["bones"][1]["parent_index"], 0)
        self.assertEqual(skel["bones"][2]["position"], (0.0, 0.0, 20.0))
        self.assertAlmostEqual(skel["bones"][2]["rotation"][1], 0.70710678, places=5)
        self.assertEqual(skel["bones"][2]["scale"], (1.0, 1.0, 1.0))
        self.assertEqual(len(skel["sockets"]), 1)
        self.assertEqual(skel["sockets"][0]["name"], "HandSocket")
        self.assertEqual(skel["sockets"][0]["bone"], "Head")
        self.assertEqual(skel["sockets"][0]["position"], (1.0, 2.0, 3.0))
        self.assertEqual(skel["sockets"][0]["scale"], (1.0, 2.0, 3.0))
        self.assertEqual(skel["virtual_bones"], [("Root", "Head", "VB_Head"), ("Spine", "Head", "VB_SpineHead")])

    def test_version_9_layout(self):
        model = ue.parse_uemodel_bytes(make_uemodel_v9())
        self.assertEqual(model["name"], "SK_V9")
        self.assertEqual(model["path"], "")
        self.assertEqual(model["version"], 9)
        self.assertFalse(model["compressed"])
        lod = model["lods"][0]
        self.assertEqual(lod["name"], "LOD0")
        self.assertEqual(lod["vertices"], [(1.0, 2.0, 3.0), (4.0, 5.0, 6.0)])
        self.assertEqual(lod["normals"], [(1.0, 0.0, 0.0, 1.0), (-1.0, 0.0, 1.0, 0.0)])
        self.assertEqual(lod["tangents"], [(1.0, 0.0, 0.0), (0.0, 1.0, 0.0)])
        self.assertEqual([uv[0] for uv in lod["uv_sets"]], ["UV0", "UV1"])
        for actual, expected in zip(lod["uv_sets"][0][1], ((0.1, 0.2), (0.3, 0.4))):
            self.assertAlmostEqual(actual[0], expected[0], places=5)
            self.assertAlmostEqual(actual[1], expected[1], places=5)
        self.assertAlmostEqual(lod["uv_sets"][1][1][1][1], 0.8, places=5)
        self.assertEqual(lod["indices"], [0, 1, 2])
        self.assertEqual(lod["colors"][0][0], "COL0")
        self.assertEqual(lod["colors"][0][1][1], (0, 255, 0, 128))
        self.assertEqual(lod["materials"], [
            ("MI_One", "/Game/Mat/MI_One.MI_One", 0, 1),
        ])
        self.assertEqual(lod["weights"], [(0, 0, 1.0)])
        self.assertEqual(len(lod["morph_targets"]), 1)
        morph = lod["morph_targets"][0]
        self.assertEqual(morph["name"], "Smile")
        self.assertEqual(morph["vertices"][0][2], 1)

        skeleton = model["skeleton"]
        self.assertEqual(skeleton["metadata"], "/Game/Char/Skeleton.Skeleton")
        self.assertEqual(len(skeleton["bones"]), 2)
        self.assertEqual(skeleton["bones"][0]["name"], "Root")
        self.assertEqual(skeleton["bones"][0]["scale"], (1.0, 1.0, 1.0))
        self.assertEqual(skeleton["bones"][1]["parent_index"], 0)
        self.assertEqual(skeleton["bones"][1]["position"], (0.0, 0.0, 20.0))
        self.assertEqual(skeleton["sockets"][0]["name"], "HandSocket")
        self.assertEqual(skeleton["sockets"][0]["scale"], (1.0, 2.0, 3.0))
        self.assertEqual(skeleton["virtual_bones"], [("Root", "Head", "VB_Head")])

    def test_compressed_variant(self):
        body = attrset([("LODS", i32(1) + make_lod("LOD0", True)), ("SKELETON", make_skeleton(False))])
        plain = ue.parse_uemodel_bytes(make_uemodel(body=body, compress=False))
        comp = ue.parse_uemodel_bytes(make_uemodel(body=body, compress=True))
        self.assertTrue(comp["compressed"])
        self.assertFalse(plain["compressed"])
        self.assertEqual(comp["lods"], plain["lods"])
        self.assertEqual(comp["skeleton"], plain["skeleton"])

    def test_zstd_compressed_variant(self):
        body = attrset([("LODS", i32(1) + make_lod("LOD0", True)), ("SKELETON", make_skeleton(False))])
        comp = zstd_compress(body)
        if comp is None:
            self.skipTest("no zstd compressor available")
        data = (
            b"UEFORMAT" + pstr("UEMODEL") + u8(10)
            + pstr("R2T1AnnaMd10011") + pstr("/Game/WuWa/R2T1AnnaMd10011")
            + u8(1) + pstr("ZSTD") + i32(len(body)) + i32(len(comp)) + comp
        )
        model = ue.parse_uemodel_bytes(data)
        plain = ue.parse_uemodel_bytes(make_uemodel(body=body, compress=False))
        self.assertTrue(model["compressed"])
        self.assertEqual(model["name"], "R2T1AnnaMd10011")
        self.assertEqual(model["lods"], plain["lods"])
        self.assertEqual(model["skeleton"], plain["skeleton"])
        # Corrupt ZSTD and size mismatch raise clean errors.
        comp_prefix = b"UEFORMAT" + pstr("UEMODEL") + u8(10) + pstr("N") + pstr("P")
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(
                comp_prefix + u8(1) + pstr("ZSTD") + i32(100) + i32(4) + b"abcd")
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(
                comp_prefix + u8(1) + pstr("ZSTD")
                + i32(len(body) + 5) + i32(len(comp)) + comp)
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(
                comp_prefix + u8(1) + pstr("ZSTD")
                + i32(16) + i32(len(comp)) + comp)

    def test_read_file(self):
        data = make_uemodel(lods=[make_lod("LOD0", False)])
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "test.uemodel"
            path.write_bytes(data)
            model = ue.read_uemodel(str(path))
            self.assertEqual(model["name"], "SK_Test")
            self.assertEqual(len(model["lods"]), 1)

    def test_errors(self):
        good = make_uemodel(lods=[make_lod("LOD0", True)], skeleton=make_skeleton(True))
        # bad magic / identifier / version
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(b"BADMAGIC" + good[8:])
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(b"UEFORMAT" + pstr("NOTMODEL") + good[8 + 4 + 7:])
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(make_uemodel(version=8))
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(b"UEFORMAT")
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(good[:20])
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(good[:-10])
        # invalid compressed flag / method and corrupt GZIP
        badflag = bytearray(good)
        # find compressed flag by rebuilding simpler: magic + pstr identifier + version + name + path
        comp_prefix = b"UEFORMAT" + pstr("UEMODEL") + u8(10) + pstr("N") + pstr("P")
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(comp_prefix + u8(2))
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(comp_prefix + u8(1) + pstr("LZ4") + i32(4) + i32(4) + b"abcd")
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(comp_prefix + u8(1) + pstr("GZIP") + i32(100) + i32(4) + b"abcd")
        # uncompressed size mismatch
        body = attrset([])
        gz = gzip.compress(body)
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(comp_prefix + u8(1) + pstr("GZIP") + i32(len(body) + 5) + i32(len(gz)) + gz)
        # negative/oversized string and attribute counts
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(b"UEFORMAT" + i32(-1))
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(b"UEFORMAT" + i32(0x7FFFFFFF) + b"abc")
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(comp_prefix + u8(0) + i32(-5))
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(comp_prefix + u8(0) + i32(1) + pstr("LODS") + i32(0x7FFFFFFF) + b"x")
        # attr data size beyond end
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(comp_prefix + u8(0) + i32(1) + pstr("LODS") + i32(100) + b"short")
        # oversized nested counts
        bad_lod_attr = attrset([("VERTICES", i32(0x7FFFFFFF) + vec3(0, 0, 0))])
        bad_lods = i32(1) + pstr("LOD0") + bad_lod_attr
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(make_uemodel(body=attrset([("LODS", bad_lods)])))
        bad_weights_lod = attrset([("VERTICES", i32(0)), ("WEIGHTS", i32(0x7FFFFFFF))])
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(make_uemodel(body=attrset([("LODS", i32(1) + pstr("LOD0") + bad_weights_lod)])))
        # truncated nested data
        trunc_lod = attrset([("VERTICES", i32(2) + vec3(0, 0, 0))])
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(make_uemodel(body=attrset([("LODS", i32(1) + pstr("LOD0") + trunc_lod)])))
        # bad utf8 string
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(b"UEFORMAT" + pstr("UEMODEL") + u8(10) + pstr(b"\xff\xfe") + pstr("P") + u8(0))
        # invalid file path
        with self.assertRaises(OSError):
            ue.read_uemodel("definitely_missing_file.uemodel")

    def test_gzip_bomb_and_trailing_data(self):
        comp_prefix = b"UEFORMAT" + pstr("UEMODEL") + u8(10) + pstr("N") + pstr("P")
        huge = b"A" * 2000000
        gz_big = gzip.compress(huge, mtime=0)
        # Declares a tiny uncompressed size but the stream expands far beyond it.
        data = comp_prefix + u8(1) + pstr("GZIP") + i32(16) + i32(len(gz_big)) + gz_big
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(data)
        body = attrset([])
        gz = gzip.compress(body, mtime=0)
        # Trailing bytes after the declared compressed body.
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(comp_prefix + u8(1) + pstr("GZIP") + i32(len(body)) + i32(len(gz)) + gz + b"X")
        # Trailing bytes inside the compressed_size range.
        with self.assertRaises(ue.UEModelFormatError):
            ue.parse_uemodel_bytes(comp_prefix + u8(1) + pstr("GZIP") + i32(len(body)) + i32(len(gz) + 1) + gz + b"X")

    def test_optional_real_uemodel_if_present(self):
        candidates = list(Path(__file__).resolve().parents[3].glob("scratch/**/*.uemodel"))
        # Avoid walking a huge tree if there are none; glob is scoped to the repo scratch folder.
        if not candidates:
            self.skipTest("no local scratch .uemodel fixture")
        model = ue.read_uemodel(str(candidates[0]))
        self.assertEqual(model["version"], 10)
        self.assertTrue(isinstance(model["lods"], list))

    def test_pure_module_does_not_import_bpy(self):
        self.assertNotIn("bpy", sys.modules)


if __name__ == "__main__":
    unittest.main()

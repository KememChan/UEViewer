# -*- coding: utf-8 -*-
"""Pure-Python reader for UEFormat v9/v10 .uemodel files.

No bpy dependency: this parser can be unit-tested with system Python and used
by the Blender importer for static/skeletal meshes, skeletons, weights,
materials, UV sets, vertex colors and morph targets.
"""

from __future__ import annotations

import struct
import zlib

UEMODEL_VERSION = 10
SUPPORTED_UEMODEL_VERSIONS = (9, 10)
MAGIC = b"UEFORMAT"
IDENTIFIER = "UEMODEL"

MAX_STRING_BYTES = 64 * 1024 * 1024
MAX_ATTR_COUNT = 4096
MAX_LOD_COUNT = 4096
MAX_UV_SETS = 64
MAX_COLOR_CHANNELS = 64
MAX_DECOMPRESSED_BYTES = 512 * 1024 * 1024
MAX_ELEMENT_COUNT = 50_000_000


class UEModelFormatError(ValueError):
    """Raised for malformed, truncated or unsupported .uemodel data."""


class _Reader:
    def __init__(self, data):
        self.data = bytes(data)
        self.offset = 0
        self.size = len(self.data)

    def remaining(self):
        return self.size - self.offset

    def ensure(self, count, what="data"):
        if count < 0:
            raise UEModelFormatError("negative size while reading %s" % what)
        if count > self.remaining():
            raise UEModelFormatError(
                "truncated %s: need %d byte(s), %d remaining" % (what, count, self.remaining())
            )

    def read(self, count, what="data"):
        self.ensure(count, what)
        start = self.offset
        self.offset += count
        return self.data[start:self.offset]

    def u8(self, what="u8"):
        self.ensure(1, what)
        value = self.data[self.offset]
        self.offset += 1
        return value

    def u16(self, what="u16"):
        self.ensure(2, what)
        value = struct.unpack_from("<H", self.data, self.offset)[0]
        self.offset += 2
        return value

    def i32(self, what="int32"):
        self.ensure(4, what)
        value = struct.unpack_from("<i", self.data, self.offset)[0]
        self.offset += 4
        return value

    def u32(self, what="uint32"):
        self.ensure(4, what)
        value = struct.unpack_from("<I", self.data, self.offset)[0]
        self.offset += 4
        return value

    def f32(self, what="float32"):
        self.ensure(4, what)
        value = struct.unpack_from("<f", self.data, self.offset)[0]
        self.offset += 4
        return value

    def string(self, what="string"):
        length = self.i32(what + " length")
        if length < 0:
            raise UEModelFormatError("negative %s length %d" % (what, length))
        if length > MAX_STRING_BYTES:
            raise UEModelFormatError("%s length %d exceeds limit" % (what, length))
        raw = self.read(length, what)
        try:
            return raw.decode("utf-8")
        except UnicodeDecodeError as error:
            raise UEModelFormatError("invalid UTF-8 in %s: %s" % (what, error))


def _read_count(reader, min_size, max_count, what):
    count = reader.i32(what + " count")
    if count < 0:
        raise UEModelFormatError("negative %s count %d" % (what, count))
    if count > max_count:
        raise UEModelFormatError("%s count %d exceeds limit %d" % (what, count, max_count))
    if min_size > 0 and count * min_size > reader.remaining():
        raise UEModelFormatError(
            "%s count %d does not fit in %d remaining byte(s)" % (what, count, reader.remaining())
        )
    return count


def _parse_attrset(reader, context="attribute set"):
    count = _read_count(reader, 8, MAX_ATTR_COUNT, context + " attribute")
    attrs = {}
    for _ in range(count):
        name = reader.string(context + " attribute name")
        size = reader.i32(context + " attribute size")
        if size < 0:
            raise UEModelFormatError("negative size %d for %s attribute %s" % (size, context, name))
        if size > reader.remaining():
            raise UEModelFormatError(
                "truncated %s attribute %s: need %d, %d remaining"
                % (context, name, size, reader.remaining())
            )
        attrs[name] = reader.read(size, context + " attribute " + name)
    return attrs


def _parse_vertices(data):
    reader = _Reader(data)
    count = _read_count(reader, 12, MAX_ELEMENT_COUNT, "VERTICES")
    return [
        (reader.f32("vertex x"), reader.f32("vertex y"), reader.f32("vertex z"))
        for _ in range(count)
    ]


def _parse_normals(data):
    reader = _Reader(data)
    count = _read_count(reader, 16, MAX_ELEMENT_COUNT, "NORMALS")
    result = []
    for _ in range(count):
        sign = reader.f32("normal sign")
        x = reader.f32("normal x")
        y = reader.f32("normal y")
        z = reader.f32("normal z")
        result.append((sign, x, y, z))
    return result


def _parse_tangents(data):
    reader = _Reader(data)
    count = _read_count(reader, 12, MAX_ELEMENT_COUNT, "TANGENTS")
    return [
        (reader.f32("tangent x"), reader.f32("tangent y"), reader.f32("tangent z"))
        for _ in range(count)
    ]


def _parse_texcoords(data):
    reader = _Reader(data)
    set_count = _read_count(reader, 8, MAX_UV_SETS, "TEXCOORDS set")
    result = []
    for _ in range(set_count):
        name = reader.string("UV set name")
        count = _read_count(reader, 8, MAX_ELEMENT_COUNT, "TEXCOORDS UV")
        uv_list = []
        for _ in range(count):
            uv_list.append((reader.f32("UV u"), reader.f32("UV v")))
        result.append((name, uv_list))
    return result


def _parse_indices(data):
    reader = _Reader(data)
    count = _read_count(reader, 4, MAX_ELEMENT_COUNT, "INDICES")
    return [reader.u32("index") for _ in range(count)]


def _parse_vertexcolors(data):
    reader = _Reader(data)
    channel_count = _read_count(reader, 8, MAX_COLOR_CHANNELS, "VERTEXCOLORS channel")
    result = []
    for _ in range(channel_count):
        name = reader.string("vertex color channel name")
        count = _read_count(reader, 4, MAX_ELEMENT_COUNT, "VERTEXCOLORS vertex")
        colors = []
        for _ in range(count):
            rgba = reader.read(4, "vertex color")
            colors.append((rgba[0], rgba[1], rgba[2], rgba[3]))
        result.append((name, colors))
    return result


def _parse_materials(data):
    reader = _Reader(data)
    count = _read_count(reader, 8, MAX_ELEMENT_COUNT, "MATERIALS")
    result = []
    for _ in range(count):
        name = reader.string("material name")
        path = reader.string("material path")
        first_index = reader.i32("material first index")
        num_faces = reader.i32("material face count")
        result.append((name, path, first_index, num_faces))
    return result


def _parse_weights(data):
    reader = _Reader(data)
    count = _read_count(reader, 10, MAX_ELEMENT_COUNT, "WEIGHTS")
    result = []
    for _ in range(count):
        bone_index = reader.u16("weight bone index")
        vertex_index = reader.i32("weight vertex index")
        weight = reader.f32("weight value")
        result.append((bone_index, vertex_index, weight))
    return result


def _parse_morph_targets(data):
    reader = _Reader(data)
    count = _read_count(reader, 8, MAX_ELEMENT_COUNT, "MORPHTARGETS")
    result = []
    for _ in range(count):
        name = reader.string("morph target name")
        vertex_count = _read_count(reader, 28, MAX_ELEMENT_COUNT, "MORPHTARGETS vertex")
        vertices = []
        for _ in range(vertex_count):
            pos_delta = (
                reader.f32("morph position x"),
                reader.f32("morph position y"),
                reader.f32("morph position z"),
            )
            normal_delta = (
                reader.f32("morph normal x"),
                reader.f32("morph normal y"),
                reader.f32("morph normal z"),
            )
            vertex_index = reader.u32("morph vertex index")
            vertices.append((pos_delta, normal_delta, vertex_index))
        result.append({"name": name, "vertices": vertices})
    return result


def _parse_lods(data):
    reader = _Reader(data)
    lod_count = _read_count(reader, 8, MAX_LOD_COUNT, "LODS")
    lods = []
    for _ in range(lod_count):
        lod_name = reader.string("LOD name")
        attrs = _parse_attrset(reader, "LOD")
        lod = {
            "name": lod_name,
            "vertices": _parse_vertices(attrs["VERTICES"]) if "VERTICES" in attrs else [],
            "normals": _parse_normals(attrs["NORMALS"]) if "NORMALS" in attrs else [],
            "tangents": _parse_tangents(attrs["TANGENTS"]) if "TANGENTS" in attrs else [],
            "uv_sets": _parse_texcoords(attrs["TEXCOORDS"]) if "TEXCOORDS" in attrs else [],
            "indices": _parse_indices(attrs["INDICES"]) if "INDICES" in attrs else [],
            "colors": _parse_vertexcolors(attrs["VERTEXCOLORS"]) if "VERTEXCOLORS" in attrs else [],
            "materials": _parse_materials(attrs["MATERIALS"]) if "MATERIALS" in attrs else [],
            "weights": _parse_weights(attrs["WEIGHTS"]) if "WEIGHTS" in attrs else [],
            "morph_targets": _parse_morph_targets(attrs["MORPHTARGETS"]) if "MORPHTARGETS" in attrs else [],
        }
        lods.append(lod)
    return lods


def _parse_bones(data, with_scale=True):
    reader = _Reader(data)
    min_bone_size = 48 if with_scale else 40
    count = _read_count(reader, min_bone_size, MAX_ELEMENT_COUNT, "BONES")
    bones = []
    for _ in range(count):
        name = reader.string("bone name")
        parent_index = reader.i32("bone parent index")
        position = (reader.f32("bone x"), reader.f32("bone y"), reader.f32("bone z"))
        rotation = (
            reader.f32("bone qx"),
            reader.f32("bone qy"),
            reader.f32("bone qz"),
            reader.f32("bone qw"),
        )
        if with_scale:
            scale = (reader.f32("bone sx"), reader.f32("bone sy"), reader.f32("bone sz"))
        else:
            # Version 9 stored only position and rotation per bone.
            scale = (1.0, 1.0, 1.0)
        bones.append({
            "name": name,
            "parent_index": parent_index,
            "position": position,
            "rotation": rotation,
            "scale": scale,
        })
    return bones


def _parse_sockets(data):
    reader = _Reader(data)
    count = _read_count(reader, 48, MAX_ELEMENT_COUNT, "SOCKETS")
    sockets = []
    for _ in range(count):
        name = reader.string("socket name")
        bone = reader.string("socket bone")
        position = (reader.f32("socket x"), reader.f32("socket y"), reader.f32("socket z"))
        rotation = (
            reader.f32("socket qx"),
            reader.f32("socket qy"),
            reader.f32("socket qz"),
            reader.f32("socket qw"),
        )
        scale = (reader.f32("socket sx"), reader.f32("socket sy"), reader.f32("socket sz"))
        sockets.append({
            "name": name,
            "bone": bone,
            "position": position,
            "rotation": rotation,
            "scale": scale,
        })
    return sockets


def _parse_virtual_bones(data):
    reader = _Reader(data)
    count = _read_count(reader, 12, MAX_ELEMENT_COUNT, "VIRTUALBONES")
    result = []
    for _ in range(count):
        source = reader.string("virtual bone source")
        target = reader.string("virtual bone target")
        name = reader.string("virtual bone name")
        result.append((source, target, name))
    return result


def _parse_skeleton(data):
    reader = _Reader(data)
    attrs = _parse_attrset(reader, "SKELETON")
    metadata = None
    if "METADATA" in attrs:
        metadata = _Reader(attrs["METADATA"]).string("skeleton metadata")
    bones = _parse_bones(attrs["BONES"]) if "BONES" in attrs else []
    sockets = _parse_sockets(attrs["SOCKETS"]) if "SOCKETS" in attrs else []
    virtual_bones = _parse_virtual_bones(attrs["VIRTUALBONES"]) if "VIRTUALBONES" in attrs else []
    return {
        "metadata": metadata,
        "bones": bones,
        "sockets": sockets,
        "virtual_bones": virtual_bones,
    }


def _prepend_i32(value):
    return struct.pack("<i", value)


def _parse_attrset_v9(data, context="attribute set"):
    """Parse a v9 attribute stream.

    Version 9 stores attributes sequentially until the enclosing container's
    byte size is exhausted.  Unlike v10 there is no attribute count, and each
    attribute carries both its element count and payload byte size.
    """
    reader = _Reader(data)
    attrs = {}
    while reader.remaining() > 0:
        name = reader.string(context + " attribute name")
        count = reader.i32(context + " attribute count")
        size = reader.i32(context + " attribute size")
        if count < 0:
            raise UEModelFormatError(
                "negative %s attribute %s count %d" % (context, name, count)
            )
        if size < 0:
            raise UEModelFormatError(
                "negative size %d for %s attribute %s" % (size, context, name)
            )
        if size > reader.remaining():
            raise UEModelFormatError(
                "truncated %s attribute %s: need %d, %d remaining"
                % (context, name, size, reader.remaining())
            )
        attrs[name] = (count, reader.read(size, context + " attribute " + name))
    return attrs


def _parse_counted_v9(attrs, name, parser):
    if name not in attrs:
        return []
    count, payload = attrs[name]
    return parser(_prepend_i32(count) + payload)


def _parse_texcoords_v9(entry):
    set_count, data = entry
    if set_count > MAX_UV_SETS:
        raise UEModelFormatError(
            "TEXCOORDS set count %d exceeds limit %d" % (set_count, MAX_UV_SETS)
        )
    reader = _Reader(data)
    result = []
    for set_index in range(set_count):
        count = _read_count(reader, 8, MAX_ELEMENT_COUNT, "TEXCOORDS UV")
        uv_list = []
        for _ in range(count):
            uv_list.append((reader.f32("UV u"), reader.f32("UV v")))
        result.append(("UV%d" % set_index, uv_list))
    return result


def _parse_lods_v9(entry):
    lod_count, data = entry
    if lod_count > MAX_LOD_COUNT:
        raise UEModelFormatError(
            "LODS count %d exceeds limit %d" % (lod_count, MAX_LOD_COUNT)
        )
    reader = _Reader(data)
    lods = []
    for _ in range(lod_count):
        lod_name = reader.string("LOD name")
        attrset_size = reader.i32("LOD attribute set size")
        if attrset_size < 0:
            raise UEModelFormatError(
                "negative LOD attribute set size %d" % attrset_size
            )
        attrs = _parse_attrset_v9(
            reader.read(attrset_size, "LOD attribute set"), "LOD"
        )
        lods.append({
            "name": lod_name,
            "vertices": _parse_counted_v9(attrs, "VERTICES", _parse_vertices),
            "normals": _parse_counted_v9(attrs, "NORMALS", _parse_normals),
            "tangents": _parse_counted_v9(attrs, "TANGENTS", _parse_tangents),
            "uv_sets": _parse_texcoords_v9(attrs["TEXCOORDS"]) if "TEXCOORDS" in attrs else [],
            "indices": _parse_counted_v9(attrs, "INDICES", _parse_indices),
            "colors": _parse_counted_v9(attrs, "VERTEXCOLORS", _parse_vertexcolors),
            "materials": _parse_counted_v9(attrs, "MATERIALS", _parse_materials),
            "weights": _parse_counted_v9(attrs, "WEIGHTS", _parse_weights),
            "morph_targets": _parse_counted_v9(attrs, "MORPHTARGETS", _parse_morph_targets),
        })
    if reader.remaining() != 0:
        raise UEModelFormatError("trailing data in v9 LODS attribute")
    return lods


def _parse_skeleton_v9(entry):
    _, data = entry
    attrs = _parse_attrset_v9(data, "SKELETON")
    metadata = None
    if "METADATA" in attrs:
        metadata = _Reader(attrs["METADATA"][1]).string("skeleton metadata")
    return {
        "metadata": metadata,
        "bones": _parse_counted_v9(
            attrs, "BONES", lambda payload: _parse_bones(payload, with_scale=False)
        ),
        "sockets": _parse_counted_v9(attrs, "SOCKETS", _parse_sockets),
        "virtual_bones": _parse_counted_v9(attrs, "VIRTUALBONES", _parse_virtual_bones),
    }


def _parse_body_v9(data):
    attrs = _parse_attrset_v9(data, "root")
    lods = _parse_lods_v9(attrs["LODS"]) if "LODS" in attrs else []
    skeleton = _parse_skeleton_v9(attrs["SKELETON"]) if "SKELETON" in attrs else None
    return lods, skeleton



def _decompress_zstd(compressed_data, uncompressed_size):
    """Decompress a ZSTD body, bounded to the declared size.

    Blender ships the ``zstandard`` module, which is the primary route
    inside the add-on. Python 3.14+ ``compression.zstd`` and a system
    libzstd (via ctypes) are fallbacks for running the reader outside
    Blender.
    """
    limit = uncompressed_size + 1
    try:
        import io

        import zstandard
    except ImportError:
        zstandard = None
    if zstandard is not None:
        try:
            reader = zstandard.ZstdDecompressor().stream_reader(
                io.BytesIO(compressed_data))
            body = reader.read(limit)
            extra = reader.read(1) if len(body) == limit else b""
        except Exception as error:
            raise UEModelFormatError("invalid ZSTD body: %s" % error)
        if extra or len(body) > uncompressed_size:
            raise UEModelFormatError("ZSTD body exceeds declared size")
        return body
    try:
        from compression import zstd as _stdlib_zstd
    except ImportError:
        _stdlib_zstd = None
    if _stdlib_zstd is not None:
        try:
            body = _stdlib_zstd.decompress(compressed_data)
        except Exception as error:
            raise UEModelFormatError("invalid ZSTD body: %s" % error)
        if len(body) > uncompressed_size:
            raise UEModelFormatError("ZSTD body exceeds declared size")
        return body
    try:
        import ctypes
        import ctypes.util

        lib_name = ctypes.util.find_library("zstd")
        lib = ctypes.CDLL(lib_name) if lib_name else None
    except Exception:
        lib = None
    if lib is not None:
        lib.ZSTD_decompress.restype = ctypes.c_size_t
        lib.ZSTD_decompress.argtypes = [
            ctypes.c_void_p, ctypes.c_size_t,
            ctypes.c_void_p, ctypes.c_size_t]
        lib.ZSTD_isError.restype = ctypes.c_uint
        lib.ZSTD_isError.argtypes = [ctypes.c_size_t]
        lib.ZSTD_getErrorName.restype = ctypes.c_char_p
        lib.ZSTD_getErrorName.argtypes = [ctypes.c_size_t]
        dst = ctypes.create_string_buffer(limit)
        src_buf = ctypes.create_string_buffer(
            compressed_data, len(compressed_data))
        result = lib.ZSTD_decompress(
            dst, limit, src_buf, len(compressed_data))
        if lib.ZSTD_isError(result):
            message = lib.ZSTD_getErrorName(result)
            raise UEModelFormatError(
                "invalid ZSTD body: %s"
                % (message.decode("utf-8", "replace") if message else result))
        if result > uncompressed_size:
            raise UEModelFormatError("ZSTD body exceeds declared size")
        return dst.raw[:result]
    raise UEModelFormatError(
        "ZSTD-compressed .uemodel needs the zstandard module "
        "(bundled with Blender 4.2+) or a system libzstd")

def parse_uemodel_bytes(data):
    """Parse raw UEFormat v9/v10 .uemodel bytes into a structured dictionary."""
    if not isinstance(data, (bytes, bytearray, memoryview)):
        raise UEModelFormatError("uemodel data must be bytes")
    raw = bytes(data)
    reader = _Reader(raw)
    if reader.remaining() < 8:
        raise UEModelFormatError("truncated UEFormat header")
    magic = reader.read(8, "magic")
    if magic != MAGIC:
        raise UEModelFormatError("invalid UEFormat magic %r" % (magic,))
    identifier = reader.string("UEFormat identifier")
    if identifier != IDENTIFIER:
        raise UEModelFormatError("unsupported UEFormat identifier %r" % (identifier,))
    version = reader.u8("UEFormat version")
    if version not in SUPPORTED_UEMODEL_VERSIONS:
        raise UEModelFormatError(
            "unsupported .uemodel version %d (expected %s)"
            % (version, " or ".join(str(v) for v in SUPPORTED_UEMODEL_VERSIONS))
        )
    name = reader.string("object name")
    path = reader.string("object path") if version >= 10 else ""
    compressed = reader.u8("compressed flag")
    if compressed not in (0, 1):
        raise UEModelFormatError("invalid compressed flag %d" % compressed)

    if compressed:
        method = reader.string("compression method")
        if method.upper() not in ("GZIP", "ZSTD"):
            raise UEModelFormatError("unsupported compression method %r" % (method,))
        uncompressed_size = reader.i32("uncompressed size")
        compressed_size = reader.i32("compressed size")
        if uncompressed_size < 0 or uncompressed_size > MAX_DECOMPRESSED_BYTES:
            raise UEModelFormatError("invalid uncompressed size %d" % uncompressed_size)
        if compressed_size < 0:
            raise UEModelFormatError("negative compressed size %d" % compressed_size)
        if compressed_size > reader.remaining():
            raise UEModelFormatError(
                "truncated compressed body: need %d, %d remaining"
                % (compressed_size, reader.remaining())
            )
        compressed_data = reader.read(compressed_size, "compressed body")
        if reader.remaining() != 0:
            raise UEModelFormatError("trailing data after compressed body")
        if method.upper() == "ZSTD":
            body = _decompress_zstd(compressed_data, uncompressed_size)
            if len(body) != uncompressed_size:
                raise UEModelFormatError(
                    "ZSTD body size %d does not match declared size %d"
                    % (len(body), uncompressed_size)
                )
            return _finish_parse(version, name, path, compressed, body)
        # Bounded decompression: never expand beyond the declared size (and with
        # one extra byte to detect oversized/concatenated streams before OOM).
        try:
            decompressor = zlib.decompressobj(16 + zlib.MAX_WBITS)
            output_limit = uncompressed_size + 1
            body = decompressor.decompress(compressed_data, output_limit)
            if not decompressor.eof:
                raise UEModelFormatError(
                    "GZIP body exceeds declared size or is truncated"
                )
            if decompressor.unconsumed_tail:
                raise UEModelFormatError("GZIP body exceeds declared size")
            if decompressor.unused_data:
                raise UEModelFormatError("trailing data after GZIP stream")
            tail = decompressor.flush()
            if tail:
                body += tail
        except UEModelFormatError:
            raise
        except (OSError, EOFError, zlib.error) as error:
            raise UEModelFormatError("invalid GZIP body: %s" % error)
        if len(body) != uncompressed_size:
            raise UEModelFormatError(
                "GZIP body size %d does not match declared size %d"
                % (len(body), uncompressed_size)
            )
    else:
        body = reader.read(reader.remaining(), "body")
    return _finish_parse(version, name, path, compressed, body)


def _finish_parse(version, name, path, compressed, body):
    if version == 10:
        body_reader = _Reader(body)
        attrs = _parse_attrset(body_reader, "root")
        lods = _parse_lods(attrs["LODS"]) if "LODS" in attrs else []
        skeleton = _parse_skeleton(attrs["SKELETON"]) if "SKELETON" in attrs else None
    else:
        lods, skeleton = _parse_body_v9(body)
    return {
        "name": name,
        "path": path,
        "version": version,
        "compressed": bool(compressed),
        "lods": lods,
        "skeleton": skeleton,
    }


def read_uemodel(path):
    """Read and parse a .uemodel file from disk."""
    with open(path, "rb") as handle:
        return parse_uemodel_bytes(handle.read())

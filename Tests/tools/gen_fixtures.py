#!/usr/bin/env python3
"""Generate the synthetic, non-proprietary fixtures used by Tests/.

Run from the repository root:

    python Tests/tools/gen_fixtures.py

The output is written to Tests/fixtures/ and is checked in, so CI does not need
Python. No commercial assets or encryption keys are involved; every byte is
produced here.

Package fixtures are deliberately tiny, hand-built containers that follow the
layout implemented in Unreal/UnrealPackage/UnPackage3.cpp (UE3, package version
868) and UnPackage4.cpp (UE4, package version 300, LegacyVersion -5). They are
enough to exercise the summary, name, import and export table readers, plus a
few malformed variants. They are not playable content.
"""

import os
import struct
import sys
import zlib

OUT_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "fixtures")

PACKAGE_FILE_TAG = 0x9E2A83C1
UE3_VERSION = 868
UE4_VERSION = 300
UE4_LEGACY_VERSION = -5


class Writer:
    def __init__(self):
        self.data = bytearray()

    def u8(self, v):
        self.data += struct.pack("<B", v)
        return self

    def i32(self, v):
        self.data += struct.pack("<i", v)
        return self

    def u32(self, v):
        self.data += struct.pack("<I", v)
        return self

    def i64(self, v):
        self.data += struct.pack("<q", v)
        return self

    def u64(self, v):
        self.data += struct.pack("<Q", v)
        return self

    def raw(self, b):
        self.data += b
        return self

    def fstring(self, s):
        b = s.encode("ascii")
        self.i32(len(b) + 1)
        self.data += b + b"\0"
        return self

    def fname(self, index, extra=0):
        # UE3/UE4 FName: int32 name index + int32 extra index.
        return self.i32(index).i32(extra)

    def guid(self):
        return self.i32(0).i32(0).i32(0).i32(0)

    def pos(self):
        return len(self.data)

    def patch_i32(self, offset, value):
        struct.pack_into("<i", self.data, offset, value)


#-----------------------------------------------------------------------------
# UE2 package (version 68, generic UE2)
#-----------------------------------------------------------------------------

UE2_VERSION = 68
UE2_NAMES = ["None", "Package", "Object", "Class"]


def compact_index(value):
    # FCompactIndex, see operator<<(FArchive&, FCompactIndex&)
    assert value >= 0
    out = bytearray()
    b = value & 0x3F
    if value <= 0x3F:
        out.append(b)
        return bytes(out)
    b |= 0x40
    value >>= 6
    out.append(b)
    while value:
        b = value & 0x7F
        value >>= 7
        if value:
            b |= 0x80
        out.append(b)
    return bytes(out)


def ue2_name_table():
    w = Writer()
    for name in UE2_NAMES:
        w.raw(compact_index(len(name) + 1))
        w.raw(name.encode("ascii") + b"\0")
        w.u32(0)  # 32-bit name flags
    return bytes(w.data)


def ue2_import_table():
    w = Writer()
    w.raw(compact_index(1))          # ClassPackage: "Package"
    w.raw(compact_index(3))          # ClassName: "Class"
    w.i32(0)                         # PackageIndex
    w.raw(compact_index(2))          # ObjectName: "Object"
    return bytes(w.data)


def ue2_export_table():
    w = Writer()
    w.u8(0x81)                       # FCompactIndex(-1): ClassIndex = import 0
    w.raw(compact_index(0))          # SuperIndex
    w.i32(0)                         # PackageIndex
    w.raw(compact_index(2))          # ObjectName
    w.u32(0)                         # ObjectFlags
    w.raw(compact_index(0))          # SerialSize: 0, no SerialOffset follows
    return bytes(w.data)


def build_ue2():
    names = ue2_name_table()
    imports = ue2_import_table()
    exports = ue2_export_table()

    w = Writer()
    w.u32(PACKAGE_FILE_TAG)
    w.i32(UE2_VERSION)

    # FPackageFileSummary::Serialize2
    w.i32(0)                     # PackageFlags
    name_count_pos = w.pos()
    w.i32(len(UE2_NAMES))
    name_offset_pos = w.pos()
    w.i32(0)
    export_count_pos = w.pos()
    w.i32(1)
    export_offset_pos = w.pos()
    w.i32(0)
    w.i32(1)                     # ImportCount
    import_offset_pos = w.pos()
    w.i32(0)
    w.guid()                     # Guid (version >= 68)
    w.i32(1)                     # Generations count
    w.i32(1)                     # Generation.ExportCount
    w.i32(len(UE2_NAMES))        # Generation.NameCount

    name_offset = w.pos()
    w.raw(names)
    import_offset = w.pos()
    w.raw(imports)
    export_offset = w.pos()
    w.raw(exports)

    w.patch_i32(name_offset_pos, name_offset)
    w.patch_i32(import_offset_pos, import_offset)
    w.patch_i32(export_offset_pos, export_offset)
    del name_count_pos, export_count_pos
    return bytes(w.data)


#-----------------------------------------------------------------------------
# UE3 package (version 868, generic UE3)
#-----------------------------------------------------------------------------

UE3_NAMES = ["None", "Package", "Object", "Class"]


def ue3_name_table():
    w = Writer()
    for name in UE3_NAMES:
        w.fstring(name)
        w.u64(0)  # 64-bit object flags for version >= 195
    return bytes(w.data)


def ue3_import_table():
    # FObjectImport: ClassPackage, ClassName, PackageIndex, ObjectName
    w = Writer()
    w.fname(1)          # "Package"
    w.fname(3)          # "Class"
    w.i32(0)            # outer package index
    w.fname(2)          # "Object"
    return bytes(w.data)


def ue3_export_table():
    # FObjectExport::Serialize3 for version 868
    w = Writer()
    w.i32(-1)           # ClassIndex: import 0
    w.i32(0)            # SuperIndex
    w.i32(0)            # PackageIndex
    w.fname(2)          # ObjectName: "Object"
    w.i32(0)            # Archetype (version >= 220)
    w.u32(0)            # ObjectFlags
    w.u32(0)            # ObjectFlags2 (version >= 195)
    w.i32(0)            # SerialSize
    w.i32(0)            # SerialOffset
    w.i32(0)            # ExportFlags (version >= 247)
    w.i32(0)            # NetObjectCount array (version >= 322)
    w.guid()            # Guid
    w.i32(0)            # U3unk6C (version >= 475)
    return bytes(w.data)


def build_ue3(export_count=1, name_count=len(UE3_NAMES), name_offset_delta=0,
             import_count=1, import_offset_delta=0, export_offset_delta=0):
    names = ue3_name_table()
    imports = ue3_import_table()
    exports = ue3_export_table()

    w = Writer()
    w.u32(PACKAGE_FILE_TAG)
    w.i32(UE3_VERSION)

    # FPackageFileSummary::Serialize3
    w.i32(0x100)                 # HeadersSize
    w.fstring("None")            # PackageGroup
    w.i32(0)                     # PackageFlags
    name_count_pos = w.pos()
    w.i32(name_count)
    name_offset_pos = w.pos()
    w.i32(0)                     # patched below
    export_count_pos = w.pos()
    w.i32(export_count)
    export_offset_pos = w.pos()
    w.i32(0)                     # patched below
    w.i32(import_count)          # ImportCount
    import_offset_pos = w.pos()
    w.i32(0)                     # patched below
    w.i32(0)                     # DependsOffset
    w.i32(0)                     # f38
    w.i32(0)                     # f3C
    w.i32(0)                     # f40
    w.i32(0)                     # unknown (version >= 584)
    w.guid()                     # Guid
    w.i32(1)                     # Generations count
    w.i32(export_count)          # Generation.ExportCount
    w.i32(name_count)            # Generation.NameCount
    w.i32(0)                     # Generation.NetObjectCount (version >= 322)
    w.i32(0)                     # EngineVersion
    w.i32(0)                     # CookerVersion
    w.i32(0)                     # CompressionFlags
    w.i32(0)                     # CompressedChunks count
    w.i32(0)                     # U3unk60

    name_offset = w.pos()
    w.raw(names)
    import_offset = w.pos()
    w.raw(imports)
    export_offset = w.pos()
    w.raw(exports)
    total_size = w.pos()

    w.patch_i32(name_offset_pos, name_offset + name_offset_delta)
    w.patch_i32(import_offset_pos, import_offset + import_offset_delta)
    w.patch_i32(export_offset_pos, export_offset + export_offset_delta)
    del name_count_pos, export_count_pos, total_size
    return bytes(w.data)


#-----------------------------------------------------------------------------
# UE4 package (version 300, LegacyVersion -5)
#-----------------------------------------------------------------------------

UE4_NAMES = ["None", "Package", "Object", "Class"]
UE4_PACKAGE_FLAGS = 0x80000000  # PKG_FilterEditorOnly: no editor-only data


def ue4_name_table():
    w = Writer()
    for name in UE4_NAMES:
        w.fstring(name)  # no name hashes below version 504
    return bytes(w.data)


def ue4_import_table():
    w = Writer()
    w.fname(1)          # ClassPackage
    w.fname(3)          # ClassName
    w.i32(0)            # PackageIndex
    w.fname(2)          # ObjectName
    return bytes(w.data)


def ue4_export_table():
    # FObjectExport::Serialize4 for version 300
    w = Writer()
    w.i32(-1)           # ClassIndex
    w.i32(0)            # SuperIndex
    w.i32(0)            # PackageIndex
    w.fname(2)          # ObjectName
    w.u32(0)            # ObjectFlags
    w.i32(0)            # SerialSize (32-bit below version 511)
    w.i32(0)            # SerialOffset
    w.i32(0)            # bForcedExport
    w.i32(0)            # bNotForClient
    w.i32(0)            # bNotForServer
    w.guid()            # Guid
    w.i32(0)            # PackageFlags
    return bytes(w.data)


def build_ue4(export_count=1, name_count=len(UE4_NAMES), name_offset_delta=0,
             import_count=1, import_offset_delta=0, export_offset_delta=0):
    names = ue4_name_table()
    imports = ue4_import_table()
    exports = ue4_export_table()

    w = Writer()
    w.u32(PACKAGE_FILE_TAG)
    w.i32(UE4_LEGACY_VERSION)

    # FPackageFileSummary::Serialize4
    w.i32(0)                     # VersionUE3 (skipped for LegacyVersion -4)
    w.i32(UE4_VERSION)           # Version
    w.i32(0)                     # LicenseeVersion
    w.i32(0)                     # CustomVersions: Guid format array count
    w.i32(0)                     # HeadersSize
    w.fstring("None")            # PackageGroup
    w.u32(UE4_PACKAGE_FLAGS)
    name_count_pos = w.pos()
    w.i32(name_count)
    name_offset_pos = w.pos()
    w.i32(0)
    export_count_pos = w.pos()
    w.i32(export_count)
    export_offset_pos = w.pos()
    w.i32(0)
    w.i32(import_count)          # ImportCount
    import_offset_pos = w.pos()
    w.i32(0)
    w.i32(0)                     # DependsOffset
    w.i32(0)                     # ThumbnailTableOffset
    w.guid()                     # Guid
    w.i32(1)                     # Generations count
    w.i32(export_count)          # Generation.ExportCount
    w.i32(name_count)            # Generation.NameCount
    w.i32(0)                     # EngineVersion: changelist below version 336
    w.i32(0)                     # CompressionFlags
    w.i32(0)                     # CompressedChunks count
    w.i32(0)                     # PackageSource
    w.i32(0)                     # AdditionalPackagesToCook count
    w.i32(0)                     # NumTextureAllocations
    w.i32(0)                     # AssetRegistryDataOffset
    w.i64(0)                     # BulkDataStartOffset

    name_offset = w.pos()
    w.raw(names)
    import_offset = w.pos()
    w.raw(imports)
    export_offset = w.pos()
    w.raw(exports)

    w.patch_i32(name_offset_pos, name_offset + name_offset_delta)
    w.patch_i32(import_offset_pos, import_offset + import_offset_delta)
    w.patch_i32(export_offset_pos, export_offset + export_offset_delta)
    del name_count_pos, export_count_pos
    return bytes(w.data)


#-----------------------------------------------------------------------------
# Pak file (version 3, unencrypted, one uncompressed file)
#-----------------------------------------------------------------------------

PAK_FILE_MAGIC = 0x5A6F12E1
PAK_PAYLOAD = b"hello pak fixture\n"


def pak_entry(pos, size):
    # FPakEntry for pak version 3
    w = Writer()
    w.i64(pos)          # Pos: points at the duplicated entry, data follows
    w.i64(size)         # Size (compressed == uncompressed)
    w.i64(size)         # UncompressedSize
    w.i32(0)            # CompressionMethod: none
    w.raw(bytes(20))    # Hash (not validated by the reader)
    w.u8(0)             # bEncrypted
    w.i32(0)            # CompressionBlockSize
    return bytes(w.data)


def build_pak(mount_point="../../../", file_name="hello.txt"):
    entry = pak_entry(0, len(PAK_PAYLOAD))

    index = Writer()
    index.fstring(mount_point)          # MountPoint used by cooked UE4 paks
    index.i32(1)                        # file count
    index.fstring(file_name)
    index.raw(pak_entry(0, len(PAK_PAYLOAD)))

    info = Writer()
    info.guid()                         # EncryptionKeyGuid
    info.u8(0)                          # bEncryptedIndex
    info.u32(PAK_FILE_MAGIC)
    info.i32(3)                         # Version
    index_offset = len(entry) + len(PAK_PAYLOAD)
    info.i64(index_offset)
    info.i64(len(index.data))
    info.raw(bytes(20))                 # IndexHash

    w = Writer()
    w.raw(entry)
    w.raw(PAK_PAYLOAD)
    assert w.pos() == index_offset
    w.raw(bytes(index.data))
    w.raw(bytes(info.data))
    return bytes(w.data)


def pak_entry_compressed(pos, compressed_size, uncompressed_size, method, block_start, block_end, block_size):
    # FPakEntry for pak version 3 with one compression block (legacy index).
    w = Writer()
    w.i64(pos)                  # Pos: points at the duplicated entry
    w.i64(compressed_size)      # Size
    w.i64(uncompressed_size)    # UncompressedSize
    w.i32(method)               # CompressionMethod
    w.raw(bytes(20))            # Hash (not validated)
    w.i32(1)                    # CompressionBlocks count
    w.i64(block_start)          # CompressedStart (absolute for pak v3)
    w.i64(block_end)            # CompressedEnd
    w.u8(0)                     # bEncrypted
    w.i32(block_size)           # CompressionBlockSize
    return bytes(w.data)


def build_pak_compressed(corrupt_payload=False, method=1, block_end_extra=0):
    payload = PAK_PAYLOAD
    compressed = zlib.compress(payload, 9)
    if corrupt_payload:
        # Same size, invalid stream: decompression must fail cleanly.
        compressed = bytes(len(compressed))

    entry_size = len(pak_entry_compressed(0, 0, 0, 0, 0, 0, 0))
    block_start = entry_size
    block_end = entry_size + len(compressed) + block_end_extra
    entry = pak_entry_compressed(0, len(compressed), len(payload), method, block_start, block_end, len(payload))
    assert len(entry) == entry_size

    index = Writer()
    index.fstring("../../../")
    index.i32(1)
    index.fstring("hello.txt")
    index.raw(entry)

    info = Writer()
    info.guid()
    info.u8(0)
    info.u32(PAK_FILE_MAGIC)
    info.i32(3)
    index_offset = entry_size + len(compressed)
    info.i64(index_offset)
    info.i64(len(index.data))
    info.raw(bytes(20))

    w = Writer()
    w.raw(entry)
    w.raw(compressed)
    assert w.pos() == index_offset
    w.raw(bytes(index.data))
    w.raw(bytes(info.data))
    return bytes(w.data)


#-----------------------------------------------------------------------------
# IOStore container (utoc + ucas), version 1, one uncompressed chunk
#-----------------------------------------------------------------------------

IOSTORE_MAGIC = b"-==--==--==--==-"
IOSTORE_HEADER_SIZE = 144
IOSTORE_PAYLOAD = b"hello iostore fixture\n"
IOSTORE_BLOCK_SIZE = 4096
IOSTORE_CHUNK_TYPE_EXPORT_BUNDLE_DATA = 2


def iostore_header(entry_count, block_count, block_size=IOSTORE_BLOCK_SIZE,
                   directory_index_size=0, container_flags=0):
    w = Writer()
    w.raw(IOSTORE_MAGIC)
    w.u32(1)                            # Version: Initial (no partitioned layout)
    w.u32(IOSTORE_HEADER_SIZE)
    w.u32(entry_count)
    w.u32(block_count)
    w.u32(12)                           # TocCompressedBlockEntrySize
    w.u32(0)                            # CompressionMethodNameCount
    w.u32(0)                            # CompressionMethodNameLength
    w.u32(block_size)
    w.u32(directory_index_size)
    w.u32(1)                            # PartitionCount (ignored for version 1)
    w.u64(0)                            # ContainerId
    w.guid()                            # EncryptionKeyGuid
    w.u8(container_flags)
    w.raw(bytes(7))                     # pad
    w.u64(0)                            # PartitionSize
    w.raw(bytes(48))                    # pad
    assert w.pos() == IOSTORE_HEADER_SIZE
    return bytes(w.data)


def iostore_chunk_id(package_id=1, chunk_type=IOSTORE_CHUNK_TYPE_EXPORT_BUNDLE_DATA):
    # FIoChunkId: 8-byte package id + 3 bytes + chunk type in byte 11.
    return struct.pack("<Q", package_id) + bytes(3) + bytes([chunk_type])


def iostore_location(offset, length):
    # FIoOffsetAndLength stores both values as 5-byte big-endian integers.
    return offset.to_bytes(5, "big") + length.to_bytes(5, "big")


def iostore_block(offset, compressed_size, uncompressed_size, method=0):
    # FIoStoreTocCompressedBlockEntry: 5-byte offset, 3-byte compressed size,
    # 3-byte uncompressed size, 1-byte compression method.
    b = bytearray(12)
    b[0:5] = offset.to_bytes(5, "little")
    b[5:8] = compressed_size.to_bytes(3, "little")
    b[8:11] = uncompressed_size.to_bytes(3, "little")
    b[11] = method
    return bytes(b)


def iostore_directory_index(mount_point, directories, files, strings):
    # FIoDirectoryIndexResource: FString MountPoint, TArray<FIoDirectoryIndexEntry>,
    # TArray<FIoFileIndexEntry>, TArray<FString>. Entry 0 is the root and uses
    # -1 for its name; other indices are -1 or array indices.
    w = Writer()
    w.fstring(mount_point)
    w.i32(len(directories))
    for name, child, sibling, first_file in directories:
        w.u32(name & 0xFFFFFFFF)
        w.u32(child & 0xFFFFFFFF)
        w.u32(sibling & 0xFFFFFFFF)
        w.u32(first_file & 0xFFFFFFFF)
    w.i32(len(files))
    for name, next_file, user_data in files:
        w.u32(name & 0xFFFFFFFF)
        w.u32(next_file & 0xFFFFFFFF)
        w.u32(user_data)
    w.i32(len(strings))
    for s in strings:
        w.fstring(s)
    return bytes(w.data)


def build_iostore(entry_count=1, blocks=None, block_size=IOSTORE_BLOCK_SIZE,
                  chunk_offset=0, chunk_length=len(IOSTORE_PAYLOAD),
                  directory_index_size=0, container_flags=0, write_arrays=True,
                  method_names=None, directory_index_data=None):
    if blocks is None:
        blocks = [iostore_block(0, len(IOSTORE_PAYLOAD), len(IOSTORE_PAYLOAD))]

    if method_names is None:
        method_names = []
    method_length = len(method_names[0]) if method_names else 0
    if directory_index_data is not None:
        directory_index_size = len(directory_index_data)

    w = Writer()
    header = bytearray(iostore_header(entry_count, len(blocks), block_size,
                                      directory_index_size, container_flags))
    # Patch CompressionMethodNameCount and CompressionMethodNameLength.
    struct.pack_into("<I", header, 36, len(method_names))
    struct.pack_into("<I", header, 40, method_length)
    w.raw(bytes(header))
    if write_arrays:
        for _ in range(entry_count):
            w.raw(iostore_chunk_id())
        for _ in range(entry_count):
            w.raw(iostore_location(chunk_offset, chunk_length))
        for block in blocks:
            w.raw(block)
        for name in method_names:
            w.raw(name)
        if directory_index_data is not None:
            w.raw(directory_index_data)
    return bytes(w.data)


def build_iostore_indexed(mount_point="../../../Game/", directory_name="Content",
                          file_name="hello_iostore.txt"):
    strings = [directory_name, file_name]
    index = iostore_directory_index(
        mount_point,
        directories=[
            (-1, 1, -1, -1),      # root: first child = directory 1
            (0, -1, -1, 0),       # "Content": first file = file entry 0
        ],
        files=[
            (1, -1, 0),           # file_name -> chunk 0
        ],
        strings=strings,
    )
    return build_iostore(directory_index_data=index, container_flags=8)  # Indexed


def write_iostore_pair(name, utoc_data, ucas_data=IOSTORE_PAYLOAD):
    # AttachReader derives the .ucas name from the .utoc name.
    base = name[:-5]
    write(name, utoc_data)
    write(base + ".ucas", ucas_data)


def write(name, data):
    path = os.path.join(OUT_DIR, name)
    with open(path, "wb") as f:
        f.write(data)
    print("%-28s %5d bytes" % (name, len(data)))


def main():
    os.makedirs(OUT_DIR, exist_ok=True)

    write("ue2_valid.upkg", build_ue2())
    write("ue3_valid.upkg", build_ue3())

    # Crash corpus: every malformed package must fail cleanly (error, not an
    # out-of-bounds read or an unchecked allocation).

    # ExportCount = -1 must be rejected before the table allocation.
    write("ue3_bad_export_count.upkg", build_ue3(export_count=-1))

    # ImportCount = -1 would turn into a huge size_t passed to new[].
    write("ue3_bad_import_count.upkg", build_ue3(import_count=-1))

    # NameCount = INT_MAX would try to allocate the whole 64-bit address space.
    write("ue3_bad_name_count.upkg", build_ue3(name_count=0x7FFFFFFF))

    # A negative name count must be rejected before it reaches new[].
    write("ue3_negative_name_count.upkg", build_ue3(name_count=-1))

    # A count which cannot fit in the file must be rejected before allocation.
    write("ue3_bad_import_table_size.upkg", build_ue3(import_count=100000))

    # NameOffset past the end of the file must fail without reading out of bounds.
    write("ue3_bad_name_offset.upkg", build_ue3(name_offset_delta=0x10000))

    # Table offsets pointing outside the file must be rejected.
    write("ue3_bad_export_offset.upkg", build_ue3(export_offset_delta=0x7F000000))
    write("ue3_bad_import_offset.upkg", build_ue3(import_offset_delta=0x7F000000))

    # Truncated summary: the reader must not pad missing bytes with zeros.
    write("ue3_truncated.upkg", build_ue3()[:24])

    write("ue4_valid.uasset", build_ue4())

    # UE4 path of the same negative-count bug.
    write("ue4_bad_export_count.uasset", build_ue4(export_count=-1))

    # UE4 package-table count and offset validation.
    write("ue4_bad_name_count.uasset", build_ue4(name_count=0x7FFFFFFF))
    write("ue4_bad_name_offset.uasset", build_ue4(name_offset_delta=0x10000))
    write("ue4_bad_export_offset.uasset", build_ue4(export_offset_delta=0x7F000000))
    write("ue4_bad_import_table_size.uasset", build_ue4(import_count=100000))

    # Not a package: the reader must reject it without throwing.
    write("not_a_package.bin", b"not a package at all")

    write("test.pak", build_pak())
    # Mount point attempts to climb out of the pak root; ValidateMountPoint must
    # repair it to "/" before the entry name is appended.
    write("test_pak_bad_mount.pak", build_pak(mount_point="../../../Game/../../etc", file_name="victim.txt"))
    write("test_compressed.pak", build_pak_compressed())
    # Corrupt compressed stream: reading the file must raise a descriptive
    # error instead of silently returning zero-filled data.
    write("test_compressed_corrupt.pak", build_pak_compressed(corrupt_payload=True))
    # Unknown compression method: the reader detects the real codec and retries.
    write("test_compressed_bad_method.pak", build_pak_compressed(method=99))
    # Compression block extending past the end of the file: rejected by the
    # block range check before any read.
    write("test_compressed_truncated.pak", build_pak_compressed(block_end_extra=4096))

    # IOStore: one valid global container and malformed TOC/block variants.
    write_iostore_pair("test_iostore.utoc", build_iostore())
    # A valid indexed container: the directory tree registers
    # /Game/Content/hello_iostore.txt through the normal IOStore walk.
    write_iostore_pair("test_iostore_indexed.utoc", build_iostore_indexed())
    # Indexed TOC whose directory name contains a parent component. The walk
    # must skip it, so no victim.txt registration may appear.
    write_iostore_pair("test_iostore_bad_dir.utoc",
                       build_iostore_indexed(directory_name="../evil",
                                             file_name="traversal_victim.txt"))
    # No compression blocks at all: the first read must report an out-of-range
    # block index instead of indexing an empty array.
    write_iostore_pair("test_iostore_bad_block_index.utoc",
                       build_iostore(blocks=[]))
    # The uncompressed block size claims to exceed CompressionBlockSize.
    write_iostore_pair("test_iostore_bad_block_size.utoc",
                       build_iostore(blocks=[iostore_block(0, len(IOSTORE_PAYLOAD), IOSTORE_BLOCK_SIZE + 1)]))
    # A zero-length compressed block cannot satisfy a non-empty chunk.
    write_iostore_pair("test_iostore_zero_block.utoc",
                       build_iostore(blocks=[iostore_block(0, 0, len(IOSTORE_PAYLOAD))]))
    # Compression block offset points beyond the .ucas payload; AttachReader
    # must reject the TOC before any read.
    write_iostore_pair("test_iostore_bad_block_offset.utoc",
                       build_iostore(blocks=[iostore_block(1000, len(IOSTORE_PAYLOAD), len(IOSTORE_PAYLOAD))]))
    # Chunk offset points beyond the .ucas payload.
    write_iostore_pair("test_iostore_bad_chunk_offset.utoc",
                       build_iostore(chunk_offset=1000))
    # Declared arrays do not fit in the file.
    write_iostore_pair("test_iostore_truncated.utoc",
                       build_iostore()[:IOSTORE_HEADER_SIZE])
    # Huge table counts must be rejected before allocation/copy.
    write_iostore_pair("test_iostore_bad_counts.utoc",
                       build_iostore(entry_count=0xFFFFFFFF, blocks=[], write_arrays=False))
    # Directory index size exceeds the remaining TOC bytes.
    write_iostore_pair("test_iostore_bad_dir_index.utoc",
                       build_iostore(directory_index_size=0x100000,
                                     container_flags=8))  # Indexed
    # Compression method slots are not NUL-terminated; TOC parsing must reject
    # them before stricmp reads into the next slot or past the buffer.
    write_iostore_pair("test_iostore_bad_method_name.utoc",
                       build_iostore(method_names=[b"zlib"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())

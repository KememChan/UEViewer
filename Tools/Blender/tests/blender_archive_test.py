"""Blender-side checks for smart archive import + drag-and-drop handler.

Run with:
    blender -b --factory-startup --python-exit-code 1 --python blender_archive_test.py
"""

import sys
import tempfile
import zipfile
from pathlib import Path

import bpy

TESTS_DIR = Path(__file__).resolve().parent
REPO_ROOT = TESTS_DIR.parents[2]
BLENDER_DIR = REPO_ROOT / "Tools" / "Blender"
for path in (str(TESTS_DIR), str(BLENDER_DIR)):
    if path not in sys.path:
        sys.path.insert(0, path)

import test_ueformat_reader as tue  # noqa: E402
import io_import_scene_ueviewer as addon  # noqa: E402


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    addon.register()
    try:
        # Drag-and-drop file handler + operator are registered.
        assert hasattr(bpy.types, "UEVIEWER_FH_archive")
        handler = bpy.types.UEVIEWER_FH_archive
        assert handler.bl_import_operator == "import_scene.ueviewer_archive"
        assert handler.bl_file_extensions == ".zip;.7z;.rar"
        assert hasattr(bpy.ops.import_scene, "ueviewer_archive")

        body = tue.attrset([("LODS", tue.i32(1) + tue.make_lod("LOD0", True))])
        # ZSTD-compressed body, like the real Anna pack: Blender's
        # bundled zstandard module must decompress it during import.
        comp = tue.zstd_compress(body)
        assert comp is not None, "no zstd compressor in Blender Python"
        model = (
            b"UEFORMAT" + tue.pstr("UEMODEL") + tue.u8(10)
            + tue.pstr("R2T1AnnaMd10011")
            + tue.pstr("/Game/WuWa/R2T1AnnaMd10011")
            + tue.u8(1) + tue.pstr("ZSTD")
            + tue.i32(len(body)) + tue.i32(len(comp)) + comp
        )
        with tempfile.TemporaryDirectory() as td:
            archive = Path(td) / "Anna.zip"
            with zipfile.ZipFile(archive, "w") as zf:
                zf.writestr("Anna/R2T1AnnaMd10011.uemodel", model)
                zf.writestr("Anna/R2T1AnnaMd10011_SMM.uemodel", b"tiny")
                zf.writestr("Anna/Textures/T_R2T1AnnaMd10011_Skin.png", b"png")
                zf.writestr("Anna/Materials/MI_AnnaBody.mat", "material")
            result = bpy.ops.import_scene.ueviewer_archive(
                filepath=str(archive))
            assert result == {"FINISHED"}, result
        # Main model identified (not the _SMM companion) and renamed
        # to the character by the WuWa import layout.
        assert "Anna" in bpy.data.objects, [o.name for o in bpy.data.objects]
        assert bpy.data.objects["Anna"].type == "MESH"
    finally:
        addon.unregister()
    print("ARCHIVE TEST OK")


if __name__ == "__main__":
    main()

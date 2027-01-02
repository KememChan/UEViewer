"""Blender-side checks for the WuWa outline shell toggle.

Run with:
    blender -b --factory-startup --python-exit-code 1 --python blender_outline_test.py

Regression: material setup creates the outline shell against the
original model name, then the WuWa import layout renames the mesh to
the character name. The shell must be retargeted, otherwise toggling
the outline off cannot find it and toggling on creates a duplicate.
"""

import sys
from pathlib import Path

import bpy

TESTS_DIR = Path(__file__).resolve().parent
REPO_ROOT = TESTS_DIR.parents[2]
ADDON_DIR = REPO_ROOT / "Tools" / "Blender" / "io_import_scene_ueviewer"
if str(ADDON_DIR) not in sys.path:
    sys.path.insert(0, str(ADDON_DIR))

import ueformat_import as ui  # noqa: E402
import wuwa_material_nodes as wmn  # noqa: E402


class _Opts:
    enable_wuwa_outline = True


def _object_names():
    return sorted(o.name for o in bpy.data.objects)


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    opts = _Opts()

    mesh = bpy.data.meshes.new("R2T1ChangLiMd10011_LOD0_Mesh")
    mesh.from_pydata([(0, 0, 0), (1, 0, 0), (0, 1, 0)], [], [(0, 1, 2)])
    obj = bpy.data.objects.new("R2T1ChangLiMd10011_LOD0", mesh)
    bpy.context.scene.collection.objects.link(obj)
    mat = bpy.data.materials.new("MI_ChangliBody")
    mat["ueviewer_wuwa_family"] = "body"
    mesh.materials.append(mat)

    shell = wmn.ensure_wuwa_outline_shell(obj, opts)
    assert shell is not None
    assert shell.name == "R2T1ChangLiMd10011_LOD0_WUWA_Outline", shell.name

    # Import layout rename retargets the shell to the character name.
    ui._apply_wuwa_import_layout(
        bpy.context, obj, None, "R2T1ChangLiMd10011_LOD0")
    assert obj.name == "Changli", obj.name
    assert _object_names() == ["Changli", "Changli_WUWA_Outline"], _object_names()
    shell = bpy.data.objects["Changli_WUWA_Outline"]
    assert shell.get("ueviewer_wuwa_outline_source") == "Changli"

    # Toggle off removes it; toggle on recreates exactly one.
    opts.enable_wuwa_outline = False
    assert wmn.update_wuwa_outline_shell(obj, opts) is None
    assert _object_names() == ["Changli"], _object_names()
    opts.enable_wuwa_outline = True
    assert wmn.update_wuwa_outline_shell(obj, opts) is not None
    assert _object_names() == ["Changli", "Changli_WUWA_Outline"], _object_names()

    # A stale shell recorded against the pre-rename source name (from
    # imports before the retarget fix) is cleaned up by the global
    # toggle-off pass, which also visits the shell object itself.
    shell = bpy.data.objects["Changli_WUWA_Outline"]
    shell["ueviewer_wuwa_outline_source"] = "R2T1ChangLiMd10011_LOD0"
    shell.name = "R2T1ChangLiMd10011_LOD0_WUWA_Outline"
    opts.enable_wuwa_outline = False
    for candidate in list(bpy.data.objects):
        if candidate.type == "MESH":
            wmn.update_wuwa_outline_shell(candidate, opts)
    assert _object_names() == ["Changli"], _object_names()

    # Toggle on still works when the material family property is
    # missing, via the material-name fallback.
    del mat["ueviewer_wuwa_family"]
    opts.enable_wuwa_outline = True
    assert wmn.update_wuwa_outline_shell(obj, opts) is not None
    assert _object_names() == ["Changli", "Changli_WUWA_Outline"], _object_names()

    print("OUTLINE TEST OK")


if __name__ == "__main__":
    main()

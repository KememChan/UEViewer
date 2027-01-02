"""Blender-side checks for the native .uemodel armature importer.

Run with:
    blender -b --factory-startup --python-exit-code 1 --python blender_ueformat_armature_test.py

The expected transforms below were generated with the reference UEFormat
importer in its (x, -y, z) Blender space.
"""

import sys
import tempfile
from pathlib import Path

import bpy

TESTS_DIR = Path(__file__).resolve().parent
REPO_ROOT = TESTS_DIR.parents[2]
ADDON_DIR = REPO_ROOT / "Tools" / "Blender" / "io_import_scene_ueviewer"
for path in (str(TESTS_DIR), str(ADDON_DIR)):
    if path not in sys.path:
        sys.path.insert(0, path)

import test_ueformat_reader as tue  # noqa: E402
import ueformat_import as ui  # noqa: E402


def _skeleton_bytes():
    bones = [
        ("Root", -1, (0.0, 0.0, 0.0), (0.0, 0.0, 0.0, 1.0), (1.0, 1.0, 1.0)),
        ("Spine", 0, (10.0, 0.0, 0.0), (0.0, 0.0, 0.0, 1.0), (2.0, 1.0, 1.0)),
        ("ArmL", 1, (0.0, 5.0, 0.0), (0.0, 0.0, 0.7071067811865476, 0.7071067811865476), (1.0, 1.0, 1.0)),
        ("ArmR", 1, (0.0, -5.0, 0.0), (0.5, 0.0, 0.0, 0.8660254037844386), (-1.0, -1.0, -1.0)),
        ("ZeroScale", 2, (0.0, 0.0, 7.0), (0.0, 0.0, 0.0, 1.0), (0.0, 1.0, 1.0)),
        ("Leaf", 0, (0.0, 0.0, -3.0), (0.0, 0.0, 0.0, 1.0), (1.0, 1.0, 1.0)),
    ]
    data = tue.i32(len(bones))
    for name, parent, pos, rot, scale in bones:
        data += tue.pstr(name) + tue.i32(parent) + tue.vec3(*pos) + tue.quat(*rot) + tue.vec3(*scale)

    sockets = [
        ("HandSocket", "ArmL", (1.0, 2.0, 3.0), (0.0, 0.0, 0.0, 1.0), (1.0, 1.0, 1.0)),
        ("LowerSocket", "armr", (-2.0, 1.0, 0.0), (0.0, 0.25881904510252074, 0.0, 0.9659258262890683), (1.0, 1.0, 1.0)),
    ]
    socket_data = tue.i32(len(sockets))
    for name, parent, pos, rot, scale in sockets:
        socket_data += tue.pstr(name) + tue.pstr(parent) + tue.vec3(*pos) + tue.quat(*rot) + tue.vec3(*scale)

    attrs = [
        ("METADATA", tue.pstr("/Game/Synth/Skeleton.Skeleton")),
        ("BONES", data),
        ("SOCKETS", socket_data),
        ("VIRTUALBONES", tue.i32(0)),
    ]
    return tue.attrset(attrs)


EXPECTED_REORIENT = {
    "Root": (None, (0.0, 0.0, 0.0), (0.065, 0.0, 0.0), 0.065),
    "Spine": ("Root", (0.1, 0.0, 0.0), (0.1, 0.0, 0.05), 0.05),
    "ArmL": ("Spine", (0.1, -0.05, 0.0), (0.1, -0.05, 0.07), 0.07),
    "ZeroScale": ("ArmL", (0.1, -0.05, 0.07), (0.1, -0.05, 0.11), 0.04),
    "HandSocket": ("ArmL", (0.08, -0.06, 0.03), (0.12, -0.06, 0.03), 0.04),
    "ArmR": ("Spine", (0.1, 0.05, 0.0), (0.1, 0.03, 0.034641), 0.04),
    "LowerSocket": ("ArmR", (0.08, 0.055, -0.00866), (0.08, 0.035, 0.025981), 0.04),
    "Leaf": ("Root", (0.0, 0.0, -0.03), (0.04, 0.0, -0.03), 0.04),
}

EXPECTED_NO_REORIENT = {
    "Root": (None, (0.0, 0.0, 0.0), (0.0, 0.04, 0.0), 0.04),
    "Spine": ("Root", (0.1, 0.0, 0.0), (0.1, 0.04, 0.0), 0.04),
    "ArmL": ("Spine", (0.1, -0.05, 0.0), (0.14, -0.05, 0.0), 0.04),
    "ZeroScale": ("ArmL", (0.1, -0.05, 0.07), (0.14, -0.05, 0.07), 0.04),
    "HandSocket": ("ArmL", (0.08, -0.06, 0.03), (0.12, -0.06, 0.03), 0.04),
    "ArmR": ("Spine", (0.1, 0.05, 0.0), (0.1, 0.03, 0.034641), 0.04),
    "LowerSocket": ("ArmR", (0.08, 0.055, -0.00866), (0.08, 0.035, 0.025981), 0.04),
    "Leaf": ("Root", (0.0, 0.0, -0.03), (0.0, 0.04, -0.03), 0.04),
}


def assert_close(actual, expected, tol=2e-5, label=""):
    assert len(actual) == len(expected), (label, actual, expected)
    for a, b in zip(actual, expected):
        assert abs(float(a) - float(b)) <= tol, (label, list(actual), expected)


def check_layout(arm, expected, factor=1.0):
    expected_names = set(expected)
    actual_names = {b.name for b in arm.data.bones}
    assert actual_names == expected_names, (sorted(actual_names), sorted(expected_names))
    for name, (parent, head, tail, length) in expected.items():
        bone = arm.data.bones[name]
        assert (bone.parent.name if bone.parent else None) == parent, name
        assert_close(bone.head_local, [c * factor for c in head], label=name + " head")
        assert_close(bone.tail_local, [c * factor for c in tail], label=name + " tail")
        assert abs(float(bone.length) - length * factor) <= 2e-5, (name, bone.length)


def import_model(ctx, path, **kwargs):
    scale = kwargs.pop("scale", 0.01)
    new_objs, mesh_objs, arm = ui.import_uemodel_file(
        ctx, str(path), scale=scale, auto_setup_materials=False, **kwargs
    )
    assert len(mesh_objs) == 1, mesh_objs
    assert arm is not None
    assert arm in new_objs
    assert len(new_objs) == 2, new_objs
    return new_objs, mesh_objs[0], arm


def cleanup(new_objs):
    for obj in new_objs:
        try:
            bpy.data.objects.remove(obj, do_unlink=True)
        except Exception:
            pass


def main():
    body = tue.attrset([
        ("LODS", tue.i32(1) + tue.make_lod("LOD0", True)),
        ("SKELETON", _skeleton_bytes()),
    ])
    data = tue.make_uemodel(name="SK_Synth", path="/Game/Synth/SK_Synth", body=body)

    with tempfile.TemporaryDirectory() as td:
        path = Path(td) / "SK_Synth.uemodel"
        path.write_bytes(data)
        ctx = bpy.context

        # 1. Default settings: reoriented bones, sockets, STICK display.
        new_objs, mesh_obj, arm = import_model(ctx, path)
        try:
            assert arm.data.display_type == "STICK", arm.data.display_type
            assert [c.name for c in arm.data.collections] == ["Sockets"], [c.name for c in arm.data.collections]
            check_layout(arm, EXPECTED_REORIENT)
            assert mesh_obj.parent is arm
            assert len(mesh_obj.modifiers) == 1 and mesh_obj.modifiers[0].object is arm
            assert {g.name for g in mesh_obj.vertex_groups} == {"Root", "Spine", "ArmL"}, [g.name for g in mesh_obj.vertex_groups]

            # Pose-bone colors match UEFormat's unweighted/leaf/socket rules.
            palettes = {pb.name: pb.color.palette for pb in arm.pose.bones}
            assert palettes == {
                "Root": "DEFAULT",
                "Spine": "DEFAULT",
                "ArmL": "DEFAULT",
                "ZeroScale": "THEME14",
                "ArmR": "THEME14",
                "Leaf": "THEME14",
                "HandSocket": "THEME05",
                "LowerSocket": "THEME05",
            }, palettes

            bones = arm.data.bones
            root = bones["Root"]
            assert_close(root["reorient_direction"], (1.0, 0.0, 0.0), label="Root direction")
            assert_close(bones["Spine"]["reorient_direction"], (0.0, 0.0, 1.0), label="Spine direction")
            assert_close(bones["ArmL"]["reorient_direction"], (0.0, 0.0, 1.0), label="ArmL direction")
            assert_close(bones["ArmL"]["orig_loc"], (0.0, -0.05, 0.0), label="ArmL orig_loc")
            assert_close(bones["Spine"]["orig_loc"], (0.1, 0.0, 0.0), label="Spine orig_loc")
            # Blender quaternion iteration order is (w, x, y, z).
            assert_close(bones["ArmL"]["orig_quat"], (-0.70710678, 0.0, 0.0, -0.70710678), label="ArmL orig_quat")
            assert_close(bones["ArmL"]["post_quat"], (0.5, 0.5, -0.5, -0.5), label="ArmL post_quat")
            assert bones["HandSocket"]["is_socket"] is True
            assert bones["LowerSocket"]["is_socket"] is True
            assert "orig_loc" not in bones["HandSocket"].keys()
        finally:
            cleanup(new_objs)

        # 2. reorient_bones=False keeps local bone frames, props and lengths.
        new_objs, _mesh_obj, arm = import_model(ctx, path, reorient_bones=False)
        try:
            check_layout(arm, EXPECTED_NO_REORIENT)
            bones = arm.data.bones
            assert_close(bones["Root"]["orig_loc"], (0.0, 0.0, 0.0), label="Root orig_loc")
            assert_close(bones["Spine"]["orig_loc"], (0.1, 0.0, 0.0), label="Spine orig_loc")
            assert_close(bones["ArmL"]["orig_loc"], (0.0, -0.05, 0.0), label="ArmL orig_loc")
            assert_close(bones["ArmR"]["orig_loc"], (0.0, 0.05, 0.0), label="ArmR orig_loc")
            assert_close(bones["Leaf"]["orig_loc"], (0.0, 0.0, -0.03), label="Leaf orig_loc")
            assert_close(bones["ArmL"]["orig_quat"], (-0.70710678, 0.0, 0.0, -0.70710678), label="ArmL orig_quat")
            assert_close(bones["ArmL"]["post_quat"], (-0.70710678, 0.0, 0.0, 0.70710678), label="ArmL post_quat")
            assert_close(bones["ArmR"]["orig_quat"], (-0.8660254, -0.5, 0.0, 0.0), label="ArmR orig_quat")
            assert_close(bones["ArmR"]["post_quat"], (-0.8660254, 0.5, 0.0, 0.0), label="ArmR post_quat")
        finally:
            cleanup(new_objs)

        # 3. import_sockets=False omits sockets and the Sockets collection.
        new_objs, _mesh_obj, arm = import_model(ctx, path, import_sockets=False)
        try:
            no_sockets = {k: v for k, v in EXPECTED_REORIENT.items() if k not in ("HandSocket", "LowerSocket")}
            check_layout(arm, no_sockets)
            assert len(arm.data.collections) == 0, [c.name for c in arm.data.collections]
            assert "HandSocket" not in arm.data.bones and "LowerSocket" not in arm.data.bones
        finally:
            cleanup(new_objs)

        # 4. bone_length controls leaf/socket lengths; branch lengths stay geometric.
        new_objs, _mesh_obj, arm = import_model(ctx, path, bone_length=8.0)
        try:
            lengths = {b.name: round(float(b.length), 6) for b in arm.data.bones}
            assert lengths == {
                "Root": 0.065,
                "Spine": 0.05,
                "ArmL": 0.07,
                "ZeroScale": 0.08,
                "ArmR": 0.08,
                "Leaf": 0.08,
                "HandSocket": 0.08,
                "LowerSocket": 0.08,
            }, lengths
        finally:
            cleanup(new_objs)

        new_objs, _mesh_obj, arm = import_model(ctx, path, reorient_bones=False, bone_length=8.0)
        try:
            assert all(abs(float(b.length) - 0.08) <= 2e-5 for b in arm.data.bones)
        finally:
            cleanup(new_objs)

        # 5. import scale scales all positions, tails and lengths linearly.
        new_objs, _mesh_obj, arm = import_model(ctx, path, scale=0.5)
        try:
            check_layout(arm, EXPECTED_REORIENT, factor=50.0)
            assert_close(arm.data.bones["ArmL"]["orig_loc"], (0.0, -2.5, 0.0), tol=1e-4, label="scaled orig_loc")
        finally:
            cleanup(new_objs)

        # 6. WuWa model names follow the reference import layout:
        #    forced scale 0.01/reorient/sockets, mesh renamed to the
        #    character, armature to <Character>_Skeleton with the
        #    ww_model_prefix property, both in a character collection,
        #    armature active.
        wuwa_body = tue.attrset([
            ("LODS", tue.i32(1) + tue.make_lod("LOD0", True)),
            ("SKELETON", _skeleton_bytes()),
        ])
        wuwa_data = tue.make_uemodel(
            name="R2T1ChangLiMd10011_LOD0",
            path="/Game/WuWa/R2T1ChangLiMd10011_LOD0", body=wuwa_body)
        wuwa_path = Path(td) / "R2T1ChangLiMd10011_LOD0.uemodel"
        wuwa_path.write_bytes(wuwa_data)
        new_objs, mesh_obj, arm = import_model(
            ctx, wuwa_path, scale=0.5, reorient_bones=False,
            bone_length=8.0, import_sockets=False)
        try:
            check_layout(arm, EXPECTED_REORIENT)
            assert mesh_obj.name == "Changli", mesh_obj.name
            assert arm.name == "Changli_Skeleton", arm.name
            assert arm.get("ww_model_prefix") == "R2T1"
            assert [c.name for c in mesh_obj.users_collection] == ["Changli"]
            assert [c.name for c in arm.users_collection] == ["Changli"]
            assert ctx.view_layer.objects.active == arm
        finally:
            cleanup(new_objs)
            coll = bpy.data.collections.get("Changli")
            if coll:
                bpy.data.collections.remove(coll)

    print("ARMATURE TEST OK")


if __name__ == "__main__":
    main()

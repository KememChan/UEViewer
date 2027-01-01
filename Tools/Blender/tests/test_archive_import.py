import os
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

ADDON_DIR = (
    Path(__file__).resolve().parents[1] / "io_import_scene_ueviewer")
sys.path.insert(0, str(ADDON_DIR))

import archive_import  # noqa: E402


def _write_zip(path, entries):
    with zipfile.ZipFile(path, "w") as archive:
        for name, data in entries.items():
            archive.writestr(name, data)


ANNA_ENTRIES = {
    "Anna/Materials/MI_AnnaBody.mat": "material",
    "Anna/Textures/T_R2T1AnnaMd10011_Skin.png": b"png",
    "Anna/Textures/T_R2T1AnnaMd10011Alpha01_D.png": b"png",
    # Main model must win over the tiny _SMM companion.
    "Anna/R2T1AnnaMd10011.uemodel": b"x" * 4096,
    "Anna/R2T1AnnaMd10011_SMM.uemodel": b"x" * 64,
}


class TestArchiveImport(unittest.TestCase):
    def test_pure_module_does_not_import_bpy(self):
        source = (ADDON_DIR / "archive_import.py").read_text(encoding="utf-8")
        self.assertNotIn("import bpy", source)

    def test_zip_identifies_main_model(self):
        with tempfile.TemporaryDirectory() as td:
            archive = Path(td) / "Anna.zip"
            _write_zip(archive, ANNA_ENTRIES)
            prepared = archive_import.prepare_archive_import(
                str(archive), cache_root=str(Path(td) / "cache"))
            self.assertEqual(
                Path(prepared["model"]).name, "R2T1AnnaMd10011.uemodel")
            self.assertEqual(len(prepared["candidates"]), 2)
            self.assertEqual(prepared["textures"], 2)
            self.assertTrue(
                (Path(prepared["model"]).parent / "Textures").is_dir())
            self.assertTrue(
                (Path(prepared["model"]).parent / "Materials").is_dir())

    def test_nested_folder_multi_part_pack(self):
        # Cordelia.zip > Cordelia/ > Body/Face/Hair/Hat parts.
        entries = {
            "Cordelia/Materials/MI_Cordelia.mat": "material",
            "Cordelia/Textures/T_Cordelia.png": b"png",
            "Cordelia/Cordelia_Body01.uemodel": b"x" * 4096,
            "Cordelia/Cordelia_Face01.uemodel": b"x" * 512,
            "Cordelia/Cordelia_Hair01.uemodel": b"x" * 1024,
            "Cordelia/Cordelia_Hat01.uemodel": b"x" * 128,
        }
        with tempfile.TemporaryDirectory() as td:
            archive = Path(td) / "Cordelia.zip"
            _write_zip(archive, entries)
            prepared = archive_import.prepare_archive_import(
                str(archive), cache_root=str(Path(td) / "cache"))
            self.assertEqual(prepared["character"], "Cordelia")
            self.assertEqual(
                Path(prepared["model"]).name, "Cordelia_Body01.uemodel")
            self.assertEqual(len(prepared["candidates"]), 4)
            self.assertEqual(
                archive_import.character_name_for_candidates(
                    prepared["candidates"]), "Cordelia")

    def test_extraction_is_cached(self):
        with tempfile.TemporaryDirectory() as td:
            archive = Path(td) / "Anna.zip"
            _write_zip(archive, ANNA_ENTRIES)
            cache = str(Path(td) / "cache")
            first = archive_import.extract_archive(str(archive), cache)
            marker = Path(first) / ".ueviewer_archive.json"
            stamp = marker.stat().st_mtime_ns
            second = archive_import.extract_archive(str(archive), cache)
            self.assertEqual(first, second)
            self.assertEqual(marker.stat().st_mtime_ns, stamp)

    def test_zip_traversal_rejected(self):
        with tempfile.TemporaryDirectory() as td:
            archive = Path(td) / "evil.zip"
            _write_zip(archive, {"../evil.uemodel": b"x"})
            with self.assertRaises(archive_import.ArchiveImportError):
                archive_import.prepare_archive_import(
                    str(archive), cache_root=str(Path(td) / "cache"))
            self.assertFalse((Path(td) / "evil.uemodel").exists())

    def test_no_model_raises(self):
        with tempfile.TemporaryDirectory() as td:
            archive = Path(td) / "empty.zip"
            _write_zip(archive, {"readme.txt": "hi"})
            with self.assertRaises(archive_import.ArchiveImportError):
                archive_import.prepare_archive_import(
                    str(archive), cache_root=str(Path(td) / "cache"))

    def test_nested_archive_followed(self):
        with tempfile.TemporaryDirectory() as td:
            inner = Path(td) / "Anna.zip"
            _write_zip(inner, ANNA_ENTRIES)
            outer = Path(td) / "pack.zip"
            with zipfile.ZipFile(outer, "w") as archive:
                archive.write(inner, "Anna.zip")
            prepared = archive_import.prepare_archive_import(
                str(outer), cache_root=str(Path(td) / "cache"))
            self.assertEqual(
                Path(prepared["model"]).name, "R2T1AnnaMd10011.uemodel")

    def test_7z_uses_external_extractor(self):
        # A fake `7z` on PATH that unpacks a zip payload proves the
        # .7z/.rar external-extractor route and command shape.
        with tempfile.TemporaryDirectory() as td:
            td = Path(td)
            payload = td / "payload.zip"
            _write_zip(payload, ANNA_ENTRIES)
            fakebin = td / "bin"
            fakebin.mkdir()
            fake7z = fakebin / "7z"
            fake7z.write_text(
                "#!/usr/bin/env python3\n"
                "import sys, zipfile\n"
                "args = sys.argv[1:]\n"
                "dest = [a[2:] for a in args if a.startswith('-o')][0]\n"
                "zipfile.ZipFile(args[-1]).extractall(dest)\n",
                encoding="utf-8")
            fake7z.chmod(0o755)
            archive = td / "Anna.7z"
            archive.write_bytes(payload.read_bytes())
            old_path = os.environ.get("PATH", "")
            os.environ["PATH"] = str(fakebin) + os.pathsep + old_path
            try:
                prepared = archive_import.prepare_archive_import(
                    str(archive), cache_root=str(td / "cache"))
            finally:
                os.environ["PATH"] = old_path
            self.assertEqual(
                Path(prepared["model"]).name, "R2T1AnnaMd10011.uemodel")


if __name__ == "__main__":
    unittest.main()

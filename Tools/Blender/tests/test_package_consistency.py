import unittest
import zipfile
from pathlib import Path


BLENDER_DIR = Path(__file__).resolve().parents[1]
SOURCE_DIR = BLENDER_DIR / "io_import_scene_ueviewer"
ZIP_PATH = BLENDER_DIR / "ueviewer_blender_plugin.zip"


class TestAddonPackageConsistency(unittest.TestCase):
    TEXT_SUFFIXES = (".py", ".toml", ".md", ".txt", ".json", ".cfg", ".ini")

    @classmethod
    def _normalized(cls, data, name):
        if name.lower().endswith(cls.TEXT_SUFFIXES):
            return data.replace(b"\r\n", b"\n")
        return data

    def _source_files(self):
        files = {}
        for path in SOURCE_DIR.rglob("*"):
            if not path.is_file():
                continue
            rel_parts = path.relative_to(SOURCE_DIR).parts
            if "__pycache__" in rel_parts:
                continue
            if path.suffix.lower() in (".pyc", ".pyo"):
                continue
            files[path.relative_to(SOURCE_DIR).as_posix()] = path
        return files

    def test_zip_matches_current_source_tree(self):
        self.assertTrue(ZIP_PATH.is_file(), "missing %s" % ZIP_PATH)
        with zipfile.ZipFile(ZIP_PATH) as zf:
            entries = [name for name in zf.namelist() if not name.endswith("/")]
            self.assertFalse(
                any("__pycache__" in name for name in entries),
                "zip must not include __pycache__: %s" % entries,
            )
            self.assertFalse(
                any(name.lower().endswith((".pyc", ".pyo")) for name in entries),
                "zip must not include bytecode files: %s" % entries,
            )
            self.assertEqual(len(entries), len(set(entries)), "duplicate zip entries")
            source_files = self._source_files()
            self.assertEqual(
                set(entries),
                set(source_files),
                "zip entries differ from io_import_scene_ueviewer source tree",
            )
            for name in sorted(source_files):
                self.assertEqual(
                    self._normalized(zf.read(name), name),
                    self._normalized(source_files[name].read_bytes(), name),
                    "zip entry is stale/different from source: %s" % name,
                )
            # Every Python module in the source tree must exist and match.
            for path in SOURCE_DIR.glob("*.py"):
                self.assertIn(path.name, entries)
                self.assertEqual(
                    self._normalized(zf.read(path.name), path.name),
                    self._normalized(path.read_bytes(), path.name),
                )


if __name__ == "__main__":
    unittest.main()

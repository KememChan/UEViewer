import subprocess
import sys
import unittest
from pathlib import Path


class TestUEFormatImportStub(unittest.TestCase):
    def test_importer_bpy_stub_smoke(self):
        script = Path(__file__).resolve().parent / "ueformat_import_stub.py"
        result = subprocess.run(
            [sys.executable, str(script)],
            capture_output=True,
            text=True,
            timeout=120,
        )
        self.assertEqual(
            result.returncode, 0,
            "importer stub failed:\nSTDOUT:\n%s\nSTDERR:\n%s" % (result.stdout, result.stderr),
        )
        self.assertIn("IMPORT STUB SMOKE OK", result.stdout)


if __name__ == "__main__":
    unittest.main()

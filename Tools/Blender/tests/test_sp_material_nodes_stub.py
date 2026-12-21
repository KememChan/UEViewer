import subprocess
import sys
import unittest
from pathlib import Path


class TestSPMaterialNodesBPyStub(unittest.TestCase):
    def test_bpy_stub_smoke(self):
        script = Path(__file__).resolve().parent / "sp_material_nodes_stub.py"
        result = subprocess.run(
            [sys.executable, str(script)],
            capture_output=True,
            text=True,
            timeout=120,
        )
        self.assertEqual(
            result.returncode, 0,
            "stub smoke failed:\nSTDOUT:\n%s\nSTDERR:\n%s" % (result.stdout, result.stderr),
        )
        self.assertIn("STUB BPY SMOKE OK", result.stdout)


if __name__ == "__main__":
    unittest.main()

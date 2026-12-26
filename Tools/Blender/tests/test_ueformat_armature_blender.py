import os
import subprocess
import unittest
from pathlib import Path


class TestUEFormatArmatureBlender(unittest.TestCase):
    def test_native_armature_matches_ueformat_layout(self):
        candidates = [
            os.environ.get("BLENDER_EXE"),
            r"C:\Software\blender-4.2.23-windows-x64\blender.exe",
        ]
        blender = next((p for p in candidates if p and Path(p).is_file()), None)
        if blender is None:
            self.skipTest("Blender executable not available for armature layout test")
        script = Path(__file__).resolve().parent / "blender_ueformat_armature_test.py"
        result = subprocess.run(
            [
                blender,
                "-b",
                "--factory-startup",
                "--python-exit-code",
                "1",
                "--python",
                str(script),
            ],
            capture_output=True,
            text=True,
            timeout=180,
        )
        self.assertEqual(
            result.returncode,
            0,
            "Blender armature test failed:\nSTDOUT:\n%s\nSTDERR:\n%s"
            % (result.stdout, result.stderr),
        )
        self.assertIn("ARMATURE TEST OK", result.stdout)


if __name__ == "__main__":
    unittest.main()

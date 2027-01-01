import os
import subprocess
import unittest
from pathlib import Path


class TestOffsetRigBlender(unittest.TestCase):
    def test_offset_rig_toggle(self):
        candidates = [
            os.environ.get("BLENDER_EXE"),
            r"C:\Software\blender-4.2.23-windows-x64\blender.exe",
        ]
        blender = next((p for p in candidates if p and Path(p).is_file()), None)
        if blender is None:
            self.skipTest("Blender executable not available for offset_rig test")
        script = Path(__file__).resolve().parent / "blender_offset_rig_test.py"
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
            timeout=300,
        )
        self.assertEqual(
            result.returncode,
            0,
            "Blender offset_rig test failed:\nSTDOUT:\n%s\nSTDERR:\n%s"
            % (result.stdout, result.stderr),
        )
        self.assertIn("OFFSET RIG TEST OK", result.stdout)


if __name__ == "__main__":
    unittest.main()

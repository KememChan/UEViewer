import os
import subprocess
import unittest
from pathlib import Path


class TestFacePanelBlender(unittest.TestCase):
    def test_face_panel_matches_wuwa_setup(self):
        candidates = [
            os.environ.get("BLENDER_EXE"),
            r"C:\Software\blender-4.2.23-windows-x64\blender.exe",
        ]
        blender = next((p for p in candidates if p and Path(p).is_file()), None)
        if blender is None:
            self.skipTest("Blender executable not available for face panel test")
        script = Path(__file__).resolve().parent / "blender_face_panel_test.py"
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
            "Blender face panel test failed:\nSTDOUT:\n%s\nSTDERR:\n%s"
            % (result.stdout, result.stderr),
        )
        self.assertIn("FACE PANEL TEST OK", result.stdout)


if __name__ == "__main__":
    unittest.main()

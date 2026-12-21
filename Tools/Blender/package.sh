#!/bin/bash
archive="ueviewer_blender_plugin.zip"

cd "$(dirname "$0")"

rm -f "$archive"

PYTHON=""
if command -v python3 >/dev/null 2>&1; then
    PYTHON="python3"
elif command -v python >/dev/null 2>&1; then
    PYTHON="python"
fi

if [ -n "$PYTHON" ]; then
    "$PYTHON" - "$archive" <<'PY'
import os, sys, zipfile
archive = sys.argv[1]
with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as zf:
    for root, dirs, files in os.walk("io_import_scene_ueviewer"):
        dirs[:] = [d for d in dirs if d != "__pycache__"]
        for name in sorted(files):
            if name.endswith((".pyc", ".pyo")):
                continue
            full = os.path.join(root, name)
            arc = os.path.relpath(full, "io_import_scene_ueviewer")
            zf.write(full, arc)
PY
elif command -v zip >/dev/null 2>&1; then
    (cd io_import_scene_ueviewer && zip -r "../$archive" . -x '*/__pycache__/*' '*.pyc')
else
    echo "ERROR: Neither python3, python, nor zip found."
    exit 1
fi

echo "Created $archive successfully."

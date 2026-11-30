#!/bin/bash
archive="ueviewer_blender_plugin.zip"

cd "$(dirname "$0")"

rm -f "$archive"

if command -v python3 >/dev/null 2>&1; then
    python3 -m zipfile -c "$archive" io_import_scene_ueviewer
elif command -v zip >/dev/null 2>&1; then
    zip -r "$archive" io_import_scene_ueviewer
else
    echo "ERROR: Neither python3 nor zip found."
    exit 1
fi

echo "Created $archive successfully."

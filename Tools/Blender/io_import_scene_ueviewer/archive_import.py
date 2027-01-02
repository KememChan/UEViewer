# -*- coding: utf-8 -*-
"""Smart archive import helpers (pure Python, no bpy dependency).

Extracts .zip/.7z/.rar character packs (for example a downloaded
``Anna.7z`` containing ``Anna/Materials``, ``Anna/Textures`` and
``Anna/R2T1AnnaMd10011.uemodel``) into a persistent cache folder and
identifies the main model file automatically, so the Blender operator
only has to import that one file with the usual material setup.

.zip is extracted with the standard library. .7z/.rar need an external
extractor, tried in order: 7-Zip (``7z``/``7za``/``7zr`` on PATH or in
the usual Windows install folders), ``bsdtar``/``tar`` (the Windows
System32 ``tar.exe`` is libarchive and reads 7z/rar), then
``unrar``/WinRAR.
"""

from __future__ import annotations

import hashlib
import json
import math
import os
import re
import shutil
import subprocess
import tempfile
import zipfile

ARCHIVE_EXTENSIONS = (".zip", ".7z", ".rar")
MODEL_EXTENSIONS = (".uemodel", ".psk", ".pskx")

_MAX_ARCHIVE_FILES = 20000
_MAX_ARCHIVE_BYTES = 8 * 1024 * 1024 * 1024
_MARKER_NAME = ".ueviewer_archive.json"

_WUWA_PREFIXES = ("R2T1", "NHT1", "NH_", "MB1", "ML1", "NA0", "NM0")
_SKIP_SUFFIX_RE = re.compile(
    r"(_smm|_collision|_physics|_proxy|_lod[1-9]\d*)$", re.IGNORECASE)


class ArchiveImportError(RuntimeError):
    """Raised when an archive cannot be extracted or identified."""


def is_archive(path):
    return os.path.splitext(str(path))[1].lower() in ARCHIVE_EXTENSIONS


def default_cache_root():
    """Persistent extraction cache (texture paths must survive restarts)."""
    if os.name == "nt":
        base = os.environ.get("LOCALAPPDATA") or os.path.expanduser("~")
        return os.path.join(base, "UEViewer", "archives")
    base = os.environ.get("XDG_CACHE_HOME") or os.path.join(
        os.path.expanduser("~"), ".cache")
    return os.path.join(base, "ueviewer", "archives")


def _archive_cache_dir(archive_path, cache_root):
    stem = os.path.splitext(os.path.basename(archive_path))[0]
    stem = re.sub(r"[^A-Za-z0-9._-]+", "_", stem).strip("._") or "archive"
    stat = os.stat(archive_path)
    digest = hashlib.sha256(
        ("%s|%d|%d" % (os.path.abspath(archive_path), stat.st_size,
                        stat.st_mtime_ns)).encode("utf-8")).hexdigest()[:12]
    return os.path.join(cache_root, "%s-%s" % (stem, digest))


def _safe_join(root, member_name):
    """Join an archive member name under root, rejecting traversal."""
    name = member_name.replace("\\", "/")
    if name.startswith("/") or re.match(r"^[A-Za-z]:", name):
        raise ArchiveImportError("unsafe path in archive: %s" % member_name)
    target = os.path.normpath(os.path.join(root, name))
    root_abs = os.path.abspath(root)
    if os.path.commonpath([root_abs, os.path.abspath(target)]) != root_abs:
        raise ArchiveImportError("unsafe path in archive: %s" % member_name)
    return target


def _extract_zip(archive_path, dest):
    with zipfile.ZipFile(archive_path) as archive:
        infos = archive.infolist()
        if len(infos) > _MAX_ARCHIVE_FILES:
            raise ArchiveImportError(
                "archive has too many files (%d)" % len(infos))
        total = sum(info.file_size for info in infos)
        if total > _MAX_ARCHIVE_BYTES:
            raise ArchiveImportError("archive is too large when extracted")
        for info in infos:
            target = _safe_join(dest, info.filename)
            if info.is_dir():
                os.makedirs(target, exist_ok=True)
                continue
            # Reject symlinks stored in the zip.
            mode = (info.external_attr >> 16) & 0o170000
            if mode == 0o120000:
                raise ArchiveImportError(
                    "archive contains a symlink: %s" % info.filename)
            os.makedirs(os.path.dirname(target), exist_ok=True)
            with archive.open(info) as source, open(target, "wb") as out:
                shutil.copyfileobj(source, out)


def _extractor_candidates():
    """Yield (kind, executable) external extractors in preference order."""
    seen = set()

    def emit(kind, exe):
        if exe and exe not in seen and os.path.isfile(exe):
            seen.add(exe)
            return (kind, exe)
        return None

    for name in ("7z", "7za", "7zr"):
        found = emit("7z", shutil.which(name))
        if found:
            yield found
    if os.name == "nt":
        for base in (os.environ.get("ProgramFiles"),
                     os.environ.get("ProgramFiles(x86)")):
            if not base:
                continue
            for rel in (os.path.join("7-Zip", "7z.exe"),
                        os.path.join("WinRAR", "WinRAR.exe"),
                        os.path.join("WinRAR", "UnRAR.exe")):
                kind = "7z" if "7-Zip" in rel else "rar"
                found = emit(kind, os.path.join(base, rel))
                if found:
                    yield found
    for name in ("bsdtar", "tar"):
        found = emit("tar", shutil.which(name))
        if found:
            yield found
    for name in ("unrar", "rar"):
        found = emit("rar", shutil.which(name))
        if found:
            yield found


def _extract_external(archive_path, dest):
    errors = []
    for kind, exe in _extractor_candidates():
        if kind == "7z":
            command = [exe, "x", "-y", "-o" + dest, archive_path]
        elif kind == "tar":
            command = [exe, "-xf", archive_path, "-C", dest]
        else:  # rar / unrar / WinRAR
            command = [exe, "x", "-o+", "-y", archive_path,
                       dest.rstrip(os.sep) + os.sep]
        try:
            result = subprocess.run(
                command, capture_output=True, text=True, timeout=1800)
        except Exception as exc:
            errors.append("%s: %s" % (exe, exc))
            continue
        if result.returncode == 0 and os.listdir(dest):
            return
        detail = (result.stderr or result.stdout or "").strip().splitlines()
        errors.append("%s: %s" % (
            exe, detail[-1] if detail else "exit %d" % result.returncode))
        # Clear partial output before trying the next extractor.
        for entry in os.listdir(dest):
            path = os.path.join(dest, entry)
            if os.path.isdir(path):
                shutil.rmtree(path, ignore_errors=True)
            else:
                try:
                    os.remove(path)
                except OSError:
                    pass
    ext = os.path.splitext(archive_path)[1].lower()
    raise ArchiveImportError(
        "could not extract %s archive. Install 7-Zip (7-zip.org) so "
        "UEViewer can unpack %s files, or extract it manually and "
        "import the model inside. Tried: %s"
        % (ext, ext, "; ".join(errors) if errors else "no extractor found"))


def extract_archive(archive_path, cache_root=None):
    """Extract an archive into the cache and return the extracted root.

    Reuses a previous extraction of the same archive file (matched by
    path, size and mtime) so repeated drops are instant and texture
    paths stay stable.
    """
    archive_path = os.path.abspath(str(archive_path))
    if not os.path.isfile(archive_path):
        raise ArchiveImportError("archive not found: %s" % archive_path)
    if not is_archive(archive_path):
        raise ArchiveImportError(
            "unsupported archive type: %s" % os.path.basename(archive_path))
    cache_root = cache_root or default_cache_root()
    os.makedirs(cache_root, exist_ok=True)
    dest = _archive_cache_dir(archive_path, cache_root)
    marker = os.path.join(dest, _MARKER_NAME)
    if os.path.isfile(marker):
        return dest

    tmp = tempfile.mkdtemp(prefix=".extract-", dir=cache_root)
    try:
        if archive_path.lower().endswith(".zip"):
            _extract_zip(archive_path, tmp)
        else:
            _extract_external(archive_path, tmp)
        if not os.listdir(tmp):
            raise ArchiveImportError(
                "archive is empty: %s" % os.path.basename(archive_path))
        with open(os.path.join(tmp, _MARKER_NAME), "w", encoding="utf-8") as fh:
            json.dump({"archive": archive_path}, fh)
        if os.path.isdir(dest):
            shutil.rmtree(dest, ignore_errors=True)
        os.replace(tmp, dest)
    except BaseException:
        shutil.rmtree(tmp, ignore_errors=True)
        raise
    return dest


def _model_score(path, root):
    name = os.path.basename(path)
    stem, ext = os.path.splitext(name)
    score = 0.0
    if ext.lower() == ".uemodel":
        score += 30
    if stem.startswith(_WUWA_PREFIXES):
        score += 100
    if re.search(r"Md\d+", stem):
        score += 50
    if re.search(r"_LOD0$", stem, re.IGNORECASE):
        score += 40
    if _SKIP_SUFFIX_RE.search(stem):
        score -= 200
    if re.search(r"(collision|physics|proxy|shadow)", stem, re.IGNORECASE):
        score -= 100
    folder = os.path.dirname(path)
    for sub in ("Textures", "Materials", "Texture2D", "Material"):
        if os.path.isdir(os.path.join(folder, sub)):
            score += 25
    # The character folder usually shares the model/character name.
    if os.path.basename(folder).lower() in stem.lower():
        score += 10
    try:
        score += min(40.0, math.log10(max(1, os.path.getsize(path))) * 5)
    except OSError:
        pass
    depth = os.path.relpath(path, root).count(os.sep)
    score -= depth * 2
    return score


def find_model_candidates(root):
    """All importable model files under root, best candidate first."""
    candidates = []
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [d for d in dirnames if not d.startswith(".")]
        for filename in filenames:
            if os.path.splitext(filename)[1].lower() in MODEL_EXTENSIONS:
                candidates.append(os.path.join(dirpath, filename))
    candidates.sort(key=lambda p: _model_score(p, root), reverse=True)
    return candidates



_PART_SUFFIX_RE = re.compile(
    r"_(body|face|hair|hat|head|cloth|outfit|weapon|smm|lod\d+)"
    r"\d*$", re.IGNORECASE)


def character_name_for_candidates(candidates, root=None):
    """Best character name for a set of model candidates.

    Handles WuWa names (``R2T1AnnaMd10011`` -> ``Anna``) and nested
    multi-part packs (``Cordelia/Cordelia_Body01.uemodel`` + Face/Hair/
    Hat parts -> ``Cordelia``, from the shared folder/prefix).
    """
    if not candidates:
        return "Character"
    stems = [os.path.splitext(os.path.basename(c))[0] for c in candidates]
    match = re.search(r"R2T1(.+?)Md\d+", stems[0])
    if match:
        return match.group(1).title()
    folders = [os.path.basename(os.path.dirname(c)) for c in candidates]
    if folders and len(set(folders)) == 1 and folders[0]:
        folder = folders[0]
        if all(s.lower().startswith(folder.lower()) for s in stems):
            return folder
    stripped = [_PART_SUFFIX_RE.sub("", s) for s in stems]
    if len(set(stripped)) == 1 and stripped[0]:
        return stripped[0]
    common = os.path.commonprefix(stems).rstrip("_- ")
    if common and len(candidates) > 1:
        return common
    return stripped[0] or stems[0]

def prepare_archive_import(archive_path, cache_root=None, _depth=0):
    """Extract an archive and identify its main model.

    Returns a dict with the extracted ``root``, the chosen ``model``
    path, all ``candidates`` (best first) and texture/material counts.
    Archives nested one level inside another archive are followed.
    """
    root = extract_archive(archive_path, cache_root=cache_root)
    candidates = find_model_candidates(root)
    if not candidates and _depth < 2:
        nested = []
        for dirpath, _dirnames, filenames in os.walk(root):
            for filename in filenames:
                if is_archive(filename):
                    nested.append(os.path.join(dirpath, filename))
        for nested_archive in sorted(nested):
            try:
                return prepare_archive_import(
                    nested_archive, cache_root=cache_root, _depth=_depth + 1)
            except ArchiveImportError:
                continue
    if not candidates:
        raise ArchiveImportError(
            "no .uemodel/.psk/.pskx model found inside %s"
            % os.path.basename(str(archive_path)))
    textures = materials = animations = 0
    for _dirpath, _dirnames, filenames in os.walk(root):
        for filename in filenames:
            ext = os.path.splitext(filename)[1].lower()
            if ext in (".png", ".jpg", ".jpeg", ".tga", ".dds"):
                textures += 1
            elif ext in (".mat", ".props.txt") or filename.endswith(".props.txt"):
                materials += 1
            elif ext in (".psa", ".ueanim"):
                animations += 1
    return {
        "root": root,
        "character": character_name_for_candidates(candidates, root),
        "model": candidates[0],
        "candidates": candidates,
        "textures": textures,
        "materials": materials,
        "animations": animations,
    }

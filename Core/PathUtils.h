#ifndef __PATHUTILS_H__
#define __PATHUTILS_H__

/*-----------------------------------------------------------------------------
	Path normalization and containment helpers.

	These functions are used for names which may come from package, pak or
	IOStore data. They never trust the input: unsafe paths are rejected
	instead of being silently adjusted.
-----------------------------------------------------------------------------*/

// Maximum length of a path used by the helpers below. Callers may pass their
// own (smaller or larger) buffers; this is just the common working size.
#define APP_PATH_MAX 1024

// Normalize a filesystem path:
//  - backslashes become forward slashes, repeated separators are collapsed;
//  - "." segments are removed and ".." segments are resolved;
//  - a trailing separator is removed (except for roots).
// Returns false (and writes an empty string) if the input is empty, contains
// control characters, escapes above its root with "..", or does not fit dst.
// Absolute POSIX, drive-letter ("X:/...") and UNC ("//server/share/...")
// prefixes are preserved.
bool appNormalizePath(const char* src, char* dst, int dstSize);

// Returns true when 'path', after normalization, is the same as 'base' or lies
// inside it. Both arguments may be absolute or relative. On failure (invalid
// path or rejected traversal) it returns false.
bool appPathIsContained(const char* base, const char* path);

// Returns true when 'path' is a safe relative path: not empty, not absolute,
// no drive letter or UNC prefix, no control characters, and no ".." escaping
// the current directory.
bool appIsSafeRelativePath(const char* path);

// Converts an archive-controlled object or package name into a single safe
// filename component. Path separators, Windows-reserved characters, control
// characters and trailing dots/spaces are replaced; "." and ".." become "_"
// and reserved device names get a leading underscore. The result is always
// NUL-terminated (an empty name becomes "_").
void appSanitizeFileName(const char* src, char* dst, int dstSize);

#endif // __PATHUTILS_H__

#include "Core.h"
#include "PathUtils.h"

namespace
{

inline bool IsPathSep(char c)
{
	return c == '/' || c == '\\';
}

inline bool IsControlChar(char c)
{
	return (unsigned char)c < 0x20 || (unsigned char)c == 0x7F;
}

inline bool HasDriveLetter(const char* s)
{
	return isalpha((unsigned char)s[0]) && s[1] == ':';
}

// Append one path component. A separator is added before the component unless
// we are at the beginning of a relative path or the buffer already ends with
// a separator. Returns the new length or -1 on overflow.
int AppendComponent(char* dst, int len, int dstSize, const char* src, int srcLen)
{
	if (len > 0 && dst[len - 1] != '/')
	{
		if (len + 1 >= dstSize) return -1;
		dst[len++] = '/';
	}
	if (len + srcLen >= dstSize) return -1;
	memcpy(dst + len, src, srcLen);
	return len + srcLen;
}

bool IsReservedFileName(const char* name)
{
	char base[16];
	int len = 0;
	while (name[len] && name[len] != '.' && len < (int)sizeof(base) - 1)
	{
		base[len] = (char)toupper((unsigned char)name[len]);
		len++;
	}
	base[len] = 0;

	if (!strcmp(base, "CON") || !strcmp(base, "PRN") || !strcmp(base, "AUX") || !strcmp(base, "NUL"))
		return true;
	if (len == 4 && (!strncmp(base, "COM", 3) || !strncmp(base, "LPT", 3)) && base[3] >= '1' && base[3] <= '9')
		return true;
	return false;
}

} // namespace

// Shared implementation. bAllowLeadingParents is used for trusted paths (the
// configured base directory and full paths built from it): their leading ".."
// components are preserved instead of rejected. Escaping above the root is
// still reported by the public wrapper and by appIsSafeRelativePath.
static bool NormalizePath(const char* src, char* dst, int dstSize, bool bAllowLeadingParents)
{
	if (!dst || dstSize <= 0) return false;
	dst[0] = 0;
	if (!src || !src[0]) return false;

	for (const char* c = src; *c; c++)
	{
		if (IsControlChar(*c)) return false;
	}

	int len = 0;
	bool bAbsolute = false;
	const char* p = src;

	// Handle the root prefix.
	if (IsPathSep(p[0]))
	{
		bAbsolute = true;
		if (IsPathSep(p[1]))
		{
			// UNC path: //server/share
			while (IsPathSep(*p)) p++;
			const char* server = p;
			while (*p && !IsPathSep(*p)) p++;
			if (p == server) return false;
			const char* serverEnd = p;
			while (IsPathSep(*p)) p++;
			const char* share = p;
			while (*p && !IsPathSep(*p)) p++;
			if (p == share) return false;
			const char* shareEnd = p;

			int serverLen = (int)(serverEnd - server);
			int shareLen = (int)(shareEnd - share);
			if (2 + serverLen + 1 + shareLen + 1 > dstSize) return false;
			dst[0] = '/';
			dst[1] = '/';
			memcpy(dst + 2, server, serverLen);
			len = 2 + serverLen;
			dst[len++] = '/';
			memcpy(dst + len, share, shareLen);
			len += shareLen;
			dst[len] = 0;
		}
		else
		{
			p++;
			if (dstSize < 2) return false;
			dst[0] = '/';
			dst[1] = 0;
			len = 1;
		}
	}
	else if (HasDriveLetter(p))
	{
		bAbsolute = true;
		if (dstSize < 4) return false;
		dst[0] = p[0];
		dst[1] = ':';
		dst[2] = '/';
		dst[3] = 0;
		len = 3;
		p += 2;
		if (IsPathSep(*p)) p++;
	}

	int componentStack[64];
	int depth = 0;

	while (*p)
	{
		while (IsPathSep(*p)) p++;
		if (!*p) break;

		const char* start = p;
		while (*p && !IsPathSep(*p)) p++;
		int componentLen = (int)(p - start);

		if (componentLen == 1 && start[0] == '.')
		{
			continue;
		}
		if (componentLen == 2 && start[0] == '.' && start[1] == '.')
		{
			if (depth == 0)
			{
				// Absolute paths can never go above their root. Reject instead of
				// clamping: the original (not normalized) string is what the OS
				// will resolve, and that resolution may differ.
				if (bAbsolute) return false;
				if (!bAllowLeadingParents) return false; // escapes above the root
				// Preserve a leading parent component of a trusted base path.
				if (depth >= (int)ARRAY_COUNT(componentStack)) return false;
				componentStack[depth++] = len;
				int newLen = AppendComponent(dst, len, dstSize, start, componentLen);
				if (newLen < 0) return false;
				len = newLen;
				dst[len] = 0;
				continue;
			}
			len = componentStack[--depth];
			dst[len] = 0;
			continue;
		}

		// Windows strips trailing dots and spaces from path components, so a
		// name like ".. " would otherwise be treated as ".." by the OS while
		// this code sees a normal component. Reject such components.
		if (start[componentLen - 1] == '.' || start[componentLen - 1] == ' ')
			return false;

		if (depth >= (int)ARRAY_COUNT(componentStack)) return false;
		componentStack[depth++] = len;
		int newLen = AppendComponent(dst, len, dstSize, start, componentLen);
		if (newLen < 0) return false;
		len = newLen;
		dst[len] = 0;
	}

	if (!bAbsolute && len == 0)
	{
		if (dstSize < 2) return false;
		dst[0] = '.';
		dst[1] = 0;
	}

	return true;
}

bool appNormalizePath(const char* src, char* dst, int dstSize)
{
	return NormalizePath(src, dst, dstSize, false);
}

bool appPathIsContained(const char* base, const char* path)
{
	char normBase[APP_PATH_MAX];
	char normPath[APP_PATH_MAX];

	// The base is configured by the user and may legitimately contain "..".
	if (!NormalizePath(base, normBase, sizeof(normBase), true)) return false;
	if (!NormalizePath(path, normPath, sizeof(normPath), true)) return false;

	// Base "." means the current working directory: any normalized relative
	// path is contained, an absolute one or a path escaping with ".." is not.
	if (!strcmp(normBase, "."))
	{
		return strcmp(normPath, ".") != 0 && normPath[0] != '/' && !HasDriveLetter(normPath) &&
			strcmp(normPath, "..") != 0 && strncmp(normPath, "../", 3) != 0;
	}

	int baseLen = (int)strlen(normBase);
	int pathLen = (int)strlen(normPath);
	if (baseLen == 0) return false;
	if (!strcmp(normBase, normPath)) return true;
	if (pathLen <= baseLen) return false;

	// A root base ("/", "C:/", "//server/share/") is a prefix by itself.
	if (normBase[baseLen - 1] == '/')
		return !strncmp(normBase, normPath, baseLen);

	if (normPath[baseLen] != '/') return false;
	return !strncmp(normBase, normPath, baseLen);
}

bool appIsSafeRelativePath(const char* path)
{
	if (!path || !path[0]) return false;
	if (IsPathSep(path[0])) return false;
	if (HasDriveLetter(path)) return false;

	char normalized[APP_PATH_MAX];
	if (!appNormalizePath(path, normalized, sizeof(normalized))) return false;

	return normalized[0] != '/' && !HasDriveLetter(normalized);
}

void appSanitizeFileName(const char* src, char* dst, int dstSize)
{
	if (!dst || dstSize <= 0) return;
	if (!src) src = "";

	int len = 0;
	for (const char* p = src; *p && len < dstSize - 1; p++)
	{
		char c = *p;
		if (IsPathSep(c) || c == ':' || c == '*' || c == '?' || c == '"' ||
			c == '<' || c == '>' || c == '|' || IsControlChar(c))
		{
			c = '_';
		}
		dst[len++] = c;
	}
	dst[len] = 0;

	// Windows does not allow names ending with a dot or a space.
	while (len > 0 && (dst[len - 1] == '.' || dst[len - 1] == ' '))
	{
		dst[--len] = 0;
	}

	if (len == 0 || !strcmp(dst, ".") || !strcmp(dst, ".."))
	{
		appStrncpyz(dst, "_", dstSize);
		return;
	}

	if (IsReservedFileName(dst) && len + 2 <= dstSize)
	{
		memmove(dst + 1, dst, len + 1);
		dst[0] = '_';
	}
}

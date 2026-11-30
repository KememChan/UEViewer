#ifndef __MODEL_FILENAME_FILTER_H__
#define __MODEL_FILENAME_FILTER_H__

#include "Core.h"

// Returns true when a package filename looks like a 3D model rather than a
// texture, material, animation, sound, UI asset or blueprint. The checks are
// intentionally pure string operations so they can be unit-tested without
// loading a package or creating a renderer.
//
// NOTE: every suffix comparison is bounded by the base name length. A name such
// as "T_" or "AB_Normal" must never read before the start of the buffer; this
// used to be an out-of-bounds read (T11).
static inline bool appIsValidModelFilename(const char* fn)
{
	if (!fn || !fn[0]) return false;

	const char* slash = strrchr(fn, '/');
	const char* bslash = strrchr(fn, '\\');
	const char* lastSlash = slash ? (bslash && bslash > slash ? bslash : slash) : bslash;
	const char* name = lastSlash ? lastSlash + 1 : fn;

	// Reject textures: T_, TX_, Tex_, Text_
	if (!strnicmp(name, "T_", 2) || !strnicmp(name, "TX_", 3) || !strnicmp(name, "Tex_", 4) || !strnicmp(name, "Text_", 5))
		return false;

	// Reject materials: M_, MI_, MIC_, Mat_, Material_
	if (!strnicmp(name, "M_", 2) || !strnicmp(name, "MI_", 3) || !strnicmp(name, "MIC_", 4) || !strnicmp(name, "Mat_", 4) || !strnicmp(name, "Material_", 9))
		return false;

	// Reject animations: A_, AS_, AM_, Anim_, Sequence_, Montage_
	if (!strnicmp(name, "A_", 2) || !strnicmp(name, "AS_", 3) || !strnicmp(name, "AM_", 3) || !strnicmp(name, "Anim_", 5) || !strnicmp(name, "Sequence_", 9) || !strnicmp(name, "Montage_", 8))
		return false;

	// Reject audio, UI, blueprints, effects, particles, physics, skeleton
	if (!strnicmp(name, "S_", 2) || !strnicmp(name, "Sound_", 6) || !strnicmp(name, "Cue_", 4) ||
		!strnicmp(name, "BP_", 3) || !strnicmp(name, "WBP_", 4) ||
		!strnicmp(name, "P_", 2) || !strnicmp(name, "NS_", 3) || !strnicmp(name, "NE_", 3) ||
		!strnicmp(name, "PHYS_", 5) || !strnicmp(name, "SKEL_", 5))
	{
		return false;
	}

	// Reject common texture suffixes before extension. Every fixed-length
	// comparison must have at least that many characters available.
	const char* dot = strrchr(name, '.');
	int baseLen = dot ? (int)(dot - name) : (int)strlen(name);
	if (baseLen > 2)
	{
		const char* end = name + baseLen;
		if (!strnicmp(end - 2, "_N", 2) || !strnicmp(end - 2, "_D", 2) || !strnicmp(end - 2, "_M", 2) ||
			!strnicmp(end - 2, "_S", 2) || !strnicmp(end - 2, "_R", 2) || !strnicmp(end - 2, "_A", 2) ||
			!strnicmp(end - 2, "_E", 2) || !strnicmp(end - 2, "_H", 2) || !strnicmp(end - 3, "_AO", 3) ||
			!strnicmp(end - 3, "_OL", 3) || !strnicmp(end - 4, "_PBR", 4) || !strnicmp(end - 5, "_Mask", 5) ||
			(baseLen >= 10 && !strnicmp(end - 10, "_Roughness", 10)) ||
			(baseLen >= 7 && !strnicmp(end - 7, "_Normal", 7)) ||
			(baseLen >= 10 && !strnicmp(end - 10, "_BaseColor", 10)))
		{
			return false;
		}
	}

	return true;
}

#endif // __MODEL_FILENAME_FILTER_H__

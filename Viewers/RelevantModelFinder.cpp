#include "Core.h"
#include "UnCore.h"

#if RENDERING

#include "UnObject.h"
#include "ObjectViewer.h"
#include "MeshInstance/MeshInstance.h"
#include "Mesh/MeshCommon.h"
#include "Mesh/SkeletalMesh.h"
#include "Mesh/StaticMesh.h"
#include "UnrealPackage/UnPackage.h"
#include "UnrealPackage/PackageUtils.h"
#include "UmodelTool/UmodelApp.h"
#if UNREAL4
#include "UnrealMesh/UnMesh4.h"
#endif

#include "RelevantModelFinder.h"
#include "ModelFilenameFilter.h"

TArray<FMeshAttachment>     FRelevantModelDetector::AttachedMeshes;
TArray<FCompanionModelInfo> FRelevantModelDetector::CachedResults;
const UObject*              FRelevantModelDetector::LastAnalyzedObject = NULL;

static void CopyCompanionArray(const TArray<FCompanionModelInfo>& Src, TArray<FCompanionModelInfo>& Dst)
{
	Dst.Empty(Src.Num());
	for (int i = 0; i < Src.Num(); i++)
	{
		Dst.Add(Src[i]);
	}
}

static void ExtractCleanToken(const char* InStr, char* OutToken, int MaxLen)
{
	if (!InStr || !OutToken || MaxLen <= 0) return;
	OutToken[0] = 0;

	// Strip common prefixes
	const char* p = InStr;
	if (!strnicmp(p, "SK_", 3) || !strnicmp(p, "SM_", 3)) p += 3;
	else if (!strnicmp(p, "R2T1", 4) || !strnicmp(p, "R1T1", 4)) p += 4;
	else if (!strnicmp(p, "R2", 2) || !strnicmp(p, "R1", 2)) p += 2;
	else if (!strnicmp(p, "Mesh_", 5)) p += 5;

	// Copy until next underscore, dot, or "Md" followed by digits (e.g. "TaidaonvMd10011" -> "Taidaonv")
	int idx = 0;
	while (*p && *p != '_' && *p != '.' && idx < MaxLen - 1)
	{
		if ((p[0] == 'M' || p[0] == 'm') && (p[1] == 'd' || p[1] == 'D') && (p[2] >= '0' && p[2] <= '9'))
		{
			break;
		}
		OutToken[idx++] = *p++;
	}
	OutToken[idx] = 0;
}

static bool StringContainsCaseInsensitive(const char* Haystack, const char* Needle)
{
	if (!Haystack || !Needle) return false;
	return appStristr(Haystack, Needle) != NULL;
}

static bool IsLikely3DModel(const char* fn, const CGameFileInfo* file)
{
	if (!appIsValidModelFilename(fn)) return false;

	if (file && file->IsPackageScanned)
	{
		return (file->NumSkeletalMeshes > 0 || file->NumStaticMeshes > 0);
	}

	const char* slash = strrchr(fn, '/');
	const char* bslash = strrchr(fn, '\\');
	const char* lastSlash = slash ? (bslash && bslash > slash ? bslash : slash) : bslash;
	const char* name = lastSlash ? lastSlash + 1 : fn;

	// Definite 3D mesh prefixes
	if (!strnicmp(name, "SK_", 3) || !strnicmp(name, "SKM_", 4) ||
		!strnicmp(name, "SM_", 3) || !strnicmp(name, "Skel_", 5) ||
		!strnicmp(name, "Mesh_", 5))
	{
		return true;
	}

	// Models often contain _Mesh, _Model, or are in /Mesh/ or /Model/ folder
	if (StringContainsCaseInsensitive(name, "_Mesh") || StringContainsCaseInsensitive(name, "_Model") ||
		StringContainsCaseInsensitive(fn, "/Model/") || StringContainsCaseInsensitive(fn, "/Mesh/"))
	{
		return true;
	}

	return false;
}

enum EWeaponClass
{
	WP_UNKNOWN = 0,
	WP_BROADBLADE,   // Taidao, Heavy Sword, Dao
	WP_SWORD,        // Jian, One-Handed Sword
	WP_PISTOLS,      // Qiang, Dual Guns
	WP_GAUNTLETS,    // Quantao, Fist
	WP_RECTIFIER     // Fazhi, Yin, Orb
};

static EWeaponClass DetectRoleWeaponClass(const char* RoleName, const CSkeletalMesh* CharMesh)
{
	if (!RoleName) return WP_UNKNOWN;

	// 1. Explicit token matches
	if (StringContainsCaseInsensitive(RoleName, "Taidao") || StringContainsCaseInsensitive(RoleName, "Daodao") || StringContainsCaseInsensitive(RoleName, "Broadblade"))
		return WP_BROADBLADE;
	if (StringContainsCaseInsensitive(RoleName, "Jian") || StringContainsCaseInsensitive(RoleName, "Sword"))
		return WP_SWORD;
	if (StringContainsCaseInsensitive(RoleName, "Qiang") || StringContainsCaseInsensitive(RoleName, "Pistol") || StringContainsCaseInsensitive(RoleName, "Gun"))
		return WP_PISTOLS;
	if (StringContainsCaseInsensitive(RoleName, "Quantao") || StringContainsCaseInsensitive(RoleName, "Gauntlet") || StringContainsCaseInsensitive(RoleName, "Fist"))
		return WP_GAUNTLETS;
	if (StringContainsCaseInsensitive(RoleName, "Fazhi") || StringContainsCaseInsensitive(RoleName, "Rectifier") || StringContainsCaseInsensitive(RoleName, "Yin"))
		return WP_RECTIFIER;

	// 2. Known Wuthering Waves Character Roster
	if (!stricmp(RoleName, "Qingxiao") || !stricmp(RoleName, "Jiyan") || !stricmp(RoleName, "Taoqi"))
		return WP_BROADBLADE;
	if (!stricmp(RoleName, "Yangyang") || !stricmp(RoleName, "Sanhua") || !stricmp(RoleName, "Danjin") ||
		!stricmp(RoleName, "Changli") || !stricmp(RoleName, "Camellya") || !stricmp(RoleName, "Rover") || !stricmp(RoleName, "Zhuque"))
		return WP_SWORD;
	if (!stricmp(RoleName, "Chixia") || !stricmp(RoleName, "Mortefi"))
		return WP_PISTOLS;
	if (!stricmp(RoleName, "Yuanwu") || !stricmp(RoleName, "Xiangliyao") || !stricmp(RoleName, "Jianxin") || !stricmp(RoleName, "Lingyang"))
		return WP_GAUNTLETS;
	if (!stricmp(RoleName, "Bailian") || !stricmp(RoleName, "Anke") || !stricmp(RoleName, "Zhezhi") || !stricmp(RoleName, "Yinlin") || !stricmp(RoleName, "Shorekeeper"))
		return WP_RECTIFIER;

	// 3. Socket name checks on mesh
	if (CharMesh)
	{
		for (int i = 0; i < CharMesh->Sockets.Num(); i++)
		{
			const char* sName = *CharMesh->Sockets[i].Name;
			if (StringContainsCaseInsensitive(sName, "Taidao") || StringContainsCaseInsensitive(sName, "Broadblade")) return WP_BROADBLADE;
			if (StringContainsCaseInsensitive(sName, "Jian") || StringContainsCaseInsensitive(sName, "Sword")) return WP_SWORD;
			if (StringContainsCaseInsensitive(sName, "Qiang") || StringContainsCaseInsensitive(sName, "Pistol") || StringContainsCaseInsensitive(sName, "Gun")) return WP_PISTOLS;
			if (StringContainsCaseInsensitive(sName, "Quantao") || StringContainsCaseInsensitive(sName, "Gauntlet")) return WP_GAUNTLETS;
			if (StringContainsCaseInsensitive(sName, "Fazhi") || StringContainsCaseInsensitive(sName, "Rectifier")) return WP_RECTIFIER;
		}
	}

	return WP_UNKNOWN;
}

struct FCharacterScope
{
	char ScopePath[512];   // canonical identity suffix, e.g. /CharRes/Hero/Ashley
	char CharName[128];    // Ashley / Fuludelisi
	char Variant[64];      // Default / World / Assistant (when present)
};

static bool IsPathSeparator(char c)
{
	return c == '/' || c == '\\';
}

static bool PathHasPathSegment(const char* path, const char* segment)
{
	if (!path || !segment || !segment[0]) return false;
	int segLen = strlen(segment);
	const char* p = path;
	while (*p)
	{
		while (IsPathSeparator(*p)) p++;
		if (!*p) break;
		const char* start = p;
		while (*p && !IsPathSeparator(*p)) p++;
		if (p - start == segLen && !strnicmp(start, segment, segLen))
			return true;
	}
	return false;
}

static bool IsCharResCategory(const char* seg)
{
	static const char* s_Cats[] = {
		"Hero", "Boss", "NPC", "Mob", "Monster", "Animal", "Player",
		"Character", "Common", "Enemy", "Pet", "Partner", "Summon"
	};
	for (int i = 0; i < ARRAY_COUNT(s_Cats); i++)
		if (!stricmp(seg, s_Cats[i])) return true;
	return false;
}

static bool IsGenericScopeSegment(const char* seg)
{
	static const char* s_Generic[] = {
		"model", "models", "mesh", "meshes", "skeletalmesh", "skeleton", "skeletons",
		"anim", "anims", "animation", "animations", "commonanim", "customanim",
		"texture", "textures", "material", "materials", "physics", "physic",
		"role", "roles", "default", "combat", "battle", "nbattle", "show", "skin",
		"world", "worldnoac", "data", "curve", "curves", "blueprint", "blueprints",
		"weapon", "weapons", "wuqi", "prop", "props", "actor", "actors", "npc", "npcs",
		"mob", "mobs", "monster", "monsters", "assistant", "common", "shared", "share",
		"part", "parts", "armor", "cloth", "clothes", "clothing",
		"femalez", "femalexl", "femalem", "females", "malez", "malexl", "malem", "males"
	};
	for (int i = 0; i < ARRAY_COUNT(s_Generic); i++)
		if (!stricmp(seg, s_Generic[i])) return true;
	return false;
}

static bool IsGenericVariantName(const char* seg)
{
	static const char* s_Generic[] = {
		"role", "roles", "mesh", "meshes", "model", "models", "material", "materials",
		"texture", "textures", "weapon", "weapons", "wuqi", "prop", "props",
		"anim", "anims", "animation", "animations", "blueprint", "blueprints",
		"data", "physics", "combat", "show"
	};
	for (int i = 0; i < ARRAY_COUNT(s_Generic); i++)
		if (!stricmp(seg, s_Generic[i])) return true;
	return false;
}

static void ExtractCompanionScope(const char* FolderPath, const char* ObjName, FCharacterScope& Out)
{
	Out.ScopePath[0] = 0;
	Out.CharName[0] = 0;
	Out.Variant[0] = 0;

	char pathCopy[1024];
	appStrncpyz(pathCopy, FolderPath ? FolderPath : "", ARRAY_COUNT(pathCopy));
	int pathLen = strlen(pathCopy);
	while (pathLen > 0 && IsPathSeparator(pathCopy[pathLen - 1]))
		pathCopy[--pathLen] = 0;

	const char* segments[128];
	int numSegments = 0;
	char* cur = pathCopy;
	while (*cur && numSegments < ARRAY_COUNT(segments))
	{
		while (IsPathSeparator(*cur)) cur++;
		if (!*cur) break;
		segments[numSegments++] = cur;
		while (*cur && !IsPathSeparator(*cur)) cur++;
		if (*cur) *cur++ = 0;
	}

	int startSeg = -1;
	int charSeg = -1;

	// 1. Silver Palace / modern UE5 layout:
	// /Game/ArtRes/CharRes/{Hero|Boss|NPC|...}/[Class_X/]<CharacterName>/...
	for (int i = 0; i < numSegments; i++)
	{
		if (stricmp(segments[i], "CharRes")) continue;
		int p = i + 1;
		if (p < numSegments && IsCharResCategory(segments[p])) p++;
		if (p < numSegments && !strnicmp(segments[p], "Class", 5)) p++;
		if (p < numSegments && strlen(segments[p]) >= 2)
		{
			startSeg = i;
			charSeg = p;
		}
		break;
	}

	// 2. Wuthering Waves layout:
	// /Game/Aki/Character/Role/<BodyType>/<CharacterName>/...
	if (charSeg < 0)
	{
		for (int i = 0; i + 2 < numSegments; i++)
		{
			if (!stricmp(segments[i], "Role") && (i == 0 || !stricmp(segments[i - 1], "Character")))
			{
				startSeg = (i > 0) ? i - 1 : i;
				charSeg = i + 2;
				break;
			}
		}
	}

	// 3. Generic fallback: strip trailing generic folders and take the first
	// non-generic character segment.
	if (charSeg < 0)
	{
		for (int i = numSegments - 1; i >= 0; i--)
		{
			const char* seg = segments[i];
			if (IsGenericScopeSegment(seg)) continue;
			if (strlen(seg) < 2) continue;
			bool allDigits = true;
			for (const char* c = seg; *c; c++) if (*c < '0' || *c > '9') { allDigits = false; break; }
			if (allDigits) continue;
			startSeg = 0;
			charSeg = i;
			break;
		}
	}

	if (charSeg >= 0 && charSeg < numSegments)
	{
		appStrncpyz(Out.CharName, segments[charSeg], ARRAY_COUNT(Out.CharName));
		int len = 0;
		for (int i = startSeg; i <= charSeg; i++)
		{
			if (len + 2 >= ARRAY_COUNT(Out.ScopePath)) break;
			Out.ScopePath[len++] = '/';
			int sl = strlen(segments[i]);
			if (len + sl >= ARRAY_COUNT(Out.ScopePath)) sl = ARRAY_COUNT(Out.ScopePath) - len - 1;
			memcpy(Out.ScopePath + len, segments[i], sl);
			len += sl;
			Out.ScopePath[len] = 0;
		}

		// Character appearance variant (Default / World / Assistant / ...).
		int varIdx = charSeg + 1;
		if (varIdx < numSegments && segments[varIdx][0] && !IsGenericVariantName(segments[varIdx]))
			appStrncpyz(Out.Variant, segments[varIdx], ARRAY_COUNT(Out.Variant));
	}
	else
	{
		ExtractCleanToken(ObjName ? ObjName : "", Out.CharName, ARRAY_COUNT(Out.CharName));
		// Fallback for old games: use the current model folder as the scope.
		if (pathCopy[0])
			appStrncpyz(Out.ScopePath, pathCopy, ARRAY_COUNT(Out.ScopePath));
	}
}

static const char* FindScopeInPath(const char* Path, const char* ScopePath)
{
	if (!Path || !ScopePath || !ScopePath[0]) return NULL;
	int scopeLen = strlen(ScopePath);
	const char* p = Path;
	while ((p = appStristr(p, ScopePath)) != NULL)
	{
		bool beforeOk = true;
		if (p != Path && !IsPathSeparator(ScopePath[0]) && !IsPathSeparator(p[-1]))
			beforeOk = false;
		char after = p[scopeLen];
		if (beforeOk && (after == 0 || IsPathSeparator(after) || after == '.'))
			return p;
		p += scopeLen;
	}
	return NULL;
}

static bool IsPathInCompanionScope(const char* Path, const FCharacterScope& Scope)
{
	return Scope.ScopePath[0] && FindScopeInPath(Path, Scope.ScopePath) != NULL;
}

static void GetCandidateVariant(const char* Path, const char* ScopePath, char* Out, int OutLen)
{
	Out[0] = 0;
	const char* p = FindScopeInPath(Path, ScopePath);
	if (!p) return;
	p += strlen(ScopePath);
	if (*p && IsPathSeparator(*p)) p++;
	const char* end = p;
	while (*end && !IsPathSeparator(*end) && *end != '.') end++;
	int len = (int)(end - p);
	if (len <= 0 || len >= OutLen) return;
	memcpy(Out, p, len);
	Out[len] = 0;
	if (IsGenericVariantName(Out)) Out[0] = 0;
}

static void ExtractAssetBaseName(const char* cleanFilename, char* Out, int OutLen)
{
	if (!Out || OutLen <= 0) return;
	Out[0] = 0;
	if (!cleanFilename) return;
	const char* slash = strrchr(cleanFilename, '/');
	const char* bslash = strrchr(cleanFilename, '\\');
	const char* lastSlash = slash ? (bslash && bslash > slash ? bslash : slash) : bslash;
	const char* name = lastSlash ? lastSlash + 1 : cleanFilename;
	appStrncpyz(Out, name, OutLen);
	char* dot = strrchr(Out, '.');
	if (dot) *dot = 0;
}

static bool HasSuffixCaseInsensitive(const char* str, const char* suffix)
{
	if (!str || !suffix) return false;
	int len = strlen(str);
	int slen = strlen(suffix);
	if (slen == 0 || slen > len) return false;
	return !stricmp(str + len - slen, suffix);
}

static bool IsHelperCompanionName(const char* fileName)
{
	if (!fileName) return false;
	if (StringContainsCaseInsensitive(fileName, "PhysicsAsset") ||
		StringContainsCaseInsensitive(fileName, "Physics_Rendering") ||
		StringContainsCaseInsensitive(fileName, "Physics_Shadow") ||
		StringContainsCaseInsensitive(fileName, "_PhysMat"))
	{
		return true;
	}
	char base[256];
	ExtractAssetBaseName(fileName, base, ARRAY_COUNT(base));
	return HasSuffixCaseInsensitive(base, "Skeleton") || StringContainsCaseInsensitive(base, "_Skeleton_");
}

struct FCompanionScanContext
{
	const FCharacterScope* Scope;
	const CGameFileInfo* CharFileInfo;
	EWeaponClass CharWeaponClass;
	TArray<FCompanionModelInfo> Results;
};

static bool ScanCompanionPackage(const CGameFileInfo* file, FCompanionScanContext& c)
{
	if (file == c.CharFileInfo) return true;
	if (!file->IsPackage()) return true;

	const char* cleanFn = file->GetCleanFilename();
	if (IsHelperCompanionName(cleanFn)) return true;
	if (!IsLikely3DModel(cleanFn, file))
		return true; // Must be a 3D model

	char assetName[256];
	ExtractAssetBaseName(cleanFn, assetName, ARRAY_COUNT(assetName));
	if (!assetName[0] || IsHelperCompanionName(assetName)) return true;

	FString relName = file->GetRelativeName();
	const char* pathStr = *relName;

	// Exclude pure non-mesh directories
	if (StringContainsCaseInsensitive(pathStr, "/Texture") ||
		StringContainsCaseInsensitive(pathStr, "/Material") ||
		StringContainsCaseInsensitive(pathStr, "/Audio") ||
		StringContainsCaseInsensitive(pathStr, "/UI/") ||
		StringContainsCaseInsensitive(pathStr, "/Particle") ||
		StringContainsCaseInsensitive(pathStr, "/Effect") ||
		StringContainsCaseInsensitive(pathStr, "/Anim") ||
		StringContainsCaseInsensitive(pathStr, "/Blueprint"))
	{
		return true;
	}

	const FCharacterScope& scope = *c.Scope;
	bool inScope = IsPathInCompanionScope(pathStr, scope);
	bool inCharRes = PathHasPathSegment(pathStr, "CharRes") ||
		StringContainsCaseInsensitive(pathStr, "/CharRes/");
	bool inCharacterRole = StringContainsCaseInsensitive(pathStr, "/Character/Role/") ||
		StringContainsCaseInsensitive(pathStr, "\\Character\\Role\\");

	// Strict character isolation: never suggest another character's models.
	if ((inCharRes || inCharacterRole) && !inScope)
		return true;
	if (!inScope && (StringContainsCaseInsensitive(pathStr, "/LevelSequenceRes/") ||
		StringContainsCaseInsensitive(pathStr, "/SeqRes/")))
		return true;
	if (!scope.ScopePath[0] && scope.CharName[0] && (inCharRes || inCharacterRole) &&
		!StringContainsCaseInsensitive(pathStr, scope.CharName))
	{
		return true;
	}

	char candVariant[64];
	candVariant[0] = 0;
	if (inScope)
		GetCandidateVariant(pathStr, scope.ScopePath, candVariant, ARRAY_COUNT(candVariant));
	bool sameVariant = !scope.Variant[0] || !candVariant[0] || !stricmp(scope.Variant, candVariant);
	bool isSeqRes = StringContainsCaseInsensitive(pathStr, "/SeqRes/");

	bool isWeaponPath = PathHasPathSegment(pathStr, "Weapon") ||
		PathHasPathSegment(pathStr, "Weapons") ||
		PathHasPathSegment(pathStr, "Wuqi") ||
		PathHasPathSegment(pathStr, "Armory");
	bool isPropPath = PathHasPathSegment(pathStr, "Prop") ||
		PathHasPathSegment(pathStr, "Props") ||
		PathHasPathSegment(pathStr, "Cidai");

	int score = 0;
	int categoryType = CAT_PROPS_SIGNATURE;
	FString category = "Companion Model";
	bool bHasCategory = false;

	auto HasAny = [](const char* text, const char* const* tokens, int count) -> bool
	{
		for (int i = 0; i < count; i++)
			if (StringContainsCaseInsensitive(text, tokens[i])) return true;
		return false;
	};

	if (inScope && isWeaponPath)
	{
		static const char* s_BladeTokens[] = { "Sword", "Blade", "Broadblade", "Taidao", "Daodao", "HeavySword", "Jian" };
		static const char* s_GunTokens[] = { "MachineGun", "Gun", "Pistol", "Rifle", "Qiang" };
		static const char* s_BombTokens[] = { "Bomb", "Grenade" };
		static const char* s_SummonTokens[] = { "PumpkinCar", "UniqueSkill", "Vehicle", "Summon", "ZhiFeiJi", "Plane" };
		static const char* s_PartTokens[] = { "BulletShell", "Shell", "Bullet", "Part" };
		static const char* s_EffectTokens[] = { "Rein", "SFX", "Effect" };

		categoryType = CAT_PROPS_SIGNATURE;
		score = 1180;
		category = "Signature Weapon";
		score += 120;
		if (HasAny(assetName, s_PartTokens, ARRAY_COUNT(s_PartTokens)))
		{
			category = "Weapon Part";
			categoryType = CAT_PARTS;
			score = 820;
		}
		else if (HasAny(assetName, s_EffectTokens, ARRAY_COUNT(s_EffectTokens)))
		{
			category = "Effect Mesh";
			categoryType = CAT_PARTS;
			score = 700;
		}
		else if (HasAny(assetName, s_BladeTokens, ARRAY_COUNT(s_BladeTokens)) ||
			HasAny(pathStr, s_BladeTokens, ARRAY_COUNT(s_BladeTokens)))
		{
			category = "Signature Sword";
			score += 60;
			if (StringContainsCaseInsensitive(assetName, "Sword01") ||
				StringContainsCaseInsensitive(assetName, "Blade01") ||
				StringContainsCaseInsensitive(assetName, "Wp01"))
				score += 100;
		}
		else if (HasAny(assetName, s_GunTokens, ARRAY_COUNT(s_GunTokens)))
		{
			category = "Ranged Weapon";
			score += 70;
		}
		else if (HasAny(assetName, s_BombTokens, ARRAY_COUNT(s_BombTokens)))
		{
			category = "Sub Weapon";
			score += 50;
		}
		else if (HasAny(assetName, s_SummonTokens, ARRAY_COUNT(s_SummonTokens)) ||
			HasAny(pathStr, s_SummonTokens, ARRAY_COUNT(s_SummonTokens)))
		{
			category = "Summon Weapon";
			score += 20;
		}

		// Preserve legacy Wuthering Waves subcategories.
		if (StringContainsCaseInsensitive(pathStr, "Bianxing") || StringContainsCaseInsensitive(pathStr, "Transform"))
			category = "Transform Weapon";
		else if (StringContainsCaseInsensitive(pathStr, "Suizhe") || StringContainsCaseInsensitive(pathStr, "Float"))
			category = "Floating Weapon";
		else if (StringContainsCaseInsensitive(pathStr, "ZhiFeiJi") || StringContainsCaseInsensitive(pathStr, "Plane") || StringContainsCaseInsensitive(pathStr, "Diao"))
			category = "Summon Prop";
		else if (StringContainsCaseInsensitive(pathStr, "Cidai") || StringContainsCaseInsensitive(pathStr, "Ribbon"))
			category = "Ribbon Prop";
		bHasCategory = true;
	}
	else if (inScope && isPropPath)
	{
		categoryType = CAT_PARTS;
		category = "Character Prop";
		score = 1050 + 60;
		bHasCategory = true;
	}
	else if (inScope)
	{
		static const char* s_HairTokens[] = { "Hair", "Toufa", "Bangs" };
		static const char* s_FaceTokens[] = { "Face", "Lian" };
		static const char* s_HatTokens[] = { "Hat", "Cap", "Helmet", "Headwear" };
		static const char* s_ClothTokens[] = { "Coat", "Cloth", "Dress", "Skirt", "Yifu", "Armor", "Outfit" };
		static const char* s_AccTokens[] = { "Acc", "Shoushi", "Zhuangshi", "Ring", "Earring", "Bracelet", "Glove", "Shoe", "Boot" };

		categoryType = CAT_PARTS;
		score = 1250;
		if (HasAny(assetName, s_HairTokens, ARRAY_COUNT(s_HairTokens)))
		{
			category = "Hair Part";
			score += 130;
		}
		else if (HasAny(assetName, s_FaceTokens, ARRAY_COUNT(s_FaceTokens)))
		{
			category = "Face Part";
			score += 120;
		}
		else if (HasAny(assetName, s_HatTokens, ARRAY_COUNT(s_HatTokens)))
		{
			category = "Hat Part";
			score += 110;
		}
		else if (HasAny(assetName, s_ClothTokens, ARRAY_COUNT(s_ClothTokens)))
		{
			category = "Clothing Part";
			score += 85;
		}
		else if (HasAny(assetName, s_AccTokens, ARRAY_COUNT(s_AccTokens)))
		{
			category = "Accessory Part";
			score += 70;
		}
		else
		{
			category = "Character Part";
			score += 50;
		}
		bHasCategory = true;
	}
	else if (isWeaponPath)
	{
		// TIER 3 & 4: Global weapon archives outside the character folder.
		bool bMatchesClass = false;
		const char* typeName = "General Weapon";

		if (c.CharWeaponClass == WP_BROADBLADE &&
			(StringContainsCaseInsensitive(pathStr, "Broadblade") || StringContainsCaseInsensitive(pathStr, "Taidao") ||
			 StringContainsCaseInsensitive(pathStr, "Daodao") || StringContainsCaseInsensitive(assetName, "Wp01") ||
			 StringContainsCaseInsensitive(pathStr, "HeavySword")))
		{
			bMatchesClass = true;
			typeName = "Broadblade (Compatible)";
		}
		else if (c.CharWeaponClass == WP_SWORD &&
			(StringContainsCaseInsensitive(pathStr, "Sword") || StringContainsCaseInsensitive(pathStr, "Jian") ||
			 StringContainsCaseInsensitive(pathStr, "Danjian") || StringContainsCaseInsensitive(assetName, "Wp02") ||
			 StringContainsCaseInsensitive(pathStr, "OneHandSword")))
		{
			bMatchesClass = true;
			typeName = "Sword (Compatible)";
		}
		else if (c.CharWeaponClass == WP_PISTOLS &&
			(StringContainsCaseInsensitive(pathStr, "Pistol") || StringContainsCaseInsensitive(pathStr, "Gun") ||
			 StringContainsCaseInsensitive(pathStr, "Qiang") || StringContainsCaseInsensitive(assetName, "Wp03") ||
			 StringContainsCaseInsensitive(pathStr, "DualPistols")))
		{
			bMatchesClass = true;
			typeName = "Pistols (Compatible)";
		}
		else if (c.CharWeaponClass == WP_GAUNTLETS &&
			(StringContainsCaseInsensitive(pathStr, "Gauntlet") || StringContainsCaseInsensitive(pathStr, "Fist") ||
			 StringContainsCaseInsensitive(pathStr, "Quantao") || StringContainsCaseInsensitive(assetName, "Wp04") ||
			 StringContainsCaseInsensitive(pathStr, "Shoutao")))
		{
			bMatchesClass = true;
			typeName = "Gauntlets (Compatible)";
		}
		else if (c.CharWeaponClass == WP_RECTIFIER &&
			(StringContainsCaseInsensitive(pathStr, "Rectifier") || StringContainsCaseInsensitive(pathStr, "Fazhi") ||
			 StringContainsCaseInsensitive(pathStr, "Yin") || StringContainsCaseInsensitive(assetName, "Wp05") ||
			 StringContainsCaseInsensitive(pathStr, "Pan")))
		{
			bMatchesClass = true;
			typeName = "Rectifier (Compatible)";
		}

		if (bMatchesClass)
		{
			score = 700;
			categoryType = CAT_COMPATIBLE_WEAPONS;
			category = typeName;
		}
		else
		{
			score = 400;
			categoryType = CAT_ALL_WEAPONS;
			category = "General Weapon";
		}
		bHasCategory = true;
	}

	if (!bHasCategory || score <= 0)
		return true;

	if (inScope)
	{
		score += sameVariant ? 120 : -600;
		if (isSeqRes) score -= 40;
		if (scope.Variant[0] && candVariant[0] && sameVariant) score += 15;
		if (PathHasPathSegment(pathStr, "Combat")) score += 40;
		if (PathHasPathSegment(pathStr, "Show")) score -= 30;
	}
	if (StringContainsCaseInsensitive(assetName, "SK_")) score += 25;
	else if (StringContainsCaseInsensitive(assetName, "SM_")) score += 15;

	FCompanionModelInfo info;
	info.PackagePath = relName;
	info.CleanFilename = cleanFn;
	info.FileInfo = file;
	info.ConfidenceScore = score;
	info.Category = category;
	info.CategoryType = categoryType;
	info.bIsSkeletal = !strnicmp(assetName, "SK_", 3) || !strnicmp(assetName, "Skel_", 5);
	info.DisplayName = assetName;
	c.Results.Add(info);
	return true;
}


void FRelevantModelDetector::ClearCache()
{
	CachedResults.Empty();
	LastAnalyzedObject = NULL;
}

const TArray<FCompanionModelInfo>& FRelevantModelDetector::GetCompanionModels(const UObject* CurrentObj, const CSkeletalMesh* CharMesh)
{
	if (!CurrentObj)
	{
		static TArray<FCompanionModelInfo> s_Empty;
		return s_Empty;
	}

	if (CurrentObj != LastAnalyzedObject)
	{
		TArray<FCompanionModelInfo> dummy;
		FindCompanionModels(CurrentObj, CharMesh, dummy);
	}

	return CachedResults;
}

bool FRelevantModelDetector::IsAttached(const CGameFileInfo* FileInfo)
{
	if (!FileInfo) return false;
	for (int a = 0; a < AttachedMeshes.Num(); a++)
	{
		if (!AttachedMeshes[a].bAttached) continue;
		if (AttachedMeshes[a].bIsSkeletal)
		{
			CSkelMeshInstance* smi = (CSkelMeshInstance*)AttachedMeshes[a].MeshInst;
			if (smi && smi->pMesh && smi->pMesh->OriginalMesh && smi->pMesh->OriginalMesh->Package)
			{
				if (smi->pMesh->OriginalMesh->Package->FileInfo == FileInfo)
					return true;
			}
		}
		else
		{
			CStatMeshInstance* smi = (CStatMeshInstance*)AttachedMeshes[a].MeshInst;
			if (smi && smi->GetMesh() && smi->GetMesh()->OriginalMesh && smi->GetMesh()->OriginalMesh->Package)
			{
				if (smi->GetMesh()->OriginalMesh->Package->FileInfo == FileInfo)
					return true;
			}
		}
	}
	return false;
}

void FRelevantModelDetector::FindCompanionModels(const UObject* CurrentObj, const CSkeletalMesh* CharMesh, TArray<FCompanionModelInfo>& OutModels)
{
	if (!CurrentObj)
	{
		OutModels.Empty();
		return;
	}

	if (CurrentObj == LastAnalyzedObject && CachedResults.Num() > 0)
	{
		CopyCompanionArray(CachedResults, OutModels);
		return;
	}

	ClearCache();
	LastAnalyzedObject = CurrentObj;

	const CGameFileInfo* charFileInfo = CurrentObj->Package ? CurrentObj->Package->FileInfo : NULL;
	FString charFolderPath;
	if (charFileInfo)
		charFolderPath = charFileInfo->GetPath();
	else
		charFolderPath = CurrentObj->GetPackageName();

	FCharacterScope scope;
	ExtractCompanionScope(*charFolderPath, CurrentObj->Name, scope);

	// Detect character weapon class (kept for compatible global weapon archives)
	EWeaponClass weaponClass = DetectRoleWeaponClass(scope.CharName, CharMesh);

	FCompanionScanContext ctx;
	ctx.Scope = &scope;
	ctx.CharFileInfo = charFileInfo;
	ctx.CharWeaponClass = weaponClass;

	appEnumGameFiles(ScanCompanionPackage, ctx);

	// Sort results by score descending (deterministic tie-break by filename)
	ctx.Results.Sort([](const FCompanionModelInfo& a, const FCompanionModelInfo& b) -> int
	{
		int diff = b.ConfidenceScore - a.ConfidenceScore;
		if (diff) return diff;
		return stricmp(*a.CleanFilename, *b.CleanFilename);
	});

	// Deduplicate by package path and asset filename (SeqRes copies of the same
	// model), keeping the highest-ranked occurrence, then cap at 100 items.
	TArray<FCompanionModelInfo> finalResults;
	finalResults.Empty(ctx.Results.Num() < 100 ? ctx.Results.Num() : 100);
	for (int i = 0; i < ctx.Results.Num() && finalResults.Num() < 100; i++)
	{
		const FCompanionModelInfo& candidate = ctx.Results[i];
		bool bExists = false;
		for (int j = 0; j < finalResults.Num(); j++)
		{
			if (!stricmp(*finalResults[j].PackagePath, *candidate.PackagePath) ||
				!stricmp(*finalResults[j].CleanFilename, *candidate.CleanFilename))
			{
				bExists = true;
				break;
			}
		}
		if (!bExists)
			finalResults.Add(candidate);
	}

	CopyCompanionArray(finalResults, CachedResults);
	CopyCompanionArray(CachedResults, OutModels);
}

static const char* kSkeletonAttachmentPoint = "(Skeleton)";

static void ToLowerCopy(const char* src, char* dst, int dstLen)
{
	if (!dst || dstLen <= 0) return;
	int i = 0;
	if (src)
	{
		for (; src[i] && i < dstLen - 1; i++)
		{
			char c = src[i];
			dst[i] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
		}
	}
	dst[i] = 0;
}

static bool StrContainsTokenLike(const char* lowerText, const char* token)
{
	if (!lowerText || !token || !token[0]) return false;
	return strstr(lowerText, token) != NULL;
}

enum EAttachmentRole
{
	ATTACH_AUTO = 0,
	ATTACH_RIGHT_HAND,
	ATTACH_LEFT_HAND,
	ATTACH_HEAD,
	ATTACH_CHEST,
	ATTACH_ROOT,
};

static int ScoreSocketLike(const char* Name, const char* BoneName, bool bIsSocket, EAttachmentRole role)
{
	char lowName[192], lowBone[192];
	ToLowerCopy(Name ? Name : "", lowName, ARRAY_COUNT(lowName));
	ToLowerCopy(BoneName ? BoneName : "", lowBone, ARRAY_COUNT(lowBone));

	auto Has = [&](const char* token) -> bool
	{
		return StrContainsTokenLike(lowName, token) || StrContainsTokenLike(lowBone, token);
	};

	auto EndsSide = [&](const char* suffix) -> bool
	{
		int len = strlen(lowName);
		int sl = strlen(suffix);
		if (len >= sl && !strcmp(lowName + len - sl, suffix)) return true;
		len = strlen(lowBone);
		return len >= sl && !strcmp(lowBone + len - sl, suffix);
	};

	int score = 0;
	if (bIsSocket) score += 40;

	// Heavily penalize FX and special-purpose sockets.
	if (Has("soc_fx") || Has("fx_") || Has("effect") || Has("vfx") || Has("audio") ||
		Has("lookat") || Has("monster") || Has("horse") || Has("jelly") ||
		Has("skirt") || Has("stepcounter") || Has("dressfire") || Has("charge") ||
		Has("shield_effect") || Has("attrackline"))
	{
		score -= 2000;
	}

	bool bRight = Has("right") || Has("rhs") || EndsSide("_r") || EndsSide(" r");
	bool bLeft = Has("left") || Has("lhs") || EndsSide("_l") || EndsSide(" l");
	if (strstr(lowName, "_r_") || strstr(lowName, "_r")) bRight = true;
	if (strstr(lowName, "_l_") || strstr(lowName, "_l")) bLeft = true;
	if (strstr(lowBone, "_r")) bRight = true;
	if (strstr(lowBone, "_l")) bLeft = true;
	if (strstr(lowName, "right")) bRight = true;
	if (strstr(lowName, "left")) bLeft = true;

	bool bHand = Has("hand");
	bool bWeapon = Has("weapon") || Has("wp_") || Has("wp") || Has("wuqi") || Has("sword") || Has("blade");
	bool bHead = Has("head");
	bool bHat = Has("hat") || Has("helmet") || Has("cap");
	bool bHair = Has("hair");
	bool bFace = Has("face");
	bool bChest = Has("spine") || Has("chest") || Has("torso") || Has("back") || Has("neck");

	switch (role)
	{
	case ATTACH_HEAD:
		if (strstr(lowName, "hat_head") || strstr(lowName, "hathead")) score += 1200;
		if (bHat && bHead) score += 900;
		else if (bHat) score += 600;
		if (bHead) score += 450;
		if (bHair) score += 350;
		if (bFace) score += 350;
		if (strstr(lowBone, "head")) score += 250;
		break;
	case ATTACH_RIGHT_HAND:
	case ATTACH_LEFT_HAND:
	{
		bool wantLeft = (role == ATTACH_LEFT_HAND);
		if (bWeapon) score += 240;
		if (bHand) score += 220;
		if (Has("wp_hand") || strstr(lowName, "wp_hand") || strstr(lowBone, "wp_hand")) score += 320;
		if (wantLeft)
		{
			if (bLeft) score += 300;
			if (bRight) score -= 500;
		}
		else
		{
			if (bRight) score += 300;
			if (bLeft) score -= 500;
		}
		if (Has("shield") && wantLeft) score += 180;
		if (Has("holdinghand")) score += wantLeft ? 40 : -250;
		break;
	}
	case ATTACH_CHEST:
		if (bChest) score += 300;
		if (Has("spine_03") || Has("spine3")) score += 120;
		if (Has("spine_02") || Has("spine2")) score += 80;
		if (Has("chest")) score += 100;
		if (Has("back")) score += 80;
		break;
	case ATTACH_ROOT:
	default:
		if (strstr(lowBone, "root") && !Has("fx") && !Has("effect")) score += 300;
		if (!strcmp(lowName, "root")) score += 500;
		break;
	}
	return score;
}

static bool IsHeadCompanionName(const char* Name, const char* PackagePath)
{
	if (!Name && !PackagePath) return false;
	static const char* s_HeadTokens[] = {
		"Hair", "Toufa", "Bangs", "Face", "Lian", "Hat", "Cap", "Helmet",
		"Headwear", "Headgear", "Glasses", "Mask"
	};
	for (int i = 0; i < ARRAY_COUNT(s_HeadTokens); i++)
	{
		if ((Name && StringContainsCaseInsensitive(Name, s_HeadTokens[i])) ||
			(PackagePath && StringContainsCaseInsensitive(PackagePath, s_HeadTokens[i])))
			return true;
	}
	return false;
}

static bool IsWeaponCompanionName(const char* Name, const char* PackagePath)
{
	static const char* s_WeaponTokens[] = {
		"Weapon", "Weapons", "Wuqi", "Sword", "Blade", "Broadblade", "Wp0",
		"Wp_", "MachineGun", "Gun", "Pistol", "Rifle", "Shield", "Bomb",
		"PumpkinCar", "Armory"
	};
	for (int i = 0; i < ARRAY_COUNT(s_WeaponTokens); i++)
	{
		if ((Name && StringContainsCaseInsensitive(Name, s_WeaponTokens[i])) ||
			(PackagePath && StringContainsCaseInsensitive(PackagePath, s_WeaponTokens[i])))
			return true;
	}
	return false;
}

static bool IsBackOrChestCompanionName(const char* Name, const char* PackagePath)
{
	static const char* s_Tokens[] = { "Cape", "Wing", "Back", "Cloak", "Backpack", "Tail" };
	for (int i = 0; i < ARRAY_COUNT(s_Tokens); i++)
	{
		if ((Name && StringContainsCaseInsensitive(Name, s_Tokens[i])) ||
			(PackagePath && StringContainsCaseInsensitive(PackagePath, s_Tokens[i])))
			return true;
	}
	return false;
}

const char* FRelevantModelDetector::FindBestAttachmentPoint(const CSkeletalMesh* CharMesh, const char* WeaponName, const char* PackagePath)
{
	if (!CharMesh) return "None";

	const char* safeName = WeaponName ? WeaponName : "";

	EAttachmentRole role = ATTACH_AUTO;
	if (IsHeadCompanionName(safeName, PackagePath))
	{
		role = ATTACH_HEAD;
	}
	else if (IsWeaponCompanionName(safeName, PackagePath))
	{
		bool bPreferLeft = StringContainsCaseInsensitive(safeName, "Left") ||
			StringContainsCaseInsensitive(safeName, "Shield") ||
			StringContainsCaseInsensitive(safeName, "_L_") ||
			StringContainsCaseInsensitive(safeName, "_L.");
		role = bPreferLeft ? ATTACH_LEFT_HAND : ATTACH_RIGHT_HAND;
	}
	else if (IsBackOrChestCompanionName(safeName, PackagePath))
	{
		role = ATTACH_CHEST;
	}

	auto FindBoneByName = [&](const char* name) -> const char*
	{
		for (int b = 0; b < CharMesh->RefSkeleton.Num(); b++)
			if (!stricmp(*CharMesh->RefSkeleton[b].Name, name))
				return *CharMesh->RefSkeleton[b].Name;
		return NULL;
	};

	if (role == ATTACH_AUTO)
	{
		if (StringContainsCaseInsensitive(safeName, "bag") ||
			StringContainsCaseInsensitive(safeName, "prop") ||
			(PackagePath && (StringContainsCaseInsensitive(PackagePath, "/Prop/") ||
				StringContainsCaseInsensitive(PackagePath, "/Props/"))))
			role = ATTACH_CHEST;
		else
			role = ATTACH_RIGHT_HAND;
	}

	const char* bestName = NULL;
	int bestScore = 0;

	// 1. Score sockets (preferred)
	for (int i = 0; i < CharMesh->Sockets.Num(); i++)
	{
		const CSkelMeshSocket& s = CharMesh->Sockets[i];
		int sc = ScoreSocketLike(*s.Name, *s.Bone, true, role);
		if (sc > bestScore)
		{
			bestScore = sc;
			bestName = *s.Name;
		}
	}

	// 2. Score bones if no good socket match
	if (bestScore < 300)
	{
		for (int b = 0; b < CharMesh->RefSkeleton.Num(); b++)
		{
			int sc = ScoreSocketLike(*CharMesh->RefSkeleton[b].Name, "", false, role);
			if (sc > bestScore)
			{
				bestScore = sc;
				bestName = *CharMesh->RefSkeleton[b].Name;
			}
		}
	}

	if (bestName && bestScore > 0)
		return bestName;

	// 3. Explicit semantic fallbacks before root.
	if (role == ATTACH_HEAD)
	{
		static const char* s_HeadBones[] = { "Head", "head", "head1", "Bip01 Head", "Bip001 Head" };
		for (int i = 0; i < ARRAY_COUNT(s_HeadBones); i++)
		{
			const char* b = FindBoneByName(s_HeadBones[i]);
			if (b) return b;
		}
	}
	if (role == ATTACH_LEFT_HAND || role == ATTACH_RIGHT_HAND)
	{
		const char* side = (role == ATTACH_LEFT_HAND) ? "l" : "r";
		const char* sideUpper = (role == ATTACH_LEFT_HAND) ? "L" : "R";
		char names[6][64];
		appSprintf(ARRAY_ARG(names[0]), "hand_%s", side);
		appSprintf(ARRAY_ARG(names[1]), "Hand_%s", sideUpper);
		appSprintf(ARRAY_ARG(names[2]), "Wp_Hand_%s", sideUpper);
		appSprintf(ARRAY_ARG(names[3]), "weapon_%s_hand", side);
		appSprintf(ARRAY_ARG(names[4]), "%sHand", (role == ATTACH_LEFT_HAND) ? "Left" : "Right");
		appSprintf(ARRAY_ARG(names[5]), "Bip01 %s Hand", (role == ATTACH_LEFT_HAND) ? "L" : "R");
		for (int i = 0; i < ARRAY_COUNT(names); i++)
		{
			const char* b = FindBoneByName(names[i]);
			if (b) return b;
		}
	}
	if (role == ATTACH_CHEST)
	{
		static const char* s_ChestBones[] = { "spine_03", "spine_02", "spine_01", "spine3", "spine2", "spine1", "Chest", "chest" };
		for (int i = 0; i < ARRAY_COUNT(s_ChestBones); i++)
		{
			const char* b = FindBoneByName(s_ChestBones[i]);
			if (b) return b;
		}
	}

	// 4. Root bone fallback (identity-space for most models, never the first VFX socket).
	{
		const char* root = FindBoneByName("root");
		if (root) return root;
		if (CharMesh->RefSkeleton.Num() > 0)
			return *CharMesh->RefSkeleton[0].Name;
		if (CharMesh->Sockets.Num() > 0)
			return *CharMesh->Sockets[0].Name;
	}
	return "None";
}


void FRelevantModelDetector::AttachMesh(void* MeshInst, bool bIsSkeletal, const char* SocketOrBoneName, const CSkeletalMesh* ParentMesh)
{
	if (!MeshInst || !SocketOrBoneName) return;

	FMeshAttachment* existing = GetAttachment(MeshInst);
	if (!existing)
	{
		FMeshAttachment newAtt;
		newAtt.MeshInst = MeshInst;
		newAtt.bIsSkeletal = bIsSkeletal;
		AttachedMeshes.Add(newAtt);
		existing = &AttachedMeshes.Last();
	}

	existing->bAttached = true;
	existing->bIsSkeletal = bIsSkeletal;
	appStrncpyz(existing->SocketOrBoneName, SocketOrBoneName, ARRAY_COUNT(existing->SocketOrBoneName));
	existing->SocketIndex = -1;
	existing->BoneIndex = -1;

	if (!stricmp(SocketOrBoneName, kSkeletonAttachmentPoint))
	{
		// Identity/model-space attachment for companions sharing the parent skeleton.
		return;
	}

	if (ParentMesh)
	{
		// Find in Sockets
		for (int i = 0; i < ParentMesh->Sockets.Num(); i++)
		{
			if (!stricmp(ParentMesh->Sockets[i].Name, SocketOrBoneName))
			{
				existing->SocketIndex = i;
				for (int b = 0; b < ParentMesh->RefSkeleton.Num(); b++)
				{
					if (!stricmp(ParentMesh->RefSkeleton[b].Name, ParentMesh->Sockets[i].Bone))
					{
						existing->BoneIndex = b;
						break;
					}
				}
				return;
			}
		}

		// Find in RefSkeleton directly
		for (int b = 0; b < ParentMesh->RefSkeleton.Num(); b++)
		{
			if (!stricmp(ParentMesh->RefSkeleton[b].Name, SocketOrBoneName))
			{
				existing->BoneIndex = b;
				return;
			}
		}
	}
}

void FRelevantModelDetector::DetachMesh(void* MeshInst)
{
	FMeshAttachment* att = GetAttachment(MeshInst);
	if (att)
	{
		att->bAttached = false;
	}
}

FMeshAttachment* FRelevantModelDetector::GetAttachment(const void* MeshInst)
{
	if (!MeshInst) return NULL;
	for (int i = 0; i < AttachedMeshes.Num(); i++)
	{
		if (AttachedMeshes[i].MeshInst == MeshInst)
			return &AttachedMeshes[i];
	}
	return NULL;
}

void FRelevantModelDetector::RemoveAttachment(const void* MeshInst)
{
	for (int i = 0; i < AttachedMeshes.Num(); i++)
	{
		if (AttachedMeshes[i].MeshInst == MeshInst)
		{
			AttachedMeshes.RemoveAt(i);
			return;
		}
	}
}

void FRelevantModelDetector::ClearAllAttachments()
{
	AttachedMeshes.Empty();
}

int FRelevantModelDetector::GetAttachmentCount()
{
	return AttachedMeshes.Num();
}

FMeshAttachment* FRelevantModelDetector::GetAttachmentByIndex(int index)
{
	if (index >= 0 && index < AttachedMeshes.Num())
		return &AttachedMeshes[index];
	return NULL;
}

bool FRelevantModelDetector::ComputeAttachmentCoords(const CSkelMeshInstance* ParentInst, const FMeshAttachment& Att, CCoords& OutCoords)
{
	if (!ParentInst || !ParentInst->pMesh)
		return false;

	if (!stricmp(Att.SocketOrBoneName, kSkeletonAttachmentPoint))
	{
		// Shared-skeleton companion: authored in the parent's model space and
		// animated by the same anim set, so no extra socket transform is needed.
		OutCoords = identCoords;
		return true;
	}

	// 1. If socket index is valid:
	if (Att.SocketIndex >= 0 && Att.SocketIndex < ParentInst->pMesh->Sockets.Num())
	{
		return ParentInst->GetSocketCoords(Att.SocketIndex, OutCoords);
	}

	// 2. If bone index is valid:
	if (Att.BoneIndex >= 0 && Att.BoneIndex < ParentInst->pMesh->RefSkeleton.Num())
	{
		return ParentInst->GetBoneCoords(Att.BoneIndex, OutCoords);
	}

	// 3. Fallback lookup by name:
	if (Att.SocketOrBoneName[0])
	{
		for (int i = 0; i < ParentInst->pMesh->Sockets.Num(); i++)
		{
			if (!stricmp(ParentInst->pMesh->Sockets[i].Name, Att.SocketOrBoneName))
			{
				return ParentInst->GetSocketCoords(i, OutCoords);
			}
		}

		int boneIdx = ParentInst->FindBone(Att.SocketOrBoneName);
		if (boneIdx != INDEX_NONE)
		{
			return ParentInst->GetBoneCoords(boneIdx, OutCoords);
		}
	}

	return false;
}

const char* FRelevantModelDetector::FindMatchingAnim(const char* CharAnimName, const CSkelMeshInstance* WeaponInst)
{
	if (!CharAnimName || !WeaponInst || WeaponInst->GetAnimCount() <= 0)
		return NULL;
	if (!stricmp(CharAnimName, "None"))
		return NULL;

	// 1. Exact match check
	for (int i = 0; i < WeaponInst->GetAnimCount(); i++)
	{
		const char* wName = WeaponInst->GetAnimName(i);
		if (wName && !stricmp(wName, CharAnimName))
			return wName;
	}

	// 2. Extract action prefix/tokens from CharAnimName (e.g. "Attack04" from "Attack04_GD_Aimisi")
	char actionToken[64] = { 0 };
	const char* p = CharAnimName;
	int ti = 0;
	while (*p && *p != '_' && ti < ARRAY_COUNT(actionToken) - 1)
	{
		actionToken[ti++] = *p++;
	}
	actionToken[ti] = 0;

	if (actionToken[0])
	{
		for (int i = 0; i < WeaponInst->GetAnimCount(); i++)
		{
			const char* wName = WeaponInst->GetAnimName(i);
			if (wName && StringContainsCaseInsensitive(wName, actionToken))
			{
				return wName;
			}
		}
	}

	// 3. Check cutscene tokens (e.g. "M0336_Cam001")
	char cutsceneToken[64] = { 0 };
	const char* mPtr = appStristr(CharAnimName, "M0");
	if (mPtr)
	{
		int ci = 0;
		while (*mPtr && *mPtr != '_' && ci < ARRAY_COUNT(cutsceneToken) - 1)
		{
			cutsceneToken[ci++] = *mPtr++;
		}
		cutsceneToken[ci] = 0;
		if (cutsceneToken[0])
		{
			for (int i = 0; i < WeaponInst->GetAnimCount(); i++)
			{
				const char* wName = WeaponInst->GetAnimName(i);
				if (wName && StringContainsCaseInsensitive(wName, cutsceneToken))
				{
					return wName;
				}
			}
		}
	}

	// 4. Check general keywords (Stand, Idle, Run, Walk)
	static const char* s_GeneralKeywords[] = { "Stand", "Idle", "Run", "Walk", "Jump" };
	for (int k = 0; k < ARRAY_COUNT(s_GeneralKeywords); k++)
	{
		if (StringContainsCaseInsensitive(CharAnimName, s_GeneralKeywords[k]))
		{
			for (int i = 0; i < WeaponInst->GetAnimCount(); i++)
			{
				const char* wName = WeaponInst->GetAnimName(i);
				if (wName && StringContainsCaseInsensitive(wName, s_GeneralKeywords[k]))
				{
					return wName;
				}
			}
		}
	}

	// Fallback to first animation if available
	if (WeaponInst->GetAnimCount() > 0)
	{
		return WeaponInst->GetAnimName(0);
	}
	return NULL;
}

void FRelevantModelDetector::SyncAnimations(CSkelMeshViewer* Viewer)
{
	if (!Viewer) return;

	CSkelMeshInstance* mainInst = Viewer->GetSkelInst();
	if (!mainInst) return;

	const char* charAnimName = NULL;
	float charFrame = 0.0f, charNumFrames = 1.0f, charRate = 0.0f;
	mainInst->GetAnimParams(0, charAnimName, charFrame, charNumFrames, charRate);

	bool bCharPlaying = (charRate != 0.0f);

	for (int i = 0; i < AttachedMeshes.Num(); i++)
	{
		FMeshAttachment& att = AttachedMeshes[i];
		if (!att.bAttached || !att.bSyncAnim || !att.bIsSkeletal) continue;

		CSkelMeshInstance* weaponInst = (CSkelMeshInstance*)att.MeshInst;
		if (!weaponInst || weaponInst->GetAnimCount() <= 0) continue;

		if (charAnimName && strcmp(charAnimName, "None") != 0 && att.CurrentCharAnim != charAnimName)
		{
			att.CurrentCharAnim = charAnimName;
			const char* matched = FindMatchingAnim(charAnimName, weaponInst);
			if (matched)
			{
				att.MatchedAnim = matched;
				if (bCharPlaying)
				{
					weaponInst->LoopAnim(matched, 1.0f);
				}
				else
				{
					weaponInst->PlayAnim(matched, 1.0f);
				}
			}
		}

		if (charNumFrames > 1.0f)
		{
			float progress = charFrame / (charNumFrames - 1.0f);
			const CAnimSequence* wSeq = weaponInst->GetAnim(0);
			if (wSeq && wSeq->NumFrames > 1)
			{
				float wFrame = progress * (float)(wSeq->NumFrames - 1);
				if (!bCharPlaying)
				{
					weaponInst->FreezeAnimAt(wFrame);
				}
			}
		}
	}
}

bool FRelevantModelDetector::LoadAndAttachCompanion(const FCompanionModelInfo& Companion, CSkelMeshViewer* Viewer)
{
	if (!Viewer || !Companion.FileInfo) return false;

	TRY {
		UnPackage* package = UnPackage::LoadPackage(Companion.FileInfo);
		if (!package)
		{
			appPrintf("WARNING: Failed to load package %s\n", *Companion.PackagePath);
			return false;
		}
		if (!LoadWholePackage(package))
		{
			appPrintf("WARNING: Failed to load package content for %s\n", *Companion.PackagePath);
			return false;
		}

		// Find the best renderable 3D model export in the package. Prefer valid
		// skeletal meshes over static meshes and skip empty placeholder exports.
		UObject* skelObject = NULL;
		CSkeletalMesh* skelMesh = NULL;
		UObject* statObject = NULL;
		CStaticMesh* statMesh = NULL;
		for (int i = 0; i < package->Summary.ExportCount; i++)
		{
			UObject* obj = package->GetExport(i).Object;
			if (!obj || !CUmodelApp::Is3DModel(obj)) continue;

			CSkeletalMesh* sm = CUmodelApp::GetSkelMeshFromObject(obj);
			if (sm && sm->Lods.Num() > 0 && sm->Lods[0].NumVerts > 0)
			{
				if (!skelMesh)
				{
					skelMesh = sm;
					skelObject = obj;
				}
				continue;
			}

			CStaticMesh* st = CUmodelApp::GetStatMeshFromObject(obj);
			if (st && st->Lods.Num() > 0 && st->Lods[0].NumVerts > 0)
			{
				if (!statMesh)
				{
					statMesh = st;
					statObject = obj;
				}
			}
		}

		if (skelMesh && skelObject)
		{
			CSkelMeshInstance* weaponInst = NULL;
			for (int t = 0; t < CSkelMeshViewer::TaggedMeshes.Num(); t++)
			{
				if (CSkelMeshViewer::TaggedMeshes[t]->pMesh == skelMesh)
				{
					weaponInst = CSkelMeshViewer::TaggedMeshes[t];
					break;
				}
			}
			if (!weaponInst)
			{
				if (!CSkelMeshViewer::AddTaggedMesh(skelMesh))
				{
					appPrintf("WARNING: Failed to tag skeletal mesh %s\n", skelObject->Name);
					return false;
				}
				weaponInst = CSkelMeshViewer::TaggedMeshes.Last();
			}

			bool bSharedSkeleton = false;
			const CAnimSet* animSetForCompanion = NULL;
#if UNREAL4
			if (skelObject->IsA("SkeletalMesh4"))
			{
				USkeletalMesh4* m4 = static_cast<USkeletalMesh4*>(skelObject);
				USkeleton* mainSkeleton = Viewer->GetSkeleton();
				if (m4->Skeleton && mainSkeleton &&
					(m4->Skeleton == mainSkeleton || !stricmp(m4->Skeleton->Name, mainSkeleton->Name)))
				{
					bSharedSkeleton = true;
					animSetForCompanion = Viewer->GetActiveAnimSet();
					if (!animSetForCompanion) animSetForCompanion = mainSkeleton->ConvertedAnim;
				}
				else if (m4->Skeleton && m4->Skeleton->ConvertedAnim)
				{
					animSetForCompanion = m4->Skeleton->ConvertedAnim;
				}
			}
#endif
			if (animSetForCompanion)
				weaponInst->SetAnim(animSetForCompanion);

			const char* bestSocket = NULL;
			if (bSharedSkeleton)
			{
				// Hair/face/hat and model-space weapons share the character skeleton;
				// keep them in the same model space and synchronize the same anim set.
				bestSocket = "(Skeleton)";
			}
			else
			{
				bestSocket = FindBestAttachmentPoint(Viewer->GetMesh(), *Companion.CleanFilename, *Companion.PackagePath);
			}
			AttachMesh(weaponInst, true, bestSocket, Viewer->GetMesh());

			SyncAnimations(Viewer);
			Viewer->RecalculateBounds();
			return true;
		}

		if (statMesh && statObject)
		{
			CStatMeshInstance* statInst = NULL;
			for (int t = 0; t < CMeshViewer::TaggedStaticMeshes.Num(); t++)
			{
				if (CMeshViewer::TaggedStaticMeshes[t]->GetMesh() == statMesh)
				{
					statInst = CMeshViewer::TaggedStaticMeshes[t];
					break;
				}
			}
			if (!statInst)
			{
				if (!CMeshViewer::AddTaggedStaticMesh(statMesh))
				{
					appPrintf("WARNING: Failed to tag static mesh %s\n", statObject->Name);
					return false;
				}
				statInst = CMeshViewer::TaggedStaticMeshes.Last();
			}

			const char* bestSocket = FindBestAttachmentPoint(Viewer->GetMesh(), *Companion.CleanFilename, *Companion.PackagePath);
			AttachMesh(statInst, false, bestSocket, Viewer->GetMesh());
			Viewer->RecalculateBounds();
			return true;
		}

		appPrintf("WARNING: No valid 3D model found in %s\n", *Companion.PackagePath);
		return false;
	} CATCH {
		appPrintf("ERROR: Exception caught loading companion package %s\n", *Companion.PackagePath);
		return false;
	}
}

#endif // RENDERING

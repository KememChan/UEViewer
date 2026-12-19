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

struct FCompanionScanContext
{
	const char* CharToken;
	const char* CharPath;
	const char* CharFolder;
	const CGameFileInfo* CharFileInfo;
	EWeaponClass CharWeaponClass;
	TArray<FCompanionModelInfo> Results;
};

static bool ScanCompanionPackage(const CGameFileInfo* file, FCompanionScanContext& c)
{
	if (file == c.CharFileInfo) return true;
	if (!file->IsPackage()) return true;

	const char* cleanFn = file->GetCleanFilename();
	if (!IsLikely3DModel(cleanFn, file))
	{
		return true; // Must be a 3D model!
	}

	FString relName = file->GetRelativeName();
	const char* pathStr = *relName;

	// Exclude pure non-mesh directories
	if (StringContainsCaseInsensitive(pathStr, "/Texture") ||
		StringContainsCaseInsensitive(pathStr, "/Material") ||
		StringContainsCaseInsensitive(pathStr, "/Audio") ||
		StringContainsCaseInsensitive(pathStr, "/UI/") ||
		StringContainsCaseInsensitive(pathStr, "/Particle") ||
		StringContainsCaseInsensitive(pathStr, "/Effect") ||
		StringContainsCaseInsensitive(pathStr, "/Anim"))
	{
		return true;
	}

	// STRICT EXCLUSION: If under /Character/Role/ or \Character\Role\, must belong to current character!
	// Any other character's model is NEVER a companion!
	if (StringContainsCaseInsensitive(pathStr, "Character/Role") || StringContainsCaseInsensitive(pathStr, "Character\\Role"))
	{
		if (!c.CharToken[0] || !StringContainsCaseInsensitive(pathStr, c.CharToken))
		{
			return true;
		}
	}

	int score = 0;
	int categoryType = CAT_PROPS_SIGNATURE;
	FString category = "Companion Model";

	// TIER 1: Character's Own Dedicated Prop / Weapon folder (e.g. "QingxiaoProp", "TaidaonvProp", or inside char's own /Prop or /Weapon)
	char wwPropFolder[128];
	appSprintf(ARRAY_ARG(wwPropFolder), "%sProp", c.CharToken);
	bool bInPropFolder = (c.CharToken[0] && StringContainsCaseInsensitive(pathStr, wwPropFolder));
	bool bInCharWeaponFolder = (c.CharFolder[0] && strlen(c.CharFolder) > 10 && StringContainsCaseInsensitive(pathStr, c.CharFolder) &&
								(StringContainsCaseInsensitive(pathStr, "/Weapon") || StringContainsCaseInsensitive(pathStr, "\\Weapon") ||
								 StringContainsCaseInsensitive(pathStr, "/Prop") || StringContainsCaseInsensitive(pathStr, "\\Prop") ||
								 StringContainsCaseInsensitive(pathStr, "/Wuqi") || StringContainsCaseInsensitive(pathStr, "\\Wuqi")));

	if (bInPropFolder || bInCharWeaponFolder)
	{
		score = 1200;
		categoryType = CAT_PROPS_SIGNATURE;
		if (StringContainsCaseInsensitive(pathStr, "Bianxing") || StringContainsCaseInsensitive(pathStr, "Transform"))
		{
			category = "Transform Weapon";
			score += 100;
		}
		else if (StringContainsCaseInsensitive(pathStr, "Suizhe") || StringContainsCaseInsensitive(pathStr, "Float"))
		{
			category = "Floating Weapon";
			score += 90;
		}
		else if (StringContainsCaseInsensitive(pathStr, "Weapon") || StringContainsCaseInsensitive(pathStr, "Wuqi") || StringContainsCaseInsensitive(cleanFn, "Wp"))
		{
			category = "Signature Weapon";
			score += 120;
		}
		else if (StringContainsCaseInsensitive(pathStr, "ZhiFeiJi") || StringContainsCaseInsensitive(pathStr, "Plane") || StringContainsCaseInsensitive(pathStr, "Diao"))
		{
			category = "Summon Prop";
			score += 80;
		}
		else if (StringContainsCaseInsensitive(pathStr, "Cidai") || StringContainsCaseInsensitive(pathStr, "Ribbon"))
		{
			category = "Ribbon Prop";
			score += 70;
		}
		else
		{
			category = "Character Prop";
			score += 60;
		}
	}
	// TIER 2: Character's Own Multipart Meshes (Hair, Bangs, Hat, Cape, Clothing, Accessories)
	else if (c.CharFolder[0] && strlen(c.CharFolder) > 10 && StringContainsCaseInsensitive(pathStr, c.CharFolder))
	{
		score = 850;
		categoryType = CAT_PARTS;
		if (StringContainsCaseInsensitive(cleanFn, "Hair") || StringContainsCaseInsensitive(cleanFn, "Toufa") || StringContainsCaseInsensitive(cleanFn, "Bangs"))
		{
			category = "Hair Part";
			score += 50;
		}
		else if (StringContainsCaseInsensitive(cleanFn, "Face") || StringContainsCaseInsensitive(cleanFn, "Lian"))
		{
			category = "Face Part";
			score += 40;
		}
		else if (StringContainsCaseInsensitive(cleanFn, "Coat") || StringContainsCaseInsensitive(cleanFn, "Cloth") || StringContainsCaseInsensitive(cleanFn, "Yifu"))
		{
			category = "Clothing Part";
			score += 45;
		}
		else if (StringContainsCaseInsensitive(cleanFn, "Acc") || StringContainsCaseInsensitive(cleanFn, "Shoushi") || StringContainsCaseInsensitive(cleanFn, "Zhuangshi"))
		{
			category = "Accessory Part";
			score += 35;
		}
		else
		{
			category = "Character Part";
			score += 30;
		}
	}
	// TIER 3 & 4: General Weapon Archives (/Weapon/ or /Character/Weapon/)
	else if (StringContainsCaseInsensitive(pathStr, "Weapon") || StringContainsCaseInsensitive(pathStr, "Wuqi"))
	{
		bool bMatchesClass = false;
		const char* typeName = "General Weapon";

		if (c.CharWeaponClass == WP_BROADBLADE &&
			(StringContainsCaseInsensitive(pathStr, "Broadblade") || StringContainsCaseInsensitive(pathStr, "Taidao") ||
			 StringContainsCaseInsensitive(pathStr, "Daodao") || StringContainsCaseInsensitive(cleanFn, "Wp01") ||
			 StringContainsCaseInsensitive(pathStr, "HeavySword")))
		{
			bMatchesClass = true;
			typeName = "Broadblade (Compatible)";
		}
		else if (c.CharWeaponClass == WP_SWORD &&
			(StringContainsCaseInsensitive(pathStr, "Sword") || StringContainsCaseInsensitive(pathStr, "Jian") ||
			 StringContainsCaseInsensitive(pathStr, "Danjian") || StringContainsCaseInsensitive(cleanFn, "Wp02") ||
			 StringContainsCaseInsensitive(pathStr, "OneHandSword")))
		{
			bMatchesClass = true;
			typeName = "Sword (Compatible)";
		}
		else if (c.CharWeaponClass == WP_PISTOLS &&
			(StringContainsCaseInsensitive(pathStr, "Pistol") || StringContainsCaseInsensitive(pathStr, "Gun") ||
			 StringContainsCaseInsensitive(pathStr, "Qiang") || StringContainsCaseInsensitive(cleanFn, "Wp03") ||
			 StringContainsCaseInsensitive(pathStr, "DualPistols")))
		{
			bMatchesClass = true;
			typeName = "Pistols (Compatible)";
		}
		else if (c.CharWeaponClass == WP_GAUNTLETS &&
			(StringContainsCaseInsensitive(pathStr, "Gauntlet") || StringContainsCaseInsensitive(pathStr, "Fist") ||
			 StringContainsCaseInsensitive(pathStr, "Quantao") || StringContainsCaseInsensitive(cleanFn, "Wp04") ||
			 StringContainsCaseInsensitive(pathStr, "Shoutao")))
		{
			bMatchesClass = true;
			typeName = "Gauntlets (Compatible)";
		}
		else if (c.CharWeaponClass == WP_RECTIFIER &&
			(StringContainsCaseInsensitive(pathStr, "Rectifier") || StringContainsCaseInsensitive(pathStr, "Fazhi") ||
			 StringContainsCaseInsensitive(pathStr, "Yin") || StringContainsCaseInsensitive(cleanFn, "Wp05") ||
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
	}

	if (score > 0)
	{
		if (StringContainsCaseInsensitive(cleanFn, "SK_")) score += 25;
		else if (StringContainsCaseInsensitive(cleanFn, "SM_")) score += 15;

		FCompanionModelInfo info;
		info.PackagePath = relName;
		info.CleanFilename = cleanFn;
		info.FileInfo = file;
		info.ConfidenceScore = score;
		info.Category = category;
		info.CategoryType = categoryType;
		info.bIsSkeletal = StringContainsCaseInsensitive(cleanFn, "SK_");

		char dispName[256];
		FString cleanBase;
		file->GetCleanName(cleanBase);
		char baseNoExt[128];
		appStrncpyz(baseNoExt, *cleanBase, ARRAY_COUNT(baseNoExt));
		char* dot = strrchr(baseNoExt, '.');
		if (dot) *dot = 0;

		appSprintf(ARRAY_ARG(dispName), "%s", baseNoExt);
		info.DisplayName = dispName;

		c.Results.Add(info);
	}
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
	FString charRelPath;
	if (charFileInfo) charRelPath = charFileInfo->GetRelativeName();
	else charRelPath = CurrentObj->GetPackageName();

	const char* charPathC = *charRelPath;
	const char* charObjName = CurrentObj->Name;

	// Extract tokens
	char charToken[128] = { 0 };
	char charModelId[64] = { 0 };

	// 1. Check for Wuthering Waves role path: "Aki/Character/Role/<BodyType>/<CharName>/<ModelID>/..."
	const char* rolePtr = appStristr(charPathC, "Role");
	if (rolePtr)
	{
		const char* p = rolePtr + 4;
		if (*p == '/' || *p == '\\') p++;
		const char* s1 = strchr(p, '/');
		const char* b1 = strchr(p, '\\');
		const char* slash1 = s1 ? (b1 && b1 < s1 ? b1 : s1) : b1;
		if (slash1)
		{
			p = slash1 + 1;
			const char* s2 = strchr(p, '/');
			const char* b2 = strchr(p, '\\');
			const char* slash2 = s2 ? (b2 && b2 < s2 ? b2 : s2) : b2;
			if (slash2)
			{
				int len = (int)(slash2 - p);
				if (len > 0 && len < ARRAY_COUNT(charToken))
				{
					memcpy(charToken, p, len);
					charToken[len] = 0;
				}
			}
		}
	}

	// Fallback to token extraction from object name
	if (charToken[0] == 0)
	{
		ExtractCleanToken(charObjName, charToken, ARRAY_COUNT(charToken));
	}

	// Extract model id (e.g. Md10011)
	const char* mdPtr = appStristr(charObjName, "Md");
	if (mdPtr)
	{
		int mi = 0;
		while (*mdPtr && *mdPtr != '_' && *mdPtr != '.' && mi < ARRAY_COUNT(charModelId) - 1)
		{
			charModelId[mi++] = *mdPtr++;
		}
		charModelId[mi] = 0;
	}

	// Detect character weapon class
	EWeaponClass weaponClass = DetectRoleWeaponClass(charToken, CharMesh);

	// Folder directory of the character
	FString charFolder = charFileInfo ? charFileInfo->GetPath() : "";

	FCompanionScanContext ctx;
	ctx.CharToken = charToken;
	ctx.CharPath = charPathC;
	ctx.CharFolder = *charFolder;
	ctx.CharFileInfo = charFileInfo;
	ctx.CharWeaponClass = weaponClass;

	appEnumGameFiles(ScanCompanionPackage, ctx);

	// Sort results by score descending
	ctx.Results.Sort([](const FCompanionModelInfo& a, const FCompanionModelInfo& b) -> int
	{
		return b.ConfidenceScore - a.ConfidenceScore;
	});

	// Deduplicate by package path and cap at 100 items
	TArray<FCompanionModelInfo> finalResults;
	for (int i = 0; i < ctx.Results.Num() && finalResults.Num() < 100; i++)
	{
		bool bExists = false;
		for (int j = 0; j < finalResults.Num(); j++)
		{
			if (finalResults[j].PackagePath == ctx.Results[i].PackagePath)
			{
				bExists = true;
				break;
			}
		}
		if (!bExists)
		{
			finalResults.Add(ctx.Results[i]);
		}
	}

	CopyCompanionArray(finalResults, CachedResults);
	CopyCompanionArray(CachedResults, OutModels);
}

const char* FRelevantModelDetector::FindBestAttachmentPoint(const CSkeletalMesh* CharMesh, const char* WeaponName)
{
	if (!CharMesh) return "None";

	bool bPreferLeft = false;
	if (WeaponName)
	{
		bPreferLeft = (StringContainsCaseInsensitive(WeaponName, "Left") ||
					   StringContainsCaseInsensitive(WeaponName, "Shield") ||
					   StringContainsCaseInsensitive(WeaponName, "_L_") ||
					   StringContainsCaseInsensitive(WeaponName, "_L."));
	}

	static const char* s_RightSockets[] = {
		"Weapon_R",
		"weapon_r_hand",
		"RightHand",
		"weapon_r",
		"RightSuspensionCase",
		"MiddleCase",
		"WeaponCase",
		"hand_rSocket",
		"Hand_R",
		"weapon_socket"
	};

	static const char* s_LeftSockets[] = {
		"Weapon_L",
		"weapon_l_hand",
		"LeftHand",
		"weapon_l",
		"LeftSuspensionCase",
		"hand_lSocket",
		"Hand_L"
	};

	const char** prefSockets = bPreferLeft ? s_LeftSockets : s_RightSockets;
	int prefCount = bPreferLeft ? ARRAY_COUNT(s_LeftSockets) : ARRAY_COUNT(s_RightSockets);

	// 1. Search mesh sockets
	for (int p = 0; p < prefCount; p++)
	{
		for (int i = 0; i < CharMesh->Sockets.Num(); i++)
		{
			if (!stricmp(CharMesh->Sockets[i].Name, prefSockets[p]))
			{
				return *CharMesh->Sockets[i].Name;
			}
		}
	}

	// 2. Search other hand sockets
	const char** otherSockets = bPreferLeft ? s_RightSockets : s_LeftSockets;
	int otherCount = bPreferLeft ? ARRAY_COUNT(s_RightSockets) : ARRAY_COUNT(s_LeftSockets);
	for (int p = 0; p < otherCount; p++)
	{
		for (int i = 0; i < CharMesh->Sockets.Num(); i++)
		{
			if (!stricmp(CharMesh->Sockets[i].Name, otherSockets[p]))
			{
				return *CharMesh->Sockets[i].Name;
			}
		}
	}

	// 3. Search bones directly
	static const char* s_HandBones[] = {
		"Weapon_R",
		"weapon_r_hand",
		"RightHand",
		"hand_r",
		"Bip001 R Hand",
		"Bip01 R Hand",
		"Hand_R",
		"Weapon_L",
		"LeftHand",
		"hand_l",
		"Bip001 L Hand"
	};

	for (int b = 0; b < ARRAY_COUNT(s_HandBones); b++)
	{
		for (int i = 0; i < CharMesh->RefSkeleton.Num(); i++)
		{
			if (!stricmp(CharMesh->RefSkeleton[i].Name, s_HandBones[b]))
			{
				return *CharMesh->RefSkeleton[i].Name;
			}
		}
	}

	// 4. Return first socket if available
	if (CharMesh->Sockets.Num() > 0)
	{
		return *CharMesh->Sockets[0].Name;
	}

	// 5. Fallback to first bone
	if (CharMesh->RefSkeleton.Num() > 0)
	{
		return *CharMesh->RefSkeleton[0].Name;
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
	appStrncpyz(existing->SocketOrBoneName, SocketOrBoneName, ARRAY_COUNT(existing->SocketOrBoneName));
	existing->SocketIndex = -1;
	existing->BoneIndex = -1;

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

		UObject* foundModelObj = NULL;
		for (int i = 0; i < package->Summary.ExportCount; i++)
		{
			UObject* obj = package->GetExport(i).Object;
			if (obj && CUmodelApp::Is3DModel(obj))
			{
				foundModelObj = obj;
				break;
			}
		}

		if (!foundModelObj)
		{
			appPrintf("WARNING: No 3D model found in %s\n", *Companion.PackagePath);
			return false;
		}

		CSkeletalMesh* skelMesh = CUmodelApp::GetSkelMeshFromObject(foundModelObj);
		if (skelMesh)
		{
			if (skelMesh->Lods.Num() == 0 || skelMesh->Lods[0].NumVerts == 0)
			{
				appPrintf("WARNING: Skeletal mesh %s has no LOD/vertex data\n", foundModelObj->Name);
				return false;
			}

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
				if (!CSkelMeshViewer::AddTaggedMesh(skelMesh)) return false;
				weaponInst = CSkelMeshViewer::TaggedMeshes.Last();
			}

#if UNREAL4
			if (foundModelObj->IsA("SkeletalMesh4"))
			{
				USkeletalMesh4* m4 = static_cast<USkeletalMesh4*>(foundModelObj);
				if (m4->Skeleton && m4->Skeleton->ConvertedAnim)
				{
					weaponInst->SetAnim(m4->Skeleton->ConvertedAnim);
				}
			}
#endif

			const char* bestSocket = FindBestAttachmentPoint(Viewer->GetMesh(), *Companion.CleanFilename);
			AttachMesh(weaponInst, true, bestSocket, Viewer->GetMesh());

			SyncAnimations(Viewer);
			Viewer->RecalculateBounds();
			return true;
		}

		CStaticMesh* statMesh = CUmodelApp::GetStatMeshFromObject(foundModelObj);
		if (statMesh)
		{
			if (statMesh->Lods.Num() == 0 || statMesh->Lods[0].NumVerts == 0)
			{
				appPrintf("WARNING: Static mesh %s has no LOD/vertex data\n", foundModelObj->Name);
				return false;
			}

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
				if (!CMeshViewer::AddTaggedStaticMesh(statMesh)) return false;
				statInst = CMeshViewer::TaggedStaticMeshes.Last();
			}

			const char* bestSocket = FindBestAttachmentPoint(Viewer->GetMesh(), *Companion.CleanFilename);
			AttachMesh(statInst, false, bestSocket, Viewer->GetMesh());

			Viewer->RecalculateBounds();
			return true;
		}
	} CATCH {
		appPrintf("ERROR: Exception caught loading companion package %s\n", *Companion.PackagePath);
		return false;
	}

	return false;
}

#endif // RENDERING

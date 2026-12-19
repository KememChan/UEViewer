#include "Core.h"
#include "UnCore.h"
#include "UnObject.h"
#include "UnrealPackage/UnPackage.h"
#include "UnrealPackage/PackageUtils.h"
#include "FileSystem/GameFileSystem.h"
#include "FileSystem/UnArchivePak.h"
#include "Mesh/MeshCommon.h"
#include "Mesh/SkeletalMesh.h"
#include "Mesh/StaticMesh.h"
#include "UnrealMesh/UnMesh4.h"
#include "TypeConvert.h"
#include "UnrealMaterial/UnMaterial.h"
#include "UnrealMaterial/UnMaterial3.h"
#include "Exporters/Exporters.h"
#include "UModelCApi.h"

#if _WIN32
extern "C" __declspec(dllimport) unsigned long __stdcall GetModuleFileNameA(void* hModule, char* lpFilename, unsigned long nSize);
#endif

void UModelRegisterClasses(int game);

struct UModelSession
{
	FString LastError;
	TArray<float> MeshPositions;
	TArray<float> MeshNormals;
	TArray<float> MeshUVs;
	TArray<uint32> MeshIndices;
	TArray<int16> MeshBoneIndices;
	TArray<uint8> MeshBoneWeights;
	TArray<FString> PackageNames;
	TArray<FString> PackagePaths;
	TArray<const char*> PackageNamePtrs;
	TArray<const char*> PackagePathPtrs;
	TArray<int64> PackageSizes;
	TArray<uint16> PackageSkeletal;
	TArray<uint16> PackageStatic;
	TArray<uint16> PackageAnimations;
	TArray<uint16> PackageTextures;
	TArray<uint8> PackageScanned;
	TArray<UModelMeshSection> MeshSections;
	TArray<UModelMaterialInfo> Materials;
	TArray<FString> MaterialNames;
	TArray<FString> MaterialClassNames;
	TArray<FString> MaterialDiffuseNames;
	TArray<uint8> TextureRGBA;
	TArray<UModelBone> Bones;
	TArray<FString> BoneNames;
	TArray<UModelMorphDelta> MorphDeltas;
	// Cache: mesh bone index -> animation track index, rebuilt when the mesh or
	// animation set changes. Avoids an O(bones^2) name search every sample.
	TArray<int> AnimTrackMap;
	int AnimTrackMapObject = -1;
	const void* AnimTrackMapSet = nullptr;
};


//-----------------------------------------------------------------------------
// Headless core support
//-----------------------------------------------------------------------------

static FString GCoreRootPath;

static void CheckHexAesKey(FString& Key)
{
#define ishex(c)		( (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') )
#define hextodigit(c)	( (c >= 'a') ? c - 'a' + 10 : c - '0' )
	if (Key.Len() < 3) return;
	const char* s = *Key;
	if (*s++ != '0') return;
	if (tolower(*s++) != 'x') return;
	FStaticString<256> NewKey;
	NewKey.Empty(Key.Len() / 2 + 1);
	int remains = Key.Len() - 2;
	while (remains > 0)
	{
		uint8 b = 0;
		if ((remains & 1) == 0)
		{
			char c = tolower(*s++);
			if (!ishex(c)) return;
			b = hextodigit(c) << 4;
			remains--;
		}
		char c = tolower(*s++);
		if (!ishex(c)) return;
		b |= hextodigit(c);
		remains--;
		NewKey.AppendChar((char)b);
	}
	Key = NewKey;
#undef ishex
#undef hextodigit
}

static bool LoadAesKeysFromFile(const char* filename)
{
	FILE* f = fopen(filename, "rb");
	if (!f) return false;
	fseek(f, 0, SEEK_END);
	long fileSize = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (fileSize <= 0 || fileSize > 32 * 1024 * 1024)
	{
		fclose(f);
		return false;
	}
	char* buffer = (char*)appMalloc(fileSize + 1);
	int bytesRead = (int)fread(buffer, 1, fileSize, f);
	fclose(f);
	buffer[bytesRead] = 0;

	auto IsHex = [](char c) -> bool {
		return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
	};
	int keysLoaded = 0;
	for (const char* ptr = buffer; *ptr; ptr++)
	{
		if (ptr[0] == '0' && (ptr[1] == 'x' || ptr[1] == 'X'))
		{
			const char* hexStart = ptr + 2;
			int hexCount = 0;
			while (hexCount < 64 && IsHex(hexStart[hexCount])) hexCount++;
			if (hexCount == 64 && !IsHex(hexStart[64]))
			{
				char hexKeyStr[68];
				memcpy(hexKeyStr, ptr, 66);
				hexKeyStr[66] = 0;
				FString Key = hexKeyStr;
				CheckHexAesKey(Key);
				bool exists = false;
				for (int i = 0; i < GAesKeys.Num(); i++)
					if (GAesKeys[i] == Key) { exists = true; break; }
				if (!exists && Key.Len() > 0)
				{
					GAesKeys.Add(Key);
					keysLoaded++;
				}
			}
		}
	}
	appFree(buffer);
	return keysLoaded > 0;
}

static void LoadCoreAesKeys(const char* root)
{
	if (GAesKeys.Num() > 0) return;
	LoadAesKeysFromFile("keys.json");
	if (root && *root)
	{
		char path[1024];
		appSprintf(ARRAY_ARG(path), "%s/keys.json", root);
		LoadAesKeysFromFile(path);
	}
#if _WIN32
	char exePath[512];
	if (GetModuleFileNameA(NULL, exePath, sizeof(exePath)))
	{
		char* s = strrchr(exePath, '\\');
		if (!s) s = strrchr(exePath, '/');
		if (s)
		{
			*s = 0;
			char path[1024];
			appSprintf(ARRAY_ARG(path), "%s/keys.json", exePath);
			LoadAesKeysFromFile(path);
		}
	}
#endif
	appPrintf("UModel core: loaded %d AES key(s)\n", GAesKeys.Num());
}

#if UNREAL4
int UE4UnversionedPackage(int verMin, int verMax)
{
	// Headless mode cannot ask the user; use the newest supported version.
	return verMax;
}

bool UE4EncryptedPak()
{
	return GAesKeys.Num() > 0;
}
#endif

extern "C" {

UModelSession* umodel_session_create(void)
{
	return new UModelSession();
}

void umodel_session_destroy(UModelSession* session)
{
	delete session;
}

const char* umodel_version(void)
{
	return "0.1";
}

int umodel_reload_aes_keys(const char* filename)
{
	GAesKeys.Empty();
	if (filename && *filename)
		LoadAesKeysFromFile(filename);
	appPrintf("UModel core: reloaded %d AES key(s)\n", GAesKeys.Num());
	return GAesKeys.Num();
}

const char* umodel_get_last_error(UModelSession* session)
{
	return session ? *session->LastError : "";
}

int umodel_set_game_override(UModelSession* session, int game)
{
	GForceGame = game;
	appPrintf("UModel core: game override set to %d (GForceGame=%d)\n", game, GForceGame);
	if (session) session->LastError.Empty();
	return 1;
}

int umodel_set_root(UModelSession* session, const char* path)
{
	if (!session || !path || !*path)
	{
		if (session) session->LastError = "empty root path";
		return 0;
	}

	// Wuthering Waves splits its pak files across sibling folders:
	//   Client/Content/Paks  (base packages)
	//   Client/Content/SD    (standard-definition texture paks)
	//   Client/Content/UHD   (high-definition texture paks)
	// Pointing the scanner at "Paks" would miss the SD/UHD texture paks, so widen
	// such a root to its "Content" parent. This keeps existing saved settings and
	// command-line usage working while mounting every pak set at once.
	char rootBuf[1024];
	appStrncpyz(rootBuf, path, ARRAY_COUNT(rootBuf));
	int rootLen = (int)strlen(rootBuf);
	while (rootLen > 1 && (rootBuf[rootLen - 1] == '/' || rootBuf[rootLen - 1] == '\\'))
		rootBuf[--rootLen] = 0;
	const char* lastSlash = strrchr(rootBuf, '/');
	const char* lastBack = strrchr(rootBuf, '\\');
	if (lastBack && (!lastSlash || lastBack > lastSlash)) lastSlash = lastBack;
	if (lastSlash && !stricmp(lastSlash + 1, "Paks"))
	{
		int parentLen = (int)(lastSlash - rootBuf);
		if (parentLen > 0)
		{
			rootBuf[parentLen] = 0;
			appPrintf("UModel core: widening Paks root to %s to include SD/UHD paks\n", rootBuf);
		}
	}
	path = rootBuf;

	GCoreRootPath = path;
	appPrintf("UModel core: setting root with GForceGame=%d\n", GForceGame);
	LoadCoreAesKeys(path);
	appSetRootDirectory(path);
	UModelRegisterClasses(GForceGame >= 0 ? GForceGame : GAME_UE4(26));
	// Restore metrics from a previous scan so the package browser can show
	// skeletal/static/animation/texture counts without rescanning the whole
	// asset tree.
	LoadPackageScanCache();
	session->LastError.Empty();
	return 1;
}

static int LoadPackageImpl(UModelSession* session, const char* path)
{
	TArray<const CGameFileInfo*> files;
	appFindGameFiles(path, files);
	if (files.Num() == 0)
	{
		UnPackage* package = UnPackage::LoadPackage(path);
		if (package) files.Add(package->FileInfo);
	}
	if (files.Num() == 0)
	{
		session->LastError = "failed to find package";
		return 0;
	}
	int loaded = 0;
	for (const CGameFileInfo* file : files)
	{
		appPrintf("UModel core: loading %s\n", *file->GetRelativeName());
		TRY {
			UnPackage* package = UnPackage::LoadPackage(file);
			if (!package)
			{
				appPrintf("UModel core: LoadPackage returned null\n");
			}
			else if (LoadWholePackage(package))
			{
				loaded++;
			}
			else
			{
				appPrintf("UModel core: LoadWholePackage failed\n");
			}
		} CATCH {
			appPrintf("UModel core: exception while loading %s\n", *file->GetRelativeName());
			if (GError.HasError())
			{
				GError.StandardHandler();
				appPrintf("UModel core error history: %s\n", GError.History);
				GError.Reset();
			}
		}
	}
	if (!loaded)
	{
		session->LastError = "failed to load package objects";
		return 0;
	}
	session->LastError.Empty();
	return 1;
}

int umodel_load_package(UModelSession* session, const char* path)
{
	if (!session || !path || !*path)
	{
		if (session) session->LastError = "empty package path";
		return 0;
	}
	int result = 0;
	TRY {
		result = LoadPackageImpl(session, path);
	} CATCH {
		session->LastError = "exception while loading package";
		result = 0;
	}
	return result;
}

static const UObject* GetObject(UModelSession* session, int index);
static const CAnimSet* GetAnimSet(UModelSession* session, int object_index);
static const CSkeletalMesh* GetSkeletalMesh(UModelSession* session, int object_index);

static bool FillMeshData(UModelSession* session, const CBaseMeshLod& lod, const CMeshVertex* verts, int stride, int lodIndex, UModelMeshData* out, bool skeletal)
{
	if (!session || !out || !verts || lod.NumVerts <= 0)
		return false;

	session->MeshPositions.Empty(lod.NumVerts * 3);
	session->MeshNormals.Empty(lod.NumVerts * 3);
	session->MeshUVs.Empty(lod.NumVerts * 2);
	session->MeshBoneIndices.Empty(lod.NumVerts * 8);
	session->MeshBoneWeights.Empty(lod.NumVerts * 8);

	int totalIndices = 0;
	for (const CMeshSection& section : lod.Sections)
		totalIndices += section.NumFaces * 3;
	session->MeshIndices.Empty(totalIndices);
	CIndexBuffer::IndexAccessor_t accessor = lod.Indices.GetAccessor();

	float minX = 1e30f, minY = 1e30f, minZ = 1e30f;
	float maxX = -1e30f, maxY = -1e30f, maxZ = -1e30f;
	for (int i = 0; i < lod.NumVerts; i++)
	{
		const CMeshVertex* v = (const CMeshVertex*)((const byte*)verts + i * stride);
		float x = v->Position.v[0], y = v->Position.v[1], z = v->Position.v[2];
		session->MeshPositions.Add(x);
		session->MeshPositions.Add(y);
		session->MeshPositions.Add(z);
		if (x < minX) minX = x; if (x > maxX) maxX = x;
		if (y < minY) minY = y; if (y > maxY) maxY = y;
		if (z < minZ) minZ = z; if (z > maxZ) maxZ = z;

		CVec4 packed;
		Unpack(packed, v->Normal);
		CVec3 normal;
		normal.Set(packed.v[0], packed.v[1], packed.v[2]);
		normal.Normalize();
		session->MeshNormals.Add(normal.v[0]);
		session->MeshNormals.Add(normal.v[1]);
		session->MeshNormals.Add(normal.v[2]);

		session->MeshUVs.Add(v->UV.U);
		session->MeshUVs.Add(v->UV.V);

		if (skeletal)
		{
			// UE4 meshes can store up to 8 influences per vertex. Prefer the
			// unrenormalized raw influences (they keep all 8); fall back to the
			// canonical 4-influence vertex data when the raw stream is absent.
			const CSkelMeshLod& skelLod = static_cast<const CSkelMeshLod&>(lod);
			const CSkelMeshInfluence* raw = skelLod.RawInfluences
				? skelLod.RawInfluences + (size_t)i * MAX_MESH_INFLUENCES
				: NULL;
			if (raw)
			{
				float sum = 0.0f;
				for (int j = 0; j < MAX_MESH_INFLUENCES; j++)
					sum += raw[j].Weight;
				for (int j = 0; j < MAX_MESH_INFLUENCES; j++)
				{
					int bone = raw[j].Bone;
					int weight = (sum > 0.0f)
						? (int)(raw[j].Weight * 255.0f / sum + 0.5f)
						: 0;
					session->MeshBoneIndices.Add(bone < 0 ? 0 : bone);
					session->MeshBoneWeights.Add((uint8)weight);
				}
			}
			else
			{
				const CSkelMeshVertex* sv = (const CSkelMeshVertex*)v;
				uint32 packed = sv->PackedWeights;
				for (int j = 0; j < 4; j++)
				{
					int16 bone = sv->Bone[j];
					session->MeshBoneIndices.Add(bone < 0 ? 0 : bone);
					session->MeshBoneWeights.Add((packed >> (j * 8)) & 0xFF);
				}
				for (int j = 4; j < MAX_MESH_INFLUENCES; j++)
				{
					session->MeshBoneIndices.Add(0);
					session->MeshBoneWeights.Add(0);
				}
			}
		}
		else
		{
			session->MeshBoneIndices.Add(0);
			session->MeshBoneWeights.Add(255);
			for (int j = 1; j < MAX_MESH_INFLUENCES; j++)
			{
				session->MeshBoneIndices.Add(0);
				session->MeshBoneWeights.Add(0);
			}
		}
	}

	for (const CMeshSection& section : lod.Sections)
	{
		const int count = section.NumFaces * 3;
		for (int i = 0; i < count; i++)
			session->MeshIndices.Add((uint32)accessor(section.FirstIndex + i));
	}

	out->vertex_count = lod.NumVerts;
	out->index_count = session->MeshIndices.Num();
	out->lod = lodIndex;
	out->positions = session->MeshPositions.GetData();
	out->normals = session->MeshNormals.GetData();
	out->uvs = session->MeshUVs.GetData();
	out->indices = session->MeshIndices.GetData();
	out->bone_influences = skeletal ? MAX_MESH_INFLUENCES : 0;
	out->bone_indices = session->MeshBoneIndices.GetData();
	out->bone_weights = session->MeshBoneWeights.GetData();
	out->bounds_min[0] = minX; out->bounds_min[1] = minY; out->bounds_min[2] = minZ;
	out->bounds_max[0] = maxX; out->bounds_max[1] = maxY; out->bounds_max[2] = maxZ;
	return true;
}

int umodel_get_mesh_lod_count(UModelSession* session, int object_index)
{
	const UObject* obj = GetObject(session, object_index);
	if (!obj) return 0;
	if (obj->IsA("SkeletalMesh4"))
	{
		const USkeletalMesh4* mesh = static_cast<const USkeletalMesh4*>(obj);
		return mesh->ConvertedMesh ? mesh->ConvertedMesh->Lods.Num() : 0;
	}
	if (obj->IsA("StaticMesh4"))
	{
		const UStaticMesh4* mesh = static_cast<const UStaticMesh4*>(obj);
		return mesh->ConvertedMesh ? mesh->ConvertedMesh->Lods.Num() : 0;
	}
	return 0;
}

int umodel_get_mesh_data(UModelSession* session, int object_index, int lodIndex, UModelMeshData* out)
{
	if (!session || !out) return 0;
	memset(out, 0, sizeof(*out));
	const UObject* obj = GetObject(session, object_index);
	if (!obj) return 0;

	TRY {
		if (obj->IsA("SkeletalMesh4"))
		{
			const USkeletalMesh4* mesh = static_cast<const USkeletalMesh4*>(obj);
			const CSkeletalMesh* converted = mesh->ConvertedMesh;
			if (!converted || lodIndex < 0 || lodIndex >= converted->Lods.Num())
			{
				session->LastError = "invalid skeletal mesh LOD";
				return 0;
			}
			const CSkelMeshLod& lod = converted->Lods[lodIndex];
			return FillMeshData(session, lod, (const CMeshVertex*)lod.Verts, sizeof(CSkelMeshVertex), lodIndex, out, true) ? 1 : 0;
		}
		if (obj->IsA("StaticMesh4"))
		{
			const UStaticMesh4* mesh = static_cast<const UStaticMesh4*>(obj);
			const CStaticMesh* converted = mesh->ConvertedMesh;
			if (!converted || lodIndex < 0 || lodIndex >= converted->Lods.Num())
			{
				session->LastError = "invalid static mesh LOD";
				return 0;
			}
			const CStaticMeshLod& lod = converted->Lods[lodIndex];
			return FillMeshData(session, lod, (const CMeshVertex*)lod.Verts, sizeof(CStaticMeshVertex), lodIndex, out, false) ? 1 : 0;
		}
		session->LastError = "object is not a mesh";
	} CATCH {
		session->LastError = "exception while extracting mesh data";
		if (GError.HasError()) GError.Reset();
	}
	return 0;
}

void umodel_release_mesh_data(UModelMeshData* data)
{
	if (!data) return;
	memset(data, 0, sizeof(*data));
}

int umodel_find_packages(UModelSession* session, const char* pattern, UModelPackageList* out)
{
	if (!session || !out) return 0;
	memset(out, 0, sizeof(*out));
	if (!pattern) pattern = "";
	char wildcard[512];
	if (strchr(pattern, '*') || strchr(pattern, '?'))
		appStrncpyz(wildcard, pattern, ARRAY_COUNT(wildcard));
	else
		appSprintf(ARRAY_ARG(wildcard), "*%s*", pattern);

	TArray<const CGameFileInfo*> files;
	appFindGameFiles(wildcard, files);
	session->PackageNames.Empty();
	session->PackagePaths.Empty();
	session->PackageNamePtrs.Empty();
	session->PackagePathPtrs.Empty();
	session->PackageSizes.Empty();
	session->PackageSkeletal.Empty();
	session->PackageStatic.Empty();
	session->PackageAnimations.Empty();
	session->PackageTextures.Empty();
	session->PackageScanned.Empty();
	int count = 0;
	for (const CGameFileInfo* file : files)
	{
		if (!file->IsPackage()) continue;
		FString path = file->GetRelativeName();
		const char* p = *path;
		const char* shortName = strrchr(p, '/');
		shortName = shortName ? shortName + 1 : p;
		session->PackageNames.Add(shortName);
		session->PackagePaths.Add(path);
		session->PackageSizes.Add(file->Size);
		session->PackageSkeletal.Add(file->NumSkeletalMeshes);
		session->PackageStatic.Add(file->NumStaticMeshes);
		session->PackageAnimations.Add(file->NumAnimations);
		session->PackageTextures.Add(file->NumTextures);
		session->PackageScanned.Add(file->IsPackageScanned ? 1 : 0);
		count++;
	}
	appPrintf("UModel core: find_packages '%s' -> %d package(s) from %d file(s)\n",
		pattern, count, files.Num());
	for (int i = 0; i < count; i++)
	{
		session->PackageNamePtrs.Add(*session->PackageNames[i]);
		session->PackagePathPtrs.Add(*session->PackagePaths[i]);
	}
	out->count = count;
	out->names = session->PackageNamePtrs.GetData();
	out->paths = session->PackagePathPtrs.GetData();
	out->sizes = session->PackageSizes.GetData();
	out->num_skeletal = session->PackageSkeletal.GetData();
	out->num_static = session->PackageStatic.GetData();
	out->num_animations = session->PackageAnimations.GetData();
	out->num_textures = session->PackageTextures.GetData();
	out->scanned = session->PackageScanned.GetData();
	return out->count;
}

void umodel_release_package_list(UModelPackageList* list)
{
	if (!list) return;
	memset(list, 0, sizeof(*list));
}

void umodel_clear_packages(UModelSession* session)
{
	if (!session) return;
	session->PackageNames.Empty();
	session->PackagePaths.Empty();
	session->PackageNamePtrs.Empty();
	session->PackagePathPtrs.Empty();
	session->PackageSizes.Empty();
	session->PackageSkeletal.Empty();
	session->PackageStatic.Empty();
	session->PackageAnimations.Empty();
	session->PackageTextures.Empty();
	session->PackageScanned.Empty();
}

//-----------------------------------------------------------------------------
// Package content scan
//-----------------------------------------------------------------------------

namespace
{
	struct CScanProgress : public IProgressCallback
	{
		UModelScanProgressFn Callback;
		void* User;

		virtual bool Progress(const char* package, int index, int total) override
		{
			if (!Callback) return true;
			return Callback(index, total, package, User) != 0;
		}
	};

	bool CollectPackageFile(const CGameFileInfo* file, TArray<const CGameFileInfo*>& out)
	{
		if (file->IsPackage())
			out.Add(file);
		return true;
	}
}

int umodel_scan_packages(UModelSession* session, int force, UModelScanProgressFn progress, void* user)
{
	if (!session) return 0;
	TArray<const CGameFileInfo*> files;
	appEnumGameFiles(CollectPackageFile, files);
	if (files.Num() == 0)
	{
		session->LastError = "no packages mounted";
		return 0;
	}
	CScanProgress scanProgress;
	scanProgress.Callback = progress;
	scanProgress.User = user;
	bool ok = ScanContent(files, progress ? &scanProgress : nullptr, force != 0);
	session->LastError.Empty();
	return ok ? 1 : 0;
}

//-----------------------------------------------------------------------------
// Materials and textures
//-----------------------------------------------------------------------------

static const CBaseMeshLod* GetMeshLod(UModelSession* session, int object_index, int lodIndex)
{
	const UObject* obj = GetObject(session, object_index);
	if (!obj) return NULL;
	if (obj->IsA("SkeletalMesh4"))
	{
		const USkeletalMesh4* mesh = static_cast<const USkeletalMesh4*>(obj);
		const CSkeletalMesh* converted = mesh->ConvertedMesh;
		if (!converted || !converted->Lods.IsValidIndex(lodIndex)) return NULL;
		return &converted->Lods[lodIndex];
	}
	if (obj->IsA("StaticMesh4"))
	{
		const UStaticMesh4* mesh = static_cast<const UStaticMesh4*>(obj);
		const CStaticMesh* converted = mesh->ConvertedMesh;
		if (!converted || !converted->Lods.IsValidIndex(lodIndex)) return NULL;
		return &converted->Lods[lodIndex];
	}
	return NULL;
}

static bool EndsWith(const char* s, const char* suffix)
{
	size_t sl = strlen(s), tl = strlen(suffix);
	return sl >= tl && !strcmp(s + sl - tl, suffix);
}

static int DiffuseScore(const char* rawParam, const char* rawTex)
{
	char param[256], tex[256];
	appStrncpylwr(param, rawParam ? rawParam : "", ARRAY_COUNT(param));
	appStrncpylwr(tex, rawTex ? rawTex : "", ARRAY_COUNT(tex));

	if (strstr(param, "detail") || strstr(param, "gradient") || strstr(param, "noise") ||
		strstr(param, "id_tex") || !strcmp(param, "id") || strstr(param, "_id") ||
		strstr(param, "blend") || strstr(param, "flow") || strstr(param, "ramp") ||
		strstr(param, "matcap") || strstr(param, "lut"))
		return 0;

	if (strstr(param, "basecol") || strstr(param, "base_col") ||
		strstr(param, "maintex") || strstr(param, "main_tex") ||
		strstr(param, "diffuse") || strstr(param, "albedo") ||
		(strstr(param, "dif") && !strstr(param, "default")))
		return 100;
	if (strstr(param, "basemap") || strstr(param, "base_map"))
		return 90;
	if (strstr(param, "color") && !strstr(param, "mask") && !strstr(param, "blend") &&
		!strstr(param, "tint") && !strstr(param, "shadow"))
		return 80;

	// The texture object name is often the only reliable clue.
	if (!strstr(param, "mask") && !strstr(param, "blend"))
	{
		if (EndsWith(tex, "_d") || EndsWith(tex, "_diff") || EndsWith(tex, "_albedo"))
			return 95;
		if (strstr(tex, "_d_"))
			return 85;
	}
	return 0;
}

static const UTexture3* FindDiffuseTexture(const UUnrealMaterial* mat, int depth)
{
	if (!mat || depth > 16) return NULL;

	const char* cls = mat->GetClassName();
	if (strstr(cls, "Texture2D") || !strcmp(cls, "Texture"))
		return static_cast<const UTexture3*>(mat);

	if (strstr(cls, "MaterialInstance"))
	{
		const UMaterialInstance* mi = static_cast<const UMaterialInstance*>(mat);
		if (getenv("UMODEL_DEBUG_MATERIALS"))
		{
			appPrintf("  MI '%s' parent='%s' texparams=%d\n", mat->Name,
				mi->Parent ? mi->Parent->Name : "(null)", mi->TextureParameterValues.Num());
			for (int i = 0; i < mi->TextureParameterValues.Num(); i++)
			{
				const FTextureParameterValue& p = mi->TextureParameterValues[i];
				appPrintf("    param[%d] '%s' -> '%s'\n", i, p.GetName(),
					p.ParameterValue ? p.ParameterValue->Name : "(null)");
			}
		}
		const UTexture3* best = NULL;
		const UTexture3* firstUsable = NULL;
		int bestScore = 0;
		for (int i = 0; i < mi->TextureParameterValues.Num(); i++)
		{
			const FTextureParameterValue& p = mi->TextureParameterValues[i];
			if (!p.ParameterValue) continue;
			if (!firstUsable) firstUsable = p.ParameterValue;
			int score = DiffuseScore(p.GetName(), p.ParameterValue->Name);
			if (score > bestScore)
			{
				bestScore = score;
				best = p.ParameterValue;
			}
		}
		if (best) return best;
		if (mi->Parent && mi->Parent != mat)
		{
			const UTexture3* parentTex = FindDiffuseTexture(mi->Parent, depth + 1);
			if (parentTex) return parentTex;
		}
		if (mi->TextureParameterValues.Num() == 1) return firstUsable;
	}
	return NULL;
}

int umodel_get_mesh_section_count(UModelSession* session, int object_index, int lodIndex)
{
	const CBaseMeshLod* lod = GetMeshLod(session, object_index, lodIndex);
	return lod ? lod->Sections.Num() : 0;
}

const UModelMeshSection* umodel_get_mesh_sections(UModelSession* session, int object_index, int lodIndex)
{
	if (!session) return NULL;
	session->MeshSections.Empty();
	const CBaseMeshLod* lod = GetMeshLod(session, object_index, lodIndex);
	if (!lod) return NULL;
	int first = 0;
	for (int i = 0; i < lod->Sections.Num(); i++)
	{
		UModelMeshSection info;
		info.first_index = first;
		info.index_count = lod->Sections[i].NumFaces * 3;
		info.material_index = i;
		first += info.index_count;
		session->MeshSections.Add(info);
	}
	return session->MeshSections.GetData();
}

int umodel_get_material_count(UModelSession* session, int object_index, int lodIndex)
{
	const CBaseMeshLod* lod = GetMeshLod(session, object_index, lodIndex);
	return lod ? lod->Sections.Num() : 0;
}

const UModelMaterialInfo* umodel_get_materials(UModelSession* session, int object_index, int lodIndex)
{
	if (!session) return NULL;
	session->Materials.Empty();
	session->MaterialNames.Empty();
	session->MaterialClassNames.Empty();
	session->MaterialDiffuseNames.Empty();
	const CBaseMeshLod* lod = GetMeshLod(session, object_index, lodIndex);
	if (!lod) return NULL;

	for (int i = 0; i < lod->Sections.Num(); i++)
	{
		const UUnrealMaterial* mat = lod->Sections[i].Material;
		const UTexture3* tex = FindDiffuseTexture(mat, 0);
		session->MaterialNames.Add(mat ? mat->Name : "");
		session->MaterialClassNames.Add(mat ? mat->GetClassName() : "");
		session->MaterialDiffuseNames.Add(tex ? tex->Name : "");
	}
	for (int i = 0; i < lod->Sections.Num(); i++)
	{
		UModelMaterialInfo info;
		info.name = *session->MaterialNames[i];
		info.class_name = *session->MaterialClassNames[i];
		info.diffuse_name = *session->MaterialDiffuseNames[i];
		session->Materials.Add(info);
	}
	return session->Materials.GetData();
}

int umodel_get_material_texture(UModelSession* session, int object_index, int lodIndex, int material_index, int slot, UModelTextureData* out)
{
	if (!session || !out) return 0;
	memset(out, 0, sizeof(*out));
	if (slot != 0)
	{
		session->LastError = "only the diffuse texture slot is supported";
		return 0;
	}
	const CBaseMeshLod* lod = GetMeshLod(session, object_index, lodIndex);
	if (!lod || !lod->Sections.IsValidIndex(material_index))
	{
		session->LastError = "invalid material index";
		return 0;
	}
	const UUnrealMaterial* mat = lod->Sections[material_index].Material;
	const UTexture3* tex = FindDiffuseTexture(mat, 0);
	if (!tex)
	{
		session->LastError = "material has no diffuse texture";
		return 0;
	}

	CTextureData data;
	if (!tex->GetTextureData(data))
	{
		session->LastError = "failed to read texture data";
		return 0;
	}
	if (!data.Mips.Num() || data.Mips[0].USize <= 0 || data.Mips[0].VSize <= 0)
	{
		session->LastError = "texture has no mip data";
		return 0;
	}
	const int width = data.Mips[0].USize;
	const int height = data.Mips[0].VSize;
	byte* pixels = data.Decompress(0);
	if (!pixels)
	{
		session->LastError = "failed to decode texture";
		return 0;
	}

	const int pixelCount = width * height;
	session->TextureRGBA.Empty(pixelCount * 4);
	session->TextureRGBA.AddUninitialized(pixelCount * 4);
	if (data.Format == TPF_FLOAT_RGBA)
	{
		const float* src = (const float*)pixels;
		uint8* dst = session->TextureRGBA.GetData();
		for (int i = 0; i < pixelCount * 4; i++)
		{
			float v = src[i];
			if (v < 0) v = 0;
			if (v > 1) v = 1;
			dst[i] = (uint8)(v * 255.0f + 0.5f);
		}
	}
	else
	{
		memcpy(session->TextureRGBA.GetData(), pixels, pixelCount * 4);
	}
	appFree(pixels);

	out->width = width;
	out->height = height;
	out->rgba = session->TextureRGBA.GetData();
	session->LastError.Empty();
	return 1;
}

void umodel_release_texture_data(UModelTextureData* data)
{
	if (!data) return;
	memset(data, 0, sizeof(*data));
}

void umodel_debug_anim_bones(UModelSession* session, int object_index)
{
	const CAnimSet* set = GetAnimSet(session, object_index);
	const CSkeletalMesh* mesh = GetSkeletalMesh(session, object_index);
	if (!set || !mesh)
	{
		appPrintf("no animset/mesh\n");
		return;
	}
	appPrintf("mesh bones=%d track names=%d\n", mesh->RefSkeleton.Num(), set->TrackBoneNames.Num());
	int matched = 0;
	TArray<const char*> unmatchedMesh;
	for (int i = 0; i < mesh->RefSkeleton.Num(); i++)
	{
		bool found = false;
		for (int j = 0; j < set->TrackBoneNames.Num(); j++)
		{
			if (set->TrackBoneNames[j] == mesh->RefSkeleton[i].Name) { found = true; break; }
		}
		if (found) matched++;
		else if (unmatchedMesh.Num() < 12) unmatchedMesh.Add(*mesh->RefSkeleton[i].Name);
	}
	appPrintf("matched=%d unmatched mesh=%d\n", matched, mesh->RefSkeleton.Num() - matched);
	for (const char* name : unmatchedMesh) appPrintf("  unmatched mesh bone: %s\n", name);

	// Compare mesh bind pose with the animation skeleton's reference pose.
	int shown = 0;
	for (int i = 0; i < mesh->RefSkeleton.Num() && shown < 6; i++)
	{
		const CSkelMeshBone& meshBone = mesh->RefSkeleton[i];
		for (int j = 0; j < set->TrackBoneNames.Num(); j++)
		{
			if (set->TrackBoneNames[j] != meshBone.Name) continue;
			if (set->BonePositions.IsValidIndex(j))
			{
				const CSkeletonBonePosition& sb = set->BonePositions[j];
				appPrintf("  ref[%s] mesh pos=(%g %g %g) quat=(%g %g %g %g) | skel pos=(%g %g %g) quat=(%g %g %g %g)\n",
					*meshBone.Name,
					meshBone.Position.v[0], meshBone.Position.v[1], meshBone.Position.v[2],
					meshBone.Orientation.X, meshBone.Orientation.Y, meshBone.Orientation.Z, meshBone.Orientation.W,
					sb.Position.v[0], sb.Position.v[1], sb.Position.v[2],
					sb.Orientation.X, sb.Orientation.Y, sb.Orientation.Z, sb.Orientation.W);
			}
			shown++;
			break;
		}
	}

	if (set->Sequences.Num())
	{
		const CAnimSequence* seq = set->Sequences[0];
		const UAnimSequence4* orig = static_cast<const UAnimSequence4*>(seq->OriginalSequence);
		if (orig)
			appPrintf("seq '%s' RefPoseType=%d RefFrameIndex=%d RefPoseSeq=%s\n", *seq->Name,
				(int)orig->RefPoseType, orig->RefFrameIndex, orig->RefPoseSeq ? orig->RefPoseSeq->Name : "(null)");
	}
}

void umodel_debug_files(UModelSession* session, const char* pattern)
{
	TArray<const CGameFileInfo*> files;
	appFindGameFiles(pattern, files);
	appPrintf("FILES matching '%s': %d\n", pattern, files.Num());
	for (const CGameFileInfo* f : files)
	{
		FString path = f->GetRelativeName();
		appPrintf("  %s\n", *path);
	}
}

void umodel_debug_dump_all(UModelSession* session, const char* outPath)
{
	TArray<const CGameFileInfo*> files;
	appFindGameFiles("*", files);
	FILE* fp = fopen(outPath, "wb");
	if (!fp) { appPrintf("cannot open %s\n", outPath); return; }
	for (const CGameFileInfo* f : files)
	{
		FString path = f->GetRelativeName();
		const char* pak = f->FileSystem ? f->FileSystem->GetVfsName() : "";
		if (!pak) pak = "";
		fprintf(fp, "%s\t%s\n", pak, *path);
	}
	fclose(fp);
	appPrintf("dumped %d files to %s\n", files.Num(), outPath);
}

void umodel_debug_imports(UModelSession* session, const char* path)
{
	UnPackage* pkg = UnPackage::LoadPackage(path);
	if (!pkg)
	{
		appPrintf("cannot load %s\n", path);
		return;
	}
	appPrintf("IMPORTS of %s: %d exports=%d\n", path, pkg->Summary.ImportCount, pkg->Summary.ExportCount);
	for (int i = 0; i < pkg->Summary.ImportCount; i++)
	{
		FObjectImport& imp = pkg->GetImport(i);
		appPrintf("  [%d] %s (%s) pkgIdx=%d missing=%d\n", i,
			*imp.ObjectName, *imp.ClassName, imp.PackageIndex, imp.Missing ? 1 : 0);
	}
	for (int i = 0; i < pkg->Summary.ExportCount; i++)
	{
		FObjectExport& exp = pkg->GetExport(i);
		appPrintf("  EXP[%d] %s classIdx=%d pkgIdx=%d\n", i, *exp.ObjectName, exp.ClassIndex, exp.PackageIndex);
	}
}

//-----------------------------------------------------------------------------
// Skeleton
//-----------------------------------------------------------------------------


static const CSkeletalMesh* GetSkeletalMesh(UModelSession* session, int object_index);

int umodel_get_morph_count(UModelSession* session, int object_index)
{
	const CSkeletalMesh* mesh = GetSkeletalMesh(session, object_index);
	return mesh ? mesh->Morphs.Num() : 0;
}

const char* umodel_get_morph_name(UModelSession* session, int object_index, int morph_index)
{
	const CSkeletalMesh* mesh = GetSkeletalMesh(session, object_index);
	if (!mesh || !mesh->Morphs.IsValidIndex(morph_index)) return "";
	return *mesh->Morphs[morph_index]->Name;
}

int umodel_get_morph_delta_count(UModelSession* session, int object_index, int morph_index, int lod)
{
	const CSkeletalMesh* mesh = GetSkeletalMesh(session, object_index);
	if (!mesh || !mesh->Morphs.IsValidIndex(morph_index)) return 0;
	const CMorphTarget* target = mesh->Morphs[morph_index];
	if (!target->Lods.IsValidIndex(lod)) return 0;
	return target->Lods[lod].Vertices.Num();
}

const UModelMorphDelta* umodel_get_morph_deltas(UModelSession* session, int object_index, int morph_index, int lod)
{
	if (!session) return NULL;
	session->MorphDeltas.Empty();
	const CSkeletalMesh* mesh = GetSkeletalMesh(session, object_index);
	if (!mesh || !mesh->Morphs.IsValidIndex(morph_index)) return NULL;
	const CMorphTarget* target = mesh->Morphs[morph_index];
	if (!target->Lods.IsValidIndex(lod)) return NULL;
	const TArray<CMorphVertex>& vertices = target->Lods[lod].Vertices;
	session->MorphDeltas.Empty(vertices.Num());
	for (int i = 0; i < vertices.Num(); i++)
	{
		const CMorphVertex& src = vertices[i];
		UModelMorphDelta delta;
		delta.vertex_index = src.VertexIndex;
		delta.position_delta[0] = src.PositionDelta.v[0];
		delta.position_delta[1] = src.PositionDelta.v[1];
		delta.position_delta[2] = src.PositionDelta.v[2];
		delta.normal_delta[0] = src.NormalDelta.v[0];
		delta.normal_delta[1] = src.NormalDelta.v[1];
		delta.normal_delta[2] = src.NormalDelta.v[2];
		session->MorphDeltas.Add(delta);
	}
	return session->MorphDeltas.GetData();
}

static const CSkeletalMesh* GetSkeletalMesh(UModelSession* session, int object_index)
{
	const UObject* obj = GetObject(session, object_index);
	if (!obj || !obj->IsA("SkeletalMesh4")) return NULL;
	const USkeletalMesh4* mesh = static_cast<const USkeletalMesh4*>(obj);
	return mesh->ConvertedMesh;
}

int umodel_get_bone_count(UModelSession* session, int object_index)
{
	const CSkeletalMesh* mesh = GetSkeletalMesh(session, object_index);
	return mesh ? mesh->RefSkeleton.Num() : 0;
}



int umodel_export_mesh(UModelSession* session, int object_index, const char* directory)
{
	return umodel_export_mesh_format(session, object_index, directory, 0);
}

int umodel_export_mesh_format(UModelSession* session, int object_index, const char* directory, int format)
{
	if (!session || !directory || !*directory)
	{
		if (session) session->LastError = "empty export directory";
		return 0;
	}
	const UObject* obj = GetObject(session, object_index);
	if (!obj)
		return 0;

	appSetBaseExportDirectory(directory);
	BeginExport(false);
	int result = 0;
	TRY {
		if (obj->IsA("SkeletalMesh4"))
		{
			const USkeletalMesh4* mesh = static_cast<const USkeletalMesh4*>(obj);
			const CSkeletalMesh* converted = mesh->ConvertedMesh;
			if (!converted)
			{
				session->LastError = "skeletal mesh has no converted data";
			}
			else
			{
				switch (format)
				{
				case 0: ExportSkeletalMeshUEModel(converted); result = 1; break;
				case 1: ExportSkeletalMeshGLTF(converted); result = 1; break;
				case 2: ExportPsk(converted); result = 1; break;
				case 3: ExportMd5Mesh(converted); result = 1; break;
				default: session->LastError = "unknown export format"; break;
				}
				// glTF writes its own material textures; the native formats still
				// need the character's texture set beside the mesh.
				if (result && format != 1)
					ExportSkeletalMeshTextures(converted);
			}
		}
		else if (obj->IsA("StaticMesh4"))
		{
			const UStaticMesh4* mesh = static_cast<const UStaticMesh4*>(obj);
			const CStaticMesh* converted = mesh->ConvertedMesh;
			if (!converted)
			{
				session->LastError = "static mesh has no converted data";
			}
			else
			{
				switch (format)
				{
				case 0: ExportStaticMeshUEModel(converted); result = 1; break;
				case 1: ExportStaticMeshGLTF(converted); result = 1; break;
				case 2: ExportStaticMesh(converted); result = 1; break;
				default: session->LastError = "format not supported for static meshes"; break;
				}
				if (result && format != 1)
					ExportStaticMeshTextures(converted);
			}
		}
		else
		{
			session->LastError = "object is not a mesh";
		}
	} CATCH {
		session->LastError = "exception while exporting mesh";
		if (GError.HasError()) GError.Reset();
		result = 0;
	}
	EndExport(false);
	if (result)
		session->LastError.Empty();
	return result;
}

const UModelBone* umodel_get_bones(UModelSession* session, int object_index)
{
	if (!session) return NULL;
	session->Bones.Empty();
	session->BoneNames.Empty();
	const CSkeletalMesh* mesh = GetSkeletalMesh(session, object_index);
	if (!mesh) return NULL;

	for (int i = 0; i < mesh->RefSkeleton.Num(); i++)
	{
		const CSkelMeshBone& bone = mesh->RefSkeleton[i];
		session->BoneNames.Add(*bone.Name);
	}
	for (int i = 0; i < mesh->RefSkeleton.Num(); i++)
	{
		const CSkelMeshBone& bone = mesh->RefSkeleton[i];
		UModelBone info;
		info.name = *session->BoneNames[i];
		info.parent_index = bone.ParentIndex;
		info.position[0] = bone.Position.v[0];
		info.position[1] = bone.Position.v[1];
		info.position[2] = bone.Position.v[2];
		info.orientation[0] = bone.Orientation.X;
		info.orientation[1] = bone.Orientation.Y;
		info.orientation[2] = bone.Orientation.Z;
		info.orientation[3] = bone.Orientation.W;
		session->Bones.Add(info);
	}

	return session->Bones.GetData();
}

static const CAnimSet* GetAnimSet(UModelSession* session, int object_index)
{
	const UObject* obj = GetObject(session, object_index);
	if (!obj || !obj->IsA("SkeletalMesh4")) return NULL;
	const USkeletalMesh4* mesh = static_cast<const USkeletalMesh4*>(obj);
	if (mesh->Skeleton && mesh->Skeleton->ConvertedAnim)
		return mesh->Skeleton->ConvertedAnim;
	if (mesh->ConvertedMesh)
		return mesh->ConvertedMesh->Anim;
	return NULL;
}

static const CAnimSequence* GetAnimSequence(UModelSession* session, int object_index, int anim_index)
{
	const CAnimSet* set = GetAnimSet(session, object_index);
	if (!set || !set->Sequences.IsValidIndex(anim_index)) return NULL;
	return set->Sequences[anim_index];
}

int umodel_get_animation_count(UModelSession* session, int object_index)
{
	const CAnimSet* set = GetAnimSet(session, object_index);
	return set ? set->Sequences.Num() : 0;
}

const char* umodel_get_animation_name(UModelSession* session, int object_index, int anim_index)
{
	const CAnimSequence* seq = GetAnimSequence(session, object_index, anim_index);
	return seq ? *seq->Name : "";
}

int umodel_get_animation_frame_count(UModelSession* session, int object_index, int anim_index)
{
	const CAnimSequence* seq = GetAnimSequence(session, object_index, anim_index);
	return seq ? seq->NumFrames : 0;
}

float umodel_get_animation_rate(UModelSession* session, int object_index, int anim_index)
{
	const CAnimSequence* seq = GetAnimSequence(session, object_index, anim_index);
	return seq ? seq->Rate : 0.0f;
}

int umodel_get_animation_additive(UModelSession* session, int object_index, int anim_index)
{
	const CAnimSequence* seq = GetAnimSequence(session, object_index, anim_index);
	if (!seq) return 0;
	return seq->bAdditive ? (seq->AdditiveType ? seq->AdditiveType : 1) : 0;
}

void umodel_debug_anim_tracks(UModelSession* session, int object_index, int anim_index)
{
	const CAnimSet* set = GetAnimSet(session, object_index);
	const CSkeletalMesh* mesh = GetSkeletalMesh(session, object_index);
	const CAnimSequence* seq = GetAnimSequence(session, object_index, anim_index);
	if (!set || !mesh || !seq)
	{
		appPrintf("anim tracks: missing data\n");
		return;
	}
	int count = mesh->RefSkeleton.Num();
	int keyed = 0, shown = 0;
	for (int i = 0; i < count; i++)
	{
		const CSkelMeshBone& meshBone = mesh->RefSkeleton[i];
		int trackIndex = -1;
		for (int j = 0; j < set->TrackBoneNames.Num(); j++)
			if (set->TrackBoneNames[j] == meshBone.Name) { trackIndex = j; break; }
		const CAnimTrack* track =
			(trackIndex >= 0 && trackIndex < seq->Tracks.Num()) ? seq->Tracks[trackIndex] : NULL;
		bool hasKeys = track && track->HasKeys();
		if (hasKeys) keyed++;
		if (hasKeys && shown < 40)
		{
			appPrintf("  keyed %s: quat=%d pos=%d\n", *meshBone.Name, track->KeyQuat.Num(), track->KeyPos.Num());
			shown++;
		}
	}
	appPrintf("anim '%s': keyed bones=%d/%d, tracks=%d, additive=%d\n",
		*seq->Name, keyed, count, seq->Tracks.Num(), seq->bAdditive ? 1 : 0);
}

int umodel_get_animation_bone_count(UModelSession* session, int object_index)
{
	const CSkeletalMesh* mesh = GetSkeletalMesh(session, object_index);
	return mesh ? mesh->RefSkeleton.Num() : 0;
}

int umodel_sample_animation(UModelSession* session, int object_index, int anim_index, float time_seconds, UModelBonePose* out, int max_bones)
{
	if (!session || !out || max_bones <= 0) return 0;
	const CAnimSet* set = GetAnimSet(session, object_index);
	const CSkeletalMesh* mesh = GetSkeletalMesh(session, object_index);
	if (!set || !mesh)
	{
		session->LastError = "no animation set";
		return 0;
	}
	if (!set->Sequences.IsValidIndex(anim_index))
	{
		session->LastError = "invalid animation index";
		return 0;
	}
	const CAnimSequence* seq = set->Sequences[anim_index];

	int count = mesh->RefSkeleton.Num();
	if (set->TrackBoneNames.Num() < count) count = set->TrackBoneNames.Num();
	if (count > max_bones) count = max_bones;

	const float rate = seq->Rate > 0.0f ? seq->Rate : 30.0f;
	const float numFrames = (float)seq->NumFrames;
	float frame = time_seconds * rate;
	if (numFrames >= 1.0f)
	{
		frame = fmodf(frame, numFrames);
		if (frame < 0.0f) frame += numFrames;
	}
	else
	{
		frame = 0.0f;
	}

	// The mesh's RefSkeleton order is not guaranteed to match the animation
	// skeleton's TrackBoneNames order, so match tracks to bones by name once and
	// cache the mapping.
	if (session->AnimTrackMapObject != object_index ||
		session->AnimTrackMapSet != (const void*)set ||
		session->AnimTrackMap.Num() != count)
	{
		session->AnimTrackMap.Empty(count);
		for (int i = 0; i < count; i++)
		{
			const CSkelMeshBone& meshBone = mesh->RefSkeleton[i];
			int trackIndex = -1;
			for (int j = 0; j < set->TrackBoneNames.Num(); j++)
			{
				if (set->TrackBoneNames[j] == meshBone.Name)
				{
					trackIndex = j;
					break;
				}
			}
			session->AnimTrackMap.Add(trackIndex);
		}
		session->AnimTrackMapObject = object_index;
		session->AnimTrackMapSet = (const void*)set;
	}

	const bool additive = seq->bAdditive;
	for (int i = 0; i < count; i++)
	{
		const CSkelMeshBone& meshBone = mesh->RefSkeleton[i];
		// Additive tracks are deltas from the reference pose. A bone with no
		// keys (or an empty track) has a zero delta, not the reference pose;
		// returning the reference there made callers compose ref*ref and
		// stretch the limbs.
		CVec3 pos;
		CQuat quat;
		if (additive)
		{
			pos.Set(0, 0, 0);
			quat.Set(0, 0, 0, 1);
		}
		else
		{
			pos = meshBone.Position;
			quat = meshBone.Orientation;
		}

		int trackIndex = session->AnimTrackMap[i];
		bool keyed = false;
		if (trackIndex >= 0 && trackIndex < seq->Tracks.Num() && seq->Tracks[trackIndex] &&
			seq->Tracks[trackIndex]->HasKeys())
		{
			seq->Tracks[trackIndex]->GetBonePosition(frame, numFrames, true, pos, quat);
			keyed = true;
		}
		// Non-additive tracks already store absolute local rotations in the
		// mesh bone convention; do not conjugate them. (The skeleton's
		// reference pose is stored in a different convention, but the track
		// quaternions are not.)

		out[i].position[0] = pos.v[0];
		out[i].position[1] = pos.v[1];
		out[i].position[2] = pos.v[2];
		out[i].orientation[0] = quat.X;
		out[i].orientation[1] = quat.Y;
		out[i].orientation[2] = quat.Z;
		out[i].orientation[3] = quat.W;
	}
	session->LastError.Empty();
	return count;
}

int umodel_load_character_animations(UModelSession* session, int object_index, int max_packages)
{
	if (!session) return 0;
	const UObject* obj = GetObject(session, object_index);
	if (!obj || !obj->IsA("SkeletalMesh4"))
	{
		session->LastError = "not a skeletal mesh";
		return 0;
	}
	const USkeletalMesh4* mesh = static_cast<const USkeletalMesh4*>(obj);
	if (!mesh->Skeleton)
	{
		session->LastError = "mesh has no skeleton";
		return 0;
	}

	// AnimSequence packages live around the mesh: full-body clips under the
	// character's CommonAnim/Body folders, secondary additive clips under
	// RibbonAnim, and the mesh's own folder.
	char charRoot[1024];
	FString pkgPath = mesh->Package ? mesh->Package->GetFilename() : FString();
	appStrncpyz(charRoot, *pkgPath, ARRAY_COUNT(charRoot));
	const char* model = appStristr(charRoot, "/Model/");
	if (model)
	{
		charRoot[model - charRoot] = 0;
	}
	else
	{
		char* slash = strrchr(charRoot, '/');
		if (slash) *slash = 0;
	}
	if (!charRoot[0])
	{
		session->LastError = "cannot determine character directory";
		return 0;
	}
	// charBase is the shared character directory (e.g. .../FemaleMS/Lili) that
	// holds CommonAnim and Body; charRoot may add the model set folder.
	char charBase[1024];
	appStrncpyz(charBase, charRoot, ARRAY_COUNT(charBase));
	{
		char* slash = strrchr(charBase, '/');
		if (slash && slash != charBase) *slash = 0;
	}

	TArray<const CGameFileInfo*> files;
	appFindGameFiles("*", files);

	int handled = 0;
	for (const CGameFileInfo* file : files)
	{
		if (max_packages > 0 && handled >= max_packages) break;
		FString relative = file->GetRelativeName();
		const char* path = *relative;
		if (!appStristr(path, charBase)) continue;
		// Only load animation folders, not meshes/materials.
		if (!appStristr(path, "/CommonAnim/") && !appStristr(path, "/Body/") &&
			!appStristr(path, "/RibbonAnim/"))
			continue;
		if (file->Package)
		{
			handled++;
			continue;
		}
		TRY {
			UnPackage* package = UnPackage::LoadPackage(file);
			if (package && LoadWholePackage(package))
				handled++;
		} CATCH {
			if (GError.HasError()) GError.Reset();
		}
	}

	session->LastError.Empty();
	return handled;
}

int umodel_get_object_count(UModelSession* session)
{
	return UObject::GObjObjects.Num();
}

static const UObject* GetObject(UModelSession* session, int index)
{
	if (!session) return NULL;
	if (!UObject::GObjObjects.IsValidIndex(index))
	{
		session->LastError = "object index out of range";
		return NULL;
	}
	return UObject::GObjObjects[index];
}

const char* umodel_get_object_name(UModelSession* session, int index)
{
	const UObject* obj = GetObject(session, index);
	return obj ? obj->Name : "";
}

const char* umodel_get_object_class(UModelSession* session, int index)
{
	const UObject* obj = GetObject(session, index);
	return obj ? obj->GetClassName() : "";
}

const char* umodel_get_object_package(UModelSession* session, int index)
{
	const UObject* obj = GetObject(session, index);
	return obj ? obj->GetPackageName() : "";
}

int umodel_clear_objects(UModelSession* session)
{
	ReleaseAllObjects();
	if (session) session->LastError.Empty();
	return 1;
}

} // extern "C"

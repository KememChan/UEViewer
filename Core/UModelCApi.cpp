#include "Core.h"
#include "UnCore.h"
#include "UnObject.h"
#include "UnrealPackage/UnPackage.h"
#include "UnrealPackage/PackageUtils.h"
#include "Mesh/MeshCommon.h"
#include "Mesh/SkeletalMesh.h"
#include "Mesh/StaticMesh.h"
#include "UnrealMesh/UnMesh4.h"
#include "TypeConvert.h"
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
	TArray<FString> PackageNames;
	TArray<FString> PackagePaths;
	TArray<const char*> PackageNamePtrs;
	TArray<const char*> PackagePathPtrs;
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
	GCoreRootPath = path;
	appPrintf("UModel core: setting root with GForceGame=%d\n", GForceGame);
	LoadCoreAesKeys(path);
	appSetRootDirectory(path);
	UModelRegisterClasses(GForceGame >= 0 ? GForceGame : GAME_UE4(26));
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

static bool FillMeshData(UModelSession* session, const CBaseMeshLod& lod, const CMeshVertex* verts, int stride, int lodIndex, UModelMeshData* out)
{
	if (!session || !out || !verts || lod.NumVerts <= 0)
		return false;

	session->MeshPositions.Empty(lod.NumVerts * 3);
	session->MeshNormals.Empty(lod.NumVerts * 3);
	session->MeshUVs.Empty(lod.NumVerts * 2);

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
	out->bounds_min[0] = minX; out->bounds_min[1] = minY; out->bounds_min[2] = minZ;
	out->bounds_max[0] = maxX; out->bounds_max[1] = maxY; out->bounds_max[2] = maxZ;
	return true;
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
			return FillMeshData(session, lod, (const CMeshVertex*)lod.Verts, sizeof(CSkelMeshVertex), lodIndex, out) ? 1 : 0;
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
			return FillMeshData(session, lod, (const CMeshVertex*)lod.Verts, sizeof(CStaticMeshVertex), lodIndex, out) ? 1 : 0;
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
	for (const CGameFileInfo* file : files)
	{
		if (!file->IsPackage()) continue;
		FString path = file->GetRelativeName();
		const char* p = *path;
		const char* shortName = strrchr(p, '/');
		shortName = shortName ? shortName + 1 : p;
		session->PackageNames.Add(shortName);
		session->PackagePaths.Add(path);
		if (session->PackageNames.Num() >= 500) break;
	}
	for (int i = 0; i < session->PackageNames.Num(); i++)
	{
		session->PackageNamePtrs.Add(*session->PackageNames[i]);
		session->PackagePathPtrs.Add(*session->PackagePaths[i]);
	}
	out->count = session->PackageNames.Num();
	out->names = session->PackageNamePtrs.GetData();
	out->paths = session->PackagePathPtrs.GetData();
	return out->count;
}

void umodel_release_package_list(UModelPackageList* list)
{
	if (!list) return;
	memset(list, 0, sizeof(*list));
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

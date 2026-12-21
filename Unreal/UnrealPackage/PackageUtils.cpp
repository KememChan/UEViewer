#include "Core.h"
#include "UnCore.h"

#include "UnObject.h"
#include "UnPackage.h"
#include "Parallel.h"
#include "UnrealMaterial/SilverPalaceMaterial.h"

#include "PackageUtils.h"

/*-----------------------------------------------------------------------------
	Package loader/unloader
-----------------------------------------------------------------------------*/

TArray<UnPackage*> GFullyLoadedPackages;

bool LoadWholePackage(UnPackage* Package, IProgressCallback* progress)
{
	guard(LoadWholePackage);
	PROFILE_LABEL(*Package->GetFilename());

	if (GFullyLoadedPackages.FindItem(Package) >= 0) return true;	// already loaded

#if 0 // PROFILE -- disabled, appears useless - always says "0.00 MBytes serialized in 0 calls"
	appResetProfiler();
#endif

	UObject::BeginLoad();
	for (int idx = 0; idx < Package->Summary.ExportCount; idx++)
	{
		if (!IsKnownClass(Package->GetClassNameFor(Package->GetExport(idx))))
			continue;
		if (progress && !progress->Tick()) return false;
		Package->CreateExport(idx);
	}
	UObject::EndLoad();
	GFullyLoadedPackages.Add(Package);

#if 0 // PROFILE
	appPrintProfiler("Full package loaded");
#endif

	return true;

	unguardf("%s", *Package->GetFilename());
}

void ReleaseAllObjects()
{
	guard(ReleaseAllObjects);

	// It is possible that no objects were loaded, however we have fully loaded packages - always clean up the list
	GFullyLoadedPackages.Empty();
	// Material pointers cached by the Silver Palace resolver become invalid when
	// objects are released.
	SPResetMaterialCache();

	if (!UObject::GObjObjects.Num()) return;

#if 0
	appPrintf("Memory: allocated " FORMAT_SIZE("d") " bytes in %d blocks\n", GTotalAllocationSize, GTotalAllocationCount);
	appDumpMemoryAllocations();
#endif
	for (int i = UObject::GObjObjects.Num() - 1; i >= 0; i--)
		delete UObject::GObjObjects[i];
	UObject::GObjObjects.Empty();

#if 0
	// verify that all object pointers were set to NULL
	for (int i = 0; i < UnPackage::PackageMap.Num(); i++)
	{
		UnPackage* p = UnPackage::PackageMap[i];
		for (int j = 0; j < p->Summary.ExportCount; j++)
		{
			FObjectExport& Exp = p->ExportTable[j];
			if (Exp.Object) printf("! %s %d\n", p->Name, j);
		}
	}
#endif

	// Print currently used memory statistics, but only if it differs from previous one.
	// This lets to avoid console spam when doing export of packages which has nothing exportable inside.
	static size_t lastAllocsSize = 0;
	static int lastAllocsCount = 0;
	if (GTotalAllocationSize != lastAllocsSize || GTotalAllocationCount != lastAllocsCount)
	{
		lastAllocsSize = GTotalAllocationSize;
		lastAllocsCount = GTotalAllocationCount;
		appPrintf("Memory: allocated " FORMAT_SIZE("d") " bytes in %d blocks\n", GTotalAllocationSize, GTotalAllocationCount);
	}
//	appDumpMemoryAllocations();

	unguard;
}


/*-----------------------------------------------------------------------------
	Package version scanner
-----------------------------------------------------------------------------*/

struct ScanPackageData
{
	ScanPackageData()
	:	Progress(NULL)
	,	Cancelled(false)
	,	Index(0)
	{}

	TArray<FileInfo>*	PkgInfo;
	IProgressCallback*	Progress;
	bool				Cancelled;
	int					Index;
};

static bool ScanPackage(const CGameFileInfo *file, ScanPackageData &data)
{
	guard(ScanPackage);

	if (data.Progress)
	{
		FStaticString<MAX_PACKAGE_PATH> RelativeName;
		file->GetRelativeName(RelativeName);
		if (!data.Progress->Progress(*RelativeName, data.Index++, GNumPackageFiles))
		{
			data.Cancelled = true;
			return false;
		}
	}

	// read a few first bytes as integers
	FArchive *Ar = file->CreateReader();
	uint32 FileData[16];
	Ar->Serialize(FileData, sizeof(FileData));
	delete Ar;

	unsigned Tag = FileData[0];
	if (Tag == PACKAGE_FILE_TAG_REV)
	{
		// big-endian package
		appReverseBytes(&FileData, ARRAY_COUNT(FileData), sizeof(FileData[0]));
	}
	else if (Tag != PACKAGE_FILE_TAG)	//?? possibly Lineage2 file etc
	{
		//!! Use CreatePackageLoader() here to allow scanning of packages with custom header (Lineage etc);
		//!! do that only when something "strange" within data noticed.
		//!! Also, this function could react on custom package tags.
		return true;
	}
	uint32 Version = FileData[1];

	FileInfo Info;

#if UNREAL4
	if ((Version & 0xFFFFF000) == 0xFFFFF000)
	{
		// next fields are: int VersionUE3, Version, LicenseeVersion
		Info.Ver    = FileData[3];
		Info.LicVer = FileData[4];
	}
	else
#endif // UNREAL4
	{
		Info.Ver    = Version & 0xFFFF;
		Info.LicVer = Version >> 16;
	}

	Info.Count  = 0;
	FStaticString<MAX_PACKAGE_PATH> RelativeName;
	file->GetRelativeName(RelativeName);
	appStrncpyz(Info.FileName, *RelativeName, ARRAY_COUNT(Info.FileName));
//	printf("%s - %d/%d\n", *RelativeName, Info.Ver, Info.LicVer);
	int Index = INDEX_NONE;
	for (int i = 0; i < data.PkgInfo->Num(); i++)
	{
		FileInfo &Info2 = (*data.PkgInfo)[i];
		if (Info2.Ver == Info.Ver && Info2.LicVer == Info.LicVer)
		{
			Index = i;
			break;
		}
	}
	if (Index == INDEX_NONE)
		Index = data.PkgInfo->Add(Info);
	// update info
	FileInfo& fileInfo = (*data.PkgInfo)[Index];
	fileInfo.Count++;
	// combine filename
	char *s = fileInfo.FileName;
	char *d = Info.FileName;
	while (*s == *d && *s != 0)
	{
		s++;
		d++;
	}
	*s = 0;

	return true;

	unguardf("%s", *file->GetRelativeName());
}


bool ScanPackageVersions(TArray<FileInfo>& info, IProgressCallback* progress)
{
	info.Empty();
	ScanPackageData data;
	data.PkgInfo = &info;
	data.Progress = progress;
	appEnumGameFiles(ScanPackage, data);
	info.Sort([](const FileInfo& p1, const FileInfo& p2) -> int
		{
			int dif = p1.Ver - p2.Ver;
			if (dif) return dif;
			return p1.LicVer - p2.LicVer;
		});

	return !data.Cancelled;
}


/*-----------------------------------------------------------------------------
	Package content
-----------------------------------------------------------------------------*/

static void ScanPackageExports(UnPackage* package, CGameFileInfo* file)
{
	for (int idx = 0; idx < package->Summary.ExportCount; idx++)
	{
		const char* ObjectClass = package->GetClassNameFor(package->GetExport(idx));

		if (!stricmp(ObjectClass, "SkeletalMesh") || !stricmp(ObjectClass, "DestructibleMesh"))
			file->NumSkeletalMeshes++;
		else if (!stricmp(ObjectClass, "StaticMesh"))
			file->NumStaticMeshes++;
		else if (!stricmp(ObjectClass, "Animation") || !stricmp(ObjectClass, "MeshAnimation") || !stricmp(ObjectClass, "AnimSequence")) // whole AnimSet count for UE2 and number of sequences for UE3+
			file->NumAnimations++;
		else if (!strnicmp(ObjectClass, "Texture", 7))
			file->NumTextures++;
	}
/*	for (int j = 0; j < package->Summary.NameCount; j++)
	{
		if (!stricmp(package->NameTable[j], "PF_BC6H") || !stricmp(package->NameTable[j], "PF_FloatRGBA"))
		{
			printf("%s : %s\n", package->NameTable[j], package->Filename);
		}
	} */
}

/*-----------------------------------------------------------------------------
	Package content caching and fast scanning
-----------------------------------------------------------------------------*/

#if _WIN32
extern "C" __declspec(dllimport) unsigned long __stdcall GetModuleFileNameA(void* hModule, char* lpFilename, unsigned long nSize);
#endif

static uint32 ComputeGamePathHash(const char* path)
{
	if (!path || !*path) path = ".";
	uint32 hash = 0x811C9DC5;
	for (const char* p = path; *p; p++)
	{
		char c = *p;
		if (c == '\\') c = '/';
		if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
		hash = (hash ^ (uint8)c) * 0x01000193;
	}
	return hash;
}

static bool GetCacheFilePath(char* OutPath, int MaxSize)
{
	const char* root = appGetRootDirectory();
	if (!root || !*root) root = ".";
	uint32 hash = ComputeGamePathHash(root);

	char exeDir[512];
	exeDir[0] = '\0';
#if _WIN32
	if (GetModuleFileNameA(NULL, exeDir, sizeof(exeDir)))
	{
		char* s = strrchr(exeDir, '\\');
		if (!s) s = strrchr(exeDir, '/');
		if (s) *s = '\0';
	}
#endif
	if (!exeDir[0]) strcpy(exeDir, ".");

	appSprintf(OutPath, MaxSize, "%s/UmodelCache/pkgcache_%08X.dat", exeDir, hash);
	appNormalizeFilename(OutPath);
	// The cache is written next to the executable; keep it there even if the
	// executable path contains unexpected separators or ".." components.
	if (!appPathIsContained(exeDir, OutPath))
		return false;
	return true;
}

uint32 GetPackageScanCacheRootHash()
{
	const char* root = appGetRootDirectory();
	if (!root) root = ".";
	return ComputeGamePathHash(root);
}

bool SavePackageScanCache()
{
	guard(SavePackageScanCache);

	int scannedCount = 0;
	appEnumGameFiles<int&>([](const CGameFileInfo* file, int& count) -> bool
	{
		if (file->IsPackage() && file->IsPackageScanned)
			count++;
		return true;
	}, scannedCount);

	if (scannedCount == 0)
		return false;

	char cachePath[512];
	if (!GetCacheFilePath(ARRAY_ARG(cachePath)))
		return false;

	appMakeDirectoryForFile(cachePath);
	char tempPath[520];
	appSprintf(ARRAY_ARG(tempPath), "%s.tmp", cachePath);
	FArchive* Ar = new FFileWriter(tempPath, EFileArchiveOptions::NoOpenError);
	if (!Ar->IsOpen())
	{
		delete Ar;
		return false;
	}

	uint32 Magic = PKG_CACHE_MAGIC;
	uint32 Version = PKG_CACHE_VERSION;
	const char* root = appGetRootDirectory();
	if (!root) root = ".";
	uint32 RootHash = GetPackageScanCacheRootHash();
	int64 Timestamp = (int64)appMilliseconds();
	uint32 EntryCount = (uint32)scannedCount;

	*Ar << Magic << Version << RootHash << Timestamp << EntryCount;

	FString rootStr(root);
	*Ar << rootStr;

	struct FSaveState
	{
		FArchive* Ar;
	};
	FSaveState state = { Ar };

	appEnumGameFiles<FSaveState&>([](const CGameFileInfo* file, FSaveState& s) -> bool
	{
		if (file->IsPackage() && file->IsPackageScanned)
		{
			FStaticString<MAX_PACKAGE_PATH> relName;
			file->GetRelativeName(relName);
			FString pathStr(*relName);
			int64 size = file->Size;
			int64 fileTime = file->FileTime;
			uint16 skel = file->NumSkeletalMeshes;
			uint16 stat = file->NumStaticMeshes;
			uint16 anim = file->NumAnimations;
			uint16 tex = file->NumTextures;

			*s.Ar << pathStr << size << fileTime << skel << stat << anim << tex;
		}
		return true;
	}, state);

	delete Ar;
	// Publish the new cache only after it has been fully written.
	remove(cachePath);
	if (rename(tempPath, cachePath) != 0)
	{
		appPrintf("WARNING: unable to publish package scan cache %s\n", cachePath);
		remove(tempPath);
		return false;
	}
	appPrintf("Saved package scan cache: %d packages to %s\n", scannedCount, cachePath);
	return true;

	unguard;
}

// The cache is read with a small explicit parser instead of an FArchive: a
// corrupt file must never raise an engine error, and every count and string
// length is checked against the bytes which are actually present.
namespace
{

struct FCacheReader
{
	const byte* Data;
	int64 Size;
	int64 Pos;

	FCacheReader(const byte* InData, int64 InSize)
	: Data(InData), Size(InSize), Pos(0)
	{}

	bool Read(void* Out, int64 Count)
	{
		if (!Out || Count < 0 || Count > Size - Pos) return false;
		memcpy(Out, Data + Pos, (size_t)Count);
		Pos += Count;
		return true;
	}

	bool ReadU32(uint32& Value)
	{
		return Read(&Value, sizeof(Value));
	}

	bool ReadI64(int64& Value)
	{
		return Read(&Value, sizeof(Value));
	}

	bool ReadU16(uint16& Value)
	{
		return Read(&Value, sizeof(Value));
	}

	// Strings are written as TArray<char>, which uses the UE compact index
	// (FCompactIndex) because the cache writer archive has no UE3+ game set.
	bool ReadCompactIndex(int32& Value)
	{
		byte b;
		if (!Read(&b, 1)) return false;
		bool bNegative = (b & 0x80) != 0;
		int32 Result = b & 0x3F;
		int Shift = 6;
		if (b & 0x40)
		{
			do
			{
				if (!Read(&b, 1)) return false;
				if (Shift >= 32) return false;
				Result |= (int32)(b & 0x7F) << Shift;
				Shift += 7;
			} while (b & 0x80);
		}
		Value = bNegative ? -Result : Result;
		return true;
	}

	// Cache strings are written from ANSI char* values, so a negative length
	// (Unicode) is not produced by the current writer and is rejected as corrupt.
	bool ReadString(char* Out, int OutSize)
	{
		if (!Out || OutSize <= 0) return false;
		Out[0] = 0;
		int32 Len;
		if (!ReadCompactIndex(Len)) return false;
		if (Len < 0) return false;
		if (Len == 0) return true;
		if ((int64)Len > Size - Pos) return false;
		// The serialized string must contain its NUL terminator.
		if (Data[Pos + Len - 1] != 0) return false;
		int Copy = (Len < OutSize) ? Len : OutSize - 1;
		memcpy(Out, Data + Pos, (size_t)Copy);
		Out[Copy] = 0;
		Pos += Len;
		return true;
	}
};

// Real caches for large game catalogs are around 100 MB (one record per
// package). Keep a generous cap: this only rejects an obviously corrupt or
// hostile file before allocating a buffer for it.
const int64 MAX_CACHE_FILE_SIZE = 512 * 1024 * 1024;

bool ReadCacheFile(const char* Path, TArray<byte>& Data)
{
	FILE* f = fopen(Path, "rb");
	if (!f) return false;
	if (fseek(f, 0, SEEK_END) != 0)
	{
		fclose(f);
		return false;
	}
	long FileSize = ftell(f);
	if (FileSize <= 0 || FileSize > MAX_CACHE_FILE_SIZE)
	{
		fclose(f);
		return false;
	}
	if (fseek(f, 0, SEEK_SET) != 0)
	{
		fclose(f);
		return false;
	}
	Data.AddUninitialized((int)FileSize);
	size_t ReadSize = fread(Data.GetData(), 1, (size_t)FileSize, f);
	fclose(f);
	if ((long)ReadSize != FileSize)
	{
		Data.Empty();
		return false;
	}
	return true;
}

} // namespace

bool LoadPackageScanCacheFile(const char* CachePath)
{
	guard(LoadPackageScanCacheFile);

	if (!CachePath || !CachePath[0])
		return false;

	TArray<byte> Data;
	if (!ReadCacheFile(CachePath, Data))
		return false;

	FCacheReader Reader(Data.GetData(), Data.Num());
	uint32 Magic = 0, Version = 0, RootHash = 0, EntryCount = 0;
	int64 Timestamp = 0;
	if (!Reader.ReadU32(Magic) || !Reader.ReadU32(Version) ||
	    !Reader.ReadU32(RootHash) || !Reader.ReadI64(Timestamp) ||
	    !Reader.ReadU32(EntryCount))
		return false;

	if (Magic != PKG_CACHE_MAGIC || Version != PKG_CACHE_VERSION)
		return false;
	if (RootHash != GetPackageScanCacheRootHash())
		return false;

	char rootStr[APP_PATH_MAX];
	if (!Reader.ReadString(rootStr, ARRAY_COUNT(rootStr)))
		return false;

	// Every entry needs at least a 4-byte string length and 24 bytes of fixed
	// data. This rejects absurd counts before the loop starts.
	int64 remaining = Reader.Size - Reader.Pos;
	if (EntryCount > (uint64)(remaining / 28))
	{
		appPrintf("WARNING: package scan cache has an invalid entry count\n");
		return false;
	}

	int loadedCount = 0;
	for (uint32 i = 0; i < EntryCount; i++)
	{
		char relName[MAX_PACKAGE_PATH];
		int64 Size = 0, FileTime = 0;
		uint16 Skel = 0, Stat = 0, Anim = 0, Tex = 0;
		if (!Reader.ReadString(relName, ARRAY_COUNT(relName)) ||
		    !Reader.ReadI64(Size) || !Reader.ReadI64(FileTime) ||
		    !Reader.ReadU16(Skel) || !Reader.ReadU16(Stat) ||
		    !Reader.ReadU16(Anim) || !Reader.ReadU16(Tex))
		{
			appPrintf("WARNING: ignoring truncated package scan cache\n");
			break;
		}

		const CGameFileInfo* cFile = CGameFileInfo::Find(relName);
		if (cFile)
		{
			CGameFileInfo* file = const_cast<CGameFileInfo*>(cFile);
			bool bSizeMatches = (Size == 0 || file->Size == 0 || file->Size == Size);
			bool bTimeMatches = (FileTime == 0 || file->FileTime == 0 || file->FileTime == FileTime);
			if (bSizeMatches && bTimeMatches)
			{
				file->NumSkeletalMeshes = Skel;
				file->NumStaticMeshes = Stat;
				file->NumAnimations = Anim;
				file->NumTextures = Tex;
				file->IsPackageScanned = true;
				loadedCount++;
			}
		}
	}

	appPrintf("Loaded package scan cache: restored %d of %d package metrics\n", loadedCount, EntryCount);
	return loadedCount > 0;

	unguard;
}

bool LoadPackageScanCache()
{
	guard(LoadPackageScanCache);

	char cachePath[512];
	if (!GetCacheFilePath(ARRAY_ARG(cachePath)))
		return false;
	return LoadPackageScanCacheFile(cachePath);

	unguard;
}

bool ClearPackageScanCache()
{
	guard(ClearPackageScanCache);

	char cachePath[512];
	if (!GetCacheFilePath(ARRAY_ARG(cachePath)))
		return false;

	remove(cachePath);
	return true;

	unguard;
}

bool ScanContent(const TArray<const CGameFileInfo*>& Packages, IProgressCallback* Progress, bool bForceRescan)
{
	guard(ScanContent);

#if PROFILE
	appResetProfiler();
#endif

	TArray<CGameFileInfo*> ToScan;
	ToScan.Empty(Packages.Num());

	for (int i = 0; i < Packages.Num(); i++)
	{
		CGameFileInfo* file = const_cast<CGameFileInfo*>(Packages[i]);
		if (!file || !file->IsPackage()) continue;

		if (bForceRescan)
		{
			file->IsPackageScanned = false;
			file->NumSkeletalMeshes = 0;
			file->NumStaticMeshes = 0;
			file->NumAnimations = 0;
			file->NumTextures = 0;
		}

		if (!file->IsPackageScanned)
		{
			ToScan.Add(file);
		}
	}

	if (ToScan.Num() == 0)
	{
		return true;
	}

	int TotalItems = ToScan.Num();
	bool bCancelled = false;
	int lastTick = 0;

	for (int i = 0; i < TotalItems; i++)
	{
		if (bCancelled) break;

		CGameFileInfo* file = ToScan[i];

		TRY {
			if (file->Package)
			{
				ScanPackageExports(file->Package, file);
				file->IsPackageScanned = true;
			}
			else
			{
				UnPackage* package = UnPackage::LoadPackage(file, /*silent=*/ true);
				if (package)
				{
					package->CloseReader();
					ScanPackageExports(package, file);
					UnPackage::UnloadPackage(package);
					file->IsPackageScanned = true;
				}
				else
				{
					file->IsPackageScanned = true;
				}
			}
		} CATCH {
			GError.Reset();
			file->IsPackageScanned = true;
		}

		if (Progress)
		{
			int now = appMilliseconds();
			if (now - lastTick > 25 || i == TotalItems - 1)
			{
				lastTick = now;
				FStaticString<MAX_PACKAGE_PATH> relName;
				file->GetRelativeName(relName);
				if (!Progress->Progress(*relName, i + 1, TotalItems))
				{
					bCancelled = true;
					break;
				}
			}
		}
	}

	if (Progress)
	{
		Progress->Progress("Done", TotalItems, TotalItems);
	}

	// Persist scanned results to disk cache
	SavePackageScanCache();

#if PROFILE
	appPrintProfiler("Scanned packages");
#endif

	return !bCancelled;

	unguard;
}


/*-----------------------------------------------------------------------------
	Class statistics
-----------------------------------------------------------------------------*/

void CollectPackageStats(const TArray<UnPackage*> &Packages, TArray<ClassStats>& Stats)
{
	guard(CollectPackageStats);

	Stats.Empty(256);

	for (int i = 0; i < Packages.Num(); i++)
	{
		UnPackage* pkg = Packages[i];
		for (int j = 0; j < pkg->Summary.ExportCount; j++)
		{
			const FObjectExport &Exp = pkg->ExportTable[j];
			const char* className = pkg->GetClassNameFor(Exp);
			ClassStats* found = NULL;
			for (int k = 0; k < Stats.Num(); k++)
				if (Stats[k].Name == className)
				{
					found = &Stats[k];
					break;
				}
			if (!found)
				found = new (Stats) ClassStats(className);
			found->Count++;
		}
	}
	Stats.Sort([](const ClassStats& p1, const ClassStats& p2) -> int
		{
			return stricmp(p1.Name, p2.Name);
		});

	unguard;
}
